// Self-test checks for the Windows acceptance findings W-2, W-4 to W-7, W-9, W-10 and W-13 (U057, issues
// #73–#81, BUGLOG rows W-n). They run on every OS: the findings were seen on Windows at 200 % but none is
// Windows-only.
#include "AppController.hpp"
#include "SelfTest.hpp"
#include "util.hpp"

#include <QAbstractItemModel>
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QWheelEvent>

#include <algorithm>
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

bool waitFor(const std::function<bool()>& cond, int ms) {
    QElapsedTimer t;
    t.start();
    while (!cond()) {
        if (t.elapsed() > ms) return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return true;
}

bool shownNow(QQuickItem* i) {
    for (QQuickItem* p = i; p; p = p->parentItem())
        if (!p->isVisible() || p->opacity() <= 0.01) return false;
    return true;
}

QRectF inScene(QQuickItem* i) {
    return i ? QRectF(i->mapToScene(QPointF(0, 0)), QSizeF(i->width(), i->height())) : QRectF();
}

QList<QQuickItem*> named(QQuickItem* root, const QString& name) {
    QList<QQuickItem*> out;
    std::function<void(QQuickItem*)> walk = [&](QQuickItem* i) {
        if (i->objectName() == name) out << i;
        for (QQuickItem* c : i->childItems())
            walk(c);
    };
    if (root) walk(root);
    return out;
}

/// The tool tips on screen now: the scene rectangle of each open tip and its text.
struct ShownTip {
    QRectF rect;
    QString text;
};
QList<ShownTip> shownTips(QQuickWindow* w) {
    QList<ShownTip> out;
    std::function<void(QQuickItem*)> walk = [&](QQuickItem* i) {
        if (!i->isVisible()) return;
        if (i->inherits("QQuickPopupItem")) {
            QObject* popup = i->parent();
            // the popup item's QObject parent is its popup (QQuickPopupPrivate creates it so)
            if (popup && popup->inherits("QQuickToolTip") && popup->property("opened").toBool())
                out << ShownTip{inScene(i), popup->property("text").toString()};
            return;
        }
        for (QQuickItem* c : i->childItems())
            walk(c);
    };
    QQuickItem* root = w->contentItem();
    while (root && root->parentItem())
        root = root->parentItem();
    if (root) walk(root);
    return out;
}

} // namespace

void SelfTest::checkNumFieldUnits(const QString& where) {
    // W-10 (#80): a field's unit ("mm", "px", "x") never touches or overlaps the number (2 px air at least)
    QStringList bad;
    int seen = 0;
    findItemIf([&](QQuickItem* f) {
        if (f->metaObject()->indexOfProperty("scrubbable") < 0 || !shownNow(f)) return false;
        const QString unit = f->property("unit").toString();
        if (unit.isEmpty()) return false;
        QQuickItem* u = named(f, QStringLiteral("numFieldUnit")).value(0);
        if (!u) {
            // before W-10 the unit text had no name: find it by its text
            for (QQuickItem* c : named(f, QString()))
                if (c->property("text").toString() == unit && c->metaObject()->indexOfProperty("font") >= 0 &&
                    c != f)
                    u = c;
        }
        if (!u) return false;
        ++seen;
        const double textRight = f->width() - f->property("rightPadding").toDouble();
        const double unitLeft = u->mapToItem(f, QPointF(0, 0)).x();
        const double unitW = u->property("contentWidth").toDouble();
        const double textW = f->property("contentWidth").toDouble();
        const double avail =
            f->width() - f->property("leftPadding").toDouble() - f->property("rightPadding").toDouble();
        if (unitLeft - textRight < 2 - 1e-6 || textW > avail + 0.5 || unitLeft + unitW > f->width())
            bad << QStringLiteral("%1 \"%2\" %3: number ends %4, unit %5…%6, width %7 (number %8 of %9)")
                       .arg(f->objectName(), f->property("text").toString(), unit)
                       .arg(textRight)
                       .arg(unitLeft)
                       .arg(unitLeft + unitW)
                       .arg(f->width())
                       .arg(textW)
                       .arg(avail);
        return false;
    });
    check(QStringLiteral("W-10 (#80) number fields keep their unit clear of the number (%1)").arg(where),
          seen > 0 && bad.isEmpty(),
          QStringLiteral("%1 fields with a unit; %2")
              .arg(seen)
              .arg(bad.isEmpty() ? QStringLiteral("ok") : bad.join(QStringLiteral("; "))));
}

void SelfTest::runUnitText() {
    QMetaObject::invokeMethod(window_, "closeDialogs");
    const QVariantMap saved = app_->settings();
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    app_->setSetting(QStringLiteral("showRightRail"), true);
    if (app_->currentItemId().isEmpty()) {
        app_->newProject();
        app_->importScans({scan_});
        app_->waitIdle(300000);
    }
    settleFor(300);
    for (const int tab : {0, 2}) {
        app_->setSetting(QStringLiteral("rightTab"), tab);
        expandSections(true);
        settleFor(250);
        checkNumFieldUnits(QStringLiteral("text scenario, right rail tab %1").arg(tab));
    }
    for (const char* k : {"workspace", "rightTab", "showRightRail"})
        app_->setSetting(QString::fromLatin1(k), saved.value(QString::fromLatin1(k)));
    settleFor(150);
}

void SelfTest::runWinAcceptance() {
    QMetaObject::invokeMethod(window_, "closeDialogs");
    const QVariantMap saved = app_->settings();
    const QString base = QDir(dir_).filePath(QStringLiteral("winacc"));
    QDir(base).removeRecursively();
    QDir().mkpath(base);
    auto press = [&](int k, Qt::KeyboardModifiers mods, const QString& text = {}) {
        key(k, mods, true, text);
        key(k, mods, false, text);
        settleFor(150);
    };
    window_->resize(1440, 900);

    // ================= Edit Photos: one scan with its prints =================
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    app_->setSetting(QStringLiteral("rightTab"), 0);
    app_->setSetting(QStringLiteral("showRightRail"), true);
    app_->newProject();
    app_->importScans({scan_});
    app_->waitIdle(300000);
    settleFor(400);
    const QString id = app_->currentItemId();
    auto corner = [&](int i) {
        const fk::ItemRecord* it = app_->item(toStd(id));
        return it ? QPointF(it->outer.quad.p[i].x, it->outer.quad.p[i].y) : QPointF(-1, -1);
    };
    expandSections(true);
    settleFor(200);

    // ---- W-5 (#75): one click on a number field takes typing; Ctrl/⌘+A then selects the field's text
    // --------
    {
        QQuickItem* fx = findItem(QStringLiteral("cornerX0"));
        if (fx) scrollIntoView(fx);
        settleFor(150);
        const QPointF before = corner(0);
        bool typing = false, allSelected = false, typed = false, oneSelected = false;
        QString detail = QStringLiteral("no corner field");
        if (fx && !id.isEmpty()) {
            click(fx);
            settleFor(150);
            typing = fx->hasActiveFocus() && !fx->property("readOnly").toBool();
            allSelected = !fx->property("text").toString().isEmpty() &&
                          fx->property("selectedText").toString() == fx->property("text").toString();
            // Ctrl/⌘+A: the field's text, not every print of the project
            fx->setProperty("cursorPosition", 0);
            press(Qt::Key_A, Qt::ControlModifier, QStringLiteral("a"));
            const bool fieldSelectAll =
                fx->property("selectedText").toString() == fx->property("text").toString();
            oneSelected =
                app_->selectedItemIds().size() < app_->counts().value(QStringLiteral("prints")).toInt();
            // type a new value over it and commit with Enter
            const QString want = QString::number(std::round(before.x()) + 3.0, 'f', 1);
            for (const QChar ch : want) {
                const int k = ch == QLatin1Char('.') ? Qt::Key_Period : Qt::Key_0 + (ch.unicode() - '0');
                press(k, Qt::NoModifier, QString(ch));
            }
            press(Qt::Key_Return, Qt::NoModifier);
            typed = std::abs(corner(0).x() - want.toDouble()) < 1e-6;
            detail =
                QStringLiteral("after one click: focus %1, read-only %2, value selected %3; Ctrl+A: field "
                               "text selected %4, prints selected %5; typed %6 → x %7")
                    .arg(fx->hasActiveFocus())
                    .arg(fx->property("readOnly").toBool())
                    .arg(allSelected)
                    .arg(fieldSelectAll)
                    .arg(oneSelected ? QStringLiteral("not all") : QStringLiteral("all"))
                    .arg(want)
                    .arg(corner(0).x());
            oneSelected = oneSelected && fieldSelectAll;
        }
        check(QStringLiteral("W-5 (#75) one click on a number field takes typing (value selected); Ctrl+A "
                             "selects its text, not every print"),
              typing && allSelected && oneSelected && typed, detail);
        if (QObject* cv = findCanvas()) qobject_cast<QQuickItem*>(cv)->forceActiveFocus();
        settleFor(100);
    }

    // ---- W-6 (#76): double-click on a corner's label puts that corner back where it was detected ----------
    {
        app_->resetToDetected(id);
        settleFor(150);
        const QPointF detected = corner(0);
        app_->setOuterNumeric(id, 0, detected.x() + 6, detected.y() + 4);
        settleFor(200);
        const QPointF moved = corner(0);
        QQuickItem* row = findItem(QStringLiteral("cornerRow0"));
        if (!row) // before W-6 the row had no name: the row holding the corner field
            if (QQuickItem* fx = findItem(QStringLiteral("cornerX0")))
                for (QQuickItem* p = fx->parentItem(); p && !row; p = p->parentItem())
                    if (p->metaObject()->indexOfProperty("resettable") >= 0) row = p;
        QQuickItem* area = row ? named(row, QStringLiteral("fieldLabelArea")).value(0) : nullptr;
        const bool dot = row && row->property("modified").toBool();
        if (area) {
            scrollIntoView(area);
            doubleClick(area);
        }
        settleFor(200);
        const QPointF reset = corner(0);
        app_->undo();
        settleFor(100);
        const QPointF undone = corner(0);
        auto same = [](QPointF a, QPointF b) {
            return std::abs(a.x() - b.x()) < 1e-6 && std::abs(a.y() - b.y()) < 1e-6;
        };
        check(QStringLiteral("W-6 (#76) double-click on a corner label (Top left) resets that corner to the "
                             "detected position, one undo step; the row shows the changed dot"),
              area && dot && same(reset, detected) && same(undone, moved) && !same(moved, detected),
              QStringLiteral("detected %1,%2 → moved %3,%4 (dot %5) → double-click %6,%7 → undo %8,%9")
                  .arg(detected.x())
                  .arg(detected.y())
                  .arg(moved.x())
                  .arg(moved.y())
                  .arg(dot)
                  .arg(reset.x())
                  .arg(reset.y())
                  .arg(undone.x())
                  .arg(undone.y()));
        // W-7 (#77): with the Outer section changed, its reset and "…" stay where they are on hover
        QQuickItem* sec = sectionByKey(QStringLiteral("right.boundaries.outer"));
        QQuickItem* header = sec ? sectionHeader(sec) : nullptr;
        QQuickItem* resetBtn = sec ? named(sec, QStringLiteral("sectionReset")).value(0) : nullptr;
        QQuickItem* moreBtn = sec ? named(sec, QStringLiteral("sectionMore")).value(0) : nullptr;
        QString d7 = QStringLiteral("no header");
        bool still = false;
        if (header && resetBtn && moreBtn) {
            scrollIntoView(header);
            if (QObject* cv = findCanvas()) {
                auto* c = qobject_cast<QQuickItem*>(cv);
                hover(c, QPointF(c->width() / 2, c->height() / 2)); // the pointer away from the header
                c->forceActiveFocus();
            }
            settleFor(200);
            const QRectF r0 = inScene(resetBtn);
            const bool r0shown = shownNow(resetBtn);
            hover(header, QPointF(header->width() / 2, header->height() / 2));
            settleFor(200);
            const QRectF r1 = inScene(resetBtn), m1 = inScene(moreBtn);
            const bool r1shown = shownNow(resetBtn), m1shown = shownNow(moreBtn);
            // and where the pointer rests on reset, reset stays there (nothing slides under it)
            hover(resetBtn, QPointF(resetBtn->width() / 2, resetBtn->height() / 2));
            settleFor(200);
            const QRectF r2 = inScene(resetBtn);
            still = r0shown && r1shown && m1shown && std::abs(r0.x() - r1.x()) < 0.5 &&
                    std::abs(r1.x() - r2.x()) < 0.5 && !r1.intersects(m1);
            d7 = QStringLiteral(
                     "reset at x %1 (shown %2) → hover %3 (shown %4) → on it %5; … at x %6 (shown %7)")
                     .arg(r0.x())
                     .arg(r0shown)
                     .arg(r1.x())
                     .arg(r1shown)
                     .arg(r2.x())
                     .arg(m1.x())
                     .arg(m1shown);
        }
        check(QStringLiteral("W-7 (#77) a section header's reset and … buttons keep their places on hover"),
              still, d7);
        app_->resetToDetected(id);
        settleFor(100);
    }

    // ---- W-10 (#80): units clear of the numbers, on every right-rail tab ---------------------------------
    for (const int tab : {0, 2}) { // Boundaries (corners) and Relink (mask width); Export has no unit field
        app_->setSetting(QStringLiteral("rightTab"), tab);
        expandSections(true);
        settleFor(250);
        checkNumFieldUnits(QStringLiteral("right rail tab %1").arg(tab));
    }
    app_->setSetting(QStringLiteral("rightTab"), 0);

    // ---- W-13 (#81): the current print's handles never cover its label (any tool, any zoom)
    // -----------------
    if (auto* cv = qobject_cast<QQuickItem*>(findCanvas())) {
        cv->setProperty("mode", QStringLiteral("scan"));
        QStringList hits;
        int layouts = 0;
        for (const char* tool : {"outer", "inner"}) {
            cv->setProperty("tool", QString::fromLatin1(tool));
            for (const double z : {0.0, 25.0, 12.0, 6.0, 50.0}) {
                if (z == 0.0)
                    QMetaObject::invokeMethod(cv, "fit");
                else
                    QMetaObject::invokeMethod(cv, "zoomTo", Q_ARG(double, z));
                settleFor(80);
                QVariantMap lay;
                QMetaObject::invokeMethod(cv, "currentOverlayLayout", Q_RETURN_ARG(QVariantMap, lay));
                if (lay.isEmpty()) continue;
                ++layouts;
                const QRectF lab = lay.value(QStringLiteral("label")).toRectF();
                for (const QVariant& h : lay.value(QStringLiteral("handles")).toList())
                    if (h.toRectF().intersects(lab))
                        hits << QStringLiteral("%1 at %2 %").arg(QString::fromLatin1(tool)).arg(z);
            }
        }
        cv->setProperty("tool", QStringLiteral("select"));
        QMetaObject::invokeMethod(cv, "fit");
        check(QStringLiteral("W-13 (#81) the current print's edit handles never cover its label (outer and "
                             "inner tool, five zooms)"),
              layouts == 10 && hits.isEmpty(),
              QStringLiteral("%1 layouts; covered: %2")
                  .arg(layouts)
                  .arg(hits.isEmpty() ? QStringLiteral("none") : hits.join(QStringLiteral(", "))));
    }

    // ---- W-9 (#79): leaving full screen from a maximised window gives the maximised window back ----------
    {
        const QSize size = window_->size();
        window_->setVisibility(QWindow::Maximized);
        waitFor([&] { return window_->visibility() == QWindow::Maximized; }, 2000);
        const bool maxBefore = window_->visibility() == QWindow::Maximized;
        if (QObject* cv = findCanvas()) qobject_cast<QQuickItem*>(cv)->forceActiveFocus();
        press(Qt::Key_F11, Qt::NoModifier);
        waitFor([&] { return window_->visibility() == QWindow::FullScreen; }, 2000);
        const bool full = window_->visibility() == QWindow::FullScreen;
        press(Qt::Key_F11, Qt::NoModifier);
        waitFor([&] { return window_->visibility() != QWindow::FullScreen; }, 2000);
        settleFor(200);
        const QWindow::Visibility back = window_->visibility();
        window_->setVisibility(QWindow::Windowed);
        settleFor(200);
        window_->resize(size);
        settleFor(200);
        if (app_->platform() == QLatin1String("macos")) {
            // the Mac menu's Full Screen (⌃⌘F) runs the same function; F11 is the Windows/Linux key
            skip(QStringLiteral("W-9 (#79) F11 from a maximised window returns to maximised"),
                 QStringLiteral("F11 is not the full-screen key on macOS (its menu item calls the same "
                                "function)"));
        } else {
            check(QStringLiteral("W-9 (#79) F11 from a maximised window returns to maximised"),
                  maxBefore && full && back == QWindow::Maximized,
                  QStringLiteral("maximised before %1, full screen %2, back to visibility %3 (4 = maximised)")
                      .arg(maxBefore)
                      .arg(full)
                      .arg(static_cast<int>(back)));
        }
    }

    // ================= a library: stars, filmstrip wheel and keys, grid tips =================
    const QString folder = makeLibrary(8, QDir(base).filePath(QStringLiteral("lib")));
    const bool opened = !folder.isEmpty() && app_->openLibrary(folder);
    settleFor(800);
    app_->waitIdle(600000);
    settleFor(300);

    // ---- W-4 (#74): the wheel and Home / End move along the Edit filmstrip -----------------------------
    {
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
        app_->setSetting(QStringLiteral("showFilmstrip"), true);
        settleFor(500);
        QQuickItem* list = findItem(QStringLiteral("filmstripList"));
        const double cw = list ? list->property("contentWidth").toDouble() : 0;
        const bool overflows = list && cw > list->width() + 50;
        double x0 = -1, x1 = -1, x2 = -1;
        if (list) {
            list->setProperty("contentX", list->property("originX").toDouble());
            settleFor(100);
            x0 = list->property("contentX").toDouble();
            const QPointF local(list->width() / 2, list->height() / 2);
            auto wheelAt = [&](int dy) {
                QWheelEvent w(list->mapToScene(local), list->mapToGlobal(local), QPoint(), QPoint(0, dy),
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
                QCoreApplication::sendEvent(window_, &w);
                settleFor(150);
            };
            wheelAt(-120); // a notch towards the user: further along the strip
            wheelAt(-120);
            x1 = list->property("contentX").toDouble();
            wheelAt(120);
            x2 = list->property("contentX").toDouble();
        }
        check(QStringLiteral("W-4 (#74) a vertical mouse wheel scrolls the Edit filmstrip sideways"),
              opened && overflows && x1 > x0 + 20 && x2 < x1 - 10,
              QStringLiteral("library %1, content %2 px in %3 px; contentX %4 → two notches %5 → one back %6")
                  .arg(opened)
                  .arg(cw)
                  .arg(list ? list->width() : 0)
                  .arg(x0)
                  .arg(x1)
                  .arg(x2));
        QStringList order;
        for (const auto& sc : app_->project().scans)
            for (const auto& it : sc.items)
                order << toQ(it.itemId);
        if (QObject* cv = findCanvas()) qobject_cast<QQuickItem*>(cv)->forceActiveFocus();
        if (!order.isEmpty()) app_->selectItem(order.value(1));
        settleFor(150);
        press(Qt::Key_End, Qt::NoModifier);
        settleFor(1500); // thumbnails arrive and set the cells' widths
        const QString atEnd = app_->currentItemId();
        bool lastShown = false;
        QString endDetail;
        if (list) { // the current (last) print's cell is wholly inside the strip
            const QRectF lr = inScene(list);
            for (QQuickItem* c : named(list, QStringLiteral("filmstripCell")))
                if (c->property("current").toBool() && shownNow(c)) {
                    const QRectF r = inScene(c);
                    lastShown = lr.adjusted(-0.5, -0.5, 0.5, 0.5).contains(r);
                    endDetail = QStringLiteral("cell %1…%2 in strip %3…%4")
                                    .arg(r.left())
                                    .arg(r.right())
                                    .arg(lr.left())
                                    .arg(lr.right());
                }
        }
        press(Qt::Key_Home, Qt::NoModifier);
        settleFor(300);
        const QString atHome = app_->currentItemId();
        check(QStringLiteral("W-4 (#74) End / Home go to the last / first print and the filmstrip follows"),
              order.size() > 3 && atEnd == order.last() && atHome == order.first() && lastShown,
              QStringLiteral("%1 prints; End → %2 (last %3, strip at its end %4: %7); Home → %5 (first %6)")
                  .arg(order.size())
                  .arg(atEnd, order.value(order.size() - 1))
                  .arg(lastShown)
                  .arg(atHome, order.value(0))
                  .arg(endDetail));
    }

    // ---- W-2 (#73): every star keeps one fixed icon per state ----------------------------------------
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    window_->setProperty("homeShown", false);
    app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
    app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("grid"));
    settleFor(500);
    auto grid = [&] { return qobject_cast<QAbstractItemModel*>(app_->libraryGridObj()); };
    auto idAt = [&](int row) {
        QAbstractItemModel* m = grid();
        return m ? m->data(m->index(row, 0), Qt::UserRole + 1).toString() : QString();
    };
    {
        app_->librarySelect(idAt(0));
        settleFor(200);
        QQuickItem* info = findItem(QStringLiteral("libraryInfo"));
        // per star: (empty icon, filled icon) and what each looked like at the start
        struct StarIcons {
            QQuickItem* star = nullptr;
            QQuickItem* empty = nullptr;
            QQuickItem* filled = nullptr;
        };
        auto collect = [&] {
            QList<StarIcons> out;
            for (QQuickItem* s : named(info, QStringLiteral("ratingStar")))
                out << StarIcons{s, named(s, QStringLiteral("ratingStarEmpty")).value(0),
                                 named(s, QStringLiteral("ratingStarFilled")).value(0)};
            return out;
        };
        QStringList bad;
        int states = 0;
        QList<StarIcons> first;
        for (const int r : {3, 5, 0, 2, 0}) {
            app_->libraryApplyKey(QVariantMap{{QStringLiteral("rating"), r}}, QStringLiteral("current"),
                                  false);
            settleFor(150);
            const auto stars = collect();
            if (first.isEmpty()) first = stars;
            for (int i = 0; i < stars.size(); ++i) {
                const StarIcons& s = stars[i];
                ++states;
                const bool filled = s.star->property("filled").toBool();
                if (!s.empty || !s.filled) {
                    bad << QStringLiteral("star %1 has no fixed empty/filled icons").arg(i + 1);
                    continue;
                }
                const bool sameObjects =
                    i < first.size() && first[i].empty == s.empty && first[i].filled == s.filled;
                const bool right = s.empty->isVisible() == !filled && s.filled->isVisible() == filled &&
                                   s.empty->property("name").toString() == QLatin1String("starOutline") &&
                                   s.filled->property("name").toString() == QLatin1String("star");
                if (!sameObjects || !right)
                    bad << QStringLiteral(
                               "rating %1 star %2: filled %3, empty icon shown %4, filled icon shown %5")
                               .arg(r)
                               .arg(i + 1)
                               .arg(filled)
                               .arg(s.empty->isVisible())
                               .arg(s.filled->isVisible());
            }
        }
        bad.removeDuplicates();
        check(
            QStringLiteral("W-2 (#73) rating stars: each star shows one of two fixed icons (empty / filled), "
                           "none is recoloured, so an empty star always looks the same"),
            info && states == 25 && bad.isEmpty(),
            QStringLiteral("%1 star states; %2")
                .arg(states)
                .arg(bad.isEmpty() ? QStringLiteral("ok") : bad.mid(0, 4).join(QStringLiteral("; "))));
        app_->libraryApplyKey(QVariantMap{{QStringLiteral("rating"), 0}}, QStringLiteral("current"), false);
    }

    // ---- W-13 (#81): the grid cell's tip stays inside its cell and waits after a dialog
    // -----------------------
    {
        settleFor(300);
        QList<QQuickItem*> cells;
        findItemIf([&](QQuickItem* i) {
            if (i->objectName() == QLatin1String("libraryCell") && shownNow(i)) cells << i;
            return false;
        });
        std::sort(cells.begin(), cells.end(), [](QQuickItem* a, QQuickItem* b) {
            const QRectF ra = inScene(a), rb = inScene(b);
            return ra.y() < rb.y() - 1 || (std::abs(ra.y() - rb.y()) <= 1 && ra.x() < rb.x());
        });
        QQuickItem* cell = cells.value(0); // top left: its tip went over the tabs and the filter row
        QString detail = QStringLiteral("no cell");
        bool inside = false, quietInDialog = false, quietAfter = false;
        if (cell) {
            hover(cell, QPointF(cell->width() / 2, cell->height() / 3));
            settleFor(30);
            hover(cell, QPointF(cell->width() / 2 + 2, cell->height() / 3));
            waitFor([&] { return !shownTips(window_).isEmpty(); }, 2500);
            const auto tips = shownTips(window_);
            const QRectF cr = inScene(cell);
            const QRectF tr = tips.isEmpty() ? QRectF() : tips.front().rect;
            inside = tips.size() == 1 && cr.adjusted(-0.5, -0.5, 0.5, 0.5).contains(tr);
            // a dialog opens over the grid (the pointer stays where it was), then closes
            QMetaObject::invokeMethod(window_, "showSettings");
            settleFor(1500);
            QVariant anyOpen = window_->property("modalOpen");
            quietInDialog = shownTips(window_).isEmpty();
            QMetaObject::invokeMethod(window_, "closeDialogs");
            settleFor(1500);
            quietAfter = shownTips(window_).isEmpty();
            detail = QStringLiteral(
                         "cell %1,%2 %3×%4; tip %5,%6 %7×%8 (%9 tips); dialog open %10: tips %11; after "
                         "it closed: tips %12")
                         .arg(cr.x())
                         .arg(cr.y())
                         .arg(cr.width())
                         .arg(cr.height())
                         .arg(tr.x())
                         .arg(tr.y())
                         .arg(tr.width())
                         .arg(tr.height())
                         .arg(tips.size())
                         .arg(anyOpen.toBool())
                         .arg(shownTips(window_).size() == 0 && quietInDialog ? 0 : 1)
                         .arg(shownTips(window_).size());
        }
        check(
            QStringLiteral("W-13 (#81) a grid cell's tip lies inside its cell (not over the tabs, filter row "
                           "or neighbours); a dialog hides it and it does not come back when the dialog "
                           "closes"),
            inside && quietInDialog && quietAfter, detail);
        if (QQuickItem* g = findItem(QStringLiteral("libraryGrid"))) hover(g, QPointF(2, 2));
        settleFor(200);
    }

    // ---- W-13 (#81): the size slider's tip shows the size after a quick drag
    // ---------------------------------
    {
        QQuickItem* slider = findItem(QStringLiteral("libraryThumbSize"));
        QString detail = QStringLiteral("no slider");
        bool current = false;
        if (slider && shownNow(slider)) {
            const double v0 = slider->property("value").toDouble();
            const double from = slider->property("from").toDouble(), to = slider->property("to").toDouble();
            const double pos = (v0 - from) / std::max(1.0, to - from);
            const double lp = slider->property("leftPadding").toDouble();
            const double aw = slider->property("availableWidth").toDouble();
            const QPointF h0(lp + pos * aw, slider->height() / 2);
            const QPointF h1 = h0 + QPointF(pos > 0.5 ? -aw * 0.35 : aw * 0.35, 0);
            mouse(slider, h0, QEvent::MouseButtonPress);
            for (int k = 1; k <= 6; ++k) {
                mouse(slider, h0 + (h1 - h0) * (k / 6.0), QEvent::MouseMove);
                settleFor(20);
            }
            // the drag ended well within the tip's 600 ms delay; the button is still held (the tip shows
            // while pressed; offscreen there is no hover)
            settleFor(1100);
            const int size = app_->settings().value(QStringLiteral("libraryThumbSize")).toInt();
            const auto tips = shownTips(window_);
            QString text;
            for (const ShownTip& t : tips)
                if (t.text.contains(QStringLiteral(" px"))) text = t.text;
            current = size != static_cast<int>(v0) && text.contains(QStringLiteral(" %1 px").arg(size));
            detail = QStringLiteral("size %1 → %2; tip \"%3\" (%4 tips)")
                         .arg(v0)
                         .arg(size)
                         .arg(QString(text).replace(QLatin1Char('\n'), QLatin1Char(' ')))
                         .arg(tips.size());
            mouse(slider, h1, QEvent::MouseButtonRelease);
            app_->setSetting(QStringLiteral("libraryThumbSize"), static_cast<int>(v0));
        }
        check(QStringLiteral("W-13 (#81) the thumbnail size tip shows the new size after a quick drag"),
              current, detail);
        if (QQuickItem* g = findItem(QStringLiteral("libraryGrid"))) hover(g, QPointF(2, 2));
        settleFor(200);
    }

    snapshot(QStringLiteral("U057-winacc"));
    app_->waitIdle(600000);
    app_->newProject();
    for (const char* k : {"workspace", "rightTab", "showRightRail", "showFilmstrip", "libraryThumbSize"})
        app_->setSetting(QString::fromLatin1(k), saved.value(QString::fromLatin1(k)));
    settleFor(200);
}

} // namespace fkapp
