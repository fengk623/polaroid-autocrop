// Self-test checks for the deferred low-severity QML defects (U050, BUGLOG A-Q-L3/L7/L8/L9/L10/L13/L14, ST-1,
// ST-INT-10). Each check failed before its fix (red output in the BUGLOG row and the commit message).
#include "AppController.hpp"
#include "SelfTest.hpp"
#include "util.hpp"

#include <QAbstractItemModel>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QJSEngine>
#include <QJSValue>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSet>
#include <QUrl>

#include <cmath>
#include <functional>

namespace fkapp {

namespace {
void settle(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}
bool spin(const std::function<bool()>& cond, int ms) {
    QElapsedTimer t;
    t.start();
    while (!cond()) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        if (t.elapsed() > ms) return false;
    }
    return true;
}
QRectF sceneRect(const QQuickItem* i) {
    return i ? i->mapRectToScene(QRectF(0, 0, i->width(), i->height())) : QRectF();
}
bool shownOnScreen(const QQuickItem* i) {
    for (const QQuickItem* p = i; p; p = p->parentItem())
        if (!p->isVisible() || p->opacity() <= 0.001) return false;
    return i && i->width() > 0 && i->height() > 0;
}
/// The item's `Accessible` attached object (a QObject child of the item once QML set any Accessible
/// property).
QObject* accessibleOf(const QQuickItem* i) {
    if (!i) return nullptr;
    for (QObject* c : i->children())
        if (qstrcmp(c->metaObject()->className(), "QQuickAccessibleAttached") == 0) return c;
    return nullptr;
}
/// A readable name for a report: the nearest objectNames up the tree, and the QML type.
QString where(const QQuickItem* i) {
    QStringList parts;
    for (const QQuickItem* p = i; p && parts.size() < 3; p = p->parentItem())
        if (!p->objectName().isEmpty()) parts.prepend(p->objectName());
    QString type = QString::fromLatin1(i->metaObject()->className()).section(QLatin1String("_QML"), 0, 0);
    return parts.join(QLatin1Char('/')) + QLatin1Char(':') + type;
}
QStringList filesIn(const QString& dir, const QString& pattern) {
    QStringList out;
    for (const QString& f : QDir(dir).entryList({pattern}, QDir::Files, QDir::Name))
        out << QDir(dir).filePath(f);
    return out;
}
int roleOf(const QAbstractItemModel* m, const char* name) {
    if (!m) return -1;
    const auto roles = m->roleNames();
    for (auto it = roles.begin(); it != roles.end(); ++it)
        if (it.value() == name) return it.key();
    return -1;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------
// behaviour (full run and --scenario lows)
// ---------------------------------------------------------------------------------------------------------
void SelfTest::runLows() {
    const QString base = QDir(dir_).filePath(QStringLiteral("lows"));
    QDir(base).removeRecursively();
    QDir().mkpath(base);
    QMetaObject::invokeMethod(window_, "closeDialogs");
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    auto press = [&](int k, const QString& text) {
        key(k, Qt::NoModifier, true, text);
        key(k, Qt::NoModifier, false, text);
        settle(60);
    };
    auto scanNamed = [&](const QString& name) -> const fk::ScanRecord* {
        for (const auto& s : app_->project().scans)
            if (QFileInfo(toQ(s.path)).fileName() == name) return &s;
        return nullptr;
    };

    // a project with two copies of the scan: a.tif first, b.tif second
    app_->newProject();
    app_->waitIdle(300000);
    const QString fa = QDir(base).filePath(QStringLiteral("a.tif")),
                  fb = QDir(base).filePath(QStringLiteral("b.tif"));
    const bool copied = QFile::copy(scan_, fa) && QFile::copy(scan_, fb);
    app_->importScans({QUrl::fromLocalFile(fa).toString(), QUrl::fromLocalFile(fb).toString()});
    app_->waitIdle(300000);
    settle(300);
    const fk::ScanRecord* sa = scanNamed(QStringLiteral("a.tif"));
    const fk::ScanRecord* sb = scanNamed(QStringLiteral("b.tif"));
    const bool ready = copied && sa && sb && !sa->items.empty() && !sb->items.empty();
    const QString idA = sa ? toQ(sa->scanId) : QString(), idB = sb ? toQ(sb->scanId) : QString();
    QString printB = sb && !sb->items.empty() ? toQ(sb->items.front().itemId) : QString();

    // ---- A-Q-L8: the Method combo keeps the chosen template when another template is saved or deleted
    {
        QQuickItem* combo = findItem(QStringLiteral("methodCombo"));
        const QString tA = QStringLiteral("Lows A"), tB = QStringLiteral("Lows B");
        app_->deleteTemplate(tA);
        app_->deleteTemplate(tB);
        if (ready) app_->selectScan(idB);
        settle(150);
        const bool savedA = app_->saveTemplate(tA);
        settle(150);
        int index = -1;
        if (combo)
            QMetaObject::invokeMethod(combo, "indexOfValue", Q_RETURN_ARG(int, index), Q_ARG(QVariant, tA));
        // what a pick in the popup does: the index, then activated()
        if (combo && index > 0) {
            combo->setProperty("currentIndex", index);
            QMetaObject::invokeMethod(combo, "activated", Q_ARG(int, index));
        }
        settle(100);
        auto chosen = [&] {
            return combo ? combo->property("currentValue").toString() : QStringLiteral("(none)");
        };
        const QString picked = chosen();
        const bool savedB = app_->saveTemplate(tB);
        settle(150);
        const QString afterSave = chosen();
        app_->deleteTemplate(tB);
        settle(150);
        const QString afterDelete = chosen();
        check(
            QStringLiteral("A-Q-L8 the Method combo keeps the chosen template when another template is saved "
                           "or deleted"),
            ready && combo && savedA && savedB && picked == tA && afterSave == tA && afterDelete == tA,
            QStringLiteral(
                "picked \"%1\", after saving another \"%2\", after deleting it \"%3\" (saved %4/%5)")
                .arg(picked, afterSave, afterDelete)
                .arg(savedA)
                .arg(savedB));
        app_->deleteTemplate(tA);
        settle(100);
    }

    // ---- A-Q-L7: the filmstrip's current cell follows a model reset that keeps the current print
    {
        QQuickItem* list = findItem(QStringLiteral("filmstripList"));
        auto* items = qobject_cast<QAbstractItemModel*>(app_->itemsObj());
        if (ready) {
            app_->selectScan(idB);
            app_->selectItem(printB);
        }
        settle(200);
        auto modelIndex = [&] {
            int i = -1;
            if (items)
                QMetaObject::invokeMethod(items, "indexOf", Q_RETURN_ARG(int, i), Q_ARG(QString, printB));
            return i;
        };
        const int before = list ? list->property("currentIndex").toInt() : -2;
        const int modelBefore = modelIndex();
        const bool removed = ready && app_->removeScan(idA); // the prints before the current one go
        settle(300);
        const int after = list ? list->property("currentIndex").toInt() : -2;
        const int modelAfter = modelIndex();
        check(QStringLiteral(
                  "A-Q-L7 the filmstrip's current index follows a model reset that keeps the current "
                  "print (an earlier scan removed)"),
              ready && list && removed && app_->currentItemId() == printB && before == modelBefore &&
                  after == modelAfter && modelAfter != modelBefore,
              QStringLiteral("current print kept %1; list index %2 → %3, the print's row %4 → %5")
                  .arg(app_->currentItemId() == printB)
                  .arg(before)
                  .arg(after)
                  .arg(modelBefore)
                  .arg(modelAfter));

        // the library single view's strip: the grid list is reset (an earlier scan removed) while the print
        // shown stays; neither the view settings nor the shown print change
        const QString folder = makeLibrary(3, QDir(base).filePath(QStringLiteral("l7-lib")));
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
        window_->setProperty("homeShown", false);
        const bool opened = !folder.isEmpty() && app_->openLibrary(folder);
        app_->waitIdle(300000);
        settle(300);
        auto* grid = qobject_cast<QAbstractItemModel*>(app_->property("libraryGrid").value<QObject*>());
        QString shownId, firstScanId;
        if (opened && grid && app_->project().scans.size() == 3) {
            firstScanId = toQ(app_->project().scans.front().scanId);
            const QString lastScan = toQ(app_->project().scans.back().scanId);
            for (int r = 0; r < grid->rowCount(); ++r) {
                QString id;
                QMetaObject::invokeMethod(grid, "idAt", Q_RETURN_ARG(QString, id), Q_ARG(int, r));
                for (const auto& it : app_->project().scans.back().items)
                    if (toQ(it.itemId) == id && shownId.isEmpty()) shownId = id;
            }
            Q_UNUSED(lastScan);
            app_->librarySelect(shownId, false, false);
            app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("single"));
        }
        settle(400);
        QQuickItem* lib = findItem(QStringLiteral("libraryFilmstripList"));
        auto gridIndex = [&] {
            int i = -1;
            if (grid)
                QMetaObject::invokeMethod(grid, "indexOf", Q_RETURN_ARG(int, i), Q_ARG(QString, shownId));
            return i;
        };
        const QString stripId0 =
            lib && lib->parentItem() ? lib->parentItem()->property("currentId").toString() : QString();
        const int lb = lib ? lib->property("currentIndex").toInt() : -2, gb = gridIndex();
        const bool libRemoved = !firstScanId.isEmpty() && app_->removeScan(firstScanId);
        app_->waitIdle(300000);
        settle(400);
        const QString stripId1 =
            lib && lib->parentItem() ? lib->parentItem()->property("currentId").toString() : QString();
        const int la = lib ? lib->property("currentIndex").toInt() : -2, ga = gridIndex();
        check(
            QStringLiteral("A-Q-L7 the library filmstrip's current index follows a list reset that keeps the "
                           "print shown (an earlier scan removed)"),
            opened && lib && libRemoved && !shownId.isEmpty() && stripId1 == shownId && lb == gb &&
                la == ga && ga != gb,
            QStringLiteral("shown print %1 → %2 (%3); strip index %4 → %5, the print's row %6 → %7")
                .arg(stripId0 == shownId)
                .arg(stripId1 == shownId)
                .arg(shownId.isEmpty() ? QStringLiteral("none") : QStringLiteral("set"))
                .arg(lb)
                .arg(la)
                .arg(gb)
                .arg(ga));
        app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("grid"));
        app_->newProject();
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
        settle(200);
        // the edit project again (the later checks use b.tif's print)
        app_->importScans({QUrl::fromLocalFile(fb).toString()});
        app_->waitIdle(300000);
        settle(300);
        sb = scanNamed(QStringLiteral("b.tif"));
        printB = sb && !sb->items.empty() ? toQ(sb->items.front().itemId) : QString();
        if (sb) app_->selectScan(toQ(sb->scanId));
        settle(200);
    }

    // ---- A-Q-L9: Y toggles the compare split only on a print with a relinked graded file
    {
        QQuickItem* canvas = qobject_cast<QQuickItem*>(findCanvas());
        if (ready) app_->selectItem(printB);
        settle(100);
        const bool unlinked = app_->currentItemView().value("relinked").toBool() == false;
        if (canvas) {
            canvas->setProperty("mode", QStringLiteral("composite"));
            canvas->setProperty("compare", false);
            canvas->forceActiveFocus();
        }
        settle(100);
        press(Qt::Key_Y, QStringLiteral("y"));
        const bool unlinkedToggled = canvas && canvas->property("compare").toBool();
        if (canvas) canvas->setProperty("compare", false);
        // export the image area and give it back unchanged: now the print has a graded file
        const QString exportDir = app_->settings().value("exportFolder").toString();
        const QStringList before = filesIn(exportDir, QStringLiteral("*_EDIT_v*.tif"));
        app_->exportImageAreas({printB});
        app_->waitIdle(300000);
        QStringList made = filesIn(exportDir, QStringLiteral("*_EDIT_v*.tif"));
        for (const QString& f : before)
            made.removeAll(f);
        QVariantList rows;
        auto rc =
            connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
        if (made.size() == 1) app_->relinkFiles({made.first()});
        app_->waitIdle(300000);
        disconnect(rc);
        app_->applyRelink(rows);
        const QString relinkNote =
            rows.isEmpty() ? QStringLiteral("no result") : rows.first().toMap().value("message").toString();
        QMetaObject::invokeMethod(window_, "closeDialogs");
        settle(200);
        const bool linked = app_->currentItemView().value("relinked").toBool();
        if (canvas) {
            canvas->setProperty("mode", QStringLiteral("composite"));
            canvas->forceActiveFocus();
        }
        settle(100);
        press(Qt::Key_Y, QStringLiteral("y"));
        const bool on = canvas && canvas->property("compare").toBool();
        press(Qt::Key_Y, QStringLiteral("y"));
        const bool off = canvas && !canvas->property("compare").toBool();
        check(QStringLiteral(
                  "A-Q-L9 Y toggles the compare split only on a print with a relinked graded file (the "
                  "button is disabled otherwise)"),
              ready && canvas && unlinked && !unlinkedToggled && linked && on && off,
              QStringLiteral("no graded file: Y turned the split %1; relinked %2 (%5): Y on %3, off %4")
                  .arg(unlinkedToggled ? QStringLiteral("on") : QStringLiteral("off"))
                  .arg(linked)
                  .arg(on)
                  .arg(off)
                  .arg(relinkNote));
        if (canvas) {
            canvas->setProperty("compare", false);
            canvas->setProperty("mode", QStringLiteral("scan"));
        }
    }

    // ---- ST-1: a toast's action button runs its own toast's action after an earlier toast went away
    {
        QQuickItem* toasts = findItem(QStringLiteral("toasts"));
        QQmlEngine* engine = toasts ? qmlEngine(toasts) : nullptr;
        QObject marker;
        QString ran;
        bool clicked = false;
        int shownCount = 0;
        if (toasts && engine) {
            auto shown = [&] {
                QList<QQuickItem*> out;
                for (QQuickItem* t : toasts->childItems())
                    if (t->objectName() == QLatin1String("toast") && t->isVisible()) out << t;
                return out;
            };
            for (int guard = 0; guard < 10 && !shown().isEmpty(); ++guard) {
                QMetaObject::invokeMethod(toasts, "dismiss",
                                          Q_ARG(QVariant, shown().first()->property("index")));
                settle(30);
            }
            QJSValue m = engine->newQObject(&marker);
            QQmlEngine::setObjectOwnership(&marker, QQmlEngine::CppOwnership);
            const QJSValue make = engine->evaluate(QStringLiteral(
                "(function(m, name) { return function() { m.objectName = m.objectName + name } })"));
            const QJSValue actA = make.call({m, QStringLiteral("A")});
            const QJSValue actB = make.call({m, QStringLiteral("B")});
            QMetaObject::invokeMethod(toasts, "push", Q_ARG(QVariant, QStringLiteral("Toast A")),
                                      Q_ARG(QVariant, QStringLiteral("warning")),
                                      Q_ARG(QVariant, QVariant::fromValue(actA)),
                                      Q_ARG(QVariant, QStringLiteral("Do A")));
            QMetaObject::invokeMethod(toasts, "push", Q_ARG(QVariant, QStringLiteral("Toast B")),
                                      Q_ARG(QVariant, QStringLiteral("warning")),
                                      Q_ARG(QVariant, QVariant::fromValue(actB)),
                                      Q_ARG(QVariant, QStringLiteral("Do B")));
            settle(100);
            // the first toast goes (closed by the user): the second one moves up to row 0
            QList<QQuickItem*> now = shown();
            if (!now.isEmpty())
                QMetaObject::invokeMethod(toasts, "dismiss", Q_ARG(QVariant, now.first()->property("index")));
            settle(100);
            now = shown();
            shownCount = static_cast<int>(now.size());
            QQuickItem* button = nullptr;
            if (now.size() == 1)
                for (QQuickItem* c : now.first()->findChildren<QQuickItem*>())
                    if (c->objectName() == QLatin1String("toastAction") && c->isVisible()) button = c;
            clicked = button && click(button);
            settle(100);
            ran = marker.objectName();
            for (QQuickItem* t : shown())
                QMetaObject::invokeMethod(toasts, "dismiss", Q_ARG(QVariant, t->property("index")));
        }
        check(
            QStringLiteral("ST-1 a toast's action button runs its own toast's action after an earlier toast "
                           "went away (rows move up)"),
            toasts && clicked && shownCount == 1 && ran == QLatin1String("B"),
            QStringLiteral("%1 toast left, button clicked %2, actions run: \"%3\" (expected \"B\")")
                .arg(shownCount)
                .arg(clicked)
                .arg(ran));
    }

    // ---- A-Q-L14: hover and focus states (zoom field, FkSpin, home card, About link)
    runLowsStates();

    // ---- A-Q-L13: accessible names for every click target (edit workspace, home page, library)
    runLowsAccessibility(base);

    // ---- ST-INT-10: a filmstrip cell created again after its thumbnail got a new revision out of view
    runLowsThumbRevision(base);

    app_->newProject();
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    settle(200);
}

void SelfTest::runLowsStates() {
    // a control shows a state when its pixels change: grab the item's rectangle before and after
    auto grab = [&](QQuickItem* i) {
        settle(80);
        const QImage w = window_->grabWindow();
        const qreal dpr = window_->effectiveDevicePixelRatio();
        const QRectF r = sceneRect(i).adjusted(-3, -3, 3, 3); // the focus ring is drawn just outside
        return w.copy(QRectF(r.x() * dpr, r.y() * dpr, r.width() * dpr, r.height() * dpr).toAlignedRect());
    };
    auto away = [&] {
        hover(window_->contentItem(), QPointF(window_->width() - 2, window_->height() - 2));
        settle(50);
    };
    QStringList missing, seen;
    auto state = [&](const QString& what, bool changed) { (changed ? seen : missing) << what; };
    app_->newProject();
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    settle(200);

    // the zoom field: hover, pressed, keyboard focus
    if (QQuickItem* zoom = findItem(QStringLiteral("zoomField")); zoom && shownOnScreen(zoom)) {
        away();
        const QImage rest = grab(zoom);
        hover(zoom, QPointF(zoom->width() / 2, zoom->height() / 2));
        const QImage hovered = grab(zoom);
        mouse(zoom, QPointF(zoom->width() / 2, zoom->height() / 2), QEvent::MouseButtonPress);
        const QImage pressed = grab(zoom);
        // released outside: no click (no menu)
        mouse(zoom, QPointF(zoom->width() / 2, zoom->height() + 200), QEvent::MouseMove);
        mouse(zoom, QPointF(zoom->width() / 2, zoom->height() + 200), QEvent::MouseButtonRelease);
        away();
        zoom->forceActiveFocus(Qt::TabFocusReason);
        const QImage focused = grab(zoom);
        const QString focusNote = QStringLiteral("zoom field active focus %1, visual focus %2")
                                      .arg(zoom->hasActiveFocus())
                                      .arg(zoom->property("visualFocus").toBool());
        window_->contentItem()->forceActiveFocus();
        QMetaObject::invokeMethod(window_, "closeDialogs");
        state(QStringLiteral("zoom field hover"), hovered != rest);
        state(QStringLiteral("zoom field pressed"), pressed != hovered && pressed != rest);
        state(QStringLiteral("zoom field focus"), focused != rest);
        seen << focusNote;
    } else {
        missing << QStringLiteral("zoom field (not shown)");
    }

    // FkSpin − / +: hover (the prints-per-scan field, manual count)
    const bool autoCount = app_->settings().value("autoCount").toBool();
    app_->setSetting(QStringLiteral("autoCount"), false);
    settle(100);
    if (QQuickItem* spin = findItem(QStringLiteral("countSpin")); spin && shownOnScreen(spin)) {
        scrollIntoView(spin);
        away();
        const QImage rest = grab(spin);
        hover(spin, QPointF(spin->width() - 8, spin->height() / 2)); // over +
        const QImage overUp = grab(spin);
        hover(spin, QPointF(8, spin->height() / 2)); // over −
        const QImage overDown = grab(spin);
        away();
        state(QStringLiteral("FkSpin + hover"), overUp != rest);
        state(QStringLiteral("FkSpin − hover"), overDown != rest && overDown != overUp);
    } else {
        missing << QStringLiteral("FkSpin (not shown)");
    }
    app_->setSetting(QStringLiteral("autoCount"), autoCount);

    // the About dialog's link: a pointing hand over the link
    QMetaObject::invokeMethod(window_, "showAbout");
    settle(300);
    QQuickItem* link = findItem(QStringLiteral("aboutLink"));
    if (!link)
        link = findItemIf([](QQuickItem* i) {
            return i->isVisible() && i->inherits("QQuickText") &&
                   i->property("text").toString().contains(QLatin1String("<a href"));
        });
    if (link && shownOnScreen(link)) {
        hover(link, QPointF(link->width() / 2, link->height() / 2));
        settle(80);
        const bool hand = window_->cursor().shape() == Qt::PointingHandCursor;
        away();
        state(QStringLiteral("About link pointing hand"), hand);
    } else {
        missing << QStringLiteral("About link (not shown)");
    }
    QMetaObject::invokeMethod(window_, "closeDialogs");
    settle(150);

    check(QStringLiteral("A-Q-L14 hover, pressed and focus states: zoom field, FkSpin − / +, About link"),
          missing.isEmpty(),
          QStringLiteral("missing: %1; shown: %2")
              .arg(missing.isEmpty() ? QStringLiteral("none") : missing.join(QStringLiteral(", ")),
                   seen.join(QStringLiteral(", "))));
}

void SelfTest::runLowsAccessibility(const QString& base) {
    // A click target (an enabled MouseArea that takes the left button, or a TapHandler) is named when it, its
    // parent or its grandparent — no more than four times its area, so a row of stars does not name each star
    // — has an Accessible role and name, or is a button with a text (Qt names those from the text). It is
    // reachable from the keyboard when the named item or the target takes Tab focus, or sits in a list or
    // grid view (their keys move the current cell).
    QStringList unnamed, noKeys;
    int targets = 0;
    auto namedOf = [](QQuickItem* t) -> QQuickItem* {
        const double area = std::max(1.0, t->width() * t->height());
        QQuickItem* p = t;
        for (int up = 0; up < 3 && p; ++up, p = p->parentItem()) {
            if (p->width() * p->height() > 4.0 * area + 1) break;
            if (QObject* a = accessibleOf(p);
                a && a->property("role").toInt() != 0 && !a->property("name").toString().trimmed().isEmpty())
                return p;
            if (p->inherits("QQuickAbstractButton") && !p->property("text").toString().trimmed().isEmpty())
                return p;
            // a control supplies its own role (button, list item…): a name is enough
            if (QObject* a = accessibleOf(p);
                a && p->inherits("QQuickControl") && !a->property("name").toString().trimmed().isEmpty())
                return p;
        }
        return nullptr;
    };
    auto inView = [](QQuickItem* t) {
        for (QQuickItem* p = t->parentItem(); p; p = p->parentItem())
            if (p->inherits("QQuickItemView")) return true;
        return false;
    };
    auto takesTab = [](QQuickItem* from, QQuickItem* to) {
        for (QQuickItem* p = from; p; p = p->parentItem()) {
            if (p->activeFocusOnTab()) return true;
            if (p == to) break;
        }
        return false;
    };
    // pointer conveniences over a control that has its own name and keys: the rail and filmstrip grips (the
    // edge strips and View menu fold and size them), a number field's drag area and its label's double-click
    // reset (the field itself is typed in; Reset in the section menu), the loupe's picture (Z / Space /
    // arrows)
    const QSet<QString> conveniences{QStringLiteral("leftRailGrip"),  QStringLiteral("rightRailGrip"),
                                     QStringLiteral("filmstripGrip"), QStringLiteral("libraryFilmstripGrip"),
                                     QStringLiteral("scrubArea"),     QStringLiteral("fieldLabelArea"),
                                     QStringLiteral("loupeStage")};
    auto convenience = [&](QQuickItem* t) {
        QQuickItem* p = t;
        for (int up = 0; up < 3 && p; ++up, p = p->parentItem())
            if (conveniences.contains(p->objectName())) return true;
        return false;
    };
    QSet<QString> reported;
    auto inspect = [&](const QString& screen) {
        settle(250);
        findItemIf([&](QQuickItem* i) {
            QList<QQuickItem*> found;
            if (i->inherits("QQuickMouseArea") && i->isEnabled() &&
                (i->property("acceptedButtons").toInt() & Qt::LeftButton))
                found << i;
            for (QObject* c : i->children())
                if (c->inherits("QQuickTapHandler") && c->property("enabled").toBool()) found << i;
            for (QQuickItem* t : found) {
                if (!shownOnScreen(t) || t->width() < 4 || t->height() < 4 || convenience(t)) continue;
                if (!QRectF(0, 0, window_->width(), window_->height()).intersects(sceneRect(t))) continue;
                ++targets;
                QQuickItem* named = namedOf(t);
                const QString w = where(named ? named : t);
                if (!named) {
                    if (!reported.contains(QStringLiteral("n ") + w))
                        unnamed << screen + QStringLiteral(": ") + w;
                    reported.insert(QStringLiteral("n ") + w);
                } else if (!takesTab(t, named) && !takesTab(named, nullptr) && !inView(named)) {
                    if (!reported.contains(QStringLiteral("k ") + w))
                        noKeys << screen + QStringLiteral(": ") + w;
                    reported.insert(QStringLiteral("k ") + w);
                }
            }
            return false;
        });
    };

    // the edit workspace with a print (left rail, right rail tabs, filmstrip, top bar); frame colour custom
    app_->newProject();
    const QString scan = QDir(base).filePath(QStringLiteral("a11y.tif"));
    QFile::remove(scan);
    QFile::copy(scan_, scan);
    app_->importScans({QUrl::fromLocalFile(scan).toString()});
    app_->waitIdle(300000);
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    const QVariant colourSource = app_->settings().value("frameColorSource");
    app_->setSetting(QStringLiteral("frameColorSource"), QStringLiteral("custom"));
    expandSections(true);
    for (int tab = 0; tab < 3; ++tab) {
        app_->setSetting(QStringLiteral("rightTab"), tab);
        inspect(QStringLiteral("edit tab %1").arg(tab));
    }
    app_->setSetting(QStringLiteral("rightTab"), 0);
    app_->setSetting(QStringLiteral("frameColorSource"), colourSource);

    // a library: grid with the info panel and the folders, the single view, the home page with its card
    const QString folder = makeLibrary(2, QDir(base).filePath(QStringLiteral("a11y-lib")));
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    window_->setProperty("homeShown", false);
    const bool opened = !folder.isEmpty() && app_->openLibrary(folder);
    app_->waitIdle(300000);
    expandSections(true);
    if (opened) {
        const QStringList ids = [&] {
            QStringList out;
            if (auto* grid =
                    qobject_cast<QAbstractItemModel*>(app_->property("libraryGrid").value<QObject*>()))
                for (int r = 0; r < grid->rowCount(); ++r) {
                    QString id;
                    QMetaObject::invokeMethod(grid, "idAt", Q_RETURN_ARG(QString, id), Q_ARG(int, r));
                    out << id;
                }
            return out;
        }();
        if (!ids.isEmpty()) app_->librarySelect(ids.first(), false, false);
        inspect(QStringLiteral("library grid"));
        app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("single"));
        inspect(QStringLiteral("library single"));
        app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("grid"));
        window_->setProperty("homeShown", true);
        inspect(QStringLiteral("home"));
        window_->setProperty("homeShown", false);
    }
    expandSections(false);
    check(
        QStringLiteral("A-Q-L13 every click target has an accessible name and role and is reachable from the "
                       "keyboard (edit workspace, library grid and single view, home page)"),
        opened && targets > 0 && unnamed.isEmpty() && noKeys.isEmpty(),
        QStringLiteral("%1 targets; no name: %2; no keyboard: %3")
            .arg(targets)
            .arg(unnamed.isEmpty() ? QStringLiteral("none") : unnamed.join(QStringLiteral("; ")),
                 noKeys.isEmpty() ? QStringLiteral("none") : noKeys.join(QStringLiteral("; "))));
    app_->newProject();
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    settle(200);
}

void SelfTest::runLowsThumbRevision(const QString& base) {
    // A library of 40 scans whose thumbnails come from the disk cache. The first cells are shown,
    // the strip scrolls to its end (their delegates go), the first scan is read (its thumbnails get a new
    // revision while out of view), the strip scrolls back: every frame of the way back is sampled after the
    // scene graph sync — what is drawn — and a cell whose print was shown before must never be drawn empty.
    const QString folder = makeLibrary(40, QDir(base).filePath(QStringLiteral("rev-lib")));
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    window_->setProperty("homeShown", false);
    const bool opened = !folder.isEmpty() && app_->openLibrary(folder);
    app_->waitIdle(300000);
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    settle(500);
    QQuickItem* list = findItem(QStringLiteral("filmstripList"));
    auto thumbs = [&] {
        QList<QQuickItem*> out;
        findItemIf([&](QQuickItem* i) {
            if (i->objectName() == QLatin1String("filmstripThumb") && list && list->isAncestorOf(i)) out << i;
            return false;
        });
        return out;
    };
    auto keyOf = [](QQuickItem* img) { return img->property("source").toUrl().toString(QUrl::RemoveQuery); };
    // the second scan's prints, as shown at the start of the strip (the first scan was imported for real and
    // its picture may be in memory already: reading it would give no new revision)
    QString firstScan;
    if (app_->project().scans.size() > 1) firstScan = toQ(app_->project().scans[1].scanId);
    auto cellOf = [](QQuickItem* img) -> QQuickItem* {
        for (QQuickItem* p = img; p; p = p->parentItem())
            if (p->objectName() == QLatin1String("filmstripCell")) return p;
        return nullptr;
    };
    auto cellScan = [](QQuickItem* img) {
        for (QQuickItem* p = img; p; p = p->parentItem())
            if (p->objectName() == QLatin1String("filmstripCell")) return p->property("scanId").toString();
        return QString();
    };
    if (list) list->setProperty("contentX", 0);
    QSet<QString> firstKeys;
    QHash<QString, QString> urlsAtStart;
    // (until a print of that scan is there: on a busy machine three thumbnails of the first scan, or the
    // cells before the strip had its place, were ready long before)
    const bool shownAtStart = spin(
        [&] {
            firstKeys.clear();
            urlsAtStart.clear();
            int ready = 0;
            const QRectF listRect = sceneRect(list);
            for (QQuickItem* img : thumbs()) {
                if (img->property("status").toInt() != 1) continue;
                ++ready;
                // not the current print: a list view keeps the current item's delegate however far it scrolls
                if (listRect.intersects(sceneRect(img)) && cellScan(img) == firstScan && cellOf(img) &&
                    !cellOf(img)->property("current").toBool()) {
                    firstKeys.insert(keyOf(img));
                    urlsAtStart.insert(keyOf(img), img->property("source").toUrl().toString());
                }
            }
            return ready >= 3 && !firstKeys.isEmpty();
        },
        20000);
    // to the end: the first cells' delegates go (AGENTS.md T22: deleted as the running event loop would)
    auto flushDeletes = [] { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); };
    if (list) {
        QMetaObject::invokeMethod(list, "positionViewAtEnd");
        settle(400);
        flushDeletes();
        settle(50);
    }
    const QString atEnd = list ? QStringLiteral("x %1 of %2, %3 cells, %4 thumbnails alive")
                                     .arg(list->property("contentX").toDouble(), 0, 'f', 0)
                                     .arg(list->property("contentWidth").toDouble(), 0, 'f', 0)
                                     .arg(list->property("count").toInt())
                                     .arg(thumbs().size())
                               : QString();
    bool gone = true; // their delegates were destroyed (not only scrolled out of view)
    for (QQuickItem* img : thumbs())
        if (firstKeys.contains(keyOf(img))) gone = false;
    // the first scan is read: its print thumbnails get a new revision while out of view
    auto* items = qobject_cast<QAbstractItemModel*>(app_->itemsObj());
    const int thumbRole = roleOf(items, "thumb");
    auto revisedCount = [&] {
        int n = 0;
        if (!items) return 0;
        for (int r = 0; r < items->rowCount(); ++r) {
            const QString url = items->data(items->index(r, 0), thumbRole).toString();
            const QString k = QUrl(url).toString(QUrl::RemoveQuery);
            if (urlsAtStart.contains(k) && urlsAtStart.value(k) != url) ++n;
        }
        return n;
    };
    // the first scan opened (its picture read): the strip is held at its end meanwhile (selecting a print
    // would bring it into view)
    if (!firstScan.isEmpty()) app_->selectScan(firstScan);
    auto holdAtEnd = [&] {
        if (list) QMetaObject::invokeMethod(list, "positionViewAtEnd");
    };
    holdAtEnd();
    const bool revised = spin(
        [&] {
            holdAtEnd();
            return revisedCount() > 0 && app_->canvasScan().ready;
        },
        60000);
    for (int i = 0; i < 20; ++i) {
        holdAtEnd();
        settle(20);
    }
    app_->waitIdle(300000);
    holdAtEnd();
    settle(200);
    flushDeletes();
    settle(50);
    // the opened scan's first print is current now: its delegate is kept, the others' are not
    for (QQuickItem* img : thumbs())
        if (cellOf(img) && cellOf(img)->property("current").toBool()) firstKeys.remove(keyOf(img));
    for (QQuickItem* img : thumbs())
        if (firstKeys.contains(keyOf(img))) gone = false;
    // back to the start, sampling what every frame draws
    int frames = 0, empties = 0;
    QStringList emptyKeys;
    QHash<QQuickItem*, bool> everReady;
    auto sample = [&] {
        ++frames;
        for (QQuickItem* img : thumbs()) {
            const QString k = keyOf(img);
            if (!firstKeys.contains(k) || !shownOnScreen(img)) continue;
            const int status = img->property("status").toInt();
            if (status == 1) everReady[img] = true;
            const bool picture =
                status == 1 ||
                (status == 2 && img->property("retainWhileLoading").toBool() && everReady.value(img));
            if (!picture) {
                ++empties;
                if (!emptyKeys.contains(k.section(QLatin1Char('/'), -1)))
                    emptyKeys << k.section(QLatin1Char('/'), -1);
            }
        }
    };
    auto c = connect(window_, &QQuickWindow::afterSynchronizing, this, sample, Qt::DirectConnection);
    if (list) {
        QMetaObject::invokeMethod(list, "positionViewAtBeginning");
        list->update();
        window_->contentItem()->update();
    }
    settle(600);
    disconnect(c);
    int readyAtEnd = 0;
    for (QQuickItem* img : thumbs())
        if (firstKeys.contains(keyOf(img)) && img->property("status").toInt() == 1) ++readyAtEnd;
    check(QStringLiteral(
              "ST-INT-10 a filmstrip cell created again after its thumbnail got a new revision out of "
              "view is never drawn empty (every frame sampled)"),
          opened && list && shownAtStart && !firstKeys.isEmpty() && gone && revised && frames > 0 &&
              empties == 0 && readyAtEnd > 0,
          QStringLiteral(
              "%1 prints shown at the start, delegates gone at the end %2, revised %3; %4 frames back, "
              "%5 empty cell samples (%6), %7 drawn at the end; at the end: %8")
              .arg(firstKeys.size())
              .arg(gone)
              .arg(revisedCount())
              .arg(frames)
              .arg(empties)
              .arg(emptyKeys.mid(0, 4).join(QStringLiteral(", ")))
              .arg(readyAtEnd)
              .arg(atEnd));
    app_->newProject();
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    settle(200);
}

// ---------------------------------------------------------------------------------------------------------
// text fit (text scenario: the process's language and scale; also in the full run)
// ---------------------------------------------------------------------------------------------------------
void SelfTest::runLowsText() {
    const QString base = QDir(dir_).filePath(QStringLiteral("lows-text"));
    QDir(base).removeRecursively();
    QDir().mkpath(base);
    QMetaObject::invokeMethod(window_, "closeDialogs");
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    const QSize size0 = window_->size();

    // ---- A-Q-L3: a damaged scan's "Cannot read scan" card keeps its text inside, at the smallest window
    {
        const QString damaged = QDir(base).filePath(QStringLiteral(
            "a scan whose file was cut short while it was copied from the scanner to this folder.tif"));
        bool written = false;
        {
            QFile in(scan_), out(damaged);
            if (in.open(QIODevice::ReadOnly) && out.open(QIODevice::WriteOnly))
                written = out.write(in.read(4000000)) == 4000000;
        }
        app_->newProject();
        app_->importScans({QUrl::fromLocalFile(damaged).toString()});
        app_->waitIdle(300000);
        window_->resize(window_->minimumWidth() > 0 ? window_->minimumWidth() : 1100, 640);
        settle(400);
        if (!app_->project().scans.empty()) app_->selectScan(toQ(app_->project().scans.front().scanId));
        spin([&] { return app_->canvasScan().state == QLatin1String("error"); }, 60000);
        settle(400);
        QQuickItem* card = findItem(QStringLiteral("canvasStatusCard"));
        QQuickItem* text = findItem(QStringLiteral("canvasStatusText"));
        const QString state = app_->canvasScan().state;
        const QRectF cr = sceneRect(card), tr = sceneRect(text);
        QQuickItem* area = card ? card->parentItem() : nullptr;
        const QRectF ar = sceneRect(area);
        // the drawn text: its painted width, centred in the item as laid out
        const double painted = text ? text->property("contentWidth").toDouble() : 0;
        const QRectF drawn(tr.center().x() - painted / 2, tr.y(), painted,
                           text ? text->property("contentHeight").toDouble() : 0);
        const QString shown = text ? text->property("text").toString() : QString();
        const QString error = app_->canvasScan().error;
        const bool inside = card && text && shownOnScreen(card) && !error.isEmpty() &&
                            shown.contains(error) && cr.contains(drawn.adjusted(1, 1, -1, -1)) &&
                            ar.contains(cr.adjusted(1, 1, -1, -1));
        snapshot(QStringLiteral("A-Q-L3-status-card"));
        check(QStringLiteral(
                  "A-Q-L3 a damaged scan's \"Cannot read scan\" card keeps its long text inside the card "
                  "(wrapped) at the smallest window"),
              written && state == QLatin1String("error") && inside,
              QStringLiteral("state %1, card \"%9\"; card %2–%3 in the canvas %4–%5; text %6 px drawn %7–%8")
                  .arg(state)
                  .arg(cr.left(), 0, 'f', 0)
                  .arg(cr.right(), 0, 'f', 0)
                  .arg(ar.left(), 0, 'f', 0)
                  .arg(ar.right(), 0, 'f', 0)
                  .arg(painted, 0, 'f', 0)
                  .arg(drawn.left(), 0, 'f', 0)
                  .arg(drawn.right(), 0, 'f', 0)
                  .arg(shown.left(160)));
        app_->newProject();
        window_->resize(size0);
        settle(200);
    }

    // ---- A-Q-L10: the Geometry segmented control fits its row at the right rail's minimum width
    {
        const QString scan = QDir(base).filePath(QStringLiteral("rail.tif"));
        QFile::copy(scan_, scan);
        app_->importScans({QUrl::fromLocalFile(scan).toString()});
        app_->waitIdle(300000);
        const QVariant rw0 = app_->settings().value("rightRailWidth"),
                       tab0 = app_->settings().value("rightTab");
        app_->setSetting(QStringLiteral("rightRailWidth"), 280);
        app_->setSetting(QStringLiteral("rightTab"), 1);
        expandSections(true);
        settle(300);
        QQuickItem* seg = findItem(QStringLiteral("geometryMode"));
        QQuickItem* rail = findItem(QStringLiteral("rightRail"));
        if (seg) scrollIntoView(seg);
        settle(150);
        const QRectF sr = sceneRect(seg);
        // its row: the nearest ancestor that is narrower than the rail's column (a FieldRow), else the rail
        QQuickItem* row = seg ? seg->parentItem() : nullptr;
        while (row && row->parentItem() && row->objectName().isEmpty() && !row->inherits("QQuickRowLayout"))
            row = row->parentItem();
        const QRectF rr = sceneRect(row), railR = sceneRect(rail);
        QStringList outside;
        if (seg)
            for (QQuickItem* c : seg->findChildren<QQuickItem*>())
                if (shownOnScreen(c) && c->inherits("QQuickText")) {
                    const double cw = c->property("contentWidth").toDouble();
                    const QRectF t = sceneRect(c);
                    if (cw > c->width() + 0.5 || t.right() > sr.right() + 0.5)
                        outside << QStringLiteral("\"%1\" %2/%3 px")
                                       .arg(c->property("text").toString())
                                       .arg(cw, 0, 'f', 0)
                                       .arg(c->width(), 0, 'f', 0);
                }
        const bool fits = seg && rail && shownOnScreen(seg) && sr.right() <= rr.right() + 0.5 &&
                          sr.right() <= railR.right() + 0.5 && outside.isEmpty();
        snapshot(QStringLiteral("A-Q-L10-geometry-280"));
        check(QStringLiteral(
                  "A-Q-L10 the Geometry segmented control fits its row at the 280 px right rail (no cut "
                  "label)"),
              fits,
              QStringLiteral("rail %1 px; control %2–%3, row ends %4, rail ends %5; cut labels: %6")
                  .arg(railR.width(), 0, 'f', 0)
                  .arg(sr.left(), 0, 'f', 0)
                  .arg(sr.right(), 0, 'f', 0)
                  .arg(rr.right(), 0, 'f', 0)
                  .arg(railR.right(), 0, 'f', 0)
                  .arg(outside.isEmpty() ? QStringLiteral("none") : outside.join(QStringLiteral(", "))));
        expandSections(false);
        app_->setSetting(QStringLiteral("rightRailWidth"), rw0);
        app_->setSetting(QStringLiteral("rightTab"), tab0);
        app_->newProject();
        settle(200);
    }
}

} // namespace fkapp
