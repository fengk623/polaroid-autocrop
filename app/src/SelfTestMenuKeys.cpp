// Self-test checks for the keyboard and the menus (#195, Windows test of 232.1): while a menu is open the
// keys belong to it and change nothing behind it; Alt + letter opens a menu of the in-window menu bar.
#include "AppController.hpp"
#include "SelfTest.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QQuickItem>
#include <QQuickWindow>

namespace fkapp {

namespace {
void settle() {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < 300)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}
} // namespace

void SelfTest::runMenuKeys() {
    const QString base = QDir(dir_).filePath(QStringLiteral("menukeys"));
    QDir(base).removeRecursively();
    QDir().mkpath(base);
    QMetaObject::invokeMethod(window_, "closeDialogs");
    const QVariant workspace = app_->settings().value(QStringLiteral("workspace"));
    const auto press = [&](int k, Qt::KeyboardModifiers mods = Qt::NoModifier, const QString& text = {}) {
        key(k, mods, true, text);
        key(k, mods, false, text);
        settle();
    };
    const QString folder = makeLibrary(2, QDir(base).filePath(QStringLiteral("lib")));
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    const bool opened = !folder.isEmpty() && app_->openLibrary(folder);
    window_->setProperty("homeShown", false);
    settle();
    const auto minRating = [&] { return app_->libraryView().value(QStringLiteral("minRating")).toInt(); };
    const auto focusName = [&] {
        QObject* o = window_->activeFocusItem();
        return o ? QStringLiteral("%1 %2").arg(QLatin1String(o->metaObject()->className()), o->objectName())
                 : QStringLiteral("none");
    };
    const auto ratings = [&] {
        int sum = 0;
        for (const auto& sc : app_->project().scans)
            for (const auto& it : sc.items)
                sum += it.library.rating;
        return sum;
    };

    // an open context menu, in both workspaces' way of opening it: the in-window bar where there is one
    QQuickItem* entry = findItemIf([](QQuickItem* it) {
        QObject* m = it->property("menu").value<QObject*>();
        return m && m->objectName() == QLatin1String("menuPrint");
    });
    if (window_->property("isMac").toBool() || !entry) {
        skip(QStringLiteral("#195 keys belong to the open menu; Alt + letter opens one"),
             QStringLiteral("native macOS menu bar: not reachable offscreen"));
        app_->setSetting(QStringLiteral("workspace"), workspace);
        return;
    }
    QObject* menu = entry->property("menu").value<QObject*>();
    const auto isOpen = [&] { return menu->property("visible").toBool(); };
    const auto row = [&] { return menu->property("currentIndex").toInt(); };

    app_->setLibraryView(QStringLiteral("minRating"), 3);
    settle();
    QQuickItem* stars = findItem(QStringLiteral("libraryMinRating"));
    if (stars) stars->forceActiveFocus(Qt::MouseFocusReason);
    settle();
    // as a user does it: the list opened with the mouse, an entry taken with the keys, then the menu
    if (stars) click(stars);
    settle();
    press(Qt::Key_Up);
    press(Qt::Key_Down);
    press(Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
    const int set = minRating();
    const QString before = focusName();
    click(entry);
    settle();
    const bool byMouse = isOpen();
    const QString during = focusName();
    press(Qt::Key_Down);
    const int first = row();
    press(Qt::Key_Down);
    const int second = row();
    press(Qt::Key_Up);
    const int third = row();
    const int filter = minRating();
    check(QStringLiteral("#195 arrow keys move in the open menu, not in the star filter behind it"),
          opened && stars && byMouse && isOpen() && set == 3 && filter == set && first >= 0 &&
              second > first && third == first,
          QStringLiteral(
              "library %1, menu open %2 then %3, rows %4 %5 %6, filter %7 then %8; focus '%9' then '%10'")
              .arg(opened)
              .arg(byMouse)
              .arg(isOpen())
              .arg(first)
              .arg(second)
              .arg(third)
              .arg(set)
              .arg(filter)
              .arg(before, during));
    press(Qt::Key_Escape);
    const bool closed = !isOpen();
    settle();

    // the steps of the report: nothing marked yet, and Up is the first key (pressed again and again)
    if (stars) stars->forceActiveFocus(Qt::MouseFocusReason);
    settle();
    click(entry);
    settle();
    const bool openForUp = isOpen();
    QStringList seen;
    for (int i = 0; i < 3; ++i) {
        press(Qt::Key_Up);
        seen << QStringLiteral("%1/%2/%3").arg(isOpen()).arg(row()).arg(minRating());
    }
    check(QStringLiteral("#195 Up as the first key in a menu changes nothing behind it"),
          openForUp && isOpen() && row() >= 0 && minRating() == set,
          QStringLiteral("open %1, then open/row/filter after each Up: %2; focus '%3'")
              .arg(openForUp)
              .arg(seen.join(QStringLiteral(", ")), focusName()));
    if (isOpen()) QMetaObject::invokeMethod(menu, "close");
    settle();
    app_->setLibraryView(QStringLiteral("minRating"), 0);
    settle();

    // single keys that rate, switch the workspace or hide the panels wait until the menu is closed
    app_->selectAllItems();
    click(entry);
    settle();
    const bool again = isOpen();
    const int rated = ratings();
    press(Qt::Key_4, Qt::NoModifier, QStringLiteral("4"));
    press(Qt::Key_D, Qt::NoModifier, QStringLiteral("d"));
    const bool kept = ratings() == rated && app_->settings().value(QStringLiteral("workspace")).toString() ==
                                                QLatin1String("library");
    press(Qt::Key_Escape);
    check(QStringLiteral("#195 single keys act on nothing behind an open menu"), closed && again && kept,
          QStringLiteral("closed by Esc %1, open again %2, ratings %3 then %4, workspace %5")
              .arg(closed)
              .arg(again)
              .arg(rated)
              .arg(ratings())
              .arg(app_->settings().value(QStringLiteral("workspace")).toString()));

    for (const char* where : {"library", "edit"}) {
        app_->setSetting(QStringLiteral("workspace"), QString::fromLatin1(where));
        settle();
        if (isOpen()) QMetaObject::invokeMethod(menu, "close");
        settle();
        const QString item = app_->currentItemId();
        const QString focus = focusName();
        key(Qt::Key_Alt, Qt::AltModifier, true); // as a keyboard sends it
        press(Qt::Key_P, Qt::AltModifier, QStringLiteral("p"));
        key(Qt::Key_Alt, Qt::NoModifier, false);
        settle();
        const bool altOpens = isOpen();
        press(Qt::Key_Down);
        press(Qt::Key_Down);
        const int at = row();
        press(Qt::Key_Right); // the next menu, as in every menu bar; not the next print
        const bool same = app_->currentItemId() == item;
        press(Qt::Key_Escape);
        check(QStringLiteral("#195 Alt+P opens the Photo menu and the keys stay in it (%1)")
                  .arg(QLatin1String(where)),
              altOpens && at >= 1 && same,
              QStringLiteral("opened %1, row %2, print unchanged %3, focus before '%4', title '%5'")
                  .arg(altOpens)
                  .arg(at)
                  .arg(same)
                  .arg(focus, entry->property("text").toString()));
    }
    QMetaObject::invokeMethod(window_, "closeDialogs");
    app_->setSetting(QStringLiteral("workspace"), workspace);
    settle();
}

} // namespace fkapp
