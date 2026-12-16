// Self-test scenario "largescan" (U044, F17): what a very large scan (1200 dpi A4, 16-bit RGB, ≈ 1 GB) costs
// in time and memory at each step the user takes — import + detection, the canvas at fit and at 100 %,
// switching prints, export of every image area, cancelling an export and a detection midway, composite
// preview and final export with a relinked graded file, and a project of three such scans opened in turn.
// Observations go to <dir>/scenario-largescan.json (PERFORMANCE-BUDGET.md §3.5 names the machine); the checks
// are the defects that would matter at this size (a cancel that does not stop promptly, temporary files left,
// memory not released). Peak RSS per stage: Linux resets the process high-water mark (/proc/self/clear_refs)
// before each stage; other systems report the run's peak so far.
#include "AppController.hpp"
#include "Jobs.hpp"
#include "SelfTest.hpp"
#include "util.hpp"

#include "fk/project.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QQuickItem>
#include <QQuickWindow>
#include <QUrl>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <system_error>

namespace fkapp {

namespace {

bool spinFor(const std::function<bool()>& cond, int ms) {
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

/// Starts a new peak-RSS window (Linux: resets VmHWM of this process).
void resetPeak() {
#if defined(Q_OS_LINUX)
    QFile f(QStringLiteral("/proc/self/clear_refs"));
    if (f.open(QIODevice::WriteOnly)) f.write("5");
#endif
}

QStringList matching(const QString& dir, const QString& pattern) {
    QStringList out;
    for (const QFileInfo& fi : QDir(dir).entryInfoList({pattern}, QDir::Files, QDir::Name))
        out << fi.absoluteFilePath();
    return out;
}

bool linkOrCopyFile(const QString& src, const QString& dst) {
    std::error_code ec;
    std::filesystem::create_hard_link(toPath(src), toPath(dst), ec);
    return !ec || QFile::copy(src, dst);
}

} // namespace

int SelfTest::scenarioLargeScan() {
    const QString base = QDir(dir_).filePath(QStringLiteral("largescan"));
    QDir(base).removeRecursively();
    QDir().mkpath(base);
    const QString exportDir = QDir(base).filePath(QStringLiteral("export"));
    QDir().mkpath(exportDir);
    const QVariantMap saved = app_->settings();
    for (const auto& [k, v] : std::vector<std::pair<QString, QVariant>>{{"exportFolder", exportDir},
                                                                        {"exportFormat", "tif"},
                                                                        {"geometryMode", "crop"},
                                                                        {"applyUpright", false}})
        app_->setSetting(k, v);
    QObject* canvas = findCanvas();
    JobRunner* jobs = app_->jobRunner();
    auto rep = [&] { return app_->memoryReport(); };
    auto mem = [&](QJsonObject o) {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // AGENTS T22
        const QVariantMap r = rep();
        for (const char* k : {"residentMB", "peakResidentMB", "privateMB", "accountedMB", "accountedPeakMB",
                              "cacheMB", "cacheBudgetMB", "displayMB", "sourceMB", "compositeMB",
                              "compositeinputMB", "canvasMB", "mallocInUseMB", "mallocFreeMB"})
            if (r.contains(QString::fromLatin1(k)))
                o.insert(QString::fromLatin1(k), r.value(QString::fromLatin1(k)).toDouble());
        o.insert(QStringLiteral("displaysHeld"), r.value("displaysHeld").toInt());
        o.insert(QStringLiteral("sourcesHeld"), r.value("sourcesHeld").toInt());
        return o;
    };
    auto settle = [&](int ms) { spinFor([] { return false; }, ms); };
    auto idle = [&](int ms) {
        const bool ok = app_->waitIdle(ms);
        QCoreApplication::processEvents();
        return ok;
    };
    // a running job is cancelled: how long until nothing runs any more
    auto cancelAndTime = [&](int id) {
        QElapsedTimer t;
        t.start();
        app_->cancelJob(id);
        idle(600000);
        return msSince(t);
    };
    auto restore = [&] {
        for (const char* k : {"exportFolder", "exportFormat", "geometryMode", "applyUpright"})
            app_->setSetting(QString::fromLatin1(k), saved.value(QString::fromLatin1(k)));
        if (canvas) {
            canvas->setProperty("mode", QStringLiteral("scan"));
            QMetaObject::invokeMethod(canvas, "fit");
        }
    };

    // ---- 1. import → first picture → detection done ----
    app_->newProject();
    settle(300);
    resetPeak();
    QElapsedTimer t;
    double firstImage = -1;
    auto c = connect(app_, &AppController::scanImageChanged, this, [&](const QString&) {
        if (firstImage < 0 && app_->canvasScan().ready) firstImage = msSince(t);
    });
    t.start();
    app_->importScans({scan_});
    idle(1800000);
    disconnect(c);
    const fk::ScanRecord* scan = app_->project().scans.empty() ? nullptr : &app_->project().scans.front();
    const int prints = scan ? static_cast<int>(scan->items.size()) : 0;
    observe(QStringLiteral("import"), mem({{"firstImageMs", firstImage},
                                           {"detectedMs", msSince(t)},
                                           {"prints", prints},
                                           {"width", scan ? static_cast<double>(scan->info.width) : 0.0},
                                           {"height", scan ? static_cast<double>(scan->info.height) : 0.0}}));
    check(QStringLiteral("U044 large scan: imported and detected"), prints > 0,
          QStringLiteral("%1 prints").arg(prints));
    if (!scan || prints == 0) {
        restore();
        return 1;
    }
    const QString scanId = toQ(scan->scanId);
    std::vector<QString> ids;
    for (const auto& it : scan->items)
        ids.push_back(toQ(it.itemId));

    // ---- 2. canvas at fit and at 100 % (full-resolution patch) ----
    if (canvas) {
        canvas->setProperty("mode", QStringLiteral("scan"));
        resetPeak();
        t.restart();
        QMetaObject::invokeMethod(canvas, "fit");
        settle(200);
        observe(QStringLiteral("canvas-fit"), mem({{"ms", msSince(t)}}));
        resetPeak();
        t.restart();
        QMetaObject::invokeMethod(canvas, "zoomTo", Q_ARG(double, 100.0));
        settle(50);
        const bool full =
            spinFor([&] { return canvas->property("badge").toString() != QStringLiteral("Full…"); }, 120000);
        observe(
            QStringLiteral("canvas-100"),
            mem({{"msToFull", msSince(t)}, {"full", full}, {"badge", canvas->property("badge").toString()}}));
        QMetaObject::invokeMethod(canvas, "fit");
        settle(200);
    }

    // ---- 3. switching prints ----
    {
        QJsonArray each;
        resetPeak();
        for (const auto& id : ids) {
            t.restart();
            app_->selectItem(id);
            idle(120000);
            settle(50);
            each.append(msSince(t));
        }
        observe(QStringLiteral("switch-prints"), mem({{"ms", each}}));
    }

    // ---- 4. export of every image area ----
    resetPeak();
    t.restart();
    app_->exportImageAreas({});
    idle(1800000);
    const QStringList edits = matching(exportDir, QStringLiteral("*_EDIT_v001.tif"));
    qint64 editBytes = 0;
    for (const auto& e : edits)
        editBytes += QFileInfo(e).size();
    observe(QStringLiteral("export-image-areas"),
            mem({{"ms", msSince(t)},
                 {"files", static_cast<int>(edits.size())},
                 {"bytesMB", static_cast<double>(editBytes) / 1048576.0}}));
    check(QStringLiteral("U044 large scan: every image area exported"),
          edits.size() == static_cast<int>(ids.size()),
          QStringLiteral("%1 of %2").arg(edits.size()).arg(ids.size()));

    // ---- 5. an export cancelled midway: stops promptly, no temporary files, memory comes back ----
    {
        const double rssBefore = rep().value("residentMB").toDouble();
        // M-T2: a fast machine (M4 Pro) finished before a fixed 2.5 s wait; cancel when the first output is
        // written
        app_->exportImageAreas({});
        const int id = jobs->lastJobId();
        {
            QElapsedTimer w;
            w.start();
            while (w.elapsed() < 60000 && matching(exportDir, QStringLiteral("*_EDIT_v002.tif")).isEmpty() &&
                   jobs->finalState(id).isEmpty())
                QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        }
        const QStringList done = matching(exportDir, QStringLiteral("*_EDIT_v002.tif"));
        const double ms = cancelAndTime(id);
        settle(300);
        const QStringList temps = matching(exportDir, QStringLiteral("*.fk-tmp-*"));
        const QStringList after = matching(exportDir, QStringLiteral("*_EDIT_v002.tif"));
        const QVariantMap r = rep();
        observe(QStringLiteral("cancel-export"), mem({{"cancelToIdleMs", ms},
                                                      {"state", jobs->finalState(id)},
                                                      {"finishedBeforeCancel", static_cast<int>(done.size())},
                                                      {"filesAfter", static_cast<int>(after.size())},
                                                      {"tempFiles", static_cast<int>(temps.size())},
                                                      {"rssBeforeMB", rssBefore}}));
        check(QStringLiteral("U044 large scan: a cancelled export stops within 5 s and leaves no temporary "
                             "file"),
              jobs->finalState(id) == QLatin1String("cancelled") && ms < 5000 && temps.isEmpty(),
              QStringLiteral("job %1 after %2 ms, %3 temp files, %4 finished outputs")
                  .arg(jobs->finalState(id))
                  .arg(ms, 0, 'f', 0)
                  .arg(temps.size())
                  .arg(after.size()));
        for (const auto& f : after) // the outputs it finished are complete files of the next version; tidy
            QFile::remove(f);
    }

    // ---- 6. a detection cancelled midway ----
    {
        jobs->setTestDelayMs(
            1500); // M-T2: held before it starts, so a fast machine can't finish before the cancel
        app_->detectScan(scanId, QString());
        const int id = jobs->lastJobId();
        settle(500);
        const double ms = cancelAndTime(id);
        jobs->setTestDelayMs(0);
        QMetaObject::invokeMethod(window_, "closeDialogs");
        const fk::ScanRecord* s = app_->project().scans.empty() ? nullptr : &app_->project().scans.front();
        const int kept = s ? static_cast<int>(s->items.size()) : 0;
        observe(QStringLiteral("cancel-detection"),
                mem({{"cancelToIdleMs", ms}, {"state", jobs->finalState(id)}, {"printsKept", kept}}));
        check(QStringLiteral("U044 large scan: a cancelled detection stops within 5 s and keeps the prints"),
              jobs->finalState(id) == QLatin1String("cancelled") && ms < 5000 && kept == prints,
              QStringLiteral("job %1 after %2 ms, %3 of %4 prints")
                  .arg(jobs->finalState(id))
                  .arg(ms, 0, 'f', 0)
                  .arg(kept)
                  .arg(prints));
    }

    // ---- 7. relink one graded file (the export itself), composite preview, final export ----
    if (!edits.isEmpty()) {
        QVariantList rows;
        auto rc =
            connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
        t.restart();
        app_->relinkFiles({edits.front()});
        idle(600000);
        disconnect(rc);
        const double matchMs = msSince(t);
        app_->applyRelink(rows);
        QMetaObject::invokeMethod(window_, "closeDialogs");
        settle(300);
        const std::string item = toStd(ids.front());
        app_->selectItem(ids.front());
        idle(120000);
        resetPeak();
        t.restart();
        app_->requestCompositePreview(ids.front());
        idle(600000);
        const bool preview = !app_->compositePreview(item).isNull();
        observe(QStringLiteral("composite-preview"),
                mem({{"relinkMatchMs", matchMs}, {"ms", msSince(t)}, {"preview", preview}}));
        resetPeak();
        t.restart();
        app_->exportFinal({ids.front()}, {});
        idle(1800000);
        const QStringList finals = matching(exportDir, QStringLiteral("*_FINAL_v001.tif"));
        observe(QStringLiteral("export-final"),
                mem({{"ms", msSince(t)}, {"files", static_cast<int>(finals.size())}}));
        check(QStringLiteral("U044 large scan: composite preview and final export of a relinked print"),
              preview && finals.size() == 1,
              QStringLiteral("preview %1, finals %2").arg(preview).arg(finals.size()));
    }

    // ---- 8. a project of three such scans, opened in turn ----
    {
        QVariantList urls;
        for (int i = 0; i < 3; ++i) {
            const QString f = QDir(base).filePath(QStringLiteral("s%1.tif").arg(i));
            if (linkOrCopyFile(scan_, f)) urls << f;
        }
        app_->newProject();
        settle(300);
        resetPeak();
        t.restart();
        app_->importScans(urls);
        idle(3600000);
        observe(QStringLiteral("project3-import"),
                mem({{"ms", msSince(t)}, {"scans", static_cast<int>(urls.size())}}));
        std::vector<QString> sids;
        for (const auto& s : app_->project().scans)
            sids.push_back(toQ(s.scanId));
        QJsonArray rounds;
        double maxDisplays = 0;
        for (int round = 0; round < 2; ++round)
            for (const auto& sid : sids) {
                resetPeak();
                t.restart();
                app_->selectScan(sid);
                spinFor([&] { return app_->currentScanId() == sid && app_->canvasScan().ready; }, 600000);
                const double shownMs = msSince(t);
                idle(600000);
                settle(200);
                QJsonObject o = mem({{"round", round}, {"shownMs", shownMs}, {"idleMs", msSince(t)}});
                maxDisplays = std::max(maxDisplays, o.value("displaysHeld").toDouble());
                rounds.append(o);
            }
        observe(QStringLiteral("project3-switch"), QJsonObject{{"switches", rounds}});
        const double cacheEnd = rep().value("cacheMB").toDouble();
        const double budget = rep().value("cacheBudgetMB").toDouble();
        check(QStringLiteral("U044 three large scans opened in turn: the cache stays within its budget"),
              sids.size() == 3 && (budget <= 0 || cacheEnd <= budget),
              QStringLiteral("%1 scans, cache %2 / budget %3 MB, at most %4 proxies held")
                  .arg(sids.size())
                  .arg(cacheEnd, 0, 'f', 0)
                  .arg(budget, 0, 'f', 0)
                  .arg(maxDisplays));
        app_->newProject();
        settle(500);
        observe(QStringLiteral("after-close"), mem({}));
    }
    restore();
    return 0;
}

} // namespace fkapp
