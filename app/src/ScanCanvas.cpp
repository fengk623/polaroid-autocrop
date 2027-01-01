#include "ScanCanvas.hpp"

#include "AppController.hpp"

#include <QGuiApplication>
#include <QKeyEvent>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QQuickWindow>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace fkapp {

namespace {

const QColor kOuter(0x3D, 0x8B, 0xFF), kInner(0xF2, 0xC7, 0x44), kManual(0xFF, 0x8A, 0x3D),
    kLow(0xFF, 0x4D, 0x4D), kRelinked(0x38, 0xC1, 0x72);
constexpr double kZoomSteps[] = {2, 3, 5, 8, 12.5, 16.7, 25, 33.3, 50, 66.7, 100, 150, 200, 300, 400, 800};
constexpr double kHandleHit = 14.0;   // half of the 28 px target
constexpr double kSmallestMark = 6.0; // screen px each way; a shorter drag is a click
constexpr double kOverscroll = 48.0;
constexpr double kFitPadding = 16.0;

QPolygonF quadPoly(const fk::Quad& q, const std::function<QPointF(fk::Vec2)>& f) {
    QPolygonF poly;
    for (const auto& p : q.p)
        poly << f(p);
    return poly;
}

} // namespace

ScanCanvas::ScanCanvas(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setAcceptedMouseButtons(Qt::LeftButton | Qt::MiddleButton | Qt::RightButton);
    setAcceptHoverEvents(true);
    setAntialiasing(true);
    setOpaquePainting(true);
    setFlag(ItemAcceptsInputMethod, false);
    setActiveFocusOnTab(true);
    detailTimer_.setSingleShot(true);
    detailTimer_.setInterval(150); // RFC-0010 idle debounce
    connect(&detailTimer_, &QTimer::timeout, this, &ScanCanvas::requestDetail);
}

QObject* ScanCanvas::app() const {
    return app_;
}

void ScanCanvas::setApp(QObject* a) {
    auto* c = qobject_cast<AppController*>(a);
    if (c == app_) return;
    if (app_) disconnect(app_, nullptr, this, nullptr);
    app_ = c;
    if (app_) {
        connect(app_, &AppController::scanImageChanged, this, &ScanCanvas::onScanImage);
        connect(app_, &AppController::glareChanged, this, [this](const QString& id) {
            if (id != scanId_) return;
            detail_ = QImage(); // the sharp patch still shows, or no longer shows, the reflections
            reportBytes();
            ++generation_;
            scheduleDetail();
        });
        connect(app_, &AppController::geometryChanged, this, &ScanCanvas::onGeometry);
        connect(app_, &AppController::currentChanged, this, [this] { update(); });
        connect(app_, &AppController::selectionChanged, this, [this] {
            cancelDrag();
            setHandle(std::nullopt);
            if (mode_ != QLatin1String("scan")) fit();
            // composite mode: another print, or a preview the memory budget gave back (FK-005) — compute it
            if (mode_ == QLatin1String("composite") && !app_->currentItemId().isEmpty() &&
                app_->compositePreview(app_->currentItemId().toStdString()).isNull())
                app_->requestCompositePreview(app_->currentItemId());
            update();
        });
        connect(app_, &AppController::compositePreviewReady, this, [this] {
            updateBadge();
            update();
        });
        // FK-011: another display profile — the full-resolution patch and the composite preview were
        // converted for the old one: dropped and asked for again (the proxy comes back through
        // scanImageChanged)
        connect(app_, &AppController::displayProfileChanged, this, [this] {
            detail_ = QImage();
            reportBytes();
            ++generation_;
            scheduleDetail();
            if (mode_ == QLatin1String("composite") && !app_->currentItemId().isEmpty())
                app_->requestCompositePreview(app_->currentItemId());
            updateBadge();
            update();
        });
        onScanImage(app_->currentScanId());
    }
    Q_EMIT appChanged();
}

void ScanCanvas::setMode(const QString& m) {
    if (m == mode_) return;
    mode_ = m;
    compositeLevelImage_ = QImage();
    compositeLevel_ = 0;
    compositeLevelBytes_ = 0;
    reportBytes();
    if (mode_ == QLatin1String("composite") && app_ && !app_->currentItemId().isEmpty() &&
        app_->compositePreview(app_->currentItemId().toStdString()).isNull())
        app_->requestCompositePreview(app_->currentItemId());
    fit();
    Q_EMIT modeChanged();
}

void ScanCanvas::setTool(const QString& t) {
    if (t == tool_) return;
    cancelDrag();
    tool_ = t;
    setHandle(std::nullopt);
    Q_EMIT toolChanged();
    update();
}

QString ScanCanvas::editTarget() const {
    if (tool_ == QLatin1String("inner")) return QStringLiteral("inner");
    if (tool_ == QLatin1String("outer") || tool_ == QLatin1String("select")) return QStringLiteral("outer");
    return {};
}

bool ScanCanvas::switchBoundary() {
    if (dragging_) return false;
    setTool(tool_ == QLatin1String("inner") ? QStringLiteral("outer") : QStringLiteral("inner"));
    return true;
}

void ScanCanvas::setHandle(std::optional<Handle> h) {
    const bool had = handle_.has_value();
    handle_ = h;
    if (had != handle_.has_value()) Q_EMIT handleChanged();
}

void ScanCanvas::cancelDrag() {
    if (!dragging_ && !marking_) return;
    dragging_ = marking_ = false;
    update();
}

void ScanCanvas::setShowOverlays(bool v) {
    if (v == overlays_) return;
    overlays_ = v;
    Q_EMIT showOverlaysChanged();
    update();
}

void ScanCanvas::setCompare(bool v) {
    if (v == compare_) return;
    compare_ = v;
    Q_EMIT compareChanged();
    update();
}

void ScanCanvas::setShowOriginal(bool v) {
    if (v == showOriginal_) return;
    showOriginal_ = v;
    Q_EMIT compareChanged();
    updateBadge();
    update();
}

void ScanCanvas::setComparePos(double v) {
    v = std::clamp(v, 0.0, 1.0);
    if (v == comparePos_) return;
    comparePos_ = v;
    Q_EMIT compareChanged();
    update();
}

void ScanCanvas::setSpaceHeld(bool v) {
    if (v == space_) return;
    space_ = v;
    Q_EMIT toolChanged();
}

void ScanCanvas::setSurroundColor(const QColor& c) {
    if (c == surround_) return;
    surround_ = c;
    Q_EMIT surroundChanged();
    update();
}

double ScanCanvas::dpr() const {
    return window() ? window()->effectiveDevicePixelRatio() : 1.0;
}

double ScanCanvas::zoomPercent() const {
    return scale_ * dpr() * 100.0;
}

// ---- content -----------------------------------------------------------------------------------------

void ScanCanvas::onScanImage(const QString& scanId) {
    if (!app_ || scanId != app_->currentScanId()) return;
    const bool newScan = scanId != scanId_;
    const bool had = hasImage();
    const int rotationBefore = rotation_;
    scanId_ = scanId;
    rebuildPyramid();
    if (had != hasImage()) Q_EMIT badgeChanged();
    if (newScan || rotation_ != rotationBefore) {
        // another scan, or the same scan turned (UX-04): the content changed shape
        detail_ = QImage();
        reportBytes();
        cancelDrag();
        if (newScan) setHandle(std::nullopt);
        fit();
    } else if (atFit_) {
        fit(); // e.g. the proxy arrived after the scan was selected: fit the real size now
    } else {
        clampView();
    }
    updateBadge();
    update();
}

void ScanCanvas::onGeometry(const QString&) {
    if (mode_ == QLatin1String("composite") && app_ && !app_->currentItemId().isEmpty())
        app_->requestCompositePreview(app_->currentItemId());
    if (mode_ != QLatin1String("scan")) Q_EMIT viewChanged(); // what the navigator's frame is measured in
    update();
}

void ScanCanvas::rebuildPyramid() {
    pyramid_.clear();
    if (!app_) return;
    const auto cs = app_->canvasScan();
    proxyScale_ = std::max(1, cs.proxyScale);
    scanW_ = cs.width;
    scanH_ = cs.height;
    rotation_ = cs.rotation;
    updateDisplayMapping();
    status_ = cs.state == QLatin1String("missing")         ? tr("Scan not found — use Relocate…")
              : cs.state == QLatin1String("error")         ? tr("Cannot read scan: %1").arg(cs.error)
              : cs.state == QLatin1String("changed")       ? cs.error
              : cs.display.isNull() && !cs.state.isEmpty() ? tr("Loading…")
                                                           : QString();
    if (cs.display.isNull()) {
        reportBytes();
        Q_EMIT badgeChanged();
        return;
    }
    pyramid_.push_back(cs.display);
    while (pyramid_.back().width() > 384 && pyramid_.back().height() > 384) {
        const QImage& b = pyramid_.back();
        pyramid_.push_back(
            b.scaled(b.width() / 2, b.height() / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    }
    if (scanW_ <= 0) {
        scanW_ = static_cast<int64_t>(cs.display.width()) * proxyScale_;
        scanH_ = static_cast<int64_t>(cs.display.height()) * proxyScale_;
        updateDisplayMapping();
    }
    reportBytes();
    Q_EMIT badgeChanged();
}

void ScanCanvas::reportBytes() {
    // FK-005: the canvas's own images count in the cache budget (level 0 is the controller's proxy, shared)
    if (!app_) return;
    uint64_t b = detail_.isNull() ? 0 : static_cast<uint64_t>(detail_.sizeInBytes());
    for (size_t i = 1; i < pyramid_.size(); ++i)
        b += static_cast<uint64_t>(pyramid_[i].sizeInBytes());
    b += layerBytes_; // U038c: the cached scan layer
    b += compositeLevelBytes_;
    app_->setCanvasBytes(b);
}

const fk::Shape* ScanCanvas::currentShape(bool outer) const {
    if (!app_) return nullptr;
    const fk::ItemRecord* it = app_->item(app_->currentItemId().toStdString());
    if (!it) return nullptr;
    return outer ? &it->outer : &it->inner;
}

bool ScanCanvas::outerHidden() const {
    if (!app_ || tool_ != QLatin1String("select")) return false;
    const fk::ItemRecord* it = app_->item(app_->currentItemId().toStdString());
    return it && fk::outlineEstimated(*it);
}

void ScanCanvas::updateDisplayMapping() {
    disp_ = fk::quarterTurnMatrix(rotation_, static_cast<double>(scanW_), static_cast<double>(scanH_));
    dispInv_ = fk::quarterTurnMatrix(4 - rotation_, dispW(), dispH());
}

QTransform ScanCanvas::viewTransform() const {
    const auto& m = disp_.m;
    return QTransform(m[0] * scale_, m[3] * scale_, m[1] * scale_, m[4] * scale_, m[2] * scale_ + offset_.x(),
                      m[5] * scale_ + offset_.y());
}

QRectF ScanCanvas::scanRectOf(const QRectF& screen) const {
    const fk::Vec2 a = toScan(screen.topLeft()), b = toScan(screen.bottomRight());
    return QRectF(QPointF(std::min(a.x, b.x), std::min(a.y, b.y)),
                  QPointF(std::max(a.x, b.x), std::max(a.y, b.y)))
        .intersected(QRectF(0, 0, static_cast<double>(scanW_), static_cast<double>(scanH_)));
}

QRectF ScanCanvas::contentRect() const {
    // display coordinates (the turned scan)
    const QRectF all(0, 0, dispW(), dispH());
    if (mode_ == QLatin1String("scan") || !app_) return all;
    const fk::Shape* s = currentShape(mode_ != QLatin1String("image"));
    if (!s) return all;
    const fk::RectD b = fk::boundsOf(*s);
    const fk::Vec2 a = disp_.apply({b.x0, b.y0}), c = disp_.apply({b.x1, b.y1});
    return QRectF(QPointF(std::min(a.x, c.x), std::min(a.y, c.y)),
                  QPointF(std::max(a.x, c.x), std::max(a.y, c.y)))
        .intersected(all);
}

// ---- view -------------------------------------------------------------------------------------------------

void ScanCanvas::fit() {
    const QRectF r = contentRect();
    if (r.isEmpty() || width() <= 0 || height() <= 0) {
        atFit_ = true;
        Q_EMIT viewChanged();
        return;
    }
    const double aw = std::max(1.0, width() - 2 * kFitPadding),
                 ah = std::max(1.0, height() - 2 * kFitPadding);
    const double s = std::min(aw / r.width(), ah / r.height());
    const QPointF off(width() / 2 - (r.center().x()) * s, height() / 2 - (r.center().y()) * s);
    setView(s, off, true);
}

void ScanCanvas::setView(double scale, QPointF offset, bool fromFit) {
    scale_ = scale;
    offset_ = offset;
    atFit_ = fromFit;
    clampView();
    ++generation_;
    Q_EMIT viewChanged();
    updateBadge();
    scheduleDetail();
    update();
}

void ScanCanvas::clampView() {
    const QRectF r = contentRect();
    if (r.isEmpty()) return;
    const double fitS =
        std::min((width() - 2 * kFitPadding) / r.width(), (height() - 2 * kFitPadding) / r.height());
    const double minS = std::min(fitS, 0.02 / dpr()), maxS = 8.0 / dpr();
    scale_ = std::clamp(scale_, minS, maxS);
    // no panning at or below fit; above fit at most 48 px overscroll past the content edges
    auto axis = [&](double lo, double hi, double view, double& off) {
        const double len = (hi - lo) * scale_;
        if (len <= view - 2 * kFitPadding + 0.5) {
            off = view / 2 - (lo + hi) / 2 * scale_;
        } else {
            off = std::clamp(off, view - kOverscroll - hi * scale_, kOverscroll - lo * scale_);
        }
    };
    double ox = offset_.x(), oy = offset_.y();
    axis(r.left(), r.right(), width(), ox);
    axis(r.top(), r.bottom(), height(), oy);
    // 100 %: snap the origin to device pixels
    if (std::abs(scale_ * dpr() - 1.0) < 1e-9) {
        ox = std::round(ox * dpr()) / dpr();
        oy = std::round(oy * dpr()) / dpr();
    }
    offset_ = {ox, oy};
}

void ScanCanvas::zoomAround(double newScale, QPointF anchor) {
    const QPointF p = toDisplay(anchor);
    setView(newScale, QPointF(anchor.x() - p.x() * newScale, anchor.y() - p.y() * newScale));
}

void ScanCanvas::zoomTo(double percent) {
    zoomAround(percent / 100.0 / dpr(), QPointF(width() / 2, height() / 2));
}

void ScanCanvas::zoomStep(int dir) {
    const double cur = zoomPercent();
    double target = cur;
    if (dir > 0) {
        for (double s : kZoomSteps)
            if (s > cur * 1.001) {
                target = s;
                break;
            }
    } else {
        for (auto it = std::rbegin(kZoomSteps); it != std::rend(kZoomSteps); ++it)
            if (*it < cur * 0.999) {
                target = *it;
                break;
            }
    }
    zoomTo(target);
}

void ScanCanvas::toggleFit() {
    if (atFit_)
        zoomTo(100);
    else
        fit();
}

void ScanCanvas::centerOnRelative(double rx, double ry) {
    const QRectF r = contentRect();
    const QPointF target(r.left() + rx * r.width(), r.top() + ry * r.height());
    setView(scale_, QPointF(width() / 2 - target.x() * scale_, height() / 2 - target.y() * scale_));
}

QRectF ScanCanvas::navigatorView() const {
    const QRectF r = contentRect();
    if (r.isEmpty()) return {0, 0, 1, 1};
    const QPointF a = toDisplay({0, 0}), b = toDisplay({width(), height()});
    QRectF v(QPointF((a.x() - r.left()) / r.width(), (a.y() - r.top()) / r.height()),
             QPointF((b.x() - r.left()) / r.width(), (b.y() - r.top()) / r.height()));
    return v.intersected(QRectF(0, 0, 1, 1));
}

void ScanCanvas::geometryChange(const QRectF& n, const QRectF& o) {
    QQuickPaintedItem::geometryChange(n, o);
    if (n.size() == o.size()) return;
    if (atFit_)
        fit();
    else {
        clampView();
        scheduleDetail();
    }
}

// ---- full resolution
// ---------------------------------------------------------------------------------------

void ScanCanvas::scheduleDetail() {
    detailTimer_.start();
}

void ScanCanvas::requestDetail() {
    if (!app_ || pyramid_.empty()) return;
    // device pixels per scan pixel decide (UX-09 HiDPI run: logical scale alone showed the proxy at 100 % on
    // a 2× display)
    if (scale_ * dpr() * proxyScale_ <= 1.05) {
        // the proxy is enough; release the full-resolution image
        if (!detail_.isNull()) {
            detail_ = QImage();
            reportBytes();
        }
        updateBadge();
        return;
    }
    const QRectF vis = scanRectOf(QRectF(0, 0, width(), height()));
    if (vis.isEmpty()) return;
    const QRectF r(std::floor(vis.left()), std::floor(vis.top()),
                   std::ceil(vis.right()) - std::floor(vis.left()),
                   std::ceil(vis.bottom()) - std::floor(vis.top()));
    const int ow = std::max(1, static_cast<int>(std::ceil(r.width() * scale_ * dpr())));
    const int oh = std::max(1, static_cast<int>(std::ceil(r.height() * scale_ * dpr())));
    const quint64 gen = generation_;
    const QString scan = scanId_;
    detailPending_ = true;
    updateBadge();
    // audit R4: the canvas may be gone when the patch arrives (a guarded pointer, never a raw `this`); a
    // newer request of this canvas cancels the one it supersedes (audit-perf #3)
    QPointer<ScanCanvas> self(this);
    app_->requestDetail(
        r, ow, oh, gen,
        [self, scan](QImage img, QRectF rect, quint64 g) {
            if (!self || scan != self->scanId_) return; // destroyed, or superseded: another scan is shown
            self->detail_ = std::move(img);
            self->detailProfile_ =
                currentDisplayProfile().id; // delivered only when made for the current profile
            self->reportBytes();
            self->detailRect_ = rect;
            self->detailGen_ = g;
            if (g == self->generation_) self->detailPending_ = false;
            self->updateBadge();
            self->update();
        },
        this);
}

void ScanCanvas::updateBadge() {
    QString b;
    if (mode_ == QLatin1String("composite") && app_ && !showOriginal_ &&
        !app_->compositePreview(app_->currentItemId().toStdString()).isNull())
        b = QStringLiteral("Preview");
    else if (scale_ * dpr() * proxyScale_ <= 1.05 || pyramid_.empty())
        b = QStringLiteral("Preview");
    else if (!detail_.isNull() && detailGen_ == generation_)
        b = QStringLiteral("Full");
    else
        b = QStringLiteral("Full…");
    if (b != badge_) {
        badge_ = b;
        Q_EMIT badgeChanged();
    }
}

// ---- painting ---------------------------------------------------------------------------------------------

void ScanCanvas::paint(QPainter* p) {
    QElapsedTimer t;
    t.start();
    paintContent(p);
    const double ms = static_cast<double>(t.nsecsElapsed()) / 1e6;
    ++stats_.count;
    stats_.lastMs = ms;
    stats_.maxMs = std::max(stats_.maxMs, ms);
    stats_.totalMs += ms;
}

QVariantMap ScanCanvas::paintStats() const {
    return {{QStringLiteral("count"), stats_.count},
            {QStringLiteral("lastMs"), stats_.lastMs},
            {QStringLiteral("maxMs"), stats_.maxMs},
            {QStringLiteral("totalMs"), stats_.totalMs},
            {QStringLiteral("layerBuilds"), stats_.layerBuilds},
            {QStringLiteral("layerScrolls"), stats_.layerScrolls}};
}

void ScanCanvas::resetPaintStats() {
    stats_ = {};
}

bool ScanCanvas::LayerKey::sameExceptOffset(const LayerKey& o) const {
    return overlays == o.overlays && size == o.size && dpr == o.dpr && scale == o.scale &&
           rotation == o.rotation && proxy == o.proxy && detail == o.detail && composite == o.composite &&
           detailRect == o.detailRect && mode == o.mode && item == o.item && showOriginal == o.showOriginal &&
           compare == o.compare && comparePos == o.comparePos && outer == o.outer && inner == o.inner &&
           surround == o.surround;
}

ScanCanvas::LayerKey ScanCanvas::layerKey() const {
    LayerKey k;
    k.dpr = dpr();
    k.size = QSize(qCeil(width() * k.dpr), qCeil(height() * k.dpr));
    k.scale = scale_;
    k.offset = offset_;
    k.rotation = rotation_;
    k.proxy = pyramid_.empty() ? 0 : pyramid_.front().cacheKey();
    k.detail = detail_.isNull() ? 0 : detail_.cacheKey();
    k.detailRect = detailRect_;
    k.mode = mode_;
    k.showOriginal = showOriginal_;
    k.compare = compare_;
    k.comparePos = comparePos_;
    k.surround = surround_.rgba();
    if (app_) {
        k.item = app_->currentItemId();
        if (mode_ == QLatin1String("composite") && !showOriginal_) {
            const QImage comp = app_->compositePreview(k.item.toStdString());
            k.composite = comp.isNull() ? 0 : comp.cacheKey();
        }
        if (const fk::Shape* o = currentShape(true)) k.outer = *o;
        if (const fk::Shape* i = currentShape(false)) k.inner = *i;
    }
    k.overlays = overlaySignature();
    return k;
}

QByteArray ScanCanvas::overlaySignature() const {
    // everything drawOverlays reads, apart from the dragged print's shape (drawn on top during a drag)
    QByteArray b;
    if (!overlays_ || !app_) return b;
    auto put = [&b](const auto& v) { b.append(reinterpret_cast<const char*>(&v), sizeof(v)); };
    auto shape = [&](const fk::Shape& sh) {
        put(static_cast<int>(sh.kind));
        for (const auto& q : sh.quad.p) {
            put(q.x);
            put(q.y);
        }
        put(sh.ellipse.c.x);
        put(sh.ellipse.c.y);
        put(sh.ellipse.rx);
        put(sh.ellipse.ry);
        put(sh.ellipse.angleRad);
    };
    b.append(app_->currentItemId().toUtf8()).append('\0').append(tool_.toUtf8()).append('\0');
    put(handle_.has_value());
    if (handle_) {
        put(static_cast<int>(handle_->kind));
        put(handle_->index);
        put(handle_->outer);
    }
    put(dragging_);
    if (dragging_) b.append(QByteArray::fromStdString(dragItem_)).append('\0');
    for (const QColor& c : {chromeFill_, chromeText_, chromeLine_, accentColor_, markColor_})
        put(c.rgba());
    for (const fk::ItemRecord* it : app_->canvasScan().items) {
        b.append(QByteArray::fromStdString(it->itemId)).append('\0');
        b.append(QByteArray::fromStdString(it->label)).append('\0');
        shape(it->outer);
        shape(it->inner);
        put(static_cast<int>(it->outerSource));
        put(static_cast<int>(it->innerSource));
        put(!it->reviewed && it->confidence < fk::kLowConfidence);
        put(it->excluded);
        put(std::find(it->reasons.begin(), it->reasons.end(), "frame_cut_off") != it->reasons.end());
        put(std::any_of(it->edits.begin(), it->edits.end(),
                        [](const fk::EditVersion& e) { return !e.relinkedPath.empty(); }));
    }
    return b;
}

namespace {
/// moves the pixels of a 32-bit image by (dx, dy); what is uncovered keeps stale pixels (redrawn by the
/// caller)
void shiftPixels(QImage& img, int dx, int dy) {
    const int w = img.width(), h = img.height();
    const int n = w - std::abs(dx);
    if (n <= 0 || std::abs(dy) >= h) return;
    const int dstX = std::max(dx, 0), srcX = std::max(-dx, 0);
    auto move = [&](int y) {
        auto* dst = reinterpret_cast<uint32_t*>(img.scanLine(y)) + dstX;
        const auto* src = reinterpret_cast<const uint32_t*>(img.constScanLine(y - dy)) + srcX;
        std::memmove(dst, src, static_cast<size_t>(n) * 4);
    };
    if (dy > 0)
        for (int y = h - 1; y >= dy; --y)
            move(y);
    else
        for (int y = 0; y < h + dy; ++y)
            move(y);
}
} // namespace

void ScanCanvas::updateLayer(const LayerKey& k) {
    if (layerValid_ && layer_.size() == k.size && k.sameExceptOffset(layerKey_)) {
        if (k.offset == layerKey_.offset) return; // drag frames, hover, overlays only: the layer stands
        const QPointF d = (k.offset - layerKey_.offset) * k.dpr;
        const int dx = qRound(d.x()), dy = qRound(d.y());
        if (std::abs(d.x() - dx) < 1e-6 && std::abs(d.y() - dy) < 1e-6 && std::abs(dx) < k.size.width() &&
            std::abs(dy) < k.size.height()) {
            // a pan by whole device pixels: shift what is there, draw only the strips that came into view
            shiftPixels(layer_, dx, dy);
            QPainter lp(&layer_);
            lp.setRenderHint(QPainter::Antialiasing, antialiasing());
            const double W = k.size.width() / k.dpr, H = k.size.height() / k.dpr;
            const double ex = std::abs(dx) / k.dpr, ey = std::abs(dy) / k.dpr;
            QList<QRectF> strips;
            if (dy != 0) strips << QRectF(0, dy > 0 ? 0 : H - ey, W, ey);
            if (dx != 0) strips << QRectF(dx > 0 ? 0 : W - ex, 0, ex, H);
            for (const QRectF& r : strips) {
                lp.save();
                lp.setClipRect(r);
                paintLayer(&lp);
                lp.restore();
            }
            layerKey_ = k;
            ++stats_.layerScrolls;
            return;
        }
    }
    if (layer_.size() != k.size) {
        layer_ = QImage(k.size, QImage::Format_RGB32);
        const auto bytes = static_cast<quint64>(layer_.sizeInBytes());
        if (bytes != layerBytes_) {
            layerBytes_ = bytes;
            // FK-005: counted with the canvas's images (paint may run on the render thread: report on the UI
            // thread)
            QMetaObject::invokeMethod(this, [this] { reportBytes(); }, Qt::QueuedConnection);
        }
    }
    layer_.setDevicePixelRatio(k.dpr);
    QPainter lp(&layer_);
    lp.setRenderHint(QPainter::Antialiasing, antialiasing());
    paintLayer(&lp);
    layerKey_ = k;
    layerValid_ = true;
    ++stats_.layerBuilds;
}

void ScanCanvas::paintContent(QPainter* p) {
    updateLayer(layerKey());
    p->save();
    p->setRenderHint(QPainter::SmoothPixmapTransform, false);
    p->drawImage(QPointF(0, 0), layer_); // device pixel for device pixel
    p->restore();
    // a drag frame: only the dragged print's overlays are drawn (the others are in the layer)
    if (overlays_ && dragging_) drawOverlays(p, OverlaySet::dragged);
    drawGlareMarks(p);
}

void ScanCanvas::paintLayer(QPainter* p) {
    paintScanLayer(p);
    drawCompareDivider(p);
    if (overlays_) drawOverlays(p, dragging_ ? OverlaySet::allButDragged : OverlaySet::all);
}

void ScanCanvas::paintScanLayer(QPainter* p) {
    p->fillRect(QRectF(0, 0, width() + 1, height() + 1), surround_); // + 1: the layer's last device pixel
    if (pyramid_.empty()) return;
    const bool pixelExact = scale_ * dpr() >= 0.999;
    // proxy level: the smallest image that still has ≥ 1 source pixel per ~1.5 screen pixels
    const double k = scale_ * dpr() * proxyScale_; // device px per proxy px
    int L = 0;
    while (L + 1 < static_cast<int>(pyramid_.size()) && k * std::pow(2.0, L + 1) <= 1.5)
        ++L;
    const QImage& img = pyramid_[static_cast<size_t>(L)];
    const double lvl = proxyScale_ * std::pow(2.0, L); // scan px per level px
    // images are drawn in scan coordinates under the view transform (UX-04: turned by quarter turns)
    const QRectF vis = scanRectOf(QRectF(0, 0, width(), height()));
    // 2 level pixels past the view: smooth sampling never meets the source rectangle's edge inside the view,
    // so strips drawn after a pan (U038c) match the pixels kept from before
    QRectF src(std::floor(vis.left() / lvl) - 2, std::floor(vis.top() / lvl) - 2, 0, 0);
    src.setRight(std::ceil(vis.right() / lvl) + 2);
    src.setBottom(std::ceil(vis.bottom() / lvl) + 2);
    src = src.intersected(QRectF(0, 0, img.width(), img.height()));
    p->setRenderHint(QPainter::SmoothPixmapTransform, !pixelExact);
    p->save();
    p->setTransform(viewTransform(), true);
    if (!src.isEmpty())
        p->drawImage(QRectF(src.left() * lvl, src.top() * lvl, src.width() * lvl, src.height() * lvl), img,
                     src);
    if (!detail_.isNull()) p->drawImage(detailRect_, detail_);
    p->restore();
    // Composite mode: graded image inside the real frame (split: Original left, Composite right — on screen)
    if (mode_ == QLatin1String("composite") && app_ && !showOriginal_) {
        const QImage comp = app_->compositePreview(app_->currentItemId().toStdString());
        const fk::Shape* outer = currentShape(true);
        if (!comp.isNull() && outer) {
            const fk::RectI bi = fk::boundingRect(*outer);
            const QRectF box(static_cast<double>(bi.x), static_cast<double>(bi.y), static_cast<double>(bi.w),
                             static_cast<double>(bi.h));
            const QRectF dst = screenRect(box);
            p->save();
            if (compare_) {
                const double x = dst.left() + comparePos_ * dst.width();
                p->setClipRect(QRectF(QPointF(x, dst.top()), dst.bottomRight()));
            }
            p->setRenderHint(QPainter::SmoothPixmapTransform, true);
            p->setTransform(viewTransform(), true);
            // as for the scan: the smallest copy that still has one pixel for 1.5 screen pixels
            const double perPixel = scale_ * dpr() * box.width() / comp.width();
            int level = 0;
            while (perPixel * std::pow(2.0, level + 1) <= 1.5 &&
                   (std::min(comp.width(), comp.height()) >> (level + 1)) >= 2)
                ++level;
            p->drawImage(box, compositeLevel(comp, level));
            p->restore();
        }
    }
    // Full Print / Image Area modes: dim everything outside the boundary being looked at
    if ((mode_ == QLatin1String("print") || mode_ == QLatin1String("image")) && app_) {
        const fk::Shape* s = currentShape(mode_ == QLatin1String("print"));
        if (s) {
            // the scan outside the boundary is dimmed, never the surround: the surround keeps the chosen
            // colour (F17 A19; the whole item was dimmed before, the surround drew at half its brightness)
            QPainterPath all;
            const QRectF scanOnScreen =
                screenRect(QRectF(0, 0, static_cast<double>(scanW_), static_cast<double>(scanH_)));
            all.addRect(scanOnScreen.intersected(QRectF(-4, -4, width() + 8, height() + 8)));
            QPainterPath hole;
            if (s->kind == fk::ShapeKind::quad) {
                hole.addPolygon(quadPoly(s->quad, [this](fk::Vec2 v) { return toScreen(v); }));
            } else {
                QPainterPath e;
                e.addEllipse(QPointF(0, 0), s->ellipse.rx, s->ellipse.ry);
                QTransform t;
                t.translate(s->ellipse.c.x, s->ellipse.c.y);
                t.rotate(qRadiansToDegrees(s->ellipse.angleRad));
                hole = viewTransform().map(t.map(e));
            }
            hole.closeSubpath();
            p->fillPath(all.subtracted(hole), QColor(0, 0, 0, 128));
        }
    }
}

const QImage& ScanCanvas::compositeLevel(const QImage& comp, int level) {
    if (level > 0 && compositeLevel_ == level && compositeLevelOf_ == comp.cacheKey())
        return compositeLevelImage_;
    compositeLevelImage_ = level > 0 ? comp : QImage();
    for (int i = 0; i < level; ++i)
        compositeLevelImage_ =
            compositeLevelImage_.scaled(compositeLevelImage_.width() / 2, compositeLevelImage_.height() / 2,
                                        Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    compositeLevel_ = level;
    compositeLevelOf_ = comp.cacheKey();
    // FK-005: the reduced copy counts (level 0 is the controller's picture, shared); as in updateLayer, paint
    // may run on the render thread
    const auto bytes = static_cast<quint64>(compositeLevelImage_.sizeInBytes());
    if (bytes != compositeLevelBytes_) {
        compositeLevelBytes_ = bytes;
        QMetaObject::invokeMethod(this, [this] { reportBytes(); }, Qt::QueuedConnection);
    }
    return level > 0 ? compositeLevelImage_ : comp;
}

void ScanCanvas::drawCompareDivider(QPainter* p) {
    // Composite compare split: the divider and its knob (theme chrome; the line is a mark on the image)
    if (mode_ != QLatin1String("composite") || !compare_ || showOriginal_ || !app_) return;
    if (app_->compositePreview(app_->currentItemId().toStdString()).isNull()) return;
    const fk::Shape* outer = currentShape(true);
    if (!outer) return;
    const fk::RectI bi = fk::boundingRect(*outer);
    const QRectF dst = screenRect(QRectF(static_cast<double>(bi.x), static_cast<double>(bi.y),
                                         static_cast<double>(bi.w), static_cast<double>(bi.h)));
    const double x = dst.left() + comparePos_ * dst.width();
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    p->setPen(QPen(QColor(0, 0, 0, 153), 3));
    p->drawLine(QPointF(x, dst.top()), QPointF(x, dst.bottom()));
    p->setPen(QPen(markColor_, 1));
    p->drawLine(QPointF(x, dst.top()), QPointF(x, dst.bottom()));
    const QPointF c(x, dst.center().y());
    p->setBrush(chromeFill_);
    p->setPen(QPen(chromeLine_, 1));
    p->drawEllipse(c, 14, 14);
    p->setPen(QPen(chromeText_, 1.5));
    p->drawLine(c + QPointF(-3, -5), c + QPointF(-7, 0));
    p->drawLine(c + QPointF(-7, 0), c + QPointF(-3, 5));
    p->drawLine(c + QPointF(3, -5), c + QPointF(7, 0));
    p->drawLine(c + QPointF(7, 0), c + QPointF(3, 5));
    p->restore();
}

fk::Ellipse ScanCanvas::draggedMark() const {
    const fk::Vec2 a = toScan(pressPos_), b = toScan(lastPos_);
    return {(a + b) * 0.5, std::abs(a.x - b.x) / 2, std::abs(a.y - b.y) / 2, 0};
}

void ScanCanvas::drawGlareMarks(QPainter* p) {
    if (tool_ != QLatin1String("glare") || !app_ || pyramid_.empty()) return;
    p->setRenderHint(QPainter::Antialiasing, true);
    QPen pen(accentColor_, 2);
    for (const fk::Ellipse& e : app_->canvasScan().glareMarks.places)
        drawShape(p, fk::Shape::fromEllipse(e), pen, false);
    pen.setDashPattern({4, 3});
    if (marking_) drawShape(p, fk::Shape::fromEllipse(draggedMark()), pen, false);
}

void ScanCanvas::finishMark() {
    const std::string scan = scanId_.toStdString();
    const QPointF by = lastPos_ - pressPos_;
    if (std::abs(by.x()) >= kSmallestMark && std::abs(by.y()) >= kSmallestMark) {
        app_->addGlareMark(scan, draggedMark());
        return;
    }
    if (std::hypot(by.x(), by.y()) >= kSmallestMark) return; // neither a click nor an area
    const auto marks = app_->canvasScan().glareMarks.places;
    for (size_t i = marks.size(); i-- > 0;)
        if (fk::contains(fk::Shape::fromEllipse(marks[i]), toScan(pressPos_))) {
            app_->removeGlareMark(scan, i);
            return;
        }
}

QRectF ScanCanvas::overlayBounds(const fk::Shape& outer, const fk::Shape& inner) const {
    auto bounds = [&](const fk::Shape& sh) {
        const fk::RectD b = fk::boundsOf(sh);
        return screenRect(QRectF(QPointF(b.x0, b.y0), QPointF(b.x1, b.y1)));
    };
    // outline + halo, handles, inward ticks, the label capsule and the state marks all lie within 40 px
    return bounds(outer).united(bounds(inner)).adjusted(-40, -40, 40, 40);
}

void ScanCanvas::drawShape(QPainter* p, const fk::Shape& s, const QPen& pen, bool ticks) const {
    QPen halo(QColor(0, 0, 0, 153), pen.widthF() + 2.0);
    halo.setCapStyle(Qt::FlatCap);
    halo.setJoinStyle(Qt::MiterJoin);
    auto draw = [&](const QPen& pn) {
        p->setPen(pn);
        p->setBrush(Qt::NoBrush);
        if (s.kind == fk::ShapeKind::quad) {
            // U038c: four lines, not a polygon — QPainter strokes antialiased lines on its fast scanline path
            // (a stroked polygon goes through the general path filler: ≈ 10× slower for a print filling the
            // view). Each edge, flat-capped, is moved forward by half the pen width so that it covers its end
            // corner and the next edge starts beyond it: the corner is drawn once, as a miter join would be
            // (translucent pens drawn twice there would darken it).
            const double w = pn.widthF();
            QLineF edges[4];
            for (int i = 0; i < 4; ++i) {
                const QPointF a = toScreen(s.quad.p[i]), b = toScreen(s.quad.p[(i + 1) % 4]);
                const double len = std::hypot(b.x() - a.x(), b.y() - a.y());
                const QPointF ahead = len > 1e-9 ? (b - a) / len * (w / 2) : QPointF();
                edges[i] = QLineF(a + ahead, b + ahead);
            }
            QPen flat(pn);
            flat.setCapStyle(Qt::FlatCap);
            p->setPen(flat);
            p->drawLines(edges, 4);
            p->setPen(pn);
            if (ticks) {
                // inward corner ticks: Inner differs from Outer by shape, not only by colour (CONTRACT §4)
                const fk::Vec2 c = fk::centroid(s);
                for (const auto& q : s.quad.p) {
                    const QPointF a = toScreen(q);
                    const QPointF d = toScreen(c) - a;
                    const double len = std::hypot(d.x(), d.y());
                    if (len > 1) p->drawLine(a, a + d / len * 8.0);
                }
            }
        } else {
            const auto& e = s.ellipse;
            p->save();
            p->translate(toScreen(e.c));
            p->rotate(qRadiansToDegrees(e.angleRad) + 90.0 * rotation_);
            p->drawEllipse(QPointF(0, 0), e.rx * scale_, e.ry * scale_);
            if (ticks) {
                for (int k = 0; k < 4; ++k) {
                    const double t = k * M_PI / 2;
                    const QPointF on(std::cos(t) * e.rx * scale_, std::sin(t) * e.ry * scale_);
                    const double len = std::hypot(on.x(), on.y());
                    if (len > 1) p->drawLine(on, on - on / len * 8.0);
                }
            }
            p->restore();
        }
    };
    draw(halo);
    draw(pen);
}

void ScanCanvas::drawOverlays(QPainter* p, OverlaySet which) {
    if (!app_) return;
    const auto cs = app_->canvasScan();
    const std::string cur = app_->currentItemId().toStdString();
    p->setRenderHint(QPainter::Antialiasing, true);
    QFont f = p->font();
    f.setPixelSize(11);
    f.setWeight(QFont::DemiBold);
    p->setFont(f);
    for (const fk::ItemRecord* it : cs.items) {
        const bool dragged = dragging_ && it->itemId == dragItem_;
        if ((which == OverlaySet::dragged && !dragged) || (which == OverlaySet::allButDragged && dragged))
            continue;
        const bool isCur = it->itemId == cur;
        const bool low = !it->reviewed && it->confidence < fk::kLowConfidence;
        const bool relinked = std::any_of(it->edits.begin(), it->edits.end(),
                                          [](const fk::EditVersion& e) { return !e.relinkedPath.empty(); });
        fk::Shape outer = it->outer, inner = it->inner;
        if (dragging_ && it->itemId == dragItem_) (dragOuter_ ? outer : inner) = dragShape_;
        // A print whose card runs out of the photo has an estimated outline: only its picture is boxed (Scott
        // 2026-12-25), unless the outline is being edited.
        const bool frameCutOff = fk::outlineEstimated(*it);
        const bool showOuter = !frameCutOff || (isCur && tool_ == QLatin1String("outer"));
        // outer
        QPen po(low                                             ? kLow
                : it->outerSource == fk::BoundarySource::manual ? kManual
                                                                : kOuter,
                isCur ? 3.0 : 2.0);
        po.setColor(QColor(po.color().red(), po.color().green(), po.color().blue(), 230));
        if (low)
            po.setDashPattern({8, 3, 2, 3});
        else if (it->outerSource == fk::BoundarySource::manual)
            po.setDashPattern({6, 4});
        if (it->excluded) po.setColor(QColor(160, 160, 160, 160));
        if (showOuter) drawShape(p, outer, po, false);
        // inner
        QPen pi(low                                             ? kLow
                : it->innerSource == fk::BoundarySource::manual ? kManual
                : relinked                                      ? kRelinked
                                                                : kInner,
                isCur ? 2.5 : 1.5);
        pi.setColor(QColor(pi.color().red(), pi.color().green(), pi.color().blue(), 230));
        if (low)
            pi.setDashPattern({8, 3, 2, 3});
        else if (it->innerSource == fk::BoundarySource::manual)
            pi.setDashPattern({6, 4});
        if (it->excluded) pi.setColor(QColor(160, 160, 160, 160));
        drawShape(p, inner, pi, true);
        // label capsule + state marks
        // the label sits at the corner that is top-left on screen (the view may be turned, UX-04)
        QPointF tl = toScreen(outer.quad.p[0]);
        for (const auto& c : outer.quad.p)
            if (const QPointF q = toScreen(c); q.x() + q.y() < tl.x() + tl.y()) tl = q;
        const QString label = QString::fromStdString(it->label);
        // W-13 (#81): the current print's handles are never drawn over its label (a selected corner hid
        // "P01")
        const std::vector<HandleBox> handles =
            isCur && !it->excluded ? handleBoxes(outer, inner) : std::vector<HandleBox>{};
        const QRectF lab = labelRectAt(tl, handles);
        p->setPen(Qt::NoPen);
        p->setBrush(chromeFill_);
        p->drawRoundedRect(lab, 9, 9);
        p->setPen(chromeText_);
        p->drawText(lab, Qt::AlignCenter, label);
        if (low) {
            QPolygonF tri;
            // at the corner, or beside the label when it moved outside above it
            const QPointF o = lab.top() < tl.y() ? lab.topRight() + QPointF(4, 2) : tl + QPointF(-4, -20);
            tri << o + QPointF(7, 0) << o + QPointF(14, 13) << o + QPointF(0, 13);
            p->setPen(QPen(QColor(0, 0, 0, 153), 1));
            p->setBrush(kLow);
            p->drawPolygon(tri);
            p->setPen(QPen(markColor_, 1.5));
            p->drawLine(o + QPointF(7, 4), o + QPointF(7, 8.5));
            p->drawPoint(o + QPointF(7, 11));
        }
        if (relinked) {
            const fk::RectD ib = fk::boundsOf(inner);
            const QRectF sr = screenRect(QRectF(QPointF(ib.x0, ib.y0), QPointF(ib.x1, ib.y1)));
            const QPointF o = sr.topRight() + QPointF(4, -18);
            p->setBrush(Qt::NoBrush);
            p->setPen(QPen(kRelinked, 2));
            p->drawEllipse(QRectF(o, QSizeF(8, 8)));
            p->drawEllipse(QRectF(o + QPointF(6, 6), QSizeF(8, 8)));
        }
        // handles of the current item
        for (const HandleBox& h : handles) {
            p->setPen(QPen(Qt::black, 1));
            p->setBrush(h.selected ? accentColor_ : markColor_);
            p->drawRect(h.rect);
        }
    }
}

std::vector<ScanCanvas::HandleBox> ScanCanvas::handleBoxes(const fk::Shape& outer,
                                                           const fk::Shape& inner) const {
    std::vector<HandleBox> out;
    const bool outerTool = tool_ == QLatin1String("select") || tool_ == QLatin1String("outer");
    const bool innerTool = tool_ == QLatin1String("inner");
    if ((!outerTool && !innerTool) || outerHidden()) return out;
    auto add = [&](QPointF c, double s, fk::EditHandle k, int idx, bool o) {
        const bool sel = handle_ && handle_->kind == k && handle_->index == idx && handle_->outer == o;
        out.push_back({QRectF(c.x() - s / 2, c.y() - s / 2, s, s), sel});
    };
    const fk::Shape& s = outerTool ? outer : inner;
    const bool o = outerTool;
    if (s.kind == fk::ShapeKind::quad) {
        for (int i = 0; i < 4; ++i) {
            add(toScreen(s.quad.p[i]), 9, fk::EditHandle::corner, i, o);
            add(toScreen((s.quad.p[i] + s.quad.p[(i + 1) % 4]) * 0.5), 7, fk::EditHandle::edge, i, o);
        }
    } else {
        const auto& e = s.ellipse;
        add(toScreen(e.c), 9, fk::EditHandle::center, 0, o);
        // on the rotated axes (UX-03): the handles sit on the outline whatever its angle
        add(toScreen(fk::ellipseHandle(e, true)), 7, fk::EditHandle::radiusX, 0, o);
        add(toScreen(fk::ellipseHandle(e, false)), 7, fk::EditHandle::radiusY, 0, o);
    }
    return out;
}

QRectF ScanCanvas::labelRectAt(QPointF topLeft, const std::vector<HandleBox>& handles) {
    const QSizeF size(30, 18);
    auto clear = [&](const QRectF& r) {
        const QRectF room = r.adjusted(-1, -1, 1, 1); // a little air between a handle and the capsule
        return std::none_of(handles.begin(), handles.end(),
                            [&](const HandleBox& h) { return h.rect.intersects(room); });
    };
    // inside the corner first (as before), then further in, then outside above it (all within the 40 px of
    // overlayBounds)
    const QPointF tries[] = {{6, 6}, {6, 14}, {16, 6}, {16, 16}, {28, 6}, {6, 26}, {0, -24}};
    for (const QPointF& d : tries)
        if (const QRectF r(topLeft + d, size); clear(r)) return r;
    return QRectF(topLeft + QPointF(6, 6), size);
}

QVariantMap ScanCanvas::currentOverlayLayout() const {
    if (!app_) return {};
    const auto cs = app_->canvasScan();
    const std::string cur = app_->currentItemId().toStdString();
    for (const fk::ItemRecord* it : cs.items) {
        if (it->itemId != cur) continue;
        QPointF tl = toScreen(it->outer.quad.p[0]);
        for (const auto& c : it->outer.quad.p)
            if (const QPointF q = toScreen(c); q.x() + q.y() < tl.x() + tl.y()) tl = q;
        const auto handles = it->excluded ? std::vector<HandleBox>{} : handleBoxes(it->outer, it->inner);
        QVariantList hl;
        for (const HandleBox& h : handles)
            hl << h.rect;
        return {{QStringLiteral("label"), labelRectAt(tl, handles)}, {QStringLiteral("handles"), hl}};
    }
    return {};
}

QImage ScanCanvas::grab() {
    const double d = dpr();
    QImage img(qCeil(width() * d), qCeil(height() * d), QImage::Format_RGB32);
    img.setDevicePixelRatio(d);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, antialiasing());
    paintContent(&p);
    return img;
}

QImage ScanCanvas::grabUncached() {
    const double d = dpr();
    QImage img(qCeil(width() * d), qCeil(height() * d), QImage::Format_RGB32);
    img.setDevicePixelRatio(d);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, antialiasing());
    paintScanLayer(&p);
    drawCompareDivider(&p);
    if (overlays_) drawOverlays(&p, OverlaySet::all);
    drawGlareMarks(&p);
    return img;
}

// ---- interaction ------------------------------------------------------------------------------------------

std::optional<ScanCanvas::Handle> ScanCanvas::hitHandle(QPointF pos) const {
    const bool outerTool = tool_ == QLatin1String("select") || tool_ == QLatin1String("outer");
    const bool innerTool = tool_ == QLatin1String("inner");
    if ((!outerTool && !innerTool) || outerHidden()) return std::nullopt;
    const fk::Shape* s = currentShape(outerTool);
    if (!s) return std::nullopt;
    auto near = [&](fk::Vec2 v) {
        const QPointF q = toScreen(v);
        return std::abs(q.x() - pos.x()) <= kHandleHit && std::abs(q.y() - pos.y()) <= kHandleHit;
    };
    if (s->kind == fk::ShapeKind::quad) {
        for (int i = 0; i < 4; ++i)
            if (near(s->quad.p[i])) return Handle{fk::EditHandle::corner, i, outerTool};
        for (int i = 0; i < 4; ++i)
            if (near((s->quad.p[i] + s->quad.p[(i + 1) % 4]) * 0.5))
                return Handle{fk::EditHandle::edge, i, outerTool};
    } else {
        const auto& e = s->ellipse;
        if (near(fk::ellipseHandle(e, true))) return Handle{fk::EditHandle::radiusX, 0, outerTool};
        if (near(fk::ellipseHandle(e, false))) return Handle{fk::EditHandle::radiusY, 0, outerTool};
        if (near(e.c)) return Handle{fk::EditHandle::center, 0, outerTool};
    }
    // inside the shape with an edit tool: move the whole boundary
    if (tool_ != QLatin1String("select") && fk::contains(*s, toScan(pos)))
        return Handle{fk::EditHandle::move, 0, outerTool};
    return std::nullopt;
}

void ScanCanvas::applyDrag(QPointF pos) {
    if (!handle_) return;
    // one geometry for the canvas and the stored boundary: fk::editShape (RFC-0002 §Editing). Shift held:
    // corners keep the rectangle (aspect, right angles, rotation), moves lock to an axis, radii scale
    // together.
    const fk::Vec2 d = toScan(pos) - toScan(pressPos_);
    // U038c: only the dragged print's overlays change — repaint the screen area they covered and cover now
    const fk::Shape before = dragShape_;
    if (auto s = fk::editShape(dragStart_, {handle_->kind, handle_->index, d, constrain_}))
        dragShape_ = *s; // otherwise keep the last valid shape
    const fk::ItemRecord* it = app_ ? app_->item(dragItem_) : nullptr;
    if (!it) {
        update();
        return;
    }
    auto area = [&](const fk::Shape& sh) {
        return dragOuter_ ? overlayBounds(sh, it->inner) : overlayBounds(it->outer, sh);
    };
    update(area(before).united(area(dragShape_)).toAlignedRect());
}

void ScanCanvas::nudge(int dx, int dy) {
    if (!handle_ || !app_ || dragging_) return;
    const fk::Shape* start = currentShape(handle_->outer);
    if (!start) return;
    // arrows move the selected handle freely (Shift = 10 px steps, never the constraint), in screen
    // directions: with a turned view (UX-04) → is still "right" on screen
    const fk::Vec2 d =
        dispInv_.apply({static_cast<double>(dx), static_cast<double>(dy)}) - dispInv_.apply({0, 0});
    const auto s = fk::editShape(*start, {handle_->kind, handle_->index, d, false});
    if (s) app_->commitShape(app_->currentItemId().toStdString(), handle_->outer, *s);
}

void ScanCanvas::mousePressEvent(QMouseEvent* e) {
    forceActiveFocus(Qt::MouseFocusReason);
    pressPos_ = lastPos_ = e->position();
    if (e->button() == Qt::RightButton) return; // the context menu opens on release (mouseReleaseEvent)
    if (e->button() == Qt::MiddleButton || tool_ == QLatin1String("hand") || space_) {
        panning_ = true;
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (e->button() != Qt::LeftButton || !app_) return;
    if (tool_ == QLatin1String("glare")) {
        marking_ = hasImage();
        return;
    }
    if (compare_ && mode_ == QLatin1String("composite")) {
        if (const fk::Shape* o = currentShape(true)) {
            const fk::RectI b = fk::boundingRect(*o);
            const QRectF sr = screenRect(QRectF(static_cast<double>(b.x), static_cast<double>(b.y),
                                                static_cast<double>(b.w), static_cast<double>(b.h)));
            const double x = sr.left() + comparePos_ * sr.width();
            if (std::abs(e->position().x() - x) < 12) {
                compareDrag_ = true;
                return;
            }
        }
    }
    if (auto h = hitHandle(e->position())) {
        setHandle(h);
        dragging_ = true;
        dragItem_ = app_->currentItemId().toStdString();
        dragOuter_ = h->outer;
        dragStart_ = dragShape_ = *currentShape(h->outer);
        constrain_ = e->modifiers() & Qt::ShiftModifier;
        update();
        return;
    }
    // click on a print selects it
    const fk::Vec2 q = toScan(e->position());
    const auto cs = app_->canvasScan();
    for (auto it = cs.items.rbegin(); it != cs.items.rend(); ++it)
        if (fk::contains((*it)->outer, q)) {
            const bool toggle = e->modifiers() & (Qt::ControlModifier | Qt::MetaModifier);
            app_->selectItem(QString::fromStdString((*it)->itemId), e->modifiers() & Qt::ShiftModifier,
                             toggle);
            Q_EMIT itemClicked(QString::fromStdString((*it)->itemId));
            setHandle(std::nullopt);
            update();
            return;
        }
    setHandle(std::nullopt);
    panning_ = !atFit_;
    if (panning_) setCursor(Qt::ClosedHandCursor);
    update();
}

void ScanCanvas::mouseMoveEvent(QMouseEvent* e) {
    const QPointF pos = e->position();
    if (marking_) {
        update();
    } else if (dragging_) {
        constrain_ = e->modifiers() & Qt::ShiftModifier;
        applyDrag(pos);
    } else if (panning_) {
        setView(scale_, offset_ + (pos - lastPos_));
    } else if (compareDrag_) {
        if (const fk::Shape* o = currentShape(true)) {
            const fk::RectI b = fk::boundingRect(*o);
            const QRectF sr = screenRect(QRectF(static_cast<double>(b.x), static_cast<double>(b.y),
                                                static_cast<double>(b.w), static_cast<double>(b.h)));
            setComparePos((pos.x() - sr.left()) / std::max(1.0, sr.width()));
        }
    }
    lastPos_ = pos;
}

void ScanCanvas::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() == Qt::RightButton) {
        // F17 A19: the canvas context menu (QML) — the surround choice when no print is under the pointer.
        // On release, so the release cannot pick the menu item that opened under the pointer; a right
        // click during a left drag or pan ends nothing.
        if (dragging_ || panning_ || compareDrag_ || marking_) return;
        bool overPrint = false;
        if (app_ && hasImage()) {
            const fk::Vec2 q = toScan(e->position());
            for (const fk::ItemRecord* it : app_->canvasScan().items)
                overPrint = overPrint || fk::contains(it->outer, q);
        }
        Q_EMIT contextMenuRequested(e->position(), overPrint);
        return;
    }
    if (marking_ && app_) {
        marking_ = false;
        lastPos_ = e->position();
        finishMark();
    } else if (dragging_ && app_) {
        constrain_ = e->modifiers() & Qt::ShiftModifier;
        applyDrag(e->position());
        dragging_ = false;
        // one complete drag = one undo step (a drag back to the start adds none)
        app_->commitShape(dragItem_, dragOuter_, dragShape_);
    }
    dragging_ = panning_ = compareDrag_ = false;
    unsetCursor();
    update();
}

void ScanCanvas::mouseUngrabEvent() {
    // the grab was taken away (window lost focus, a popup opened): nothing was completed
    cancelDrag();
    panning_ = compareDrag_ = false;
    unsetCursor();
}

void ScanCanvas::focusOutEvent(QFocusEvent* e) {
    cancelDrag();
    QQuickPaintedItem::focusOutEvent(e);
}

void ScanCanvas::keyPressEvent(QKeyEvent* e) {
    // pressing or releasing Shift mid-drag switches the constraint at once, without moving the mouse
    if (dragging_ && e->key() == Qt::Key_Shift) {
        constrain_ = true;
        applyDrag(lastPos_);
        e->accept();
        return;
    }
    if ((dragging_ || marking_) && e->key() == Qt::Key_Escape) {
        cancelDrag();
        e->accept();
        return;
    }
    QQuickPaintedItem::keyPressEvent(e);
}

void ScanCanvas::keyReleaseEvent(QKeyEvent* e) {
    if (dragging_ && e->key() == Qt::Key_Shift) {
        constrain_ = false;
        applyDrag(lastPos_);
        e->accept();
        return;
    }
    QQuickPaintedItem::keyReleaseEvent(e);
}

void ScanCanvas::mouseDoubleClickEvent(QMouseEvent* e) {
    if (tool_ == QLatin1String("glare") || hitHandle(e->position())) return;
    if (atFit_)
        zoomAround(1.0 / dpr(), e->position());
    else
        fit();
}

void ScanCanvas::wheelEvent(QWheelEvent* e) {
    const QPoint pd = e->pixelDelta();
    const QPoint ad = e->angleDelta();
    const bool zoomMod = e->modifiers() & (Qt::ControlModifier | Qt::MetaModifier);
#if defined(Q_OS_MACOS)
    const bool zoom = zoomMod; // two-finger scroll pans; ⌘-scroll zooms
#else
    const bool zoom = zoomMod || (pd.isNull() && !(e->modifiers() & Qt::ShiftModifier)); // wheel zooms (F15)
#endif
    if (zoom) {
        const double steps = (ad.y() != 0 ? ad.y() : pd.y()) / 120.0;
        zoomAround(scale_ * std::pow(1.25, steps), e->position());
    } else if (!atFit_) {
        QPointF delta = !pd.isNull() ? QPointF(pd) : QPointF(ad) / 120.0 * 48.0;
        if (e->modifiers() & Qt::ShiftModifier && pd.isNull()) delta = QPointF(delta.y(), 0);
        setView(scale_, offset_ + delta);
    }
    e->accept();
}

void ScanCanvas::hoverMoveEvent(QHoverEvent* e) {
    if (tool_ == QLatin1String("hand") || space_) {
        setCursor(Qt::OpenHandCursor);
        return;
    }
    if (tool_ == QLatin1String("glare")) {
        setCursor(Qt::CrossCursor);
        return;
    }
    if (auto h = hitHandle(e->position())) {
        // Scott 2026-12-18: the resize arrow points the way the handle moves on screen (top/bottom edges:
        // up-down, left/right edges: left-right, tilted prints: the diagonal arrows)
        const auto directionCursor = [](QPointF dir) {
            const double a = std::fmod(std::atan2(dir.y(), dir.x()) * 180.0 / 3.14159265358979323846 + 360.0,
                                       180.0); // 0..180
            if (a < 22.5 || a >= 157.5) return Qt::SizeHorCursor;
            if (a < 67.5) return Qt::SizeFDiagCursor; // ↘ (screen y points down)
            if (a < 112.5) return Qt::SizeVerCursor;
            return Qt::SizeBDiagCursor;
        };
        const fk::Shape* s = currentShape(h->outer);
        switch (h->kind) {
        case fk::EditHandle::move:
        case fk::EditHandle::center:
            setCursor(Qt::SizeAllCursor);
            break;
        case fk::EditHandle::edge:
            if (s && s->kind == fk::ShapeKind::quad) {
                // the edge moves along its normal
                const QPointF a = toScreen(s->quad.p[h->index]), b = toScreen(s->quad.p[(h->index + 1) % 4]);
                setCursor(directionCursor(QPointF(-(b.y() - a.y()), b.x() - a.x())));
            } else {
                setCursor(Qt::SizeHorCursor);
            }
            break;
        case fk::EditHandle::radiusX:
        case fk::EditHandle::radiusY:
            if (s && s->kind == fk::ShapeKind::ellipse) {
                const QPointF c = toScreen(s->ellipse.c);
                const QPointF r = toScreen(fk::ellipseHandle(s->ellipse, h->kind == fk::EditHandle::radiusX));
                setCursor(directionCursor(r - c));
            } else {
                setCursor(Qt::SizeHorCursor);
            }
            break;
        default:
            setCursor(Qt::CrossCursor);
        }
    } else {
        unsetCursor();
    }
}

bool ScanCanvas::event(QEvent* e) {
    // M3: Esc mid-drag cancels the drag; the window's Escape shortcut (Select tool) is tried before key
    // delivery and must not take it
    if (e->type() == QEvent::ShortcutOverride && (dragging_ || marking_) &&
        static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape) {
        e->accept();
        return true;
    }
    if (e->type() == QEvent::NativeGesture) {
        auto* g = static_cast<QNativeGestureEvent*>(e);
        if (g->gestureType() == Qt::ZoomNativeGesture) {
            zoomAround(scale_ * (1.0 + g->value()), g->position());
            return true;
        }
        if (g->gestureType() == Qt::SmartZoomNativeGesture) {
            toggleFit();
            return true;
        }
    }
    return QQuickPaintedItem::event(e);
}

} // namespace fkapp
