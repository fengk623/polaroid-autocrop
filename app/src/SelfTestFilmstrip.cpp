// Self-test section for F17 U035b (docs/design/pro-polish-spec.md §4.8, PRD/F17-pro-polish.md): the filmstrip
// under the Library single view (the library's list; a click shows that print), the cell states of §4.6 (the
// current print's 2 px accent ring with a 1 px gap round the thumbnail), the optional stars and colour label
// bar (View ▸ Ratings and Labels in Filmstrip) and the height dragged at the top hairline (96–200 px,
// stored).
#include "AppController.hpp"
#include "SelfTest.hpp"

#include <QAbstractItemModel>
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>

#include <functional>

namespace fkapp {

namespace {

void spinFor(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

bool onScreen(QQuickItem* i) {
    for (QQuickItem* p = i; p; p = p->parentItem())
        if (!p->isVisible() || p->opacity() <= 0.01) return false;
    return true;
}

QRectF sceneRect(QQuickItem* i) {
    return i ? QRectF(i->mapToScene(QPointF(0, 0)), QSizeF(i->width(), i->height())) : QRectF();
}

QList<QQuickItem*> within(QQuickItem* root, const QString& name) {
    QList<QQuickItem*> out;
    std::function<void(QQuickItem*)> walk = [&](QQuickItem* i) {
        if (i->objectName() == name) out << i;
        for (QQuickItem* c : i->childItems())
            walk(c);
    };
    if (root) walk(root);
    return out;
}

QQuickItem* first(QQuickItem* root, const QString& name) {
    const auto l = within(root, name);
    return l.isEmpty() ? nullptr : l.front();
}

double borderWidth(QQuickItem* r) {
    QObject* b = r ? r->property("border").value<QObject*>() : nullptr;
    return b ? b->property("width").toDouble() : -1;
}

QColor borderColor(QQuickItem* r) {
    QObject* b = r ? r->property("border").value<QObject*>() : nullptr;
    return b ? b->property("color").value<QColor>() : QColor();
}

} // namespace

void SelfTest::runFilmstrip() {
    QMetaObject::invokeMethod(window_, "closeDialogs");
    const QVariantMap saved = app_->settings();
    const QString folder = makeLibrary(3, QDir(dir_).filePath(QStringLiteral("filmstrip")));
    const bool opened = !folder.isEmpty() && app_->openLibrary(folder);
    spinFor(1000);
    app_->waitIdle(600000);
    window_->resize(1440, 900);
    window_->setProperty("homeShown", false);
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    app_->setSetting(QStringLiteral("showFilmstrip"), true);
    app_->setSetting(QStringLiteral("filmstripRatings"), true);
    app_->setSetting(QStringLiteral("filmstripHeight"), 148);
    app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
    auto grid = [&] { return qobject_cast<QAbstractItemModel*>(app_->libraryGridObj()); };
    auto idAt = [&](int row) {
        QAbstractItemModel* m = grid();
        return m ? m->data(m->index(row, 0), Qt::UserRole + 1).toString() : QString();
    };
    const int prints = grid() ? grid()->rowCount() : 0;
    app_->librarySelect(idAt(0));
    app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("single"));
    spinFor(600);

    // ---- (a) the filmstrip under the single view, the library's list -----------------------------------
    QQuickItem* strip = findItem(QStringLiteral("libraryFilmstrip"));
    QQuickItem* single = findItem(QStringLiteral("librarySingle"));
    auto cells = [&] {
        QList<QQuickItem*> out;
        for (QQuickItem* c : within(strip, QStringLiteral("libraryFilmstripCell")))
            if (onScreen(c)) out << c;
        return out;
    };
    const QRectF sr = sceneRect(strip), vr = sceneRect(single);
    const bool under = strip && single && onScreen(strip) && onScreen(single) &&
                       vr.bottom() <= sr.top() + 0.5 && sr.height() >= 96 &&
                       std::abs(sr.left() - vr.left()) < 1 && std::abs(sr.width() - vr.width()) < 1;
    const auto shownCells = cells();
    check(QStringLiteral(
              "U035b §4.8a the filmstrip is under the library single view and lists the library's prints"),
          opened && prints >= 3 && under && shownCells.size() >= 2,
          QStringLiteral("prints %1; strip %2,%3 %4×%5 shown %6; single view bottom %7; cells on screen %8")
              .arg(prints)
              .arg(sr.x())
              .arg(sr.y())
              .arg(sr.width())
              .arg(sr.height())
              .arg(strip && onScreen(strip))
              .arg(vr.bottom())
              .arg(shownCells.size()));

    // a click on another cell shows that print in the single view
    QQuickItem* target = nullptr;
    for (QQuickItem* c : shownCells)
        if (c->property("itemId").toString() == idAt(2)) target = c;
    if (target) {
        const QPointF mid(target->width() / 2, target->height() / 3);
        mouse(target, mid, QEvent::MouseButtonPress);
        mouse(target, mid, QEvent::MouseButtonRelease);
        spinFor(400);
    }
    const QString shownId = single ? single->property("currentId").toString() : QString();
    check(QStringLiteral(
              "U035b §4.8a a click on a filmstrip cell shows that print in the single view (the single "
              "view keeps the keyboard)"),
          target && shownId == idAt(2) && target->property("current").toBool() && single &&
              single->hasActiveFocus(),
          QStringLiteral("target %1, shown %2, cell current %3, single view focus %4")
              .arg(idAt(2), shownId)
              .arg(target && target->property("current").toBool())
              .arg(single && single->hasActiveFocus()));
    // and the strip follows the single view (→ steps to the next print)
    key(Qt::Key_Right, Qt::NoModifier, true);
    key(Qt::Key_Right, Qt::NoModifier, false);
    spinFor(400);
    QString currentCell;
    for (QQuickItem* c : cells())
        if (c->property("current").toBool()) currentCell = c->property("itemId").toString();
    check(QStringLiteral("U035b §4.8a the filmstrip follows the single view's print (→)"),
          !currentCell.isEmpty() &&
              currentCell == (single ? single->property("currentId").toString() : QString()) &&
              currentCell != idAt(2),
          QStringLiteral("current cell %1, single view %2")
              .arg(currentCell, single ? single->property("currentId").toString() : QString()));

    // ---- (b) the current print: 2 px accent ring, 1 px gap, round the thumbnail (not the cell) ----------
    QQuickItem* cur = nullptr;
    int otherRings = 0;
    for (QQuickItem* c : cells()) {
        if (c->property("current").toBool())
            cur = c;
        else if (QQuickItem* r = first(c, QStringLiteral("filmstripRing")); r && r->isVisible())
            ++otherRings;
    }
    QQuickItem* ring = first(cur, QStringLiteral("filmstripRing"));
    QQuickItem* gap = first(cur, QStringLiteral("filmstripRingGap"));
    QQuickItem* thumb = first(cur, QStringLiteral("filmstripThumb"));
    QRectF pic;
    if (thumb) {
        const double pw = thumb->property("pw").toDouble(), ph = thumb->property("ph").toDouble();
        pic = QRectF(
            thumb->mapToScene(QPointF(thumb->property("px").toDouble(), thumb->property("py").toDouble())),
            QSizeF(pw, ph));
    }
    const QRectF rr = sceneRect(ring), gr = sceneRect(gap), cr = sceneRect(cur);
    auto near = [](const QRectF& a, const QRectF& b, double grow) {
        const QRectF e = b.adjusted(-grow, -grow, grow, grow);
        return std::abs(a.left() - e.left()) < 0.6 && std::abs(a.top() - e.top()) < 0.6 &&
               std::abs(a.right() - e.right()) < 0.6 && std::abs(a.bottom() - e.bottom()) < 0.6;
    };
    const QColor accent = QColor(QStringLiteral("#35B5A8"));
    const QColor ringColor = borderColor(ring);
    const bool ringOk = ring && gap && thumb && onScreen(ring) && onScreen(gap) && pic.width() > 4 &&
                        near(gr, pic, 1) && near(rr, pic, 3) && borderWidth(ring) == 2 &&
                        borderWidth(gap) == 1 &&
                        (ringColor == accent || ringColor == QColor(QStringLiteral("#0B6F66"))) &&
                        borderColor(gap).lightness() != ringColor.lightness() && cr.contains(rr) &&
                        rr.width() < cr.width() + 0.5 && otherRings == 0;
    check(
        QStringLiteral("U035b §4.8b/§4.6 the current cell has a 2 px accent ring with a 1 px gap round the "
                       "thumbnail; other cells have none"),
        ringOk,
        QStringLiteral("picture %1,%2 %3×%4; gap %5,%6 %7×%8 (w %9); ring %10,%11 %12×%13 (w %14, %15); cell "
                       "width %16; rings on other cells %17")
            .arg(pic.x())
            .arg(pic.y())
            .arg(pic.width())
            .arg(pic.height())
            .arg(gr.x())
            .arg(gr.y())
            .arg(gr.width())
            .arg(gr.height())
            .arg(borderWidth(gap))
            .arg(rr.x())
            .arg(rr.y())
            .arg(rr.width())
            .arg(rr.height())
            .arg(borderWidth(ring))
            .arg(ringColor.name())
            .arg(cr.width())
            .arg(otherRings));

    // ---- (c) stars and the colour label bar: shown with the option, hidden without ---------------------
    app_->libraryApplyKey({{QStringLiteral("rating"), 3}}, QStringLiteral("current"), false);
    app_->libraryApplyKey({{QStringLiteral("colorLabel"), QStringLiteral("red")}}, QStringLiteral("current"),
                          false);
    spinFor(400);
    auto marks = [&](int* stars, bool* bar) {
        *stars = 0;
        *bar = false;
        for (QQuickItem* c : cells()) {
            if (!c->property("current").toBool()) continue;
            for (QQuickItem* r : within(c, QStringLiteral("cellRating")))
                if (onScreen(r))
                    for (QQuickItem* s : within(r, QStringLiteral("ratingStar")))
                        if (onScreen(s)) ++*stars;
            for (QQuickItem* b : within(c, QStringLiteral("filmstripLabelBar")))
                if (onScreen(b) && b->height() == 3) *bar = true;
        }
    };
    int starsOn = 0, starsOff = 0;
    bool barOn = false, barOff = false;
    marks(&starsOn, &barOn);
    app_->setSetting(QStringLiteral("filmstripRatings"), false);
    spinFor(300);
    marks(&starsOff, &barOff);
    const bool stored = app_->settings().value(QStringLiteral("filmstripRatings")).toBool() == false;
    app_->setSetting(QStringLiteral("filmstripRatings"), true);
    spinFor(200);
    check(QStringLiteral(
              "U035b §4.8c filmstrip cells show the icon stars and a 3 px colour label bar with View ▸ "
              "Ratings and Labels in Filmstrip, and hide them without it"),
          starsOn == 3 && barOn && starsOff == 0 && !barOff && stored,
          QStringLiteral("on: %1 stars, bar %2; off: %3 stars, bar %4; option stored %5")
              .arg(starsOn)
              .arg(barOn)
              .arg(starsOff)
              .arg(barOff)
              .arg(stored));

    // ---- (e) the height drags at the top hairline, 96–200 px, stored -----------------------------------
    QQuickItem* gripItem = findItem(QStringLiteral("libraryFilmstripGrip"));
    auto dragBy = [&](double dy) {
        if (!gripItem) return;
        // in scene coordinates taken at the press: the grip moves with the strip's top edge while dragged
        QQuickItem* root = window_->contentItem();
        const QPointF at = gripItem->mapToScene(QPointF(gripItem->width() / 2, gripItem->height() / 2));
        mouse(root, at, QEvent::MouseButtonPress);
        for (int i = 1; i <= 6; ++i)
            mouse(root, at + QPointF(0, dy * i / 6), QEvent::MouseMove);
        mouse(root, at + QPointF(0, dy), QEvent::MouseButtonRelease);
        spinFor(300);
    };
    const double h0 = strip ? strip->height() : 0;
    dragBy(-30);
    const double h1 = strip ? strip->height() : 0;
    const int s1 = app_->settings().value(QStringLiteral("filmstripHeight")).toInt();
    dragBy(-400);
    const double hMax = strip ? strip->height() : 0;
    const int sMax = app_->settings().value(QStringLiteral("filmstripHeight")).toInt();
    dragBy(400);
    const double hMin = strip ? strip->height() : 0;
    const int sMin = app_->settings().value(QStringLiteral("filmstripHeight")).toInt();
    QQuickItem* editStrip = findItem(QStringLiteral("filmstrip"));
    const double editH = editStrip ? editStrip->implicitHeight() : 0;
    check(QStringLiteral("U035b §4.8e dragging the filmstrip's top hairline changes its height, clamped to "
                         "96–200 px, and stores it (both workspaces)"),
          gripItem && std::abs(h0 - 148) < 0.5 && std::abs(h1 - 178) < 1.5 && std::abs(s1 - 178) <= 1 &&
              hMax == 200 && sMax == 200 && hMin == 96 && sMin == 96 && editH == 96,
          QStringLiteral(
              "start %1; −30 px → %2 (stored %3); −400 px → %4 (stored %5); +400 px → %6 (stored %7); "
              "edit filmstrip %8")
              .arg(h0)
              .arg(h1)
              .arg(s1)
              .arg(hMax)
              .arg(sMax)
              .arg(hMin)
              .arg(sMin)
              .arg(editH));

    // put the settings back
    for (const char* k : {"filmstripHeight", "filmstripRatings", "showFilmstrip", "workspace"})
        app_->setSetting(QString::fromLatin1(k), saved.value(QString::fromLatin1(k)));
    app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("grid"));
    spinFor(200);
}

} // namespace fkapp
