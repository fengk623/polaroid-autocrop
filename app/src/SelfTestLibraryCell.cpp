// Self-test section for the library grid cell (F17 A20, U034b; pro-polish spec §4.6): fill levels rest →
// hover → selected (+ 1 px border) → current (+ a 2 px accent ring with a 1 px dark gap around the thumbnail,
// not the cell), the filmstrip's status badges on a scrim (max 3 + "+n", View ▸ Show Badges), the colour
// label as a 3 px bar and an optional whole-cell tint (View ▸ Tint Cells with Colour Labels), rejected /
// excluded opacities and a one-line 18 px footer that fits the smallest cell (100 px) in every language and
// scale.
#include "AppController.hpp"
#include "SelfTest.hpp"
#include "util.hpp"

#include "fk/project.hpp"

#include <QAbstractItemModel>
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QImage>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QThread>

#include <algorithm>
#include <cmath>

namespace fkapp {

namespace {

bool until(const std::function<bool()>& cond, int ms) {
    QElapsedTimer t;
    t.start();
    while (!cond() && t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }
    return cond();
}
void spin(int ms) {
    until([] { return false; }, ms);
}

QRectF sceneRect(const QQuickItem* it) {
    return it->mapRectToScene(QRectF(0, 0, it->width(), it->height()));
}

QString r2s(const QRectF& r) {
    return QStringLiteral("%1,%2 %3×%4").arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height());
}

/// The first descendant of `root` with this object name (nullptr when none).
QQuickItem* child(QQuickItem* root, const QString& name) {
    if (!root) return nullptr;
    for (QQuickItem* c : root->childItems()) {
        if (c->objectName() == name) return c;
        if (QQuickItem* f = child(c, name)) return f;
    }
    return nullptr;
}

bool shownIn(QQuickItem* root, const QString& name) {
    QQuickItem* c = child(root, name);
    return c && c->isVisible() && c->opacity() > 0;
}

QColor fillOf(QQuickItem* cell) {
    QQuickItem* bg = child(cell, QStringLiteral("cellBg"));
    return bg ? bg->property("color").value<QColor>() : QColor();
}

bool near(const QColor& a, const QColor& b, int tol = 24) {
    return a.isValid() && b.isValid() &&
           std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) + std::abs(a.blue() - b.blue()) <=
               tol;
}

} // namespace

QList<QQuickItem*> SelfTest::libraryCells() const {
    QList<QQuickItem*> out;
    findItemIf([&](QQuickItem* i) {
        if (i->objectName() == QLatin1String("libraryCell") && i->isVisible()) out << i;
        return false;
    });
    std::sort(out.begin(), out.end(), [](QQuickItem* a, QQuickItem* b) {
        const QRectF ra = sceneRect(a), rb = sceneRect(b);
        return ra.y() != rb.y() ? ra.y() < rb.y() : ra.x() < rb.x();
    });
    return out;
}

int SelfTest::checkLibraryCellFooter(const QString& where) {
    // every shown cell: one 18 px footer line inside the cell, the title on one line, clear of the stars, at
    // rest and with the hover stars (all five shown)
    QStringList problems;
    int cells = 0;
    double cellW = 0;
    for (QQuickItem* c : libraryCells()) {
        ++cells;
        cellW = c->width();
        for (bool hovered : {false, true}) {
            if (hovered) hover(c, QPointF(c->width() / 2, c->height() / 2));
            spin(hovered ? 120 : 0);
            QQuickItem* footer = child(c, QStringLiteral("cellFooter"));
            QQuickItem* title = child(c, QStringLiteral("cellTitle"));
            QQuickItem* stars = child(c, QStringLiteral("cellStars"));
            if (QQuickItem* compact = child(c, QStringLiteral("cellStarsCompact"));
                compact && compact->isVisible())
                stars = compact;
            const QString id = c->property("entryId").toString().left(8) + (hovered ? " hover" : "");
            if (!footer || !title || !stars) {
                problems << id + QStringLiteral(": no footer/title/stars");
                break;
            }
            const QRectF cr = sceneRect(c), fr = sceneRect(footer), tr = sceneRect(title),
                         sr = sceneRect(stars);
            const int lines = title->property("lineCount").toInt();
            if (std::abs(fr.height() - 18) > 0.5)
                problems << id + QStringLiteral(": footer %1 px").arg(fr.height());
            if (lines != 1) problems << id + QStringLiteral(": title %1 lines").arg(lines);
            if (!cr.adjusted(-0.5, -0.5, 0.5, 0.5).contains(fr))
                problems << id + ": footer " + r2s(fr) + " out of " + r2s(cr);
            // at rest a short title (P01) shows whole; on hover the five stars may elide it
            if (!hovered && title->property("truncated").toBool() &&
                title->property("text").toString().size() <= 4)
                problems << id + QStringLiteral(": title \"%1\" elided at rest")
                                     .arg(title->property("text").toString());
            if (tr.right() > sr.left() + 0.5 && c->property("rating").toInt() + (hovered ? 5 : 0) > 0)
                problems << id + QStringLiteral(": title %1 over stars %2").arg(r2s(tr), r2s(sr));
            if (sr.right() > fr.right() + 0.5 || tr.left() < fr.left() - 0.5)
                problems << id + ": footer row " + r2s(tr) + " / " + r2s(sr) + " out of " + r2s(fr);
        }
    }
    if (QQuickItem* rail = findItem(QStringLiteral("libraryRail"))) hover(rail, QPointF(20, 200));
    check(QStringLiteral("U034b the cell footer is one 18 px line in the smallest cell (%1)").arg(where),
          cells > 0 && cellW < 140 && problems.isEmpty(),
          QStringLiteral("%1 cells of %2 px; %3")
              .arg(cells)
              .arg(cellW)
              .arg(problems.join(QStringLiteral("; "))));
    return static_cast<int>(problems.size());
}

void SelfTest::runLibraryCellText() {
    // the text scenario (English, Chinese, 1×/2×): the footer at the smallest cell size in this language
    const QString d = QDir(dir_).filePath(QStringLiteral("librarycelltext"));
    QDir(d).removeRecursively();
    QDir().mkpath(d);
    QMetaObject::invokeMethod(window_, "closeDialogs");
    const QVariant savedSize = app_->settings().value("libraryThumbSize");
    app_->newProject();
    app_->newLibrary(d, QStringLiteral("Cells"));
    app_->importScans({scan_});
    app_->waitIdle(300000);
    app_->saveProject();
    window_->setProperty("homeShown", false);
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("grid"));
    app_->setSetting(QStringLiteral("libraryThumbSize"), 100);
    spin(400);
    const QList<QQuickItem*> cells = libraryCells();
    if (cells.size() > 0)
        app_->setLibraryMeta(cells.first()->property("entryId").toString(), {{"rating", 5}});
    spin(200);
    checkLibraryCellFooter(QStringLiteral("this language and scale"));
    snapshot(QStringLiteral("U034b-cells-100"));
    app_->setSetting(QStringLiteral("libraryThumbSize"), savedSize);
    app_->discardCurrentRecovery();
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    app_->newProject();
}

void SelfTest::runLibraryCell() {
    QMetaObject::invokeMethod(window_, "closeDialogs");
    const QVariantMap saved = app_->settings();
    QQmlEngine* engine = qmlEngine(window_);
    QObject* theme = engine ? engine->singletonInstance<QObject*>("FrameKeeper", "Theme") : nullptr;
    auto token = [&](const char* k) { return theme ? theme->property(k).value<QColor>() : QColor(); };
    const QString d = QDir(dir_).filePath(QStringLiteral("librarycell"));
    QDir(d).removeRecursively();
    QDir().mkpath(d + QStringLiteral("/exports"));
    app_->newProject();
    app_->newLibrary(d, QStringLiteral("Cells"));
    app_->importScans({scan_});
    app_->waitIdle(300000);
    app_->saveProject();
    window_->resize(1440, 900);
    window_->setProperty("homeShown", false);
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("grid"));
    app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
    app_->setSetting(QStringLiteral("libraryThumbSize"), 176);
    app_->setSetting(QStringLiteral("libraryBadges"), true);
    app_->setSetting(QStringLiteral("libraryLabelTint"), false);
    spin(400);
    auto cellOf = [&](const QString& id) {
        for (QQuickItem* c : libraryCells())
            if (c->property("entryId").toString() == id) return c;
        return static_cast<QQuickItem*>(nullptr);
    };
    QStringList ids;
    for (QQuickItem* c : libraryCells())
        ids << c->property("entryId").toString();
    // the release jobs' smoke scan can hold fewer prints (as for A-Q-H1): skip there, the app jobs run it all
    if (ids.size() < 3 || !theme) {
        skip(QStringLiteral("U034b library grid cell states, badges, labels and footer"),
             QStringLiteral("the scan has fewer than three prints (%1 cells)").arg(ids.size()));
        app_->discardCurrentRecovery();
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
        app_->newProject();
        return;
    }
    check(QStringLiteral("U034b setup: a library of the test scan with at least three prints in the grid"),
          true, QStringLiteral("%1 cells").arg(ids.size()));
    if (QQuickItem* rail = findItem(QStringLiteral("libraryRail"))) hover(rail, QPointF(20, 200));

    // ---- fill levels and the current ring: one current, one selected (not current), one at rest then
    // hovered
    app_->librarySelect(ids[0]);
    app_->librarySelect(ids[1], false, true);
    spin(250);
    QQuickItem *cur = nullptr, *sel = nullptr, *rest = nullptr;
    for (const QString& id : ids) {
        QQuickItem* c = cellOf(id);
        if (!c) continue;
        if (c->property("current").toBool() && !cur)
            cur = c;
        else if (c->property("selected").toBool() && !c->property("current").toBool() && !sel)
            sel = c;
        else if (!c->property("selected").toBool() && !c->property("current").toBool() && !rest)
            rest = c;
    }
    {
        const QColor fCur = cur ? fillOf(cur) : QColor(), fSel = sel ? fillOf(sel) : QColor(),
                     fRest = rest ? fillOf(rest) : QColor();
        if (rest) hover(rest, QPointF(rest->width() / 2, rest->height() / 3));
        spin(150);
        const QColor fHover = rest ? fillOf(rest) : QColor();
        if (QQuickItem* rail = findItem(QStringLiteral("libraryRail"))) hover(rail, QPointF(20, 200));
        spin(150);
        QQuickItem* selBg = child(sel, QStringLiteral("cellBg"));
        QObject* selBorder = selBg ? selBg->property("border").value<QObject*>() : nullptr;
        const int selBorderW = selBorder ? selBorder->property("width").toInt() : 0;
        const bool distinct = fCur.isValid() && fSel.isValid() && fRest.isValid() && fHover.isValid() &&
                              fRest != fHover && fHover != fSel && fSel != fCur && fRest != fSel &&
                              fHover != fCur;
        check(QStringLiteral(
                  "U034b cell fill levels: rest, hover, selected (+ 1 px border) and current all differ"),
              distinct && selBorderW == 1 && near(fRest, token("cellFill"), 3) &&
                  near(fSel, token("cellSelected"), 3) && near(fCur, token("cellCurrent"), 3),
              QStringLiteral("rest %1, hover %2, selected %3 (border %4), current %5")
                  .arg(fRest.name(), fHover.name(), fSel.name())
                  .arg(selBorderW)
                  .arg(fCur.name()));
    }
    {
        QQuickItem* ring = child(cur, QStringLiteral("cellRing"));
        QQuickItem* thumb = child(cur, QStringLiteral("cellThumb"));
        QQuickItem* bg = child(cur, QStringLiteral("cellBg"));
        bool geometry = false, pixels = false, onlyCurrent = true;
        QString detail;
        if (ring && thumb && bg && ring->isVisible()) {
            spin(300); // the thumbnail is loaded asynchronously
            const QRectF tr = sceneRect(thumb);
            const double pw = thumb->property("paintedWidth").toDouble(),
                         ph = thumb->property("paintedHeight").toDouble();
            const QRectF pic(tr.center().x() - pw / 2, tr.center().y() - ph / 2, pw, ph);
            const QRectF rr = sceneRect(ring), br = sceneRect(bg);
            // the ring's outer edge is 3 px (1 gap + 2 ring) outside the picture, and well inside the cell
            geometry = pw > 20 && std::abs(rr.left() - (pic.left() - 3)) <= 1 &&
                       std::abs(rr.right() - (pic.right() + 3)) <= 1 &&
                       std::abs(rr.top() - (pic.top() - 3)) <= 1 &&
                       std::abs(rr.bottom() - (pic.bottom() + 3)) <= 1 && rr.width() < br.width() - 8;
            const QImage img = window_->grabWindow();
            const double dpr = img.devicePixelRatio();
            auto px = [&](double x, double y) {
                return img.pixelColor(
                    QPoint(static_cast<int>(std::floor(x * dpr)), static_cast<int>(std::floor(y * dpr))));
            };
            const double midY = rr.center().y(), midX = rr.center().x();
            const QColor ringL = px(rr.left() + 1, midY), gapL = px(rr.left() + 2.5, midY);
            const QColor ringT = px(midX, rr.top() + 1), gapT = px(midX, rr.top() + 2.5);
            const QColor accent = token("cellCurrentRing"), gap = token("cellCurrentGap");
            pixels = near(ringL, accent, 40) && near(ringT, accent, 40) && near(gapL, gap, 40) &&
                     near(gapT, gap, 40);
            detail =
                QStringLiteral("picture %1, ring %2, cell %3; ring px %4/%5 (accent %6), gap px %7/%8 (%9)")
                    .arg(r2s(pic), r2s(rr), r2s(br), ringL.name(), ringT.name(), accent.name(), gapL.name(),
                         gapT.name(), gap.name());
        } else {
            detail = QStringLiteral("ring %1, thumb %2").arg(ring != nullptr).arg(thumb != nullptr);
        }
        for (QQuickItem* c : libraryCells())
            if (c != cur && shownIn(c, QStringLiteral("cellRing"))) onlyCurrent = false;
        check(QStringLiteral("U034b the current cell's 2 px accent ring with a 1 px dark gap surrounds the "
                             "thumbnail (not the cell), on the current cell only"),
              geometry && pixels && onlyCurrent,
              detail + QStringLiteral("; only current %1").arg(onlyCurrent));
        snapshot(QStringLiteral("U034b-cells-states"));
        const QVariant themeBefore = app_->settings().value("theme");
        app_->setSetting(QStringLiteral("theme"), QStringLiteral("light"));
        spin(300);
        snapshot(QStringLiteral("U034b-cells-states-light"));
        app_->setSetting(QStringLiteral("theme"), themeBefore);
        spin(200);
    }

    // ---- badges: an exported print and a relinked print (the filmstrip's icons); View ▸ Show Badges hides
    // them
    {
        const QString exported = ids[0], relinked = ids[1];
        app_->setSetting(QStringLiteral("exportFolder"), d + QStringLiteral("/exports"));
        app_->exportImageAreas({exported, relinked});
        app_->waitIdle(300000);
        QStringList files;
        for (const QFileInfo& f :
             QDir(d + QStringLiteral("/exports")).entryInfoList({QStringLiteral("*.tif")}, QDir::Files))
            files << f.absoluteFilePath();
        QString relinkFile;
        if (const fk::ItemRecord* it = app_->item(relinked.toStdString()))
            for (const QString& f : files)
                if (f.contains(toQ(it->label))) relinkFile = f;
        QVariantList rows;
        auto conn =
            connect(app_, &AppController::relinkResults, this, [&](const QVariantList& r) { rows = r; });
        if (!relinkFile.isEmpty()) app_->relinkFiles({relinkFile}, relinked);
        app_->waitIdle(300000);
        disconnect(conn);
        QMetaObject::invokeMethod(window_, "closeDialogs");
        if (!rows.isEmpty()) {
            QVariantMap row = rows.first().toMap();
            row["accept"] = true;
            app_->applyRelink({row});
            app_->waitIdle(300000);
        }
        spin(300);
        auto badgeNames = [&](const QString& id) {
            QStringList out;
            QQuickItem* c = cellOf(id);
            QQuickItem* row = child(c, QStringLiteral("cellBadges"));
            if (!row || !row->isVisible()) return out;
            std::function<void(QQuickItem*)> walk = [&](QQuickItem* i) {
                if (i->objectName() == QLatin1String("cellBadge") && i->isVisible())
                    out << i->property("name").toString();
                for (QQuickItem* k : i->childItems())
                    walk(k);
            };
            walk(row);
            return out;
        };
        const QStringList bExp = badgeNames(exported), bRel = badgeNames(relinked);
        const bool shown = bExp.contains(QStringLiteral("export")) && bRel.contains(QStringLiteral("link")) &&
                           !bRel.contains(QStringLiteral("export"));
        snapshot(QStringLiteral("U034b-cells-badges"));
        app_->setSetting(QStringLiteral("libraryBadges"), false);
        spin(200);
        const bool hidden = badgeNames(exported).isEmpty() && badgeNames(relinked).isEmpty();
        app_->setSetting(QStringLiteral("libraryBadges"), true);
        spin(200);
        // max 3 + "+n": a cell given five badges shows three icons and "+2"
        QQuickItem* many = cellOf(ids[2]);
        if (many) many->setProperty("badges", QStringList{"low", "edited", "exported", "relinked", "final"});
        spin(150);
        const int icons = static_cast<int>(badgeNames(ids[2]).size());
        QQuickItem* more = child(many, QStringLiteral("cellBadgeMore"));
        const QString moreText = more && more->isVisible() ? more->property("text").toString() : QString();
        check(QStringLiteral(
                  "U034b status badges on the thumbnail: exported and relinked prints show the filmstrip "
                  "icons, at most 3 + \"+n\", and View ▸ Show Badges hides them"),
              files.size() >= 2 && shown && hidden && icons == 3 && moreText == QLatin1String("+2"),
              QStringLiteral(
                  "exports %1, relink rows %2; exported [%3], relinked [%4]; hidden with the setting off "
                  "%5; five badges → %6 icons + \"%7\"")
                  .arg(files.size())
                  .arg(rows.size())
                  .arg(bExp.join(','), bRel.join(','))
                  .arg(hidden)
                  .arg(icons)
                  .arg(moreText));
    }

    // ---- colour label: a 3 px bar along the cell's bottom; the whole-cell tint only with the setting on
    {
        const QString id = ids[2];
        app_->librarySelect(ids[0]);
        spin(150);
        const QColor before = cellOf(id) ? fillOf(cellOf(id)) : QColor();
        const bool noBar = !shownIn(cellOf(id), QStringLiteral("cellLabelBar"));
        app_->setLibraryMeta(id, {{"colorLabel", "red"}});
        spin(200);
        QQuickItem* c = cellOf(id);
        QQuickItem* bar = child(c, QStringLiteral("cellLabelBar"));
        QQuickItem* bg = child(c, QStringLiteral("cellBg"));
        const bool barOk = bar && bar->isVisible() && std::abs(bar->height() - 3) < 0.5 && bg &&
                           std::abs(sceneRect(bar).bottom() - sceneRect(bg).bottom()) <= 1.5 &&
                           near(bar->property("color").value<QColor>(), token("labelRed"), 3);
        const QColor untinted = c ? fillOf(c) : QColor();
        app_->setSetting(QStringLiteral("libraryLabelTint"), true);
        spin(200);
        const QColor tinted = cellOf(id) ? fillOf(cellOf(id)) : QColor();
        const QColor otherTinted = cellOf(ids[1]) ? fillOf(cellOf(ids[1])) : QColor();
        snapshot(QStringLiteral("U034b-cells-tint"));
        app_->setSetting(QStringLiteral("libraryLabelTint"), false);
        app_->setLibraryMeta(id, {{"colorLabel", "none"}});
        spin(200);
        const bool barGone = !shownIn(cellOf(id), QStringLiteral("cellLabelBar"));
        const bool tintOk = untinted == before && tinted != before && tinted.red() > tinted.green() + 8 &&
                            otherTinted != tinted;
        check(QStringLiteral(
                  "U034b the colour label draws a 3 px bar at the cell's bottom and tints the whole cell "
                  "only with View ▸ Tint Cells with Colour Labels"),
              noBar && barOk && tintOk && barGone,
              QStringLiteral(
                  "no bar before %1, red bar %2, fill %3 → %4 (tint off) → %5 (tint on; unlabelled %6), "
                  "bar gone %7")
                  .arg(noBar)
                  .arg(barOk)
                  .arg(before.name(), untinted.name(), tinted.name(), otherTinted.name())
                  .arg(barGone));
    }

    // ---- rejected 35 %, excluded 45 % (thumbnail only), with the reject / excluded icon
    {
        const QString id = ids[2];
        auto thumbOpacity = [&] {
            QQuickItem* t = child(cellOf(id), QStringLiteral("cellThumb"));
            return t ? t->opacity() : -1.0;
        };
        const double normal = thumbOpacity();
        app_->setLibraryMeta(id, {{"pick", "rejected"}});
        spin(200);
        const double rejected = thumbOpacity();
        const bool rejectIcon = shownIn(cellOf(id), QStringLiteral("cellFlag"));
        const bool cellOpaque = cellOf(id) && cellOf(id)->opacity() > 0.99;
        app_->setLibraryMeta(id, {{"pick", "none"}});
        app_->setExcluded(id, true);
        app_->waitIdle(30000);
        spin(200);
        const double excluded = thumbOpacity();
        const bool excludedIcon = shownIn(cellOf(id), QStringLiteral("cellExcluded"));
        app_->setExcluded(id, false);
        app_->waitIdle(30000);
        spin(200);
        check(
            QStringLiteral("U034b a rejected print's thumbnail is drawn at 35 % and an excluded one at 45 %, "
                           "each with its icon"),
            std::abs(normal - 1) < 0.01 && std::abs(rejected - 0.35) < 0.01 &&
                std::abs(excluded - 0.45) < 0.01 && rejectIcon && excludedIcon && cellOpaque,
            QStringLiteral("normal %1, rejected %2 (icon %3), excluded %4 (icon %5), cell opaque %6")
                .arg(normal)
                .arg(rejected)
                .arg(rejectIcon)
                .arg(excluded)
                .arg(excludedIcon)
                .arg(cellOpaque));
    }

    // ---- the View menu items toggle the settings (the in-window menu bar; macOS uses the native one)
    {
        QObject* badgesItem = window_->findChild<QObject*>(QStringLiteral("menuShowBadges"));
        QObject* tintItem = window_->findChild<QObject*>(QStringLiteral("menuLabelTint"));
        if (badgesItem && tintItem) {
            app_->setSetting(QStringLiteral("libraryBadges"), true);
            app_->setSetting(QStringLiteral("libraryLabelTint"), false);
            QMetaObject::invokeMethod(badgesItem, "triggered");
            QMetaObject::invokeMethod(tintItem, "triggered");
            spin(100);
            const bool flipped = !app_->settings().value("libraryBadges").toBool() &&
                                 app_->settings().value("libraryLabelTint").toBool();
            const QString marks =
                badgesItem->property("keys").toString() + "|" + tintItem->property("keys").toString();
            QMetaObject::invokeMethod(badgesItem, "triggered");
            QMetaObject::invokeMethod(tintItem, "triggered");
            spin(100);
            const bool back = app_->settings().value("libraryBadges").toBool() &&
                              !app_->settings().value("libraryLabelTint").toBool();
            check(QStringLiteral(
                      "U034b View ▸ Show Badges and Tint Cells with Colour Labels toggle their settings"),
                  flipped && back && marks == QStringLiteral("|✓"),
                  QStringLiteral("flipped %1 (marks \"%2\"), back %3").arg(flipped).arg(marks).arg(back));
        } else {
            skip(QStringLiteral(
                     "U034b View ▸ Show Badges and Tint Cells with Colour Labels toggle their settings"),
                 QStringLiteral("no in-window menu bar (native menus)"));
        }
    }
    // ---- the View menu items are persisted settings (the menus bind to them)
    {
        app_->setSetting(QStringLiteral("libraryBadges"), false);
        app_->setSetting(QStringLiteral("libraryLabelTint"), true);
        const bool stored = !app_->storedSetting(QStringLiteral("libraryBadges")).toBool() &&
                            app_->storedSetting(QStringLiteral("libraryLabelTint")).toBool();
        check(QStringLiteral("U034b Show Badges and Tint Cells with Colour Labels are kept in the settings"),
              stored, QStringLiteral("stored %1").arg(stored));
    }

    // ---- the footer at the smallest cell (this language; the text scenario runs Chinese and 2×)
    app_->setSetting(QStringLiteral("libraryBadges"), true);
    app_->setSetting(QStringLiteral("libraryLabelTint"), false);
    app_->setLibraryMeta(ids[0], {{"rating", 5}});
    app_->setSetting(QStringLiteral("libraryThumbSize"), 100);
    spin(400);
    checkLibraryCellFooter(QStringLiteral("library scenario"));
    snapshot(QStringLiteral("U034b-cells-100"));

    for (const char* k : {"libraryThumbSize", "libraryBadges", "libraryLabelTint", "exportFolder"})
        app_->setSetting(QString::fromLatin1(k), saved.value(QString::fromLatin1(k)));
    app_->discardCurrentRecovery();
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    app_->newProject();
}

} // namespace fkapp
