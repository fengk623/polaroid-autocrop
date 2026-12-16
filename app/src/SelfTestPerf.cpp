// Self-test scenario "timings" (U038b, audit-perf 2026-12-15 §4.3): measures what the user waits for in the
// app — the first picture after an import, opening a project and switching scans while it opens, the
// full-resolution view while panning, a composite preview after a mask change, and a library of N scans
// (open, a rating or selection click, the recovery snapshot). Observations only; the gates are the checks of
// runPerformance(). Results: <dir>/scenario-timings.json (PERFORMANCE-BUDGET.md §3 names the machine).
#include "AppController.hpp"
#include "ImageProvider.hpp"
#include "Jobs.hpp"
#include "SelfTest.hpp"
#include "util.hpp"

#include "fk/image_io.hpp"
#include "fk/library.hpp"
#include "fk/project.hpp"

#include <QAbstractItemModel>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <system_error>

namespace fkapp {

namespace {

bool spinUntil(const std::function<bool()>& cond, int ms) {
    QElapsedTimer t;
    t.start();
    while (!cond()) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        if (t.elapsed() > ms) return false;
    }
    return true;
}

double msSince(const QElapsedTimer& t) {
    return static_cast<double>(t.nsecsElapsed()) / 1e6;
}

/// A second name for `src` (a hard link: no copy of the pixels), or a copy where links are not possible.
bool linkOrCopy(const QString& src, const QString& dst) {
    std::error_code ec;
    std::filesystem::create_hard_link(toPath(src), toPath(dst), ec);
    return !ec || QFile::copy(src, dst);
}

QStringList filesIn(const QString& dir, const QString& pattern) {
    QStringList out;
    for (const QFileInfo& fi : QDir(dir).entryInfoList({pattern}, QDir::Files, QDir::Name))
        out << fi.absoluteFilePath();
    return out;
}

} // namespace

QString SelfTest::makeLibrary(int n, const QString& d) {
    // one small scan (a quarter of the fixture, 8-bit) imported for real, then n−1 more names of the same
    // file (hard links) with their own scan and print ids and copies of its cached thumbnails
    QDir(d).removeRecursively();
    QDir().mkpath(d + QStringLiteral("/scans"));
    fk::ImageInfo info;
    auto full = fk::readImageFile(toPath(scan_), &info);
    if (!full) return {};
    const int q = 4;
    auto small = fk::ImageBuffer::create(full->width() / q, full->height() / q, full->channels(), 8);
    if (!small) return {};
    for (int64_t y = 0; y < small->height(); ++y)
        for (int64_t x = 0; x < small->width(); ++x)
            for (int c = 0; c < full->channels(); ++c) {
                uint32_t sum = 0;
                for (int dy = 0; dy < q; ++dy)
                    for (int dx = 0; dx < q; ++dx)
                        sum += full->sample16(x * q + dx, y * q + dy, c);
                small->row(y)[x * full->channels() + c] = static_cast<uint8_t>(sum / (q * q) / 257);
            }
    const QString first = QDir(d).filePath(QStringLiteral("scans/s00000.tif"));
    {
        fk::WriteOptions o;
        o.bits = 8;
        o.dpiX = o.dpiY = info.dpiX > 0 ? info.dpiX / q : 75;
        auto sink = fk::createSink(toPath(first), o);
        if (!sink || !(*sink)->begin({small->width(), small->height()}, small->channels(), 8).ok() ||
            !(*sink)->writeRows(small->row(0), small->height(), small->rowBytes()).ok() ||
            !(*sink)->finish().ok())
            return {};
    }
    app_->newProject();
    app_->newLibrary(d, QStringLiteral("Perf%1").arg(n));
    const QString folder = app_->libraryFolder();
    app_->importScans({first});
    app_->waitIdle(600000);
    if (app_->project().scans.empty()) return {};
    const fk::ScanRecord s0 = app_->project().scans.front();
    const QString thumbs = QDir(folder).filePath(QStringLiteral("cache/thumbs"));
    std::vector<std::pair<std::string, QString>> own; // the first scan's cached files: id → rest of the name
    for (const QString& f : QDir(thumbs).entryList({QStringLiteral("*.jpg")}, QDir::Files)) {
        const int dash = static_cast<int>(f.lastIndexOf(QLatin1Char('-')));
        if (dash > 0) own.emplace_back(toStd(f.left(dash)), f.mid(dash));
    }
    for (int i = 1; i < n; ++i) {
        const QString f = QDir(d).filePath(QStringLiteral("scans/s%1.tif").arg(i, 5, 10, QLatin1Char('0')));
        if (!linkOrCopy(first, f)) return {};
        fk::ScanRecord s = s0;
        s.scanId = fk::newUuid();
        s.path = toStd(QFileInfo(f).absoluteFilePath());
        s.relPath = toStd(QFileInfo(f).fileName());
        std::vector<std::pair<std::string, std::string>> renamed{{s0.scanId, s.scanId}};
        for (auto& it : s.items) {
            const std::string id = fk::newUuid();
            renamed.emplace_back(it.itemId, id);
            it.itemId = id;
            it.library.rating = i % 6;
        }
        for (const auto& [from, to] : renamed)
            for (const auto& [id, rest] : own)
                if (id == from)
                    linkOrCopy(QDir(thumbs).filePath(toQ(from) + rest),
                               QDir(thumbs).filePath(toQ(to) + rest));
        app_->project().scans.push_back(std::move(s));
    }
    app_->saveProject();
    app_->newProject();
    return folder;
}

void SelfTest::runPerformance() {
    // U038b (audit-perf 2026-12-15 #2, #3, #5, #6, #10, R6): what the user waits for. Timing gates have wide
    // margins (CI machines differ); the measured numbers are in PERFORMANCE-BUDGET.md §3.
    const QString base = QDir(dir_).filePath(QStringLiteral("perf"));
    QDir(base).removeRecursively();
    QDir().mkpath(base);
    QMetaObject::invokeMethod(window_, "closeDialogs");
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    window_->setProperty("homeShown", false);
    auto settle = [](int ms) { spinUntil([] { return false; }, ms); };
    JobRunner* jobs = app_->jobRunner();
    auto scanIds = [&] {
        std::vector<QString> ids;
        for (const auto& s : app_->project().scans)
            ids.push_back(toQ(s.scanId));
        return ids;
    };
    auto stateOf = [&](const QString& scanId) {
        for (int r = 0; r < app_->scansObj()->property("count").toInt(); ++r) {
            auto* m = qobject_cast<QAbstractItemModel*>(app_->scansObj());
            const QModelIndex i = m->index(r, 0);
            if (m->data(i, Qt::UserRole + 1).toString() == scanId)
                return m->data(i, Qt::UserRole + 8).toString();
        }
        return QString();
    };

    // #2: the picture of an imported scan is shown while its detection runs
    {
        app_->newProject();
        settle(200);
        bool early = false, any = false;
        auto c = connect(app_, &AppController::scanImageChanged, this, [&](const QString& id) {
            if (any || id.isEmpty() || !app_->canvasScan().ready) return;
            any = true;
            early = app_->canvasScan().items.empty() && stateOf(id) == QLatin1String("detecting");
        });
        jobs->setTestDelayMs(0);
        app_->importScans({scan_});
        app_->waitIdle(600000);
        disconnect(c);
        check(QStringLiteral(
                  "U038b audit-perf #2: an imported scan's picture is shown while its prints are still "
                  "being detected (no prints, state detecting), the result follows"),
              early && app_->counts().value("prints").toInt() > 0,
              QStringLiteral("picture %1, shown while detecting %2, prints %3")
                  .arg(any)
                  .arg(early)
                  .arg(app_->counts().value("prints").toInt()));
    }
    // a detection cancelled after the picture appeared keeps the picture, and shows no prints
    {
        app_->newProject();
        settle(200);
        bool shown = false;
        auto c = connect(app_, &AppController::scanImageChanged, this, [&](const QString& id) {
            if (!id.isEmpty() && app_->canvasScan().ready && stateOf(id) == QLatin1String("detecting")) {
                shown = true;
                jobs->cancelAll();
            }
        });
        app_->importScans({scan_});
        app_->waitIdle(600000);
        disconnect(c);
        const auto cs = app_->canvasScan();
        check(
            QStringLiteral("U038b a detection cancelled after the scan's picture appeared keeps the picture "
                           "and adds no prints"),
            shown && cs.ready && cs.items.empty() && cs.state != QLatin1String("detecting"),
            QStringLiteral("shown while detecting %1, picture %2, prints %3, state %4")
                .arg(shown)
                .arg(cs.ready)
                .arg(cs.items.size())
                .arg(cs.state));
    }

    // a project of 5 scans (5 names of the fixture)
    QStringList copies;
    for (int i = 0; i < 5; ++i) {
        const QString f = QDir(base).filePath(QStringLiteral("s%1.tif").arg(i));
        if (linkOrCopy(scan_, f)) copies << f;
    }
    // #3: the detection of the scan on screen goes before the detections queued before it
    {
        app_->newProject();
        settle(200);
        jobs->setTestDelayMs(300);
        QVariantList urls;
        for (const auto& f : copies)
            urls << f;
        app_->importScans(urls);
        const std::vector<QString> ids = scanIds();
        app_->selectScan(ids.back());
        std::vector<QString> order;
        spinUntil(
            [&] {
                for (const auto& s : app_->project().scans)
                    if (!s.detectedAt.empty() &&
                        std::find(order.begin(), order.end(), toQ(s.scanId)) == order.end())
                        order.push_back(toQ(s.scanId));
                return order.size() == ids.size() || !jobs->busy();
            },
            600000);
        app_->waitIdle(600000);
        jobs->setTestDelayMs(0);
        const auto at = [&](const QString& id) {
            return static_cast<int>(std::find(order.begin(), order.end(), id) - order.begin());
        };
        check(QStringLiteral("U038b audit-perf #3: the detection of the scan on screen goes before the "
                             "detections queued earlier"),
              ids.size() == 5 && order.size() == 5 && at(ids[4]) <= 1,
              QStringLiteral("the scan on screen was detected as number %1 of %2")
                  .arg(at(ids.back()) + 1)
                  .arg(order.size()));
    }
    const QString proj = QDir(base).filePath(QStringLiteral("perf.fkproj"));
    app_->saveProjectAs(QUrl::fromLocalFile(proj));
    // #3: switching through scans not in memory: only the scan shown last is read
    {
        const std::vector<QString> ids = scanIds();
        app_->selectScan(ids[0]);
        app_->waitIdle(600000);
        app_->onMemoryPressure(); // every proxy but the one on screen is dropped (thumbnails stay)
        jobs->setTestDelayMs(400);
        std::vector<int> opened;
        for (size_t i = 1; i < ids.size(); ++i) {
            const int before = jobs->lastJobId();
            app_->selectScan(ids[i]);
            if (jobs->lastJobId() != before) opened.push_back(jobs->lastJobId());
            settle(50);
        }
        app_->waitIdle(600000);
        jobs->setTestDelayMs(0);
        QStringList states;
        for (int id : opened)
            states << jobs->finalState(id);
        const bool lastShown = app_->currentScanId() == ids.back() && app_->canvasScan().ready;
        bool superseded = opened.size() == ids.size() - 1;
        for (size_t i = 0; i + 1 < opened.size(); ++i)
            superseded = superseded && states[static_cast<int>(i)] == QLatin1String("cancelled");
        check(
            QStringLiteral("U038b audit-perf #3: clicking quickly through scans that are not in memory stops "
                           "the openings left behind; only the scan shown last is read"),
            superseded && !states.isEmpty() && states.last() == QLatin1String("succeeded") && lastShown,
            states.join(QLatin1Char(' ')));
    }
    // #3: opening a project queues no full opening of every scan; a click goes before the others
    {
        app_->newProject();
        settle(200);
        jobs->setTestDelayMs(300);
        app_->openProject(QUrl::fromLocalFile(proj));
        const std::vector<QString> ids = scanIds();
        app_->selectScan(ids.back());
        // the order in which the scans' pictures are read (each opening announces its scan)
        std::vector<QString> order;
        auto c = connect(app_, &AppController::scanImageChanged, this, [&](const QString& id) {
            if (!id.isEmpty() && std::find(order.begin(), order.end(), id) == order.end() &&
                !app_->thumbnail(QStringLiteral("scan/") + id).isNull())
                order.push_back(id);
        });
        spinUntil([&] { return std::find(order.begin(), order.end(), ids.back()) != order.end(); }, 600000);
        app_->waitIdle(600000);
        disconnect(c);
        jobs->setTestDelayMs(0);
        const int at = static_cast<int>(std::find(order.begin(), order.end(), ids.back()) - order.begin());
        check(QStringLiteral("U038b audit-perf #3: a scan clicked while a project opens is read before the "
                             "other scans (at most the one already being read goes first)"),
              at <= 1 && app_->currentScanId() == ids.back() && app_->canvasScan().ready,
              QStringLiteral("the clicked scan was read as number %1 of %2").arg(at + 1).arg(order.size()));
    }
    // #3 / R4: the full-resolution view cancels the request a newer view supersedes
    if (QObject* canvas = findCanvas()) {
        app_->waitIdle(600000);
        QMetaObject::invokeMethod(canvas, "zoomTo", Q_ARG(double, 100.0));
        spinUntil([&] { return canvas->property("badge").toString() == QLatin1String("Full"); }, 120000);
        app_->waitIdle(600000);
        jobs->setTestDelayMs(400);
        std::vector<int> requests;
        const double pos[3][2] = {{0.3, 0.3}, {0.7, 0.4}, {0.5, 0.6}};
        for (const auto& p : pos) {
            const int before = jobs->lastJobId();
            QMetaObject::invokeMethod(canvas, "centerOnRelative", Q_ARG(double, p[0]), Q_ARG(double, p[1]));
            spinUntil([&] { return jobs->lastJobId() != before; }, 2000); // the view's 150 ms debounce
            if (jobs->lastJobId() != before) requests.push_back(jobs->lastJobId());
        }
        app_->waitIdle(600000);
        jobs->setTestDelayMs(0);
        const bool full =
            spinUntil([&] { return canvas->property("badge").toString() == QLatin1String("Full"); }, 60000);
        QStringList states;
        for (int id : requests)
            states << jobs->finalState(id);
        check(QStringLiteral("U038b audit-perf #3: a full-resolution request superseded by a newer view is "
                             "cancelled; the newest view is shown"),
              states.size() == 3 && states[0] == QLatin1String("cancelled") &&
                  states[1] == QLatin1String("cancelled") && states[2] == QLatin1String("succeeded") && full,
              states.join(QLatin1Char(' ')));
        QMetaObject::invokeMethod(canvas, "fit");
        settle(200);
    }

    // R6: a whole-file fingerprint that fails at import is an error the user sees, never an empty fingerprint
#ifdef FK_U038B
    {
        app_->newProject();
        settle(200);
        QStringList errors;
        auto c = connect(app_, &AppController::notification, this, [&](const QString& t, const QString& k) {
            if (k == QLatin1String("error")) errors << t;
        });
        app_->setTestFingerprintFailure(true);
        app_->importScans({copies.value(0)});
        app_->waitIdle(600000);
        app_->setTestFingerprintFailure(false);
        disconnect(c);
        const fk::ScanRecord* s = app_->project().scans.empty() ? nullptr : &app_->project().scans.front();
        check(QStringLiteral("U038b audit R6: a whole-file fingerprint that fails at import is shown as an "
                             "error; no prints and no empty fingerprint are stored"),
              s && s->items.empty() && s->detectedAt.empty() && s->fingerprint.quickSha256.empty() &&
                  stateOf(toQ(s->scanId)) == QLatin1String("error") && !errors.isEmpty(),
              errors.join(QStringLiteral(" | ")));
    }
#else
    check(
        QStringLiteral("U038b audit R6: a whole-file fingerprint that fails at import is shown as an error; "
                       "no prints and no empty fingerprint are stored"),
        false, QStringLiteral("not available in this build"));
#endif

    // #6: a mask change composites again from the inputs kept for the print — the same pixels as a full read
    {
        app_->newProject();
        settle(200);
        app_->importScans({copies.value(1)});
        app_->waitIdle(600000);
        const fk::ScanRecord* s = app_->project().scans.empty() ? nullptr : &app_->project().scans.front();
        QString itemId = s && !s->items.empty() ? toQ(s->items.front().itemId) : QString();
        const QString exportDir = QDir(base).filePath(QStringLiteral("export"));
        app_->setSetting(QStringLiteral("exportFolder"), exportDir);
        app_->exportImageAreas({itemId});
        app_->waitIdle(600000);
        QVariantList rows;
        auto c = connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
        QVariantList edits;
        for (const auto& e : filesIn(exportDir, QStringLiteral("*_EDIT_v001.tif")))
            edits << e;
        app_->relinkFiles(edits);
        app_->waitIdle(600000);
        disconnect(c);
        app_->applyRelink(rows);
        QMetaObject::invokeMethod(window_, "closeDialogs");
        int ready = 0;
        auto rc = connect(app_, &AppController::compositePreviewReady, this, [&](const QString& id) {
            if (id == itemId) ++ready;
        });
        app_->selectItem(itemId);
        app_->requestCompositePreview(itemId);
        app_->waitIdle(600000);
        app_->setItemMaskMode(itemId, QStringLiteral("feather"));
        app_->setItemMaskWidth(itemId, 0.3);
        QElapsedTimer t;
        t.start();
        app_->requestCompositePreview(itemId);
        app_->waitIdle(600000);
        const double cachedMs = msSince(t);
        const QImage cached = app_->compositePreview(toStd(itemId));
#ifdef FK_U038B
        const int reuses = app_->compositeInputReuses();
#else
        const int reuses = 0;
#endif
        app_->onMemoryPressure(); // drops the kept inputs and the preview: read in full again
        t.restart();
        app_->requestCompositePreview(itemId);
        app_->waitIdle(600000);
        const double fullMs = msSince(t);
        const QImage again = app_->compositePreview(toStd(itemId));
        disconnect(rc);
        check(
            QStringLiteral("U038b audit-perf #6: after a mask change the composite preview is made from the "
                           "inputs kept for the print, pixel for pixel the same as a full read"),
            !cached.isNull() && cached == again && reuses >= 1 && ready >= 3,
            QStringLiteral("kept inputs used %1×, %2 ms vs %3 ms read in full, same pixels %4")
                .arg(reuses)
                .arg(cachedMs, 0, 'f', 0)
                .arg(fullMs, 0, 'f', 0)
                .arg(!cached.isNull() && cached == again));
        compositeBlendCheck(itemId, QStringLiteral("this run's scan"), 0.3); // U038e
    }

    // #5: a library opens without reading its thumbnails on the UI thread; a click updates one cell
    {
        const QString folder = makeLibrary(40, QDir(base).filePath(QStringLiteral("lib")));
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
        settle(200);
        const bool opened = !folder.isEmpty() && app_->openLibrary(folder);
        const double thumbMB = app_->memoryReport().value("thumbMB").toDouble();
        app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
        settle(1500);
        app_->waitIdle(600000);
#ifdef FK_U038B
        const int loaderDecodes = app_->diskThumbs().decodes() - app_->diskThumbs().decodesOnUiThread();
#else
        const int loaderDecodes = 0;
#endif
        check(QStringLiteral("U038b audit-perf #5: opening a library of 40 scans holds none of its cached "
                             "thumbnails in memory; the grid reads them on the image loader thread"),
              opened && thumbMB == 0 && loaderDecodes > 0,
              QStringLiteral("thumbnails held at open %1 MB, read on the loader thread %2")
                  .arg(thumbMB)
                  .arg(loaderDecodes));
        auto* grid = qobject_cast<QAbstractItemModel*>(app_->libraryGridObj());
        int announced = 0;
        auto dc = grid ? connect(grid, &QAbstractItemModel::dataChanged, this,
                                 [&](const QModelIndex& a, const QModelIndex& b) {
                                     announced += b.row() - a.row() + 1;
                                 })
                       : QMetaObject::Connection();
        const QString id = grid ? grid->data(grid->index(3, 0), Qt::UserRole + 1).toString() : QString();
        QElapsedTimer t;
        t.start();
        app_->setLibraryMeta(id, {{"rating", (app_->libraryMeta(id).value("rating").toInt() + 1) % 6}});
        const double clickMs = msSince(t);
        disconnect(dc);
        check(
            QStringLiteral("U038b audit-perf #5: a rating click announces only the changed cell of the grid"),
            grid && grid->rowCount() > 10 && announced >= 1 && announced <= 2,
            QStringLiteral("%1 of %2 cells announced, %3 ms")
                .arg(announced)
                .arg(grid ? grid->rowCount() : 0)
                .arg(clickMs, 0, 'f', 1));
        // #10: the snapshot a few seconds after a change is written on the io lane; a discard stops it
#ifdef FK_U038B
        const QString file = app_->currentRecoveryFile();
        QFile::remove(file);
        app_->writeRecoveryInBackground();
        app_->waitIdle(600000);
        QFile f(file);
        const bool written = f.open(QIODevice::ReadOnly);
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        f.close();
        auto back = fk::projectFromJson(QJsonDocument(o.value("project").toObject()).toJson().toStdString());
        const bool same = back && back->scans.size() == app_->project().scans.size() &&
                          fk::projectToJson(*back) == fk::projectToJson(app_->project());
        app_->writeRecoveryInBackground();
        app_->discardCurrentRecovery(); // saved or discarded meanwhile: the write in flight is not kept
        app_->waitIdle(600000);
        check(
            QStringLiteral("U038b audit-perf #10: the recovery snapshot is written on the io lane and holds "
                           "the project; a discard stops a write in flight"),
            written && o.value("schema").toString() == QLatin1String("fk.recovery/1") && same &&
                !QFileInfo::exists(file),
            QStringLiteral("written %1, same project %2, after discard %3")
                .arg(written)
                .arg(same)
                .arg(QFileInfo::exists(file)));
#else
        check(
            QStringLiteral("U038b audit-perf #10: the recovery snapshot is written on the io lane and holds "
                           "the project; a discard stops a write in flight"),
            false, QStringLiteral("not available in this build"));
#endif
        app_->discardCurrentRecovery();
        app_->newProject();
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
        settle(200);
    }

    runEditThumbs(base, 10); // ST-INT-10: 60 switches; the old sampler failed every such run (3–6 samples)
}

void SelfTest::runEditThumbs(const QString& base, int passes) {
    // U038d (audit-perf #5, left open by U038b): the edit workspace's filmstrip and scan list read their
    // thumbnails (cache decode, scaling) on QML's image loader thread, and a scan switch keeps every
    // thumbnail already shown on screen until its new picture is ready
    auto settle = [](int ms) { spinUntil([] { return false; }, ms); };
    QQmlEngine* engine = qmlEngine(window_);
    auto* provider =
        engine ? dynamic_cast<ThumbProvider*>(engine->imageProvider(QStringLiteral("fk"))) : nullptr;
    const QString folder = makeLibrary(6, QDir(base).filePath(QStringLiteral("libedit")));
    // a thumbnail cell is empty when its Image is on screen and draws nothing: not Ready, and not keeping its
    // last picture while the next one loads (retainWhileLoading keeps the picture of the last Ready state).
    // ST-INT-10 (U059): "on screen" is what the scene graph draws. A filmstrip cell that the ListView is
    // still creating in the background (QQmlIncubator, for its cache buffer) already sits in the item tree,
    // visible, but the view culls it until it is complete: its Image has a source and status Null (Image
    // loads in componentComplete), no size yet and no place in the strip. The old sampler counted that as an
    // empty cell (1 sample in ~300, whenever a sample fell between two incubation steps); it is counted apart
    // now.
    QHash<QQuickItem*, bool> everReady;
    QSet<QString> shownKeys, emptyKeys;
    int samples = 0, empties = 0, notDrawn = 0;
    auto thumbs = [&] {
        QList<QQuickItem*> out;
        findItemIf([&](QQuickItem* i) {
            if (i->objectName() == QLatin1String("filmstripThumb") ||
                i->objectName() == QLatin1String("scanListThumb"))
                out << i;
            return false;
        });
        return out;
    };
    // the part of the item inside the window and inside every clipping ancestor (the lists clip)
    auto onScreen = [&](QQuickItem* img) {
        if (!img->isVisible() || img->width() <= 0 || img->height() <= 0) return false;
        QRectF r = img->mapRectToScene(QRectF(0, 0, img->width(), img->height())) &
                   QRectF(0, 0, window_->width(), window_->height());
        for (QQuickItem* p = img->parentItem(); p && !r.isEmpty(); p = p->parentItem())
            if (p->clip()) r &= p->mapRectToScene(p->boundingRect());
        return !r.isEmpty();
    };
    auto sample = [&] {
        ++samples;
        for (QQuickItem* img : thumbs()) {
            const QString key = img->property("source").toUrl().toString(QUrl::RemoveQuery);
            if (key.isEmpty() || !img->isVisible()) continue;
            const int status = img->property("status").toInt(); // Image: Null 0, Ready 1, Loading 2, Error 3
            if (status == 1) everReady[img] = true;
            const bool picture =
                status == 1 ||
                (status == 2 && img->property("retainWhileLoading").toBool() && everReady.value(img));
            if (picture) {
                shownKeys.insert(key);
            } else if (shownKeys.contains(key)) {
                if (status == 0 || !onScreen(img)) { // a cell still being created, or off screen: not drawn
                    ++notDrawn;
                    continue;
                }
                ++empties;
                emptyKeys.insert(key.section(QLatin1Char('/'), -2));
                if (qEnvironmentVariableIsSet("FK_THUMB_DEBUG"))
                    qInfo().noquote() << "U059 empty" << samples << img->objectName()
                                      << img->property("source").toUrl().toString() << "status" << status
                                      << img->mapRectToScene(QRectF(0, 0, img->width(), img->height()));
            }
        }
    };
    const int uiReq0 = provider ? provider->thumbRequestsOnUiThread() : 0;
    const int req0 = provider ? provider->thumbRequests() : 0;
    const int uiDec0 = app_->diskThumbs().decodesOnUiThread();
    auto frames = connect(window_, &QQuickWindow::afterAnimating, this, [&] { sample(); });
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    window_->setProperty("homeShown", false);
    settle(200);
    const bool opened = !folder.isEmpty() && app_->openLibrary(folder);
    settle(500);
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    settle(500);
    std::vector<QString> ids;
    for (const auto& s : app_->project().scans)
        ids.push_back(toQ(s.scanId));
    int switched = 0;
    // the first pass opens each scan, the later ones find them in memory; every other later pass jumps from
    // one end of the strip to the other (first, last, second, …), so cells are created in view at once
    for (int pass = 0; pass < passes; ++pass)
        for (size_t k = 0; k < ids.size(); ++k) {
            const size_t j = pass % 2 == 0 ? k : (k % 2 == 0 ? k / 2 : ids.size() - 1 - k / 2);
            const QString& id = ids[j];
            app_->selectScan(id);
            if (spinUntil(
                    [&] {
                        sample();
                        return app_->currentScanId() == id && app_->canvasScan().ready;
                    },
                    120000))
                ++switched;
            settle(250);
        }
    app_->waitIdle(600000);
    settle(300);
    disconnect(frames);
    int readyAtEnd = 0;
    for (QQuickItem* img : thumbs())
        if (img->isVisible() && img->property("status").toInt() == 1) ++readyAtEnd;
    const int uiReq = provider ? provider->thumbRequestsOnUiThread() - uiReq0 : -1;
    const int loaderReq = provider ? provider->thumbRequests() - req0 - uiReq : 0;
    const int uiDec = app_->diskThumbs().decodesOnUiThread() - uiDec0;
    check(QStringLiteral("U038d audit-perf #5: opening a library of 6 scans and stepping through them in the "
                         "edit workspace reads no thumbnail on the UI thread (filmstrip, scan list)"),
          provider && opened && switched == passes * static_cast<int>(ids.size()) && uiReq == 0 &&
              uiDec == 0 && loaderReq > 0,
          QStringLiteral("%1 of %2 switches shown; requests on the UI thread %3 (cache decodes %4), on the "
                         "loader thread %5")
              .arg(switched)
              .arg(passes * static_cast<int>(ids.size()))
              .arg(uiReq)
              .arg(uiDec)
              .arg(loaderReq));
    QStringList some = QStringList(emptyKeys.begin(), emptyKeys.end()).mid(0, 4);
    check(
        QStringLiteral("U038d a scan switch never shows an empty thumbnail cell for a print or scan whose "
                       "thumbnail was already shown (filmstrip, scan list)"),
        opened && samples > 0 && shownKeys.size() >= static_cast<int>(ids.size()) && empties == 0 &&
            readyAtEnd > 0,
        QStringLiteral("%1 switches, %2 samples, %3 thumbnails shown, %4 empty samples (%5), %6 drawn at the "
                       "end; %7 samples of a cell not drawn yet (being created, or off screen)")
            .arg(switched)
            .arg(samples)
            .arg(shownKeys.size())
            .arg(empties)
            .arg(some.join(QStringLiteral(", ")))
            .arg(readyAtEnd)
            .arg(notDrawn));
    app_->newProject();
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    settle(200);
}

int SelfTest::scenarioTimings() {
    const QString base = QDir(dir_).filePath(QStringLiteral("timings"));
    QDir(base).removeRecursively();
    QDir().mkpath(base);
    QObject* canvas = findCanvas();
    auto settle = [](int ms) { spinUntil([] { return false; }, ms); };
    auto shown = [&](const QString& scanId) {
        return app_->currentScanId() == scanId && app_->canvasScan().ready;
    };

    // ---- 1. import → first picture → detection done (audit #2) ----
    {
        app_->newProject();
        settle(300);
        QElapsedTimer t;
        double firstImage = -1;
        auto c = connect(app_, &AppController::scanImageChanged, this, [&](const QString&) {
            if (firstImage < 0 && app_->canvasScan().ready) firstImage = msSince(t);
        });
        t.start();
        app_->importScans({scan_});
        const double queued = msSince(t);
        app_->waitIdle(1800000);
        const double detected = msSince(t);
        disconnect(c);
        observe(QStringLiteral("import"), QJsonObject{{"importCallMs", queued},
                                                      {"firstImageMs", firstImage},
                                                      {"detectedMs", detected},
                                                      {"prints", app_->counts().value("prints").toInt()}});
    }

    // ---- 2. a project of K scans: open, switch while it opens, switch through scans not in memory ----
    const int k = std::max(2, qEnvironmentVariableIntValue("FK_BENCH_PROJECT_SCANS") > 0
                                  ? qEnvironmentVariableIntValue("FK_BENCH_PROJECT_SCANS")
                                  : 6);
    QStringList copies;
    for (int i = 0; i < k; ++i) {
        const QString f = QDir(base).filePath(QStringLiteral("p%1.tif").arg(i, 2, 10, QLatin1Char('0')));
        if (linkOrCopy(scan_, f)) copies << f;
    }
    const QString proj = QDir(base).filePath(QStringLiteral("timings.fkproj"));
    {
        app_->newProject();
        QVariantList urls;
        for (const auto& f : copies)
            urls << f;
        app_->importScans(urls);
        app_->waitIdle(3600000);
        app_->saveProjectAs(QUrl::fromLocalFile(proj));
        std::vector<QString> ids;
        for (const auto& s : app_->project().scans)
            ids.push_back(toQ(s.scanId));
        app_->newProject();
        settle(300);

        int decodes0 = app_->previewDecodes();
        QElapsedTimer t;
        t.start();
        app_->openProject(QUrl::fromLocalFile(proj));
        const double openCall = msSince(t);
        const QString first = app_->currentScanId();
        spinUntil([&] { return shown(first); }, 600000);
        const double firstShown = msSince(t);
        // the user clicks through the scans while the project opens (one click every 100 ms)
        for (size_t i = 1; i < ids.size(); ++i) {
            app_->selectScan(ids[i]);
            settle(100);
        }
        spinUntil([&] { return shown(ids.back()); }, 600000);
        const double lastShown = msSince(t);
        app_->waitIdle(1800000);
        const double idle = msSince(t);
        observe(QStringLiteral("project-open"), QJsonObject{{"scans", static_cast<int>(ids.size())},
                                                            {"openCallMs", openCall},
                                                            {"firstShownMs", firstShown},
                                                            {"lastOfQuickClicksShownMs", lastShown},
                                                            {"idleMs", idle},
                                                            {"decodes", app_->previewDecodes() - decodes0}});

        // every proxy but the one on screen (the first scan) dropped, as on a full cache; then quick clicks
        // through the others, one every 100 ms
        app_->selectScan(ids[0]);
        app_->waitIdle(600000);
        app_->onMemoryPressure();
        settle(200);
        decodes0 = app_->previewDecodes();
        t.restart();
        const size_t n = std::min<size_t>(ids.size(), 6);
        for (size_t i = 1; i + 1 < n; ++i) {
            app_->selectScan(ids[i]);
            settle(100);
        }
        app_->selectScan(ids[n - 1]);
        const double clicks = msSince(t);
        spinUntil([&] { return shown(ids[n - 1]); }, 600000);
        const double lastSwitch = msSince(t);
        app_->waitIdle(1800000);
        observe(QStringLiteral("switch-uncached"),
                QJsonObject{{"clicks", static_cast<int>(n) - 1},
                            {"clickSpanMs", clicks},
                            {"lastShownMs", lastSwitch},
                            {"idleMs", msSince(t)},
                            {"decodes", app_->previewDecodes() - decodes0}});
    }

    // ---- 3. full-resolution view: 5 pans, one every 200 ms (audit #3.4) ----
    if (canvas) {
        app_->waitIdle(600000);
        QMetaObject::invokeMethod(canvas, "zoomTo", Q_ARG(double, 100.0));
        spinUntil([&] { return canvas->property("badge").toString() == QLatin1String("Full"); }, 120000);
        app_->waitIdle(600000);
        QElapsedTimer t;
        t.start();
        const double pos[5][2] = {{0.2, 0.2}, {0.8, 0.3}, {0.3, 0.8}, {0.7, 0.7}, {0.5, 0.5}};
        for (const auto& p : pos) {
            QMetaObject::invokeMethod(canvas, "centerOnRelative", Q_ARG(double, p[0]), Q_ARG(double, p[1]));
            settle(200);
        }
        const double pans = msSince(t);
        const bool full =
            spinUntil([&] { return canvas->property("badge").toString() == QLatin1String("Full"); }, 600000);
        const double settled = msSince(t);
        app_->waitIdle(600000);
        observe(QStringLiteral("full-view-pan"), QJsonObject{{"pans", 5},
                                                             {"panSpanMs", pans},
                                                             {"fullAfterLastPanMs", settled - pans},
                                                             {"full", full},
                                                             {"idleMs", msSince(t)}});
        QMetaObject::invokeMethod(canvas, "fit");
        settle(300);
    }

    // ---- 4. composite preview: first, then after a mask change (audit #6) ----
    {
        const fk::ScanRecord* s = nullptr;
        for (const auto& sc : app_->project().scans)
            if (toQ(sc.scanId) == app_->currentScanId()) s = &sc;
        if (s && !s->items.empty()) {
            const QString itemId = toQ(s->items.front().itemId);
            const QString exportDir = QDir(base).filePath(QStringLiteral("export"));
            app_->setSetting(QStringLiteral("exportFolder"), exportDir);
            app_->setSetting(QStringLiteral("exportFormat"), QStringLiteral("tif"));
            app_->exportImageAreas({itemId});
            app_->waitIdle(1800000);
            QVariantList rows;
            auto c =
                connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
            QVariantList edits;
            for (const auto& e : filesIn(exportDir, QStringLiteral("*_EDIT_v001.tif")))
                edits << e;
            app_->relinkFiles(edits);
            app_->waitIdle(1800000);
            disconnect(c);
            app_->applyRelink(rows);
            QMetaObject::invokeMethod(window_, "closeDialogs");
            int ready = 0;
            auto rc = connect(app_, &AppController::compositePreviewReady, this, [&](const QString& id) {
                if (id == itemId) ++ready;
            });
            QElapsedTimer t;
            t.start();
            app_->selectItem(itemId);
            app_->requestCompositePreview(itemId);
            spinUntil([&] { return ready >= 1; }, 1800000);
            const double firstMs = msSince(t);
            app_->waitIdle(600000);
            QJsonArray maskMs, blendMs;
            const double widths[3] = {0.3, 0.6, 0.15};
            for (const double w : widths) {
                const int before = ready;
                t.restart();
                app_->setItemMaskMode(itemId, QStringLiteral("feather"));
                app_->setItemMaskWidth(itemId, w);
                app_->requestCompositePreview(itemId);
                spinUntil([&] { return ready > before; }, 1800000);
                maskMs.append(msSince(t));
                app_->waitIdle(600000);
#ifdef FK_U038E
                blendMs.append(app_->lastCompositeSeconds() * 1000.0);
#endif
            }
            disconnect(rc);
            QJsonObject o{{"firstMs", firstMs}, {"afterMaskChangeMs", maskMs}, {"ready", ready}};
#ifdef FK_U038E
            o["blendMs"] = blendMs;
            // the same mask change with everything read and resampled again (as before U038e)
            const CompositeBlend cb = compositeBlendCheck(itemId, QStringLiteral("the 400 dpi print"), 0.3);
            o["checkBlendMs"] = cb.blendMs;
            o["checkFullCompositeMs"] = cb.fullMs;
            o["checkFullRequestMs"] = cb.fullRequestMs;
            o["checkBlendRequestMs"] = cb.blendRequestMs;
            o["checkIdentical"] = cb.identical;
            o["previewSize"] = QStringLiteral("%1x%2").arg(cb.size.width()).arg(cb.size.height());
#endif
            observe(QStringLiteral("composite-preview"), o);
        }
    }

    // ---- 5. a library of N scans (audit #5, #10) ----
    QStringList sizes =
        qEnvironmentVariable("FK_BENCH_LIBRARY", QStringLiteral("300")).split(QLatin1Char(','));
    for (const QString& sz : sizes) {
        const int n = sz.toInt();
        if (n < 2) continue;
        const QString folder = makeLibrary(n, QDir(base).filePath(QStringLiteral("lib%1").arg(n)));
        if (folder.isEmpty()) break;
        app_->newProject();
        window_->setProperty("homeShown", false);
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
        settle(300);
        const QVariantMap m0 = app_->memoryReport();
        QElapsedTimer t;
        t.start();
        const bool opened = app_->openLibrary(folder);
        const double openMs = msSince(t);
        app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
        settle(1500); // the grid's first screen of thumbnails
        app_->waitIdle(600000);
        const QVariantMap m1 = app_->memoryReport();
        // a rating click on 20 prints, and a selection click on 20 prints
        std::vector<QString> prints;
        for (const auto& sc : app_->project().scans)
            for (const auto& it : sc.items)
                if (prints.size() < 20) prints.push_back(toQ(it.itemId));
        double rateMs = 0, selectMs = 0, rateMax = 0;
        for (size_t i = 0; i < prints.size(); ++i) {
            t.restart();
            app_->setLibraryMeta(prints[i], {{"rating", static_cast<int>((i + 3) % 6)}});
            const double ms = msSince(t);
            rateMs += ms;
            rateMax = std::max(rateMax, ms);
            QCoreApplication::processEvents();
        }
        for (const auto& id : prints) {
            t.restart();
            app_->librarySelect(id);
            selectMs += msSince(t);
            QCoreApplication::processEvents();
        }
        app_->waitIdle(600000);
        t.restart();
        app_->writeRecovery();
        const double recoveryMs = msSince(t);
        app_->waitIdle(600000);
        QJsonObject o{{"opened", opened},
                      {"scans", static_cast<int>(app_->project().scans.size())},
                      {"openMs", openMs},
                      {"ratingClickMs", prints.empty() ? 0.0 : rateMs / prints.size()},
                      {"ratingClickMaxMs", rateMax},
                      {"selectClickMs", prints.empty() ? 0.0 : selectMs / prints.size()},
                      {"recoveryWriteSyncUiMs", recoveryMs},
                      {"thumbMBAfterOpen", m1.value("thumbMB").toDouble()},
                      {"mallocInUseMBBefore", m0.value("mallocInUseMB").toDouble()},
                      {"mallocInUseMBAfter", m1.value("mallocInUseMB").toDouble()},
                      {"previewDecodes", app_->previewDecodes()}};
#ifdef FK_U038B
        if (!prints.empty()) app_->setLibraryMeta(prints.front(), {{"rating", 5}});
        t.restart();
        app_->writeRecoveryInBackground(); // what the timer does
        o["recoveryWriteTimerUiMs"] = msSince(t);
        app_->waitIdle(600000);
        o["recoveryWriteTimerTotalMs"] = msSince(t);
        o["diskThumbDecodes"] = app_->diskThumbs().decodes();
        o["diskThumbDecodesOnUiThread"] = app_->diskThumbs().decodesOnUiThread();
#endif
        // U038d: thumbnail requests to the image provider since the app started, and those on the UI thread
        if (QQmlEngine* e = qmlEngine(window_))
            if (auto* p = dynamic_cast<ThumbProvider*>(e->imageProvider(QStringLiteral("fk")))) {
                o["thumbRequests"] = p->thumbRequests();
                o["thumbRequestsOnUiThread"] = p->thumbRequestsOnUiThread();
            }
        int nPrints = 0;
        for (const auto& sc : app_->project().scans)
            nPrints += static_cast<int>(sc.items.size());
        o["prints"] = nPrints;
        observe(QStringLiteral("library-%1").arg(n), o);
        app_->discardCurrentRecovery();
        app_->newProject();
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
        settle(300);
    }
    return allOk_ ? 0 : 1;
}

SelfTest::CompositeBlend SelfTest::compositeBlendCheck(const QString& itemId, const QString& what,
                                                       double budgetS) {
    // U038e (audit-perf #6): a mask change re-blends from the samples kept for the print — the same pixels as
    // everything read and resampled again (fk::compositeToBuffer, the path before U038e), within the budget
    CompositeBlend r;
#ifdef FK_U038E
    int ready = 0;
    auto rc = connect(app_, &AppController::compositePreviewReady, this, [&](const QString& id) {
        if (id == itemId) ++ready;
    });
    auto once = [&](double width, bool full, double& requestMs) {
        const int before = ready;
        app_->setTestFullCompositePreview(full);
        app_->setItemMaskMode(itemId, QStringLiteral("feather"));
        app_->setItemMaskWidth(itemId, width);
        QElapsedTimer t;
        t.start();
        app_->requestCompositePreview(itemId);
        spinUntil([&] { return ready > before; }, 600000);
        requestMs = msSince(t);
        app_->waitIdle(600000);
        app_->setTestFullCompositePreview(false);
        return app_->lastCompositeSeconds();
    };
    double ignored = 0;
    once(0.2, false, ignored); // the samples are kept for the print
    const double blendS = once(0.45, false, r.blendRequestMs);
    const QImage blended = app_->compositePreview(toStd(itemId));
    const double fullS = once(0.2, true, ignored); // another mask first: the next preview is not the same
    (void)fullS;
    r.fullMs = once(0.45, true, r.fullRequestMs) * 1000.0;
    const QImage full = app_->compositePreview(toStd(itemId));
    disconnect(rc);
    r.blendMs = blendS * 1000.0;
    r.size = blended.size();
    r.identical = !blended.isNull() && blended == full;
    check(
        QStringLiteral(
            "U038e audit-perf #6: a mask change on %1 re-blends in under %2 s, pixel for pixel the "
            "same as everything read and resampled again")
            .arg(what)
            .arg(budgetS),
        r.identical && blendS < budgetS,
        QStringLiteral("%1×%2 preview: blend %3 ms (request %4 ms) vs full composite %5 ms (request %6 ms), "
                       "same pixels %7")
            .arg(r.size.width())
            .arg(r.size.height())
            .arg(r.blendMs, 0, 'f', 1)
            .arg(r.blendRequestMs, 0, 'f', 0)
            .arg(r.fullMs, 0, 'f', 1)
            .arg(r.fullRequestMs, 0, 'f', 0)
            .arg(r.identical));
#else
    (void)itemId;
    (void)what;
    (void)budgetS;
    check(QStringLiteral("U038e audit-perf #6: a mask change re-blends"), false,
          QStringLiteral("not available in this build"));
#endif
    return r;
}

} // namespace fkapp
