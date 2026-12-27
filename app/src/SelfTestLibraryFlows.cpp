// Self-test section for F17 U041 (exploratory testing of the Library workflow): importing scans and folders
// into a library (the same folder twice, the same file twice in one import, non-ASCII and very long file
// names), the manual order changed while a filter hides part of the list, filters that hide everything.
// Every check here first failed on the code it guards (docs/v1/BUGLOG.md ST-U041-n) or records an area
// found clean. U049: keys under a filter (which prints they change, where → and ← go on from), undo of
// ratings, picks and labels, Import Folder on a folder that is gone (ST-U049-n).
#include "AppController.hpp"
#include "SelfTest.hpp"
#include "util.hpp"

#include "fk/image_io.hpp"

#include <QAbstractItemModel>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QQuickItem>
#include <QQuickWindow>
#include <QUrl>

#include <algorithm>
#include <functional>
#include <vector>

namespace fkapp {

namespace {

void spinFor(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

} // namespace

void SelfTest::runLibraryFlows() {
    const QString d = QDir(dir_).filePath(QStringLiteral("libraryflows"));
    QDir(d).removeRecursively();
    QDir().mkpath(d + QStringLiteral("/roll"));
    auto settle = [] { spinFor(250); };
    auto grid = [&] { return qobject_cast<QAbstractItemModel*>(app_->libraryGridObj()); };
    auto ids = [&] {
        QStringList out;
        if (QAbstractItemModel* m = grid())
            for (int r = 0; r < m->rowCount(); ++r)
                out << m->data(m->index(r, 0), Qt::UserRole + 1).toString();
        return out;
    };
    auto scans = [&] { return app_->libraryView().value("scans").toInt(); };

    // three small scans (the fixture at a quarter of its size, 8-bit); the third has a long non-ASCII name
    fk::ImageInfo info;
    auto full = fk::readImageFile(fk::pathFromUtf8(toStd(scan_)), &info);
    if (!full) {
        skip(QStringLiteral("U041 library flows"), QStringLiteral("the scan cannot be read"));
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
    const QString longName =
        QStringLiteral("夏の海 été ") + QString(60, QChar(u'長')) + QStringLiteral(".tif");
    const QStringList names{QStringLiteral("a01.tif"), QStringLiteral("a02.tif"), longName};
    QStringList files;
    for (const QString& n : names) {
        const QString f = QDir(d).filePath(QStringLiteral("roll/") + n);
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
    app_->newLibrary(d, QStringLiteral("Flows"));
    QStringList notes;
    auto nc = connect(app_, &AppController::notification, this,
                      [&](const QString& text, const QString&) { notes << text; });
    const QUrl roll = QUrl::fromLocalFile(d + QStringLiteral("/roll"));
    app_->importFolder(roll);
    app_->waitIdle(600000);
    window_->setProperty("homeShown", false);
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
    app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("grid"));
    app_->setLibraryView(QStringLiteral("sort"), QStringLiteral("added"));
    app_->setLibraryView(QStringLiteral("descending"), false);
    settle();
    const QStringList prints = ids();
    if (files.size() < 3 || scans() != 3 || prints.size() < 4) {
        check(QStringLiteral("U041 setup: a library of three scans with at least four prints"), false,
              QStringLiteral("files %1, scans %2, prints %3")
                  .arg(files.size())
                  .arg(scans())
                  .arg(prints.size()));
        disconnect(nc);
        return;
    }

    // ---- clean: a long non-ASCII file name is imported, listed and found by the text filter
    {
        bool listed = false;
        for (const QVariant& f : app_->libraryFolders())
            listed = listed || f.toMap().value("scans").toInt() == 3;
        app_->setLibraryView(QStringLiteral("text"), QStringLiteral("夏の海"));
        settle();
        const int found = static_cast<int>(ids().size());
        app_->setLibraryView(QStringLiteral("text"), QString());
        settle();
        check(QStringLiteral(
                  "U041 a long non-ASCII scan name is imported, listed and found by the text filter"),
              listed && found >= 1 && found < prints.size(),
              QStringLiteral("folder listed %1, found %2 of %3").arg(listed).arg(found).arg(prints.size()));
    }

    // ---- ST-U041-1: importing what the library already has says so (it used to do nothing, silently)
    {
        notes.clear();
        app_->importFolder(roll);
        app_->importScans({QUrl::fromLocalFile(files.at(0))});
        settle();
        const bool same = scans() == 3;
        const bool told = notes.size() == 2 && notes.at(0).contains(QLatin1String("3")) &&
                          notes.at(1).contains(QLatin1String("a01.tif"));
        check(QStringLiteral("U041 importing scans the library already has adds nothing and says so"),
              same && told,
              QStringLiteral("scans %1, notices: %2").arg(scans()).arg(notes.join(QStringLiteral(" | "))));
        // the same file twice in one import is one scan (clean)
        const QString copy = QDir(d).filePath(QStringLiteral("roll/a03.tif"));
        QFile::copy(files.at(0), copy);
        notes.clear();
        app_->importScans({QUrl::fromLocalFile(copy), QUrl::fromLocalFile(copy)});
        app_->waitIdle(600000);
        settle();
        check(QStringLiteral("U041 the same file twice in one import becomes one scan"), scans() == 4,
              QStringLiteral("scans %1").arg(scans()));
    }

    // ---- ST-U041-2: moving a print while a filter hides others keeps the hidden prints where they were
    {
        app_->setLibraryView(QStringLiteral("sort"), QStringLiteral("added"));
        settle();
        const QStringList before = ids();
        // rate the second and the fourth, show only those, move the fourth before the second
        const QString b = before.at(1), dd = before.at(3);
        app_->setLibraryMeta(b, {{"rating", 3}});
        app_->setLibraryMeta(dd, {{"rating", 3}});
        app_->setLibraryView(QStringLiteral("minRating"), 3);
        settle();
        const QStringList filtered = ids();
        app_->libraryMove(dd, QStringLiteral("earlier"));
        settle();
        const QStringList movedShown = ids();
        app_->setLibraryView(QStringLiteral("minRating"), 0);
        settle();
        const QStringList after = ids();
        QStringList expected = before;
        expected.removeAll(dd);
        expected.insert(1, dd); // just before the print it was moved over; nothing else changes place
        check(
            QStringLiteral("U041 moving a print while a filter hides others keeps the hidden ones in place"),
            filtered == QStringList({b, dd}) && movedShown == QStringList({dd, b}) && after == expected &&
                app_->libraryView().value("sort").toString() == QLatin1String("manual"),
            QStringLiteral("filtered %1, moved %2, after %3, expected %4")
                .arg(filtered.size())
                .arg(movedShown == QStringList({dd, b}))
                .arg(after.indexOf(before.at(0)))
                .arg(after == expected));
        // and it is kept after saving and reopening
        app_->saveProject();
        const QVariantList libs = app_->libraryCards();
        QString libFolder;
        for (const QVariant& l : libs)
            if (l.toMap().value("current").toBool()) libFolder = l.toMap().value("folder").toString();
        app_->newProject();
        app_->openLibrary(libFolder);
        window_->setProperty("homeShown", false);
        app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
        settle();
        check(QStringLiteral("U041 the manual order made under a filter is kept after saving and reopening"),
              ids() == expected, QStringLiteral("same %1").arg(ids() == expected));
    }

    // ---- clean: a filter that hides every print leaves an empty grid with a way out, Clear brings them back
    {
        const int all = static_cast<int>(ids().size());
        app_->setLibraryView(QStringLiteral("minRating"), 5);
        settle();
        const int none = static_cast<int>(ids().size());
        QQuickItem* empty = findItem(QStringLiteral("libraryEmpty"));
        const bool emptyShown = empty && empty->isVisible();
        QMetaObject::invokeMethod(findItem(QStringLiteral("libraryView")), "clearFilter");
        settle();
        check(QStringLiteral(
                  "U041 a filter that hides every print shows the empty state; Clear shows them again"),
              none == 0 && emptyShown && ids().size() == all,
              QStringLiteral("hidden to %1, empty state %2, back to %3")
                  .arg(none)
                  .arg(emptyShown)
                  .arg(ids().size()));
    }

    // ---- U049: rating / label keys under a filter, stepping on from a print the filter now hides, undo
    // of ratings, picks and labels, and Import Folder on a folder that is gone (docs/v1/BUGLOG.md ST-U049-n)
    {
        auto press = [&](int k, Qt::KeyboardModifiers mods, const QString& text) {
            key(k, mods, true, text);
            key(k, mods, false, text);
            settle();
        };
        auto meta = [&](const QString& id, const char* k) { return app_->libraryMeta(id).value(k); };
        auto rating = [&](const QString& id) { return meta(id, "rating").toInt(); };
        auto focusSingle = [&] {
            if (QQuickItem* s = findItem(QStringLiteral("librarySingle"))) s->forceActiveFocus();
            settle();
        };
        auto focusGridItem = [&] {
            if (QQuickItem* g = findItem(QStringLiteral("libraryGrid"))) g->forceActiveFocus();
            settle();
        };
        QMetaObject::invokeMethod(findItem(QStringLiteral("libraryView")), "clearFilter");
        app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("grid"));
        settle();
        const QStringList p = ids();
        auto rateAll = [&](int r) {
            for (const QString& id : p)
                app_->setLibraryMeta(id, {{"rating", r}, {"pick", "none"}, {"colorLabel", "none"}});
        };

        // ST-U049-1: single view, a key hides the shown print; → shows the print after it, ← the one before
        rateAll(2);
        app_->setLibraryView(QStringLiteral("minRating"), 2);
        app_->librarySelect(p.at(1));
        app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("single"));
        settle();
        focusSingle();
        press(Qt::Key_1, Qt::NoModifier, QStringLiteral("1"));
        const bool hidden = !ids().contains(p.at(1));
        press(Qt::Key_Right, Qt::NoModifier, QString());
        const QString afterRight = app_->currentItemId();
        app_->librarySelect(p.at(2));
        settle();
        focusSingle();
        press(Qt::Key_1, Qt::NoModifier, QStringLiteral("1"));
        press(Qt::Key_Left, Qt::NoModifier, QString());
        const QString afterLeft = app_->currentItemId();
        check(
            QStringLiteral("U049 ST-U049-1 single view: after a key hides the print shown, → shows the next "
                           "print and ← the one before it, not the first"),
            hidden && afterRight == p.at(2) && afterLeft == p.at(0),
            QStringLiteral("hidden %1, → index %2 (want 2), ← index %3 (want 0)")
                .arg(hidden)
                .arg(p.indexOf(afterRight))
                .arg(p.indexOf(afterLeft)));
        app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("grid"));
        settle();

        // ST-U049-2: grid, a key applies only to the selected prints the filter shows
        rateAll(2);
        settle();
        app_->librarySelect(p.at(0));
        app_->librarySelect(p.at(1), false, true);
        app_->librarySelect(p.at(2), false, true);
        app_->setLibraryMeta(p.at(1), {{"rating", 1}}); // selected, now hidden by the filter
        settle();
        focusGridItem();
        press(Qt::Key_4, Qt::NoModifier, QStringLiteral("4"));
        check(
            QStringLiteral("U049 ST-U049-2 grid: with a filter, a key changes only the selected prints that "
                           "are shown (not selected ones the filter hides)"),
            rating(p.at(0)) == 4 && rating(p.at(2)) == 4 && rating(p.at(1)) == 1,
            QStringLiteral("shown %1★ %2★, hidden %3★ (want 4, 4, 1)")
                .arg(rating(p.at(0)))
                .arg(rating(p.at(2)))
                .arg(rating(p.at(1))));
        QMetaObject::invokeMethod(findItem(QStringLiteral("libraryView")), "clearFilter");
        settle();

        // ST-U049-3: ratings, picks, colour and text labels are undone and redone, one step per key
        rateAll(0);
        app_->librarySelect(p.at(0));
        app_->librarySelect(p.at(1), false, true);
        settle();
        focusGridItem();
        press(Qt::Key_3, Qt::NoModifier, QStringLiteral("3")); // both selected
        const bool both3 = rating(p.at(0)) == 3 && rating(p.at(1)) == 3;
        const bool could = app_->canUndo();
        app_->undo();
        settle();
        const bool undone = rating(p.at(0)) == 0 && rating(p.at(1)) == 0;
        app_->redo();
        settle();
        const bool redone = rating(p.at(0)) == 3 && rating(p.at(1)) == 3;
        check(QStringLiteral("U049 ST-U049-3 a rating key is one undo step for every print it changed; redo "
                             "puts it back"),
              both3 && could && undone && redone,
              QStringLiteral("applied %1, can undo %2, undone %3, redone %4")
                  .arg(both3)
                  .arg(could)
                  .arg(undone)
                  .arg(redone));
        app_->librarySelect(p.at(2));
        settle();
        focusGridItem();
        press(Qt::Key_P, Qt::NoModifier, QStringLiteral("p"));
        press(Qt::Key_6, Qt::NoModifier, QStringLiteral("6"));
        app_->setLibraryMeta(p.at(2), {{"textLabels", QStringList{QStringLiteral("beach")}}});
        settle();
        const bool set = meta(p.at(2), "pick").toString() == QLatin1String("picked") &&
                         meta(p.at(2), "colorLabel").toString() == QLatin1String("red") &&
                         meta(p.at(2), "textLabels").toStringList() == QStringList{QStringLiteral("beach")};
        app_->undo();
        settle();
        const bool noText = meta(p.at(2), "textLabels").toStringList().isEmpty() &&
                            meta(p.at(2), "colorLabel").toString() == QLatin1String("red");
        app_->undo();
        settle();
        const bool noColour = meta(p.at(2), "colorLabel").toString() == QLatin1String("none") &&
                              meta(p.at(2), "pick").toString() == QLatin1String("picked");
        app_->undo();
        settle();
        const bool noPick = meta(p.at(2), "pick").toString() == QLatin1String("none");
        check(QStringLiteral("U049 ST-U049-3 a pick, a colour label and text labels are undone one step "
                             "each, newest first"),
              set && noText && noColour && noPick,
              QStringLiteral("set %1, text undone %2, colour undone %3, pick undone %4")
                  .arg(set)
                  .arg(noText)
                  .arg(noColour)
                  .arg(noPick));
        // Shift + key (apply and next) is one step, undone while the next print is shown
        app_->librarySelect(p.at(0));
        app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("single"));
        settle();
        focusSingle();
        press(Qt::Key_5, Qt::ShiftModifier, QStringLiteral("%"));
        const bool movedOn = rating(p.at(0)) == 5 && app_->currentItemId() == p.at(1);
        app_->undo();
        settle();
        check(QStringLiteral("U049 ST-U049-3 Shift + key is one undo step (undone while the next print is "
                             "shown)"),
              movedOn && rating(p.at(0)) == 3 && rating(p.at(1)) == 3,
              QStringLiteral("moved on %1, first %2★ (want 3), next %3★ (want 3)")
                  .arg(movedOn)
                  .arg(rating(p.at(0)))
                  .arg(rating(p.at(1))));
        app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("grid"));
        settle();
        // what is saved after an undo is the undone state
        app_->librarySelect(p.at(3));
        settle();
        focusGridItem();
        press(Qt::Key_4, Qt::NoModifier, QStringLiteral("4"));
        app_->undo();
        settle();
        app_->saveProject();
        QString libFolder;
        for (const QVariant& l : app_->libraryCards())
            if (l.toMap().value("current").toBool()) libFolder = l.toMap().value("folder").toString();
        app_->newProject();
        app_->openLibrary(libFolder);
        window_->setProperty("homeShown", false);
        app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
        settle();
        check(QStringLiteral("U049 ST-U049-3 after Undo, saving and reopening keeps the undone ratings"),
              rating(p.at(3)) == 0 && rating(p.at(0)) == 3 && rating(p.at(1)) == 3,
              QStringLiteral("undone print %1★ (want 0), others %2★ %3★ (want 3)")
                  .arg(rating(p.at(3)))
                  .arg(rating(p.at(0)))
                  .arg(rating(p.at(1))));

        // #161, #163: several files in the scans view; the information panel says what they have in common
        app_->setLibraryView(QStringLiteral("show"), QStringLiteral("scans"));
        settle();
        const QStringList f = ids();
        const auto sourceOf = [&](const QString& id) {
            return app_->libraryInfo(id).value(QStringLiteral("captureSource")).toString();
        };
        const auto chosen = [&] { return app_->libraryScanIds(QStringLiteral("selection")); };
        app_->librarySelect(f.at(0));
        const bool one = chosen() == QStringList{f.at(0)};
        app_->librarySelect(f.at(2), true, false);
        const bool range = chosen() == f.mid(0, 3) && app_->currentScanId() == f.at(2);
        app_->librarySelect(f.at(1), false, true);
        const bool without = chosen() == QStringList({f.at(0), f.at(2)}) && app_->currentScanId() == f.at(2);
        app_->setCaptureSource(chosen(), QStringLiteral("copy"));
        settle();
        const bool together = sourceOf(f.at(0)) == QLatin1String("copy") && sourceOf(f.at(1)).isEmpty() &&
                              sourceOf(f.at(2)) == QLatin1String("copy");
        const auto glareOf = [&](const QString& id) {
            return app_->libraryInfo(id).value(QStringLiteral("reduceGlare")).toBool();
        };
        app_->setReduceGlare({f.at(0), f.at(2)}, true);
        const bool both = glareOf(f.at(0)) && glareOf(f.at(2)) && app_->canUndo();
        app_->undo();
        const bool glareBack = !glareOf(f.at(0)) && !glareOf(f.at(2)) && sourceOf(f.at(0)) == "copy";
        app_->undo();
        const bool sourceBack = sourceOf(f.at(0)).isEmpty() && sourceOf(f.at(2)).isEmpty();
        app_->redo();
        check(
            QStringLiteral("#171 one Undo takes back a source or Reduce glare of several files"),
            both && glareBack && sourceBack && sourceOf(f.at(0)) == "copy" && sourceOf(f.at(2)) == "copy",
            QStringLiteral("set %1, glare back %2, source back %3").arg(both).arg(glareBack).arg(sourceBack));
        app_->setReduceGlare({f.at(0)}, true);
        app_->selectAllItems();
        settle();
        const QQuickItem* panel = findItem(QStringLiteral("infoSource"));
        const QVariantMap info = panel ? panel->property("info").toMap() : QVariantMap();
        const auto* combo = panel ? panel->findChild<QQuickItem*>(QStringLiteral("captureSource")) : nullptr;
        const bool mixed = chosen().size() == f.size() && info.value("mixedSource").toBool() &&
                           info.value("mixedGlare").toBool() && !info.value("reduceGlare").toBool() &&
                           combo && !combo->property("mixedText").toString().isEmpty();
        snapshot(QStringLiteral("LIBRARY-several-scans"));
        app_->librarySelect(f.at(1));
        const bool alone = chosen() == QStringList{f.at(1)};
        check(QStringLiteral(
                  "#161 several files can be selected in the scans view, and get their source together"),
              one && range && without && together && alone,
              QStringLiteral("one %1, range %2, without %3, set %4, alone %5")
                  .arg(one)
                  .arg(range)
                  .arg(without)
                  .arg(together)
                  .arg(alone));
        check(QStringLiteral("#163 files that differ are shown as such, not with the current file's values"),
              mixed);
        // #162: the Edit panel acts on the files of all selected prints
        app_->selectAllItems();
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
        app_->selectAllItems();
        settle();
        const QQuickItem* rail = findItem(QStringLiteral("editSource"));
        check(QStringLiteral("#162 the Edit panel's source controls act on the files of all selected prints"),
              rail && rail->property("scanIds").toStringList().size() == f.size());
        // #161: clicks with Shift and Ctrl / Cmd in the Edit workspace's list of scans
        const auto rows = [&] {
            std::vector<QQuickItem*> out;
            const std::function<void(QQuickItem*)> look = [&](QQuickItem* at) {
                if (at->objectName() == QLatin1String("scanRowMouse") && at->isVisible()) out.push_back(at);
                for (QQuickItem* c : at->childItems())
                    look(c);
            };
            look(window_->contentItem());
            std::sort(out.begin(), out.end(), [](const QQuickItem* x, const QQuickItem* y) {
                return x->mapToScene({}).y() < y->mapToScene({}).y();
            });
            return out;
        };
        const auto click = [&](size_t n, Qt::KeyboardModifiers mods) {
            const auto r = rows();
            if (n >= r.size()) return;
            mouse(r[n], {60, 10}, QEvent::MouseButtonPress, mods);
            mouse(r[n], {60, 10}, QEvent::MouseButtonRelease, mods);
            settle();
        };
        const auto files = [&] { return rail ? rail->property("scanIds").toStringList().size() : -1; };
        click(0, Qt::NoModifier);
        const auto first = files();
        click(2, Qt::ShiftModifier);
        const auto upTo = files();
        click(1, Qt::ControlModifier);
        const auto less = files();
        const auto prints = app_->selectedItemIds().size();
        click(1, Qt::NoModifier);
        check(QStringLiteral("#161 Shift and Ctrl clicks select several files in the list of scans"),
              first == 1 && upTo == 3 && less == 2 && prints >= 2 && files() == 1,
              QStringLiteral("%1 rows; files %2, %3, %4, %5; %6 prints")
                  .arg(rows().size())
                  .arg(first)
                  .arg(upTo)
                  .arg(less)
                  .arg(files())
                  .arg(prints));
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
        app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
        settle();

        // ST-U049-4: Import Folder on a folder that is gone says so
        notes.clear();
        const QString gone = QDir(d).filePath(QStringLiteral("gone-roll"));
        app_->importFolder(QUrl::fromLocalFile(gone));
        settle();
        const QString want =
            QCoreApplication::translate("fkapp::AppController", "The folder %1 does not exist.")
                .arg(QDir::toNativeSeparators(gone));
        check(
            QStringLiteral("U049 ST-U049-4 Import Folder on a folder that does not exist says it is missing"),
            notes.size() == 1 && notes.at(0) == want,
            QStringLiteral("notices: %1").arg(notes.join(QStringLiteral(" | "))));
    }
    disconnect(nc);
    QMetaObject::invokeMethod(window_, "closeDialogs");
}

} // namespace fkapp
