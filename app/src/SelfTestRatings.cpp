// Self-test section for F17 U033 (PRD/F17-pro-polish.md A10–A13, docs/design/pro-polish-spec.md §4.10,
// §4.12): icon-drawn stars, colour labels and flags (no Unicode glyphs), Shift + key = apply and go to the
// next item in the grid, the single view and the edit filmstrip, the on-image confirmation (HUD) with its
// count, the scope of a key (every selected print in the grid, only the current one in the single view and
// the filmstrip), and the information panel's order and rows.
#include "AppController.hpp"
#include "SelfTest.hpp"
#include "util.hpp"

#include "fk/image_io.hpp"

#include <QAbstractItemModel>
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QUrl>

#include <functional>

namespace fkapp {

namespace {

void spin(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

bool spinUntil(const std::function<bool()>& cond, int ms) {
    QElapsedTimer t;
    t.start();
    while (!cond()) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        if (t.elapsed() > ms) return false;
    }
    return true;
}

/// Is the item and every parent visible (opacity included)?
bool shownOnScreen(QQuickItem* i) {
    for (QQuickItem* p = i; p; p = p->parentItem())
        if (!p->isVisible() || p->opacity() <= 0.01) return false;
    return true;
}

/// The rating, flag and label glyphs the app no longer draws as text (A10).
const QString kGlyphs = QStringLiteral("★☆⚑⚐✕✖∅");

} // namespace

void SelfTest::runRatings() {
    const QString d = QDir(dir_).filePath(QStringLiteral("ratings"));
    QDir(d).removeRecursively();
    QDir().mkpath(d + QStringLiteral("/roll"));
    auto settle = [] { spin(250); };
    auto press = [&](int k, Qt::KeyboardModifiers mods, const QString& text) {
        key(k, mods, true, text);
        key(k, mods, false, text);
        settle();
    };
    auto grid = [&] { return qobject_cast<QAbstractItemModel*>(app_->libraryGridObj()); };
    auto idAt = [&](int row) {
        QAbstractItemModel* m = grid();
        return m ? m->data(m->index(row, 0), Qt::UserRole + 1).toString() : QString();
    };
    auto shown = [&] { return grid() ? grid()->rowCount() : 0; };
    auto meta = [&](const QString& id, const char* k) { return app_->libraryMeta(id).value(k); };
    auto rating = [&](const QString& id) { return meta(id, "rating").toInt(); };
    auto all = [&](const std::function<bool(QQuickItem*)>& pred) {
        QList<QQuickItem*> out;
        findItemIf([&](QQuickItem* i) {
            if (pred(i)) out << i;
            return false;
        });
        return out;
    };
    auto named = [&](const QString& name) {
        return all([&](QQuickItem* i) { return i->objectName() == name; });
    };
    auto within = [&](QQuickItem* root, const QString& name) {
        QList<QQuickItem*> out;
        std::function<void(QQuickItem*)> walk = [&](QQuickItem* i) {
            if (i->objectName() == name) out << i;
            for (QQuickItem* c : i->childItems())
                walk(c);
        };
        if (root) walk(root);
        return out;
    };
    auto hud = [&](const QString& name) { return findItem(name); };
    auto hudShown = [&](const QString& name) {
        QQuickItem* h = hud(name);
        return h && shownOnScreen(h);
    };
    auto hudText = [&](const QString& name) {
        QQuickItem* h = hud(name);
        return h ? h->property("message").toString() : QString();
    };

    // a library of four small scans (the fixture at a quarter of its size, 8-bit)
    fk::ImageInfo info;
    auto full = fk::readImageFile(fk::pathFromUtf8(toStd(scan_)), &info);
    if (!full) {
        skip(QStringLiteral("U033 ratings"), QStringLiteral("the scan cannot be read"));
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
    int written = 0;
    for (int i = 1; i <= 4; ++i) {
        const QString f = QDir(d).filePath(QStringLiteral("roll/r%1.tif").arg(i, 2, 10, QLatin1Char('0')));
        fk::WriteOptions o;
        o.bits = 8;
        o.dpiX = o.dpiY = info.dpiX > 0 ? info.dpiX / k : 75;
        auto sink = fk::createSink(fk::pathFromUtf8(toStd(f)), o);
        if (sink && (*sink)->begin({small->width(), small->height()}, small->channels(), 8).ok() &&
            (*sink)->writeRows(small->row(0), small->height(), small->rowBytes()).ok() &&
            (*sink)->finish().ok())
            ++written;
    }
    QMetaObject::invokeMethod(window_, "closeDialogs");
    app_->newProject();
    app_->newLibrary(d, QStringLiteral("Ratings"));
    app_->importFolder(QUrl::fromLocalFile(d + QStringLiteral("/roll")));
    app_->waitIdle(600000);
    window_->setProperty("homeShown", false);
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
    app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("grid"));
    app_->setLibraryView(QStringLiteral("sort"), QStringLiteral("added"));
    app_->setLibraryView(QStringLiteral("descending"), false);
    settle();
    const int n = shown();
    if (written < 4 || n < 6) {
        check(QStringLiteral("U033 setup: a library with at least six prints"), false,
              QStringLiteral("scans %1, prints %2").arg(written).arg(n));
        return;
    }
    auto focusGrid = [&] {
        if (QQuickItem* g = findItem(QStringLiteral("libraryGrid"))) g->forceActiveFocus();
        settle();
    };

    // ---- A10: icon-drawn stars, swatches and flags; no glyphs anywhere -----------------------------------
    app_->librarySelect(idAt(0));
    app_->setLibraryMeta(
        idAt(0), {{"rating", 3}, {"pick", QStringLiteral("picked")}, {"colorLabel", QStringLiteral("red")}});
    app_->setLibraryMeta(idAt(1), {{"pick", QStringLiteral("rejected")}});
    focusGrid();
    auto glyphTexts = [&] {
        QStringList out;
        for (QQuickItem* i : all([](QQuickItem* i) {
                 const int p = i->metaObject()->indexOfProperty("text");
                 return p >= 0 && i->metaObject()->property(p).typeId() == QMetaType::QString;
             })) {
            const QString t = i->property("text").toString();
            for (const QChar c : kGlyphs)
                if (t.contains(c)) {
                    out << t.left(24);
                    break;
                }
        }
        return out;
    };
    const QStringList glyphsLibrary = glyphTexts();
    QQuickItem* infoPanel = findItem(QStringLiteral("libraryInfo"));
    const auto infoStars = within(infoPanel, QStringLiteral("ratingStar"));
    const auto infoSwatches = within(infoPanel, QStringLiteral("labelSwatch"));
    const auto infoFlags = within(infoPanel, QStringLiteral("flagButton"));
    int filledInfo = 0;
    for (QQuickItem* s : infoStars)
        if (s->property("filled").toBool()) ++filledInfo;
    const bool noneIcon = std::any_of(infoSwatches.begin(), infoSwatches.end(), [&](QQuickItem* s) {
        return s->property("labelValue").toString() == QLatin1String("none") &&
               !within(s, QStringLiteral("labelNoneIcon")).isEmpty();
    });
    int cellStars = 0, cellFlags = 0;
    for (QQuickItem* c : named(QStringLiteral("libraryCell"))) {
        cellStars += static_cast<int>(within(c, QStringLiteral("ratingStar")).size());
        cellFlags += static_cast<int>(within(c, QStringLiteral("cellFlag")).size());
    }
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    settle();
    const QStringList glyphsEdit = glyphTexts();
    int stripStars = 0; // the filmstrip draws one star icon and the number
    for (QQuickItem* c : named(QStringLiteral("filmstripCell")))
        for (QQuickItem* r : within(c, QStringLiteral("cellRating")))
            if (shownOnScreen(r) && !within(r, QStringLiteral("iconShape")).isEmpty()) ++stripStars;
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    settle();
    check(QStringLiteral(
              "U033 A10 stars, colour swatches and pick/reject flags are drawn icons in the grid cell, "
              "the information panel and the filmstrip; no text shows ★ ☆ ⚑ ✕ ∅"),
          glyphsLibrary.isEmpty() && glyphsEdit.isEmpty() && infoStars.size() == 5 && filledInfo == 3 &&
              infoSwatches.size() == 6 && noneIcon && infoFlags.size() == 3 && cellStars > 0 &&
              cellFlags > 0 && stripStars > 0,
          QStringLiteral("glyph texts library [%1], edit [%2]; info stars %3 (filled %4), swatches %5 (none "
                         "icon %6), flags %7; cell stars %8, cell flags %9, filmstrip stars %10")
              .arg(glyphsLibrary.join(QStringLiteral(" | ")), glyphsEdit.join(QStringLiteral(" | ")))
              .arg(infoStars.size())
              .arg(filledInfo)
              .arg(infoSwatches.size())
              .arg(noneIcon)
              .arg(infoFlags.size())
              .arg(cellStars)
              .arg(cellFlags)
              .arg(stripStars));
    snapshot(QStringLiteral("U033-grid"));

    // RatingStars: hovering previews, clicking the current value clears it
    {
        QQuickItem* star4 = nullptr;
        QQuickItem* star3 = nullptr;
        for (QQuickItem* s : infoStars) {
            if (s->property("starIndex").toInt() == 4) star4 = s;
            if (s->property("starIndex").toInt() == 3) star3 = s;
        }
        QQuickItem* stars = infoPanel ? within(infoPanel, QStringLiteral("infoRating")).value(0) : nullptr;
        int preview = -2, filledHover = 0;
        if (star4 && stars) {
            hover(star4, QPointF(star4->width() / 2, star4->height() / 2));
            settle();
            preview = stars->property("preview").toInt();
            for (QQuickItem* s : within(stars, QStringLiteral("ratingStar")))
                if (s->property("filled").toBool()) ++filledHover;
        }
        const int keptWhileHovering = rating(idAt(0));
        if (star3) click(star3);
        settle();
        const int cleared = rating(idAt(0));
        if (star4) click(star4);
        settle();
        const int four = rating(idAt(0));
        if (infoPanel) hover(infoPanel, QPointF(4, 4));
        settle();
        check(QStringLiteral(
                  "U033 A10 the panel's stars preview the hovered value, a click sets it and clicking "
                  "the current value clears it"),
              preview == 4 && filledHover == 4 && keptWhileHovering == 3 && cleared == 0 && four == 4,
              QStringLiteral("preview %1 (filled %2), kept %3, click on 3 → %4, click on 4 → %5")
                  .arg(preview)
                  .arg(filledHover)
                  .arg(keptWhileHovering)
                  .arg(cleared)
                  .arg(four));
    }

    // ---- A13 + A12: in the grid a key applies to every selected print; the HUD says what and to how many --
    for (int i = 0; i < n; ++i)
        app_->setLibraryMeta(
            idAt(i),
            {{"rating", 0}, {"pick", QStringLiteral("none")}, {"colorLabel", QStringLiteral("none")}});
    const QString a = idAt(0), b = idAt(1), c = idAt(2), e = idAt(3);
    app_->librarySelect(a);
    app_->librarySelect(b, false, true);
    app_->librarySelect(c, false, true);
    focusGrid();
    const bool hudHiddenBefore = !hudShown(QStringLiteral("libraryHud"));
    press(Qt::Key_3, Qt::NoModifier, QStringLiteral("3"));
    const bool hudAfterKey = hudShown(QStringLiteral("libraryHud"));
    const QString hudRating = hudText(QStringLiteral("libraryHud"));
    QQuickItem* lh = hud(QStringLiteral("libraryHud"));
    const int hudCount = lh ? lh->property("count").toInt() : -1;
    int hudFilled = 0, hudStars = 0;
    for (QQuickItem* s : within(lh, QStringLiteral("ratingStar"))) {
        ++hudStars;
        if (s->property("filled").toBool()) ++hudFilled;
    }
    snapshot(QStringLiteral("U033-hud-grid"));
    const bool allThree = rating(a) == 3 && rating(b) == 3 && rating(c) == 3 && rating(e) == 0;
    const bool stayed = app_->currentItemId() == c; // a plain key does not move on
    check(QStringLiteral("U033 A13 in the grid a key applies to every selected print (plain key: no move)"),
          allThree && stayed,
          QStringLiteral("ratings %1 %2 %3 (unselected %4), current is the last selected %5")
              .arg(rating(a))
              .arg(rating(b))
              .arg(rating(c))
              .arg(rating(e))
              .arg(stayed));
    const bool hudGone = spinUntil([&] { return !hudShown(QStringLiteral("libraryHud")); }, 2500);
    check(
        QStringLiteral("U033 A12 a key shows a short HUD on the image: the stars it set and how many prints "
                       "(about one second)"),
        hudHiddenBefore && hudAfterKey && hudCount == 3 && hudStars == 5 && hudFilled == 3 &&
            hudRating.contains(QLatin1String("3")) && hudGone,
        QStringLiteral("hidden before %1, shown %2, '%3', count %4, stars %5 (filled %6), gone %7")
            .arg(hudHiddenBefore)
            .arg(hudAfterKey)
            .arg(hudRating)
            .arg(hudCount)
            .arg(hudStars)
            .arg(hudFilled)
            .arg(hudGone));

    // HUD wording for a colour label and a pick (the same icons)
    press(Qt::Key_6, Qt::NoModifier, QStringLiteral("6"));
    const QString hudLabel = hudText(QStringLiteral("libraryHud"));
    const bool swatch = lh && !within(lh, QStringLiteral("hudSwatch")).isEmpty() &&
                        shownOnScreen(within(lh, QStringLiteral("hudSwatch")).value(0));
    press(Qt::Key_X, Qt::NoModifier, QStringLiteral("x"));
    const QString hudReject = hudText(QStringLiteral("libraryHud"));
    QQuickItem* hudIcon = lh ? within(lh, QStringLiteral("hudFlag")).value(0) : nullptr;
    const QString rejectIcon =
        hudIcon && shownOnScreen(hudIcon) ? hudIcon->property("name").toString() : QString();
    press(Qt::Key_U, Qt::NoModifier, QStringLiteral("u"));
    check(QStringLiteral(
              "U033 A12 the HUD names a colour label (\"Red label\") and a pick (\"Rejected\") with the "
              "count, drawn with the same swatch and flag icons"),
          hudLabel.startsWith(tr("Red label")) && hudLabel.contains(tr("%1 prints").arg(3)) && swatch &&
              hudReject.startsWith(tr("Rejected")) && rejectIcon == QLatin1String("reject") &&
              meta(a, "colorLabel").toString() == QLatin1String("red") &&
              meta(c, "pick").toString() == QLatin1String("none"),
          QStringLiteral("label '%1' (swatch %2), reject '%3' (icon '%4')")
              .arg(hudLabel)
              .arg(swatch)
              .arg(hudReject, rejectIcon));

    // ---- A11: Shift + key applies and moves on (grid)
    // ------------------------------------------------------
    app_->librarySelect(a);
    focusGrid();
    press(Qt::Key_5, Qt::ShiftModifier, QStringLiteral("%"));
    const bool gridRated = rating(a) == 5;
    const QString afterShift = app_->currentItemId();
    press(Qt::Key_P, Qt::ShiftModifier, QStringLiteral("P"));
    const bool gridPicked = meta(b, "pick").toString() == QLatin1String("picked");
    const QString afterShift2 = app_->currentItemId();
    press(Qt::Key_9, Qt::ShiftModifier, QStringLiteral("("));
    const bool gridBlue = meta(c, "colorLabel").toString() == QLatin1String("blue");
    const QString afterShift3 = app_->currentItemId();
    const QString hudGridShift = hudText(QStringLiteral("libraryHud"));
    check(
        QStringLiteral("U033 A11 grid: Shift + 0–5 / 6–9 / P applies and selects the next print"),
        gridRated && afterShift == b && gridPicked && afterShift2 == c && gridBlue && afterShift3 == e &&
            hudGridShift.contains(tr("1 print")),
        QStringLiteral("a %1★ → current b %2; b picked %3 → current c %4; c blue %5 → current e %6; HUD '%7'")
            .arg(rating(a))
            .arg(afterShift == b)
            .arg(gridPicked)
            .arg(afterShift2 == c)
            .arg(gridBlue)
            .arg(afterShift3 == e)
            .arg(hudGridShift));

    // the typing guard covers the new keys: Shift + digit in the search field types, it does not rate
    {
        QQuickItem* search = findItem(QStringLiteral("librarySearch"));
        const int before = rating(e);
        const QString cur = app_->currentItemId();
        if (search) search->forceActiveFocus();
        settle();
        press(Qt::Key_2, Qt::ShiftModifier, QStringLiteral("@"));
        press(Qt::Key_X, Qt::ShiftModifier, QStringLiteral("X"));
        const bool untouched = rating(e) == before && meta(e, "pick").toString() == QLatin1String("none") &&
                               app_->currentItemId() == cur;
        const QString typed = search ? search->property("text").toString() : QString();
        app_->setLibraryView(QStringLiteral("text"), QString());
        if (search) search->setProperty("text", QString());
        focusGrid();
        check(
            QStringLiteral("U033 A11 the typing guard: Shift + digit / letter in a text field types, it does "
                           "not rate, pick or move"),
            untouched && typed.contains(QLatin1Char('@')),
            QStringLiteral("untouched %1, typed '%2'").arg(untouched).arg(typed));
    }

    // ---- single view: only the current print; Shift moves on --------------------------------------------
    app_->librarySelect(a);
    app_->librarySelect(b, false, true);
    app_->librarySelect(c, false, true); // c current, three selected
    app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("single"));
    settle();
    if (QQuickItem* s = findItem(QStringLiteral("librarySingle"))) s->forceActiveFocus();
    settle();
    const int ra = rating(a), rb = rating(b);
    press(Qt::Key_1, Qt::NoModifier, QStringLiteral("1"));
    const bool onlyCurrent =
        rating(c) == 1 && rating(a) == ra && rating(b) == rb && app_->currentItemId() == c;
    const QString hudSingle = hudText(QStringLiteral("libraryHud"));
    const bool hudSingleShown = hudShown(QStringLiteral("libraryHud"));
    snapshot(QStringLiteral("U033-hud-single"));
    press(Qt::Key_7, Qt::ShiftModifier, QStringLiteral("&"));
    const bool singleYellow = meta(c, "colorLabel").toString() == QLatin1String("yellow");
    const bool singleNext = app_->currentItemId() == e;
    check(QStringLiteral("U033 A13 single view: a key applies only to the print shown (not to the others "
                         "selected)"),
          onlyCurrent && hudSingleShown && hudSingle.contains(tr("1 print")),
          QStringLiteral("c %1★, a %2★ (was %3), b %4★ (was %5); HUD '%6' (shown %7)")
              .arg(rating(c))
              .arg(rating(a))
              .arg(ra)
              .arg(rating(b))
              .arg(rb)
              .arg(hudSingle)
              .arg(hudSingleShown));
    check(QStringLiteral("U033 A11 single view: Shift + key applies and shows the next print"),
          singleYellow && singleNext, QStringLiteral("yellow %1, next %2").arg(singleYellow).arg(singleNext));
    app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("grid"));
    settle();

    // ---- edit filmstrip: plain digits stay canvas modes; Shift applies to the current print and moves on
    // ----
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    settle();
    QObject* canvas = findCanvas();
    // the filmstrip order (every scan's prints in order)
    QStringList strip;
    for (const auto& s : app_->project().scans)
        for (const auto& it : s.items)
            strip << toQ(it.itemId);
    const QString s0 = strip.value(0), s1 = strip.value(1), s2 = strip.value(2);
    for (const QString& id : {s0, s1, s2})
        app_->setLibraryMeta(id, {{"rating", 0}, {"pick", QStringLiteral("none")}});
    app_->selectItem(s2);
    app_->selectItem(s0, false, true); // s0 current, s2 also selected
    if (QQuickItem* cv = qobject_cast<QQuickItem*>(canvas)) cv->forceActiveFocus();
    settle();
    const QString modeBefore = canvas ? canvas->property("mode").toString() : QString();
    press(Qt::Key_2, Qt::NoModifier, QStringLiteral("2"));
    const bool modeKey = canvas && canvas->property("mode").toString() == QLatin1String("print") &&
                         rating(s0) == 0 && !hudShown(QStringLiteral("editHud"));
    press(Qt::Key_4, Qt::ShiftModifier, QStringLiteral("$"));
    const bool editRated = rating(s0) == 4 && rating(s2) == 0;
    const bool editNext = app_->currentItemId() == s1;
    const bool editHud = hudShown(QStringLiteral("editHud"));
    const QString editHudText = hudText(QStringLiteral("editHud"));
    snapshot(QStringLiteral("U033-hud-edit"));
    press(Qt::Key_X, Qt::ShiftModifier, QStringLiteral("X"));
    const bool editRejected =
        meta(s1, "pick").toString() == QLatin1String("rejected") && app_->currentItemId() == s2;
    if (canvas && !modeBefore.isEmpty()) canvas->setProperty("mode", modeBefore);
    check(
        QStringLiteral(
            "U033 A11/A13 edit filmstrip: plain digits keep the canvas modes; Shift + key rates or "
            "flags only the current print, shows the HUD and moves to the next print"),
        modeKey && editRated && editNext && editHud && editHudText.contains(tr("1 print")) && editRejected,
        QStringLiteral("digit = mode %1; Shift+4: s0 %2★, other selected %3★, next %4, HUD %5 '%6'; Shift+X "
                       "rejected and next %7")
            .arg(modeKey)
            .arg(rating(s0))
            .arg(rating(s2))
            .arg(editNext)
            .arg(editHud)
            .arg(editHudText)
            .arg(editRejected));
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    settle();

    // ---- §4.10 information panel: Rating and labels first, then Information; right-aligned label column,
    // unknown "—" in textTertiary with a tooltip, the explanations in (i) tooltips -------------------------
    {
        app_->librarySelect(a);
        settle();
        QQuickItem* ratingSec = findItem(QStringLiteral("infoRatingSection"));
        QQuickItem* infoSec = findItem(QStringLiteral("infoInformationSection"));
        const bool order = ratingSec && infoSec && shownOnScreen(ratingSec) && shownOnScreen(infoSec) &&
                           ratingSec->mapToScene({0, 0}).y() < infoSec->mapToScene({0, 0}).y();
        const auto labels = within(infoSec, QStringLiteral("infoRowLabel"));
        const auto values = within(infoSec, QStringLiteral("infoRowValue"));
        QSet<int> rights, lefts;
        bool rightAligned = true;
        for (QQuickItem* l : labels)
            if (shownOnScreen(l)) {
                rights.insert(qRound(l->mapToScene({l->width(), 0}).x()));
                rightAligned = rightAligned && l->property("horizontalAlignment").toInt() == Qt::AlignRight;
            }
        for (QQuickItem* v : values)
            if (shownOnScreen(v)) lefts.insert(qRound(v->mapToScene({0, 0}).x()));
        QQuickItem* captured = findItem(QStringLiteral("infoCaptured"));
        QQuickItem* capturedValue =
            captured ? within(captured, QStringLiteral("infoRowValue")).value(0) : nullptr;
        const bool unknownDash = capturedValue &&
                                 capturedValue->property("text").toString() == QStringLiteral("—") &&
                                 capturedValue->property("tip").toString() == tr("Unknown");
        QQmlEngine* engine = qmlEngine(window_);
        QObject* theme = engine ? engine->singletonInstance<QObject*>("FrameKeeper", "Theme") : nullptr;
        const QString capturedColour =
            capturedValue ? capturedValue->property("color").value<QColor>().name(QColor::HexArgb)
                          : QString();
        const QString expectTertiary =
            theme ? theme->property("textTertiary").value<QColor>().name(QColor::HexArgb)
                  : QStringLiteral("?");
        const QStringList captions{
            tr("The capture time comes only from the photo's own data; the scan date is "
               "shown apart."),
            tr("Not written to exports: the privacy preset removes identity.")};
        QStringList visibleCaptions;
        for (QQuickItem* t :
             all([&](QQuickItem* i) { return captions.contains(i->property("text").toString()); }))
            if (shownOnScreen(t)) visibleCaptions << t->property("text").toString().left(20);
        const auto tips = within(infoSec, QStringLiteral("infoTip"));
        const bool captureTip = std::any_of(tips.begin(), tips.end(), [&](QQuickItem* t) {
            return t->property("tip").toString() == captions[0] && shownOnScreen(t);
        });
        check(QStringLiteral(
                  "U033 §4.10 information panel: Rating and labels on top, then Information; labels "
                  "right-aligned in one column, values left; unknown = \"—\" in tertiary text with the "
                  "tooltip Unknown; the explanations in (i) tooltips"),
              order && labels.size() >= 8 && rights.size() == 1 && rightAligned && lefts.size() == 1 &&
                  unknownDash && capturedColour == expectTertiary && visibleCaptions.isEmpty() && captureTip,
              QStringLiteral(
                  "order %1; label right edges %2, value left edges %3 (%4 rows); captured '%5' tip '%6' "
                  "colour %7 (tertiary %8); captions shown [%9]; capture (i) %10")
                  .arg(order)
                  .arg(rights.size())
                  .arg(lefts.size())
                  .arg(labels.size())
                  .arg(capturedValue ? capturedValue->property("text").toString() : QStringLiteral("?"),
                       capturedValue ? capturedValue->property("tip").toString() : QString(), capturedColour,
                       expectTertiary, visibleCaptions.join(QStringLiteral(" | ")))
                  .arg(captureTip));
        snapshot(QStringLiteral("U033-info"));
    }

    // the light theme: the same controls and the HUD (looked at by eye; contrast is checked by
    // runThemeTokens)
    {
        const QString savedTheme = app_->settings().value("theme").toString();
        app_->setSetting(QStringLiteral("theme"), QStringLiteral("light"));
        app_->librarySelect(a);
        focusGrid();
        press(Qt::Key_X, Qt::NoModifier, QStringLiteral("x"));
        check(QStringLiteral("U033 A12 the HUD in the light theme"), hudShown(QStringLiteral("libraryHud")),
              hudText(QStringLiteral("libraryHud")));
        snapshot(QStringLiteral("U033-light"));
        app_->setSetting(QStringLiteral("theme"), savedTheme);
        settle();
    }

    app_->discardCurrentRecovery();
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    app_->newProject();
}

} // namespace fkapp
