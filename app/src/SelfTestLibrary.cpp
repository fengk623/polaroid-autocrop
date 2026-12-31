// Self-test section for the library bar, its empty states and the single view as a loupe (F17 A15–A19, U034;
// pro-polish spec §4.2, §4.7, §4.15): one bar of at most 36 px that fits the narrowest centre in both
// languages, the filter row toggled with \ and cleared with one button, the thumbnail size (slider, Ctrl/⌘ +
// wheel, persisted), an empty state with a working way out for every empty list, and the single view's Fit ↔
// 100 % (Z, a click, Space held) about the pointer, its full-resolution patch, the info overlay (I, shown
// briefly on a new print), the edge chevrons and the image surround.
#include "AppController.hpp"
#include "SelfTest.hpp"
#include "Translator.hpp"
#include "util.hpp"

#include "fk/image.hpp"
#include "fk/image_io.hpp"
#include "fk/project.hpp"

#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QImage>
#include <QJSValue>
#include <QLocale>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QThread>
#include <QUrl>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace fkapp {

namespace {

/// Runs the event loop until `cond` holds or `ms` passed.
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

/// A blank A4 scanner bed (75 dpi, 8-bit, the backing's light grey with ±1 level of noise): no print on it.
bool writeBlankBed(const QString& dst) {
    const int64_t w = 620, h = 877;
    auto out = fk::ImageBuffer::create(w, h, 3, 8);
    if (!out) return false;
    uint32_t rng = 11;
    for (int64_t y = 0; y < h; ++y)
        for (int64_t x = 0; x < w; ++x) {
            rng = rng * 1664525u + 1013904223u;
            const int n = static_cast<int>((rng >> 16) % 3) - 1;
            for (int c = 0; c < 3; ++c)
                out->row(y)[x * 3 + c] = static_cast<uint8_t>(232 + n);
        }
    fk::WriteOptions o;
    o.bits = 8;
    o.dpiX = o.dpiY = 75;
    auto sink = fk::createSink(toPath(dst), o);
    return sink && (*sink)->begin({w, h}, 3, 8).ok() &&
           (*sink)->writeRows(out->row(0), h, out->rowBytes()).ok() && (*sink)->finish().ok();
}

/// Every Text under `root` whose words are cut (elided), except values that may be shortened.
QStringList cutTexts(QQuickItem* root, const QStringList& allowed) {
    QStringList out;
    std::function<void(QQuickItem*)> walk = [&](QQuickItem* it) {
        if (!it->isVisible()) return;
        if (it->inherits("QQuickText") && it->property("truncated").toBool() &&
            !allowed.contains(it->objectName()))
            out << QStringLiteral("\"%1\" %2/%3 px")
                       .arg(it->property("text").toString().left(32))
                       .arg(it->width(), 0, 'f', 0)
                       .arg(it->implicitWidth(), 0, 'f', 0);
        for (QQuickItem* c : it->childItems())
            walk(c);
    };
    walk(root);
    return out;
}

/// The visible parts of a row (a RowLayout's children): each inside `bounds`, none over another, none
/// squeezed below its own width unless it may shrink (`shrinkable` object names; a filler Item has no
/// content).
QStringList rowProblems(QQuickItem* row, const QRectF& bounds, const QStringList& shrinkable) {
    QStringList out;
    std::vector<QQuickItem*> parts;
    for (QQuickItem* c : row->childItems())
        if (c->isVisible() && c->width() > 0.5 && !(c->metaObject() == &QQuickItem::staticMetaObject))
            parts.push_back(c);
    auto name = [](QQuickItem* c) {
        return c->objectName().isEmpty() ? QString::fromLatin1(c->metaObject()->className())
                                         : c->objectName();
    };
    for (QQuickItem* c : parts) {
        const QRectF r = sceneRect(c);
        if (r.left() < bounds.left() - 0.5 || r.right() > bounds.right() + 0.5 ||
            r.top() < bounds.top() - 0.5 || r.bottom() > bounds.bottom() + 0.5)
            out << QStringLiteral("%1 outside (%2 in %3)").arg(name(c), r2s(r), r2s(bounds));
        if (!shrinkable.contains(c->objectName()) && c->width() + 0.5 < c->implicitWidth())
            out << QStringLiteral("%1 squeezed %2 < %3 px")
                       .arg(name(c))
                       .arg(c->width(), 0, 'f', 1)
                       .arg(c->implicitWidth(), 0, 'f', 1);
    }
    for (size_t i = 0; i < parts.size(); ++i)
        for (size_t j = i + 1; j < parts.size(); ++j)
            if (sceneRect(parts[i]).adjusted(0.5, 0.5, -0.5, -0.5).intersects(sceneRect(parts[j])))
                out << QStringLiteral("%1 over %2").arg(name(parts[i]), name(parts[j]));
    return out;
}

} // namespace

void SelfTest::checkLibraryBarFit() {
    const QVariantMap saved = app_->settings();
    QQuickItem* view = findItem(QStringLiteral("libraryView"));
    const QString lang = app_->settings().value("language").toString();
    struct Case {
        int w, lw, rw;
        bool scoped;
        const char* name;
    };
    const std::vector<Case> cases{{1100, 254, 300, false, "1100 default rails"},
                                  {1100, 380, 420, false, "1100 widest rails"},
                                  {1100, 380, 420, true, "1100 widest rails, scope chips, filter row"},
                                  {1440, 254, 300, true, "1440, scope chips, filter row"},
                                  {1920, 254, 300, false, "1920"}};
    QString scanId, folder;
    for (const auto& s : app_->project().scans)
        if (!s.items.empty() && scanId.isEmpty()) {
            scanId = toQ(s.scanId);
            folder = QFileInfo(toQ(s.path)).absolutePath();
        }
    QStringList problems, levels;
    bool wideHasAll = false, narrowKeepsControls = false;
    double maxHeight = 0;
    for (const Case& c : cases) {
        app_->setSetting(QStringLiteral("leftRailWidth"), c.lw);
        app_->setSetting(QStringLiteral("rightRailWidth"), c.rw);
        app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
        app_->setLibraryView(QStringLiteral("scanId"), c.scoped ? scanId : QString());
        app_->setLibraryView(QStringLiteral("folder"), c.scoped ? folder : QString());
        app_->setLibraryView(QStringLiteral("minRating"), c.scoped ? 1 : 0);
        if (view) view->setProperty("filterOpen", c.scoped);
        window_->resize(c.w, 800);
        spin(300);
        QQuickItem* bar = findItem(QStringLiteral("libraryBar"));
        QQuickItem* row = findItem(QStringLiteral("libraryToolbar"));
        QQuickItem* filter = findItem(QStringLiteral("libraryFilterBar"));
        if (!view || !bar || !row || !filter) {
            problems << QStringLiteral("no library bar (libraryBar, libraryToolbar, libraryFilterBar)");
            break;
        }
        const QString state = QStringLiteral("%1 (%2, centre %3 px)")
                                  .arg(QString::fromLatin1(c.name), lang)
                                  .arg(view->width(), 0, 'f', 0);
        maxHeight = std::max(maxHeight, bar->height());
        if (bar->height() > 36.5)
            problems << QStringLiteral("bar %1 px tall · %2").arg(bar->height()).arg(state);
        for (const QString& p :
             rowProblems(row, sceneRect(bar),
                         {QStringLiteral("libraryScope"), QStringLiteral("libraryScopeScan"),
                          QStringLiteral("libraryScopeFolder")}))
            problems << p + QStringLiteral(" · ") + state;
        for (const QString& p : cutTexts(bar, {QStringLiteral("libraryScopeText")}))
            problems << QStringLiteral("cut %1 · %2").arg(p, state);
        if (c.scoped) {
            if (!filter->isVisible()) problems << QStringLiteral("filter row not shown · ") + state;
            for (const QString& p :
                 rowProblems(filter, sceneRect(filter->parentItem()),
                             {QStringLiteral("librarySearch"), QStringLiteral("libraryMinRating"),
                              QStringLiteral("libraryPick"), QStringLiteral("libraryColor")}))
                problems << QStringLiteral("filter row: ") + p + QStringLiteral(" · ") + state;
            for (const QString& p : cutTexts(filter->parentItem(), {}))
                problems << QStringLiteral("filter row cut %1 · %2").arg(p, state);
        }
        auto shown = [&](const char* n) {
            QQuickItem* i = findItem(QString::fromLatin1(n));
            return i && i->isVisible();
        };
        const bool countShown = shown("libraryCount"), slider = shown("libraryThumbSize");
        const bool sortCombo = shown("librarySort") && shown("librarySortDirection");
        const bool controls = shown("libraryMode") && shown("libraryShow") &&
                              (sortCombo || shown("librarySortButton")) && shown("libraryFilterToggle") &&
                              (slider || shown("libraryThumbSizeButton"));
        if (!controls) problems << QStringLiteral("a control is missing · ") + state;
        if (c.w == 1920) wideHasAll = countShown && slider && controls;
        if (c.w == 1100 && c.lw == 380 && c.scoped) narrowKeepsControls = controls;
        levels << QStringLiteral("%1: count %2, slider %3, sort combo %4")
                      .arg(state)
                      .arg(countShown)
                      .arg(slider)
                      .arg(sortCombo);
        if (c.w == 1100 && c.lw == 380 && c.scoped) snapshot(QStringLiteral("U034-bar-1100-widest-scoped"));
        if (c.w == 1920) snapshot(QStringLiteral("U034-bar-1920"));
    }
    check(QStringLiteral(
              "U034 the library bar is one row of at most 36 px; nothing in it or in the filter row is cut, "
              "squeezed or overlapping at 1100 px with the widest rails, with scope chips, and wider (%1)")
              .arg(lang),
          problems.isEmpty() && maxHeight > 0,
          QStringLiteral("height %1 px; %2")
              .arg(maxHeight)
              .arg(problems.isEmpty() ? levels.join(QStringLiteral("; "))
                                      : problems.mid(0, 8).join(QStringLiteral("; "))));
    check(
        QStringLiteral(
            "U034 the bar shows the count and the size slider when there is room and keeps every control at "
            "1100 px with the widest rails (%1)")
            .arg(lang),
        wideHasAll && narrowKeepsControls, levels.join(QStringLiteral("; ")));
    app_->setLibraryView(QStringLiteral("scanId"), QString());
    app_->setLibraryView(QStringLiteral("folder"), QString());
    app_->setLibraryView(QStringLiteral("minRating"), 0);
    if (view) view->setProperty("filterOpen", false);
    app_->setSetting(QStringLiteral("leftRailWidth"), saved.value("leftRailWidth"));
    app_->setSetting(QStringLiteral("rightRailWidth"), saved.value("rightRailWidth"));
    window_->resize(1440, 900);
    spin(250);
}

void SelfTest::runLibraryBarText() {
    // the text scenario (English, Chinese, 1×/2×): the library bar's fit in the process's language
    const QString d = QDir(dir_).filePath(QStringLiteral("librarybar"));
    QDir(d).removeRecursively();
    QDir().mkpath(d);
    QMetaObject::invokeMethod(window_, "closeDialogs");
    app_->newProject();
    app_->newLibrary(d, QStringLiteral("Bar"));
    app_->importScans({scan_});
    app_->waitIdle(300000);
    app_->saveProject();
    window_->setProperty("homeShown", false);
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    spin(300);
    checkLibraryBarFit();
    checkFileMenuWording(true, QStringLiteral("library open"));
    app_->discardCurrentRecovery();
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    app_->newProject();
    spin(100);
    checkFileMenuWording(false, QStringLiteral("project open"));
    checkDetectionWarningText();
}

void SelfTest::checkDetectionWarningText() {
    // what the core writes (detect.cpp): a code, then for some a detail in English
    const QStringList samples{QStringLiteral("dpi_rescaled: tagged 1200, measured 1237"),
                              QStringLiteral("count_mismatch: found 3, expected 4"),
                              QStringLiteral("possible_missed: 2"),
                              QStringLiteral("no_prints_found"),
                              QStringLiteral("dpi_unknown"),
                              QStringLiteral("too_many_candidates"),
                              QStringLiteral("prints_at_an_angle: 1"),
                              QStringLiteral("prints_at_an_angle: 3")};
    // F18: the language this run uses (zh_CN, zh_TW, ja: no Latin words but the unit)
    const QString lang = JsonTranslator::resolveLanguage(app_->settings().value("language").toString(),
                                                         QLocale::system().uiLanguages());
    const bool zh = lang != QLatin1String("en");
    QStringList bad, seen;
    for (const QString& w : samples) {
        QVariant out;
        QMetaObject::invokeMethod(window_, "warningTextOf", Q_RETURN_ARG(QVariant, out), Q_ARG(QVariant, w));
        QString t = out.toString();
        seen << t;
        // no code and no detail as the core writes it ("tagged 1200, measured 1237")
        if (t.isEmpty() || t.contains(QLatin1Char('_')) || t.contains(QLatin1String("tagged"))) {
            bad << QStringLiteral("'%1' → '%2'").arg(w, t);
            continue;
        }
        // Chinese: no Latin words left but the unit (dpi)
        if (zh &&
            t.remove(QStringLiteral("dpi")).contains(QRegularExpression(QStringLiteral("[A-Za-z]{2,}"))))
            bad << QStringLiteral("'%1' → '%2'").arg(w, out.toString());
    }
    check(
        QStringLiteral("ST-M12 detection warnings read in the UI language, details included (%1)").arg(lang),
        bad.isEmpty(), bad.isEmpty() ? seen.join(QStringLiteral(" | ")) : bad.join(QStringLiteral("; ")));

    // U135: prints photographed at an angle are not "No prints found", with its advice on the background
    const auto shown = [&](const QVariantList& all) {
        QVariant out;
        QMetaObject::invokeMethod(window_, "warningsShownOf", Q_RETURN_ARG(QVariant, out),
                                  Q_ARG(QVariant, QVariant(all)));
        return out.value<QJSValue>().isArray() ? out.value<QJSValue>().toVariant().toStringList()
                                               : out.toStringList();
    };
    const QString none = QStringLiteral("no_prints_found"), angled = QStringLiteral("prints_at_an_angle: 3");
    const QStringList both = shown({none, angled}), alone = shown({none});
    const QVariant button = QCoreApplication::translate("LeftRail", "Correct perspective");
    QVariant text;
    QMetaObject::invokeMethod(window_, "warningTextOf", Q_RETURN_ARG(QVariant, text),
                              Q_ARG(QVariant, angled));
    check(QStringLiteral("#115 prints at an angle are told with their number and the button that finds them"),
          both == QStringList{angled} && alone == QStringList{none} &&
              text.toString().contains(QLatin1Char('3')) && text.toString().contains(button.toString()),
          QStringLiteral("shown '%1', without them '%2'; '%3'")
              .arg(both.join(QLatin1Char(',')), alone.join(QLatin1Char(',')), text.toString()));
}

void SelfTest::checkFileMenuWording(bool library, const QString& where) {
    const QString lang = JsonTranslator::resolveLanguage(app_->settings().value("language").toString(),
                                                         QLocale::system().uiLanguages());
    const bool zh = lang == QLatin1String("zh_CN");
    // F18: other languages expect their own table's wording of the same source
    auto tr = [](const char* source) { return QCoreApplication::translate("AppMenuBar", source); };
    struct Want {
        const char* name;
        QString library, project;
    };
    const std::vector<Want> wants{{"menuClose", zh ? QStringLiteral("关闭图库") : tr("Close Library"),
                                   zh ? QStringLiteral("关闭项目") : tr("Close Project")},
                                  {"menuSaveAs",
                                   zh ? QStringLiteral("将图库另存为项目…") : tr("Save Library as Project…"),
                                   zh ? QStringLiteral("另存为…") : tr("Save As…")}};
    QStringList bad, seen;
    for (const auto& w : wants) {
        const QString got = menuEntryText(QLatin1String(w.name));
        const QString& want = library ? w.library : w.project;
        seen << QStringLiteral("%1 '%2'").arg(QLatin1String(w.name), got);
        if (got != want)
            bad << QStringLiteral("%1 '%2', expected '%3'").arg(QLatin1String(w.name), got, want);
    }
    check(QStringLiteral("ST-M11 the File menu names the open document (%1, %2)").arg(where, lang),
          bad.isEmpty(), bad.isEmpty() ? seen.join(QStringLiteral(", ")) : bad.join(QStringLiteral("; ")));
}

void SelfTest::runLibraryLoupe() {
    QMetaObject::invokeMethod(window_, "closeDialogs");
    const QVariantMap saved = app_->settings();
    const QString d = QDir(dir_).filePath(QStringLiteral("loupe"));
    QDir(d).removeRecursively();
    QDir().mkpath(d + QStringLiteral("/blank"));
    QDir().mkpath(d + QStringLiteral("/nothing"));
    const QString blank = d + QStringLiteral("/blank/bed.tif");
    const bool blankOk = writeBlankBed(blank);
    auto visible = [&](const QString& name) {
        QQuickItem* i = findItem(name);
        return i && i->isVisible();
    };
    auto shownItem = [&](const QString& name) {
        return findItemIf([&](QQuickItem* i) { return i->objectName() == name && i->isVisible(); });
    };
    auto press = [&](int k, const QString& text, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        key(k, mods, true, text);
        key(k, mods, false, text);
        spin(200);
    };
    auto grid = [&] { return qobject_cast<QAbstractItemModel*>(app_->libraryGridObj()); };
    auto shown = [&] { return grid() ? grid()->rowCount() : 0; };
    auto idAt = [&](int row) {
        QAbstractItemModel* m = grid();
        return m ? m->data(m->index(row, 0), Qt::UserRole + 1).toString() : QString();
    };
    auto lv = [&](const char* k) { return app_->libraryView().value(k); };
    auto enterLibrary = [&] {
        window_->setProperty("homeShown", false);
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
        app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("grid"));
        spin(300);
    };

    // a library of the test scan and a blank scanner bed (no print on it)
    app_->newProject();
    app_->newLibrary(d, QStringLiteral("Loupe"));
    const QString folder = app_->libraryFolder();
    app_->importScans({scan_, blank});
    app_->waitIdle(300000);
    app_->saveProject();
    window_->resize(1440, 900);
    enterLibrary();
    QString blankId, scanId;
    int blankPrints = -1;
    for (const auto& s : app_->project().scans) {
        if (QFileInfo(toQ(s.path)).fileName() == QLatin1String("bed.tif")) {
            blankId = toQ(s.scanId);
            blankPrints = static_cast<int>(s.items.size());
        } else {
            scanId = toQ(s.scanId);
        }
    }
    const int prints = shown();
    check(
        QStringLiteral("U034 setup: a library of the test scan and a blank scanner bed"),
        blankOk && !blankId.isEmpty() && !scanId.isEmpty() && prints > 0 &&
            visible(QStringLiteral("libraryView")),
        QStringLiteral("blank written %1 (%2 prints), prints %3").arg(blankOk).arg(blankPrints).arg(prints));

    // ---- A15: one bar that fits (this language; the text scenario runs the others)
    checkLibraryBarFit();
    QQuickItem* viewItem = findItem(QStringLiteral("libraryView"));
    QQuickItem* gridItem = findItem(QStringLiteral("libraryGrid"));

    // ---- A15: \ toggles the filter row (not while typing); Clear resets every filter; the Filter dot
    {
        if (gridItem) gridItem->forceActiveFocus();
        spin(100);
        const bool closedBefore = !visible(QStringLiteral("libraryFilterBar"));
        press(Qt::Key_Backslash, QStringLiteral("\\"));
        const bool opened = visible(QStringLiteral("libraryFilterBar"));
        QQuickItem* search = findItem(QStringLiteral("librarySearch"));
        if (search) search->forceActiveFocus();
        spin(100);
        press(Qt::Key_Backslash, QStringLiteral("\\"));
        const bool typedStaysOpen = visible(QStringLiteral("libraryFilterBar"));
        const QString typed = search ? search->property("text").toString() : QString();
        if (search) {
            search->setProperty("text", QString());
            app_->setLibraryView(QStringLiteral("text"), QString());
        }
        if (gridItem) gridItem->forceActiveFocus();
        spin(100);
        snapshot(QStringLiteral("U034-filter-row"));
        press(Qt::Key_Backslash, QStringLiteral("\\"));
        const bool closed = !visible(QStringLiteral("libraryFilterBar"));
        check(QStringLiteral(
                  "U034 \\ opens and closes the filter row below the library bar; typing \\ in the search "
                  "field types it"),
              closedBefore && opened && typedStaysOpen && typed == QLatin1String("\\") && closed,
              QStringLiteral("closed %1, opened %2, while typing still open %3 (field '%4'), closed again %5")
                  .arg(closedBefore)
                  .arg(opened)
                  .arg(typedStaysOpen)
                  .arg(typed)
                  .arg(closed));

        app_->setLibraryView(QStringLiteral("minRating"), 3);
        app_->setLibraryView(QStringLiteral("pick"), QStringLiteral("picked"));
        app_->setLibraryView(QStringLiteral("color"), QStringLiteral("red"));
        app_->setLibraryView(QStringLiteral("text"), QStringLiteral("x"));
        spin(150);
        const bool dot = visible(QStringLiteral("libraryFilterDot"));
        if (viewItem) viewItem->setProperty("filterOpen", true);
        spin(150);
        const bool clicked = click(shownItem(QStringLiteral("libraryFilterClear")));
        spin(200);
        const bool cleared = lv("minRating").toInt() == 0 && lv("pick").toString() == QLatin1String("any") &&
                             lv("color").toString() == QLatin1String("any") &&
                             lv("text").toString().isEmpty();
        const bool dotGone = !visible(QStringLiteral("libraryFilterDot"));
        check(QStringLiteral(
                  "U034 the Filter button shows a dot while a filter is set; Clear resets rating, pick, "
                  "colour and text"),
              dot && clicked && cleared && dotGone && shown() == prints,
              QStringLiteral("dot %1, clicked %2, cleared %3, dot gone %4, shown %5 of %6")
                  .arg(dot)
                  .arg(clicked)
                  .arg(cleared)
                  .arg(dotGone)
                  .arg(shown())
                  .arg(prints));
        if (viewItem) viewItem->setProperty("filterOpen", false);
    }

    // ---- A15: thumbnail size — slider and Ctrl/⌘ + wheel change the cells; the size is kept
    {
        app_->setSetting(QStringLiteral("libraryThumbSize"), 120);
        spin(250);
        const double before = gridItem ? gridItem->property("cellWidth").toDouble() : 0;
        QQuickItem* slider = shownItem(QStringLiteral("libraryThumbSize"));
        // a click at 90 % of the track
        const bool clicked = slider && click(slider, QPointF(slider->width() * 0.9, slider->height() / 2));
        spin(250);
        const int afterSlider = app_->settings().value("libraryThumbSize").toInt();
        const double cellAfter = gridItem ? gridItem->property("cellWidth").toDouble() : 0;
        const bool stored = app_->storedSetting(QStringLiteral("libraryThumbSize")).toInt() == afterSlider;
        check(QStringLiteral(
                  "U034 the thumbnail-size slider changes the grid's cells and the size is kept in the "
                  "settings"),
              clicked && afterSlider > 250 && cellAfter > before + 40 && stored,
              QStringLiteral("clicked %1, size 120 → %2, cell %3 → %4 px, stored %5")
                  .arg(clicked)
                  .arg(afterSlider)
                  .arg(before)
                  .arg(cellAfter)
                  .arg(stored));
        snapshot(QStringLiteral("U034-grid-large"));

        app_->setSetting(QStringLiteral("libraryThumbSize"), 176);
        spin(200);
        auto wheel = [&](int dy, Qt::KeyboardModifiers mods) {
            if (!gridItem) return;
            const QPointF local(gridItem->width() / 2, gridItem->height() / 2);
            QWheelEvent w(gridItem->mapToScene(local), gridItem->mapToGlobal(local), QPoint(), QPoint(0, dy),
                          Qt::NoButton, mods, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(window_, &w);
            spin(150);
        };
        wheel(120, Qt::ControlModifier);
        wheel(120, Qt::ControlModifier);
        const int up = app_->settings().value("libraryThumbSize").toInt();
        wheel(-120, Qt::ControlModifier);
        const int down = app_->settings().value("libraryThumbSize").toInt();
        wheel(-120, Qt::NoModifier); // a plain wheel scrolls; the size stays
        const int plain = app_->settings().value("libraryThumbSize").toInt();
        const bool kept = app_->storedSetting(QStringLiteral("libraryThumbSize")).toInt() == plain;
        check(QStringLiteral(
                  "U034 Ctrl/⌘ + wheel over the grid changes the thumbnail size (a plain wheel does not); "
                  "kept"),
              up > 176 && down < up && down > 176 && plain == down && kept,
              QStringLiteral("176 → up %1 → down %2 → plain wheel %3, stored %4")
                  .arg(up)
                  .arg(down)
                  .arg(plain)
                  .arg(kept));
        app_->setSetting(QStringLiteral("libraryThumbSize"), 176);
    }

    // ---- A16: every empty list has a way out that works
    auto emptyReason = [&] {
        QQuickItem* e = shownItem(QStringLiteral("libraryEmpty"));
        return e ? e->property("reason").toString() : QString();
    };
    auto primary = [&] {
        QQuickItem* e = shownItem(QStringLiteral("libraryEmpty"));
        return e ? findItemIf([&](QQuickItem* i) {
            return e->isAncestorOf(i) && i->objectName() == QLatin1String("emptyStatePrimary") &&
                   i->isVisible();
        })
                 : nullptr;
    };
    auto primaryText = [&] {
        QQuickItem* p = primary();
        return p ? p->property("text").toString() : QString();
    };
    {
        // a filter that matches nothing (prints, then scans)
        app_->setLibraryView(QStringLiteral("text"), QStringLiteral("no-such-print-zz"));
        spin(200);
        const QString r1 = emptyReason(), b1 = primaryText();
        snapshot(QStringLiteral("U034-empty-filter"));
        const bool w1 = click(primary()) && (spin(200), shown() == prints) && lv("text").toString().isEmpty();
        app_->setLibraryView(QStringLiteral("show"), QStringLiteral("scans"));
        app_->setLibraryView(QStringLiteral("minRating"), 5);
        spin(200);
        const QString r2 = emptyReason();
        const bool w2 = click(primary()) && (spin(200), shown() == 2) && lv("minRating").toInt() == 0;
        app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
        spin(150);
        check(QStringLiteral(
                  "U034 a filter that hides everything shows \"No prints/scans match the filter\" with "
                  "Clear Filter, which brings the list back"),
              r1 == QLatin1String("filter") && !b1.isEmpty() && w1 && r2 == QLatin1String("filter") && w2,
              QStringLiteral("prints: '%1' button '%2' works %3; scans: '%4' works %5")
                  .arg(r1, b1)
                  .arg(w1)
                  .arg(r2)
                  .arg(w2));

        // a folder without scans; a scan without prints
        app_->setLibraryView(QStringLiteral("folder"), d + QStringLiteral("/nothing"));
        spin(200);
        const QString r3 = emptyReason();
        const bool w3 =
            click(primary()) && (spin(200), lv("folder").toString().isEmpty()) && shown() == prints;
        QString r4 = QStringLiteral("(no blank scan)");
        bool w4 = false;
        if (blankPrints == 0) {
            app_->setLibraryView(QStringLiteral("scanId"), blankId);
            spin(200);
            r4 = emptyReason();
            snapshot(QStringLiteral("U034-empty-scan"));
            w4 = click(primary()) && (spin(200), lv("scanId").toString().isEmpty()) && shown() == prints;
        }
        check(QStringLiteral(
                  "U034 a folder without scans and a scan without prints each say so and offer the way "
                  "back (All Folders, All Prints)"),
              r3 == QLatin1String("folder") && w3 && r4 == QLatin1String("scan") && w4,
              QStringLiteral("folder '%1' works %2; scan '%3' works %4").arg(r3).arg(w3).arg(r4).arg(w4));
    }
    {
        // a library whose scans have no prints: Show Scans; an empty library: Import Scans…
        const QString d2 = QDir(dir_).filePath(QStringLiteral("loupe-noprints"));
        const QString d3 = QDir(dir_).filePath(QStringLiteral("loupe-empty"));
        QDir(d2).removeRecursively();
        QDir(d3).removeRecursively();
        QDir().mkpath(d2);
        QDir().mkpath(d3);
        app_->saveProject();
        app_->newProject();
        app_->newLibrary(d2, QStringLiteral("No prints"));
        app_->importScans({blank});
        app_->waitIdle(300000);
        enterLibrary();
        app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
        spin(200);
        const QString r5 = blankPrints == 0 ? emptyReason() : QStringLiteral("(blank has prints)");
        const bool w5 = blankPrints == 0 && click(primary()) &&
                        (spin(200), lv("show").toString() == QLatin1String("scans")) && shown() == 1;
        app_->saveProject();
        app_->newProject();
        app_->newLibrary(d3, QStringLiteral("Empty"));
        enterLibrary();
        const QString r6 = emptyReason(), b6 = primaryText();
        snapshot(QStringLiteral("U034-empty-library"));
        const bool clicked = click(primary());
        spin(400);
        // the import dialog opened (then closed again without importing)
        QObject* dialog = nullptr;
        for (QObject* o : window_->findChildren<QObject*>())
            if (QString::fromLatin1(o->metaObject()->className()).contains(QLatin1String("FileDialog")) &&
                o->property("visible").toBool())
                dialog = o;
        if (dialog) QMetaObject::invokeMethod(dialog, "reject");
        spin(300);
        const bool dialogClosed = dialog && !dialog->property("visible").toBool();
        // the dialog may have been a window of its own: the main window takes the keys back
        window_->requestActivate();
        spin(200);
        check(QStringLiteral(
                  "U034 an empty library offers Import Scans… (it opens the import dialog); scans without "
                  "prints offer Show Scans"),
              r6 == QLatin1String("library") && !b6.isEmpty() && clicked && dialogClosed &&
                  r5 == QLatin1String("noPrints") && w5,
              QStringLiteral(
                  "empty: '%1' button '%2' dialog opened %3 (closed again %6); no prints: '%4' works %5")
                  .arg(r6, b6)
                  .arg(dialog != nullptr)
                  .arg(r5)
                  .arg(w5)
                  .arg(dialogClosed));
        app_->discardCurrentRecovery();
    }

    // ---- A17–A19: the single view (loupe), opened fresh: the preview is read, "Loading…" until it is
    app_->newProject();
    app_->openLibrary(folder);
    window_->resize(1440, 900);
    enterLibrary();
    app_->setSetting(QStringLiteral("loupeInfo"), 0);
    app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
    spin(200);
    QString first;
    for (int i = 0; i < shown(); ++i)
        if (app_->libraryLoupe(idAt(i)).value("kind").toString() == QLatin1String("print") &&
            app_->libraryLoupe(idAt(i)).value("scanName").toString() != QLatin1String("bed.tif") &&
            first.isEmpty())
            first = idAt(i);
    app_->librarySelect(first);
    if (gridItem) gridItem->forceActiveFocus();
    spin(150);
    const bool readAtStart = app_->libraryLoupe(first).value("preview").toBool();
    press(Qt::Key_E, QStringLiteral("e"));
    QQuickItem* sv = findItem(QStringLiteral("librarySingle"));
    // the badge follows the preview's state; a fast read can finish before the first look
    const bool loadingShown =
        visible(QStringLiteral("loupeLoading")) || app_->libraryLoupe(first).value("preview").toBool();
    app_->waitIdle(300000);
    until([&] { return app_->libraryLoupe(first).value("preview").toBool(); }, 20000);
    spin(500);
    const bool loadingGone = !visible(QStringLiteral("loupeLoading"));
    check(
        QStringLiteral("U034 the single view says \"Loading…\" while the print's preview is read (off the UI "
                       "thread), then shows it"),
        sv && sv->isVisible() && loadingShown && loadingGone &&
            app_->libraryLoupe(first).value("preview").toBool(),
        QStringLiteral("single %1, loading shown (or already read) %2, gone %3, read before entering %4")
            .arg(sv && sv->isVisible())
            .arg(loadingShown)
            .arg(loadingGone)
            .arg(readAtStart));
    if (!sv) {
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
        app_->newProject();
        return;
    }

    // surround: the canvas surround setting (U038c, F17 A19), the same as the edit canvas
    {
        app_->setSetting(QStringLiteral("canvasSurround"), QStringLiteral("black"));
        spin(250);
        const QColor expected(Qt::black);
        const QImage img = window_->grabWindow();
        const QPointF at = sv->mapToScene(QPointF(6, sv->height() - 6));
        const QColor got = img.isNull()
                               ? QColor()
                               : img.pixelColor(QPoint(static_cast<int>(at.x() * img.devicePixelRatio()),
                                                       static_cast<int>(at.y() * img.devicePixelRatio())));
        snapshot(QStringLiteral("U034-single-fit"));
        app_->setSetting(QStringLiteral("canvasSurround"), saved.value("canvasSurround"));
        spin(150);
        check(QStringLiteral(
                  "U034 the single view draws its picture on the image surround (canvasSurround = black)"),
              got.isValid() && std::abs(got.red() - expected.red()) <= 2 &&
                  std::abs(got.green() - expected.green()) <= 2 &&
                  std::abs(got.blue() - expected.blue()) <= 2,
              QStringLiteral("pixel %1, expected %2").arg(got.name(), expected.name()));
    }

    // zoom: Z, a click and Space held toggle Fit ↔ 100 % about the pointer
    QQuickItem* picture = findItem(QStringLiteral("loupePicture"));
    QQuickItem* stage = findItem(QStringLiteral("loupeStage"));
    if (picture && stage) {
        auto zoom = [&] { return sv->property("zoomPercent").toDouble(); };
        const double dpr = window_->effectiveDevicePixelRatio();
        // the picture point (picture px) under a stage point
        auto under = [&](QPointF p) {
            const double s = sv->property("scale").toDouble();
            return QPointF((p.x() - picture->x()) / s, (p.y() - picture->y()) / s);
        };
        // near the middle: at 100 % a point near an edge is clamped (the picture never leaves the frame),
        // which is right but is not what this check is about; the filmstrip under the view made the old 0.2
        // clamp
        const QPointF p(stage->width() / 2 + picture->width() * 0.08,
                        stage->height() / 2 - picture->height() * 0.06);
        hover(stage, p);
        spin(100);
        const double fit = zoom();
        const QPointF q0 = under(p);
        sv->forceActiveFocus();
        press(Qt::Key_Z, QStringLiteral("z"));
        const double zZoom = zoom();
        const QPointF q1 = under(p);
        snapshot(QStringLiteral("U034-single-100"));
        press(Qt::Key_Z, QStringLiteral("z"));
        const double zBack = zoom();
        const bool zAbout = std::hypot(q1.x() - q0.x(), q1.y() - q0.y()) <= 1.5;
        check(QStringLiteral("U034 Z toggles the single view between Fit and 100 % about the pointer"),
              std::abs(fit - 100) > 1 && std::abs(zZoom - 100) < 0.5 && std::abs(zBack - fit) < 0.5 && zAbout,
              QStringLiteral(
                  "fit %1 %, Z %2 %, Z again %3 %; picture point under the pointer %4,%5 → %6,%7 (dpr %8)")
                  .arg(fit, 0, 'f', 1)
                  .arg(zZoom, 0, 'f', 1)
                  .arg(zBack, 0, 'f', 1)
                  .arg(q0.x(), 0, 'f', 1)
                  .arg(q0.y(), 0, 'f', 1)
                  .arg(q1.x(), 0, 'f', 1)
                  .arg(q1.y(), 0, 'f', 1)
                  .arg(dpr));

        const QPointF c(stage->width() / 2 - picture->width() * 0.12,
                        stage->height() / 2 + picture->height() * 0.1);
        const QPointF c0 = under(c);
        click(stage, c);
        spin(150);
        const double cZoom = zoom();
        const QPointF c1 = under(c);
        // at 100 % the part on screen is read at full resolution (when the preview is reduced)
        const int proxyScale = app_->libraryLoupe(first).value("proxyScale").toInt();
        QQuickItem* detail = findItem(QStringLiteral("loupeDetail"));
        const bool detailShown =
            proxyScale <= 1 ||
            until([&] { return detail && detail->isVisible() && detail->property("status").toInt() == 1; },
                  20000);
        const QRectF detailRect = detail ? sceneRect(detail) : QRectF();
        snapshot(QStringLiteral("U034-single-100-detail"));
        click(stage, c);
        spin(150);
        const double cBack = zoom();
        const bool released = !detail || !detail->isVisible();
        check(QStringLiteral(
                  "U034 a click toggles Fit ↔ 100 % about the click; at 100 % the shown part is read at full "
                  "resolution (one patch, given back at Fit)"),
              std::abs(cZoom - 100) < 0.5 && std::abs(cBack - fit) < 0.5 &&
                  std::hypot(c1.x() - c0.x(), c1.y() - c0.y()) <= 1.5 && detailShown && released,
              QStringLiteral(
                  "click %1 % (point %2,%3 → %4,%5), click again %6 %; proxy scale %7, patch %8 at %9, "
                  "released %10")
                  .arg(cZoom, 0, 'f', 1)
                  .arg(c0.x(), 0, 'f', 0)
                  .arg(c0.y(), 0, 'f', 0)
                  .arg(c1.x(), 0, 'f', 0)
                  .arg(c1.y(), 0, 'f', 0)
                  .arg(cBack, 0, 'f', 1)
                  .arg(proxyScale)
                  .arg(detailShown)
                  .arg(r2s(detailRect))
                  .arg(released));

        hover(stage, p);
        QQuickItem* focus = window_->activeFocusItem();
        const QString focusName =
            focus ? (focus->objectName().isEmpty() ? QString::fromLatin1(focus->metaObject()->className())
                                                   : focus->objectName())
                  : QStringLiteral("none");
        key(Qt::Key_Space, Qt::NoModifier, true, QStringLiteral(" "));
        spin(150);
        const double held = zoom();
        const QPointF s1 = under(p);
        key(Qt::Key_Space, Qt::NoModifier, true, QStringLiteral(" ")); // auto-repeat while held is ignored
        spin(50);
        key(Qt::Key_Space, Qt::NoModifier, false, QStringLiteral(" "));
        spin(150);
        const double releasedZoom = zoom();
        check(QStringLiteral(
                  "U034 Space held shows 100 % about the pointer; released, the single view is back at Fit"),
              std::abs(held - 100) < 0.5 && std::abs(releasedZoom - fit) < 0.5 &&
                  std::hypot(s1.x() - q0.x(), s1.y() - q0.y()) <= 1.5,
              QStringLiteral("held %1 %, released %2 % (keys to %3)")
                  .arg(held, 0, 'f', 1)
                  .arg(releasedZoom, 0, 'f', 1)
                  .arg(focusName));
    } else {
        check(QStringLiteral("U034 Z toggles the single view between Fit and 100 % about the pointer"), false,
              QStringLiteral("no loupePicture / loupeStage"));
    }

    // info overlay: I cycles Off → basic → extended → Off (kept); a new print shows it briefly while Off
    {
        sv->forceActiveFocus();
        auto level = [&] { return app_->settings().value("loupeInfo").toInt(); };
        const bool off0 = !visible(QStringLiteral("loupeInfo"));
        press(Qt::Key_I, QStringLiteral("i"));
        const bool basic = level() == 1 && visible(QStringLiteral("loupeInfo")) &&
                           visible(QStringLiteral("loupeInfoBasic")) &&
                           !visible(QStringLiteral("loupeInfoExtended"));
        press(Qt::Key_I, QStringLiteral("i"));
        const bool extended = level() == 2 && visible(QStringLiteral("loupeInfoExtended"));
        QQuickItem* ext = findItem(QStringLiteral("loupeInfoExtended"));
        const QString extText = ext ? ext->property("text").toString() : QString();
        snapshot(QStringLiteral("U034-single-info"));
        press(Qt::Key_I, QStringLiteral("i"));
        const bool off = level() == 0 && !visible(QStringLiteral("loupeInfo"));
        const bool stored = app_->storedSetting(QStringLiteral("loupeInfo")).toInt() == 0;
        check(QStringLiteral(
                  "U034 I cycles the single view's info overlay Off → basic → extended (pixel size, dpi, "
                  "status) → Off; the choice is kept"),
              off0 && basic && extended && off && stored && extText.contains(QChar(0x00D7)) &&
                  extText.contains(QLatin1String("dpi")), // M-T1: "× … dpi" in every language (was "px")
              QStringLiteral("off %1, basic %2, extended %3 ('%4'), off %5, stored %6")
                  .arg(off0)
                  .arg(basic)
                  .arg(extended)
                  .arg(extText)
                  .arg(off)
                  .arg(stored));

        const QString before = app_->currentItemId();
        press(Qt::Key_Right, QString());
        const bool moved = app_->currentItemId() != before;
        const bool brief = visible(QStringLiteral("loupeInfo"));
        spin(1800);
        const bool hidden = !visible(QStringLiteral("loupeInfo"));
        check(QStringLiteral("U034 with the overlay Off a new print shows the basic overlay for 1.5 s"),
              moved && brief && hidden,
              QStringLiteral("moved %1, shown %2, hidden after 1.8 s %3").arg(moved).arg(brief).arg(hidden));
    }

    // edge chevrons: shown while the pointer is over the single view; they step through the list
    {
        QQuickItem* next = findItem(QStringLiteral("loupeNext"));
        QQuickItem* prev = findItem(QStringLiteral("loupePrev"));
        if (stage) hover(stage, QPointF(stage->width() / 2, stage->height() / 2));
        spin(150);
        const bool shownOnHover =
            next && prev && prev->isVisible() && prev->width() >= 40 && prev->height() >= 64;
        const QString before = app_->currentItemId();
        const bool clicked = prev && click(prev);
        spin(200);
        const bool stepped = app_->currentItemId() != before && app_->currentItemId() == first;
        if (QQuickItem* rail = findItem(QStringLiteral("libraryRail")))
            hover(rail, QPointF(20, 200)); // the pointer leaves
        spin(150);
        const bool hiddenAway = prev && !prev->isVisible();
        check(QStringLiteral("U034 the single view's edge chevrons (40 × 64) appear on hover and step to the "
                             "previous / next print"),
              shownOnHover && clicked && stepped && hiddenAway,
              QStringLiteral("shown %1, clicked %2, back to the first %3, hidden when the pointer leaves %4")
                  .arg(shownOnHover)
                  .arg(clicked)
                  .arg(stepped)
                  .arg(hiddenAway));
    }

    app_->setSetting(QStringLiteral("loupeInfo"), 0);
    app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("grid"));
    app_->discardCurrentRecovery();
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    app_->newProject();
}

} // namespace fkapp
