// F01 (U067): JPEG, PNG and Linear DNG scans import like TIFF scans, through every way in (Import Scans, a
// dropped file, Import Folder), and names in Chinese, Japanese, Traditional Chinese and English load without
// errors. The fixture scan is written again as an 8-bit JPEG, a 16-bit PNG and a Linear DNG; detection must
// find the same number of prints in the JPEG and PNG as in the TIFF (the DNG must import with no error). WebP
// and HEIC are covered by the core tests (OpenScan.*).

#include "AppController.hpp"
#include "SelfTest.hpp"
#include "util.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLinearGradient>
#include <QPainter>
#include <QPolygonF>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTransform>
#include <QUrl>

#include <algorithm>
#include <array>
#include <cstdint>
#include <random>
#include <utility>

#include "fk/color.hpp"
#include "fk/geometry.hpp"
#include "fk/image_io.hpp"

namespace fkapp {

namespace {
bool writeAs(const fk::ImageBuffer& src, const fk::ImageInfo& info, const QString& path,
             fk::FileFormat format) {
    fk::ImageBuffer eight; // the picture at the bit depth the format needs
    if (format == fk::FileFormat::jpeg && src.bits() == 16) {
        auto made = fk::ImageBuffer::create(src.width(), src.height(), src.channels(), 8);
        if (!made) return false;
        eight = std::move(*made);
        for (int64_t y = 0; y < src.height(); ++y) {
            const auto* s = reinterpret_cast<const uint16_t*>(src.row(y));
            uint8_t* d = eight.row(y);
            for (int64_t i = 0; i < src.width() * src.channels(); ++i)
                d[i] = static_cast<uint8_t>((s[i] + 128) / 257);
        }
    }
    if (format == fk::FileFormat::dng && src.bits() == 8) { // Linear DNG is written at 16 bits
        auto made = fk::ImageBuffer::create(src.width(), src.height(), src.channels(), 16);
        if (!made) return false;
        eight = std::move(*made);
        for (int64_t y = 0; y < src.height(); ++y) {
            const uint8_t* s = src.row(y);
            auto* d = reinterpret_cast<uint16_t*>(eight.row(y));
            for (int64_t i = 0; i < src.width() * src.channels(); ++i)
                d[i] = static_cast<uint16_t>(s[i] * 257);
        }
    }
    const fk::ImageBuffer& img = eight.width() > 0 ? eight : src;
    fk::WriteOptions o;
    o.format = format;
    o.bits = img.bits();
    o.jpegQuality = 95;
    o.icc = info.icc;
    if (format == fk::FileFormat::dng) { // the app's own Linear DNG: camera space = the scan's linear RGB
        if (img.bits() != 16 || img.channels() != 3) return false;
        fk::Profile prof = fk::Profile::sRGB();
        if (!info.icc.empty())
            if (auto p = fk::Profile::fromIcc(info.icc)) prof = *p;
        std::array<double, 9> m{};
        if (!prof.colorants(m)) return false;
        const auto inv = fk::Mat3{m}.inverse();
        if (!inv) return false;
        o.dngColorMatrix.assign(inv->m.begin(), inv->m.end());
        o.icc.clear();
        o.compression = fk::Compression::none;
    }
    auto sink = fk::createSink(toPath(path), o);
    if (!sink) return false;
    if (!(*sink)->begin(img.size(), img.channels(), img.bits()).ok()) return false;
    if (!(*sink)->writeRows(img.data(), img.height(), img.rowBytes()).ok()) return false;
    return (*sink)->finish().ok();
}
} // namespace

void SelfTest::runScanFormats() {
    const QString base = QDir(dir_).filePath(QStringLiteral("scanformats"));
    QDir(base).removeRecursively();
    QDir().mkpath(base);

    { // #182: a profile whose header opens but whose tables hold nothing: shown, not opened for ever
        fk::ImageInfo damaged;
        auto pixels = fk::readImageFile(toPath(scan_), &damaged);
        damaged.icc = fk::Profile::adobeRGB1998().icc();
        std::fill(damaged.icc.begin() + 240, damaged.icc.end(), uint8_t{0xA5});
        const QString path = QDir(base).filePath(QStringLiteral("damaged profile.jpg"));
        const bool written = pixels && writeAs(*pixels, damaged, path, fk::FileFormat::jpeg);
        app_->newProject();
        app_->importScans({QUrl::fromLocalFile(path)});
        const bool idle = app_->waitIdle(120000);
        const QString project = QDir(base).filePath(QStringLiteral("damaged.fkproj"));
        const bool saved = !app_->project().scans.empty() && app_->saveProjectAs(project);
        app_->newProject();
        app_->openProject(QUrl::fromLocalFile(project)); // opening reads the picture without a detection
        const bool again = app_->waitIdle(120000);
        check(QStringLiteral("#182 a JPEG with a damaged color profile is opened once and shown"),
              written && idle && saved && again && !app_->canvasScan().display.isNull(),
              QStringLiteral("written %1, idle %2, saved %3, idle after opening %4")
                  .arg(written)
                  .arg(idle)
                  .arg(saved)
                  .arg(again));
    }

    QStringList errors;
    auto c = connect(app_, &AppController::notification, this, [&](const QString& text, const QString& kind) {
        if (kind == QStringLiteral("error")) errors << text;
    });

    // the TIFF's print count is the reference
    app_->newProject();
    app_->importScans({QUrl::fromLocalFile(scan_)});
    app_->waitIdle(300000);
    const size_t expected = app_->project().scans.empty() ? 0 : app_->project().scans.front().items.size();

    fk::ImageInfo info;
    auto img = fk::readImageFile(toPath(scan_), &info);
    struct Case {
        QString name;
        fk::FileFormat format;
        int way; // 0 import scans, 1 dropped, 2 import folder
    };
    const Case cases[] = {
        {QStringLiteral("夏の写真 スキャン.jpg"), fk::FileFormat::jpeg, 0},
        {QStringLiteral("中文扫描 01.png"), fk::FileFormat::png, 0},
        {QStringLiteral("繁體中文 掃描.JPEG"), fk::FileFormat::jpeg, 1},
        {QStringLiteral("English scan.png"), fk::FileFormat::png, 2},
        {QStringLiteral("線形スキャン 01.dng"), fk::FileFormat::dng, 0},
    };
    QStringList bad;
    for (const Case& k : cases) {
        const QString folder = QDir(base).filePath(QString::number(k.way) + QStringLiteral("_") +
                                                   QString::number(static_cast<int>(k.format)));
        QDir().mkpath(folder);
        const QString path = QDir(folder).filePath(k.name);
        if (!img || !writeAs(*img, info, path, k.format)) {
            bad << k.name + QStringLiteral(": not written");
            continue;
        }
        app_->newProject();
        app_->waitIdle(300000);
        errors.clear();
        const QUrl url = QUrl::fromLocalFile(path);
        if (k.way == 0)
            app_->importScans({url});
        else if (k.way == 1)
            app_->dropFiles({url});
        else
            app_->importFolder(QUrl::fromLocalFile(folder));
        app_->waitIdle(300000);
        const auto& scans = app_->project().scans;
        const fk::ScanRecord* s = nullptr;
        for (const auto& r : scans)
            if (QFileInfo(toQ(r.path)).fileName() == k.name) s = &r;
        if (!s)
            bad << k.name + QStringLiteral(": not imported");
        else if (k.format != fk::FileFormat::dng && s->items.size() != expected)
            bad << k.name + QStringLiteral(": %1 prints, the TIFF has %2").arg(s->items.size()).arg(expected);
        if (!errors.isEmpty()) bad << k.name + QStringLiteral(": ") + errors.join(QStringLiteral(" | "));
    }
    disconnect(c);
    check(QStringLiteral(
              "F01 U067 JPEG, PNG and Linear DNG scans named in Chinese, Japanese, Traditional "
              "Chinese and English import through Import Scans, a drop and Import Folder, with no error, and "
              "detection finds as many prints as in the TIFF"),
          img && expected > 0 && bad.isEmpty(),
          QStringLiteral("expected %1; %2").arg(expected).arg(bad.join(QStringLiteral("; "))));
}

// Scott 2026-12-25: perspective correction. On a flat scan the one click changes no print; a print whose
// outline is set at an angle is then corrected by it, exports with its card's proportions, and can be
// switched back.
void SelfTest::runPerspective() {
    // #198: prints found with Correct Perspective are found again by Detect Again, which did not look at an
    // angle and offered to remove them
    {
        const QString photo = QDir(dir_).filePath(QStringLiteral("angled.png"));
        QImage img(1600, 1200, QImage::Format_RGB888);
        img.fill(QColor(92, 66, 48));
        QPainter paint(&img);
        paint.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        const QRectF card(0, 0, 88, 107), area(4.5, 6, 79, 79);
        const QPolygonF from(
            QList<QPointF>{card.topLeft(), card.topRight(), card.bottomRight(), card.bottomLeft()});
        const auto put = [&](const QPolygonF& to, const QColor& top, const QColor& bottom) {
            QTransform t;
            if (!QTransform::quadToQuad(from, to, t)) return;
            paint.setTransform(t);
            paint.fillRect(card, QColor(244, 243, 238));
            QLinearGradient g(area.topLeft(), area.bottomRight());
            g.setColorAt(0, top);
            g.setColorAt(1, bottom);
            paint.fillRect(area, g);
            paint.fillRect(QRectF(20, 30, 25, 30), bottom.darker(160));
        };
        put(QPolygonF(QList<QPointF>{{170, 210}, {640, 180}, {700, 820}, {120, 800}}), QColor(40, 90, 150),
            QColor(150, 70, 50));
        put(QPolygonF(QList<QPointF>{{900, 180}, {1370, 215}, {1440, 830}, {850, 840}}), QColor(60, 110, 60),
            QColor(40, 40, 90));
        paint.end();
        img.save(photo);
        app_->newProject();
        app_->importScans({QUrl::fromLocalFile(photo)});
        app_->waitIdle(300000);
        const auto angled = [&] {
            const auto& all = app_->project().scans;
            return all.empty() ? std::ptrdiff_t{0}
                               : std::count_if(all.front().items.begin(), all.front().items.end(),
                                               [](const fk::ItemRecord& it) { return it.perspective; });
        };
        const QString file = app_->currentScanId();
        const auto flat = angled();
        app_->correctPerspective(file);
        app_->waitIdle(300000);
        const auto found = angled();
        app_->detectScan(file, QString(), false);
        app_->waitIdle(300000);
        const auto again = angled();
        const bool asks = !app_->redetectReview().isEmpty();
        check(QStringLiteral("#198 Detect Again finds prints that Correct Perspective had found"),
              flat == 0 && found == 2 && again == 2 && !asks,
              QStringLiteral(
                  "corrected prints: %1 at first, %2 with the button, %3 after Detect Again; asks %4")
                  .arg(flat)
                  .arg(found)
                  .arg(again)
                  .arg(asks));
    }
    app_->newProject();
    app_->importScans({QUrl::fromLocalFile(scan_)});
    app_->waitIdle(300000);
    const auto items = [&]() -> const std::vector<fk::ItemRecord>& {
        static const std::vector<fk::ItemRecord> none;
        return app_->project().scans.empty() ? none : app_->project().scans.front().items;
    };
    const auto settle = [] {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 250)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    };
    const auto corrected = [&] {
        return std::count_if(items().begin(), items().end(),
                             [](const fk::ItemRecord& it) { return it.perspective; });
    };
    if (items().empty()) {
        check(QStringLiteral("PERSP the fixture scan has prints"), false);
        return;
    }
    const size_t count = items().size();
    const QString scanId = toQ(app_->project().scans.front().scanId);
    app_->correctPerspective(scanId);
    app_->waitIdle(300000);
    check(QStringLiteral("PERSP Correct Perspective on a flat scan keeps its prints and corrects none"),
          items().size() == count && corrected() == 0,
          QStringLiteral("%1 -> %2 prints, %3 corrected").arg(count).arg(items().size()).arg(corrected()));

    // #176: the correction of the whole file is an undo step of its own from the moment it is asked for
    {
        const QString id = toQ(items().front().itemId);
        app_->selectItem(id);
        const int upright = items().front().upright;
        app_->rotateUpright(id, 1);
        const int turned = items().front().upright;
        app_->correctPerspective(scanId);
        app_->undo(); // while it runs
        app_->waitIdle(300000);
        const bool kept = items().front().upright == turned && corrected() == 0;
        app_->correctPerspective(scanId); // changes nothing: no step
        app_->waitIdle(300000);
        app_->undo(); // meant for the run that has just ended: the step before stays
        const bool late = items().front().upright == turned;
        app_->undo();
        const bool noStep = items().front().upright == upright;
        const fk::Quad was = items().front().outer.quad;
        app_->setOuterNumeric(id, 0, was.p[0].x + 0.06 * fk::norm(was.p[1] - was.p[0]), was.p[0].y);
        const fk::Quad edited = items().front().outer.quad;
        app_->correctPerspective(scanId);
        app_->waitIdle(300000);
        const auto done = corrected();
        app_->undo();
        const bool back = corrected() == 0 && items().front().outer.quad.p[0].x == edited.p[0].x;
        app_->redo();
        const auto again = corrected();
        app_->undo();
        app_->undo();
        check(QStringLiteral("#176 Correct Perspective is one undo step, also while it runs"),
              kept && late && noStep && done == 1 && back && again == 1 && corrected() == 0,
              QStringLiteral(
                  "earlier step kept %1, also just after the run %2, no empty step %3, corrected %4, "
                  "undone %5, redone %6")
                  .arg(kept)
                  .arg(late)
                  .arg(noStep)
                  .arg(done)
                  .arg(back)
                  .arg(again));
    }

    // #148: an action on several prints is one undo step
    const auto excluded = [&] {
        return std::count_if(items().begin(), items().end(),
                             [](const fk::ItemRecord& it) { return it.excluded; });
    };
    app_->selectAllItems();
    const auto selected = static_cast<std::ptrdiff_t>(app_->selectedItemIds().size());
    app_->toggleExcludedSelection();
    const auto all = excluded();
    app_->undo();
    const auto undone = excluded();
    app_->redo();
    const auto redone = excluded();
    app_->undo();
    check(QStringLiteral("#148 Exclude on all selected prints is one step for Undo and Redo"),
          selected > 1 && all == selected && undone == 0 && redone == selected && excluded() == 0,
          QStringLiteral("%1 selected, %2 excluded, %3 after Undo, %4 after Redo")
              .arg(selected)
              .arg(all)
              .arg(undone)
              .arg(redone));

    const QString id = toQ(items().front().itemId);
    app_->selectItem(id);
    const fk::Quad q = items().front().outer.quad;
    const double in = 0.06 * fk::norm(q.p[1] - q.p[0]);
    app_->setOuterNumeric(id, 0, q.p[0].x + in, q.p[0].y);
    app_->setOuterNumeric(id, 1, q.p[1].x - in, q.p[1].y);
    app_->setSetting(QStringLiteral("rightTab"), 0);
    settle();
    QQuickItem* box = findItem(QStringLiteral("perspectiveCheck"));
    const QVariantMap before = app_->currentItem();
    const bool shown = box && box->isVisible() && !box->property("checked").toBool();
    app_->setPerspective(id, true);
    settle();
    const QVariantMap after = app_->currentItem();
    check(QStringLiteral(
              "PERSP a print with an outline at an angle offers the correction; it changes the export"),
          shown && box->property("checked").toBool() && corrected() == 1 &&
              before.value(QStringLiteral("exportPlan")) != after.value(QStringLiteral("exportPlan")),
          QStringLiteral("angle %1°").arg(after.value(QStringLiteral("perspectiveDeg")).toDouble()));
    app_->undo();
    check(QStringLiteral("PERSP switching the correction is one undo step"),
          corrected() == 0 && items().front().outerSource == fk::BoundarySource::manual);
    app_->newProject();
    app_->waitIdle(300000);
}

// RFC-0019: where a file comes from; what that changes, and that a scan stays as it was
void SelfTest::runCaptureSource() {
    app_->newProject();
    app_->importScans({QUrl::fromLocalFile(scan_)});
    app_->waitIdle(300000);
    if (app_->project().scans.empty() || app_->project().scans.front().items.empty()) {
        check(QStringLiteral("SOURCE the fixture scan has prints"), false);
        return;
    }
    const auto scan = [&]() -> const fk::ScanRecord& { return app_->project().scans.front(); };
    const QStringList ids{toQ(scan().scanId)};
    const auto settle = [&] {
        app_->waitIdle(300000);
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 250)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        app_->waitIdle(300000);
    };
    const auto boundaries = [&] {
        std::vector<fk::Shape> out;
        for (const auto& it : scan().items) {
            out.push_back(it.outer);
            out.push_back(it.inner);
        }
        return out;
    };
    const auto shown = [&](const char* name) {
        QQuickItem* panel = findItem(QStringLiteral("editSource")); // the library has the same controls
        const auto* i = panel ? panel->findChild<QQuickItem*>(QString::fromLatin1(name)) : nullptr;
        return i && i->isVisible();
    };
    const auto reasons = [&] {
        return app_->currentItem().value(QStringLiteral("notExactReason")).toString();
    };
    const QString glare = QStringLiteral("glare reduced");
    app_->selectItem(toQ(scan().items.front().itemId));
    settle();
    const auto before = boundaries();
    check(QStringLiteral("SOURCE a new file has none set and offers no switches"),
          scan().captureSource.empty() && !shown("phonePerspective") && !shown("reduceGlare"));

    app_->setCaptureSource(ids, QStringLiteral("scan"));
    settle();
    check(QStringLiteral("SOURCE a scan keeps its boundaries and has no switches"),
          scan().captureSource == "scan" && boundaries() == before && !shown("reduceGlare"));

    app_->setCaptureSource(ids, QStringLiteral("copy"));
    app_->setReduceGlare(ids, true);
    settle();
    const bool copyShows = shown("reduceGlare") && !shown("phonePerspective");
    check(QStringLiteral("SOURCE a copy shot keeps its boundaries; Reduce glare changes the export"),
          copyShows && boundaries() == before && reasons().contains(glare), reasons());

    // reflections marked by hand: a drag adds one, a click on it removes it, both can be undone
    QQuickItem* canvas = findItem(QStringLiteral("scanCanvas"));
    const auto press = [&](QPointF from, QPointF to) {
        mouse(canvas, from, QEvent::MouseButtonPress);
        mouse(canvas, (from + to) / 2, QEvent::MouseMove);
        mouse(canvas, to, QEvent::MouseMove);
        mouse(canvas, to, QEvent::MouseButtonRelease);
        settle();
    };
    const auto middleOf = [&] {
        const fk::RectD b = fk::boundsOf(scan().items.front().inner);
        QPointF at;
        QMetaObject::invokeMethod(canvas, "mapFromScan", Q_RETURN_ARG(QPointF, at),
                                  Q_ARG(double, (b.x0 + b.x1) / 2), Q_ARG(double, (b.y0 + b.y1) / 2));
        return at;
    };
    const bool offered = shown("markGlareButton") && !shown("clearGlareMarksButton");
    canvas->setProperty("tool", QStringLiteral("glare"));
    settle();
    const QPointF mid = middleOf();
    press(mid - QPointF(30, 20), mid + QPointF(30, 20));
    const auto marks = [&] { return scan().glareMarks.places.size(); };
    const bool drawn =
        marks() == 1 && std::abs(scan().glareMarks.places[0].rx / scan().glareMarks.places[0].ry - 1.5) < 0.1;
    snapshot(QStringLiteral("SOURCE-marks"));
    const bool clearable = shown("clearGlareMarksButton");
    press(mid, mid);
    const bool removed = marks() == 0;
    app_->undo();
    const bool back = marks() == 1;
    app_->undo();
    const bool none = marks() == 0;
    app_->redo();
    settle();
    // the strength of the marks: one step per key press, undone like the marks
    const auto strength = [&] { return scan().glareMarks.strength; };
    const bool sliderShown = shown("glareStrength");
    if (QQuickItem* slider =
            findItem(QStringLiteral("editSource"))->findChild<QQuickItem*>("glareStrength")) {
        slider->forceActiveFocus();
        key(Qt::Key_Left, Qt::NoModifier, true, QString());
        key(Qt::Key_Left, Qt::NoModifier, false, QString());
    }
    settle();
    const double weaker = strength();
    double end = 0;
    bool keys = false;    // #172: after a click the keys belong to the slider
    bool follows = false; // the slider shows the strength again that Undo brought back
    if (QQuickItem* slider =
            findItem(QStringLiteral("editSource"))->findChild<QQuickItem*>("glareStrength")) {
        slider->forceActiveFocus();
        key(Qt::Key_End, Qt::NoModifier, true, QString());
        key(Qt::Key_End, Qt::NoModifier, false, QString());
        settle();
        end = strength();
        slider->setFocus(false);
        mouse(slider, {slider->width() / 2, slider->height() / 2}, QEvent::MouseButtonPress);
        mouse(slider, {slider->width() / 2, slider->height() / 2}, QEvent::MouseButtonRelease);
        settle();
        keys = slider->hasActiveFocus();
        while (strength() != end)
            app_->undo();
        app_->undo();
        settle();
        follows = std::abs(slider->property("value").toDouble() - 95) < 1e-9;
    }
    snapshot(QStringLiteral("SOURCE-strength"));
    app_->undo();
    settle();
    check(QStringLiteral("SOURCE the strength at marked places is set with the slider and undone"),
          sliderShown && std::abs(weaker - 0.95) < 1e-9 && end == 1 && follows && keys && strength() == 1 &&
              marks() == 1,
          QStringLiteral("shown %1, %2 after a step, %3 after End, %4 undone")
              .arg(sliderShown)
              .arg(weaker)
              .arg(end)
              .arg(strength()));
    app_->clearGlareMarks(ids.front());
    check(QStringLiteral("SOURCE reflections can be marked by dragging, removed by a click, and undone"),
          offered && drawn && clearable && removed && back && none && marks() == 0 && boundaries() == before,
          QStringLiteral("%1%2%3%4%5%6")
              .arg(offered)
              .arg(drawn)
              .arg(clearable)
              .arg(removed)
              .arg(back)
              .arg(none));

    // #157: a mark that finds nothing (here: all over the picture) is told after the export
    {
        const QVariant folder = app_->settings().value("exportFolder");
        app_->setSetting(QStringLiteral("exportFolder"), QDir(dir_).filePath(QStringLiteral("glare-export")));
        QStringList told;
        const auto nc = connect(app_, &AppController::notification, this,
                                [&](const QString& text, const QString&) { told << text; });
        const fk::ItemRecord first = scan().items.front();
        const fk::RectD b = fk::boundsOf(first.inner);
        app_->addGlareMark(toStd(ids.front()),
                           {{(b.x0 + b.x1) / 2, (b.y0 + b.y1) / 2}, b.x1 - b.x0, b.y1 - b.y0, 0});
        app_->exportImageAreas({toQ(first.itemId)}, true);
        settle();
        disconnect(nc);
        app_->clearGlareMarks(ids.front());
        app_->setSetting(QStringLiteral("exportFolder"), folder);
        check(QStringLiteral("SOURCE an export says when a marked place has no reflection"),
              told.filter(QStringLiteral("marked places")).size() == 1 &&
                  told.join(QLatin1Char(' ')).contains(toQ(first.label)),
              told.join(QStringLiteral(" | ")));
    }

    app_->setCaptureSource(ids, QStringLiteral("scan"));
    settle();
    check(QStringLiteral("SOURCE marking ends when the file has no Reduce glare any more"),
          canvas->property("tool").toString() == QLatin1String("select"));
    check(QStringLiteral("SOURCE back to a scan: the export takes the file's pixels again"),
          !reasons().contains(glare), reasons());

    app_->setCaptureSource(ids, QStringLiteral("phone"));
    settle();
    snapshot(QStringLiteral("SOURCE-phone"));
    const bool phoneShows = shown("reduceGlare") && shown("phonePerspective");
    check(QStringLiteral("SOURCE a phone photo is detected at any angle and has both switches"),
          phoneShows && scan().items.size() * 2 == before.size() && reasons().contains(glare),
          QStringLiteral("%1 prints; %2").arg(scan().items.size()).arg(reasons()));

    // one print seen at an angle: the photo's switch turns its correction off and on, one undo step each
    const QString id = toQ(scan().items.front().itemId);
    const fk::Quad q = scan().items.front().outer.quad;
    const double in = 0.06 * fk::norm(q.p[1] - q.p[0]);
    app_->setOuterNumeric(id, 0, q.p[0].x + in, q.p[0].y);
    app_->setOuterNumeric(id, 1, q.p[1].x - in, q.p[1].y);
    app_->setPhonePerspective(ids, false);
    const bool off = !scan().items.front().perspective;
    app_->setPhonePerspective(ids, true);
    const bool on = scan().items.front().perspective;
    app_->selectItem(id);
    settle();
    snapshot(QStringLiteral("SOURCE-straightened"));
    const QImage straight = app_->thumbnail(QStringLiteral("straight/") + id);
    const double sides = straight.isNull() ? 0 : static_cast<double>(straight.width()) / straight.height();
    const double expected = fk::itemPerspectiveAspect(scan(), scan().items.front()).value_or(-1);
    QQuickItem* preview = findItem(QStringLiteral("straightenedPreview"));
    check(QStringLiteral("#153 a corrected print is shown straightened, at its export's proportions"),
          std::abs(sides - expected) < 0.01 && preview && preview->isVisible(),
          QStringLiteral("%1 x %2").arg(straight.width()).arg(straight.height()));
    const QVariant tab = app_->settings().value(QStringLiteral("rightTab"));
    app_->setSetting(QStringLiteral("rightTab"), 1);
    settle();
    const QQuickItem* tabs = findItem(QStringLiteral("rightTabPages"));
    const QQuickItem* page = tabs && tabs->childItems().size() > 1 ? tabs->childItems().at(1) : nullptr;
    check(QStringLiteral("#173 the rows of the Export tab are not pulled apart by a taller tab"),
          page && page->isVisible() && page->height() > 0 && page->height() <= page->implicitHeight() + 1,
          page ? QStringLiteral("height %1, needed %2").arg(page->height()).arg(page->implicitHeight())
               : QStringLiteral("no tab"));
    app_->setSetting(QStringLiteral("rightTab"), tab);
    const QString plan = app_->currentItem()
                             .value(QStringLiteral("exportPlan"))
                             .toMap()
                             .value(QStringLiteral("geometry"))
                             .toString();
    check(QStringLiteral("#174 the export of a corrected print has one name for the correction"),
          plan.contains(QStringLiteral("perspective corrected")) &&
              reasons().contains(QStringLiteral("perspective corrected")) &&
              !reasons().contains(QStringLiteral("straightened")),
          plan + QStringLiteral(" | ") + reasons());
    app_->undo();
    check(
        QStringLiteral("SOURCE the perspective switch of a phone photo acts on its prints and can be undone"),
        off && on && !scan().items.front().perspective && !scan().correctPerspective);

    // #147: the same scan, cut off between the outline and the picture of its leftmost print: the outline
    // the film type gives such a card can be edited with the Outer tool only
    const auto leftOf = [](const fk::ItemRecord& it) { return fk::boundingRect(it.outer).x; };
    const auto leftmost =
        std::min_element(scan().items.begin(), scan().items.end(),
                         [&](const auto& l, const auto& r) { return leftOf(l) < leftOf(r); });
    // a tilted card: between its whole left side and the picture, so that the cut runs through the border
    // only
    std::array<double, 4> xs{};
    for (size_t i = 0; i < xs.size(); ++i)
        xs[i] = leftmost->outer.quad.p[i].x;
    std::sort(xs.begin(), xs.end());
    const double picture = fk::boundsOf(leftmost->inner).x0;
    const auto cut = static_cast<int64_t>((xs[1] < picture ? xs[1] + picture : xs[0] + picture) / 2);
    fk::ImageInfo info;
    const auto whole = fk::readImageFile(toPath(scan_), &info);
    const QString path = QDir(dir_).filePath(QStringLiteral("cut-off.png"));
    bool written = false;
    if (whole && cut > 0) {
        auto part =
            fk::ImageBuffer::create(whole->width() - cut, whole->height(), whole->channels(), whole->bits());
        if (part) {
            const size_t skip = whole->rowBytes() - part->rowBytes();
            for (int64_t y = 0; y < part->height(); ++y)
                std::copy_n(whole->row(y) + skip, part->rowBytes(), part->row(y));
            written = writeAs(*part, info, path, fk::FileFormat::png);
        }
    }
    app_->newProject();
    app_->waitIdle(300000);
    if (written) app_->importScans({QUrl::fromLocalFile(path)});
    app_->waitIdle(300000);
    // a print that the new detection does not find: gone without a question while nobody touched it
    const auto misplace = [&](int rating) {
        auto& it = const_cast<fk::ItemRecord&>(scan().items.front()); // as a wrong detection would leave it
        it.outer = fk::Shape::fromQuad(fk::rectQuad(1, 1, 21, 21));
        it.inner = fk::Shape::fromQuad(fk::rectQuad(4, 4, 18, 18));
        it.library.rating = rating;
        return it.itemId;
    };
    if (!app_->project().scans.empty() && !scan().items.empty()) {
        const QStringList file{toQ(scan().scanId)};
        const std::string wrong = misplace(0);
        const auto still = [&] {
            return std::any_of(scan().items.begin(), scan().items.end(),
                               [&](const fk::ItemRecord& it) { return it.itemId == wrong; });
        };
        const auto kept = boundaries();
        app_->setCaptureSource(file, QStringLiteral("phone"));
        settle();
        const auto found = boundaries();
        const_cast<fk::ItemRecord&>(scan().items.front()).library.rating = 2;
        QStringList told;
        const auto listen = connect(app_, &AppController::notification, this,
                                    [&](const QString& text, const QString&) { told << text; });
        app_->undo();
        disconnect(listen);
        settle();
        const bool back = scan().captureSource.empty() && boundaries() == kept && still();
        app_->redo();
        settle();
        const bool again = scan().captureSource == "phone" && boundaries() == found && !still();
        app_->undo();
        app_->redo(); // and before anything else could run
        app_->undo();
        app_->setCaptureSource(file, QStringLiteral("phone"));
        app_->undo(); // while the new detection waits
        settle();
        check(QStringLiteral("#171 one Undo takes a new photo source back with the prints it replaced"),
              back && again && scan().captureSource.empty() && boundaries() == kept && still() &&
                  told.filter(QStringLiteral("went away")).size() == 1,
              QStringLiteral("back %1, again %2, source '%3', %4 prints")
                  .arg(back)
                  .arg(again)
                  .arg(toQ(scan().captureSource))
                  .arg(scan().items.size()));
        app_->setCaptureSource(file, QStringLiteral("phone"));
        settle();
        const bool replaced = app_->redetectReview().isEmpty() && !still() && !scan().items.empty();
        misplace(3);
        app_->setCaptureSource(file, QString());
        settle();
        const bool asked = !app_->redetectReview().isEmpty();
        app_->resolveRedetection(file.front(), QStringLiteral("cancel"));
        const bool kept2 = asked && scan().captureSource == "phone";
        app_->setCaptureSource(file, QString());
        settle();
        app_->resolveRedetection(file.front(), QStringLiteral("remove"));
        app_->setCaptureSource(file, QStringLiteral("phone"));
        settle();
        check(QStringLiteral(
                  "SOURCE choosing the source replaces untouched prints, and asks about a rated one"),
              replaced && asked && kept2,
              QStringLiteral("replaced %1, asked %2, Cancel keeps the old source %3, %4 prints")
                  .arg(replaced)
                  .arg(asked)
                  .arg(kept2)
                  .arg(scan().items.size()));
    }
    QString cutOff;
    if (!app_->project().scans.empty())
        for (const auto& it : scan().items)
            if (fk::outlineEstimated(it)) cutOff = toQ(it.itemId);
    QStringList found; // for the report
    if (!app_->project().scans.empty())
        for (const auto& it : scan().items)
            found << toQ(it.filmType) + QLatin1Char(' ') + toQ(it.reasons.empty() ? "" : it.reasons.front());
    app_->selectItem(cutOff);
    app_->setSetting(QStringLiteral("rightTab"), 0);
    settle();
    QQuickItem* corner = findItem(QStringLiteral("cornerRow0"));
    const bool hidden = corner && !corner->isVisible();
    if (auto* canvas = findItem(QStringLiteral("scanCanvas"))) {
        canvas->setProperty("tool", QStringLiteral("outer"));
        settle();
        corner = findItem(QStringLiteral("cornerRow0"));
        const bool editable = corner && corner->isVisible();
        canvas->setProperty("tool", QStringLiteral("select"));
        check(QStringLiteral("#147 the outer corners of a card that runs out of the photo are offered with "
                             "the Outer tool only"),
              !cutOff.isEmpty() && hidden && editable,
              QStringLiteral("cut-off print '%1', hidden %2, with the tool %3; cut at %4, found %5")
                  .arg(cutOff)
                  .arg(hidden)
                  .arg(editable)
                  .arg(cut)
                  .arg(found.join(QStringLiteral(", "))));
    }
    // #175: a scan with a profile that PNG cannot carry
    {
        fk::ImageInfo damaged = info;
        if (damaged.icc.size() < 200) damaged.icc.assign(200, uint8_t{7});
        damaged.icc[0] = damaged.icc[1] = 0xff; // longer than the file says
        const QString bad = QDir(dir_).filePath(QStringLiteral("bad-profile.tif"));
        app_->newProject();
        app_->waitIdle(300000);
        const bool made = whole && writeAs(*whole, damaged, bad, fk::FileFormat::tiff);
        if (made) app_->importScans({QUrl::fromLocalFile(bad)});
        app_->waitIdle(300000);
        const QVariant format = app_->settings().value(QStringLiteral("exportFormat"));
        const auto planned = [&] { return app_->currentItem().value(QStringLiteral("exportPlan")).toMap(); };
        app_->setSetting(QStringLiteral("exportFormat"), QStringLiteral("png"));
        const QVariantMap png = planned();
        app_->setSetting(QStringLiteral("exportFormat"), QStringLiteral("tif"));
        const QVariantMap tif = planned();
        app_->setSetting(QStringLiteral("exportFormat"), format);
        const QString said = QStringLiteral("profile is damaged");
        const auto notes = [](const QVariantMap& p) {
            return p.value(QStringLiteral("notes")).toStringList().join(QLatin1Char(';'));
        };
        check(QStringLiteral("#175 the plan of a PNG export says when the scan's profile is left out"),
              made && notes(png).contains(said) && png.value(QStringLiteral("icc")).toString().isEmpty() &&
                  !notes(tif).contains(said),
              QStringLiteral("made %1; PNG: %2; TIFF: %3").arg(made).arg(notes(png), notes(tif)));
    }
    // #184, #185: two scans selected; the question of Detect Again, keys behind it, and one step for Undo
    {
        const QString second = QDir(dir_).filePath(QStringLiteral("second scan.tif"));
        QFile::remove(second);
        app_->newProject();
        app_->waitIdle(300000);
        const bool copied = QFile::copy(scan_, second);
        app_->importScans({QUrl::fromLocalFile(scan_), QUrl::fromLocalFile(second)});
        settle();
        app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
        app_->selectAllItems();
        settle();
        const bool two = copied && app_->project().scans.size() == 2 && app_->selectedScanIds().size() == 2;
        QObject* ask = window_->findChild<QObject*>(QStringLiteral("redetectConfirm"));
        auto* commands = window_->property("commands").value<QObject*>();
        const auto open = [&] { return ask && ask->property("visible").toBool(); };
        const auto places = [&] {
            std::vector<fk::Shape> q;
            for (const auto& sc : app_->project().scans)
                for (const auto& it : sc.items)
                    q.push_back(it.outer);
            return q;
        };
        const auto detected = places();
        const auto excluded = [&] {
            int n = 0;
            for (const auto& sc : app_->project().scans)
                n += static_cast<int>(std::count_if(sc.items.begin(), sc.items.end(),
                                                    [](const fk::ItemRecord& it) { return it.excluded; }));
            return n;
        };
        app_->toggleExcludedSelection();
        settle();
        const int before = excluded();
        const bool canUndo = app_->canUndo();
        if (two && commands)
            QMetaObject::invokeMethod(commands, "detectChosen", Q_ARG(QVariant, QVariant(QString())));
        settle();
        const bool asked = open();
        const QString message = ask ? ask->property("message").toString() : QString();
        const QString workspace = app_->settings().value(QStringLiteral("workspace")).toString();
        for (const int k : {Qt::Key_Z, Qt::Key_Y, Qt::Key_A}) {
            key(k, Qt::ControlModifier, true);
            key(k, Qt::ControlModifier, false);
        }
        for (const int k : {Qt::Key_G, Qt::Key_X}) {
            key(k, Qt::NoModifier, true, QString(QChar(k)).toLower());
            key(k, Qt::NoModifier, false);
        }
        settle();
        const bool nothing = open() && before > 0 && canUndo && excluded() == before &&
                             app_->settings().value(QStringLiteral("workspace")).toString() == workspace;
        if (ask) QMetaObject::invokeMethod(ask, "close");
        settle();
        bool works =
            true; // with the question gone the same key acts (the Mac's menu is not reached by key())
        if (app_->platform() != QLatin1String("macos")) {
            key(Qt::Key_Z, Qt::ControlModifier, true);
            key(Qt::Key_Z, Qt::ControlModifier, false);
            settle();
            works = excluded() == 0;
            app_->redo();
            settle();
        }
        check(QStringLiteral("#184 no key changes the project behind an open question"),
              two && asked && nothing && works,
              QStringLiteral("two scans %1, asked %2, unchanged %3, the key works afterwards %4")
                  .arg(two)
                  .arg(asked)
                  .arg(nothing)
                  .arg(works));
        // both scans are detected again, and one Undo takes both back
        for (const auto& sc : app_->project().scans)
            for (const auto& it : sc.items)
                const_cast<fk::ItemRecord&>(it).outer =
                    fk::Shape::fromQuad(fk::rectQuad(30, 30, 200, 240)); // not where a print is
        const auto moved = places();
        int started = 0;
        app_->detectScans(app_->selectedScanIds());
        settle();
        while (!app_->redetectReview().isEmpty() && started++ < 4) {
            app_->resolveRedetection(app_->redetectReview().value(QStringLiteral("scanId")).toString(),
                                     QStringLiteral("remove"));
            settle();
        }
        const auto after = places();
        app_->undo();
        settle();
        const auto back = places();
        check(QStringLiteral("#185 Detect Again takes all selected scans, as one undo step"),
              message.contains(QLatin1Char('2')) && after.size() == detected.size() && !(after == moved) &&
                  back == moved,
              QStringLiteral("'%1'; %2 prints, %3 after it, %4 after one Undo, back %5")
                  .arg(message)
                  .arg(detected.size())
                  .arg(after.size())
                  .arg(back.size())
                  .arg(back == moved));
    }
    app_->newProject();
    app_->waitIdle(300000);
}

// Which prints and scans a command takes when several are selected or some are hidden, and what is left when
// a scan goes while something still runs for it
void SelfTest::runChosenPrints() {
    const auto spin = [](int ms) {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    };
    const auto settle = [&] {
        app_->waitIdle(300000);
        spin(150);
    };
    const QString base = QDir(dir_).filePath(QStringLiteral("chosen"));
    QDir(base).removeRecursively();
    QDir().mkpath(base);
    const QString second = QDir(base).filePath(QStringLiteral("second.tif"));
    const QVariant workspace = app_->settings().value(QStringLiteral("workspace"));
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("edit"));
    app_->newProject();
    app_->waitIdle(300000);
    const bool copied = QFile::copy(scan_, second);
    const auto scans = [&]() -> const std::vector<fk::ScanRecord>& { return app_->project().scans; };
    const auto state = [&] { return app_->canvasScan().state; };

    // a scan is removed while its first detection runs, and put back at once and after a while
    QStringList seen;
    bool back = true;
    for (const int wait : {0, 1500}) {
        app_->newProject();
        app_->waitIdle(300000);
        app_->importScans({QUrl::fromLocalFile(scan_)});
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 60000 && (scans().empty() || state() != QLatin1String("detecting")))
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        const QString was = state();
        const bool removed = !scans().empty() && app_->removeScan(toQ(scans().front().scanId));
        spin(wait);
        app_->undoRemoveScan();
        settle();
        const size_t prints = scans().empty() ? 0 : scans().front().items.size();
        seen
            << QStringLiteral("after %1 ms: '%2' -> '%3', %4 prints").arg(wait).arg(was, state()).arg(prints);
        back = back && removed && was == QLatin1String("detecting") && state() == QLatin1String("ready") &&
               prints > 0;
    }
    check(QStringLiteral("CHOSEN a scan removed while it is detected comes back and is detected"), back,
          seen.join(QStringLiteral("; ")));

    app_->importScans({QUrl::fromLocalFile(second)});
    settle();
    if (!copied || scans().size() != 2 || scans()[0].items.size() < 2 || scans()[1].items.empty()) {
        check(QStringLiteral("CHOSEN two scans with prints"), false);
        return;
    }
    const QString one = toQ(scans()[0].scanId), two = toQ(scans()[1].scanId);
    const QString a = toQ(scans()[0].items[0].itemId), b = toQ(scans()[0].items[1].itemId),
                  c = toQ(scans()[1].items[0].itemId);

    // taking a print out of the selection leaves a selected one current
    app_->selectItem(a);
    app_->selectItem(b, false, true);
    app_->selectItem(c, false, true);
    app_->selectItem(c, false, true); // out again
    const QString current = app_->currentItemId();
    const QStringList chosen = app_->selectedItemIds(), files = app_->selectedScanIds();
    check(QStringLiteral("CHOSEN a print taken out of the selection is not the current one any more"),
          chosen == QStringList{a, b} && chosen.contains(current) && files == QStringList{one},
          QStringLiteral("%1 selected, current among them %2, files %3")
              .arg(chosen.size())
              .arg(chosen.contains(current))
              .arg(files.size()));

    // a mixed selection ends in one state, and one Undo takes it back
    const auto excluded = [&](const QString& id) { return app_->item(toStd(id))->excluded; };
    app_->selectItem(a);
    app_->setExcluded(a, true);
    app_->selectItem(b, false, true);
    app_->toggleExcludedSelection();
    const bool both = excluded(a) && excluded(b);
    app_->undo();
    const bool mixed = excluded(a) && !excluded(b);
    app_->selectItem(a); // Undo is about the current print
    app_->undo();
    check(QStringLiteral("CHOSEN Exclude on a mixed selection excludes all of it, as one step"),
          both && mixed && !excluded(a), QStringLiteral("both %1, back %2").arg(both).arg(mixed));

    // the mask of one print for others: one step
    const auto mask = [&](const QString& id) { return app_->item(toStd(id))->composite.mask; };
    app_->selectItem(a);
    const auto maskB = mask(b), maskC = mask(c), maskA = mask(a);
    app_->setItemMaskWidth(a, 7.0);
    const auto wide = mask(a);
    const int n = app_->applyMaskToItems(a, {a, b, c});
    const bool applied = !(wide == maskA) && mask(b) == wide && mask(c) == wide;
    app_->undo();
    const bool taken = mask(b) == maskB && mask(c) == maskC && mask(a) == wide;
    app_->undo();
    check(QStringLiteral("CHOSEN a mask applied to other prints is one undo step"),
          n == 2 && applied && taken && mask(a) == maskA,
          QStringLiteral("%1 changed, applied %2, taken back %3").arg(n).arg(applied).arg(taken));

    // the filmstrip's menu is for the selection when it opens on one of its prints
    app_->selectItem(a);
    app_->selectItem(b, false, true);
    settle();
    QQuickItem* strip = findItem(QStringLiteral("filmstripList"));
    QQuickItem* cell = nullptr;
    if (strip)
        QMetaObject::invokeMethod(strip, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, cell), Q_ARG(int, 0));
    if (cell) rightClick(cell, QPointF(cell->width() / 2, cell->height() / 2));
    spin(200);
    const bool stays = app_->selectedItemIds() == QStringList{a, b};
    key(Qt::Key_Escape, Qt::NoModifier, true);
    key(Qt::Key_Escape, Qt::NoModifier, false);
    spin(200);
    check(QStringLiteral("CHOSEN a right click on a selected print keeps the selection"), cell && stays);

    // #186: the button is there again after its run was cancelled
    app_->setSetting(QStringLiteral("showLeftRail"), true);
    app_->selectScan(one);
    settle();
    QQuickItem* button = findItem(QStringLiteral("correctPerspectiveButton"));
    const bool before = button && button->isEnabled();
    app_->correctPerspective(one);
    spin(30);
    const bool during = button && button->isEnabled();
    app_->jobRunner()->cancelAll();
    settle();
    check(QStringLiteral("#186 Correct Perspective can be asked for again after a cancelled run"),
          before && !during && button->isEnabled(),
          QStringLiteral("before %1, during %2").arg(before).arg(during));

    // #176: Undo during a detection stops it, and a key press that arrives twice does no more than that
    app_->selectItem(a);
    app_->setExcluded(a, true);
    app_->detectScan(one, QString(), true);
    spin(30);
    const bool ran = state() == QLatin1String("detecting");
    app_->undo();
    const bool ended = state() == QLatin1String("ready");
    app_->undo();
    const bool kept = excluded(a);
    spin(700);
    app_->undo();
    check(QStringLiteral("#176 Undo that stops a detection does not take back the step before as well"),
          ran && ended && kept && !excluded(a),
          QStringLiteral("ran %1, ended %2, step kept %3").arg(ran).arg(ended).arg(kept));

    // #187: one Undo takes back a detection of several files, also when the open file is one it did not
    // change, whatever was answered to "Some prints were not found again"
    QStringList runs;
    bool all187 = true;
    for (const QString& answer :
         {QStringLiteral("keep"), QStringLiteral("remove"), QStringLiteral("cancel")}) {
        app_->detectScans({one, two}); // both as detected
        settle();
        app_->selectItem(c);
        app_->setExcluded(c, true); // the step before, in the file that stays as it is
        const auto outlines = [&] {
            std::vector<fk::Shape> found;
            for (const auto& it : scans()[0].items)
                found.push_back(it.outer);
            return found;
        };
        const auto right = outlines();
        for (const auto& it : scans()[0].items)
            const_cast<fk::ItemRecord&>(it).outer =
                fk::Shape::fromQuad(fk::rectQuad(30, 30, 200, 240)); // not where a print is
        const auto moved = outlines();
        app_->detectScans({one, two});
        settle();
        const bool asked = app_->redetectReview().value(QStringLiteral("scanId")).toString() == one;
        app_->resolveRedetection(one, answer);
        spin(1200); // Undo does not come just as the detection ends
        const bool changed = !(outlines() == moved);
        app_->undo();
        settle();
        const bool restored = outlines() == moved, first = excluded(c);
        if (changed) app_->undo(); // else the first Undo has taken back the step before
        const bool second = !excluded(c);
        runs << QStringLiteral("%1: asked %2, changed %3, restored %4, step before %5 %6")
                    .arg(answer)
                    .arg(asked)
                    .arg(changed)
                    .arg(restored)
                    .arg(first)
                    .arg(second);
        const bool cancel = answer == QLatin1String("cancel");
        all187 = all187 && asked && changed == !cancel && restored && first == !cancel && second;
        for (size_t i = 0; i < std::min(right.size(), scans()[0].items.size()); ++i)
            const_cast<fk::ItemRecord&>(scans()[0].items[i]).outer = right[i];
    }
    check(QStringLiteral("#187 one Undo takes back a detection of several files, whatever was answered"),
          all187, runs.join(QStringLiteral("; ")));

    // #193: the question names the scan its answer is for, also when another scan's question comes meanwhile
    QObject* question = window_->findChild<QObject*>(QStringLiteral("redetectReviewDialog"));
    const auto nameOf = [&](const QString& id) {
        for (const auto& sc : scans())
            if (toQ(sc.scanId) == id) return QFileInfo(toQ(sc.path)).fileName();
        return QString();
    };
    std::vector<std::vector<fk::ItemRecord>> asDetected;
    for (const auto& sc : scans()) {
        asDetected.push_back(sc.items);
        for (const auto& it : sc.items)
            const_cast<fk::ItemRecord&>(it).outer = fk::Shape::fromQuad(fk::rectQuad(30, 30, 200, 240));
    }
    const QString later = std::max(one, two), earlier = std::min(one, two); // the order they are kept in
    app_->detectScan(later);
    settle();
    const bool open193 = question && question->property("visible").toBool();
    app_->detectScan(earlier);
    settle();
    const QString asks = question ? question->property("message").toString() : QString();
    const QString about = question ? question->property("scanId").toString() : QString();
    if (question) QMetaObject::invokeMethod(question, "answer", Q_ARG(QVariant, QStringLiteral("cancel")));
    settle();
    const QString asksNext = question ? question->property("message").toString() : QString();
    if (question) QMetaObject::invokeMethod(question, "answer", Q_ARG(QVariant, QStringLiteral("cancel")));
    settle();
    check(QStringLiteral("#193 \"Some prints were not found again\" names the scan its answer is for"),
          open193 && about == later && asks.contains(nameOf(later)) && !asks.contains(nameOf(earlier)) &&
              asksNext.contains(nameOf(earlier)) && app_->redetectReview().isEmpty(),
          asks + QStringLiteral(" | ") + asksNext);
    for (size_t i = 0; i < scans().size(); ++i)
        const_cast<fk::ScanRecord&>(scans()[i]).items = asDetected[i];

    // #194: an export cancelled at any moment tells what is on the disk, and calls no print failed
    {
        const QString folderBefore = app_->settings().value(QStringLiteral("exportFolder")).toString();
        QStringList ids;
        for (const auto& sc : scans())
            for (const auto& it : sc.items)
                ids << toQ(it.itemId);
        QStringList wrong, tried;
        int partly = 0;
        for (int i = 0; i <= 12; ++i) {
            const QString out = QDir(base).filePath(QStringLiteral("out%1").arg(i));
            QDir().mkpath(out);
            app_->setExportFolder(QUrl::fromLocalFile(out));
            int written = -1, failed = -1;
            QString said;
            const auto told = connect(app_, &AppController::notification, this,
                                      [&](const QString& text, const QString&) { said += text; });
            const auto done = connect(app_, &AppController::exportFinished, this,
                                      [&](const QString&, int w, int f) { written = w, failed = f; });
            app_->exportImageAreas(ids, true);
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < 60000 && written < 0 &&
                   app_->jobRunner()->model()->overallProgress() < i / 12.0 - 0.001)
                QCoreApplication::processEvents(QEventLoop::AllEvents, 1);
            app_->jobRunner()->cancelAll();
            settle();
            disconnect(done);
            disconnect(told);
            const int files = static_cast<int>(
                QDir(out).entryList({QStringLiteral("*_EDIT*")}, QDir::Files | QDir::Hidden).size());
            const int sidecars = static_cast<int>(
                QDir(out).entryList({QStringLiteral("*.json")}, QDir::Files | QDir::Hidden).size());
            tried << QString::number(written);
            partly += written > 0 && written < ids.size() ? 1 : 0;
            const int left = static_cast<int>(ids.size()) - (files - sidecars);
            const QString canceled = app_->tr(
                "Export canceled: %n print(s) not exported. Finished files were kept.", nullptr, left);
            if (written != files - sidecars || failed != 0 || said.contains(canceled) != (left > 0))
                wrong << QStringLiteral("at %1/12: %2 written, %3 failed, %4 files")
                             .arg(i)
                             .arg(written)
                             .arg(failed)
                             .arg(files - sidecars);
        }
        app_->setExportFolder(QUrl::fromLocalFile(folderBefore));
        check(QStringLiteral("#194 a cancelled export tells what is on the disk, and nothing as failed"),
              wrong.isEmpty() && partly > 0,
              tried.join(QLatin1Char(' ')) + QStringLiteral(" | ") + wrong.join(QStringLiteral("; ")));
    }

    // #196: on a turned scan the corner fields name and place the corners as the canvas shows them
    {
        const fk::ScanRecord& sc = scans()[0];
        const QString id = toQ(sc.items.front().itemId);
        const QVariant tab = app_->settings().value(QStringLiteral("rightTab"));
        app_->setSetting(QStringLiteral("rightTab"), 0);
        app_->selectItem(id);
        settle();
        QStringList wrong;
        const auto w = static_cast<double>(sc.info.width), h = static_cast<double>(sc.info.height);
        for (int turns = 0; turns < 4; ++turns) {
            const fk::Shape was = sc.items.front().outer;
            const fk::Mat3 toScreen = fk::quarterTurnMatrix(turns, w, h);
            for (int row = 0; row < 4; ++row) {
                // the corner nearest to that corner of the screen: the row's name
                const double sx = row == 1 || row == 2 ? 1 : -1, sy = row >= 2 ? 1 : -1;
                int k = 0;
                const auto toward = [&](int i) {
                    const fk::Vec2 p = toScreen.apply(was.quad.p[i]);
                    return sx * p.x + sy * p.y;
                };
                for (int i = 1; i < 4; ++i)
                    if (toward(i) > toward(k)) k = i;
                const fk::Vec2 at = toScreen.apply(was.quad.p[k]);
                for (const bool isX : {true, false}) {
                    QQuickItem* f = findItem(
                        QStringLiteral("corner%1%2").arg(isX ? QLatin1Char('X') : QLatin1Char('Y')).arg(row));
                    const double shown = f ? f->property("value").toDouble() : -1;
                    if (f) {
                        QMetaObject::invokeMethod(f, "startEditing");
                        f->setProperty("text",
                                       QString::number((isX ? at.x : at.y) - 6 * (isX ? sx : sy), 'f', 1));
                        QMetaObject::invokeMethod(f, "editingFinished");
                    }
                    spin(30);
                    const fk::Vec2 moved = toScreen.apply(sc.items.front().outer.quad.p[k]) - at;
                    app_->undo();
                    spin(30);
                    const fk::Vec2 want{isX ? -6 * sx : 0, isX ? 0 : -6 * sy};
                    if (std::abs(shown - (isX ? at.x : at.y)) > 1e-6 || fk::norm(moved - want) > 0.06 ||
                        !(sc.items.front().outer == was))
                        wrong << QStringLiteral("%1° row %2 %3: shows %4 for %5, moved %6 %7")
                                     .arg(90 * turns)
                                     .arg(row)
                                     .arg(isX ? QLatin1Char('x') : QLatin1Char('y'))
                                     .arg(shown)
                                     .arg(isX ? at.x : at.y)
                                     .arg(moved.x)
                                     .arg(moved.y);
                }
            }
            app_->rotateScan(one, 1); // the fourth turn is the first view again
            settle();
        }
        app_->setSetting(QStringLiteral("rightTab"), tab);
        check(QStringLiteral("#196 the corner fields of a turned scan follow what is on the screen"),
              wrong.isEmpty() && sc.rotation == 0, wrong.mid(0, 6).join(QStringLiteral("; ")));
    }

    // #191: how the prints are counted, for all selected scans and as one step
    const auto counts = [&] {
        std::vector<std::pair<bool, int>> found;
        for (const auto& sc : scans())
            found.emplace_back(sc.autoCount, sc.expectedCount);
        return found;
    };
    const auto countsBefore = counts();
    app_->setScanCounts({one, two}, !scans()[0].autoCount, 0);
    const bool bothCounts = scans()[0].autoCount != countsBefore[0].first &&
                            scans()[1].autoCount == scans()[0].autoCount &&
                            scans()[1].expectedCount == countsBefore[1].second;
    app_->undo();
    check(QStringLiteral("#191 counting automatically is set for all selected scans, as one undo step"),
          bothCounts && counts() == countsBefore);

    // #190: Detect Again on a scan where nothing was found is a step, too
    app_->selectScan(one);
    settle();
    const size_t found190 = scans()[0].items.size();
    const_cast<fk::ScanRecord&>(scans()[0]).items.clear();
    app_->detectScan(one, QString(), true);
    settle();
    const size_t again190 = scans()[0].items.size();
    const bool offered190 = app_->canUndo();
    app_->undo();
    settle();
    const size_t none190 = scans()[0].items.size();
    app_->redo();
    settle();
    check(QStringLiteral("#190 one Undo takes back the prints found in a scan without any"),
          found190 > 0 && again190 == found190 && offered190 && none190 == 0 &&
              scans()[0].items.size() == found190,
          QStringLiteral("%1 found again, %2 after Undo, %3 after Redo")
              .arg(again190)
              .arg(none190)
              .arg(scans()[0].items.size()));

    // #189: Undo brings a removed scan back, before the steps made earlier
    app_->selectScan(two);
    settle();
    app_->rotateScan(two, 1);
    const int turned = scans()[1].rotation;
    app_->removeScan(one);
    settle();
    const bool gone189 = scans().size() == 1 && app_->canUndo();
    app_->undo();
    settle();
    const bool back189 =
        scans().size() == 2 && toQ(scans()[0].scanId) == one && scans()[1].rotation == turned;
    app_->selectScan(two);
    app_->undo();
    check(QStringLiteral("#189 Undo brings a removed scan back, and only then takes back the step before"),
          gone189 && back189 && scans()[1].rotation != turned,
          QStringLiteral("removed %1, back %2").arg(gone189).arg(back189));
    app_->selectScan(one);
    settle();

    // a file without a profile: the last choice of "Read as" counts, also when made while the file opens
    const QString plain = QDir(base).filePath(QStringLiteral("untagged.tif"));
    fk::ImageInfo bare;
    bool untagged = false;
    if (const auto whole = fk::readImageFile(toPath(scan_), &bare); whole) {
        bare.icc.clear();
        bare.iccDescription.clear();
        untagged = writeAs(*whole, bare, plain, fk::FileFormat::tiff);
    }
    app_->importScans({QUrl::fromLocalFile(plain)});
    settle();
    const QString third = scans().size() == 3 ? toQ(scans()[2].scanId) : QString();
    app_->selectScan(third);
    settle();
    untagged = untagged && app_->currentScan().value(QStringLiteral("untagged")).toBool();
    app_->setScanColorReadAs(third, QStringLiteral("adobe_rgb"));
    app_->setScanColorReadAs(third, QStringLiteral("display_p3"));
    settle();
    const QImage quick = app_->canvasScan().display.copy();
    app_->setScanColorReadAs(third, QStringLiteral("adobe_rgb"));
    settle();
    const QImage other = app_->canvasScan().display.copy();
    app_->setScanColorReadAs(third, QStringLiteral("display_p3"));
    settle();
    const QImage slow = app_->canvasScan().display.copy();
    check(QStringLiteral("CHOSEN the picture follows the last choice of Read as"),
          untagged && !quick.isNull() && quick == slow && other != slow,
          QStringLiteral("untagged %1, same %2, differs from the first choice %3")
              .arg(untagged)
              .arg(quick == slow)
              .arg(other != slow));
    app_->removeScan(third);
    settle();

    // the current scan goes: the next one is as after a click on it
    app_->selectScan(one);
    settle();
    app_->removeScan(one);
    settle();
    check(
        QStringLiteral("CHOSEN after the current scan is removed the next one is open with a current print"),
        app_->currentScanId() == two && !app_->currentItemId().isEmpty() && app_->canvasScan().ready &&
            app_->selectedItemIds().size() == 1,
        QStringLiteral("state '%1'").arg(state()));

    // a library: "Export…" takes what is chosen and shown
    app_->newProject();
    app_->waitIdle(300000);
    app_->newLibrary(QUrl::fromLocalFile(base), QStringLiteral("Chosen"));
    app_->importScans({QUrl::fromLocalFile(scan_), QUrl::fromLocalFile(second)});
    settle();
    app_->setSetting(QStringLiteral("workspace"), QStringLiteral("library"));
    app_->setLibraryView(QStringLiteral("mode"), QStringLiteral("grid"));
    app_->setLibraryView(QStringLiteral("show"), QStringLiteral("scans"));
    settle();
    app_->selectAllItems();
    settle();
    size_t all = 0;
    for (const auto& s : scans())
        all += s.items.size();
    const qsizetype ofScans = app_->chosenPrintIds().size();
    app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
    settle();
    app_->selectAllItems();
    const qsizetype ofPrints = app_->chosenPrintIds().size();
    app_->libraryApply({{QStringLiteral("rating"), 1}});
    const QString first = toQ(scans().front().items.front().itemId);
    app_->librarySelect(first);
    app_->libraryApply({{QStringLiteral("rating"), 5}});
    app_->selectAllItems();
    app_->setLibraryView(QStringLiteral("minRating"), 5); // hides all but one
    settle();
    const QStringList shown = app_->chosenPrintIds();
    check(QStringLiteral("CHOSEN Export takes every print of the selected scans, and no hidden one"),
          scans().size() == 2 && ofScans == static_cast<qsizetype>(all) && ofPrints == ofScans &&
              shown == QStringList{first},
          QStringLiteral("%1 prints; %2 of the scans, %3 selected, %4 with a filter")
              .arg(all)
              .arg(ofScans)
              .arg(ofPrints)
              .arg(shown.size()));
    // #192: nothing is chosen while the filter hides every scan
    app_->setLibraryView(QStringLiteral("minRating"), 0);
    app_->setLibraryView(QStringLiteral("show"), QStringLiteral("scans"));
    settle();
    const qsizetype all192 = app_->chosenPrintIds().size();
    app_->setLibraryView(QStringLiteral("minRating"), 5);
    settle();
    const qsizetype hidden192 = app_->chosenPrintIds().size();
    const qsizetype files192 = app_->libraryScanIds(QStringLiteral("selection")).size();
    // nor does Photo > Detect Again ask about one
    QObject* again192 = window_->findChild<QObject*>(QStringLiteral("redetectConfirm"));
    if (QObject* cmd = window_->property("commands").value<QObject*>())
        QMetaObject::invokeMethod(cmd, "detectChosen", Q_ARG(QVariant, QString()));
    spin(150);
    const bool quiet = again192 && !again192->property("visible").toBool() &&
                       window_->property("chosenScans").toList().isEmpty();
    check(QStringLiteral("#192 no print is chosen while a filter hides every scan"),
          all192 > 0 && hidden192 == 0 && files192 == 0 && quiet,
          QStringLiteral("%1 without the filter, %2 with it, %3 scans")
              .arg(all192)
              .arg(hidden192)
              .arg(files192));
    // nor does a command of the Photo menu change the current scan or print while it is out of sight
    const QStringList entries{QStringLiteral("menuRotateScanLeft"),  QStringLiteral("menuRotateScanRight"),
                              QStringLiteral("menuTurnUprightLeft"), QStringLiteral("menuTurnUprightRight"),
                              QStringLiteral("menuSnapOuter"),       QStringLiteral("menuResetToDetected"),
                              QStringLiteral("menuReviewAndNext"),   QStringLiteral("menuExclude"),
                              QStringLiteral("menuEditOuter"),       QStringLiteral("menuEditInner"),
                              QStringLiteral("menuSwitchBoundary")};
    const auto enabled = [&] {
        int n = 0;
        for (const QString& name : entries)
            if (const QObject* entry = window_->findChild<QObject*>(name))
                n += entry->property("enabled").toBool() ? 1 : 0;
        return n;
    };
    // the stars, flags, color and text labels of the right panel: as the keys, for what is in sight
    const auto panel = [&] {
        int n = 0;
        for (const char* name : {"infoRating", "infoPick", "infoColor"})
            if (QQuickItem* i = findItem(QString::fromLatin1(name)))
                n += i->property("interactive").toBool() ? 1 : 0;
        QQuickItem* labels = findItem(QStringLiteral("infoLabels"));
        return n + (labels && labels->isEnabled() ? 1 : 0);
    };
    const int hiddenScan = enabled(), panelHiddenScan = panel();
    app_->setLibraryView(QStringLiteral("minRating"), 0);
    settle();
    const int shownScan = enabled(), panelShownScan = panel();
    app_->setLibraryView(QStringLiteral("show"), QStringLiteral("prints"));
    settle();
    app_->selectAllItems();
    const int shownPrint = enabled(), panelShownPrint = panel();
    // #197: the note beside the stars counts the prints they go to, not the selected ones out of sight
    QQuickItem* note = findItem(QStringLiteral("infoActsOn"));
    spin(150);
    const QString allNote = note ? note->property("text").toString() : QString();
    for (const auto& s : scans()) // one print stays out of sight
        for (const auto& it : s.items)
            app_->setLibraryMeta(toQ(it.itemId), {{QStringLiteral("rating"), 4}});
    app_->setLibraryMeta(first, {{QStringLiteral("rating"), 1}});
    app_->selectAllItems();
    app_->setLibraryView(QStringLiteral("minRating"), 4);
    settle();
    const QString fewNote = note ? note->property("text").toString() : QString();
    app_->setLibraryView(QStringLiteral("minRating"), 5);
    settle();
    const int hiddenPrint = enabled(), panelHiddenPrint = panel();
    check(QStringLiteral("#192 the right panel rates and labels nothing that the filter hides"),
          panelHiddenScan == 0 && panelHiddenPrint == 0 && panelShownScan == 4 && panelShownPrint == 4,
          QStringLiteral("controls that can be used: %1 and %2 hidden, %3 and %4 shown")
              .arg(panelHiddenScan)
              .arg(panelHiddenPrint)
              .arg(panelShownScan)
              .arg(panelShownPrint));
    check(QStringLiteral("#192 the Photo menu changes no scan or print that the filter hides"),
          hiddenScan == 0 && hiddenPrint == 0 && shownScan == shownPrint &&
              (shownScan == static_cast<int>(entries.size()) || window_->property("isMac").toBool()),
          QStringLiteral("entries that can be chosen: %1 and %2 hidden, %3 and %4 shown")
              .arg(hiddenScan)
              .arg(hiddenPrint)
              .arg(shownScan)
              .arg(shownPrint));
    check(QStringLiteral("#197 the note beside the stars counts only the prints they go to"),
          all > 2 && allNote.contains(QString::number(all)) && fewNote.contains(QString::number(all - 1)) &&
              !fewNote.contains(QString::number(all)),
          QStringLiteral("%1 prints: '%2', one hidden: '%3'").arg(all).arg(allNote, fewNote));
    app_->setLibraryView(QStringLiteral("minRating"), 0);
    app_->setSetting(QStringLiteral("workspace"), workspace);
    app_->newProject();
    app_->waitIdle(300000);
}

// #171: chance sequences of everything that is an undo step of a scan or its first print, detections still
// running included: Undo to the start and Redo to the end must give back exactly what was there
void SelfTest::runUndoWalks(int walks, unsigned seed) {
    std::mt19937 rng(seed);
    const auto pick = [&](int n) { return static_cast<int>(rng() % static_cast<unsigned>(n)); };
    int wrong = 0, steps = 0, lost = 0;
    QStringList what;
    for (int walk = 0; walk < walks; ++walk) {
        app_->newProject();
        app_->importScans({QUrl::fromLocalFile(scan_)});
        app_->waitIdle(300000);
        if (app_->project().scans.empty() || app_->project().scans.front().items.empty()) break;
        const auto scan = [&]() -> const fk::ScanRecord& { return app_->project().scans.front(); };
        const QStringList file{toQ(scan().scanId)};
        const auto first = [&] {
            const QString id = scan().items.empty() ? QString() : toQ(scan().items.front().itemId);
            if (app_->currentItemId() != id) app_->selectItem(id);
            return id;
        };
        const auto settle = [&] {
            app_->waitIdle(300000);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
            app_->waitIdle(300000);
        };
        const auto state = [&] {
            QString out = QStringLiteral("%1 %2 %3 %4 %5x%6;")
                              .arg(toQ(scan().captureSource))
                              .arg(scan().reduceGlare)
                              .arg(scan().correctPerspective)
                              .arg(scan().rotation)
                              .arg(scan().glareMarks.places.size())
                              .arg(scan().glareMarks.strength);
            for (const auto& it : scan().items) {
                out += QStringLiteral(" m%1%2%3 ")
                           .arg(static_cast<int>(it.composite.maskSet))
                           .arg(static_cast<int>(it.innerSource))
                           .arg(static_cast<int>(it.reviewed));
                out += QStringLiteral(" %1 %2 %3 %4%5%6 %7")
                           .arg(toQ(it.itemId))
                           .arg(toQ(it.filmType))
                           .arg(it.confidence)
                           .arg(it.upright)
                           .arg(it.excluded)
                           .arg(it.perspective)
                           .arg(static_cast<int>(it.outerSource));
                for (const auto& p : it.outer.quad.p)
                    out += QStringLiteral(" %1,%2").arg(p.x).arg(p.y);
                for (const auto& p : it.inner.quad.p)
                    out += QStringLiteral(" %1,%2").arg(p.x).arg(p.y);
            }
            return out;
        };
        const QString start = state();
        QString done;
        const int n = 4 + pick(8);
        for (int i = 0; i < n; ++i) {
            const QString id = first();
            const int op = pick(11);
            done += QString::number(op, 16);
            static const char* const sources[] = {"", "scan", "copy", "phone"};
            switch (op) {
            case 0:
            case 1:
                app_->setCaptureSource(file, QString::fromLatin1(sources[pick(4)]));
                break;
            case 2:
                app_->setReduceGlare(file, !scan().reduceGlare);
                break;
            case 3:
                app_->setPhonePerspective(file, !scan().correctPerspective);
                break;
            case 4:
                app_->rotateScan(file.front(), 1);
                break;
            case 5:
                if (!id.isEmpty()) {
                    const auto& p = scan().items.front().outer.quad.p[1];
                    app_->setOuterNumeric(id, 1, p.x + 3 + pick(20), p.y + pick(9));
                }
                break;
            case 6:
                app_->rotateUpright(id, 1);
                break;
            case 7:
                app_->setExcluded(id, !scan().items.empty() && !scan().items.front().excluded);
                break;
            case 8:
                app_->correctPerspective(file.front());
                break;
            case 9:
                app_->detectScan(file.front(), QString(), pick(2) == 0);
                break;
            default:
                app_->undo();
                break;
            }
            if (pick(3) == 0) continue; // the next step comes while a detection runs
            settle();
            done += QLatin1Char('.');
            if (!app_->redetectReview().isEmpty()) {
                static const char* const answers[] = {"keep", "remove", "cancel"};
                app_->resolveRedetection(file.front(), QString::fromLatin1(answers[pick(3)]));
                done += QLatin1Char('?');
            }
        }
        settle();
        if (!app_->redetectReview().isEmpty())
            app_->resolveRedetection(file.front(), QStringLiteral("cancel"));
        const QString end = state();
        const QString file2 = QDir(dir_).filePath(QStringLiteral("walk.fkproj"));
        const bool saved = app_->saveProjectAs(file2);
        int back = 0;
        for (first(); app_->canUndo() && back < 60; first(), ++back)
            app_->undo();
        settle();
        const bool toStart = state() == start;
        const QString atStart = state();
        for (first(); app_->canRedo() && back > 0; first(), --back)
            app_->redo();
        settle();
        steps += n;
        const bool toEnd = state() == end;
        // what was saved in the middle of the history opens as it was
        const bool opened = saved && app_->openProject(file2);
        settle();
        const bool same = opened && !app_->project().scans.empty() && state() == end;
        if (!same) {
            ++lost;
            qInfo().noquote() << "walk" << walk << done << "saved" << saved << "opened" << opened << "\n end "
                              << end << "\n file"
                              << (app_->project().scans.empty() ? QStringLiteral("no scan") : state());
        }
        if (toStart && toEnd) continue;
        ++wrong;
        what << QStringLiteral("walk %1 (%2): %3")
                    .arg(walk)
                    .arg(done, toStart ? QStringLiteral("Redo") : QStringLiteral("Undo"));
        qInfo().noquote() << what.last() << "\n start" << start << "\n undone" << atStart << "\n end  " << end
                          << "\n redone" << state();
    }
    check(QStringLiteral("#171 Undo to the start and Redo to the end give back what was there, in any order "
                         "of steps"),
          wrong == 0 && steps > 0,
          QStringLiteral("%1 walks, %2 steps, %3 wrong %4")
              .arg(walks)
              .arg(steps)
              .arg(wrong)
              .arg(what.join(QStringLiteral("; "))));
    check(QStringLiteral(
              "SAVE a project saved after any order of steps opens with the same prints and settings"),
          lost == 0 && steps > 0, QStringLiteral("%1 walks, %2 opened differently").arg(walks).arg(lost));
    app_->newProject();
    app_->waitIdle(300000);
}

// Windows test finding (2026-12-18): with FK_SETTINGS_DIR set, Qt's caches stay out of the user's folders
void SelfTest::runCacheFolders() {
    const QByteArray settingsDir = qgetenv("FK_SETTINGS_DIR");
    const QString qml = QString::fromLocal8Bit(qgetenv("QML_DISK_CACHE_PATH"));
    const bool ok = !settingsDir.isEmpty() && qml.startsWith(QString::fromLocal8Bit(settingsDir)) &&
                    qgetenv("QSG_RHI_DISABLE_DISK_CACHE") == "1" &&
                    qgetenv("QT_DISABLE_SHADER_DISK_CACHE") == "1";
    check(QStringLiteral(
              "Windows test 2026-12-18: with FK_SETTINGS_DIR the QML disk cache is in that folder and "
              "the pipeline cache is off (nothing written to the user's cache folder)"),
          ok, QStringLiteral("settings %1, QML cache %2").arg(QString::fromLocal8Bit(settingsDir), qml));
}

} // namespace fkapp
