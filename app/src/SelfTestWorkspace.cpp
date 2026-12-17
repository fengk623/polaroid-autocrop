// Self-test section for F17 U031 (PRD/F17-pro-polish.md A4, A5, A8; pro-polish-spec §4.1, §4.2, §4.4, §4.11):
// the workspace switch is always on screen (also with the edit left rail hidden), one activity indicator per
// workspace in a fixed spot with a popover that lists and cancels jobs, the top bar's removed file buttons
// all have a menu item with the same shortcut, and toasts keep to three with their kind's lifetime.
#include "AppController.hpp"
#include "Jobs.hpp"
#include "SelfTest.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFont>
#include <QKeySequence>
#include <QQmlListReference>
#include <QQuickItem>
#include <QQuickWindow>

#include <functional>

namespace fkapp {

namespace {

bool waitUntil(const std::function<bool()>& cond, int ms) {
    QElapsedTimer t;
    t.start();
    while (!cond()) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        if (t.elapsed() > ms) return false;
    }
    return true;
}
void pause(int ms) {
    waitUntil([] { return false; }, ms);
}

/// The entries of a Qt Quick Controls Menu (MenuItem, MenuSeparator).
QList<QQuickItem*> controlsMenuEntries(QObject* menu) {
    QList<QQuickItem*> out;
    const int n = menu ? menu->property("count").toInt() : 0;
    for (int i = 0; i < n; ++i) {
        QQuickItem* e = nullptr;
        QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem*, e), Q_ARG(int, i));
        if (e) out << e;
    }
    return out;
}

/// A shortcut as the menus store it (a string such as "Ctrl+I", a StandardKey number or nothing), in portable
/// text ("" when there is none).
QString portableShortcut(const QVariant& v) {
    if (!v.isValid() || v.isNull()) return {};
    if (v.typeId() == QMetaType::Int)
        return QKeySequence(static_cast<QKeySequence::StandardKey>(v.toInt())).toString();
    return QKeySequence(v.toString()).toString();
}

} // namespace

QString SelfTest::menuEntryText(const QString& objectName) const {
    // the File menu as the platform builds it: the in-window menu bar, or the native one on macOS
    QQuickItem* appLoader = findItemIf([](QQuickItem* i) {
        return i->property("source").toString().endsWith(QLatin1String("AppMenuBar.qml"));
    });
    QQuickItem* macLoader = findItemIf([](QQuickItem* i) {
        return i->property("source").toString().endsWith(QLatin1String("MacMenuBar.qml"));
    });
    if (QObject* bar = appLoader ? appLoader->property("item").value<QObject*>() : nullptr) {
        QQmlListReference menus(bar, "menus");
        for (qsizetype m = 0; m < menus.count(); ++m)
            for (QQuickItem* e : controlsMenuEntries(menus.at(m)))
                if (e->objectName() == objectName) {
                    QObject* a = e->property("action").value<QObject*>();
                    return (a ? a : e)->property("text").toString();
                }
    }
    if (QObject* bar = macLoader ? macLoader->property("item").value<QObject*>() : nullptr) {
        QQmlListReference menus(bar, "menus");
        for (qsizetype m = 0; m < menus.count(); ++m) {
            QQmlListReference items(menus.at(m), "items");
            for (qsizetype k = 0; k < items.count(); ++k)
                if (QObject* o = items.at(k); o && o->objectName() == objectName)
                    return o->property("text").toString();
        }
    }
    return {};
}

void SelfTest::runWorkspaceActivity() {
    QMetaObject::invokeMethod(window_, "closeDialogs");
    const QVariantMap saved = app_->settings();
    const QStringList keys{"showLeftRail",  "showRightRail",  "showFilmstrip",
                           "leftRailWidth", "rightRailWidth", "workspace",
                           "exportFolder",  "exportFormat",   "theme"};
    auto settle = [] { pause(250); };
    auto restore = [&] {
        app_->jobRunner()->setTestDelayMs(0);
        for (const auto& k : keys)
            app_->setSetting(k, saved.value(k));
        window_->resize(1440, 900);
        settle();
    };
    auto rect = [](QQuickItem* it) { return it->mapRectToScene(QRectF(0, 0, it->width(), it->height())); };
    auto shown = [](QQuickItem* it) {
        if (!it || !it->isVisible() || it->opacity() <= 0.01) return false;
        for (QQuickItem* p = it->parentItem(); p; p = p->parentItem())
            if (p->opacity() <= 0.01) return false;
        return true;
    };
    auto within = [&](QQuickItem* inner, QQuickItem* outer) {
        return inner && outer && rect(outer).adjusted(-0.5, -0.5, 0.5, 0.5).contains(rect(inner));
    };
    auto partOf = [&](QQuickItem* root, const std::function<bool(QQuickItem*)>& pred) -> QQuickItem* {
        if (!root) return nullptr;
        std::function<QQuickItem*(QQuickItem*)> find = [&](QQuickItem* it) -> QQuickItem* {
            if (pred(it)) return it;
            for (QQuickItem* c : it->childItems())
                if (QQuickItem* f = find(c)) return f;
            return nullptr;
        };
        return find(root);
    };
    auto named = [&](QQuickItem* root, const QString& name) {
        return partOf(root, [&](QQuickItem* i) { return i->objectName() == name; });
    };
    auto workspace = [&] { return app_->settings().value("workspace").toString(); };

    const QString d = QDir(dir_).filePath(QStringLiteral("u031"));
    QDir(d).removeRecursively();
    QDir().mkpath(d);
    for (const auto& [k, v] : std::vector<std::pair<QString, QVariant>>{
             {"showLeftRail", true},
             {"showRightRail", true},
             {"showFilmstrip", true},
             {"leftRailWidth", 254},
             {"rightRailWidth", 300},
             {"workspace", "edit"},
             {"exportFolder", QDir(d).filePath(QStringLiteral("export"))},
             {"exportFormat", "tif"}})
        app_->setSetting(k, v);
    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    window_->resize(1440, 900);
    settle();

    // ---- A4: the workspace switch — text tabs, one strong active state, always on screen
    {
        QQuickItem* railSwitch = findItem(QStringLiteral("editWorkspaceSwitch"));
        QQuickItem* barSwitch = findItem(QStringLiteral("topBarWorkspaceSwitch"));
        QQuickItem* topBar = findItem(QStringLiteral("topBar"));
        const bool railShownWithRail = shown(railSwitch) && !shown(barSwitch);
        auto tabState = [&](QQuickItem* sw) {
            // the current tab: underline shown, label 600 and textPrimary; the other: no underline, weight
            // 400
            QStringList out;
            for (const char* v : {"library", "edit"}) {
                QQuickItem* tab = named(sw, QStringLiteral("workspaceTab_%1").arg(QLatin1String(v)));
                QQuickItem* line = named(tab, QStringLiteral("workspaceTabUnderline"));
                QQuickItem* label = named(tab, QStringLiteral("workspaceTabLabel"));
                if (!tab || !line || !label) {
                    out << QStringLiteral("%1: missing").arg(QLatin1String(v));
                    continue;
                }
                const QFont f = label->property("font").value<QFont>();
                out << QStringLiteral("%1: underline %2, weight %3, cut %4")
                           .arg(QLatin1String(v))
                           .arg(shown(line))
                           .arg(f.weight())
                           .arg(label->property("truncated").toBool());
            }
            return out;
        };
        const QStringList withRail = railSwitch ? tabState(railSwitch) : QStringList{QStringLiteral("none")};
        app_->setSetting(QStringLiteral("showLeftRail"), false);
        settle();
        // also at the window's minimum width with the widest right rail
        bool atEverySize = true;
        QStringList sizes;
        for (const QSize sz : {QSize(1440, 900), QSize(1100, 700)}) {
            for (int rw : {300, 420}) {
                app_->setSetting(QStringLiteral("rightRailWidth"), rw);
                window_->resize(sz);
                settle();
                const bool ok = shown(barSwitch) && !shown(railSwitch) && within(barSwitch, topBar) &&
                                rect(barSwitch).left() <= rect(topBar).left() + 12 + 1; // the bar's margin
                atEverySize = atEverySize && ok;
                sizes << QStringLiteral("%1×%2 right %3: %4 %5")
                             .arg(sz.width())
                             .arg(sz.height())
                             .arg(rw)
                             .arg(ok ? QStringLiteral("ok") : QStringLiteral("NOT SHOWN"))
                             .arg(barSwitch ? QStringLiteral("%1,%2 %3×%4")
                                                  .arg(rect(barSwitch).x())
                                                  .arg(rect(barSwitch).y())
                                                  .arg(rect(barSwitch).width())
                                                  .arg(rect(barSwitch).height())
                                            : QStringLiteral("(no switch)"));
            }
        }
        app_->setSetting(QStringLiteral("rightRailWidth"), 300);
        window_->resize(1440, 900);
        settle();
        snapshot(QStringLiteral("U031-switch-left-rail-hidden"));
        const QStringList hidden = barSwitch ? tabState(barSwitch) : QStringList{QStringLiteral("none")};
        // a real click on the Library tab of the top bar's switch, then back with the library rail's switch
        bool toLibrary = false, back = false;
        if (barSwitch) {
            click(named(barSwitch, QStringLiteral("workspaceTab_library")));
            settle();
            toLibrary = workspace() == QLatin1String("library");
            QQuickItem* libSwitch = findItem(QStringLiteral("libraryWorkspaceSwitch"));
            const bool libShown = shown(libSwitch);
            click(named(libSwitch, QStringLiteral("workspaceTab_edit")));
            settle();
            back = libShown && workspace() == QLatin1String("edit");
        }
        const auto styled = [](const QStringList& s) {
            return s.size() == 2 && s.at(0).contains(QLatin1String("underline 0")) &&
                   s.at(1).contains(QLatin1String("underline 1")) &&
                   s.at(1).contains(QStringLiteral("weight %1").arg(QFont::DemiBold)) &&
                   s.at(0).contains(QStringLiteral("weight %1").arg(QFont::Normal)) &&
                   !s.join(QLatin1Char(' ')).contains(QLatin1String("cut 1"));
        };
        check(
            QStringLiteral("U031 the workspace switch is visible with the left rail hidden (leading edge of "
                           "the top bar; a click switches workspaces)"),
            railShownWithRail && atEverySize && toLibrary && back,
            QStringLiteral("rail shown: in the rail %1 · rail hidden: %2 · click → library %3, back %4")
                .arg(railShownWithRail)
                .arg(sizes.join(QStringLiteral("; ")))
                .arg(toLibrary)
                .arg(back));
        check(QStringLiteral("U031 the workspace switch is text tabs with one strong active state (2 px "
                             "underline, weight 600) in the rail and in the top bar"),
              styled(withRail) && styled(hidden),
              QStringLiteral("rail [%1] · top bar [%2]")
                  .arg(withRail.join(QStringLiteral(", ")), hidden.join(QStringLiteral(", "))));
        app_->setSetting(QStringLiteral("showLeftRail"), true);
        settle();
    }

    // ---- A5: one activity indicator per workspace; idle shows nothing; the popover lists and cancels jobs
    {
        JobRunner* jobs = app_->jobRunner();
        QQuickItem* edit = findItem(QStringLiteral("activityEdit"));
        QQuickItem* library = findItem(QStringLiteral("activityLibrary"));
        QQuickItem* topBar = findItem(QStringLiteral("topBar"));
        QQuickItem* libraryRail = findItem(QStringLiteral("libraryRail"));
        app_->waitIdle(300000);
        jobs->model()->clearFinished();
        settle();
        const bool idleHidden = edit && !shown(edit);
        // a job that stays queued long enough to look at it (its work starts 6 s late)
        jobs->setTestDelayMs(6000);
        app_->exportImageAreas({});
        const int id = jobs->lastJobId();
        settle();
        const bool editShown = shown(edit) && within(edit, topBar);
        QQuickItem* countText = named(edit, QStringLiteral("activityCount"));
        const QString editCount = countText ? countText->property("text").toString() : QString();
        snapshot(QStringLiteral("U031-activity-edit"));
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
        settle();
        const bool libShown = shown(library) && within(library, libraryRail) && !shown(edit);
        // open the popover with a real click; cancel the job with its own button
        click(library);
        settle();
        QQuickItem* popover = findItemIf([&](QQuickItem* i) {
            return i->inherits("QQuickPopupItem") && i->isVisible() &&
                   named(i, QStringLiteral("activityJobList"));
        });
        QQuickItem* cancel =
            popover ? partOf(popover,
                             [&](QQuickItem* i) {
                                 return i->objectName() == QLatin1String("activityCancel") && shown(i);
                             })
                    : nullptr;
        snapshot(QStringLiteral("U031-activity-popover-library"));
        const bool clicked = click(cancel);
        app_->waitIdle(60000);
        jobs->setTestDelayMs(0);
        settle();
        const QString state = jobs->finalState(id);
        // the popover stays open with the finished job; Clear finished empties the list; closed → idle →
        // hidden
        const int rowsBefore = jobs->model()->count();
        QQuickItem* clear = popover ? named(popover, QStringLiteral("activityClearFinished")) : nullptr;
        const bool stillShown = shown(library) && popover && popover->isVisible();
        click(clear);
        settle();
        const int rowsAfter = jobs->model()->count();
        key(Qt::Key_Escape, Qt::NoModifier, true);
        key(Qt::Key_Escape, Qt::NoModifier, false);
        settle();
        const bool idleAgain = library && !shown(library) && !(popover && popover->isVisible());
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
        settle();
        check(QStringLiteral("U031 the activity indicator shows a running job in both workspaces and its "
                             "popover cancels it"),
              idleHidden && editShown && libShown && popover && clicked &&
                  state == QLatin1String("cancelled"),
              QStringLiteral("idle hidden %1 · edit shown %2 ('%3') · library shown %4 · popover %5 · cancel "
                             "clicked %6 · job %7")
                  .arg(idleHidden)
                  .arg(editShown)
                  .arg(editCount)
                  .arg(libShown)
                  .arg(popover != nullptr)
                  .arg(clicked)
                  .arg(state));
        check(QStringLiteral("U031 the activity popover keeps the finished job until Clear finished; idle, "
                             "the indicator shows nothing"),
              stillShown && rowsBefore > 0 && rowsAfter == 0 && idleAgain,
              QStringLiteral("open after the job ended %1 · rows %2 → %3 · hidden when idle %4")
                  .arg(stillShown)
                  .arg(rowsBefore)
                  .arg(rowsAfter)
                  .arg(idleAgain));
        // the popover's title is the old section's title, in the language of the run
        QQuickItem* title = findItem(QStringLiteral("activityTitle"));
        const QString jobsTitle = title ? title->property("text").toString() : QStringLiteral("Jobs");
        QQuickItem* leftRail = findItem(QStringLiteral("leftRail"));
        const bool noJobsSection = leftRail && !partOf(leftRail, [&](QQuickItem* i) {
                                       return i->metaObject()->indexOfProperty("resettable") >= 0 &&
                                              i->property("title").toString() == jobsTitle;
                                   });
        check(QStringLiteral(
                  "U031 the edit left rail has no Jobs section (the list is in the activity popover)"),
              noJobsSection, QStringLiteral("looked for a section titled '%1'").arg(jobsTitle));
    }

    // ---- A8: every removed top-bar action is in a menu with the same shortcut
    {
        QQuickItem* topBar = findItem(QStringLiteral("topBar"));
        QStringList left;
        for (const char* icon : {"import", "export", "relink"})
            if (partOf(topBar, [&](QQuickItem* i) {
                    return i->property("iconName").toString() == QLatin1String(icon) &&
                           i->inherits("QQuickAbstractButton");
                }))
                left << QLatin1String(icon);
        // the File menu: as the platform builds it (in-window menu bar; native on macOS)
        QQuickItem* appLoader = findItemIf([](QQuickItem* i) {
            return i->property("source").toString().endsWith(QLatin1String("AppMenuBar.qml"));
        });
        QQuickItem* macLoader = findItemIf([](QQuickItem* i) {
            return i->property("source").toString().endsWith(QLatin1String("MacMenuBar.qml"));
        });
        QObject* appBar = appLoader ? appLoader->property("item").value<QObject*>() : nullptr;
        QObject* macBar = macLoader ? macLoader->property("item").value<QObject*>() : nullptr;
        // name → (shortcut, the object to trigger)
        auto menuItem = [&](const QString& name) -> std::pair<QObject*, QString> {
            if (appBar) {
                QQmlListReference menus(appBar, "menus");
                for (qsizetype m = 0; m < menus.count(); ++m)
                    for (QQuickItem* e : controlsMenuEntries(menus.at(m)))
                        if (e->objectName() == name) {
                            QObject* a = e->property("action").value<QObject*>();
                            return {a ? a : e, portableShortcut(a ? a->property("shortcut") : QVariant())};
                        }
            }
            if (macBar) {
                QQmlListReference menus(macBar, "menus");
                for (qsizetype m = 0; m < menus.count(); ++m) {
                    QQmlListReference items(menus.at(m), "items");
                    for (qsizetype k = 0; k < items.count(); ++k)
                        if (QObject* o = items.at(k); o && o->objectName() == name)
                            return {o, portableShortcut(o->property("shortcut"))};
                }
            }
            return {nullptr, {}};
        };
        // the removed buttons: Import Scans… (Ctrl/⌘+I), Export Selected Image Areas… (no shortcut: the
        // selection, not File ▸ Export Image Areas…'s every print), Relink Graded Files… (Ctrl+Alt / ⌥⌘+I)
        struct Removed {
            QString menu, shortcut;
        };
        const std::vector<Removed> removed{{QStringLiteral("menuImportScans"), QStringLiteral("Ctrl+I")},
                                           {QStringLiteral("menuExportSelected"), QString()},
                                           {QStringLiteral("menuRelink"), QStringLiteral("Ctrl+Alt+I")}};
        QStringList bad, seen;
        for (const auto& r : removed) {
            const auto [o, sc] = menuItem(r.menu);
            const QString want = r.shortcut.isEmpty() ? QString() : QKeySequence(r.shortcut).toString();
            seen << QStringLiteral("%1 '%2'").arg(r.menu, sc);
            if (!o)
                bad << r.menu + QStringLiteral(" not in a menu");
            else if (sc != want)
                bad << QStringLiteral("%1 shortcut '%2', expected '%3'").arg(r.menu, sc, want);
        }
        // Export Selected exports the selection: the export dialog opens from the menu item
        app_->selectAllItems();
        settle();
        bool opened = false;
        if (auto [o, sc] = menuItem(QStringLiteral("menuExportSelected")); o) {
            if (o->metaObject()->indexOfMethod("trigger(QObject*)") >= 0)
                QMetaObject::invokeMethod(o, "trigger", Q_ARG(QObject*, nullptr));
            else
                QMetaObject::invokeMethod(o, "triggered");
            settle();
            opened = window_->property("modalOpen").toBool();
            QMetaObject::invokeMethod(window_, "closeDialogs");
            settle();
        }
        // the Batch section keeps its visible buttons
        QQuickItem* leftRail = findItem(QStringLiteral("leftRail"));
        int batch = 0;
        for (const char* icon : {"export", "relink", "frame"})
            if (partOf(leftRail, [&](QQuickItem* i) {
                    return i->property("iconName").toString() == QLatin1String(icon) &&
                           i->inherits("QQuickAbstractButton");
                }))
                ++batch;
        check(QStringLiteral("U031 every removed top-bar action is in a menu with the same shortcut (A8)"),
              (appBar || macBar) && left.isEmpty() && bad.isEmpty() && opened && batch == 3,
              QStringLiteral("top bar still has [%1] · %2 · %3 · Export Selected opens the dialog %4 · batch "
                             "buttons %5/3")
                  .arg(left.join(QStringLiteral(", ")), seen.join(QStringLiteral(", ")),
                       bad.join(QStringLiteral("; ")))
                  .arg(opened)
                  .arg(batch));
        // the breadcrumb: scan › print · size · bit depth
        QQuickItem* crumbScan = findItem(QStringLiteral("breadcrumbScan"));
        QQuickItem* crumbTail = findItem(QStringLiteral("breadcrumbTail"));
        const QVariantMap item = app_->currentItem();
        const QString tail = crumbTail ? crumbTail->property("text").toString() : QString();
        const bool crumb =
            crumbScan && crumbTail && shown(crumbScan) && shown(crumbTail) &&
            crumbScan->property("text").toString() == app_->currentScan().value("name").toString() &&
            tail.contains(QStringLiteral("› ")) && tail.contains(item.value("label").toString()) &&
            tail.contains(QString::number(app_->currentScan().value("bits").toInt()));
        check(QStringLiteral("U031 the top bar shows the breadcrumb scan › print · size · bit depth"), crumb,
              QStringLiteral("'%1' '%2'")
                  .arg(crumbScan ? crumbScan->property("text").toString() : QStringLiteral("(none)"), tail));
    }

    // ---- toasts: at most three, newest at the bottom; info/success 4 s, warning 8 s, error until closed
    {
        QQuickItem* toasts = findItem(QStringLiteral("toasts"));
        auto shownToasts = [&] {
            QList<QQuickItem*> out;
            if (toasts)
                for (QQuickItem* t : toasts->childItems())
                    if (t->objectName() == QLatin1String("toast") && t->isVisible()) out << t;
            std::sort(out.begin(), out.end(), [](QQuickItem* a, QQuickItem* b) { return a->y() < b->y(); });
            return out;
        };
        auto texts = [&] {
            QStringList s;
            for (QQuickItem* t : shownToasts())
                s << t->property("text").toString();
            return s;
        };
        // start from none
        for (int guard = 0; guard < 20 && !shownToasts().isEmpty(); ++guard) {
            QQuickItem* t = shownToasts().first();
            QMetaObject::invokeMethod(toasts, "dismiss", Q_ARG(QVariant, t->property("index")));
            QCoreApplication::processEvents();
        }
        auto push = [&](const char* text, const char* kind) {
            QMetaObject::invokeMethod(toasts, "push", Q_ARG(QVariant, QString::fromLatin1(text)),
                                      Q_ARG(QVariant, QString::fromLatin1(kind)), Q_ARG(QVariant, QVariant()),
                                      Q_ARG(QVariant, QVariant()));
            QCoreApplication::processEvents();
        };
        QElapsedTimer t;
        t.start();
        push("T-info", "info");
        push("T-success", "success");
        push("T-warning", "warning");
        push("T-error", "error");
        push("T-info2", "info");
        pause(100);
        const QStringList five = texts();
        QStringList lifetimes;
        for (QQuickItem* q : shownToasts())
            lifetimes << QStringLiteral("%1 %2")
                             .arg(q->property("kind").toString())
                             .arg(q->property("lifetime").toInt());
        snapshot(QStringLiteral("U031-toasts"));
        waitUntil([&] { return t.elapsed() > 4600; }, 6000);
        const QStringList at46 = texts();
        waitUntil([&] { return t.elapsed() > 8600; }, 6000);
        const QStringList at86 = texts();
        QQuickItem* close =
            shownToasts().isEmpty() ? nullptr : partOf(shownToasts().first(), [&](QQuickItem* i) {
                return i->objectName() == QLatin1String("toastClose");
            });
        click(close);
        settle();
        const QStringList closed = texts();
        const QStringList expect5{QStringLiteral("T-warning"), QStringLiteral("T-error"),
                                  QStringLiteral("T-info2")};
        check(
            QStringLiteral("U031 toasts: at most three, newest at the bottom; info/success 4 s, warning 8 s, "
                           "error until closed"),
            five == expect5 &&
                at46 == QStringList({QStringLiteral("T-warning"), QStringLiteral("T-error")}) &&
                at86 == QStringList({QStringLiteral("T-error")}) && closed.isEmpty(),
            QStringLiteral("after five: [%1] (%2) · 4.6 s: [%3] · 8.6 s: [%4] · closed: [%5]")
                .arg(five.join(QStringLiteral(", ")), lifetimes.join(QStringLiteral(", ")),
                     at46.join(QStringLiteral(", ")), at86.join(QStringLiteral(", ")),
                     closed.join(QStringLiteral(", "))));
    }

    // ---- snapshots in the other theme: switch with the rail hidden, the running indicator and its popover
    {
        const bool dark = app_->settings().value("theme").toString() != QLatin1String("light");
        app_->setSetting(QStringLiteral("theme"), dark ? QStringLiteral("light") : QStringLiteral("dark"));
        app_->setSetting(QStringLiteral("showLeftRail"), false);
        settle();
        app_->jobRunner()->setTestDelayMs(4000);
        app_->exportImageAreas({});
        settle();
        if (QQuickItem* edit = findItem(QStringLiteral("activityEdit"))) click(edit);
        settle();
        snapshot(QStringLiteral("U031-other-theme-edit"));
        key(Qt::Key_Escape, Qt::NoModifier, true);
        key(Qt::Key_Escape, Qt::NoModifier, false);
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
        settle();
        if (QQuickItem* lib = findItem(QStringLiteral("activityLibrary"))) click(lib);
        settle();
        snapshot(QStringLiteral("U031-other-theme-library"));
        key(Qt::Key_Escape, Qt::NoModifier, true);
        key(Qt::Key_Escape, Qt::NoModifier, false);
        app_->jobRunner()->cancelAll();
        app_->waitIdle(60000);
        app_->jobRunner()->model()->clearFinished();
    }
    restore();
}

} // namespace fkapp
