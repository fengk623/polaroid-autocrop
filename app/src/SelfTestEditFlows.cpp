// Self-test section for F17 U040: exploratory edit-workflow flows end to end (import, detect, edit, export,
// save, reopen) on the edge cases a user meets — boundaries reset after reopening, non-ASCII folders, very
// long scan names, exports into a folder that already holds earlier exports. Each check pins a bug found by
// U040 (docs/v1/BUGLOG.md ST-U040-n) or an area checked clean.
#include "AppController.hpp"
#include "SelfTest.hpp"
#include "util.hpp"

#include "fk/project.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QQuickWindow>
#include <QRegularExpression>

#include <cmath>
#include <functional>

namespace fkapp {

namespace {

void settleFor(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

bool sameShape(const fk::Shape& a, const fk::Shape& b) {
    if (a.kind != b.kind) return false;
    if (a.kind == fk::ShapeKind::ellipse)
        return std::abs(a.ellipse.c.x - b.ellipse.c.x) < 1e-6 &&
               std::abs(a.ellipse.c.y - b.ellipse.c.y) < 1e-6 &&
               std::abs(a.ellipse.rx - b.ellipse.rx) < 1e-6 && std::abs(a.ellipse.ry - b.ellipse.ry) < 1e-6;
    for (int i = 0; i < 4; ++i)
        if (fk::norm(a.quad.p[i] - b.quad.p[i]) > 1e-6) return false;
    return true;
}

} // namespace

void SelfTest::runEditFlows() {
    const QString base = QDir(dir_).filePath(QStringLiteral("edit-flows"));
    QDir(base).removeRecursively();
    QDir().mkpath(base);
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
    // a fresh project holding a copy of the scan at `path`; the first print's id ("" when none)
    auto startWith = [&](const QString& path) -> QString {
        app_->newProject();
        app_->waitIdle(300000);
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile::remove(path);
        if (!QFile::copy(scan_, path)) return {};
        app_->importScans({path});
        app_->waitIdle(300000);
        settleFor(200);
        const fk::ScanRecord* s = scanNamed(QFileInfo(path).fileName());
        if (!s || s->items.empty()) return {};
        app_->selectScan(toQ(s->scanId));
        app_->selectItem(toQ(s->items.front().itemId));
        return toQ(s->items.front().itemId);
    };
    auto filesIn = [](const QString& folder) {
        return QDir(folder).entryList({QStringLiteral("*.tif")}, QDir::Files, QDir::Name);
    };

    // ST-U040-1: Reset to Detected after the project was saved and opened again goes back to the boundaries
    // detection found, not to the edited ones the project was saved with
    {
        const QString id = startWith(QDir(base).filePath(QStringLiteral("reset/scan.tif")));
        const fk::ItemRecord* it = itemOf(id);
        const fk::Shape detOuter = it ? it->outer : fk::Shape{};
        const fk::Shape detInner = it ? it->inner : fk::Shape{};
        bool ok = it != nullptr;
        QString detail;
        if (ok) {
            const fk::Vec2 c0 = it->outer.quad.p[0];
            app_->setOuterNumeric(id, 0, c0.x + 6, c0.y + 4);
            fk::Shape in = it->inner;
            QVariantMap inner = shapeToVariant(detInner);
            if (detInner.kind == fk::ShapeKind::quad) {
                QVariantList pts;
                for (int i = 0; i < 4; ++i) {
                    const double dx = (i == 1 || i == 2) ? -5 : 5, dy = (i >= 2) ? -5 : 5;
                    pts << QVariant(QVariantList{in.quad.p[i].x + dx, in.quad.p[i].y + dy});
                }
                inner = {{"kind", QStringLiteral("quad")}, {"points", pts}};
            } else {
                inner.insert(QStringLiteral("rx"), in.ellipse.rx - 5);
            }
            app_->setInner(id, inner);
            const QString proj = QDir(base).filePath(QStringLiteral("reset/reset.fkproj"));
            const bool saved = app_->saveProjectAs(proj);
            const bool opened = app_->openProject(proj);
            app_->waitIdle(300000);
            settleFor(200);
            it = itemOf(id);
            const bool editedKept = it && !sameShape(it->outer, detOuter) && !sameShape(it->inner, detInner);
            if (it) {
                app_->selectScan(toQ(scanNamed(QStringLiteral("scan.tif"))->scanId));
                app_->selectItem(id);
            }
            app_->resetToDetected(id);
            it = itemOf(id);
            ok = saved && opened && editedKept && it && sameShape(it->outer, detOuter) &&
                 sameShape(it->inner, detInner) && it->outerSource != fk::BoundarySource::manual;
            detail = QStringLiteral(
                         "saved %1, opened %2, edits kept on reopen %3, outer reset %4, inner reset %5, "
                         "source %6")
                         .arg(saved)
                         .arg(opened)
                         .arg(editedKept)
                         .arg(it && sameShape(it->outer, detOuter))
                         .arg(it && sameShape(it->inner, detInner))
                         .arg(it ? QString::fromLatin1(fk::boundarySourceName(it->outerSource)) : QString());
            if (ok) { // and one Undo brings the edited boundaries back
                app_->undo();
                it = itemOf(id);
                ok = it && !sameShape(it->outer, detOuter);
                detail += QStringLiteral(", undo restores the edit %1").arg(ok);
            }
        }
        check(QStringLiteral(
                  "U040 ST-U040-1 Reset to Detected after reopening restores the detected boundaries"),
              ok, detail);
    }

    // ST-U040-3: Exclude is an edit step: Undo after excluding a print includes it again and leaves the
    // boundary edit made before it alone (Undo used to skip the exclusion and undo that earlier edit)
    {
        const QString id = startWith(QDir(base).filePath(QStringLiteral("exclude/scan.tif")));
        const fk::ItemRecord* it = itemOf(id);
        bool ok = it != nullptr;
        QString detail;
        if (ok) {
            const fk::Vec2 c0 = it->outer.quad.p[0];
            app_->setOuterNumeric(id, 0, c0.x + 6, c0.y);
            app_->setExcluded(id, true);
            const bool excluded = itemOf(id) && itemOf(id)->excluded;
            app_->undo();
            it = itemOf(id);
            const bool back = it && !it->excluded;
            const bool editKept = it && std::abs(it->outer.quad.p[0].x - (c0.x + 6)) < 1e-9;
            app_->redo();
            const bool redone = itemOf(id) && itemOf(id)->excluded;
            app_->undo();
            // the selection toggle (X on several prints) is undone the same way
            app_->selectItem(id);
            app_->toggleExcludedSelection();
            const bool toggled = itemOf(id) && itemOf(id)->excluded;
            app_->undo();
            const bool toggleBack = itemOf(id) && !itemOf(id)->excluded;
            it = itemOf(id);
            const bool editStill = it && std::abs(it->outer.quad.p[0].x - (c0.x + 6)) < 1e-9;
            ok = excluded && back && editKept && redone && toggled && toggleBack && editStill;
            detail = QStringLiteral("excluded %1, undo includes it again %2, earlier edit kept %3, redo %4, "
                                    "toggle %5 → undo %6, edit still there %7")
                         .arg(excluded)
                         .arg(back)
                         .arg(editKept)
                         .arg(redone)
                         .arg(toggled)
                         .arg(toggleBack)
                         .arg(editStill);
        }
        check(
            QStringLiteral("U040 ST-U040-3 Undo after Exclude includes the print again, not an earlier edit"),
            ok, detail);
    }

    // non-ASCII folder and file name: import, detect, export, save, reopen (checked clean or a bug)
    {
        const QString folder = QDir(base).filePath(QStringLiteral("中文-ü"));
        const QString id = startWith(QDir(folder).filePath(QStringLiteral("扫描 ü.tif")));
        const QString exp = QDir(folder).filePath(QStringLiteral("导出"));
        app_->setSetting(QStringLiteral("exportFolder"), exp);
        if (!id.isEmpty()) {
            app_->exportImageAreas({id});
            app_->waitIdle(300000);
        }
        const QStringList out = filesIn(exp);
        const QString proj = QDir(folder).filePath(QStringLiteral("工程.fkproj"));
        const bool saved = !id.isEmpty() && app_->saveProjectAs(proj);
        const bool opened = saved && app_->openProject(proj);
        app_->waitIdle(300000);
        const fk::ScanRecord* s = scanNamed(QStringLiteral("扫描 ü.tif"));
        const fk::ItemRecord* it = itemOf(id);
        check(
            QStringLiteral("U040 a scan in a non-ASCII folder imports, exports, saves and reopens"),
            !id.isEmpty() && out.size() == 1 && saved && opened && s && !s->missing && it &&
                it->edits.size() == 1,
            QStringLiteral("print %1, exports %2 (%3), saved %4, opened %5, scan found %6, export records %7")
                .arg(!id.isEmpty())
                .arg(out.size())
                .arg(out.join(QStringLiteral(", ")))
                .arg(saved)
                .arg(opened)
                .arg(s && !s->missing)
                .arg(it ? static_cast<int>(it->edits.size()) : -1));
    }

    // exporting into a folder that already holds this print's exports: a new version, earlier files untouched
    {
        const QString id = startWith(QDir(base).filePath(QStringLiteral("again/scan.tif")));
        const QString exp = QDir(base).filePath(QStringLiteral("again/export"));
        app_->setSetting(QStringLiteral("exportFolder"), exp);
        QStringList first, second;
        QByteArray firstBytes;
        if (!id.isEmpty()) {
            app_->exportImageAreas({id});
            app_->waitIdle(300000);
            first = filesIn(exp);
            QFile f(QDir(exp).filePath(first.value(0)));
            if (f.open(QIODevice::ReadOnly)) firstBytes = f.readAll();
            app_->exportImageAreas({id});
            app_->waitIdle(300000);
            second = filesIn(exp);
        }
        QFile f(QDir(exp).filePath(first.value(0)));
        const bool same = f.open(QIODevice::ReadOnly) && f.readAll() == firstBytes && !firstBytes.isEmpty();
        check(QStringLiteral("U040 exporting a print again writes a new version and leaves the earlier file"),
              first.size() == 1 && second.size() == 2 && same,
              QStringLiteral("first %1, then %2, earlier file unchanged %3")
                  .arg(first.join(QStringLiteral(", ")), second.join(QStringLiteral(", ")))
                  .arg(same));
    }

    // ST-U040-2: a scan with a very long file name (the system allows 255 bytes) still exports its prints
    {
        const QString stem = QString(QStringLiteral("long-scan-name-")).leftJustified(245, QLatin1Char('x'));
        const QString id =
            startWith(QDir(base).filePath(QStringLiteral("long/") + stem + QStringLiteral(".tif")));
        const QString exp = QDir(base).filePath(QStringLiteral("long/export"));
        app_->setSetting(QStringLiteral("exportFolder"), exp);
        notes.clear();
        if (!id.isEmpty()) {
            app_->exportImageAreas({id});
            app_->waitIdle(300000);
        }
        const QStringList out = filesIn(exp);
        const fk::ItemRecord* it = itemOf(id);
        check(QStringLiteral("U040 ST-U040-2 a scan with a 249-character file name exports its image areas"),
              !id.isEmpty() && out.size() == 1 && it && it->edits.size() == 1,
              QStringLiteral("print %1, files %2 (%3), records %4 · %5")
                  .arg(!id.isEmpty())
                  .arg(out.size())
                  .arg(out.value(0).left(40))
                  .arg(it ? static_cast<int>(it->edits.size()) : -1)
                  .arg(notes.join(QStringLiteral(" | ")).left(300)));
    }

    app_->setSetting(QStringLiteral("exportFolder"), QDir(dir_).filePath(QStringLiteral("export")));
    disconnect(nc);
    app_->newProject();
    app_->waitIdle(300000);
}

void SelfTest::runRedetectUpright() {
    // M-10 (Mac acceptance r2): the owner's Instax Mini print kept the old detector's 180° after Photo ▸
    // Detect Again. Here: a project file as an older version wrote it (no uprightSource), with the first
    // print's upright off by a half turn as that detector found it, and the second print turned by hand.
    const QString base = QDir(dir_).filePath(QStringLiteral("redetect-upright"));
    QDir(base).removeRecursively();
    QDir().mkpath(base);
    QMetaObject::invokeMethod(window_, "closeDialogs");
    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    const QString proj = QDir(base).filePath(QStringLiteral("legacy.fkproj"));
    const auto items = [&] { return app_->project().scans.front().items; };
    if (app_->project().scans.empty() || items().size() < 2 ||
        !app_->saveProjectAs(QUrl::fromLocalFile(proj))) {
        check(QStringLiteral("ST-M10 Detect Again: an automatic upright follows, a turn by hand stays"),
              false, QStringLiteral("no project with two prints"));
        return;
    }
    const std::vector<fk::ItemRecord> first = items();
    const QString idA = toQ(first[0].itemId), idB = toQ(first[1].itemId);
    const int uA = first[0].upright, uB = first[1].upright;
    const QImage thumbA = app_->thumbnail(QStringLiteral("item/") + idA);
    app_->newProject();
    app_->waitIdle(60000);
    // the file as an older version wrote it: the first print's upright a half turn off, no uprightSource
    {
        QFile f(proj);
        f.open(QIODevice::ReadOnly);
        QString text = QString::fromUtf8(f.readAll());
        f.close();
        text.remove(QRegularExpression(QStringLiteral("\\s*\"uprightSource\"\\s*:\\s*\"[a-z]+\",?")));
        const QRegularExpression up(QStringLiteral("\"upright\"\\s*:\\s*(\\d)"));
        const auto m = up.match(text);
        if (m.hasMatch()) text.replace(m.capturedStart(1), 1, QString::number((uA + 2) % 4));
        f.open(QIODevice::WriteOnly | QIODevice::Truncate);
        f.write(text.toUtf8());
    }
    app_->openProject(QUrl::fromLocalFile(proj));
    app_->waitIdle(300000);
    settleFor(100);
    const fk::ItemRecord* a0 = nullptr;
    for (const auto& it : app_->project().scans.front().items)
        if (toQ(it.itemId) == idA) a0 = &it;
    const int uALoaded = a0 ? a0->upright : -1;
    const QImage thumbWrong = app_->thumbnail(QStringLiteral("item/") + idA);
    app_->rotateUpright(idB, 1); // a turn by hand
    // the mean difference of two pictures at 32×32 (−1 when either is missing)
    auto diff = [](const QImage& x, const QImage& y) {
        if (x.isNull() || y.isNull() || x.size() != y.size()) return -1.0;
        const QImage a = x.scaled(32, 32).convertToFormat(QImage::Format_RGB32);
        const QImage b = y.scaled(32, 32).convertToFormat(QImage::Format_RGB32);
        double sum = 0;
        for (int yy = 0; yy < 32; ++yy)
            for (int xx = 0; xx < 32; ++xx) {
                const QRgb p = a.pixel(xx, yy), q = b.pixel(xx, yy);
                sum += std::abs(qRed(p) - qRed(q)) + std::abs(qGreen(p) - qGreen(q)) +
                       std::abs(qBlue(p) - qBlue(q));
            }
        return sum / (32 * 32 * 3);
    };
    auto uprightOf = [&](const QString& id) {
        for (const auto& it : app_->project().scans.front().items)
            if (toQ(it.itemId) == id) return it.upright;
        return -1;
    };
    const QString scanId = toQ(app_->project().scans.front().scanId);
    app_->detectScan(scanId, QString(), false);
    app_->waitIdle(300000);
    settleFor(100);
    const int afterA = uprightOf(idA), afterB = uprightOf(idB);
    const QImage thumbAfter = app_->thumbnail(QStringLiteral("item/") + idA);
    const QImage printAfter = app_->thumbnail(QStringLiteral("print/") + idA);
    const double dRight = diff(thumbAfter, thumbA), dWrong = diff(thumbAfter, thumbWrong);
    const double dPrint = diff(printAfter.scaled(thumbA.size()), thumbA);
    const bool canUndoTurn = app_->canUndo();
    check(
        QStringLiteral("ST-M10 Detect Again: an automatic upright follows the new detection, a turn by hand "
                       "stays, the thumbnail and the single view turn with it"),
        uALoaded == (uA + 2) % 4 && afterA == uA && afterB == (uB + 1) % 4 && dRight >= 0 && dRight < 3 &&
            dWrong > dRight + 3 && dPrint >= 0 && dPrint < 12 && canUndoTurn,
        QStringLiteral("print A upright %1 → loaded %2 → after %3 (want %1); print B turned by hand %4 → %5 "
                       "(want %6); thumbnail Δ to the right picture %7, to the wrong %8; single view Δ %9")
            .arg(uA)
            .arg(uALoaded)
            .arg(afterA)
            .arg(uB)
            .arg(afterB)
            .arg((uB + 1) % 4)
            .arg(dRight, 0, 'f', 1)
            .arg(dWrong, 0, 'f', 1)
            .arg(dPrint, 0, 'f', 1));
    // "Also replace the boundaries edited by hand": the turn by hand takes the new detection too
    app_->detectScan(scanId, QString(), true);
    app_->waitIdle(300000);
    settleFor(50);
    const int replacedB = uprightOf(idB);
    // and it is automatic again: a further Detect Again would follow the detection
    check(QStringLiteral("ST-M10 Detect Again replacing hand edits also replaces a turn by hand"),
          replacedB == uB, QStringLiteral("print B %1 (want %2)").arg(replacedB).arg(uB));
    app_->discardCurrentRecovery();
    app_->newProject();
    app_->waitIdle(60000);
}

} // namespace fkapp
