#include "SelfTest.hpp"

#include "AppController.hpp"
#include "AppNap.hpp"
#include "Display.hpp"
#include "ImageProvider.hpp"
#include "Jobs.hpp"
#include "ScanCanvas.hpp"
#include "util.hpp"

#include "fk/hash.hpp"
#include "fk/image_io.hpp"
#include "fk/library.hpp"
#include "fk/util.hpp"
#include "fk/version.hpp"

#include <QAbstractItemModel>
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontInfo>
#include <QGlyphRun>
#include <QGuiApplication>
#include <QJSEngine>
#include <QJSValue>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QLineF>
#include <QLockFile>
#include <QMetaProperty>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlListReference>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QRegularExpression>
#include <QSet>
#include <QTextLayout>
#include <QThread>
#include <QTransform>
#include <QUrl>
#include <QWheelEvent>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <functional>
#include <set>
#include <thread>

#if defined(__GLIBC__)
#include <malloc.h>
#endif

// Exported by Qt GUI for input injection (declared, like this, by Qt Test's qtestmouse.h).
Q_GUI_EXPORT void qt_handleMouseEvent(QWindow* window, const QPointF& local, const QPointF& global,
                                      Qt::MouseButtons state, Qt::MouseButton button, QEvent::Type type,
                                      Qt::KeyboardModifiers mods, int timestamp);

Q_GUI_EXPORT void qt_handleKeyEvent(QWindow* window, QEvent::Type t, int k, Qt::KeyboardModifiers mods,
                                    const QString& text = QString(), bool autorep = false, ushort count = 1);

namespace fkapp {

SelfTest::SelfTest(AppController* app, QQuickWindow* window, QString outDir, QString scan, QObject* parent)
    : QObject(parent), app_(app), window_(window), dir_(std::move(outDir)), scan_(std::move(scan)) {}

void SelfTest::check(const QString& name, bool ok, const QString& detail) {
    checks_.append(QJsonObject{{"name", name}, {"ok", ok}, {"detail", detail}});
    allOk_ = allOk_ && ok;
    qInfo().noquote() << (ok ? "PASS" : "FAIL") << name << detail;
}

void SelfTest::skip(const QString& name, const QString& why) {
    checks_.append(QJsonObject{{"name", name}, {"ok", true}, {"skipped", true}, {"detail", why}});
    qInfo().noquote() << "SKIP" << name << why;
}

void SelfTest::snapshot(const QString& name) {
    QCoreApplication::processEvents();
    const QImage img = window_->grabWindow();
    const QString path = QDir(dir_).filePath(QStringLiteral("snapshot-%1.png").arg(name));
    const bool ok = !img.isNull() && img.save(path);
    check(QStringLiteral("snapshot %1").arg(name), ok,
          QStringLiteral("%1×%2").arg(img.width()).arg(img.height()));
}

QQuickItem* SelfTest::findItem(const QString& objectName) const {
    // visual tree search (QML items are not always QObject children of their visual parent)
    std::function<QQuickItem*(QQuickItem*)> find = [&](QQuickItem* it) -> QQuickItem* {
        if (!it) return nullptr;
        if (it->objectName() == objectName) return it;
        for (QQuickItem* c : it->childItems())
            if (QQuickItem* f = find(c)) return f;
        return nullptr;
    };
    return find(window_->contentItem());
}

bool SelfTest::click(QQuickItem* item, QPointF local) {
    if (!item || !item->isVisible()) return false;
    if (local.x() < 0) local = QPointF(item->width() / 2, item->height() / 2);
    const QPointF at = item->mapToScene(local);
    if (!QRectF(0, 0, window_->width(), window_->height()).contains(at)) return false;
    const QPointF global = item->mapToGlobal(local);
    // the same injection Qt Test uses: through the window system interface, so the click is delivered,
    // grabbed and released exactly like a user's (a QMouseEvent sent to the window is not grabbed)
    inputTs_ += 1000; // apart enough never to be a double click
    qt_handleMouseEvent(window_, at, global, Qt::LeftButton, Qt::LeftButton, QEvent::MouseButtonPress,
                        Qt::NoModifier, inputTs_);
    qt_handleMouseEvent(window_, at, global, Qt::NoButton, Qt::LeftButton, QEvent::MouseButtonRelease,
                        Qt::NoModifier, inputTs_ + 50);
    QCoreApplication::processEvents();
    return true;
}

void SelfTest::mouse(QQuickItem* item, QPointF local, QEvent::Type type, Qt::KeyboardModifiers mods) {
    const QPointF at = item->mapToScene(local);
    const QPointF global = item->mapToGlobal(local);
    inputTs_ += type == QEvent::MouseButtonPress ? 1000 : 40;
    const Qt::MouseButtons state = type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton;
    const Qt::MouseButton button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
    qt_handleMouseEvent(window_, at, global, state, button, type, mods, inputTs_);
    QCoreApplication::processEvents();
}

void SelfTest::key(int k, Qt::KeyboardModifiers mods, bool press, const QString& text) {
    qt_handleKeyEvent(window_, press ? QEvent::KeyPress : QEvent::KeyRelease, k, mods, text);
    QCoreApplication::processEvents();
}

void SelfTest::doubleClick(QQuickItem* item, QPointF local) {
    if (local.x() < 0) local = QPointF(item->width() / 2, item->height() / 2);
    const QPointF at = item->mapToScene(local), global = item->mapToGlobal(local);
    inputTs_ += 1000;
    // two clicks 60 ms apart at the same place: Qt makes the second press a double click
    qt_handleMouseEvent(window_, at, global, Qt::LeftButton, Qt::LeftButton, QEvent::MouseButtonPress,
                        Qt::NoModifier, inputTs_);
    qt_handleMouseEvent(window_, at, global, Qt::NoButton, Qt::LeftButton, QEvent::MouseButtonRelease,
                        Qt::NoModifier, inputTs_ + 20);
    qt_handleMouseEvent(window_, at, global, Qt::LeftButton, Qt::LeftButton, QEvent::MouseButtonPress,
                        Qt::NoModifier, inputTs_ + 60);
    qt_handleMouseEvent(window_, at, global, Qt::NoButton, Qt::LeftButton, QEvent::MouseButtonRelease,
                        Qt::NoModifier, inputTs_ + 80);
    inputTs_ += 80;
    QCoreApplication::processEvents();
}

void SelfTest::rightClick(QQuickItem* item, QPointF local) {
    const QPointF at = item->mapToScene(local), global = item->mapToGlobal(local);
    inputTs_ += 1000;
    qt_handleMouseEvent(window_, at, global, Qt::RightButton, Qt::RightButton, QEvent::MouseButtonPress,
                        Qt::NoModifier, inputTs_);
    qt_handleMouseEvent(window_, at, global, Qt::NoButton, Qt::RightButton, QEvent::MouseButtonRelease,
                        Qt::NoModifier, inputTs_ + 50);
    QCoreApplication::processEvents();
}

void SelfTest::hover(QQuickItem* item, QPointF local) {
    const QPointF at = item->mapToScene(local), global = item->mapToGlobal(local);
    inputTs_ += 40;
    qt_handleMouseEvent(window_, at, global, Qt::NoButton, Qt::NoButton, QEvent::MouseMove, Qt::NoModifier,
                        inputTs_);
    QCoreApplication::processEvents();
}

QQuickItem* SelfTest::findItemIf(const std::function<bool(QQuickItem*)>& pred) const {
    std::function<QQuickItem*(QQuickItem*)> find = [&](QQuickItem* it) -> QQuickItem* {
        if (!it) return nullptr;
        if (pred(it)) return it;
        for (QQuickItem* c : it->childItems())
            if (QQuickItem* f = find(c)) return f;
        return nullptr;
    };
    return find(window_->contentItem());
}

QObject* SelfTest::findCanvas() const {
    // visual tree search (QML items are not always QObject children of their visual parent)
    std::function<QQuickItem*(QQuickItem*)> find = [&](QQuickItem* it) -> QQuickItem* {
        if (!it) return nullptr;
        if (it->objectName() == QLatin1String("scanCanvas")) return it;
        for (QQuickItem* c : it->childItems())
            if (QQuickItem* f = find(c)) return f;
        return nullptr;
    };
    return find(window_->contentItem());
}

namespace {
/// A QML `var` read from C++ may arrive as a QJSValue: as plain variants (maps, lists).
QVariant plainVariant(const QVariant& v) {
    return v.metaType() == QMetaType::fromType<QJSValue>() ? v.value<QJSValue>().toVariant() : v;
}
/// The entries of a Qt Quick Controls Menu (MenuItem, MenuSeparator), created or not.
QList<QQuickItem*> menuEntries(QObject* menu) {
    QList<QQuickItem*> out;
    const int n = menu ? menu->property("count").toInt() : 0;
    for (int i = 0; i < n; ++i) {
        QQuickItem* e = nullptr;
        QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem*, e), Q_ARG(int, i));
        if (e) out << e;
    }
    return out;
}
bool waitFor(const std::function<bool()>& cond, int ms) {
    QElapsedTimer t;
    t.start();
    while (!cond()) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        if (t.elapsed() > ms) return false;
    }
    return true;
}
bool samePixels(const QString& a, const QString& b, QString& why) {
    auto ia = fk::readImageFile(toPath(a)), ib = fk::readImageFile(toPath(b));
    if (!ia || !ib) {
        why = QStringLiteral("cannot read");
        return false;
    }
    if (ia->size() != ib->size() || ia->channels() != ib->channels() || ia->bits() != ib->bits()) {
        why = QStringLiteral("size/layout differ");
        return false;
    }
    for (int64_t y = 0; y < ia->height(); ++y)
        if (std::memcmp(ia->row(y), ib->row(y), ia->rowBytes()) != 0) {
            why = QStringLiteral("row %1 differs").arg(y);
            return false;
        }
    return true;
}
/// Writes `src` with per-channel gains and offsets (a colour grade: v × gain + offset, offset in 0…1),
/// keeping its profile and its XMP (UX-08 edge tests).
bool rewriteGraded(const QString& src, const QString& dst, std::array<double, 3> gain,
                   std::array<double, 3> offset = {0, 0, 0}) {
    fk::ImageInfo info;
    auto img = fk::readImageFile(toPath(src), &info);
    if (!img) return false;
    const auto xmp = fk::readXmpPacket(toPath(src));
    const int ch = img->channels();
    for (int64_t y = 0; y < img->height(); ++y)
        for (int64_t x = 0; x < img->width(); ++x)
            for (int c = 0; c < ch; ++c) {
                const double g = gain[static_cast<size_t>(std::min(c, 2))];
                const double o = offset[static_cast<size_t>(std::min(c, 2))];
                if (img->bits() == 16) {
                    uint16_t v;
                    std::memcpy(&v, img->row(y) + (x * ch + c) * 2, 2);
                    v = static_cast<uint16_t>(std::clamp(std::lround(v * g + o * 65535), 0L, 65535L));
                    std::memcpy(img->row(y) + (x * ch + c) * 2, &v, 2);
                } else {
                    uint8_t& v = img->row(y)[x * ch + c];
                    v = static_cast<uint8_t>(std::clamp(std::lround(v * g + o * 255), 0L, 255L));
                }
            }
    fk::WriteOptions opt;
    opt.bits = img->bits();
    opt.icc = info.icc;
    opt.dpiX = info.dpiX;
    opt.dpiY = info.dpiY;
    if (xmp) opt.xmp = *xmp;
    const QString tmp = dst + QStringLiteral(".tmp.tif");
    QFile::remove(tmp);
    auto sink = fk::createSink(toPath(tmp), opt);
    if (!sink || !(*sink)->begin({img->width(), img->height()}, ch, img->bits())) return false;
    for (int64_t y = 0; y < img->height(); ++y)
        if (!(*sink)->writeRows(img->row(y), 1, img->rowBytes())) return false;
    if (!(*sink)->finish()) return false;
    QFile::remove(dst);
    return QFile::rename(tmp, dst);
}
/// `b` is `a` turned by `k` quarter turns clockwise, pixel for pixel (UX-04: lossless export orientation).
bool sameTurned(const QString& a, const QString& b, int k, QString& why) {
    auto ia = fk::readImageFile(toPath(a)), ib = fk::readImageFile(toPath(b));
    if (!ia || !ib) {
        why = QStringLiteral("cannot read");
        return false;
    }
    const int64_t w = ia->width(), h = ia->height();
    const bool odd = k & 1;
    if ((odd ? h : w) != ib->width() || (odd ? w : h) != ib->height() || ia->channels() != ib->channels() ||
        ia->bits() != ib->bits()) {
        why = QStringLiteral("size/layout differ: %1×%2 vs %3×%4")
                  .arg(w)
                  .arg(h)
                  .arg(ib->width())
                  .arg(ib->height());
        return false;
    }
    for (int64_t y = 0; y < h; ++y)
        for (int64_t x = 0; x < w; ++x) {
            int64_t bx = x, by = y;
            switch (k & 3) {
            case 1:
                bx = h - 1 - y, by = x;
                break;
            case 2:
                bx = w - 1 - x, by = h - 1 - y;
                break;
            case 3:
                bx = y, by = w - 1 - x;
                break;
            default:
                break;
            }
            for (int c = 0; c < ia->channels(); ++c)
                if (ia->sample16(x, y, c) != ib->sample16(bx, by, c)) {
                    why = QStringLiteral("pixel %1,%2 differs").arg(x).arg(y);
                    return false;
                }
        }
    return true;
}
/// A scanner bed with the first print of `src` four times, turned 0°, 90°, 180° and 270° (UX-04 test scan),
/// at about 300 dpi on the background around that print.
bool writeFourOrientations(const QString& src, const fk::Shape& outer, const QString& dst,
                           uint32_t seed = 11) {
    fk::ImageInfo info;
    auto img = fk::readImageFile(toPath(src), &info);
    if (!img) return false;
    const double dpi = info.dpiX > 0 ? info.dpiX : 300.0;
    const int64_t k = std::max<int64_t>(1, std::llround(dpi / 300.0));
    const int ch = img->channels();
    // the print with 1.5 mm around it, at 300 dpi (every k-th pixel)
    const fk::RectI b =
        fk::boundingRect(fk::expandShape(outer, 1.5 / 25.4 * dpi), fk::SizeI{img->width(), img->height()});
    // the bed's colour where the crop ends, not at the scan's border: a lid is not equally light everywhere,
    // and a crop that stands out from the bed is a card of its own (#126)
    std::vector<uint16_t> bg(static_cast<size_t>(ch));
    const int64_t band = std::max<int64_t>(1, std::llround(dpi / 25.4 / 3));
    for (int c = 0; c < ch; ++c) {
        std::vector<uint16_t> v;
        for (int64_t y = 0; y < b.h; ++y)
            for (int64_t x = 0; x < b.w; ++x)
                if (x < band || y < band || x >= b.w - band || y >= b.h - band)
                    v.push_back(img->sample16(b.x + x, b.y + y, c));
        std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2), v.end());
        bg[static_cast<size_t>(c)] = v[v.size() / 2];
    }
    // a scan filled by its print has no backing to copy (its border is the print's frame): use a dark lid, as
    // a user would for white frames, so the bed is a valid detection input
    if (static_cast<double>(b.w) * static_cast<double>(b.h) >=
        0.6 * static_cast<double>(img->width()) * static_cast<double>(img->height()))
        std::fill(bg.begin(), bg.end(), static_cast<uint16_t>(0.12 * 65535));
    const int64_t cw = b.w / k, chh = b.h / k;
    const int64_t gap = 236; // 20 mm between prints and to the bed's edges
    const int64_t cell = std::max(cw, chh) + gap;
    const int64_t ow = 2 * cell + gap + cell / 2, oh = 2 * cell + gap; // not square: a turn changes the shape
    auto out = fk::ImageBuffer::create(ow, oh, ch, img->bits());
    if (!out) return false;
    uint32_t rng = seed; // another seed: the same scene with other scanner noise (a different file)
    auto put = [&](int64_t x, int64_t y, int c, int v) {
        if (img->bits() == 8) {
            out->row(y)[x * ch + c] = static_cast<uint8_t>(v / 257);
        } else {
            const uint16_t u = static_cast<uint16_t>(v);
            std::memcpy(out->row(y) + (x * ch + c) * 2, &u, 2);
        }
    };
    for (int64_t y = 0; y < oh; ++y)
        for (int64_t x = 0; x < ow; ++x) {
            rng = rng * 1664525u + 1013904223u;
            const int n = static_cast<int>((rng >> 16) % 3) - 1;
            for (int c = 0; c < ch; ++c)
                put(x, y, c,
                    std::clamp(bg[static_cast<size_t>(c)] + n * (img->bits() == 8 ? 257 : 64), 0, 65535));
        }
    for (int q = 0; q < 4; ++q) {
        const bool odd = q & 1;
        const int64_t tw = odd ? chh : cw, th = odd ? cw : chh;
        const int64_t ox = gap + (q % 2) * cell + (cell - gap - tw) / 2,
                      oy = gap + (q / 2) * cell + (cell - gap - th) / 2;
        for (int64_t y = 0; y < th; ++y)
            for (int64_t x = 0; x < tw; ++x) {
                // (x, y) in the turned crop → (sx, sy) in the crop
                int64_t sx = x, sy = y;
                switch (q) {
                case 1:
                    sx = y, sy = chh - 1 - x;
                    break;
                case 2:
                    sx = cw - 1 - x, sy = chh - 1 - y;
                    break;
                case 3:
                    sx = cw - 1 - y, sy = x;
                    break;
                default:
                    break;
                }
                for (int c = 0; c < ch; ++c)
                    put(ox + x, oy + y, c, img->sample16(b.x + sx * k, b.y + sy * k, c));
            }
    }
    fk::WriteOptions opt;
    opt.bits = img->bits();
    opt.icc = info.icc;
    opt.dpiX = opt.dpiY = dpi / static_cast<double>(k);
    QFile::remove(dst);
    auto sink = fk::createSink(toPath(dst), opt);
    if (!sink || !(*sink)->begin({ow, oh}, ch, img->bits())) return false;
    for (int64_t y = 0; y < oh; ++y)
        if (!(*sink)->writeRows(out->row(y), 1, out->rowBytes())) return false;
    return static_cast<bool>((*sink)->finish());
}
/// Writes `src`'s pixels brightened by `delta` (16-bit units; 8-bit scaled), keeping its profile — a "grade
/// again".
bool rewriteBrighter(const QString& src, const QString& dst, int delta) {
    fk::ImageInfo info;
    auto img = fk::readImageFile(toPath(src), &info);
    if (!img) return false;
    for (int64_t y = 0; y < img->height(); ++y)
        for (int64_t x = 0; x < img->width() * img->channels(); ++x) {
            if (img->bits() == 16) {
                uint16_t v;
                std::memcpy(&v, img->row(y) + x * 2, 2);
                v = static_cast<uint16_t>(std::min(65535, v + delta));
                std::memcpy(img->row(y) + x * 2, &v, 2);
            } else {
                uint8_t& v = img->row(y)[x];
                v = static_cast<uint8_t>(std::min(255, v + delta / 257 + 1));
            }
        }
    fk::WriteOptions opt;
    opt.bits = img->bits();
    opt.icc = info.icc;
    const QString tmp = dst + QStringLiteral(".tmp.tif");
    QFile::remove(tmp);
    auto sink = fk::createSink(toPath(tmp), opt);
    if (!sink) return false;
    if (!(*sink)->begin({img->width(), img->height()}, img->channels(), img->bits())) return false;
    for (int64_t y = 0; y < img->height(); ++y)
        if (!(*sink)->writeRows(img->row(y), 1, img->rowBytes())) return false;
    if (!(*sink)->finish()) return false;
    QFile::remove(dst);
    return QFile::rename(tmp, dst);
}
/// Mean absolute difference of two images of the same layout, 0…1 (−1 if they cannot be compared).
double meanDifference(const QString& a, const QString& b) {
    auto ia = fk::readImageFile(toPath(a)), ib = fk::readImageFile(toPath(b));
    if (!ia || !ib || ia->size() != ib->size() || ia->channels() != ib->channels()) return -1;
    double sum = 0;
    for (int64_t y = 0; y < ia->height(); ++y)
        for (int64_t x = 0; x < ia->width(); ++x)
            for (int c = 0; c < ia->channels(); ++c)
                sum += std::abs(static_cast<double>(ia->sample16(x, y, c)) - ib->sample16(x, y, c));
    return sum / (static_cast<double>(ia->width()) * ia->height() * ia->channels() * 65535.0);
}
/// UX-01: a single-print scan derived from the test scan (the other prints painted over with the scan's
/// background colour, reduced to about 300 dpi) and a blank scan of that background colour.
bool writeCountScans(const QString& src, const std::vector<fk::Shape>& outers, const QString& single,
                     const QString& blank) {
    fk::ImageInfo info;
    auto img = fk::readImageFile(toPath(src), &info);
    if (!img || outers.empty()) return false;
    const double dpi = info.dpiX > 0 ? info.dpiX : 300.0;
    const int64_t k = std::max<int64_t>(1, std::llround(dpi / 300.0));
    const int64_t w = img->width() / k, h = img->height() / k;
    const int ch = img->channels();
    // background: per-channel median of a 2 % border band
    std::vector<uint16_t> bg(static_cast<size_t>(ch));
    const int64_t band = std::max<int64_t>(4, std::min(img->width(), img->height()) / 50);
    for (int c = 0; c < ch; ++c) {
        std::vector<uint16_t> v;
        for (int64_t y = 0; y < img->height(); y += 3)
            for (int64_t x = 0; x < img->width(); x += 3)
                if (x < band || y < band || x >= img->width() - band || y >= img->height() - band)
                    v.push_back(img->sample16(x, y, c));
        std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2), v.end());
        bg[static_cast<size_t>(c)] = v[v.size() / 2];
    }
    const double margin = 2.0 / 25.4 * dpi; // 2 mm around each painted-over print
    uint32_t rng = 7;
    // keepFirst: the test scan with only its first print; otherwise a blank A4 scanner bed at 300 dpi (A4,
    // not the test scan's size: a scan cropped to one print would turn into a card-sized "print" of frame
    // colour)
    auto write = [&](const QString& dst, bool keepFirst) {
        const int64_t ow = keepFirst ? w : 2551, oh = keepFirst ? h : 3508;
        auto out = fk::ImageBuffer::create(ow, oh, ch, img->bits());
        if (!out) return false;
        for (int64_t y = 0; y < oh; ++y)
            for (int64_t x = 0; x < ow; ++x) {
                const fk::Vec2 p{(x + 0.5) * k, (y + 0.5) * k};
                bool paint = !keepFirst;
                if (keepFirst && fk::signedDistance(outers.front(), p) < -1.0)
                    for (size_t i = 1; i < outers.size() && !paint; ++i)
                        paint = fk::signedDistance(outers[i], p) > -margin;
                rng = rng * 1664525u + 1013904223u;
                const int n = static_cast<int>((rng >> 16) % 3) - 1; // ±1 level of scanner noise
                for (int c = 0; c < ch; ++c) {
                    int v = paint ? bg[static_cast<size_t>(c)] : img->sample16(x * k, y * k, c);
                    if (paint) v = std::clamp(v + n * (img->bits() == 8 ? 257 : 64), 0, 65535);
                    if (img->bits() == 8) {
                        out->row(y)[x * ch + c] = static_cast<uint8_t>(v / 257);
                    } else {
                        const uint16_t u = static_cast<uint16_t>(v);
                        std::memcpy(out->row(y) + (x * ch + c) * 2, &u, 2);
                    }
                }
            }
        fk::WriteOptions opt;
        opt.bits = img->bits();
        opt.icc = info.icc;
        opt.dpiX = opt.dpiY = keepFirst ? dpi / static_cast<double>(k) : 300.0;
        QFile::remove(dst);
        auto sink = fk::createSink(toPath(dst), opt);
        if (!sink || !(*sink)->begin({ow, oh}, ch, img->bits())) return false;
        for (int64_t y = 0; y < oh; ++y)
            if (!(*sink)->writeRows(out->row(y), 1, out->rowBytes())) return false;
        return static_cast<bool>((*sink)->finish());
    };
    return write(single, true) && write(blank, false);
}
QStringList filesMatching(const QString& dir, const QString& pattern) {
    QStringList out;
    QDirIterator it(dir, {pattern}, QDir::Files);
    while (it.hasNext())
        out << it.next();
    out.sort();
    return out;
}
/// Writes `src` again without any metadata (no XMP, no sidecar): what an external editor typically produces.
bool rewriteWithoutMetadata(const QString& src, const QString& dst, fk::FileFormat fmt, bool keepIcc = true) {
    fk::ImageInfo info;
    auto img = fk::readImageFile(toPath(src), &info);
    if (!img) return false;
    fk::WriteOptions opt;
    opt.format = fmt;
    opt.bits = fmt == fk::FileFormat::jpeg ? 8 : img->bits();
    if (fmt == fk::FileFormat::jpeg && img->bits() != 8) return false;
    if (keepIcc) opt.icc = info.icc;
    opt.jpegQuality = 92;
    QFile::remove(dst);
    auto sink = fk::createSink(toPath(dst), opt);
    if (!sink) return false;
    if (!(*sink)->begin({img->width(), img->height()}, img->channels(), img->bits())) return false;
    for (int64_t y = 0; y < img->height(); ++y)
        if (!(*sink)->writeRows(img->row(y), 1, img->rowBytes())) return false;
    return static_cast<bool>((*sink)->finish());
}
/// Writes the pixels of `r` (scan px) of `src` without metadata: a print's picture that was never exported.
bool writeCrop(const QString& src, const fk::RectI& r, const QString& dst) {
    fk::ImageInfo info;
    auto img = fk::readImageFile(toPath(src), &info);
    if (!img) return false;
    const int64_t x0 = std::clamp<int64_t>(r.x, 0, img->width()),
                  y0 = std::clamp<int64_t>(r.y, 0, img->height());
    const int64_t w = std::clamp<int64_t>(r.w, 0, img->width() - x0),
                  h = std::clamp<int64_t>(r.h, 0, img->height() - y0);
    if (w <= 0 || h <= 0) return false;
    const size_t bpp = static_cast<size_t>(img->channels()) * static_cast<size_t>(img->bits() / 8);
    fk::WriteOptions opt;
    opt.bits = img->bits();
    opt.icc = info.icc;
    QFile::remove(dst);
    auto sink = fk::createSink(toPath(dst), opt);
    if (!sink || !(*sink)->begin({w, h}, img->channels(), img->bits())) return false;
    for (int64_t y = 0; y < h; ++y)
        if (!(*sink)->writeRows(img->row(y0 + y) + static_cast<size_t>(x0) * bpp, 1,
                                static_cast<size_t>(w) * bpp))
            return false;
    return static_cast<bool>((*sink)->finish());
}
/// Writes `src` rotated by 180° (lossless) without metadata.
bool rewriteRotated180(const QString& src, const QString& dst) {
    fk::ImageInfo info;
    auto img = fk::readImageFile(toPath(src), &info);
    if (!img) return false;
    fk::WriteOptions opt;
    opt.bits = img->bits();
    opt.icc = info.icc;
    QFile::remove(dst);
    auto sink = fk::createSink(toPath(dst), opt);
    if (!sink || !(*sink)->begin({img->width(), img->height()}, img->channels(), img->bits())) return false;
    const size_t bpp = img->rowBytes() / static_cast<size_t>(img->width());
    std::vector<uint8_t> row(img->rowBytes());
    for (int64_t y = img->height() - 1; y >= 0; --y) {
        const uint8_t* r = img->row(y);
        for (int64_t x = 0; x < img->width(); ++x)
            std::memcpy(row.data() + static_cast<size_t>(x) * bpp,
                        r + static_cast<size_t>(img->width() - 1 - x) * bpp, bpp);
        if (!(*sink)->writeRows(row.data(), 1, row.size())) return false;
    }
    return static_cast<bool>((*sink)->finish());
}
} // namespace

void SelfTest::known(const QString& ticket, const QString& name, bool reproduced, const QString& detail) {
    known_.append(QJsonObject{{"ticket", ticket},
                              {"name", name},
                              {"status", reproduced ? "reproduced" : "NOT_REPRODUCED"},
                              {"detail", detail}});
    if (!reproduced) allOk_ = false;
    qInfo().noquote() << (reproduced ? "KNOWN" : "FAIL(known issue no longer reproduces)") << ticket << name
                      << detail;
}

void SelfTest::knownNotApplicable(const QString& ticket, const QString& name, const QString& why) {
    known_.append(
        QJsonObject{{"ticket", ticket}, {"name", name}, {"status", "not_applicable"}, {"detail", why}});
    qInfo().noquote() << "N/A(known issue, precondition not met)" << ticket << name << why;
}

void SelfTest::runTaskSafety(const QString& exportDir, const QString& projectPath) {
    // RFC-0010 §Task safety (FK-006, U002): a result computed from state that changed meanwhile is never
    // applied; every job ends as succeeded, failed, cancelled or outdated; cancelled exports leave no temp
    // files.
    JobRunner* jobs = app_->jobRunner();
    const std::string item = app_->currentItemId().toStdString();
    const QString scanId = app_->currentScanId();
    const QVariantMap mask{{"maskMode", app_->settings().value("maskMode")},
                           {"featherPx", app_->settings().value("featherPx")}};

    // TS1: the mask changes while a composite preview is computed → the preview is discarded
    {
        jobs->setTestDelayMs(500);
        app_->requestCompositePreview(QString::fromStdString(item));
        const int id = jobs->lastJobId();
        app_->setSetting(QStringLiteral("maskMode"), QStringLiteral("feather"));
        app_->setSetting(QStringLiteral("featherPx"), 3.0);
        app_->waitIdle(120000);
        jobs->setTestDelayMs(0);
        const QString state = jobs->finalState(id);
        check(QStringLiteral("TS1 preview computed before a mask change is not applied"),
              state == QLatin1String("outdated") && app_->compositePreview(item).isNull(),
              QStringLiteral("job %1, preview stored %2")
                  .arg(state)
                  .arg(!app_->compositePreview(item).isNull()));
        app_->requestCompositePreview(QString::fromStdString(item));
        app_->waitIdle(120000);
        check(QStringLiteral("TS1 a fresh preview matches the current print"),
              !app_->compositePreview(item).isNull() &&
                  app_->compositePreviewGeneration(item) == app_->itemGeneration(item),
              QStringLiteral("preview gen %1, item gen %2")
                  .arg(app_->compositePreviewGeneration(item))
                  .arg(app_->itemGeneration(item)));
        app_->setSetting(QStringLiteral("maskMode"), mask.value("maskMode"));
        app_->setSetting(QStringLiteral("featherPx"), mask.value("featherPx"));
    }

    // TS2: the user edits a print while the scan is detected again → the detection result is not applied
    {
        const QVariantMap before = app_->currentItem();
        jobs->setTestDelayMs(500);
        app_->detectScan(scanId, QString());
        const int id = jobs->lastJobId();
        const QVariantList pts = before.value("outer").toMap().value("points").toList();
        const double x0 = pts.isEmpty() ? 0 : pts.first().toList().value(0).toDouble();
        const double y0 = pts.isEmpty() ? 0 : pts.first().toList().value(1).toDouble();
        app_->setOuterNumeric(QString::fromStdString(item), 0, x0 + 3, y0);
        app_->waitIdle(300000);
        jobs->setTestDelayMs(0);
        const QVariantList after = app_->currentItem().value("outer").toMap().value("points").toList();
        const double x1 = after.isEmpty() ? -1 : after.first().toList().value(0).toDouble();
        check(QStringLiteral("TS2 detection finishing after an edit keeps the edit"),
              jobs->finalState(id) == QLatin1String("outdated") && std::abs(x1 - (x0 + 3)) < 1e-6 &&
                  app_->currentItemId().toStdString() == item,
              QStringLiteral("job %1, corner x %2 (edited to %3)")
                  .arg(jobs->finalState(id))
                  .arg(x1)
                  .arg(x0 + 3));
        app_->undo();
    }

    // TS3: the project is replaced while an export runs → cancelled, no temporary files, nothing recorded
    {
        jobs->setTestDelayMs(300);
        app_->exportImageAreas({});
        const int id = jobs->lastJobId();
        check(QStringLiteral("TS3 open project"), app_->openProject(projectPath));
        app_->waitIdle(300000);
        jobs->setTestDelayMs(0);
        const QStringList temps = filesMatching(exportDir, QStringLiteral("*.fk-tmp-*"));
        check(QStringLiteral("TS3 export interrupted by opening a project: cancelled, no temp files"),
              jobs->finalState(id) == QLatin1String("cancelled") && temps.isEmpty(),
              QStringLiteral("job %1, temp files %2").arg(jobs->finalState(id)).arg(temps.size()));
    }
    {
        jobs->setTestDelayMs(300);
        app_->exportImageAreas({});
        const int id = jobs->lastJobId();
        const int running = app_->replaceInfo().value("jobs").toInt();
        app_->newProject();
        const bool windingDown = jobs->active(id);
        const int left = app_->replaceInfo().value("jobs").toInt();
        app_->waitIdle(300000);
        jobs->setTestDelayMs(0);
        check(QStringLiteral("#165 a canceled job is not asked about again while it winds down"),
              running >= 1 && windingDown && left == 0 && app_->openProject(projectPath),
              QStringLiteral("running %1, winding down %2, asked about %3")
                  .arg(running)
                  .arg(windingDown)
                  .arg(left));
        app_->waitIdle(300000);
    }

    // TS4: a job that fails is shown as failed, not done
    {
        const QString bad = QDir(dir_).filePath(QStringLiteral("not-a-tiff.tif"));
        QFile f(bad);
        if (f.open(QIODevice::WriteOnly)) f.write(QByteArray(4096, 'x'));
        f.close();
        app_->importScans({bad});
        const int id = jobs->lastJobId();
        app_->waitIdle(120000);
        check(QStringLiteral("TS4 a failing job ends as failed"),
              jobs->finalState(id) == QLatin1String("failed"), jobs->finalState(id));
        app_->openProject(projectPath); // back to the saved state for the following checks
        app_->waitIdle(120000);
    }
}

void SelfTest::runKnownIssues(const QString& exportDir) {
    // Each check reproduces a confirmed defect from the v1.0 requirements (docs/v1/TRACEABILITY.md). When a
    // unit fixes one, the check stops reproducing, the run fails, and the unit replaces it with a normal
    // check.
    const QString kiDir = QDir(dir_).filePath(QStringLiteral("known-issues"));
    QDir(kiDir).removeRecursively();
    QDir().mkpath(kiDir);
    auto relinkRows = [&](const QString& file, const QString& target = QString()) {
        QVariantList rows;
        auto c = connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
        app_->relinkFiles({file}, target);
        app_->waitIdle(300000);
        disconnect(c);
        QMetaObject::invokeMethod(window_, "closeDialogs");
        return rows;
    };

    const QStringList edits = filesMatching(exportDir, QStringLiteral("*_EDIT_v001.tif"));
    if (edits.isEmpty()) {
        known(QStringLiteral("UX-07"), QStringLiteral("setup: exported image areas"), false,
              QStringLiteral("none"));
        return;
    }
    const QString f = edits.first();

    // UX-07 (U004, was a known issue): a renamed graded file without our metadata is offered by its picture
    // but not pre-selected; choosing its print relinks it. An editor's "_1" copy is matched by name and
    // picture.
    const QVariantList rowsF = relinkRows(f);
    const QVariantMap rf = rowsF.isEmpty() ? QVariantMap() : rowsF.first().toMap();
    const QString itemId = rf.value("itemId").toString();
    const QString label = rf.value("label").toString();
    check(QStringLiteral("unchanged export decided by its file hash"),
          rf.value("decision").toString() == QLatin1String("unique") &&
              rf.value("source").toString().contains(QLatin1String("file_hash")) &&
              rf.value("accept").toBool(),
          rf.value("decision").toString() + QLatin1Char(' ') + rf.value("source").toString());
    {
        auto brief = [](const QVariantMap& r) {
            return QStringLiteral("%1 %2 accept=%3 %4")
                .arg(r.value("decision").toString(), r.value("source").toString())
                .arg(r.value("accept").toBool())
                .arg(r.value("message").toString());
        };
        const QString r2 = QDir(kiDir).filePath(QStringLiteral("graded_in_editor.tif"));
        const bool written = rewriteWithoutMetadata(f, r2, fk::FileFormat::tiff);
        const QVariantList rows = relinkRows(r2);
        const QVariantMap a = rows.isEmpty() ? QVariantMap() : rows.first().toMap();
        const QVariantList opts = a.value("options").toList();
        check(QStringLiteral("renamed file without metadata: offered by its picture, not pre-selected"),
              written && a.value("decision").toString() == QLatin1String("ambiguous") && !opts.isEmpty() &&
                  opts.first().toMap().value("itemId").toString() == itemId && !a.value("accept").toBool(),
              brief(a));
        const QVariantList rowsT = relinkRows(r2, itemId);
        const QVariantMap t = rowsT.isEmpty() ? QVariantMap() : rowsT.first().toMap();
        check(QStringLiteral("renamed file relinks once its print is chosen"),
              t.value("decision").toString() == QLatin1String("unique") && t.value("accept").toBool() &&
                  t.value("itemId").toString() == itemId && !t.value("newAlignment").toBool(),
              brief(t));
        const QString r4 = QDir(kiDir).filePath(QFileInfo(f).completeBaseName() + QStringLiteral("_1.tif"));
        rewriteWithoutMetadata(f, r4, fk::FileFormat::tiff);
        const QVariantList rows4 = relinkRows(r4);
        const QVariantMap c4 = rows4.isEmpty() ? QVariantMap() : rows4.first().toMap();
        check(QStringLiteral("editor suffix _1 matched by name and picture"),
              c4.value("decision").toString() == QLatin1String("unique") && c4.value("accept").toBool() &&
                  c4.value("itemId").toString() == itemId &&
                  c4.value("source").toString().contains(QLatin1String("file_name")),
              brief(c4));
    }

    // FK-010 (U010, was a known issue): prompts follow the core's plan of the real output; reducing 16-bit
    // data needs an explicit yes
    {
        const QVariant bits = app_->settings().value("exportBits");
        app_->setSetting(QStringLiteral("exportBits"), 8);
        QCoreApplication::processEvents();
        const bool sixteen = app_->currentScan().value("bits").toInt() == 16;
        const QVariantMap item = app_->currentItem();
        if (sixteen) {
            check(QStringLiteral("FK-010 16→8-bit export is not announced as bit-identical"),
                  !item.value("frameBitExact").toBool() &&
                      item.value("exportPlan").toMap().value("reducesDepth").toBool() &&
                      (item.value("notExactReason").toString().contains(QLatin1String("8 bits")) ||
                       item.value("notExactReason").toString().contains(QStringLiteral("降为 8 位"))),
                  item.value("notExactReason").toString());
            const QString id = app_->currentItemId();
            const QStringList before = filesMatching(exportDir, QStringLiteral("*_EDIT_v*.tif"));
            QStringList told;
            auto c = connect(app_, &AppController::notification, this,
                             [&](const QString& text, const QString&) { told << text; });
            app_->exportImageAreas({id}); // no consent
            app_->waitIdle(300000);
            disconnect(c);
            // FK-009 (U024): the refusal is for the user; the core's note for programmers stays out of it
            check(QStringLiteral("FK-010 the 8-bit refusal tells the user without the core's developer note"),
                  !told.isEmpty() &&
                      !told.join(QLatin1Char(' ')).contains(QLatin1String("allowDepthReduction")),
                  told.join(QStringLiteral(" | ")));
            const qsizetype refused =
                filesMatching(exportDir, QStringLiteral("*_EDIT_v*.tif")).size() - before.size();
            app_->exportImageAreas({id}, true); // the user confirmed
            app_->waitIdle(300000);
            const qsizetype written =
                filesMatching(exportDir, QStringLiteral("*_EDIT_v*.tif")).size() - before.size() - refused;
            check(QStringLiteral("FK-010 8-bit export only with explicit consent"),
                  refused == 0 && written == 1,
                  QStringLiteral("without consent %1, with consent %2").arg(refused).arg(written));
        } else {
            knownNotApplicable(QStringLiteral("FK-010"), QStringLiteral("16→8-bit export prompt"),
                               QStringLiteral("scan bits %1").arg(app_->currentScan().value("bits").toInt()));
        }
        app_->setSetting(QStringLiteral("exportBits"), bits);
    }

    // FK-002 (U005, was a known issue): a same-size graded file turned by 180° — the picture finds the turn,
    // the user confirms it, the turn is stored with the relink and the output turns the file back; after
    // saving and reopening the project the stored turn is used again.
    {
        const QString itemFile = QFileInfo(f).fileName();
        const QString rot = QDir(kiDir).filePath(QStringLiteral("rot180"));
        QDir().mkpath(rot);
        const QString r =
            QDir(rot).filePath(itemFile); // export name in another folder → matched by file name
        const bool written = rewriteRotated180(f, r);
        QVariantList rows = relinkRows(r);
        QVariantMap row = rows.isEmpty() ? QVariantMap() : rows.first().toMap();
        check(QStringLiteral("180° graded file: turn found by the picture, confirmation required"),
              written && row.value("decision").toString() == QLatin1String("unique") &&
                  row.value("rotate").toInt() == 180 && row.value("rotationReliable").toBool() &&
                  row.value("actions").toStringList().contains(QStringLiteral("rotate")) &&
                  !row.value("accept").toBool(),
              QStringLiteral("rotate %1 reliable %2 accept %3 actions %4")
                  .arg(row.value("rotate").toInt())
                  .arg(row.value("rotationReliable").toBool())
                  .arg(row.value("accept").toBool())
                  .arg(row.value("actions").toStringList().join(',')));
        row["accept"] = true; // the user confirms
        app_->applyRelink({row});
        const QString itemId = row.value("itemId").toString();
        auto storedTurn = [&]() -> int {
            const fk::ItemRecord* it = app_->item(itemId.toStdString());
            if (!it) return -1;
            for (auto e = it->edits.rbegin(); e != it->edits.rend(); ++e)
                if (!e->relinkedPath.empty()) return e->relinkTransform.set ? e->relinkTransform.rotate : -2;
            return -3;
        };
        check(QStringLiteral("180° turn stored with the relink"), storedTurn() == 2,
              QString::number(storedTurn()));
        app_->setSetting(QStringLiteral("finalMode"), QStringLiteral("real"));
        const QString stem = QFileInfo(f).completeBaseName().section(QStringLiteral("_EDIT_"), 0, 0);
        const QStringList fulls = filesMatching(exportDir, stem + QStringLiteral("_FULL_v001.tif"));
        auto finalEqualsFullPrint = [&](QString& why) {
            const QStringList before = filesMatching(exportDir, QStringLiteral("*_FINAL_v*.tif"));
            app_->exportFinal({itemId}, {});
            app_->waitIdle(300000);
            QStringList after = filesMatching(exportDir, QStringLiteral("*_FINAL_v*.tif"));
            for (const auto& b : before)
                after.removeAll(b);
            if (after.size() != 1 || fulls.size() != 1) {
                why = QStringLiteral("final files %1, full prints %2").arg(after.size()).arg(fulls.size());
                return false;
            }
            return samePixels(after.first(), fulls.first(), why);
        };
        QString why;
        check(QStringLiteral("final output turns the graded file back (bit-exact with the full print)"),
              finalEqualsFullPrint(why), why);
        // persisted: save, reopen, compose again
        const QString proj = QDir(kiDir).filePath(QStringLiteral("fk002.fkproj"));
        QFile::remove(proj);
        app_->saveProjectAs(proj);
        app_->openProject(proj);
        app_->waitIdle(300000);
        check(QStringLiteral("reopened project keeps the confirmed turn"), storedTurn() == 2,
              QString::number(storedTurn()));
        QString why2;
        check(QStringLiteral("reopened project: final output still bit-exact"), finalEqualsFullPrint(why2),
              why2);
    }

    // FK-003 (U006): the export was converted to Adobe RGB, the editor dropped the profile. The export's
    // profile is offered (identified by its hash), the user confirms it, the choice is stored with the
    // project and the output converts once — colours as in the scan. An untagged scan cannot be converted
    // (the export is refused until a profile is assigned): the precondition is missing, not the behaviour.
    if (app_->project().scans.empty() || app_->project().scans.front().info.iccDescription.empty() &&
                                             app_->project().scans.front().iccSha256.empty()) {
        for (const char* n : {"graded file without a profile: the export's profile is offered, confirmation "
                              "required",
                              "graded file without a profile is not relinked before the choice",
                              "chosen profile stored with the relink and the project",
                              "output converts the chosen profile once: colours as in the scan"})
            skip(QString::fromUtf8(n), QStringLiteral("untagged scan: converting the export to Adobe RGB is "
                                                      "refused until a profile is assigned"));
    } else {
        const QVariant policy = app_->settings().value("colorPolicy");
        app_->setSetting(QStringLiteral("colorPolicy"), QStringLiteral("convert_adobe"));
        const QStringList before = filesMatching(exportDir, QStringLiteral("*_EDIT_v*.tif"));
        app_->exportImageAreas({itemId});
        app_->waitIdle(300000);
        app_->setSetting(QStringLiteral("colorPolicy"), policy);
        QStringList made = filesMatching(exportDir, QStringLiteral("*_EDIT_v*.tif"));
        for (const auto& b : before)
            made.removeAll(b);
        const QString dir = QDir(kiDir).filePath(QStringLiteral("fk003"));
        QDir().mkpath(dir);
        const QString g =
            made.size() == 1 ? QDir(dir).filePath(QFileInfo(made.first()).fileName()) : QString();
        const bool written =
            !g.isEmpty() && rewriteWithoutMetadata(made.first(), g, fk::FileFormat::tiff, /*keepIcc=*/false);
        const QVariantList rows = relinkRows(g);
        QVariantMap row = rows.isEmpty() ? QVariantMap() : rows.first().toMap();
        const QVariantList choices = row.value("iccChoices").toList();
        const QString first =
            choices.isEmpty() ? QString() : choices.first().toMap().value("label").toString();
        check(QStringLiteral(
                  "graded file without a profile: the export's profile is offered, confirmation required"),
              written && row.value("decision").toString() == QLatin1String("unique") &&
                  row.value("actions").toStringList().contains(QStringLiteral("choose_icc")) &&
                  row.value("iccChoice").toString() == QLatin1String("export") &&
                  first.contains(QLatin1String("Adobe")) && !row.value("accept").toBool(),
              QStringLiteral("exports %1, decision %2, choice %3, first %4, accept %5")
                  .arg(made.size())
                  .arg(row.value("decision").toString(), row.value("iccChoice").toString(), first)
                  .arg(row.value("accept").toBool()));
        // without a choice the file is not relinked
        QVariantMap unchosen = row;
        unchosen["iccSha256"] = QString();
        unchosen["accept"] = true;
        const int relinkedBefore = app_->counts().value("relinked").toInt();
        app_->applyRelink({unchosen});
        auto relinkedTo = [&]() -> const fk::EditVersion* {
            const fk::ItemRecord* it = app_->item(itemId.toStdString());
            if (!it) return nullptr;
            for (const auto& e : it->edits)
                if (QString::fromStdString(e.relinkedPath) == g) return &e;
            return nullptr;
        };
        check(QStringLiteral("graded file without a profile is not relinked before the choice"),
              relinkedTo() == nullptr,
              QString::number(app_->counts().value("relinked").toInt() - relinkedBefore));
        row["accept"] = true; // the user confirms the offered profile
        app_->applyRelink({row});
        const fk::EditVersion* ev = relinkedTo();
        check(QStringLiteral("chosen profile stored with the relink and the project"),
              ev && ev->relinkTransform.iccSource == "export" &&
                  app_->project().iccProfiles.count(ev->relinkTransform.iccSha256) == 1,
              ev ? QString::fromStdString(ev->relinkTransform.iccSource) : QStringLiteral("not relinked"));
        const QStringList beforeFinal = filesMatching(exportDir, QStringLiteral("*_FINAL_v*.tif"));
        app_->setSetting(QStringLiteral("finalMode"), QStringLiteral("real"));
        app_->exportFinal({itemId}, {});
        app_->waitIdle(300000);
        QStringList finals = filesMatching(exportDir, QStringLiteral("*_FINAL_v*.tif"));
        for (const auto& b : beforeFinal)
            finals.removeAll(b);
        const QString stem = QFileInfo(f).completeBaseName().section(QStringLiteral("_EDIT_"), 0, 0);
        const QStringList fulls = filesMatching(exportDir, stem + QStringLiteral("_FULL_v001.tif"));
        const double diff =
            finals.size() == 1 && fulls.size() == 1 ? meanDifference(finals.first(), fulls.first()) : -1;
        check(QStringLiteral("output converts the chosen profile once: colours as in the scan"),
              diff >= 0 && diff < 0.002, QStringLiteral("mean difference %1").arg(diff, 0, 'f', 5));
        // audit H5: the synthetic frame reads the graded file with the same confirmed profile (it wrote the
        // missing embedded one: an untagged file viewers took for sRGB)
        {
            const std::string chosenSha = ev ? ev->relinkTransform.iccSha256 : std::string();
            const QStringList beforeFramed = filesMatching(exportDir, QStringLiteral("*_FRAMED_v*.tif"));
            app_->setSetting(QStringLiteral("finalMode"), QStringLiteral("synthetic"));
            app_->exportFinal({itemId}, {});
            app_->waitIdle(300000);
            app_->setSetting(QStringLiteral("finalMode"), QStringLiteral("real"));
            QStringList framed = filesMatching(exportDir, QStringLiteral("*_FRAMED_v*.tif"));
            for (const auto& b : beforeFramed)
                framed.removeAll(b);
            fk::ImageInfo fi;
            const bool read = framed.size() == 1 && fk::readImageFile(toPath(framed.first()), &fi).ok();
            fk::Sha256 h;
            h.update(fi.icc.data(), fi.icc.size());
            const std::string sha = read && !fi.icc.empty() ? h.finishHex() : std::string();
            check(QStringLiteral(
                      "audit H5 synthetic final of a graded file without a profile carries the profile "
                      "chosen at relink"),
                  !chosenSha.empty() && sha == chosenSha,
                  QStringLiteral("files %1, profile %2, chosen %3")
                      .arg(framed.size())
                      .arg(QString::fromStdString(sha.empty() ? std::string("none") : sha.substr(0, 12)),
                           QString::fromStdString(chosenSha.substr(0, 12))));
        }
    }

    // UX-07 (U004, was a known issue): after a restart without saving, the export has no record in the new
    // project; choosing its print offers a new alignment, which relinks and composites.
    {
        const QString scan = scan_;
        app_->newProject();
        app_->importScans({scan});
        app_->waitIdle(300000);
        const QVariantList rows = relinkRows(f);
        const QVariantMap n = rows.isEmpty() ? QVariantMap() : rows.first().toMap();
        check(QStringLiteral("new session: no export record, the user chooses the print"),
              n.value("decision").toString() == QLatin1String("none") && !n.value("accept").toBool(),
              n.value("decision").toString() + QLatin1Char(' ') + n.value("message").toString());
        QString target;
        for (const auto& t : app_->relinkTargets())
            if (t.toMap().value("label").toString() == label) target = t.toMap().value("id").toString();
        const QVariantList rowsT = relinkRows(f, target);
        QVariantMap row = rowsT.isEmpty() ? QVariantMap() : rowsT.first().toMap();
        const bool offered = row.value("decision").toString() == QLatin1String("unique") &&
                             row.value("newAlignment").toBool() && row.value("ok").toBool() &&
                             !row.value("accept").toBool(); // a new alignment is never pre-accepted
        QStringList ev;
        for (const auto& o : row.value("options").toList())
            for (const auto& e : o.toMap().value("evidence").toList())
                ev << e.toMap().value("text").toString();
        check(QStringLiteral("new session: new alignment offered for the chosen print"), offered,
              QStringLiteral("target %1: %2 %3 ok=%4 %5 [%6]")
                  .arg(target, row.value("decision").toString(), row.value("source").toString())
                  .arg(row.value("ok").toBool())
                  .arg(row.value("message").toString(), ev.join(QStringLiteral("; "))));
        row["accept"] = true;
        app_->applyRelink({row});
        check(QStringLiteral("new session: new alignment relinked"),
              app_->counts().value("relinked").toInt() == 1 && app_->exportRecordCount() == 1,
              QStringLiteral("relinked %1, records %2")
                  .arg(app_->counts().value("relinked").toInt())
                  .arg(app_->exportRecordCount()));
        const QStringList before = filesMatching(exportDir, QStringLiteral("*_FINAL_v*.tif"));
        app_->setSetting(QStringLiteral("finalMode"), QStringLiteral("real"));
        app_->exportFinal({target}, {{"scale", true}, {"rotate", true}});
        app_->waitIdle(300000);
        QStringList after = filesMatching(exportDir, QStringLiteral("*_FINAL_v*.tif"));
        for (const auto& b : before)
            after.removeAll(b);
        check(QStringLiteral("new session: composite from the new alignment"), after.size() == 1,
              QString::number(after.size()));
        // the unchanged export placed by a new alignment of the same shape composites bit for bit
        const QString stem = QFileInfo(f).completeBaseName().section(QStringLiteral("_EDIT_"), 0, 0);
        const QStringList fulls = filesMatching(exportDir, stem + QStringLiteral("_FULL_v001.tif"));
        QString why;
        const bool exact =
            after.size() == 1 && fulls.size() == 1 && samePixels(after.first(), fulls.first(), why);
        check(QStringLiteral("new session: unchanged export through a new alignment is bit-exact"),
              exact || row.value("alignmentMode").toString() != QLatin1String("pixel_crop"),
              row.value("alignmentMode").toString() + QLatin1Char(' ') + why);
    }

    // FK-007 (U007, was a known issue): sources are verified before output. Works on a copy of the scan; the
    // original is never modified.
    {
        const QString d = QDir(kiDir).filePath(QStringLiteral("fk007"));
        QDir(d).removeRecursively();
        QDir().mkpath(d);
        const QString scanCopy = QDir(d).filePath(QStringLiteral("scan.tif"));
        const bool copied = QFile::copy(scan_, scanCopy);
        QStringList notes; // what the user is told: the refusals must say why
        auto nc = connect(app_, &AppController::notification, this,
                          [&](const QString& text, const QString&) { notes << text; });
        // the message in English or in Chinese (the self-test also runs with the Chinese interface)
        auto told = [&](const QString& what, const QString& zh) {
            return std::any_of(notes.begin(), notes.end(),
                               [&](const QString& n) { return n.contains(what) || n.contains(zh); });
        };
        app_->newProject();
        app_->importScans({scanCopy});
        app_->waitIdle(300000);
        const fk::ScanRecord* sr = app_->project().scans.empty() ? nullptr : &app_->project().scans.front();
        check(QStringLiteral("import hashes the whole scan"),
              copied && sr && !sr->fingerprint.fullSha256.empty(),
              sr ? QString::number(sr->fingerprint.size) : QStringLiteral("no scan"));
        const QString exp = QDir(d).filePath(QStringLiteral("export"));
        const QString prevFolder = app_->settings().value("exportFolder").toString();
        app_->setExportFolder(QUrl::fromLocalFile(exp));
        const QVariantList targets = app_->relinkTargets();
        const QString id = targets.isEmpty() ? QString() : targets.first().toMap().value("id").toString();
        app_->exportImageAreas({id});
        app_->waitIdle(300000);
        const QStringList ex = filesMatching(exp, QStringLiteral("*_EDIT_v001.tif"));
        QVariantList rows = ex.isEmpty() ? QVariantList() : relinkRows(ex.first());
        QVariantMap row = rows.isEmpty() ? QVariantMap() : rows.first().toMap();
        row["accept"] = true;
        app_->applyRelink({row});
        app_->setSetting(QStringLiteral("finalMode"), QStringLiteral("real"));
        auto finals = [&]() { return filesMatching(exp, QStringLiteral("*_FINAL_v*.tif")).size(); };
        auto relinkedSha = [&]() -> QString {
            const fk::ItemRecord* it = app_->item(id.toStdString());
            if (!it) return {};
            for (auto e = it->edits.rbegin(); e != it->edits.rend(); ++e)
                if (!e->relinkedPath.empty()) return QString::fromStdString(e->relinkedSha256);
            return {};
        };
        // graded again in the editor and saved over: same picture, size and profile → used, new hash recorded
        const bool regraded = !ex.isEmpty() && rewriteBrighter(ex.first(), ex.first(), 600);
        const qsizetype f0 = finals();
        app_->exportFinal({id}, {});
        app_->waitIdle(300000);
        const auto newSha = fk::sha256File(toPath(ex.isEmpty() ? QString() : ex.first()));
        check(QStringLiteral("graded file graded again (same picture): output made, new hash recorded"),
              regraded && finals() == f0 + 1 && newSha && relinkedSha() == QString::fromStdString(*newSha),
              QStringLiteral("finals +%1").arg(finals() - f0));
        // replaced by a different picture of the same size → refused
        const bool replaced =
            !ex.isEmpty() && rewriteRotated180(ex.first(), ex.first() + QStringLiteral(".r.tif")) &&
            QFile::remove(ex.first()) && QFile::rename(ex.first() + QStringLiteral(".r.tif"), ex.first());
        const qsizetype f1 = finals();
        app_->exportFinal({id}, {});
        app_->waitIdle(300000);
        check(QStringLiteral("graded file replaced by another picture: no output, the user is told why"),
              replaced && finals() == f1 &&
                  told(QStringLiteral("replaced by a different picture"), QStringLiteral("换成了另一张画面")),
              QStringLiteral("finals +%1; %2")
                  .arg(finals() - f1)
                  .arg(notes.isEmpty() ? QString() : notes.last()));
        // the scan replaced at the same path (same size, one byte changed in the middle) → refused
        const QString proj = QDir(d).filePath(QStringLiteral("fk007.fkproj"));
        app_->saveProjectAs(proj);
        bool tampered = false;
        {
            QFile f(scanCopy);
            if (f.open(QIODevice::ReadWrite)) {
                const qint64 mid = f.size() / 2;
                f.seek(mid);
                char c = 0;
                f.getChar(&c);
                f.seek(mid);
                tampered = f.putChar(static_cast<char>(c ^ 0x5a));
            }
        }
        const QStringList before = filesMatching(exp, QStringLiteral("*_EDIT_v*.tif"));
        app_->exportImageAreas({id});
        app_->waitIdle(300000);
        check(QStringLiteral("scan changed in the middle: export refused, the user is told why"),
              tampered && filesMatching(exp, QStringLiteral("*_EDIT_v*.tif")).size() == before.size() &&
                  told(QStringLiteral("changed since it was imported"), QStringLiteral("导入后已被改动")),
              QStringLiteral("exports +%1; %2")
                  .arg(filesMatching(exp, QStringLiteral("*_EDIT_v*.tif")).size() - before.size())
                  .arg(notes.isEmpty() ? QString() : notes.last()));
        app_->openProject(proj);
        app_->waitIdle(300000);
        check(QStringLiteral("scan changed: shown as changed after reopening, not loaded"),
              app_->currentScan().value("state").toString() == QLatin1String("changed"),
              app_->currentScan().value("state").toString() + QLatin1Char(' ') +
                  app_->currentScan().value("error").toString());
        app_->setExportFolder(QUrl::fromLocalFile(prevFolder));
        disconnect(nc);
    }
}

void SelfTest::runDataProtection() {
    const QString d = QDir(dir_).filePath(QStringLiteral("data-protection"));
    QDir(d).removeRecursively();
    QDir().mkpath(d);
    QObject* dialog = window_ ? window_->findChild<QObject*>(QStringLiteral("replaceConfirm")) : nullptr;
    auto dialogOpen = [&] { return dialog && dialog->property("visible").toBool(); };
    auto ask = [&](const QString& action, const QString& url) {
        QMetaObject::invokeMethod(window_, "replaceProject", Q_ARG(QVariant, action), Q_ARG(QVariant, url));
        QCoreApplication::processEvents();
    };
    auto answer = [&](const QString& choice) {
        QMetaObject::invokeMethod(window_, "finishReplace", Q_ARG(QVariant, choice));
        QCoreApplication::processEvents();
        app_->waitIdle(300000);
    };
    auto scans = [&] { return app_->counts().value("scans").toInt(); };

    // ---- A-Q (QML audit, U039d): the export dialog's folder, menus behind a modal dialog, toast actions
    {
        app_->newProject();
        app_->importScans({scan_});
        app_->waitIdle(300000);
        QCoreApplication::processEvents();
        QObject* commands = window_->property("commands").value<QObject*>();
        auto openPopup = [&]() -> QQuickItem* {
            return findItemIf([](QQuickItem* i) { return i->inherits("QQuickPopupItem") && i->isVisible(); });
        };
        const QString folderBefore = app_->settings().value("exportFolder").toString();
        const QString chosen = QDir(d).filePath(QStringLiteral("chosen"));
        QDir().mkpath(chosen);
        if (commands)
            QMetaObject::invokeMethod(commands, "exportImageAreas",
                                      Q_ARG(QVariant, QVariant(app_->selectedItemIds())));
        waitFor([] { return false; }, 300);
        QQuickItem* exportPopup = openPopup();
        // "Choose…" ends in App.setExportFolder (Main.qml folderDialog)
        app_->setExportFolder(QUrl::fromLocalFile(chosen));
        waitFor([] { return false; }, 200);
        QString shownFolder;
        if (exportPopup)
            findItemIf([&](QQuickItem* i) {
                if (exportPopup->isAncestorOf(i) && i->isVisible() && i->inherits("QQuickText") &&
                    QDir::cleanPath(QDir::fromNativeSeparators(i->property("text").toString())) ==
                        QDir::cleanPath(chosen))
                    shownFolder = i->property("text").toString();
                return !shownFolder.isEmpty();
            });
        check(
            QStringLiteral("A-Q-M9 the export dialog shows the folder picked with Choose… while it is open"),
            exportPopup && !shownFolder.isEmpty(),
            QStringLiteral("dialog %1, shown folder '%2', chosen %3")
                .arg(exportPopup != nullptr)
                .arg(shownFolder, chosen));

        // M14: with the dialog open nothing acts behind it — the macOS menu's items are off (native key
        // equivalents bypass Qt's popup blocking), and Ctrl+N does nothing elsewhere
        const bool modal = window_->property("modalOpen").toBool();
        QQuickItem* macLoader = findItemIf([](QQuickItem* i) {
            return i->property("source").toString().endsWith(QLatin1String("MacMenuBar.qml"));
        });
        QObject* macBar = macLoader ? macLoader->property("item").value<QObject*>() : nullptr;
        int macItems = 0, macOn = 0;
        if (macBar) {
            QQmlListReference menus(macBar, "menus");
            for (qsizetype m = 0; m < menus.count(); ++m) {
                QQmlListReference entries(menus.at(m), "items");
                for (qsizetype k = 0; k < entries.count(); ++k) {
                    QObject* o = entries.at(k);
                    // separators (MenuItem.separator) do nothing and keep their default
                    if (!o || o->property("separator").toBool() ||
                        QString::fromLatin1(o->metaObject()->className())
                            .contains(QLatin1String("Separator")))
                        continue;
                    ++macItems;
                    if (o->property("enabled").toBool()) ++macOn;
                }
            }
        }
        const int scansBefore = app_->counts().value("scans").toInt();
        key(Qt::Key_N, Qt::ControlModifier, true, QStringLiteral("n"));
        key(Qt::Key_N, Qt::ControlModifier, false, QStringLiteral("n"));
        waitFor([] { return false; }, 200);
        const bool untouched = app_->counts().value("scans").toInt() == scansBefore && scansBefore > 0;
        check(QStringLiteral(
                  "A-Q-M14 while a modal dialog is open the menus do nothing behind it (macOS: every "
                  "native menu item is off)"),
              modal && untouched &&
                  (app_->platform() != QLatin1String("macos") || (macItems > 0 && macOn == 0)),
              QStringLiteral("modal %1, Ctrl+N kept the project %2, macOS menu items %3 (%4 on)")
                  .arg(modal)
                  .arg(untouched)
                  .arg(macItems)
                  .arg(macOn));
        QMetaObject::invokeMethod(window_, "closeDialogs");
        app_->setSetting(QStringLiteral("exportFolder"), folderBefore);
        waitFor([] { return false; }, 200);

        // M7: a toast's button runs its own action after an earlier toast has gone
        QQuickItem* toasts = findItem(QStringLiteral("toasts"));
        QObject marker;
        marker.setObjectName(QStringLiteral("not run"));
        QJSEngine::setObjectOwnership(&marker, QJSEngine::CppOwnership);
        QQmlEngine* engine = qmlEngine(window_);
        bool ran = false, oneLeft = false;
        if (toasts && engine) {
            QJSValue maker = engine->evaluate(
                QStringLiteral("(function (o) { return function () { o.objectName = 'ran' } })"));
            const QJSValue action = maker.call({engine->newQObject(&marker)});
            QMetaObject::invokeMethod(toasts, "push", Q_ARG(QVariant, QStringLiteral("A")),
                                      Q_ARG(QVariant, QStringLiteral("info")), Q_ARG(QVariant, QVariant()),
                                      Q_ARG(QVariant, QVariant()));
            QMetaObject::invokeMethod(
                toasts, "push", Q_ARG(QVariant, QStringLiteral("B")), Q_ARG(QVariant, QStringLiteral("info")),
                Q_ARG(QVariant, QVariant::fromValue(action)), Q_ARG(QVariant, QStringLiteral("Run")));
            waitFor([] { return false; }, 200);
            auto toastWith = [&](const QString& text) -> QQuickItem* {
                for (QQuickItem* t : toasts->childItems())
                    if (t->isVisible() && t->property("kind").isValid() &&
                        t->property("text").toString() == text)
                        return t;
                return nullptr;
            };
            auto partOf = [&](QQuickItem* t, const std::function<bool(QQuickItem*)>& pred) -> QQuickItem* {
                return t ? findItemIf(
                               [&](QQuickItem* i) { return t->isAncestorOf(i) && i->isVisible() && pred(i); })
                         : nullptr;
            };
            QQuickItem* closeA = partOf(toastWith(QStringLiteral("A")), [](QQuickItem* i) {
                return i->property("iconName").toString() == QLatin1String("close");
            });
            click(closeA);
            waitFor([] { return false; }, 200);
            QQuickItem* runB = partOf(toastWith(QStringLiteral("B")), [](QQuickItem* i) {
                return i->inherits("QQuickButton") && i->property("text").toString() == QLatin1String("Run");
            });
            click(runB);
            waitFor([] { return false; }, 200);
            ran = marker.objectName() == QLatin1String("ran");
            oneLeft = !toastWith(QStringLiteral("A")) && !toastWith(QStringLiteral("B"));
        }
        check(QStringLiteral("A-Q-M7 a toast's button runs its own action after an earlier toast was closed"),
              ran && oneLeft, QStringLiteral("ran %1, both gone %2").arg(ran).arg(oneLeft));

        // consistency: FkButton's never-set "disabledReason" (a disabled control never reports hover) is gone
        QQuickItem* fkButton = findItemIf([](QQuickItem* i) {
            return i->inherits("QQuickButton") && i->metaObject()->indexOfProperty("primary") >= 0;
        });
        check(QStringLiteral(
                  "A-Q-C7 buttons promise no explanation they never give (FkButton.disabledReason removed)"),
              fkButton && fkButton->metaObject()->indexOfProperty("disabledReason") < 0);
    }

    // a project with unsaved work, saved once to a file
    const QString saved = QDir(d).filePath(QStringLiteral("saved.fkproj"));
    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    app_->saveProjectAs(saved);
    app_->saveProject(); // second save: saved.fkproj.bak exists
    app_->setSetting(QStringLiteral("expectedCount"),
                     app_->settings().value("expectedCount").toInt() + 1); // unsaved
    check(QStringLiteral("FK-001 setup: unsaved changes"), app_->dirty() && scans() == 1,
          QStringLiteral("dirty %1, scans %2").arg(app_->dirty()).arg(scans()));

    // FK-001: "New" asks; Cancel keeps everything
    ask(QStringLiteral("new"), QString());
    check(QStringLiteral("FK-001 new project with unsaved changes asks first"), dialogOpen() && scans() == 1,
          QStringLiteral("dialog %1, scans %2").arg(dialogOpen()).arg(scans()));
    answer(QStringLiteral("cancel"));
    check(QStringLiteral("FK-001 cancel keeps the project and its unsaved changes"),
          !dialogOpen() && scans() == 1 && app_->dirty());
    // dropping a project file goes through the same question
    app_->dropFiles({QUrl::fromLocalFile(saved)});
    QCoreApplication::processEvents();
    check(QStringLiteral("FK-001 dropping a project file asks first"), dialogOpen() && app_->dirty(),
          QStringLiteral("dialog %1").arg(dialogOpen()));
    answer(QStringLiteral("cancel"));

    // a failed Save As keeps path, name and unsaved state
    const QString pathBefore = app_->projectPath();
    const bool savedOk = app_->saveProjectAs(QDir(d).filePath(QStringLiteral("no-such-dir/x.fkproj")));
    check(QStringLiteral("FK-001 failed save keeps the project path and unsaved changes"),
          !savedOk && app_->projectPath() == pathBefore && app_->dirty(),
          QStringLiteral("path %1").arg(app_->projectPath()));

    // FK-008 recovery snapshot: written while unsaved, offered after a crash, recovered unsaved. Only this
    // project's snapshot counts: on a slow scan the 3 s timer also wrote snapshots of earlier phases'
    // projects, which programmatic replacements leave behind like a crash would.
    app_->writeRecovery();
    const QString ownFile = QFileInfo(app_->currentRecoveryFile()).absoluteFilePath();
    auto ownSnapshot = [&] {
        for (const QVariant& v : app_->recoverySnapshots())
            if (QFileInfo(v.toMap().value("file").toString()).absoluteFilePath() == ownFile)
                return v.toMap().value("file").toString();
        return QString();
    };
    const bool hiddenWhileOpen = ownSnapshot().isEmpty();
    app_->newProject(); // what a crash looks like to the next session: the snapshot is still there
    {                   // the snapshot of another FrameKeeper is offered once that one no longer runs
        QFile f(ownFile);
        QJsonObject o =
            f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
        f.close();
        const bool named = !o.value("writer").toString().isEmpty();
        o["writer"] = QStringLiteral("other.live");
        if (f.open(QIODevice::WriteOnly)) f.write(QJsonDocument(o).toJson());
        f.close();
        QLockFile other(QFileInfo(ownFile).dir().filePath(QStringLiteral("other.live")));
        const bool runs = other.tryLock(0);
        const bool hidden = ownSnapshot().isEmpty();
        other.unlock();
        check(QStringLiteral("FK-008 the unsaved work of another FrameKeeper that runs is not offered"),
              named && runs && hidden && !ownSnapshot().isEmpty(),
              QStringLiteral("named %1, runs %2, hidden %3").arg(named).arg(runs).arg(hidden));
    }
    const QString snap = ownSnapshot();
    const bool recovered = !snap.isEmpty() && app_->recoverSnapshot(snap);
    app_->waitIdle(300000);
    check(QStringLiteral("FK-008 unsaved work is recovered from the snapshot (unsaved, same path)"),
          hiddenWhileOpen && recovered && scans() == 1 && app_->dirty() && app_->projectPath() == saved,
          QStringLiteral("hidden while open %1, recovered %2, scans %3, path %4")
              .arg(hiddenWhileOpen)
              .arg(recovered)
              .arg(scans())
              .arg(app_->projectPath()));
    // "Don't save" drops the snapshot
    ask(QStringLiteral("new"), QString());
    answer(QStringLiteral("dontsave"));
    check(QStringLiteral("FK-008 \"Don't save\" discards the snapshot"),
          scans() == 0 && ownSnapshot().isEmpty(),
          QStringLiteral("scans %1, own snapshot %2").arg(scans()).arg(ownSnapshot()));

    // output parameters travel with the project
    app_->openProject(saved);
    app_->waitIdle(300000);
    const QVariant finalMode = app_->settings().value("finalMode");
    app_->setSetting(QStringLiteral("finalMode"), QStringLiteral("synthetic"));
    app_->saveProject();
    app_->setSetting(QStringLiteral("finalMode"), QStringLiteral("real"));
    app_->openProject(saved);
    app_->waitIdle(300000);
    check(QStringLiteral("FK-008 output parameters are saved with the project"),
          app_->settings().value("finalMode").toString() == QLatin1String("synthetic"),
          app_->settings().value("finalMode").toString());
    app_->setSetting(QStringLiteral("finalMode"), finalMode);
    app_->saveProject();
    app_->saveProject(); // the backup is a good file again

    // FK-008: a damaged project offers its backup; restoring keeps the damaged file
    QString backupFor;
    auto bc = connect(app_, &AppController::backupAvailable, this,
                      [&](const QString& path, const QString&, const QString&) { backupFor = path; });
    app_->newProject();
    {
        QFile f(saved);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write("{ damaged");
    }
    const bool opened = app_->openProject(saved);
    disconnect(bc);
    check(QStringLiteral("FK-008 a damaged project offers its backup"), !opened && backupFor == saved,
          backupFor);
    const bool restored = app_->restoreBackup(saved);
    app_->waitIdle(300000);
    const QStringList aside = QDir(d).entryList({QStringLiteral("saved.fkproj.damaged-*")}, QDir::Files);
    QString asideText;
    if (!aside.isEmpty()) {
        QFile f(QDir(d).filePath(aside.first()));
        if (f.open(QIODevice::ReadOnly)) asideText = QString::fromUtf8(f.readAll());
    }
    check(QStringLiteral("FK-008 backup restored unsaved; the damaged file is kept"),
          restored && scans() == 1 && app_->dirty() && aside.size() == 1 &&
              asideText == QLatin1String("{ damaged"),
          QStringLiteral("restored %1, scans %2, kept %3").arg(restored).arg(scans()).arg(aside.join(',')));
    const bool savedAgain = app_->saveProject();
    check(QStringLiteral("FK-008 the restored project saves to its own path"),
          savedAgain && app_->openProject(saved) && scans() == 1);
    app_->waitIdle(300000);

    // FK-014 (U028): after a rollback to this version, a project last saved by a later version opens
    // normally, says so, and keeps what this version does not know when it is saved again
    {
        app_->newProject();
        QJsonObject o;
        {
            QFile f(saved);
            if (f.open(QIODevice::ReadOnly)) o = QJsonDocument::fromJson(f.readAll()).object();
        }
        QJsonObject appInfo = o.value(QStringLiteral("app")).toObject();
        appInfo[QStringLiteral("version")] = QStringLiteral("99.0.0");
        o[QStringLiteral("app")] = appInfo;
        o[QStringLiteral("laterFeature")] = QJsonObject{{QStringLiteral("kept"), true}};
        QJsonArray scansJson = o.value(QStringLiteral("scans")).toArray();
        if (!scansJson.isEmpty()) {
            QJsonObject s0 = scansJson.at(0).toObject();
            s0[QStringLiteral("laterScanField")] = 7;
            scansJson[0] = s0;
            o[QStringLiteral("scans")] = scansJson;
        }
        {
            QFile f(saved);
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(QJsonDocument(o).toJson());
        }
        QStringList notes;
        auto nc = connect(app_, &AppController::notification, this,
                          [&](const QString& text, const QString&) { notes << text; });
        const bool laterOpened = app_->openProject(saved);
        app_->waitIdle(300000);
        disconnect(nc);
        const bool toldLater = std::any_of(notes.begin(), notes.end(), [](const QString& n) {
            return n.contains(QLatin1String("99.0.0")) &&
                   (n.contains(QLatin1String("a later version")) || n.contains(QStringLiteral("更新的")));
        });
        const bool laterSaved = laterOpened && !app_->readOnly() && app_->saveProject();
        QJsonObject back;
        {
            QFile f(saved);
            if (f.open(QIODevice::ReadOnly)) back = QJsonDocument::fromJson(f.readAll()).object();
        }
        const QJsonArray backScans = back.value(QStringLiteral("scans")).toArray();
        const bool kept =
            back.value(QStringLiteral("laterFeature")).toObject().value(QStringLiteral("kept")).toBool() &&
            !backScans.isEmpty() &&
            backScans.at(0).toObject().value(QStringLiteral("laterScanField")).toInt() == 7;
        const QString savedByNow =
            back.value(QStringLiteral("app")).toObject().value(QStringLiteral("version")).toString();
        check(QStringLiteral(
                  "FK-014 a project last saved by a later version opens, says so, and keeps what this "
                  "version does not know when saved"),
              laterOpened && toldLater && laterSaved && kept &&
                  savedByNow == QString::fromStdString(fk::productVersion()),
              QStringLiteral("opened %1, told %2, saved %3, kept %4, saved by %5 · %6")
                  .arg(laterOpened)
                  .arg(toldLater)
                  .arg(laterSaved)
                  .arg(kept)
                  .arg(savedByNow, notes.join(QStringLiteral(" | ")).left(300)));
    }
    app_->newProject();
}

void SelfTest::runPrivacy() {
    const QString d = QDir(dir_).filePath(QStringLiteral("privacy"));
    QDir(d).removeRecursively();
    QDir().mkpath(d);
    // a copy of the scan carrying identity: TIFF Artist and HostComputer, XMP dc:creator
    const QString scanCopy = QDir(d).filePath(QStringLiteral("identity.tif"));
    bool written = false;
    {
        fk::ImageInfo info;
        auto img = fk::readImageFile(toPath(scan_), &info);
        if (img) {
            fk::WriteOptions o;
            o.bits = img->bits();
            o.icc = info.icc;
            o.dpiX = info.dpiX;
            o.dpiY = info.dpiY;
            o.meta.make = "EPSON";
            o.meta.artist = "Ann Example";
            o.meta.hostComputer = "ann-host-1234";
            o.xmp =
                "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\"><rdf:RDF><rdf:Description><dc:creator><rdf:Seq>"
                "<rdf:li>Ann Example</rdf:li></rdf:Seq></dc:creator></rdf:Description></rdf:RDF></x:xmpmeta>";
            if (auto sink = fk::createSink(toPath(scanCopy), o)) {
                written = (*sink)->begin({img->width(), img->height()}, img->channels(), img->bits()).ok() &&
                          (*sink)->writeRows(img->data(), img->height(), img->rowBytes()).ok() &&
                          (*sink)->finish().ok();
            }
        }
    }
    app_->newProject();
    app_->importScans({scanCopy});
    app_->waitIdle(300000);
    const QVariant privacy = app_->settings().value("privacy"),
                   format = app_->settings().value("exportFormat"),
                   bits = app_->settings().value("exportBits"),
                   folder = app_->settings().value("exportFolder");
    auto listsIdentity = [&] {
        const QVariantList l = app_->privacyPreview();
        return std::any_of(l.begin(), l.end(),
                           [](const QVariant& v) { return v.toMap().value("identity").toBool(); });
    };
    app_->setSetting(QStringLiteral("privacy"), QStringLiteral("keep_all_safe"));
    app_->setSetting(QStringLiteral("exportFormat"), QStringLiteral("tif"));
    const bool keepLists = listsIdentity();
    app_->setSetting(QStringLiteral("privacy"), QStringLiteral("remove_identity"));
    const bool removeLists = listsIdentity();
    check(QStringLiteral("FK-004 the privacy panel states the written fields (identity only when kept)"),
          written && keepLists && !removeLists && !app_->privacyPreview().isEmpty(),
          QStringLiteral("keep lists identity %1, remove lists identity %2, fields %3")
              .arg(keepLists)
              .arg(removeLists)
              .arg(app_->privacyPreview().size()));
    // export one print in every format with "remove identity" and read the files back byte for byte
    const QString exp = QDir(d).filePath(QStringLiteral("export"));
    app_->setExportFolder(QUrl::fromLocalFile(exp));
    const QVariantList targets = app_->relinkTargets();
    const QString id = targets.isEmpty() ? QString() : targets.first().toMap().value("id").toString();
    QStringList leaks;
    int files = 0;
    for (const QString fmt : {QStringLiteral("tif"), QStringLiteral("png"), QStringLiteral("jpg")}) {
        app_->setSetting(QStringLiteral("exportFormat"), fmt);
        app_->setSetting(QStringLiteral("exportBits"), fmt == QLatin1String("jpg") ? 8 : 0);
        app_->exportImageAreas({id}, true);
        app_->waitIdle(300000);
        for (const QString& f : filesMatching(exp, QStringLiteral("*.") + fmt)) {
            QFile file(f);
            if (!file.open(QIODevice::ReadOnly)) continue;
            const QByteArray bytes = file.readAll();
            ++files;
            if (bytes.contains("Ann Example") || bytes.contains("ann-host-1234"))
                leaks << QFileInfo(f).fileName();
        }
    }
    check(QStringLiteral("FK-004 \"remove identity\": TIFF, PNG and JPEG outputs carry no identity"),
          files == 3 && leaks.isEmpty(),
          QStringLiteral("files %1, leaking: %2").arg(files).arg(leaks.join(',')));
    app_->setSetting(QStringLiteral("privacy"), privacy);
    app_->setSetting(QStringLiteral("exportFormat"), format);
    app_->setSetting(QStringLiteral("exportBits"), bits);
    app_->setSetting(QStringLiteral("exportFolder"), folder);
    app_->newProject();
}

void SelfTest::runCountSetting() {
    const QString d = QDir(dir_).filePath(QStringLiteral("count"));
    QDir(d).removeRecursively();
    QDir().mkpath(d);
    auto hasWarning = [](const QVariantMap& scan, const QString& prefix) {
        const QStringList w = scan.value("warnings").toStringList();
        return std::any_of(w.begin(), w.end(), [&](const QString& x) { return x.startsWith(prefix); });
    };
    auto scanText = [](const QVariantMap& scan) {
        return QStringLiteral("auto %1, expected %2, found %3, warnings [%4]")
            .arg(scan.value("autoCount").toBool())
            .arg(scan.value("expectedCount").toInt())
            .arg(scan.value("itemCount").toInt())
            .arg(scan.value("warnings").toStringList().join(QStringLiteral("; ")));
    };
    // a modal dialog (also while its closing transition runs) would take the mouse input
    QMetaObject::invokeMethod(window_, "closeDialogs");
    waitFor([] { return false; }, 600);
    snapshot(QStringLiteral("U011-before"));
    QQuickItem* autoCheck = findItem(QStringLiteral("autoCountCheck"));
    QQuickItem* spin = findItem(QStringLiteral("countSpin"));
    auto uiText = [&] {
        return QStringLiteral("check %1, number %2 (%3)")
            .arg(autoCheck ? autoCheck->property("checked").toBool() : false)
            .arg(spin ? spin->property("value").toInt() : -1)
            .arg(spin && spin->isEnabled() ? QStringLiteral("enabled") : QStringLiteral("greyed out"));
    };
    check(QStringLiteral("UX-01 left rail has the count switch and number"), autoCheck && spin);
    if (!autoCheck || !spin) return;
    const bool defaultAuto = app_->settings().value("autoCount").toBool();
    const int defaultCount = app_->settings().value("expectedCount").toInt();

    // the default: new scans are counted automatically; no warning made from the default count of 4
    app_->newProject();
    QCoreApplication::processEvents();
    QObject* canvas = findCanvas();
    check(QStringLiteral("new project: the canvas no longer shows the previous scan"),
          canvas && !canvas->property("hasImage").toBool());
    app_->importScans({scan_});
    app_->waitIdle(300000);
    QCoreApplication::processEvents();
    const QString multiId = app_->currentScanId();
    const int found = app_->currentScan().value("itemCount").toInt();
    check(QStringLiteral("UX-01 new scans are counted automatically by default"),
          defaultAuto && app_->currentScan().value("autoCount").toBool() &&
              !hasWarning(app_->currentScan(), QStringLiteral("count_mismatch")),
          scanText(app_->currentScan()));
    check(QStringLiteral("UX-01 automatic: number greyed out, showing the prints found"),
          autoCheck->property("checked").toBool() && !spin->isEnabled() &&
              spin->property("value").toInt() == found,
          uiText());

    // a mixed batch: the same scan with one print, and a blank scan
    std::vector<fk::Shape> outers;
    for (const auto& sc : app_->project().scans)
        for (const auto& it : sc.items)
            outers.push_back(it.outer);
    const QString single = QDir(d).filePath(QStringLiteral("single.tif"));
    const QString blank = QDir(d).filePath(QStringLiteral("blank.tif"));
    const bool made = writeCountScans(scan_, outers, single, blank);
    check(QStringLiteral("UX-01 setup: single-print and blank scans"), made);
    if (!made) return;
    app_->importScans({single, blank});
    app_->waitIdle(300000);
    QString singleId, blankId;
    for (const auto& sc : app_->project().scans) {
        if (QFileInfo(toQ(sc.path)).fileName() == QLatin1String("single.tif")) singleId = toQ(sc.scanId);
        if (QFileInfo(toQ(sc.path)).fileName() == QLatin1String("blank.tif")) blankId = toQ(sc.scanId);
    }
    auto scanOf = [&](const QString& id) {
        app_->selectScan(id);
        QCoreApplication::processEvents();
        return app_->currentScan();
    };
    const QVariantMap s1 = scanOf(singleId), s0 = scanOf(blankId);
    check(QStringLiteral("UX-01 automatic: a single print, no count warning"),
          s1.value("itemCount").toInt() == 1 && !hasWarning(s1, QStringLiteral("count_mismatch")) &&
              !hasWarning(s1, QStringLiteral("possible_missed")),
          scanText(s1));
    check(QStringLiteral("UX-01 automatic: a blank scan says no prints were found, no count warning"),
          s0.value("itemCount").toInt() == 0 && hasWarning(s0, QStringLiteral("no_prints_found")) &&
              !hasWarning(s0, QStringLiteral("count_mismatch")),
          scanText(s0));
    {
        // owner 2026-12-18: the scan with no print carries a yellow warning triangle on its list thumbnail
        // ("No prints found" on hover); the scan with a print does not
        for (int i = 0; i < 20; ++i)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        int shown = 0;
        QString tip;
        findItemIf([&](QQuickItem* i) {
            if (i->objectName() == QLatin1String("noPrintsBadge") && i->isVisible()) {
                ++shown;
                tip = i->property("tipText").toString();
            }
            return false;
        });
        check(QStringLiteral(
                  "U067 no prints: one warning triangle in the scan list (the blank scan), hover text "
                  "\"No prints found\""),
              shown == 1 && tip == QCoreApplication::translate("NoPrintsBadge", "No prints found"),
              QStringLiteral("shown %1, tip \"%2\"").arg(shown).arg(tip));
    }
    check(QStringLiteral("UX-01 blank scan: number shows 0 found"),
          !spin->isEnabled() && spin->property("value").toInt() == 0, uiText());

    // per-scan override with the mouse: the blank scan gets the kept manual count, the warning appears at
    // once and only on that scan
    const bool clicked = click(autoCheck);
    const QVariantMap s0m = app_->currentScan();
    check(QStringLiteral("UX-01 switch off (mouse): manual count, warning at once without detecting"),
          clicked && !s0m.value("autoCount").toBool() && s0m.value("expectedCount").toInt() == defaultCount &&
              hasWarning(s0m, QStringLiteral("count_mismatch")) && spin->isEnabled() &&
              spin->property("value").toInt() == defaultCount && app_->counts().value("scans").toInt() == 3,
          scanText(s0m) + QStringLiteral(" · ") + uiText());
    check(QStringLiteral("UX-01 the other scans keep their own setting"),
          scanOf(multiId).value("autoCount").toBool() && scanOf(singleId).value("autoCount").toBool() &&
              !hasWarning(scanOf(multiId), QStringLiteral("count_mismatch")),
          scanText(scanOf(multiId)));

    // the multi-print scan: manual, then the number corrected with the − / + buttons
    scanOf(multiId);
    click(autoCheck);
    const bool mismatchAtDefault = hasWarning(app_->currentScan(), QStringLiteral("count_mismatch"));
    check(QStringLiteral("UX-01 manual count differing from the prints found is flagged"),
          mismatchAtDefault == (found != defaultCount), scanText(app_->currentScan()));
    auto indicator = [&](const char* which) -> QQuickItem* {
        QObject* button = spin->property(which).value<QObject*>();
        return button ? button->property("indicator").value<QQuickItem*>() : nullptr;
    };
    QQuickItem* down = indicator("down");
    QQuickItem* up = indicator("up");
    for (int i = 0; i < 12 && spin->property("value").toInt() != found; ++i)
        click(spin->property("value").toInt() > found ? down : up);
    QCoreApplication::processEvents();
    check(QStringLiteral("UX-01 corrected manual count (mouse): the warning goes"),
          app_->currentScan().value("expectedCount").toInt() == found &&
              !hasWarning(app_->currentScan(), QStringLiteral("count_mismatch")),
          scanText(app_->currentScan()) + QStringLiteral(" · ") + uiText());
    click(up); // one more than found: flagged again
    check(QStringLiteral("UX-01 manual count changed again: the warning follows"),
          hasWarning(app_->currentScan(),
                     QStringLiteral("count_mismatch: found %1, expected %2").arg(found).arg(found + 1)),
          scanText(app_->currentScan()));
    click(autoCheck); // automatic again
    check(QStringLiteral("UX-01 switch on (mouse): no count warning, the manual value is kept"),
          app_->currentScan().value("autoCount").toBool() &&
              !hasWarning(app_->currentScan(), QStringLiteral("count_mismatch")) &&
              app_->currentScan().value("expectedCount").toInt() == found + 1 && !spin->isEnabled() &&
              spin->property("value").toInt() == found,
          scanText(app_->currentScan()) + QStringLiteral(" · ") + uiText());
    click(autoCheck); // manual again: the kept value comes back
    check(QStringLiteral("UX-01 switch off again: the last manual value is back"),
          spin->property("value").toInt() == found + 1 &&
              hasWarning(app_->currentScan(), QStringLiteral("count_mismatch")),
          uiText());
    snapshot(QStringLiteral("U011-manual-count"));

    // saved and reopened: every scan keeps its own setting and warning
    const QString proj = QDir(d).filePath(QStringLiteral("count.fkproj"));
    const bool saved = app_->saveProjectAs(proj);
    app_->newProject();
    const bool opened = app_->openProject(QUrl::fromLocalFile(proj));
    app_->waitIdle(300000);
    const QVariantMap m = scanOf(multiId), one = scanOf(singleId), none = scanOf(blankId);
    check(QStringLiteral("UX-01 saved and reopened: each scan keeps its count setting"),
          saved && opened && !m.value("autoCount").toBool() &&
              m.value("expectedCount").toInt() == found + 1 &&
              hasWarning(m, QStringLiteral("count_mismatch")) && one.value("autoCount").toBool() &&
              !hasWarning(one, QStringLiteral("count_mismatch")) && !none.value("autoCount").toBool() &&
              none.value("expectedCount").toInt() == defaultCount &&
              hasWarning(none, QStringLiteral("count_mismatch")),
          scanText(m) + QStringLiteral(" | ") + scanText(one) + QStringLiteral(" | ") + scanText(none));
    scanOf(blankId);
    check(QStringLiteral("UX-01 reopened: the controls show the scan's setting"),
          !autoCheck->property("checked").toBool() && spin->isEnabled() &&
              spin->property("value").toInt() == defaultCount,
          uiText());

    // the global default switched off: new scans get the default manual count
    app_->setSetting(QStringLiteral("autoCount"), false);
    app_->setSetting(QStringLiteral("expectedCount"), 2);
    const QString single2 = QDir(d).filePath(QStringLiteral("single-2.tif"));
    QFile::copy(single, single2);
    app_->importScans({single2});
    app_->waitIdle(300000);
    QVariantMap s2;
    for (const auto& sc : app_->project().scans)
        if (QFileInfo(toQ(sc.path)).fileName() == QLatin1String("single-2.tif")) s2 = scanOf(toQ(sc.scanId));
    check(QStringLiteral("UX-01 default off: new scans use the default manual count"),
          !s2.value("autoCount").toBool() && s2.value("expectedCount").toInt() == 2 &&
              hasWarning(s2, QStringLiteral("count_mismatch: found 1, expected 2")),
          scanText(s2));
    app_->setSetting(QStringLiteral("autoCount"), defaultAuto);
    app_->setSetting(QStringLiteral("expectedCount"), defaultCount);
    app_->newProject();
}

namespace {
double rightAngleError(const fk::Quad& q) {
    double worst = 0;
    for (int i = 0; i < 4; ++i)
        worst = std::max(worst, std::abs(fk::dot(fk::normalized(q.p[(i + 1) % 4] - q.p[i]),
                                                 fk::normalized(q.p[(i + 3) % 4] - q.p[i]))));
    return worst;
}
double sideRatio(const fk::Quad& q) {
    const auto s = fk::quadSideLengths(q);
    return s[0] / s[1];
}
fk::Quad tiltedRect(fk::Vec2 c, double w, double h, double angle) {
    const fk::Mat3 m = fk::Mat3::translate(c.x, c.y) * fk::Mat3::rotate(angle);
    return fk::normalizeQuad({m.apply({-w / 2, -h / 2}), m.apply({w / 2, -h / 2}), m.apply({w / 2, h / 2}),
                              m.apply({-w / 2, h / 2})});
}
QString quadText(const fk::Quad& q) {
    return QStringLiteral("right-angle error %1, ratio %2, angle %3°")
        .arg(rightAngleError(q), 0, 'g', 3)
        .arg(sideRatio(q), 0, 'f', 6)
        .arg(fk::frameAngle(q) * 180 / M_PI, 0, 'f', 4);
}
} // namespace

void SelfTest::runShapeEditing() {
    QMetaObject::invokeMethod(window_, "closeDialogs");
    waitFor([] { return false; }, 600);
    const QString d = QDir(dir_).filePath(QStringLiteral("shapes"));
    QDir(d).removeRecursively();
    QDir().mkpath(d);
    const bool shiftDefault = app_->settings().value("shiftSwitchesBoundary").toBool();
    check(QStringLiteral("UX-03 Shift switching is on by default"), shiftDefault);
    app_->setSetting(QStringLiteral("shiftSwitchesBoundary"), true);
    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    QCoreApplication::processEvents();
    auto* canvas = qobject_cast<QQuickItem*>(findCanvas());
    const QString itemId = app_->currentItemId();
    check(QStringLiteral("UX-03 setup: a print to edit"), canvas && !itemId.isEmpty());
    if (!canvas || itemId.isEmpty()) return;
    const std::string sid = itemId.toStdString();
    auto rec = [&]() -> const fk::ItemRecord* {
        for (const auto& sc : app_->project().scans)
            for (const auto& it : sc.items)
                if (it.itemId == sid) return &it;
        return nullptr;
    };
    fk::SizeI scanSize{};
    for (const auto& sc : app_->project().scans)
        for (const auto& it : sc.items)
            if (it.itemId == sid) scanSize = {sc.info.width, sc.info.height};
    canvas->setProperty("mode", QStringLiteral("scan"));
    canvas->setProperty("tool", QStringLiteral("select"));
    QMetaObject::invokeMethod(canvas, "fit");
    window_->requestActivate();
    waitFor([&] { return window_->isActive(); }, 2000);
    canvas->forceActiveFocus();
    QCoreApplication::processEvents();

    auto target = [&] { return canvas->property("editTarget").toString(); };
    QQuickItem* badge = findItem(QStringLiteral("editTargetBadge"));
    auto badgeText = [&] {
        return badge && badge->isVisible() ? badge->property("text").toString()
                                           : QStringLiteral("(not shown)");
    };
    auto state = [&] {
        return QStringLiteral("tool %1, editing %2, canvas says \"%3\"")
            .arg(canvas->property("tool").toString(), target(), badgeText());
    };
    auto tapShift = [&] {
        key(Qt::Key_Shift, Qt::ShiftModifier, true);
        key(Qt::Key_Shift, Qt::NoModifier, false);
    };
    auto at = [&](fk::Vec2 p) {
        QPointF r;
        QMetaObject::invokeMethod(canvas, "mapFromScan", Q_RETURN_ARG(QPointF, r), Q_ARG(double, p.x),
                                  Q_ARG(double, p.y));
        return r;
    };
    // a drag in screen steps: press at `from`, move by `by` in 4 steps, release (mods per phase)
    auto drag = [&](QPointF from, QPointF by, Qt::KeyboardModifiers mods) {
        mouse(canvas, from, QEvent::MouseButtonPress, mods);
        for (int k = 1; k <= 4; ++k)
            mouse(canvas, from + by * (k / 4.0), QEvent::MouseMove, mods);
        mouse(canvas, from + by, QEvent::MouseButtonRelease, mods);
    };
    const QPointF empty(4, 4); // canvas corner: outside the fitted scan

    // ---- the current mode is always stated; a lone Shift tap switches it
    const QString outerText = badgeText();
    check(QStringLiteral("UX-03 the canvas states which boundary is edited"),
          target() == QLatin1String("outer") && badge && badge->isVisible(), state());
    tapShift();
    const QString innerText = badgeText();
    check(QStringLiteral("UX-03 Shift tap (real key events): Outer → Inner, shown on the canvas"),
          target() == QLatin1String("inner") && innerText != outerText && badge->isVisible(), state());
    tapShift();
    check(QStringLiteral("UX-03 Shift tap again: Inner → Outer"),
          target() == QLatin1String("outer") && badgeText() == outerText, state());

    // ---- Shift used with something else never switches
    key(Qt::Key_Shift, Qt::ShiftModifier, true);
    mouse(canvas, empty, QEvent::MouseButtonPress, Qt::ShiftModifier);
    mouse(canvas, empty, QEvent::MouseButtonRelease, Qt::ShiftModifier);
    key(Qt::Key_Shift, Qt::NoModifier, false);
    check(QStringLiteral("UX-03 Shift+click does not switch"), target() == QLatin1String("outer"), state());
    key(Qt::Key_Shift, Qt::ShiftModifier, true);
    key(Qt::Key_A, Qt::ShiftModifier, true, QStringLiteral("A"));
    key(Qt::Key_A, Qt::ShiftModifier, false, QStringLiteral("A"));
    key(Qt::Key_Shift, Qt::NoModifier, false);
    check(QStringLiteral("UX-03 Shift+letter does not switch"), target() == QLatin1String("outer"), state());
    key(Qt::Key_Shift, Qt::ShiftModifier, true);
    key(Qt::Key_Right, Qt::ShiftModifier, true); // no handle selected: the "next scan" shortcut
    key(Qt::Key_Right, Qt::ShiftModifier, false);
    key(Qt::Key_Shift, Qt::NoModifier, false);
    check(QStringLiteral("UX-03 Shift+→ (next scan shortcut) does not switch"),
          target() == QLatin1String("outer"), state());
    key(Qt::Key_Shift, Qt::ShiftModifier, true);
    {
        const QPointF local = canvas->mapToScene(QPointF(canvas->width() / 2, canvas->height() / 2));
        QWheelEvent w(local, canvas->mapToGlobal(QPointF(canvas->width() / 2, canvas->height() / 2)),
                      QPoint(), QPoint(0, 120), Qt::NoButton, Qt::ShiftModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(window_, &w);
    }
    key(Qt::Key_Shift, Qt::NoModifier, false);
    check(QStringLiteral("UX-03 Shift+wheel does not switch"), target() == QLatin1String("outer"), state());
    QMetaObject::invokeMethod(canvas, "fit");
    key(Qt::Key_Shift, Qt::ShiftModifier, true);
    waitFor([] { return false; }, 1200);
    key(Qt::Key_Shift, Qt::NoModifier, false);
    check(QStringLiteral("UX-03 Shift held over a second is not a tap"), target() == QLatin1String("outer"),
          state());
    key(Qt::Key_Shift, Qt::ShiftModifier, true);
    {
        QFocusEvent out(QEvent::FocusOut, Qt::ActiveWindowFocusReason);
        QCoreApplication::sendEvent(window_, &out);
        QFocusEvent in(QEvent::FocusIn, Qt::ActiveWindowFocusReason);
        QCoreApplication::sendEvent(window_, &in);
    }
    key(Qt::Key_Shift, Qt::NoModifier, false);
    check(QStringLiteral("UX-03 window losing focus while Shift is down: no switch"),
          target() == QLatin1String("outer"), state());
    canvas->forceActiveFocus();
    // typing: a text field has the focus
    expandSections(true); // U032 folds Geometry by default; its number fields are the text fields here
    QQuickItem* field = findItemIf([](QQuickItem* it) {
        return it->isVisible() && it->isEnabled() &&
               it->metaObject()->indexOfProperty("cursorPosition") >= 0 &&
               it->metaObject()->indexOfProperty("readOnly") >= 0 &&
               (!it->property("readOnly").toBool() || it->property("scrubbable").toBool());
    });
    if (field) {
        if (field->property("scrubbable").toBool())
            field->setProperty("editing", true); // as a click does (A23)
        field->forceActiveFocus();
        QCoreApplication::processEvents();
        const bool focused = window_->activeFocusItem() == field;
        tapShift();
        check(QStringLiteral("UX-03 Shift tap while typing in a text field: no switch"),
              focused && target() == QLatin1String("outer"),
              state() +
                  QStringLiteral(", focus in %1").arg(QString::fromLatin1(field->metaObject()->className())));
        canvas->forceActiveFocus();
    } else {
        skip(QStringLiteral("UX-03 Shift tap while typing in a text field: no switch"),
             QStringLiteral("no editable text field visible in this layout"));
    }
    expandSections(false);
    // a dialog is open
    QMetaObject::invokeMethod(window_, "showSettings");
    const bool dlg = waitFor(
        [&] {
            QVariant r;
            QMetaObject::invokeMethod(window_, "dialogOpen", Q_RETURN_ARG(QVariant, r));
            return r.toBool();
        },
        3000);
    tapShift();
    check(QStringLiteral("UX-03 Shift tap with a dialog open: no switch"),
          dlg && target() == QLatin1String("outer"), state());
    QMetaObject::invokeMethod(window_, "closeDialogs");
    waitFor([] { return false; }, 600);
    canvas->forceActiveFocus();
    // switched off in Settings
    app_->setSetting(QStringLiteral("shiftSwitchesBoundary"), false);
    QCoreApplication::processEvents();
    tapShift();
    check(QStringLiteral("UX-03 Shift switching turned off: a tap does nothing"),
          target() == QLatin1String("outer"), state());
    app_->setSetting(QStringLiteral("shiftSwitchesBoundary"), true);
    canvas->setProperty("tool", QStringLiteral("outer"));

    // ---- rectangle: Shift-drag a corner keeps the rectangle about the opposite corner, one undo step
    const fk::RectD b = fk::boundsOf(rec()->outer);
    const fk::Quad rect = fk::rectQuad(b.x0, b.y0, b.x1, b.y1);
    app_->commitShape(sid, true, fk::Shape::fromQuad(rect));
    key(Qt::Key_Shift, Qt::ShiftModifier, true);
    drag(at(rect.p[2]), QPointF(40, 25), Qt::ShiftModifier);
    key(Qt::Key_Shift, Qt::NoModifier, false);
    const fk::Quad r1 = rec()->outer.quad;
    check(QStringLiteral("UX-03 Shift-drag does not switch the boundary"), target() == QLatin1String("outer"),
          state());
    check(QStringLiteral(
              "UX-03 rectangle, Shift-drag corner: right angles, same proportions, opposite corner fixed"),
          rightAngleError(r1) < 1e-9 && std::abs(sideRatio(r1) / sideRatio(rect) - 1) < 1e-9 &&
              r1.p[0] == rect.p[0] && std::abs(fk::frameAngle(r1)) < 1e-9 &&
              fk::norm(r1.p[2] - rect.p[2]) > 1,
          quadText(r1));
    app_->undo();
    const bool undone = rec()->outer.quad == rect;
    app_->redo();
    check(QStringLiteral("UX-03 rectangle: one drag = one undo step; redo"),
          undone && rec()->outer.quad == r1);

    // ---- tilted rectangle: rotation kept
    const auto sides = fk::quadSideLengths(rect);
    const double tilt = 3.0 * M_PI / 180;
    const fk::Quad tilted = tiltedRect(fk::centroid(rec()->outer), sides[0] * 0.9, sides[1] * 0.9, tilt);
    app_->commitShape(sid, true, fk::Shape::fromQuad(tilted));
    key(Qt::Key_Shift, Qt::ShiftModifier, true);
    drag(at(tilted.p[1]), QPointF(-30, 20), Qt::ShiftModifier);
    key(Qt::Key_Shift, Qt::NoModifier, false);
    const fk::Quad t1 = rec()->outer.quad;
    check(QStringLiteral(
              "UX-03 tilted rectangle, Shift-drag corner: rotation, right angles and proportions kept"),
          rightAngleError(t1) < 1e-9 && std::abs(sideRatio(t1) / sideRatio(tilted) - 1) < 1e-9 &&
              std::abs(fk::frameAngle(t1) - fk::frameAngle(tilted)) < 1e-9 && t1.p[3] == tilted.p[3] &&
              fk::norm(t1.p[1] - tilted.p[1]) > 1,
          quadText(t1));
    app_->undo();
    const bool tUndone = rec()->outer.quad == tilted;
    app_->redo();
    check(QStringLiteral("UX-03 tilted rectangle: undo / redo"), tUndone && rec()->outer.quad == t1);
    // free corner editing is kept: without Shift only the dragged corner moves
    drag(at(t1.p[0]), QPointF(15, 10), Qt::NoModifier);
    const fk::Quad t2 = rec()->outer.quad;
    check(QStringLiteral("UX-03 drag without Shift: free corner (the other three unchanged)"),
          t2.p[1] == t1.p[1] && t2.p[2] == t1.p[2] && t2.p[3] == t1.p[3] && fk::norm(t2.p[0] - t1.p[0]) > 1);
    // Shift released during the drag: free from that moment, still no switch
    key(Qt::Key_Shift, Qt::ShiftModifier, true);
    const QPointF c3 = at(t2.p[3]);
    mouse(canvas, c3, QEvent::MouseButtonPress, Qt::ShiftModifier);
    mouse(canvas, c3 + QPointF(10, 5), QEvent::MouseMove, Qt::ShiftModifier);
    key(Qt::Key_Shift, Qt::NoModifier, false);
    mouse(canvas, c3 + QPointF(20, 10), QEvent::MouseMove, Qt::NoModifier);
    mouse(canvas, c3 + QPointF(20, 10), QEvent::MouseButtonRelease, Qt::NoModifier);
    const fk::Quad t3 = rec()->outer.quad;
    check(QStringLiteral("UX-03 Shift released mid-drag: free corner from then on, no switch"),
          t3.p[0] == t2.p[0] && t3.p[1] == t2.p[1] && t3.p[2] == t2.p[2] && fk::norm(t3.p[3] - t2.p[3]) > 1 &&
              target() == QLatin1String("outer"),
          state());
    // Shift+→ with the handle selected nudges it by 10 px (not the next scan, not a switch)
    key(Qt::Key_Shift, Qt::ShiftModifier, true);
    key(Qt::Key_Right, Qt::ShiftModifier, true);
    key(Qt::Key_Right, Qt::ShiftModifier, false);
    key(Qt::Key_Shift, Qt::NoModifier, false);
    const fk::Quad t4 = rec()->outer.quad;
    check(QStringLiteral("UX-03 Shift+→ on a selected corner: 10 px nudge, no switch"),
          std::abs(t4.p[3].x - t3.p[3].x - 10) < 1e-9 && t4.p[3].y == t3.p[3].y && t4.p[0] == t3.p[0] &&
              target() == QLatin1String("outer"),
          QStringLiteral("moved %1, %2 · ").arg(t4.p[3].x - t3.p[3].x).arg(t4.p[3].y - t3.p[3].y) + state());
    // Shift pressed only during the drag: the constraint applies at once; releasing Shift afterwards is no
    // tap
    const QPointF c2 = at(t4.p[2]);
    mouse(canvas, c2, QEvent::MouseButtonPress, Qt::NoModifier);
    mouse(canvas, c2 + QPointF(10, 6), QEvent::MouseMove, Qt::NoModifier);
    key(Qt::Key_Shift, Qt::ShiftModifier, true);
    mouse(canvas, c2 + QPointF(30, 20), QEvent::MouseMove, Qt::ShiftModifier);
    mouse(canvas, c2 + QPointF(30, 20), QEvent::MouseButtonRelease, Qt::ShiftModifier);
    key(Qt::Key_Shift, Qt::NoModifier, false);
    const fk::Quad t5 = rec()->outer.quad;
    check(QStringLiteral(
              "UX-03 Shift pressed during a drag: rectangle kept; releasing it after the drag: no switch"),
          rightAngleError(t5) < 1e-9 && t5.p[0] == t4.p[0] && target() == QLatin1String("outer"),
          quadText(t5) + QStringLiteral(" · ") + state());
    // the window loses focus mid-drag: the drag is dropped, nothing changes
    mouse(canvas, at(t5.p[2]), QEvent::MouseButtonPress, Qt::NoModifier);
    mouse(canvas, at(t5.p[2]) + QPointF(25, 15), QEvent::MouseMove, Qt::NoModifier);
    {
        QFocusEvent out(QEvent::FocusOut, Qt::ActiveWindowFocusReason);
        QCoreApplication::sendEvent(window_, &out);
    }
    mouse(canvas, at(t5.p[2]) + QPointF(25, 15), QEvent::MouseButtonRelease, Qt::NoModifier);
    {
        QFocusEvent in(QEvent::FocusIn, Qt::ActiveWindowFocusReason);
        QCoreApplication::sendEvent(window_, &in);
    }
    canvas->forceActiveFocus();
    app_->undo();
    const bool lastStepWasTheDrag = rec()->outer.quad == t4;
    app_->redo();
    check(QStringLiteral("UX-03 focus lost mid-drag: the drag is dropped (no change, no undo step)"),
          rec()->outer.quad == t5 && lastStepWasTheDrag);
    // A-Q-M3: Esc mid-drag cancels the drag (the window's Escape shortcut took the key and the drag went on)
    {
        const QPointF from = at(t5.p[2]);
        mouse(canvas, from, QEvent::MouseButtonPress, Qt::NoModifier);
        mouse(canvas, from + QPointF(25, 15), QEvent::MouseMove, Qt::NoModifier);
        key(Qt::Key_Escape, Qt::NoModifier, true);
        key(Qt::Key_Escape, Qt::NoModifier, false);
        mouse(canvas, from + QPointF(25, 15), QEvent::MouseButtonRelease, Qt::NoModifier);
        const fk::Quad afterEsc = rec()->outer.quad;
        app_->undo();
        const bool stepWasTheEarlierDrag = rec()->outer.quad == t4;
        app_->redo();
        check(QStringLiteral("A-Q-M3 Esc during a boundary drag cancels it (no change, no undo step)"),
              afterEsc == t5 && rec()->outer.quad == t5 && stepWasTheEarlierDrag,
              quadText(afterEsc) + QStringLiteral(" · ") + state() +
                  QStringLiteral(" · window active %1, editing keys %2")
                      .arg(window_->isActive())
                      .arg(window_->property("editKeys").toBool()));
    }

    // ---- circle: switched with the tool button, stays round whatever is dragged or nudged
    app_->setInnerKind(itemId, QStringLiteral("ellipse"));
    const fk::Ellipse e0 = rec()->inner.ellipse;
    const bool toolBtn = click(findItem(QStringLiteral("toolInner")));
    check(QStringLiteral("UX-03 tool button (mouse): Edit Inner"),
          toolBtn && target() == QLatin1String("inner") && rec()->inner.kind == fk::ShapeKind::ellipse &&
              fk::isCircle(e0),
          state());
    auto circleText = [&] {
        const fk::Ellipse& e = rec()->inner.ellipse;
        return QStringLiteral("rx %1, ry %2, centre %3, %4")
            .arg(e.rx, 0, 'f', 4)
            .arg(e.ry, 0, 'f', 4)
            .arg(e.c.x)
            .arg(e.c.y);
    };
    canvas->forceActiveFocus();
    drag(at(fk::ellipseHandle(e0, true)), QPointF(30, 45), Qt::NoModifier);
    const fk::Ellipse e1 = rec()->inner.ellipse;
    check(QStringLiteral("UX-03 circle: radius drag (diagonal pointer) keeps rx = ry, centre fixed"),
          e1.rx == e1.ry && e1.rx != e0.rx && e1.c == e0.c, circleText());
    key(Qt::Key_Shift, Qt::ShiftModifier, true);
    drag(at(fk::ellipseHandle(e1, false)), QPointF(-20, 10), Qt::ShiftModifier);
    key(Qt::Key_Shift, Qt::NoModifier, false);
    const fk::Ellipse e2 = rec()->inner.ellipse;
    check(QStringLiteral("UX-03 circle: Shift-drag keeps rx = ry, no switch"),
          e2.rx == e2.ry && e2.rx != e1.rx && target() == QLatin1String("inner"), circleText());
    key(Qt::Key_Up, Qt::NoModifier, true);
    key(Qt::Key_Up, Qt::NoModifier, false);
    key(Qt::Key_Right, Qt::NoModifier, true); // across the ry axis: nothing changes
    key(Qt::Key_Right, Qt::NoModifier, false);
    const fk::Ellipse e3 = rec()->inner.ellipse;
    check(QStringLiteral("UX-03 circle: arrow nudges keep rx = ry"),
          e3.rx == e3.ry && std::abs(e3.rx - (e2.rx - 1)) < 1e-9, circleText());
    app_->undo(); // the Up nudge (the Right nudge changed nothing and made no step)
    const bool cu1 = rec()->inner.ellipse == e2;
    app_->undo();
    const bool cu2 = rec()->inner.ellipse == e1;
    app_->redo();
    app_->redo();
    check(QStringLiteral("UX-03 circle: undo / redo step by step, always round"),
          cu1 && cu2 && rec()->inner.ellipse == e3 && fk::isCircle(rec()->inner.ellipse), circleText());
    key(Qt::Key_Shift, Qt::ShiftModifier, true);
    drag(at(e3.c), QPointF(30, 8), Qt::ShiftModifier);
    key(Qt::Key_Shift, Qt::NoModifier, false);
    const fk::Ellipse e4 = rec()->inner.ellipse;
    check(QStringLiteral("UX-03 Shift-drag of the centre moves along one axis"),
          e4.c.y == e3.c.y && e4.c.x > e3.c.x && e4.rx == e3.rx && e4.ry == e3.ry, circleText());

    // ---- the menu does the same (Windows/Linux in-window menu bar; the macOS menu bar is native)
    if (window_->property("isMac").toBool()) {
        skip(QStringLiteral("UX-03 menu: Print ▸ Switch Outer ↔ Inner (mouse)"),
             QStringLiteral("native macOS menu bar: not reachable offscreen"));
    } else {
        QQuickItem* printMenu = findItemIf([](QQuickItem* it) {
            QObject* m = it->property("menu").value<QObject*>();
            return m && m->objectName() == QLatin1String("menuPrint");
        });
        click(printMenu);
        waitFor(
            [&] {
                QQuickItem* i = findItem(QStringLiteral("menuSwitchBoundary"));
                return i && i->isVisible();
            },
            2000);
        QQuickItem* item = findItem(QStringLiteral("menuSwitchBoundary"));
        const bool clicked = item && item->isVisible() && click(item);
        waitFor([] { return false; }, 300);
        check(QStringLiteral("UX-03 menu: Print ▸ Switch Outer ↔ Inner (mouse)"),
              clicked && target() == QLatin1String("outer"), state());
    }

    // ---- saved and reopened: the same geometry; the export uses it
    const fk::Shape outerSaved = rec()->outer, innerSaved = rec()->inner;
    const QString proj = QDir(d).filePath(QStringLiteral("shapes.fkproj"));
    const bool saved = app_->saveProjectAs(proj);
    app_->newProject();
    const bool opened = app_->openProject(QUrl::fromLocalFile(proj));
    app_->waitIdle(300000);
    const fk::ItemRecord* back = rec();
    check(QStringLiteral("UX-03 saved and reopened: outer and round inner unchanged, still a circle"),
          saved && opened && back && back->outer == outerSaved && back->inner == innerSaved &&
              back->inner.ellipse.rx == back->inner.ellipse.ry);
    if (back) {
        const QString exportDir = app_->settings().value("exportFolder").toString();
        const QStringList before = filesMatching(exportDir, QStringLiteral("*_EDIT_v*.tif"));
        app_->setSetting(QStringLiteral("geometryMode"), QStringLiteral("crop"));
        app_->exportImageAreas({itemId}, false);
        app_->waitIdle(300000);
        QStringList after = filesMatching(exportDir, QStringLiteral("*_EDIT_v*.tif"));
        for (const auto& f : before)
            after.removeAll(f);
        fk::ImageInfo info;
        bool read = false;
        if (after.size() == 1) {
            auto img = fk::readImageFile(toPath(after.first()), &info);
            read = static_cast<bool>(img);
        }
        const fk::RectI want = fk::boundingRect(back->inner, scanSize);
        check(
            QStringLiteral("UX-03 the export uses the edited circle (pixel crop = its bounding box)"),
            read && info.width == want.w && info.height == want.h,
            QStringLiteral("%1×%2, expected %3×%4").arg(info.width).arg(info.height).arg(want.w).arg(want.h));
    }
    snapshot(QStringLiteral("U013-shapes"));
    app_->setSetting(QStringLiteral("shiftSwitchesBoundary"), shiftDefault);
    app_->newProject();
}

void SelfTest::runScanRotation() {
    QMetaObject::invokeMethod(window_, "closeDialogs");
    waitFor([] { return false; }, 600);
    const QString d = QDir(dir_).filePath(QStringLiteral("rotation"));
    QDir(d).removeRecursively();
    QDir().mkpath(d);
    const QVariantMap saved = app_->settings();
    const QString exportDir = QDir(d).filePath(QStringLiteral("export"));
    app_->setSetting(QStringLiteral("exportFolder"), exportDir);
    app_->setSetting(QStringLiteral("exportFormat"), QStringLiteral("tif"));
    app_->setSetting(QStringLiteral("geometryMode"), QStringLiteral("crop"));
    app_->setSetting(QStringLiteral("finalMode"), QStringLiteral("real"));
    app_->setSetting(QStringLiteral("finalFormat"), QStringLiteral("tif"));
    app_->setSetting(QStringLiteral("autoCount"), true);
    auto restoreSettings = [&] {
        for (const char* k : {"exportFolder", "exportFormat", "geometryMode", "finalMode", "finalFormat",
                              "autoCount", "applyUpright"})
            app_->setSetting(QString::fromLatin1(k), saved.value(QString::fromLatin1(k)));
    };

    // the test scan: the first print of this scan four times, turned 0°, 90°, 180°, 270°
    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    fk::Shape first;
    if (!app_->project().scans.empty() && !app_->project().scans.front().items.empty())
        first = app_->project().scans.front().items.front().outer;
    const QString four = QDir(d).filePath(QStringLiteral("four-orientations.tif"));
    const bool made = !app_->project().scans.empty() && writeFourOrientations(scan_, first, four);
    check(QStringLiteral("UX-04 setup: a scan with four prints turned 0/90/180/270°"), made);
    if (!made) {
        restoreSettings();
        return;
    }
    const auto sourceSha = fk::sha256File(toPath(four));
    app_->newProject();
    app_->importScans({four});
    app_->waitIdle(300000);
    QCoreApplication::processEvents();
    const QString scanId = app_->currentScanId();
    auto scan = [&]() -> const fk::ScanRecord* {
        for (const auto& sc : app_->project().scans)
            if (toQ(sc.scanId) == scanId) return &sc;
        return nullptr;
    };
    auto shapes = [&] {
        std::vector<std::pair<fk::Shape, fk::Shape>> v;
        if (const auto* sc = scan())
            for (const auto& it : sc->items)
                v.emplace_back(it.outer, it.inner);
        return v;
    };
    const auto start = shapes();
    std::set<int> uprights;
    QStringList each; // #126: which print got which direction (cells: 0° top left, 90° top right, 180° bottom
                      // left, 270° bottom right), with its film type and confidence
    if (const auto* sc = scan())
        for (const auto& it : sc->items) {
            uprights.insert(it.upright);
            const fk::RectI r = fk::boundingRect(it.outer);
            each << QStringLiteral("(%1,%2) %3 upright %4 conf %5")
                        .arg(r.x + r.w / 2)
                        .arg(r.y + r.h / 2)
                        .arg(QString::fromStdString(it.filmType))
                        .arg(it.upright)
                        .arg(it.confidence, 0, 'f', 2);
        }
    check(QStringLiteral("UX-04 four prints found, in four orientations"),
          start.size() == 4 && uprights.size() == 4,
          QStringLiteral("%1 prints, %2 different uprights: %3")
              .arg(start.size())
              .arg(uprights.size())
              .arg(each.join(QStringLiteral("; "))));
    if (start.size() != 4) {
        restoreSettings();
        return;
    }
    auto* canvas = qobject_cast<QQuickItem*>(findCanvas());
    canvas->setProperty("mode", QStringLiteral("scan"));
    canvas->setProperty("tool", QStringLiteral("select"));
    QMetaObject::invokeMethod(canvas, "fit");
    QCoreApplication::processEvents();
    const QString thumb0 = QStringLiteral("scan/") + scanId;
    const QImage t0 = app_->thumbnail(thumb0);
    const int64_t W = scan()->info.width, H = scan()->info.height;

    // where a scan point must appear on screen with the view turned k times, computed here independently of
    // the canvas: turn the scan, fit it with 16 px padding, centre it
    auto expected = [&](fk::Vec2 p, int k) {
        const double dw = (k & 1) ? static_cast<double>(H) : static_cast<double>(W);
        const double dh = (k & 1) ? static_cast<double>(W) : static_cast<double>(H);
        fk::Vec2 q = p;
        for (int i = 0; i < k; ++i) // one turn clockwise of a w×h image: (x, y) → (h − y, x)
            q = {((i & 1) ? static_cast<double>(W) : static_cast<double>(H)) - q.y, q.x};
        const double sc = std::min((canvas->width() - 32) / dw, (canvas->height() - 32) / dh);
        return QPointF(canvas->width() / 2 + (q.x - dw / 2) * sc, canvas->height() / 2 + (q.y - dh / 2) * sc);
    };
    // every print is where it must be: a click there selects exactly that print
    auto clickEach = [&](int k) {
        QStringList wrong;
        if (const auto* sc = scan())
            for (const auto& it : sc->items) {
                const QPointF at = expected(fk::centroid(it.inner), k);
                click(canvas, at);
                if (app_->currentItemId() != toQ(it.itemId))
                    wrong << QStringLiteral("%1 → %2").arg(toQ(it.label), app_->currentItemId());
            }
        return wrong;
    };
    const QStringList wrong0 = clickEach(0);
    check(QStringLiteral("UX-04 before turning: a click on each print selects it"), wrong0.isEmpty(),
          wrong0.join(QStringLiteral(", ")));
    QImage before; // after the clicks: the same print is current when the view comes back
    QMetaObject::invokeMethod(canvas, "grab", Q_RETURN_ARG(QImage, before));

    // turn clockwise with the left-rail button (mouse)
    const bool clicked = click(findItem(QStringLiteral("scanRotateRight")));
    QMetaObject::invokeMethod(canvas, "fit");
    QCoreApplication::processEvents();
    const QStringList wrong1 = clickEach(1);
    check(QStringLiteral(
              "UX-04 whole scan turned 90° (left-rail button): every print follows, count and boundaries "
              "unchanged"),
          clicked && scan()->rotation == 1 && shapes() == start && wrong1.isEmpty() &&
              app_->counts().value("prints").toInt() == 4,
          QStringLiteral("rotation %1°, wrong: %2")
              .arg(scan()->rotation * 90)
              .arg(wrong1.join(QStringLiteral(", "))));
    const QImage t1 = app_->thumbnail(thumb0);
    check(QStringLiteral("UX-04 the scan thumbnail turns with it (lossless)"),
          t0.width() != t0.height() && t1 == t0.transformed(QTransform().rotate(90)),
          QStringLiteral("%1×%2 → %3×%4").arg(t0.width()).arg(t0.height()).arg(t1.width()).arg(t1.height()));
    snapshot(QStringLiteral("U014-turned-90"));
    // turned and zoomed to 100 %: the full-resolution patch arrives for the turned view, the navigator shows
    // a part
    QMetaObject::invokeMethod(canvas, "zoomTo", Q_ARG(double, 100.0));
    const bool full =
        waitFor([&] { return canvas->property("badge").toString() == QLatin1String("Full"); }, 20000);
    const QRectF nav = canvas->property("navigatorView").toRectF();
    check(QStringLiteral("UX-04 turned view at 100 %: full resolution, navigator shows the visible part"),
          full && nav.width() < 0.999 && nav.height() < 0.999 && nav.width() > 0 && nav.height() > 0,
          QStringLiteral("badge %1, navigator %2 × %3")
              .arg(canvas->property("badge").toString())
              .arg(nav.width(), 0, 'f', 3)
              .arg(nav.height(), 0, 'f', 3));
    snapshot(QStringLiteral("U014-turned-100pct"));
    QMetaObject::invokeMethod(canvas, "fit");
    // three more quarter turns (menu on Windows/Linux, else the controller): back to the start, pixel for
    // pixel
    QQuickItem* printMenu = findItemIf([](QQuickItem* it) {
        QObject* m = it->property("menu").value<QObject*>();
        return m && m->objectName() == QLatin1String("menuPrint");
    });
    int viaMenu = 0;
    for (int i = 0; i < 3; ++i) {
        bool done = false;
        if (printMenu && !window_->property("isMac").toBool()) {
            click(printMenu);
            waitFor(
                [&] {
                    QQuickItem* m = findItem(QStringLiteral("menuRotateScanRight"));
                    return m && m->isVisible();
                },
                2000);
            QQuickItem* m = findItem(QStringLiteral("menuRotateScanRight"));
            const int r0 = scan()->rotation;
            if (m && m->isVisible() && click(m)) done = scan()->rotation == (r0 + 1) % 4;
            waitFor([] { return false; }, 300);
        }
        if (done)
            ++viaMenu;
        else
            app_->rotateScan(scanId, 1);
    }
    QMetaObject::invokeMethod(canvas, "fit");
    QCoreApplication::processEvents();
    QImage after4;
    QMetaObject::invokeMethod(canvas, "grab", Q_RETURN_ARG(QImage, after4));
    check(QStringLiteral("UX-04 four turns: back to the start (view pixel-identical, boundaries unchanged)"),
          scan()->rotation == 0 && shapes() == start && after4 == before,
          QStringLiteral("%1 of 3 turns through the Print menu").arg(viaMenu));

    // one undo restores the whole scan; it interleaves with a print's own edits
    app_->rotateScan(scanId, 1);
    canvas->forceActiveFocus();
    const bool mac = window_->property("isMac").toBool();
    if (mac) {
        app_->undo(); // macOS: Undo's shortcut belongs to the native menu bar, which offscreen does not have
    } else {
        key(Qt::Key_Z, Qt::ControlModifier, true);
        key(Qt::Key_Z, Qt::ControlModifier, false);
    }
    check(QStringLiteral("UX-04 one undo restores the whole scan"),
          scan()->rotation == 0 && shapes() == start,
          QStringLiteral("rotation %1° (%2)")
              .arg(scan()->rotation * 90)
              .arg(mac ? QStringLiteral("App.undo: native menu shortcut not available offscreen")
                       : QStringLiteral("Ctrl+Z")));
    const std::string firstId = scan()->items.front().itemId;
    app_->selectItem(toQ(firstId));
    fk::Shape moved = scan()->items.front().outer;
    for (auto& q : moved.quad.p)
        q = q + fk::Vec2{3, 0};
    app_->commitShape(firstId, true, moved);
    app_->rotateScan(scanId, -1);
    app_->undo();
    const bool u1 = scan()->rotation == 0 && scan()->items.front().outer == moved;
    app_->undo();
    const bool u2 = scan()->items.front().outer == start.front().first;
    app_->redo();
    app_->redo();
    check(QStringLiteral("UX-04 undo/redo interleave a print's edit and a whole-scan turn in order"),
          u1 && u2 && scan()->rotation == 3 && scan()->items.front().outer == moved);
    app_->undo();
    app_->undo();

    // exports before the turn, relinked after it: matched, and the final composite equals the full print bit
    // for bit
    app_->setSetting(QStringLiteral("applyUpright"), false);
    app_->exportImageAreas({});
    app_->waitIdle(300000);
    const QStringList edits = filesMatching(exportDir, QStringLiteral("*_EDIT_v001.tif"));
    app_->rotateScan(scanId, 1);
    QVariantList rows;
    auto c = connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
    QVariantList urls;
    for (const auto& e : edits)
        urls << e;
    app_->relinkFiles(urls);
    app_->waitIdle(300000);
    disconnect(c);
    int matched = 0;
    for (const auto& r : rows)
        if (r.toMap().value("decision").toString() == QLatin1String("unique") &&
            r.toMap().value("accept").toBool())
            ++matched;
    app_->applyRelink(rows);
    QMetaObject::invokeMethod(window_, "closeDialogs");
    app_->exportFinal({}, {});
    app_->waitIdle(300000);
    app_->exportFullPrints({});
    app_->waitIdle(300000);
    const QStringList finals = filesMatching(exportDir, QStringLiteral("*_FINAL_v001.tif"));
    const QStringList fulls = filesMatching(exportDir, QStringLiteral("*_FULL_v001.tif"));
    bool exact = edits.size() == 4 && finals.size() == 4 && fulls.size() == 4;
    QString why;
    for (int i = 0; exact && i < finals.size(); ++i)
        exact = samePixels(finals[i], fulls[i], why);
    check(QStringLiteral(
              "UX-04 exported before the turn, relinked after it: 4/4 matched, final = full print bit for "
              "bit"),
          matched == 4 && exact,
          QStringLiteral("edits %1, matched %2, finals %3, fulls %4 %5")
              .arg(edits.size())
              .arg(matched)
              .arg(finals.size())
              .arg(fulls.size())
              .arg(why));
    // the other canvas views follow the turn too (visual evidence; the checks above are the measurements)
    canvas->setProperty("mode", QStringLiteral("composite"));
    waitFor([&] { return !app_->compositePreview(app_->currentItemId().toStdString()).isNull(); }, 60000);
    canvas->setProperty("compare", true);
    snapshot(QStringLiteral("U014-composite-turned-90"));
    canvas->setProperty("compare", false);
    checkPrintViews(canvas);
    canvas->setProperty("mode", QStringLiteral("image"));
    snapshot(QStringLiteral("U014-image-turned-90"));
    canvas->setProperty("mode", QStringLiteral("scan"));
    // uprights off: a new export looks like the turned canvas — the old one turned 90°, pixel for pixel
    app_->exportImageAreas({});
    app_->waitIdle(300000);
    const QStringList edits2 = filesMatching(exportDir, QStringLiteral("*_EDIT_v002.tif"));
    bool turned = edits2.size() == 4;
    for (int i = 0; turned && i < 4; ++i)
        turned = sameTurned(edits[i], edits2[i], 1, why);
    check(QStringLiteral("UX-04 uprights off: exports follow the turned view (lossless quarter turn)"),
          turned, why);
    // uprights on: the turn is never added to a print's own upright
    app_->setSetting(QStringLiteral("applyUpright"), true);
    app_->exportImageAreas({});
    app_->waitIdle(300000);
    app_->rotateScan(scanId, -1);
    app_->exportImageAreas({});
    app_->waitIdle(300000);
    const QStringList up3 = filesMatching(exportDir, QStringLiteral("*_EDIT_v003.tif"));
    const QStringList up4 = filesMatching(exportDir, QStringLiteral("*_EDIT_v004.tif"));
    bool same = up3.size() == 4 && up4.size() == 4;
    for (int i = 0; same && i < 4; ++i)
        same = samePixels(up3[i], up4[i], why);
    check(QStringLiteral(
              "UX-04 uprights on: the same export whether the scan is turned or not (never doubled)"),
          same, why);

    // saved and reopened; the scan file itself never changed
    app_->rotateScan(scanId, -1); // 270°
    const QString proj = QDir(d).filePath(QStringLiteral("rotation.fkproj"));
    const bool savedOk = app_->saveProjectAs(proj);
    app_->newProject();
    const bool opened = app_->openProject(QUrl::fromLocalFile(proj));
    app_->waitIdle(300000);
    QCoreApplication::processEvents();
    check(QStringLiteral("UX-04 saved and reopened: the turn, the prints and their boundaries are kept"),
          savedOk && opened && scan() && scan()->rotation == 3 && shapes() == start);
    const auto shaAfter = fk::sha256File(toPath(four));
    check(QStringLiteral("UX-04 the scan file is unchanged (SHA-256)"),
          sourceSha && shaAfter && *sourceSha == *shaAfter,
          sourceSha ? QString::fromStdString(sourceSha->substr(0, 16)) : QString());
    snapshot(QStringLiteral("U014-reopened-270"));
    restoreSettings();
    app_->newProject();
}

void SelfTest::runMaskDefaults() {
    QMetaObject::invokeMethod(window_, "closeDialogs");
    waitFor([] { return false; }, 600);
    const QString d = QDir(dir_).filePath(QStringLiteral("mask"));
    QDir(d).removeRecursively();
    QDir().mkpath(d);
    const QVariantMap saved = app_->settings();
    const QString exportDir = QDir(d).filePath(QStringLiteral("export"));
    for (const auto& [k, v] : std::vector<std::pair<QString, QVariant>>{{"exportFolder", exportDir},
                                                                        {"exportFormat", "tif"},
                                                                        {"geometryMode", "crop"},
                                                                        {"finalMode", "real"},
                                                                        {"finalFormat", "tif"},
                                                                        {"applyUpright", false},
                                                                        {"rightTab", 2}})
        app_->setSetting(k, v);
    auto restoreSettings = [&] {
        for (const char* k : {"exportFolder", "exportFormat", "geometryMode", "finalMode", "finalFormat",
                              "applyUpright", "rightTab", "newPrintMask"})
            app_->setSetting(QString::fromLatin1(k), saved.value(QString::fromLatin1(k)));
    };
    check(QStringLiteral("UX-08 new prints get the natural blend by default"),
          saved.value("newPrintMask").toString() == QLatin1String("feather"),
          saved.value("newPrintMask").toString());
    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    QCoreApplication::processEvents();
    std::vector<std::string> ids;
    double dpi = 0;
    bool reliable = false;
    if (!app_->project().scans.empty()) {
        const auto& sc = app_->project().scans.front();
        for (const auto& it : sc.items)
            ids.push_back(it.itemId);
        dpi = sc.dpiUsed > 0 ? sc.dpiUsed : sc.info.dpiX;
        reliable =
            dpi > 0 && std::find(sc.warnings.begin(), sc.warnings.end(), "dpi_unknown") == sc.warnings.end();
    }
    check(QStringLiteral("UX-08 setup: prints to composite"), !ids.empty(), QString::number(ids.size()));
    if (ids.empty()) {
        restoreSettings();
        return;
    }
    auto rec = [&](const std::string& id) -> const fk::ItemRecord* { return app_->item(id); };
    auto maskOf = [&](const std::string& id) {
        app_->selectItem(toQ(id));
        QCoreApplication::processEvents();
        return app_->currentItem().value("mask").toMap();
    };
    auto maskText = [](const QVariantMap& m) {
        return QStringLiteral("%1 %2 %3 (= %4 px), own %5")
            .arg(m.value("mode").toString())
            .arg(m.value("width").toDouble())
            .arg(m.value("unit").toString())
            .arg(m.value("px").toDouble(), 0, 'f', 3)
            .arg(m.value("own").toBool());
    };
    const fk::MaskChoice natural = fk::naturalBlend(fk::MaskMode::feather, reliable);
    bool allNatural = true;
    for (const auto& id : ids)
        allNatural = allNatural && rec(id)->composite.maskSet && rec(id)->composite.mask == natural;
    const QVariantMap m0 = maskOf(ids.front());
    check(QStringLiteral("UX-08 every new print: feather %1 %2, converted with the scan's DPI")
              .arg(natural.width)
              .arg(natural.mm ? QStringLiteral("mm") : QStringLiteral("px")),
          allNatural && std::abs(m0.value("px").toDouble() -
                                 (natural.mm ? natural.width * dpi / 25.4 : natural.width)) < 1e-9,
          maskText(m0) + QStringLiteral(" at %1 dpi").arg(dpi));
    QQuickItem* combo = findItem(QStringLiteral("maskModeCombo"));
    QQuickItem* field = findItem(QStringLiteral("maskWidthField"));
    check(QStringLiteral("UX-08 the right rail shows the print's mask"),
          combo && field && combo->isVisible() && field->isVisible() &&
              combo->property("value").toString() == QLatin1String("feather") &&
              std::abs(field->property("value").toDouble() - natural.width) < 1e-9,
          combo && field ? QStringLiteral("%1 / %2").arg(combo->property("value").toString(),
                                                         field->property("text").toString())
                         : QStringLiteral("controls not found"));
    // the width typed into the field (real key events), then undone
    if (field && field->isVisible()) {
        doubleClick(field); // UX-09: keyboard input opens with a double-click (the text is selected)
        const QString typed = natural.mm ? QStringLiteral("0.06") : QStringLiteral("2.5");
        for (const QChar c : typed) {
            const int k = c == QLatin1Char('.') ? Qt::Key_Period : Qt::Key_0 + (c.unicode() - '0');
            key(k, Qt::NoModifier, true, QString(c));
            key(k, Qt::NoModifier, false, QString(c));
        }
        key(Qt::Key_Return, Qt::NoModifier, true);
        key(Qt::Key_Return, Qt::NoModifier, false);
        const fk::MaskChoice afterTyping = rec(ids.front())->composite.mask;
        app_->undo();
        check(QStringLiteral("UX-08 width typed in the right rail is saved with the print; undo restores it"),
              afterTyping.mode == fk::MaskMode::feather &&
                  std::abs(afterTyping.width - typed.toDouble()) < 1e-9 &&
                  rec(ids.front())->composite.mask == natural,
              QStringLiteral("typed %1 → %2").arg(typed).arg(afterTyping.width));
    }
    // explicit batch: two prints selected, the current one's mask applied with the button (mouse)
    if (ids.size() >= 2) {
        app_->selectItem(toQ(ids[0]));
        app_->selectItem(toQ(ids[1]), true);
        QCoreApplication::processEvents();
        app_->setItemMaskMode(app_->currentItemId(), QStringLiteral("preserve_edge"));
        const std::string cur = toStd(app_->currentItemId());
        const std::string other = cur == ids[0] ? ids[1] : ids[0];
        const bool before = rec(other)->composite.mask == natural;
        const bool clicked = click(findItem(QStringLiteral("maskApplyButton")));
        const bool appliedToOther =
            rec(other)->composite.mask == fk::naturalBlend(fk::MaskMode::preserve_edge, reliable);
        const bool restUnchanged = ids.size() < 3 || rec(ids[2])->composite.mask == natural;
        check(QStringLiteral("UX-08 applied to the selected prints only, with the button (mouse)"),
              before && clicked && appliedToOther && restUnchanged);
    } else {
        skip(QStringLiteral("UX-08 applied to the selected prints only, with the button (mouse)"),
             QStringLiteral("one print on this scan"));
    }

    // preview and final output use the same mask; graded files: a normal grade and a strong one
    app_->selectItem(toQ(ids.front()));
    app_->exportImageAreas({});
    app_->waitIdle(300000);
    const QStringList edits = filesMatching(exportDir, QStringLiteral("*_EDIT_v001.tif"));
    // edits are named by label: P01 is ids[0], … (labels follow the detection order)
    const bool graded =
        edits.size() == ids.size() && rewriteGraded(edits[0], edits[0], {1.03, 1.03, 1.03}) &&
        (ids.size() < 2 || rewriteGraded(edits.back(), edits.back(), {1.2, 1.0, 0.7}, {0.12, 0, 0}));
    QVariantList rows;
    auto c = connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
    QVariantList urls;
    for (const auto& e : edits)
        urls << e;
    app_->relinkFiles(urls);
    app_->waitIdle(300000);
    disconnect(c);
    app_->applyRelink(rows);
    QMetaObject::invokeMethod(window_, "closeDialogs");
    waitFor([] { return false; }, 600);
    auto previewOf = [&](const std::string& id) {
        app_->selectItem(toQ(id));
        app_->requestCompositePreview(toQ(id));
        app_->waitIdle(120000);
        QCoreApplication::processEvents();
        return app_->currentItem().value("mask").toMap();
    };
    const QVariantMap normal = previewOf(ids.front());
    app_->exportFinal({toQ(ids.front())}, {});
    app_->waitIdle(300000);
    const auto used = app_->masksUsed(ids.front());
    const fk::MaskParams want = fk::resolveMask(rec(ids.front())->composite.mask, dpi);
    auto same = [](const fk::MaskParams& a, const fk::MaskParams& b) {
        return a.mode == b.mode && a.featherPx == b.featherPx && a.preserveEdgePx == b.preserveEdgePx;
    };
    check(QStringLiteral("UX-08 the composite preview and the final output use the print's mask"),
          graded && same(used.first, want) && same(used.second, want) &&
              !filesMatching(exportDir, QStringLiteral("*_FINAL_v001.tif")).isEmpty(),
          QStringLiteral("preview %1/%2 px, final %3/%4 px, print %5/%6 px")
              .arg(used.first.featherPx)
              .arg(used.first.preserveEdgePx)
              .arg(used.second.featherPx)
              .arg(used.second.preserveEdgePx)
              .arg(want.featherPx)
              .arg(want.preserveEdgePx));
    check(QStringLiteral("UX-08 a normal grade (+3 %) is not flagged at the edge"),
          normal.value("strongEdgeChange").toBool() == false && normal.value("edgeChange").toDouble() > 0,
          QStringLiteral("edge change ΔE00 %1").arg(normal.value("edgeChange").toDouble(), 0, 'f', 2));
    if (ids.size() >= 2) {
        const QVariantMap strong = previewOf(ids.back());
        QQuickItem* hint = findItem(QStringLiteral("strongEdgeHint"));
        check(QStringLiteral("UX-08 a strong colour change at the edge asks for a check (right rail)"),
              strong.value("strongEdgeChange").toBool() && hint && hint->isVisible(),
              QStringLiteral("edge change ΔE00 %1").arg(strong.value("edgeChange").toDouble(), 0, 'f', 2));
    } else {
        skip(QStringLiteral("UX-08 a strong colour change at the edge asks for a check (right rail)"),
             QStringLiteral("one print on this scan (its graded file carries the normal grade)"));
    }
    snapshot(QStringLiteral("U015-mask"));

    // saved and reopened: each print keeps its own mask
    std::map<std::string, fk::MaskChoice> masks;
    for (const auto& id : ids)
        masks[id] = rec(id)->composite.mask;
    const QString proj = QDir(d).filePath(QStringLiteral("mask.fkproj"));
    const bool savedOk = app_->saveProjectAs(proj);
    app_->newProject();
    const bool opened = app_->openProject(QUrl::fromLocalFile(proj));
    app_->waitIdle(300000);
    bool kept = savedOk && opened;
    for (const auto& id : ids)
        kept = kept && rec(id) && rec(id)->composite.maskSet && rec(id)->composite.mask == masks[id];
    check(QStringLiteral("UX-08 saved and reopened: every print keeps its own mask"), kept);
    // a project from before 0.7.0-alpha.5 (no per-print mask): its prints keep the project's setting
    {
        QFile f(proj);
        f.open(QIODevice::ReadOnly);
        QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        f.close();
        QJsonObject root = doc.object();
        QJsonArray scans = root.value("scans").toArray();
        for (int i = 0; i < scans.size(); ++i) {
            QJsonObject sc = scans[i].toObject();
            QJsonArray items = sc.value("items").toArray();
            for (int j = 0; j < items.size(); ++j) {
                QJsonObject it = items[j].toObject();
                QJsonObject comp = it.value("composite").toObject();
                comp.remove(QStringLiteral("mask"));
                it.insert(QStringLiteral("composite"), comp);
                items[j] = it;
            }
            sc.insert(QStringLiteral("items"), items);
            scans[i] = sc;
        }
        root.insert(QStringLiteral("scans"), scans);
        const QString old = QDir(d).filePath(QStringLiteral("before-0.7.0-alpha.5.fkproj"));
        QFile o(old);
        o.open(QIODevice::WriteOnly);
        o.write(QJsonDocument(root).toJson());
        o.close();
        app_->newProject();
        app_->openProject(QUrl::fromLocalFile(old));
        app_->waitIdle(300000);
        const QVariantMap m = maskOf(ids.front());
        check(QStringLiteral("UX-08 older projects: prints keep compositing with the project's setting"),
              rec(ids.front()) && !rec(ids.front())->composite.maskSet && !m.value("own").toBool() &&
                  m.value("unit").toString() == QLatin1String("px") &&
                  m.value("mode").toString() == app_->settings().value("maskMode").toString(),
              maskText(m));
    }
    restoreSettings();
    app_->newProject();
}

void SelfTest::runScrubFields() {
    QMetaObject::invokeMethod(window_, "closeDialogs");
    waitFor([] { return false; }, 600);
    const QString d = QDir(dir_).filePath(QStringLiteral("scrub"));
    QDir(d).removeRecursively();
    QDir().mkpath(d);
    const QVariantMap saved = app_->settings();
    const QString exportDir = QDir(d).filePath(QStringLiteral("export"));
    for (const auto& [k, v] : std::vector<std::pair<QString, QVariant>>{
             {"exportFolder", exportDir}, {"exportFormat", "tif"}, {"geometryMode", "crop"}, {"rightTab", 2}})
        app_->setSetting(k, v);
    auto restoreSettings = [&] {
        for (const char* k : {"exportFolder", "exportFormat", "geometryMode", "rightTab"})
            app_->setSetting(QString::fromLatin1(k), saved.value(QString::fromLatin1(k)));
    };
    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    QCoreApplication::processEvents();
    const QString id = app_->currentItemId();
    const fk::ItemRecord* it0 = app_->item(toStd(id));
    QQuickItem* field = findItem(QStringLiteral("maskWidthField"));
    check(QStringLiteral("UX-09 setup: the mask width field of a print"),
          it0 && field && field->isVisible() && it0->composite.mask.mode == fk::MaskMode::feather);
    if (!it0 || !field || !field->isVisible()) {
        restoreSettings();
        return;
    }
    const fk::MaskChoice start = it0->composite.mask;
    const bool mm = start.mm;
    const double step = field->property("step").toDouble(), upper = field->property("to").toDouble();
    auto width = [&] { return app_->item(toStd(id))->composite.mask.width; };
    auto near = [](double a, double b) { return std::abs(a - b) < 1e-9; };
    auto expected = [&](double from, double dxPx) { // 2 logical px per step, clamped to the field's range
        return std::clamp(from + std::round(dxPx / 2.0) * step, 0.0, upper);
    };
    const QPointF c(field->width() / 2, field->height() / 2);
    // a drag in `n` moves of `dx/n` px, optionally waiting between moves (a realistic speed)
    auto scrubBy = [&](double dx, int n, int waitMs, bool release = true) {
        mouse(field, c, QEvent::MouseButtonPress);
        for (int k = 1; k <= n; ++k) {
            mouse(field, c + QPointF(dx * k / n, 0), QEvent::MouseMove);
            if (waitMs > 0) waitFor([] { return false; }, waitMs);
        }
        if (release) mouse(field, c + QPointF(dx, 0), QEvent::MouseButtonRelease);
        QCoreApplication::processEvents();
    };
    // 1. drag right over about 0.25 s (live updates happen): the value follows, one undo step for the whole
    // drag
    scrubBy(60, 12, 20);
    const double w1 = width();
    app_->undo();
    const double undone = width();
    const bool moreSteps = app_->canUndo(); // a fresh print: the drag must be its only step
    app_->redo();
    check(QStringLiteral("UX-09 drag right (mouse): the value follows, one undo step for the whole drag"),
          near(w1, expected(start.width, 60)) && near(undone, start.width) && !moreSteps && near(width(), w1),
          QStringLiteral("%1 → %2 %3, undo → %4").arg(start.width).arg(w1).arg(mm ? "mm" : "px").arg(undone));
    // 2. a click is not a drag: the value is unchanged; W-5 (#75): it opens keyboard input with the value
    // selected (typing replaces it); Esc leaves it with the value unchanged
    mouse(field, c, QEvent::MouseButtonPress);
    mouse(field, c, QEvent::MouseButtonRelease);
    const bool clickTypes = !field->property("readOnly").toBool() &&
                            field->property("selectedText").toString() == field->property("text").toString();
    key(Qt::Key_Escape, Qt::NoModifier, true);
    key(Qt::Key_Escape, Qt::NoModifier, false);
    check(QStringLiteral(
              "UX-09 a click changes nothing; it opens keyboard input with the value selected (W-5), Esc "
              "leaves it"),
          near(width(), w1) && clickTypes && field->property("readOnly").toBool());
    // A-Q-M4: the field left focused after Esc is read-only: the single-key shortcuts still work (2 = Full
    // Print)
    {
        QObject* cv = findCanvas();
        const QString modeBefore = cv ? cv->property("mode").toString() : QString();
        if (cv) cv->setProperty("mode", QStringLiteral("scan"));
        const bool focused = field->hasActiveFocus();
        key(Qt::Key_2, Qt::NoModifier, true, QStringLiteral("2"));
        key(Qt::Key_2, Qt::NoModifier, false, QStringLiteral("2"));
        const QString modeAfter = cv ? cv->property("mode").toString() : QString();
        if (cv) cv->setProperty("mode", modeBefore);
        check(
            QStringLiteral("A-Q-M4 after a click and Esc on a drag-to-adjust field the single-key shortcuts "
                           "work (2 = Full Print)"),
            focused && modeAfter == QLatin1String("print") && near(width(), w1),
            QStringLiteral("field focused %1, view %2").arg(focused).arg(modeAfter));
    }
    // 3. under the 4 px threshold
    scrubBy(3, 3, 0);
    const bool clickTyping = !field->property("readOnly").toBool(); // W-5: it is a click: keyboard input
    key(Qt::Key_Escape, Qt::NoModifier, true);
    key(Qt::Key_Escape, Qt::NoModifier, false);
    check(QStringLiteral("UX-09 a 3 px move is not a drag (a click: keyboard input, Esc leaves it)"),
          near(width(), w1) && clickTyping && field->property("readOnly").toBool());
    // 4. / 5. negative drag to the lower bound, then past the upper bound
    scrubBy(-400, 20, 0);
    const double lo = width();
    scrubBy(400, 20, 0);
    check(QStringLiteral("UX-09 drag left to the lower bound, right to the upper bound (clamped)"),
          near(lo, 0.0) && near(width(), upper), QStringLiteral("%1 … %2").arg(lo).arg(width()));
    // 6. Esc during a drag: back to the value before it, no undo step
    const double beforeEsc = width();
    scrubBy(-40, 8, 20, false); // long enough for live updates: Esc must undo them
    const double during = field->property("liveValue").toDouble();
    key(Qt::Key_Escape, Qt::NoModifier, true);
    key(Qt::Key_Escape, Qt::NoModifier, false);
    mouse(field, c + QPointF(-40, 0), QEvent::MouseButtonRelease);
    app_->undo();
    const double afterUndo = width();
    app_->redo();
    check(QStringLiteral("UX-09 Esc during a drag restores the value (no undo step)"),
          !near(during, beforeEsc) && near(width(), beforeEsc) && near(afterUndo, 0.0),
          QStringLiteral("live %1, after Esc %2, undo → %3").arg(during).arg(width()).arg(afterUndo));
    // 7. double-click: keyboard input; letters refused; Enter commits
    doubleClick(field);
    const bool editing = !field->property("readOnly").toBool() &&
                         field->property("selectedText").toString() == field->property("text").toString();
    for (const QChar ch : QStringLiteral("ab")) {
        key(Qt::Key_A + (ch.unicode() - 'a'), Qt::NoModifier, true, QString(ch));
        key(Qt::Key_A + (ch.unicode() - 'a'), Qt::NoModifier, false, QString(ch));
    }
    const QString afterLetters = field->property("text").toString();
    auto type = [&](const QString& t) {
        for (const QChar ch : t) {
            const int k = ch == QLatin1Char('.') ? Qt::Key_Period : Qt::Key_0 + (ch.unicode() - '0');
            key(k, Qt::NoModifier, true, QString(ch));
            key(k, Qt::NoModifier, false, QString(ch));
        }
    };
    const QString v12 = mm ? QStringLiteral("0.12") : QStringLiteral("3.5");
    type(v12);
    key(Qt::Key_Return, Qt::NoModifier, true);
    key(Qt::Key_Return, Qt::NoModifier, false);
    check(QStringLiteral("UX-09 double-click opens keyboard input; letters are refused; Enter commits"),
          editing && !afterLetters.contains(QLatin1Char('a')) && near(width(), v12.toDouble()) &&
              field->property("readOnly").toBool(),
          QStringLiteral("after letters \"%1\", value %2").arg(afterLetters).arg(width()));
    // 8. Esc cancels typing
    doubleClick(field);
    type(mm ? QStringLiteral("0.5") : QStringLiteral("9"));
    key(Qt::Key_Escape, Qt::NoModifier, true);
    key(Qt::Key_Escape, Qt::NoModifier, false);
    check(QStringLiteral("UX-09 Esc cancels keyboard input"),
          near(width(), v12.toDouble()) && field->property("readOnly").toBool());
    // 9. focus loss commits
    doubleClick(field);
    const QString v07 = mm ? QStringLiteral("0.07") : QStringLiteral("2");
    type(v07);
    if (auto* canvas = qobject_cast<QQuickItem*>(findCanvas())) click(canvas, QPointF(4, 4));
    check(QStringLiteral("UX-09 leaving the field commits the typed value"), near(width(), v07.toDouble()),
          QString::number(width()));
    // 10. keyboard steps kept
    click(field);
    key(Qt::Key_Up, Qt::NoModifier, true);
    key(Qt::Key_Up, Qt::NoModifier, false);
    const double up1 = width();
    key(Qt::Key_Up, Qt::ShiftModifier, true);
    key(Qt::Key_Up, Qt::ShiftModifier, false);
    check(QStringLiteral("UX-09 arrow keys still step (Shift ×10)"),
          near(up1, v07.toDouble() + step) && near(width(), v07.toDouble() + 11 * step),
          QStringLiteral("%1, %2").arg(up1).arg(width()));
    // 11. no backlog of composite previews while dragging, and the last preview is the last value
    app_->exportImageAreas({id});
    app_->waitIdle(300000);
    QVariantList rows;
    auto conn = connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
    app_->relinkFiles({filesMatching(exportDir, QStringLiteral("*_EDIT_v001.tif")).value(0)});
    app_->waitIdle(300000);
    disconnect(conn);
    app_->applyRelink(rows);
    QMetaObject::invokeMethod(window_, "closeDialogs");
    waitFor([] { return false; }, 600);
    app_->selectItem(id);
    QObject* canvas = findCanvas();
    canvas->setProperty("mode", QStringLiteral("composite"));
    app_->requestCompositePreview(id);
    app_->waitIdle(120000);
    QCoreApplication::processEvents();
    const int firstJob = app_->jobRunner()->lastJobId();
    int maxActive = 0;
    const double before11 = width();
    mouse(field, c, QEvent::MouseButtonPress);
    for (int k = 1; k <= 30; ++k) { // 30 moves over about 0.6 s
        mouse(field, c + QPointF(2.0 * k, 0), QEvent::MouseMove);
        waitFor([] { return false; }, 20);
        maxActive = std::max(maxActive, app_->jobRunner()->activeCount());
    }
    mouse(field, c + QPointF(60, 0), QEvent::MouseButtonRelease);
    app_->waitIdle(120000);
    QCoreApplication::processEvents();
    const int started = app_->jobRunner()->lastJobId() - firstJob;
    const auto used = app_->masksUsed(toStd(id));
    const fk::ItemRecord* it1 = app_->item(toStd(id));
    double scanDpi = 0;
    for (const auto& sc : app_->project().scans)
        for (const auto& i : sc.items)
            if (i.itemId == toStd(id)) scanDpi = sc.dpiUsed > 0 ? sc.dpiUsed : sc.info.dpiX;
    const fk::MaskParams want = fk::resolveMask(it1->composite.mask, scanDpi);
    check(QStringLiteral(
              "UX-09 a 0.6 s drag in composite view: few previews, never more than 2 at once, the last "
              "preview is the last value"),
          near(it1->composite.mask.width, expected(before11, 60)) && started <= 10 && maxActive <= 2 &&
              used.first.featherPx == want.featherPx && used.first.preserveEdgePx == want.preserveEdgePx &&
              app_->compositePreviewGeneration(toStd(id)) == app_->itemGeneration(toStd(id)),
          QStringLiteral("%1 preview jobs for 30 moves, at most %2 at once, preview mask %3 px, value %4")
              .arg(started)
              .arg(maxActive)
              .arg(used.first.featherPx + used.first.preserveEdgePx)
              .arg(it1->composite.mask.width));
    canvas->setProperty("mode", QStringLiteral("scan"));
    snapshot(QStringLiteral("U016-scrub"));
    restoreSettings();
    app_->newProject();
}

void SelfTest::runMemoryBudget() {
    QMetaObject::invokeMethod(window_, "closeDialogs");
    waitFor([] { return false; }, 600);
    const QString d = QDir(dir_).filePath(QStringLiteral("memory"));
    QDir(d).removeRecursively();
    QDir().mkpath(d);
    const QVariantMap saved = app_->settings();
    const QString exportDir = QDir(d).filePath(QStringLiteral("export"));
    for (const auto& [k, v] : std::vector<std::pair<QString, QVariant>>{{"exportFolder", exportDir},
                                                                        {"exportFormat", "tif"},
                                                                        {"geometryMode", "crop"},
                                                                        {"applyUpright", false},
                                                                        {"autoCount", true}})
        app_->setSetting(k, v);
    QObject* canvas = findCanvas();
    auto restore = [&] {
        for (const char* k : {"exportFolder", "exportFormat", "geometryMode", "applyUpright", "autoCount"})
            app_->setSetting(QString::fromLatin1(k), saved.value(QString::fromLatin1(k)));
        app_->setCacheBudget(0);
        app_->jobRunner()->setTestDelayMs(0);
        if (canvas) {
            canvas->setProperty("mode", QStringLiteral("scan"));
            QMetaObject::invokeMethod(canvas, "fit");
        }
    };
    const fk::CacheLedger& L = app_->cacheLedger();
    auto rep = [&] { return app_->memoryReport(); };
    // the ledger's rule: what can be dropped fits next to the jobs' reservation
    auto within = [&] {
        const uint64_t room = L.budget() > L.reserved() ? L.budget() - L.reserved() : 0;
        return L.bytes() <= std::max(room, L.fixedBytes());
    };
    // every image the controller holds is in the ledger (nothing kept behind its back)
    auto counted = [&] {
        const QVariantMap r = rep();
        return r.value("displaysHeld").toInt() == r.value("displayCount").toInt() &&
               r.value("sourcesHeld").toInt() == r.value("sourceCount").toInt() &&
               r.value("compositesHeld").toInt() == r.value("compositeCount").toInt();
    };
    auto mb = [](uint64_t b) { return QString::number(static_cast<double>(b) / 1048576.0, 'f', 1); };
    auto state = [&] {
        const QVariantMap r = rep();
        return QStringLiteral("cache %1 / budget %2 MB (fixed %3, reserved %4) · proxies %5 · sources %6 · "
                              "previews %7 · RSS %8 MB")
            .arg(mb(L.bytes()), mb(L.budget()), mb(L.fixedBytes()), mb(L.reserved()))
            .arg(r.value("displaysHeld").toInt())
            .arg(r.value("sourcesHeld").toInt())
            .arg(r.value("compositesHeld").toInt())
            .arg(r.value("residentMB").toDouble(), 0, 'f', 0);
    };

    // setup: the first print of the test scan four times on a bed, six scans with different scanner noise
    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    fk::Shape first;
    if (!app_->project().scans.empty() && !app_->project().scans.front().items.empty())
        first = app_->project().scans.front().items.front().outer;
    QVariantList beds;
    bool made = !app_->project().scans.empty();
    for (uint32_t i = 0; made && i < 6; ++i) {
        const QString f = QDir(d).filePath(QStringLiteral("bed-%1.tif").arg(i + 1));
        made = writeFourOrientations(scan_, first, f, 101 + i);
        beds << f;
    }
    check(QStringLiteral("FK-005 setup: six scans with four prints each"), made);
    if (!made) {
        restore();
        return;
    }
    // the reservation of the job that reads a proxy again (what switching scans runs), measured while it runs
    uint64_t jobReserve = 0;
    auto waitAndWatch = [&](int ms) {
        waitFor(
            [&] {
                jobReserve = std::max(jobReserve, L.reserved());
                return !app_->busy();
            },
            ms);
        app_->waitIdle(ms);
        QCoreApplication::processEvents();
    };
    app_->newProject();
    app_->importScans(beds.mid(0, 2));
    waitAndWatch(300000);
    std::vector<QString> scanIds;
    for (const auto& sc : app_->project().scans)
        scanIds.push_back(toQ(sc.scanId));
    const uint64_t proxy = scanIds.size() == 2 ? L.bytes("display:" + toStd(scanIds[0])) : 0; // one proxy
    if (proxy > 0) {
        // the second scan's proxy goes: reading it again shows that job's reservation (detection reserved for
        // a scan of unknown size, i.e. a large one: not what switching needs)
        app_->selectScan(scanIds[0]);
        app_->onMemoryPressure();
        jobReserve = 0;
        app_->selectScan(scanIds[1]);
        waitAndWatch(300000);
    }
    if (proxy == 0 || jobReserve == 0) {
        check(QStringLiteral("FK-005 setup: a scan proxy counted, jobs reserve memory"), false, state());
        restore();
        return;
    }
    // a budget that leaves room for about two more proxies while a proxy is read (detection reserves at least
    // as much: a scan of unknown size counts as a 1600 dpi A4 scan)
    const uint64_t budget = jobReserve + L.fixedBytes() + 5 * proxy / 2;
    app_->setCacheBudget(budget);

    // 1. batch detection of the other four: proxies given back as they arrive, least recently used first
    app_->importScans(beds.mid(2));
    app_->waitIdle(600000);
    QCoreApplication::processEvents();
    int prints = 0;
    scanIds.clear();
    for (const auto& sc : app_->project().scans) {
        prints += static_cast<int>(sc.items.size());
        scanIds.push_back(toQ(sc.scanId));
    }
    const int heldAfterBatch = rep().value("displaysHeld").toInt();
    check(QStringLiteral("FK-005 batch detection of 6 scans: proxies beyond the budget are given back"),
          scanIds.size() == 6 && prints == 24 && heldAfterBatch < 6 && L.evictions() > 0 && within() &&
              counted(),
          QStringLiteral("%1 prints · job reservation %2 MB, proxy %3 MB · %4")
              .arg(prints)
              .arg(mb(jobReserve), mb(proxy), state()));

    // 2. switching through every scan twice: each one is shown (its proxy read again when it was given back),
    // the cache stays within the budget, nothing grows with the number of scans visited
    bool allShown = true, allWithin = true, allCounted = true;
    int maxHeld = 0;
    double rssFirst = 0, rssSecond = 0;
    for (int round = 0; round < 2; ++round) {
        for (const QString& id : scanIds) {
            app_->selectScan(id);
            app_->waitIdle(120000);
            QCoreApplication::processEvents();
            allShown = allShown && app_->canvasScan().ready &&
                       !(canvas && canvas->property("badge").toString().isEmpty());
            allWithin = allWithin && within();
            allCounted = allCounted && counted();
            maxHeld = std::max(maxHeld, rep().value("displaysHeld").toInt());
        }
        (round == 0 ? rssFirst : rssSecond) = rep().value("residentMB").toDouble();
    }
    check(QStringLiteral("FK-005 switching through 6 scans twice: every scan shown, cache within the budget"),
          allShown && allWithin && allCounted && maxHeld <= 3,
          QStringLiteral("at most %1 proxies held · RSS after round 1 %2 MB, round 2 %3 MB · %4")
              .arg(maxHeld)
              .arg(rssFirst, 0, 'f', 0)
              .arg(rssSecond, 0, 'f', 0)
              .arg(state()));

    // 3. full-resolution view on three scans: decoded strips are counted and given back like the proxies
    bool fullShown = canvas != nullptr;
    for (int i = 0; canvas && i < 3; ++i) {
        app_->selectScan(scanIds[static_cast<size_t>(i)]);
        app_->waitIdle(120000);
        QMetaObject::invokeMethod(canvas, "zoomTo", Q_ARG(double, 100.0));
        fullShown =
            fullShown &&
            waitFor([&] { return canvas->property("badge").toString() == QLatin1String("Full"); }, 20000);
        app_->waitIdle(60000);
        QMetaObject::invokeMethod(canvas, "fit");
    }
    QCoreApplication::processEvents();
    check(QStringLiteral("FK-005 full-resolution view on 3 scans: decoded strips counted, within the budget"),
          fullShown && L.count("source:") >= 1 && L.bytes("canvas") > 0 && within() && counted(), state());

    // 4. composite previews: four prints of the current scan, relinked unchanged; with room for about one
    // more preview besides the one on screen, the others are given back and computed again when shown
    const QString cur = app_->currentScanId();
    QStringList items;
    for (const auto& sc : app_->project().scans)
        if (toQ(sc.scanId) == cur)
            for (const auto& it : sc.items)
                items << toQ(it.itemId);
    app_->exportImageAreas(items);
    app_->waitIdle(300000);
    const QStringList edits = filesMatching(exportDir, QStringLiteral("*_EDIT_v001.tif"));
    QVariantList rows;
    auto conn = connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
    QVariantList urls;
    for (const auto& e : edits)
        urls << e;
    app_->relinkFiles(urls);
    app_->waitIdle(300000);
    disconnect(conn);
    app_->applyRelink(rows);
    QMetaObject::invokeMethod(window_, "closeDialogs");
    QCoreApplication::processEvents();
    std::vector<QImage> firstPreviews;
    bool previewsShown = canvas != nullptr && items.size() == 4 && edits.size() == 4;
    bool previewsWithin = true;
    int heldAll = 0, heldShrunk = 0;
    bool firstGivenBack = false, sameAgain = false;
    if (previewsShown) {
        // with room for all four, every preview computed stays (U038e: the current print's re-blend inputs
        // are larger than before, and the earlier steps' strips can fill a 1 GB default budget, ST-INT-8)
        app_->setCacheBudget(L.fixedBytes() + (1536ull << 20));
        canvas->setProperty("mode", QStringLiteral("composite"));
        for (const QString& id : items) {
            app_->selectItem(id); // the canvas asks for the preview (composite mode)
            app_->waitIdle(120000);
            QCoreApplication::processEvents();
            const QImage p = app_->compositePreview(toStd(id));
            previewsShown = previewsShown && !p.isNull();
            firstPreviews.push_back(p);
            previewsWithin = previewsWithin && within() && counted();
        }
        heldAll = rep().value("compositesHeld").toInt();
        // a smaller budget: room for about one preview besides what is on screen; the oldest go first
        app_->setCacheBudget(L.fixedBytes() + L.bytes("composite:" + toStd(items.back())) * 3 / 2);
        heldShrunk = rep().value("compositesHeld").toInt();
        firstGivenBack = app_->compositePreview(toStd(items.front())).isNull() &&
                         !app_->compositePreview(toStd(items.back())).isNull();
        previewsWithin = previewsWithin && within() && counted();
        // shown again: computed again, identical
        app_->selectItem(items.front());
        app_->waitIdle(120000);
        QCoreApplication::processEvents();
        sameAgain = app_->compositePreview(toStd(items.front())) == firstPreviews.front();
    }
    check(
        QStringLiteral("FK-005 composite previews of 4 prints: kept within the budget, the oldest given back "
                       "beyond it, computed again identically when shown"),
        previewsShown && heldAll == 4 && heldShrunk <= 2 && firstGivenBack && sameAgain && previewsWithin,
        QStringLiteral("previews held %1 → %2 after the budget shrank · %3")
            .arg(heldAll)
            .arg(heldShrunk)
            .arg(state()));
    if (canvas) canvas->setProperty("mode", QStringLiteral("scan"));
    app_->setCacheBudget(budget);

    // 5. a job's working memory is reserved before it starts: the caches make room at once
    for (int i = 3; i < 6; ++i) { // three scans visited: proxies held besides the current one
        app_->selectScan(scanIds[static_cast<size_t>(i)]);
        app_->waitIdle(120000);
    }
    QCoreApplication::processEvents();
    const int heldBefore = rep().value("displaysHeld").toInt();
    app_->setCacheBudget(L.bytes());         // exactly full: any reservation has to take room from the cache
    app_->jobRunner()->setTestDelayMs(1500); // the export's work has not begun when we look
    app_->exportFullPrints(items);
    const uint64_t reservedAtStart = L.reserved();
    const int heldAtStart = rep().value("displaysHeld").toInt();
    const bool roomAtStart = within();
    app_->waitIdle(600000);
    app_->jobRunner()->setTestDelayMs(0);
    QCoreApplication::processEvents();
    check(QStringLiteral("FK-005 export: working memory reserved before the job starts, caches make room, "
                         "released at the end"),
          reservedAtStart > 0 && heldBefore > heldAtStart && heldAtStart >= 1 && roomAtStart &&
              L.reserved() == 0,
          QStringLiteral("reserved %1 MB · proxies %2 → %3 · after: reserved %4 MB")
              .arg(mb(reservedAtStart))
              .arg(heldBefore)
              .arg(heldAtStart)
              .arg(mb(L.reserved())));
    app_->setCacheBudget(budget);

    // 6. memory pressure: everything that can be rebuilt goes (also the current scan's decoded strips); the
    // scan on screen stays shown and an output made afterwards is identical
    for (int i = 0; i < 3; ++i) {
        app_->selectScan(scanIds[static_cast<size_t>(i)]);
        app_->waitIdle(120000);
    }
    if (canvas) {
        QMetaObject::invokeMethod(canvas, "zoomTo", Q_ARG(double, 100.0));
        waitFor([&] { return canvas->property("badge").toString() == QLatin1String("Full"); }, 20000);
        app_->waitIdle(60000);
    }
    QCoreApplication::processEvents();
    const QString pressedScan = app_->currentScanId();
    const QStringList fullsBefore = filesMatching(exportDir, QStringLiteral("*_FULL_v001.tif"));
    const int heldBeforePressure = rep().value("displaysHeld").toInt(),
              sourcesBeforePressure = rep().value("sourcesHeld").toInt(),
              pressuresBefore = rep().value("pressureEvents").toInt();
    app_->onMemoryPressure();
    const QVariantMap afterPressure = rep();
    if (canvas) QMetaObject::invokeMethod(canvas, "fit");
    app_->exportFullPrints(items);
    app_->waitIdle(600000);
    const QStringList fullsAfter = filesMatching(exportDir, QStringLiteral("*_FULL_v002.tif"));
    bool sameOutput = !fullsBefore.isEmpty() && fullsBefore.size() == fullsAfter.size();
    QString why;
    for (int i = 0; sameOutput && i < fullsBefore.size(); ++i)
        sameOutput = samePixels(fullsBefore[i], fullsAfter[i], why);
    check(
        QStringLiteral("FK-005 memory pressure: rebuildable caches dropped, the scan on screen stays, output "
                       "identical"),
        heldBeforePressure > 1 && sourcesBeforePressure >= 1 &&
            afterPressure.value("displaysHeld").toInt() == 1 &&
            afterPressure.value("sourcesHeld").toInt() == 0 &&
            afterPressure.value("pressureEvents").toInt() == pressuresBefore + 1 &&
            app_->currentScanId() == pressedScan && app_->canvasScan().ready && sameOutput,
        QStringLiteral("proxies %1 → %2, sources %3 → %4 · %5 outputs compared %6")
            .arg(heldBeforePressure)
            .arg(afterPressure.value("displaysHeld").toInt())
            .arg(sourcesBeforePressure)
            .arg(afterPressure.value("sourcesHeld").toInt())
            .arg(fullsAfter.size())
            .arg(why));

    // 7. cancelled detection: nothing reserved afterwards, prints kept, cache within the budget
    app_->jobRunner()->setTestDelayMs(300);
    for (const QString& id : scanIds)
        app_->detectScan(id);
    waitFor([] { return false; }, 400);
    const uint64_t reservedRunning = L.reserved();
    app_->jobRunner()->cancelAll();
    app_->waitIdle(300000);
    app_->jobRunner()->setTestDelayMs(0);
    QCoreApplication::processEvents();
    int printsAfter = 0;
    for (const auto& sc : app_->project().scans)
        printsAfter += static_cast<int>(sc.items.size());
    check(
        QStringLiteral("FK-005 cancelled detection of 6 scans: reservation released, prints kept, within the "
                       "budget"),
        reservedRunning > 0 && L.reserved() == 0 && printsAfter == prints && within() && counted(),
        QStringLiteral("reserved while queued %1 MB (one detection at a time) · %2")
            .arg(mb(reservedRunning))
            .arg(state()));
    observe(QStringLiteral("FK-005 steady state"), QJsonObject::fromVariantMap(rep()));

    // 8. a relink check never depends on what the cache still holds. A picture never exported (no export
    // record): only a new alignment on the chosen print can take it, and its picture check compares the file
    // with the print's current image area, sampled from the scan's proxy — on screen, then given back.
    app_->newProject();
    app_->importScans({beds.value(0), beds.value(1)});
    app_->waitIdle(300000);
    const fk::ItemRecord* target = nullptr;
    std::string targetScan, otherScan;
    for (const auto& sc : app_->project().scans) {
        if (!target && !sc.items.empty()) {
            target = &sc.items.front();
            targetScan = sc.scanId;
        } else {
            otherScan = sc.scanId;
        }
    }
    const QString picture = QDir(d).filePath(QStringLiteral("never-exported.tif"));
    const fk::ScanRecord* tScan = target ? app_->scanOf(target->itemId) : nullptr;
    const bool written = target && tScan && !otherScan.empty() &&
                         writeCrop(toQ(tScan->path), fk::boundingRect(target->inner), picture);
    if (written) {
        const QString targetId = toQ(target->itemId);
        auto assess = [&] {
            QVariantList r;
            auto c =
                connect(app_, &AppController::relinkResults, this, [&](const QVariantList& x) { r = x; });
            app_->relinkFiles({picture}, targetId);
            app_->waitIdle(300000);
            disconnect(c);
            QMetaObject::invokeMethod(window_, "closeDialogs");
            // a new alignment gets a fresh record id each time: compare everything else
            QVariantMap row = r.value(0).toMap();
            row.remove(QStringLiteral("editVersionId"));
            QVariantList options;
            for (const auto& o : row.value("options").toList()) {
                QVariantMap om = o.toMap();
                om.remove(QStringLiteral("editVersionId"));
                options << om;
            }
            row[QStringLiteral("options")] = options;
            return row;
        };
        auto pictureChecked = [](const QVariantMap& row) {
            for (const auto& o : row.value("options").toList())
                if (o.toMap().value("newAlignment").toBool() &&
                    o.toMap().value("contentScore").toDouble() > 0)
                    return true;
            return false;
        };
        app_->selectItem(targetId);
        app_->waitIdle(120000);
        const QVariantMap shown = assess();
        app_->selectScan(toQ(otherScan));
        app_->waitIdle(120000);
        app_->onMemoryPressure();
        const bool givenBack = !L.contains("display:" + targetScan);
        const QVariantMap reread = assess();
        QStringList differs; // what differs, for the report
        for (auto it = shown.begin(); it != shown.end(); ++it)
            if (reread.value(it.key()) != it.value() && it.key() != QLatin1String("options"))
                differs << it.key();
        for (int i = 0; i < shown.value("options").toList().size(); ++i) {
            const QVariantMap a = shown.value("options").toList().value(i).toMap(),
                              b = reread.value("options").toList().value(i).toMap();
            for (auto it = a.begin(); it != a.end(); ++it)
                if (b.value(it.key()) != it.value())
                    differs << QStringLiteral("option %1 %2: %3 / %4")
                                   .arg(i)
                                   .arg(it.key(), it.value().toString(), b.value(it.key()).toString());
        }
        check(QStringLiteral("FK-005 relink check (new alignment, picture compared with the print): the same "
                             "assessment whether the target's proxy is held or given back"),
              givenBack && pictureChecked(shown) && shown == reread,
              shown.value("decision").toString() + QStringLiteral(" / ") +
                  reread.value("decision").toString() +
                  (pictureChecked(reread) ? QString()
                                          : QStringLiteral(" (picture not compared the 2nd time)")) +
                  (givenBack ? QString() : QStringLiteral(" (proxy still held)")) +
                  (pictureChecked(shown) ? QString() : QStringLiteral(" (picture not compared)")) +
                  (differs.isEmpty() ? QString()
                                     : QStringLiteral(" · differs: ") + differs.join(QStringLiteral("; "))));
    } else {
        check(QStringLiteral("FK-005 relink check (new alignment, picture compared with the print): the same "
                             "assessment whether the target's proxy is held or given back"),
              false, QStringLiteral("setup: a picture of a print that was never exported"));
    }
    restore();
}

void SelfTest::runDisplayProfile() {
    QMetaObject::invokeMethod(window_, "closeDialogs");
    waitFor([] { return false; }, 600);
    const QString d = QDir(dir_).filePath(QStringLiteral("display"));
    QDir(d).removeRecursively();
    QDir().mkpath(d);
    const QVariantMap saved = app_->settings();
    const QString exportDir = QDir(d).filePath(QStringLiteral("export"));
    for (const auto& [k, v] : std::vector<std::pair<QString, QVariant>>{
             {"exportFolder", exportDir}, {"exportFormat", "tif"}, {"geometryMode", "crop"}})
        app_->setSetting(k, v);
    QObject* canvas = findCanvas();
    auto restore = [&] {
        for (const char* k : {"exportFolder", "exportFormat", "geometryMode"})
            app_->setSetting(QString::fromLatin1(k), saved.value(QString::fromLatin1(k)));
        app_->setDisplayProfileOverride(std::nullopt);
        app_->refreshDisplayProfile(window_->screen());
        app_->jobRunner()->setTestDelayMs(0);
        if (canvas) QMetaObject::invokeMethod(canvas, "fit");
    };
    // two "monitors": sRGB and a wide-gamut one (Adobe RGB as its profile)
    DisplayProfileInfo srgb;
    srgb.source = QStringLiteral("self-test: sRGB monitor");
    DisplayProfileInfo wide;
    wide.profile = fk::Profile::adobeRGB1998();
    wide.id = QString::fromStdString(wide.profile.sha256());
    wide.description = QString::fromStdString(wide.profile.description());
    wide.source = QStringLiteral("self-test: wide-gamut monitor");
    // what the canvas must show for a profile: the same proxy pipeline, computed here independently
    auto proxyOf = [&](const QString& path, const DisplayProfileInfo& p) {
        auto src = fk::openTiff(toPath(path));
        if (!src) return QImage();
        fk::CancelToken cancel;
        auto proxy = fk::buildProxy(**src, 3000, cancel, [](double, std::string_view) {});
        DisplayConverter conv;
        // #139: the app reads an untagged colour scan through the bytes of its assumed profile (F12), which
        // rounds a few pixels otherwise than the built-in sRGB
        fk::ImageInfo info = (*src)->info();
        if (info.icc.empty() && info.channels >= 3 &&
            app_->settings().value(QStringLiteral("untaggedAs")).toString() == QLatin1String("srgb"))
            info.icc = fk::standardProfile("srgb")->icc();
        if (!proxy || !conv.init(info, &p)) return QImage();
        return conv.convertProxy(*proxy);
    };
    auto proxyFor = [&](const DisplayProfileInfo& p) { return proxyOf(scan_, p); };
    auto meanDiff = [](const QImage& a, const QImage& b) {
        if (a.isNull() || b.isNull() || a.size() != b.size()) return 1e9;
        double sum = 0;
        for (int y = 0; y < a.height(); ++y)
            for (int x = 0; x < a.width(); ++x) {
                const QRgb p = a.pixel(x, y), q = b.pixel(x, y);
                sum += std::abs(qRed(p) - qRed(q)) + std::abs(qGreen(p) - qGreen(q)) +
                       std::abs(qBlue(p) - qBlue(q));
            }
        return sum / (3.0 * a.width() * a.height());
    };
    // #139: how the picture on screen differs from the expected one, for the report
    auto shownAgainst = [&](const QImage& expected) {
        const QImage& shown = app_->canvasScan().display;
        if (shown == expected) return QStringLiteral("same picture");
        if (shown.size() != expected.size())
            return QStringLiteral("%1 × %2 px shown, %3 × %4 expected")
                .arg(shown.width())
                .arg(shown.height())
                .arg(expected.width())
                .arg(expected.height());
        return QStringLiteral("picture differs by %1 levels on average").arg(meanDiff(shown, expected));
    };
    // waits, without running the UI thread, until a job has converted and its result is queued (large scans
    // take longer than any fixed pause)
    auto untilWorkEnded = [&](int job) {
        QElapsedTimer t;
        t.start();
        while (!app_->jobRunner()->workEnded(job) && t.elapsed() < 300000)
            QThread::msleep(20);
        return app_->jobRunner()->workEnded(job);
    };
    app_->setDisplayProfileOverride(srgb);
    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    QCoreApplication::processEvents();
    const QString scanId = app_->currentScanId();
    // a second scan, not on screen when the window moves: its thumbnail is converted, its proxy read again
    // later
    const QString other = QDir(d).filePath(QStringLiteral("other.tif"));
    QString otherId;
    if (const fk::ItemRecord* it = app_->item(toStd(app_->currentItemId()));
        it && writeFourOrientations(scan_, it->outer, other)) {
        app_->importScans({other});
        app_->waitIdle(300000);
        for (const auto& sc : app_->project().scans)
            if (toQ(sc.scanId) != scanId) otherId = toQ(sc.scanId);
        app_->selectScan(scanId);
        app_->waitIdle(120000);
        QCoreApplication::processEvents();
    }
    const QImage srgbExpected = proxyFor(srgb), wideExpected = proxyFor(wide);
    const fk::ItemRecord* first = app_->item(toStd(app_->currentItemId()));
    check(QStringLiteral("FK-011 setup: the scan shown for an sRGB monitor"),
          first && !srgbExpected.isNull() && app_->canvasScan().display == srgbExpected &&
              meanDiff(srgbExpected, wideExpected) > 0.5,
          QStringLiteral("sRGB vs wide-gamut conversion differ by %1 levels; %2")
              .arg(QString::number(meanDiff(srgbExpected, wideExpected)), shownAgainst(srgbExpected)));
    if (!first || srgbExpected.isNull()) {
        restore();
        return;
    }
    const std::string itemId = first->itemId;
    // the Full patch of the print's image area, reduced to the proxy's scale, against the proxy
    auto fullVsPreview = [&] {
        const fk::RectI b = fk::boundingRect(first->inner);
        const int k = std::max(1, app_->canvasScan().proxyScale);
        const QRectF r(b.x, b.y, (b.w / k) * k, (b.h / k) * k);
        QImage patch;
        app_->requestDetail(r, static_cast<int>(r.width()) / k, static_cast<int>(r.height()) / k, 0,
                            [&](QImage img, QRectF, quint64) { patch = img; });
        app_->waitIdle(120000);
        QCoreApplication::processEvents();
        const QImage proxy = app_->canvasScan().display.copy(
            QRect(b.x / k, b.y / k, static_cast<int>(r.width()) / k, static_cast<int>(r.height()) / k));
        return patch.size() == proxy.size() ? meanDiff(patch.convertToFormat(QImage::Format_RGB32), proxy)
                                            : 1e9;
    };
    const double agreeSrgb = fullVsPreview();
    // an output made now, to compare with one made for the other monitor
    app_->exportImageAreas({toQ(itemId)});
    app_->waitIdle(300000);
    const QImage thumbBefore = app_->thumbnail(QStringLiteral("scan/") + scanId);
    const QImage otherBefore = app_->thumbnail(QStringLiteral("scan/") + otherId);

    // 1. the window moves to the wide-gamut monitor
    const quint64 genBefore = app_->displayGeneration();
    app_->setDisplayProfileOverride(wide);
    app_->waitIdle(120000);
    QCoreApplication::processEvents();
    // #118: an untagged scan is read with the assumed sRGB file of the settings, the expectation with the
    // built-in sRGB: their conversions to another monitor may differ by a rounding level, so "converted" is
    // "close to the wide-gamut result and farther from the sRGB one"
    const double proxyVsWide = meanDiff(app_->canvasScan().display, wideExpected);
    const bool proxyConverted =
        proxyVsWide < 0.5 && proxyVsWide < meanDiff(app_->canvasScan().display, srgbExpected);
    const double agreeWide = fullVsPreview();
    const QImage thumbAfter = app_->thumbnail(QStringLiteral("scan/") + scanId);
    const double thumbVsProxy = meanDiff(thumbAfter, boxDownscale(wideExpected, 320));
    // the other scan's thumbnail: converted from the old display profile (not read again): close to what the
    // scan converted for the new profile gives
    const QImage otherAfter = app_->thumbnail(QStringLiteral("scan/") + otherId);
    // (thumbnails: the proxy reduced to 320 px on the long side, as the controller makes them)
    const double otherVsExpected = meanDiff(otherAfter, boxDownscale(proxyOf(other, wide), 320));
    check(QStringLiteral(
              "FK-011 another monitor's profile: the proxy is converted again, Preview and Full agree, "
              "thumbnails follow"),
          app_->displayGeneration() > genBefore && proxyConverted && agreeSrgb < 3 && agreeWide < 3 &&
              meanDiff(thumbBefore, thumbAfter) > 0.3 && thumbVsProxy < 3 && !otherId.isEmpty() &&
              meanDiff(otherBefore, otherAfter) > 0.3 && otherVsExpected < 3,
          // #118/#121: every condition is printed, so a failing one can be named from the report
          QStringLiteral("Full vs Preview %1 (sRGB) / %2 (wide) levels · thumbnail vs proxy %3 · other "
                         "scan's thumbnail vs expected %4 · profile: %5 · generation advanced %6 · proxy "
                         "converted %7 (%11 levels from expected) · thumbnail changed %8 · other scan %9 · "
                         "other thumbnail changed %10")
              .arg(agreeSrgb, 0, 'f', 2)
              .arg(agreeWide, 0, 'f', 2)
              .arg(thumbVsProxy, 0, 'f', 2)
              .arg(otherVsExpected, 0, 'f', 2)
              .arg(app_->displayProfileName())
              .arg(app_->displayGeneration() > genBefore)
              .arg(proxyConverted)
              .arg(meanDiff(thumbBefore, thumbAfter), 0, 'f', 2)
              .arg(!otherId.isEmpty())
              .arg(meanDiff(otherBefore, otherAfter), 0, 'f', 2)
              .arg(proxyVsWide, 0, 'f', 2));
    if (canvas) {
        // at 100 % on the sRGB monitor, then the window moves: the patch on screen is replaced by one made
        // for the new profile
        auto fullFor = [&](const QString& id) {
            return waitFor(
                [&] {
                    return canvas->property("badge").toString() == QLatin1String("Full") &&
                           canvas->property("detailProfile").toString() == id;
                },
                20000);
        };
        app_->setDisplayProfileOverride(srgb);
        app_->waitIdle(120000);
        QMetaObject::invokeMethod(canvas, "zoomTo", Q_ARG(double, 100.0));
        const bool before = fullFor(srgb.id);
        app_->setDisplayProfileOverride(wide);
        // at once: the patch made for the previous profile is no longer drawn (no colour jump while the new
        // one is being made)
        const QString meanwhile = canvas->property("detailProfile").toString();
        app_->waitIdle(120000);
        const bool after = fullFor(wide.id);
        const QString badge = canvas->property("badge").toString() + QStringLiteral(" · ") +
                              canvas->property("detailProfile").toString().left(12);
        snapshot(QStringLiteral("U025-wide-gamut-100pct"));
        QMetaObject::invokeMethod(canvas, "fit");
        check(QStringLiteral("FK-011 full resolution at 100 %: the patch on screen is made again for the new "
                             "profile"),
              before && meanwhile != srgb.id && after, badge);
    }

    // 2. outputs never depend on the monitor
    app_->exportImageAreas({toQ(itemId)});
    app_->waitIdle(300000);
    const QStringList edits = filesMatching(exportDir, QStringLiteral("*_EDIT_v00*.tif"));
    QString why;
    check(QStringLiteral("FK-011 outputs are the same whatever the display profile"),
          edits.size() == 2 && samePixels(edits[0], edits[1], why), why);

    // 3. back to the sRGB monitor: exactly as before
    app_->setDisplayProfileOverride(srgb);
    app_->waitIdle(120000);
    QCoreApplication::processEvents();
    check(QStringLiteral("FK-011 back on the first monitor: the same picture as before"),
          app_->canvasScan().display == srgbExpected, shownAgainst(srgbExpected));

    // 4. a proxy converted for the old profile while it was being read is never shown: the window moves again
    // after the job converted (the UI thread does not run in between) and before its result arrives
    app_->setDisplayProfileOverride(wide); // reads the scan again (a job)
    const int job = app_->jobRunner()->lastJobId();
    const bool converted = untilWorkEnded(job); // converted for "wide", result not delivered yet
    app_->setDisplayProfileOverride(srgb);
    app_->waitIdle(120000);
    QCoreApplication::processEvents();
    check(QStringLiteral(
              "FK-011 a proxy converted for the previous monitor is not shown (outdated, read again)"),
          converted && app_->jobRunner()->finalState(job) == QLatin1String("outdated") &&
              app_->canvasScan().display == srgbExpected,
          app_->jobRunner()->finalState(job) + QStringLiteral("; ") + shownAgainst(srgbExpected));

    // 5. the same for a full-resolution patch and a composite preview converted for the previous monitor
    {
        const fk::RectI b = fk::boundingRect(first->inner);
        bool delivered = false;
        app_->requestDetail(QRectF(b.x, b.y, b.w, b.h), b.w / 4, b.h / 4, 0,
                            [&](QImage, QRectF, quint64) { delivered = true; });
        const bool patchConverted = untilWorkEnded(app_->jobRunner()->lastJobId()); // converted for sRGB
        app_->setDisplayProfileOverride(wide);
        app_->waitIdle(120000);
        QCoreApplication::processEvents();
        check(
            QStringLiteral("FK-011 a full-resolution patch converted for the previous monitor is not shown"),
            patchConverted && !delivered);
        // composite: the unchanged second export relinked to the print
        QVariantList rows;
        auto c = connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
        app_->relinkFiles({edits.value(1)});
        app_->waitIdle(300000);
        disconnect(c);
        app_->applyRelink(rows);
        QMetaObject::invokeMethod(window_, "closeDialogs");
        app_->selectItem(toQ(itemId));
        app_->requestCompositePreview(toQ(itemId));
        const int previewJob = app_->jobRunner()->lastJobId();
        const bool previewConverted = untilWorkEnded(previewJob); // converted for "wide"
        app_->setDisplayProfileOverride(srgb);
        app_->waitIdle(120000);
        QCoreApplication::processEvents();
        const QString state = app_->jobRunner()->finalState(previewJob);
        const bool dropped = app_->compositePreview(itemId).isNull();
        app_->requestCompositePreview(toQ(itemId));
        app_->waitIdle(120000);
        check(QStringLiteral(
                  "FK-011 a composite preview converted for the previous monitor is not shown; asked "
                  "again, it comes for the current one"),
              previewConverted && state == QLatin1String("outdated") && dropped &&
                  !app_->compositePreview(itemId).isNull(),
              QStringLiteral("%1 · %2").arg(state,
                                            dropped ? QStringLiteral("not shown") : QStringLiteral("shown")));
    }
    restore();
}

void SelfTest::runLibrary() {
    const QString d = QDir(dir_).filePath(QStringLiteral("library"));
    QDir(d).removeRecursively();
    QDir().mkpath(d);
    QStringList notes;
    auto nc = connect(app_, &AppController::notification, this,
                      [&](const QString& text, const QString&) { notes << text; });
    auto ask = [&](const QString& action, const QVariant& url) {
        QMetaObject::invokeMethod(window_, "replaceProject", Q_ARG(QVariant, action), Q_ARG(QVariant, url));
        QCoreApplication::processEvents();
        app_->waitIdle(300000);
    };
    auto sha = [](const QString& f) {
        auto h = fk::sha256File(fk::pathFromUtf8(toStd(f)));
        return h ? toQ(*h) : QString();
    };
    auto exists = [](const QString& f) { return QFileInfo::exists(f); };
    app_->newProject();

    // New Library through the menus' path (the replace guard): `<name>.fklibrary` in the chosen folder
    const QString folder = QDir(d).filePath(QStringLiteral("Self-test library.fklibrary"));
    const QVariantMap target = app_->libraryTarget(d, QStringLiteral("Self-test library"));
    ask(QStringLiteral("newLibrary"),
        QVariantMap{{"parent", d}, {"name", QStringLiteral("Self-test library")}});
    const QString catalog = QDir(folder).filePath(QStringLiteral("catalog.fkproj"));
    QVariantMap lock = app_->libraryLockInfo();
    check(
        QStringLiteral("U018 New Library creates <name>.fklibrary in the chosen folder and opens it, locked "
                       "for writing"),
        target.value("folder").toString() == folder && app_->isLibrary() && app_->libraryFolder() == folder &&
            exists(QDir(folder).filePath(QStringLiteral("library.json"))) && exists(catalog) &&
            lock.value("ours").toBool() && !app_->readOnly() &&
            app_->projectName() == QLatin1String("Self-test library"),
        QStringLiteral("folder %1, library %2, ours %3, read-only %4, name %5")
            .arg(app_->libraryFolder())
            .arg(app_->isLibrary())
            .arg(lock.value("ours").toBool())
            .arg(app_->readOnly())
            .arg(app_->projectName()));

    // scans imported into it are references; ratings, labels and order are saved with the catalog
    app_->importScans({scan_});
    app_->waitIdle(300000);
    const fk::ScanRecord* sc = app_->project().scans.empty() ? nullptr : &app_->project().scans.front();
    const QString scanId = sc ? toQ(sc->scanId) : QString();
    const QString itemId = sc && !sc->items.empty() ? toQ(sc->items.front().itemId) : QString();
    const bool refused = !app_->setLibraryMeta(itemId, {{"rating", 9}}) &&
                         !app_->setLibraryMeta(itemId, {{"colorLabel", QStringLiteral("magenta")}});
    const bool set = app_->setLibraryMeta(itemId, {{"rating", 4},
                                                   {"pick", QStringLiteral("picked")},
                                                   {"colorLabel", QStringLiteral("green")},
                                                   {"textLabels", QStringList{QStringLiteral("beach")}},
                                                   {"manualOrder", 2}}) &&
                     app_->setLibraryMeta(scanId, {{"rating", 1}});
    const bool saved = app_->saveProject() && app_->saveProject(); // the second save keeps a .bak
    const QStringList backups = QDir(QDir(folder).filePath(QStringLiteral("backups")))
                                    .entryList({QStringLiteral("catalog-*.fkproj")});
    const QString addedAt = app_->libraryMeta(scanId).value("addedAt").toString();
    check(
        QStringLiteral("U018 a library saves its catalog, a backups/ entry and library.json; the scan stays "
                       "where it is"),
        sc && set && refused && saved && !app_->dirty() && backups.size() == 1 &&
            exists(catalog + QStringLiteral(".bak")) && !addedAt.isEmpty() &&
            QFileInfo(toQ(sc->path)) == QFileInfo(scan_),
        QStringLiteral("set %1, refused %2, saved %3, backups %4, added %5")
            .arg(set)
            .arg(refused)
            .arg(saved)
            .arg(backups.size())
            .arg(addedAt));

    // closing releases the lock; reopening keeps everything
    const int prints = app_->counts().value("prints").toInt();
    app_->newProject();
    const bool released = !exists(QDir(folder).filePath(QStringLiteral("library.lock")));
    const bool reopened = app_->openLibrary(folder);
    app_->waitIdle(300000);
    const QVariantMap m = app_->libraryMeta(itemId);
    check(
        QStringLiteral("U018 closing releases the lock; reopening keeps ratings, pick, labels, order and the "
                       "added date"),
        released && reopened && app_->counts().value("prints").toInt() == prints && m.value("rating") == 4 &&
            m.value("pick") == QLatin1String("picked") && m.value("colorLabel") == QLatin1String("green") &&
            m.value("textLabels").toStringList() == QStringList{QStringLiteral("beach")} &&
            m.value("manualOrder").toLongLong() == 2 && app_->libraryMeta(scanId).value("rating") == 1 &&
            app_->libraryMeta(scanId).value("addedAt").toString() == addedAt,
        QStringLiteral("released %1, reopened %2, prints %3/%4, rating %5")
            .arg(released)
            .arg(reopened)
            .arg(app_->counts().value("prints").toInt())
            .arg(prints)
            .arg(m.value("rating").toInt()));

    // a library folder dropped on the window opens it (through the same replace guard)
    app_->newProject();
    app_->dropFiles({QUrl::fromLocalFile(folder)});
    QCoreApplication::processEvents();
    app_->waitIdle(300000);
    check(
        QStringLiteral("U018 a library folder dropped on the window opens the library, nothing is imported"),
        app_->isLibrary() && app_->libraryFolder() == folder && app_->counts().value("scans").toInt() == 1,
        QStringLiteral("library %1, scans %2")
            .arg(app_->isLibrary())
            .arg(app_->counts().value("scans").toInt()));

    // a second instance: someone else's fresh lock → read-only here, named, saving refused, lock untouched
    app_->newProject();
    fk::LockOwner other = fk::thisLockOwner();
    other.host = "other-computer";
    other.user = "someone";
    fk::acquireLibraryLock(fk::pathFromUtf8(toStd(folder)), other);
    notes.clear();
    app_->openLibrary(folder);
    app_->waitIdle(300000);
    const bool namedHolder = notes.join(QLatin1Char('\n')).contains(QLatin1String("other-computer"));
    const bool saveRefused = !app_->saveProject();
    lock = app_->libraryLockInfo();
    check(QStringLiteral(
              "U018 a library open in another FrameKeeper opens read-only here, says who has it, and "
              "refuses to save"),
          app_->isLibrary() && app_->readOnly() && namedHolder && saveRefused &&
              lock.value("host").toString() == QLatin1String("other-computer") &&
              !lock.value("ours").toBool(),
          notes.join(QLatin1String(" | ")));

    // an abandoned lock (no heartbeat for 10 minutes): asked first, taken over only on "Take over"
    app_->newProject();
    fk::releaseLibraryLock(fk::pathFromUtf8(toStd(folder)), other);
    fk::acquireLibraryLock(fk::pathFromUtf8(toStd(folder)), other,
                           fk::epochToIsoUtc(fk::isoUtcToEpoch(fk::isoDateTimeNowUtc()) - 600));
    QString staleHost;
    auto sc2 = connect(app_, &AppController::libraryLockStale, this,
                       [&](const QString& host, const QString&, const QString&) { staleHost = host; });
    app_->openLibrary(folder);
    app_->waitIdle(300000);
    disconnect(sc2);
    QObject* staleDialog =
        window_ ? window_->findChild<QObject*>(QStringLiteral("staleLockDialog")) : nullptr;
    const bool asked = staleDialog && staleDialog->property("visible").toBool();
    const bool readOnlyBefore = app_->readOnly();
    QMetaObject::invokeMethod(window_, "closeDialogs");
    const bool tookOver = app_->takeOverLibrary();
    lock = app_->libraryLockInfo();
    check(QStringLiteral("U018 an abandoned lock is taken over only after asking"),
          staleHost == QLatin1String("other-computer") && asked && readOnlyBefore && tookOver &&
              !app_->readOnly() && lock.value("ours").toBool(),
          QStringLiteral("stale host %1, asked %2, read-only before %3, took over %4")
              .arg(staleHost)
              .arg(asked)
              .arg(readOnlyBefore)
              .arg(tookOver));

    // M-6: our own FrameKeeper on this computer crashed (its process is gone): opened for writing, not asked.
    // The same lock of another user of this computer is still asked about.
    // (another user first: the library ends up ours and writable, as the steps below expect)
    for (const bool sameUser : {false, true}) {
        app_->newProject();
        std::error_code rmEc;
        std::filesystem::remove(fk::libraryLockPath(fk::pathFromUtf8(toStd(folder))), rmEc);
        fk::LockOwner crashed = fk::thisLockOwner();
        crashed.pid = 999999999; // no such process
        if (!sameUser) crashed.user = "another-user";
        fk::acquireLibraryLock(fk::pathFromUtf8(toStd(folder)), crashed);
        int askedOwn = 0;
        auto sc3 = connect(app_, &AppController::libraryLockStale, this,
                           [&](const QString&, const QString&, const QString&) { ++askedOwn; });
        notes.clear();
        app_->openLibrary(folder);
        app_->waitIdle(300000);
        disconnect(sc3);
        QMetaObject::invokeMethod(window_, "closeDialogs");
        lock = app_->libraryLockInfo();
        const QString detail = QStringLiteral("asked %1, read-only %2, ours %3 | %4")
                                   .arg(askedOwn)
                                   .arg(app_->readOnly())
                                   .arg(lock.value("ours").toBool())
                                   .arg(notes.join(QLatin1String(" | ")));
        if (sameUser)
            check(QStringLiteral("M-6 a library left locked by our own FrameKeeper that ended on this "
                                 "computer opens for writing without asking"),
                  askedOwn == 0 && !app_->readOnly() && lock.value("ours").toBool(), detail);
        else
            check(QStringLiteral("M-6 the ended lock of another user of this computer is still asked about"),
                  askedOwn == 1 && app_->readOnly() && !lock.value("ours").toBool(), detail);
    }

    // a damaged catalog: offered a readable copy; restoring keeps the damaged file aside
    app_->newProject();
    {
        QFile f(catalog);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write("{ damaged");
    }
    QString offered;
    auto bc = connect(app_, &AppController::backupAvailable, this,
                      [&](const QString& path, const QString&, const QString&) { offered = path; });
    const bool openedDamaged = app_->openLibrary(folder);
    disconnect(bc);
    QMetaObject::invokeMethod(window_, "closeDialogs");
    const bool restored = !offered.isEmpty() && app_->restoreBackup(offered);
    app_->waitIdle(300000);
    const QStringList aside = QDir(folder).entryList({QStringLiteral("catalog.fkproj.damaged-*")});
    QFile asideFile(QDir(folder).filePath(aside.value(0)));
    const bool keptBytes = asideFile.open(QIODevice::ReadOnly) && asideFile.readAll() == "{ damaged";
    check(QStringLiteral(
              "U018 a damaged catalog is restored from a readable copy, the damaged file kept aside"),
          !openedDamaged && offered == folder && restored && app_->isLibrary() &&
              app_->counts().value("scans").toInt() == 1 && aside.size() == 1 && keptBytes &&
              app_->libraryMeta(itemId).value("rating") == 4,
          QStringLiteral("offered %1, restored %2, scans %3, aside %4")
              .arg(offered)
              .arg(restored)
              .arg(app_->counts().value("scans").toInt())
              .arg(aside.join(QLatin1Char(','))));

    // an old project imported into a new library: a copy; the project file is only read and still opens
    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    const QString old = QDir(d).filePath(QStringLiteral("old.fkproj"));
    app_->saveProjectAs(old);
    const int oldPrints = app_->counts().value("prints").toInt();
    const QString oldHash = sha(old);
    app_->newProject();
    const QVariantMap pre = app_->checkProjectImport(old, d, QStringLiteral("Imported"));
    ask(QStringLiteral("importLibrary"),
        QVariantMap{{"parent", d}, {"name", QStringLiteral("Imported")}, {"project", old}});
    const QString imported = QDir(d).filePath(QStringLiteral("Imported.fklibrary"));
    const bool importedOk = app_->isLibrary() && app_->libraryFolder() == imported &&
                            app_->counts().value("prints").toInt() == oldPrints;
    const bool unchanged = sha(old) == oldHash && !oldHash.isEmpty();
    app_->newProject();
    const bool oldOpens = app_->openProject(old) && !app_->isLibrary();
    app_->waitIdle(300000);
    check(QStringLiteral("U018 an old project is imported into a new library as a copy; the project file is "
                         "unchanged and still opens"),
          pre.value("ok").toBool() && pre.value("prints").toInt() == oldPrints && importedOk && unchanged &&
              oldOpens,
          QStringLiteral("pre-check %1 (%2), imported %3, unchanged %4, old opens %5")
              .arg(pre.value("ok").toBool())
              .arg(pre.value("error").toString())
              .arg(importedOk)
              .arg(unchanged)
              .arg(oldOpens));

    // unsaved work of a library is recovered into that library, unsaved
    app_->newProject();
    app_->openLibrary(imported);
    app_->waitIdle(300000);
    const QString impCatalog = QDir(imported).filePath(QStringLiteral("catalog.fkproj"));
    const QString impItem = app_->project().scans.empty() || app_->project().scans.front().items.empty()
                                ? QString()
                                : toQ(app_->project().scans.front().items.front().itemId);
    app_->setLibraryMeta(impItem, {{"rating", 3}});
    app_->writeRecovery();
    app_->newProject(); // what a crash looks like to the next session: the snapshot is still there
    QString snapFile;
    for (const QVariant& v : app_->recoverySnapshots())
        if (QDir::cleanPath(v.toMap().value("projectPath").toString()) == QDir::cleanPath(impCatalog))
            snapFile = v.toMap().value("file").toString();
    const bool recovered = !snapFile.isEmpty() && app_->recoverSnapshot(snapFile);
    app_->waitIdle(300000);
    check(QStringLiteral("U018 unsaved work of a library is recovered into the same library, unsaved"),
          recovered && app_->isLibrary() && app_->libraryFolder() == imported && app_->dirty() &&
              app_->libraryMeta(impItem).value("rating") == 3 &&
              app_->libraryLockInfo().value("ours").toBool(),
          QStringLiteral("snapshot %1, recovered %2, folder %3, dirty %4")
              .arg(snapFile)
              .arg(recovered)
              .arg(app_->libraryFolder())
              .arg(app_->dirty()));

    // Save As from a library writes a project file and leaves the library as saved
    const QString catalogBefore = sha(impCatalog);
    const QString copy = QDir(d).filePath(QStringLiteral("copy.fkproj"));
    const bool savedAs = app_->saveProjectAs(copy);
    check(
        QStringLiteral("U018 Save As from a library writes a project file; the library keeps its saved state "
                       "and is released"),
        savedAs && !app_->isLibrary() && app_->projectPath() == copy && !app_->dirty() &&
            sha(impCatalog) == catalogBefore &&
            !exists(QDir(imported).filePath(QStringLiteral("library.lock"))),
        QStringLiteral("saved %1, library %2, path %3")
            .arg(savedAs)
            .arg(app_->isLibrary())
            .arg(app_->projectPath()));

    disconnect(nc);
    app_->discardCurrentRecovery();
    app_->newProject();
}

void SelfTest::runHome() {
    const QString d = QDir(dir_).filePath(QStringLiteral("home"));
    QDir(d).removeRecursively();
    QDir().mkpath(d);
    auto settle = [] { waitFor([] { return false; }, 250); };
    auto visible = [&](const QString& name) {
        QQuickItem* i = findItem(name);
        return i && i->isVisible();
    };
    auto cards = [&] { return app_->libraryCards(); };
    auto card = [&](const QString& name) {
        for (const QVariant& v : cards())
            if (v.toMap().value("name").toString() == name) return v.toMap();
        return QVariantMap();
    };
    QMetaObject::invokeMethod(window_, "closeDialogs");
    app_->newProject();
    app_->setSetting(QStringLiteral("recentLibraries"), QStringList{});
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    settle();
    check(QStringLiteral("U019 a fresh start opens the Library workspace: the home page, no canvas"),
          defaultWorkspace_ == QLatin1String("library") && visible(QStringLiteral("homePage")) &&
              !visible(QStringLiteral("editWorkspace")) && cards().isEmpty(),
          QStringLiteral("fresh start %1, home %2, edit %3, cards %4")
              .arg(defaultWorkspace_)
              .arg(visible(QStringLiteral("homePage")))
              .arg(visible(QStringLiteral("editWorkspace")))
              .arg(cards().size()));
    snapshot(QStringLiteral("U019-home-empty"));

    // New Library from the home page, with the mouse
    QObject* dialog = window_->findChild<QObject*>(QStringLiteral("libraryDialog"));
    const bool clicked = click(findItem(QStringLiteral("homeNew")));
    settle();
    const bool dialogShown = dialog && dialog->property("visible").toBool();
    if (dialog) {
        dialog->setProperty("parentFolder", d);
        dialog->setProperty("name", QStringLiteral("Trip 2026"));
    }
    settle();
    click(findItem(QStringLiteral("libraryCreate")));
    app_->waitIdle(300000);
    settle();
    const QString trip = QDir(d).filePath(QStringLiteral("Trip 2026.fklibrary"));
    QVariantMap c = card(QStringLiteral("Trip 2026"));
    check(QStringLiteral(
              "U019 New Library on the home page (mouse) creates the library; its card shows it open"),
          clicked && dialogShown && app_->isLibrary() && app_->libraryFolder() == trip &&
              c.value("current").toBool() && c.value("folder").toString() == trip,
          QStringLiteral("clicked %1, dialog %2, library %3, card %4")
              .arg(clicked)
              .arg(dialogShown)
              .arg(app_->libraryFolder(), c.value("name").toString()));

    // scans, a save: the card shows the cover, the counts and the times
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    app_->importScans({scan_});
    app_->waitIdle(300000);
    settle();
    const int prints = app_->counts().value("prints").toInt();
    app_->saveProject();
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    settle();
    c = card(QStringLiteral("Trip 2026"));
    const QString cover = QDir(trip).filePath(QStringLiteral("cache/cover.jpg"));
    auto onDisk = fk::readLibraryManifest(fk::pathFromUtf8(toStd(trip)));
    check(QStringLiteral("U019 a saved library's card shows its cover, scan and print counts, opened and "
                         "modified times"),
          QFileInfo::exists(cover) && c.value("cover").toString().contains(QLatin1String("cover.jpg")) &&
              c.value("scans").toInt() == 1 && c.value("prints").toInt() == prints && prints > 0 &&
              !c.value("opened").toString().isEmpty() && !c.value("modified").toString().isEmpty() &&
              onDisk.ok() && onDisk->scanCount == 1 && onDisk->printCount == prints,
          QStringLiteral("cover %1, scans %2, prints %3/%4, opened %5, modified %6")
              .arg(QFileInfo::exists(cover))
              .arg(c.value("scans").toInt())
              .arg(c.value("prints").toInt())
              .arg(prints)
              .arg(c.value("opened").toString(), c.value("modified").toString()));
    snapshot(QStringLiteral("U019-home"));

    // a second library; then double-click the first one's card
    app_->newLibrary(d, QStringLiteral("Second"));
    app_->waitIdle(300000);
    // U020: with a library open the workspace shows its prints; "All Libraries" shows the home page
    QQuickItem* allLibraries = findItemIf(
        [](QQuickItem* i) { return i->objectName() == QLatin1String("allLibraries") && i->isVisible(); });
    if (allLibraries) click(allLibraries);
    settle();
    QQuickItem* tripCard = findItemIf([](QQuickItem* i) {
        return i->objectName() == QLatin1String("libraryCard") &&
               i->property("modelData").toMap().value("name").toString() == QLatin1String("Trip 2026");
    });
    if (tripCard) doubleClick(tripCard);
    app_->waitIdle(300000);
    settle();
    // U020: entering shows the library's prints in the Library workspace (U019 went to Edit Photos)
    check(QStringLiteral("U019 double-clicking a library's card opens it and shows its prints"),
          tripCard && app_->isLibrary() && app_->libraryFolder() == trip &&
              app_->settings().value("workspace").toString() == QLatin1String("library") &&
              visible(QStringLiteral("libraryView")) && !visible(QStringLiteral("homePage")) &&
              app_->counts().value("scans").toInt() == 1,
          QStringLiteral("card %1, library %2, workspace %3")
              .arg(tripCard != nullptr)
              .arg(app_->libraryFolder(), app_->settings().value("workspace").toString()));

    // rename: the name changes, the folder does not
    const bool renamed = app_->renameLibrary(trip, QStringLiteral("Trip 2026 — Kyoto"));
    auto m = fk::readLibraryManifest(fk::pathFromUtf8(toStd(trip)));
    check(QStringLiteral("U019 renaming a library changes its name everywhere, not its folder"),
          renamed && m.ok() && m->name == "Trip 2026 — Kyoto" && QFileInfo(trip).isDir() &&
              app_->projectName() == QStringLiteral("Trip 2026 — Kyoto") &&
              !card(QStringLiteral("Trip 2026 — Kyoto")).isEmpty(),
          QStringLiteral("renamed %1, title %2").arg(renamed).arg(app_->projectName()));

    // Remove from List keeps the folder; a library whose folder is gone shows as missing
    const QString second = QDir(d).filePath(QStringLiteral("Second.fklibrary"));
    app_->forgetLibrary(second);
    const bool forgotten = card(QStringLiteral("Second")).isEmpty() && QFileInfo(second).isDir();
    app_->newLibrary(d, QStringLiteral("Gone"));
    app_->waitIdle(300000);
    app_->openLibrary(trip);
    app_->waitIdle(300000);
    QDir().rename(QDir(d).filePath(QStringLiteral("Gone.fklibrary")),
                  QDir(d).filePath(QStringLiteral("moved")));
    settle();
    const QVariantMap gone = card(QStringLiteral("Gone"));
    check(QStringLiteral("U019 Remove from List keeps the folder; a library whose folder is gone shows as "
                         "missing"),
          forgotten && !gone.isEmpty() && !gone.value("exists").toBool(),
          QStringLiteral("forgotten %1, gone card %2, exists %3")
              .arg(forgotten)
              .arg(!gone.isEmpty())
              .arg(gone.value("exists").toBool()));

    // G and D switch the workspaces; editing keys do nothing in the Library workspace
    QQuickItem* canvas = qobject_cast<QQuickItem*>(findCanvas());
    if (canvas) canvas->forceActiveFocus();
    settle();
    key(Qt::Key_G, Qt::NoModifier, true, QStringLiteral("g"));
    key(Qt::Key_G, Qt::NoModifier, false, QStringLiteral("g"));
    settle();
    const bool toLibrary = app_->settings().value("workspace").toString() == QLatin1String("library") &&
                           (visible(QStringLiteral("homePage")) || visible(QStringLiteral("libraryView")));
    const QString modeBefore = canvas ? canvas->property("mode").toString() : QString();
    key(Qt::Key_3, Qt::NoModifier, true, QStringLiteral("3"));
    key(Qt::Key_3, Qt::NoModifier, false, QStringLiteral("3"));
    settle();
    const bool keysIdle = canvas && canvas->property("mode").toString() == modeBefore;
    key(Qt::Key_D, Qt::NoModifier, true, QStringLiteral("d"));
    key(Qt::Key_D, Qt::NoModifier, false, QStringLiteral("d"));
    settle();
    const bool toEdit = app_->settings().value("workspace").toString() == QLatin1String("edit") &&
                        visible(QStringLiteral("editWorkspace"));
    check(
        QStringLiteral("U019 G and D switch between Library and Edit Photos; editing keys do nothing in the "
                       "Library workspace"),
        toLibrary && keysIdle && toEdit,
        QStringLiteral("G %1, keys idle %2 (mode %3), D %4")
            .arg(toLibrary)
            .arg(keysIdle)
            .arg(modeBefore)
            .arg(toEdit));

    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    app_->newProject();
}

void SelfTest::runLibraryGrid() {
    const QString d = QDir(dir_).filePath(QStringLiteral("grid"));
    QDir(d).removeRecursively();
    QDir().mkpath(d + QStringLiteral("/roll1"));
    QDir().mkpath(d + QStringLiteral("/roll2"));
    auto settle = [] { waitFor([] { return false; }, 300); };
    auto visible = [&](const QString& name) {
        QQuickItem* i = findItem(name);
        return i && i->isVisible();
    };
    auto press = [&](int k, const QString& text) {
        key(k, Qt::NoModifier, true, text);
        key(k, Qt::NoModifier, false, text);
        settle();
    };
    auto cellOf = [&](const QString& id) {
        return findItemIf([&](QQuickItem* i) {
            return i->objectName() == QLatin1String("libraryCell") &&
                   i->property("entryId").toString() == id && i->isVisible();
        });
    };
    auto cells = [&] {
        int n = 0;
        findItemIf([&](QQuickItem* i) {
            if (i->objectName() == QLatin1String("libraryCell")) ++n;
            return false;
        });
        return n;
    };
    auto grid = [&] { return qobject_cast<QAbstractItemModel*>(app_->libraryGridObj()); };
    auto idAt = [&](int row) {
        QAbstractItemModel* m = grid();
        return m ? m->data(m->index(row, 0), Qt::UserRole + 1).toString() : QString();
    };
    auto shown = [&] { return grid() ? grid()->rowCount() : 0; };
    auto meta = [&](const QString& id, const char* k) { return app_->libraryMeta(id).value(k); };

    // twelve small scans (the fixture at a quarter of its size, 8-bit) in two folders
    fk::ImageInfo info;
    auto full = fk::readImageFile(fk::pathFromUtf8(toStd(scan_)), &info);
    if (!full) {
        skip(QStringLiteral("U020 library grid"), QStringLiteral("the scan cannot be read"));
        return;
    }
    const int k = 4;
    auto small = fk::ImageBuffer::create(full->width() / k, full->height() / k, full->channels(), 8);
    if (!small) return;
    for (int64_t y = 0; y < small->height(); ++y)
        for (int64_t x = 0; x < small->width(); ++x)
            for (int c = 0; c < full->channels(); ++c) {
                uint32_t sum = 0;
                for (int dy = 0; dy < k; ++dy)
                    for (int dx = 0; dx < k; ++dx)
                        sum += full->sample16(x * k + dx, y * k + dy, c);
                small->row(y)[x * full->channels() + c] = static_cast<uint8_t>(sum / (k * k) / 257);
            }
    QStringList files;
    for (int i = 1; i <= 12; ++i) {
        const QString f = QDir(d).filePath(
            QStringLiteral("roll%1/s%2.tif").arg(i <= 7 ? 1 : 2).arg(i, 2, 10, QLatin1Char('0')));
        fk::WriteOptions o;
        o.bits = 8;
        o.dpiX = o.dpiY = info.dpiX > 0 ? info.dpiX / k : 75;
        auto sink = fk::createSink(fk::pathFromUtf8(toStd(f)), o);
        if (sink && (*sink)->begin({small->width(), small->height()}, small->channels(), 8).ok() &&
            (*sink)->writeRows(small->row(0), small->height(), small->rowBytes()).ok() &&
            (*sink)->finish().ok())
            files << f;
    }
    QMetaObject::invokeMethod(window_, "closeDialogs");
    app_->newProject();
    app_->newLibrary(d, QStringLiteral("Grid"));
    const QString folder = app_->libraryFolder();
    app_->importFolder(QUrl::fromLocalFile(d + QStringLiteral("/roll1")));
    app_->importFolder(QUrl::fromLocalFile(d + QStringLiteral("/roll2")));
    app_->waitIdle(600000);
    const int prints = app_->counts().value("prints").toInt();
    app_->saveProject();
    window_->setProperty("homeShown", false);
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
    settle();
    const int printRows = shown();
    app_->setLibraryView(QStringLiteral("show"), QStringLiteral("scans"));
    settle();
    const int scanRows = shown();
    app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
    settle();
    check(QStringLiteral(
              "U020 inside a library: its prints in a grid, its scans as a second list, with counts"),
          files.size() == 12 && visible(QStringLiteral("libraryView")) &&
              visible(QStringLiteral("libraryInfo")) && printRows == prints && prints >= 12 && scanRows == 12,
          QStringLiteral("files %1, prints %2 (rows %3), scan rows %4")
              .arg(files.size())
              .arg(prints)
              .arg(printRows)
              .arg(scanRows));
    snapshot(QStringLiteral("U020-grid"));

    // reopening: thumbnails from the library's cache, only the selected scan decoded; only cells on screen
    // exist. The window is made small enough that the library is larger than the screen whatever the scan's
    // print count (the release workflow's scan has two prints per quarter-size copy: 24 cells fit at
    // 1440×900).
    const QSize windowBefore = window_->size();
    window_->resize(1100, 700);
    auto cellScans = [&] {
        QSet<QString> ids;
        findItemIf([&](QQuickItem* i) {
            if (i->objectName() == QLatin1String("libraryCell")) ids.insert(i->property("scanId").toString());
            return false;
        });
        return static_cast<int>(ids.size());
    };
    app_->newProject();
    int before = app_->previewDecodes();
    app_->openLibrary(folder);
    window_->setProperty("homeShown", false);
    settle();
    waitFor([] { return false; }, 1500);
    app_->waitIdle(300000);
    const int cachedDecodes = app_->previewDecodes() - before;
    const int cellCount = cells();
    QDir(QDir(folder).filePath(QStringLiteral("cache/thumbs"))).removeRecursively();
    app_->newProject();
    before = app_->previewDecodes();
    app_->openLibrary(folder);
    window_->setProperty("homeShown", false);
    settle();
    waitFor([] { return false; }, 1500);
    app_->waitIdle(300000);
    const int coldDecodes = app_->previewDecodes() - before;
    const int onScreenScans = cellScans();
    window_->resize(windowBefore);
    settle();
    check(
        QStringLiteral(
            "U020 a library opens without decoding every scan: from its cache only the selected one, "
            "without it only those on screen; only on-screen cells exist"),
        cachedDecodes <= 1 && coldDecodes <= onScreenScans + 1 && coldDecodes < 12 && cellCount > 0 &&
            cellCount < prints,
        QStringLiteral("decodes with cache %1, without %2 (of 12 scans, %3 on screen); cells %4 of %5 prints")
            .arg(cachedDecodes)
            .arg(coldDecodes)
            .arg(onScreenScans)
            .arg(cellCount)
            .arg(prints));

    // keys: stars, colour labels, pick / reject / unflag on the selected print
    const QString a = idAt(0), b = idAt(1), c = idAt(2), last = idAt(shown() - 1);
    QQuickItem* gridItem = findItem(QStringLiteral("libraryGrid"));
    if (QQuickItem* cell = cellOf(a)) click(cell);
    settle();
    press(Qt::Key_4, QStringLiteral("4"));
    press(Qt::Key_6, QStringLiteral("6"));
    press(Qt::Key_P, QStringLiteral("p"));
    if (QQuickItem* cell = cellOf(b)) click(cell);
    settle();
    press(Qt::Key_2, QStringLiteral("2"));
    press(Qt::Key_X, QStringLiteral("x"));
    if (QQuickItem* cell = cellOf(c)) click(cell);
    settle();
    press(Qt::Key_P, QStringLiteral("p"));
    press(Qt::Key_U, QStringLiteral("u"));
    app_->librarySelect(a);
    app_->libraryApply({{"textLabels", QStringList{QStringLiteral("beach")}}});
    check(QStringLiteral("U020 keys rate (0–5), colour (6–9), pick, reject and unflag the selected print"),
          meta(a, "rating").toInt() == 4 && meta(a, "colorLabel").toString() == QLatin1String("red") &&
              meta(a, "pick").toString() == QLatin1String("picked") && meta(b, "rating").toInt() == 2 &&
              meta(b, "pick").toString() == QLatin1String("rejected") &&
              meta(c, "pick").toString() == QLatin1String("none") && app_->dirty(),
          QStringLiteral("a %1★ %2 %3; b %4★ %5; c %6")
              .arg(meta(a, "rating").toInt())
              .arg(meta(a, "colorLabel").toString(), meta(a, "pick").toString())
              .arg(meta(b, "rating").toInt())
              .arg(meta(b, "pick").toString(), meta(c, "pick").toString()));

    // A-Q-H3: leaving the text labels field with nothing typed writes nothing; a real edit is the shown
    // print's labels (the field shows only that print's) — it copied them onto every selected print
    {
        app_->setLibraryMeta(b, {{"textLabels", QStringList{QStringLiteral("dune")}}});
        app_->librarySelect(a);
        app_->librarySelect(b, false, true); // a and b selected, b shown in the information panel
        settle();
        QQuickItem* labels = findItem(QStringLiteral("infoLabels"));
        auto labelsOf = [&](const QString& id) {
            return meta(id, "textLabels").toStringList().join(QStringLiteral(","));
        };
        if (labels) labels->forceActiveFocus();
        settle();
        if (gridItem) gridItem->forceActiveFocus();
        settle();
        const QString leftA = labelsOf(a), leftB = labelsOf(b);
        if (labels) {
            labels->forceActiveFocus();
            labels->setProperty("text", QStringLiteral("dune, sea "));
        }
        settle();
        if (gridItem) gridItem->forceActiveFocus();
        settle();
        const QString editA = labelsOf(a), editB = labelsOf(b);
        check(QStringLiteral(
                  "A-Q-H3 text labels: leaving the field unchanged writes nothing; an edit changes the "
                  "labels of the print shown, not of every selected print"),
              labels && app_->selectedItemIds().size() >= 2 && leftA == QLatin1String("beach") &&
                  leftB == QLatin1String("dune") && editA == QLatin1String("beach") &&
                  editB == QLatin1String("dune,sea"),
              QStringLiteral("selected %1; after leaving: a '%2', b '%3'; after editing: a '%4', b '%5'")
                  .arg(app_->selectedItemIds().size())
                  .arg(leftA, leftB, editA, editB));
    }

    // A-Q-M11: the ⋯ button of a cell that is not the current one stays shown while the pointer is on it
    {
        QQuickItem* cellC = cellOf(c);
        QQuickItem* more = cellC ? findItemIf([&](QQuickItem* i) {
            return cellC->isAncestorOf(i) && i->property("iconName").toString() == QLatin1String("more");
        })
                                 : nullptr;
        bool onCell = false;
        int hiddenSamples = -1;
        if (cellC && more && app_->currentItemId() != c) {
            hover(cellC, QPointF(cellC->width() / 2, cellC->height() / 3));
            settle();
            onCell = more->isVisible();
            hover(more, QPointF(more->width() / 2, more->height() / 2));
            hiddenSamples = 0;
            for (int k = 0; k < 8; ++k) {
                waitFor([] { return false; }, 40);
                if (!more->isVisible()) ++hiddenSamples;
            }
            hover(cellC, QPointF(2, 2));
            if (gridItem) hover(gridItem, QPointF(gridItem->width() - 4, gridItem->height() - 4));
        }
        check(QStringLiteral("A-Q-M11 a library cell's ⋯ button stays shown while the pointer is on it"),
              onCell && hiddenSamples == 0,
              QStringLiteral("shown over the cell %1, hidden in %2 of 8 samples over the button")
                  .arg(onCell)
                  .arg(hiddenSamples));
    }

    // sort and filter
    app_->setLibraryView(QStringLiteral("sort"), QStringLiteral("rating"));
    app_->setLibraryView(QStringLiteral("descending"), true);
    settle();
    const bool sorted = idAt(0) == a && idAt(1) == b;
    app_->setLibraryView(QStringLiteral("minRating"), 3);
    const int byRating = shown();
    app_->setLibraryView(QStringLiteral("minRating"), 0);
    app_->setLibraryView(QStringLiteral("pick"), QStringLiteral("rejected"));
    const int byPick = shown();
    app_->setLibraryView(QStringLiteral("pick"), QStringLiteral("any"));
    app_->setLibraryView(QStringLiteral("color"), QStringLiteral("red"));
    const int byColor = shown();
    app_->setLibraryView(QStringLiteral("color"), QStringLiteral("any"));
    app_->setLibraryView(QStringLiteral("text"), QStringLiteral("BEACH"));
    const int byText = shown();
    app_->setLibraryView(QStringLiteral("text"), QString());
    check(
        QStringLiteral("U020 sorting by rating (descending) and filtering by rating, pick, colour and text"),
        sorted && byRating == 1 && byPick == 1 && byColor == 1 && byText == 1 && shown() == prints,
        QStringLiteral("first %1/%2, rating≥3 %3, rejected %4, red %5, text %6")
            .arg(idAt(0) == a)
            .arg(idAt(1) == b)
            .arg(byRating)
            .arg(byPick)
            .arg(byColor)
            .arg(byText));

    // information: unknown is unknown, the capture time is not the scan date
    const QVariantMap inf = app_->libraryInfo(a);
    check(QStringLiteral(
              "U020 the information panel says unknown for what the scan does not record; the capture "
              "time is never the scan date"),
          inf.value("captured").toString().isEmpty() && !inf.value("pixels").toString().isEmpty() &&
              !inf.value("fileBytes").toString().isEmpty() &&
              inf.value("library").toString() == QLatin1String("Grid") &&
              inf.value("fileName").toString().endsWith(QLatin1String(".tif")),
          QStringLiteral("captured '%1', scanned '%2', pixels %3, size %4, dpi %5")
              .arg(inf.value("captured").toString(), inf.value("scanned").toString(),
                   inf.value("pixels").toString(), inf.value("fileBytes").toString(),
                   inf.value("dpi").toString()));

    // manual order; everything kept after saving and reopening (labels and order in the catalog, the sort in
    // library.json)
    app_->libraryMove(last, QStringLiteral("first"));
    settle();
    const bool movedFirst =
        idAt(0) == last && app_->libraryView().value("sort").toString() == QLatin1String("manual");
    app_->saveProject();
    app_->newProject();
    app_->openLibrary(folder);
    window_->setProperty("homeShown", false);
    settle();
    check(
        QStringLiteral("U020 manual order, ratings, labels and the sort are kept after saving and reopening"),
        movedFirst && idAt(0) == last &&
            app_->libraryView().value("sort").toString() == QLatin1String("manual") &&
            meta(a, "rating").toInt() == 4 &&
            meta(a, "textLabels").toStringList() == QStringList{QStringLiteral("beach")},
        QStringLiteral("moved %1, first after reopening %2, sort %3")
            .arg(movedFirst)
            .arg(idAt(0) == last)
            .arg(app_->libraryView().value("sort").toString()));

    // scans → their prints; a folder
    app_->setLibraryView(QStringLiteral("show"), QStringLiteral("scans"));
    settle();
    const QString scan0 = idAt(0);
    int scanPrints = 0;
    for (const auto& s : app_->project().scans)
        if (toQ(s.scanId) == scan0) scanPrints = static_cast<int>(s.items.size());
    if (QQuickItem* cell = cellOf(scan0)) doubleClick(cell);
    settle();
    const bool scanToPrints = app_->libraryView().value("show").toString() == QLatin1String("prints") &&
                              app_->libraryView().value("scanId").toString() == scan0 &&
                              shown() == scanPrints;
    app_->setLibraryView(QStringLiteral("scanId"), QString());
    app_->setLibraryView(QStringLiteral("show"), QStringLiteral("scans"));
    app_->setLibraryView(QStringLiteral("folder"), d + QStringLiteral("/roll2"));
    const int roll2 = shown();
    app_->setLibraryView(QStringLiteral("folder"), QString());
    app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
    check(QStringLiteral("U020 a scan opens its prints (parent and children); a folder shows only its scans"),
          scanToPrints && roll2 == 5 && app_->libraryFolders().size() == 2,
          QStringLiteral("scan → prints %1 (%2), roll2 %3, folders %4")
              .arg(scanToPrints)
              .arg(scanPrints)
              .arg(roll2)
              .arg(app_->libraryFolders().size()));

    // one at a time (E), → next; double-click edits in Edit Photos; G returns to the same print
    app_->setLibraryView(QStringLiteral("sort"), QStringLiteral("added"));
    app_->librarySelect(idAt(0));
    if (gridItem) gridItem->forceActiveFocus();
    settle();
    press(Qt::Key_E, QStringLiteral("e"));
    const bool single = visible(QStringLiteral("librarySingle"));
    const QString beforeStep = app_->currentItemId();
    press(Qt::Key_Right, QString());
    const bool stepped = app_->currentItemId() == idAt(1);
    const QString stepInfo = QStringLiteral("%1 → %2, expected %3")
                                 .arg(beforeStep.left(8), app_->currentItemId().left(8), idAt(1).left(8));
    press(Qt::Key_G, QStringLiteral("g"));
    const QString target = idAt(2);
    if (QQuickItem* cell = cellOf(target)) doubleClick(cell);
    settle();
    const bool edited = app_->settings().value("workspace").toString() == QLatin1String("edit") &&
                        app_->currentItemId() == target;
    press(Qt::Key_G, QStringLiteral("g"));
    const bool back = app_->settings().value("workspace").toString() == QLatin1String("library") &&
                      visible(QStringLiteral("libraryGrid")) && app_->currentItemId() == target && gridItem &&
                      gridItem->property("currentIndex").toInt() == 2;
    check(QStringLiteral(
              "U020 E shows one print at a time and → moves on; double-click edits the print; G returns "
              "to the grid with the same print selected"),
          single && stepped && edited && back,
          QStringLiteral("single %1, → %2 (%5), edit %3, back %4")
              .arg(single)
              .arg(stepped)
              .arg(edited)
              .arg(back)
              .arg(stepInfo));

    // an edit in Edit Photos is recorded for the edit-time and edit-count sorts
    const int editsBefore = meta(target, "editCount").toInt();
    bool reviewed = false;
    for (const auto& s : app_->project().scans)
        for (const auto& it : s.items)
            if (toQ(it.itemId) == target) reviewed = it.reviewed;
    app_->setReviewed(target, !reviewed);
    check(QStringLiteral("U020 an edit records the print's edit time and count"),
          meta(target, "editCount").toInt() == editsBefore + 1 &&
              !meta(target, "editedAt").toString().isEmpty(),
          QStringLiteral("edits %1 → %2").arg(editsBefore).arg(meta(target, "editCount").toInt()));

    // Thumbnails asked for by QML's image loader thread (Image.asynchronous: home page, grid, single view)
    // are read on the UI thread. When the QML engine is destroyed at quit, the UI thread waits for that
    // loader thread; a request that waits for the UI thread without a way out then never returns and
    // FrameKeeper hangs on quit (macOS CI, PR #34: the app stopped for 83 minutes after "self-test passed").
    {
        QString thumbId;
        QImage direct;
        for (const auto& s : app_->project().scans)
            for (const auto& it : s.items)
                if (direct.isNull()) {
                    thumbId = QStringLiteral("print/") + toQ(it.itemId);
                    direct = app_->thumbnail(thumbId);
                }
        ThumbProvider provider(app_);
        // 1. the UI thread runs its event loop: the loader thread gets the same picture as a direct read
        QImage served;
        std::atomic<bool> servedDone{false};
        std::thread reader([&] {
            served = provider.requestImage(thumbId, nullptr, QSize());
            servedDone = true;
        });
        waitFor([&] { return servedDone.load(); }, 5000);
        reader.join();
        const bool same = !direct.isNull() && served == direct;
        // 2. the UI thread runs no events (as inside the engine's destructor): told to stop, the request
        // gives up
        std::atomic<bool> gaveUp{false};
        std::thread waiting([&] {
            provider.requestImage(thumbId, nullptr, QSize());
            gaveUp = true;
        });
        QThread::msleep(200);
        provider.stopServing();
        QElapsedTimer t;
        t.start();
        while (!gaveUp.load() && t.elapsed() < 3000)
            QThread::msleep(10);
        const bool released = gaveUp.load();
        const qint64 ms = t.elapsed();
        // a request that did not give up is still waiting for the UI thread: serve it so the check itself can
        // end
        if (!released) waitFor([&] { return gaveUp.load(); }, 5000);
        waiting.join();
        check(QStringLiteral(
                  "U020 a thumbnail request from the image loader thread gets the thumbnail, and gives "
                  "up when the app quits (quitting while thumbnails load never hangs)"),
              same && released,
              QStringLiteral("same picture %1 (%2×%3), gave up %4 (%5 ms after stop)")
                  .arg(same)
                  .arg(direct.width())
                  .arg(direct.height())
                  .arg(released)
                  .arg(ms));
    }

    app_->discardCurrentRecovery();
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    app_->newProject();
}

void SelfTest::runWorkspaces() {
    const QString d = QDir(dir_).filePath(QStringLiteral("workspaces"));
    QDir(d).removeRecursively();
    QDir().mkpath(d);
    auto settle = [] { waitFor([] { return false; }, 300); };
    auto visible = [&](const QString& name) {
        QQuickItem* i = findItem(name);
        return i && i->isVisible();
    };
    auto press = [&](int k, const QString& text) {
        key(k, Qt::NoModifier, true, text);
        key(k, Qt::NoModifier, false, text);
        settle();
    };
    auto ask = [&](const QString& action, const QVariant& url) {
        QMetaObject::invokeMethod(window_, "replaceProject", Q_ARG(QVariant, action), Q_ARG(QVariant, url));
        QCoreApplication::processEvents();
        app_->waitIdle(300000);
        settle();
    };
    QMetaObject::invokeMethod(window_, "closeDialogs");
    app_->newProject();
    app_->waitIdle(300000);

    // A1 (UX-05): a new library → import → grid / single → filter and sort → edit → back to the same print
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    ask(QStringLiteral("newLibrary"), QVariantMap{{"parent", d}, {"name", QStringLiteral("Flow")}});
    const bool created = app_->isLibrary() && visible(QStringLiteral("libraryView"));
    app_->importScans({scan_});
    app_->waitIdle(300000);
    settle();
    QAbstractItemModel* grid = qobject_cast<QAbstractItemModel*>(app_->libraryGridObj());
    auto idAt = [&](int row) {
        return grid ? grid->data(grid->index(row, 0), Qt::UserRole + 1).toString() : QString();
    };
    const int prints = grid ? grid->rowCount() : 0;
    QQuickItem* gridItem = findItem(QStringLiteral("libraryGrid"));
    if (gridItem) gridItem->forceActiveFocus();
    press(Qt::Key_E, QStringLiteral("e"));
    const bool single = visible(QStringLiteral("librarySingle"));
    press(Qt::Key_G, QStringLiteral("g"));
    app_->setLibraryView(QStringLiteral("sort"), QStringLiteral("file_name"));
    app_->setLibraryView(QStringLiteral("descending"), true);
    const QString pick = idAt(1);
    QQuickItem* cell = findItemIf([&](QQuickItem* i) {
        return i->objectName() == QLatin1String("libraryCell") && i->property("entryId").toString() == pick &&
               i->isVisible();
    });
    if (cell) doubleClick(cell);
    settle();
    const bool inEdit = app_->settings().value("workspace").toString() == QLatin1String("edit") &&
                        visible(QStringLiteral("editWorkspace")) && app_->currentItemId() == pick;
    // A-Q-M1: the print opened from the grid is edited with the keys: the canvas has them (Space pans), the
    // hidden grid does not (Down changed the print)
    QQuickItem* canvasItem = qobject_cast<QQuickItem*>(findCanvas());
    const QString openedId = app_->currentItemId();
    press(Qt::Key_Down, QString());
    const bool downKept = app_->currentItemId() == openedId;
    key(Qt::Key_Space, Qt::NoModifier, true, QStringLiteral(" "));
    const bool spacePans = canvasItem && canvasItem->property("spaceHeld").toBool();
    key(Qt::Key_Space, Qt::NoModifier, false, QStringLiteral(" "));
    check(QStringLiteral(
              "A-Q-M1 a print opened from the library grid: the canvas has the keys (Space pans, the "
              "hidden grid no longer changes the print)"),
          canvasItem && canvasItem->hasActiveFocus() && downKept && spacePans,
          QStringLiteral("canvas focus %1, Down kept the print %2, Space pans %3, focus in %4")
              .arg(canvasItem && canvasItem->hasActiveFocus())
              .arg(downKept)
              .arg(spacePans)
              .arg(window_->activeFocusItem()
                       ? QString::fromLatin1(window_->activeFocusItem()->metaObject()->className())
                       : QStringLiteral("nothing")));
    press(Qt::Key_G, QStringLiteral("g"));
    const bool backSame = visible(QStringLiteral("libraryGrid")) && app_->currentItemId() == pick &&
                          gridItem && gridItem->property("currentIndex").toInt() == 1;
    check(QStringLiteral(
              "U021 a new library: import, grid and single view, sort, edit a print, back to the same "
              "print (A1)"),
          created && prints >= 1 && single && inEdit && backSame,
          QStringLiteral("created %1, prints %2, single %3, edit %4, back %5")
              .arg(created)
              .arg(prints)
              .arg(single)
              .arg(inEdit)
              .arg(backSame));

    // switching workspaces is a change of view: zoom, position, boundaries, unsaved changes and jobs stay
    press(Qt::Key_D, QStringLiteral("d"));
    QObject* canvas = findCanvas();
    if (canvas) QMetaObject::invokeMethod(canvas, "zoomTo", Q_ARG(double, 100.0));
    if (canvas) QMetaObject::invokeMethod(canvas, "centerOnRelative", Q_ARG(double, 0.3), Q_ARG(double, 0.6));
    settle();
    const double zoom = canvas ? canvas->property("zoomPercent").toDouble() : -1;
    const QRectF view = canvas ? canvas->property("navigatorView").toRectF() : QRectF();
    const QString itemId = app_->currentItemId();
    auto corner0 = [&] {
        for (const auto& s : app_->project().scans)
            for (const auto& it : s.items)
                if (toQ(it.itemId) == itemId) return QPointF(it.outer.quad.p[0].x, it.outer.quad.p[0].y);
        return QPointF();
    };
    const QPointF before = corner0();
    app_->setOuterNumeric(itemId, 0, before.x() + 3, before.y() + 2);
    const QPointF edited = corner0();
    const bool dirtyBefore = app_->dirty();
    // the job may also finish during the switch: then it must have finished (files written), not been dropped
    int written = 0;
    auto exportDone = connect(app_, &AppController::exportFinished, this,
                              [&](const QString&, int w, int) { written += w; });
    app_->jobRunner()->setTestDelayMs(1500); // U038a: held back however fast the export is
    app_->exportImageAreas({itemId}); // a job running while the workspace changes (detecting again would
                                      // replace the edited print, by design)
    const int jobsBefore = app_->replaceInfo().value("jobs").toInt();
    press(Qt::Key_G, QStringLiteral("g"));
    const int jobsInLibrary = app_->replaceInfo().value("jobs").toInt() + (written > 0 ? 1 : 0);
    press(Qt::Key_D, QStringLiteral("d"));
    app_->jobRunner()->setTestDelayMs(0);
    settle();
    const bool same =
        canvas && qAbs(canvas->property("zoomPercent").toDouble() - zoom) < 0.01 &&
        (canvas->property("navigatorView").toRectF().center() - view.center()).manhattanLength() < 0.01;
    app_->waitIdle(300000);
    disconnect(exportDone);
    check(QStringLiteral(
              "U021 switching workspaces keeps the zoom, the position, the selection, unsaved changes and "
              "running jobs"),
          same && dirtyBefore && app_->dirty() && app_->currentItemId() == itemId && edited != before &&
              corner0() == edited && (jobsBefore == 0 || jobsInLibrary >= 1),
          QStringLiteral("zoom %1 → %2, view kept %3, dirty %4, selection kept %5, jobs %6 → %7, edited %8")
              .arg(zoom)
              .arg(canvas ? canvas->property("zoomPercent").toDouble() : -1)
              .arg(same)
              .arg(app_->dirty())
              .arg(app_->currentItemId() == itemId)
              .arg(jobsBefore)
              .arg(jobsInLibrary)
              .arg(corner0() == edited && edited != before));

    // ---- A-Q (QML audit, U039d): Edit Photos — filmstrip selection, focus after a click, what QML reads
    {
        QObject* cv = findCanvas();
        std::vector<QString> order;
        for (const auto& s : app_->project().scans)
            for (const auto& it : s.items)
                order.push_back(toQ(it.itemId));
        auto cellOf = [&](const QString& id) {
            QQuickItem* strip = findItem(QStringLiteral("filmstrip"));
            return findItemIf([&](QQuickItem* i) {
                return strip && strip->isAncestorOf(i) && i->inherits("QQuickAbstractButton") &&
                       i->isVisible() && i->property("itemId").toString() == id;
            });
        };
        auto modClick = [&](QQuickItem* c, Qt::KeyboardModifiers m) {
            if (!c) return;
            const QPointF mid(c->width() / 2, c->height() / 3);
            mouse(c, mid, QEvent::MouseButtonPress, m);
            mouse(c, mid, QEvent::MouseButtonRelease, m);
            settle();
        };
        auto selected = [&] { return static_cast<int>(app_->selectedItemIds().size()); };
        // H1: Shift-click extends, Ctrl/⌘-click toggles (each ended with one print selected)
        if (order.size() >= 3) {
            app_->selectItem(order[0]);
            settle();
            modClick(cellOf(order[1]), Qt::ShiftModifier);
            const int afterShift = selected();
            modClick(cellOf(order[2]), Qt::ControlModifier);
            const int afterCtrl = selected();
            modClick(cellOf(order[2]), Qt::ControlModifier);
            const int afterCtrlAgain = selected();
            check(
                QStringLiteral(
                    "A-Q-H1 filmstrip: Shift-click selects the range, Ctrl/⌘-click adds and removes "
                    "a print (mouse)"),
                afterShift == 2 && afterCtrl == 3 && afterCtrlAgain == 2,
                QStringLiteral("selected after Shift-click %1 (expected 2), Ctrl-click %2 (3), again %3 (2)")
                    .arg(afterShift)
                    .arg(afterCtrl)
                    .arg(afterCtrlAgain));
            app_->selectItem(itemId);
            settle();
        } else {
            skip(QStringLiteral(
                     "A-Q-H1 filmstrip: Shift-click selects the range, Ctrl/⌘-click adds and removes "
                     "a print (mouse)"),
                 QStringLiteral("the scan has fewer than three prints"));
        }

        // M2: a clicked check box keeps no keyboard focus — Space pans instead of ticking it again
        app_->setSetting(QStringLiteral("rightTab"), 0);
        settle();
        QQuickItem* rev = findItem(QStringLiteral("reviewedCheck"));
        if (QQuickItem* geo = sectionByKey(QStringLiteral("right.boundaries.geometry")))
            geo->setProperty("expanded", true); // U032: folded by default
        if (rev)
            for (QQuickItem* p = rev->parentItem(); p; p = p->parentItem())
                if (p->inherits("QQuickFlickable")) { // into view
                    const double y =
                        rev->mapToItem(p->property("contentItem").value<QQuickItem*>(), QPointF(0, 0)).y();
                    p->setProperty("contentY", std::max(0.0, y - p->height() / 2));
                    settle();
                    break;
                }
        auto reviewedNow = [&] { return app_->item(toStd(itemId)) && app_->item(toStd(itemId))->reviewed; };
        const bool r0 = reviewedNow();
        const bool clicked = click(rev);
        settle();
        const bool r1 = reviewedNow();
        key(Qt::Key_Space, Qt::NoModifier, true, QStringLiteral(" "));
        key(Qt::Key_Space, Qt::NoModifier, false, QStringLiteral(" "));
        settle();
        const bool r2 = reviewedNow();
        check(QStringLiteral(
                  "A-Q-M2 a clicked check box keeps no keyboard focus: Space afterwards does not tick it "
                  "again"),
              clicked && r1 != r0 && r2 == r1,
              QStringLiteral("clicked %1, reviewed %2 → %3 → after Space %4")
                  .arg(clicked)
                  .arg(r0)
                  .arg(r1)
                  .arg(r2));
        app_->setReviewed(itemId, r0);

        // P3: one edit builds the current print's map (and plans its export) once, not once per binding
        const int builds0 = app_->currentItemBuilds();
        app_->setReviewed(itemId, !r0);
        QCoreApplication::processEvents();
        const int builds = app_->currentItemBuilds() - builds0;
        app_->setReviewed(itemId, r0);
        check(
            QStringLiteral("A-Q-P3 one edit builds the current print's data (with its export plan) once for "
                           "every view that shows it"),
            builds == 1, QStringLiteral("%1 builds").arg(builds));

        // P4: the navigator reads its picture again only when the scan's picture changes, and not while
        // hidden
        cv->setProperty("mode", QStringLiteral("scan"));
        QMetaObject::invokeMethod(cv, "zoomTo", Q_ARG(double, 100.0));
        settle();
        QQuickItem* nav = findItem(QStringLiteral("navigatorImage"));
        const QString src0 = nav ? nav->property("source").toString() : QString();
        const fk::ItemRecord* rec = app_->item(toStd(itemId));
        if (rec) app_->setOuterNumeric(itemId, 0, rec->outer.quad.p[0].x + 1, rec->outer.quad.p[0].y);
        settle();
        const QString src1 = nav ? nav->property("source").toString() : QString();
        // Scott 2026-12-18: the navigator collapses to a button and floats where it is put
        {
            QQuickItem* panel = findItem(QStringLiteral("navigator"));
            QQuickItem* restore = findItem(QStringLiteral("navigatorRestoreButton"));
            const double dockedX = panel ? panel->x() : -1;
            app_->setSetting(QStringLiteral("navigatorCollapsed"), true);
            settle();
            const bool collapsed = panel && restore && !panel->isVisible() && restore->isVisible();
            app_->setSetting(QStringLiteral("navigatorCollapsed"), false);
            app_->setSetting(QStringLiteral("navigatorX"), 0.5);
            app_->setSetting(QStringLiteral("navigatorY"), 0.5);
            app_->setSetting(QStringLiteral("navigatorFloating"), true);
            settle();
            const double floatX = panel ? panel->x() : -1;
            const bool floating =
                panel && restore && panel->isVisible() && !restore->isVisible() && floatX < dockedX - 20;
            app_->setSetting(QStringLiteral("navigatorFloating"), false);
            app_->setSetting(QStringLiteral("navigatorX"), 1.0);
            app_->setSetting(QStringLiteral("navigatorY"), 1.0);
            settle();
            check(QStringLiteral("Navigator collapses to a button and floats where it is put"),
                  collapsed && floating && panel->x() == dockedX,
                  QStringLiteral("collapsed %1, docked x %2, floating x %3")
                      .arg(collapsed)
                      .arg(dockedX)
                      .arg(floatX));
        }
        app_->undo();
        QMetaObject::invokeMethod(cv, "fit");
        settle();
        const QString hiddenSrc = nav ? nav->property("source").toString() : QStringLiteral("?");
        check(QStringLiteral("A-Q-P4 the navigator keeps its picture through an edit and loads nothing while "
                             "hidden"),
              nav && !src0.isEmpty() && src1 == src0 && hiddenSrc.isEmpty(),
              QStringLiteral("'%1' → '%2', hidden '%3'").arg(src0, src1, hiddenSrc));

        // M8: an export started in the Library workspace says so there when it is done
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
        settle();
        QQuickItem* libraryToasts = findItem(QStringLiteral("libraryToasts"));
        auto finished = [&] {
            int n = 0;
            if (libraryToasts)
                for (QQuickItem* t : libraryToasts->childItems())
                    if (t->isVisible() && !t->property("actionText").toString().isEmpty()) ++n;
            return n;
        };
        const int finishedBefore = finished();
        app_->exportImageAreas({itemId});
        app_->waitIdle(300000);
        settle();
        const int after = finished();
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
        settle();
        check(
            QStringLiteral("A-Q-M8 an export started in the Library workspace reports there when it is done"),
            libraryToasts && after == finishedBefore + 1,
            QStringLiteral("finished toasts %1 → %2").arg(finishedBefore).arg(after));
    }

    // management lives in the Library workspace: opening and creating projects there; Edit Photos edits
    const bool editHasOpen =
        findItemIf([](QQuickItem* i) {
            return i->isVisible() && i->property("text").toString() == QLatin1String("Open…");
        }) != nullptr;
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    settle();
    const bool libraryHasOpen =
        visible(QStringLiteral("libraryOpenProject")) && visible(QStringLiteral("libraryNewProject"));
    app_->saveProject();
    const QString proj = QDir(d).filePath(QStringLiteral("plain.fkproj"));
    app_->saveProjectAs(proj); // the library's content as a project file (U018)
    app_->newProject();
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    ask(QStringLiteral("openUrl"), QUrl::fromLocalFile(proj));
    const bool projectToEdit = !app_->isLibrary() && app_->projectPath() == proj &&
                               app_->settings().value("workspace").toString() == QLatin1String("edit");
    check(QStringLiteral(
              "U021 opening and creating projects live in the Library workspace; a project opens in Edit "
              "Photos"),
          !editHasOpen && libraryHasOpen && projectToEdit,
          QStringLiteral("edit rail has Open %1, library rail has Open/New %2, project to Edit %3")
              .arg(editHasOpen)
              .arg(libraryHasOpen)
              .arg(projectToEdit));

    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    app_->newProject();
}

void SelfTest::runFormats() {
    QMetaObject::invokeMethod(window_, "closeDialogs");
    waitFor([] { return false; }, 600);
    const QString d = QDir(dir_).filePath(QStringLiteral("formats"));
    QDir(d).removeRecursively();
    QDir().mkpath(d);
    const QVariantMap saved = app_->settings();
    const QString exportDir = QDir(d).filePath(QStringLiteral("export"));
    for (const auto& [k, v] : std::vector<std::pair<QString, QVariant>>{
             {"exportFolder", exportDir}, {"exportFormat", "dng"}, {"geometryMode", "crop"}})
        app_->setSetting(k, v);
    auto restore = [&] {
        for (const char* k : {"exportFolder", "exportFormat", "geometryMode"})
            app_->setSetting(QString::fromLatin1(k), saved.value(QString::fromLatin1(k)));
        QMetaObject::invokeMethod(window_, "closeDialogs");
    };
    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    const fk::ScanRecord* sc = app_->project().scans.empty() ? nullptr : &app_->project().scans.front();
    const QString name =
        QStringLiteral("FK-012 a Linear DNG given back (relink, dropped) is refused with what to do "
                       "instead, never imported as a scan");
    if (!sc || sc->items.empty() || sc->iccSha256.empty()) {
        skip(name, QStringLiteral("Linear DNG export needs a scan with an ICC profile (this one has none)"));
        restore();
        return;
    }
    app_->exportImageAreas({app_->currentItemId()});
    app_->waitIdle(300000);
    const QStringList dngs = filesMatching(exportDir, QStringLiteral("*.dng"));
    auto messageOf = [&](const QVariantList& rows) {
        return rows.value(0).toMap().value("message").toString();
    };
    auto guidance = [](const QString& m) {
        // the owner's wording (2026-11-12): a 16-bit TIFF first, or a JPEG or PNG
        return (m.contains(QLatin1String("Linear DNG")) && m.contains(QLatin1String("16-bit TIFF")) &&
                m.contains(QLatin1String("JPEG")) && m.contains(QLatin1String("PNG"))) ||
               // zh_CN since the wording pass of 2026-12-18 keeps "Linear DNG" and says JPEG
               ((m.contains(QStringLiteral("线性 DNG")) || m.contains(QLatin1String("Linear DNG"))) &&
                m.contains(QStringLiteral("16 位 TIFF")) && m.contains(QLatin1String("JP")) &&
                m.contains(QLatin1String("PNG")));
    };
    QVariantList rows;
    auto c = connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
    app_->relinkFiles({dngs.value(0)});
    app_->waitIdle(300000);
    const QString relinkMessage = messageOf(rows);
    rows.clear();
    const int scansBefore = static_cast<int>(app_->project().scans.size());
    app_->dropFiles({QUrl::fromLocalFile(dngs.value(0))});
    app_->waitIdle(300000);
    disconnect(c);
    const QString dropMessage = messageOf(rows);
    check(name,
          dngs.size() == 1 && guidance(relinkMessage) && guidance(dropMessage) &&
              static_cast<int>(app_->project().scans.size()) == scansBefore,
          relinkMessage);
    restore();
}

/// #204: the navigator shows the print in the views of one print; #203: the composite view drawn small shows
/// no pattern that is not in the picture. The current print has a graded file; the scan is turned.
void SelfTest::checkPrintViews(QQuickItem* canvas) {
    QQuickItem* nav = findItem(QStringLiteral("navigatorImage"));
    QQuickItem* frame = findItem(QStringLiteral("navigatorFrame"));
    const auto settle = [] { waitFor([] { return false; }, 300); };
    const double dpr = window_->devicePixelRatio();
    const auto grab = [&](QQuickItem* i, double inset) {
        settle();
        const QRectF r =
            i->mapRectToScene(QRectF(0, 0, i->width(), i->height())).adjusted(inset, inset, -inset, -inset);
        return window_->grabWindow()
            .copy(QRectF(r.topLeft() * dpr, r.size() * dpr).toRect())
            .convertToFormat(QImage::Format_RGB32);
    };
    QStringList seen;
    bool all = nav && frame;
    for (const char* mode : {"print", "image", "composite"}) {
        if (!all) break;
        canvas->setProperty("mode", QString::fromLatin1(mode));
        QMetaObject::invokeMethod(canvas, "fit");
        const double fit = canvas->property("zoomPercent").toDouble();
        QMetaObject::invokeMethod(canvas, "zoomTo", Q_ARG(double, fit * 3));
        // the picture has the shape of what the view fits, and the frame lies inside it (it is read on the
        // image loader thread: the one before it stays until then, seen on a busy macOS runner)
        const QRectF view = canvas->property("navigatorView").toRectF();
        const double wanted = (canvas->width() / view.width()) / (canvas->height() / view.height());
        waitFor(
            [&] {
                const double w = nav->property("paintedWidth").toDouble(),
                             h = nav->property("paintedHeight").toDouble();
                return w > 20 && h > 20 && std::abs(w / h / wanted - 1) < 0.05;
            },
            10000);
        settle();
        const double pw = nav->property("paintedWidth").toDouble(),
                     ph = nav->property("paintedHeight").toDouble();
        const bool ok = nav->isVisible() && frame->isVisible() && pw > 20 && ph > 20 &&
                        std::abs(pw / ph / wanted - 1) < 0.05 && frame->width() > 5 &&
                        frame->width() < pw * 0.9;
        all = all && ok;
        seen << QStringLiteral("%1: %2 x %3, shape %4, frame %5")
                    .arg(QString::fromLatin1(mode))
                    .arg(pw)
                    .arg(ph)
                    .arg(wanted)
                    .arg(frame->width());
        snapshot(QStringLiteral("navigator-%1").arg(QString::fromLatin1(mode)));
    }
    check(QStringLiteral(
              "#204 the navigator shows the print in the Full Print, Image Area and Composite views"),
          all, seen.join(QStringLiteral("; ")));
    if (!all) return;
    // #203: a picture of single black and white pixels, drawn smaller than it is, is an even gray
    const QString id = app_->currentItemId();
    const QImage shown = app_->compositePreview(toStd(id));
    QImage fine(shown.size(), QImage::Format_RGB32);
    for (int y = 0; y < fine.height(); ++y)
        for (int x = 0; x < fine.width(); ++x)
            fine.setPixel(x, y, (x + y) % 2 ? qRgb(255, 255, 255) : qRgb(0, 0, 0));
    canvas->setProperty("mode", QStringLiteral("composite"));
    canvas->setProperty("showOverlays", false);
    app_->setTestCompositePreview(id, fine);
    int worst = 0;
    QStringList steps;
    for (const double percent : {70.0, 45.0, 35.6, 21.0}) { // of the preview's own pixels
        const fk::ItemRecord* it = app_->item(toStd(id));
        const double perScan =
            static_cast<double>(fine.width()) / static_cast<double>(fk::boundingRect(it->outer).w);
        QMetaObject::invokeMethod(canvas, "zoomTo", Q_ARG(double, percent* perScan));
        const QImage img = grab(canvas, 0);
        // the middle of the view lies in the print
        int lo = 255, hi = 0;
        const int half = std::min(img.width(), img.height()) / 16;
        for (int y = img.height() / 2 - half; y < img.height() / 2 + half; ++y)
            for (int x = img.width() / 2 - half; x < img.width() / 2 + half; ++x) {
                lo = std::min(lo, qGray(img.pixel(x, y)));
                hi = std::max(hi, qGray(img.pixel(x, y)));
            }
        if (percent < 60) worst = std::max(worst, hi - lo);
        steps << QStringLiteral("%1 %: %2 to %3").arg(percent).arg(lo).arg(hi);
    }
    check(QStringLiteral("#203 the composite view drawn small shows no pattern that is not in the picture"),
          worst <= 12, steps.join(QStringLiteral("; ")));
    app_->setTestCompositePreview(id, shown);
    canvas->setProperty("showOverlays", true);
    QMetaObject::invokeMethod(canvas, "fit");
}

int SelfTest::scenarioMinIsWhite() {
    // FK-011 (fixed in U025): rows from the TIFF reader are already in normal polarity; the display converter
    // inverted MinIsWhite again, so Preview (proxy) and Full (rows) disagreed (15.8 vs 239.2 before the fix).
    app_->importScans({scan_});
    app_->waitIdle(300000);
    auto src = fk::openTiff(toPath(scan_));
    if (!src) return 1;
    const fk::ImageInfo info = (*src)->info();
    const bool miw = info.photometric == fk::Photometric::min_is_white;
    DisplayConverter conv;
    conv.init(info);
    const int64_t w = std::min<int64_t>(info.width, 512), y0 = info.height / 2;
    std::vector<uint8_t> rows(static_cast<size_t>(info.width) * info.channels * (info.bitsPerSample / 8));
    double fullMean = 0;
    std::vector<uint32_t> out(static_cast<size_t>(info.width));
    if ((*src)->readRows(y0, 1, 0, info.width, rows.data(), rows.size())) {
        conv.convertRow(rows.data(), info.width, out.data());
        for (int64_t x = 0; x < w; ++x)
            fullMean += qGray(out[static_cast<size_t>(x)]);
        fullMean /= static_cast<double>(w);
    }
    const auto cs = app_->canvasScan();
    double proxyMean = 0;
    if (!cs.display.isNull()) {
        const int py = static_cast<int>(y0 / std::max(1, cs.proxyScale));
        const int pw = static_cast<int>(w / std::max(1, cs.proxyScale));
        for (int x = 0; x < std::max(1, pw); ++x)
            proxyMean += qGray(cs.display.pixel(x, std::min(py, cs.display.height() - 1)));
        proxyMean /= std::max(1, pw);
    }
    observe(QStringLiteral("M1 MinIsWhite preview vs full"),
            {{"minIsWhite", miw}, {"fullMean", fullMean}, {"proxyMean", proxyMean}});
    check(QStringLiteral("FK-011 MinIsWhite %1-bit: Preview and Full show the same brightness")
              .arg(info.bitsPerSample),
          miw && std::abs(fullMean - proxyMean) < 6,
          QStringLiteral("full %1 vs preview %2").arg(fullMean, 0, 'f', 1).arg(proxyMean, 0, 'f', 1));
    return allOk_ ? 0 : 1;
}

void SelfTest::runFreezeRegression() {
    const QString d = QDir(dir_).filePath(QStringLiteral("freeze"));
    QDir(d).removeRecursively();
    const QString folder = QDir(d).filePath(QStringLiteral("scans"));
    QDir().mkpath(folder);
    const QString fileA = QDir(folder).filePath(QStringLiteral("roll-a.tif"));
    const QString fileB = QDir(folder).filePath(QStringLiteral("roll-b.tif"));
    const bool copied = QFile::copy(scan_, fileA) && QFile::copy(scan_, fileB);
    {
        QFile note(QDir(folder).filePath(QStringLiteral("notes.txt")));
        if (note.open(QIODevice::WriteOnly)) note.write("not a scan");
    }
    const bool mac = window_->property("isMac").toBool();
    const QString macWhy =
        QStringLiteral("macOS: the shortcut belongs to the native menu bar, which the offscreen "
                       "window does not have; the menu item calls the same command");
    auto settle = [] {
        for (int i = 0; i < 5; ++i)
            QCoreApplication::processEvents();
    };
    auto press = [&](int k, Qt::KeyboardModifiers m, const QString& text) {
        key(k, m, true, text);
        key(k, m, false, text);
        settle();
    };
    QMetaObject::invokeMethod(window_, "closeDialogs");
    waitFor([] { return false; }, 400);

    // A04 folder import: every TIFF of the folder, nothing else
    app_->newProject();
    app_->importFolder(QUrl::fromLocalFile(folder));
    app_->waitIdle(300000);
    settle();
    QString idA, idB;
    for (const auto& sc : app_->project().scans) {
        const QString name = QFileInfo(toQ(sc.path)).fileName();
        if (name == QLatin1String("roll-a.tif")) idA = toQ(sc.scanId);
        if (name == QLatin1String("roll-b.tif")) idB = toQ(sc.scanId);
    }
    const int scanCount = static_cast<int>(app_->project().scans.size());
    check(QStringLiteral("FREEZE A04 importing a folder adds every TIFF in it and nothing else"),
          copied && scanCount == 2 && !idA.isEmpty() && !idB.isEmpty(),
          QStringLiteral("%1 scans").arg(scanCount));
    if (idA.isEmpty() || idB.isEmpty()) {
        app_->newProject();
        return;
    }
    QQuickItem* canvas = qobject_cast<QQuickItem*>(findCanvas());
    if (!canvas) return;
    auto focusCanvas = [&] {
        canvas->forceActiveFocus();
        settle();
    };
    app_->selectScan(idA);
    settle();
    const int perScan = app_->currentScan().value("itemCount").toInt();

    // C13 navigation keys
    focusCanvas();
    const QString first = app_->currentItemId();
    const QString printsName = QStringLiteral("FREEZE C13 ← / → step through the prints");
    if (perScan > 1) {
        press(Qt::Key_Right, Qt::NoModifier, {});
        const QString second = app_->currentItemId();
        press(Qt::Key_Left, Qt::NoModifier, {});
        check(printsName, !first.isEmpty() && second != first && app_->currentItemId() == first,
              QStringLiteral("prints %1, after → moved %2, after ← back %3")
                  .arg(perScan)
                  .arg(second != first)
                  .arg(app_->currentItemId() == first));
    } else {
        skip(printsName, QStringLiteral("one print on this scan"));
    }
    press(Qt::Key_Right, Qt::ShiftModifier, {});
    const QString nextScan = app_->currentScanId();
    press(Qt::Key_Left, Qt::ShiftModifier, {});
    check(QStringLiteral("FREEZE C13 Shift+← / → step through the scans"),
          nextScan == idB && app_->currentScanId() == idA,
          QStringLiteral("Shift+→ next scan %1, Shift+← back %2")
              .arg(nextScan == idB)
              .arg(app_->currentScanId() == idA));
    app_->selectItem(first);
    settle();

    // D01 view keys, D06 compare keys in the composite view
    QStringList modes;
    const std::pair<int, const char*> viewKeys[] = {
        {Qt::Key_1, "1"}, {Qt::Key_2, "2"}, {Qt::Key_3, "3"}, {Qt::Key_4, "4"}};
    for (const auto& [k, t] : viewKeys) {
        press(k, Qt::NoModifier, QString::fromLatin1(t));
        modes << canvas->property("mode").toString();
    }
    check(QStringLiteral("FREEZE D01 keys 1–4 switch the view: scan, print, image area, composite"),
          modes == QStringList{QStringLiteral("scan"), QStringLiteral("print"), QStringLiteral("image"),
                               QStringLiteral("composite")},
          modes.join(QStringLiteral(", ")));
    // A-Q-L9: Y as the top-bar button: nothing on a print with no graded file, the split on a relinked one
    press(Qt::Key_Y, Qt::NoModifier, QStringLiteral("y"));
    const bool unlinkedIgnored = !canvas->property("compare").toBool();
    canvas->setProperty("compare", false);
    {
        const QString exportDir = app_->settings().value("exportFolder").toString();
        const QStringList before = filesMatching(exportDir, QStringLiteral("*_EDIT_v*.tif"));
        app_->exportImageAreas({app_->currentItemId()});
        app_->waitIdle(300000);
        QStringList made = filesMatching(exportDir, QStringLiteral("*_EDIT_v*.tif"));
        for (const auto& f : before)
            made.removeAll(f);
        QVariantList rows;
        auto rc =
            connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
        if (made.size() == 1) app_->relinkFiles({made.first()});
        app_->waitIdle(300000);
        disconnect(rc);
        app_->applyRelink(rows);
        QMetaObject::invokeMethod(window_, "closeDialogs");
        settle();
        canvas->setProperty("mode", QStringLiteral("composite"));
        focusCanvas();
    }
    press(Qt::Key_Y, Qt::NoModifier, QStringLiteral("y"));
    const bool compareOn = unlinkedIgnored && canvas->property("compare").toBool();
    press(Qt::Key_Y, Qt::NoModifier, QStringLiteral("y"));
    const bool compareOff = !canvas->property("compare").toBool();
    press(Qt::Key_Backslash, Qt::NoModifier, QStringLiteral("\\"));
    const bool originalOn = canvas->property("showOriginal").toBool();
    press(Qt::Key_Backslash, Qt::NoModifier, QStringLiteral("\\"));
    const bool originalOff = !canvas->property("showOriginal").toBool();
    check(
        QStringLiteral("FREEZE D06 composite view: Y toggles the split comparison (a relinked print; none "
                       "without a graded file), \\ original ↔ composite"),
        compareOn && compareOff && originalOn && originalOff,
        QStringLiteral("Y %1/%2, \\ %3/%4").arg(compareOn).arg(compareOff).arg(originalOn).arg(originalOff));
    press(Qt::Key_1, Qt::NoModifier, QStringLiteral("1"));

    // D02 zoom: Z on every platform; the Ctrl shortcuts (menu items on macOS)
    QMetaObject::invokeMethod(canvas, "fit");
    settle();
    press(Qt::Key_Z, Qt::NoModifier, QStringLiteral("z"));
    const double zAt = canvas->property("zoomPercent").toDouble();
    press(Qt::Key_Z, Qt::NoModifier, QStringLiteral("z"));
    const bool zBack = canvas->property("atFit").toBool();
    check(QStringLiteral("FREEZE D02 Z toggles fit ↔ 100 %"), std::abs(zAt - 100.0) < 0.01 && zBack,
          QStringLiteral("after Z %1 %, again at fit %2").arg(zAt).arg(zBack));
    if (mac) {
        skip(QStringLiteral("FREEZE D02 Ctrl+1 100 %, Ctrl+0 fit, Ctrl+= / Ctrl+− zoom in and out"), macWhy);
    } else {
        press(Qt::Key_1, Qt::ControlModifier, QStringLiteral("1"));
        const double z100 = canvas->property("zoomPercent").toDouble();
        press(Qt::Key_0, Qt::ControlModifier, QStringLiteral("0"));
        const bool fit = canvas->property("atFit").toBool();
        const double zFit = canvas->property("zoomPercent").toDouble();
        press(Qt::Key_Equal, Qt::ControlModifier, QStringLiteral("="));
        const double zIn = canvas->property("zoomPercent").toDouble();
        press(Qt::Key_Minus, Qt::ControlModifier, QStringLiteral("-"));
        const double zOut = canvas->property("zoomPercent").toDouble();
        check(QStringLiteral("FREEZE D02 Ctrl+1 100 %, Ctrl+0 fit, Ctrl+= / Ctrl+− zoom in and out"),
              std::abs(z100 - 100.0) < 0.01 && fit && zIn > zFit && zOut < zIn,
              QStringLiteral("Ctrl+1 %1 %, Ctrl+0 fit %2 (%3 %), Ctrl+= %4 %, Ctrl+− %5 %")
                  .arg(z100)
                  .arg(fit)
                  .arg(zFit)
                  .arg(zIn)
                  .arg(zOut));
        QMetaObject::invokeMethod(canvas, "fit");
        settle();
    }

    // D05 overlays, C12 select all, D09 full screen, H01 settings — menu shortcuts
    if (mac) {
        for (const char* n :
             {"FREEZE D05 Ctrl+Shift+H hides and shows the overlays",
              "FREEZE C12 Ctrl+A selects every print of the project",
              "FREEZE D09 F11 enters and leaves full screen", "FREEZE H01 Ctrl+, opens Settings"})
            skip(QString::fromUtf8(n), macWhy);
    } else {
        focusCanvas();
        const bool shown = canvas->property("showOverlays").toBool();
        press(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier, QStringLiteral("H"));
        const bool hidden = canvas->property("showOverlays").toBool() != shown;
        press(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier, QStringLiteral("H"));
        check(QStringLiteral("FREEZE D05 Ctrl+Shift+H hides and shows the overlays"),
              hidden && canvas->property("showOverlays").toBool() == shown);
        press(Qt::Key_A, Qt::ControlModifier, QStringLiteral("a"));
        const int selected = static_cast<int>(app_->selectedItemIds().size());
        const int allPrints = app_->counts().value("prints").toInt();
        check(QStringLiteral("FREEZE C12 Ctrl+A selects every print of the project"),
              selected == allPrints && allPrints == 2 * perScan,
              QStringLiteral("%1 of %2").arg(selected).arg(allPrints));
        app_->selectItem(first);
        settle();
        const QSize size = window_->size();
        press(Qt::Key_F11, Qt::NoModifier, {});
        waitFor([&] { return window_->visibility() == QWindow::FullScreen; }, 2000);
        const bool full = window_->visibility() == QWindow::FullScreen;
        press(Qt::Key_F11, Qt::NoModifier, {});
        waitFor([&] { return window_->visibility() != QWindow::FullScreen; }, 2000);
        const bool windowed = window_->visibility() != QWindow::FullScreen;
        window_->resize(size);
        settle();
        check(QStringLiteral("FREEZE D09 F11 enters and leaves full screen"), full && windowed,
              QStringLiteral("full screen %1, back %2").arg(full).arg(windowed));
        focusCanvas();
        press(Qt::Key_Comma, Qt::ControlModifier, QStringLiteral(","));
        const bool settingsOpen = waitFor(
            [&] {
                QVariant r;
                QMetaObject::invokeMethod(window_, "dialogOpen", Q_RETURN_ARG(QVariant, r));
                return r.toBool();
            },
            3000);
        QQuickItem* defaultCount = findItem(QStringLiteral("defaultAutoCount"));
        check(QStringLiteral("FREEZE H01 Ctrl+, opens Settings (appearance, language, default print count)"),
              settingsOpen && defaultCount && defaultCount->isVisible());
        QQuickItem* autoPerspective = findItem(QStringLiteral("autoPerspectiveSetting"));
        check(QStringLiteral("PERSP Settings has the automatic perspective correction, off by default"),
              autoPerspective && autoPerspective->isVisible() &&
                  !autoPerspective->property("checked").toBool());
        // F18 A3: System, 简体中文, 繁體中文, English, 日本語
        QQuickItem* languageCombo = findItem(QStringLiteral("languageSetting"));
        const QVariantList languages =
            languageCombo ? plainVariant(languageCombo->property("model")).toList() : QVariantList{};
        QStringList values;
        for (const QVariant& v : languages)
            values << plainVariant(v).toMap().value(QStringLiteral("value")).toString();
        check(QStringLiteral("F18 A3 Settings offers System, 简体中文, 繁體中文, English and 日本語"),
              values == QStringList{QStringLiteral("system"), QStringLiteral("zh_CN"),
                                    QStringLiteral("zh_TW"), QStringLiteral("en"), QStringLiteral("ja")},
              values.join(QStringLiteral(", ")));
        QMetaObject::invokeMethod(window_, "closeDialogs");
        waitFor([] { return false; }, 600);
    }

    // H03 About: version, full commit, build
    QMetaObject::invokeMethod(window_, "showAbout");
    waitFor([] { return false; }, 400);
    const QString commit = app_->buildCommit();
    QQuickItem* aboutText = findItemIf([&](QQuickItem* it) {
        return it->isVisible() && it->metaObject()->indexOfProperty("text") >= 0 &&
               it->property("text").toString().contains(commit);
    });
    QQuickItem* versionText = findItemIf([&](QQuickItem* it) {
        return it->isVisible() && it->metaObject()->indexOfProperty("text") >= 0 &&
               it->property("text").toString().contains(app_->version());
    });
    check(QStringLiteral("FREEZE H03 About shows the version, the full commit and the build"),
          aboutText && versionText && aboutText->property("text").toString().contains(app_->buildId()),
          aboutText ? aboutText->property("text").toString().simplified().left(120)
                    : QStringLiteral("not found"));
    QMetaObject::invokeMethod(window_, "closeDialogs");
    waitFor([] { return false; }, 600);

    // D10 info chips: ICC, bit depth, DPI of the scan
    {
        const QVariantMap sc = app_->currentScan();
        const QString dpi = QString::number(qRound(sc.value("dpi").toDouble()));
        const QString icc = sc.value("icc").toString().left(20);
        auto shows = [&](const QString& part) {
            return findItemIf([&](QQuickItem* it) {
                       return it->isVisible() && it->metaObject()->indexOfProperty("text") >= 0 &&
                              it->property("text").toString().contains(part);
                   }) != nullptr;
        };
        check(QStringLiteral("FREEZE D10 the canvas shows the scan's ICC profile, bit depth and DPI"),
              shows(icc) &&
                  (shows(QStringLiteral("%1-bit").arg(sc.value("bits").toInt())) ||
                   shows(QStringLiteral("%1 位").arg(sc.value("bits").toInt()))) &&
                  shows(dpi + QStringLiteral(" dpi")),
              QStringLiteral("%1 · %2-bit · %3 dpi").arg(icc).arg(sc.value("bits").toInt()).arg(dpi));
    }

    // C04 the corner fields: one focused and left without typing changes nothing (the field shows the value
    // rounded to 0.1 px; committing that would move the corner and mark the boundary edited)
    {
        app_->setSetting(QStringLiteral("rightTab"), 0);
        app_->selectItem(first);
        settle();
        const QVariant before = app_->currentItem().value("outer");
        const QString sourceBefore = app_->currentItem().value("outerSource").toString();
        QQuickItem* cornerField = findItemIf([](QQuickItem* it) {
            return it->isVisible() && it->isEnabled() && it->metaObject()->indexOfProperty("decimals") >= 0 &&
                   it->property("unit").toString() == QLatin1String("x");
        });
        if (cornerField) {
            cornerField->forceActiveFocus();
            settle();
            focusCanvas();
            const QVariant after = app_->currentItem().value("outer");
            const QVariantList p0 = before.toMap().value("points").toList().value(0).toList();
            const QVariantList p1 = after.toMap().value("points").toList().value(0).toList();
            check(QStringLiteral("FREEZE C04 a corner field focused and left without typing changes nothing"),
                  after == before && app_->currentItem().value("outerSource").toString() == sourceBefore,
                  QStringLiteral("corner x %1 → %2, source %3 → %4")
                      .arg(p0.value(0).toDouble(), 0, 'f', 4)
                      .arg(p1.value(0).toDouble(), 0, 'f', 4)
                      .arg(sourceBefore, app_->currentItem().value("outerSource").toString()));
        } else {
            skip(QStringLiteral("FREEZE C04 a corner field focused and left without typing changes nothing"),
                 QStringLiteral("no corner field visible"));
        }
    }

    // C11 exclude / include with X; H05 single keys do nothing while typing
    focusCanvas();
    app_->selectItem(first);
    settle();
    const QVariantMap countsBefore = app_->counts();
    press(Qt::Key_X, Qt::NoModifier, QStringLiteral("x"));
    const bool excluded = app_->currentItem().value("excluded").toBool();
    const QVariantMap countsExcluded = app_->counts();
    press(Qt::Key_X, Qt::NoModifier, QStringLiteral("x"));
    check(QStringLiteral("FREEZE G01 the batch counts follow the prints: total, excluded, to review"),
          countsBefore.value("prints").toInt() == 2 * perScan &&
              countsBefore.value("excluded").toInt() == 0 && countsExcluded.value("excluded").toInt() == 1 &&
              countsExcluded.value("prints").toInt() == countsBefore.value("prints").toInt() &&
              app_->counts().value("excluded").toInt() == 0 &&
              countsBefore.contains(QStringLiteral("needReview")),
          QStringLiteral("prints %1, excluded %2 → %3 → %4, to review %5")
              .arg(countsBefore.value("prints").toInt())
              .arg(countsBefore.value("excluded").toInt())
              .arg(countsExcluded.value("excluded").toInt())
              .arg(app_->counts().value("excluded").toInt())
              .arg(countsBefore.value("needReview").toInt()));
    check(QStringLiteral("FREEZE C11 X excludes the selected print from the batch, X again includes it"),
          excluded && !app_->currentItem().value("excluded").toBool());
    expandSections(true); // U032 folds Geometry by default; its number fields are the text fields here
    QQuickItem* field = findItemIf([](QQuickItem* it) {
        return it->isVisible() && it->isEnabled() &&
               it->metaObject()->indexOfProperty("cursorPosition") >= 0 &&
               it->metaObject()->indexOfProperty("readOnly") >= 0 &&
               (!it->property("readOnly").toBool() || it->property("scrubbable").toBool());
    });
    if (field) {
        if (field->property("scrubbable").toBool())
            field->setProperty("editing", true); // as a click does (A23)
        field->forceActiveFocus();
        settle();
        const QString modeBefore = canvas->property("mode").toString();
        press(Qt::Key_X, Qt::NoModifier, QStringLiteral("x"));
        press(Qt::Key_2, Qt::NoModifier, QStringLiteral("2"));
        check(QStringLiteral("FREEZE H05 single-key shortcuts do not fire while typing in a field"),
              window_->activeFocusItem() == field && !app_->currentItem().value("excluded").toBool() &&
                  canvas->property("mode").toString() == modeBefore,
              QString::fromLatin1(field->metaObject()->className()));
        press(Qt::Key_Escape, Qt::NoModifier, {});
        focusCanvas();
    } else {
        skip(QStringLiteral("FREEZE H05 single-key shortcuts do not fire while typing in a field"),
             QStringLiteral("no editable text field visible in this layout"));
    }
    expandSections(false);

    // C10 reviewed and next (Ctrl+Return; the menu item on macOS calls the same command)
    app_->selectItem(first);
    settle();
    if (mac)
        app_->reviewAndNext();
    else
        press(Qt::Key_Return, Qt::ControlModifier, QStringLiteral("\r"));
    settle();
    bool firstReviewed = false;
    for (const auto& sc : app_->project().scans)
        for (const auto& it : sc.items)
            if (toQ(it.itemId) == first) firstReviewed = it.reviewed;
    check(QStringLiteral("FREEZE C10 reviewed and next: the print is marked reviewed, the next one selected"),
          firstReviewed && app_->currentItemId() != first,
          QStringLiteral("%1 · reviewed %2, moved %3")
              .arg(mac ? QStringLiteral("command") : QStringLiteral("Ctrl+Return"))
              .arg(firstReviewed)
              .arg(app_->currentItemId() != first));

    // C07 reset to detected; C06 snap Outer to the paper edges
    app_->selectItem(first);
    settle();
    auto outerOf = [&] { return app_->currentItem().value("outer").toMap().value("points").toList(); };
    auto corner = [](const QVariantList& pts, int i) {
        const QVariantList p = pts.value(i).toList();
        return QPointF(p.value(0).toDouble(), p.value(1).toDouble());
    };
    const QVariantList detected = outerOf();
    const QPointF c0 = corner(detected, 0);
    app_->setOuterNumeric(first, 0, c0.x() + 8, c0.y() + 8);
    settle();
    const bool edited = QLineF(corner(outerOf(), 0), c0).length() > 5;
    app_->resetToDetected(first);
    settle();
    const double afterReset = QLineF(corner(outerOf(), 0), c0).length();
    check(QStringLiteral("FREEZE C07 reset to detected restores the detected boundary"),
          edited && afterReset < 0.01 &&
              app_->currentItem().value("outerSource").toString() != QLatin1String("manual"),
          QStringLiteral("edited %1, corner %2 px from detected after reset")
              .arg(edited)
              .arg(afterReset, 0, 'f', 3));
    // reference: where snapping the detected Outer puts the corner (on the generated fixture: the paper edge,
    // the detected corner itself). Windows test 2026-12-18: on a real Instax scan the detected Outer lies a
    // few px outside the paper on purpose (white frames on a white lid, REAL-SCAN-GT §U012), so the detected
    // corner is not the edge and "4.90 px from it" was no failure of snapping. Snap must converge: a corner
    // pulled 11 px inside the paper comes back to where a snap from the detected boundary goes.
    app_->snapOuter(first);
    app_->waitIdle(120000);
    settle();
    const QPointF ref = corner(outerOf(), 0);
    app_->resetToDetected(first);
    settle();
    app_->setOuterNumeric(first, 0, c0.x() + 8, c0.y() + 8);
    settle();
    const double beforeSnap = QLineF(corner(outerOf(), 0), ref).length();
    app_->snapOuter(first);
    app_->waitIdle(120000);
    settle();
    const double afterSnap = QLineF(corner(outerOf(), 0), ref).length();
    check(
        QStringLiteral("FREEZE C06 snap to edges moves a corner pulled inside the paper back to its edge"),
        afterSnap < beforeSnap && afterSnap < 4.0,
        QStringLiteral("corner %1 px from the snapped edge before, %2 px after (snapped edge %3 px from the "
                       "detected corner)")
            .arg(beforeSnap, 0, 'f', 2)
            .arg(afterSnap, 0, 'f', 2)
            .arg(QLineF(ref, c0).length(), 0, 'f', 2));
    app_->resetToDetected(first);
    settle();

    // B08 templates: save the layout, detect with it, delete it
    const QString jig = QStringLiteral("Freeze regression jig");
    const bool saved = app_->saveTemplate(jig);
    settle();
    const bool listed = app_->templates().contains(jig);
    app_->detectScan(idA, jig);
    app_->waitIdle(300000);
    app_->selectScan(idA);
    settle();
    const int byTemplate = app_->currentScan().value("itemCount").toInt();
    const QString source = app_->currentItem().value("outerSource").toString();
    app_->deleteTemplate(jig);
    settle();
    check(
        QStringLiteral("FREEZE B08 a template saves the layout, detects the same prints, and can be deleted"),
        saved && listed && byTemplate == perScan && source == QLatin1String("template") &&
            !app_->templates().contains(jig),
        QStringLiteral("saved %1, listed %2, prints %3 of %4, source %5, deleted %6")
            .arg(saved)
            .arg(listed)
            .arg(byTemplate)
            .arg(perScan)
            .arg(source)
            .arg(!app_->templates().contains(jig)));

    // A10 relocation: the scan moved away is found again in the folder the user points to
    const QString proj = QDir(d).filePath(QStringLiteral("freeze.fkproj"));
    const bool projSaved = app_->saveProjectAs(QUrl::fromLocalFile(proj));
    app_->newProject();
    const QString moved = QDir(d).filePath(QStringLiteral("moved"));
    QDir().mkpath(moved);
    const bool movedOk = QFile::rename(fileA, QDir(moved).filePath(QStringLiteral("roll-a.tif")));
    app_->openProject(QUrl::fromLocalFile(proj));
    app_->waitIdle(300000);
    const QStringList recent = app_->settings().value("recentProjects").toStringList();
    check(QStringLiteral("FREEZE A08 an opened project heads the recent projects list"),
          !recent.isEmpty() && QFileInfo(recent.first()) == QFileInfo(proj), recent.value(0));
    app_->selectScan(idA);
    settle();
    const bool missing = app_->currentScan().value("state").toString() == QLatin1String("missing");
    app_->relocateMissing(QUrl::fromLocalFile(moved));
    app_->waitIdle(300000);
    app_->selectScan(idA);
    settle();
    const QVariantMap relocated = app_->currentScan();
    check(QStringLiteral("FREEZE A10 a moved scan shows as missing and is found again in the folder chosen"),
          projSaved && movedOk && missing &&
              relocated.value("state").toString() != QLatin1String("missing") &&
              QFileInfo(relocated.value("path").toString()).absolutePath() ==
                  QFileInfo(moved).absoluteFilePath() &&
              relocated.value("itemCount").toInt() == perScan,
          QStringLiteral("missing before %1, state after %2, prints %3")
              .arg(missing)
              .arg(relocated.value("state").toString())
              .arg(relocated.value("itemCount").toInt()));

    // A11 removing a scan from the project leaves its file alone
    app_->removeScan(idB);
    app_->waitIdle(60000);
    settle();
    check(QStringLiteral("FREEZE A11 removing a scan from the project leaves its file untouched"),
          app_->project().scans.size() == 1 && QFileInfo::exists(fileB),
          QStringLiteral("%1 scans, file kept %2")
              .arg(app_->project().scans.size())
              .arg(QFileInfo::exists(fileB)));
    app_->newProject();
    focusCanvas();
}

void SelfTest::runLayout() {
    QMetaObject::invokeMethod(window_, "closeDialogs");
    const QVariantMap saved = app_->settings();
    const QStringList keys{QStringLiteral("showLeftRail"), QStringLiteral("showRightRail"),
                           QStringLiteral("showFilmstrip"), QStringLiteral("leftRailWidth"),
                           QStringLiteral("rightRailWidth")};
    auto settle = [] { waitFor([] { return false; }, 250); };
    auto restore = [&] {
        for (const auto& k : keys)
            app_->setSetting(k, saved.value(k));
        window_->resize(1440, 900);
        settle();
    };
    for (const auto& k :
         {QStringLiteral("showLeftRail"), QStringLiteral("showRightRail"), QStringLiteral("showFilmstrip")})
        app_->setSetting(k, true);
    app_->setSetting(QStringLiteral("leftRailWidth"), 254);
    app_->setSetting(QStringLiteral("rightRailWidth"), 300);
    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    window_->resize(1440, 900);
    settle();

    QQuickItem* left = findItem(QStringLiteral("leftRail"));
    QQuickItem* right = findItem(QStringLiteral("rightRail"));
    QQuickItem* film = findItem(QStringLiteral("filmstrip"));
    QQuickItem* top = findItem(QStringLiteral("topBar"));
    QQuickItem* eL = findItem(QStringLiteral("edgeLeft"));
    QQuickItem* eR = findItem(QStringLiteral("edgeRight"));
    QQuickItem* eB = findItem(QStringLiteral("edgeBottom"));
    auto* canvas = qobject_cast<QQuickItem*>(findCanvas());
    auto* area = window_->property("contentItem").value<QQuickItem*>(); // below an in-window menu bar
    const bool present = left && right && film && top && eL && eR && eB && canvas && area;
    check(QStringLiteral("UX-10 setup: rails, filmstrip, top bar, edge strips and canvas"), present);
    if (!present) {
        restore();
        return;
    }
    canvas->setProperty("mode", QStringLiteral("scan"));
    canvas->setProperty("tool", QStringLiteral("select"));
    auto rect = [](QQuickItem* it) { return it->mapRectToScene(QRectF(0, 0, it->width(), it->height())); };
    auto near = [](double a, double b) { return std::abs(a - b) < 0.75; };
    auto r2s = [](const QRectF& r) {
        return QStringLiteral("%1,%2 %3×%4").arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height());
    };
    // the whole scan inside the canvas, touching it (less the fit padding) on one axis
    auto wholeAtFit = [&](QString* why = nullptr) {
        const QVariantMap sc = app_->currentScan();
        QPointF a, b;
        QMetaObject::invokeMethod(canvas, "mapFromScan", Q_RETURN_ARG(QPointF, a), Q_ARG(double, 0.0),
                                  Q_ARG(double, 0.0));
        QMetaObject::invokeMethod(canvas, "mapFromScan", Q_RETURN_ARG(QPointF, b),
                                  Q_ARG(double, sc.value("width").toDouble()),
                                  Q_ARG(double, sc.value("height").toDouble()));
        const QRectF s = QRectF(a, b).normalized();
        const double w = canvas->width(), h = canvas->height();
        const bool inside =
            s.left() >= -0.5 && s.top() >= -0.5 && s.right() <= w + 0.5 && s.bottom() <= h + 0.5;
        const bool fills = s.width() >= w - 2 * 16 - 1 || s.height() >= h - 2 * 16 - 1;
        if (why)
            *why = QStringLiteral("scan at %1 in a %2×%3 canvas, atFit %4")
                       .arg(r2s(s))
                       .arg(w)
                       .arg(h)
                       .arg(canvas->property("atFit").toBool());
        return canvas->property("atFit").toBool() && inside && fills;
    };
    // a print other than the current one: clicking its middle must select it
    auto clickOtherPrint = [&](QString* why) {
        const QString cur = app_->currentItemId();
        const QString scanId = app_->currentScanId();
        for (const auto& sc : app_->project().scans) {
            if (toQ(sc.scanId) != scanId) continue;
            for (const auto& it : sc.items) {
                if (toQ(it.itemId) == cur) continue;
                const fk::Vec2 c = fk::centroid(it.outer);
                QPointF at;
                QMetaObject::invokeMethod(canvas, "mapFromScan", Q_RETURN_ARG(QPointF, at),
                                          Q_ARG(double, c.x), Q_ARG(double, c.y));
                click(canvas, at);
                settle();
                *why = QStringLiteral("clicked %1 at %2,%3; current %4")
                           .arg(toQ(it.itemId))
                           .arg(at.x())
                           .arg(at.y())
                           .arg(app_->currentItemId());
                return app_->currentItemId() == toQ(it.itemId);
            }
        }
        *why = QStringLiteral("only one print on this scan");
        return false;
    };
    const int prints = app_->currentScan().value("itemCount").toInt();

    // ---- structure: full-width filmstrip under rails and canvas; strips on the window's edges
    auto structure = [&](QString* why) {
        const QRectF a = rect(area), f = rect(film), l = rect(left), r = rect(right), c = rect(canvas);
        const QRectF sl = rect(eL), sr = rect(eR), sb = rect(eB);
        const double floor = film->isVisible() ? f.top() : sb.top();
        const bool fullWidth = !film->isVisible() || (near(f.left(), a.left()) && near(f.right(), a.right()));
        const bool above = (!left->isVisible() || l.bottom() <= floor + 0.5) &&
                           (!right->isVisible() || r.bottom() <= floor + 0.5) && c.bottom() <= floor + 0.5;
        const bool edges = near(sl.left(), a.left()) && near(sr.right(), a.right()) &&
                           near(sb.bottom(), a.bottom()) && near(sb.left(), a.left()) &&
                           near(sb.right(), a.right()) && sl.bottom() <= sb.top() + 0.5 &&
                           sr.bottom() <= sb.top() + 0.5;
        *why = QStringLiteral(
                   "window %1 · filmstrip %2 · left %3 · right %4 · canvas %5 · strips L %6 R %7 B %8")
                   .arg(r2s(a), r2s(f), r2s(l), r2s(r), r2s(c), r2s(sl), r2s(sr), r2s(sb));
        return fullWidth && above && edges;
    };
    QString why;
    check(QStringLiteral("UX-10 the filmstrip spans the whole window; the rails and the canvas end above it; "
                         "edge strips on the left, right and bottom window edges"),
          structure(&why), why);
    snapshot(QStringLiteral("U022-layout"));
    check(QStringLiteral(
              "UX-10 the top bar no longer carries fold buttons (edge strips, View menu, shortcuts)"),
          findItemIf([](QQuickItem* it) {
              const QString n = it->property("iconName").toString();
              return it->isVisible() && (n == QLatin1String("foldLeft") || n == QLatin1String("foldRight"));
          }) == nullptr);

    // ---- each panel folds and unfolds with its strip (mouse); the strip stays put; the canvas refits
    struct Panel {
        QString name, key;
        QQuickItem* strip;
        QQuickItem* panel;
        bool vertical; // a side rail (the canvas grows in width)
    };
    const std::vector<Panel> panels{
        {QStringLiteral("left rail"), QStringLiteral("showLeftRail"), eL, left, true},
        {QStringLiteral("right rail"), QStringLiteral("showRightRail"), eR, right, true},
        {QStringLiteral("filmstrip"), QStringLiteral("showFilmstrip"), eB, film, false}};
    for (const auto& p : panels) {
        QMetaObject::invokeMethod(canvas, "fit");
        settle();
        const QSizeF before = canvas->size();
        const QRectF stripBefore = rect(p.strip);
        const QString tipOpen = p.strip->property("tip").toString();
        click(p.strip);
        settle();
        const QSizeF folded = canvas->size();
        const QString tipFolded = p.strip->property("tip").toString();
        QString fitWhy;
        const bool foldOk =
            !p.panel->isVisible() && !app_->settings().value(p.key).toBool() && p.strip->isVisible() &&
            rect(p.strip) == stripBefore &&
            (p.vertical ? folded.width() > before.width() + 100 : folded.height() > before.height() + 100) &&
            tipFolded != tipOpen && wholeAtFit(&fitWhy);
        click(p.strip);
        settle();
        const bool unfoldOk = p.panel->isVisible() && app_->settings().value(p.key).toBool() &&
                              canvas->size() == before && rect(p.strip) == stripBefore && wholeAtFit();
        check(QStringLiteral(
                  "UX-10 the %1 folds and unfolds with its edge strip (mouse); the strip stays on the "
                  "edge; the canvas grows and refits the whole scan")
                  .arg(p.name),
              foldOk && unfoldOk,
              QStringLiteral("canvas %1×%2 → %3×%4 → %5×%6; tip \"%7\" → \"%8\"; %9")
                  .arg(before.width())
                  .arg(before.height())
                  .arg(folded.width())
                  .arg(folded.height())
                  .arg(canvas->width())
                  .arg(canvas->height())
                  .arg(tipOpen, tipFolded, fitWhy));
    }

    // ---- the hit area reaches past the drawn strip where the neighbour has an empty inset
    {
        const int reachL = eL->property("hitWidth").toInt(), reachB = eB->property("hitWidth").toInt();
        click(eL, QPointF(reachL - 2, eL->height() / 2)); // over the left rail's inset
        const bool l = !left->isVisible();
        click(eL);
        click(eB, QPointF(eB->width() / 2, eB->height() - reachB + 2)); // over the filmstrip's margin
        const bool b = !film->isVisible();
        click(eB);
        settle();
        check(
            QStringLiteral("UX-10 the strips answer clicks beyond their drawn width (left and bottom: %1 px)")
                .arg(reachL),
            l && b && left->isVisible() && film->isVisible() && reachL >= 12 && reachB >= 12,
            QStringLiteral("left %1, bottom %2").arg(l).arg(b));
    }

    // ---- all three folded: strips still on the edges, the canvas takes the rest, clicks land on prints
    click(eL);
    click(eR);
    click(eB);
    settle();
    {
        const QRectF a = rect(area), c = rect(canvas);
        const double s = eL->width();
        QString fitWhy, structWhy;
        const bool layoutOk = !left->isVisible() && !right->isVisible() && !film->isVisible() &&
                              eL->isVisible() && eR->isVisible() && eB->isVisible() &&
                              near(c.left(), a.left() + s) && near(c.right(), a.right() - s) &&
                              near(c.bottom(), a.bottom() - s) && near(c.top(), rect(top).bottom()) &&
                              structure(&structWhy);
        check(QStringLiteral(
                  "UX-10 all three folded: the strips stay on the edges and the canvas takes the rest, "
                  "whole scan at fit"),
              layoutOk && wholeAtFit(&fitWhy), QStringLiteral("canvas %1; %2").arg(r2s(c), fitWhy));
        snapshot(QStringLiteral("U022-all-folded"));
    }
    if (prints > 1) {
        const bool hit1 = clickOtherPrint(&why);
        window_->resize(1100, 700);
        settle();
        QString why2;
        const bool hit2 = clickOtherPrint(&why2);
        check(QStringLiteral(
                  "UX-10 clicks land on the print under the pointer after folding and after resizing "
                  "the window"),
              hit1 && hit2, why + QStringLiteral(" · ") + why2);
    } else {
        skip(QStringLiteral(
                 "UX-10 clicks land on the print under the pointer after folding and after resizing "
                 "the window"),
             QStringLiteral("one print on this scan"));
    }
    // unfold again (mouse)
    click(eL);
    click(eR);
    click(eB);
    settle();

    // ---- window sizes: minimum, default, large (U021: the top bar fits at the minimum too; was a known
    // issue)
    {
        QStringList bad;
        QQuickItem* zoom = findItem(QStringLiteral("topBarZoom"));
        auto topBarFits = [&] { return zoom && rect(zoom).right() <= rect(top).right() + 0.5; };
        for (const QSize sz : {QSize(1100, 640), QSize(1440, 900), QSize(1920, 1080)}) {
            window_->resize(sz);
            settle();
            QString st, f;
            const bool ok = structure(&st) && wholeAtFit(&f) && topBarFits();
            if (sz.width() == 1100) snapshot(QStringLiteral("U022-1100x700"));
            if (!ok)
                bad << QStringLiteral("%1×%2: %3; %4; zoom at %5, top bar %6")
                           .arg(sz.width())
                           .arg(sz.height())
                           .arg(st, f, zoom ? r2s(rect(zoom)) : QStringLiteral("missing"), r2s(rect(top)));
        }
        check(QStringLiteral(
                  "UX-10 window at 1100×640 (minimum), 1440×900, 1920×1080: filmstrip full width, rails "
                  "and canvas above it, strips on the edges, whole scan at fit, top bar fits"),
              bad.isEmpty(), bad.join(QStringLiteral(" | ")));
        window_->resize(1440, 900);
        settle();
    }

    // ---- keyboard: the strip is a button (Tab focus, Space); the View menu shortcuts still work
    {
        eL->forceActiveFocus();
        key(Qt::Key_Space, Qt::NoModifier, true, QStringLiteral(" "));
        key(Qt::Key_Space, Qt::NoModifier, false, QStringLiteral(" "));
        settle();
        const bool folded = !left->isVisible();
        key(Qt::Key_Space, Qt::NoModifier, true, QStringLiteral(" "));
        key(Qt::Key_Space, Qt::NoModifier, false, QStringLiteral(" "));
        settle();
        check(QStringLiteral("UX-10 an edge strip with keyboard focus folds and unfolds its panel (Space)"),
              eL->property("activeFocusOnTab").toBool() && folded && left->isVisible());
        canvas->forceActiveFocus();
    }
    const QString shortcutName =
        QStringLiteral("UX-10 the shortcuts still fold and unfold the panels (Ctrl+Alt+1 / 2 / 3 / 0)");
    if (window_->property("isMac").toBool()) {
        skip(shortcutName,
             QStringLiteral("macOS: the shortcuts belong to the native menu bar, which the offscreen "
                            "window does not have; the menu items call the same commands"));
    } else {
        auto chord = [&](int k, const QString& text) {
            key(k, Qt::ControlModifier | Qt::AltModifier, true, text);
            key(k, Qt::ControlModifier | Qt::AltModifier, false, text);
            settle();
        };
        QStringList steps;
        auto state = [&] {
            return QStringLiteral("%1%2%3")
                .arg(left->isVisible() ? 'L' : '-')
                .arg(right->isVisible() ? 'R' : '-')
                .arg(film->isVisible() ? 'F' : '-');
        };
        chord(Qt::Key_1, QStringLiteral("1"));
        steps << state();
        chord(Qt::Key_2, QStringLiteral("2"));
        steps << state();
        chord(Qt::Key_3, QStringLiteral("3"));
        steps << state();
        chord(Qt::Key_0, QStringLiteral("0")); // "All Panels": none shown → all shown
        steps << state();
        chord(Qt::Key_0, QStringLiteral("0")); // some shown → all folded
        steps << state();
        check(shortcutName, steps == QStringList{"-RF", "--F", "---", "LRF", "---"},
              steps.join(QStringLiteral(" → ")));
        chord(Qt::Key_0, QStringLiteral("0"));
    }

    // ---- stored for the next start: folded state and a width dragged with the grip
    {
        QQuickItem* grip = findItemIf([](QQuickItem* it) {
            return it->property("target").toString() == QLatin1String("rightRailWidth") && it->isVisible();
        });
        const int w0 = app_->settings().value("rightRailWidth").toInt();
        QQuickItem* rightRail = findItem(QStringLiteral("rightRail"));
        const double shown0 = rightRail ? rightRail->width() : 0;
        double shownMid = 0;
        int writesDuringDrag = -1, writesAtRelease = 0;
        if (grip) {
            // scene positions fixed at the press: the grip moves left while the rail widens
            QQuickItem* scene = window_->contentItem();
            const QPointF at = grip->mapToScene(QPointF(grip->width() / 2, grip->height() / 2));
            int writes = 0;
            auto counter = connect(app_, &AppController::settingsChanged, this, [&] { ++writes; });
            mouse(scene, at, QEvent::MouseButtonPress);
            for (int k = 1; k <= 4; ++k)
                mouse(scene, at + QPointF(-10 * k, 0), QEvent::MouseMove);
            waitFor([] { return false; }, 150); // the layout follows on the next frame
            writesDuringDrag = writes;
            shownMid = rightRail ? rightRail->width() : 0;
            mouse(scene, at + QPointF(-40, 0), QEvent::MouseButtonRelease);
            writesAtRelease = writes - writesDuringDrag;
            disconnect(counter);
        }
        // P3 (A-Q-P3): a drag of the grip moved every settings binding on each mouse move
        check(QStringLiteral(
                  "A-Q-P3 dragging a rail grip: the rail follows the pointer, the setting is written "
                  "once, on release"),
              grip && writesDuringDrag == 0 && writesAtRelease == 1 && shownMid > shown0 + 30,
              QStringLiteral("writes during the drag %1, at release %2; rail %3 → %4 px mid-drag")
                  .arg(writesDuringDrag)
                  .arg(writesAtRelease)
                  .arg(shown0)
                  .arg(shownMid));
        click(eL);
        settle();
        const int w1 = app_->settings().value("rightRailWidth").toInt();
        const bool stored =
            app_->storedSetting(QStringLiteral("rightRailWidth")).toInt() == w1 &&
            app_->storedSetting(QStringLiteral("showLeftRail")).toString() == QLatin1String("false");
        check(QStringLiteral(
                  "UX-10 a rail width dragged with the grip and a folded panel are stored for the next "
                  "start"),
              grip && w1 == w0 + 40 && stored,
              QStringLiteral("right rail %1 → %2 px, stored %3; left rail stored shown = %4")
                  .arg(w0)
                  .arg(w1)
                  .arg(app_->storedSetting(QStringLiteral("rightRailWidth")).toString(),
                       app_->storedSetting(QStringLiteral("showLeftRail")).toString()));
        app_->setSetting(QStringLiteral("showFilmstrip"), false);
        app_->setSetting(QStringLiteral("leftRailWidth"), 300);
        QObject* commands = window_->property("commands").value<QObject*>();
        if (commands) QMetaObject::invokeMethod(commands, "resetLayout");
        settle();
        const QVariantMap s = app_->settings();
        check(QStringLiteral("UX-10 Reset Layout: default rail widths and every panel shown"),
              commands && s.value("showLeftRail").toBool() && s.value("showRightRail").toBool() &&
                  s.value("showFilmstrip").toBool() && s.value("leftRailWidth").toInt() == 254 &&
                  s.value("rightRailWidth").toInt() == 300 && left->isVisible() && right->isVisible() &&
                  film->isVisible() && std::abs(left->width() - 254) < 0.5 &&
                  std::abs(right->width() - 300) < 0.5,
              QStringLiteral("left %1 px, right %2 px").arg(left->width()).arg(right->width()));
    }
    restore();
}

void SelfTest::runToolbar() {
    QMetaObject::invokeMethod(window_, "closeDialogs");
    const QVariantMap saved = app_->settings();
    const QStringList keys{"showLeftRail",   "showRightRail", "showFilmstrip", "leftRailWidth",
                           "rightRailWidth", "rightTab",      "exportFolder",  "exportFormat",
                           "geometryMode",   "applyUpright",  "finalMode",     "finalFormat"};
    auto settle = [] { waitFor([] { return false; }, 250); };
    auto restore = [&] {
        for (const auto& k : keys)
            app_->setSetting(k, saved.value(k));
        window_->resize(1440, 900);
        settle();
    };
    const QString d = QDir(dir_).filePath(QStringLiteral("toolbar"));
    QDir(d).removeRecursively();
    QDir().mkpath(d);
    const QString exportDir = QDir(d).filePath(QStringLiteral("export"));
    for (const auto& [k, v] : std::vector<std::pair<QString, QVariant>>{{"exportFolder", exportDir},
                                                                        {"exportFormat", "tif"},
                                                                        {"geometryMode", "crop"},
                                                                        {"applyUpright", false},
                                                                        {"finalMode", "real"},
                                                                        {"finalFormat", "tif"},
                                                                        {"showLeftRail", true},
                                                                        {"showRightRail", true},
                                                                        {"showFilmstrip", true},
                                                                        {"leftRailWidth", 254},
                                                                        {"rightRailWidth", 300},
                                                                        {"rightTab", 0}})
        app_->setSetting(k, v);
    app_->newProject();
    window_->resize(1440, 900);
    settle();
    QQuickItem* top = findItem(QStringLiteral("topBar"));
    // U031: no file cluster any more; the workspace switch leads the bar when the left rail is folded
    QQuickItem* file = findItem(QStringLiteral("topBarSwitch"));
    QQuickItem* tools = findItem(QStringLiteral("topBarTools"));
    QQuickItem* toggles = findItem(QStringLiteral("topBarToggles"));
    QQuickItem* eye = findItem(QStringLiteral("overlaysButton"));
    QQuickItem* view = findItem(QStringLiteral("viewSwitch"));
    QQuickItem* viewCompact = findItem(QStringLiteral("viewSwitchCompact"));
    QQuickItem* zoom = findItem(QStringLiteral("topBarZoom"));
    QQuickItem* steps = findItem(QStringLiteral("workflowSteps"));
    auto* canvas = qobject_cast<QQuickItem*>(findCanvas());
    const bool present =
        top && file && tools && toggles && eye && view && viewCompact && zoom && steps && canvas;
    check(QStringLiteral("UX-06 setup: top bar clusters, view switch, workflow steps"), present);
    if (!present) {
        restore();
        return;
    }
    auto rect = [](QQuickItem* it) { return it->mapRectToScene(QRectF(0, 0, it->width(), it->height())); };
    auto r2s = [](const QRectF& r) {
        return QStringLiteral("%1,%2 %3×%4").arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height());
    };
    auto shownView = [&] { return view->isVisible() ? view : viewCompact; };

    // ---- workflow steps before anything is imported: step 1 is next
    auto next = [&] { return steps->property("next").toInt(); };
    const int nextEmpty = next();

    app_->importScans({scan_});
    app_->waitIdle(300000);
    settle();

    // ---- order at a wide window: eye → view switch → zoom field, the view switch as one segmented control
    {
        const QRectF e = rect(eye), v = rect(view), z = rect(zoom), t = rect(top);
        check(
            QStringLiteral("UX-06 the view switch sits between the overlays button (eye) and the zoom field"),
            view->isVisible() && !viewCompact->isVisible() && e.right() <= v.left() &&
                v.right() <= z.left() && t.contains(e) && t.contains(v) && t.contains(z),
            QStringLiteral("eye %1 · view %2 · zoom %3").arg(r2s(e), r2s(v), r2s(z)));
    }

    // ---- every window size × rail widths: inside the bar, no overlap, eye → view → zoom, centre ≥ minimum
    {
        struct Rails {
            QString name;
            bool left, right;
            int lw, rw;
        };
        const std::vector<Rails> rails{{QStringLiteral("default rails"), true, true, 254, 300},
                                       {QStringLiteral("widest rails"), true, true, 380, 420},
                                       {QStringLiteral("left rail folded"), false, true, 254, 300},
                                       {QStringLiteral("both rails folded"), false, false, 254, 300}};
        QStringList bad, levels;
        // 1000×700 is below the window's minimum: only where the platform allows it (offscreen does), to
        // reach the last compaction step (− / + dropped)
        for (const QSize sz :
             {QSize(1000, 700), QSize(1100, 700), QSize(1280, 800), QSize(1440, 900), QSize(1920, 1080)}) {
            for (const auto& r : rails) {
                app_->setSetting(QStringLiteral("showLeftRail"), r.left);
                app_->setSetting(QStringLiteral("showRightRail"), r.right);
                app_->setSetting(QStringLiteral("leftRailWidth"), r.lw);
                app_->setSetting(QStringLiteral("rightRailWidth"), r.rw);
                window_->resize(sz);
                settle();
                if (sz.width() < 1100 && window_->width() != sz.width())
                    continue; // the platform keeps the minimum
                const QRectF t = rect(top);
                std::vector<std::pair<QString, QRectF>> shown;
                for (auto [name, item] : std::vector<std::pair<QString, QQuickItem*>>{{"switch", file},
                                                                                      {"tools", tools},
                                                                                      {"toggles", toggles},
                                                                                      {"view", shownView()},
                                                                                      {"zoom", zoom}})
                    if (item->isVisible()) shown.emplace_back(name, rect(item));
                QStringList why;
                for (size_t i = 0; i < shown.size(); ++i) {
                    if (shown[i].second.left() < t.left() - 0.5 || shown[i].second.right() > t.right() + 0.5)
                        why << shown[i].first + QStringLiteral(" outside the bar");
                    if (i > 0 && shown[i - 1].second.right() > shown[i].second.left() + 0.5)
                        why << shown[i - 1].first + QStringLiteral(" overlaps ") + shown[i].first;
                }
                const QRectF e = rect(eye), v = rect(shownView()), z = rect(zoom);
                if (!(e.right() <= v.left() + 0.5 && v.right() <= z.left() + 0.5))
                    why << QStringLiteral("order eye → view → zoom");
                // the canvas keeps 520 px (less below the window's minimum, where the rails are at their
                // minimums)
                if (sz.width() >= 1100 && canvas->width() < 520 - 0.5)
                    why << QStringLiteral("canvas %1 px").arg(canvas->width());
                const int level = top->property("level").toInt();
                const int lastLevel = top->property("lastLevel").toInt();
                if (level == lastLevel && findItemIf([](QQuickItem* it) {
                        return it->property("iconName").toString() == QLatin1String("zoomIn") &&
                               it->isVisible();
                    }))
                    why << QStringLiteral("− / + still shown at the last step");
                levels << QStringLiteral("%1×%2 %3: level %4")
                              .arg(sz.width())
                              .arg(sz.height())
                              .arg(r.name)
                              .arg(level);
                if (!why.isEmpty())
                    bad << QStringLiteral("%1×%2 %3 (level %4, bar %5): %6")
                               .arg(sz.width())
                               .arg(sz.height())
                               .arg(r.name)
                               .arg(level)
                               .arg(r2s(t), why.join(QStringLiteral(", ")));
                if (sz.width() == 1100 && r.lw == 380) snapshot(QStringLiteral("U021-1100-widest-rails"));
            }
        }
        QStringList needed;
        for (const auto& v : top->property("neededWidths").toList())
            needed << QString::number(v.toDouble());
        observe(QStringLiteral("UX-06 top bar levels"),
                {{"levels", QJsonArray::fromStringList(levels)},
                 {"neededWidths", needed.join(QStringLiteral(" / "))}});
        const bool reachedLast =
            levels.join(QLatin1Char(' '))
                .contains(QStringLiteral("level %1").arg(top->property("lastLevel").toInt()));
        check(QStringLiteral(
                  "UX-06 top bar at 1100×700 … 1920×1080 with default, widest and folded rails: nothing "
                  "outside the bar or overlapping, eye → view → zoom, canvas at least 520 px wide"),
              bad.isEmpty(), bad.join(QStringLiteral(" | ")));
        if (reachedLast)
            check(QStringLiteral(
                      "UX-06 below the window's minimum (1000×700): − / + dropped, still inside the bar"),
                  bad.isEmpty());
        else
            skip(QStringLiteral(
                     "UX-06 below the window's minimum (1000×700): − / + dropped, still inside the bar"),
                 QStringLiteral("the platform keeps the window at its minimum size"));
    }

    // ---- the compact view switch (narrowest case) changes the view; the 1–4 keys still update it
    {
        app_->setSetting(QStringLiteral("showLeftRail"), true);
        app_->setSetting(QStringLiteral("showRightRail"), true);
        app_->setSetting(QStringLiteral("leftRailWidth"), 380);
        app_->setSetting(QStringLiteral("rightRailWidth"), 420);
        window_->resize(1100, 700);
        settle();
        canvas->setProperty("mode", QStringLiteral("scan"));
        settle();
        bool picked = false, keyed = false;
        if (viewCompact->isVisible()) {
            viewCompact->forceActiveFocus();
            key(Qt::Key_Down, Qt::NoModifier, true);
            key(Qt::Key_Down, Qt::NoModifier, false);
            settle();
            picked = canvas->property("mode").toString() == QLatin1String("print");
            canvas->forceActiveFocus();
            key(Qt::Key_4, Qt::NoModifier, true, QStringLiteral("4"));
            key(Qt::Key_4, Qt::NoModifier, false, QStringLiteral("4"));
            settle();
            keyed = canvas->property("mode").toString() == QLatin1String("composite") &&
                    viewCompact->property("currentText").toString() ==
                        top->property("modes").toList().at(3).toMap().value("text").toString();
            key(Qt::Key_1, Qt::NoModifier, true, QStringLiteral("1"));
            key(Qt::Key_1, Qt::NoModifier, false, QStringLiteral("1"));
            settle();
        }
        check(QStringLiteral(
                  "UX-06 narrow window: the compact view switch changes the view (keyboard) and follows "
                  "the 1–4 keys"),
              viewCompact->isVisible() && picked && keyed,
              QStringLiteral("compact shown %1, picked %2, keys %3 (%4)")
                  .arg(viewCompact->isVisible())
                  .arg(picked)
                  .arg(keyed)
                  .arg(viewCompact->property("currentText").toString()));
        app_->setSetting(QStringLiteral("leftRailWidth"), 254);
        app_->setSetting(QStringLiteral("rightRailWidth"), 300);
        window_->resize(1440, 900);
        settle();
    }

    // ---- workflow steps follow the current print; a click leads to the step
    {
        const QString id = app_->currentItemId();
        QStringList trail;
        trail << QString::number(nextEmpty);
        trail << QString::number(next()); // imported (reviewed when the detection is sure)
        app_->setReviewed(id, true);
        settle();
        trail << QString::number(next());
        app_->exportImageAreas({id});
        app_->waitIdle(300000);
        settle();
        trail << QString::number(next());
        QVariantList rows;
        auto c = connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
        QVariantList urls;
        for (const auto& f : filesMatching(exportDir, QStringLiteral("*_EDIT_v001.tif")))
            urls << f;
        app_->relinkFiles(urls);
        app_->waitIdle(300000);
        disconnect(c);
        app_->applyRelink(rows);
        QMetaObject::invokeMethod(window_, "closeDialogs");
        settle();
        trail << QString::number(next());
        app_->exportFinal({id}, {});
        app_->waitIdle(300000);
        settle();
        trail << QString::number(next());
        const QString summary = findItem(QStringLiteral("workflowSummary"))
                                    ? findItem(QStringLiteral("workflowSummary"))->property("text").toString()
                                    : QString();
        // the importing step counts as done once a scan is in; detection of the fixture is sure (reviewed)
        const bool trailOk = trail.size() == 6 && trail.at(0) == QLatin1String("0") &&
                             (trail.at(1) == QLatin1String("1") || trail.at(1) == QLatin1String("2")) &&
                             trail.at(2) == QLatin1String("2") && trail.at(3) == QLatin1String("3") &&
                             trail.at(4) == QLatin1String("4") && trail.at(5) == QLatin1String("5");
        check(QStringLiteral(
                  "UX-06 workflow steps follow the print: import → detect/review → export → relink → "
                  "composite/final"),
              trailOk, trail.join(QStringLiteral(" → ")) + QStringLiteral(" · ") + summary);
        QQuickItem* s3 = findItem(QStringLiteral("workflowStep3"));
        QQuickItem* s5 = findItem(QStringLiteral("workflowStep5"));
        app_->setSetting(QStringLiteral("rightTab"), 0);
        canvas->setProperty("mode", QStringLiteral("scan"));
        settle();
        bool dialog = false;
        {
            QVariant open;
            QMetaObject::invokeMethod(window_, "dialogOpen", Q_RETURN_ARG(QVariant, open));
            dialog = open.toBool();
        }
        const QString at3 = s3 ? QStringLiteral("%1,%2 visible %3")
                                     .arg(s3->mapToScene(QPointF(10, 10)).x())
                                     .arg(s3->mapToScene(QPointF(10, 10)).y())
                                     .arg(s3->isVisible())
                               : QStringLiteral("missing");
        const bool clicked3 = s3 && click(s3);
        const int tab3 = app_->settings().value("rightTab").toInt();
        const bool toExport = clicked3 && tab3 == 1;
        const QString at5 = s5 ? QStringLiteral("%1–%2 visible %3, window %4×%5")
                                     .arg(s5->mapToScene(QPointF(0, 0)).x())
                                     .arg(s5->mapToScene(QPointF(s5->width(), 0)).x())
                                     .arg(s5->isVisible())
                                     .arg(window_->width())
                                     .arg(window_->height())
                               : QStringLiteral("missing");
        const bool clicked5 = s5 && click(s5);
        const int tab5 = app_->settings().value("rightTab").toInt();
        const bool toComposite =
            clicked5 && tab5 == 2 && canvas->property("mode").toString() == QLatin1String("composite");
        check(QStringLiteral("UX-06 a click on a workflow step leads to it (Export tab; Return tab with the "
                             "Composite view)"),
              toExport && toComposite,
              QStringLiteral("step 3 at %1, clicked %2 → tab %3; step 5 clicked %4 → tab %5, view %6; dialog "
                             "open %7; step 5 "
                             "at %8")
                  .arg(at3)
                  .arg(clicked3)
                  .arg(tab3)
                  .arg(clicked5)
                  .arg(tab5)
                  .arg(canvas->property("mode").toString())
                  .arg(dialog)
                  .arg(at5));
        snapshot(QStringLiteral("U021-steps"));
        canvas->setProperty("mode", QStringLiteral("scan"));
    }
    restore();
}

namespace {
bool isTextItem(const QQuickItem* it) {
    return it->inherits("QQuickText") || it->inherits("QQuickTextInput") || it->inherits("QQuickTextEdit");
}
bool shown(const QQuickItem* it) {
    for (const QQuickItem* p = it; p; p = p->parentItem())
        if (!p->isVisible() || p->opacity() <= 0.01) return false;
    return it->width() > 0.5 && it->height() > 0.5;
}
/// Characters of `text` the font (with its fallbacks) draws as the missing-glyph box.
QString missingGlyphs(const QString& text, const QFont& font) {
    QTextLayout layout(text, font);
    layout.beginLayout();
    while (layout.createLine().isValid()) {
    }
    layout.endLayout();
    QString missing;
    for (const QGlyphRun& run : layout.glyphRuns(-1, -1, QTextLayout::RetrieveAll)) {
        const QList<quint32> glyphs = run.glyphIndexes();
        const QList<qsizetype> at = run.stringIndexes();
        // no font file behind the run: Qt's box engine (no fonts found at all) draws every character as a
        // box, with the character code as "glyph" (Windows offscreen without QT_QPA_FONTDIR)
        // (its raw font has no font tables; familyName() would crash on it)
        const bool boxEngine = !run.rawFont().isValid() || run.rawFont().fontTable("cmap").isEmpty();
        for (qsizetype i = 0; i < glyphs.size(); ++i) {
            if (glyphs[i] != 0 && !boxEngine) continue;
            const qsizetype si = i < at.size() ? at[i] : -1;
            const QChar c = si >= 0 && si < text.size() ? text.at(si) : QChar(u'?');
            if (c.isSpace() || c.category() == QChar::Other_Control || c.category() == QChar::Other_Format)
                continue;
            if (!missing.contains(c)) missing += c;
        }
    }
    return missing;
}
/// "Item › Row › Text" with object names where there are some (for reports).
QString where(const QQuickItem* it) {
    QStringList parts;
    for (const QQuickItem* p = it; p && parts.size() < 4; p = p->parentItem())
        if (!p->objectName().isEmpty()) parts.prepend(p->objectName());
    return parts.isEmpty() ? QString::fromLatin1(it->metaObject()->className())
                           : parts.join(QStringLiteral(" › "));
}
/// The part of `it` left visible by its clipping parents, in scene coordinates (empty: scrolled out of view).
QRectF visiblePart(const QQuickItem* it) {
    QRectF r = it->mapRectToScene(QRectF(0, 0, it->width(), it->height()));
    for (const QQuickItem* p = it->parentItem(); p; p = p->parentItem())
        if (p->clip()) r = r.intersected(p->mapRectToScene(QRectF(0, 0, p->width(), p->height())));
    return r;
}
/// Items in paint order (children by z, then by declaration), depth first.
void paintOrder(QQuickItem* it, std::vector<QQuickItem*>& out) {
    out.push_back(it);
    QList<QQuickItem*> kids = it->childItems();
    std::stable_sort(kids.begin(), kids.end(), [](QQuickItem* a, QQuickItem* b) { return a->z() < b->z(); });
    for (QQuickItem* k : kids)
        paintOrder(k, out);
}
/// Draws something opaque enough to hide what lies below (a filled rectangle, text, an image, a canvas).
bool paints(const QQuickItem* it) {
    if (it->inherits("QQuickRectangle")) {
        const QColor c = it->property("color").value<QColor>();
        return c.alpha() > 200;
    }
    return it->inherits("QQuickImage") || it->inherits("QQuickPaintedItem");
}
} // namespace

namespace {
// WCAG 2.x relative luminance and contrast ratio (sRGB)
double relativeLuminance(const QColor& c) {
    auto lin = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * lin(c.redF()) + 0.7152 * lin(c.greenF()) + 0.0722 * lin(c.blueF());
}
double contrastRatio(const QColor& a, const QColor& b) {
    const double la = relativeLuminance(a), lb = relativeLuminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}
} // namespace

void SelfTest::runThemeTokens() {
    QQmlEngine* engine = qmlEngine(window_);
    QObject* theme = engine ? engine->singletonInstance<QObject*>("FrameKeeper", "Theme") : nullptr;
    check(QStringLiteral("U030 the Theme singleton is reachable"), theme != nullptr);
    if (!theme) return;
    const QString savedTheme = app_->settings().value("theme").toString();
    // F17 A1: the v2 roles (pro-polish-spec §3) that every theme maps
    const QStringList roles = {"lineRegion",
                               "lineSection",
                               "surfaceWell",
                               "surfaceGrid",
                               "surfacePanel",
                               "surfacePanelHeader",
                               "surfaceCanvas",
                               "cellFill",
                               "cellHover",
                               "cellSelected",
                               "cellSelectedBorder",
                               "cellCurrent",
                               "cellCurrentRing",
                               "cellCurrentGap",
                               "controlFill",
                               "controlHover",
                               "controlStroke",
                               "selectionFill",
                               "textPrimary",
                               "textSecondary",
                               "textTertiary",
                               "accent",
                               "textOnAccent",
                               "focusRing",
                               "error",
                               "warning",
                               "ratingStarFilled",
                               "ratingStarEmpty",
                               "labelRed",
                               "labelYellow",
                               "labelGreen",
                               "labelBlue",
                               "labelPurple",
                               "labelTint",
                               "scrim",
                               "glyphOnScrim",
                               "badgeFill",
                               "fontCaption",
                               "fontBody",
                               "fontSectionTitle",
                               "fontRailTitle",
                               "fontWorkspace",
                               "fontDialogTitle",
                               "fontHud",
                               "fontPageTitle",
                               "fontDisplay",
                               "spacing2xs",
                               "spacing3xl",
                               "radiusRegion",
                               "radiusCell",
                               "radiusControl",
                               "radiusCard",
                               "iconInline",
                               "iconStatus",
                               "iconButton",
                               "iconTool",
                               "iconEmpty",
                               "surfaceCanvasChoices",
                               "labelColors"};
    // translucent by design (overlays, dims) or transparent by design (no dark field border)
    const QSet<QString> translucent = {"hoverOverlay", "pressedOverlay", "badgeFill", "scrim", "modalDim"};
    const QSet<QString> zeroAllowed = {"radiusRegion"};
    // the roles that must differ between the themes (the light theme maps them, not inherits them)
    const QStringList mapped = {"lineRegion",         "surfaceWell",   "surfaceGrid",      "surfacePanel",
                                "surfacePanelHeader", "cellFill",      "cellSelected",     "cellCurrent",
                                "controlFill",        "selectionFill", "textPrimary",      "textSecondary",
                                "textTertiary",       "accent",        "ratingStarFilled", "labelYellow"};
    std::map<QString, std::map<QString, QColor>> colours; // theme → token → value
    for (const QString which : {QStringLiteral("dark"), QStringLiteral("light")}) {
        app_->setSetting(QStringLiteral("theme"), which);
        const bool wantDark = which == QLatin1String("dark");
        waitFor([&] { return theme->property("dark").toBool() == wantDark; }, 2000);
        QStringList problems;
        if (theme->property("dark").toBool() != wantDark) problems << QStringLiteral("theme did not switch");
        const QMetaObject* mo = theme->metaObject();
        int count = 0;
        for (int i = QObject::staticMetaObject.propertyCount(); i < mo->propertyCount(); ++i) {
            const QMetaProperty p = mo->property(i);
            const QString name = QString::fromLatin1(p.name());
            if (name == QLatin1String("dark")) continue;
            QVariant v = p.read(theme);
            if (v.metaType() == QMetaType::fromType<QJSValue>()) v = v.value<QJSValue>().toVariant();
            ++count;
            if (!v.isValid() || v.isNull()) {
                problems << name + QStringLiteral(" undefined");
                continue;
            }
            if (v.metaType() == QMetaType::fromType<QColor>()) {
                const QColor c = v.value<QColor>();
                colours[which][name] = c;
                const bool transparentOk = name == QLatin1String("controlStroke") && wantDark;
                if (!c.isValid())
                    problems << name + QStringLiteral(" invalid colour");
                else if (c.alpha() == 0 && !transparentOk)
                    problems << name + QStringLiteral(" transparent");
                else if (c.alpha() < 255 && !translucent.contains(name) && !transparentOk)
                    problems << name + QStringLiteral(" translucent (%1)").arg(c.alpha());
            } else if (v.typeId() == QMetaType::Int || v.typeId() == QMetaType::Double) {
                const double d = v.toDouble();
                if (!std::isfinite(d) || d < 0 || (d == 0 && !zeroAllowed.contains(name)))
                    problems << name + QStringLiteral(" = %1").arg(d);
            } else if (name == QLatin1String("surfaceCanvasChoices")) {
                const QVariantList l = v.toList();
                bool ok = l.size() == 5;
                for (const QVariant& e : l)
                    ok = ok && QColor::fromString(e.toString()).isValid();
                if (!ok) problems << name + QStringLiteral(" (%1 entries)").arg(l.size());
            } else if (name == QLatin1String("labelColors")) {
                const QVariantMap m = v.toMap();
                for (const QString label :
                     {QStringLiteral("red"), QStringLiteral("yellow"), QStringLiteral("green"),
                      QStringLiteral("blue"), QStringLiteral("purple")}) {
                    const QString token = QStringLiteral("label") + label.left(1).toUpper() + label.mid(1);
                    if (m.value(label).value<QColor>() != theme->property(token.toLatin1()).value<QColor>())
                        problems << name + QStringLiteral(".") + label + QStringLiteral(" ≠ ") + token;
                }
            }
        }
        for (const QString& r : roles)
            if (mo->indexOfProperty(r.toLatin1()) < 0) problems << r + QStringLiteral(" missing");
        check(QStringLiteral("U030 every theme token resolves in both themes (%1)").arg(which),
              problems.isEmpty(),
              problems.isEmpty() ? QStringLiteral("%1 tokens").arg(count)
                                 : problems.join(QStringLiteral(", ")));
    }
    {
        QStringList same;
        for (const QString& r : mapped)
            if (colours["dark"][r] == colours["light"][r]) same << r;
        check(QStringLiteral("U030 the light theme maps every role"), same.isEmpty(),
              same.isEmpty() ? QStringLiteral("%1 roles differ").arg(mapped.size())
                             : same.join(QStringLiteral(", ")));
    }
    // F17 A3: text ≥ 4.5:1, state borders and marks ≥ 3:1, on the surfaces they are used on (ui-reference
    // §4.2)
    struct Pair {
        const char* fg;
        const char* bg;
        double min;
    };
    std::vector<Pair> pairs;
    for (const char* text : {"textPrimary", "textSecondary", "textTertiary"})
        for (const char* bg : {"surfacePanel", "surfacePanelHeader", "cellFill", "cellHover", "controlFill",
                               "surfaceWell", "surfaceGrid"})
            pairs.push_back({text, bg, 4.5});
    for (const char* text : {"textPrimary", "textSecondary"}) // tertiary is never used on selected states
        for (const char* bg : {"cellSelected", "cellCurrent", "selectionFill"})
            pairs.push_back({text, bg, 4.5});
    for (const char* text : {"error", "warning"})
        for (const char* bg : {"surfacePanel", "surfacePanelHeader", "cellFill"})
            pairs.push_back({text, bg, 4.5});
    pairs.push_back({"textOnAccent", "accent", 4.5});
    for (const char* bg : {"surfacePanel", "surfacePanelHeader"})
        pairs.push_back({"checkStroke", bg, 3.0}); // ST-U042-2: an unchecked check box's edge
    for (const char* bg : {"cellSelected", "surfaceGrid"})
        pairs.push_back({"cellSelectedBorder", bg, 3.0});
    for (const char* bg : {"cellCurrent", "cellCurrentGap", "surfaceGrid", "surfacePanel",
                           "surfacePanelHeader", "controlFill"})
        pairs.push_back({"accent", bg, 3.0}); // current ring and focus ring
    for (const char* mark : {"ratingStarFilled", "ratingStarEmpty", "labelRed", "labelYellow", "labelGreen",
                             "labelBlue", "labelPurple"})
        for (const char* bg : {"cellFill", "surfacePanel"})
            pairs.push_back({mark, bg, 3.0});
    for (const QString which : {QStringLiteral("dark"), QStringLiteral("light")}) {
        QStringList fails;
        double lowestMargin = 1e9;
        QString lowest;
        for (const Pair& p : pairs) {
            const QColor fg = colours[which][QString::fromLatin1(p.fg)];
            const QColor bg = colours[which][QString::fromLatin1(p.bg)];
            const double r = contrastRatio(fg, bg);
            if (!fg.isValid() || !bg.isValid() || r < p.min)
                fails << QStringLiteral("%1 on %2 %3:1 < %4").arg(p.fg, p.bg).arg(r, 0, 'f', 2).arg(p.min);
            if (r - p.min < lowestMargin) {
                lowestMargin = r - p.min;
                lowest = QStringLiteral("lowest %1 on %2 %3:1 (needs %4)")
                             .arg(p.fg, p.bg)
                             .arg(r, 0, 'f', 2)
                             .arg(p.min);
            }
        }
        check(QStringLiteral("U030 contrast (%1): text ≥ 4.5:1, state borders and marks ≥ 3:1").arg(which),
              fails.isEmpty(),
              fails.isEmpty() ? QStringLiteral("%1 pairs; %2").arg(pairs.size()).arg(lowest)
                              : fails.join(QStringLiteral("; ")));
    }
    app_->setSetting(QStringLiteral("theme"), savedTheme);
    waitFor([] { return false; }, 100);
}

int SelfTest::runTextLayout() {
    QMetaObject::invokeMethod(window_, "closeDialogs");
    const QVariantMap saved = app_->settings();
    const QStringList keys{"showLeftRail",   "showRightRail", "showFilmstrip", "leftRailWidth",
                           "rightRailWidth", "rightTab",      "theme"};
    auto settle = [] { waitFor([] { return false; }, 250); };
    auto restore = [&] {
        for (const auto& k : keys)
            app_->setSetting(k, saved.value(k));
        window_->resize(1440, 900);
        settle();
    };
    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    for (const auto& [k, v] : std::vector<std::pair<QString, QVariant>>{
             {"showFilmstrip", true}, {"leftRailWidth", 254}, {"rightRailWidth", 300}})
        app_->setSetting(k, v);
    expandSections(true); // U032: folded sections hide labels the matrix must see
    QQuickItem* root = window_->contentItem();
    const QRectF win(0, 0, window_->width(), window_->height());
    auto rect = [](const QQuickItem* it) {
        return it->mapRectToScene(QRectF(0, 0, it->width(), it->height()));
    };

    std::set<QString> problems; // "kind · where · text · detail", once each across the matrix
    int texts = 0, elided = 0;
    QStringList elidedSample;
    std::set<QString> fontsSeen;
    auto inspect = [&](const QString& state) {
        std::vector<QQuickItem*> order;
        paintOrder(root, order);
        const QRectF w(0, 0, window_->width(), window_->height());
        for (size_t idx = 0; idx < order.size(); ++idx) {
            QQuickItem* it = order[idx];
            if (!isTextItem(it) || !shown(it)) continue;
            // scrolled out of its list: not on screen (a text half in view is still checked below)
            if (visiblePart(it).isEmpty()) continue;
            const QString text = it->property("text").toString();
            if (text.trimmed().isEmpty()) continue;
            ++texts;
            const QFont font = it->property("font").value<QFont>();
            fontsSeen.insert(QFontInfo(font).family());
            const QString plain = it->property("textFormat").toInt() == 1 /* RichText */
                                      ? QString(text).remove(QRegularExpression(QStringLiteral("<[^>]*>")))
                                      : text;
            const QString missing = missingGlyphs(plain, font);
            const QString shortText = plain.left(48);
            if (!missing.isEmpty())
                problems.insert(QStringLiteral("no glyph · %1 · \"%2\" · missing %3 (%4) · %5")
                                    .arg(where(it), shortText, missing, QFontInfo(font).family(), state));
            const QRectF r = rect(it);
            // text wider than its own box with neither eliding nor wrapping
            if (it->inherits("QQuickText")) {
                const int elide = it->property("elide").toInt(); // 3 = ElideNone
                const int wrap = it->property("wrapMode").toInt();
                const double cw = it->property("contentWidth").toDouble();
                if (it->property("truncated").toBool()) {
                    ++elided;
                    if (elidedSample.size() < 12 && !elidedSample.contains(shortText))
                        elidedSample << shortText;
                    // values (paths, file names, status) may be shortened; labels, titles and buttons may not
                    static const QStringList labels{"fieldLabel", "buttonLabel", "sectionTitle",
                                                    "segmentLabel", "workspaceTabLabel"};
                    if (labels.contains(it->objectName()))
                        problems.insert(QStringLiteral("label cut · %1 · \"%2\" · %3 of %4 px shown · %5")
                                            .arg(where(it->parentItem()), shortText)
                                            .arg(it->width(), 0, 'f', 0)
                                            .arg(it->property("implicitWidth").toDouble(), 0, 'f', 0)
                                            .arg(state));
                }
                if (elide == 3 && wrap == 0 && cw > it->width() + 1.5)
                    problems.insert(QStringLiteral("wider than its box · %1 · \"%2\" · %3 > %4 px · %5")
                                        .arg(where(it), shortText)
                                        .arg(cw, 0, 'f', 0)
                                        .arg(it->width(), 0, 'f', 0)
                                        .arg(state));
            }
            // outside the window
            if (r.left() < w.left() - 1 || r.right() > w.right() + 1 || r.bottom() > w.bottom() + 1)
                problems.insert(
                    QStringLiteral("outside the window · %1 · \"%2\" · %3").arg(where(it), shortText, state));
            // cut by a clipping parent: at the side (a vertically scrolling list only scrolls up and down)
            for (QQuickItem* p = it->parentItem(); p; p = p->parentItem()) {
                if (!p->clip()) continue;
                const QRectF c = rect(p);
                const bool flick = p->inherits("QQuickFlickable");
                const bool hScroll = flick && p->property("contentWidth").toDouble() > p->width() + 1;
                const bool vScroll = flick && p->property("contentHeight").toDouble() > p->height() + 1;
                const bool sideCut =
                    !hScroll && (r.left() < c.left() - 1.5 || r.right() > c.right() + 1.5) && r.intersects(c);
                const bool vCut = !vScroll && !flick &&
                                  (r.top() < c.top() - 1.5 || r.bottom() > c.bottom() + 1.5) &&
                                  r.intersects(c);
                if (sideCut || vCut)
                    problems.insert(QStringLiteral("cut by %1 · %2 · \"%3\" · text %4–%5, visible %6–%7 · %8")
                                        .arg(where(p), where(it), shortText)
                                        .arg(sideCut ? r.left() : r.top(), 0, 'f', 0)
                                        .arg(sideCut ? r.right() : r.bottom(), 0, 'f', 0)
                                        .arg(sideCut ? c.left() : c.top(), 0, 'f', 0)
                                        .arg(sideCut ? c.right() : c.bottom(), 0, 'f', 0)
                                        .arg(state));
                break; // the nearest clipping parent decides
            }
        }
        // a rail wider inside than outside: name what does not fit (the widest controls running past its
        // edge)
        for (const char* railName : {"leftRail", "rightRail"}) {
            QQuickItem* rail = findItem(QString::fromLatin1(railName));
            if (!rail || !shown(rail)) continue;
            const QRectF rr = rect(rail);
            std::vector<std::pair<double, QString>> wide;
            for (QQuickItem* d : order) {
                if (!rail->isAncestorOf(d) || !shown(d) || d->inherits("QQuickLayout")) continue;
                if (!(d->inherits("QQuickControl") || isTextItem(d) || d->inherits("QQuickRectangle")))
                    continue;
                const QRectF dr = rect(d);
                if (dr.right() <= rr.right() + 1 || visiblePart(d).isEmpty()) continue;
                const QString t = d->property("text").toString().left(24);
                wide.emplace_back(
                    d->implicitWidth(),
                    QStringLiteral("%1%2 %3 px (implicit %4) at %5–%6")
                        .arg(where(d), t.isEmpty() ? QString() : QStringLiteral(" \"%1\"").arg(t))
                        .arg(d->width(), 0, 'f', 0)
                        .arg(d->implicitWidth(), 0, 'f', 0)
                        .arg(dr.left(), 0, 'f', 0)
                        .arg(dr.right(), 0, 'f', 0));
            }
            if (wide.empty()) continue;
            std::sort(wide.begin(), wide.end(),
                      [](const auto& a, const auto& b) { return a.first > b.first; });
            QStringList top;
            for (size_t i = 0; i < wide.size() && i < 6; ++i)
                top << wide[i].second;
            // the cause usually sits inside the rail: the innermost item whose own (implicit) width reaches
            // past the rail's right edge, and its widest part with the texts in it (parts of a layout that do
            // not fill keep their own width, so one long value widens the whole rail)
            QStringList rows;
            {
                QQuickItem* over = nullptr;
                for (QQuickItem* d : order) {
                    if (!rail->isAncestorOf(d) || !shown(d) || d->implicitWidth() <= 0) continue;
                    if (d->mapToScene(QPointF(0, 0)).x() + d->implicitWidth() <= rr.right() + 1) continue;
                    if (!over || over->isAncestorOf(d)) over = d;
                }
                QQuickItem* part = nullptr;
                if (over)
                    for (QQuickItem* c : over->childItems())
                        if (shown(c) && (!part || c->implicitWidth() > part->implicitWidth())) part = c;
                if (over) {
                    QStringList texts;
                    for (const QQuickItem* e : order)
                        if ((part ? part : over)->isAncestorOf(e) && isTextItem(e) && shown(e) &&
                            texts.size() < 4)
                            texts << QStringLiteral("\"%1\" %2 px")
                                         .arg(e->property("text").toString().left(32))
                                         .arg(e->implicitWidth(), 0, 'f', 0);
                    rows << QStringLiteral("%1 asks %2 px, widest part %3 px: %4")
                                .arg(where(over))
                                .arg(over->implicitWidth(), 0, 'f', 0)
                                .arg(part ? part->implicitWidth() : 0.0, 0, 'f', 0)
                                .arg(texts.join(QStringLiteral(", ")));
                }
            }
            // what holds it wide: the deepest items past the edge with their layout minimum (FK-009, ja on
            // Windows: a 254 px rail whose sections were laid out 256 px wide)
            {
                std::vector<std::pair<int, QString>> held;
                for (QQuickItem* d : order) {
                    if (!rail->isAncestorOf(d) || !shown(d) || rect(d).right() <= rr.right() + 1) continue;
                    int depth = 0;
                    for (QQuickItem* up = d; up && up != rail; up = up->parentItem())
                        ++depth;
                    const QQmlProperty minP(d, QStringLiteral("Layout.minimumWidth"), qmlContext(d));
                    const QString heldText = d->property("text").toString().left(24);
                    held.emplace_back(
                        depth,
                        QStringLiteral("%1%2 w %3 min %4 impl %5")
                            .arg(QString::fromLatin1(d->metaObject()->className()),
                                 heldText.isEmpty() ? QString() : QStringLiteral(" \"%1\"").arg(heldText))
                            .arg(d->width(), 0, 'f', 0)
                            .arg(minP.isValid() ? minP.read().toDouble() : -1.0, 0, 'f', 0)
                            .arg(d->implicitWidth(), 0, 'f', 0));
                }
                std::sort(held.begin(), held.end(),
                          [](const auto& x, const auto& y) { return x.first > y.first; });
                QStringList deep;
                for (size_t hk = 0; hk < held.size() && hk < 8; ++hk)
                    deep << QStringLiteral("d%1 %2").arg(held[hk].first).arg(held[hk].second);
                rows << QStringLiteral("deepest past the edge: ") + deep.join(QStringLiteral(", "));
            }
            problems.insert(QStringLiteral("wider than the rail · %1 (%2 px) · %3%4 · %5")
                                .arg(QString::fromLatin1(railName))
                                .arg(rr.width(), 0, 'f', 0)
                                .arg(top.join(QStringLiteral("; ")),
                                     rows.isEmpty()
                                         ? QString()
                                         : QStringLiteral(" · rows: ") + rows.join(QStringLiteral("; ")),
                                     state));
        }
        // key controls: nothing painted later covers their middle
        QStringList keyNames{QStringLiteral("edgeLeft"),
                             QStringLiteral("edgeRight"),
                             QStringLiteral("edgeBottom"),
                             QStringLiteral("viewSwitch"),
                             QStringLiteral("viewSwitchCompact"),
                             QStringLiteral("zoomField"),
                             QStringLiteral("overlaysButton"),
                             QStringLiteral("editWorkspaceSwitch"),
                             QStringLiteral("topBarWorkspaceSwitch"),
                             QStringLiteral("activityEdit")};
        for (int i = 1; i <= 5; ++i)
            keyNames << QStringLiteral("workflowStep%1").arg(i);
        std::vector<QQuickItem*> keysFound;
        for (const auto& n : keyNames)
            if (QQuickItem* k = findItem(n); k && shown(k)) keysFound.push_back(k);
        QQuickItem* topBar = findItem(QStringLiteral("topBar"));
        for (QQuickItem* tb : order) // the top bar's buttons
            if (topBar && topBar->isAncestorOf(tb) && !tb->property("iconName").toString().isEmpty() &&
                tb->inherits("QQuickAbstractButton") && shown(tb))
                keysFound.push_back(tb);
        for (QQuickItem* k : keysFound) {
            const QRectF kr = visiblePart(k);
            if (kr.width() < 0.5 * k->width() || kr.height() < 0.5 * k->height()) {
                problems.insert(QStringLiteral("covered · %1 · cut by its panel · %2").arg(where(k), state));
                continue;
            }
            const QPointF mid = kr.center();
            const auto pos = std::find(order.begin(), order.end(), k);
            for (auto it = pos + 1; it != order.end(); ++it) {
                QQuickItem* o = *it;
                if (k->isAncestorOf(o) || !shown(o) || !paints(o) || o->inherits("QQuickPopupItem")) continue;
                bool inPopup = false;
                for (QQuickItem* p = o; p; p = p->parentItem())
                    if (p->inherits("QQuickOverlay") || p->objectName() == QLatin1String("toasts"))
                        inPopup = true;
                if (inPopup) continue;
                if (rect(o).contains(mid)) {
                    problems.insert(
                        QStringLiteral("covered · %1 · by %2 · %3").arg(where(k), where(o), state));
                    break;
                }
            }
        }
    };

    // ---- A-Q (QML audit, U039d): shortcuts as the menus write them, names that agree, icons, focus ring
    {
        const bool mac = app_->platform() == QLatin1String("macos");
        auto native = [](const char* portable) {
            return QKeySequence(QString::fromLatin1(portable), QKeySequence::PortableText)
                .toString(QKeySequence::NativeText);
        };
        // M5: File ▸ New Project shows its shortcut, not the StandardKey's number (Windows, Linux menu bar)
        QQuickItem* menuLoader = findItemIf([](QQuickItem* i) {
            return i->property("source").toString().endsWith(QLatin1String("AppMenuBar.qml"));
        });
        QObject* menuBar = menuLoader ? menuLoader->property("item").value<QObject*>() : nullptr;
        if (menuBar) {
            QQuickItem* newProject = nullptr;
            QQmlListReference menus(menuBar, "menus");
            for (qsizetype m = 0; m < menus.count(); ++m)
                for (QQuickItem* i : menuEntries(menus.at(m)))
                    if (i->objectName() == QLatin1String("menuNewProject")) newProject = i;
            QStringList texts;
            std::function<void(QQuickItem*)> collect = [&](QQuickItem* it) {
                if (it->inherits("QQuickText")) texts << it->property("text").toString();
                for (QQuickItem* c : it->childItems())
                    collect(c);
            };
            if (newProject) collect(newProject);
            const QString expected = native("Ctrl+N");
            check(QStringLiteral("A-Q-M5 the menu bar shows New Project's shortcut as %1 (not a number)")
                      .arg(expected),
                  texts.contains(expected), texts.join(QStringLiteral(" | ")));
        } else {
            skip(QStringLiteral("A-Q-M5 the menu bar shows New Project's shortcut (not a number)"),
                 QStringLiteral("native menu bar (macOS)"));
        }
        // L1 + consistency 5: top-bar tooltips name the shortcuts as the menus do; the export button (the
        // selection) does not claim File ▸ Export Image Areas…'s Ctrl/⌘+E (every print)
        QQuickItem* topBar = findItem(QStringLiteral("topBar"));
        auto toolTip = [&](const char* icon) {
            QQuickItem* b = findItemIf([&](QQuickItem* i) {
                return topBar && topBar->isAncestorOf(i) &&
                       i->property("iconName").toString() == QLatin1String(icon);
            });
            return b ? b->property("shortcutText").toString() : QStringLiteral("(no button)");
        };
        // U031: Relink and Export Selected left the top bar; their menu items keep the shortcuts (A8 check)
        const QString overlays = toolTip("eye"), zoomOut = toolTip("zoomOut");
        const bool tipsAgree = overlays == (mac ? QStringLiteral("⇧⌘H") : native("Ctrl+Shift+H")) &&
                               zoomOut == (mac ? QStringLiteral("⌘-") : native("Ctrl+-"));
        check(QStringLiteral("A-Q-L1 top-bar tooltips write shortcuts as the menus do"), tipsAgree,
              QStringLiteral("overlays '%1', zoom out '%2'").arg(overlays, zoomOut));
        // consistency 4: one name for the relink stage — the right rail's tab, its section and the workflow
        // step
        QQuickItem* rightRail = findItem(QStringLiteral("rightRail"));
        QString tabText, stepText;
        QStringList sectionTitles;
        if (rightRail)
            findItemIf([&](QQuickItem* i) {
                if (!rightRail->isAncestorOf(i)) return false;
                if (i->metaObject()->indexOfSignal("activated(QVariant)") >= 0 && tabText.isEmpty()) {
                    const QVariantList m = plainVariant(i->property("model")).toList();
                    if (m.size() == 3) tabText = plainVariant(m.at(2)).toMap().value("text").toString();
                }
                if (i->metaObject()->indexOfProperty("resettable") >= 0)
                    sectionTitles << i->property("title").toString();
                if (i->objectName() == QLatin1String("workflowSteps")) {
                    const QVariantList n = plainVariant(i->property("names")).toList();
                    if (n.size() >= 4) stepText = n.at(3).toString();
                }
                return false;
            });
        check(QStringLiteral(
                  "A-Q-C4 one name for the relink stage: right-rail tab, its section and the workflow "
                  "step"),
              !tabText.isEmpty() && tabText == stepText && sectionTitles.contains(tabText),
              QStringLiteral("tab '%1', step '%2', sections %3")
                  .arg(tabText, stepText, sectionTitles.join(QStringLiteral(", "))));
        // consistency 4: Show, not Reveal (macOS), for the file manager
        QString revealText;
        if (QQuickItem* leftRail = findItem(QStringLiteral("leftRail")))
            findItemIf([&](QQuickItem* i) {
                if (!leftRail->isAncestorOf(i)) return false;
                for (QObject* o : i->children())
                    if (o->inherits("QQuickMenu"))
                        for (QQuickItem* e : menuEntries(o))
                            if (e->objectName() == QLatin1String("revealScan"))
                                revealText = e->property("text").toString();
                return !revealText.isEmpty();
            });
        check(QStringLiteral(
                  "A-Q-C4 the scan list's menu says Show in Finder / Show in Explorer, as everywhere"),
              revealText == QCoreApplication::translate("LeftRail", "Show in Finder") ||
                  revealText == QCoreApplication::translate("LeftRail", "Show in Explorer"),
              revealText.isEmpty() ? QStringLiteral("no such menu item") : revealText);
        // L12: icons are drawn anti-aliased (curve renderer; the software scene graph uses its own)
        int shapes = 0, smooth = 0;
        findItemIf([&](QQuickItem* i) {
            if (!i->inherits("QQuickShape")) return false;
            ++shapes;
            const int idx = i->metaObject()->indexOfProperty("preferredRendererType");
            const QMetaProperty p = idx >= 0 ? i->metaObject()->property(idx) : QMetaProperty();
            if (p.isValid() && p.read(i).toInt() == p.enumerator().keyToValue("CurveRenderer") &&
                i->antialiasing())
                ++smooth;
            return false;
        });
        check(QStringLiteral("A-Q-L12 icons ask for anti-aliased drawing"), shapes > 0 && smooth == shapes,
              QStringLiteral("%1 of %2 icon shapes").arg(smooth).arg(shapes));
        // L14: a rail section's header shows the keyboard focus (Tab)
        QQuickItem* header = findItemIf([](QQuickItem* i) {
            return i->isVisible() && i->inherits("QQuickAbstractButton") && i->parentItem() &&
                   i->parentItem()->metaObject()->indexOfProperty("resettable") >= 0;
        });
        int ring = -1;
        if (header) {
            header->forceActiveFocus(Qt::TabFocusReason);
            QCoreApplication::processEvents();
            if (QQuickItem* bg = header->property("background").value<QQuickItem*>())
                ring = bg->property("border").value<QObject*>()
                           ? bg->property("border").value<QObject*>()->property("width").toInt()
                           : -1;
            if (QObject* cv = findCanvas()) qobject_cast<QQuickItem*>(cv)->forceActiveFocus();
        }
        check(QStringLiteral("A-Q-L14 a rail section header shows the keyboard focus"), header && ring == 2,
              QStringLiteral("focus ring %1 px").arg(ring));
    }

    bool menuOk = true, libraryWideOk = true, dialogFits = true;
    QStringList menuDetail, libraryWideDetail, dialogDetail;
    // A new window size, a rail that comes back from folded and a newly shown tab get their widths over some
    // frames; a busy computer has not drawn them after settle() (Linux CI, 2026-12-27: section headers of the
    // new tab at 515 px in a 300 px rail; rails as tall as the window had been). Waits for them, 3 s at most:
    // a rail that stays too wide is judged as it is.
    const auto railsLaidOut = [&] {
        for (const char* name : {"leftRail", "rightRail"}) {
            QQuickItem* rail = findItem(QString::fromLatin1(name));
            if (!rail || !rail->isVisible()) continue;
            if (rail->mapToScene(QPointF(0, rail->height())).y() > window_->height() + 1) return false;
            const double right = rail->mapToScene(QPointF(rail->width(), 0)).x() + 1;
            if (findItemIf([&](QQuickItem* i) {
                    return i->objectName() == QLatin1String("sectionHeader") && i->isVisible() &&
                           rail->isAncestorOf(i) && i->mapToScene(QPointF(i->width(), 0)).x() > right;
                }))
                return false;
        }
        return true;
    };
    const auto waitForRails = [&] {
        // layouts are done when a frame is drawn: ask for one, a window without a screen may not draw by
        // itself
        const auto drawnAndLaidOut = [&] {
            window_->update();
            return railsLaidOut();
        };
        if (waitFor(drawnAndLaidOut, 3000)) return;
        const QQuickItem* content = window_->contentItem();
        observe(QStringLiteral("FK-009 rails not laid out after 3 s"),
                {{"window", QStringLiteral("%1×%2").arg(window_->width()).arg(window_->height())},
                 {"content", QStringLiteral("%1×%2").arg(content->width()).arg(content->height())},
                 {"exposed", window_->isExposed()}});
    };
    // ---- the matrix: theme × window size × rails × right-rail tab; then the dialogs (A-Q-M15: the smallest
    // size is the minimum window, 1100×640)
    const QString id = app_->currentItemId();
    for (const QString theme : {QStringLiteral("dark"), QStringLiteral("light")}) {
        app_->setSetting(QStringLiteral("theme"), theme);
        for (const QSize sz : {QSize(1100, 640), QSize(1440, 900), QSize(1920, 1080)}) {
            window_->resize(sz);
            for (const bool rails : {true, false}) {
                app_->setSetting(QStringLiteral("showLeftRail"), rails);
                app_->setSetting(QStringLiteral("showRightRail"), rails);
                for (int tab = 0; tab < (rails ? 3 : 1); ++tab) {
                    app_->setSetting(QStringLiteral("rightTab"), tab);
                    settle();
                    waitForRails();
                    inspect(QStringLiteral("%1 %2×%3 %4 tab %5")
                                .arg(theme)
                                .arg(sz.width())
                                .arg(sz.height())
                                .arg(rails ? QStringLiteral("rails") : QStringLiteral("folded"))
                                .arg(tab));
                }
            }
            if (sz.width() == 1100) snapshot(QStringLiteral("U024-%1-1100").arg(theme));
            if (sz.width() == 1100) { // A-Q-M6: a context menu (and the palette tooltips and scroll bars draw
                                      // from) in the app's theme
                QQuickItem* strip = findItem(QStringLiteral("filmstrip"));
                QQuickItem* cell = findItemIf([&](QQuickItem* i) {
                    return strip && strip->isAncestorOf(i) && i->inherits("QQuickAbstractButton") &&
                           i->isVisible() && i->property("itemId").isValid();
                });
                if (cell) rightClick(cell, QPointF(cell->width() / 2, cell->height() / 3));
                settle();
                QQuickItem* menuPopup = findItemIf([](QQuickItem* i) {
                    return i->inherits("QQuickPopupItem") && i->isVisible() && i->parent() &&
                           i->parent()->inherits("QQuickMenu");
                });
                QQuickItem* bg = menuPopup ? menuPopup->property("background").value<QQuickItem*>() : nullptr;
                const QColor menuColor = bg ? bg->property("color").value<QColor>() : QColor();
                QObject* pal = window_->property("palette").value<QObject*>();
                const QColor palWindow = pal ? pal->property("window").value<QColor>() : QColor();
                const QColor palTip = pal ? pal->property("toolTipBase").value<QColor>() : QColor();
                const QColor panel = window_->color();
                const bool themed = bg && menuColor == panel && palWindow == panel && palTip == panel;
                menuOk = menuOk && themed;
                menuDetail << QStringLiteral("%1: menu %2, palette window %3, tooltip %4, panel %5")
                                  .arg(theme, menuColor.name(), palWindow.name(), palTip.name(),
                                       panel.name());
                if (menuPopup) {
                    inspect(QStringLiteral("%1 1100×640 filmstrip context menu").arg(theme));
                    snapshot(QStringLiteral("A-Q-M6-menu-%1").arg(theme));
                    QMetaObject::invokeMethod(menuPopup->parent(), "close");
                    settle();
                }
            }
        }
    }
    app_->setSetting(QStringLiteral("showLeftRail"), true);
    app_->setSetting(QStringLiteral("showRightRail"), true);
    window_->resize(1100, 640);
    // the rails come back from folded and the window shrinks: let every layout take its new width before the
    // dialog states are judged (Windows CI judged a 254 px left rail with its sections still at 256 px)
    waitFor([] { return false; }, 400);
    waitForRails();
    for (const QString theme : {QStringLiteral("dark"), QStringLiteral("light")}) {
        app_->setSetting(QStringLiteral("theme"), theme);
        for (const char* open : {"showSettings", "showAbout"}) {
            QMetaObject::invokeMethod(window_, open);
            settle();
            inspect(QStringLiteral("%1 1100×640 dialog %2").arg(theme, QString::fromLatin1(open)));
            snapshot(
                QStringLiteral("U042-%1-%2").arg(theme, QString::fromLatin1(open))); // review in zh_CN / 2×
            QMetaObject::invokeMethod(window_, "closeDialogs");
        }
        QObject* commands = window_->property("commands").value<QObject*>();
        { // U019: the home page; U020: inside a library — grid, single, scans list, a scan's prints
            app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
            window_->setProperty("homeShown", true);
            settle();
            inspect(QStringLiteral("%1 1100×640 home page").arg(theme));
            snapshot(QStringLiteral("U042-%1-home").arg(theme));
            { // ST-U042-4: a library card's meta line ("Not saved yet", "3 scans · 9 prints") stays inside
              // the card
                QStringList out;
                int cards = 0;
                findItemIf([&](QQuickItem* i) {
                    if (i->objectName() != QLatin1String("libraryCardMeta") || !i->isVisible()) return false;
                    QQuickItem* body = i->parentItem();
                    while (body && body->objectName() != QLatin1String("libraryCardBody"))
                        body = body->parentItem();
                    if (!body) return false;
                    ++cards;
                    const QRectF m = i->mapRectToScene(QRectF(0, 0, i->width(), i->height()));
                    const QRectF b = body->mapRectToScene(QRectF(0, 0, body->width(), body->height()));
                    if (m.bottom() > b.bottom() + 0.5)
                        out << QStringLiteral("'%1' ends %2 px below its card")
                                   .arg(i->property("text").toString())
                                   .arg(m.bottom() - b.bottom(), 0, 'f', 1);
                    return false;
                });
                if (cards > 0)
                    check(QStringLiteral(
                              "ST-U042-4 home page: a library card's meta line stays inside the card (%1)")
                              .arg(theme),
                          out.isEmpty(),
                          out.isEmpty() ? QStringLiteral("%1 cards").arg(cards) : out.join("; "));
            }
            const QString lib = QDir(dir_).filePath(QStringLiteral("text-library-%1").arg(theme));
            QDir(lib).removeRecursively();
            QDir().mkpath(lib);
            if (app_->newLibrary(lib, QStringLiteral("Text"))) {
                app_->importScans({scan_});
                app_->waitIdle(300000);
                window_->setProperty("homeShown", false);
                settle();
                inspect(QStringLiteral("%1 1100×640 library grid").arg(theme));
                if (theme == QLatin1String("dark")) snapshot(QStringLiteral("U020-library-1100"));
                if (theme == QLatin1String("dark") &&
                    app_->settings().value("language").toString() == QLatin1String("zh_CN")) {
                    // ST-U042-1, as decided in the wording pass of 2026-12-18: one word for a print in every
                    // workspace, 相片 (相纸 only for the film type and the paper's edge)
                    QStringList wrong;
                    auto scan = [&](const char* root, const QString& bad) {
                        QQuickItem* r = findItem(QString::fromLatin1(root));
                        if (!r) { // the home page may be unloaded while a library is open
                            if (qstrcmp(root, "homePage") != 0)
                                wrong << QStringLiteral("%1: not found").arg(QLatin1String(root));
                            return;
                        }
                        std::function<void(QQuickItem*)> walk = [&](QQuickItem* it) {
                            if (it->inherits("QQuickText")) {
                                QString t = it->property("text").toString();
                                // the film type and the paper's edge are 相纸 in both workspaces
                                t.remove(QStringLiteral("相纸类型")).remove(QStringLiteral("相纸边缘"));
                                if (t.contains(bad))
                                    wrong << QStringLiteral("%1: %2").arg(QLatin1String(root), t);
                            }
                            for (QQuickItem* c : it->childItems())
                                walk(c);
                        };
                        walk(r);
                    };
                    for (const char* root :
                         {"libraryRail", "libraryView", "libraryInfo", "homePage", "leftRail", "rightRail"})
                        scan(root, QStringLiteral("相纸"));
                    check(QStringLiteral("ST-U042-1 zh_CN: a print is 相片 in the library and in Edit Photos "
                                         "(相纸 only for the film type and the paper's edge)"),
                          wrong.isEmpty(), wrong.join(QStringLiteral("; ")));
                }
                if (theme == QLatin1String("dark")) {
                    // ST-U042-3: the colour label without a mouse — purple and "no label" have no key, so the
                    // swatches take Tab focus (with a ring) and Space sets the label
                    QQuickItem* picker = findItem(QStringLiteral("infoColor"));
                    QList<QQuickItem*> sw;
                    if (picker)
                        findItemIf([&](QQuickItem* i) {
                            if (i->objectName() == QLatin1String("labelSwatch") && picker->isAncestorOf(i))
                                sw << i;
                            return false;
                        });
                    QString got, ring;
                    if (sw.size() == 6) {
                        const bool tabbable = sw[5]->activeFocusOnTab();
                        sw[5]->forceActiveFocus(Qt::TabFocusReason);
                        settle();
                        ring = QString::number(sw[5]->property("ringWidth").toInt());
                        key(Qt::Key_Space, Qt::NoModifier, true, QStringLiteral(" "));
                        key(Qt::Key_Space, Qt::NoModifier, false, QStringLiteral(" "));
                        settle();
                        got = picker->property("value").toString() + (tabbable ? "" : " (not on Tab)");
                        sw[0]->forceActiveFocus(Qt::TabFocusReason);
                        key(Qt::Key_Space, Qt::NoModifier, true, QStringLiteral(" "));
                        key(Qt::Key_Space, Qt::NoModifier, false, QStringLiteral(" "));
                        settle();
                        got += QStringLiteral(" then ") + picker->property("value").toString();
                    }
                    check(QStringLiteral("ST-U042-3 the colour label swatches take Tab focus with a ring and "
                                         "Space sets purple / no label"),
                          got == QLatin1String("purple then none") && ring == QLatin1String("2"),
                          QStringLiteral("%1 swatches; %2; focus ring %3").arg(sw.size()).arg(got, ring));
                }
                { // A-Q-M10: the widest rails at the minimum window: the centre keeps its minimum, its bars
                  // fit
                    app_->setSetting(QStringLiteral("leftRailWidth"), 380);
                    app_->setSetting(QStringLiteral("rightRailWidth"), 420);
                    settle();
                    inspect(QStringLiteral("%1 1100×640 library grid, widest rails").arg(theme));
                    QQuickItem* lv = findItem(QStringLiteral("libraryView"));
                    QStringList outside;
                    if (lv) {
                        const QRectF lr = rect(lv);
                        findItemIf([&](QQuickItem* i) {
                            if (!lv->isAncestorOf(i) || !shown(i) || visiblePart(i).isEmpty()) return false;
                            if (!(i->inherits("QQuickControl") || isTextItem(i))) return false;
                            const QRectF r = rect(i);
                            if (r.left() < lr.left() - 1 || r.right() > lr.right() + 1)
                                outside << QStringLiteral("%1 %2–%3")
                                               .arg(where(i))
                                               .arg(r.left(), 0, 'f', 0)
                                               .arg(r.right(), 0, 'f', 0);
                            return false;
                        });
                    }
                    libraryWideOk = libraryWideOk && lv && lv->width() >= 519 && outside.isEmpty();
                    libraryWideDetail
                        << QStringLiteral("%1: centre %2 px%3")
                               .arg(theme)
                               .arg(lv ? lv->width() : 0)
                               .arg(outside.isEmpty() ? QString()
                                                      : QStringLiteral(", outside: ") +
                                                            outside.mid(0, 4).join(QStringLiteral("; ")));
                    app_->setSetting(QStringLiteral("leftRailWidth"), 254);
                    app_->setSetting(QStringLiteral("rightRailWidth"), 300);
                    settle();
                }
                app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("single"));
                settle();
                inspect(QStringLiteral("%1 1100×640 library single").arg(theme));
                snapshot(QStringLiteral("U042-%1-library-single").arg(theme));
                app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("grid"));
                app_->setLibraryView(QStringLiteral("show"), QStringLiteral("scans"));
                settle();
                inspect(QStringLiteral("%1 1100×640 library scans").arg(theme));
                app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
                if (!app_->project().scans.empty())
                    app_->setLibraryView(QStringLiteral("scanId"), toQ(app_->project().scans.front().scanId));
                app_->setLibraryView(QStringLiteral("folder"), QFileInfo(scan_).absolutePath());
                settle();
                inspect(QStringLiteral("%1 1100×640 library limited to a scan and a folder").arg(theme));
                app_->setLibraryView(QStringLiteral("scanId"), QString());
                app_->setLibraryView(QStringLiteral("folder"), QString());
                app_->discardCurrentRecovery();
                app_->newProject();
            }
            app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
            settle();
        }
        if (commands) { // UX-05: New Library dialog
            QMetaObject::invokeMethod(commands, "newLibrary");
            settle();
            inspect(QStringLiteral("%1 1100×640 dialog new library").arg(theme));
            if (theme == QLatin1String("dark")) snapshot(QStringLiteral("U018-new-library-dialog"));
            QMetaObject::invokeMethod(window_, "closeDialogs");
        }
        if (commands && !id.isEmpty()) {
            QMetaObject::invokeMethod(commands, "exportImageAreas",
                                      Q_ARG(QVariant, QVariant(QStringList{id})));
            settle();
            inspect(QStringLiteral("%1 1100×640 dialog export").arg(theme));
            if (theme == QLatin1String("dark")) snapshot(QStringLiteral("U024-export-dialog"));
            // A-Q-M12 / L5: 40 unreviewed prints and the 16 → 8-bit question: the dialog stays inside the
            // window (its list scrolls), the wrapped check box gets its height
            QQuickItem* popup =
                findItemIf([](QQuickItem* i) { return i->inherits("QQuickPopupItem") && i->isVisible(); });
            if (popup && popup->parent()) {
                QVariantMap plan = app_->prepareExport({id});
                QVariantList many;
                for (int i = 0; i < 40; ++i)
                    many << QVariantMap{{"label", QStringLiteral("P%1").arg(i + 1)},
                                        {"scan", QStringLiteral("a-scan-with-a-long-file-name.tif")}};
                plan[QStringLiteral("unreviewed")] = many;
                plan[QStringLiteral("reducesDepth")] = true;
                popup->parent()->setProperty("plan", plan);
                settle();
                inspect(QStringLiteral("%1 1100×640 dialog export, 40 unreviewed prints").arg(theme));
                const QRectF pr = rect(popup);
                double lowest = 0;
                QString cut;
                findItemIf([&](QQuickItem* i) {
                    if (!popup->isAncestorOf(i) || !shown(i)) return false;
                    if (i->inherits("QQuickButton")) lowest = std::max(lowest, rect(i).bottom());
                    if (i->inherits("QQuickCheckBox")) {
                        QQuickItem* ci = i->property("contentItem").value<QQuickItem*>();
                        if (ci && ci->implicitHeight() > i->height() + 0.5)
                            cut = QStringLiteral("check box %1 px for %2 px of text")
                                      .arg(i->height())
                                      .arg(ci->implicitHeight());
                    }
                    return false;
                });
                dialogFits = dialogFits && pr.top() >= -0.5 && pr.bottom() <= window_->height() + 0.5 &&
                             lowest > 0 && lowest <= window_->height() && cut.isEmpty();
                dialogDetail << QStringLiteral("%1: dialog %2–%3, buttons end %4 (window %5)%6")
                                    .arg(theme)
                                    .arg(pr.top(), 0, 'f', 0)
                                    .arg(pr.bottom(), 0, 'f', 0)
                                    .arg(lowest, 0, 'f', 0)
                                    .arg(window_->height())
                                    .arg(cut.isEmpty() ? QString() : QStringLiteral(", ") + cut);
                { // ST-U042-2: an unchecked check box is visible: its box edge ≥ 3:1 against the dialog panel
                    QQmlEngine* engine = qmlEngine(window_);
                    QObject* th =
                        engine ? engine->singletonInstance<QObject*>("FrameKeeper", "Theme") : nullptr;
                    const QColor panel = th ? th->property("surfacePanel").value<QColor>() : QColor();
                    QStringList boxes;
                    bool low = false;
                    int n = 0;
                    findItemIf([&](QQuickItem* i) {
                        if (!i->inherits("QQuickCheckBox") || !i->isVisible() ||
                            i->property("checked").toBool())
                            return false;
                        QQuickItem* ind = i->property("indicator").value<QQuickItem*>();
                        QObject* border = ind ? ind->property("border").value<QObject*>() : nullptr;
                        if (!border) return false;
                        const QColor edge = border->property("color").value<QColor>();
                        const double r = edge.alpha() == 0 ? 1.0 : contrastRatio(edge, panel);
                        ++n;
                        if (r < 3.0) low = true;
                        if (boxes.size() < 3)
                            boxes << QStringLiteral("%1 %2:1").arg(edge.name()).arg(r, 0, 'f', 2);
                        return false;
                    });
                    check(QStringLiteral("ST-U042-2 an unchecked check box's edge is ≥ 3:1 on the panel (%1)")
                              .arg(theme),
                          n > 0 && !low && panel.isValid(),
                          QStringLiteral("%1 boxes on %2: %3")
                              .arg(n)
                              .arg(panel.name(), boxes.join(QStringLiteral(", "))));
                }
                if (theme == QLatin1String("dark")) snapshot(QStringLiteral("A-Q-M12-export-dialog"));
            } else {
                dialogFits = false;
                dialogDetail << QStringLiteral("%1: no export dialog").arg(theme);
            }
            QMetaObject::invokeMethod(window_, "closeDialogs");
        }
    }

    // A-Q-L2: the right rail scrolls through the shown tab only, from its top
    {
        window_->resize(1100, 640);
        QQuickItem* rail = findItem(QStringLiteral("rightRail"));
        QQuickItem* stack = rail ? findItemIf([&](QQuickItem* i) {
            return rail->isAncestorOf(i) && i->inherits("QQuickStackLayout");
        })
                                 : nullptr;
        QQuickItem* flick = stack && stack->parentItem() ? stack->parentItem()->parentItem() : nullptr;
        QStringList per;
        bool ok = flick && flick->inherits("QQuickFlickable");
        for (int tab = 0; ok && tab < 3; ++tab) {
            app_->setSetting(QStringLiteral("rightTab"), tab);
            settle();
            const QList<QQuickItem*> pages = stack->childItems();
            const double want = tab < pages.size() ? pages[tab]->implicitHeight() : -1;
            const double has = flick->property("contentHeight").toDouble();
            per << QStringLiteral("tab %1: %2 / %3 px, at %4")
                       .arg(tab)
                       .arg(has, 0, 'f', 0)
                       .arg(want, 0, 'f', 0)
                       .arg(flick->property("contentY").toDouble(), 0, 'f', 0);
            ok = std::abs(has - want) < 1 && flick->property("contentY").toDouble() < 0.5;
            if (tab == 0)
                flick->setProperty("contentY", std::max(0.0, has - flick->height())); // scrolled down
        }
        app_->setSetting(QStringLiteral("rightTab"), 0);
        check(QStringLiteral("A-Q-L2 the right rail scrolls through the shown tab only, from its top"), ok,
              per.join(QStringLiteral("; ")));
    }
    // A-Q-L4: a long toast stays inside its column (the canvas between the rails)
    {
        QQuickItem* toasts = findItem(QStringLiteral("toasts"));
        if (toasts) {
            QMetaObject::invokeMethod(
                toasts, "push",
                Q_ARG(QVariant, QStringLiteral("A long notification: %1")
                                    .arg(QString(QStringLiteral("word ")).repeated(40))),
                Q_ARG(QVariant, QStringLiteral("error")), Q_ARG(QVariant, QVariant()),
                Q_ARG(QVariant, QVariant()));
            settle();
        }
        double widest = 0;
        if (toasts)
            for (QQuickItem* t : toasts->childItems())
                if (t->isVisible() && t->property("kind").isValid()) widest = std::max(widest, t->width());
        check(QStringLiteral("A-Q-L4 a long toast stays inside its column"),
              toasts && widest > 0 && widest <= toasts->width() + 0.5,
              QStringLiteral("toast %1 px in a %2 px column")
                  .arg(widest, 0, 'f', 0)
                  .arg(toasts ? toasts->width() : 0, 0, 'f', 0));
        if (toasts)
            for (QQuickItem* t : toasts->childItems())
                if (QQuickItem* close = t->property("kind").isValid() ? findItemIf([&](QQuickItem* i) {
                        return t->isAncestorOf(i) &&
                               i->property("iconName").toString() == QLatin1String("close");
                    })
                                                                      : nullptr)
                    click(close);
        settle();
    }

    QStringList byKind[4];
    for (const auto& p : problems) {
        const int k = p.startsWith(QLatin1String("no glyph"))                                             ? 0
                      : p.startsWith(QLatin1String("covered"))                                            ? 3
                      : p.startsWith(QLatin1String("cut by")) || p.startsWith(QLatin1String("label cut")) ? 2
                                                                                                          : 1;
        byKind[k] << p;
    }
    QStringList fonts;
    for (const auto& f : fontsSeen)
        fonts << f;
    observe(QStringLiteral("FK-009 text and layout"),
            {{"texts", texts},
             {"elided", elided},
             {"elidedSample", QJsonArray::fromStringList(elidedSample)},
             {"fonts", QJsonArray::fromStringList(fonts)},
             {"problems", QJsonArray::fromStringList(QStringList(problems.begin(), problems.end()))}});
    auto list = [](const QStringList& l) {
        return l.isEmpty() ? QString()
                           : QStringLiteral("%1: ").arg(l.size()) + l.mid(0, 8).join(QStringLiteral(" | "));
    };
    check(QStringLiteral(
              "FK-009 every visible text has glyphs in its font (no boxes): main window, dialogs, dark "
              "and light, 3 window sizes"),
          byKind[0].isEmpty(),
          list(byKind[0]) + QStringLiteral(" · fonts: ") + fonts.join(QStringLiteral(", ")));
    check(
        QStringLiteral("FK-009 no text wider than its box or outside the window, no panel content wider than "
                       "its rail"),
        byKind[1].isEmpty(), list(byKind[1]));
    check(QStringLiteral(
              "FK-009 no text cut at the side by its panel, no label, title or button text shortened"),
          byKind[2].isEmpty(), list(byKind[2]));
    check(QStringLiteral("FK-009 key controls (strips, top bar, view switch, zoom, workflow steps) are not "
                         "covered"),
          byKind[3].isEmpty(), list(byKind[3]));
    check(QStringLiteral(
              "A-Q-M6 context menus, tooltips and scroll bars follow the app's theme (dark and light)"),
          menuOk, menuDetail.join(QStringLiteral("; ")));
    check(QStringLiteral(
              "A-Q-M10 Library workspace at the minimum window with the widest rails: the centre keeps "
              "its minimum and its bars fit"),
          libraryWideOk, libraryWideDetail.join(QStringLiteral("; ")));
    check(QStringLiteral(
              "A-Q-M12 a long export dialog stays inside the window (its list scrolls); L5 a wrapped "
              "check box label gets its height"),
          dialogFits, dialogDetail.join(QStringLiteral("; ")));
    check(
        QStringLiteral("A-Q-M15 the minimum window fits a 1920×1080 laptop at 150 % (1280×720 logical, about "
                       "640 px inside the taskbar and title bar)"),
        window_->minimumWidth() <= 1100 && window_->minimumHeight() <= 640,
        QStringLiteral("minimum %1×%2").arg(window_->minimumWidth()).arg(window_->minimumHeight()));
    restore();
    return static_cast<int>(problems.size());
}

QString SelfTest::summary() const {
    int passed = 0, failed = 0, skipped = 0, known = 0, gone = 0, na = 0;
    for (const auto& v : checks_) {
        const QJsonObject c = v.toObject();
        if (c.value("skipped").toBool())
            ++skipped;
        else if (c.value("ok").toBool())
            ++passed;
        else
            ++failed;
    }
    for (const auto& v : known_) {
        const QString st = v.toObject().value("status").toString();
        if (st == QLatin1String("not_applicable"))
            ++na;
        else if (st == QLatin1String("reproduced"))
            ++known;
        else
            ++gone;
    }
    return QStringLiteral(
               "%1 passed, %2 failed, %3 skipped, %4 known issues (%5 no longer reproduce), %6 not "
               "applicable")
        .arg(passed)
        .arg(failed)
        .arg(skipped)
        .arg(known)
        .arg(gone)
        .arg(na);
}

void SelfTest::observe(const QString& name, const QJsonObject& data) {
    QJsonObject o = data;
    o.insert(QStringLiteral("name"), name);
    observations_.append(o);
    qInfo().noquote() << "OBSERVE" << name << QJsonDocument(data).toJson(QJsonDocument::Compact);
}

int SelfTest::runScenario(const QString& name) {
    QDir().mkpath(dir_);
    defaultWorkspace_ = app_->settings().value("workspace").toString();
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    window_->resize(1440, 900);
    app_->setSetting(QStringLiteral("exportFolder"), QDir(dir_).filePath(QStringLiteral("export")));
    int rc = 2;
    if (name == QLatin1String("relink"))
        rc = scenarioRelink();
    else if (name == QLatin1String("count"))
        rc = scenarioCount();
    else if (name == QLatin1String("upright"))
        rc = scenarioUpright();
    else if (name == QLatin1String("miniswhite"))
        rc = scenarioMinIsWhite();
    else if (name == QLatin1String("memory"))
        rc = scenarioMemory();
    else if (name == QLatin1String("canvasperf"))
        rc = scenarioCanvasPerf();
    else if (name == QLatin1String("timings")) // U038b: measurements for PERFORMANCE-BUDGET.md
        rc = scenarioTimings();
    else if (name == QLatin1String("largescan")) // U044: very large scans (PERFORMANCE-BUDGET.md §3.5)
        rc = scenarioLargeScan();
    else if (name ==
             QLatin1String("text")) // FK-009: the text and layout matrix alone (CI: English, Chinese, 2×)
    {
        runThemeTokens(); // U030: the theme tokens and their contrast go with the text checks
        const int textProblems = runTextLayout();
        runLabelColumn(); // U032 A9: the label column in this language (needs a print in the edit workspace)
        runLibraryBarText();   // U034: the library bar fits in this language and scale (opens a library)
        runLibraryCellText();  // U034b: the grid cell's footer fits the smallest cell in this language and
                               // scale
        runLowsText();         // U050: the status card and the Geometry control at the 280 px rail
        runShortcutKeyNames(); // W-8: shortcut key names in this language
        runUnitText(); // W-10 (#80): number-field units clear of the numbers in this language and scale
        rc = textProblems == 0 && allOk_ ? 0 : 1;
    } else if (name == QLatin1String("theme")) { // U030: the theme token and contrast checks alone
        runThemeTokens();
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("freeze")) { // U029: the FEATURE-FREEZE regression section alone
        runFreezeRegression();
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("detectsafety")) { // U039b: re-detection, removal, read-only, skipped
        runDetectSafety();
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("panels")) { // U032: rail sections and number fields alone
        runPanels();
        rc = allOk_ ? 0 : 1; // W-1: these returned 2 ("FAILED") even when every check passed
    } else if (name == QLatin1String("perf")) { // U038b: the app-side performance checks alone
        runPerformance();
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("review")) { // U047: the F17 review's defect checks alone
        runReview();
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("thumbs")) { // U059 ST-INT-10: the U038d scan-switch checks alone
        const QString b = QDir(dir_).filePath(QStringLiteral("thumbs"));
        QDir().mkpath(b);
        const int passes = qEnvironmentVariableIntValue("FK_THUMB_PASSES"); // default 10 passes (60 switches)
        runEditThumbs(b, passes > 0 ? passes : 10);
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("lows")) { // U050: the deferred QML lows (behaviour and text fit)
        runLows();
        runLowsText();
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("fileurls")) { // M-2: file-panel lists reach relinking by name
        runFileUrls();
        runReviewMarks(); // W-12
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("lifecycle")) { // U039c: the lifecycle and output section alone
        runLifecycle();
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("winacc")) { // U057: the Windows acceptance findings alone
        runWinAcceptance();
        runWinRound2(); // U062
        runWinRound3(); // U063
        runWinRound4(); // U064
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("editflows")) { // U040: edit-workflow flows and their edge cases
        runEditFlows();
        runRedetectUpright();
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("workspace")) { // U031: workspace switch, activity, top bar, toasts
        runWorkspaceActivity();
        rc = allOk_ ? 0 : 1; // W-1: these returned 2 ("FAILED") even when every check passed
    } else if (name == QLatin1String("dialogs")) { // U036: dialog buttons, home page keys, Tab
        runDialogsHome();
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("library")) { // U018–U019: the library sections alone
        runLibrary();
        runHome();
        runLibraryGrid();
        runRatings();
        runLibraryLoupe();
        runLibraryCell();
        runWorkspaces();
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("filmstrip")) { // U035b: the filmstrip in the library single view
        runFilmstrip();
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("ratings")) { // U033: ratings, labels, flags, HUD, info panel alone
        runRatings();
        rc = allOk_ ? 0 : 1; // W-1: these returned 2 ("FAILED") even when every check passed
    } else if (name == QLatin1String("libraryflows")) { // U041: library-workflow bugs alone
        runLibraryFlows();
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("loupe")) { // U034: the library bar, empty states and single view alone
        runLibraryLoupe();
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("source")) { // where a file comes from, on its own
        runCaptureSource();
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("menukeys")) { // #195: the keyboard and the menus
        runMenuKeys();
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("chosen")) { // which prints and scans a command takes
        runChosenPrints();
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("scanformats")) { // JPEG, PNG and DNG scans, a damaged profile
        runScanFormats();
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("undowalk")) { // FK_UNDO_SEED: another set of sequences
        runUndoWalks(12, qEnvironmentVariableIntValue("FK_UNDO_SEED") + 1u);
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("rotation")) { // the whole scan turned, and the views of one print
        runScanRotation();
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("perspective")) { // prints photographed at an angle, on their own
        runPerspective();
        rc = allOk_ ? 0 : 1;
    } else if (name == QLatin1String("failprobe")) { // W-1 (#72): a scenario whose own result says 0 but a
        // check failed — CI runs it to prove that the exit code and the last line follow every check
        check(QStringLiteral("W-1 failprobe: this check fails on purpose"), false,
              QStringLiteral("the exit code must be non-zero and the log must say FAILED"));
        rc = 0;
    } else {
        qWarning().noquote() << "self-test: unknown scenario" << name;
    }
    // W-1 (#72): any failed check fails the scenario, whatever the scenario itself returned (largescan
    // returned 0 with a failed check: "self-test passed", exit code 0)
    if (rc == 0 && !allOk_) rc = 1;
    QJsonObject report{
        {"scenario", name},
        {"version", app_->version()},
        {"commit", app_->buildCommit()},
        {"build", app_->buildId()},
        {"scan", scan_},
        {"observations", observations_},
        {"knownIssues", known_},
        {"checks", checks_},
        {"ok", allOk_},
        {"note",
         "Observations of current behaviour (Stage A reproduction); checks, when a scenario has them, decide "
         "the exit code."}};
    QFile f(QDir(dir_).filePath(QStringLiteral("scenario-%1.json").arg(name)));
    if (f.open(QIODevice::WriteOnly)) f.write(QJsonDocument(report).toJson());
    return rc;
}

QJsonObject SelfTest::measureCanvasFrames(QQuickItem* canvas, QPointF from, QPointF step, int frames) {
    int swapped = 0;
    auto c = connect(window_, &QQuickWindow::frameSwapped, this, [&] { ++swapped; }, Qt::DirectConnection);
    auto stats = [&] {
        QVariantMap m;
        QMetaObject::invokeMethod(canvas, "paintStats", Q_RETURN_ARG(QVariantMap, m));
        return m;
    };
    mouse(canvas, from, QEvent::MouseButtonPress);
    waitFor([] { return false; }, 50);
    QMetaObject::invokeMethod(canvas, "resetPaintStats");
    std::vector<double> paintMs, frameMs;
    QElapsedTimer t;
    for (int k = 1; k <= frames; ++k) {
        const int paintsBefore = stats().value("count").toInt();
        const int swapsBefore = swapped;
        t.start();
        mouse(canvas, from + step * k, QEvent::MouseMove);
        // the frame this move causes: painted and swapped (offscreen: the render loop runs in processEvents)
        waitFor([&] { return swapped > swapsBefore && stats().value("count").toInt() > paintsBefore; }, 3000);
        frameMs.push_back(static_cast<double>(t.nsecsElapsed()) / 1e6);
        paintMs.push_back(stats().value("lastMs").toDouble());
    }
    const QVariantMap st = stats();
    mouse(canvas, from + step * frames, QEvent::MouseButtonRelease);
    disconnect(c);
    auto summary = [](std::vector<double> v) {
        if (v.empty()) return QJsonObject();
        std::sort(v.begin(), v.end());
        auto at = [&](double q) {
            return v[std::min(v.size() - 1, static_cast<size_t>(q * (v.size() - 1) + 0.5))];
        };
        return QJsonObject{{"median", at(0.5)}, {"p90", at(0.9)}, {"max", v.back()}};
    };
    return QJsonObject{{"frames", frames},
                       {"paints", st.value("count").toInt()},
                       {"layerBuilds", st.value("layerBuilds").toInt()},
                       {"layerScrolls", st.value("layerScrolls").toInt()},
                       {"paintMs", summary(paintMs)},
                       {"frameMs", summary(frameMs)}};
}

int SelfTest::scenarioCanvasPerf() {
    // U038c: what one frame of handle dragging and panning costs on the canvas, at fit and at 100 %
    QSize win(1440, 900);
    const QString ws = qEnvironmentVariable("FK_BENCH_WINDOW");
    if (const auto parts = ws.split(QLatin1Char('x')); parts.size() == 2)
        win = {parts[0].toInt(), parts[1].toInt()};
    window_->resize(win);
    app_->importScans({scan_});
    app_->waitIdle(600000);
    QCoreApplication::processEvents();
    auto* canvas = qobject_cast<QQuickItem*>(findCanvas());
    if (!canvas || app_->currentItemId().isEmpty()) return 1;
    window_->requestActivate();
    waitFor([&] { return window_->isActive(); }, 2000);
    canvas->forceActiveFocus();
    const fk::ItemRecord* it = app_->item(app_->currentItemId().toStdString());
    if (!it) return 1;
    const std::string itemId = app_->currentItemId().toStdString();
    const fk::Shape outerBefore = it->outer;
    const fk::Vec2 corner = it->outer.quad.p[2];
    int64_t sw = 0, sh = 0;
    for (const auto& sc : app_->project().scans)
        if (QString::fromStdString(sc.scanId) == app_->currentScanId()) {
            sw = sc.info.width;
            sh = sc.info.height;
        }
    auto at = [&](fk::Vec2 p) {
        QPointF r;
        QMetaObject::invokeMethod(canvas, "mapFromScan", Q_RETURN_ARG(QPointF, r), Q_ARG(double, p.x),
                                  Q_ARG(double, p.y));
        return r;
    };
    auto settle = [&] {
        QElapsedTimer t;
        t.start();
        waitFor([&] { return canvas->property("badge").toString() != QStringLiteral("Full…"); }, 60000);
        qInfo().noquote() << "U038c settle" << t.elapsed() << "ms, badge"
                          << canvas->property("badge").toString();
        waitFor([] { return false; }, 300);
    };
    const double dpr = window_->effectiveDevicePixelRatio();
    QJsonObject base{
        {"window", QStringLiteral("%1x%2").arg(win.width()).arg(win.height())},
        {"dpr", dpr},
        {"canvasDevicePx",
         QStringLiteral("%1x%2").arg(qRound(canvas->width() * dpr)).arg(qRound(canvas->height() * dpr))},
        {"scan", QStringLiteral("%1x%2").arg(sw).arg(sh)},
        {"qpa", QGuiApplication::platformName()},
        {"sceneGraph", QQuickWindow::sceneGraphBackend()}};
    auto run = [&](const QString& name, QPointF from, QPointF step, int frames) {
        const QString badgeBefore = canvas->property("badge").toString();
        QJsonObject o = measureCanvasFrames(canvas, from, step, frames);
        o.insert("badgeBefore", badgeBefore);
        const fk::ItemRecord* moved = app_->item(itemId);
        o.insert("boundaryMoved", moved && !(moved->outer == outerBefore));
        for (auto k = base.begin(); k != base.end(); ++k)
            o.insert(k.key(), k.value());
        o.insert("zoomPercent", canvas->property("zoomPercent").toDouble());
        o.insert("badge", canvas->property("badge").toString());
        observe(name, o);
        qInfo().noquote() << "U038c" << name << QJsonDocument(o).toJson(QJsonDocument::Compact);
        // put the boundary back for the next run
        for (int guard = 0; guard < 8 && app_->canUndo(); ++guard) {
            const fk::ItemRecord* now = app_->item(itemId);
            if (!now || now->outer == outerBefore) break;
            app_->undo();
        }
    };
    canvas->setProperty("mode", QStringLiteral("scan"));
    canvas->setProperty("tool", QStringLiteral("select"));
    QMetaObject::invokeMethod(canvas, "fit");
    settle();
    run(QStringLiteral("drag a handle at fit"), at(corner), QPointF(1, 1), 40);
    canvas->setProperty("tool", QStringLiteral("hand"));
    run(QStringLiteral("pan at fit"), QPointF(canvas->width() / 2, canvas->height() / 2), QPointF(-3, -2),
        40);
    canvas->setProperty("tool", QStringLiteral("select"));
    QMetaObject::invokeMethod(canvas, "zoomTo", Q_ARG(double, 100.0));
    if (sw > 0 && sh > 0)
        QMetaObject::invokeMethod(canvas, "centerOnRelative",
                                  Q_ARG(double, corner.x / static_cast<double>(sw)),
                                  Q_ARG(double, corner.y / static_cast<double>(sh)));
    settle();
    run(QStringLiteral("drag a handle at 100 %"), at(corner), QPointF(1, 1), 40);
    settle();
    canvas->setProperty("tool", QStringLiteral("hand"));
    run(QStringLiteral("pan at 100 %"), QPointF(canvas->width() / 2, canvas->height() / 2), QPointF(-3, -2),
        40);
    canvas->setProperty("tool", QStringLiteral("select"));
    // Full Print mode (fitted to the print, the scan around it dimmed)
    canvas->setProperty("mode", QStringLiteral("print"));
    settle();
    run(QStringLiteral("drag a handle in Full Print"), at(corner), QPointF(-1, -1), 40);
    canvas->setProperty("mode", QStringLiteral("scan"));
    return 0;
}

int SelfTest::scenarioMemory() {
    // FK-005 measurement: `--scan <directory>` of scans (e.g. an fkfixture corpus), FK_BENCH_SCANS=N takes
    // the first N. Records memoryReport() after each stage; the comparison across N is in
    // PERFORMANCE-BUDGET.md.
    QStringList files = filesMatching(scan_, QStringLiteral("*.tif"));
    std::sort(files.begin(), files.end());
    const int n = qEnvironmentVariableIntValue("FK_BENCH_SCANS");
    if (n > 0 && n < files.size()) files = files.mid(0, n);
    if (files.isEmpty()) return 1;
    app_->setSetting(QStringLiteral("exportFormat"), QStringLiteral("tif"));
    app_->setSetting(QStringLiteral("geometryMode"), QStringLiteral("crop"));
    app_->setSetting(QStringLiteral("applyUpright"), false);
    QObject* canvas = findCanvas();
    // waiting for jobs as the event loop would: deferred deletes too (see `stage`)
    auto idle = [&](int ms) {
        app_->waitIdle(ms);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    QElapsedTimer t;
    t.start();
    auto stage = [&](const QString& name) {
        waitFor([] { return false; }, 1000); // settle: timers
        // the self-test runs before the application's event loop starts, and objects deleted later (QML
        // delegates scrolled away while switching scans) are only deleted by that loop: do what it does, or
        // they pile up and look like a leak (≈ 1.3 MB per switch on the VM)
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVariantMap r = app_->memoryReport();
        r["seconds"] = static_cast<double>(t.elapsed()) / 1000.0;
        r["scans"] = static_cast<int>(files.size());
        int prints = 0;
        for (const auto& sc : app_->project().scans)
            prints += static_cast<int>(sc.items.size());
        r["prints"] = prints;
        observe(name, QJsonObject::fromVariantMap(r));
    };
    app_->newProject();
    stage(QStringLiteral("0-idle"));
    QVariantList urls;
    for (const auto& f : files)
        urls << f;
    app_->importScans(urls);
    idle(7200000);
    stage(QStringLiteral("1-detected"));
    std::vector<QString> ids;
    for (const auto& sc : app_->project().scans)
        ids.push_back(toQ(sc.scanId));
    // FK_BENCH_ROUNDS=R switches through every scan R times (default 2) and records each round when R > 2:
    // growth per round separates a leak from memory that settles
    const int rounds = std::max(2, qEnvironmentVariableIntValue("FK_BENCH_ROUNDS"));
    for (int round = 0; round < rounds; ++round) {
        for (const auto& id : ids) {
            app_->selectScan(id);
            idle(600000);
        }
        if (rounds > 2) stage(QStringLiteral("2-switched-round-%1").arg(round + 1));
    }
    stage(QStringLiteral("2-switched-twice"));
    for (const auto& id : ids) {
        app_->selectScan(id);
        idle(600000);
        if (!canvas) break;
        QMetaObject::invokeMethod(canvas, "zoomTo", Q_ARG(double, 100.0));
        waitFor([&] { return canvas->property("badge").toString() == QLatin1String("Full"); }, 30000);
        idle(600000);
        QMetaObject::invokeMethod(canvas, "fit");
    }
    stage(QStringLiteral("3-full-resolution-each"));
    // composite previews for the prints of the first 10 scans (exported unchanged, relinked)
    QStringList items;
    for (size_t i = 0; i < ids.size() && i < 10; ++i)
        for (const auto& sc : app_->project().scans)
            if (toQ(sc.scanId) == ids[i])
                for (const auto& it : sc.items)
                    items << toQ(it.itemId);
    const QString exportDir = app_->settings().value("exportFolder").toString();
    app_->exportImageAreas(items);
    idle(3600000);
    QVariantList rows;
    auto c = connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
    QVariantList edits;
    for (const auto& e : filesMatching(exportDir, QStringLiteral("*_EDIT_v001.tif")))
        edits << e;
    app_->relinkFiles(edits);
    idle(3600000);
    disconnect(c);
    app_->applyRelink(rows);
    QMetaObject::invokeMethod(window_, "closeDialogs");
    if (canvas) canvas->setProperty("mode", QStringLiteral("composite"));
    for (const auto& id : items) {
        app_->selectItem(id);
        idle(600000);
    }
    if (canvas) canvas->setProperty("mode", QStringLiteral("scan"));
    stage(QStringLiteral("4-composite-previews"));
    for (const auto& id : ids)
        app_->detectScan(id);
    waitFor([] { return false; }, 2000);
    app_->jobRunner()->cancelAll();
    idle(600000);
    stage(QStringLiteral("5-detection-cancelled"));
    if (!ids.empty()) app_->selectScan(ids.front());
    idle(600000);
    waitFor([] { return false; }, 3000);
    stage(QStringLiteral("6-steady"));
#if defined(__GLIBC__)
    // what of the steady RSS is memory the app already freed (glibc keeps freed heap pages): measurement
    // only, the product does not trim
    malloc_trim(0);
    stage(QStringLiteral("7-steady-after-malloc-trim"));
#endif
    return 0;
}

int SelfTest::scenarioRelink() {
    const QString exportDir = QDir(dir_).filePath(QStringLiteral("export"));
    QDir(exportDir).removeRecursively();
    app_->setSetting(QStringLiteral("exportFormat"), QStringLiteral("tif"));
    app_->setSetting(QStringLiteral("geometryMode"), QStringLiteral("crop"));
    app_->importScans({scan_});
    app_->waitIdle(300000);
    app_->exportImageAreas({});
    app_->waitIdle(300000);
    const QStringList edits = filesMatching(exportDir, QStringLiteral("*_EDIT_v001.tif"));
    observe(QStringLiteral("export"),
            {{"files", QJsonArray::fromStringList(edits)},
             {"sidecars", filesMatching(exportDir, QStringLiteral("*.fk.json")).size()}});
    if (edits.isEmpty()) return 1;
    const QString f = edits.first();
    const QString gradedDir = QDir(dir_).filePath(QStringLiteral("graded"));
    QDir(gradedDir).removeRecursively();
    QDir().mkpath(gradedDir);

    auto relink = [&](const QString& label, const QString& file, const QString& snap) {
        QVariantList rows;
        auto c = connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
        app_->relinkFiles({file});
        app_->waitIdle(300000);
        disconnect(c);
        QCoreApplication::processEvents();
        if (!snap.isEmpty()) snapshot(snap);
        QMetaObject::invokeMethod(window_, "closeDialogs");
        QJsonArray out;
        for (const auto& r : rows) {
            QVariantMap m = r.toMap();
            out.append(QJsonObject{{"fileName", m.value("fileName").toString()},
                                   {"decision", m.value("decision").toString()},
                                   {"options", static_cast<int>(m.value("options").toList().size())},
                                   {"rotate", m.value("rotate").toInt()},
                                   {"rotationReliable", m.value("rotationReliable").toBool()},
                                   {"matched", m.value("matched").toBool()},
                                   {"source", m.value("source").toString()},
                                   {"ok", m.value("ok").toBool()},
                                   {"accept", m.value("accept").toBool()},
                                   {"message", m.value("message").toString()}});
        }
        observe(label, {{"input", QFileInfo(file).fileName()}, {"rows", out}});
    };

    // R1 the exported file, unchanged (XMP + sidecar present)
    relink(QStringLiteral("R1 unchanged export"), f, QString());
    // R2 same pixels, written again without metadata, arbitrary name, no sidecar
    const QString r2 = QDir(gradedDir).filePath(QStringLiteral("graded_in_editor.tif"));
    observe(QStringLiteral("R2 prepare"), {{"written", rewriteWithoutMetadata(f, r2, fk::FileFormat::tiff)}});
    relink(QStringLiteral("R2 renamed, no XMP, no sidecar"), r2, QStringLiteral("R2-dialog"));
    // R3 same name as the export but in another folder, no XMP, no sidecar
    const QString r3 = QDir(gradedDir).filePath(QFileInfo(f).fileName());
    observe(QStringLiteral("R3 prepare"), {{"written", rewriteWithoutMetadata(f, r3, fk::FileFormat::tiff)}});
    relink(QStringLiteral("R3 export name, other folder, no XMP"), r3, QString());
    // R4 editor duplicate suffix "_1"
    const QString r4 = QDir(gradedDir).filePath(QFileInfo(f).completeBaseName() + QStringLiteral("_1.tif"));
    observe(QStringLiteral("R4 prepare"), {{"written", rewriteWithoutMetadata(f, r4, fk::FileFormat::tiff)}});
    relink(QStringLiteral("R4 name with _1 suffix, no XMP"), r4, QString());
    // R5 JPEG from the editor (8-bit sources only)
    const QString r5 = QDir(gradedDir).filePath(QFileInfo(f).completeBaseName() + QStringLiteral(".jpg"));
    const bool r5ok = rewriteWithoutMetadata(f, r5, fk::FileFormat::jpeg);
    observe(QStringLiteral("R5 prepare"), {{"written", r5ok}});
    if (r5ok) relink(QStringLiteral("R5 JPEG, export name, no XMP"), r5, QString());
    // R7 turned by 180° in the editor, export name, no XMP (FK-002: the turn needs confirmation)
    const QString r7 = QDir(gradedDir).filePath(QStringLiteral("turned"));
    QDir().mkpath(r7);
    const QString r7f = QDir(r7).filePath(QFileInfo(f).fileName());
    observe(QStringLiteral("R7 prepare"), {{"written", rewriteRotated180(f, r7f)}});
    relink(QStringLiteral("R7 turned 180°, export name, no XMP"), r7f, QStringLiteral("R7-dialog"));
    // R6 new session: the project was never saved, the app restarted, the scan imported again
    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    relink(QStringLiteral("R6 new session, unchanged export"), f, QStringLiteral("R6-dialog"));
    relink(QStringLiteral("R6b new session, renamed no XMP"), r2, QString());
    return 0;
}

int SelfTest::scenarioCount() {
    // UX-01 (U011): detection with the default automatic count, then the scan switched to a manual count and
    // the count corrected, without detecting again
    app_->importScans({scan_});
    app_->waitIdle(300000);
    auto state = [&] {
        const QVariantMap s = app_->currentScan();
        return QJsonObject{{"autoCount", s.value("autoCount").toBool()},
                           {"expectedCount", s.value("expectedCount").toInt()},
                           {"prints", s.value("itemCount").toInt()},
                           {"warnings", QJsonArray::fromStringList(s.value("warnings").toStringList())}};
    };
    observe(QStringLiteral("C1 after detection (default: automatic)"), state());
    snapshot(QStringLiteral("C1-left-rail"));
    const QString id = app_->currentScanId();
    app_->setScanCount(id, false, app_->currentScan().value("expectedCount").toInt());
    observe(QStringLiteral("C2 switched to manual (the kept count), no new detection"), state());
    app_->setScanCount(id, false, app_->currentScan().value("itemCount").toInt());
    QCoreApplication::processEvents();
    observe(QStringLiteral("C3 count set to the detected number, no new detection"), state());
    snapshot(QStringLiteral("C3-left-rail"));
    return 0;
}

int SelfTest::scenarioUpright() {
    app_->importScans({scan_});
    app_->waitIdle(300000);
    QCoreApplication::processEvents();
    const QImage before = window_->grabWindow();
    const QString id = app_->currentItemId();
    app_->rotateUpright(id, 1);
    app_->waitIdle(60000);
    QCoreApplication::processEvents();
    const QImage after = window_->grabWindow();
    // compare the canvas and the filmstrip regions (their places in the window, U022 layout)
    auto region = [&](QQuickItem* it) {
        if (!it) return QRect();
        const qreal dpr = window_->effectiveDevicePixelRatio();
        const QRectF r = it->mapRectToScene(QRectF(0, 0, it->width(), it->height()));
        return QRect(QPoint(qRound(r.left() * dpr), qRound(r.top() * dpr)),
                     QPoint(qRound(r.right() * dpr) - 1, qRound(r.bottom() * dpr) - 1));
    };
    const QRect canvas = region(qobject_cast<QQuickItem*>(findCanvas()));
    const bool canvasSame = before.copy(canvas) == after.copy(canvas);
    const QRect strip = region(findItem(QStringLiteral("filmstrip")));
    const bool stripSame = before.copy(strip) == after.copy(strip);
    observe(QStringLiteral("U1 rotate upright on the current print"),
            {{"uprightAfter", app_->currentItem().value("upright").toInt()},
             {"canvasPixelsUnchanged", canvasSame},
             {"filmstripPixelsUnchanged", stripSame}});
    snapshot(QStringLiteral("U1-after"));
    return 0;
}

namespace {
/// largest channel difference between two images of the same size (−1: sizes differ), and how many pixels
/// differ by more than `tol`
std::pair<int, int> imageDiff(const QImage& a0, const QImage& b0, int tol) {
    const QImage a = a0.convertToFormat(QImage::Format_RGB32), b = b0.convertToFormat(QImage::Format_RGB32);
    if (a.size() != b.size()) return {-1, -1};
    int worst = 0, over = 0;
    for (int y = 0; y < a.height(); ++y) {
        const auto* pa = reinterpret_cast<const QRgb*>(a.constScanLine(y));
        const auto* pb = reinterpret_cast<const QRgb*>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            const int d =
                std::max({std::abs(qRed(pa[x]) - qRed(pb[x])), std::abs(qGreen(pa[x]) - qGreen(pb[x])),
                          std::abs(qBlue(pa[x]) - qBlue(pb[x]))});
            worst = std::max(worst, d);
            if (d > tol) ++over;
        }
    }
    return {worst, over};
}
int colourDistance(QColor a, QColor b) {
    return std::max(
        {std::abs(a.red() - b.red()), std::abs(a.green() - b.green()), std::abs(a.blue() - b.blue())});
}
QString hex(QColor c) {
    return c.name(QColor::HexRgb).toUpper();
}
} // namespace

void SelfTest::runCanvasChrome() {
    // the budget for one handle-drag frame of the canvas's own painting (ScanCanvas::paint), p90 over 30
    // frames. Measured (PERFORMANCE-BUDGET.md §3.3, U038c): 868 × 677 device px canvas, 300 DPI scan, cloud
    // VM 2 vCPU, software renderer: ≈ 1 ms after (≈ 11 ms before, at 1200 DPI). 16 ms = one 60 Hz frame, with
    // room for slower CI runners; the structural part (no layer rebuild per drag frame) is checked exactly.
    constexpr double kDragFrameBudgetMs = 16.0;
    QQmlEngine* engine = qmlEngine(window_);
    QObject* theme = engine ? engine->singletonInstance<QObject*>("FrameKeeper", "Theme") : nullptr;
    const QString savedTheme = app_->settings().value("theme").toString();
    const QString savedSurround = app_->settings().value("canvasSurround").toString();
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    QMetaObject::invokeMethod(window_, "closeDialogs");
    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    QCoreApplication::processEvents();
    auto* canvas = qobject_cast<QQuickItem*>(findCanvas());
    const std::string itemId = app_->currentItemId().toStdString();
    const fk::ItemRecord* rec = app_->item(itemId);
    check(QStringLiteral("U038c setup: a print on the canvas, the Theme reachable"),
          canvas && rec && theme && canvas->isVisible());
    if (!canvas || !rec || !theme) return;
    const fk::Shape outerBefore = rec->outer;
    canvas->setProperty("mode", QStringLiteral("scan"));
    canvas->setProperty("tool", QStringLiteral("select"));
    canvas->setProperty("showOverlays", true);
    QMetaObject::invokeMethod(canvas, "fit");
    window_->requestActivate();
    waitFor([&] { return window_->isActive(); }, 2000);
    canvas->forceActiveFocus();
    waitFor([] { return false; }, 300);
    auto at = [&](fk::Vec2 p) {
        QPointF r;
        QMetaObject::invokeMethod(canvas, "mapFromScan", Q_RETURN_ARG(QPointF, r), Q_ARG(double, p.x),
                                  Q_ARG(double, p.y));
        return r;
    };
    auto grab = [&](const char* fn) {
        QImage img;
        QMetaObject::invokeMethod(canvas, fn, Q_RETURN_ARG(QImage, img));
        return img;
    };
    auto restoreOuter = [&] {
        for (int guard = 0; guard < 8 && app_->canUndo(); ++guard) {
            const fk::ItemRecord* now = app_->item(itemId);
            if (!now || now->outer == outerBefore) break;
            app_->undo();
        }
    };

    // ---- a drag frame: the cached layer is blitted, only overlays are drawn
    {
        const QJsonObject m = measureCanvasFrames(canvas, at(rec->outer.quad.p[2]), QPointF(1, 1), 30);
        restoreOuter();
        const double p90 = m.value("paintMs").toObject().value("p90").toDouble();
        observe(QStringLiteral("U038c drag frame at fit"), m);
        check(QStringLiteral("U038c the canvas paints a drag frame within %1 ms").arg(kDragFrameBudgetMs),
              m.value("paints").toInt() >= 30 && p90 <= kDragFrameBudgetMs &&
                  m.value("layerBuilds").toInt() == 0,
              QStringLiteral(
                  "paint p90 %1 ms (median %2, max %3), frame p90 %4 ms, %5 paints, %6 layer rebuilds")
                  .arg(p90, 0, 'f', 2)
                  .arg(m.value("paintMs").toObject().value("median").toDouble(), 0, 'f', 2)
                  .arg(m.value("paintMs").toObject().value("max").toDouble(), 0, 'f', 2)
                  .arg(m.value("frameMs").toObject().value("p90").toDouble(), 0, 'f', 2)
                  .arg(m.value("paints").toInt())
                  .arg(m.value("layerBuilds").toInt()));
    }
    // ---- the cache changes no pixel: at fit, after a pan at 100 % (shifted layer), in Full Print
    {
        QStringList where;
        bool ok = true;
        auto compare = [&](const QString& name) {
            QCoreApplication::processEvents();
            const auto [worst, over] = imageDiff(grab("grab"), grab("grabUncached"), 2);
            ok = ok && worst >= 0 && over == 0;
            where << QStringLiteral("%1: max diff %2, %3 px > 2").arg(name).arg(worst).arg(over);
        };
        compare(QStringLiteral("fit"));
        QMetaObject::invokeMethod(canvas, "zoomTo", Q_ARG(double, 100.0));
        waitFor([&] { return canvas->property("badge").toString() == QLatin1String("Full"); }, 20000);
        canvas->setProperty("tool", QStringLiteral("hand"));
        const QJsonObject pan = measureCanvasFrames(
            canvas, QPointF(canvas->width() / 2, canvas->height() / 2), QPointF(-3, -2), 12);
        canvas->setProperty("tool", QStringLiteral("select"));
        compare(QStringLiteral("100 % after a pan"));
        const int scrolls = pan.value("layerScrolls").toInt();
        QMetaObject::invokeMethod(canvas, "fit");
        canvas->setProperty("mode", QStringLiteral("print"));
        compare(QStringLiteral("Full Print"));
        canvas->setProperty("mode", QStringLiteral("scan"));
        check(QStringLiteral("U038c the cached scan layer shows the same pixels as a full repaint"),
              ok && scrolls > 0,
              where.join(QStringLiteral(" · ")) + QStringLiteral(" · pan frames shifted %1×").arg(scrolls));
    }
    // ---- F17 A19: the surround setting changes the pixels around the scan (scan and Full Print) and
    // persists
    {
        const QStringList keys = theme->property("surroundKeys").toStringList();
        QStringList detail;
        bool ok = keys.size() == 5;
        const qreal dpr = window_->effectiveDevicePixelRatio();
        auto windowPixel = [&](QPointF local) {
            const QImage w = window_->grabWindow();
            const QPointF sp = canvas->mapToScene(local) * dpr;
            return w.pixelColor(qBound(0, qRound(sp.x()), w.width() - 1),
                                qBound(0, qRound(sp.y()), w.height() - 1));
        };
        // a canvas point outside the scan on screen
        auto outsideScan = [&]() -> std::optional<QPointF> {
            int64_t sw = 0, sh = 0;
            for (const auto& sc : app_->project().scans)
                if (QString::fromStdString(sc.scanId) == app_->currentScanId()) {
                    sw = sc.info.width;
                    sh = sc.info.height;
                }
            const QRectF r =
                QRectF(at({0, 0}), at({static_cast<double>(sw), static_cast<double>(sh)})).normalized();
            for (const QPointF p :
                 {QPointF(4, 4), QPointF(canvas->width() - 5, 4), QPointF(4, canvas->height() - 5),
                  QPointF(canvas->width() - 5, canvas->height() - 5)})
                if (!r.adjusted(-3, -3, 3, 3).contains(p)) return p;
            return std::nullopt;
        };
        std::set<QRgb> seen;
        for (const QString& mode : {QStringLiteral("scan"), QStringLiteral("print")}) {
            canvas->setProperty("mode", mode);
            QMetaObject::invokeMethod(canvas, "fit");
            const auto p = outsideScan();
            if (!p) {
                detail << QStringLiteral("%1: no surround on screen").arg(mode);
                ok = ok && mode != QLatin1String("scan");
                continue;
            }
            for (const QString& key : keys) {
                app_->setSetting(QStringLiteral("canvasSurround"), key);
                QCoreApplication::processEvents();
                QVariant want;
                QMetaObject::invokeMethod(theme, "surroundColor", Q_RETURN_ARG(QVariant, want),
                                          Q_ARG(QVariant, key));
                const QColor got = windowPixel(*p);
                const bool match = colourDistance(got, want.value<QColor>()) <= 1;
                const bool stored = app_->storedSetting(QStringLiteral("canvasSurround")).toString() == key;
                ok = ok && match && stored;
                seen.insert(got.rgb());
                if (!match || !stored || key == QLatin1String("black"))
                    detail << QStringLiteral("%1 %2: drawn %3, wanted %4%5")
                                  .arg(mode, key, hex(got), hex(want.value<QColor>()),
                                       stored ? QString() : QStringLiteral(", not stored"));
            }
        }
        canvas->setProperty("mode", QStringLiteral("scan"));
        QMetaObject::invokeMethod(canvas, "fit");
        ok = ok && seen.size() == 5;
        check(QStringLiteral("U038c the surround setting changes the pixels around the scan and persists"),
              ok,
              QStringLiteral("%1 distinct colours · ").arg(seen.size()) + detail.join(QStringLiteral(" · ")));
        // the default is Medium (Theme.surfaceCanvas)
        check(QStringLiteral("U038c the surround defaults to Medium (Theme.surfaceCanvas)"),
              savedSurround == QLatin1String("medium"), savedSurround);
        // right-click outside every print opens the surround menu; on a print it does not
        auto rightClick = [&](QPointF local) {
            const QPointF sp = canvas->mapToScene(local), gp = canvas->mapToGlobal(local);
            inputTs_ += 1000;
            qt_handleMouseEvent(window_, sp, gp, Qt::RightButton, Qt::RightButton, QEvent::MouseButtonPress,
                                Qt::NoModifier, inputTs_);
            qt_handleMouseEvent(window_, sp, gp, Qt::NoButton, Qt::RightButton, QEvent::MouseButtonRelease,
                                Qt::NoModifier, inputTs_ + 40);
            QCoreApplication::processEvents();
            waitFor([] { return false; }, 150);
        };
        QObject* surroundMenu = window_->findChild<QObject*>(QStringLiteral("surroundMenu"));
        if (!surroundMenu)
            surroundMenu = window_->contentItem()->findChild<QObject*>(QStringLiteral("surroundMenu"));
        auto menuOpen = [&] { return surroundMenu && surroundMenu->property("opened").toBool(); };
        QStringList asked; // what the canvas reported: contextMenuRequested over a print or not
        auto spy = connect(qobject_cast<ScanCanvas*>(canvas), &ScanCanvas::contextMenuRequested, this,
                           [&](QPointF, bool overPrint) { asked << (overPrint ? "print" : "empty"); });
        app_->setSetting(QStringLiteral("canvasSurround"), QStringLiteral("medium"));
        const auto empty = outsideScan();
        bool emptyOpens = false, printOpens = true;
        if (empty) {
            rightClick(*empty);
            emptyOpens = menuOpen();
            key(Qt::Key_Escape, Qt::NoModifier, true);
            key(Qt::Key_Escape, Qt::NoModifier, false);
            waitFor([&] { return !menuOpen(); }, 1000);
            rightClick(at(fk::centroid(rec->outer)));
            printOpens = menuOpen();
            key(Qt::Key_Escape, Qt::NoModifier, true);
            key(Qt::Key_Escape, Qt::NoModifier, false);
            waitFor([&] { return !menuOpen(); }, 1000);
        }
        disconnect(spy);
        const QString surroundAfter = app_->settings().value("canvasSurround").toString();
        check(QStringLiteral(
                  "U038c right-click on an empty canvas area offers the surround, on a print it does not"),
              emptyOpens && !printOpens && surroundAfter == QLatin1String("medium"),
              QStringLiteral("empty area: %1 · on a print: %2 · canvas reported %3 · surround after %4")
                  .arg(emptyOpens ? "menu" : "nothing", printOpens ? "menu" : "nothing",
                       asked.join(QStringLiteral(", ")), surroundAfter));
        app_->setSetting(QStringLiteral("canvasSurround"),
                         savedSurround.isEmpty() ? QStringLiteral("medium") : savedSurround);
    }
    // ---- the canvas chrome takes the Theme's colours: label capsule (badgeFill over the image), selected
    // handle
    {
        QStringList detail;
        bool ok = true;
        std::map<QString, std::pair<QColor, QColor>> drawn; // theme → (capsule, handle)
        std::map<QString, QColor> fills;                    // theme → badgeFill
        QMetaObject::invokeMethod(canvas, "fit");
        for (const QString which : {QStringLiteral("dark"), QStringLiteral("light")}) {
            app_->setSetting(QStringLiteral("theme"), which);
            waitFor([&] { return theme->property("dark").toBool() == (which == QLatin1String("dark")); },
                    2000);
            QCoreApplication::processEvents();
            const fk::ItemRecord* it = app_->item(itemId);
            if (!it) break;
            // select the bottom-right outer corner handle (press + release, no move: no edit)
            const QPointF corner = at(it->outer.quad.p[2]);
            mouse(canvas, corner, QEvent::MouseButtonPress);
            mouse(canvas, corner, QEvent::MouseButtonRelease);
            const bool selected = canvas->property("handleActive").toBool();
            // the label capsule sits at the corner that is top-left on screen, + (6, 6), 30 × 18
            QPointF tl = at(it->outer.quad.p[0]);
            for (const auto& c : it->outer.quad.p)
                if (const QPointF q = at(c); q.x() + q.y() < tl.x() + tl.y()) tl = q;
            const QPointF capsule = tl + QPointF(6 + 3, 6 + 9);
            const QImage with = grab("grab");
            const qreal d = with.devicePixelRatio();
            auto px = [&](const QImage& img, QPointF p) {
                return img.pixelColor(qRound(p.x() * d), qRound(p.y() * d));
            };
            const QColor fill = theme->property("badgeFill").value<QColor>();
            const QColor gotCapsule = px(with, capsule);
            const QColor wantHandle = theme->property("accent").value<QColor>();
            const QColor gotHandle = px(with, corner);
            const bool props = canvas->property("chromeFill").value<QColor>() == fill &&
                               canvas->property("chromeText").value<QColor>() ==
                                   theme->property("textPrimary").value<QColor>() &&
                               canvas->property("accentColor").value<QColor>() == wantHandle;
            ok = ok && selected && props && colourDistance(gotHandle, wantHandle) <= 2;
            drawn[which] = {gotCapsule, gotHandle};
            fills[which] = fill;
            detail << QStringLiteral("%1: capsule %2 (fill %3 at %4 %), selected handle %5 (want %6)%7%8")
                          .arg(which, hex(gotCapsule), hex(fill))
                          .arg(qRound(fill.alphaF() * 100))
                          .arg(hex(gotHandle), hex(wantHandle),
                               props ? QString() : QStringLiteral(", properties not bound"),
                               selected ? QString() : QStringLiteral(", no handle selected"));
            key(Qt::Key_Escape, Qt::NoModifier, true);
            key(Qt::Key_Escape, Qt::NoModifier, false);
        }
        // the capsule is the theme's fill at its alpha over the same picture in both themes (whatever lies
        // under it — paper, an outline): the two drawn colours differ by alpha × (dark fill − light fill)
        bool capsuleOk = drawn.size() == 2;
        if (capsuleOk) {
            const QColor gd = drawn["dark"].first, gl = drawn["light"].first, fd = fills["dark"],
                         fl = fills["light"];
            const double a = fd.alphaF();
            auto off = [&](int g1, int g2, int f1, int f2) { return std::abs((g1 - g2) - a * (f1 - f2)); };
            const double worst = std::max({off(gd.red(), gl.red(), fd.red(), fl.red()),
                                           off(gd.green(), gl.green(), fd.green(), fl.green()),
                                           off(gd.blue(), gl.blue(), fd.blue(), fl.blue())});
            capsuleOk = std::abs(fl.alphaF() - a) < 0.01 && worst <= 3.0 && gd != gl;
            detail << QStringLiteral("capsule dark − light off the fills' difference by %1 levels")
                          .arg(worst, 0, 'f', 1);
        }
        ok = ok && capsuleOk && drawn["dark"].second != drawn["light"].second;
        check(QStringLiteral("U038c canvas chrome uses theme colours in both themes"), ok,
              detail.join(QStringLiteral(" · ")));
        app_->setSetting(QStringLiteral("theme"), savedTheme);
        waitFor([] { return false; }, 200);
    }
    restoreOuter();
}

int SelfTest::run() {
    QDir().mkpath(dir_);
    // U019: a fresh start opens the Library workspace; the checks below work in Edit Photos
    defaultWorkspace_ = app_->settings().value("workspace").toString();
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    const QString exportDir = QDir(dir_).filePath(QStringLiteral("export"));
    QDir(exportDir).removeRecursively();
    app_->setSetting(QStringLiteral("exportFolder"), exportDir);
    app_->setSetting(QStringLiteral("exportFormat"), QStringLiteral("tif"));
    const QString defaultGeometry =
        app_->settings().value("geometryMode").toString(); // fresh settings: the default
    app_->setSetting(QStringLiteral("geometryMode"), QStringLiteral("crop"));
    app_->setSetting(QStringLiteral("applyUpright"), false);
    app_->setSetting(QStringLiteral("finalMode"), QStringLiteral("real"));
    app_->setSetting(QStringLiteral("finalFormat"), QStringLiteral("tif"));
    window_->resize(1440, 900);
    snapshot(QStringLiteral("01-empty"));

    // import + detection
    app_->importScans({scan_});
    const bool idle = app_->waitIdle(180000);
    const int items = app_->counts().value("prints").toInt();
    check(QStringLiteral("detection finished"), idle);
    check(QStringLiteral("prints detected"), items > 0, QString::number(items));
    if (items == 0) return 1;
    QCoreApplication::processEvents();
    snapshot(QStringLiteral("02-scan"));

    // canvas contract: Preview at fit, physical 100 %, Full after the idle debounce
    QObject* canvas = findCanvas();
    check(QStringLiteral("canvas present"), canvas != nullptr);
    if (canvas) {
        check(QStringLiteral("badge Preview at fit"),
              canvas->property("badge").toString() == QLatin1String("Preview"),
              canvas->property("badge").toString());
        const QRectF nav = canvas->property("navigatorView").toRectF();
        check(QStringLiteral("whole scan visible at fit"),
              canvas->property("atFit").toBool() && nav.width() > 0.999 && nav.height() > 0.999,
              QStringLiteral("%1 × %2 of the scan").arg(nav.width(), 0, 'f', 3).arg(nav.height(), 0, 'f', 3));
        QMetaObject::invokeMethod(canvas, "zoomTo", Q_ARG(double, 100.0));
        check(QStringLiteral("physical 100 %"),
              std::abs(canvas->property("zoomPercent").toDouble() - 100.0) < 0.01,
              QString::number(canvas->property("zoomPercent").toDouble()));
        const bool full =
            waitFor([&] { return canvas->property("badge").toString() == QLatin1String("Full"); }, 20000);
        check(QStringLiteral("badge Full at 100 %"), full, canvas->property("badge").toString());
        snapshot(QStringLiteral("03-100pct"));
        QMetaObject::invokeMethod(canvas, "fit");
        canvas->setProperty("mode", QStringLiteral("print"));
        snapshot(QStringLiteral("04-print"));
        canvas->setProperty("mode", QStringLiteral("image"));
        canvas->setProperty("tool", QStringLiteral("inner"));
        snapshot(QStringLiteral("05-image-inner"));
        canvas->setProperty("mode", QStringLiteral("scan"));
        canvas->setProperty("tool", QStringLiteral("select"));
    }

    // UX-02 / D4 (U010): "image only" is straightened by default, labelled as resampled, from the core's plan
    {
        app_->setSetting(QStringLiteral("geometryMode"), defaultGeometry);
        const QVariantMap plan = app_->currentItem().value("exportPlan").toMap();
        check(QStringLiteral("image area exports default to labelled straightening"),
              defaultGeometry == QLatin1String("straighten") && plan.value("resampled").toBool() &&
                  (plan.value("geometry").toString().contains(QLatin1String("straightened")) ||
                   plan.value("geometry").toString().contains(QStringLiteral("校正倾斜"))) &&
                  !app_->currentItem().value("frameBitExact").toBool(),
              app_->settings().value("geometryMode").toString() + QStringLiteral(" · ") +
                  plan.value("geometry").toString());
    }
    // F12 (U066): the working color space decides the export's profile; Follow the scan keeps it; the export
    // plan warns about 8-bit ProPhoto RGB
    {
        const QVariantMap saved = app_->settings();
        auto planOf = [&] { return app_->currentItem().value("exportPlan").toMap(); };
        app_->setSetting(QStringLiteral("colorPolicy"), QStringLiteral("working"));
        app_->setSetting(QStringLiteral("workingSpace"), QStringLiteral("source"));
        const QString keepIcc = planOf().value("icc").toString();
        const QVariantMap scan = app_->currentScan();
        app_->setSetting(QStringLiteral("workingSpace"), QStringLiteral("srgb"));
        const QString srgbIcc = planOf().value("icc").toString();
        app_->setSetting(QStringLiteral("workingSpace"), QStringLiteral("prophoto"));
        app_->setSetting(QStringLiteral("exportBits"), 8);
        const QVariantMap pro = planOf();
        const QString banding = QCoreApplication::translate(
            "AppController",
            "8-bit ProPhoto RGB can show banding in smooth gradients. Use 16 bits if you can.");
        const bool warned = pro.value("notes").toStringList().contains(banding);
        app_->setSetting(QStringLiteral("workingSpace"), saved.value("workingSpace"));
        app_->setSetting(QStringLiteral("exportBits"), saved.value("exportBits"));
        app_->setSetting(QStringLiteral("colorPolicy"), saved.value("colorPolicy"));
        const bool untagged = scan.value("untagged").toBool();
        check(QStringLiteral("F12 U066 the working color space sets the export's profile (sRGB, ProPhoto RGB "
                             "with the 8-bit banding note); Follow the scan keeps the scan's profile"),
              srgbIcc.contains(QLatin1String("sRGB"), Qt::CaseInsensitive) &&
                  pro.value("icc").toString().contains(QLatin1String("ProPhoto")) && warned &&
                  (untagged ? keepIcc.contains(QLatin1String("sRGB"), Qt::CaseInsensitive)
                            : keepIcc == scan.value("icc").toString()),
              QStringLiteral("follow: %1 (scan %2) · sRGB: %3 · ProPhoto: %4, notes %5")
                  .arg(keepIcc, scan.value("icc").toString(), srgbIcc, pro.value("icc").toString(),
                       pro.value("notes").toStringList().join(QStringLiteral(" | "))));
    }
    // the bit-exact round trip below is about the pixel crop: chosen explicitly
    app_->setSetting(QStringLiteral("geometryMode"), QStringLiteral("crop"));
    // export image areas (all prints, low-confidence ones included for the test)
    app_->exportImageAreas({});
    app_->waitIdle(300000);
    const QStringList edits = filesMatching(exportDir, QStringLiteral("*_EDIT_v001.tif"));
    check(QStringLiteral("image areas exported"), edits.size() == items, QString::number(edits.size()));
    // UX-07 (U003): no sidecar files by default; the project keeps one export record per export
    check(QStringLiteral("no sidecar files by default"),
          filesMatching(exportDir, QStringLiteral("*.fk.json")).isEmpty());
    check(QStringLiteral("export records in the project"), app_->exportRecordCount() == edits.size(),
          QString::number(app_->exportRecordCount()));

    // relink the unchanged exports (matched by XMP), then composite back
    QVariantList rows;
    QMetaObject::Connection c =
        connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
    QVariantList urls;
    for (const auto& e : edits)
        urls << e;
    app_->relinkFiles(urls);
    app_->waitIdle(300000);
    disconnect(c);
    int matched = 0;
    for (const auto& r : rows)
        if (r.toMap().value("decision").toString() == QLatin1String("unique") &&
            r.toMap().value("source").toString().contains(QLatin1String("file_hash")) &&
            r.toMap().value("source").toString().contains(QLatin1String("embedded_ids")) &&
            r.toMap().value("accept").toBool())
            ++matched;
    check(QStringLiteral("relink unchanged exports (file hash, embedded IDs)"), matched == edits.size(),
          QStringLiteral("%1/%2").arg(matched).arg(edits.size()));
    app_->applyRelink(rows);
    QMetaObject::invokeMethod(window_, "closeDialogs");
    check(QStringLiteral("relinked count"), app_->counts().value("relinked").toInt() == matched);

    app_->exportFinal({}, {});
    app_->waitIdle(300000);
    const QStringList finals = filesMatching(exportDir, QStringLiteral("*_FINAL_v001.tif"));
    check(QStringLiteral("final exports"), finals.size() == matched, QString::number(finals.size()));

    // an unchanged graded file composited into the real frame equals the full print bit for bit
    app_->exportFullPrints({});
    app_->waitIdle(300000);
    const QStringList fulls = filesMatching(exportDir, QStringLiteral("*_FULL_v001.tif"));
    bool exact = finals.size() == fulls.size() && !finals.isEmpty();
    QString why;
    for (int i = 0; exact && i < finals.size(); ++i)
        exact = samePixels(finals[i], fulls[i], why);
    check(QStringLiteral("round trip bit-exact (frame and image)"), exact, why);

    // composite mode preview + snapshot
    if (canvas) {
        canvas->setProperty("mode", QStringLiteral("composite"));
        waitFor([&] { return app_->compositePreview(app_->currentItemId().toStdString()).isNull() == false; },
                60000);
        canvas->setProperty("compare", true);
        snapshot(QStringLiteral("06-composite-compare"));
        canvas->setProperty("compare", false);
        canvas->setProperty("mode", QStringLiteral("scan"));
    }

    // synthetic frame
    app_->setSetting(QStringLiteral("finalMode"), QStringLiteral("synthetic"));
    app_->exportFinal({}, {});
    app_->waitIdle(300000);
    const QStringList framed = filesMatching(exportDir, QStringLiteral("*_FRAMED_v001.tif"));
    check(QStringLiteral("synthetic frame exports"), framed.size() == matched,
          QString::number(framed.size()));

    // project round trip
    const QString proj = QDir(dir_).filePath(QStringLiteral("selftest.fkproj"));
    QFile::remove(proj);
    check(QStringLiteral("save project"), app_->saveProjectAs(proj));
    check(QStringLiteral("open project"), app_->openProject(proj));
    app_->waitIdle(120000);
    check(QStringLiteral("project keeps prints"), app_->counts().value("prints").toInt() == items);
    snapshot(QStringLiteral("07-reopened"));

    // UX-07 (U003): after saving and reopening, an unchanged export relinks with no sidecar file anywhere
    {
        QVariantList rows;
        auto c = connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
        app_->relinkFiles({edits.first()});
        app_->waitIdle(300000);
        disconnect(c);
        QMetaObject::invokeMethod(window_, "closeDialogs");
        const QVariantMap r = rows.isEmpty() ? QVariantMap() : rows.first().toMap();
        check(QStringLiteral("reopened project relinks without a sidecar"),
              r.value("matched").toBool() && r.value("ok").toBool(),
              r.value("source").toString() + QStringLiteral(" ") + r.value("message").toString());
        // the portable sidecar is still available as an option
        app_->setSetting(QStringLiteral("writeSidecar"), true);
        app_->exportImageAreas({app_->currentItemId()});
        app_->waitIdle(300000);
        app_->setSetting(QStringLiteral("writeSidecar"), false);
        check(QStringLiteral("portable sidecar written when enabled"),
              filesMatching(exportDir, QStringLiteral("*.fk.json")).size() == 1,
              QString::number(filesMatching(exportDir, QStringLiteral("*.fk.json")).size()));
    }

    runTaskSafety(exportDir, proj);
    runKnownIssues(exportDir);
    runDataProtection();
    runPrivacy();
    runCountSetting();
    runShapeEditing();
    runScanRotation();
    runMaskDefaults();
    runScrubFields();
    runMemoryBudget();
    runDisplayProfile();
    runFormats();
    runLibrary();
    runHome();
    runLibraryGrid();
    runRatings();
    runLibraryLoupe();
    runLibraryCell();
    runFilmstrip();
    runLibraryFlows();
    runWorkspaces();
    runFreezeRegression();
    runLayout();
    runToolbar();
    runThemeTokens();
    runCanvasChrome();
    runDetectSafety();
    runPanels();
    runTextLayout();
    runLifecycle();
    runEditFlows();       // U040
    runRedetectUpright(); // M-10
    runWorkspaceActivity();
    runPerformance();      // U038b
    runReview();           // U047
    runLows();             // U050
    runLowsText();         // U050 (also in the text scenario)
    runFileUrls();         // M-2 (Mac acceptance), W-M2 (Windows acceptance)
    runCaptureSource();    // where a file comes from, and reducing glare (RFC-0019)
    runChosenPrints();     // which prints and scans a command takes
    runMenuKeys();         // #195: the keyboard and the menus
    runUndoWalks(6, 1);    // any order of undo steps
    runPerspective();      // perspective correction of photographed prints
    runScanFormats();      // F01 U067: JPEG and PNG scans
    runCacheFolders();     // Windows test 2026-12-18
    runReviewMarks();      // W-12 (Windows acceptance)
    runShortcutKeyNames(); // W-8 (Windows acceptance)
    runWinAcceptance();    // U057: Windows acceptance W-2 … W-13
    runWinRound2();        // U062: Windows re-test round 2 (#69, #70, #76, #82, #89, #90)
    runWinRound3();        // U063: Windows re-test round 3 (#70, #76)
    runWinRound4();        // U064: Windows re-test round 4 (#70, #89)
    runDialogsHome();

    QJsonObject report{{"product", "FrameKeeper"},
                       {"version", app_->version()},
                       {"commit", app_->buildCommit()},
                       {"build", app_->buildId()},
                       {"platform", app_->platform()},
                       {"qpa", QGuiApplication::platformName()},
                       {"scan", scan_},
                       {"checks", checks_},
                       {"knownIssues", known_},
                       {"observations", observations_}, // measurements recorded alongside the checks (FK-005)
                       {"summary", summary()},          // FK-013: outcomes counted apart
                       {"ok", allOk_},
                       {"scope",
                        "Offscreen QPA, software scene graph. Does not prove monitor colour accuracy or "
                        "drawing in a real window (docs/HUMAN-VERIFICATION.md HV-02/HV-03/HV-04)."}};
    QFile f(QDir(dir_).filePath(QStringLiteral("report.json")));
    if (f.open(QIODevice::WriteOnly)) f.write(QJsonDocument(report).toJson());
    return allOk_ ? 0 : 1;
}

} // namespace fkapp

namespace fkapp {

void SelfTest::runDetectSafety() {
    const QString d = QDir(dir_).filePath(QStringLiteral("detect-safety"));
    QDir(d).removeRecursively();
    QDir().mkpath(d);
    auto settle = [] { waitFor([] { return false; }, 250); };
    QStringList notes;
    auto nc = connect(app_, &AppController::notification, this,
                      [&](const QString& text, const QString&) { notes << text; });
    auto scanNamed = [&](const QString& name) -> const fk::ScanRecord* {
        for (const auto& s : app_->project().scans)
            if (QFileInfo(toQ(s.path)).fileName() == name) return &s;
        return nullptr;
    };
    auto itemOf = [&](const QString& id) -> const fk::ItemRecord* {
        for (const auto& s : app_->project().scans)
            for (const auto& it : s.items)
                if (toQ(it.itemId) == id) return &it;
        return nullptr;
    };
    auto idsOf = [&](const QString& name) {
        QStringList ids;
        if (const fk::ScanRecord* s = scanNamed(name))
            for (const auto& it : s->items)
                ids << toQ(it.itemId);
        return ids;
    };
    QObject* commands = window_ ? window_->property("commands").value<QObject*>() : nullptr;
    auto dialogShown = [&](const char* name) {
        QObject* o = window_ ? window_->findChild<QObject*>(QString::fromLatin1(name)) : nullptr;
        return o && o->property("visible").toBool();
    };

    app_->newProject();
    app_->waitIdle(300000); // jobs of the previous section would make the replace guard ask first
    app_->newLibrary(d, QStringLiteral("Detect safety"));
    app_->waitIdle(300000);
    const QString folder = app_->libraryFolder();
    const QString roll = QDir(d).filePath(QStringLiteral("roll.tif"));
    const QString roll2 = QDir(d).filePath(QStringLiteral("roll2.tif"));
    const bool copied = QFile::copy(scan_, roll) && QFile::copy(scan_, roll2);
    app_->importScans({roll});
    app_->waitIdle(300000);
    settle();
    const fk::ScanRecord* rs = scanNamed(QStringLiteral("roll.tif"));
    const QString rollId = rs ? toQ(rs->scanId) : QString();
    const QStringList ids = idsOf(QStringLiteral("roll.tif"));
    check(QStringLiteral("U039b setup: a library with a scan of at least two prints"),
          app_->isLibrary() && copied && ids.size() >= 2,
          QStringLiteral("library %1, prints %2 · %3")
              .arg(app_->isLibrary())
              .arg(ids.size())
              .arg(notes.join(QStringLiteral(" | "))));
    if (ids.size() < 2) {
        disconnect(nc);
        app_->newProject();
        return;
    }
    const QString p = ids[0], q = ids[1];

    // A-L-L13 (U051): while this instance holds the library's lock, macOS App Nap is kept off (the heartbeat
    // must not be delayed past the stale limit); where there is no App Nap nothing is held
    {
        const bool ours = app_->libraryLockInfo().value("ours").toBool();
        check(QStringLiteral("A-L-L13 a held library keeps App Nap off (macOS)"),
              ours && libraryActivityHeld() == appNapExists(),
              QStringLiteral("lock ours %1, activity held %2, App Nap on this system %3")
                  .arg(ours)
                  .arg(libraryActivityHeld())
                  .arg(appNapExists()));
    }

    // H2: rating, colour label, manual order and an export of a print survive detecting the scan again
    app_->setLibraryMeta(p, {{"rating", 4}, {"colorLabel", QStringLiteral("green")}, {"manualOrder", 3}});
    app_->exportImageAreas({p});
    app_->waitIdle(300000);
    const size_t editsBefore = itemOf(p) ? itemOf(p)->edits.size() : 0;
    app_->detectScan(rollId);
    app_->waitIdle(300000);
    settle();
    {
        const fk::ItemRecord* it = itemOf(p);
        const QStringList after = idsOf(QStringLiteral("roll.tif"));
        check(QStringLiteral(
                  "U039b H2 detecting a scan again keeps the id, rating, label, order and exports of "
                  "every print found again"),
              after == ids && it && it->library.rating == 4 && it->library.colorLabel == "green" &&
                  it->library.manualOrder == 3 && editsBefore == 1 && it->edits.size() == editsBefore,
              QStringLiteral("ids kept %1 (%2 → %3), rating %4, label %5, exports %6 → %7")
                  .arg(after == ids)
                  .arg(ids.size())
                  .arg(after.size())
                  .arg(it ? it->library.rating : -1)
                  .arg(it ? toQ(it->library.colorLabel) : QString())
                  .arg(editsBefore)
                  .arg(it ? static_cast<int>(it->edits.size()) : -1));
    }

    // H2: an Outer edited by hand stays as edited when the scan is detected again
    {
        const fk::ItemRecord* it = itemOf(q);
        const fk::Vec2 c0 = it ? it->outer.quad.p[0] : fk::Vec2{};
        app_->setOuterNumeric(q, 0, c0.x + 3, c0.y);
        app_->detectScan(rollId);
        app_->waitIdle(300000);
        settle();
        it = itemOf(q);
        check(QStringLiteral("U039b H2 detecting again keeps an Outer edited by hand"),
              it && it->outerSource == fk::BoundarySource::manual &&
                  std::abs(it->outer.quad.p[0].x - (c0.x + 3)) < 1e-9,
              QStringLiteral("print kept %1, source %2, corner x %3 (edited to %4)")
                  .arg(it != nullptr)
                  .arg(it ? QString::fromLatin1(fk::boundarySourceName(it->outerSource)) : QString())
                  .arg(it ? it->outer.quad.p[0].x : -1)
                  .arg(c0.x + 3));
    }

    // H1: "Detect again" on a scan that is not the current one asks about that scan
    std::vector<fk::Shape> outers;
    if (const fk::ScanRecord* s = scanNamed(QStringLiteral("roll.tif")))
        for (const auto& it : s->items)
            outers.push_back(it.outer);
    const QString single = QDir(d).filePath(QStringLiteral("single.tif"));
    const QString blank = QDir(d).filePath(QStringLiteral("blank.tif"));
    const bool made = writeCountScans(scan_, outers, single, blank);
    app_->importScans({blank});
    app_->waitIdle(300000);
    const fk::ScanRecord* bs = scanNamed(QStringLiteral("blank.tif"));
    {
        const QStringList before = idsOf(QStringLiteral("roll.tif"));
        if (bs) app_->selectScan(toQ(bs->scanId));
        settle();
        const bool invoked =
            commands && QMetaObject::invokeMethod(commands, "detectAgain", Q_ARG(QVariant, rollId),
                                                  Q_ARG(QVariant, QString()));
        QCoreApplication::processEvents();
        const bool asked = dialogShown("redetectConfirm");
        app_->waitIdle(300000);
        settle();
        check(QStringLiteral("U039b H1 Detect again on a scan with prints asks first, also while a scan with "
                             "no prints is selected"),
              made && bs && bs->items.empty() && invoked && asked &&
                  idsOf(QStringLiteral("roll.tif")) == before,
              QStringLiteral("blank scan %1 (prints %2), asked %3, prints unchanged %4")
                  .arg(bs != nullptr)
                  .arg(bs ? static_cast<int>(bs->items.size()) : -1)
                  .arg(asked)
                  .arg(idsOf(QStringLiteral("roll.tif")) == before));
        QMetaObject::invokeMethod(window_, "closeDialogs");
    }

    // H4: removing a scan from the scan list asks first and says what is lost
    {
        const bool invoked =
            commands && QMetaObject::invokeMethod(commands, "removeScan", Q_ARG(QVariant, rollId));
        QCoreApplication::processEvents();
        QObject* dlg = window_ ? window_->findChild<QObject*>(QStringLiteral("removeScanConfirm")) : nullptr;
        const QString message = dlg ? dlg->property("message").toString() : QString();
        check(QStringLiteral("U039b H4 removing a scan asks first and names its prints, ratings and exports"),
              invoked && dlg && dlg->property("visible").toBool() && scanNamed(QStringLiteral("roll.tif")) &&
                  message.contains(QString::number(ids.size())) &&
                  message.contains(QStringLiteral("roll.tif")),
              message);
        QMetaObject::invokeMethod(window_, "closeDialogs");
    }

    // H2: a print that is not found again is removed only after asking (Cancel / Keep them / Remove)
    {
        const QStringList before = idsOf(QStringLiteral("roll.tif"));
        const QString r = before.last();
        // its Outer moved by hand onto bare scanner glass: no detection overlaps it any more
        app_->setOuter(
            r, QVariantMap{{"kind", QStringLiteral("quad")},
                           {"points", QVariantList{QVariantList{4.0, 4.0}, QVariantList{40.0, 4.0},
                                                   QVariantList{40.0, 40.0}, QVariantList{4.0, 40.0}}}});
        app_->setLibraryMeta(r, {{"rating", 2}});
        auto detectAndAsk = [&] {
            app_->detectScan(rollId);
            app_->waitIdle(300000);
            settle();
            return dialogShown("redetectReviewDialog");
        };
        const bool asked = detectAndAsk();
        const QVariantMap review = app_->redetectReview();
        const bool untouchedWhileAsked = idsOf(QStringLiteral("roll.tif")) == before;
        app_->resolveRedetection(rollId, QStringLiteral("cancel"));
        QMetaObject::invokeMethod(window_, "closeDialogs");
        settle();
        const bool cancelKept = idsOf(QStringLiteral("roll.tif")) == before;
        check(QStringLiteral("U039b H2 a print not found again is removed only after asking; the question "
                             "names how many and what they carry; Cancel keeps every print"),
              asked && untouchedWhileAsked && cancelKept && review.value("removed").toInt() == 1 &&
                  review.value("message").toString().contains(QStringLiteral("roll.tif")) &&
                  review.value("userData").toBool(),
              QStringLiteral("asked %1, untouched %2, kept on cancel %3 · %4")
                  .arg(asked)
                  .arg(untouchedWhileAsked)
                  .arg(cancelKept)
                  .arg(review.value("message").toString()));
        const bool askedKeep = detectAndAsk();
        app_->resolveRedetection(rollId, QStringLiteral("keep"));
        QMetaObject::invokeMethod(window_, "closeDialogs");
        settle();
        const QStringList kept = idsOf(QStringLiteral("roll.tif"));
        check(QStringLiteral("U039b H2 Keep them keeps the print not found again and adds the new detection"),
              askedKeep && kept.size() == before.size() + 1 && kept.contains(r) &&
                  itemOf(r)->library.rating == 2 && itemOf(p) && itemOf(p)->library.rating == 4,
              QStringLiteral("prints %1 → %2, kept %3")
                  .arg(before.size())
                  .arg(kept.size())
                  .arg(kept.contains(r)));
        const bool askedRemove = detectAndAsk();
        app_->resolveRedetection(rollId, QStringLiteral("remove"));
        QMetaObject::invokeMethod(window_, "closeDialogs");
        settle();
        const QStringList removed = idsOf(QStringLiteral("roll.tif"));
        check(QStringLiteral("U039b H2 Remove removes only the print not found again"),
              askedRemove && removed.size() == before.size() && !removed.contains(r) && removed.contains(p) &&
                  (r == q || removed.contains(q)) && app_->redetectReview().isEmpty(),
              QStringLiteral("prints %1, removed %2").arg(removed.size()).arg(!removed.contains(r)));
        // a boundary edited by hand is replaced only when that was chosen (on a two-print scan the print
        // edited above may be the one just removed: edit another one)
        QString hand;
        for (const QString& id : idsOf(QStringLiteral("roll.tif")))
            if (id != p && hand.isEmpty()) hand = id;
        if (const fk::ItemRecord* hi = itemOf(hand))
            app_->setOuterNumeric(hand, 0, hi->outer.quad.p[0].x + 3, hi->outer.quad.p[0].y);
        const bool madeManual = itemOf(hand) && itemOf(hand)->outerSource == fk::BoundarySource::manual;
        app_->detectScan(rollId, QString(), true);
        app_->waitIdle(300000);
        settle();
        const fk::ItemRecord* qi = itemOf(hand);
        check(
            QStringLiteral("U039b H2 detecting again with \"replace hand-edited boundaries\" replaces them, "
                           "keeping the print"),
            madeManual && qi && qi->outerSource != fk::BoundarySource::manual,
            qi ? QString::fromLatin1(fk::boundarySourceName(qi->outerSource)) : QStringLiteral("print gone"));
    }

    // H4: a removed scan comes back with its prints and their data (Undo in the notice)
    {
        const QStringList before = idsOf(QStringLiteral("roll.tif"));
        QString removedName;
        auto rc =
            connect(app_, &AppController::scanRemoved, this, [&](const QString& n) { removedName = n; });
        const bool removed = app_->removeScan(rollId) && !scanNamed(QStringLiteral("roll.tif"));
        disconnect(rc);
        const bool offered = app_->canUndoRemoveScan();
        const bool back = app_->undoRemoveScan();
        app_->waitIdle(300000);
        settle();
        const fk::ItemRecord* pi = itemOf(p);
        check(QStringLiteral("U039b H4 a removed scan can be put back with its prints, ratings and exports"),
              removed && removedName == QLatin1String("roll.tif") && offered && back &&
                  idsOf(QStringLiteral("roll.tif")) == before && pi && pi->library.rating == 4 &&
                  pi->edits.size() == 1 && !app_->canUndoRemoveScan(),
              QStringLiteral("removed %1 (%2), offered %3, back %4, prints %5/%6")
                  .arg(removed)
                  .arg(removedName)
                  .arg(offered)
                  .arg(back)
                  .arg(idsOf(QStringLiteral("roll.tif")).size())
                  .arg(before.size()));
    }

    // A-L-L1 (U051): a preview opening that ends while the scan is detected again leaves it "detecting"
    // (the detect lane runs one job at a time: the opening ends first, the detection waits behind it)
    {
        JobRunner* jobs = app_->jobRunner();
        app_->saveProject();
        app_->newProject();
        app_->waitIdle(300000);
        app_->openLibrary(folder);
        app_->selectScan(rollId);
        const QString opening = app_->currentScan().value("state").toString();
        bool shown = false;
        auto ic = connect(app_, &AppController::scanImageChanged, this,
                          [&](const QString& id) { shown = shown || id == rollId; });
        jobs->setTestDelayMs(4000); // the detection queued now starts 4 s late
        app_->detectScan(rollId);
        jobs->setTestDelayMs(0);
        waitFor([&] { return shown; }, 120000); // the opening's picture
        const QString during = app_->currentScan().value("state").toString();
        disconnect(ic);
        app_->waitIdle(300000);
        settle();
        const QString after = app_->currentScan().value("state").toString();
        check(
            QStringLiteral("A-L-L1 a preview that finishes during detection leaves the scan detecting until "
                           "the detection ends"),
            opening == QLatin1String("loading") && shown && during == QLatin1String("detecting") &&
                after == QLatin1String("ready"),
            QStringLiteral("while opening %1, picture shown %2, state then %3, after the detection %4")
                .arg(opening)
                .arg(shown)
                .arg(during, after));
    }

    // M12: an export that skips prints of a missing scan names them
    app_->importScans({roll2});
    app_->waitIdle(300000);
    app_->rotateScan(rollId, 1); // a whole-scan step in the history (opened read-only below)
    const bool saved = app_->saveProject();
    app_->newProject();
    const QString moved = QDir(d).filePath(QStringLiteral("roll2-moved.tif"));
    const bool renamed = QFile::rename(roll2, moved);
    app_->openLibrary(folder);
    app_->waitIdle(300000);
    settle();
    {
        const fk::ScanRecord* r2 = scanNamed(QStringLiteral("roll2.tif"));
        const int skipped = r2 ? static_cast<int>(r2->items.size()) : 0;
        int written = -1, failed = -1;
        auto ec = connect(app_, &AppController::exportFinished, this, [&](const QString&, int w, int f) {
            written = w;
            failed = f;
        });
        notes.clear();
        app_->exportImageAreas({});
        app_->waitIdle(300000);
        settle();
        disconnect(ec);
        const QString all = notes.join(QStringLiteral(" | "));
        check(QStringLiteral("U039b M12 an export names the prints it skips because their scan is missing"),
              saved && renamed && r2 && r2->missing && skipped > 0 && failed >= skipped &&
                  all.contains(QStringLiteral("roll2.tif")),
              QStringLiteral("missing %1, prints on it %2, written %3, failed %4 · %5")
                  .arg(r2 && r2->missing)
                  .arg(skipped)
                  .arg(written)
                  .arg(failed)
                  .arg(all));
    }

    // M6 (and H4): in a library another FrameKeeper has open, no edit changes the catalog or marks it unsaved
    app_->saveProject();
    app_->newProject();
    fk::LockOwner other = fk::thisLockOwner();
    other.host = "other-computer";
    other.user = "someone";
    fk::acquireLibraryLock(fk::pathFromUtf8(toStd(folder)), other);
    app_->openLibrary(folder);
    app_->waitIdle(300000);
    settle();
    const QString formatBefore = app_->settings().value("exportFormat").toString();
    // the scan's prints as they are now (independent of what re-detection did above)
    const QStringList current = idsOf(QStringLiteral("roll.tif"));
    const QString mp = current.value(0), mq = current.value(1);
    if (app_->readOnly() && itemOf(mp) && itemOf(mq)) {
        app_->selectScan(rollId);
        app_->selectItem(mp);
        app_->waitIdle(300000); // the preview opened by selecting finishes before the catalog is compared
        settle();
        const fk::ItemRecord* pi = itemOf(mp);
        const QString ev = pi && !pi->edits.empty() ? toQ(pi->edits.front().editVersionId) : QString();
        auto unchanged = [&](const QString& what, const std::function<void()>& edit) {
            const std::string before = fk::projectToJson(app_->project());
            const int scans = static_cast<int>(app_->project().scans.size());
            edit();
            app_->waitIdle(300000);
            QCoreApplication::processEvents();
            const bool same = fk::projectToJson(app_->project()) == before;
            check(QStringLiteral("U039b M6 read-only library: %1 changes nothing").arg(what),
                  same && !app_->dirty() && static_cast<int>(app_->project().scans.size()) == scans,
                  QStringLiteral("catalog unchanged %1, unsaved %2").arg(same).arg(app_->dirty()));
        };
        unchanged(QStringLiteral("excluding a print"), [&] {
            if (const fk::ItemRecord* it = itemOf(mp)) app_->setExcluded(mp, !it->excluded);
        });
        unchanged(QStringLiteral("excluding the selection"), [&] { app_->toggleExcludedSelection(); });
        unchanged(QStringLiteral("marking reviewed"), [&] {
            if (const fk::ItemRecord* it = itemOf(mp)) app_->setReviewed(mp, !it->reviewed);
        });
        unchanged(QStringLiteral("turning a print upright"), [&] { app_->rotateUpright(mp, 1); });
        unchanged(QStringLiteral("resetting to the detected boundaries"), [&] { app_->resetToDetected(mq); });
        unchanged(QStringLiteral("changing the print count"), [&] {
            if (const fk::ScanRecord* sr = scanNamed(QStringLiteral("roll.tif")))
                app_->setScanCount(rollId, !sr->autoCount, 5);
        });
        unchanged(QStringLiteral("relocating missing scans"),
                  [&] { app_->relocateMissing(QUrl::fromLocalFile(d)); });
        unchanged(QStringLiteral("undo"), [&] { app_->undo(); });
        unchanged(QStringLiteral("redo"), [&] { app_->redo(); });
        unchanged(QStringLiteral("a project setting (export format)"), [&] {
            app_->setSetting(QStringLiteral("exportFormat"), formatBefore == QLatin1String("png")
                                                                 ? QStringLiteral("tif")
                                                                 : QStringLiteral("png"));
        });
        app_->setSetting(QStringLiteral("exportFormat"), formatBefore);
        unchanged(QStringLiteral("applying a relink"), [&] {
            app_->applyRelink({QVariantMap{{"accept", true},
                                           {"ok", true},
                                           {"itemId", mp},
                                           {"editVersionId", ev},
                                           {"file", roll},
                                           {"sha256", QStringLiteral("00")},
                                           {"source", QStringLiteral("user_target")}}});
        });
        unchanged(QStringLiteral("an export (not recorded)"), [&] { app_->exportImageAreas({mp}); });
        unchanged(QStringLiteral("a per-print mask"),
                  [&] { app_->setItemMaskMode(mp, QStringLiteral("hard_edge")); });
        unchanged(QStringLiteral("a rating"), [&] { app_->setLibraryMeta(mp, {{"rating", 1}}); });
        unchanged(QStringLiteral("detecting again"), [&] { app_->detectScan(rollId); });
        unchanged(QStringLiteral("detecting all scans"), [&] { app_->detectAllScans(); });
        unchanged(QStringLiteral("putting back a removed scan"), [&] { app_->undoRemoveScan(); });
        check(QStringLiteral("U039b M6 read-only library: no undo offered, the scan list offers no removal"),
              !app_->canUndo() && !app_->canRedo() && !app_->canUndoRemoveScan(),
              QStringLiteral("undo %1, redo %2").arg(app_->canUndo()).arg(app_->canRedo()));
        // last: on code without the guard it removes the scan the other checks use
        unchanged(QStringLiteral("removing a scan"), [&] { app_->removeScan(rollId); });
    } else {
        check(QStringLiteral("U039b M6 setup: the library opens read-only while another FrameKeeper has it"),
              false, QStringLiteral("read-only %1").arg(app_->readOnly()));
    }
    app_->newProject();
    fk::releaseLibraryLock(fk::pathFromUtf8(toStd(folder)), other);
    app_->setSetting(QStringLiteral("exportFormat"), formatBefore);
    check(QStringLiteral("A-L-L13 closing the library ends the App Nap activity"), !libraryActivityHeld(),
          QStringLiteral("activity held %1").arg(libraryActivityHeld()));
    disconnect(nc);
}

} // namespace fkapp
