// Self-test section for F17 U032 (PRD F17 A6, A7, A9, A23; pro-polish-spec §4.3, §4.5, §4.13): rail sections
// keep their open/closed state across a settings reload, solo mode and expand/collapse all per rail (mouse
// with modifiers, the header menu, the keyboard), the right rail's full-width tabs and one-row workflow
// steps, the label column computed from the widest label of the language, number fields reset by a
// double-click on their label in one undo step with a "changed" dot, and the wheel stepping a field only
// while it has the focus.
#include "AppController.hpp"
#include "SelfTest.hpp"
#include "util.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJSValue>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <memory>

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

void settle(int ms = 250) {
    waitUntil([] { return false; }, ms);
}

bool shownItem(const QQuickItem* it) {
    for (const QQuickItem* p = it; p; p = p->parentItem())
        if (!p->isVisible() || p->opacity() <= 0.01) return false;
    return true;
}

/// The settings file the app writes (as AppController), read as text: what the next start reads.
QString settingsFileText() {
    const QByteArray dir = qgetenv("FK_SETTINGS_DIR");
    std::unique_ptr<QSettings> qs;
    if (!dir.isEmpty())
        qs = std::make_unique<QSettings>(
            QDir(QString::fromLocal8Bit(dir)).filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    else
        qs = std::make_unique<QSettings>(QSettings::IniFormat, QSettings::UserScope,
                                         QStringLiteral("FrameKeeper"), QStringLiteral("FrameKeeper"));
    QFile f(qs->fileName());
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

QVariant plainValue(const QVariant& v) {
    return v.metaType() == QMetaType::fromType<QJSValue>() ? v.value<QJSValue>().toVariant() : v;
}

/// The entries of a Qt Quick Controls Menu, created or not.
QQuickItem* menuEntry(QObject* menu, const QString& name) {
    const int n = menu ? menu->property("count").toInt() : 0;
    for (int i = 0; i < n; ++i) {
        QQuickItem* e = nullptr;
        QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem*, e), Q_ARG(int, i));
        if (e && e->objectName() == name) return e;
    }
    return nullptr;
}

} // namespace

QList<QQuickItem*> SelfTest::railSections(const QString& railKey) const {
    QList<QQuickItem*> out;
    findItemIf([&](QQuickItem* i) {
        if (i->property("fkSection").toBool() && i->property("railKey").toString() == railKey) out << i;
        return false;
    });
    return out;
}

QQuickItem* SelfTest::sectionByKey(const QString& key) const {
    return findItemIf([&](QQuickItem* i) {
        return i->property("fkSection").toBool() && i->property("sectionKey").toString() == key;
    });
}

QQuickItem* SelfTest::sectionHeader(QQuickItem* section) const {
    if (!section) return nullptr;
    for (QQuickItem* c : section->childItems())
        if (c->objectName() == QLatin1String("sectionHeader")) return c;
    return nullptr;
}

void SelfTest::scrollIntoView(QQuickItem* item) {
    if (!item) return;
    for (QQuickItem* p = item->parentItem(); p; p = p->parentItem())
        if (p->inherits("QQuickFlickable")) {
            auto* content = p->property("contentItem").value<QQuickItem*>();
            const double y = item->mapToItem(content, QPointF(0, 0)).y();
            const double maxY = std::max(0.0, p->property("contentHeight").toDouble() - p->height());
            p->setProperty("contentY", std::clamp(y - p->height() / 3, 0.0, maxY));
            settle(120);
            return;
        }
}

void SelfTest::expandSections(bool expanded) {
    // every rail section open (FK-009 inspects every label) or back to its default state
    findItemIf([&](QQuickItem* i) {
        if (i->property("fkSection").toBool())
            i->setProperty("expanded", expanded ? true : i->property("defaultExpanded").toBool());
        return false;
    });
    settle(150);
}

void SelfTest::runPanels() {
    QMetaObject::invokeMethod(window_, "closeDialogs");
    const QVariantMap saved = app_->settings();
    const QStringList keys{"workspace", "showLeftRail", "showRightRail", "rightTab", "safetyMargin", "theme"};
    window_->resize(1440, 900);
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    app_->setSetting(QStringLiteral("showLeftRail"), true);
    app_->setSetting(QStringLiteral("showRightRail"), true);
    app_->setSetting(QStringLiteral("rightTab"), 0);
    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    settle();
    // earlier scenarios open sections (their state is saved); these checks start from each one's default
    expandSections(false);
    const QString id = app_->currentItemId();
    const QString rail = QStringLiteral("right.boundaries");
    const QList<QQuickItem*> bounds = railSections(rail);
    QQuickItem* outer = sectionByKey(QStringLiteral("right.boundaries.outer"));
    QQuickItem* inner = sectionByKey(QStringLiteral("right.boundaries.inner"));
    QQuickItem* geometry = sectionByKey(QStringLiteral("right.boundaries.geometry"));
    QQuickItem* margin = sectionByKey(QStringLiteral("right.boundaries.safetyMargin"));
    const bool present = !id.isEmpty() && bounds.size() == 4 && outer && inner && geometry && margin &&
                         sectionHeader(outer) && sectionHeader(geometry);
    check(QStringLiteral("U032 setup: a print, the Boundaries tab's four sections with keys and headers"),
          present, QStringLiteral("item '%1', %2 sections in %3").arg(id).arg(bounds.size()).arg(rail));
    if (!present) return;
    auto open = [](QQuickItem* s) { return s->property("expanded").toBool(); };
    auto states = [&](const QList<QQuickItem*>& list) {
        QStringList out;
        for (QQuickItem* s : list)
            out << s->property("sectionKey").toString().section(QLatin1Char('.'), -1) + (open(s) ? "+" : "-");
        return out.join(QLatin1Char(' '));
    };
    // a real click on a header (away from its buttons), with modifiers
    auto clickHeader = [&](QQuickItem* s, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QQuickItem* h = sectionHeader(s);
        if (!h) return false;
        scrollIntoView(h);
        if (!shownItem(h)) return false;
        const QPointF at(40, h->height() / 2);
        mouse(h, at, QEvent::MouseButtonPress, mods);
        mouse(h, at, QEvent::MouseButtonRelease, mods);
        settle(80);
        return true;
    };

    // ---- spec §4.5: the Boundaries tab opens with Outer and Inner
    check(QStringLiteral(
              "U032 the Boundaries tab opens with Outer and Inner expanded (Geometry and Safety margin "
              "folded)"),
          open(outer) && open(inner) && !open(geometry) && !open(margin), states(bounds));

    // ---- A6: open/closed persists per section across a settings reload
    {
        const bool clicked = clickHeader(outer);
        const bool closed = !open(outer);
        app_->storedSetting(QStringLiteral("theme")); // syncs the settings file
        const QString text = settingsFileText();
        const bool onDisk = text.contains(QStringLiteral("right.boundaries.outer=false"));
        // a new section with the same key (the next start) starts closed; another key starts at its default
        QQmlEngine* engine = qmlEngine(window_);
        auto make = [&](const QString& key) -> QObject* {
            if (!engine) return nullptr;
            QQmlComponent c(engine);
            c.setData(QStringLiteral("import FrameKeeper\nSection { sectionKey: \"%1\" }").arg(key).toUtf8(),
                      QUrl());
            return c.create();
        };
        QObject* again = make(QStringLiteral("right.boundaries.outer"));
        QObject* fresh = make(QStringLiteral("selftest.unused.section"));
        const bool restored = again && again->property("expanded").toBool() == false && fresh &&
                              fresh->property("expanded").toBool() == true;
        delete again;
        delete fresh;
        clickHeader(outer);
        app_->storedSetting(QStringLiteral("theme"));
        const bool reopened =
            open(outer) && settingsFileText().contains(QStringLiteral("right.boundaries.outer=true"));
        check(QStringLiteral(
                  "U032 A6 a section's open/closed state is stored per section and read back after a "
                  "settings reload"),
              clicked && closed && onDisk && restored && reopened,
              QStringLiteral(
                  "clicked %1, closed %2, in the settings file %3, a new section with the key starts "
                  "closed (and another open) %4, opened again and stored %5")
                  .arg(clicked)
                  .arg(closed)
                  .arg(onDisk)
                  .arg(restored)
                  .arg(reopened));
    }

    // ---- A7: Ctrl/⌘-click = expand or collapse all, in this rail only
    {
        QQuickItem* exportFirst = sectionByKey(QStringLiteral("right.export.imageArea"));
        QQuickItem* leftScans = sectionByKey(QStringLiteral("editLeft.scans"));
        const bool otherOpen0 = exportFirst && open(exportFirst), leftOpen0 = leftScans && open(leftScans);
        clickHeader(outer, Qt::ControlModifier); // Outer is open: everything closes
        const bool allClosed = std::none_of(bounds.begin(), bounds.end(), open);
        const QString closedStates = states(bounds);
        clickHeader(geometry, Qt::ControlModifier); // Geometry is closed: everything opens
        const bool allOpen = std::all_of(bounds.begin(), bounds.end(), open);
        const bool othersKept =
            exportFirst && open(exportFirst) == otherOpen0 && leftScans && open(leftScans) == leftOpen0;
        check(QStringLiteral(
                  "U032 A7 Ctrl/⌘-click on a header collapses, then expands, every section of its rail "
                  "and no other"),
              allClosed && allOpen && othersKept,
              QStringLiteral(
                  "after Ctrl-click on open Outer: %1; after Ctrl-click on closed Geometry: %2; Export "
                  "and left rail kept %3")
                  .arg(closedStates, states(bounds))
                  .arg(othersKept));
    }

    // ---- A7: Alt/Option-click = solo mode, persisted per rail
    {
        clickHeader(inner, Qt::AltModifier);
        const bool soloOn = inner->property("solo").toBool() && outer->property("solo").toBool();
        const QString afterAlt = states(bounds);
        const bool onlyInner = open(inner) && !open(outer) && !open(geometry) && !open(margin);
        clickHeader(geometry); // opening another closes Inner
        const QString afterOpen = states(bounds);
        const bool swapped = open(geometry) && !open(inner) && !open(outer);
        app_->storedSetting(QStringLiteral("theme"));
        const bool stored = settingsFileText().contains(QStringLiteral("right.boundaries=true"));
        clickHeader(inner, Qt::AltModifier); // off again
        const bool soloOff = !inner->property("solo").toBool() && !geometry->property("solo").toBool();
        clickHeader(outer); // opens without closing the others
        const bool plain = open(outer) && open(geometry);
        app_->storedSetting(QStringLiteral("theme"));
        const bool storedOff = settingsFileText().contains(QStringLiteral("right.boundaries=false"));
        check(QStringLiteral(
                  "U032 A7 Alt/Option-click turns solo mode on for the rail (opening one section closes "
                  "the others), stored per rail; Alt-click again turns it off"),
              soloOn && onlyInner && swapped && stored && soloOff && plain && storedOff,
              QStringLiteral(
                  "solo on %1 → %2; Geometry opened → %3; stored %4; solo off %5, Outer opened → %6; "
                  "stored off %7")
                  .arg(soloOn)
                  .arg(afterAlt, afterOpen)
                  .arg(stored)
                  .arg(soloOff)
                  .arg(states(bounds))
                  .arg(storedOff));
    }

    // ---- A7: the header's context menu offers the same
    {
        QQuickItem* h = sectionHeader(outer);
        scrollIntoView(h);
        QObject* menu = h->findChild<QObject*>(QStringLiteral("sectionMenu"));
        auto pick = [&](const char* name) {
            rightClick(h, QPointF(40, h->height() / 2));
            settle(150);
            const bool shown = menu && menu->property("visible").toBool();
            QQuickItem* e = menuEntry(menu, QString::fromLatin1(name));
            const bool clicked = shown && e && click(e);
            settle(150);
            if (menu && menu->property("visible").toBool()) QMetaObject::invokeMethod(menu, "close");
            return clicked;
        };
        const bool c1 = pick("sectionMenuCollapseAll");
        const bool collapsed = std::none_of(bounds.begin(), bounds.end(), open);
        const bool c2 = pick("sectionMenuExpandAll");
        const bool expanded = std::all_of(bounds.begin(), bounds.end(), open);
        const bool c3 = pick("sectionMenuSolo");
        const bool solo = outer->property("solo").toBool() && open(outer) && !open(inner);
        const bool c4 = pick("sectionMenuSolo");
        const bool soloOff = !outer->property("solo").toBool();
        // Reset This Section: only where the section has a reset
        rightClick(h, QPointF(40, h->height() / 2));
        settle(150);
        QQuickItem* resetOuter = menuEntry(menu, QStringLiteral("sectionMenuReset"));
        if (resetOuter && (!resetOuter->isVisible() || resetOuter->height() <= 0)) resetOuter = nullptr;
        if (menu) QMetaObject::invokeMethod(menu, "close");
        settle(100);
        check(QStringLiteral(
                  "U032 A7 the header's context menu: Collapse All, Expand All, Solo Mode on and off, "
                  "Reset This Section where the section can be reset"),
              c1 && collapsed && c2 && expanded && c3 && solo && c4 && soloOff && resetOuter,
              QStringLiteral("collapse %1/%2, expand %3/%4, solo %5/%6, off %7/%8, reset entry %9")
                  .arg(c1)
                  .arg(collapsed)
                  .arg(c2)
                  .arg(expanded)
                  .arg(c3)
                  .arg(solo)
                  .arg(c4)
                  .arg(soloOff)
                  .arg(resetOuter != nullptr));
    }

    // ---- §4.3 keyboard: the header takes the focus; Left / Right / Space / Enter
    {
        QQuickItem* h = sectionHeader(geometry);
        scrollIntoView(h);
        geometry->setProperty("expanded", true);
        h->forceActiveFocus(Qt::TabFocusReason);
        settle(50);
        const bool focused = h->hasActiveFocus();
        auto press = [&](int k, const QString& text = {}) {
            key(k, Qt::NoModifier, true, text);
            key(k, Qt::NoModifier, false, text);
            settle(40);
        };
        press(Qt::Key_Left);
        const bool left = !open(geometry);
        press(Qt::Key_Right);
        const bool right = open(geometry);
        press(Qt::Key_Space, QStringLiteral(" "));
        const bool space = !open(geometry);
        press(Qt::Key_Return, QStringLiteral("\r"));
        const bool enter = open(geometry);
        if (QObject* cv = findCanvas()) qobject_cast<QQuickItem*>(cv)->forceActiveFocus();
        const bool stayed = app_->currentItemId() == id; // ← / → did not step to another print
        check(QStringLiteral(
                  "U032 a section header takes the keyboard focus; Left collapses, Right expands, Space "
                  "and Enter toggle (the window's arrow shortcuts stand aside)"),
              focused && left && right && space && enter && stayed,
              QStringLiteral("focus %1, Left %2, Right %3, Space %4, Enter %5, same print %6")
                  .arg(focused)
                  .arg(left)
                  .arg(right)
                  .arg(space)
                  .arg(enter)
                  .arg(stayed));
    }

    // ---- A9: the tabs span the rail under the header; the workflow steps are one 20 px row
    {
        QQuickItem* r = findItem(QStringLiteral("rightRail"));
        QQuickItem* tabs = findItem(QStringLiteral("rightTabs"));
        QQuickItem* steps = findItem(QStringLiteral("workflowSteps"));
        QString detail = QStringLiteral("missing");
        bool ok = false;
        if (r && tabs && steps) {
            const QRectF rr = r->mapRectToScene(QRectF(0, 0, r->width(), r->height()));
            const QRectF tr = tabs->mapRectToScene(QRectF(0, 0, tabs->width(), tabs->height()));
            const QRectF sr = steps->mapRectToScene(QRectF(0, 0, steps->width(), steps->height()));
            QList<double> widths;
            findItemIf([&](QQuickItem* i) {
                if (tabs->isAncestorOf(i) && i->inherits("QQuickAbstractButton")) widths << i->width();
                return false;
            });
            const double wmin = widths.isEmpty() ? 0 : *std::min_element(widths.begin(), widths.end());
            const double wmax = widths.isEmpty() ? 0 : *std::max_element(widths.begin(), widths.end());
            const int railHeader = 40;
            ok = std::abs(tr.width() - (rr.width() - 24)) <= 1.5 && tr.top() - rr.top() >= railHeader - 1 &&
                 tr.top() - rr.top() <= railHeader + 4 && widths.size() == 3 && wmax - wmin <= 1 &&
                 sr.height() <= 22 && sr.top() >= rr.top() && sr.bottom() <= rr.top() + railHeader;
            detail =
                QStringLiteral("rail %1 px, tabs %2 px at +%3, segments %4–%5 px (%6); steps %7 px high at "
                               "+%8")
                    .arg(rr.width())
                    .arg(tr.width())
                    .arg(tr.top() - rr.top())
                    .arg(wmin)
                    .arg(wmax)
                    .arg(widths.size())
                    .arg(sr.height())
                    .arg(sr.top() - rr.top());
        }
        check(QStringLiteral(
                  "U032 A9 the right rail's tabs span the rail directly under its header; the workflow "
                  "steps are one 20 px row in the header"),
              ok, detail);
    }
    runLabelColumn();

    // ---- A23: double-click a label resets in one undo step; a changed value shows a dot
    {
        app_->selectItem(id);
        app_->setSetting(QStringLiteral("rightTab"), 2);
        settle();
        app_->setItemMaskMode(id, QStringLiteral("feather"));
        settle();
        QQuickItem* row = findItem(QStringLiteral("maskWidthRow"));
        if (QQuickItem* mask = sectionByKey(QStringLiteral("right.relink.mask")))
            mask->setProperty("expanded", true);
        settle();
        auto width = [&] {
            const fk::ItemRecord* it = app_->item(toStd(id));
            return it ? it->composite.mask.width : -1.0;
        };
        auto dotShown = [&] {
            QQuickItem* dot = nullptr;
            if (row)
                findItemIf([&](QQuickItem* i) {
                    if (row->isAncestorOf(i) && i->objectName() == QLatin1String("fieldModifiedDot")) dot = i;
                    return dot != nullptr;
                });
            return dot && shownItem(dot);
        };
        const double w0 = width();
        const bool dot0 = dotShown();
        const double w1 = w0 + (w0 > 0.2 ? -0.1 : 0.1);
        app_->setItemMaskWidth(id, w1);
        settle();
        const double w1real = width();
        const bool dot1 = dotShown();
        QQuickItem* area = nullptr;
        if (row)
            findItemIf([&](QQuickItem* i) {
                if (row->isAncestorOf(i) && i->objectName() == QLatin1String("fieldLabelArea")) area = i;
                return area != nullptr;
            });
        if (area) scrollIntoView(area);
        const bool can = area && shownItem(area);
        if (can) doubleClick(area);
        settle();
        const double w2 = width();
        const bool dot2 = dotShown();
        app_->undo();
        settle();
        const double w3 = width(); // one step back: the value before the reset
        app_->redo();
        settle();
        const double w4 = width();
        check(QStringLiteral(
                  "U032 A23 a changed mask width shows a dot on its label; double-clicking the label "
                  "resets it to the default in one undo step"),
              !dot0 && dot1 && can && std::abs(w2 - w0) < 1e-9 && !dot2 && std::abs(w3 - w1real) < 1e-9 &&
                  std::abs(w4 - w0) < 1e-9 && std::abs(w1real - w0) > 1e-9,
              QStringLiteral(
                  "default %1 (dot %2) → %3 (dot %4) → double-click %5 → %6 (dot %7); undo → %8, redo "
                  "→ %9")
                  .arg(w0)
                  .arg(dot0)
                  .arg(w1real)
                  .arg(dot1)
                  .arg(can)
                  .arg(w2)
                  .arg(dot2)
                  .arg(w3)
                  .arg(w4));

        // a wheel gesture over the focused live field is one scrub: one undo step
        QQuickItem* field = findItem(QStringLiteral("maskWidthField"));
        auto wheel = [&](QQuickItem* f, int notches) {
            const QPointF local(f->width() / 2, f->height() / 2);
            for (int n = 0; n < std::abs(notches); ++n) {
                QWheelEvent w(f->mapToScene(local), f->mapToGlobal(local), QPoint(),
                              QPoint(0, notches > 0 ? 120 : -120), Qt::NoButton, Qt::NoModifier,
                              Qt::NoScrollPhase, false);
                QCoreApplication::sendEvent(window_, &w);
                QCoreApplication::processEvents();
            }
        };
        bool wheelOk = false;
        QString wheelDetail = QStringLiteral("no field");
        if (field) {
            scrollIntoView(field);
            const double a = width();
            wheel(field, 2); // no focus: nothing changes
            settle(500);
            const double b = width();
            click(field); // focus (a click is never a drag)
            wheel(field, 3);
            settle(700); // the gesture ends 400 ms after the last notch
            const double c = width();
            app_->undo();
            settle();
            const double d = width();
            if (QObject* cv = findCanvas()) qobject_cast<QQuickItem*>(cv)->forceActiveFocus();
            wheelOk = std::abs(a - b) < 1e-9 && c > a + 1e-9 && std::abs(d - a) < 1e-9;
            wheelDetail = QStringLiteral("%1 → wheel without focus %2 → with focus %3 → one undo %4")
                              .arg(a)
                              .arg(b)
                              .arg(c)
                              .arg(d);
        }
        check(QStringLiteral(
                  "U032 A23 the wheel steps the mask width only while it has the focus; a wheel gesture "
                  "is one undo step"),
              wheelOk, wheelDetail);
    }
    {
        // a setting: Safety margin (scrubbable, resettable, its section shows the changed dot too)
        app_->setSetting(QStringLiteral("rightTab"), 0);
        margin->setProperty("expanded", true);
        settle();
        const double def = app_->settingDefault(QStringLiteral("safetyMargin")).toDouble();
        QQuickItem* row = findItem(QStringLiteral("safetyMarginRow"));
        QQuickItem* field = findItem(QStringLiteral("safetyMarginField"));
        const bool scrub = field && field->property("scrubbable").toBool();
        app_->setSetting(QStringLiteral("safetyMargin"), def + 2.5);
        settle();
        const bool rowDot = row && row->property("modified").toBool();
        const bool secDot = margin->property("modified").toBool();
        // wheel over the field without the focus: the rail may scroll, the value stays
        auto wheelOnce = [&](QQuickItem* f) {
            const QPointF local(f->width() / 2, f->height() / 2);
            QWheelEvent w(f->mapToScene(local), f->mapToGlobal(local), QPoint(), QPoint(0, 120), Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(window_, &w);
            QCoreApplication::processEvents();
        };
        double v1 = -1, v2 = -1;
        if (field) {
            scrollIntoView(field);
            field->window()->contentItem()->forceActiveFocus();
            if (QObject* cv = findCanvas()) qobject_cast<QQuickItem*>(cv)->forceActiveFocus();
            wheelOnce(field);
            settle(100);
            v1 = app_->settings().value("safetyMargin").toDouble();
            scrollIntoView(field);
            click(field);
            wheelOnce(field);
            settle(100);
            v2 = app_->settings().value("safetyMargin").toDouble();
            if (QObject* cv = findCanvas()) qobject_cast<QQuickItem*>(cv)->forceActiveFocus();
        }
        QQuickItem* area = nullptr;
        if (row)
            findItemIf([&](QQuickItem* i) {
                if (row->isAncestorOf(i) && i->objectName() == QLatin1String("fieldLabelArea")) area = i;
                return area != nullptr;
            });
        if (area) {
            scrollIntoView(area);
            doubleClick(area);
        }
        settle();
        const double v3 = app_->settings().value("safetyMargin").toDouble();
        const bool cleared =
            row && !row->property("modified").toBool() && !margin->property("modified").toBool();
        check(QStringLiteral(
                  "U032 A23 Safety margin: scrubbable, the wheel steps it only with the focus, a changed "
                  "value marks the row and its section, a double-click on the label resets it"),
              scrub && rowDot && secDot && std::abs(v1 - (def + 2.5)) < 1e-9 &&
                  std::abs(v2 - (def + 3.0)) < 1e-9 && std::abs(v3 - def) < 1e-9 && cleared,
              QStringLiteral(
                  "scrubbable %1, dots %2/%3, wheel without focus → %4, with focus → %5, double-click → "
                  "%6 (default %7), dots cleared %8")
                  .arg(scrub)
                  .arg(rowDot)
                  .arg(secDot)
                  .arg(v1)
                  .arg(v2)
                  .arg(v3)
                  .arg(def)
                  .arg(cleared));
    }
    {
        // every geometry and margin field of the right rail can be scrubbed (corners, frame sizes, mask
        // width)
        QStringList notScrub;
        int fields = 0;
        QQuickItem* r = findItem(QStringLiteral("rightRail"));
        findItemIf([&](QQuickItem* i) {
            if (!r || !r->isAncestorOf(i) || i->metaObject()->indexOfProperty("scrubbable") < 0) return false;
            const QString unit = i->property("unit").toString();
            if (i->property("decimals").toInt() == 0) return false; // JPEG quality: not geometry
            ++fields;
            if (!i->property("scrubbable").toBool())
                notScrub << (i->objectName().isEmpty() ? unit : i->objectName());
            return false;
        });
        check(QStringLiteral(
                  "U032 A23 every geometry and margin number field of the right rail can be scrubbed"),
              fields >= 12 && notScrub.isEmpty(),
              QStringLiteral("%1 fields, not scrubbable: %2")
                  .arg(fields)
                  .arg(notScrub.join(QStringLiteral(", "))));
    }
    snapshot(QStringLiteral("U032-panels"));

    // back to the defaults: sections, solo off, settings
    for (QQuickItem* s : bounds)
        if (s->property("solo").toBool()) QMetaObject::invokeMethod(s, "setSolo", Q_ARG(QVariant, false));
    expandSections(false);
    for (const auto& k : keys)
        app_->setSetting(k, saved.value(k));
    settle();
}

void SelfTest::runLabelColumn() {
    // A9: the label column comes from the widest label of this language (+ 8, 84–132); every label of the
    // rail is in the measured list and fits the column on one line (unless the column is at its maximum, then
    // it wraps)
    if (app_->currentItemId().isEmpty() ||
        app_->settings().value("workspace").toString() != QLatin1String("edit")) {
        // the text scenario's earlier checks may leave the library or an empty project on screen
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
        if (app_->currentItemId().isEmpty()) {
            app_->newProject();
            app_->importScans({scan_});
            app_->waitIdle(300000);
        }
        settle();
    }
    QQuickItem* r = findItem(QStringLiteral("rightRail"));
    if (!r || app_->currentItemId().isEmpty()) {
        check(QStringLiteral("U032 A9 label column setup: the right rail with a print"), false);
        return;
    }
    const QVariant savedTab = app_->settings().value("rightTab");
    app_->setSetting(QStringLiteral("showRightRail"), true);
    const int lw = r->property("lw").toInt();
    const int widest = r->property("widestLabel").toInt();
    QStringList listed;
    for (const QVariant& v : plainValue(r->property("labelTexts")).toList())
        listed << v.toString();
    double maxNatural = 0;
    QStringList unlisted, wrapped;
    int labels = 0;
    for (int tab = 0; tab < 3; ++tab) {
        app_->setSetting(QStringLiteral("rightTab"), tab);
        expandSections(true);
        findItemIf([&](QQuickItem* i) {
            if (!r->isAncestorOf(i) || i->objectName() != QLatin1String("fieldLabel") || !shownItem(i))
                return false;
            const QString t = i->property("text").toString();
            if (t.isEmpty()) return false;
            ++labels;
            maxNatural = std::max(maxNatural, i->implicitWidth());
            if (!listed.contains(t)) unlisted << t;
            if (lw < 132 && i->property("lineCount").toInt() > 1) wrapped << t;
            return false;
        });
    }
    expandSections(false);
    app_->setSetting(QStringLiteral("rightTab"), savedTab);
    const int expected = std::clamp(widest + 8, 84, 132);
    const bool ok = labels > 10 && lw == expected &&
                    lw >= std::min(132, static_cast<int>(std::ceil(maxNatural)) + 8) && unlisted.isEmpty() &&
                    wrapped.isEmpty();
    check(QStringLiteral(
              "U032 A9 the right rail's label column is the widest label of the language + 8 (84–132) and "
              "every label fits it"),
          ok,
          QStringLiteral(
              "language %1: column %2 px (widest listed %3, widest shown %4, %5 labels); not listed: %6; "
              "wrapped: %7")
              .arg(app_->settings().value("language").toString())
              .arg(lw)
              .arg(widest)
              .arg(maxNatural, 0, 'f', 1)
              .arg(labels)
              .arg(unlisted.join(QStringLiteral(", ")), wrapped.join(QStringLiteral(", "))));
}

} // namespace fkapp
