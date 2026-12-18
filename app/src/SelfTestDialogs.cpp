// Self-test section for F17 U036 (PRD F17 A20–A22, spec §4.14, §4.16, §4.17): dialog buttons in the
// platform's order with Enter / Esc and the destructive default, the home page's cards and keys, relative
// dates, and Tab / Shift+Tab hiding the panels only where the focus is on the picture.
#include "AppController.hpp"
#include "Diagnostics.hpp"
#include "SelfTest.hpp"
#include "util.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJSValue>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSet>
#include <QStyleHints>

#include <functional>

namespace fkapp {

namespace {

void settleFor(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

QString nameOf(QQuickItem* i) {
    if (!i) return QStringLiteral("(none)");
    return i->objectName().isEmpty() ? QString::fromLatin1(i->metaObject()->className()) : i->objectName();
}

/// A QML array returned through QVariant (a QJSValue or a list) as strings.
QStringList plainList(const QVariant& v) {
    if (v.metaType() == QMetaType::fromType<QJSValue>())
        return v.value<QJSValue>().toVariant().toStringList();
    return v.toStringList();
}

bool inside(QQuickItem* ancestor, QQuickItem* i) {
    return ancestor && i && (ancestor == i || ancestor->isAncestorOf(i));
}

} // namespace

void SelfTest::runDialogsHome() {
    auto settle = [] { settleFor(250); };
    auto press = [&](int k, Qt::KeyboardModifiers mods = Qt::NoModifier, const QString& text = {}) {
        key(k, mods, true, text);
        key(k, mods, false, text);
        settle();
    };
    auto focus = [&] { return window_->activeFocusItem(); };
    auto dialogObj = [&](const char* name) {
        return window_->findChild<QObject*>(QString::fromLatin1(name));
    };
    auto shown = [&](QObject* o) { return o && o->property("visible").toBool(); };
    auto itemShown = [&](const QString& name) {
        QQuickItem* i = findItem(name);
        return i && i->isVisible();
    };
    QObject* commands = window_->property("commands").value<QObject*>();
    const QString platform = app_->platform();

    QMetaObject::invokeMethod(window_, "closeDialogs");
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    app_->setSetting(QStringLiteral("showLeftRail"), true);
    app_->setSetting(QStringLiteral("showRightRail"), true);
    app_->setSetting(QStringLiteral("showFilmstrip"), true);
    window_->resize(1440, 900);
    if (app_->project().scans.empty()) {
        app_->importScans({scan_});
        app_->waitIdle(300000);
    }
    settle();

    // ---- A20 the order of every dialog's buttons, both platform orders
    {
        const QList<QQuickItem*> rows =
            window_->findChildren<QQuickItem*>(QStringLiteral("fkButtonRow"), Qt::FindChildrenRecursively);
        QStringList bad;
        int checked = 0;
        auto rolesOf = [](QQuickItem* row) {
            QMap<QString, QQuickItem*> m;
            for (QQuickItem* c : row->childItems()) {
                const QString r = c->property("rowRole").toString();
                if (!r.isEmpty()) m.insert(r, c);
            }
            return m;
        };
        auto showsRole = [](QQuickItem* row, const QString& r) {
            QVariant v;
            QMetaObject::invokeMethod(row, "shows", Q_RETURN_ARG(QVariant, v), Q_ARG(QVariant, r));
            return v.toBool();
        };
        for (const QString p :
             {QStringLiteral("macos"), QStringLiteral("windows"), QStringLiteral("linux")}) {
            for (QQuickItem* row : rows) {
                row->setProperty("platform", p);
                QCoreApplication::processEvents();
                const auto b = rolesOf(row);
                // left → right as drawn, of the buttons the row shows
                QList<QPair<double, QString>> drawn;
                for (auto it = b.begin(); it != b.end(); ++it)
                    if (showsRole(row, it.key())) drawn.append({it.value()->x(), it.key()});
                std::sort(drawn.begin(), drawn.end());
                QStringList seq;
                for (const auto& d : drawn)
                    seq << d.second;
                QStringList want = p == QLatin1String("macos")
                                       ? QStringList{QStringLiteral("alternate"), QStringLiteral("cancel"),
                                                     QStringLiteral("primary")}
                                       : QStringList{QStringLiteral("primary"), QStringLiteral("alternate"),
                                                     QStringLiteral("cancel")};
                want.erase(std::remove_if(want.begin(), want.end(),
                                          [&](const QString& r) { return !showsRole(row, r); }),
                           want.end());
                // the last button ends at the row's right edge (the buttons sit at the right)
                QQuickItem* last = seq.isEmpty() ? nullptr : b.value(seq.last());
                const bool atRight =
                    last && std::abs(last->x() + last->width() - row->width()) < 1.0 && row->width() > 0;
                if (seq != want || !atRight)
                    bad << QStringLiteral("%1 %2: %3 (want %4)%5")
                               .arg(p, nameOf(row->parentItem()), seq.join(QLatin1Char(' ')),
                                    want.join(QLatin1Char(' ')),
                                    atRight ? QString() : QStringLiteral(" not at right"));
                ++checked;
            }
        }
        for (QQuickItem* row : rows)
            row->setProperty("platform", platform);
        QVariant mac, win;
        if (!rows.isEmpty()) {
            QMetaObject::invokeMethod(rows.first(), "orderFor", Q_RETURN_ARG(QVariant, mac),
                                      Q_ARG(QVariant, QStringLiteral("macos")));
            QMetaObject::invokeMethod(rows.first(), "orderFor", Q_RETURN_ARG(QVariant, win),
                                      Q_ARG(QVariant, QStringLiteral("windows")));
        }
        const QStringList macOrder = plainList(mac), winOrder = plainList(win);
        check(
            QStringLiteral("U036 A20 every dialog's buttons follow the platform order: macOS Cancel · "
                           "Primary, Windows and Linux Primary · Cancel, at the right (both orders checked)"),
            rows.size() >= 16 && bad.isEmpty() &&
                macOrder == QStringList{QStringLiteral("alternate"), QStringLiteral("cancel"),
                                        QStringLiteral("primary")} &&
                winOrder == QStringList{QStringLiteral("primary"), QStringLiteral("alternate"),
                                        QStringLiteral("cancel")},
            QStringLiteral("%1 button rows, %2 orders checked; macOS %3, Windows %4%5")
                .arg(rows.size())
                .arg(checked)
                .arg(macOrder.join(QLatin1Char(' ')), winOrder.join(QLatin1Char(' ')))
                .arg(bad.isEmpty() ? QString()
                                   : QStringLiteral("; ") + bad.mid(0, 6).join(QStringLiteral("; "))));
    }

    // ---- A20 Enter = primary (from the text field), Esc = Cancel; the default button has the focus
    {
        const QString name = QStringLiteral("U036 Enter template");
        QObject* nd = dialogObj("templateNameDialog");
        if (commands) QMetaObject::invokeMethod(commands, "saveTemplate");
        settle();
        const bool open = shown(nd);
        const QString inField = nameOf(focus());
        if (nd) nd->setProperty("text", name);
        settle();
        press(Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
        const bool enterSaved = !shown(nd) && app_->templates().contains(name);
        app_->deleteTemplate(name);

        // Esc in Edit Photos (a window shortcut used to take Esc for the canvas tool) cancels
        QMetaObject::invokeMethod(window_, "showSettings");
        settle();
        const QString settingsFocus = nameOf(focus());
        press(Qt::Key_Escape);
        bool settingsClosed = true;
        {
            QVariant o;
            QMetaObject::invokeMethod(window_, "dialogOpen", Q_RETURN_ARG(QVariant, o));
            settingsClosed = !o.toBool();
        }

        // the export dialog: Export has the focus; Esc closes it without writing
        QString exportFocus;
        bool exportCancelled = false;
        QObject* exportDialog = dialogObj("exportDialog");
        const QString id = app_->project().scans.empty() || app_->project().scans.front().items.empty()
                               ? QString()
                               : toQ(app_->project().scans.front().items.front().itemId);
        if (commands && !id.isEmpty()) {
            QMetaObject::invokeMethod(commands, "exportImageAreas",
                                      Q_ARG(QVariant, QVariant(QStringList{id})));
            settle();
            exportFocus = nameOf(focus());
            snapshot(QStringLiteral("U036-export-dialog"));
            press(Qt::Key_Escape);
            exportCancelled = exportDialog && !shown(exportDialog) && !app_->busy();
        }
        check(QStringLiteral(
                  "U036 A20 Enter = the primary (also from a text field); Esc = Cancel, also in Edit "
                  "Photos; a non-destructive primary has the focus when the dialog opens"),
              open && enterSaved && settingsClosed && settingsFocus == QLatin1String("settingsDone") &&
                  exportFocus == QLatin1String("exportConfirm") && exportCancelled,
              QStringLiteral(
                  "name dialog %1 (focus %2), Enter saved %3; settings focus %4, Esc closed %5; export "
                  "focus %6, Esc cancelled %7")
                  .arg(open)
                  .arg(inField)
                  .arg(enterSaved)
                  .arg(settingsFocus)
                  .arg(settingsClosed)
                  .arg(exportFocus)
                  .arg(exportCancelled));
    }

    // ---- A20 a destructive dialog: Cancel has the focus, Enter cancels, the primary names the verb
    {
        const fk::ScanRecord* sc = app_->project().scans.empty() ? nullptr : &app_->project().scans.front();
        const QString scanId = sc ? toQ(sc->scanId) : QString();
        const int printsBefore = app_->counts().value("prints").toInt();
        const int scansBefore = static_cast<int>(app_->project().scans.size());
        auto primaryText = [&](const char* dialog) {
            QQuickItem* row = nullptr;
            if (QObject* d = dialogObj(dialog))
                for (QQuickItem* r : d->findChildren<QQuickItem*>(QStringLiteral("fkButtonRow")))
                    row = r;
            return row ? row->property("primaryText").toString() : QString();
        };
        QObject* redetect = dialogObj("redetectConfirm");
        if (commands)
            QMetaObject::invokeMethod(commands, "detectAgain", Q_ARG(QVariant, scanId),
                                      Q_ARG(QVariant, QString()));
        settle();
        const bool redetectAsked = shown(redetect);
        const QString redetectFocus = nameOf(focus());
        const QString redetectVerb = primaryText("redetectConfirm");
        snapshot(QStringLiteral("U036-redetect-confirm"));
        press(Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
        app_->waitIdle(300000);
        const bool redetectCancelled =
            !shown(redetect) && app_->counts().value("prints").toInt() == printsBefore;

        QObject* remove = dialogObj("removeScanConfirm");
        if (commands) QMetaObject::invokeMethod(commands, "removeScan", Q_ARG(QVariant, scanId));
        settle();
        const QString removeFocus = nameOf(focus());
        const QString removeVerb = primaryText("removeScanConfirm");
        press(Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
        const bool enterKept =
            !shown(remove) && static_cast<int>(app_->project().scans.size()) == scansBefore;
        if (commands) QMetaObject::invokeMethod(commands, "removeScan", Q_ARG(QVariant, scanId));
        settle();
        press(Qt::Key_Escape);
        const bool escKept = !shown(remove) && static_cast<int>(app_->project().scans.size()) == scansBefore;
        // Tab to Remove, Enter: the focused button acts
        if (commands) QMetaObject::invokeMethod(commands, "removeScan", Q_ARG(QVariant, scanId));
        settle();
        QQuickItem* accept = findItem(QStringLiteral("removeScanAccept"));
        if (accept) accept->forceActiveFocus(Qt::TabFocusReason);
        settle();
        const QString tabbed = nameOf(focus());
        press(Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
        const bool removedOnFocus = static_cast<int>(app_->project().scans.size()) == scansBefore - 1;
        if (removedOnFocus) app_->undoRemoveScan();
        app_->waitIdle(300000);
        settle();
        check(QStringLiteral(
                  "U036 A20 destructive dialogs give Cancel the focus (Enter cancels) and name the verb "
                  "(Detect Again, Remove); Enter on the focused primary acts"),
              redetectAsked && redetectFocus == QLatin1String("dialogCancel") &&
                  redetectVerb == tr("Detect Again") && redetectCancelled &&
                  removeFocus == QLatin1String("dialogCancel") && removeVerb == tr("Remove") && enterKept &&
                  escKept && tabbed == QLatin1String("removeScanAccept") && removedOnFocus &&
                  static_cast<int>(app_->project().scans.size()) == scansBefore,
              QStringLiteral(
                  "re-detect asked %1, focus %2, verb %3, Enter cancelled %4; remove focus %5, verb %6, "
                  "Enter kept %7, Esc kept %8, focused %9 → removed %10")
                  .arg(redetectAsked)
                  .arg(redetectFocus, redetectVerb)
                  .arg(redetectCancelled)
                  .arg(removeFocus, removeVerb)
                  .arg(enterKept)
                  .arg(escKept)
                  .arg(tabbed)
                  .arg(removedOnFocus));
        QMetaObject::invokeMethod(window_, "closeDialogs");
    }

    // ---- A22 Tab / Shift+Tab hide and show the panels from the canvas; Tab in a rail or dialog moves the
    // focus
    {
        auto rails = [&] {
            const QVariantMap s = app_->settings();
            return QStringLiteral("%1%2%3")
                .arg(s.value("showLeftRail").toBool() ? 'L' : '-')
                .arg(s.value("showRightRail").toBool() ? 'R' : '-')
                .arg(s.value("showFilmstrip").toBool() ? 'F' : '-');
        };
        QQuickItem* canvas = qobject_cast<QQuickItem*>(findCanvas());
        if (canvas) canvas->forceActiveFocus();
        settle();
        const QString start = rails();
        press(Qt::Key_Tab, Qt::NoModifier, QStringLiteral("\t"));
        const QString afterTab = rails();
        snapshot(QStringLiteral("U036-tab-rails-hidden"));
        press(Qt::Key_Tab, Qt::NoModifier, QStringLiteral("\t"));
        const QString afterTab2 = rails();
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        const QString afterShiftTab = rails();
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        const QString afterShiftTab2 = rails();
        const bool canvasKept = canvas && canvas->hasActiveFocus();

        // a control in the left rail: Tab moves the focus, the rails stay
        QQuickItem* rail = findItem(QStringLiteral("leftRail"));
        QQuickItem* first = findItemIf([&](QQuickItem* i) {
            return inside(rail, i) && i != rail && i->isVisible() && i->isEnabled() &&
                   i->activeFocusOnTab() && i->inherits("QQuickAbstractButton");
        });
        if (first) first->forceActiveFocus(Qt::TabFocusReason);
        settle();
        const QString railFocus = nameOf(focus());
        QQuickItem* before = focus();
        press(Qt::Key_Tab, Qt::NoModifier, QStringLiteral("\t"));
        const bool railMoved = first && focus() && focus() != before;
        const QString railAfter = rails();

        // in a dialog: Tab moves between its controls
        QMetaObject::invokeMethod(window_, "showSettings");
        settle();
        QQuickItem* dialogBefore = focus();
        press(Qt::Key_Tab, Qt::NoModifier, QStringLiteral("\t"));
        const bool dialogMoved = focus() && focus() != dialogBefore;
        QVariant open;
        QMetaObject::invokeMethod(window_, "dialogOpen", Q_RETURN_ARG(QVariant, open));
        const QString dialogAfter = rails();
        // #121: with macOS "Keyboard navigation" off (its default) Tab reaches only text fields and lists, so
        // no button takes the focus by Tab; the system setting decides, not the app
        const bool tabAllControls =
            QGuiApplication::styleHints()->tabFocusBehavior() == Qt::TabFocusAllControls;
        const bool railTabOk = railMoved || (!tabAllControls && !first);
        const bool dialogTabOk = dialogMoved || !tabAllControls;
        QMetaObject::invokeMethod(window_, "closeDialogs");
        settle();
        check(QStringLiteral(
                  "U036 A22 Tab hides and shows both side rails, Shift+Tab the rails and the filmstrip, "
                  "from the canvas; Tab in a rail or a dialog still moves the focus"),
              start == QLatin1String("LRF") && afterTab == QLatin1String("--F") &&
                  afterTab2 == QLatin1String("LRF") && afterShiftTab == QLatin1String("---") &&
                  afterShiftTab2 == QLatin1String("LRF") && canvasKept && railTabOk &&
                  railAfter == QLatin1String("LRF") && dialogTabOk && open.toBool() &&
                  dialogAfter == QLatin1String("LRF"),
              QStringLiteral(
                  "canvas: %1 → Tab %2 → Tab %3 → Shift+Tab %4 → Shift+Tab %5 (focus kept %6); rail %7: "
                  "Tab moved %8 to %9, panels %10; dialog: Tab moved %11, open %12, panels %13; Tab reaches "
                  "buttons %14")
                  .arg(start, afterTab, afterTab2, afterShiftTab, afterShiftTab2)
                  .arg(canvasKept)
                  .arg(railFocus)
                  .arg(railMoved)
                  .arg(nameOf(focus()))
                  .arg(railAfter)
                  .arg(dialogMoved)
                  .arg(open.toBool())
                  .arg(dialogAfter)
                  .arg(tabAllControls));
        app_->setSetting(QStringLiteral("showLeftRail"), true);
        app_->setSetting(QStringLiteral("showRightRail"), true);
        app_->setSetting(QStringLiteral("showFilmstrip"), true);
    }

    // ---- A21 relative dates
    {
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const qint64 m = 60, h = 3600, d = 86400;
        const QList<QPair<qint64, QString>> cases{
            {0, QStringLiteral("just now")},          {5 * m, QStringLiteral("5 minutes ago")},
            {m + 5, QStringLiteral("1 minute ago")},  {3 * h, QStringLiteral("3 hours ago")},
            {30 * h, QStringLiteral("yesterday")},    {2 * d + 5, QStringLiteral("2 days ago")},
            {9 * d, QStringLiteral("1 week ago")},    {16 * d, QStringLiteral("2 weeks ago")},
            {95 * d, QStringLiteral("3 months ago")}, {800 * d, QStringLiteral("2 years ago")},
            {-50, QStringLiteral("just now")}};
        const bool english = tr("just now") == QLatin1String("just now");
        QStringList got, wrong;
        QSet<QString> distinct;
        for (const auto& c : cases) {
            QString r;
            QMetaObject::invokeMethod(app_, "relativeTime", Q_RETURN_ARG(QString, r),
                                      Q_ARG(qint64, now - c.first), Q_ARG(qint64, now));
            got << r;
            distinct.insert(r);
            if (r.isEmpty() || (english && r != c.second))
                wrong << QStringLiteral("%1 s → %2").arg(c.first).arg(r);
        }
        check(QStringLiteral(
                  "U036 A21 relative dates: just now, minutes, hours, yesterday, days, weeks, months, "
                  "years (the UI language)"),
              wrong.isEmpty() && distinct.size() == cases.size() - 1,
              got.join(QStringLiteral(" · ")) +
                  (wrong.isEmpty() ? QString()
                                   : QStringLiteral("; wrong: ") + wrong.join(QStringLiteral(", "))));
    }

    // ---- A21 the home page: cards, keys (arrows, Enter, F2, Delete with a confirmation)
    {
        const QString dir = QDir(dir_).filePath(QStringLiteral("u036-home"));
        QDir(dir).removeRecursively();
        QDir().mkpath(dir);
        app_->discardCurrentRecovery();
        app_->newProject();
        app_->setSetting(QStringLiteral("recentLibraries"), QStringList{});
        for (const QString n : {QStringLiteral("Alpha"), QStringLiteral("Beta"), QStringLiteral("Gamma")}) {
            app_->newLibrary(dir, n);
            app_->waitIdle(300000);
            app_->saveProject();
        }
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
        window_->setProperty("homeShown", true);
        settle();
        settle();
        QQuickItem* grid = findItem(QStringLiteral("libraryCards"));
        auto cur = [&] { return grid ? grid->property("currentIndex").toInt() : -1; };
        auto cardName = [&](int i) {
            const QVariantList c = app_->libraryCards();
            return i >= 0 && i < c.size() ? c[i].toMap().value("name").toString() : QString();
        };
        auto indexOf = [&](const QString& n) {
            const QVariantList c = app_->libraryCards();
            for (int i = 0; i < c.size(); ++i)
                if (c[i].toMap().value("name").toString() == n) return i;
            return -1;
        };
        const bool gridFocus = grid && grid->hasActiveFocus();
        if (grid) grid->setProperty("currentIndex", 0);
        settle();
        snapshot(QStringLiteral("U036-home-dark"));
        {
            // the libraries list selects one row, the one whose content is shown: All Libraries on the home
            // page; the open library keeps a dot (ST-INT-6: it was selected too, and so was its folder)
            QStringList lit;
            int dots = 0;
            findItemIf([&](QQuickItem* i) {
                const QString n = i->objectName();
                if (!i->isVisible()) return false;
                if ((n == QLatin1String("allLibraries") || n == QLatin1String("libraryRow") ||
                     n == QLatin1String("libraryFolderRow")) &&
                    i->property("highlighted").toBool())
                    lit << n;
                if (n == QLatin1String("libraryOpenDot")) ++dots;
                return false;
            });
            check(QStringLiteral(
                      "U036 home page: one selected row in the libraries list (All Libraries); the open "
                      "library is marked with a dot"),
                  lit == QStringList{QStringLiteral("allLibraries")} && dots == (app_->isLibrary() ? 1 : 0),
                  QStringLiteral("selected: %1; dots %2; library open %3")
                      .arg(lit.join(QStringLiteral(", ")))
                      .arg(dots)
                      .arg(app_->isLibrary()));
        }
        press(Qt::Key_Right);
        const int afterRight = cur();
        press(Qt::Key_Left);
        const int afterLeft = cur();
        QQuickItem* meta = findItemIf([](QQuickItem* i) {
            return i->objectName() == QLatin1String("libraryCardMeta") && i->isVisible();
        });
        const QString metaText = meta ? meta->property("text").toString() : QString();
        const QVariantMap first = app_->libraryCards().value(0).toMap();
        QQuickItem* ring = findItemIf([](QQuickItem* i) {
            return i->objectName() == QLatin1String("libraryCardRing") && i->isVisible();
        });
        // Enter opens the selected library (Beta, not the open one)
        if (grid) grid->setProperty("currentIndex", indexOf(QStringLiteral("Beta")));
        settle();
        press(Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
        app_->waitIdle(300000);
        settle();
        const bool entered = app_->isLibrary() &&
                             QFileInfo(app_->libraryFolder()).completeBaseName() == QLatin1String("Beta") &&
                             !window_->property("homeShown").toBool() &&
                             itemShown(QStringLiteral("libraryView"));

        // Tab in the library grid hides its rails; Tab again shows them
        QQuickItem* lgrid = findItem(QStringLiteral("libraryGrid"));
        if (lgrid) lgrid->forceActiveFocus();
        settle();
        const bool railsBefore = itemShown(QStringLiteral("libraryRail"));
        press(Qt::Key_Tab, Qt::NoModifier, QStringLiteral("\t"));
        const bool railsHidden = !itemShown(QStringLiteral("libraryRail"));
        snapshot(QStringLiteral("U036-library-tab-hidden"));
        // F17 A4/A5 (ST-INT-7): the rails hold the workspace switch and the activity indicator; with them
        // hidden the library bar carries both, so they stay on screen
        check(QStringLiteral("U036 library rails hidden with Tab: the workspace switch and the activity "
                             "indicator stay on screen (library bar)"),
              railsHidden && itemShown(QStringLiteral("libraryBarWorkspaceSwitch")) &&
                  findItem(QStringLiteral("activityLibraryBar")) &&
                  findItem(QStringLiteral("activityLibraryBar"))->isVisible(),
              QStringLiteral("rails hidden %1, bar switch %2")
                  .arg(railsHidden)
                  .arg(itemShown(QStringLiteral("libraryBarWorkspaceSwitch"))));
        press(Qt::Key_Tab, Qt::NoModifier, QStringLiteral("\t"));
        const bool railsBack = itemShown(QStringLiteral("libraryRail"));

        window_->setProperty("homeShown", true);
        settle();
        // F2 renames the selected library (the rename dialog, filled in); Esc leaves it
        QObject* rename = dialogObj("renameLibraryDialog");
        if (grid) {
            grid->setProperty("currentIndex", indexOf(QStringLiteral("Alpha")));
            grid->forceActiveFocus();
        }
        settle();
        press(Qt::Key_F2);
        const bool renameAsked =
            shown(rename) && rename->property("text").toString() == QLatin1String("Alpha");
        press(Qt::Key_Escape);
        const bool renameLeft = !shown(rename) && indexOf(QStringLiteral("Alpha")) >= 0;
        // Delete asks; Esc and Enter (Cancel is the default) keep the card; Remove removes it, the folder
        // stays
        QObject* removeDlg = dialogObj("removeLibraryConfirm");
        if (grid) grid->forceActiveFocus();
        settle();
        press(Qt::Key_Delete);
        const bool removeAsked = shown(removeDlg);
        const QString removeFocus = nameOf(focus());
        snapshot(QStringLiteral("U036-home-remove-confirm"));
        press(Qt::Key_Escape);
        const bool escKept = !shown(removeDlg) && indexOf(QStringLiteral("Alpha")) >= 0;
        press(Qt::Key_Delete);
        press(Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
        const bool enterKept = !shown(removeDlg) && indexOf(QStringLiteral("Alpha")) >= 0;
        press(Qt::Key_Delete);
        const bool clicked = click(findItem(QStringLiteral("removeLibraryAccept")));
        settle();
        const bool removed = indexOf(QStringLiteral("Alpha")) < 0 &&
                             QFileInfo(QDir(dir).filePath(QStringLiteral("Alpha.fklibrary"))).isDir();
        const bool focusBack = grid && grid->hasActiveFocus();
        check(QStringLiteral(
                  "U036 A21 home page keys: arrows move, Enter opens, F2 renames, Delete removes from the "
                  "list after confirming (Cancel is the default; the folder stays)"),
              gridFocus && afterRight == 1 && afterLeft == 0 && entered && renameAsked && renameLeft &&
                  removeAsked && removeFocus == QLatin1String("dialogCancel") && escKept && enterKept &&
                  clicked && removed && focusBack,
              QStringLiteral(
                  "grid focus %1, Right → %2, Left → %3, Enter opened %4, F2 %5 / Esc %6, Delete asked %7 "
                  "(focus %8), Esc kept %9, Enter kept %10, Remove %11 → removed %12, focus back %13")
                  .arg(gridFocus)
                  .arg(afterRight)
                  .arg(afterLeft)
                  .arg(entered)
                  .arg(renameAsked)
                  .arg(renameLeft)
                  .arg(removeAsked)
                  .arg(removeFocus)
                  .arg(escKept)
                  .arg(enterKept)
                  .arg(clicked)
                  .arg(removed)
                  .arg(focusBack));
        check(QStringLiteral(
                  "U036 A21 home cards: one meta line with counts and the relative time (full dates in "
                  "its tooltip), the selected card has the ring; Tab in the library grid hides and shows "
                  "its rails"),
              meta && metaText.contains(first.value("openedAgo").toString()) &&
                  !first.value("openedAgo").toString().isEmpty() &&
                  !first.value("openedFull").toString().isEmpty() && ring && railsBefore && railsHidden &&
                  railsBack,
              QStringLiteral("meta \"%1\" (%2 / %3), ring %4, library rails %5 → Tab %6 → Tab %7")
                  .arg(metaText, first.value("openedAgo").toString(), first.value("openedFull").toString())
                  .arg(ring != nullptr)
                  .arg(railsBefore)
                  .arg(!railsHidden)
                  .arg(railsBack));
        app_->setSetting(QStringLiteral("theme"), QStringLiteral("light"));
        settle();
        snapshot(QStringLiteral("U036-home-light"));
        app_->setSetting(QStringLiteral("theme"), QStringLiteral("dark"));
        window_->setProperty("homeShown", false);
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
        app_->discardCurrentRecovery();
        app_->newProject();
        settle();
    }

    // ---- problem reports (Scott 2026-12-18): a log, a freeze record and a copyable report from Help
    {
        Diagnostics* diag = Diagnostics::instance();
        const QString logPath =
            diag ? QDir(diag->logFolder()).filePath(QStringLiteral("framekeeper.log")) : QString();
        const bool lockThere =
            diag && QFileInfo::exists(QDir(diag->logFolder()).filePath(QStringLiteral("session.lock")));
        qWarning("self-test: a warning for the problem log");
        if (diag) diag->setFreezeThresholdMs(1500);
        QElapsedTimer block;
        block.start();
        while (block.elapsed() < 3200) {
        } // the window does not answer for 3 s
        settleFor(2500);
        if (diag) diag->setFreezeThresholdMs(8000);
        const QString report = diag ? diag->report(400) : QString();
        QMetaObject::invokeMethod(window_, "showProblemReport");
        settle();
        QObject* dlg = dialogObj("problemReportDialog");
        QQuickItem* text = findItem(QStringLiteral("problemReportText"));
        const bool dialogOk =
            shown(dlg) && text &&
            text->property("text").toString().contains(QStringLiteral("a warning for the problem log"));
        if (dlg) QMetaObject::invokeMethod(dlg, "close");
        settle();
        check(QStringLiteral("Problem report: the log keeps warnings and freezes, Help shows it to copy"),
              diag && lockThere && QFileInfo::exists(logPath) &&
                  report.contains(QStringLiteral("a warning for the problem log")) &&
                  report.contains(QStringLiteral("has not responded")) &&
                  report.contains(QStringLiteral("responded again")) && dialogOk,
              QStringLiteral("log %1, lock %2, freeze %3/%4, dialog %5")
                  .arg(QFileInfo::exists(logPath))
                  .arg(lockThere)
                  .arg(report.contains(QStringLiteral("has not responded")))
                  .arg(report.contains(QStringLiteral("responded again")))
                  .arg(dialogOk));
    }
}

} // namespace fkapp
