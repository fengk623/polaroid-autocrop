#include "AppController.hpp"

#include "AppNap.hpp"
#include "MemoryPressure.hpp"
#include "util.hpp"

#include "fk/color.hpp"
#include "fk/export.hpp"
#include "fk/hash.hpp"
#include "fk/image_io.hpp"
#include "fk/library_view.hpp"
#include "fk/memory.hpp"
#include "fk/metadata.hpp"
#include "fk/product_info.hpp"
#include "fk/relink.hpp"
#include "fk/version.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QLocale>
#include <QPainter>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTransform>
#include <QUrl>
#include <QUuid>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

#if defined(__GLIBC__)
#include <malloc.h>
#endif

namespace fkapp {

namespace {

constexpr int kThumbLong = 320;  // scan thumbnails (left rail)
constexpr int kItemThumbH = 216; // filmstrip cells are 108 px tall at 2× density
constexpr uint64_t kMB = 1ull << 20;
constexpr uint64_t kJobDecodeCache = 128 * kMB; // TiffOpenOptions default: decoded strips a job may hold
// U038d: a thumbnail revision is unique in the process, not per scan: the filmstrip and scan list keep their
// pictures in QML's pixmap cache by URL (image://fk/scan/<id>?<rev>), and a project opened again starts its
// scans over, so a per-scan count could name an older picture
quint64 nextThumbRev() {
    static quint64 rev = 0;
    return ++rev;
}
uint64_t imageBytes(const QImage& i) {
    return i.isNull() ? 0 : static_cast<uint64_t>(i.sizeInBytes());
}

/// W-12 (#70): `reviewed` is a person's mark (detection never sets it). A print of high confidence nobody
/// reviewed is accepted automatically; any other print nobody reviewed needs a look before export.
bool needsReview(const fk::ItemRecord& it) {
    return !it.reviewed && it.confidence < fk::kHighConfidence;
}

QString confidenceClass(double c) {
    if (c >= fk::kHighConfidence) return QStringLiteral("high");
    if (c >= fk::kLowConfidence) return QStringLiteral("medium");
    return QStringLiteral("low");
}

/// W-6c / W-12c (#70): a boundary edited by hand is no longer the automatic result
bool editedByHand(const fk::ItemRecord& it) {
    return it.outerSource == fk::BoundarySource::manual || it.innerSource == fk::BoundarySource::manual;
}

/// W-12 (#70): a person's review, an automatic acceptance and the two kinds of print that need a look read
/// differently. W-12c (#70, round 3): an outline edited by hand and not reviewed is no longer the automatic
/// result, so it reads "Edited · not reviewed", never "Accepted automatically".
QString reviewStatus(const fk::ItemRecord& it) {
    if (it.reviewed) return AppController::tr("Reviewed");
    if (editedByHand(it)) return AppController::tr("Edited · not reviewed");
    if (it.confidence >= fk::kHighConfidence) return AppController::tr("Accepted automatically");
    if (it.confidence >= fk::kLowConfidence) return AppController::tr("Check recommended");
    return AppController::tr("Review required");
}

/// W-6 remark (#76): where a print's detected boundaries came from — a template places them, detection
/// otherwise (itemFromDetection marks template placements with the reason "template")
fk::BoundarySource detectedSource(const fk::ItemRecord& it) {
    return std::find(it.reasons.begin(), it.reasons.end(), "template") != it.reasons.end()
               ? fk::BoundarySource::templated
               : fk::BoundarySource::automatic;
}

/// the same boundary within a micro-pixel (the corner fields and the drag write doubles)
bool sameShape(const fk::Shape& a, const fk::Shape& b) {
    if (a == b) return true;
    if (a.kind != b.kind || a.kind != fk::ShapeKind::quad) return false;
    for (int i = 0; i < 4; ++i)
        if (fk::norm(a.quad.p[i] - b.quad.p[i]) >= 1e-6) return false;
    return true;
}

/// W-6c (#76, round 3): the corner fields show one decimal (px), so a typed-back shown value is up to half
/// that digit away from the detected corner; a drag ends the same way at high zoom. A corner that close is
/// the detected corner, set exactly, so the edited state and the stored geometry agree.
constexpr double kDetectedCornerSnapPx = 0.05 + 1e-6;

fk::Shape snapToDetected(fk::Shape s, const fk::Shape& detected) {
    if (s.kind != fk::ShapeKind::quad || detected.kind != fk::ShapeKind::quad) return s;
    for (int i = 0; i < 4; ++i) {
        const fk::Vec2 d = detected.quad.p[i];
        if (std::abs(s.quad.p[i].x - d.x) <= kDetectedCornerSnapPx &&
            std::abs(s.quad.p[i].y - d.y) <= kDetectedCornerSnapPx)
            s.quad.p[i] = d;
    }
    return s;
}

QString sourceName(fk::BoundarySource s) {
    switch (s) {
    case fk::BoundarySource::automatic:
        return QStringLiteral("auto");
    case fk::BoundarySource::templated:
        return QStringLiteral("template");
    default:
        return QStringLiteral("manual");
    }
}

fk::FileFormat formatOf(const QString& f) {
    if (f == QLatin1String("png")) return fk::FileFormat::png;
    if (f == QLatin1String("jpg")) return fk::FileFormat::jpeg;
    if (f == QLatin1String("dng")) return fk::FileFormat::dng;
    return fk::FileFormat::tiff;
}

fk::Compression compressionOf(const QString& c) {
    if (c == QLatin1String("deflate")) return fk::Compression::deflate;
    if (c == QLatin1String("none")) return fk::Compression::none;
    return fk::Compression::lzw;
}

fk::PrivacyPreset privacyOf(const QString& p) {
    if (p == QLatin1String("remove_location")) return fk::PrivacyPreset::remove_location;
    if (p == QLatin1String("remove_identity")) return fk::PrivacyPreset::remove_identity;
    return fk::PrivacyPreset::keep_all_safe;
}

// F12 (U066): the export color choice. "working" (default) follows the working color space setting
// ("source" = keep the scan's space); "keep_scan" (and "keep" of earlier projects) keeps it; "convert_<id>"
// converts once at write; "untagged" writes no profile. An untagged scan is read with its assumed profile.
QString convertTargetOf(const QString& policy, const QVariantMap& st) {
    if (policy == QLatin1String("working")) return st.value("workingSpace").toString();
    if (policy == QLatin1String("convert_srgb")) return QStringLiteral("srgb");
    if (policy == QLatin1String("convert_p3")) return QStringLiteral("display_p3");
    if (policy == QLatin1String("convert_adobe")) return QStringLiteral("adobe_rgb");
    if (policy == QLatin1String("convert_prophoto")) return QStringLiteral("prophoto");
    return {};
}

std::vector<uint8_t> standardIcc(const QString& id) {
    auto p = fk::standardProfile(id.toStdString());
    return p ? p->icc() : std::vector<uint8_t>{};
}

/// How the scan's colors are read when it has no profile: its own choice, else the app's default.
QString readAsIdOf(const fk::ScanRecord& sc, const QVariantMap& st) {
    return sc.colorReadAs.empty() ? st.value("untaggedAs").toString() : toQ(sc.colorReadAs);
}

/// Whether the scan has no usable profile of its own (known after it was read once).
bool scanUntagged(const fk::ScanRecord& sc) {
    return sc.iccSha256.empty() && sc.info.iccDescription.empty();
}

/// The profile an untagged RGB scan is read with (empty: it has its own, is grayscale, or "none").
std::vector<uint8_t> assumedIccOf(const fk::ScanRecord& sc, const QVariantMap& st) {
    if (!scanUntagged(sc)) return {};
    if (sc.info.channels > 0 && sc.info.channels < 3) return {};
    return standardIcc(readAsIdOf(sc, st));
}

/// The file's info with the assumed profile where it has none (display conversions).
fk::ImageInfo withAssumedIcc(fk::ImageInfo info, const std::vector<uint8_t>& icc) {
    if (info.icc.empty() && info.channels >= 3 && !icc.empty()) info.icc = icc;
    return info;
}

fk::ColorPolicy exportColorPolicy(const QVariantMap& st, const fk::ScanRecord& sc) {
    const QString c = st.value("colorPolicy").toString();
    fk::ColorPolicy p;
    p.sourceIcc = assumedIccOf(sc, st);
    if (c == QLatin1String("untagged")) {
        p.kind = fk::ColorPolicy::untagged;
        return p;
    }
    const std::vector<uint8_t> target = standardIcc(convertTargetOf(c, st));
    if (target.empty()) return p; // keep
    // already in that space (its own profile or the assumed one is that profile): nothing to convert
    const std::string targetSha = fk::sha256Hex(target.data(), target.size());
    if (targetSha == sc.iccSha256 || (!p.sourceIcc.empty() && p.sourceIcc == target)) return p;
    p.kind = fk::ColorPolicy::convert;
    p.icc = target;
    return p;
}

/// The name of a standard space (product names, not translated); "" for others.
QString standardSpaceName(const QString& id) {
    if (id == QLatin1String("srgb")) return QStringLiteral("sRGB");
    if (id == QLatin1String("display_p3")) return QStringLiteral("Display P3");
    if (id == QLatin1String("adobe_rgb")) return QStringLiteral("Adobe RGB (1998)");
    if (id == QLatin1String("prophoto")) return QStringLiteral("ProPhoto RGB");
    return {};
}

/// Rough gamut order of the standard spaces (sRGB < Display P3 ≈ Adobe RGB < ProPhoto); 0 = unknown.
int gamutRank(const QString& id) {
    if (id == QLatin1String("srgb")) return 1;
    if (id == QLatin1String("display_p3") || id == QLatin1String("adobe_rgb")) return 2;
    if (id == QLatin1String("prophoto")) return 3;
    return 0;
}

/// The standard space a profile's description names ("" if none matches).
QString standardIdOfDescription(const std::string& d) {
    const QString s = QString::fromStdString(d).toLower();
    if (s.contains(QLatin1String("prophoto")) || s.contains(QLatin1String("romm")))
        return QStringLiteral("prophoto");
    if (s.contains(QLatin1String("adobe rgb"))) return QStringLiteral("adobe_rgb");
    if (s.contains(QLatin1String("p3"))) return QStringLiteral("display_p3");
    if (s.contains(QLatin1String("srgb"))) return QStringLiteral("srgb");
    return {};
}

// Core messages that only a programmer can act on (U065, wording pass 2026-12-18): the UI shows one
// sentence instead and the log keeps the core's text. tools/check-i18n.py reads this list (they need no
// translation); keep one message per line between the markers.
// internal-errors-begin
const char* const kInternalErrors[] = {
    "begin called twice",
    "writeRows before begin",
    "finish before all rows were written",
    "Too many rows written",
    "Row request outside the image",
    "Invalid image buffer parameters",
    "Invalid strip/tile size",
    "Cannot reopen TIFF for plane access",
    "Signature has the wrong length",
    "Invalid signature encoding",
    "Profile colorants are singular",
    "Profile colorants are not finite",
    "Cannot reopen the DNG's main image",
    "Windows Imaging Component is not available",
    "Profile is not a matrix-shaper RGB profile",
    "TIFF without PhotometricInterpretation is not supported",
    "Unsupported TIFF photometric interpretation",
    "libpng initialization failed",
    "refineItems: one resolution per item is needed",
};
// internal-errors-end

bool isInternalError(const fk::Error& e) {
    for (const char* m : kInternalErrors)
        if (e.message == m) return true;
    return false;
}

QString errText(const fk::Error& e) {
    if (isInternalError(e)) {
        qWarning().noquote() << "internal error:" << QString::fromStdString(e.message)
                             << QString::fromStdString(e.detail);
        return QCoreApplication::translate("Errors", "FrameKeeper ran into an internal problem. Try again.");
    }
    QString s = QCoreApplication::translate("Errors", e.message.c_str());
    // a confirmation's detail tells programmers which flag to set ("set allowDepthReduction …"): not for the
    // user (FK-009); other details (file, libtiff's reason) stay
    if (!e.detail.empty() && e.code != fk::Errc::needs_confirmation) {
        // a fixed detail of the core ("writing the lock failed") is translated like the message (audit L6);
        // #114: a library's own text (a JSON parser's or libtiff's reason) goes to the log, not the UI
        static const QRegularExpression technical(
            QStringLiteral(
                R"(\[|exception|TIFF|parse error|syntax error|last read|expected|libjpeg|libpng|libwebp|LibRaw|offset|0x[0-9a-fA-F])"),
            QRegularExpression::CaseInsensitiveOption);
        static const QString backup = QStringLiteral("a backup from the last save is available: ");
        QStringList shown;
        bool inLibraryText = false; // a library's message may hold "; " itself: what follows it is its own
        for (const QString& part : QString::fromStdString(e.detail).split(QStringLiteral("; "))) {
            const QString t = QCoreApplication::translate("Errors", part.toUtf8().constData());
            if (part.startsWith(backup))
                shown << QCoreApplication::translate("Errors", "a backup from the last save is available: %1")
                             .arg(part.mid(backup.size()));
            else if (t != part)
                shown << t;
            else if (!inLibraryText && !technical.match(part).hasMatch())
                shown << t;
            else {
                inLibraryText = true;
                qWarning().noquote() << "error detail:" << QString::fromStdString(e.message) << "—" << part;
            }
        }
        if (!shown.isEmpty())
            s += QStringLiteral(" (") + shown.join(QCoreApplication::translate("Errors", "; ")) +
                 QStringLiteral(")");
    } else if (!e.detail.empty())
        qInfo().noquote() << "confirmation needed:" << QString::fromStdString(e.message) << "—"
                          << QString::fromStdString(e.detail);
    return s;
}

/// EXIF "YYYY:MM:DD HH:MM:SS" → "YYYY-MM-DDTHH:MM:SS" (local time of the camera; no zone is known)
std::string exifToIso(const std::string& exif) {
    std::string s = exif.substr(0, 19);
    if (s.size() >= 10) {
        if (s[4] == ':') s[4] = '-';
        if (s[7] == ':') s[7] = '-';
    }
    if (s.size() >= 11 && s[10] == ' ') s[10] = 'T';
    return s;
}

/// The scan's part of its exports' names (cut when very long, ST-U040-2).
std::string stemOf(const std::string& path) {
    return fk::exportStem(path);
}

/// Compositing adjustment of a relinked graded file (FK-002, RFC-0006 §Confirmed transform): the transform
/// confirmed at relink time, applied as stored; relinks made by earlier versions get the turn the picture
/// decides unambiguously. Returns false with `error` when the file changed since it was confirmed or its
/// orientation is uncertain.
bool relinkAdjust(const fk::EditVersion& ev, const fk::Sidecar& rec, const fk::ImageBuffer& edited,
                  const fk::ImageInfo& ei, bool legacyScale, bool legacyDepth, fk::EditAdjust& adjust,
                  QString& error) {
    if (const fk::RelinkTransform& t = ev.relinkTransform; t.set) {
        if (t.gradedSize.w > 0 && !(t.gradedSize == fk::SizeI{edited.width(), edited.height()})) {
            error =
                AppController::tr("The graded file changed since it was relinked (%1 × %2 px, was %3 × %4). "
                                  "Relink it again.")
                    .arg(edited.width())
                    .arg(edited.height())
                    .arg(t.gradedSize.w)
                    .arg(t.gradedSize.h);
            return false;
        }
        adjust.rotate = t.rotate;
        adjust.allowScale = t.scale;
        adjust.allowDepthReduction = t.lowerDepth;
        return true;
    }
    const fk::RelinkCheck chk = fk::checkEdited(rec, edited, ei);
    if (!chk.rotationReliable && chk.allowedRotations.size() > 1) {
        error = AppController::tr("The orientation of the graded file is uncertain. Relink it and choose the "
                                  "orientation.");
        return false;
    }
    adjust.rotate = chk.suggestedRotate;
    adjust.allowScale = legacyScale;
    adjust.allowDepthReduction = legacyDepth;
    return true;
}

/// FK-007 wording of IdentityCheck::reason for a scan.
QString scanChangeText(const std::string& reason) {
    if (reason == "missing") return AppController::tr("The scan file is missing.");
    if (reason == "cancelled") return AppController::tr("Canceled");
    if (reason == "size")
        return AppController::tr(
            "The scan file has changed since it was imported (different size); it is not used.");
    return AppController::tr(
        "The scan file has changed since it was imported (different content); it is not used.");
}

/// FK-007: every scan an output is made from is verified before it is read (streamed, inside the job) and its
/// stamp is compared after reading; a scan replaced meanwhile never produces an output.
class ScanGuard {
  public:
    /// Empty = verified (kept for the job while the file's stamp stays the same); else the reason.
    QString verify(const fk::ScanRecord& s, const fk::CancelToken& cancel) {
        const auto path = fk::pathFromUtf8(s.path);
        const fk::FileStamp now = fk::fileStamp(path);
        if (auto f = stamps_.find(s.path); f != stamps_.end() && f->second == now) return {};
        const fk::IdentityCheck c = fk::verifyFileIdentity(path, s.fingerprint, &cancel);
        if (c.state != fk::Identity::same || c.reason == "cancelled") {
            stamps_.erase(s.path);
            return scanChangeText(c.state == fk::Identity::same ? c.reason : c.reason);
        }
        stamps_[s.path] = now;
        return {};
    }
    /// False when the file changed since verify(): whatever was made from it is discarded.
    bool unchanged(const fk::ScanRecord& s) const {
        auto f = stamps_.find(s.path);
        return f != stamps_.end() && f->second == fk::fileStamp(fk::pathFromUtf8(s.path));
    }

  private:
    std::map<std::string, fk::FileStamp> stamps_;
};

QString changedWhileReading() {
    return AppController::tr("The scan file changed while it was read; the output was discarded.");
}

/// FK-007: the relinked graded file is still the one confirmed (same bytes), or was graded again with the
/// same size, picture and profile (`regradedSha` set); otherwise the reason it is refused.
QString verifyGraded(const fk::EditVersion& ev, const fk::Sidecar& rec, const fk::ImageBuffer& px,
                     const fk::ImageInfo& ei, const std::string& sha, std::string& regradedSha) {
    if (ev.relinkedSha256.empty() || sha == ev.relinkedSha256) return {};
    if (!ev.relinkTransform.set)
        return AppController::tr("The graded file changed since it was relinked. Relink it again.");
    const fk::GradedRecheck r = fk::recheckGraded(rec, ev.relinkTransform, px, ei);
    if (r.samePicture) {
        regradedSha = sha;
        return {};
    }
    if (r.reason == "size")
        return AppController::tr("The graded file changed size since it was relinked. Relink it again.");
    if (r.reason == "profile")
        return AppController::tr(
            "The graded file's color profile changed since it was relinked. Relink it again to "
            "confirm how to read its colors.");
    return AppController::tr(
        "The graded file was replaced by a different picture since it was relinked. Relink "
        "it again.");
}

} // namespace

// ---- construction / settings ---------------------------------------------------------------------------

namespace {
constexpr double kStraightLong = 640; ///< longer side of the straightened print in the right rail (#153)
constexpr double kDisplayGamma = 2.2; ///< near enough for every display profile (RFC-0019)

/// The switch counts only for photographs of prints.
bool reducesGlare(const fk::ScanRecord& s) {
    return s.reduceGlare && (s.captureSource == "copy" || s.captureSource == "phone");
}
} // namespace

AppController::AppController(QObject* parent)
    : QObject(parent), jobs_(new JobRunner(this)), scans_(new ScanListModel(this)),
      items_(new ItemListModel(this)) {
    const QByteArray dir = qgetenv("FK_SETTINGS_DIR");
    if (!dir.isEmpty())
        qs_ = new QSettings(QDir(QString::fromLocal8Bit(dir)).filePath(QStringLiteral("settings.ini")),
                            QSettings::IniFormat, this);
    else
        qs_ = new QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("FrameKeeper"),
                            QStringLiteral("FrameKeeper"), this);
    loadSettings();
    connect(jobs_, &JobRunner::busyChanged, this, &AppController::busyChanged);
    connect(this, &AppController::scanImageChanged, this,
            [this](const QString& id) { refreshGlare(toStd(id)); });
    connect(this, &AppController::currentChanged, this, [this] { refreshGlare(curScan_); });
    // FK-005: one byte budget for the caches, sized by the device's RAM (diagnostic overrides:
    // FK_CACHE_BUDGET_MB, 0 = unlimited; FK_ASSUME_RAM_GB); jobs reserve their working memory before they
    // start; memory pressure drops what can be rebuilt
    {
        uint64_t ram = fk::systemMemory().totalBytes;
        bool okRam = false;
        const double assumed = qEnvironmentVariable("FK_ASSUME_RAM_GB").toDouble(&okRam);
        if (okRam && assumed > 0) ram = static_cast<uint64_t>(assumed * 1073741824.0);
        defaultBudget_ = fk::defaultCacheBudget(ram);
        bool okBudget = false;
        const qint64 mb = qEnvironmentVariable("FK_CACHE_BUDGET_MB").toLongLong(&okBudget);
        if (okBudget && mb >= 0)
            defaultBudget_ = mb == 0 ? std::numeric_limits<uint64_t>::max() / 4 : mb * kMB;
        cache_.setBudget(defaultBudget_);
    }
    jobs_->setReservationHandler([this](uint64_t bytes) {
        cache_.release(workToken_); // one reservation: the runner reports the total
        workToken_ = bytes ? cache_.reserve(bytes) : 0;
        enforceCache();
    });
    connect(new MemoryPressure(this), &MemoryPressure::pressure, this, &AppController::onMemoryPressure);
    // what is on screen changed: pins move, the new current entries become the most recently used
    connect(this, &AppController::selectionChanged, this, &AppController::enforceCache);
    // FK-008: unsaved work is snapshotted a few seconds after the last change (never into the project file)
    recoveryTimer_ = new QTimer(this);
    recoveryTimer_->setSingleShot(true);
    recoveryTimer_->setInterval(3000);
    recoveryWriter_ = std::make_shared<RecoveryWriter>();
    connect(recoveryTimer_, &QTimer::timeout, this, &AppController::writeRecoveryInBackground);
    // UX-05 (RFC-0018 §5): the open library's lock is renewed while this instance writes it
    lockOwner_ = fk::thisLockOwner();
    libraryGrid_ = new LibraryGridModel(this); // U020
    lockTimer_ = new QTimer(this);
    lockTimer_->setInterval(fk::kLibraryLockHeartbeatSeconds * 1000);
    lockTimer_->setTimerType(Qt::PreciseTimer); // A-L-L13: not coalesced with other timers
    connect(lockTimer_, &QTimer::timeout, this, &AppController::refreshLibraryLock);
    migrateRecoverySnapshots();
    // P3: the maps QML binds to are rebuilt once when they may have changed, not on every read
    connect(this, &AppController::currentChanged, this, &AppController::refreshCurrentViews);
    connect(this, &AppController::selectionChanged, this, &AppController::refreshCurrentViews);
    connect(this, &AppController::settingsChanged, this, &AppController::refreshCurrentViews); // output plan
    connect(this, &AppController::compositePreviewReady, this, &AppController::refreshCurrentViews);
    connect(this, &AppController::projectChanged, this, &AppController::refreshCounts);
    newProject();
}

AppController::~AppController() {
    jobs_->cancelAll();
    jobs_->waitAll();
    closeLibrary();
}

namespace {
/// Every setting and its default (its type is the type QML gets).
const QVariantMap& settingDefaults() {
    static const QVariantMap defaults{
        {"theme", "dark"},
        {"language", "system"},
        {"exportFolder", ""},
        {"exportFormat", "tif"},
        {"exportBits", 0},
        {"exportCompression", "lzw"},
        // UX-02/D4: "image only" is straightened by default — labelled as resampled
        {"geometryMode", "straighten"},
        {"applyUpright", true},
        {"colorPolicy", "working"},
        {"workingSpace", "source"}, // F12 (U066): follow the scan's own space
        {"untaggedAs", "srgb"},     // F12 (U066): how a scan without a profile is read
        {"privacy", "keep_all_safe"},
        {"jpegQuality", 95},
        {"writeSidecar", false}, // portable .fk.json beside exports (UX-07: optional)
        {"expectedCount", 4},
        {"autoPerspective", false}, // photos of prints: detect at any angle and correct (Scott 2026-12-25)
        {"autoCount", true},        // UX-01: new scans are counted automatically
        {"shiftSwitchesBoundary", true}, // UX-03: a Shift tap switches Outer/Inner
        {"canvasSurround", "medium"},    // F17 A19: image surround (Theme.surroundKeys)
        // navigator panel (Scott 2026-12-18): collapsed to a button, or floating at (x, y) = its bottom-right
        // corner as fractions of the canvas
        {"navigatorCollapsed", false},
        {"navigatorFloating", false},
        {"navigatorX", 1.0},
        {"navigatorY", 1.0},
        // UX-08: the mask new prints get (natural blend preset; hard_edge = archival)
        {"newPrintMask", "feather"},
        {"safetyMargin", 1.0},
        {"finalMode", "real"},
        {"finalFormat", "tif"},
        {"finalBits", 0},
        {"frameMode", "sides"},
        {"frameUnit", "percent"},
        {"frameTop", 5.0},
        {"frameRight", 5.0},
        {"frameBottom", 18.0},
        {"frameLeft", 5.0},
        {"frameRatioW", 4},
        {"frameRatioH", 5},
        {"frameMinMargin", 4.0},
        {"frameColorSource", "scanned"},
        {"frameColor", "#ffffff"},
        {"maskMode", "hard_edge"},
        {"featherPx", 0.0},
        {"preserveEdgePx", 0.0},
        {"leftRailWidth", 254},
        {"rightRailWidth", 300},
        {"showLeftRail", true},
        {"showRightRail", true},
        {"showFilmstrip", true},
        {"filmstripHeight", 148},   // F17 U035b (§4.8 e): filmstrip height, 96–200 px
        {"filmstripRatings", true}, // F17 U035b (§4.8 c): stars and colour label bar on filmstrip cells
        {"rightTab", 0},
        {"recentProjects", QStringList{}},
        {"recentLibraries", QStringList{}}, // UX-05: library folders, newest first
        {"libraryThumbSize", 176},          // F17 A15 (U034): grid cell width, 100–320 px
        {"loupeInfo", 0},            // F17 A18 (U034): single-view info overlay 0 off, 1 basic, 2 extended
        {"libraryBadges", true},     // pro-polish §4.6 (U034b): View ▸ Show Badges on grid cells
        {"libraryLabelTint", false}, // pro-polish §4.6 (U034b): View ▸ Tint Cells with Colour Labels
        {"workspace", "library"}};   // UX-05/06: "library" (home, U019) or "edit"
    return defaults;
}
} // namespace

QVariant AppController::storedOrDefault(const QString& key, const QVariant& fallback) const {
    // INI and registry storage return text ("true", "4"): keep the default's type, so QML compares and binds
    // real booleans and numbers
    QVariant v = qs_->value(QStringLiteral("app/") + key, fallback);
    if (v.metaType() != fallback.metaType()) {
        QVariant c = v;
        v = c.convert(fallback.metaType()) ? c : fallback;
    }
    return v;
}

void AppController::loadSettings() {
    settings_.clear();
    const QVariantMap& defaults = settingDefaults();
    for (auto it = defaults.begin(); it != defaults.end(); ++it)
        settings_[it.key()] = storedOrDefault(it.key(), it.value());
}

QVariantMap AppController::settings() const {
    return settings_;
}

QVariant AppController::settingDefault(const QString& key) const {
    return settingDefaults().value(key);
}

QVariant AppController::uiState(const QString& key, const QVariant& fallback) const {
    QVariant v = qs_->value(QStringLiteral("ui/v1/") + key, fallback);
    // INI and registry storage return text ("false"): keep the fallback's type (as storedOrDefault)
    if (fallback.isValid() && v.metaType() != fallback.metaType()) {
        QVariant c = v;
        v = c.convert(fallback.metaType()) ? c : fallback;
    }
    return v;
}

void AppController::setUiState(const QString& key, const QVariant& value) {
    qs_->setValue(QStringLiteral("ui/v1/") + key, value);
}

QVariant AppController::storedSetting(const QString& key) const {
    qs_->sync();
    return qs_->value(QStringLiteral("app/") + key);
}

namespace {
/// FK-008: output parameters saved with the project (besides the typed ProjectSettings), so a reopened
/// project produces the same outputs.
const QStringList kOutputKeys = {
    "geometryMode", "applyUpright", "jpegQuality",   "writeSidecar",   "finalMode",        "finalFormat",
    "finalBits",    "frameMode",    "frameUnit",     "frameTop",       "frameRight",       "frameBottom",
    "frameLeft",    "frameRatioW",  "frameRatioH",   "frameMinMargin", "frameColorSource", "frameColor",
    "maskMode",     "featherPx",    "preserveEdgePx"};
} // namespace

namespace {
/// UX-08: the scan's DPI for mask widths in mm (measured when the scanner scaled its output) and whether it
/// can be trusted (no `dpi_unknown`).
double scanDpi(const fk::ScanRecord& s) {
    return s.dpiUsed > 0 ? s.dpiUsed : s.info.dpiX;
}
bool dpiReliable(const fk::ScanRecord& s) {
    return scanDpi(s) > 0 &&
           std::find(s.warnings.begin(), s.warnings.end(), std::string("dpi_unknown")) == s.warnings.end();
}
fk::MaskMode maskModeOf(const QString& m) {
    return m == QLatin1String("feather")         ? fk::MaskMode::feather
           : m == QLatin1String("preserve_edge") ? fk::MaskMode::preserve_edge
                                                 : fk::MaskMode::hard_edge;
}
/// A print's mask: its own (UX-08), or — prints set up before 0.7.0-alpha.5 — the project's output settings
/// in px, exactly what they were composited with before.
fk::MaskChoice maskChoiceOf(const fk::ItemRecord& it, const QVariantMap& st) {
    if (it.composite.maskSet) return it.composite.mask;
    const fk::MaskMode m = maskModeOf(st.value("maskMode").toString());
    const double w = m == fk::MaskMode::feather         ? st.value("featherPx").toDouble()
                     : m == fk::MaskMode::preserve_edge ? st.value("preserveEdgePx").toDouble()
                                                        : 0.0;
    return {m, w, false};
}
/// The one conversion used by the composite preview and the final output.
fk::MaskParams maskParamsOf(const fk::ItemRecord& it, const fk::ScanRecord& s, const QVariantMap& st) {
    return fk::resolveMask(maskChoiceOf(it, st), scanDpi(s));
}
} // namespace

void AppController::restoreProjectSettingDefaults() {
    static const QStringList kProjectKeys = {"expectedCount", "autoCount",    "safetyMargin",
                                             "exportFolder",  "exportFormat", "exportBits",
                                             "colorPolicy",   "privacy",      "exportCompression"};
    const QVariantMap& defaults = settingDefaults();
    for (const QStringList& keys : {kProjectKeys, kOutputKeys})
        for (const QString& k : keys)
            settings_[k] = storedOrDefault(k, defaults.value(k));
}

void AppController::syncOutputSettings() {
    QJsonObject o;
    for (const auto& k : kOutputKeys)
        o[k] = QJsonValue::fromVariant(settings_.value(k));
    project_.settings.outputJson = QJsonDocument(o).toJson(QJsonDocument::Compact).toStdString();
}

void AppController::setSetting(const QString& key, const QVariant& value) {
    if (settings_.value(key) == value) return;
    settings_[key] = value;
    // composite inputs (RFC-0010 §Task safety): previews computed with the old mask are outdated
    if (key == QLatin1String("maskMode") || key == QLatin1String("featherPx") ||
        key == QLatin1String("preserveEdgePx")) {
        ++compositeGen_;
        for (const auto& [id, img] : compositePreviews_)
            cache_.erase("composite:" + id);
        compositePreviews_.clear();
        previewGen_.clear();
    }
    qs_->setValue(QStringLiteral("app/") + key, value);
    if (key == QLatin1String("untaggedAs")) refreshScanColors({}); // F12 (U066)
    // project-level settings travel with the project (docs/project-format.md); a read-only project keeps
    // its own (F17 M6): the value applies to this session only
    fk::ProjectSettings ps = project_.settings;
    bool projectKey = true;
    if (key == QLatin1String("expectedCount"))
        ps.expectedCount = value.toInt();
    else if (key == QLatin1String("autoCount"))
        ps.autoCount = value.toBool();
    else if (key == QLatin1String("safetyMargin"))
        ps.safetyMarginPx = value.toDouble();
    else if (key == QLatin1String("exportFolder"))
        ps.exportFolder = toStd(value.toString());
    else if (key == QLatin1String("exportFormat"))
        ps.exportFormat = toStd(value.toString());
    else if (key == QLatin1String("exportBits"))
        ps.exportBits = value.toInt();
    else if (key == QLatin1String("exportCompression"))
        ps.exportCompression = toStd(value.toString());
    else if (key == QLatin1String("colorPolicy"))
        ps.colorPolicy = toStd(value.toString());
    else if (key == QLatin1String("privacy"))
        ps.privacy = toStd(value.toString());
    else if (kOutputKeys.contains(key)) {
        if (!readOnly_) syncOutputSettings();
        ps.outputJson = project_.settings.outputJson;
    } else
        projectKey = false;
    if (projectKey && !readOnly_) project_.settings = ps;
    if (projectKey && !readOnly_ && !project_.scans.empty()) {
        dirty_ = true;
        Q_EMIT projectChanged();
    }
    Q_EMIT settingsChanged();
    // the workspace too: which library steps Undo / Redo may take follows it (ST-U049-3)
    if (key.startsWith(QLatin1String("export")) || key == QLatin1String("geometryMode") ||
        key == QLatin1String("workspace"))
        Q_EMIT currentChanged();
}

void AppController::setExportFolder(const QVariant& url) {
    setSetting(QStringLiteral("exportFolder"), QDir::cleanPath(localPath(url)));
}

void AppController::cancelJob(int id) {
    jobs_->cancel(id);
}

QString AppController::version() const {
    return QString::fromStdString(fk::productVersion());
}
QString AppController::buildCommit() const {
    return QString::fromStdString(fk::buildCommit());
}
QString AppController::buildId() const {
    return QString::fromStdString(fk::buildId());
}

QString AppController::displayProfileName() const {
    const DisplayProfileInfo p = currentDisplayProfile();
    return p.source.isEmpty() ? p.description : p.description + QStringLiteral(" — ") + p.source;
}

void AppController::refreshDisplayProfile(QScreen* screen) {
    if (displayOverridden_) return;
    applyDisplayProfile(readDisplayProfile(screen));
}

void AppController::setDisplayProfileOverride(std::optional<DisplayProfileInfo> p) {
    displayOverridden_ = p.has_value();
    if (p) applyDisplayProfile(*p);
}

void AppController::applyDisplayProfile(const DisplayProfileInfo& p) {
    const DisplayProfileInfo before = currentDisplayProfile();
    if (!setCurrentDisplayProfile(p)) return;
    ++displayGen_;
    // display-space images are converted again from the scans (proxies, previews: dropped and rebuilt when
    // shown); thumbnails are converted from the old display profile to the new one, so the lists keep them
    for (auto& [id, r] : rt_) {
        if (!r.display.isNull() && id == curScan_) {
            // on screen: converted from the old display profile at once (no blank canvas), then read again
            // from the scan below (exact)
            convertDisplayImage(r.display, before.profile, p.profile);
        } else if (!r.display.isNull()) {
            r.display = r.withoutGlare = QImage();
            cache_.erase("display:" + id);
        }
        convertDisplayImage(r.thumb, before.profile, p.profile);
        for (auto& [item, img] : r.itemThumbs)
            convertDisplayImage(img, before.profile, p.profile);
        r.rev = nextThumbRev();
    }
    for (const auto& [id, img] : compositePreviews_)
        cache_.erase("composite:" + id);
    compositePreviews_.clear();
    previewGen_.clear();
    // the scan on screen is read again now (a detection or an opening in flight notices the change itself)
    if (auto f = rt_.find(curScan_); f != rt_.end() && f->second.state == QLatin1String("ready"))
        loadPreview(curScan_, 1, true);
    rebuildModels();
    Q_EMIT displayProfileChanged();
    Q_EMIT scanImageChanged(toQ(curScan_));
}

QString AppController::platform() const {
#if defined(Q_OS_MACOS)
    return QStringLiteral("macos");
#elif defined(Q_OS_WIN)
    return QStringLiteral("windows");
#else
    return QStringLiteral("linux");
#endif
}

void AppController::notify(const QString& text, const QString& kind) {
    Q_EMIT notification(text, kind);
}

// ---- lookup ----------------------------------------------------------------------------------------------

fk::ScanRecord* AppController::findScan(const std::string& id) {
    for (auto& s : project_.scans)
        if (s.scanId == id) return &s;
    return nullptr;
}
const fk::ScanRecord* AppController::findScan(const std::string& id) const {
    for (const auto& s : project_.scans)
        if (s.scanId == id) return &s;
    return nullptr;
}
fk::ItemRecord* AppController::findItemMut(const std::string& id, fk::ScanRecord** scan) {
    for (auto& s : project_.scans)
        for (auto& it : s.items)
            if (it.itemId == id) {
                if (scan) *scan = &s;
                return &it;
            }
    return nullptr;
}
const fk::ItemRecord* AppController::item(const std::string& itemId) const {
    for (const auto& s : project_.scans)
        for (const auto& it : s.items)
            if (it.itemId == itemId) return &it;
    return nullptr;
}
const fk::ScanRecord* AppController::scanOf(const std::string& itemId) const {
    for (const auto& s : project_.scans)
        for (const auto& it : s.items)
            if (it.itemId == itemId) return &s;
    return nullptr;
}

std::vector<std::string> AppController::resolveItems(const QStringList& ids) const {
    std::vector<std::string> out;
    if (ids.isEmpty()) {
        for (const auto& s : project_.scans)
            for (const auto& it : s.items)
                if (!it.excluded) out.push_back(it.itemId);
        return out;
    }
    for (const QString& q : ids)
        if (const auto* it = item(toStd(q)); it && !it->excluded) out.push_back(it->itemId);
    return out;
}

// ---- project --------------------------------------------------------------------------------------------

QUrl AppController::suggestedProjectFile(const QUrl& folder) const {
    // #200: the save panel starts with a name: the project's own, or its first scan's
    if (project_.scans.empty()) return {};
    // a library's own file is its catalog: its name is the library's
    QString name = isLibrary() ? toQ(project_.name) : QFileInfo(projectPath_).completeBaseName();
    if (name.isEmpty() || name == tr("Untitled"))
        name = QFileInfo(toQ(project_.scans.front().path)).completeBaseName();
    name.replace(QRegularExpression(QStringLiteral(R"([\\/:*?"<>|])")), QStringLiteral("_"));
    const QString dir = folder.isLocalFile()
                            ? folder.toLocalFile()
                            : QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return QUrl::fromLocalFile(
        QDir(dir).filePath(name + QLatin1Char('.') + QString::fromLatin1(fk::product::kProjectExt)));
}

QString AppController::projectName() const {
    return toQ(project_.name);
}

void AppController::newProject() {
    closeLibrary();
    jobs_->cancelAll();
    ++projectGen_; // results of jobs started for the previous project are outdated from here on
    restoreProjectSettingDefaults();
    project_ = fk::newProject(toStd(tr("Untitled")));
    project_.settings.expectedCount = settings_.value("expectedCount").toInt();
    project_.settings.autoCount = settings_.value("autoCount").toBool();
    project_.settings.safetyMarginPx = settings_.value("safetyMargin").toDouble();
    syncOutputSettings();
    if (recoveryTimer_) recoveryTimer_->stop();
    projectPath_.clear();
    dirty_ = readOnly_ = false;
    resetProjectRuntime();
    for (const auto& e : cache_.entries())
        if (e.key != "canvas") cache_.erase(e.key);
    rebuildModels();
    Q_EMIT projectChanged();
    Q_EMIT settingsChanged();
    Q_EMIT selectionChanged();
    Q_EMIT currentChanged();
    Q_EMIT scanImageChanged(QString()); // the canvas drops the previous project's scan
}

void AppController::resetProjectRuntime() {
    curScan_.clear();
    curItem_.clear();
    selection_.clear();
    scanSelection_.clear();
    rt_.clear();
    undo_.clear();
    scanUndo_.clear(); // M7: a reopened project's Undo turned its scan back to a rotation of the old session
    libraryUndo_.clear();
    libraryRedo_.clear();
    edgeChange_.clear();
    masksUsed_.clear();
    maskEditStart_.clear();
    detected_.clear();
    compositePreviews_.clear();
    previewGen_.clear();
    previewJob_.clear();
    previewPending_.clear();
    relinkChecks_.clear();
    pendingAlignments_.clear();
    knownIcc_.clear();
    recoveryWritten_.clear(); // the previous document's snapshot stays for the next session (a crash)
    openJobs_.clear();
    detectJobs_.clear();
    detectRuns_.clear();
    detailJobs_.clear();
    compositeInputs_.clear();
    diskThumbs_.clear();
    diskThumbsIndexed_ = false;
    pendingThumbRequests_.clear();
    diskThumbFiles_.clear();
}

bool AppController::openProject(const QVariant& url) {
    const QString path = localPath(url);
    // UX-05: a library folder, or a file inside one, opens the library (its lock, backups and manifest) —
    // never its catalog as a loose project
    const QFileInfo fi(path);
    if (fi.isDir() && fk::isLibraryFolder(toPath(path))) return openLibrary(url);
    if (!fi.isDir() && fk::isLibraryFolder(toPath(fi.absolutePath())) &&
        (fi.fileName() == QLatin1String("catalog.fkproj") || fi.fileName() == QLatin1String("library.json")))
        return openLibrary(fi.absolutePath());
    fk::OpenMode mode = fk::OpenMode::read_write;
    auto p = fk::loadProject(toPath(path), &mode);
    if (!p) {
        notify(tr("Cannot open the project: %1").arg(errText(p.error())), QStringLiteral("error"));
        // FK-008: a damaged file whose backup is intact → offer to restore it (the damaged file is kept)
        if (p.error().code == fk::Errc::parse_error)
            if (auto bak = fk::usableBackup(toPath(path))) {
                const QFileInfo bi(toQ(fk::pathToUtf8(*bak)));
                Q_EMIT backupAvailable(path, bi.fileName(),
                                       QLocale().toString(bi.lastModified(), QLocale::ShortFormat));
            }
        return false;
    }
    // audit L5: a library's history entry (backups/…) is never edited in place — saving it there would let
    // the backup rotation delete the work later
    const QFileInfo parent(fi.absolutePath());
    const bool historyEntry =
        parent.fileName() == QLatin1String("backups") && fk::isLibraryFolder(toPath(parent.absolutePath()));
    adoptProject(std::move(*p), path, mode == fk::OpenMode::read_only || historyEntry, false);
    if (historyEntry)
        notify(tr("This is an earlier state from a library's history; it is opened read-only. Use Save As to "
                  "keep it as a project file."),
               QStringLiteral("warning"));
    else if (readOnly_)
        notify(tr("This project was saved by a newer version and is opened read-only."),
               QStringLiteral("warning"));
    else if (fk::compareVersions(project_.savedBy, fk::productVersion()) > 0)
        // FK-014: a later version saved it (the user went back to this version): what this version does not
        // know is kept in the file unchanged (docs/project-format.md §Compatibility)
        notify(
            tr("This project was last saved by FrameKeeper %1, a later version. What this version does not "
               "know is kept unchanged when you save.")
                .arg(toQ(project_.savedBy)),
            QStringLiteral("info"));
    QStringList recent = settings_.value("recentProjects").toStringList();
    recent.removeAll(path);
    recent.prepend(path);
    while (recent.size() > 8)
        recent.removeLast();
    setSetting(QStringLiteral("recentProjects"), recent);
    // unsaved work of this project from a crash or a forced quit
    if (QFileInfo::exists(recoveryFileFor(recoveryKey())))
        notify(tr("Unsaved changes of this project from an earlier session can be recovered: File ▸ Recover "
                  "Unsaved Work…"),
               QStringLiteral("warning"));
    return true;
}

void AppController::adoptProject(fk::Project p, const QString& path, bool readOnly, bool dirty, bool lazy) {
    newProject();
    project_ = std::move(p);
    projectPath_ = path;
    readOnly_ = readOnly;
    const auto& ps = project_.settings;
    settings_["expectedCount"] = ps.expectedCount;
    settings_["autoCount"] = ps.autoCount;
    settings_["safetyMargin"] = ps.safetyMarginPx;
    if (!ps.exportFolder.empty()) settings_["exportFolder"] = toQ(ps.exportFolder);
    settings_["exportFormat"] = toQ(ps.exportFormat);
    settings_["exportBits"] = ps.exportBits;
    settings_["exportCompression"] = toQ(ps.exportCompression);
    // F12 (U066): "keep" was the default before the working color space existed and meant the same thing
    settings_["colorPolicy"] = ps.colorPolicy == "keep" ? QStringLiteral("working") : toQ(ps.colorPolicy);
    settings_["privacy"] = toQ(ps.privacy);
    // FK-008: the project's output parameters (projects of earlier versions keep the current ones)
    if (!ps.outputJson.empty()) {
        const QJsonObject o = QJsonDocument::fromJson(QByteArray::fromStdString(ps.outputJson)).object();
        for (auto it = o.begin(); it != o.end(); ++it)
            if (kOutputKeys.contains(it.key())) settings_[it.key()] = it.value().toVariant();
    } else {
        syncOutputSettings();
    }
    for (const auto& s : project_.scans) {
        ScanRuntime& r = rt_[s.scanId];
        r.state = s.missing   ? QStringLiteral("missing")
                  : s.changed ? QStringLiteral("changed")
                              : QStringLiteral("pending");
        if (s.changed) r.error = scanChangeText(s.changeReason);
        for (const auto& it : s.items) {
            // U040 (ST-U040-1): what detection found, as saved; a project of an older version kept only the
            // current boundaries, which are the detected ones only while neither was edited by hand
            if (it.detectedOuter && it.detectedInner)
                detected_[it.itemId] = {*it.detectedOuter, *it.detectedInner};
            else if (it.outerSource != fk::BoundarySource::manual &&
                     it.innerSource != fk::BoundarySource::manual)
                detected_[it.itemId] = {it.outer, it.inner};
        }
    }
    dirty_ = dirty;
    rebuildModels();
    Q_EMIT projectChanged();
    Q_EMIT settingsChanged();
    // U020 (FK-005): a library decodes a scan only when it is shown; its thumbnails come from the library's
    // cache. Audit-perf #3: a project too — the scan on screen is opened first, the others when a list shows
    // them (libraryRequestThumb, low priority), never all queued at once
    (void)lazy;
    if (!project_.scans.empty()) selectScan(toQ(project_.scans.front().scanId));
    if (dirty_) recoveryTimer_->start();
}

QVariantMap AppController::replaceInfo() const {
    return {{"unsaved", dirty_ && !project_.scans.empty()}, {"jobs", jobs_->activeCount()}};
}

bool AppController::restoreBackup(const QVariant& url) {
    const QString path = localPath(url);
    if (QFileInfo(path).isDir()) {
        // UX-05 (RFC-0018 §4): a library's damaged catalog — .bak first, then the newest backups/ entry
        const auto candidates = fk::libraryRestoreCandidates(toPath(path));
        if (candidates.empty()) {
            notify(tr("No usable backup of this library was found."), QStringLiteral("error"));
            return false;
        }
        const fk::LibraryLock l = fk::readLibraryLock(toPath(path), lockOwner_);
        if (l.present && !l.ours && !l.stale) {
            notify(tr("This library is open in FrameKeeper on %1; restore it there.")
                       .arg(toQ(l.owner.host.empty() ? std::string("?") : l.owner.host)),
                   QStringLiteral("error"));
            return false;
        }
        auto aside = fk::restoreLibraryCatalog(toPath(path), candidates.front());
        if (!aside) {
            notify(errText(aside.error()), QStringLiteral("error"));
            return false;
        }
        if (!openLibraryAt(path)) return false;
        notify(tr("Backup restored from %1. The damaged catalog was kept as %2.")
                   .arg(toQ(fk::pathToUtf8(candidates.front().filename())))
                   .arg(QFileInfo(toQ(fk::pathToUtf8(*aside))).fileName()),
               QStringLiteral("warning"));
        return true;
    }
    const auto bak = fk::usableBackup(toPath(path));
    if (!bak) {
        notify(tr("No usable backup of this project was found."), QStringLiteral("error"));
        return false;
    }
    fk::OpenMode mode = fk::OpenMode::read_write;
    auto p = fk::loadProject(*bak, &mode);
    if (!p) {
        notify(tr("Cannot open the backup: %1").arg(errText(p.error())), QStringLiteral("error"));
        return false;
    }
    auto aside = fk::setAsideDamaged(toPath(path));
    if (!aside) {
        notify(errText(aside.error()), QStringLiteral("error"));
        return false;
    }
    // audit L7: a backup written by a newer major schema opens read-only, like the project itself would
    const bool newer = mode == fk::OpenMode::read_only;
    adoptProject(std::move(*p), path, newer, !newer);
    if (newer)
        notify(tr("This project was saved by a newer version and is opened read-only."),
               QStringLiteral("warning"));
    notify(tr("Backup restored. The damaged file was kept as %1. Save to write the project again.")
               .arg(QFileInfo(toQ(fk::pathToUtf8(*aside))).fileName()),
           QStringLiteral("warning"));
    return true;
}

// ---- recovery snapshots (FK-008, RFC-0017: never written into the project file) ----

QString AppController::recoveryDir() const {
    const QByteArray dir = qgetenv("FK_SETTINGS_DIR");
    const QString base = dir.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                                       : QString::fromLocal8Bit(dir);
    return QDir(base).filePath(QStringLiteral("recovery"));
}

QString AppController::recoveryFileFor(const std::string& key) const {
    return QDir(recoveryDir()).filePath(toQ(key) + QStringLiteral(".fkrecovery"));
}

QString AppController::currentRecoveryFile() const {
    return recoveryWritten_.isEmpty() ? recoveryFileFor(recoveryKey()) : recoveryWritten_;
}

namespace {
/// The document's path as one string per file: canonical (links resolved), and folded where the file system
/// usually ignores case. Empty for an untitled project.
QString canonicalDocumentPath(const QString& path) {
    if (path.isEmpty()) return {};
    const QFileInfo fi(path);
    QString c = fi.canonicalFilePath();
    if (c.isEmpty()) c = QDir::cleanPath(fi.absoluteFilePath());
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    c = c.toLower();
#endif
    return c;
}
std::string recoveryKeyFor(const std::string& id, const QString& documentPath) {
    const QString c = canonicalDocumentPath(documentPath);
    if (c.isEmpty()) return id;
    const QByteArray h = QCryptographicHash::hash(c.toUtf8(), QCryptographicHash::Sha256).toHex().left(16);
    return id + "." + h.toStdString();
}
} // namespace

void AppController::migrateRecoverySnapshots() {
    for (const QFileInfo& fi :
         QDir(recoveryDir()).entryInfoList({QStringLiteral("*.fkrecovery")}, QDir::Files)) {
        const QString stem = fi.completeBaseName();
        if (stem.contains(QLatin1Char('.'))) continue; // already keyed by id and path
        QFile f(fi.absoluteFilePath());
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        f.close();
        if (o.value("schema").toString() != QLatin1String("fk.recovery/1")) continue;
        const QString lib = o.value("libraryFolder").toString();
        const std::string key =
            recoveryKeyFor(toStd(stem), lib.isEmpty() ? o.value("projectPath").toString() : lib);
        if (key == toStd(stem)) continue; // untitled: the id is its key
        const QString target = recoveryFileFor(key);
        if (!QFileInfo::exists(target)) QFile::rename(fi.absoluteFilePath(), target);
    }
}

bool AppController::writeRecoveryFile(RecoveryWriter& w, quint64 seq, const QString& dir, const QString& file,
                                      const std::string& text) {
    std::lock_guard<std::mutex> lk(w.m);
    if (seq <= w.discarded || seq < w.written) return false;
    QDir().mkpath(dir);
    const auto st = fk::writeFileAtomic(toPath(file), text, false);
    if (!st.ok()) {
        qWarning("recovery snapshot not written: %s", st.error().message.c_str());
        return false;
    }
    w.written = seq;
    return true;
}

std::string AppController::recoveryText(const QString& projectPath, const QString& libraryFolder,
                                        const QString& writer, const std::string& name,
                                        const std::string& projectJson) {
    QJsonObject o;
    o["schema"] = QStringLiteral("fk.recovery/1");
    if (!writer.isEmpty()) o["writer"] = writer;
    o["projectPath"] = projectPath;
    if (!libraryFolder.isEmpty()) o["libraryFolder"] = libraryFolder; // recovered into the same library
    o["name"] = toQ(name);
    o["savedAt"] = toQ(fk::isoDateTimeNowUtc());
    // the project's own JSON goes in as it is: parsing and writing it again cost as much as making it
    std::string text = QJsonDocument(o).toJson(QJsonDocument::Compact).toStdString();
    text.pop_back(); // '}'
    text += ",\"project\":";
    text += projectJson;
    text += '}';
    return text;
}

QString AppController::recoveryWriterName() {
    if (!recoveryLive_) {
        QDir().mkpath(recoveryDir());
        const QString name = QUuid::createUuid().toString(QUuid::WithoutBraces) + QStringLiteral(".live");
        auto lock = std::make_unique<QLockFile>(QDir(recoveryDir()).filePath(name));
        lock->setStaleLockTime(0); // stale only when its process is gone
        if (!lock->tryLock(0)) return {};
        recoveryLive_ = std::move(lock);
        recoveryLiveName_ = name;
    }
    return recoveryLiveName_;
}

bool AppController::writerStillRuns(const QString& writer) const {
    if (writer.isEmpty() || writer == recoveryLiveName_) return false;
    const QString path = QDir(recoveryDir()).filePath(QFileInfo(writer).fileName());
    if (!QFileInfo::exists(path)) return false;
    QLockFile lock(path);
    lock.setStaleLockTime(0);
    return !lock.tryLock(0); // a lock left by a crash is taken here and removed
}

void AppController::recoveryWritten(const QString& file) {
    // the document's key changed (Save As, first save): the earlier snapshot of this work is replaced
    if (!recoveryWritten_.isEmpty() && recoveryWritten_ != file) QFile::remove(recoveryWritten_);
    recoveryWritten_ = file;
}

void AppController::writeRecovery() {
    if (!dirty_ || project_.scans.empty() || readOnly_) return;
    const quint64 seq = ++recoverySeq_;
    const QString file = recoveryFileFor(recoveryKey());
    if (writeRecoveryFile(*recoveryWriter_, seq, recoveryDir(), file,
                          recoveryText(projectPath_, isLibrary() ? libraryFolder_ : QString(),
                                       recoveryWriterName(), project_.name, fk::projectToJson(project_))))
        recoveryWritten(file);
}

void AppController::writeRecoveryInBackground() {
    if (!dirty_ || project_.scans.empty() || readOnly_) return;
    const quint64 seq = ++recoverySeq_;
    const QString file = recoveryFileFor(recoveryKey()), dir = recoveryDir();
    const QString path = projectPath_, library = isLibrary() ? libraryFolder_ : QString();
    const QString writerName = recoveryWriterName();
    // a copy of the project: the UI keeps editing while it is written
    auto copy = std::make_shared<const fk::Project>(project_);
    auto writer = recoveryWriter_;
    auto ok = std::make_shared<bool>(false);
    const JobSnapshot snap = snapshotFor({}, {});
    jobs_->start(
        Lane::io, QString(),
        [copy, writer, ok, seq, file, dir, path, library, writerName](JobContext&) {
            *ok = writeRecoveryFile(
                *writer, seq, dir, file,
                recoveryText(path, library, writerName, copy->name, fk::projectToJson(*copy)));
        },
        [this, ok, seq, file, snap](const JobOutcome&) -> JobDone {
            if (!*ok || !sameProject(snap)) return JobApply::outdated;
            {
                std::lock_guard<std::mutex> lk(recoveryWriter_->m);
                if (seq <= recoveryWriter_->discarded) return JobApply::outdated;
            }
            recoveryWritten(file);
            return JobApply::applied;
        });
}

void AppController::discardCurrentRecovery() {
    if (recoveryTimer_) recoveryTimer_->stop();
    // a snapshot being written now ends first; those not written yet never will be
    std::lock_guard<std::mutex> lk(recoveryWriter_->m);
    recoveryWriter_->discarded = recoverySeq_;
    QFile::remove(recoveryFileFor(recoveryKey()));
    if (!recoveryWritten_.isEmpty()) QFile::remove(recoveryWritten_);
    recoveryWritten_.clear();
}

QVariantList AppController::recoverySnapshots() const {
    QVariantList out;
    const QString own = QFileInfo(recoveryFileFor(recoveryKey())).fileName();
    for (const QFileInfo& fi :
         QDir(recoveryDir()).entryInfoList({QStringLiteral("*.fkrecovery")}, QDir::Files, QDir::Time)) {
        QFile f(fi.absoluteFilePath());
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        if (o.value("schema").toString() != QLatin1String("fk.recovery/1")) continue;
        // the open project's own snapshot is not "earlier" work
        if (dirty_ && (fi.fileName() == own || fi.absoluteFilePath() == recoveryWritten_)) continue;
        // nor is what another running FrameKeeper has open
        if (writerStillRuns(o.value("writer").toString())) continue;
        out << QVariantMap{{"file", fi.absoluteFilePath()},
                           {"name", o.value("name").toString()},
                           {"projectPath", o.value("projectPath").toString()},
                           {"savedAt", QLocale().toString(fi.lastModified(), QLocale::ShortFormat)}};
    }
    return out;
}

bool AppController::recoverSnapshot(const QString& file) {
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    const QByteArray pj = QJsonDocument(o.value("project").toObject()).toJson(QJsonDocument::Compact);
    auto p = fk::projectFromJson(pj.toStdString());
    if (!p) {
        notify(tr("The recovery snapshot cannot be read: %1").arg(errText(p.error())),
               QStringLiteral("error"));
        return false;
    }
    const QString path = o.value("projectPath").toString();
    if (const QString lib = o.value("libraryFolder").toString(); !lib.isEmpty()) {
        // UX-05: unsaved work of a library goes back into that library (its lock, its catalog), unsaved
        fk::resolveScanPaths(*p, toPath(lib));
        if (!openLibraryAt(lib, std::move(*p))) return false;
        recoveryWritten_ = file; // replaced by the next snapshot, removed when saved or discarded
        notify(tr("Unsaved work recovered. Save the library to keep it."), QStringLiteral("warning"));
        return true;
    }
    fk::resolveScanPaths(
        *p, toPath(path.isEmpty() ? QFileInfo(file).absolutePath() : QFileInfo(path).absolutePath()));
    adoptProject(std::move(*p), path, false, true);
    recoveryWritten_ = file; // replaced by the next snapshot, removed when saved or discarded
    notify(tr("Unsaved work recovered. Save the project to keep it."), QStringLiteral("warning"));
    return true;
}

void AppController::discardSnapshot(const QString& file) {
    if (QFileInfo(file).absolutePath() == QFileInfo(recoveryDir() + QStringLiteral("/x")).absolutePath())
        QFile::remove(file);
}

bool AppController::saveProject() {
    if (isLibrary()) {
        if (lockHeld_) refreshLibraryLock(); // taken over meanwhile → read-only below
        if (readOnly_) {
            notify(tr("This library is read-only: it’s open in another FrameKeeper or was saved by a newer "
                      "version. To keep your changes, use Save As."),
                   QStringLiteral("warning"));
            return false;
        }
        fk::Library lib{toPath(libraryFolder_), library_, project_};
        const auto st = fk::saveLibrary(lib);
        if (!st.ok()) {
            notify(tr("Saving failed: %1").arg(errText(st.error())), QStringLiteral("error"));
            return false;
        }
        library_ = lib.manifest;
        dirty_ = false;
        discardCurrentRecovery();
        writeLibraryCover();
        Q_EMIT projectChanged();
        notifyLibrariesChanged();
        return true;
    }
    if (projectPath_.isEmpty()) return false; // QML asks for a path first
    if (readOnly_) {
        notify(tr("Read-only project: use Save As to keep a copy."), QStringLiteral("warning"));
        return false;
    }
    const auto st = fk::saveProject(project_, toPath(projectPath_));
    if (!st.ok()) {
        notify(tr("Saving failed: %1").arg(errText(st.error())), QStringLiteral("error"));
        return false;
    }
    dirty_ = false;
    discardCurrentRecovery(); // saved: the snapshot is no longer needed
    Q_EMIT projectChanged();
    return true;
}

bool AppController::saveProjectAs(const QVariant& url) {
    QString path = localPath(url);
    const QString ext = QStringLiteral(".") + QString::fromLatin1(fk::product::kProjectExt);
    if (!path.endsWith(ext)) path += ext;
    if (isLibrary()) {
        // UX-05: a copy of the library's content as a project file, which becomes the open document; the
        // library keeps its last saved state
        const auto st = fk::saveProject(project_, toPath(path));
        if (!st.ok()) {
            notify(tr("Saving failed: %1").arg(errText(st.error())), QStringLiteral("error"));
            return false;
        }
        discardCurrentRecovery();
        closeLibrary();
        projectPath_ = path;
        readOnly_ = false;
        dirty_ = false;
        notify(tr("Saved as a project file; the library keeps its last saved state."),
               QStringLiteral("info"));
        Q_EMIT projectChanged();
        return true;
    }
    // FK-001: a failed save keeps the project as it was (path, name, read-only state, unsaved changes)
    const QString oldPath = projectPath_;
    const std::string oldName = project_.name;
    const bool oldReadOnly = readOnly_;
    if (project_.name == toStd(tr("Untitled"))) project_.name = toStd(QFileInfo(path).completeBaseName());
    projectPath_ = path;
    readOnly_ = false;
    if (saveProject()) return true;
    projectPath_ = oldPath;
    project_.name = oldName;
    readOnly_ = oldReadOnly;
    Q_EMIT projectChanged();
    return false;
}

// ---- libraries (UX-05, U018, RFC-0018) -----------------------------------------------------------------

void AppController::closeLibrary() {
    if (lockHeld_ && !libraryFolder_.isEmpty()) fk::releaseLibraryLock(toPath(libraryFolder_), lockOwner_);
    const bool was = !libraryFolder_.isEmpty();
    setLockHeld(false);
    libraryFolder_.clear();
    library_ = {};
    staleLock_ = {};
    if (was) notifyLibrariesChanged();
}

std::string AppController::recoveryKey() const {
    if (isLibrary() && !library_.libraryId.empty()) return recoveryKeyFor(library_.libraryId, libraryFolder_);
    return recoveryKeyFor(project_.projectId, projectPath_);
}

QString AppController::defaultLibraryParent() const {
    // D3/Q4: the system's Documents folder, never a hard-coded path (made when a fresh account has none yet)
    const QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (!docs.isEmpty() && !QFileInfo(docs).isDir()) QDir().mkpath(docs);
    return docs;
}

QVariantMap AppController::libraryTarget(const QVariant& parentUrl, const QString& name) const {
    const QString parent = localPath(parentUrl);
    const QString folderName = toQ(fk::libraryFolderName(toStd(name.trimmed())));
    const QString folder = QDir(parent).filePath(folderName);
    return {{"folder", folder},
            {"folderName", folderName},
            {"parentExists", QFileInfo(parent).isDir()},
            {"free", QFileInfo(parent).isDir() && !QFileInfo::exists(folder)}};
}

bool AppController::newLibrary(const QVariant& parentUrl, const QString& name) {
    const QString parent = localPath(parentUrl);
    auto lib = fk::createLibrary(toPath(parent), toStd(name.trimmed()));
    if (!lib) {
        notify(tr("Cannot create the library: %1").arg(errText(lib.error())), QStringLiteral("error"));
        return false;
    }
    return openLibraryAt(toQ(fk::pathToUtf8(lib->folder)));
}

bool AppController::openLibrary(const QVariant& folderUrl) {
    return openLibraryAt(localPath(folderUrl));
}

bool AppController::openLibraryAt(const QString& folderIn, std::optional<fk::Project> content) {
    const QString folder = QDir::cleanPath(QFileInfo(folderIn).absoluteFilePath());
    fk::LibraryOpenInfo info;
    auto lib = fk::openLibrary(toPath(folder), &info);
    if (!lib) {
        notify(tr("Cannot open the library: %1").arg(errText(lib.error())), QStringLiteral("error"));
        // FK-008 for libraries: a damaged catalog with a readable copy → offer to restore it (kept aside)
        if (lib.error().code == fk::Errc::parse_error) {
            const auto c = fk::libraryRestoreCandidates(toPath(folder));
            if (!c.empty()) {
                const QFileInfo bi(toQ(fk::pathToUtf8(c.front())));
                Q_EMIT backupAvailable(folder, bi.fileName(),
                                       QLocale().toString(bi.lastModified(), QLocale::ShortFormat));
            }
        }
        return false;
    }
    const bool recovered = content.has_value();
    fk::Project p = recovered ? std::move(*content) : std::move(lib->catalog);
    p.name = lib->manifest.name; // the window shows the library's name
    // Qt's form of the path ('/' on every system), like every other path the app shows or compares; lists
    // that ask for thumbnails meanwhile wait for the listing of the library's cache (indexDiskThumbs)
    openingLibrary_ = true;
    adoptProject(std::move(p), QDir(folder).filePath(QStringLiteral("catalog.fkproj")), false, recovered,
                 true);
    openingLibrary_ = false;
    // adoptProject released the previous library (newProject); from here on this one is open
    libraryFolder_ = folder;
    library_ = lib->manifest;
    loadLibraryView();
    indexDiskThumbs(); // audit-perf #5: listed on the io lane, read when shown (never all decoded here)
    bool readOnly = info.mode == fk::OpenMode::read_only;
    if (readOnly) {
        notify(tr("This library was saved by a later version of FrameKeeper and is opened read-only."),
               QStringLiteral("warning"));
    } else {
        auto a = fk::acquireLibraryLock(toPath(folder), lockOwner_);
        const fk::LibraryLock& l = a ? a->lock : fk::LibraryLock{};
        const QString host = toQ(l.owner.host.empty() ? std::string("?") : l.owner.host);
        const QString user = toQ(l.owner.user.empty() ? std::string("?") : l.owner.user);
        const qint64 beat = fk::isoUtcToEpoch(l.heartbeatAt);
        const QString seen = beat < 0 ? tr("unknown")
                                      : QLocale().toString(QDateTime::fromSecsSinceEpoch(beat).toLocalTime(),
                                                           QLocale::ShortFormat);
        if (!a) {
            readOnly = true;
            notify(tr("The library folder cannot be written; the library is opened read-only (%1).")
                       .arg(errText(a.error())),
                   QStringLiteral("warning"));
        } else if (a->state == fk::LockState::acquired) {
            setLockHeld(true);
            // U019: the home page shows when each library was last opened
            if (fk::touchLibraryOpened(toPath(folder)).ok()) library_.openedAt = fk::isoDateTimeNowUtc();
        } else if (a->state == fk::LockState::held) {
            readOnly = true;
            notify(l.readable
                       ? tr("This library is open in FrameKeeper on %1 (user %2, last active %3). It is "
                            "opened read-only here.")
                             .arg(host, user, seen)
                       : tr("This library is being opened by another FrameKeeper right now. It is opened "
                            "read-only here."),
                   QStringLiteral("warning"));
        } else if (l.readable && l.ended && !l.owner.user.empty() && l.owner.user == lockOwner_.user &&
                   takeOverEndedLock(folder, l)) {
            // M-6: our own FrameKeeper on this computer ended without closing the library (a crash, a
            // restart): nobody can be writing it, so there is nothing to ask
        } else {
            readOnly = true;
            staleLock_ = l;
            Q_EMIT libraryLockStale(l.readable ? host : tr("unknown"), l.readable ? user : tr("unknown"),
                                    seen);
        }
    }
    readOnly_ = readOnly;
    if (info.manifestSource == "backup")
        notify(tr("The library's settings file was damaged; its backup was used."),
               QStringLiteral("warning"));
    else if (info.manifestSource == "catalog")
        notify(
            tr("The library's settings file was damaged and was rebuilt from the catalog: the cover and the "
               "folder list start again."),
            QStringLiteral("warning"));
    QStringList recent = settings_.value("recentLibraries").toStringList();
    recent.removeAll(folder);
    recent.prepend(folder);
    while (recent.size() > 8)
        recent.removeLast();
    setSetting(QStringLiteral("recentLibraries"), recent);
    if (!recovered && QFileInfo::exists(recoveryFileFor(recoveryKey())))
        notify(tr("Unsaved changes of this library from an earlier session can be recovered: File ▸ Recover "
                  "Unsaved Work…"),
               QStringLiteral("warning"));
    Q_EMIT projectChanged();
    notifyLibrariesChanged();
    return true;
}

void AppController::setLockHeld(bool held) {
    lockHeld_ = held;
    if (lockTimer_) {
        if (held)
            lockTimer_->start();
        else
            lockTimer_->stop();
    }
    holdLibraryActivity(held); // A-L-L13: no App Nap while the heartbeat must keep the lock fresh
}

void AppController::refreshLibraryLock() {
    if (!lockHeld_ || libraryFolder_.isEmpty()) return;
    const auto st = fk::refreshLibraryLock(toPath(libraryFolder_), lockOwner_);
    if (st.ok()) return;
    if (st.error().code == fk::Errc::conflict) {
        // another instance took the library over (it asked its user): stop writing it
        setLockHeld(false);
        readOnly_ = true;
        notify(tr("Another FrameKeeper took over this library; it is read-only here now. Use Save As to keep "
                  "unsaved changes as a project file."),
               QStringLiteral("error"));
        Q_EMIT projectChanged();
        return;
    }
    qWarning("library lock not renewed: %s", st.error().message.c_str()); // tried again next time
}

bool AppController::takeOverEndedLock(const QString& folder, const fk::LibraryLock& seen) {
    auto a = fk::takeOverLibraryLock(toPath(folder), lockOwner_, seen);
    if (!a || a->state != fk::LockState::acquired) return false;
    setLockHeld(true);
    if (fk::touchLibraryOpened(toPath(folder)).ok()) library_.openedAt = fk::isoDateTimeNowUtc();
    notify(tr("FrameKeeper did not close this library the last time; it is open for writing again."),
           QStringLiteral("info"));
    return true;
}

bool AppController::takeOverLibrary() {
    if (!isLibrary() || !staleLock_.present) return false;
    auto a = fk::takeOverLibraryLock(toPath(libraryFolder_), lockOwner_, staleLock_);
    if (!a) {
        notify(errText(a.error()), QStringLiteral("error"));
        return false;
    }
    if (a->state != fk::LockState::acquired) {
        staleLock_ = a->state == fk::LockState::stale ? a->lock : fk::LibraryLock{};
        notify(tr("The library's lock changed while you were asked; it stays read-only. Open it again to "
                  "decide anew."),
               QStringLiteral("warning"));
        return false;
    }
    staleLock_ = {};
    setLockHeld(true);
    readOnly_ = false;
    notify(tr("You can now edit this library here."), QStringLiteral("info"));
    Q_EMIT projectChanged();
    return true;
}

QVariantMap AppController::checkProjectImport(const QVariant& projectUrl, const QVariant& parentUrl,
                                              const QString& name) const {
    auto c = fk::checkProjectMigration(toPath(localPath(projectUrl)), toPath(localPath(parentUrl)),
                                       toStd(name.trimmed()));
    if (!c) return {{"ok", false}, {"error", errText(c.error())}, {"code", fk::errcName(c.error().code)}};
    return {{"ok", true},
            {"scans", c->scans},
            {"prints", c->prints},
            {"missingScans", c->missingScans},
            {"exportRecords", c->exportRecords},
            {"destination", toQ(fk::pathToUtf8(c->destination))}};
}

bool AppController::importProjectAsLibrary(const QVariant& projectUrl, const QVariant& parentUrl,
                                           const QString& name) {
    auto lib = fk::migrateProjectToLibrary(toPath(localPath(projectUrl)), toPath(localPath(parentUrl)),
                                           toStd(name.trimmed()));
    if (!lib) {
        notify(tr("The project was not imported (nothing was written): %1").arg(errText(lib.error())),
               QStringLiteral("error"));
        return false;
    }
    if (!openLibraryAt(toQ(fk::pathToUtf8(lib->folder)))) return false;
    notify(tr("Imported into the library \"%1\". The project file was not changed and can still be opened.")
               .arg(toQ(library_.name)),
           QStringLiteral("info"));
    return true;
}

namespace {
fk::LibraryMeta* metaOf(fk::Project& p, const std::string& id) {
    for (auto& s : p.scans) {
        if (s.scanId == id) return &s.library;
        for (auto& it : s.items)
            if (it.itemId == id) return &it.library;
    }
    return nullptr;
}
} // namespace

namespace {
/// `values` (setLibraryMeta's keys) over `cur`; false when a value is not allowed.
bool mergeLibraryMeta(const fk::LibraryMeta& cur, const QVariantMap& values, fk::LibraryMeta& next) {
    next = cur;
    static const QStringList picks{QStringLiteral("none"), QStringLiteral("picked"),
                                   QStringLiteral("rejected")};
    static const QStringList colors{QStringLiteral("none"),   QStringLiteral("red"),
                                    QStringLiteral("yellow"), QStringLiteral("green"),
                                    QStringLiteral("blue"),   QStringLiteral("purple")};
    if (values.contains("rating")) {
        bool ok = false;
        const int r = values.value("rating").toInt(&ok);
        if (!ok || r < 0 || r > 5) return false;
        next.rating = r;
    }
    if (values.contains("pick")) {
        if (!picks.contains(values.value("pick").toString())) return false;
        next.pick = toStd(values.value("pick").toString());
    }
    if (values.contains("colorLabel")) {
        if (!colors.contains(values.value("colorLabel").toString())) return false;
        next.colorLabel = toStd(values.value("colorLabel").toString());
    }
    if (values.contains("textLabels")) {
        next.textLabels.clear();
        for (const QString& t : values.value("textLabels").toStringList())
            if (!t.trimmed().isEmpty()) next.textLabels.push_back(toStd(t.trimmed()));
    }
    if (values.contains("manualOrder")) {
        bool ok = false;
        const qlonglong o = values.value("manualOrder").toLongLong(&ok);
        if (!ok || o < 0) return false;
        next.manualOrder = o;
    }
    return true;
}
} // namespace

bool AppController::setLibraryMeta(const QString& id, const QVariantMap& values) {
    if (readOnly_) return false;
    fk::LibraryMeta* m = metaOf(project_, toStd(id));
    if (!m) return false;
    fk::LibraryMeta next;
    if (!mergeLibraryMeta(*m, values, next)) return false;
    if (next == *m) return true;
    pushLibraryStep({{toStd(id), *m, next}});
    *m = next;
    touch(false);
    return true;
}

QVariantMap AppController::libraryMeta(const QString& id) const {
    fk::LibraryMeta* m = metaOf(const_cast<fk::Project&>(project_), toStd(id));
    if (!m) return {};
    QStringList labels;
    for (const auto& t : m->textLabels)
        labels << toQ(t);
    return {{"rating", m->rating},
            {"pick", toQ(m->pick)},
            {"colorLabel", toQ(m->colorLabel)},
            {"textLabels", labels},
            {"manualOrder", static_cast<qlonglong>(m->manualOrder)},
            {"addedAt", toQ(m->addedAt)},
            {"editedAt", toQ(m->editedAt)},
            {"editCount", m->editCount}};
}

QVariantMap AppController::libraryLockInfo() const {
    if (!isLibrary()) return {};
    const fk::LibraryLock l = fk::readLibraryLock(toPath(libraryFolder_), lockOwner_);
    return {{"present", l.present},      {"ours", l.ours},
            {"stale", l.stale},          {"host", toQ(l.owner.host)},
            {"user", toQ(l.owner.user)}, {"heartbeatAt", toQ(l.heartbeatAt)}};
}

void AppController::writeLibraryCover() {
    if (!isLibrary() || !lockHeld_ || readOnly_) return;
    // the chosen cover, else the first print that is not excluded
    std::string scanId, itemId;
    for (const auto& s : project_.scans)
        for (const auto& it : s.items)
            if (scanId.empty() && (library_.cover.empty() ? !it.excluded : it.itemId == library_.cover)) {
                scanId = s.scanId;
                itemId = it.itemId;
            }
    if (scanId.empty()) return;
    auto r = rt_.find(scanId);
    if (r == rt_.end()) return;
    auto t = r->second.itemThumbs.find(itemId);
    QImage cover = t == r->second.itemThumbs.end() ? QImage() : t->second;
    if (cover.isNull()) // audit-perf #5: cached thumbnails are no longer all held in memory
        if (auto e = diskThumbs_.find(QStringLiteral("item/") + toQ(itemId))) cover = QImage(e->file);
    if (cover.isNull()) return; // not shown yet: the next save writes it
    const QString dir = QDir(libraryFolder_).filePath(QStringLiteral("cache"));
    QDir().mkpath(dir);
    const QString tmp = QDir(dir).filePath(QStringLiteral("cover.jpg.tmp"));
    if (cover.save(tmp, "JPG", 88)) {
        QFile::remove(QDir(dir).filePath(QStringLiteral("cover.jpg")));
        QFile::rename(tmp, QDir(dir).filePath(QStringLiteral("cover.jpg")));
    }
}

void AppController::refreshHome() {
    writeLibraryCover();
    notifyLibrariesChanged();
}

void AppController::notifyLibrariesChanged() {
    // audit M11: what the cards read is dropped first — QML's bindings run before any slot connected to the
    // signal, so a slot could not clear it in time
    cardDisk_.clear();
    Q_EMIT librariesChanged();
}

const AppController::LibraryCardDisk& AppController::libraryCardDisk(const QString& folder) const {
    if (auto f = cardDisk_.find(folder); f != cardDisk_.end()) return f->second;
    // audit M11: read once per refresh (librariesChanged), not once for each of the QML bindings that
    // evaluate it then; forgotten when control returns to the event loop, so a later look reads afresh
    if (cardDisk_.empty())
        QTimer::singleShot(0, const_cast<AppController*>(this), [this] { cardDisk_.clear(); });
    ++cardDiskReads_;
    LibraryCardDisk d;
    const auto path = toPath(folder);
    d.exists = QFileInfo(folder).isDir();
    if (d.exists)
        if (auto m = fk::readLibraryManifest(path)) d.manifest = std::move(*m);
    const QString coverFile = QDir(folder).filePath(QStringLiteral("cache/cover.jpg"));
    const QFileInfo cover(coverFile);
    if (d.exists && cover.exists())
        d.cover = QUrl::fromLocalFile(coverFile).toString() + QStringLiteral("?") +
                  QString::number(cover.lastModified().toMSecsSinceEpoch());
    if (d.exists) {
        const fk::LibraryLock l = fk::readLibraryLock(path, lockOwner_);
        d.inUse = l.present && !l.ours && !l.stale;
    }
    return cardDisk_.emplace(folder, std::move(d)).first->second;
}

QString AppController::relativeTime(qint64 then, qint64 now) const {
    if (now < 0) now = QDateTime::currentSecsSinceEpoch();
    const qint64 s = std::max<qint64>(0, now - then);
    const qint64 minute = 60, hour = 60 * minute, day = 24 * hour;
    if (s < minute) return tr("just now");
    if (s < hour) return s < 2 * minute ? tr("1 minute ago") : tr("%1 minutes ago").arg(s / minute);
    if (s < day) return s < 2 * hour ? tr("1 hour ago") : tr("%1 hours ago").arg(s / hour);
    const qint64 days = s / day;
    if (days < 2) return tr("yesterday");
    if (days < 7) return tr("%1 days ago").arg(days);
    if (days < 30) return days < 14 ? tr("1 week ago") : tr("%1 weeks ago").arg(days / 7);
    if (days < 365) return days < 60 ? tr("1 month ago") : tr("%1 months ago").arg(days / 30);
    return days < 730 ? tr("1 year ago") : tr("%1 years ago").arg(days / 365);
}

QVariantList AppController::libraryCards() const {
    QVariantList out;
    auto when = [](const std::string& iso) {
        const qint64 t = fk::isoUtcToEpoch(iso);
        return t < 0
                   ? QString()
                   : QLocale().toString(QDateTime::fromSecsSinceEpoch(t).toLocalTime(), QLocale::ShortFormat);
    };
    // U036: the tooltip's full date, the meta line's relative time
    auto full = [](const std::string& iso) {
        const qint64 t = fk::isoUtcToEpoch(iso);
        if (t < 0) return QString();
        const QDateTime dt = QDateTime::fromSecsSinceEpoch(t).toLocalTime();
        const QLocale loc;
        return loc.toString(dt.date(), QLocale::LongFormat) + QStringLiteral(" ") +
               loc.toString(dt.time(), QLocale::ShortFormat);
    };
    auto ago = [this](const std::string& iso) {
        const qint64 t = fk::isoUtcToEpoch(iso);
        return t < 0 ? QString() : relativeTime(t);
    };
    for (const QString& folder : settings_.value("recentLibraries").toStringList()) {
        const LibraryCardDisk& d = libraryCardDisk(folder);
        const auto& m = d.manifest;
        QString name = m ? toQ(m->name) : QFileInfo(folder).completeBaseName();
        const bool current = folder == libraryFolder_;
        if (current) name = toQ(library_.name); // renamed or not saved yet
        out << QVariantMap{
            {"folder", folder},
            {"name", name},
            {"exists", d.exists},
            {"readable", m.has_value()},
            {"cover", d.cover},
            {"scans", current ? static_cast<int>(project_.scans.size()) : (m ? m->scanCount : -1)},
            {"prints", current ? counts().value("prints").toInt() : (m ? m->printCount : -1)},
            {"opened", m ? when(current ? library_.openedAt : m->openedAt) : QString()},
            {"modified", m ? when(current ? library_.modifiedAt : m->modifiedAt) : QString()},
            {"openedAgo", m ? ago(current ? library_.openedAt : m->openedAt) : QString()},
            {"openedFull", m ? full(current ? library_.openedAt : m->openedAt) : QString()},
            {"modifiedFull", m ? full(current ? library_.modifiedAt : m->modifiedAt) : QString()},
            {"current", current},
            {"inUse", d.inUse},
            {"readOnly", current && readOnly_}};
    }
    return out;
}

bool AppController::renameLibrary(const QVariant& folderUrl, const QString& nameIn) {
    const QString folder = QDir::cleanPath(QFileInfo(localPath(folderUrl)).absoluteFilePath());
    const QString name = nameIn.trimmed();
    if (name.isEmpty()) return false;
    if (folder == libraryFolder_ && readOnly_) {
        notify(tr("This library is read-only here; it cannot be renamed."), QStringLiteral("warning"));
        return false;
    }
    const auto st = fk::renameLibrary(toPath(folder), toStd(name), lockOwner_);
    if (!st.ok()) {
        notify(tr("The library was not renamed: %1").arg(errText(st.error())), QStringLiteral("error"));
        return false;
    }
    if (folder == libraryFolder_) {
        library_.name = toStd(name);
        project_.name = library_.name; // the window title; the catalog takes it at the next save
        Q_EMIT projectChanged();
    }
    notifyLibrariesChanged();
    return true;
}

void AppController::forgetLibrary(const QVariant& folderUrl) {
    const QString folder = QDir::cleanPath(QFileInfo(localPath(folderUrl)).absoluteFilePath());
    QStringList recent = settings_.value("recentLibraries").toStringList();
    recent.removeAll(folder);
    setSetting(QStringLiteral("recentLibraries"), recent);
    notifyLibrariesChanged();
}

// ---- the library workspace (U020) -------------------------------------------------------------------------

namespace {
const QVariantMap kLibraryViewDefaults{
    {"show", "prints"}, {"sort", "added"}, {"descending", false}, {"minRating", 0}, {"pick", "any"},
    {"color", "any"},   {"text", ""},      {"scanId", ""},        {"folder", ""},   {"mode", "grid"}};
} // namespace

QVariantMap AppController::libraryView() const {
    QVariantMap v = libraryView_.isEmpty() ? kLibraryViewDefaults : libraryView_;
    int prints = 0;
    for (const auto& s : project_.scans)
        prints += static_cast<int>(s.items.size());
    v["scans"] = static_cast<int>(project_.scans.size());
    v["prints"] = prints;
    v["shown"] = libraryGrid_ ? libraryGrid_->count() : 0;
    QString scanName;
    if (const fk::ScanRecord* s = findScan(toStd(v.value("scanId").toString())))
        scanName = QFileInfo(toQ(s->path)).fileName();
    v["scanName"] = scanName;
    return v;
}

void AppController::loadLibraryView() {
    libraryView_ = kLibraryViewDefaults;
    // the sort of each list is kept in library.json: {"prints": {"key", "descending"}, "scans": {…}}
    const QJsonObject sort = QJsonDocument::fromJson(QByteArray::fromStdString(library_.sortJson)).object();
    const QJsonObject prints = sort.value("prints").toObject();
    if (!prints.isEmpty()) {
        libraryView_["sort"] =
            toQ(fk::librarySortKeyName(fk::librarySortKeyFrom(toStd(prints.value("key").toString()))));
        libraryView_["descending"] = prints.value("descending").toBool();
    }
    Q_EMIT libraryViewChanged();
}

void AppController::setLibraryView(const QString& key, const QVariant& value) {
    if (libraryView_.isEmpty()) libraryView_ = kLibraryViewDefaults;
    if (!kLibraryViewDefaults.contains(key)) return;
    libraryView_[key] = value;
    const QString show = libraryView_.value("show").toString();
    if (key == QLatin1String("show")) {
        // each list has its own sort
        const QJsonObject sort =
            QJsonDocument::fromJson(QByteArray::fromStdString(library_.sortJson)).object();
        const QJsonObject mine = sort.value(value.toString()).toObject();
        libraryView_["sort"] =
            mine.isEmpty()
                ? QStringLiteral("added")
                : toQ(fk::librarySortKeyName(fk::librarySortKeyFrom(toStd(mine.value("key").toString()))));
        libraryView_["descending"] = mine.value("descending").toBool();
        if (value.toString() == QLatin1String("scans")) libraryView_["scanId"] = QString();
    }
    if (key == QLatin1String("sort") || key == QLatin1String("descending")) {
        QJsonObject sort = QJsonDocument::fromJson(QByteArray::fromStdString(library_.sortJson)).object();
        sort[show] = QJsonObject{{"key", libraryView_.value("sort").toString()},
                                 {"descending", libraryView_.value("descending").toBool()}};
        library_.sortJson = QJsonDocument(sort).toJson(QJsonDocument::Compact).toStdString();
        // a view setting, not an edit of the catalog: written at once when this instance writes the library
        if (isLibrary() && lockHeld_ && !readOnly_)
            fk::writeLibrarySort(toPath(libraryFolder_), library_.sortJson);
    }
    rebuildLibraryGrid();
    Q_EMIT libraryViewChanged();
}

QVariantList AppController::librarySortOptions() const {
    const QMap<QString, QString> text{{"capture_time", tr("Capture time")},
                                      {"added", tr("Added order")},
                                      {"edit_time", tr("Edit time")},
                                      {"edit_count", tr("Edit count")},
                                      {"rating", tr("Rating")},
                                      {"pick", tr("Pick")},
                                      {"text_label", tr("Text label")},
                                      {"color_label", tr("Color label")},
                                      {"file_name", tr("File name")},
                                      {"pixel_size", tr("Pixel size")},
                                      {"extension", tr("Extension")},
                                      {"file_type", tr("File type")},
                                      {"aspect_ratio", tr("Aspect ratio")},
                                      {"manual", tr("Manual order")}};
    QVariantList out;
    for (fk::LibrarySortKey k : fk::librarySortKeys()) {
        const QString key = toQ(fk::librarySortKeyName(k));
        out << QVariantMap{{"value", key}, {"text", text.value(key, key)}};
    }
    return out;
}

QVariantList AppController::libraryFolders() const {
    QStringList dirs;
    for (const auto& src : library_.sources)
        if (!dirs.contains(toQ(src.path))) dirs << toQ(src.path);
    for (const auto& s : project_.scans) {
        const QString d = QFileInfo(toQ(s.path)).absolutePath();
        if (!dirs.contains(d)) dirs << d;
    }
    QVariantList out;
    for (const QString& d : dirs) {
        int n = 0;
        for (const auto& s : project_.scans)
            if (QFileInfo(toQ(s.path)).absolutePath() == d) ++n;
        out << QVariantMap{
            {"path", d}, {"name", QFileInfo(d).fileName()}, {"scans", n}, {"exists", QFileInfo(d).isDir()}};
    }
    return out;
}

void AppController::rebuildLibraryGrid() {
    if (!libraryGrid_) return;
    if (!isLibrary()) {
        libraryGrid_->setRows({});
        return;
    }
    const QVariantMap v = libraryView_.isEmpty() ? kLibraryViewDefaults : libraryView_;
    const bool prints = v.value("show").toString() != QLatin1String("scans");
    const QString folder = v.value("folder").toString();
    auto entries =
        fk::libraryEntries(project_, prints, prints ? toStd(v.value("scanId").toString()) : std::string(),
                           folder.isEmpty() ? std::string() : fk::pathToUtf8(toPath(folder)));
    fk::LibraryFilter f;
    f.minRating = v.value("minRating").toInt();
    f.pick = toStd(v.value("pick").toString());
    f.colorLabel = toStd(v.value("color").toString());
    f.text = toStd(v.value("text").toString());
    std::vector<fk::LibraryEntry> shown;
    for (auto& e : entries)
        if (fk::matchesLibraryFilter(e, f)) shown.push_back(std::move(e));
    const auto order = fk::sortLibraryEntries(
        shown, fk::librarySortKeyFrom(toStd(v.value("sort").toString())), v.value("descending").toBool());
    // audit-perf #5: one pass builds the lookups (a scan or print by id), so the rows cost O(N), not O(N²)
    std::unordered_map<std::string, const fk::ScanRecord*> scanById;
    std::unordered_map<std::string, const fk::ItemRecord*> itemById;
    scanById.reserve(project_.scans.size());
    for (const auto& sc : project_.scans) {
        scanById.emplace(sc.scanId, &sc);
        for (const auto& it : sc.items)
            itemById.emplace(it.itemId, &it);
    }
    const std::unordered_set<std::string> selected(selection_.begin(), selection_.end());
    const bool manyScans =
        std::find(scanSelection_.begin(), scanSelection_.end(), curScan_) != scanSelection_.end();
    std::vector<LibraryRow> rows;
    rows.reserve(order.size());
    for (size_t i : order) {
        const fk::LibraryEntry& e = shown[i];
        const auto sf = scanById.find(e.scanId);
        const fk::ScanRecord* s = sf == scanById.end() ? nullptr : sf->second;
        const ScanRuntime* r = nullptr;
        if (auto f2 = rt_.find(e.scanId); f2 != rt_.end()) r = &f2->second;
        LibraryRow row;
        row.id = toQ(e.id);
        row.scanId = toQ(e.scanId);
        row.kind = e.print ? QStringLiteral("print") : QStringLiteral("scan");
        if (e.print) {
            const auto itf = itemById.find(e.id);
            const fk::ItemRecord* it = itf == itemById.end() ? nullptr : itf->second;
            // M-3: "P01" alone repeats on every single-print scan; the scan's name tells the cells apart (the
            // footer elides the middle, so the label and the end of the name stay visible)
            row.title =
                it ? toQ(it->label) + QStringLiteral(" · ") + QFileInfo(toQ(e.fileName)).completeBaseName()
                   : QString();
            row.subtitle = toQ(e.fileName);
            row.thumb = QStringLiteral("image://fk/item/%1?%2").arg(row.id).arg(r ? r->rev : 0);
            row.current = e.id == curItem_;
            row.selected = selected.count(e.id) > 0;
            row.excluded = it && it->excluded;
            // pro-polish §4.6 (U034b): the filmstrip's status set, most important workflow state last
            if (it) {
                if (confidenceClass(it->confidence) == QLatin1String("low") && !it->reviewed)
                    row.badges << QStringLiteral("low");
                if (it->outerSource == fk::BoundarySource::manual ||
                    it->innerSource == fk::BoundarySource::manual)
                    row.badges << QStringLiteral("edited");
                const bool relinked =
                    std::any_of(it->edits.begin(), it->edits.end(),
                                [](const fk::EditVersion& v) { return !v.relinkedPath.empty(); });
                const bool finalDone = !it->finalExport.empty();
                if (!it->edits.empty() && !relinked) row.badges << QStringLiteral("exported");
                if (relinked && !finalDone) row.badges << QStringLiteral("relinked");
                if (finalDone) row.badges << QStringLiteral("final");
                // W-12c (#70): the cell's tip names the workflow and review state, as the info panel does
                row.status = s && s->missing ? tr("Missing") : libraryPrintStatus(*it);
            }
        } else {
            row.title = toQ(e.fileName);
            row.prints = s ? static_cast<int>(s->items.size()) : 0;
            row.subtitle = tr("%n print(s)", "", row.prints);
            row.thumb = QStringLiteral("image://fk/scan/%1?%2").arg(row.id).arg(r ? r->rev : 0);
            row.current = e.id == curScan_;
            row.selected =
                row.current || (manyScans && std::find(scanSelection_.begin(), scanSelection_.end(), e.id) !=
                                                 scanSelection_.end());
        }
        row.missing = s && s->missing;
        row.rating = e.meta.rating;
        row.pick = toQ(e.meta.pick);
        row.colorLabel = toQ(e.meta.colorLabel);
        for (const auto& t : e.meta.textLabels)
            row.textLabels << toQ(t);
        rows.push_back(std::move(row));
    }
    libraryGrid_->setRows(std::move(rows));
    Q_EMIT libraryViewChanged(); // counts and positions in the list (QML re-reads indexes from here)
}

void AppController::librarySelect(const QString& id, bool extend, bool toggle) {
    const std::string sid = toStd(id);
    if (findScan(sid)) {
        std::vector<std::string> chosen;
        QString current = id;
        if (extend && !curScan_.empty() && libraryGrid_) {
            const QStringList shown = libraryGrid_->ids();
            const qsizetype a = shown.indexOf(toQ(curScan_)), b = shown.indexOf(id);
            if (a >= 0 && b >= 0)
                for (qsizetype i = std::min(a, b); i <= std::max(a, b); ++i)
                    chosen.push_back(toStd(shown.at(i)));
        } else if (toggle) {
            for (const QString& s : selectedScans())
                chosen.push_back(toStd(s));
            const auto at = std::find(chosen.begin(), chosen.end(), sid);
            if (at == chosen.end())
                chosen.push_back(sid);
            else if (chosen.size() > 1) {
                chosen.erase(at);
                if (sid == curScan_)
                    current = toQ(chosen.back());
                else
                    current = toQ(curScan_);
            }
        }
        setScanSelection(std::move(chosen), current);
        return;
    }
    if (!item(sid)) return;
    if (extend || toggle)
        selectItem(id, extend, toggle);
    else {
        if (const fk::ScanRecord* s = scanOf(sid); s && s->scanId != curScan_) selectScan(toQ(s->scanId));
        selectItem(id);
    }
}

void AppController::setScanSelection(std::vector<std::string> scans, const QString& current) {
    selectScan(current); // one alone
    if (scans.size() < 2) return;
    scanSelection_ = std::move(scans);
    rebuildModels();
    Q_EMIT selectionChanged();
}

bool AppController::libraryShowsScans() const {
    return isLibrary() && libraryView().value("show").toString() == QLatin1String("scans");
}

QStringList AppController::selectedScans() const {
    if (curScan_.empty()) return {};
    QStringList out;
    if (std::find(scanSelection_.begin(), scanSelection_.end(), curScan_) != scanSelection_.end()) {
        const QStringList shown = libraryGrid_ ? libraryGrid_->ids() : QStringList();
        for (const std::string& id : scanSelection_)
            if (shown.contains(toQ(id))) out << toQ(id); // as for prints: nothing out of sight changes
    }
    if (!out.isEmpty()) return out;
    // #192: nor the current one, when the filter hides it
    if (libraryGrid_ && libraryShowsScans() && !libraryGrid_->ids().contains(toQ(curScan_))) return {};
    return {toQ(curScan_)};
}

bool AppController::libraryApply(const QVariantMap& values) {
    return libraryApplyKey(values, QStringLiteral("selection"), false) > 0;
}

QStringList AppController::libraryActsOn(const QString& scope) const {
    QStringList ids;
    if (scope == QLatin1String("selection")) {
        ids = selectedItemIds();
        if (ids.isEmpty() && !curItem_.empty()) ids << toQ(curItem_);
        // ST-U049-2: only the selected prints the grid shows — a print the filter (or the scope) hides is
        // out of sight, so a key never changes it unseen
        if (libraryGrid_) {
            const QStringList shown = libraryGrid_->ids();
            ids.removeIf([&](const QString& id) { return !shown.contains(id); });
        }
    } else if (!curItem_.empty()) {
        ids << toQ(curItem_);
    }
    return ids;
}

int AppController::libraryApplyKey(const QVariantMap& values, const QString& scope, bool advance) {
    if (readOnly_) return 0;
    const bool edit = scope == QLatin1String("edit");
    const bool scans = !edit && libraryView().value("show").toString() == QLatin1String("scans");
    QStringList ids;
    if (scans) {
        if (scope == QLatin1String("selection"))
            ids = selectedScans();
        else if (!curScan_.empty())
            ids << toQ(curScan_);
    } else {
        ids = libraryActsOn(scope);
    }
    if (ids.isEmpty()) return 0;
    // the next entry, taken before the change: a filter may hide the changed one
    QString next;
    if (advance) {
        QStringList order;
        if (edit) {
            for (const auto& s : project_.scans)
                for (const auto& it : s.items)
                    order << toQ(it.itemId);
        } else if (libraryGrid_) {
            order = libraryGrid_->ids();
        }
        const qsizetype at = order.indexOf(toQ(scans ? curScan_ : curItem_));
        if (at >= 0 && at + 1 < order.size()) next = order.at(at + 1);
    }
    std::vector<std::pair<fk::LibraryMeta*, fk::LibraryMeta>> changes;
    std::vector<LibraryMetaChange> step;
    for (const QString& id : ids) {
        fk::LibraryMeta* m = metaOf(project_, toStd(id));
        fk::LibraryMeta merged;
        if (!m || !mergeLibraryMeta(*m, values, merged)) return 0;
        if (!(merged == *m)) {
            changes.emplace_back(m, merged);
            step.push_back({toStd(id), *m, merged});
        }
    }
    if (!step.empty()) pushLibraryStep(std::move(step)); // ST-U049-3: one undo step for the whole key
    for (auto& [m, merged] : changes)
        *m = merged;
    if (!changes.empty()) touch(false); // one rebuild for the whole selection
    if (!next.isEmpty()) {
        if (edit)
            selectItem(next);
        else
            librarySelect(next);
    }
    return static_cast<int>(ids.size());
}

void AppController::libraryMove(const QString& id, const QString& where) {
    if (readOnly_ || !libraryGrid_) return;
    const QStringList shown = libraryGrid_->ids();
    const int at = static_cast<int>(shown.indexOf(id));
    if (at < 0) return;
    std::vector<std::string> ids;
    for (const QString& s : shown)
        ids.push_back(toStd(s));
    size_t pos = static_cast<size_t>(at);
    if (where == QLatin1String("first"))
        pos = 0;
    else if (where == QLatin1String("earlier"))
        pos = at > 0 ? static_cast<size_t>(at - 1) : 0;
    else if (where == QLatin1String("later"))
        pos = static_cast<size_t>(at + 1);
    else if (where == QLatin1String("last"))
        pos = ids.size();
    const std::string self = toStd(id);
    std::vector<std::string> moved;
    for (const auto& [eid, n] : fk::reorderManually(ids, self, pos))
        moved.push_back(eid);
    // ST-U041-2: the order covers the whole list, not only what the filter and the scope show (numbering the
    // shown entries alone sent the hidden ones, still without a number, to the end): the moved entry goes
    // next to its new neighbour among the shown ones, every other entry keeps its place
    const QVariantMap v = libraryView_.isEmpty() ? kLibraryViewDefaults : libraryView_;
    const auto all =
        fk::libraryEntries(project_, v.value("show").toString() != QLatin1String("scans"), {}, {});
    std::vector<std::string> order;
    for (size_t i : fk::sortLibraryEntries(all, fk::librarySortKeyFrom(toStd(v.value("sort").toString())),
                                           v.value("descending").toBool()))
        if (all[i].id != self) order.push_back(all[i].id);
    const auto me = std::find(moved.begin(), moved.end(), self);
    auto place = order.end();
    if (me + 1 != moved.end())
        place = std::find(order.begin(), order.end(), *(me + 1));
    else if (me != moved.begin())
        if (auto prev = std::find(order.begin(), order.end(), *(me - 1)); prev != order.end())
            place = prev + 1;
    order.insert(place, self);
    int64_t n = 0;
    for (const std::string& eid : order) {
        ++n;
        fk::LibraryMeta* m = nullptr;
        if (fk::ScanRecord* s = findScan(eid))
            m = &s->library;
        else if (fk::ItemRecord* it = findItemMut(eid))
            m = &it->library;
        if (m) m->manualOrder = n;
    }
    libraryView_["sort"] = QStringLiteral("manual");
    libraryView_["descending"] = false;
    touch(false); // a change of the catalog (saved with it); rebuilds the grid
    setLibraryView(QStringLiteral("sort"), QStringLiteral("manual"));
}

void AppController::libraryRequestPreview(const QString& scanId) {
    const std::string id = toStd(scanId);
    const fk::ScanRecord* s = findScan(id);
    if (!s || s->missing) return;
    ScanRuntime& r = rt_[id];
    if (r.display.isNull() && r.state != QLatin1String("detecting") && r.state != QLatin1String("changed") &&
        r.state != QLatin1String("error"))
        loadPreview(id, 1, true); // merged with an opening in flight
}

namespace {
/// U034: a point of a picture turned `turns` quarter turns clockwise (`w`×`h` before turning) — source →
/// shown and back. QTransform().rotate(90 · turns) turns pictures the same way (thumbnail()).
QPointF turnedPoint(QPointF p, double w, double h, int turns) {
    switch (((turns % 4) + 4) % 4) {
    case 1:
        return {h - p.y(), p.x()};
    case 2:
        return {w - p.x(), h - p.y()};
    case 3:
        return {p.y(), w - p.x()};
    default:
        return p;
    }
}
QPointF unturnedPoint(QPointF p, double w, double h, int turns) {
    switch (((turns % 4) + 4) % 4) {
    case 1:
        return {p.y(), h - p.x()};
    case 2:
        return {w - p.x(), h - p.y()};
    case 3:
        return {w - p.y(), p.x()};
    default:
        return p;
    }
}
} // namespace

QVariantMap AppController::libraryLoupe(const QString& id) const {
    const std::string sid = toStd(id);
    const fk::ScanRecord* s = findScan(sid);
    const fk::ItemRecord* it = s ? nullptr : item(sid);
    if (!s && it) s = scanOf(sid);
    if (!s) return {};
    const ScanRuntime* r = nullptr;
    if (auto f = rt_.find(s->scanId); f != rt_.end()) r = &f->second;
    int64_t w = s->info.width, h = s->info.height;
    int turns = s->rotation;
    if (it) {
        const fk::RectI b = fk::boundingRect(it->outer);
        w = b.w;
        h = b.h;
        turns = it->upright;
    }
    if (turns % 2) std::swap(w, h);
    const QString state = r ? r->state : QStringLiteral("pending");
    const bool preview = r && !r->display.isNull();
    const fk::LibraryMeta& m = it ? it->library : s->library;
    const QString status = s->missing ? tr("Missing")
                           : it       ? libraryPrintStatus(*it)
                                      : tr("%n print(s)", "", static_cast<int>(s->items.size()));
    return {{"kind", it ? QStringLiteral("print") : QStringLiteral("scan")},
            {"width", static_cast<qlonglong>(w)},
            {"height", static_cast<qlonglong>(h)},
            {"proxyScale", r ? std::max(1, r->proxyScale) : std::max(1, s->proxyScale)},
            {"preview", preview},
            {"loading", !preview && !s->missing && state != QLatin1String("error") &&
                            state != QLatin1String("changed") && state != QLatin1String("missing")},
            {"title", it ? toQ(it->label) : QFileInfo(toQ(s->path)).fileName()},
            {"scanName", QFileInfo(toQ(s->path)).fileName()},
            {"rating", m.rating},
            {"colorLabel", toQ(m.colorLabel)},
            {"pick", toQ(m.pick)},
            {"dpi", s->info.dpiX > 0 ? tr("%1 dpi").arg(std::lround(s->info.dpiX)) : QString()},
            {"status", status}};
}

QString AppController::libraryPrintStatus(const fk::ItemRecord& it) {
    QStringList status;
    const bool relinked = std::any_of(it.edits.begin(), it.edits.end(),
                                      [](const fk::EditVersion& e) { return !e.relinkedPath.empty(); });
    if (it.excluded)
        status << tr("Excluded");
    else if (!it.finalExport.empty())
        status << tr("Final");
    else if (relinked)
        status << tr("Relinked");
    else if (!it.edits.empty())
        status << tr("Exported");
    // W-12 wording (#70): the review state stays visible after export ("Exported · Accepted automatically"),
    // as in the Edit panel and the filmstrip tooltip; W-12c: the same words in the info panel and the grid
    // cell's tip
    status << reviewStatus(it);
    if (confidenceClass(it.confidence) == QLatin1String("low")) status << tr("Low confidence");
    return status.join(QStringLiteral(" · "));
}

void AppController::libraryRequestDetail(const QString& id, double x, double y, double w, double h) {
    const std::string sid = toStd(id);
    const fk::ScanRecord* s = findScan(sid);
    const fk::ItemRecord* it = s ? nullptr : item(sid);
    if (!s && it) s = scanOf(sid);
    if (!s || s->missing || s->scanId != curScan_ || w <= 0 || h <= 0) return;
    QRectF src(0, 0, static_cast<double>(s->info.width), static_cast<double>(s->info.height));
    int turns = s->rotation;
    if (it) {
        const fk::RectI b = fk::boundingRect(it->outer);
        src = QRectF(b.x, b.y, b.w, b.h);
        turns = it->upright;
    }
    // the shown rectangle in the scan (whole scan pixels), then requested at 1:1
    const QRectF part = QRectF(unturnedPoint({x, y}, src.width(), src.height(), turns),
                               unturnedPoint({x + w, y + h}, src.width(), src.height(), turns))
                            .normalized()
                            .translated(src.topLeft())
                            .intersected(src);
    const QRectF r(std::floor(part.left()), std::floor(part.top()),
                   std::ceil(part.right()) - std::floor(part.left()),
                   std::ceil(part.bottom()) - std::floor(part.top()));
    if (r.width() < 1 || r.height() < 1) return;
    const int gen = ++loupeGen_;
    const int ow = static_cast<int>(r.width()), oh = static_cast<int>(r.height());
    requestDetail(
        r, ow, oh, static_cast<quint64>(gen), [this, id, src, turns](QImage img, QRectF got, quint64 g) {
            if (static_cast<int>(g) != loupeGen_) return; // a newer request (or a release) superseded it
            if (turns % 4) img = img.transformed(QTransform().rotate(90.0 * turns));
            const QRectF shown =
                QRectF(turnedPoint(got.topLeft() - src.topLeft(), src.width(), src.height(), turns),
                       turnedPoint(got.bottomRight() - src.topLeft(), src.width(), src.height(), turns))
                    .normalized();
            loupeImage_ = std::move(img);
            noteCache("loupe", imageBytes(loupeImage_), true);
            Q_EMIT libraryDetailReady(id, shown.x(), shown.y(), shown.width(), shown.height(),
                                      static_cast<int>(g));
        });
}

void AppController::libraryReleaseDetail() {
    ++loupeGen_; // a patch still being read is not shown
    if (loupeImage_.isNull()) return;
    loupeImage_ = QImage();
    noteCache("loupe", 0);
}

void AppController::libraryRequestThumb(const QString& scanId) {
    const std::string id = toStd(scanId);
    const fk::ScanRecord* s = findScan(id);
    if (!s || s->missing) return;
    // a library's cached thumbnails are known once its folder was listed (indexDiskThumbs)
    if ((isLibrary() || openingLibrary_) && !diskThumbsIndexed_) {
        pendingThumbRequests_.insert(id);
        return;
    }
    ScanRuntime& r = rt_[id];
    bool have = !r.thumb.isNull() || diskThumbs_.contains(QStringLiteral("scan/") + scanId);
    for (const auto& it : s->items)
        have = have && (r.itemThumbs.count(it.itemId) ||
                        diskThumbs_.contains(QStringLiteral("item/") + toQ(it.itemId)));
    if (have || !r.display.isNull()) return;
    if (r.state == QLatin1String("detecting") || r.state == QLatin1String("changed") ||
        r.state == QLatin1String("error"))
        return;
    loadPreview(id, -1, false); // audit-perf #3: thumbnails after the scan on screen
}

QString AppController::thumbFile(const fk::ScanRecord& s, const fk::ItemRecord* it) const {
    // named by what the picture shows: the scan's content and, for a print, its Outer and upright
    QString what = toQ(s.fingerprint.quickSha256);
    if (it) {
        const fk::Shape& o = it->outer;
        if (o.kind == fk::ShapeKind::quad)
            for (const auto& p : o.quad.p)
                what += QStringLiteral("|%1,%2").arg(p.x, 0, 'f', 2).arg(p.y, 0, 'f', 2);
        else
            what += QStringLiteral("|e%1,%2,%3,%4,%5")
                        .arg(o.ellipse.c.x, 0, 'f', 2)
                        .arg(o.ellipse.c.y, 0, 'f', 2)
                        .arg(o.ellipse.rx, 0, 'f', 2)
                        .arg(o.ellipse.ry, 0, 'f', 2)
                        .arg(o.ellipse.angleRad, 0, 'f', 4);
        what += QStringLiteral("|u%1").arg(it->upright);
    }
    const QByteArray b = what.toUtf8();
    const QString key = toQ(fk::sha256Hex(b.constData(), static_cast<size_t>(b.size())).substr(0, 12));
    return QDir(libraryFolder_)
        .filePath(QStringLiteral("cache/thumbs/%1-%2.jpg").arg(toQ(it ? it->itemId : s.scanId), key));
}

void AppController::saveDiskThumbs(const std::string& scanId) {
    if (!isLibrary() || !lockHeld_ || readOnly_) return; // the cache belongs to the instance that writes
    const fk::ScanRecord* s = findScan(scanId);
    auto r = rt_.find(scanId);
    if (!s || r == rt_.end() || s->fingerprint.quickSha256.empty()) return;
    const QString dir = QDir(libraryFolder_).filePath(QStringLiteral("cache/thumbs"));
    // audit-perf #5: encoded and written on the io lane; the pictures are shared copies (QImage), the older
    // files of the same print or scan are known (diskThumbFiles_), so the folder is not listed each time
    struct Write {
        QImage img;
        QString file;
        QStringList older; ///< file names to remove
        QString id;
        bool listOlder = false; ///< not known yet (the folder listing has not ended): listed in the job
    };
    auto writes = std::make_shared<std::vector<Write>>();
    auto keep = [&](const QImage& img, const QString& file, const QString& id) {
        if (img.isNull()) return;
        const QString name = QFileInfo(file).fileName();
        QStringList& known = diskThumbFiles_[id];
        if (known.contains(name)) return; // already cached
        Write w{img, file, {}, id, !diskThumbsIndexed_};
        for (const QString& old : known)
            if (old != name) w.older << old;
        known = QStringList{name};
        writes->push_back(std::move(w));
    };
    keep(r->second.thumb, thumbFile(*s, nullptr), toQ(s->scanId));
    for (const auto& it : s->items)
        if (auto t = r->second.itemThumbs.find(it.itemId); t != r->second.itemThumbs.end())
            keep(t->second, thumbFile(*s, &it), toQ(it.itemId));
    if (writes->empty()) return;
    jobs_->start(Lane::io, QString(), [writes, dir](JobContext&) {
        static std::mutex order; // one writer at a time: two saves of one print never interleave
        std::lock_guard<std::mutex> lk(order);
        QDir().mkpath(dir);
        for (const Write& w : *writes) {
            if (QFileInfo::exists(w.file)) continue;
            // older pictures of the same print or scan are dropped (their boundaries changed)
            QStringList older = w.older;
            if (w.listOlder) older = QDir(dir).entryList({w.id + QStringLiteral("-*.jpg")}, QDir::Files);
            for (const QString& old : older)
                if (old != QFileInfo(w.file).fileName()) QFile::remove(QDir(dir).filePath(old));
            const QString tmp = w.file + QStringLiteral(".tmp");
            if (w.img.save(tmp, "JPG", 85)) QFile::rename(tmp, w.file);
        }
    });
}

void AppController::indexDiskThumbs() {
    diskThumbs_.clear();
    diskThumbFiles_.clear();
    diskThumbsIndexed_ = false;
    if (!isLibrary()) return;
    // the file each thumbnail would have (named by what it shows), worked out here; the folder is listed on
    // the io lane; the pictures are read only when a list shows them (ThumbProvider, image loader thread)
    struct Want {
        QString key, name;
        std::string scanId;
        int rotation = 0;
    };
    auto wants = std::make_shared<std::vector<Want>>();
    for (const auto& s : project_.scans) {
        if (s.missing || s.fingerprint.quickSha256.empty()) continue;
        wants->push_back({QStringLiteral("scan/") + toQ(s.scanId),
                          QFileInfo(thumbFile(s, nullptr)).fileName(), s.scanId, s.rotation});
        for (const auto& it : s.items)
            wants->push_back({QStringLiteral("item/") + toQ(it.itemId),
                              QFileInfo(thumbFile(s, &it)).fileName(), s.scanId, 0});
    }
    const QString dir = QDir(libraryFolder_).filePath(QStringLiteral("cache/thumbs"));
    auto present = std::make_shared<QStringList>();
    const JobSnapshot snap = snapshotFor({}, {});
    jobs_->start(
        Lane::io, QString(),
        [dir, present](JobContext&) {
            *present = QDir(dir).entryList({QStringLiteral("*.jpg")}, QDir::Files);
        },
        [this, wants, present, dir, snap](const JobOutcome& o) -> JobDone {
            if (o.cancelled || !sameProject(snap) || !isLibrary()) return JobApply::outdated;
            const QSet<QString> files(present->begin(), present->end());
            for (const QString& f : *present) // a print's or scan's files: "<id>-<what it shows>.jpg"
                if (const qsizetype dash = f.lastIndexOf(QLatin1Char('-')); dash > 0)
                    diskThumbFiles_[f.left(dash)] << f;
            const auto profile = std::make_shared<const fk::Profile>(currentDisplayProfile().profile);
            std::set<std::string> found;
            for (const Want& w : *wants) {
                if (!files.contains(w.name)) continue;
                const fk::ScanRecord* s = findScan(w.scanId);
                if (!s) continue;
                auto r = rt_.find(w.scanId);
                // a thumbnail made in this session (memory) wins over the cached file
                const bool inMemory =
                    r != rt_.end() && (w.key.startsWith(QLatin1String("scan/"))
                                           ? !r->second.thumb.isNull()
                                           : r->second.itemThumbs.count(toStd(w.key.mid(5))) > 0);
                if (inMemory) continue;
                diskThumbs_.set(w.key, {QDir(dir).filePath(w.name), s->rotation, profile});
                found.insert(w.scanId);
            }
            for (const auto& id : found)
                rt_[id].rev = nextThumbRev();
            diskThumbsIndexed_ = true;
            rebuildModels();
            const std::set<std::string> asked = std::move(pendingThumbRequests_);
            pendingThumbRequests_.clear();
            for (const auto& id : asked)
                libraryRequestThumb(toQ(id));
            return JobApply::applied;
        },
        0, 1);
}
namespace {
bool profileFitsPng(const fk::ImageInfo& info) {
    return info.icc.empty() || fk::pngKeepsProfile(info.icc, info.channels);
}
} // namespace

QVariantMap AppController::libraryInfo(const QString& id) {
    const std::string sid = toStd(id);
    fk::ScanRecord* s = findScan(sid);
    const fk::ItemRecord* it = nullptr;
    if (!s) {
        fk::ScanRecord* owner = nullptr;
        it = findItemMut(sid, &owner);
        s = owner;
    }
    if (!s) return {};
    ScanRuntime& r = rt_[s->scanId];
    // the scan's tags are read from its header only (no pixels) when the scan has not been shown yet
    if (!r.metaKnown && !s->missing) {
        if (auto src = fk::openScan(toPath(toQ(s->path)))) {
            r.meta = (*src)->metadata();
            r.metaKnown = true;
            r.profileFitsPng = profileFitsPng((*src)->info());
            if (isLibrary() && s->library.capturedAt.empty() && !r.meta.dateTimeOriginal.empty())
                s->library.capturedAt = exifToIso(r.meta.dateTimeOriginal);
        }
    }
    const fk::LibraryMeta& m = it ? it->library : s->library;
    QStringList labels;
    for (const auto& t : m.textLabels)
        labels << toQ(t);
    const QFileInfo fi(toQ(s->path));
    QString pixels;
    if (it) {
        const fk::RectI b = fk::boundingRect(it->outer);
        pixels = QStringLiteral("%1 × %2").arg(b.w).arg(b.h);
    } else if (s->info.width > 0) {
        pixels = QStringLiteral("%1 × %2").arg(s->info.width).arg(s->info.height);
    }
    auto local = [](const std::string& exif) {
        return exif.empty()
                   ? QString()
                   : QString::fromStdString(exifToIso(exif)).replace(QLatin1Char('T'), QLatin1Char(' '));
    };
    const bool identityHidden = settings_.value("privacy").toString() == QLatin1String("remove_identity");
    return {{"kind", it ? QStringLiteral("print") : QStringLiteral("scan")},
            {"title", it ? toQ(it->label) : fi.fileName()},
            {"fileName", fi.fileName()},
            {"folder", fi.absolutePath()},
            {"library", toQ(library_.name)},
            {"copyright", toQ(r.meta.copyright)},
            {"artist", toQ(r.meta.artist)},
            {"identityHidden", identityHidden}, // FK-004: the export preset leaves author fields out
            {"captured", local(r.meta.dateTimeOriginal)},
            {"scanned", local(r.meta.dateTime)},
            {"rating", m.rating},
            {"pick", toQ(m.pick)},
            {"colorLabel", toQ(m.colorLabel)},
            {"textLabels", labels},
            {"pixels", pixels},
            {"fileBytes", fi.exists() ? QLocale().formattedDataSize(fi.size()) : QString()},
            {"dpi", s->info.dpiX > 0 ? QString::number(std::lround(s->info.dpiX)) : QString()},
            {"prints", static_cast<int>(s->items.size())},
            {"filmType", it ? toQ(it->filmType) : QString()},
            {"missing", s->missing},
            {"captureSource", toQ(s->captureSource)}, // RFC-0019
            {"correctPerspective", s->correctPerspective},
            {"reduceGlare", s->reduceGlare},
            {"added", toQ(m.addedAt.empty() ? s->library.addedAt : m.addedAt)},
            {"edits", m.editCount},
            // W-12c (#70): a print's workflow and review state ("Exported · Accepted automatically")
            {"status", it ? (s->missing ? tr("Missing") : libraryPrintStatus(*it)) : QString()}};
}

bool AppController::isLibraryPath(const QVariant& url) const {
    const QFileInfo fi(localPath(url));
    return fk::isLibraryFolder(toPath(fi.isDir() ? fi.absoluteFilePath() : fi.absolutePath()));
}

QString AppController::localFile(const QVariant& url) const {
    return localPath(url);
}

AppController::JobSnapshot AppController::snapshotFor(const std::string& scanId,
                                                      const std::string& itemId) const {
    JobSnapshot s;
    s.project = projectGen_;
    s.scanId = scanId;
    s.itemId = itemId;
    if (auto f = scanGen_.find(scanId); f != scanGen_.end()) s.scan = f->second;
    if (auto f = itemGen_.find(itemId); f != itemGen_.end()) s.item = f->second;
    s.composite = compositeGen_;
    return s;
}

bool AppController::sameScan(const JobSnapshot& s) const {
    if (!sameProject(s) || !findScan(s.scanId)) return false;
    auto f = scanGen_.find(s.scanId);
    return (f == scanGen_.end() ? 0 : f->second) == s.scan;
}

bool AppController::sameItem(const JobSnapshot& s) const {
    if (!sameProject(s) || !item(s.itemId)) return false;
    auto f = itemGen_.find(s.itemId);
    return (f == itemGen_.end() ? 0 : f->second) == s.item;
}

void AppController::invalidateItem(const std::string& itemId) {
    ++itemGen_[itemId];
    if (const fk::ScanRecord* s = scanOf(itemId)) ++scanGen_[s->scanId];
    compositePreviews_.erase(itemId);
    previewGen_.erase(itemId);
    cache_.erase("composite:" + itemId);
}

quint64 AppController::itemGeneration(const std::string& itemId) const {
    auto f = itemGen_.find(itemId);
    return f == itemGen_.end() ? 0 : f->second;
}

quint64 AppController::compositePreviewGeneration(const std::string& itemId) const {
    auto f = previewGen_.find(itemId);
    return f == previewGen_.end() ? 0 : f->second;
}

void AppController::touch(bool structural) {
    dirty_ = true;
    if (recoveryTimer_) recoveryTimer_->start(); // FK-008: snapshot a few seconds after the last change
    if (structural)
        rebuildModels();
    else
        rebuildModels();
    Q_EMIT projectChanged();
    Q_EMIT currentChanged();
}

void AppController::importScans(const QVariantList& urls) {
    if (!canEdit()) return;
    std::string first;
    int added = 0;
    QStringList already; // ST-U041-1: skipped because the project or library has them (said, not silent)
    for (const QVariant& u : urls) {
        const QString path = localPath(u);
        if (QFileInfo(path).fileName().isEmpty()) { // W-M2: said as what it is, not as "not a TIFF"
            notify(tr("A file could not be imported: no file path reached FrameKeeper (%1).")
                       .arg(u.toString().isEmpty() ? QString::fromLatin1(u.typeName()) : u.toString()),
                   QStringLiteral("warning"));
            continue;
        }
        if (!isScanName(path)) { // U067: every scan format, not only TIFF (CI self-test F01 U067)
            notify(
                tr("Skipped %1: only TIFF, JPEG, PNG, WebP, HEIC, DNG or camera raw files can be imported.")
                    .arg(QFileInfo(path).fileName()),
                QStringLiteral("warning"));
            continue;
        }
        const std::string sp = toStd(QFileInfo(path).absoluteFilePath());
        if (std::any_of(project_.scans.begin(), project_.scans.end(),
                        [&](const fk::ScanRecord& s) { return fk::samePathText(s.path, sp); })) {
            if (!already.contains(QFileInfo(path).fileName())) already << QFileInfo(path).fileName();
            continue;
        }
        fk::ScanRecord s;
        s.scanId = fk::newUuid();
        s.path = sp;
        s.relPath = toStd(QFileInfo(path).fileName());
        s.expectedCount = settings_.value("expectedCount").toInt();
        s.autoCount = settings_.value("autoCount").toBool();
        // UX-05: when it entered the library (sorting by added order); never its capture date
        if (isLibrary()) {
            s.library.addedAt = fk::isoDateTimeNowUtc();
            // U020: the folder it came from joins the library's folder list (a reference)
            const std::string dir = toStd(QFileInfo(path).absolutePath());
            if (std::none_of(library_.sources.begin(), library_.sources.end(),
                             [&](const fk::LibrarySource& src) { return src.path == dir; }))
                library_.sources.push_back({dir, {}});
        }
        project_.scans.push_back(s);
        rt_[s.scanId].state = QStringLiteral("detecting");
        if (first.empty()) first = s.scanId;
        ++added;
    }
    if (already.size() == 1)
        notify(isLibrary() ? tr("%1 is in this library already.").arg(already.first())
                           : tr("%1 is in this project already.").arg(already.first()));
    else if (already.size() > 1)
        notify(isLibrary() ? tr("%n scan(s) were in this library already.", nullptr, already.size())
                           : tr("%n scan(s) were in this project already.", nullptr, already.size()));
    if (!added) return;
    dirty_ = true;
    rebuildModels();
    Q_EMIT projectChanged();
    for (auto& s : project_.scans)
        if (rt_[s.scanId].state == QLatin1String("detecting") && s.items.empty() && s.detectedAt.empty())
            startDetect(s.scanId, nullptr);
    if (curScan_.empty()) selectScan(toQ(first));
}

namespace {
/// U067: a scan file by its name (every import format; any case)
bool hasScanExtension(const QString& file) {
    return isScanName(file);
}

/// A graded file rather than a scan: it carries our IDs or an export name (`…_EDIT_v001`, `…_P01_EDIT-x`)
bool isGradedImage(const QString& file) {
    if (fk::parseEditFileName(fk::pathToUtf8(fk::pathFromUtf8(toStd(file)).stem()))) return true;
    if (auto xmp = fk::readXmpPacket(fk::pathFromUtf8(toStd(file))); xmp && !xmp->empty())
        return !fk::parseXmpIds(*xmp).itemId.empty();
    return false;
}
} // namespace

void AppController::importFolder(const QVariant& url) {
    const QString dir = localPath(url);
    if (!QFileInfo(dir).isDir()) { // ST-U049-4: gone (moved, renamed, an unplugged drive) — not "no scans"
        notify(tr("The folder %1 does not exist.").arg(QDir::toNativeSeparators(dir)),
               QStringLiteral("warning"));
        return;
    }
    QVariantList files;
    // U067: TIFF, JPEG and PNG scans; exports of FrameKeeper in the same folder are not scans
    QDirIterator it(dir, QDir::Files);
    QStringList list;
    while (it.hasNext()) {
        const QString f = it.next();
        if (hasScanExtension(f) && !isGradedImage(f)) list << f;
    }
    list.sort();
    for (const auto& f : list)
        files << f;
    if (files.isEmpty()) notify(tr("No scans in %1.").arg(dir), QStringLiteral("warning"));
    importScans(files);
}

bool AppController::canEdit() {
    if (!readOnly_) return true;
    // one notice for a burst of refused edits (a held key, a batch)
    if (!readOnlyNotice_.isValid() || readOnlyNotice_.elapsed() > 3000) {
        notify(isLibrary() ? tr("This library is open read-only here; nothing was changed.")
                           : tr("This project is open read-only; nothing was changed."),
               QStringLiteral("warning"));
        readOnlyNotice_.start();
    }
    return false;
}

bool AppController::removeScan(const QString& scanId) {
    if (!canEdit()) return false;
    const std::string id = toStd(scanId);
    auto& v = project_.scans;
    const auto pos =
        std::find_if(v.begin(), v.end(), [&](const fk::ScanRecord& s) { return s.scanId == id; });
    if (pos == v.end()) return false;
    // F17 H4: kept so that Undo can put it back with its prints, history and detected boundaries
    RemovedScan gone{keepScan(*pos), static_cast<size_t>(pos - v.begin()), projectGen_, {}, ++undoSeq_};
    // a detection or opening that still runs ends with the scan; Undo starts the detection again
    if (const auto run = detectRuns_.find(id); run != detectRuns_.end()) {
        gone.run = run->second;
        detectRuns_.erase(run);
    }
    if (const auto job = detectJobs_.find(id); job != detectJobs_.end()) {
        const int running = job->second;
        detectJobs_.erase(job);
        jobs_->cancel(running);
    }
    if (const auto job = openJobs_.find(id); job != openJobs_.end()) {
        const int running = job->second.id;
        openJobs_.erase(job);
        jobs_->cancel(running);
    }
    for (const auto& it : pos->items)
        invalidateItem(it.itemId);
    const QString name = QFileInfo(toQ(pos->path)).fileName();
    ++scanGen_[id];
    forgetScanCaches(id);
    v.erase(std::remove_if(v.begin(), v.end(), [&](const fk::ScanRecord& s) { return s.scanId == id; }),
            v.end());
    rt_.erase(id);
    if (pendingRedetect_.erase(id)) Q_EMIT redetectReviewChanged();
    removedScans_.push_back(std::move(gone));
    if (removedScans_.size() > 10) removedScans_.erase(removedScans_.begin());
    const bool wasCurrent = curScan_ == id;
    if (wasCurrent) {
        curScan_.clear();
        curItem_.clear();
    }
    selection_.erase(std::remove_if(selection_.begin(), selection_.end(),
                                    [&](const std::string& i) { return item(i) == nullptr; }),
                     selection_.end());
    dirty_ = true;
    if (recoveryTimer_) recoveryTimer_->start();
    rebuildModels();
    Q_EMIT projectChanged();
    Q_EMIT selectionChanged();
    Q_EMIT currentChanged();
    if (wasCurrent && !v.empty()) selectScan(toQ(v.front().scanId)); // as a click on it: opened, with a print
    if (!curScan_.empty()) Q_EMIT scanImageChanged(toQ(curScan_));
    Q_EMIT scanRemoved(name);
    return true;
}

AppController::KeptScan AppController::keepScan(const fk::ScanRecord& scan) const {
    KeptScan kept{scan, {}, {}};
    for (const auto& it : scan.items) {
        if (auto u = undo_.find(it.itemId); u != undo_.end()) kept.undo[it.itemId] = u->second;
        if (auto dd = detected_.find(it.itemId); dd != detected_.end()) kept.detected[it.itemId] = dd->second;
    }
    return kept;
}

bool AppController::canUndoRemoveScan() const {
    return !readOnly_ && std::any_of(removedScans_.begin(), removedScans_.end(),
                                     [&](const RemovedScan& r) { return r.project == projectGen_; });
}

bool AppController::undoRemoveScan() {
    if (!canEdit()) return false;
    // scans removed from an earlier project never come back into this one
    removedScans_.erase(std::remove_if(removedScans_.begin(), removedScans_.end(),
                                       [&](const RemovedScan& r) { return r.project != projectGen_; }),
                        removedScans_.end());
    if (removedScans_.empty()) return false;
    RemovedScan r = std::move(removedScans_.back());
    removedScans_.pop_back();
    const std::string id = r.kept.scan.scanId;
    const QString name = QFileInfo(toQ(r.kept.scan.path)).fileName();
    if (findScan(id) || std::any_of(project_.scans.begin(), project_.scans.end(),
                                    [&](const fk::ScanRecord& s) { return s.path == r.kept.scan.path; })) {
        notify(tr("%1 is in the project again already.").arg(name), QStringLiteral("warning"));
        return false;
    }
    auto& v = project_.scans;
    v.insert(v.begin() + static_cast<std::ptrdiff_t>(std::min(r.position, v.size())), r.kept.scan);
    for (auto& [itemId, u] : r.kept.undo)
        undo_[itemId] = std::move(u);
    for (auto& [itemId, dd] : r.kept.detected)
        detected_[itemId] = std::move(dd);
    ++scanGen_[id];
    rt_[id].state = r.kept.scan.missing   ? QStringLiteral("missing")
                    : r.kept.scan.changed ? QStringLiteral("changed")
                                          : QStringLiteral("pending");
    if (r.kept.scan.changed) rt_[id].error = scanChangeText(r.kept.scan.changeReason);
    dirty_ = true;
    if (recoveryTimer_) recoveryTimer_->start();
    rebuildModels();
    Q_EMIT projectChanged();
    if (r.run && !r.kept.scan.missing && !r.kept.scan.changed)
        startDetect(id, r.run->tmpl, r.run->replaceManual, r.run->perspective, r.run->step);
    selectScan(toQ(id));
    notify(tr("%1 is back in the project with its prints.").arg(name));
    return true;
}

void AppController::relocateMissing(const QVariant& folderUrl) {
    if (!canEdit()) return;
    const QString folder = localPath(folderUrl);
    const QString projDir = projectPath_.isEmpty() ? folder : QFileInfo(projectPath_).absolutePath();
    // audit M11: the folder walk (a whole drive, an offline share) runs in a cancellable job on a copy of the
    // scans; the paths found are applied to scans that are still missing in the same project
    auto found = std::make_shared<fk::Project>();
    found->scans = project_.scans;
    const JobSnapshot snap = snapshotFor({}, {});
    jobs_->start(
        Lane::exportJob, tr("Looking for missing scans"),
        [found, projDir, folder](JobContext& ctx) {
            fk::relocateScans(*found, toPath(projDir), toPath(folder), &ctx.cancel);
        },
        [this, found, snap](const JobOutcome& o) -> JobDone {
            if (o.cancelled) return JobApply::outdated;
            if (!sameProject(snap)) return JobApply::outdated;
            int n = 0;
            for (const auto& f : found->scans) {
                fk::ScanRecord* s = findScan(f.scanId);
                if (!s || f.missing || f.changed || (!s->missing && !s->changed)) continue;
                s->path = f.path;
                s->missing = s->changed = false;
                s->changeReason.clear();
                rt_[s->scanId].state = QStringLiteral("pending");
                rt_[s->scanId].error.clear();
                loadPreview(s->scanId, -1, false);
                ++n;
            }
            notify(tr("Relocated %n scan(s).", nullptr, n));
            if (n > 0) touch(true);
            return JobApply::applied;
        });
}

// ---- detection / preview jobs
// ------------------------------------------------------------------------------

struct AppController::DetectResult {
    bool ok = false;
    QString error;
    fk::ImageInfo info;
    std::string iccSha;
    fk::Fingerprint fp;
    fk::DetectionResult det;
    QImage display;
    QString displayProfile; ///< FK-011: the display profile `display` was converted to
    QString readAs;         ///< F12: how a file without a profile was read for `display`
    int proxyScale = 1;
    bool changed = false; ///< FK-007: the file at the path is not the imported scan
    std::string changeReason;
    std::string fullSha256; ///< computed while opening a scan whose fingerprint had none (older projects)
    fk::MetadataSet meta;
    bool perspective = false; ///< asked for with Correct Perspective
    bool wasAngled = false;   ///< prints of the file had been found at an angle before (#198)
};

void AppController::startDetect(const std::string& scanId, std::shared_ptr<fk::Template> tmpl,
                                bool replaceManual, bool perspective, DetectStep step) {
    fk::ScanRecord* s = findScan(scanId);
    if (!s) return;
    if (pendingRedetect_.erase(scanId)) Q_EMIT redetectReviewChanged(); // a newer detection replaces it
    const quint64 run = ++detectRunCount_;
    detectRuns_[scanId] = {run, tmpl, replaceManual, perspective, step};
    if (const auto older = detectJobs_.find(scanId); older != detectJobs_.end()) jobs_->cancel(older->second);
    rt_[scanId].state = QStringLiteral("detecting");
    rebuildModels();
    const std::string path = s->path;
    const fk::Fingerprint known = s->fingerprint;
    const int expected = s->autoCount ? 0 : s->expectedCount; // 0: no count warning (UX-01)
    const double safety = settings_.value("safetyMargin").toDouble();
    // RFC-0019: a file said to be a scan or a copy shot is never read at any angle by the setting
    // #198: but prints found at an angle before are looked for the same way again, or they would be lost
    const bool wasAngled = std::any_of(s->items.begin(), s->items.end(), [](const fk::ItemRecord& it) {
        return it.perspective || (it.outerSource == fk::BoundarySource::automatic &&
                                  fk::perspectiveAngle(it.outer.quad) >= fk::kTiltedPrintAngle);
    });
    const bool anyAngle = perspective || wasAngled || s->captureSource == "phone" ||
                          (s->captureSource.empty() && settings_.value("autoPerspective").toBool());
    auto res = std::make_shared<DetectResult>();
    res->perspective = perspective;
    res->wasAngled = wasAngled;
    res->readAs = readAsIdOf(*s, settings_);
    const JobSnapshot snap = snapshotFor(scanId, {});
    const QString title = tr("Detecting prints — %1").arg(QFileInfo(toQ(path)).fileName());
    // Audit-perf #2: the picture is shown as soon as the proxy is read, before detection ends (the state
    // stays "detecting": no prints, no export until the result is applied)
    auto showProxy = [this, scanId, snap](QImage display, QString profile, fk::ImageInfo info, int scale) {
        fk::ScanRecord* sr = findScan(scanId);
        if (!sr || !sameProject(snap)) return;
        ScanRuntime& r = rt_[scanId];
        // FK-011: made for a display profile that is no longer current; a picture already shown stays
        if (r.state != QLatin1String("detecting") || !r.display.isNull() || display.isNull() ||
            profile != currentDisplayProfile().id)
            return;
        if (sr->info.width <= 0) {
            sr->info = info; // what the file is (the canvas maps the proxy onto it); applied again at the end
            sr->info.icc.clear();
        }
        r.display = std::move(display);
        r.proxyScale = scale;
        r.thumb = boxDownscale(r.display, kThumbLong);
        r.rev = nextThumbRev();
        noteScanImages(scanId);
        rebuildModels();
        Q_EMIT scanImageChanged(toQ(scanId));
    };
    const bool failFingerprint = failFingerprintForTest_;
    QObject* uiThread = this;
    const int priority = scanId == curScan_ ? 1 : 0;
    // F12 (U066): how the scan's colors are read if the file has no profile
    const std::vector<uint8_t> assumed = [&] {
        const fk::ScanRecord* sr = findScan(scanId);
        return sr && !(sr->info.channels > 0 && sr->info.channels < 3)
                   ? standardIcc(readAsIdOf(*sr, settings_))
                   : std::vector<uint8_t>{};
    }();
    detectJobs_[scanId] = jobs_->start(
        Lane::detect, title,
        [res, path, expected, safety, tmpl, anyAngle, known, showProxy, failFingerprint, uiThread,
         assumed](JobContext& ctx) {
            // FK-007: a scan detected before must still be the same file (its exports refer to it)
            if (!known.quickSha256.empty()) {
                const fk::IdentityCheck c =
                    fk::verifyFileIdentity(fk::pathFromUtf8(path), known, &ctx.cancel);
                if (c.state != fk::Identity::same) {
                    res->error = scanChangeText(c.reason);
                    res->changed = c.state == fk::Identity::changed;
                    res->changeReason = c.reason;
                    return;
                }
            }
            auto src = fk::openScan(fk::pathFromUtf8(path));
            if (!src) {
                res->error = errText(src.error());
                return;
            }
            res->info = (*src)->info();
            res->meta = (*src)->metadata();
            res->iccSha =
                res->info.icc.empty() ? "" : fk::sha256Hex(res->info.icc.data(), res->info.icc.size());
            // the whole file is hashed once at import (streamed), so later checks see any change; audit R6:
            // a hash that fails is an error shown to the user, never an empty fingerprint stored silently
            auto fp = failFingerprint
                          ? fk::Result<fk::Fingerprint>(fk::makeError(fk::Errc::io_read, "test: read error"))
                          : fk::fingerprintFile(fk::pathFromUtf8(path), true, &ctx.cancel);
            if (ctx.cancel.cancelled()) return;
            if (!fp) {
                res->error =
                    tr("The scan could not be read to the end to record its fingerprint (%1); it was "
                       "not detected.")
                        .arg(errText(fp.error()));
                return;
            }
            res->fp = *fp;
            auto proxy = fk::buildProxy(**src, 3000, ctx.cancel, [&](double f, std::string_view) {
                ctx.progress(0.5 * f, tr("Reading"));
            });
            if (!proxy) {
                res->error = errText(proxy.error());
                return;
            }
            {
                DisplayConverter conv;
                if (conv.init(withAssumedIcc(res->info, assumed))) {
                    res->display = conv.convertProxy(*proxy);
                    res->displayProfile = conv.profileId();
                }
                res->proxyScale = proxy->scale;
                QMetaObject::invokeMethod(
                    uiThread,
                    [showProxy, img = res->display, prof = res->displayProfile, info = res->info,
                     scale = res->proxyScale]() { showProxy(img, prof, info, scale); },
                    Qt::QueuedConnection);
            }
            fk::DetectParams p;
            p.expectedCount = expected;
            p.safetyMarginPx = safety;
            p.tmpl = tmpl.get();
            p.perspective = anyAngle;
            auto det = fk::detectPrints(**src, *proxy, p, ctx.cancel, [&](double f, std::string_view) {
                ctx.progress(0.5 + 0.5 * f, tr("Detecting"));
            });
            if (!det) {
                res->error = errText(det.error());
                return;
            }
            res->det = std::move(*det);
            res->ok = true;
        },
        [this, res, scanId, snap, run, replaceManual, step](const JobOutcome& o) -> JobDone {
            fk::ScanRecord* s = findScan(scanId);
            if (!s || !sameProject(snap)) return JobApply::outdated; // scan removed or project replaced
            const auto latest = detectRuns_.find(scanId);
            if (latest == detectRuns_.end() || latest->second.number != run) return JobApply::outdated;
            detectRuns_.erase(latest);
            detectJobs_.erase(scanId);
            ScanRuntime& r = rt_[scanId];
            const auto stateShown = [&] { // #186: the rail's buttons follow the current scan's state
                rebuildModels();
                if (curScan_ == scanId) Q_EMIT currentChanged();
            };
            if (step == DetectStep::scan && (o.cancelled || !res->ok || !sameScan(snap) || readOnly_))
                dropDetectStep(scanId); // nothing is applied
            if (o.cancelled) {
                r.state = s->items.empty() ? QStringLiteral("error") : QStringLiteral("ready");
                r.error = tr("Canceled");
                stateShown();
                return JobApply::applied;
            }
            if (!res->ok) {
                r.state = res->changed ? QStringLiteral("changed") : QStringLiteral("error");
                r.error = res->error;
                s->changed = res->changed;
                s->changeReason = res->changeReason;
                notify(tr("%1: %2").arg(QFileInfo(toQ(s->path)).fileName(), res->error),
                       QStringLiteral("error"));
                stateShown();
                // A-Q-L3: the canvas reads its status again (it showed "Loading…" for a scan that failed)
                if (curScan_ == scanId) Q_EMIT scanImageChanged(toQ(scanId));
                return {JobApply::failed, res->error};
            }
            if (!sameScan(snap)) {
                // the prints of this scan were edited while detection ran: never replace newer edits
                r.state = QStringLiteral("ready");
                stateShown();
                notify(tr("%1: you edited prints while detection was running, so its result wasn’t applied. "
                          "Detect again to replace them.")
                           .arg(QFileInfo(toQ(s->path)).fileName()),
                       QStringLiteral("warning"));
                return JobApply::outdated;
            }
            if (readOnly_) { // the library was taken over while detecting
                r.state = QStringLiteral("ready");
                stateShown();
                notify(
                    tr("%1: detection finished, but the project is now open read-only; nothing was changed.")
                        .arg(QFileInfo(toQ(s->path)).fileName()),
                    QStringLiteral("warning"));
                return JobApply::outdated;
            }
            fk::RedetectOptions opt;
            opt.replaceManual = replaceManual;
            // F17 H2: prints that are not found again are removed only when the user says so
            const fk::RedetectResult plan = fk::mergeRedetection(s->items, res->det.items, opt);
            // RFC-0019: choosing the source of a file, perhaps of many at once, replaces what was only
            // detected
            const fk::ItemDataSummary& lost = plan.removedData;
            const bool nothingLost = step == DetectStep::source && !res->det.items.empty() &&
                                     !lost.hasUserData() && lost.reviewed == 0 && lost.excluded == 0;
            if (!plan.removedIds.empty() && !nothingLost) {
                pendingRedetect_[scanId] = {res,
                                            opt,
                                            projectGen_,
                                            plan.removedIds,
                                            plan.removedData,
                                            static_cast<int>(res->det.items.size()),
                                            step};
                r.state = QStringLiteral("ready");
                stateShown();
                Q_EMIT redetectReviewChanged();
                return JobApply::applied;
            }
            applyDetection(scanId, *res, opt, step);
            return JobApply::applied;
        },
        scanWorkBytes(*s), priority);
}

void AppController::applyDetection(const std::string& scanId, const DetectResult& res,
                                   const fk::RedetectOptions& o, DetectStep detectStep) {
    fk::ScanRecord* s = findScan(scanId);
    if (!s) return;
    ScanRuntime& r = rt_[scanId];
    s->info = res.info;
    s->info.icc.clear();
    s->iccSha256 = res.iccSha;
    s->fingerprint = res.fp;
    s->detectedAt = fk::isoDateTimeNowUtc();
    s->dpiUsed = res.det.dpiUsed;
    s->proxyScale = res.proxyScale;
    s->warnings = res.det.warnings;
    // F17 H2: prints found again keep their id and everything recorded for them (mergeRedetection); the
    // boundaries a detection replaced are one undo step of that print
    const std::vector<fk::ItemRecord> before = s->items;
    fk::RedetectResult m = fk::mergeRedetection(before, res.det.items, o);
    for (const auto& id : m.removedIds) {
        invalidateItem(id);
        undo_.erase(id);
        detected_.erase(id);
        relinkChecks_.erase(id);
    }
    const std::set<std::string> changed(m.changedIds.begin(), m.changedIds.end());
    const OneUndoStep step(*this);
    for (const auto& pair : m.plan.matched) {
        const fk::ItemRecord& was = before[pair.oldIndex];
        const fk::DetectedItem& d = res.det.items[pair.foundIndex];
        detected_[was.itemId] = {d.outer, d.inner};
        if (!changed.count(was.itemId)) continue;
        invalidateItem(was.itemId);
        if (detectStep != DetectStep::prints) continue; // #171: the scan's step holds the prints of before
        addStep(*s, was.itemId, snap(was));
    }
    // UX-08: new prints get the default mask for new prints (natural blend unless set otherwise), in mm when
    // the DPI is reliable
    const fk::MaskChoice newMask =
        fk::naturalBlend(maskModeOf(settings_.value("newPrintMask").toString()), dpiReliable(*s));
    const std::set<std::string> added(m.addedIds.begin(), m.addedIds.end());
    const QString now = toQ(fk::isoDateTimeNowUtc());
    for (auto& it : m.items) {
        if (added.count(it.itemId)) {
            it.composite.mask = newMask;
            it.composite.maskSet = true;
            detected_[it.itemId] = {it.outer, it.inner};
        } else if (changed.count(it.itemId) && isLibrary()) { // U020: the library sorts by edit time
            it.library.editedAt = toStd(now);
            ++it.library.editCount;
        }
    }
    s->items = std::move(m.items);
    ++scanGen_[scanId];
    fk::updateCountWarning(*s); // the count setting may have changed while detection ran (UX-01)
    selection_.erase(std::remove_if(selection_.begin(), selection_.end(),
                                    [&](const std::string& id) { return item(id) == nullptr; }),
                     selection_.end());
    // FK-011: a proxy converted for a display profile that is no longer current is not shown
    // (nor one of an untagged file made before "Read as" was changed)
    const bool staleReading = res.info.icc.empty() && res.readAs != readAsIdOf(*s, settings_);
    const bool staleDisplay = staleReading || res.displayProfile != currentDisplayProfile().id;
    r.display = staleDisplay ? QImage() : res.display;
    r.meta = res.meta;
    r.metaKnown = true;
    r.profileFitsPng = profileFitsPng(res.info);
    r.proxyScale = res.proxyScale;
    if (!staleDisplay) r.thumb = boxDownscale(res.display, kThumbLong);
    r.state = QStringLiteral("ready");
    r.error.clear();
    r.rev = nextThumbRev();
    refreshItemThumbs(scanId);
    if (staleDisplay && curScan_ == scanId)
        loadPreview(scanId, 1, true);
    else if (staleReading)
        loadPreview(scanId, 0, false);
    dirty_ = true;
    if (recoveryTimer_) recoveryTimer_->start();
    if (curScan_ == scanId && !s->items.empty() && item(curItem_) == nullptr)
        curItem_ = s->items.front().itemId;
    rebuildModels();
    Q_EMIT projectChanged();
    Q_EMIT selectionChanged();
    Q_EMIT currentChanged();
    Q_EMIT scanImageChanged(toQ(scanId));
    const QString name = QFileInfo(toQ(s->path)).fileName();
    if (!m.removedIds.empty() || o.keepUnmatched) {
        const int kept = static_cast<int>(m.plan.unmatchedOld.size() - m.removedIds.size());
        if (kept > 0)
            notify(tr("%1: %n print(s) not found again were kept as they were.", nullptr, kept).arg(name));
        if (!m.removedIds.empty())
            notify(tr("%1: %n print(s) not found again were removed.", nullptr,
                      static_cast<int>(m.removedIds.size()))
                       .arg(name));
    }
    if (s->captureSource == "phone" ? !s->correctPerspective
                                    : !s->captureSource.empty() && !res.perspective && !res.wasAngled)
        for (auto& it : s->items)
            if (it.perspective) {
                it.perspective = false;
                invalidateItem(it.itemId);
            }
    bool flipped = false;
    if (res.perspective) {
        // prints whose boundaries were set by hand keep them: those at an angle are corrected as well
        int corrected = 0;
        for (auto& it : s->items) {
            if (!it.perspective && it.outerSource == fk::BoundarySource::manual &&
                fk::perspectiveAngle(it.outer.quad) >= fk::kTiltedPrintAngle) {
                if (detectStep == DetectStep::prints) pushUndo(it);
                flipped = true;
                it.perspective = true;
                invalidateItem(it.itemId);
            }
            corrected += it.perspective ? 1 : 0;
        }
        if (corrected > 0)
            notify(tr("%1: perspective corrected for %n print(s).", nullptr, corrected).arg(name));
        else if (!changed.empty() || !added.empty() || !m.removedIds.empty()) // #152
            notify(
                tr("%1: the boundaries were updated. No print needed its perspective corrected.").arg(name));
        else if (!s->items.empty())
            notify(tr("%1: no print here was photographed at an angle.").arg(name));
    }
    if (detectStep == DetectStep::scan && !flipped && changed.empty() && added.empty() &&
        m.removedIds.empty() && dropDetectStep(scanId)) {
        endedUnchanged_ = {curScan_, undoSeq_, {}};
        endedUnchanged_.since.start();
    }
    for (const auto& w : s->warnings) {
        const QString q = toQ(w);
        if (q.startsWith(QLatin1String("count_mismatch")))
            notify(tr("%1: found %2 prints, expected %3. Review the scan.")
                       .arg(name)
                       .arg(s->items.size())
                       .arg(s->expectedCount),
                   QStringLiteral("warning"));
        else if (q.startsWith(QLatin1String("possible_missed")))
            notify(tr("%1: found %2 prints. %3 more objects might be prints. Review the scan.")
                       .arg(name)
                       .arg(s->items.size())
                       .arg(q.section(QLatin1Char(' '), 1).toInt()),
                   QStringLiteral("warning"));
        // no_prints_found: no toast (owner, 2026-12-18): the scan's thumbnail carries a warning triangle
    }
}

QString AppController::dataLossText(const fk::ItemDataSummary& d) const {
    QStringList parts;
    if (d.rated > 0) parts << tr("ratings of %n print(s)", nullptr, d.rated);
    if (d.picked > 0) parts << tr("pick or reject flags of %n print(s)", nullptr, d.picked);
    if (d.labelled > 0) parts << tr("labels of %n print(s)", nullptr, d.labelled);
    if (d.ordered > 0) parts << tr("the manual order of %n print(s)", nullptr, d.ordered);
    if (d.exported > 0) parts << tr("exports of %n print(s)", nullptr, d.exported);
    if (d.relinked > 0) parts << tr("relinked graded files of %n print(s)", nullptr, d.relinked);
    if (d.finals > 0) parts << tr("final outputs of %n print(s)", nullptr, d.finals);
    if (d.strokes > 0) parts << tr("mask strokes of %n print(s)", nullptr, d.strokes);
    if (d.manual > 0) parts << tr("hand-edited boundaries of %n print(s)", nullptr, d.manual);
    if (parts.isEmpty()) return tr("their detected boundaries only (no ratings, labels, exports or relinks)");
    return parts.join(tr(", "));
}

QVariantMap AppController::scanDataInfo(const QString& scanId) const {
    return scansDataInfo(scanId.isEmpty() ? QStringList() : QStringList{scanId});
}

QVariantMap AppController::scansDataInfo(const QStringList& scanIds) const {
    fk::ItemDataSummary d;
    int scans = 0, withPrints = 0;
    QString name;
    for (const auto& s : project_.scans) {
        if (!scanIds.isEmpty() && !scanIds.contains(toQ(s.scanId))) continue;
        ++scans;
        if (!s.items.empty()) ++withPrints;
        d += fk::summarizeItemData(s.items);
        if (scanIds.size() == 1) name = QFileInfo(toQ(s.path)).fileName();
    }
    return {{"name", name},
            {"scans", scans},
            {"scansWithPrints", withPrints},
            {"prints", d.prints},
            {"rated", d.rated},
            {"picked", d.picked},
            {"labelled", d.labelled},
            {"ordered", d.ordered},
            {"exported", d.exported},
            {"relinked", d.relinked},
            {"finals", d.finals},
            {"strokes", d.strokes},
            {"manual", d.manual},
            {"userData", d.hasUserData()},
            {"lossText", dataLossText(d)}};
}

QVariantMap AppController::redetectReview() const {
    for (const auto& [id, pr] : pendingRedetect_) {
        const fk::ScanRecord* s = findScan(id);
        if (!s || pr.project != projectGen_) continue;
        const QString name = QFileInfo(toQ(s->path)).fileName();
        const int removed = static_cast<int>(pr.removedIds.size());
        return {{"scanId", toQ(id)},
                {"name", name},
                {"found", pr.found},
                {"prints", static_cast<int>(s->items.size())},
                {"removed", removed},
                {"userData", pr.removedData.hasUserData()},
                {"message",
                 tr("Detecting “%1” again found %2 print(s). %n of its current prints were not found again. "
                    "Removing them loses %3.",
                    nullptr, removed)
                     .arg(name)
                     .arg(pr.found)
                     .arg(dataLossText(pr.removedData))}};
    }
    return {};
}

void AppController::resolveRedetection(const QString& scanId, const QString& choice) {
    const std::string id = toStd(scanId);
    auto f = pendingRedetect_.find(id);
    if (f == pendingRedetect_.end()) return;
    PendingRedetect pr = std::move(f->second);
    pendingRedetect_.erase(f);
    Q_EMIT redetectReviewChanged();
    const fk::ScanRecord* s = findScan(id);
    if (!s || pr.project != projectGen_) return;
    const QString name = QFileInfo(toQ(s->path)).fileName();
    if (choice != QLatin1String("remove") && choice != QLatin1String("keep")) {
        notify(tr("%1: the new detection was not applied; the prints are unchanged.").arg(name));
        if (pr.step == DetectStep::scan) dropDetectStep(id);
        if (pr.step == DetectStep::source) dropSourceStep(id);
        return;
    }
    if (!canEdit()) return;
    fk::RedetectOptions o = pr.options;
    o.keepUnmatched = choice == QLatin1String("keep");
    // the prints may have changed while the user was asked: never remove others than those named
    if (!o.keepUnmatched &&
        fk::mergeRedetection(s->items, pr.result->det.items, o).removedIds != pr.removedIds) {
        notify(tr("%1: the prints changed while detection was running, so nothing was removed. Detect again "
                  "to see the new result.")
                   .arg(name),
               QStringLiteral("warning"));
        if (pr.step == DetectStep::scan) dropDetectStep(id);
        return;
    }
    applyDetection(id, *pr.result, o, pr.step);
}

void AppController::loadPreview(const std::string& scanId, int priority, bool forDisplay) {
    const fk::ScanRecord* s = findScan(scanId);
    if (!s) return;
    ScanRuntime& r = rt_[scanId];
    if (r.state == QLatin1String("loading")) {
        // already opening: wanted for the thumbnails too (kept when the scan is left), or wanted first now
        if (auto f = openJobs_.find(scanId); f != openJobs_.end()) {
            f->second.forDisplay = f->second.forDisplay && forDisplay;
            if (priority > 0) jobs_->raise(f->second.id, priority);
        }
        return;
    }
    r.state = QStringLiteral("loading");
    ++previewDecodes_; // U020 diagnostics (self-test: the grid never decodes every scan)
    const std::string path = s->path;
    const fk::Fingerprint known = s->fingerprint;
    auto res = std::make_shared<DetectResult>();
    const JobSnapshot snap = snapshotFor(scanId, {});
    res->readAs = readAsIdOf(*s, settings_);
    const std::vector<uint8_t> assumed = standardIcc(res->readAs); // F12 (U066)
    auto self = std::make_shared<int>(0);
    *self = jobs_->start(
        Lane::detect, tr("Opening %1").arg(QFileInfo(toQ(path)).fileName()),
        [res, path, known, assumed](JobContext& ctx) {
            // FK-007: verify the file against its fingerprint (streamed, off the UI thread) before showing it
            if (!known.quickSha256.empty()) {
                const fk::IdentityCheck c =
                    fk::verifyFileIdentity(fk::pathFromUtf8(path), known, &ctx.cancel);
                if (c.state != fk::Identity::same || c.reason == "cancelled") {
                    res->error = scanChangeText(c.reason);
                    res->changed = c.state == fk::Identity::changed;
                    res->changeReason = c.reason;
                    return;
                }
                // projects from before U007 have no whole-file hash: add it now, so later checks see every
                // change
                if (known.fullSha256.empty())
                    if (auto fh = fk::sha256File(fk::pathFromUtf8(path), &ctx.cancel)) res->fullSha256 = *fh;
            }
            auto src = fk::openScan(fk::pathFromUtf8(path));
            if (!src) {
                res->error = errText(src.error());
                return;
            }
            res->info = (*src)->info();
            res->meta = (*src)->metadata();
            auto proxy = fk::buildProxy(**src, 3000, ctx.cancel,
                                        [&](double f, std::string_view) { ctx.progress(f, tr("Reading")); });
            if (!proxy) {
                res->error = errText(proxy.error());
                return;
            }
            DisplayConverter conv;
            if (conv.init(withAssumedIcc(res->info, assumed))) {
                res->display = conv.convertProxy(*proxy);
                res->displayProfile = conv.profileId();
            }
            res->proxyScale = proxy->scale;
            res->ok = true;
        },
        [this, res, scanId, snap, self](const JobOutcome& o) -> JobDone {
            if (!findScan(scanId) || !sameProject(snap)) return JobApply::outdated;
            // not the scan's opening any more: it was removed (and perhaps put back) meanwhile
            const auto f = openJobs_.find(scanId);
            if (f == openJobs_.end() || f->second.id != *self) return JobApply::outdated;
            const bool superseded = f->second.superseded;
            openJobs_.erase(f);
            ScanRuntime& r = rt_[scanId];
            // A-L-L1: a detection started meanwhile owns the state; it says "ready" (or why not) when it ends
            const bool detecting = detectJobs_.count(scanId) != 0;
            if (detecting && (o.cancelled || !res->ok || res->displayProfile != currentDisplayProfile().id))
                return o.cancelled ? JobDone(JobApply::applied) : JobDone(JobApply::outdated);
            if (o.cancelled) {
                r.state = QStringLiteral("pending");
                rebuildModels();
                // stopped because another scan was shown, and the user came back to it meanwhile
                if (superseded && curScan_ == scanId && r.display.isNull()) loadPreview(scanId, 1, true);
                return JobApply::applied;
            }
            if (!res->ok) {
                r.state = res->changed ? QStringLiteral("changed") : QStringLiteral("error");
                r.error = res->error;
                if (fk::ScanRecord* sr = findScan(scanId)) {
                    sr->changed = res->changed;
                    sr->changeReason = res->changeReason;
                }
                rebuildModels();
                if (curScan_ == scanId) Q_EMIT scanImageChanged(toQ(scanId)); // A-Q-L3: the canvas status
                return {JobApply::failed, res->error};
            }
            if (fk::ScanRecord* sr = findScan(scanId);
                sr && !res->fullSha256.empty() && sr->fingerprint.fullSha256.empty())
                sr->fingerprint.fullSha256 = res->fullSha256; // saved with the next save
            if (res->displayProfile != currentDisplayProfile().id) {
                // FK-011: converted for a display profile that is no longer current: read it again
                r.state = QStringLiteral("pending");
                if (curScan_ == scanId) loadPreview(scanId, 1, true);
                return JobApply::outdated;
            }
            if (const fk::ScanRecord* sr = findScan(scanId);
                !detecting && res->info.icc.empty() && res->readAs != readAsIdOf(*sr, settings_)) {
                r.state = QStringLiteral("pending"); // "Read as" was changed while it opened: once more
                loadPreview(scanId, curScan_ == scanId ? 1 : 0, curScan_ == scanId);
                return JobApply::outdated;
            }
            r.display = res->display;
            r.meta = res->meta;
            r.metaKnown = true;
            r.profileFitsPng = profileFitsPng(res->info);
            // U020: the photo's capture time when the scan file has one (never its scan date)
            if (fk::ScanRecord* sr = findScan(scanId);
                sr && isLibrary() && sr->library.capturedAt.empty() && !res->meta.dateTimeOriginal.empty())
                sr->library.capturedAt = exifToIso(res->meta.dateTimeOriginal);
            r.proxyScale = res->proxyScale;
            r.thumb = boxDownscale(res->display, kThumbLong);
            if (!detecting) r.state = QStringLiteral("ready");
            r.rev = nextThumbRev();
            // FK-005: counted in the cache budget (refreshItemThumbs); scans that are not on screen give
            // their proxy back first, least recently used first
            refreshItemThumbs(scanId);
            rebuildModels();
            Q_EMIT scanImageChanged(toQ(scanId));
            return JobApply::applied;
        },
        scanWorkBytes(*s), priority);
    openJobs_[scanId] = {*self, forDisplay};
}

void AppController::detectScan(const QString& scanId, const QString& templateName, bool replaceManual) {
    if (!canEdit()) return;
    std::shared_ptr<fk::Template> tmpl;
    if (!templateName.isEmpty()) {
        auto t = fk::loadTemplate(toPath(templateFile(templateName)));
        if (!t) {
            notify(tr("Cannot read the template: %1").arg(errText(t.error())), QStringLiteral("error"));
            return;
        }
        tmpl = std::make_shared<fk::Template>(*t);
    }
    fk::ScanRecord* s = findScan(toStd(scanId));
    if (!s) return;
    const bool step = !s->items.empty() || !s->detectedAt.empty(); // #176, #190: one undo step, there at once
    if (step) pushScanUndo(*s, true);
    startDetect(s->scanId, tmpl, replaceManual, false, step ? DetectStep::scan : DetectStep::prints);
    Q_EMIT currentChanged();
}

void AppController::correctPerspective(const QString& scanId) {
    fk::ScanRecord* s = findScan(toStd(scanId));
    if (!canEdit() || !s) return;
    const bool step = !s->items.empty() || !s->detectedAt.empty(); // #176, #190: one undo step, there at once
    if (step) pushScanUndo(*s, true);
    s->correctPerspective = true;
    startDetect(s->scanId, nullptr, false, true, step ? DetectStep::scan : DetectStep::prints);
    Q_EMIT currentChanged();
}

void AppController::setScanCount(const QString& scanId, bool autoCount, int expectedCount) {
    if (!canEdit()) return;
    fk::ScanRecord* s = findScan(toStd(scanId));
    if (!s) return;
    const int expected = expectedCount >= 1 && expectedCount <= 12 ? expectedCount : s->expectedCount;
    if (s->autoCount == autoCount && s->expectedCount == expected) return;
    pushScanUndo(*s); // #191
    s->autoCount = autoCount;
    s->expectedCount = expected; // kept while counting automatically, for when the switch is turned off
    fk::updateCountWarning(*s);  // no detection needed: the count only decides the warning
    touch(true);                 // unsaved change (recovery snapshot follows)
}

void AppController::setScanCounts(const QStringList& scanIds, bool autoCount, int expectedCount) {
    if (!canEdit()) return;
    const OneUndoStep step(*this);
    for (const QString& id : scanIds)
        setScanCount(id, autoCount, expectedCount);
}

void AppController::detectAllScans(const QString& templateName, bool replaceManual) {
    if (!canEdit()) return;
    QStringList ids;
    for (const auto& s : project_.scans)
        ids << toQ(s.scanId);
    detectScans(ids, templateName, replaceManual);
}

void AppController::detectScans(const QStringList& scanIds, const QString& templateName, bool replaceManual) {
    if (!canEdit()) return;
    const OneUndoStep step(*this);
    for (const QString& id : scanIds)
        detectScan(id, templateName, replaceManual);
}

void AppController::correctPerspectives(const QStringList& scanIds) {
    if (!canEdit()) return;
    const OneUndoStep step(*this);
    for (const QString& id : scanIds)
        correctPerspective(id);
}

// ---- selection
// ---------------------------------------------------------------------------------------------

void AppController::selectScan(const QString& scanId) {
    const std::string id = toStd(scanId);
    const fk::ScanRecord* s = findScan(id);
    if (!s) return;
    const std::string before = curScan_;
    curScan_ = id;
    scanSelection_.clear();
    if (!item(curItem_) || scanOf(curItem_) != s)
        curItem_ = s->items.empty() ? std::string() : s->items.front().itemId;
    selection_.clear();
    if (!curItem_.empty()) selection_.push_back(curItem_);
    reprioritiseOnScreen(before);
    ScanRuntime& r = rt_[id];
    if (r.display.isNull() && r.state != QLatin1String("detecting") && r.state != QLatin1String("missing") &&
        r.state != QLatin1String("changed"))
        loadPreview(id, 1, true);
    rebuildModels();
    Q_EMIT selectionChanged();
    Q_EMIT currentChanged();
    Q_EMIT scanImageChanged(scanId);
}

void AppController::selectScanInList(const QString& scanId, bool extend, bool toggle) {
    const std::string id = toStd(scanId);
    if (!findScan(id)) return;
    std::vector<std::string> chosen;
    QString current = scanId;
    if (extend && !curScan_.empty()) {
        bool inside = false;
        for (const auto& s : project_.scans) {
            const bool end = s.scanId == id || s.scanId == curScan_;
            if (inside || end) chosen.push_back(s.scanId);
            if (end) inside = !inside && id != curScan_;
        }
    } else if (toggle) {
        for (const QString& s : selectedScanIds())
            chosen.push_back(toStd(s));
        const auto at = std::find(chosen.begin(), chosen.end(), id);
        if (at == chosen.end())
            chosen.push_back(id);
        else if (chosen.size() > 1) {
            chosen.erase(at);
            current = id == curScan_ ? toQ(chosen.back()) : toQ(curScan_);
        }
    }
    selectScan(current); // one alone
    if (chosen.size() < 2) return;
    scanSelection_ = std::move(chosen);
    selection_.clear();
    for (const auto& s : project_.scans)
        if (std::find(scanSelection_.begin(), scanSelection_.end(), s.scanId) != scanSelection_.end())
            for (const auto& it : s.items)
                selection_.push_back(it.itemId);
    rebuildModels();
    Q_EMIT selectionChanged();
}

void AppController::reprioritiseOnScreen(const std::string& before) {
    if (before == curScan_) return;
    // audit-perf #3: the scan left behind no longer goes first; an opening only the canvas wanted stops
    if (auto f = openJobs_.find(before); f != openJobs_.end()) {
        if (f->second.forDisplay) {
            f->second.superseded = true;
            jobs_->cancel(f->second.id); // its `done` sets it back to "pending"
        } else
            jobs_->raise(f->second.id, -1); // still wanted for its thumbnails
    }
    if (auto f = detectJobs_.find(before); f != detectJobs_.end()) jobs_->raise(f->second, 0);
    // the scan on screen goes before everything queued on the detect lane
    if (auto f = openJobs_.find(curScan_); f != openJobs_.end()) jobs_->raise(f->second.id, 1);
    if (auto f = detectJobs_.find(curScan_); f != detectJobs_.end()) jobs_->raise(f->second, 1);
}

void AppController::selectItem(const QString& itemId, bool extend, bool toggle) {
    const std::string id = toStd(itemId);
    const fk::ScanRecord* s = scanOf(id);
    if (!s) return;
    std::string current = id;
    if (toggle) {
        auto it = std::find(selection_.begin(), selection_.end(), id);
        if (it != selection_.end() && selection_.size() > 1) {
            // taken out of the selection: a print that is still in it is the current one
            selection_.erase(it);
            const bool stays = std::find(selection_.begin(), selection_.end(), curItem_) != selection_.end();
            current = stays ? curItem_ : selection_.back();
            s = scanOf(current);
            if (!s) return;
        } else if (it == selection_.end())
            selection_.push_back(id);
    } else if (extend && !curItem_.empty()) {
        // range in filmstrip order
        std::vector<std::string> order;
        for (const auto& sc : project_.scans)
            for (const auto& it : sc.items)
                order.push_back(it.itemId);
        auto a = std::find(order.begin(), order.end(), curItem_),
             b = std::find(order.begin(), order.end(), id);
        if (a != order.end() && b != order.end()) {
            if (a > b) std::swap(a, b);
            selection_.assign(a, b + 1);
        }
    } else {
        selection_.assign(1, id);
    }
    const bool scanChanged = curScan_ != s->scanId;
    const std::string before = curScan_;
    curScan_ = s->scanId;
    curItem_ = current;
    scanSelection_.clear();
    reprioritiseOnScreen(before);
    ScanRuntime& r = rt_[curScan_];
    // audit-perf #3: projects open their scans when shown, so a print of a scan not read yet opens it too
    if (scanChanged && r.display.isNull() && r.state != QLatin1String("detecting") &&
        r.state != QLatin1String("missing") && r.state != QLatin1String("changed"))
        loadPreview(curScan_, 1, true);
    rebuildModels();
    Q_EMIT selectionChanged();
    Q_EMIT currentChanged();
    if (scanChanged) Q_EMIT scanImageChanged(toQ(curScan_));
}

void AppController::selectAllItems() {
    if (libraryShowsScans() && libraryGrid_ &&
        settings_.value("workspace").toString() == QLatin1String("library")) {
        const QStringList shown = libraryGrid_->ids();
        if (shown.isEmpty()) return;
        std::vector<std::string> all;
        for (const QString& id : shown)
            all.push_back(toStd(id));
        setScanSelection(std::move(all), shown.contains(toQ(curScan_)) ? toQ(curScan_) : shown.front());
        return;
    }
    selection_.clear();
    scanSelection_.clear();
    for (const auto& s : project_.scans)
        for (const auto& it : s.items)
            selection_.push_back(it.itemId);
    rebuildModels();
    Q_EMIT selectionChanged();
}

QStringList AppController::selectedItemIds() const {
    QStringList out;
    for (const auto& s : selection_)
        out << toQ(s);
    return out;
}

QStringList AppController::chosenPrintIds() const {
    if (!isLibrary() || settings_.value("workspace").toString() != QLatin1String("library"))
        return selectedItemIds();
    const QString scope = libraryView().value("mode").toString() == QLatin1String("single")
                              ? QStringLiteral("current")
                              : QStringLiteral("selection");
    if (!libraryShowsScans()) return libraryActsOn(scope);
    const QStringList scans = libraryScanIds(scope);
    QStringList out;
    for (const auto& s : project_.scans)
        if (scans.contains(toQ(s.scanId)))
            for (const auto& it : s.items)
                out << toQ(it.itemId);
    return out;
}

bool AppController::currentShown() const {
    if (!isLibrary() || !libraryGrid_ ||
        settings_.value("workspace").toString() != QLatin1String("library") ||
        libraryView().value("mode").toString() == QLatin1String("single"))
        return true;
    return libraryGrid_->ids().contains(toQ(libraryShowsScans() ? curScan_ : curItem_));
}

void AppController::stepItem(int delta) {
    std::vector<std::string> order;
    for (const auto& sc : project_.scans)
        for (const auto& it : sc.items)
            order.push_back(it.itemId);
    if (order.empty()) return;
    auto pos = std::find(order.begin(), order.end(), curItem_);
    int i = pos == order.end() ? 0 : static_cast<int>(pos - order.begin()) + delta;
    i = std::clamp(i, 0, static_cast<int>(order.size()) - 1);
    selectItem(toQ(order[static_cast<size_t>(i)]));
}

void AppController::stepScan(int delta) {
    if (project_.scans.empty()) return;
    int i = 0;
    for (size_t k = 0; k < project_.scans.size(); ++k)
        if (project_.scans[k].scanId == curScan_) i = static_cast<int>(k);
    i = std::clamp(i + delta, 0, static_cast<int>(project_.scans.size()) - 1);
    selectScan(toQ(project_.scans[static_cast<size_t>(i)].scanId));
}

// ---- edits / undo --------------------------------------------------------------------------------------

AppController::Snapshot AppController::snap(const fk::ItemRecord& it) const {
    return {
        it.outer, it.inner,          it.outerSource,       it.innerSource, it.upright,       it.reviewed,
        0,        it.composite.mask, it.composite.maskSet, it.excluded,    it.uprightSource, it.perspective};
}

void AppController::restore(fk::ItemRecord& it, const Snapshot& s) {
    it.outer = s.outer;
    it.inner = s.inner;
    it.outerSource = s.outerSource;
    it.innerSource = s.innerSource;
    it.upright = s.upright;
    it.uprightSource = s.uprightSource;
    it.reviewed = s.reviewed;
    it.excluded = s.excluded;
    it.perspective = s.perspective;
    it.composite.mask = s.mask;
    it.composite.maskSet = s.maskSet;
}

void AppController::pushUndo(fk::ItemRecord& it) {
    if (isLibrary()) { // U020: the library sorts by edit time and count
        it.library.editedAt = fk::isoDateTimeNowUtc();
        ++it.library.editCount;
    }
    if (const fk::ScanRecord* s = scanOf(it.itemId)) addStep(*s, it.itemId, snap(it));
}

void AppController::addStep(const fk::ScanRecord& scan, const std::string& itemId, Snapshot before) {
    before.seq = undoGroup_ ? undoGroup_ : ++undoSeq_;
    auto& u = undo_[itemId];
    u.undo.push_back(std::move(before));
    if (u.undo.size() > 100) u.undo.erase(u.undo.begin());
    u.redo.clear();
    // a scan's steps and its prints' are one history: what was taken back before a new step is given up
    if (const auto f = scanUndo_.find(scan.scanId); f != scanUndo_.end()) f->second.redo.clear();
}

void AppController::stepItems(quint64 seq, bool forward) {
    std::set<std::string> scans;
    std::vector<std::string> ids;
    for (auto& s : project_.scans)
        for (auto& it : s.items) {
            const auto f = undo_.find(it.itemId);
            if (f == undo_.end()) continue;
            auto& from = forward ? f->second.redo : f->second.undo;
            auto& to = forward ? f->second.undo : f->second.redo;
            if (from.empty() || from.back().seq != seq) continue; // edited since: that step comes first
            Snapshot now = snap(it);
            now.seq = seq;
            to.push_back(now);
            restore(it, from.back());
            from.pop_back();
            invalidateItem(it.itemId);
            scans.insert(s.scanId);
            ids.push_back(it.itemId);
        }
    if (ids.empty()) return;
    for (const auto& id : scans)
        refreshItemThumbs(id);
    touch(false);
    for (const auto& id : ids)
        Q_EMIT geometryChanged(toQ(id));
}

void AppController::stepAll(quint64 seq, bool forward) {
    for (auto& s : project_.scans) {
        const auto f = scanUndo_.find(s.scanId);
        if (f == scanUndo_.end()) continue;
        auto& from = forward ? f->second.redo : f->second.undo;
        auto& to = forward ? f->second.undo : f->second.redo;
        if (from.empty() || from.back().seq != seq) continue; // changed since: that step comes first
        const ScanStep step = std::move(from.back());
        from.pop_back();
        to.push_back(stepOf(s, step.prints != nullptr));
        to.back().seq = seq;
        restoreScan(s, step);
    }
    stepItems(seq, forward);
}

bool AppController::canUndo() const {
    if (readOnly_) return false;
    auto it = undo_.find(curItem_);
    auto sc = scanUndo_.find(curScan_);
    return (it != undo_.end() && !it->second.undo.empty() && item(curItem_)) ||
           (sc != scanUndo_.end() && !sc->second.undo.empty()) || libraryStepFor(libraryUndo_) ||
           canUndoRemoveScan();
}
bool AppController::canRedo() const {
    if (readOnly_) return false;
    auto it = undo_.find(curItem_);
    auto sc = scanUndo_.find(curScan_);
    return (it != undo_.end() && !it->second.redo.empty() && item(curItem_)) ||
           (sc != scanUndo_.end() && !sc->second.redo.empty()) || libraryStepFor(libraryRedo_);
}

void AppController::pushLibraryStep(std::vector<LibraryMetaChange> changes) {
    if (changes.empty()) return;
    const QString ws = settings_.value(QStringLiteral("workspace")).toString() == QLatin1String("edit")
                           ? QStringLiteral("edit")
                           : QStringLiteral("library");
    libraryUndo_.push_back({++undoSeq_, ws, std::move(changes)});
    if (libraryUndo_.size() > 100) libraryUndo_.erase(libraryUndo_.begin());
    libraryRedo_.clear();
}

const AppController::LibraryStep* AppController::libraryStepFor(const std::vector<LibraryStep>& steps) const {
    if (steps.empty()) return nullptr;
    const LibraryStep& s = steps.back();
    const QString ws = settings_.value(QStringLiteral("workspace")).toString() == QLatin1String("edit")
                           ? QStringLiteral("edit")
                           : QStringLiteral("library");
    if (s.workspace == ws) return &s;
    for (const auto& c : s.changes)
        if ((!curItem_.empty() && c.id == curItem_) || (!curScan_.empty() && c.id == curScan_)) return &s;
    return nullptr;
}

void AppController::applyLibraryStep(const LibraryStep& step, bool forward) {
    for (const auto& c : step.changes) {
        fk::LibraryMeta* m = metaOf(project_, c.id);
        if (!m) continue; // removed since (its scan): nothing to put back
        const fk::LibraryMeta& v = forward ? c.after : c.before;
        m->rating = v.rating;
        m->pick = v.pick;
        m->colorLabel = v.colorLabel;
        m->textLabels = v.textLabels;
    }
    touch(false);
}

// One history per scan view: the current print's steps and the scan's steps (UX-04 rotation) interleave by
// `seq`. Undo takes the most recent; redo the most recently undone.
void AppController::undo() {
    if (!canEdit()) return;
    // #176: meant for the detection that was on the screen a moment ago, not for the step before it
    const EndedRun ended = std::exchange(endedUnchanged_, {});
    if (!ended.scanId.empty() && ended.scanId == curScan_ && ended.seq == undoSeq_ &&
        ended.since.elapsed() < kUndoMeantForRunMs) {
        notify(tr("Detection had just finished without changing anything, so nothing was undone."));
        return;
    }
    const EndedRun stopped = std::exchange(stoppedByUndo_, {});
    if (!stopped.scanId.empty() && stopped.scanId == curScan_ && stopped.seq == undoSeq_ &&
        stopped.since.elapsed() < kUndoArrivedTwiceMs)
        return;
    fk::ItemRecord* it = findItemMut(curItem_);
    fk::ScanRecord* sc = findScan(curScan_);
    auto ui = undo_.find(curItem_);
    auto us = scanUndo_.find(curScan_);
    const quint64 si = it && ui != undo_.end() && !ui->second.undo.empty() ? ui->second.undo.back().seq : 0;
    const quint64 ss =
        sc && us != scanUndo_.end() && !us->second.undo.empty() ? us->second.undo.back().seq : 0;
    // #189: a scan removed since the last step here comes back first
    const LibraryStep* rated = libraryStepFor(libraryUndo_);
    if (canUndoRemoveScan() && removedScans_.back().seq > std::max({si, ss, rated ? rated->seq : 0})) {
        undoRemoveScan();
        return;
    }
    // ST-U049-3: a rating, pick or label step, when it is the newest
    if (const LibraryStep* ls = libraryStepFor(libraryUndo_); ls && ls->seq > std::max(si, ss)) {
        LibraryStep step = libraryUndo_.back();
        libraryUndo_.pop_back();
        applyLibraryStep(step, false);
        libraryRedo_.push_back(std::move(step));
        return;
    }
    const bool running = detectJobs_.count(curScan_) != 0;
    if (const quint64 newest = std::max(si, ss)) stepAll(newest, false);
    if (running && detectJobs_.count(curScan_) == 0) {
        stoppedByUndo_ = {curScan_, undoSeq_, {}};
        stoppedByUndo_.since.start();
    }
}

void AppController::redo() {
    if (!canEdit()) return;
    fk::ItemRecord* it = findItemMut(curItem_);
    fk::ScanRecord* sc = findScan(curScan_);
    auto ui = undo_.find(curItem_);
    auto us = scanUndo_.find(curScan_);
    const quint64 none = std::numeric_limits<quint64>::max();
    const quint64 si =
        it && ui != undo_.end() && !ui->second.redo.empty() ? ui->second.redo.back().seq : none;
    const quint64 ss =
        sc && us != scanUndo_.end() && !us->second.redo.empty() ? us->second.redo.back().seq : none;
    if (const LibraryStep* ls = libraryStepFor(libraryRedo_); ls && ls->seq < std::min(si, ss)) {
        LibraryStep step = libraryRedo_.back();
        libraryRedo_.pop_back();
        applyLibraryStep(step, true);
        libraryUndo_.push_back(std::move(step));
        return;
    }
    if (const quint64 oldest = std::min(si, ss); oldest != none) stepAll(oldest, true);
}

AppController::ScanStep AppController::stepOf(const fk::ScanRecord& scan, bool withPrints) const {
    ScanStep step;
    step.rotation = scan.rotation;
    step.glareMarks = scan.glareMarks;
    step.captureSource = scan.captureSource;
    step.reduceGlare = scan.reduceGlare;
    step.correctPerspective = scan.correctPerspective;
    step.autoCount = scan.autoCount;
    step.expectedCount = scan.expectedCount;
    if (!withPrints) return step;
    step.prints = std::make_shared<const KeptScan>(keepScan(scan));
    if (const auto run = detectRuns_.find(scan.scanId); run != detectRuns_.end()) step.run = run->second;
    return step;
}

void AppController::pushScanUndo(const fk::ScanRecord& scan, bool withPrints) {
    for (const auto& it : scan.items) // before the prints are kept: see addStep
        if (const auto f = undo_.find(it.itemId); f != undo_.end()) f->second.redo.clear();
    auto& u = scanUndo_[scan.scanId];
    u.undo.push_back(stepOf(scan, withPrints));
    u.undo.back().seq = undoGroup_ ? undoGroup_ : ++undoSeq_;
    if (u.undo.size() > 100) u.undo.erase(u.undo.begin());
    u.redo.clear();
}

bool AppController::dropDetectStep(const std::string& scanId) {
    const fk::ScanRecord* s = findScan(scanId);
    const auto f = scanUndo_.find(scanId);
    if (!s || f == scanUndo_.end() || f->second.undo.empty()) return false;
    const ScanStep& last = f->second.undo.back();
    if (!last.prints || last.captureSource != s->captureSource) return false; // another step came after it
    findScan(scanId)->correctPerspective = last.correctPerspective;
    const bool current = endStepWithoutChange(scanId);
    Q_EMIT currentChanged();
    return current;
}

bool AppController::endStepWithoutChange(const std::string& scanId) {
    ScanStep& last = scanUndo_.at(scanId).undo.back();
    last.nothing = true;
    const quint64 seq = last.seq;
    const auto ofRun = [seq](const ScanStep& step) { return step.seq == seq; };
    for (const auto& entry : scanUndo_)
        for (const ScanStep& step : entry.second.undo)
            if (ofRun(step) && !step.nothing)
                return false; // #187: Undo in this scan takes back the others' change
    bool current = false;
    for (auto& entry : scanUndo_) {
        const size_t gone = std::erase_if(entry.second.undo, ofRun);
        current = current || (gone && entry.first == curScan_);
    }
    return current;
}

void AppController::dropSourceStep(const std::string& scanId) {
    fk::ScanRecord* s = findScan(scanId);
    const auto f = scanUndo_.find(scanId);
    if (!canEdit() || !s || f == scanUndo_.end() || f->second.undo.empty()) return;
    const ScanStep& last = f->second.undo.back();
    if (!last.prints || last.captureSource == s->captureSource) return; // another step came after it
    const ScanStep step = last;
    endStepWithoutChange(scanId);
    restoreScan(*s, step);
}

void AppController::restoreScan(fk::ScanRecord& scan, const ScanStep& step) {
    const std::string id = scan.scanId;
    if (scan.glareMarks != step.glareMarks) setGlareMarks(scan, step.glareMarks);
    const bool sourceStep = scan.captureSource != step.captureSource ||
                            scan.reduceGlare != step.reduceGlare ||
                            scan.correctPerspective != step.correctPerspective;
    scan.captureSource = step.captureSource;
    scan.reduceGlare = step.reduceGlare;
    scan.correctPerspective = step.correctPerspective;
    if (scan.autoCount != step.autoCount || scan.expectedCount != step.expectedCount) {
        scan.autoCount = step.autoCount;
        scan.expectedCount = step.expectedCount;
        fk::updateCountWarning(scan);
        touch(true);
    }
    if (step.prints) putPrintsBack(scan, step);
    if (sourceStep || step.prints) {
        touch(false);
        refreshGlare(id);
    }
    if (scan.rotation == step.rotation) return;
    scan.rotation = step.rotation;
    afterScanRotation(id);
}

void AppController::putPrintsBack(fk::ScanRecord& scan, const ScanStep& step) {
    const std::string id = scan.scanId;
    const KeptScan& kept = *step.prints;
    // a detection of the source taken back must not arrive any more, nor be asked about
    detectRuns_.erase(id);
    if (const auto job = detectJobs_.find(id); job != detectJobs_.end()) {
        const int running = job->second;
        detectJobs_.erase(job);
        jobs_->cancel(running);
        if (rt_[id].state == QLatin1String("detecting")) rt_[id].state = QStringLiteral("ready");
    }
    if (pendingRedetect_.erase(id)) Q_EMIT redetectReviewChanged();

    const std::vector<fk::ItemRecord> now = std::move(scan.items);
    scan.items = kept.scan.items;
    for (auto& it : scan.items) {
        const auto was = std::find_if(now.begin(), now.end(),
                                      [&](const fk::ItemRecord& n) { return n.itemId == it.itemId; });
        if (was == now.end()) continue;
        // what is no undo step of the print stays as it is now: rating, labels, exports, relinks
        fk::ItemRecord back = *was;
        back.cornerRadiusPx = it.cornerRadiusPx;
        back.detectedOuter = it.detectedOuter;
        back.detectedInner = it.detectedInner;
        back.filmType = it.filmType;
        back.confidence = it.confidence;
        back.outerConfidence = it.outerConfidence;
        back.innerConfidence = it.innerConfidence;
        back.reasons = it.reasons;
        restore(back, snap(it));
        it = std::move(back);
    }
    int gone = 0; // prints that go although the user worked on them: said, for Redo brings them back
    for (const auto& n : now) {
        invalidateItem(n.itemId);
        undo_.erase(n.itemId);
        detected_.erase(n.itemId);
        if (!item(n.itemId) && fk::summarizeItemData(n).hasUserData()) ++gone;
    }
    if (gone > 0)
        notify(tr("%1: %n print(s) you had worked on went away with this step; the opposite "
                  "step (Undo or Redo) brings them back.",
                  nullptr, gone)
                   .arg(QFileInfo(toQ(scan.path)).fileName()),
               QStringLiteral("warning"));
    for (const auto& it : scan.items)
        invalidateItem(it.itemId);
    for (const auto& [itemId, u] : kept.undo)
        undo_[itemId] = u;
    for (const auto& [itemId, dd] : kept.detected)
        detected_[itemId] = dd;
    scan.dpiUsed = kept.scan.dpiUsed;
    scan.warnings = kept.scan.warnings;
    fk::updateCountWarning(scan); // the count setting may have changed since
    ++scanGen_[id];
    selection_.erase(std::remove_if(selection_.begin(), selection_.end(),
                                    [&](const std::string& i) { return item(i) == nullptr; }),
                     selection_.end());
    if (curScan_ == id && item(curItem_) == nullptr) {
        curItem_ = scan.items.empty() ? std::string() : scan.items.front().itemId;
        if (selection_.empty() && !curItem_.empty()) selection_.push_back(curItem_);
    }
    refreshItemThumbs(id);
    if (step.run && !scan.missing && !scan.changed)
        startDetect(id, step.run->tmpl, step.run->replaceManual, step.run->perspective, step.run->step);
    rebuildModels();
    Q_EMIT selectionChanged();
    Q_EMIT currentChanged();
    Q_EMIT scanImageChanged(toQ(id));
}

void AppController::rotateScan(const QString& scanId, int delta) {
    if (!canEdit()) return;
    const std::string id = toStd(scanId);
    fk::ScanRecord* s = findScan(id);
    if (!s || ((delta % 4) + 4) % 4 == 0) return;
    pushScanUndo(*s);
    fk::rotateScanView(*s, delta);
    afterScanRotation(id);
}

void AppController::setScanColorReadAs(const QString& scanId, const QString& id) {
    // F12 (U066): how this untagged scan's colors are read ("" = the app's default)
    if (!canEdit()) return;
    fk::ScanRecord* s = findScan(toStd(scanId));
    if (!s || !scanUntagged(*s) || toQ(s->colorReadAs) == id) return;
    s->colorReadAs = toStd(id);
    touch(false);
    refreshScanColors(toStd(scanId));
}

void AppController::refreshScanColors(const std::string& onlyScan) {
    // the pictures of untagged scans are converted again with the new reading (canvas, thumbnails)
    for (const auto& sc : project_.scans) {
        if ((!onlyScan.empty() && sc.scanId != onlyScan) || !scanUntagged(sc)) continue;
        auto f = rt_.find(sc.scanId);
        if (f == rt_.end()) continue;
        ScanRuntime& r = f->second;
        cache_.erase("display:" + sc.scanId);
        r.itemThumbs.clear();
        if (r.state == QLatin1String("ready"))
            loadPreview(sc.scanId, sc.scanId == curScan_ ? 1 : 0, sc.scanId == curScan_);
    }
    for (const auto& [id, img] : compositePreviews_)
        cache_.erase("composite:" + id);
    compositePreviews_.clear();
    previewGen_.clear();
    rebuildModels();
    if (!curScan_.empty()) Q_EMIT scanImageChanged(toQ(curScan_));
}

void AppController::afterScanRotation(const std::string& scanId) {
    // the view only: no boundary, export record or file changes; thumbnails and the canvas turn at once
    rt_[scanId].rev = nextThumbRev();
    if (const fk::ScanRecord* s = findScan(scanId))
        diskThumbs_.setRotation(QStringLiteral("scan/") + toQ(scanId), s->rotation);
    touch(false);
    Q_EMIT scanImageChanged(toQ(scanId));
}

void AppController::commitShape(const std::string& itemId, bool outer, const fk::Shape& s0) {
    if (!canEdit()) return;
    fk::ScanRecord* scan = nullptr;
    fk::ItemRecord* it = findItemMut(itemId, &scan);
    if (!it || !fk::isValid(s0)) return;
    const auto d = detected_.find(itemId);
    const fk::Shape s =
        d != detected_.end() ? snapToDetected(s0, outer ? d->second.first : d->second.second) : s0;
    const fk::Shape& cur = outer ? it->outer : it->inner;
    if (cur == s) return; // nothing changed (e.g. a radius nudged across its axis): no undo step
    if (cur.kind == s.kind && cur.kind == fk::ShapeKind::quad) {
        bool same = true;
        for (int i = 0; i < 4; ++i)
            same = same && fk::norm(cur.quad.p[i] - s.quad.p[i]) < 1e-6;
        if (same) return; // a drag back to the start is not an undo step
    }
    pushUndo(*it);
    // W-6 remark (#76): the edited state follows the values — a boundary put back where detection (or the
    // template) placed it, corner by corner, typed as the field shows it (W-6c), dragged back or by a
    // double-click reset, is no longer "edited"
    const bool asDetected = d != detected_.end() && sameShape(outer ? d->second.first : d->second.second, s);
    const fk::BoundarySource src = asDetected ? detectedSource(*it) : fk::BoundarySource::manual;
    if (outer) {
        it->outer = s;
        it->outerSource = src;
    } else {
        it->inner = s;
        it->innerSource = src;
    }
    invalidateItem(itemId);
    if (scan) refreshItemThumbs(scan->scanId);
    touch(false);
    Q_EMIT geometryChanged(toQ(itemId));
}

void AppController::setOuter(const QString& itemId, const QVariantMap& shape) {
    fk::Shape s;
    if (shapeFromVariant(shape, s) && s.kind == fk::ShapeKind::quad) commitShape(toStd(itemId), true, s);
}

void AppController::setInner(const QString& itemId, const QVariantMap& shape) {
    fk::Shape s;
    if (shapeFromVariant(shape, s)) commitShape(toStd(itemId), false, s);
}

void AppController::setOuterNumeric(const QString& itemId, int corner, double x, double y) {
    const fk::ItemRecord* it = item(toStd(itemId));
    if (!it || corner < 0 || corner > 3) return;
    fk::Shape s = it->outer;
    s.quad.p[corner] = {x, y};
    if (fk::isConvex(s.quad))
        commitShape(it->itemId, true, s);
    else
        notify(tr("That corner would make the outline non-convex."), QStringLiteral("warning"));
}

void AppController::setInnerKind(const QString& itemId, const QString& kind) {
    const fk::ItemRecord* it = item(toStd(itemId));
    if (!it) return;
    const fk::RectI b = fk::boundingRect(it->inner);
    fk::Shape s;
    if (kind == QLatin1String("ellipse") && it->inner.kind == fk::ShapeKind::quad) {
        const fk::Vec2 c = fk::centroid(it->inner);
        const double r = 0.5 * std::min(b.w, b.h);
        s = fk::Shape::fromEllipse({c, r, r, 0});
    } else if (kind == QLatin1String("quad") && it->inner.kind == fk::ShapeKind::ellipse) {
        s = fk::Shape::fromQuad(fk::rectQuad(static_cast<double>(b.x), static_cast<double>(b.y),
                                             static_cast<double>(b.right()),
                                             static_cast<double>(b.bottom())));
    } else {
        return;
    }
    commitShape(it->itemId, false, s);
}

void AppController::resetToDetected(const QString& itemId) {
    if (!canEdit()) return;
    fk::ScanRecord* scan = nullptr;
    fk::ItemRecord* it = findItemMut(toStd(itemId), &scan);
    auto d = detected_.find(toStd(itemId));
    if (!it) return;
    if (d == detected_.end()) {
        notify(tr("The detected boundaries of %1 were not saved with this project. Detect the scan again to "
                  "get them.")
                   .arg(toQ(it->label)),
               QStringLiteral("warning"));
        return;
    }
    const fk::BoundarySource src = detectedSource(*it);
    if (it->outer == d->second.first && it->inner == d->second.second && it->outerSource == src &&
        it->innerSource == src)
        return; // already the detected boundaries: no undo step
    pushUndo(*it);
    it->outer = d->second.first;
    it->inner = d->second.second;
    it->outerSource = it->innerSource = src;
    invalidateItem(it->itemId);
    if (scan) refreshItemThumbs(scan->scanId);
    touch(false);
    Q_EMIT geometryChanged(itemId);
}

void AppController::resetOuterCorner(const QString& itemId, int corner) {
    const fk::ItemRecord* it = item(toStd(itemId));
    const auto d = detected_.find(toStd(itemId));
    if (!it || corner < 0 || corner > 3 || d == detected_.end() ||
        d->second.first.kind != fk::ShapeKind::quad)
        return;
    const fk::Vec2 p = d->second.first.quad.p[corner];
    const fk::Vec2 q = it->outer.quad.p[corner];
    if (std::abs(p.x - q.x) < 1e-9 && std::abs(p.y - q.y) < 1e-9) return; // already detected: no undo step
    setOuterNumeric(itemId, corner, p.x, p.y);
}

void AppController::snapOuter(const QString& itemId) {
    const fk::ItemRecord* it = item(toStd(itemId));
    const fk::ScanRecord* s = scanOf(toStd(itemId));
    if (!it || !s) return;
    if (fk::outlineEstimated(*it)) { // #147: nothing to snap to, and the outline is not shown
        notify(tr("The card of %1 runs out of the photo, so its outline cannot follow the edges.")
                   .arg(toQ(it->label)),
               QStringLiteral("warning"));
        return;
    }
    fk::DetectedItem seed;
    seed.outer = it->outer;
    seed.inner = it->inner;
    seed.cornerRadiusPx = it->cornerRadiusPx;
    const std::string path = s->path, id = it->itemId;
    const double dpi = s->dpiUsed > 0 ? s->dpiUsed : 600;
    const std::optional<fk::Shape> detected = it->detectedOuter; // #119: a side with no edge goes back out
    auto out = std::make_shared<std::optional<fk::DetectedItem>>();
    const JobSnapshot snap = snapshotFor(s->scanId, id);
    jobs_->start(
        Lane::io, tr("Snapping edges"),
        [seed, path, dpi, out, detected](JobContext& ctx) {
            auto src = fk::openScan(fk::pathFromUtf8(path));
            if (!src) return;
            auto r = fk::snapToEdges(**src, seed, dpi, ctx.cancel, detected ? &*detected : nullptr);
            if (r) *out = *r;
        },
        [this, out, id, snap](const JobOutcome& o) -> JobDone {
            if (o.cancelled) return JobApply::applied;
            if (!sameItem(snap)) return JobApply::outdated; // the outline was edited meanwhile: keep the edit
            if (!*out) {
                notify(tr("No clear paper edge near the current outline."), QStringLiteral("warning"));
                return {JobApply::failed, tr("No clear paper edge near the current outline.")};
            }
            commitShape(id, true, (*out)->outer);
            return JobApply::applied;
        });
}

void AppController::rotateUpright(const QString& itemId, int delta) {
    if (!canEdit()) return;
    fk::ScanRecord* scan = nullptr;
    fk::ItemRecord* it = findItemMut(toStd(itemId), &scan);
    if (!it || delta % 4 == 0) return; // audit L2: a full turn is no change and no undo step
    pushUndo(*it);
    it->upright = ((it->upright + delta) % 4 + 4) % 4;
    it->uprightSource = fk::UprightSource::manual; // M-10: a turn by hand survives Detect Again
    invalidateItem(it->itemId);
    if (scan)
        refreshItemThumbs(scan->scanId); // audit L2: filmstrip, library cell and disk thumbnail turn too
    touch(false);
}

// ---- UX-08: per-print mask ----------------------------------------------------------------------------

void AppController::setMask(const std::string& itemId, const fk::MaskChoice& m, bool undoStep) {
    if (!canEdit()) return;
    fk::ItemRecord* it = findItemMut(itemId);
    if (!it || (it->composite.maskSet && it->composite.mask == m)) return;
    if (undoStep) pushUndo(*it);
    it->composite.mask = m;
    it->composite.maskSet = true;
    invalidateItem(itemId); // the composite preview was computed with the old mask
    edgeChange_.erase(itemId);
    touch(false);
    Q_EMIT geometryChanged(toQ(itemId));
}

void AppController::setItemMaskMode(const QString& itemId, const QString& mode) {
    const fk::ScanRecord* s = scanOf(toStd(itemId));
    if (!s) return;
    // a mode comes with its natural-blend preset (hard edge: 0 px, the archival exact path)
    setMask(toStd(itemId), fk::naturalBlend(maskModeOf(mode), dpiReliable(*s)));
}

void AppController::setItemMaskWidth(const QString& itemId, double width) {
    const fk::ItemRecord* it = item(toStd(itemId));
    if (!it) return;
    fk::MaskChoice m = maskChoiceOf(*it, settings_);
    if (m.mode == fk::MaskMode::hard_edge) return;
    m.width = std::clamp(width, 0.0, m.mm ? 1.0 : 50.0);
    setMask(it->itemId, m);
}

void AppController::resetItemMask(const QString& itemId) {
    const fk::ItemRecord* it = item(toStd(itemId));
    const fk::ScanRecord* s = scanOf(toStd(itemId));
    if (!it || !s) return;
    setMask(it->itemId, fk::naturalBlend(maskChoiceOf(*it, settings_).mode, dpiReliable(*s)));
}

void AppController::beginMaskEdit(const QString& itemId) {
    if (const fk::ItemRecord* it = item(toStd(itemId)))
        maskEditStart_[it->itemId] = {it->composite.mask, it->composite.maskSet};
}

void AppController::setItemMaskWidthLive(const QString& itemId, double width) {
    const fk::ItemRecord* it = item(toStd(itemId));
    if (!it || !maskEditStart_.count(it->itemId)) return; // live changes only inside begin … end
    fk::MaskChoice m = maskChoiceOf(*it, settings_);
    if (m.mode == fk::MaskMode::hard_edge) return;
    m.width = std::clamp(width, 0.0, m.mm ? 1.0 : 50.0);
    setMask(it->itemId, m, false);
}

void AppController::endMaskEdit(const QString& itemId, bool commit) {
    if (readOnly_) { // nothing changed during the drag (setMask refused it)
        maskEditStart_.erase(toStd(itemId));
        return;
    }
    fk::ItemRecord* it = findItemMut(toStd(itemId));
    auto f = maskEditStart_.find(toStd(itemId));
    if (!it || f == maskEditStart_.end()) return;
    const auto [startMask, startSet] = f->second;
    maskEditStart_.erase(f);
    if (it->composite.mask == startMask && it->composite.maskSet == startSet) return; // nothing changed
    if (!commit) {
        // Esc: back to the value before the drag, no undo step
        it->composite.mask = startMask;
        it->composite.maskSet = startSet;
        invalidateItem(it->itemId);
        edgeChange_.erase(it->itemId);
        touch(false);
        Q_EMIT geometryChanged(itemId);
        return;
    }
    // one undo step for the whole drag: the state before it
    Snapshot before = snap(*it);
    before.mask = startMask;
    before.maskSet = startSet;
    if (const fk::ScanRecord* s = scanOf(it->itemId)) addStep(*s, it->itemId, before);
    touch(false);
}

int AppController::applyMaskToItems(const QString& fromItemId, const QStringList& itemIds) {
    // explicit batch (UX-08): the chosen prints take this print's mask; a width in mm stays in mm, so it
    // means the same physical edge on scans of other DPIs; on a scan without a reliable DPI a mm width is
    // converted at 300 dpi (resolveMask) — the right rail shows the resulting px
    const fk::ItemRecord* from = item(toStd(fromItemId));
    if (!from) return 0;
    if (!canEdit()) return 0;
    const fk::MaskChoice m = maskChoiceOf(*from, settings_);
    const OneUndoStep step(*this);
    int n = 0;
    for (const auto& id : itemIds) {
        const fk::ItemRecord* to = item(toStd(id));
        if (id == fromItemId || !to || (to->composite.maskSet && to->composite.mask == m)) continue;
        // this print shares the step, though it stays as it is: Undo looks at the current print's steps
        if (n == 0) pushUndo(*findItemMut(toStd(fromItemId)));
        setMask(toStd(id), m);
        ++n;
    }
    if (n > 0) notify(tr("Mask applied to %n print(s).", nullptr, n));
    return n;
}

void AppController::setReviewed(const QString& itemId, bool reviewed) {
    if (!canEdit()) return;
    fk::ItemRecord* it = findItemMut(toStd(itemId));
    if (!it || it->reviewed == reviewed) return;
    pushUndo(*it);
    it->reviewed = reviewed;
    touch(false);
}

void AppController::setReviewedWithSelection(const QString& itemId, bool reviewed) {
    if (!canEdit()) return;
    const std::string id = toStd(itemId);
    std::vector<std::string> ids{id};
    if (std::find(selection_.begin(), selection_.end(), id) != selection_.end()) ids = selection_;
    std::vector<fk::ItemRecord*> prints;
    for (const auto& i : ids)
        if (fk::ItemRecord* it = findItemMut(i)) prints.push_back(it);
    if (std::all_of(prints.begin(), prints.end(), [&](const auto* it) { return it->reviewed == reviewed; }))
        return;
    const OneUndoStep step(*this);
    for (fk::ItemRecord* it : prints) { // all share the step: Undo looks at the current print's steps
        pushUndo(*it);
        it->reviewed = reviewed;
    }
    touch(false);
}

void AppController::setPerspective(const QString& itemId, bool corrected) {
    if (!canEdit()) return;
    fk::ItemRecord* it = findItemMut(toStd(itemId));
    if (!it || it->perspective == corrected) return;
    pushUndo(*it);
    it->perspective = corrected;
    invalidateItem(it->itemId);
    touch(false);
}

void AppController::setCaptureSource(const QStringList& scanIds, const QString& source) {
    if (!canEdit()) return;
    static const QStringList known = {QString(), QStringLiteral("scan"), QStringLiteral("copy"),
                                      QStringLiteral("phone")};
    if (!known.contains(source)) return;
    std::vector<std::string> detect;
    bool changed = false;
    const OneUndoStep step(*this);
    for (const QString& id : scanIds) {
        fk::ScanRecord* s = findScan(toStd(id));
        if (!s || toQ(s->captureSource) == source) continue;
        const bool phone = source == QLatin1String("phone");
        const bool again = (phone || s->captureSource == "phone") && !s->missing && !s->changed;
        if (again) detect.push_back(s->scanId);
        pushScanUndo(*s, again);
        s->captureSource = toStd(source);
        if (phone) s->correctPerspective = true;
        changed = true;
    }
    if (!changed) return;
    touch(false);
    for (const QString& id : scanIds)
        refreshGlare(toStd(id));
    for (const auto& id : detect)
        startDetect(id, nullptr, false, source == QLatin1String("phone"), DetectStep::source);
}

void AppController::setPhonePerspective(const QStringList& scanIds, bool corrected) {
    if (!canEdit()) return;
    bool changed = false;
    const OneUndoStep step(*this);
    for (const QString& id : scanIds) {
        fk::ScanRecord* s = findScan(toStd(id));
        if (!s || s->captureSource != "phone") continue;
        if (s->correctPerspective != corrected) {
            pushScanUndo(*s);
            s->correctPerspective = corrected;
            changed = true;
        }
        for (auto& it : s->items) {
            const bool want = corrected && fk::perspectiveAngle(it.outer.quad) >= fk::kTiltedPrintAngle;
            if (it.perspective == want) continue;
            pushUndo(it);
            it.perspective = want;
            invalidateItem(it.itemId);
            changed = true;
        }
    }
    if (changed) touch(false);
}

void AppController::setReduceGlare(const QStringList& scanIds, bool on) {
    if (!canEdit()) return;
    bool changed = false;
    const OneUndoStep step(*this);
    for (const QString& id : scanIds) {
        fk::ScanRecord* s = findScan(toStd(id));
        if (!s || s->reduceGlare == on || (s->captureSource != "copy" && s->captureSource != "phone"))
            continue;
        pushScanUndo(*s);
        s->reduceGlare = on;
        changed = true;
    }
    if (!changed) return;
    touch(false);
    for (const QString& id : scanIds)
        refreshGlare(toStd(id));
}

void AppController::setGlareMarks(fk::ScanRecord& scan, fk::GlareMarks marks) {
    scan.glareMarks = std::move(marks);
    const std::string id = scan.scanId;
    touch(false);
    refreshGlare(id);
}

void AppController::addGlareMark(const std::string& scanId, const fk::Ellipse& mark) {
    fk::ScanRecord* s = findScan(scanId);
    if (!canEdit() || !s || !fk::isValid(fk::Shape::fromEllipse(mark))) return;
    pushScanUndo(*s);
    auto marks = s->glareMarks;
    marks.places.push_back(mark);
    setGlareMarks(*s, std::move(marks));
}

void AppController::removeGlareMark(const std::string& scanId, size_t index) {
    fk::ScanRecord* s = findScan(scanId);
    if (!canEdit() || !s || index >= s->glareMarks.places.size()) return;
    pushScanUndo(*s);
    auto marks = s->glareMarks;
    marks.places.erase(marks.places.begin() + static_cast<std::ptrdiff_t>(index));
    setGlareMarks(*s, std::move(marks));
}

void AppController::clearGlareMarks(const QString& scanId) {
    fk::ScanRecord* s = findScan(toStd(scanId));
    if (!canEdit() || !s || s->glareMarks.empty()) return;
    pushScanUndo(*s);
    setGlareMarks(*s, {});
}

void AppController::setGlareStrength(const QString& scanId, double strength) {
    fk::ScanRecord* s = findScan(toStd(scanId));
    strength = std::clamp(strength, 0.0, 1.0);
    if (!canEdit() || !s || s->glareMarks.empty() || s->glareMarks.strength == strength) return;
    pushScanUndo(*s);
    fk::GlareMarks marks = s->glareMarks;
    marks.strength = strength;
    setGlareMarks(*s, std::move(marks));
}

QStringList AppController::libraryScanIds(const QString& scope) const {
    if (libraryView().value("show").toString() == QLatin1String("scans"))
        return scope == QLatin1String("selection") ? selectedScans()
               : curScan_.empty()                  ? QStringList()
                                                   : QStringList{toQ(curScan_)};
    return scansOf(libraryActsOn(scope));
}

QStringList AppController::selectedScanIds() const {
    if (std::find(scanSelection_.begin(), scanSelection_.end(), curScan_) != scanSelection_.end()) {
        QStringList chosen; // whole files were chosen, perhaps without prints
        for (const auto& s : project_.scans)
            if (std::find(scanSelection_.begin(), scanSelection_.end(), s.scanId) != scanSelection_.end())
                chosen << toQ(s.scanId);
        return chosen;
    }
    QStringList out = scansOf(selectedItemIds());
    if (!curScan_.empty() && !out.contains(toQ(curScan_))) out = QStringList{toQ(curScan_)};
    return out;
}

QStringList AppController::scansOf(const QStringList& itemIds) const {
    std::unordered_set<std::string> wanted;
    for (const QString& id : itemIds)
        wanted.insert(toStd(id));
    QStringList out;
    for (const auto& s : project_.scans)
        if (std::any_of(s.items.begin(), s.items.end(),
                        [&](const fk::ItemRecord& it) { return wanted.count(it.itemId) > 0; }))
            out << toQ(s.scanId);
    return out;
}

QVariantMap AppController::sourceInfo(const QStringList& scanIds) const {
    const fk::ScanRecord* first = nullptr;
    // each switch is compared among the files that have it
    const fk::ScanRecord *phone = nullptr, *photo = nullptr;
    bool source = false, perspective = false, glare = false;
    for (const QString& id : scanIds) {
        const fk::ScanRecord* s = findScan(toStd(id));
        if (!s) continue;
        if (!first) first = s;
        source = source || s->captureSource != first->captureSource;
        if (s->captureSource == "phone") {
            if (!phone) phone = s;
            perspective = perspective || s->correctPerspective != phone->correctPerspective;
        }
        if (s->captureSource == "phone" || s->captureSource == "copy") {
            if (!photo) photo = s;
            glare = glare || s->reduceGlare != photo->reduceGlare;
        }
    }
    return {{"captureSource", first && !source ? toQ(first->captureSource) : QString()},
            {"correctPerspective", phone && !perspective && phone->correctPerspective},
            {"reduceGlare", photo && !glare && photo->reduceGlare},
            {"mixedSource", source},
            {"mixedPerspective", perspective},
            {"mixedGlare", glare},
            {"anyPhone", phone != nullptr},
            {"anyGlare", photo != nullptr}};
}

void AppController::setExcluded(const QString& itemId, bool excluded) {
    if (!canEdit()) return;
    fk::ItemRecord* it = findItemMut(toStd(itemId));
    if (!it || it->excluded == excluded) return;
    pushUndo(*it); // U040 (ST-U040-3): one undo step, so Undo never skips it and undoes an earlier edit
    it->excluded = excluded;
    touch(false);
}

void AppController::toggleExcludedSelection() {
    if (!canEdit()) return;
    const QStringList ids = chosenPrintIds();
    // one state for all of them: a mixed selection is excluded first
    setExcludedFor(ids, std::any_of(ids.begin(), ids.end(), [&](const QString& id) {
                       const fk::ItemRecord* it = item(toStd(id));
                       return it && !it->excluded;
                   }));
}

void AppController::setExcludedFor(const QStringList& itemIds, bool excluded) {
    if (!canEdit()) return;
    std::vector<fk::ItemRecord*> prints;
    for (const QString& id : itemIds)
        if (fk::ItemRecord* it = findItemMut(toStd(id))) prints.push_back(it);
    if (std::all_of(prints.begin(), prints.end(), [&](const auto* it) { return it->excluded == excluded; }))
        return;
    const OneUndoStep step(*this);
    for (fk::ItemRecord* it : prints) { // all share the step: Undo looks at the current print's steps
        pushUndo(*it);
        it->excluded = excluded;
    }
    touch(false);
}

void AppController::resetPrintsToDetected(const QStringList& itemIds) {
    if (!canEdit()) return;
    const OneUndoStep step(*this);
    for (const QString& id : itemIds)
        resetToDetected(id);
}

void AppController::reviewAndNext() {
    if (!curItem_.empty()) setReviewed(toQ(curItem_), true);
    stepItem(1);
}

// ---- models
// ------------------------------------------------------------------------------------------------

QString AppController::statusOf(const fk::ItemRecord& it) const {
    return confidenceClass(it.confidence);
}

void AppController::rebuildModels() {
    std::vector<ScanRow> srows;
    std::vector<ItemRow> irows;
    srows.reserve(project_.scans.size());
    const QStringList chosenScans = selectedScanIds();
    const std::unordered_set<std::string> selected(selection_.begin(), selection_.end());
    for (const auto& s : project_.scans) {
        const ScanRuntime* r = nullptr;
        if (auto f = rt_.find(s.scanId); f != rt_.end()) r = &f->second;
        ScanRow row;
        row.scanId = toQ(s.scanId);
        row.name = QFileInfo(toQ(s.path)).fileName();
        row.path = toQ(s.path);
        if (s.info.width > 0) {
            row.sizeText = QStringLiteral("%1 × %2").arg(s.info.width).arg(s.info.height);
            row.depthText = tr("%1-bit").arg(s.info.bitsPerSample);
            row.iccText = s.info.iccDescription.empty() ? tr("Untagged") : toQ(s.info.iccDescription);
            row.dpiText = s.info.dpiX > 0 ? tr("%1 dpi").arg(std::lround(s.info.dpiX)) : tr("DPI unknown");
        }
        row.state = r ? r->state : QStringLiteral("pending");
        if (s.missing) row.state = QStringLiteral("missing");
        row.error = r ? r->error : QString();
        row.thumb = QStringLiteral("image://fk/scan/%1?%2").arg(row.scanId).arg(r ? r->rev : 0);
        row.itemCount = static_cast<int>(s.items.size());
        for (const auto& it : s.items)
            if (needsReview(it) && !it.excluded) ++row.needReview;
        row.current = s.scanId == curScan_;
        row.selected = row.current || chosenScans.contains(row.scanId);
        for (const auto& it : s.items) {
            ItemRow ir;
            ir.itemId = toQ(it.itemId);
            ir.scanId = row.scanId;
            ir.label = toQ(it.label);
            ir.scanName = row.name;
            ir.filmType = toQ(it.filmType);
            ir.thumb = QStringLiteral("image://fk/item/%1?%2").arg(ir.itemId).arg(r ? r->rev : 0);
            ir.confidence = confidenceClass(it.confidence);
            ir.detection =
                it.outerSource == fk::BoundarySource::manual || it.innerSource == fk::BoundarySource::manual
                    ? QStringLiteral("manual")
                    : sourceName(it.outerSource);
            ir.reviewed = it.reviewed;
            ir.excluded = it.excluded;
            ir.exported = !it.edits.empty();
            ir.relinked = std::any_of(it.edits.begin(), it.edits.end(),
                                      [](const fk::EditVersion& e) { return !e.relinkedPath.empty(); });
            ir.composited = !it.composite.lastOutput.empty();
            ir.finalExported = !it.finalExport.empty();
            ir.current = it.itemId == curItem_;
            ir.selected = selected.count(it.itemId) > 0;
            ir.edits = static_cast<int>(it.edits.size());
            ir.rating = it.library.rating;
            ir.pick = toQ(it.library.pick);
            ir.colorLabel = toQ(it.library.colorLabel);
            irows.push_back(std::move(ir));
        }
        srows.push_back(std::move(row));
    }
    scans_->setRows(std::move(srows));
    items_->setRows(std::move(irows));
    rebuildLibraryGrid(); // U020
}

void AppController::refreshItemThumbs(const std::string& scanId) {
    auto f = rt_.find(scanId);
    const fk::ScanRecord* s = findScan(scanId);
    if (!s) return;
    if (f == rt_.end() || f->second.display.isNull()) {
        followDiskItemThumbs(*s); // no picture to crop from: the cached files are turned instead
        return;
    }
    ScanRuntime& r = f->second;
    const double k = 1.0 / std::max(1, r.proxyScale);
    for (const auto& it : s->items) {
        const fk::RectI b = fk::boundingRect(it.outer);
        QRect rect(static_cast<int>(b.x * k), static_cast<int>(b.y * k),
                   std::max(1, static_cast<int>(b.w * k)), std::max(1, static_cast<int>(b.h * k)));
        rect = rect.intersected(r.display.rect());
        if (rect.isEmpty()) continue;
        QImage crop = r.display.copy(rect);
        // lossless quarter turns for the thumbnail so that prints appear upright
        if (it.upright) {
            QTransform t;
            t.rotate(90.0 * it.upright);
            crop = crop.transformed(t);
        }
        r.itemThumbs[it.itemId] =
            crop.scaledToHeight(std::min(kItemThumbH, crop.height()), Qt::SmoothTransformation);
        diskThumbs_.remove(QStringLiteral("item/") + toQ(it.itemId)); // the picture in memory is shown now
    }
    if (!r.thumb.isNull()) diskThumbs_.remove(QStringLiteral("scan/") + toQ(scanId));
    r.rev = nextThumbRev();
    noteScanImages(scanId); // FK-005: proxy and thumbnails counted in the cache budget
    saveDiskThumbs(scanId); // U020: a library keeps them for the next time it opens
}

void AppController::followDiskItemThumbs(const fk::ScanRecord& s) {
    bool changed = false;
    for (const auto& it : s.items) {
        const QString key = QStringLiteral("item/") + toQ(it.itemId);
        const auto e = diskThumbs_.find(key);
        if (!e) continue;
        // the file is named by the Outer and upright it shows (thumbFile): which upright was it made for?
        const QString file = QFileInfo(e->file).fileName();
        fk::ItemRecord probe = it;
        int made = -1;
        for (int u = 0; u < 4 && made < 0; ++u) {
            probe.upright = u;
            if (QFileInfo(thumbFile(s, &probe)).fileName() == file) made = u;
        }
        if (made < 0) { // other boundaries than the print has now: never shown for it
            diskThumbs_.remove(key);
            changed = true;
            continue;
        }
        const int turns = ((it.upright - made) % 4 + 4) % 4;
        if (turns != e->rotation) {
            diskThumbs_.setRotation(key, turns);
            changed = true;
        }
    }
    if (changed) rt_[s.scanId].rev = nextThumbRev(); // the cells ask for the picture again
}

QImage AppController::straightened(const fk::ScanRecord& s, const fk::ItemRecord& it,
                                   const ScanRuntime& r) const {
    const fk::ExportRequest req = baseExportRequest(it, true, true);
    const fk::ExportGeometry g =
        fk::computeExportGeometry(req.region, req.frame, req.mode, req.upright, req.standardSize,
                                  {s.info.width, s.info.height}, req.perspectiveAspect);
    if (g.outSize.w <= 0 || g.outSize.h <= 0 || g.sourceRect.empty()) return {};
    const double longest = static_cast<double>(std::max(g.outSize.w, g.outSize.h));
    const double k = std::max(1, r.proxyScale), out = std::min(1.0, kStraightLong / longest);
    const fk::RectI& b = g.sourceRect;
    const QRect from = QRect(static_cast<int>(b.x / k), static_cast<int>(b.y / k),
                             static_cast<int>(b.w / k) + 1, static_cast<int>(b.h / k) + 1)
                           .intersected(r.display.rect());
    if (from.isEmpty()) return {};
    // reduced first where the preview is much larger than what is shown: drawing samples only 2 × 2 pixels
    const int less = std::max(1, static_cast<int>(1.0 / (out * k)));
    const QImage part =
        less > 1 ? boxDownscale(r.picture().copy(from), std::max(from.width(), from.height()) / less)
                 : r.picture().copy(from);
    const double sx = static_cast<double>(from.width()) / part.width(),
                 sy = static_cast<double>(from.height()) / part.height();
    const fk::Mat3 m = fk::Mat3::scale(out, out) * g.scanToOut * fk::Mat3::scale(k, k) *
                       fk::Mat3::translate(from.x(), from.y()) * fk::Mat3::scale(sx, sy);
    QImage img(std::max(1, static_cast<int>(std::lround(g.outSize.w * out))),
               std::max(1, static_cast<int>(std::lround(g.outSize.h * out))), QImage::Format_RGB32);
    img.fill(Qt::black);
    QPainter p(&img);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.setTransform(QTransform(m.m[0], m.m[3], m.m[6], m.m[1], m.m[4], m.m[7], m.m[2], m.m[5], m.m[8]));
    p.drawImage(0, 0, part);
    return img;
}

QImage AppController::thumbnail(const QString& id) const {
    const QString kind = id.section(QLatin1Char('/'), 0, 0);
    const std::string key = toStd(id.section(QLatin1Char('/'), 1).section(QLatin1Char('?'), 0, 0));
    if (kind == QLatin1String("loupe")) return loupeImage_; // U034: the single view's full-resolution patch
    if (kind == QLatin1String("scanview")) {
        // U034 single view of a scan: its preview turned as the scan is shown (the thumbnail until it is
        // read)
        auto f = rt_.find(key);
        const fk::ScanRecord* s = findScan(key);
        if (f == rt_.end() || !s) return {};
        const QImage& img = f->second.display.isNull() ? f->second.thumb : f->second.picture();
        if (s->rotation == 0 || img.isNull()) return img;
        return img.transformed(QTransform().rotate(90.0 * s->rotation));
    }
    if (kind == QLatin1String("scan")) {
        auto f = rt_.find(key);
        if (f == rt_.end()) return {};
        const fk::ScanRecord* s = findScan(key);
        // UX-04: scan thumbnails (scan list, navigator) show the view rotation; lossless quarter turns
        if (!s || s->rotation == 0 || f->second.thumb.isNull()) return f->second.thumb;
        return f->second.thumb.transformed(QTransform().rotate(90.0 * s->rotation));
    }
    const fk::ScanRecord* s = scanOf(key);
    if (!s) return {};
    auto f = rt_.find(s->scanId);
    if (f == rt_.end()) return {};
    if (kind == QLatin1String("straight")) { // #153: the print as its full-print export will show it
        const fk::ItemRecord* it = item(key);
        return it && !f->second.display.isNull() ? straightened(*s, *it, f->second) : QImage();
    }
    if (kind == QLatin1String("print") && !f->second.display.isNull()) {
        // U020 single view: the print at the scan proxy's resolution, upright (the thumbnail until it is
        // read)
        if (const fk::ItemRecord* it = item(key)) {
            const double k = 1.0 / std::max(1, f->second.proxyScale);
            const fk::RectI b = fk::boundingRect(it->outer);
            const QRect rect =
                QRect(static_cast<int>(b.x * k), static_cast<int>(b.y * k),
                      std::max(1, static_cast<int>(b.w * k)), std::max(1, static_cast<int>(b.h * k)))
                    .intersected(f->second.display.rect());
            if (!rect.isEmpty()) {
                QImage crop = f->second.picture().copy(rect);
                if (it->upright) crop = crop.transformed(QTransform().rotate(90.0 * it->upright));
                return crop;
            }
        }
    }
    if (kind.startsWith(QLatin1String("view"))) return navigatorPicture(*s, key, f->second, kind);
    auto t = f->second.itemThumbs.find(key);
    return t == f->second.itemThumbs.end() ? QImage() : t->second;
}

/// #204: what the canvas shows of a print in its Full Print, Image Area and Composite views ("viewprint",
/// "viewimage", "viewcomposite"), for the navigator: the same bounds (ScanCanvas::contentRect), turned as the
/// scan is shown, at the proxy's resolution.
QImage AppController::navigatorPicture(const fk::ScanRecord& s, const std::string& itemId,
                                       const ScanRuntime& rt, const QString& kind) const {
    const fk::ItemRecord* it = item(itemId);
    if (!it || rt.display.isNull()) return {};
    const fk::RectI b = fk::boundingRect(kind == QLatin1String("viewimage") ? it->inner : it->outer);
    const double k = std::max(1, rt.proxyScale);
    const QRect rect = QRect(static_cast<int>(b.x / k), static_cast<int>(b.y / k),
                             std::max(1, static_cast<int>(b.w / k)), std::max(1, static_cast<int>(b.h / k)))
                           .intersected(rt.display.rect());
    if (rect.isEmpty()) return {};
    QImage img = rt.picture().copy(rect);
    const QImage comp = kind == QLatin1String("viewcomposite") ? compositePreview(itemId) : QImage();
    if (!comp.isNull()) {
        const QSize size(std::max(1, qRound(b.w / k)), std::max(1, qRound(b.h / k)));
        QPainter p(&img);
        p.drawImage(QPointF(b.x / k - rect.x(), b.y / k - rect.y()),
                    comp.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    }
    return s.rotation ? img.transformed(QTransform().rotate(90.0 * s.rotation)) : img;
}

QVariantMap AppController::counts() const {
    int scans = static_cast<int>(project_.scans.size()), prints = 0, excluded = 0, review = 0, exported = 0,
        relinked = 0, finals = 0;
    for (const auto& s : project_.scans)
        for (const auto& it : s.items) {
            ++prints;
            if (it.excluded)
                ++excluded;
            else if (needsReview(it))
                ++review;
            if (!it.edits.empty()) ++exported;
            if (std::any_of(it.edits.begin(), it.edits.end(),
                            [](const fk::EditVersion& e) { return !e.relinkedPath.empty(); }))
                ++relinked;
            if (!it.finalExport.empty()) ++finals;
        }
    return {{"scans", scans},       {"prints", prints},     {"excluded", excluded}, {"needReview", review},
            {"exported", exported}, {"relinked", relinked}, {"finals", finals}};
}

QVariantMap AppController::currentScan() const {
    const fk::ScanRecord* s = findScan(curScan_);
    if (!s) return {};
    QVariantMap m;
    m["id"] = toQ(s->scanId);
    m["name"] = QFileInfo(toQ(s->path)).fileName();
    m["path"] = toQ(s->path);
    m["width"] = static_cast<qlonglong>(s->info.width);
    m["height"] = static_cast<qlonglong>(s->info.height);
    m["bits"] = s->info.bitsPerSample;
    m["channels"] = s->info.channels;
    m["icc"] = s->info.iccDescription.empty() ? tr("Untagged") : toQ(s->info.iccDescription);
    // F12 (U066): an untagged RGB scan is read with an assumed profile, shown as such and changeable
    m["untagged"] = scanUntagged(*s) && !(s->info.channels > 0 && s->info.channels < 3);
    if (m["untagged"].toBool() && !standardSpaceName(readAsIdOf(*s, settings_)).isEmpty())
        m["icc"] = tr("Read as %1 (assumed)").arg(standardSpaceName(readAsIdOf(*s, settings_)));
    m["captureSource"] = toQ(s->captureSource); // RFC-0019
    m["correctPerspective"] = s->correctPerspective;
    m["reduceGlare"] = s->reduceGlare;
    m["glareMarks"] = static_cast<int>(s->glareMarks.places.size());
    m["glareStrength"] = s->glareMarks.strength;
    m["colorReadAs"] = toQ(s->colorReadAs);
    m["colorReadAsUsed"] = readAsIdOf(*s, settings_);
    m["dpi"] = s->info.dpiX;
    m["dpiUsed"] = s->dpiUsed;
    m["expectedCount"] = s->expectedCount;
    m["autoCount"] = s->autoCount;
    m["detected"] = !s->detectedAt.empty();
    QStringList w;
    for (const auto& x : s->warnings)
        w << toQ(x);
    m["warnings"] = w;
    m["itemCount"] = static_cast<int>(s->items.size());
    m["rotation"] = s->rotation * 90; // UX-04: whole-scan view, degrees clockwise
    if (auto f = rt_.find(s->scanId); f != rt_.end()) {
        m["state"] = f->second.state;
        m["error"] = f->second.error;
        m["proxyScale"] = f->second.proxyScale;
    }
    if (s->missing) m["state"] = QStringLiteral("missing");
    return m;
}

QVariantMap AppController::currentItem() const {
    ++currentItemBuilds_;
    const fk::ItemRecord* it = item(curItem_);
    const fk::ScanRecord* s = scanOf(curItem_);
    if (!it || !s) return {};
    QVariantMap m;
    m["id"] = toQ(it->itemId);
    m["label"] = toQ(it->label);
    m["scanId"] = toQ(s->scanId);
    m["scanName"] = QFileInfo(toQ(s->path)).fileName();
    m["filmType"] = toQ(it->filmType);
    m["confidence"] = it->confidence;
    m["confidenceClass"] = confidenceClass(it->confidence);
    m["outerConfidence"] = it->outerConfidence;
    m["innerConfidence"] = it->innerConfidence;
    QStringList reasons;
    for (const auto& r : it->reasons)
        reasons << toQ(r);
    m["reasons"] = reasons;
    m["reviewed"] = it->reviewed;
    m["excluded"] = it->excluded;
    m["upright"] = it->upright * 90;
    {
        // UX-08: the print's mask as chosen, and what it means in px on this scan
        const fk::MaskChoice mc = maskChoiceOf(*it, settings_);
        const fk::MaskParams mp = fk::resolveMask(mc, scanDpi(*s));
        const auto e = edgeChange_.find(it->itemId);
        m["mask"] =
            QVariantMap{{"mode", QString::fromLatin1(fk::maskModeName(mc.mode))},
                        {"width", mc.width},
                        {"unit", mc.mm ? QStringLiteral("mm") : QStringLiteral("px")},
                        {"px", mc.mode == fk::MaskMode::feather ? mp.featherPx : mp.preserveEdgePx},
                        {"dpi", scanDpi(*s)},
                        {"dpiReliable", dpiReliable(*s)},
                        {"own", it->composite.maskSet}, // false: an older print using the project setting
                        {"isDefault", mc == fk::naturalBlend(mc.mode, dpiReliable(*s))},
                        {"edgeChange", e == edgeChange_.end() ? 0.0 : e->second},
                        {"strongEdgeChange", e != edgeChange_.end() && e->second > fk::kStrongEdgeChange}};
    }
    m["outer"] = shapeToVariant(it->outer);
    m["inner"] = shapeToVariant(it->inner);
    // W-6 (#76): the detected outline, for the corner rows' changed dot and their double-click reset
    if (const auto d = detected_.find(it->itemId); d != detected_.end())
        m["detectedOuter"] = shapeToVariant(d->second.first);
    m["outerSource"] = sourceName(it->outerSource);
    m["innerSource"] = sourceName(it->innerSource);
    const double dpi = s->dpiUsed > 0 ? s->dpiUsed : (s->info.dpiX > 0 ? s->info.dpiX : 0);
    const fk::Quad& q = it->outer.quad;
    const double wpx = fk::norm(q.p[1] - q.p[0]), hpx = fk::norm(q.p[3] - q.p[0]);
    m["outerWidthPx"] = wpx;
    m["outerHeightPx"] = hpx;
    m["outerWidthMm"] = dpi > 0 ? wpx / dpi * 25.4 : 0.0;
    m["outerHeightMm"] = dpi > 0 ? hpx / dpi * 25.4 : 0.0;
    m["perspective"] = it->perspective;
    if (it->perspective) // #153: asked for again when the print, its boundaries or the picture change
        if (const auto rt = rt_.find(s->scanId); rt != rt_.end() && !rt->second.display.isNull()) {
            const fk::Quad& c = it->outer.quad;
            double at = it->upright;
            for (const fk::Vec2 v : c.p)
                at = at * 31 + v.x + 7 * v.y;
            m["straightened"] = QStringLiteral("image://fk/straight/%1?%2-%3")
                                    .arg(toQ(it->itemId))
                                    .arg(rt->second.rev)
                                    .arg(at, 0, 'f', 1);
        }
    m["outlineEstimated"] = fk::outlineEstimated(*it);
    m["perspectiveDeg"] = fk::perspectiveAngle(q) * 180.0 / 3.14159265358979323846;
    m["angleDeg"] = fk::frameAngle(q) * 180.0 / 3.14159265358979323846;
    // W-11 remark (#69): the inner size is the size the image area will be exported at (the core's plan:
    // straightened, turned upright), not the scan-aligned bounding box of a tilted print
    const QVariantMap plan = outputPlan(*it, false);
    const fk::RectI ib = fk::boundingRect(it->inner);
    m["innerWidthPx"] =
        plan.contains("width") ? plan.value("width").toLongLong() : static_cast<qlonglong>(ib.w);
    m["innerHeightPx"] =
        plan.contains("height") ? plan.value("height").toLongLong() : static_cast<qlonglong>(ib.h);
    QVariantList edits;
    bool relinked = false;
    for (const auto& e : it->edits) {
        edits << QVariantMap{{"version", e.version},
                             {"path", toQ(e.path)},
                             {"format", toQ(e.format)},
                             {"exportedAt", toQ(e.exportedAt)},
                             {"relinkedPath", toQ(e.relinkedPath)},
                             {"matchedBy", toQ(e.matchedBy)},
                             {"transformSet", e.relinkTransform.set},
                             {"rotate", e.relinkTransform.rotate * 90},
                             {"rotateSource", toQ(e.relinkTransform.rotateSource)},
                             {"scaled", e.relinkTransform.scale},
                             {"contentScore", e.relinkTransform.contentScore},
                             {"iccSource", toQ(e.relinkTransform.iccSource)}};
        relinked = relinked || !e.relinkedPath.empty();
    }
    m["edits"] = edits;
    m["relinked"] = relinked;
    m["finalExport"] = toQ(it->finalExport);
    m["relinkCheck"] = relinkChecks_.count(it->itemId) ? relinkChecks_.at(it->itemId) : QVariantMap();
    // FK-010: what the export will really be (core plan), not a guess from two settings
    m["exportPlan"] = plan;
    m["frameBitExact"] = plan.value("bitExact").toBool();
    m["notExactReason"] = plan.value("reasons").toStringList().join(tr("; "));
    m["hasCompositePreview"] = compositePreviews_.count(it->itemId) > 0;
    return m;
}

// ---- canvas support ------------------------------------------------------------------------------------

AppController::CanvasScan AppController::canvasScan() const {
    CanvasScan c;
    const fk::ScanRecord* s = findScan(curScan_);
    if (!s) return c;
    if (auto f = rt_.find(curScan_); f != rt_.end()) {
        c.display = f->second.picture();
        c.proxyScale = f->second.proxyScale;
        c.state = f->second.state;
        c.error = f->second.error;
    }
    if (s->missing) c.state = QStringLiteral("missing");
    c.width = s->info.width;
    c.height = s->info.height;
    c.rotation = s->rotation;
    c.glareMarks = s->glareMarks;
    c.ready = !c.display.isNull() && c.width > 0;
    for (const auto& it : s->items)
        c.items.push_back(&it);
    return c;
}

namespace {
/// Rows of a display picture whose pixel (0, 0) starts at `origin` of the scan, `scale` scan pixels each.
void takeLightOut(QImage& img, const std::vector<fk::GlareMap>& light, fk::Vec2 origin, double scale) {
    if (light.empty()) return;
    const fk::Mat3 toScan = fk::Mat3::translate(origin.x, origin.y) * fk::Mat3::scale(scale, scale);
    for (int y = 0; y < img.height(); ++y)
        for (const auto& map : light)
            fk::reduceGlare(map, kDisplayGamma, toScan, y, img.scanLine(y), img.width(), 4, 8);
}

std::optional<fk::GlareMap> glareIn(const QImage& img, const fk::Shape& area, const fk::GlareMarks& marks,
                                    double scale) {
    const std::vector<fk::Vec2> at = fk::GlareMap::samplePoints(area);
    std::vector<float> darkest;
    darkest.reserve(at.size());
    for (const fk::Vec2 p : at) {
        const int x = std::clamp(static_cast<int>(std::floor(p.x / scale)), 0, img.width() - 1),
                  y = std::clamp(static_cast<int>(std::floor(p.y / scale)), 0, img.height() - 1);
        const QRgb c = reinterpret_cast<const QRgb*>(img.constScanLine(y))[x];
        darkest.push_back(
            static_cast<float>(std::pow(std::min({qRed(c), qGreen(c), qBlue(c)}) / 255.0, kDisplayGamma)));
    }
    return fk::GlareMap::fromSamples(area, darkest, marks);
}
} // namespace

void AppController::refreshGlare(const std::string& scanId) {
    auto f = rt_.find(scanId);
    const fk::ScanRecord* s = findScan(scanId);
    if (f == rt_.end() || !s) return;
    ScanRuntime& r = f->second;
    if (!reducesGlare(*s)) {
        if (!r.glare) return;
        r.glare = nullptr;
        r.glareAreas.clear();
        r.glareMarks = {};
        r.withoutGlare = QImage();
        showGlareChange(scanId);
        return;
    }
    if (r.display.isNull() || r.glareJob) return; // looked at again when it has been read, or the job ends
    std::vector<fk::Shape> areas;
    for (const auto& it : s->items)
        if (fk::isValid(it.inner)) areas.push_back(it.inner);
    const qint64 of = r.display.cacheKey();
    const fk::GlareMarks marks = s->glareMarks;
    if (r.glare && r.withoutGlareOf == of && r.glareAreas == areas && r.glareMarks == marks) return;
    struct Made {
        QImage picture;
        std::vector<fk::GlareMap> light;
    };
    auto made = std::make_shared<Made>();
    const double scale = std::max(1, r.proxyScale);
    const JobSnapshot snap = snapshotFor(scanId, {});
    r.glareJob = jobs_->start(
        Lane::io, QString(),
        [made, from = r.display, areas, marks, scale](JobContext& ctx) {
            for (const auto& area : areas) {
                if (ctx.cancel.cancelled()) return;
                if (auto light = glareIn(from, area, marks, scale)) made->light.push_back(std::move(*light));
            }
            made->picture = from.copy();
            takeLightOut(made->picture, made->light, {0, 0}, scale);
        },
        [this, made, scanId, snap, of, areas, marks](const JobOutcome& o) -> JobDone {
            auto at = rt_.find(scanId);
            if (at == rt_.end() || !sameProject(snap)) return JobApply::outdated;
            ScanRuntime& now = at->second;
            now.glareJob = 0;
            if (o.cancelled || made->picture.isNull()) return JobApply::outdated;
            const fk::ScanRecord* sc = findScan(scanId);
            if (!sc || !reducesGlare(*sc) || now.display.cacheKey() != of || sc->glareMarks != marks) {
                refreshGlare(scanId);
                return JobApply::outdated;
            }
            now.withoutGlare = std::move(made->picture);
            now.withoutGlareOf = of;
            now.glareAreas = areas;
            now.glareMarks = marks;
            now.glare = std::make_shared<const std::vector<fk::GlareMap>>(std::move(made->light));
            showGlareChange(scanId);
            return JobApply::applied;
        },
        imageBytes(r.display) * 2, scanId == curScan_ ? 1 : 0);
}

void AppController::showGlareChange(const std::string& scanId) {
    rt_[scanId].rev = nextThumbRev();
    noteScanImages(scanId);
    rebuildModels();
    Q_EMIT glareChanged(toQ(scanId));
    Q_EMIT scanImageChanged(toQ(scanId));
}

void AppController::requestDetail(QRectF r, int outW, int outH, quint64 generation, DetailFn done,
                                  const QObject* requester) {
    const fk::ScanRecord* s = findScan(curScan_);
    if (!s || s->missing || outW <= 0 || outH <= 0) return;
    ScanRuntime& rt = rt_[curScan_];
    const std::string path = s->path;
    auto mtx = rt.sourceMutex;
    auto srcHolder = std::make_shared<std::shared_ptr<fk::TiffSource>>(rt.source);
    auto result = std::make_shared<QImage>();
    auto cached = std::make_shared<uint64_t>(0);
    auto profileUsed = std::make_shared<QString>();
    const std::string scanId = curScan_;
    const std::vector<uint8_t> assumed = standardIcc(readAsIdOf(*s, settings_)); // F12 (U066)
    const auto glare = reducesGlare(*s) ? rt.glare : nullptr;
    // FK-005: one scan's decoded strips take at most a quarter of the cache budget
    const uint64_t decodeBudget = std::min<uint64_t>(96 * kMB, cache_.budget() / 4);
    // audit-perf #3: the view moved on — the request it replaces stops (queued: at once; running: at its next
    // row), so the newest view does not wait for stale ones behind the scan's source lock
    if (requester)
        if (auto f = detailJobs_.find(requester); f != detailJobs_.end()) jobs_->cancel(f->second);
    auto self = std::make_shared<int>(0);
    *self = jobs_->start(
        Lane::io, QString(),
        [=](JobContext& ctx) {
            std::lock_guard<std::mutex> lk(*mtx);
            if (!*srcHolder) {
                fk::TiffOpenOptions o;
                o.cacheBudgetBytes = decodeBudget;
                auto src = fk::openScan(fk::pathFromUtf8(path), o);
                if (!src) return;
                *srcHolder = std::shared_ptr<fk::TiffSource>(std::move(*src));
            }
            fk::TiffSource& src = **srcHolder;
            const fk::ImageInfo& info = src.info();
            DisplayConverter conv;
            if (!conv.init(withAssumedIcc(info, assumed))) return;
            *profileUsed = conv.profileId();
            const int64_t x0 = std::clamp<int64_t>(static_cast<int64_t>(std::floor(r.left())), 0, info.width);
            const int64_t y0 = std::clamp<int64_t>(static_cast<int64_t>(std::floor(r.top())), 0, info.height);
            const int64_t x1 = std::clamp<int64_t>(static_cast<int64_t>(std::ceil(r.right())), 0, info.width);
            const int64_t y1 =
                std::clamp<int64_t>(static_cast<int64_t>(std::ceil(r.bottom())), 0, info.height);
            if (x1 <= x0 || y1 <= y0) return;
            const int64_t w = x1 - x0, h = y1 - y0;
            // integer box reduction to at most ~2× the output, then a smooth scale
            const int k = std::max<int64_t>(1, std::min(w / std::max(1, outW), h / std::max(1, outH)));
            const int64_t ow = w / k, oh = h / k;
            if (ow <= 0 || oh <= 0) return;
            QImage img(static_cast<int>(ow), static_cast<int>(oh), QImage::Format_RGB32);
            std::vector<uint8_t> band(info.bytesPerPixel() * static_cast<size_t>(w) * 64);
            std::vector<uint32_t> row(static_cast<size_t>(w));
            std::vector<uint32_t> acc(static_cast<size_t>(ow) * 3);
            for (int64_t oy = 0; oy < oh; ++oy) {
                if (ctx.cancel.cancelled()) return;
                std::fill(acc.begin(), acc.end(), 0u);
                for (int dy = 0; dy < k; ++dy) {
                    const int64_t y = y0 + oy * k + dy;
                    if (!src.readRows(y, 1, x0, w, band.data(), info.bytesPerPixel() * static_cast<size_t>(w))
                             .ok())
                        return;
                    conv.convertRow(band.data(), w, row.data());
                    for (int64_t ox = 0; ox < ow; ++ox)
                        for (int dx = 0; dx < k; ++dx) {
                            const uint32_t p = row[static_cast<size_t>(ox * k + dx)];
                            acc[ox * 3] += (p >> 16) & 0xFF;
                            acc[ox * 3 + 1] += (p >> 8) & 0xFF;
                            acc[ox * 3 + 2] += p & 0xFF;
                        }
                }
                auto* dst = reinterpret_cast<uint32_t*>(img.scanLine(static_cast<int>(oy)));
                const uint32_t n = static_cast<uint32_t>(k * k);
                for (int64_t ox = 0; ox < ow; ++ox)
                    dst[ox] = 0xFF000000u | ((acc[ox * 3] / n) << 16) | ((acc[ox * 3 + 1] / n) << 8) |
                              (acc[ox * 3 + 2] / n);
            }
            if (glare) takeLightOut(img, *glare, {static_cast<double>(x0), static_cast<double>(y0)}, k);
            *result = std::move(img);
            *cached = src.cachedBytes();
        },
        [this, result, srcHolder, cached, profileUsed, decodeBudget, r, generation, done, scanId, requester,
         self](const JobOutcome& o) -> JobDone {
            if (auto f = detailJobs_.find(requester);
                requester && f != detailJobs_.end() && f->second == *self)
                detailJobs_.erase(f);
            if (auto f = rt_.find(scanId); f != rt_.end() && *srcHolder) {
                if (!f->second.source) f->second.source = *srcHolder;
                // the size measured at the end of the read; a job that stopped early counts its upper bound
                if (f->second.source == *srcHolder)
                    noteCache("source:" + scanId, *cached ? *cached : decodeBudget);
            }
            // FK-011: a patch converted for a display profile that is no longer current is not shown
            if (!o.cancelled && !result->isNull() && *profileUsed == currentDisplayProfile().id)
                done(*result, r, generation); // the canvas checks its generation
            return JobApply::applied;
        });
    if (requester) detailJobs_[requester] = *self;
}

struct AppController::CompositeInputs {
    std::string key;
    fk::FileStamp scanStamp, gradedStamp;
    fk::ImageInfo scanInfo; ///< the scan's header (the display conversion of the preview)
    /// U038e: the scan and the graded file sampled onto the preview grid (the graded file itself is not
    /// kept); scanOnly() is the scan alone for the edge-change measure
    std::optional<fk::CompositePreview> preview;
    uint64_t bytes() const { return preview ? preview->bytes() : 0; }
};

std::string AppController::compositeInputKey(const fk::ScanRecord& s, const fk::ItemRecord& it,
                                             const fk::EditVersion& ev, const fk::Result<fk::Sidecar>& record,
                                             const fk::IccStore& icc) {
    // everything the inputs are made from, the mask, the strokes and the library data left out
    fk::Project p;
    fk::ScanRecord sc = s;
    sc.library = {};
    fk::ItemRecord one = it;
    one.composite = {};
    one.library = {};
    sc.items = {one};
    p.scans = {sc};
    p.iccProfiles = icc;
    std::string key = fk::projectToJson(p) + "|" + ev.relinkedPath + "|" + ev.relinkedSha256;
    if (record) {
        for (double v : record->geometry.scanToOut.m)
            key += "|" + std::to_string(v);
        key += "|" + std::to_string(record->exportSize.w) + "x" + std::to_string(record->exportSize.h) +
               (record->geometry.resampled ? "r" : "e");
    }
    return key;
}

void AppController::requestCompositePreview(const QString& itemId) {
    const fk::ItemRecord* it = item(toStd(itemId));
    const fk::ScanRecord* s = scanOf(toStd(itemId));
    if (!it || !s) return;
    const fk::EditVersion* ev = nullptr;
    for (const auto& e : it->edits)
        if (!e.relinkedPath.empty()) ev = &e;
    if (!ev) return;
    // coalesce (UX-09: no backlog while a value is dragged): at most one preview per print in flight. A
    // request while one runs cancels it and is served once it has stopped, with the state as it is then.
    if (auto f = previewJob_.find(it->itemId); f != previewJob_.end()) {
        jobs_->cancel(f->second);
        previewPending_.insert(it->itemId);
        return;
    }
    const std::string scanPath = s->path, editPath = ev->relinkedPath, id = it->itemId;
    const fk::ItemRecord itemCopy = *it;
    const fk::EditVersion evCopy = *ev;
    const fk::ScanRecord scanCopy = *s;
    const fk::IccStore iccStore = project_.iccProfiles;
    const fk::Result<fk::Sidecar> record = fk::exportRecordFor(project_, *ev);
    const QVariantMap check = relinkChecks_.count(id) ? relinkChecks_.at(id) : QVariantMap();
    const QVariantMap st = settings_;
    auto out = std::make_shared<QImage>();
    auto err = std::make_shared<QString>();
    auto change = std::make_shared<double>(0.0);
    auto maskUsed = std::make_shared<fk::MaskParams>();
    auto previewProfile = std::make_shared<QString>();
    auto seconds = std::make_shared<double>(0.0);
    const bool fullTest = fullCompositePreviewForTest_;
    // audit-perf #6 (U038b, U038e): what does not depend on the mask (the scan and the verified graded file,
    // with its profile and adjustment, sampled onto the preview grid: fk::CompositePreview) is kept for the
    // print and reused while neither file's stamp nor anything it was made from changed — a mask change then
    // only blends again
    // the graded file is converted into the scan's space, for an untagged scan the one the settings say
    const std::string inputKey = compositeInputKey(scanCopy, itemCopy, evCopy, record, iccStore) + "|" +
                                 toStd(readAsIdOf(scanCopy, st));
    std::shared_ptr<const CompositeInputs> cachedInputs;
    if (auto f = compositeInputs_.find(id); f != compositeInputs_.end() && f->second->key == inputKey)
        cachedInputs = f->second;
    auto madeInputs = std::make_shared<std::shared_ptr<const CompositeInputs>>();
    auto reused = std::make_shared<bool>(false);
    const JobSnapshot snap = snapshotFor(s->scanId, id);
    auto self = std::make_shared<int>(0);
    previewJob_[id] = *self = jobs_->start(
        Lane::exportJob, tr("Composite preview %1").arg(toQ(it->label)),
        [=](JobContext& ctx) {
            const auto scanFile = fk::pathFromUtf8(scanPath), gradedFile = fk::pathFromUtf8(editPath);
            std::shared_ptr<const CompositeInputs> in = cachedInputs;
            // stamp-validated within the session, as a job's own ScanGuard (RFC-0009): a file written since
            // is read and verified again
            if (in &&
                (fk::fileStamp(scanFile) != in->scanStamp || fk::fileStamp(gradedFile) != in->gradedStamp))
                in.reset();
            const fk::FileStamp scanStamp = fk::fileStamp(scanFile), gradedStamp = fk::fileStamp(gradedFile);
            if (!in)
                if (QString e = ScanGuard().verify(scanCopy, ctx.cancel); !e.isEmpty()) {
                    *err = e;
                    return;
                }
            // U038e: a mask change only blends again (no scan or graded-file read, no resampling)
            const bool full = fullTest;
            std::unique_ptr<fk::TiffSource> scanSource;
            if (!in || full) {
                auto src = fk::openScan(scanFile);
                if (!src) {
                    *err = errText(src.error());
                    return;
                }
                scanSource = std::move(*src);
            }
            const auto& sc = record;
            if (!sc) {
                *err = errText(sc.error());
                return;
            }
            const fk::RectI b = fk::boundingRect(itemCopy.outer);
            const double scale = std::min(1.0, 2400.0 / static_cast<double>(std::max(b.w, b.h)));
            fk::CompositeRequest req;
            req.outerRegion = itemCopy.outer;
            req.frame = itemCopy.outer.quad;
            req.inner = itemCopy.inner;
            req.scanToEdit = sc->geometry.scanToOut;
            req.editSize = sc->exportSize;
            req.editExact = !sc->geometry.resampled;
            req.mask = maskParamsOf(itemCopy, scanCopy, st);  // the same as the final output (UX-08)
            req.color.sourceIcc = assumedIccOf(scanCopy, st); // F12: an untagged scan's assumed space
            *maskUsed = req.mask;
            req.strokes = itemCopy.composite.strokes;
            std::shared_ptr<CompositeInputs> made;
            std::optional<fk::ImageBuffer> gradedForFull; // the test hook's full composite
            if (in && !full) {
                *reused = true;
            } else {
                made = std::make_shared<CompositeInputs>();
                made->key = inputKey;
                made->scanStamp = scanStamp;
                made->gradedStamp = gradedStamp;
                made->scanInfo = scanSource->info();
                fk::ImageInfo ei;
                auto gradedSha = fk::sha256File(gradedFile, &ctx.cancel);
                auto edited = fk::readImageFile(gradedFile, &ei);
                if (!edited) {
                    *err = errText(edited.error());
                    return;
                }
                std::string regraded;
                if (!gradedSha) {
                    *err = errText(gradedSha.error());
                    return;
                }
                if (QString e = verifyGraded(evCopy, *sc, *edited, ei, *gradedSha, regraded); !e.isEmpty()) {
                    *err = e;
                    return;
                }
                auto prof =
                    fk::gradedProfile(ei, evCopy.relinkTransform, *sc, scanSource->info().icc, iccStore);
                if (!prof) {
                    *err = errText(prof.error());
                    return;
                }
                req.editedIcc = *prof;
                if (!relinkAdjust(evCopy, *sc, *edited, ei, true, true, req.adjust, *err)) return;
                gradedForFull = std::move(*edited);
                req.edited = &*gradedForFull;
            }
            const auto tc = std::chrono::steady_clock::now();
            fk::Result<fk::ImageBuffer> buf = fk::makeError(fk::Errc::internal, "no composite");
            const fk::ImageBuffer* scanOnly = nullptr;
            std::optional<fk::ImageBuffer> fullScanOnly;
            if (full) {
                // the reference: everything read and resampled again (as before U038e)
                buf = fk::compositeToBuffer(*scanSource, req, scale, ctx.cancel);
                *seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - tc).count();
                fk::CompositeRequest plain = req;
                plain.mask = {fk::MaskMode::preserve_edge, 0, 1e12};
                plain.strokes.clear();
                if (buf)
                    if (auto so = fk::compositeToBuffer(*scanSource, plain, scale, ctx.cancel)) {
                        fullScanOnly = std::move(*so);
                        scanOnly = &*fullScanOnly;
                    }
                made.reset();
            } else {
                if (made) {
                    auto prev = fk::CompositePreview::prepare(*scanSource, req, scale, ctx.cancel);
                    if (!prev) {
                        *err = errText(prev.error());
                        return;
                    }
                    made->preview = std::move(*prev);
                    gradedForFull.reset(); // sampled onto the preview grid: not kept
                    // kept only when neither file changed while it was read
                    if (fk::fileStamp(scanFile) == scanStamp && fk::fileStamp(gradedFile) == gradedStamp)
                        *madeInputs = made;
                }
                const fk::CompositePreview& pv = made ? *made->preview : *in->preview;
                buf = pv.render(req.mask, req.strokes, ctx.cancel);
                scanOnly = &pv.scanOnly();
            }
            if (!buf) {
                *err = errText(buf.error());
                return;
            }
            if (!full)
                *seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - tc).count();
            // UX-08: how strongly the grade changes the picture at the edge (the same view without the
            // grade); above kStrongEdgeChange the mask alone cannot promise a seamless edge — the user is
            // asked to check
            if (scanOnly && !scanOnly->empty())
                *change = fk::edgeChange(*buf, *scanOnly, itemCopy.inner,
                                         {static_cast<double>(b.x), static_cast<double>(b.y)}, scale,
                                         scanDpi(scanCopy) > 0 ? scanDpi(scanCopy) / 25.4 : 300.0 / 25.4);
            fk::ImageInfo info = scanSource ? scanSource->info() : in->scanInfo;
            info.channels = buf->channels();
            info.bitsPerSample = buf->bits();
            info.photometric = info.channels >= 3 ? fk::Photometric::rgb : fk::Photometric::min_is_black;
            DisplayConverter conv;
            if (!conv.init(withAssumedIcc(info, assumedIccOf(scanCopy, st)))) return;
            *previewProfile = conv.profileId();
            QImage img(static_cast<int>(buf->width()), static_cast<int>(buf->height()), QImage::Format_RGB32);
            for (int64_t y = 0; y < buf->height(); ++y)
                conv.convertRow(buf->row(y), buf->width(),
                                reinterpret_cast<uint32_t*>(img.scanLine(static_cast<int>(y))));
            *out = std::move(img);
        },
        [this, out, err, change, maskUsed, previewProfile, id, snap, self, madeInputs, reused,
         seconds](const JobOutcome& o) -> JobDone {
            if (!o.cancelled && err->isEmpty()) lastCompositeSeconds_ = *seconds;
            if (auto f = previewJob_.find(id); f != previewJob_.end() && f->second == *self)
                previewJob_.erase(f);
            // the inputs read for this print are kept (this print only), also when the mask changed meanwhile
            if (*madeInputs && sameProject(snap) && item(id)) {
                for (const auto& [other, in] : compositeInputs_)
                    if (other != id) cache_.erase("compositeinput:" + other);
                compositeInputs_.clear();
                compositeInputs_[id] = *madeInputs;
                noteCache("compositeinput:" + id, (*madeInputs)->bytes());
            } else if (*reused) {
                ++compositeInputReuses_;
                cache_.touch("compositeinput:" + id);
            }
            // a request arrived while this ran: serve it now, with the current state
            // (started here, not queued: whoever waits for the jobs to finish also waits for this one)
            if (previewPending_.erase(id) && sameProject(snap)) requestCompositePreview(toQ(id));
            if (o.cancelled) return JobApply::applied;
            // the boundary, orientation, relinked file or mask changed while this ran: drop the result
            if (!sameComposite(snap)) return JobApply::outdated;
            // FK-011: converted for a display profile that is no longer current (the canvas asks again)
            if (err->isEmpty() && !out->isNull() && *previewProfile != currentDisplayProfile().id)
                return JobApply::outdated;
            if (!err->isEmpty()) {
                notify(tr("Composite preview failed: %1").arg(*err), QStringLiteral("error"));
                return {JobApply::failed, *err};
            }
            if (out->isNull()) return {JobApply::failed, tr("Composite preview failed")};
            compositePreviews_[id] = *out;
            previewGen_[id] = snap.item;
            noteCache("composite:" + id, imageBytes(*out)); // FK-005 (may drop older previews)
            edgeChange_[id] = *change;
            masksUsed_[id].first = *maskUsed;
            Q_EMIT compositePreviewReady(toQ(id));
            Q_EMIT currentChanged();
            return JobApply::applied;
        },
        itemWorkBytes(*s, *it, true));
}

std::pair<fk::MaskParams, fk::MaskParams> AppController::masksUsed(const std::string& itemId) const {
    auto f = masksUsed_.find(itemId);
    if (f != masksUsed_.end()) return f->second;
    fk::MaskParams none;
    none.mode = static_cast<fk::MaskMode>(-1);
    return {none, none};
}

QImage AppController::compositePreview(const std::string& itemId) const {
    auto f = compositePreviews_.find(itemId);
    return f == compositePreviews_.end() ? QImage() : f->second;
}

void AppController::setTestCompositePreview(const QString& itemId, const QImage& img) {
    compositePreviews_[toStd(itemId)] = img;
    Q_EMIT compositePreviewReady(itemId);
}

// ---- memory budget (FK-005, RFC-0014 §Memory budget) --------------------------------------------------

void AppController::noteCache(const std::string& key, uint64_t bytes, bool kept) {
    if (bytes == 0)
        cache_.erase(key);
    else
        cache_.put(key, bytes, kept);
    enforceCache();
}

void AppController::noteScanImages(const std::string& scanId) {
    auto f = rt_.find(scanId);
    if (f == rt_.end()) return;
    const ScanRuntime& r = f->second;
    uint64_t thumbs = imageBytes(r.thumb);
    for (const auto& [id, img] : r.itemThumbs)
        thumbs += imageBytes(img);
    if (thumbs)
        cache_.put("thumb:" + scanId, thumbs, true);
    else
        cache_.erase("thumb:" + scanId);
    if (r.display.isNull())
        cache_.erase("display:" + scanId);
    else
        cache_.put("display:" + scanId, imageBytes(r.display) + imageBytes(r.withoutGlare));
    enforceCache();
}

void AppController::setCanvasBytes(uint64_t bytes) {
    noteCache("canvas", bytes, true);
}

void AppController::enforceCache() {
    // on screen: the current scan's proxy and decoded strips, the current print's composite preview
    std::set<std::string> pins;
    if (!curScan_.empty()) {
        pins.insert("display:" + curScan_);
        pins.insert("source:" + curScan_);
    }
    if (!curItem_.empty()) pins.insert("composite:" + curItem_);
    for (const auto& k : pins)
        cache_.touch(k);
    cache_.setPinned(std::move(pins));
    for (const auto& k : cache_.enforce())
        dropCacheEntry(k);
}

void AppController::dropCacheEntry(const std::string& key) {
    const size_t colon = key.find(':');
    if (colon == std::string::npos) return;
    const std::string kind = key.substr(0, colon), id = key.substr(colon + 1);
    if (kind == "display") {
        // selecting the scan again reads its proxy again (loadPreview)
        if (auto f = rt_.find(id); f != rt_.end()) f->second.display = f->second.withoutGlare = QImage();
    } else if (kind == "source") {
        // a running view job keeps its own reference until it ends
        if (auto f = rt_.find(id); f != rt_.end()) f->second.source.reset();
    } else if (kind == "composite") {
        // shown again → computed again (the canvas asks for it)
        compositePreviews_.erase(id);
        previewGen_.erase(id);
    } else if (kind == "compositeinput") {
        compositeInputs_.erase(id); // read again by the next preview
    }
}

void AppController::forgetScanCaches(const std::string& scanId) {
    for (const char* kind : {"display:", "source:", "thumb:"})
        cache_.erase(kind + scanId);
    if (const fk::ScanRecord* s = findScan(scanId))
        for (const auto& it : s->items) {
            cache_.erase("composite:" + it.itemId);
            cache_.erase("compositeinput:" + it.itemId);
            compositeInputs_.erase(it.itemId);
        }
}

void AppController::onMemoryPressure() {
    ++pressureEvents_;
    // everything that can be rebuilt goes, on screen or not, except what the canvas shows right now (the
    // current scan's proxy and the current print's preview): the decoded strips of the current scan too
    for (const auto& k : cache_.shrinkTo(0))
        dropCacheEntry(k);
    for (const auto& [id, in] : compositeInputs_)
        cache_.erase("compositeinput:" + id);
    compositeInputs_.clear();
    if (!curScan_.empty() && cache_.contains("source:" + curScan_)) {
        cache_.erase("source:" + curScan_);
        dropCacheEntry("source:" + curScan_);
    }
}

void AppController::setCacheBudget(uint64_t bytes) {
    cache_.setBudget(bytes ? bytes : defaultBudget_);
    enforceCache();
}

uint64_t AppController::scanWorkBytes(const fk::ScanRecord& s) const {
    // decoded strips + the proxy (scan depth, about 3000 px on the long side) + its display copy (4 bytes/px)
    // + detection's working images (about the proxy again); unknown size: a 1600 dpi A4 scan
    const int64_t w = s.info.width > 0 ? s.info.width : 13606, h = s.info.height > 0 ? s.info.height : 18709;
    const int bpp = s.info.width > 0 ? s.info.bytesPerPixel() : 6;
    const double k = std::max(1.0, static_cast<double>(std::max(w, h)) / 3000.0);
    const auto px = static_cast<uint64_t>(static_cast<double>(w) / k * static_cast<double>(h) / k);
    return kJobDecodeCache + px * static_cast<uint64_t>(2 * bpp + 4);
}

uint64_t AppController::itemWorkBytes(const fk::ScanRecord& s, const fk::ItemRecord& it, bool graded) const {
    // the print's region in scan depth (buffered for upright turns) + a band, the decoded graded file of the
    // same size, decoded strips
    const fk::RectI b = fk::boundingRect(it.outer);
    const int bpp = s.info.width > 0 ? s.info.bytesPerPixel() : 6;
    const uint64_t region = static_cast<uint64_t>(std::max<int64_t>(0, b.w)) *
                            static_cast<uint64_t>(std::max<int64_t>(0, b.h)) * static_cast<uint64_t>(bpp);
    return kJobDecodeCache + region * (graded ? 3 : 2);
}

QVariantMap AppController::memoryReport() const {
    const fk::MemoryStats m = fk::currentMemoryStats();
    const fk::SystemMemory sys = fk::systemMemory();
    auto mb = [](uint64_t b) { return static_cast<double>(b) / static_cast<double>(kMB); };
    QVariantMap r;
    r["residentMB"] = mb(m.residentBytes);
    r["peakResidentMB"] = mb(m.peakResidentBytes);
    r["privateMB"] = mb(m.privateBytes);
    r["accountedMB"] = mb(m.accountedBytes);
    r["accountedPeakMB"] = mb(m.accountedPeakBytes);
    r["physicalMB"] = mb(sys.totalBytes);
    r["availableMB"] = mb(sys.availableBytes);
    r["cacheBudgetMB"] = mb(cache_.budget());
    r["cacheMB"] = mb(cache_.bytes());
    r["fixedMB"] = mb(cache_.fixedBytes());
    r["reservedMB"] = mb(cache_.reserved());
    for (const char* kind : {"display", "source", "composite", "compositeinput", "thumb", "canvas"}) {
        const std::string prefix = kind == std::string("canvas") ? "canvas" : std::string(kind) + ":";
        r[QStringLiteral("%1MB").arg(QLatin1String(kind))] = mb(cache_.bytes(prefix));
        r[QStringLiteral("%1Count").arg(QLatin1String(kind))] = static_cast<int>(cache_.count(prefix));
    }
    r["evictions"] = static_cast<qulonglong>(cache_.evictions());
    r["pressureEvents"] = pressureEvents_;
    // what the ledger does not see, for the self-test: images held outside it
    int displays = 0, sources = 0;
    for (const auto& [id, rr] : rt_) {
        displays += rr.display.isNull() ? 0 : 1;
        sources += rr.source ? 1 : 0;
    }
    r["displaysHeld"] = displays;
    r["sourcesHeld"] = sources;
    r["compositesHeld"] = static_cast<int>(compositePreviews_.size());
#if defined(__GLIBC__)
    // Linux (development builds): memory the allocator holds but the app has freed — RSS keeps it until the
    // allocator returns it (AGENTS §7: RSS alone hides allocator caches)
    const struct mallinfo2 mi = mallinfo2();
    r["mallocInUseMB"] = mb(mi.uordblks + mi.hblkhd);
    r["mallocFreeMB"] = mb(mi.fordblks);
#endif
    return r;
}

bool AppController::waitIdle(int timeoutMs) {
    QElapsedTimer t;
    t.start();
    while (jobs_->busy()) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        if (t.elapsed() > timeoutMs) return false;
    }
    QCoreApplication::processEvents();
    return true;
}

// ---- export -------------------------------------------------------------------------------------------

QString AppController::defaultExportFolder() const {
    const QString s = settings_.value("exportFolder").toString();
    if (!s.isEmpty()) return s;
    if (const fk::ScanRecord* sc = findScan(curScan_))
        return QDir(QFileInfo(toQ(sc->path)).absolutePath()).filePath(QStringLiteral("FrameKeeper Export"));
    return QDir(QStandardPaths::writableLocation(QStandardPaths::PicturesLocation))
        .filePath(QStringLiteral("FrameKeeper Export"));
}

QString AppController::fileUrl(const QString& path) const {
    return QUrl::fromLocalFile(path).toString();
}

namespace {
QString reasonText(const std::string& r) {
    if (r == "resampled: straightened") return AppController::tr("straightened: rotated and resampled");
    if (r == "resampled: scaled to standard size") return AppController::tr("scaled to the standard size");
    if (r == "reflected light reduced") return AppController::tr("glare reduced");
    if (r == "bit depth reduced to 8-bit") return AppController::tr("16-bit data reduced to 8 bits");
    if (r == "colour converted to another profile")
        return AppController::tr("colors converted to another profile");
    if (r == "lossy JPEG compression") return AppController::tr("JPEG is lossy");
    if (r == "linearized for Linear DNG") return AppController::tr("linearized for Linear DNG");
    return QString::fromStdString(r);
}
QString noteText(const std::string& n) {
    if (n.find("extra channel left out") != std::string::npos)
        return AppController::tr("extra channel left out (not transparency)");
    if (n.find("transparent outside") != std::string::npos)
        return AppController::tr("round image area: transparent outside the circle");
    if (n.find("filled white") != std::string::npos)
        return AppController::tr(
            "round image area: filled white outside the circle (JPEG has no transparency)");
    if (n.find("keep the scanned frame") != std::string::npos)
        return AppController::tr("round image area: the corners keep the scanned frame (Linear DNG has no "
                                 "transparency)");
    if (n.find("alpha channel dropped") != std::string::npos)
        return AppController::tr("alpha channel dropped");
    return QString::fromStdString(n);
}
} // namespace

QVariantMap AppController::outputPlan(const fk::ItemRecord& it, bool fullPrint) const {
    const fk::ScanRecord* s = scanOf(it.itemId);
    if (!s || s->info.width <= 0) return {};
    auto p = fk::planExport(s->info, baseExportRequest(it, fullPrint, true));
    if (!p) return {{"error", errText(p.error())}};
    QStringList reasons, notes;
    const fk::ExportRequest req = baseExportRequest(it, fullPrint, true);
    for (const auto& r : p->notExactReasons)
        reasons << (req.perspectiveAspect && r == "resampled: straightened" // #174: one name for it
                        ? tr("perspective corrected and resampled")
                        : reasonText(r));
    for (const auto& n : p->notes)
        notes << noteText(n);
    QString icc = toQ(p->iccDescription);
    if (const auto r = rt_.find(s->scanId); r != rt_.end() && !r->second.profileFitsPng &&
                                            req.color.kind == fk::ColorPolicy::keep &&
                                            req.write.format == fk::FileFormat::png) {
        icc.clear(); // #175
        notes << tr("the scan's color profile is damaged: the PNG file gets none");
    }
    // F12 (U066): the two warnings of a conversion
    if (req.color.kind == fk::ColorPolicy::convert) {
        const QString target = convertTargetOf(settings_.value("colorPolicy").toString(), settings_);
        const QString from =
            scanUntagged(*s) ? readAsIdOf(*s, settings_) : standardIdOfDescription(s->info.iccDescription);
        if (gamutRank(target) > 0 && gamutRank(from) > gamutRank(target))
            notes << tr("Converting to a smaller color space: colors outside it are pulled in.");
        if (target == QLatin1String("prophoto") && p->outBits == 8)
            notes << tr("8-bit ProPhoto RGB can show banding in smooth gradients. Use 16 bits if you can.");
    }
    if (fullPrint && fk::outlineEstimated(it))
        notes << tr("The card runs out of the photo: only its image area is exported.");
    const bool straight = p->geometry.mode != fk::GeometryMode::pixel_crop;
    return {{"width", static_cast<qlonglong>(p->geometry.outSize.w)},
            {"height", static_cast<qlonglong>(p->geometry.outSize.h)},
            {"bits", p->outBits},
            {"channels", p->outChannels},
            {"icc", icc},
            {"resampled", p->geometry.resampled},
            {"interpolation", toQ(p->interpolation)},
            {"geometry", req.perspectiveAspect
                             ? tr("perspective corrected (resampled with %1)").arg(toQ(p->interpolation))
                         : straight
                             ? tr("straightened (rotated %1°, resampled with %2)")
                                   .arg(p->geometry.angleRad * 180.0 / 3.14159265358979323846, 0, 'f', 2)
                                   .arg(toQ(p->interpolation))
                             : tr("pixel crop (no resampling; a tilted print's corners may include frame)")},
            {"bitExact", p->frameBitExact},
            {"reducesDepth", p->reducesDepth},
            {"reasons", reasons},
            {"notes", notes}};
}

fk::ExportRequest AppController::baseExportRequest(const fk::ItemRecord& it, bool fullPrint,
                                                   bool allowDepthReduction) const {
    fk::ExportRequest r;
    if (fk::outlineEstimated(it)) fullPrint = false; // the card is not all in the photo: only its picture
    r.target = fullPrint ? fk::ExportTarget::full_print : fk::ExportTarget::image_area;
    r.region = fullPrint ? it.outer : it.inner;
    r.frame = it.outer.quad;
    const fk::ScanRecord* sc = scanOf(it.itemId);
    if (sc) r.perspectiveAspect = fk::itemPerspectiveAspect(*sc, it);
    r.mode = r.perspectiveAspect || settings_.value("geometryMode").toString() == QLatin1String("straighten")
                 ? fk::GeometryMode::straightened
                 : fk::GeometryMode::pixel_crop;
    if (sc && reducesGlare(*sc) && fk::isValid(it.inner)) r.reduceGlareIn = it.inner;
    if (r.reduceGlareIn) r.glareMarks = sc->glareMarks;
    // UX-04: the print's own upright, or (uprights off) as the canvas shows the scan — never both
    r.upright = sc ? fk::exportTurns(*sc, it, settings_.value("applyUpright").toBool())
                   : (settings_.value("applyUpright").toBool() ? it.upright : 0);
    r.write.format = formatOf(settings_.value("exportFormat").toString());
    r.write.bits = settings_.value("exportBits").toInt();
    r.write.compression = compressionOf(settings_.value("exportCompression").toString());
    r.write.jpegQuality = settings_.value("jpegQuality").toInt();
    r.color = sc ? exportColorPolicy(settings_, *sc) : fk::ColorPolicy{};
    r.privacy = privacyOf(settings_.value("privacy").toString());
    r.reviewed = true;                           // confirmed in prepareExport
    r.allowDepthReduction = allowDepthReduction; // FK-010: only with the user's explicit consent
    return r;
}

QVariantMap AppController::prepareExport(const QStringList& itemIds, bool fullPrint) {
    const auto ids = resolveItems(itemIds);
    QVariantList unreviewed;
    for (const auto& id : ids) {
        const fk::ItemRecord* it = item(id);
        // W-12 (#70): every print nobody reviewed that is not of high confidence — "check recommended" ones
        // too
        if (it && needsReview(*it))
            unreviewed << QVariantMap{{"id", toQ(id)},
                                      {"label", toQ(it->label)},
                                      {"scan", QFileInfo(toQ(scanOf(id)->path)).fileName()},
                                      {"confidence", confidenceClass(it->confidence)},
                                      {"status", reviewStatus(*it)}};
    }
    // FK-010: prompts follow the core's plan of each output
    bool reduces = false;
    QVariantMap first;
    for (const auto& id : ids)
        if (const fk::ItemRecord* it = item(id)) {
            const QVariantMap p = outputPlan(*it, fullPrint);
            if (first.isEmpty()) first = p;
            reduces = reduces || p.value("reducesDepth").toBool();
        }
    return {{"count", static_cast<int>(ids.size())},
            {"unreviewed", unreviewed},
            {"folder", defaultExportFolder()},
            {"reducesDepth", reduces},
            {"plan", first}};
}

namespace {
struct ExportJobItem {
    fk::ScanRecord scan;
    fk::ItemRecord item;
    fk::ExportRequest req;
};
} // namespace

struct ExportOutcome {
    std::string itemId;
    bool ok = false;
    QString error;
    fk::EditVersion ev;
    std::optional<fk::Sidecar> record; ///< export record kept in the project (UX-07)
    std::string fullPath;
    std::string regradedSha256; ///< FK-007: graded file graded again (same picture) — new hash to record
    std::optional<fk::MaskParams> mask; ///< UX-08: the mask a real-frame final output was composited with
    std::string label;
    std::vector<std::string> notes; ///< ExportReport::notes
};

void AppController::tellExportCanceled(size_t left) {
    notify(tr("Export canceled: %n print(s) not exported. Finished files were kept.", nullptr,
              static_cast<int>(left)),
           QStringLiteral("warning"));
}

void AppController::tellExportNotes(const std::vector<ExportOutcome>& outcomes) {
    // what only the export itself can tell; the rest is in the plan shown before it
    const std::pair<const char*, QString> told[] = {
        {"no reflected light at the marked places", tr("No reflection found at the marked places: %1")},
        {"damaged colour profile left out (PNG cannot carry it)",
         tr("The scan's color profile is damaged and was left out of the PNG file: %1")}};
    for (const auto& [note, text] : told) {
        QStringList labels;
        for (const auto& o : outcomes)
            if (std::find(o.notes.begin(), o.notes.end(), note) != o.notes.end()) labels << toQ(o.label);
        if (!labels.isEmpty()) notify(text.arg(labels.join(tr(", "))), QStringLiteral("warning"));
    }
}

int AppController::reportMissingScans(const std::vector<std::string>& itemIds) {
    QStringList names;
    for (const auto& id : itemIds) {
        const fk::ItemRecord* it = item(id);
        const fk::ScanRecord* s = scanOf(id);
        if (it && s && s->missing)
            names << tr("%1 (%2)").arg(toQ(it->label), QFileInfo(toQ(s->path)).fileName());
    }
    if (!names.isEmpty())
        notify(tr("%n print(s) not exported because the scan file is missing: %1", nullptr,
                  static_cast<int>(names.size()))
                   .arg(names.join(tr(", "))),
               QStringLiteral("error"));
    return static_cast<int>(names.size());
}

void AppController::exportImageAreas(const QStringList& itemIds, bool allowDepthReduction) {
    const auto ids = resolveItems(itemIds);
    if (ids.empty()) return;
    const QString folder = defaultExportFolder();
    QDir().mkpath(folder);
    std::vector<ExportJobItem> work;
    const int skipped = reportMissingScans(ids); // F17 M12: never skipped silently
    for (const auto& id : ids) {
        const fk::ItemRecord* it = item(id);
        const fk::ScanRecord* s = scanOf(id);
        if (!it || !s || s->missing) continue;
        work.push_back({*s, *it, baseExportRequest(*it, false, allowDepthReduction)});
    }
    const fk::Project projCopy = project_;
    auto outcomes = std::make_shared<std::vector<ExportOutcome>>();
    const std::string dir = toStd(folder);
    const bool writeSidecar = settings_.value("writeSidecar").toBool();
    const JobSnapshot snap = snapshotFor({}, {});
    uint64_t workBytes = 0; // FK-005: the largest print, reserved before the job starts
    for (const auto& w : work)
        workBytes = std::max(workBytes, itemWorkBytes(w.scan, w.item, false));
    jobs_->start(
        Lane::exportJob, tr("Exporting %n image area(s)", nullptr, static_cast<int>(work.size())),
        [work, projCopy, outcomes, dir, writeSidecar](JobContext& ctx) {
            std::string openPath;
            std::unique_ptr<fk::TiffSource> src;
            ScanGuard guard;
            // #194: what a cancel stops is neither written nor failed
            const auto add = [&](const ExportOutcome& o) {
                if (o.ok || !ctx.cancel.cancelled()) outcomes->push_back(o);
            };
            for (size_t i = 0; i < work.size(); ++i) {
                if (ctx.cancel.cancelled()) return;
                const auto& w = work[i];
                ExportOutcome o;
                o.itemId = w.item.itemId;
                if (QString e = guard.verify(w.scan, ctx.cancel); !e.isEmpty()) {
                    o.error = e;
                    add(o);
                    openPath.clear();
                    continue;
                }
                if (openPath != w.scan.path) {
                    auto s = fk::openScan(fk::pathFromUtf8(w.scan.path));
                    if (!s) {
                        o.error = errText(s.error());
                        add(o);
                        continue;
                    }
                    src = std::move(*s);
                    openPath = w.scan.path;
                }
                fk::ExportRequest req = w.req;
                int version = 1;
                const std::string base = stemOf(w.scan.path) + "_" + w.item.label + "_EDIT";
                req.output = fk::nextFreeVersionPath(fk::pathFromUtf8(dir), base,
                                                     fk::fileExtension(req.write.format), &version);
                fk::EditVersion ev;
                ev.editVersionId = fk::newUuid();
                ev.version = version;
                req.ids = fk::XmpIds{projCopy.projectId, w.scan.scanId, w.item.itemId, ev.editVersionId,
                                     fk::newUuid(),      version,       w.item.label,  "image_area"};
                auto rep = fk::exportRegion(*src, req, ctx.cancel, [&](double f, std::string_view) {
                    ctx.progress((static_cast<double>(i) + f) / static_cast<double>(work.size()),
                                 QString::fromStdString(w.item.label));
                });
                if (!rep) {
                    o.error = errText(rep.error());
                    add(o);
                    continue;
                }
                if (!guard.unchanged(w.scan)) {
                    std::error_code ec;
                    std::filesystem::remove(rep->output, ec);
                    o.error = changedWhileReading();
                    add(o);
                    openPath.clear();
                    continue;
                }
                ev.path = fk::pathToUtf8(rep->output);
                ev.version = rep->version; // the next one when another writer took the name meanwhile
                ev.exportedAt = fk::isoDateTimeNowUtc();
                ev.fileSha256 = rep->sha256;
                ev.format = fk::fileExtension(req.write.format);
                const fk::Sidecar sc = fk::makeSidecar(projCopy, w.scan, w.item, ev, *rep);
                // the record lives in the project; a portable sidecar file is optional (Settings)
                if (writeSidecar) {
                    ev.sidecar = fk::sidecarPathFor(ev.path);
                    const auto st = fk::saveSidecar(sc, fk::pathFromUtf8(ev.sidecar));
                    if (!st.ok()) {
                        o.error = errText(st.error());
                        outcomes->push_back(o);
                        continue;
                    }
                }
                o.ok = true;
                o.ev = ev;
                o.record = sc;
                o.label = w.item.label;
                o.notes = rep->notes;
                add(o);
            }
        },
        [this, outcomes, folder, snap, skipped, total = work.size()](const JobOutcome& jo) -> JobDone {
            const bool stopped = jo.cancelled && outcomes->size() < total; // else the cancel came too late
            tellExportNotes(*outcomes);
            int ok = 0, failed = skipped, unrecorded = 0, readOnlyWritten = 0;
            const bool sameProj = sameProject(snap);
            for (const auto& o : *outcomes) {
                if (!o.ok) {
                    ++failed;
                    if (const fk::ItemRecord* it = sameProj ? item(o.itemId) : nullptr)
                        notify(tr("%1: %2").arg(toQ(it->label), o.error), QStringLiteral("error"));
                    continue;
                }
                // export records describe the geometry that was exported, so they stay valid after later
                // edits; they are never written into a project opened after the export started, nor into a
                // read-only one (F17 M6)
                if (sameProj && readOnly_) {
                    ++readOnlyWritten;
                } else if (fk::ItemRecord* it = sameProj ? findItemMut(o.itemId) : nullptr) {
                    it->edits.push_back(o.ev);
                    if (o.record) project_.exportRecords.push_back(*o.record);
                    ++ok;
                } else if (sameProj) {
                    ++unrecorded; // F17 M12: the print was removed while the export ran
                    notify(tr("Written but not recorded (its print was removed meanwhile): %1")
                               .arg(QDir::toNativeSeparators(toQ(o.ev.path))),
                           QStringLiteral("warning"));
                }
            }
            if (readOnlyWritten)
                notify(tr("%n file(s) written but not recorded: the project is open read-only.", nullptr,
                          readOnlyWritten),
                       QStringLiteral("warning"));
            if (stopped) tellExportCanceled(total - outcomes->size());
            if (!sameProj) {
                notify(
                    tr("An export of the previous project finished; its files were kept but not recorded."),
                    QStringLiteral("warning"));
                return JobApply::outdated;
            }
            if (ok) touch(false);
            const int written = ok + unrecorded + readOnlyWritten;
            Q_EMIT exportFinished(folder, written, failed);
            if (failed)
                return {JobApply::failed, tr("%1 of %2 exports failed").arg(failed).arg(written + failed)};
            return JobDone::ended(!stopped);
        },
        workBytes);
}

void AppController::exportFullPrints(const QStringList& itemIds, bool allowDepthReduction) {
    const auto ids = resolveItems(itemIds);
    if (ids.empty()) return;
    const QString folder = defaultExportFolder();
    QDir().mkpath(folder);
    std::vector<ExportJobItem> work;
    const int skipped = reportMissingScans(ids); // F17 M12: never skipped silently
    for (const auto& id : ids) {
        const fk::ItemRecord* it = item(id);
        const fk::ScanRecord* s = scanOf(id);
        if (!it || !s || s->missing) continue;
        work.push_back({*s, *it, baseExportRequest(*it, true, allowDepthReduction)});
    }
    auto outcomes = std::make_shared<std::vector<ExportOutcome>>();
    const std::string dir = toStd(folder);
    const std::string projectId = project_.projectId;
    const JobSnapshot snap = snapshotFor({}, {});
    uint64_t workBytes = 0; // FK-005: the largest print, reserved before the job starts
    for (const auto& w : work)
        workBytes = std::max(workBytes, itemWorkBytes(w.scan, w.item, false));
    jobs_->start(
        Lane::exportJob, tr("Exporting %n full print(s)", nullptr, static_cast<int>(work.size())),
        [work, outcomes, dir, projectId](JobContext& ctx) {
            ScanGuard guard;
            // #194: what a cancel stops is neither written nor failed
            const auto add = [&](const ExportOutcome& o) {
                if (o.ok || !ctx.cancel.cancelled()) outcomes->push_back(o);
            };
            // U076: the last print's source stays open while the next print of the same scan opens, so it
            // takes the decoded pixels (a camera raw file is developed once, not once per print); released
            // before another scan opens, so memory is never higher than before
            std::shared_ptr<fk::TiffSource> kept;
            std::string keptPath;
            for (size_t i = 0; i < work.size(); ++i) {
                if (ctx.cancel.cancelled()) return;
                const auto& w = work[i];
                ExportOutcome o;
                o.itemId = w.item.itemId;
                if (keptPath != w.scan.path) kept.reset();
                if (QString e = guard.verify(w.scan, ctx.cancel); !e.isEmpty()) {
                    o.error = e;
                    add(o);
                    continue;
                }
                auto opened = fk::openScan(fk::pathFromUtf8(w.scan.path));
                if (!opened) {
                    o.error = errText(opened.error());
                    add(o);
                    continue;
                }
                std::shared_ptr<fk::TiffSource> s = std::move(*opened);
                kept = s;
                keptPath = w.scan.path;
                fk::ExportRequest req = w.req;
                int version = 1;
                req.output = fk::nextFreeVersionPath(
                    fk::pathFromUtf8(dir),
                    stemOf(w.scan.path) + "_" + w.item.label +
                        (req.target == fk::ExportTarget::full_print ? "_FULL" : "_EDIT"),
                    fk::fileExtension(req.write.format), &version);
                req.ids = fk::XmpIds{projectId,     w.scan.scanId, w.item.itemId, "",
                                     fk::newUuid(), version,       w.item.label,  "real_scan"};
                auto rep = fk::exportRegion(*s, req, ctx.cancel, [&](double f, std::string_view) {
                    ctx.progress((static_cast<double>(i) + f) / static_cast<double>(work.size()),
                                 QString::fromStdString(w.item.label));
                });
                if (!rep)
                    o.error = errText(rep.error());
                else if (!guard.unchanged(w.scan)) {
                    std::error_code ec;
                    std::filesystem::remove(rep->output, ec);
                    o.error = changedWhileReading();
                } else {
                    o.ok = true;
                    o.fullPath = fk::pathToUtf8(rep->output);
                    o.label = w.item.label;
                    o.notes = rep->notes;
                }
                add(o);
            }
        },
        [this, outcomes, folder, snap, skipped, total = work.size()](const JobOutcome& jo) -> JobDone {
            const bool stopped = jo.cancelled && outcomes->size() < total;
            if (stopped) tellExportCanceled(total - outcomes->size());
            tellExportNotes(*outcomes);
            int ok = 0, failed = skipped;
            for (const auto& o : *outcomes) {
                if (o.ok)
                    ++ok;
                else {
                    ++failed;
                    notify(o.error, QStringLiteral("error"));
                }
            }
            if (!sameProject(snap)) return JobApply::outdated; // files kept; nothing to record
            Q_EMIT exportFinished(folder, ok, failed);
            if (failed) return {JobApply::failed, tr("%1 of %2 exports failed").arg(failed).arg(ok + failed)};
            return JobDone::ended(!stopped);
        },
        workBytes);
}

// ---- relink -------------------------------------------------------------------------------------------

namespace {

/// "file_hash+embedded_ids+content": the supporting evidence of an option (stored as EditVersion::matchedBy).
QString supportSummary(const fk::RelinkOption& o) {
    QStringList k;
    for (const auto& e : o.evidence)
        if (e.supports) k << QString::fromLatin1(fk::evidenceKindName(e.kind));
    if (o.newAlignment) k << QStringLiteral("manual_alignment");
    k.removeDuplicates();
    return k.join(QLatin1Char('+'));
}

fk::Result<fk::ImageBuffer> bufferOf(const QImage& image) {
    const QImage im = image.convertToFormat(QImage::Format_RGB888);
    auto buf = fk::ImageBuffer::create(im.width(), im.height(), 3, 8);
    if (!buf) return buf.error();
    for (int y = 0; y < im.height(); ++y)
        std::memcpy(buf->row(y), im.constScanLine(y), static_cast<size_t>(im.width()) * 3);
    return buf;
}

const QStringList kChoiceKeys = {"itemId",
                                 "editVersionId",
                                 "label",
                                 "scanName",
                                 "source",
                                 "actions",
                                 "score",
                                 "signaturePass",
                                 "sizeMatches",
                                 "rotate",
                                 "depthLower",
                                 "ok",
                                 "newAlignment",
                                 "alignmentKey",
                                 "conflict",
                                 "alignmentMode",
                                 "rotationReliable",
                                 "rotateSource",
                                 "allowedRotations",
                                 "rotationScores",
                                 "gradedW",
                                 "gradedH",
                                 "iccChoices",
                                 "iccChoice",
                                 "iccSha256",
                                 "iccInvalid",
                                 "gradedIccSha256"};

/// Copies the chosen option into the row's top-level fields (what applyRelink and the dialog read).
void selectOption(QVariantMap& row, int choice, bool accept) {
    const QVariantList opts = row.value("options").toList();
    row["choice"] = choice;
    row["matched"] = !opts.isEmpty();
    if (choice < 0 || choice >= opts.size()) {
        for (const auto& k : kChoiceKeys)
            row.remove(k);
        row["ok"] = false;
        row["accept"] = false;
        return;
    }
    const QVariantMap o = opts[choice].toMap();
    for (const auto& k : kChoiceKeys)
        row[k] = o.value(k);
    row["accept"] = accept && o.value("ok").toBool();
}

} // namespace

void AppController::relinkFiles(const QVariantList& urls, const QString& targetItemId, bool update) {
    std::vector<std::string> files;
    for (const auto& u : urls)
        files.push_back(toStd(localPath(u)));
    if (files.empty()) return;
    const fk::Project projCopy = project_;
    const std::string target = toStd(targetItemId);
    // the target's current image area, sampled from the scan preview (content check of a new alignment)
    QImage preview;
    int proxyScale = 1;
    // FK-005: a proxy given back to the cache budget is read again in the job (the same proxy as on screen),
    // so the assessment never depends on what the cache still holds
    std::optional<fk::ScanRecord> rereadScan;
    uint64_t workBytes = 0;
    for (const auto& sc : project_.scans)
        for (const auto& it : sc.items)
            if (target.empty() || it.itemId == target)
                workBytes = std::max(workBytes, itemWorkBytes(sc, it, true));
    if (const fk::ScanRecord* s = target.empty() ? nullptr : scanOf(target)) {
        if (auto r = rt_.find(s->scanId); r != rt_.end()) {
            preview = r->second.display;
            proxyScale = r->second.proxyScale;
        }
        if (preview.isNull() && !s->missing && !s->changed) {
            rereadScan = *s;
            workBytes += scanWorkBytes(*s);
        }
    }
    auto rows = std::make_shared<QVariantList>();
    auto aligned = std::make_shared<std::map<QString, fk::Sidecar>>();
    auto profiles = std::make_shared<std::map<std::string, std::vector<uint8_t>>>();
    const JobSnapshot snap = snapshotFor({}, {});
    const QVariantMap st = settings_; // F12 (U066): how an untagged scan's colors are read
    jobs_->start(
        Lane::exportJob, tr("Checking %n graded file(s)", nullptr, static_cast<int>(files.size())),
        [files, projCopy, target, preview, proxyScale, rereadScan, rows, aligned, profiles,
         st](JobContext& ctx) {
            std::map<std::string, std::vector<uint8_t>> scanIccCache; // scan path → its embedded profile
            auto scanIccOf = [&](const std::string& scanId) -> const std::vector<uint8_t>& {
                static const std::vector<uint8_t> none;
                for (const auto& s : projCopy.scans)
                    if (s.scanId == scanId) {
                        auto f = scanIccCache.find(s.path);
                        if (f == scanIccCache.end()) {
                            auto src = fk::openScan(fk::pathFromUtf8(s.path));
                            f = scanIccCache
                                    .emplace(s.path, src ? (*src)->info().icc : std::vector<uint8_t>{})
                                    .first;
                        }
                        return f->second;
                    }
                return none;
            };
            const fk::ScanRecord* tScan = nullptr;
            const fk::ItemRecord* tItem = nullptr;
            for (const auto& s : projCopy.scans)
                for (const auto& it : s.items)
                    if (it.itemId == target) {
                        tScan = &s;
                        tItem = &it;
                    }
            std::optional<fk::ImageBuffer> previewBuf;
            QImage targetPreview = preview;
            int targetScale = proxyScale;
            if (tItem && targetPreview.isNull() && rereadScan &&
                ScanGuard().verify(*rereadScan, ctx.cancel).isEmpty())
                if (auto src = fk::openScan(fk::pathFromUtf8(rereadScan->path)))
                    if (auto proxy =
                            fk::buildProxy(**src, 3000, ctx.cancel, [](double, std::string_view) {})) {
                        DisplayConverter conv;
                        if (conv.init(withAssumedIcc((*src)->info(), assumedIccOf(*rereadScan, st)))) {
                            targetPreview = conv.convertProxy(*proxy);
                            targetScale = proxy->scale;
                        }
                    }
            if (tItem && !targetPreview.isNull())
                if (auto buf = bufferOf(targetPreview)) previewBuf = std::move(buf.value());
            auto where = [&](const std::string& itemId) {
                QVariantMap m;
                for (const auto& s : projCopy.scans)
                    for (const auto& it : s.items)
                        if (it.itemId == itemId) {
                            m["label"] = toQ(it.label);
                            m["scanName"] = fromPath(fk::pathFromUtf8(s.path).filename());
                        }
                return m;
            };
            for (size_t i = 0; i < files.size(); ++i) {
                if (ctx.cancel.cancelled()) return;
                ctx.progress(static_cast<double>(i) / files.size(), QString());
                const auto path = fk::pathFromUtf8(files[i]);
                QVariantMap row{{"file", toQ(files[i])},
                                {"fileName", fromPath(path.filename())},
                                {"target", toQ(target)},
                                {"options", QVariantList()}};
                fk::ImageInfo info;
                auto img = fk::readImageFile(path, &info);
                if (!img) {
                    row["decision"] = QStringLiteral("none");
                    selectOption(row, -1, false);
                    row["message"] = errText(img.error());
                    rows->push_back(row);
                    continue;
                }
                const fk::RelinkInput in = fk::describeGradedFile(path, *img);
                row["sha256"] = toQ(in.sha256);
                // a new alignment places the file on the print's current image area, shaped like the file
                fk::ExportGeometry ag;
                fk::Signature area;
                if (tItem) {
                    ag = previewBuf ? fk::alignmentGeometry(*tScan, *tItem, in.size, *previewBuf, targetScale,
                                                            in.signature)
                                    : fk::alignmentGeometry(*tScan, *tItem, in.size);
                    if (previewBuf) area = fk::signatureOfExport(*previewBuf, ag, targetScale);
                }
                const fk::RelinkAssessment a =
                    fk::assessRelink(in, projCopy, target, area.valid ? &area : nullptr);
                const QString decision = QString::fromLatin1(fk::relinkDecisionName(a.decision));
                row["decision"] = decision;
                QVariantList options;
                if (a.decision != fk::RelinkDecision::none) {
                    for (const fk::RelinkOption& o : a.options) {
                        // list what some evidence speaks for (other prints stay reachable via "Assign to …")
                        const bool supported =
                            o.hashMatch || o.contentPass || o.newAlignment || !target.empty() ||
                            std::any_of(o.evidence.begin(), o.evidence.end(), [](const fk::Evidence& e) {
                                return e.supports && (e.kind == fk::EvidenceKind::embedded_ids ||
                                                      e.kind == fk::EvidenceKind::file_name);
                            });
                        if (!supported) continue;
                        QVariantMap om = where(o.itemId);
                        om["itemId"] = toQ(o.itemId);
                        om["newAlignment"] = o.newAlignment;
                        om["conflict"] = o.conflict;
                        om["contentScore"] = o.contentScore;
                        om["contentPass"] = o.contentPass;
                        om["source"] = supportSummary(o);
                        QVariantList ev;
                        for (const auto& e : o.evidence) {
                            QString text;
                            switch (e.kind) {
                            case fk::EvidenceKind::file_hash:
                                text = tr("identical to the exported file");
                                break;
                            case fk::EvidenceKind::embedded_ids:
                                text = e.supports ? tr("embedded IDs name this print")
                                                  : tr("embedded IDs name another print");
                                break;
                            case fk::EvidenceKind::file_name:
                                text = e.supports ? tr("file name names this print")
                                                  : tr("file name names another print");
                                break;
                            case fk::EvidenceKind::content:
                                text =
                                    (o.contentPass ? tr("picture matches (%1 %)")
                                     : e.supports ? tr("picture is similar, below the match threshold (%1 %)")
                                                  : tr("picture differs (%1 %)"))
                                        .arg(qRound(o.contentScore * 100));
                                break;
                            case fk::EvidenceKind::user_target:
                                text = tr("chosen by you");
                                break;
                            }
                            ev << QVariantMap{{"kind", QString::fromLatin1(fk::evidenceKindName(e.kind))},
                                              {"supports", e.supports},
                                              {"text", text}};
                        }
                        om["evidence"] = ev;
                        fk::Sidecar rec;
                        if (o.newAlignment) {
                            if (!tItem || o.itemId != tItem->itemId) continue;
                            rec = fk::alignmentRecord(projCopy, *tScan, *tItem, ag, area,
                                                      fk::pathToUtf8(path.filename()), in.sha256);
                            const QString key = toQ(files[i]) + QLatin1Char('|') + toQ(o.itemId);
                            (*aligned)[key] = rec;
                            om["alignmentKey"] = key;
                        } else if (const fk::Sidecar* r = fk::findExportRecord(projCopy, o.editVersionId)) {
                            rec = *r;
                        } else {
                            continue;
                        }
                        om["alignmentMode"] = QString::fromLatin1(fk::geometryModeName(rec.geometry.mode));
                        om["editVersionId"] = toQ(rec.editVersionId);
                        om["version"] = rec.version;
                        const fk::RelinkCheck chk = fk::checkEdited(rec, *img, info);
                        QStringList actions;
                        for (const auto& x : chk.actionsNeeded)
                            actions << toQ(x);
                        om["actions"] = actions;
                        om["score"] = chk.signatureScore;
                        om["signaturePass"] = chk.signaturePass;
                        om["sizeMatches"] = chk.sizeMatches;
                        om["rotate"] = chk.suggestedRotate * 90;
                        om["rotationReliable"] = chk.rotationReliable;
                        om["rotateSource"] =
                            chk.rotationReliable
                                ? (chk.suggestedRotate ? QStringLiteral("content") : QStringLiteral("none"))
                                : QString();
                        QVariantList allowed, scores;
                        for (int k : chk.allowedRotations)
                            allowed << k * 90;
                        for (double x : chk.rotationScores)
                            scores << x;
                        om["allowedRotations"] = allowed;
                        om["rotationScores"] = scores;
                        om["gradedW"] = static_cast<qlonglong>(img->width());
                        om["gradedH"] = static_cast<qlonglong>(img->height());
                        om["depthLower"] = chk.depthLower;
                        // FK-003: no usable embedded profile → the user confirms how to read the colours
                        om["iccInvalid"] = chk.iccInvalid;
                        om["gradedIccSha256"] = info.icc.empty()
                                                    ? QString()
                                                    : toQ(fk::sha256Hex(info.icc.data(), info.icc.size()));
                        if (chk.iccMissing || chk.iccInvalid) {
                            QVariantList choices;
                            QString def, defSha;
                            for (const auto& c :
                                 fk::iccChoicesFor(rec, scanIccOf(o.scanId), projCopy.iccProfiles)) {
                                const QString d = toQ(c.description);
                                const QString label = c.id == "export"
                                                          ? tr("Profile of the export: %1").arg(d)
                                                      : c.id == "scan" ? tr("Profile of the scan: %1").arg(d)
                                                                       : d;
                                choices << QVariantMap{
                                    {"id", toQ(c.id)}, {"label", label}, {"sha256", toQ(c.sha256)}};
                                (*profiles)[c.sha256] = c.icc;
                                // pre-selected only for a missing profile whose export profile is identified;
                                // an unreadable one is never guessed
                                if (c.id == "export" && chk.iccMissing && !chk.iccInvalid) {
                                    def = toQ(c.id);
                                    defSha = toQ(c.sha256);
                                }
                            }
                            om["iccChoices"] = choices;
                            om["iccChoice"] = def;
                            om["iccSha256"] = defSha;
                        }
                        const bool placeable = !actions.contains(QStringLiteral("manual_alignment"));
                        om["ok"] = placeable;
                        if (!placeable)
                            om["message"] =
                                o.newAlignment
                                    ? tr("The graded file's aspect ratio differs from this print's image "
                                         "area. "
                                         "Crop or resize it to the image area first; it is never stretched.")
                                    : tr("The graded file's aspect ratio differs from the export; it cannot "
                                         "be "
                                         "placed without stretching.");
                        // pre-accepted only when nothing needs confirming: same size, no turn, clear picture
                        om["acceptDefault"] = a.decision == fk::RelinkDecision::unique && placeable &&
                                              !o.newAlignment && chk.signaturePass && chk.sizeMatches &&
                                              chk.rotationReliable && chk.suggestedRotate == 0 &&
                                              !chk.iccMissing && !chk.iccInvalid;
                        options << om;
                    }
                }
                row["options"] = options;
                const bool unique = a.decision == fk::RelinkDecision::unique && !options.isEmpty();
                selectOption(row, unique ? 0 : -1,
                             unique && options.first().toMap().value("acceptDefault").toBool());
                if (options.isEmpty())
                    row["message"] = target.empty()
                                         ? tr("No matching print. Choose the print this file belongs to.")
                                         : tr("This print cannot take the file.");
                else if (!unique)
                    row["message"] =
                        std::any_of(options.begin(), options.end(),
                                    [](const QVariant& v) { return v.toMap().value("conflict").toBool(); })
                            ? tr("The evidence disagrees. Check which print this file belongs to.")
                        : options.size() > 1
                            ? tr("Several prints or exports fit. Choose one.")
                            : tr("Only the picture matches. Confirm the print or choose another.");
                else if (!row.value("ok").toBool())
                    row["message"] = options.first().toMap().value("message");
                else if (row.value("newAlignment").toBool())
                    row["message"] = row.value("alignmentMode").toString() == QLatin1String("pixel_crop")
                                         ? tr("New alignment: this print has no export in this project. The "
                                              "graded image is "
                                              "placed on its current image area as an unrotated crop.")
                                         : tr("New alignment: this print has no export in this project. The "
                                              "graded image is "
                                              "placed on its current image area, straightened.");
                rows->push_back(row);
            }
        },
        [this, rows, aligned, profiles, snap, update](const JobOutcome& o) -> JobDone {
            if (o.cancelled) return JobApply::applied;
            if (!sameProject(snap)) return JobApply::outdated; // rows refer to the previous project's prints
            for (auto& [sha, bytes] : *profiles)
                knownIcc_[sha] = bytes;
            for (auto& [k, rec] : *aligned)
                pendingAlignments_[k] = rec;
            if (update)
                for (const auto& r : *rows)
                    Q_EMIT relinkRowUpdated(r.toMap());
            else
                Q_EMIT relinkResults(*rows);
            return JobApply::applied;
        },
        workBytes);
}

QVariantList AppController::relinkTargets() const {
    QVariantList out;
    for (const auto& s : project_.scans)
        for (const auto& it : s.items)
            out << QVariantMap{{"id", toQ(it.itemId)},
                               {"label", toQ(it.label)},
                               {"scanName", fromPath(fk::pathFromUtf8(s.path).filename())}};
    return out;
}

void AppController::dropFiles(const QVariantList& urls) {
    QVariantList scans, graded;
    for (const auto& u : urls) {
        const QString file = localPath(u);
        const QString lower = file.toLower();
        if (lower.endsWith(QLatin1String(".fkproj")) ||
            (QFileInfo(file).isDir() && fk::isLibraryFolder(toPath(file)))) {
            Q_EMIT openRequested(
                file); // FK-001: QML asks about unsaved changes first (UX-05: also a library)
            return;
        }
        // U067: a scan-format file is a graded file when it carries our IDs or an export name, else a
        // scan; other files go to relinking, which explains what it cannot read
        const bool isGraded = !hasScanExtension(lower) || isGradedImage(file);
        (isGraded ? graded : scans) << u;
    }
    if (!scans.isEmpty()) importScans(scans);
    if (!graded.isEmpty()) relinkFiles(graded);
}

void AppController::openSystemFiles(const QStringList& paths) {
    QVariantList urls;
    for (const QString& p : paths)
        urls << QUrl::fromLocalFile(QFileInfo(p).absoluteFilePath());
    if (!urls.isEmpty()) dropFiles(urls);
}

bool AppController::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::FileOpen) {
        const auto* fo = static_cast<QFileOpenEvent*>(event);
        const QString file = fo->file().isEmpty() ? fo->url().toLocalFile() : fo->file();
        if (!file.isEmpty()) {
            openSystemFiles({file});
            return true;
        }
    }
    return QObject::eventFilter(watched, event);
}

QVariantList AppController::privacyPreview() const {
    QVariantList out;
    auto r = rt_.find(curScan_);
    if (r == rt_.end() || !r->second.metaKnown) return out;
    const QString fmt = settings_.value("exportFormat").toString();
    const fk::TagChannel tags = fmt == QLatin1String("tif")   ? fk::TagChannel::tiff
                                : fmt == QLatin1String("dng") ? fk::TagChannel::dng
                                                              : fk::TagChannel::none;
    const fk::MetadataSet filtered =
        fk::applyPrivacy(r->second.meta, privacyOf(settings_.value("privacy").toString()));
    for (const auto& f : fk::writtenMetadata(filtered, tags))
        out << QVariantMap{{"name", toQ(f.name)},
                           {"value", toQ(f.value)},
                           {"identity", f.cls == fk::PrivacyClass::identity}};
    return out;
}

QVariantMap AppController::loadIccProfile(const QVariant& url) {
    QFile f(localPath(url));
    if (!f.open(QIODevice::ReadOnly)) return {{"ok", false}, {"error", tr("Cannot read the file.")}};
    const QByteArray data = f.readAll();
    const std::vector<uint8_t> bytes(data.begin(), data.end());
    auto prof = fk::Profile::fromIcc(bytes);
    if (!prof)
        return {{"ok", false}, {"error", tr("Not a usable ICC profile: %1").arg(errText(prof.error()))}};
    knownIcc_[prof->sha256()] = bytes;
    return {{"ok", true},
            {"id", QStringLiteral("file")},
            {"label", tr("Profile file: %1").arg(toQ(prof->description()))},
            {"sha256", toQ(prof->sha256())}};
}

void AppController::applyRelink(const QVariantList& rows) {
    if (!canEdit()) return;
    int n = 0, changed = 0, unoriented = 0, noProfile = 0;
    for (const QVariant& v : rows) {
        const QVariantMap r = v.toMap();
        if (!r.value("accept").toBool() || !r.value("ok").toBool()) continue;
        fk::ItemRecord* it = findItemMut(toStd(r.value("itemId").toString()));
        if (!it) continue;
        const QStringList actions = r.value("actions").toStringList();
        if (actions.contains(QStringLiteral("choose_rotation")) &&
            r.value("rotateSource").toString() != QLatin1String("user")) {
            ++unoriented; // the picture cannot tell the turn: the user must choose it (FK-002)
            continue;
        }
        const bool needsIcc = actions.contains(QStringLiteral("choose_icc"));
        const std::string iccSha = toStd(r.value("iccSha256").toString());
        const auto iccBytes = knownIcc_.find(iccSha);
        if (needsIcc && (iccSha.empty() || iccBytes == knownIcc_.end())) {
            ++noProfile; // no usable profile: how to read the colours must be confirmed (FK-003)
            continue;
        }
        fk::EditVersion* ev = nullptr;
        if (r.value("newAlignment").toBool()) {
            auto pa = pendingAlignments_.find(r.value("alignmentKey").toString());
            if (pa == pendingAlignments_.end()) continue;
            const fk::Sidecar rec = pa->second;
            pendingAlignments_.erase(pa);
            if (!(rec.inner == it->inner) || !(rec.outer == it->outer)) {
                ++changed; // the print was edited after the check: its image area is not what was compared
                continue;
            }
            project_.exportRecords.push_back(rec);
            fk::EditVersion nv;
            nv.editVersionId = rec.editVersionId;
            nv.version = rec.version;
            nv.format = toStd(QFileInfo(r.value("file").toString()).suffix().toLower());
            it->edits.push_back(nv);
            ev = &it->edits.back();
        } else {
            for (auto& e : it->edits)
                if (toQ(e.editVersionId) == r.value("editVersionId").toString()) ev = &e;
            if (!ev) continue;
        }
        ev->relinkedPath = toStd(r.value("file").toString());
        ev->relinkedSha256 = toStd(r.value("sha256").toString());
        ev->matchedBy = toStd(r.value("source").toString());
        ev->relinkedAt = fk::isoDateTimeNowUtc();
        fk::RelinkTransform& t = ev->relinkTransform;
        t.set = true;
        t.rotate = ((r.value("rotate").toInt() / 90) % 4 + 4) % 4;
        t.rotateSource = toStd(r.value("rotateSource").toString());
        if (t.rotateSource.empty()) t.rotateSource = t.rotate ? "content" : "none";
        t.scale = actions.contains(QStringLiteral("scale"));
        t.lowerDepth = actions.contains(QStringLiteral("accept_lower_depth"));
        const QVariantList scores = r.value("rotationScores").toList();
        t.contentScore = scores.size() == 4 ? scores[t.rotate].toDouble() : r.value("score").toDouble();
        t.gradedSize = {r.value("gradedW").toLongLong(), r.value("gradedH").toLongLong()};
        t.iccSource.clear();
        t.iccSha256.clear();
        t.gradedIccSha256 = toStd(r.value("gradedIccSha256").toString());
        t.gradedIccRecorded = true;
        if (needsIcc) {
            t.iccSource = toStd(r.value("iccChoice").toString());
            t.iccSha256 = iccSha;
            project_.iccProfiles[iccSha] = iccBytes->second;
        }
        relinkChecks_[it->itemId] = r;
        invalidateItem(it->itemId);
        ++n;
    }
    if (changed)
        notify(tr("%n print(s) changed after the check; check the graded file again.", nullptr, changed),
               QStringLiteral("warning"));
    if (unoriented)
        notify(tr("%n file(s) not relinked: choose the orientation first.", nullptr, unoriented),
               QStringLiteral("warning"));
    if (noProfile)
        notify(tr("%n file(s) not relinked: choose how to read their colors first.", nullptr, noProfile),
               QStringLiteral("warning"));
    if (n) {
        touch(false);
        notify(tr("Relinked %n graded file(s).", nullptr, n));
    }
}

// ---- final output -------------------------------------------------------------------------------------

namespace {
/// `img` (grey+alpha or RGB+alpha, 8 or 16 bits) composited onto an opaque colour (16-bit RGB): the alpha
/// channel is gone.
fk::Result<fk::ImageBuffer> flattenOnto(const fk::ImageBuffer& img, const std::array<uint16_t, 3>& color) {
    const int ch = img.channels(), out = ch - 1, bits = img.bits();
    auto r = fk::ImageBuffer::create(img.width(), img.height(), out, bits);
    if (!r) return r.error();
    const double maxV = bits == 16 ? 65535.0 : 255.0;
    double bg[3];
    for (int c = 0; c < 3; ++c)
        bg[c] = color[c] / 65535.0 * maxV;
    const double grey = 0.2126 * bg[0] + 0.7152 * bg[1] + 0.0722 * bg[2];
    auto get = [bits](const uint8_t* p, int64_t i) -> double {
        if (bits == 16) {
            uint16_t v;
            std::memcpy(&v, p + i * 2, 2);
            return v;
        }
        return p[i];
    };
    auto put = [bits](uint8_t* p, int64_t i, double v) {
        if (bits == 16) {
            const auto u = static_cast<uint16_t>(std::lround(std::clamp(v, 0.0, 65535.0)));
            std::memcpy(p + i * 2, &u, 2);
        } else {
            p[i] = static_cast<uint8_t>(std::lround(std::clamp(v, 0.0, 255.0)));
        }
    };
    for (int64_t y = 0; y < img.height(); ++y) {
        const uint8_t* s = img.row(y);
        uint8_t* d = r->row(y);
        for (int64_t x = 0; x < img.width(); ++x) {
            const double a = get(s, x * ch + out) / maxV;
            for (int c = 0; c < out; ++c) {
                const double b = out == 1 ? grey : bg[c];
                put(d, x * out + c, get(s, x * ch + c) * a + b * (1.0 - a));
            }
        }
    }
    return std::move(*r);
}

/// The depth a final output is written in from material of `srcBits` (format and "final bits" settings).
int finalOutputBits(const QVariantMap& st, int srcBits) {
    const QString fmt = st.value("finalFormat").toString();
    if (fmt == QLatin1String("jpg")) return 8;
    if (fmt == QLatin1String("dng")) return 16;
    const int b = st.value("finalBits").toInt();
    return b > 0 ? b : srcBits;
}
} // namespace

bool AppController::finalReducesDepth(int srcBits) const {
    return finalOutputBits(settings_, srcBits) < srcBits;
}

QVariantMap AppController::prepareFinal(const QStringList& itemIds) {
    const auto ids = resolveItems(itemIds);
    QVariantList ready, missing;
    QStringList needs;
    for (const auto& id : ids) {
        const fk::ItemRecord* it = item(id);
        const bool rel = std::any_of(it->edits.begin(), it->edits.end(),
                                     [](const fk::EditVersion& e) { return !e.relinkedPath.empty(); });
        // M-3 leftover (#82): "P01" alone repeats on every single-print scan; the scan's name tells them
        // apart
        const fk::ScanRecord* sc = scanOf(id);
        const QVariantMap m{{"id", toQ(id)},
                            {"label", toQ(it->label)},
                            {"scan", sc ? QFileInfo(toQ(sc->path)).fileName() : QString()}};
        if (rel) {
            ready << m;
            const fk::EditVersion* ev = nullptr;
            for (const auto& e : it->edits)
                if (!e.relinkedPath.empty()) ev = &e;
            if (ev && ev->relinkTransform.set) continue; // confirmed when relinked
            if (auto c = relinkChecks_.find(id); c != relinkChecks_.end())
                for (const auto& a : c->second.value("actions").toStringList())
                    if (!needs.contains(a)) needs << a;
        } else {
            missing << m;
        }
    }
    // audit M1/H5: writing 8 bits from 16-bit material is its own consent, asked here — the relink's "accept
    // a graded file of lower depth" is not it
    const bool synthetic = settings_.value("finalMode").toString() == QLatin1String("synthetic");
    for (const QVariant& r : ready) {
        const fk::ScanRecord* s = scanOf(toStd(r.toMap().value("id").toString()));
        // a synthetic frame is written from the graded file, which may have 16 bits whatever the scan has
        if (s && finalReducesDepth(synthetic ? 16 : s->info.bitsPerSample)) {
            needs << QStringLiteral("reduce_output_depth");
            break;
        }
    }
    return {{"ready", ready}, {"missing", missing}, {"actions", needs}, {"folder", defaultExportFolder()}};
}

namespace {
struct FinalJobItem {
    fk::ScanRecord scan;
    fk::ItemRecord item;
    fk::EditVersion ev;
    fk::Result<fk::Sidecar> record; ///< export record (project, else the portable sidecar file)
};
QColor parseColor(const QString& s) {
    QColor c(s);
    return c.isValid() ? c : QColor(Qt::white);
}
} // namespace

void AppController::exportFinal(const QStringList& itemIds, const QVariantMap& confirmations) {
    const auto ids = resolveItems(itemIds);
    std::vector<FinalJobItem> work;
    for (const auto& id : ids) {
        const fk::ItemRecord* it = item(id);
        const fk::ScanRecord* s = scanOf(id);
        if (!it || !s) continue;
        for (auto e = it->edits.rbegin(); e != it->edits.rend(); ++e)
            if (!e->relinkedPath.empty()) {
                work.push_back({*s, *it, *e, fk::exportRecordFor(project_, *e)});
                break;
            }
    }
    if (work.empty()) {
        notify(tr("No relinked graded files to export."), QStringLiteral("warning"));
        return;
    }
    const QString folder = defaultExportFolder();
    QDir().mkpath(folder);
    const QVariantMap st = settings_;
    const bool allowScale = confirmations.value("scale").toBool();
    const bool allowDepth = confirmations.value("accept_lower_depth").toBool();
    // audit M1: the output's own consent (8-bit or JPEG final from 16-bit material), never the relink's
    const bool allowOutputDepth = confirmations.value("reduce_output_depth").toBool();
    const std::string dir = toStd(folder), projectId = project_.projectId;
    const fk::IccStore iccStore = project_.iccProfiles;
    auto outcomes = std::make_shared<std::vector<ExportOutcome>>();
    const JobSnapshot snap = snapshotFor({}, {});
    uint64_t workBytes = 0; // FK-005: the largest print and its graded file, reserved before the job starts
    for (const auto& w : work)
        workBytes = std::max(workBytes, itemWorkBytes(w.scan, w.item, true));
    jobs_->start(
        Lane::exportJob, tr("Final export of %n print(s)", nullptr, static_cast<int>(work.size())),
        [work, st, allowScale, allowDepth, allowOutputDepth, dir, projectId, outcomes,
         iccStore](JobContext& ctx) {
            const bool synthetic = st.value("finalMode").toString() == QLatin1String("synthetic");
            ScanGuard guard;
            // #194: what a cancel stops is neither written nor failed
            const auto add = [&](const ExportOutcome& o) {
                if (o.ok || !ctx.cancel.cancelled()) outcomes->push_back(o);
            };
            // U076: as in the full-print export, one development of a camera raw file for all its prints
            std::shared_ptr<fk::TiffSource> kept;
            std::string keptPath;
            for (size_t i = 0; i < work.size(); ++i) {
                if (ctx.cancel.cancelled()) return;
                const auto& w = work[i];
                ExportOutcome o;
                o.itemId = w.item.itemId;
                auto fail = [&](const QString& e) {
                    o.error = toQ(w.item.label) + QStringLiteral(": ") + e;
                    add(o);
                };
                if (keptPath != w.scan.path) kept.reset();
                if (QString e = guard.verify(w.scan, ctx.cancel); !e.isEmpty()) {
                    fail(e);
                    continue;
                }
                auto opened = fk::openScan(fk::pathFromUtf8(w.scan.path));
                if (!opened) {
                    fail(errText(opened.error()));
                    continue;
                }
                std::shared_ptr<fk::TiffSource> src = std::move(*opened);
                kept = src;
                keptPath = w.scan.path;
                const auto& sc = w.record;
                if (!sc) {
                    fail(errText(sc.error()));
                    continue;
                }
                // FK-007: the graded file is the confirmed one, or graded again with the same picture
                const auto gradedPath = fk::pathFromUtf8(w.ev.relinkedPath);
                const fk::FileStamp gradedStamp = fk::fileStamp(gradedPath);
                auto gradedSha = fk::sha256File(gradedPath, &ctx.cancel);
                fk::ImageInfo ei;
                auto edited = fk::readImageFile(gradedPath, &ei);
                if (!edited) {
                    fail(errText(edited.error()));
                    continue;
                }
                if (!gradedSha || !(fk::fileStamp(gradedPath) == gradedStamp)) {
                    fail(tr("The graded file changed while it was read."));
                    continue;
                }
                if (QString e = verifyGraded(w.ev, *sc, *edited, ei, *gradedSha, o.regradedSha256);
                    !e.isEmpty()) {
                    fail(e);
                    continue;
                }
                fk::WriteOptions wo;
                wo.format = formatOf(st.value("finalFormat").toString());
                wo.bits = st.value("finalBits").toInt();
                wo.compression = fk::Compression::lzw;
                const std::string ext = fk::fileExtension(wo.format);
                int version = 1;
                if (!synthetic) {
                    fk::CompositeRequest req;
                    req.outerRegion = w.item.outer;
                    req.frame = w.item.outer.quad;
                    req.inner = w.item.inner;
                    req.scanToEdit = sc->geometry.scanToOut;
                    req.editSize = sc->exportSize;
                    req.editExact = !sc->geometry.resampled;
                    req.edited = &*edited;
                    auto prof = fk::gradedProfile(ei, w.ev.relinkTransform, *sc, src->info().icc, iccStore);
                    if (!prof) {
                        fail(errText(prof.error()));
                        continue;
                    }
                    req.editedIcc = *prof;
                    QString why;
                    if (!relinkAdjust(w.ev, *sc, *edited, ei, allowScale, allowDepth, req.adjust, why)) {
                        fail(why);
                        continue;
                    }
                    req.mask = maskParamsOf(w.item, w.scan, st); // the same as the preview (UX-08)
                    req.color = exportColorPolicy(st, w.scan);   // F12 (U066): the working color space
                    o.mask = req.mask;
                    req.strokes = w.item.composite.strokes;
                    req.perspectiveAspect = fk::itemPerspectiveAspect(w.scan, w.item);
                    req.outputMode = req.perspectiveAspect || st.value("geometryMode").toString() ==
                                                                  QLatin1String("straighten")
                                         ? fk::GeometryMode::straightened
                                         : fk::GeometryMode::pixel_crop;
                    req.upright = fk::exportTurns(w.scan, w.item, st.value("applyUpright").toBool());
                    req.write = wo;
                    req.allowOutputDepthReduction = allowOutputDepth;
                    req.privacy = privacyOf(st.value("privacy").toString());
                    req.output = fk::nextFreeVersionPath(fk::pathFromUtf8(dir),
                                                         stemOf(w.scan.path) + "_" + w.item.label + "_FINAL",
                                                         ext, &version);
                    req.ids = fk::XmpIds{projectId,     w.scan.scanId, w.item.itemId, w.ev.editVersionId,
                                         fk::newUuid(), version,       w.item.label,  "real_scan"};
                    auto rep = fk::compositeItem(*src, req, ctx.cancel, [&](double f, std::string_view) {
                        ctx.progress((static_cast<double>(i) + f) / static_cast<double>(work.size()),
                                     QString::fromStdString(w.item.label));
                    });
                    if (!rep) {
                        fail(errText(rep.error()));
                        continue;
                    }
                    if (!guard.unchanged(w.scan)) {
                        std::error_code ec;
                        std::filesystem::remove(rep->output, ec);
                        fail(changedWhileReading());
                        continue;
                    }
                    o.fullPath = fk::pathToUtf8(rep->output);
                } else {
                    // Synthetic frame (PhotoFrame style, RFC-0008): graded picture + generated border.
                    fk::FrameSpec spec;
                    const QString mode = st.value("frameMode").toString();
                    spec.mode = mode == QLatin1String("equal")          ? fk::FrameSpecMode::equal
                                : mode == QLatin1String("canvas_ratio") ? fk::FrameSpecMode::canvas_ratio
                                                                        : fk::FrameSpecMode::sides;
                    spec.unit = st.value("frameUnit").toString() == QLatin1String("px")
                                    ? fk::FrameUnit::pixels
                                    : fk::FrameUnit::percent_long_edge;
                    spec.top = st.value("frameTop").toDouble();
                    spec.right = st.value("frameRight").toDouble();
                    spec.bottom = st.value("frameBottom").toDouble();
                    spec.left = st.value("frameLeft").toDouble();
                    spec.ratioW = st.value("frameRatioW").toDouble();
                    spec.ratioH = st.value("frameRatioH").toDouble();
                    spec.minMargin = st.value("frameMinMargin").toDouble();
                    if (st.value("frameColorSource").toString() == QLatin1String("scanned")) {
                        if (auto c = fk::sampleFrameColor(*src, w.item.outer, w.item.inner)) spec.color = *c;
                    } else {
                        const QColor c = parseColor(st.value("frameColor").toString());
                        spec.color = {static_cast<uint16_t>(c.red() * 257),
                                      static_cast<uint16_t>(c.green() * 257),
                                      static_cast<uint16_t>(c.blue() * 257)};
                    }
                    // audit H5: the graded pixels are in the profile confirmed at relink (as the real-frame
                    // path reads them), never in a missing embedded one; "none" = the scan's own space
                    auto prof = fk::gradedProfile(ei, w.ev.relinkTransform, *sc, src->info().icc, iccStore);
                    if (!prof) {
                        fail(errText(prof.error()));
                        continue;
                    }
                    auto framed = fk::renderSyntheticFrame(*edited, spec);
                    if (!framed) {
                        fail(errText(framed.error()));
                        continue;
                    }
                    // JPEG has no alpha: a graded file with transparency (a round image area) is laid onto
                    // the frame colour, as the real-frame JPEG fills outside a round image (ST, U039c)
                    if (wo.format == fk::FileFormat::jpeg &&
                        (framed->channels() == 2 || framed->channels() == 4)) {
                        auto flat = flattenOnto(*framed, spec.color);
                        if (!flat) {
                            fail(errText(flat.error()));
                            continue;
                        }
                        framed = std::move(*flat);
                    }
                    // audit H5: 16-bit never silently becomes 8-bit (JPEG, "final bits 8")
                    wo.bits = finalOutputBits(st, framed->bits());
                    if (wo.bits < framed->bits() && !allowOutputDepth) {
                        fail(errText(fk::makeError(fk::Errc::needs_confirmation,
                                                   "This export would reduce 16-bit data to 8-bit")));
                        continue;
                    }
                    const auto out = fk::nextFreeVersionPath(
                        fk::pathFromUtf8(dir), stemOf(w.scan.path) + "_" + w.item.label + "_FRAMED", ext,
                        &version);
                    wo.icc = prof->empty() ? src->info().icc : *prof;
                    wo.dpiX = ei.dpiX;
                    wo.dpiY = ei.dpiY;
                    wo.xmp =
                        fk::buildXmp(fk::XmpIds{projectId, w.scan.scanId, w.item.itemId, w.ev.editVersionId,
                                                fk::newUuid(), version, w.item.label, "synthetic"});
                    auto sink = fk::createSink(out, wo);
                    if (!sink) {
                        fail(errText(sink.error()));
                        continue;
                    }
                    fk::ImageBuffer conv = std::move(*framed);
                    if (conv.bits() != wo.bits) {
                        auto c2 =
                            fk::ImageBuffer::create(conv.width(), conv.height(), conv.channels(), wo.bits);
                        if (!c2) {
                            fail(errText(c2.error()));
                            continue;
                        }
                        for (int64_t y = 0; y < conv.height(); ++y)
                            fk::convertDepth(conv.row(y), conv.bits(), c2->row(y), wo.bits,
                                             static_cast<size_t>(conv.width() * conv.channels()));
                        conv = std::move(*c2);
                    }
                    auto s1 = (*sink)->begin(conv.size(), conv.channels(), conv.bits());
                    if (s1.ok()) s1 = (*sink)->writeRows(conv.data(), conv.height(), conv.rowBytes());
                    if (s1.ok()) s1 = (*sink)->finish();
                    if (!s1.ok()) {
                        fail(errText(s1.error()));
                        continue;
                    }
                    o.fullPath = fk::pathToUtf8(out);
                }
                o.ok = true;
                add(o);
            }
        },
        [this, outcomes, folder, snap, total = work.size()](const JobOutcome& jo) -> JobDone {
            const bool stopped = jo.cancelled && outcomes->size() < total;
            if (stopped) tellExportCanceled(total - outcomes->size());
            int ok = 0, failed = 0, readOnlyWritten = 0;
            const bool sameProj = sameProject(snap);
            for (const auto& o : *outcomes) {
                if (!o.ok) {
                    ++failed;
                    notify(o.error, QStringLiteral("error"));
                    continue;
                }
                if (o.mask) masksUsed_[o.itemId].second = *o.mask;
                if (sameProj && readOnly_) { // F17 M6: written, never recorded in a read-only project
                    ++readOnlyWritten;
                    continue;
                }
                if (fk::ItemRecord* it = sameProj ? findItemMut(o.itemId) : nullptr) {
                    it->finalExport = o.fullPath;
                    it->composite.lastOutput = o.fullPath;
                    it->composite.lastOutputAt = fk::isoDateTimeNowUtc();
                    if (!o.regradedSha256.empty()) {
                        // graded again with the same picture, size and profile: the new bytes are the
                        // relinked file
                        for (auto e = it->edits.rbegin(); e != it->edits.rend(); ++e)
                            if (!e->relinkedPath.empty()) {
                                e->relinkedSha256 = o.regradedSha256;
                                break;
                            }
                        notify(tr("%1: the graded file was edited after relinking. Picture, size and profile "
                                  "still match, so the new version is used.")
                                   .arg(toQ(it->label)));
                    }
                    ++ok;
                }
            }
            if (!sameProj) return JobApply::outdated; // files kept; not recorded in a newer project
            if (readOnlyWritten)
                notify(tr("%n file(s) written but not recorded: the project is open read-only.", nullptr,
                          readOnlyWritten),
                       QStringLiteral("warning"));
            if (ok) touch(false);
            Q_EMIT exportFinished(folder, ok + readOnlyWritten, failed);
            if (failed)
                return {JobApply::failed,
                        tr("%1 of %2 exports failed").arg(failed).arg(ok + readOnlyWritten + failed)};
            return JobDone::ended(!stopped);
        },
        workBytes);
}

// ---- templates ------------------------------------------------------------------------------------------

QString AppController::templatesDir() const {
    const QByteArray dir = qgetenv("FK_SETTINGS_DIR");
    const QString base = dir.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                                       : QString::fromLocal8Bit(dir);
    return QDir(base).filePath(QStringLiteral("templates"));
}

QString AppController::templateFile(const QString& name) const {
    // audit L11: a name is a file name inside the templates folder, never a path ("a/b", "../x")
    QString n = name.trimmed();
    for (QChar& c : n)
        if (c < QChar(0x20) || QStringLiteral("/\\:*?\"<>|").contains(c)) c = QLatin1Char('_');
    while (n.startsWith(QLatin1Char('.')))
        n.remove(0, 1);
    if (n.isEmpty()) n = QStringLiteral("_");
    return QDir(templatesDir()).filePath(n + QString::fromLatin1(fk::product::kTemplateSuffix));
}

QStringList AppController::templates() const {
    QStringList out;
    const QString suffix = QString::fromLatin1(fk::product::kTemplateSuffix);
    for (const QFileInfo& fi :
         QDir(templatesDir()).entryInfoList({QStringLiteral("*") + suffix}, QDir::Files, QDir::Name))
        out << fi.fileName().chopped(suffix.size());
    return out;
}

bool AppController::saveTemplate(const QString& name) {
    const fk::ScanRecord* s = findScan(curScan_);
    if (!s || s->items.empty() || name.trimmed().isEmpty()) return false;
    std::vector<fk::DetectedItem> items;
    for (const auto& it : s->items) {
        fk::DetectedItem d;
        d.outer = it.outer;
        d.inner = it.inner;
        d.filmTypeId = it.filmType;
        items.push_back(d);
    }
    const fk::Template t =
        fk::makeTemplate(items, {s->info.width, s->info.height}, s->dpiUsed, toStd(name.trimmed()));
    QDir().mkpath(templatesDir());
    const auto st = fk::saveTemplate(t, toPath(templateFile(name)));
    if (!st.ok()) {
        notify(tr("Saving the template failed: %1").arg(errText(st.error())), QStringLiteral("error"));
        return false;
    }
    Q_EMIT templatesChanged();
    notify(tr("Template “%1” saved.").arg(name.trimmed()));
    return true;
}

void AppController::deleteTemplate(const QString& name) {
    QFile::remove(templateFile(name));
    Q_EMIT templatesChanged();
}

// ---- misc ---------------------------------------------------------------------------------------------

void AppController::refreshCurrentViews() {
    QVariantMap scan = currentScan(), item = currentItem();
    if (scan != currentScanView_) {
        currentScanView_ = std::move(scan);
        Q_EMIT currentScanChanged();
    }
    if (item != currentItemView_) {
        currentItemView_ = std::move(item);
        Q_EMIT currentItemChanged();
    }
}

void AppController::refreshCounts() {
    QVariantMap c = counts();
    if (c == countsView_) return;
    countsView_ = std::move(c);
    Q_EMIT countsChanged();
}

QString AppController::shortcutText(const QVariant& shortcut) const {
    QKeySequence seq;
    if (shortcut.metaType().id() == QMetaType::QString) {
        seq = QKeySequence(shortcut.toString(), QKeySequence::PortableText);
    } else if (shortcut.metaType() == QMetaType::fromType<QKeySequence>()) {
        seq = shortcut.value<QKeySequence>();
    } else {
        bool ok = false;
        const int key = shortcut.toInt(&ok);
        if (!ok || key <= 0) return {};
        const QList<QKeySequence> all =
            QKeySequence::keyBindings(static_cast<QKeySequence::StandardKey>(key));
        for (const QKeySequence& k : all)
            if (k.count() == 1 && k[0].key() >= Qt::Key_A && k[0].key() <= Qt::Key_Z) {
                seq = k;
                break;
            }
        if (seq.isEmpty() && !all.isEmpty()) seq = all.first();
    }
    return seq.toString(QKeySequence::NativeText);
}

void AppController::revealInFileManager(const QString& path) {
    const QFileInfo fi(path);
#if defined(Q_OS_MACOS)
    QProcess::startDetached(QStringLiteral("open"), {QStringLiteral("-R"), fi.absoluteFilePath()});
#elif defined(Q_OS_WIN)
    QProcess::startDetached(QStringLiteral("explorer.exe"),
                            {QStringLiteral("/select,"), QDir::toNativeSeparators(fi.absoluteFilePath())});
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(fi.isDir() ? fi.absoluteFilePath() : fi.absolutePath()));
#endif
}

} // namespace fkapp
