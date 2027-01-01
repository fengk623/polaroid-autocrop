// Scan canvas (RFC-0011, CONTRACT-ui-core §4): proxy pyramid + on-demand full-resolution view, overlays
// drawn from core shapes, boundary editing. 100 % = one scan pixel per physical device pixel.
#pragma once

#include "fk/geometry.hpp"

#include <QElapsedTimer>
#include <QImage>
#include <QPointF>
#include <QQuickPaintedItem>
#include <QRectF>
#include <QTimer>
#include <QTransform>
#include <QVariantMap>

#include <optional>
#include <vector>

namespace fkapp {

class AppController;

class ScanCanvas : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QObject* app READ app WRITE setApp NOTIFY appChanged)
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY modeChanged) // scan, print, image, composite
    Q_PROPERTY(QString tool READ tool WRITE setTool NOTIFY
                   toolChanged) // select, hand, outer, inner, glare (marks reflections, RFC-0019)
    /// The boundary whose handles the tool edits: "outer", "inner" or "" (hand) — shown on the canvas
    /// (UX-03).
    Q_PROPERTY(QString editTarget READ editTarget NOTIFY toolChanged)
    /// A handle is selected: arrow keys nudge it instead of stepping through prints and scans.
    Q_PROPERTY(bool handleActive READ handleActive NOTIFY handleChanged)
    Q_PROPERTY(bool showOverlays READ showOverlays WRITE setShowOverlays NOTIFY showOverlaysChanged)
    Q_PROPERTY(bool compare READ compare WRITE setCompare NOTIFY compareChanged)
    Q_PROPERTY(bool showOriginal READ showOriginal WRITE setShowOriginal NOTIFY compareChanged)
    Q_PROPERTY(double comparePos READ comparePos WRITE setComparePos NOTIFY compareChanged)
    Q_PROPERTY(double zoomPercent READ zoomPercent NOTIFY viewChanged)
    Q_PROPERTY(bool atFit READ atFit NOTIFY viewChanged)
    Q_PROPERTY(QString badge READ badge NOTIFY badgeChanged)
    Q_PROPERTY(QString status READ status NOTIFY badgeChanged)
    Q_PROPERTY(bool hasImage READ hasImage NOTIFY badgeChanged) ///< a scan is shown
    Q_PROPERTY(bool spaceHeld READ spaceHeld WRITE setSpaceHeld NOTIFY toolChanged)
    Q_PROPERTY(QRectF navigatorView READ navigatorView NOTIFY viewChanged)
    Q_PROPERTY(QColor surroundColor READ surroundColor WRITE setSurroundColor NOTIFY surroundChanged)
    // U038c: canvas chrome from the QML Theme (CanvasArea.qml), both themes; the overlay colours stay the
    // CONTRACT-ui-core §4 values
    Q_PROPERTY(
        QColor chromeFill READ chromeFill WRITE setChromeFill NOTIFY chromeChanged) ///< label capsule, knob
    Q_PROPERTY(
        QColor chromeText READ chromeText WRITE setChromeText NOTIFY chromeChanged) ///< label text, chevrons
    Q_PROPERTY(QColor chromeLine READ chromeLine WRITE setChromeLine NOTIFY chromeChanged) ///< knob outline
    Q_PROPERTY(
        QColor accentColor READ accentColor WRITE setAccentColor NOTIFY chromeChanged) ///< selected handle
    Q_PROPERTY(
        QColor markColor READ markColor WRITE setMarkColor NOTIFY chromeChanged) ///< handles, divider, ! mark
    /// FK-011 (self-test): the display profile the full-resolution patch on screen was converted for.
    Q_PROPERTY(QString detailProfile READ detailProfile NOTIFY badgeChanged)

  public:
    explicit ScanCanvas(QQuickItem* parent = nullptr);

    QObject* app() const;
    void setApp(QObject* a);
    QString mode() const { return mode_; }
    void setMode(const QString& m);
    QString tool() const { return tool_; }
    void setTool(const QString& t);
    QString editTarget() const;
    bool handleActive() const { return handle_.has_value(); }
    bool showOverlays() const { return overlays_; }
    void setShowOverlays(bool v);
    bool compare() const { return compare_; }
    void setCompare(bool v);
    bool showOriginal() const { return showOriginal_; }
    void setShowOriginal(bool v);
    double comparePos() const { return comparePos_; }
    void setComparePos(double v);
    double zoomPercent() const;
    bool atFit() const { return atFit_; }
    QString badge() const { return badge_; }
    bool hasImage() const { return !pyramid_.empty(); }
    QString status() const { return status_; }
    bool spaceHeld() const { return space_; }
    void setSpaceHeld(bool v);
    QRectF navigatorView() const; ///< visible part of the content, relative 0..1
    QColor surroundColor() const { return surround_; }
    void setSurroundColor(const QColor& c);
    QColor chromeFill() const { return chromeFill_; }
    void setChromeFill(const QColor& c) { setChrome(chromeFill_, c); }
    QColor chromeText() const { return chromeText_; }
    void setChromeText(const QColor& c) { setChrome(chromeText_, c); }
    QColor chromeLine() const { return chromeLine_; }
    void setChromeLine(const QColor& c) { setChrome(chromeLine_, c); }
    QColor accentColor() const { return accentColor_; }
    void setAccentColor(const QColor& c) { setChrome(accentColor_, c); }
    QColor markColor() const { return markColor_; }
    void setMarkColor(const QColor& c) { setChrome(markColor_, c); }

    Q_INVOKABLE void fit();
    Q_INVOKABLE void zoomTo(double percent);
    Q_INVOKABLE void zoomStep(int dir);
    Q_INVOKABLE void toggleFit();
    Q_INVOKABLE void centerOnRelative(double rx, double ry);
    Q_INVOKABLE void nudge(int dx, int dy);
    /// UX-03: switches the edited boundary (Outer ↔ Inner; from Select or Hand to Inner). Refused while a
    /// drag is in progress.
    Q_INVOKABLE bool switchBoundary();
    /// Scan coordinates → this item's coordinates (self-test input at handle positions).
    Q_INVOKABLE QPointF mapFromScan(double x, double y) const { return toScreen({x, y}); }
    /// Renders the current view into an image (self-test snapshots).
    Q_INVOKABLE QImage grab();
    /// The same view drawn without the cached scan layer (self-test: the cache changes no pixel).
    Q_INVOKABLE QImage grabUncached();
    /// U038c measurement hook: paints since the last reset — count, lastMs, maxMs, totalMs, and how many of
    /// them rebuilt the scan layer (layerBuilds) or scrolled it (layerScrolls).
    Q_INVOKABLE QVariantMap paintStats() const;
    Q_INVOKABLE void resetPaintStats();
    /// W-13 (#81) self-test hook: the current print's label capsule and its edit handles on screen, as drawn
    /// — {label: QRectF, handles: [QRectF…]}; empty without a current print.
    Q_INVOKABLE QVariantMap currentOverlayLayout() const;

    void paint(QPainter* p) override;

  Q_SIGNALS:
    void appChanged();
    void modeChanged();
    void toolChanged();
    void showOverlaysChanged();
    void compareChanged();
    void viewChanged();
    void badgeChanged();
    void handleChanged();
    void chromeChanged();
    void surroundChanged();
    /// right button pressed at `pos`; `overPrint`: on a print's outer boundary (F17 A19: else the surround
    /// menu)
    void contextMenuRequested(QPointF pos, bool overPrint);
    void itemClicked(const QString& itemId);

  protected:
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void mouseUngrabEvent() override;
    void keyPressEvent(QKeyEvent* e) override;
    void keyReleaseEvent(QKeyEvent* e) override;
    void focusOutEvent(QFocusEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void hoverMoveEvent(QHoverEvent* e) override;
    bool event(QEvent* e) override;
    void geometryChange(const QRectF& n, const QRectF& o) override;

  private:
    struct Handle {
        fk::EditHandle kind;
        int index = 0;
        bool outer = true;
    };

    void onScanImage(const QString& scanId);
    void onGeometry(const QString& itemId);
    void rebuildPyramid();
    /// #203: the composite preview halved `level` times (bilinear drawing reads 2 x 2 px: a picture drawn
    /// much smaller than it is would show patterns that are not in it). Only the last one asked for is kept.
    const QImage& compositeLevel(const QImage& comp, int level);
    void reportBytes();         ///< FK-005: pyramid levels and the full-resolution patch → the cache budget
    QRectF contentRect() const; ///< scan coordinates of what "fit" shows
    void setView(double scale, QPointF offset, bool fromFit = false);
    void clampView();
    // UX-04: the view shows the scan turned by `rotation_` quarter turns. Boundaries stay in scan
    // coordinates; the display mapping D (scan → turned scan) is applied once, here, then scale and offset.
    /// The edit handles drawn for `it` (the current print) with the active tool: centre, size, selected.
    struct HandleBox {
        QRectF rect;
        bool selected = false;
    };
    std::vector<HandleBox> handleBoxes(const fk::Shape& outer, const fk::Shape& inner) const;
    /// W-13: where the label capsule goes — inside the screen top-left corner, or the first place nearby
    /// that no handle covers (`handles` empty: always the corner).
    static QRectF labelRectAt(QPointF topLeft, const std::vector<HandleBox>& handles);
    QPointF toScreen(fk::Vec2 p) const {
        const fk::Vec2 d = disp_.apply(p);
        return {d.x * scale_ + offset_.x(), d.y * scale_ + offset_.y()};
    }
    fk::Vec2 toScan(QPointF p) const {
        return dispInv_.apply({(p.x() - offset_.x()) / scale_, (p.y() - offset_.y()) / scale_});
    }
    /// screen → display (turned scan) coordinates
    QPointF toDisplay(QPointF p) const { return (p - offset_) / scale_; }
    /// scan → screen as a painter transform (images are drawn in scan coordinates under it)
    QTransform viewTransform() const;
    /// screen rectangle covered by a scan rectangle (axis-aligned: the view turns by quarter turns only)
    QRectF screenRect(const QRectF& scanRect) const { return viewTransform().mapRect(scanRect); }
    /// scan rectangle seen through a screen rectangle, clamped to the scan
    QRectF scanRectOf(const QRectF& screen) const;
    double dispW() const { return static_cast<double>((rotation_ & 1) ? scanH_ : scanW_); }
    double dispH() const { return static_cast<double>((rotation_ & 1) ? scanW_ : scanH_); }
    void updateDisplayMapping();
    double dpr() const;
    void scheduleDetail();
    void requestDetail();
    void updateBadge();
    std::optional<Handle> hitHandle(QPointF pos) const;
    /// #147: the outline of the current print is an estimate that is only shown with the Outer tool: with the
    /// Select tool it has no handles either.
    bool outerHidden() const;
    void applyDrag(QPointF pos);
    void setHandle(std::optional<Handle> h);
    void cancelDrag(); ///< an interrupted drag changes nothing
    const fk::Shape* currentShape(bool outer) const;
    // U038c: the frame (surround, scan image, full-resolution patch, composite, dim mask, compare divider and
    // the overlays of every print not being dragged) is drawn once into `layer_` at device resolution and
    // kept while its inputs (LayerKey) stay the same: a handle-drag frame blits it and draws the dragged
    // print's overlays only; a pan by whole device pixels shifts it and draws the uncovered strips.
    struct LayerKey {
        QSize size;
        double dpr = 0, scale = 0;
        QPointF offset;
        int rotation = 0;
        qint64 proxy = 0, detail = 0, composite = 0;
        QRectF detailRect;
        QString mode, item;
        bool showOriginal = false, compare = false;
        double comparePos = 0;
        std::optional<fk::Shape> outer, inner;
        QRgb surround = 0;
        QByteArray overlays; ///< overlaySignature()
        bool sameExceptOffset(const LayerKey& o) const;
    };
    LayerKey layerKey() const;
    QByteArray overlaySignature() const;
    void updateLayer(const LayerKey& k);
    void paintScanLayer(QPainter* p); ///< the scan image and what dims or replaces it, in item coordinates
    void paintLayer(QPainter* p);     ///< what the layer caches: the scan layer, divider, the still overlays
    void drawCompareDivider(QPainter* p);
    void drawGlareMarks(QPainter* p); ///< with the glare tool: the marked reflections and the one being drawn
    fk::Ellipse draggedMark() const;
    void finishMark(); ///< a drag adds a mark, a click removes the one under it
    void paintContent(QPainter* p);
    /// screen rectangle that the overlays of one print can cover (outline, halo, ticks, label, marks)
    QRectF overlayBounds(const fk::Shape& outer, const fk::Shape& inner) const;
    enum class OverlaySet { all, allButDragged, dragged };
    void drawOverlays(QPainter* p, OverlaySet which);
    void drawShape(QPainter* p, const fk::Shape& s, const QPen& pen, bool ticks) const;
    void zoomAround(double newScale, QPointF anchor);
    void setChrome(QColor& slot, const QColor& c) {
        if (slot == c) return;
        slot = c;
        Q_EMIT chromeChanged();
        update();
    }

    AppController* app_ = nullptr;
    QString mode_ = QStringLiteral("scan"), tool_ = QStringLiteral("select");
    bool overlays_ = true, compare_ = false, showOriginal_ = false, space_ = false, atFit_ = true;
    double comparePos_ = 0.5;
    QColor surround_{0x4D, 0x4D, 0x4D};
    // set from Theme by CanvasArea.qml; these defaults are the dark theme's values
    QColor chromeFill_{0x2A, 0x2A, 0x2A, 217}, chromeText_{0xED, 0xED, 0xED}, chromeLine_{0x3A, 0x3A, 0x3A},
        accentColor_{0x35, 0xB5, 0xA8}, markColor_{0xFF, 0xFF, 0xFF};

    // content
    QString scanId_;
    std::vector<QImage> pyramid_; ///< [0] = proxy, then halves
    int proxyScale_ = 1;
    int64_t scanW_ = 0, scanH_ = 0;
    int rotation_ = 0;        ///< UX-04: whole-scan view, quarter turns clockwise
    fk::Mat3 disp_, dispInv_; ///< scan → display and back

    // view
    double scale_ = 0.1;
    QPointF offset_;
    quint64 generation_ = 0;
    QString detailProfile() const { return detail_.isNull() ? QString() : detailProfile_; }
    QImage detail_;
    QString detailProfile_;
    QRectF detailRect_;
    quint64 detailGen_ = 0;
    bool detailPending_ = false;
    QTimer detailTimer_;
    QString badge_ = QStringLiteral("Preview"), status_;

    // interaction
    std::optional<Handle> handle_;
    bool dragging_ = false, panning_ = false, compareDrag_ = false, marking_ = false;
    QPointF pressPos_, lastPos_;
    fk::Shape dragShape_{}, dragStart_{};
    std::string dragItem_;
    bool dragOuter_ = true;
    bool constrain_ = false; ///< Shift held during the drag (UX-03)

    QImage layer_;
    LayerKey layerKey_;
    bool layerValid_ = false;
    quint64 layerBytes_ = 0;
    QImage compositeLevelImage_; ///< #203: see compositeLevel (none at level 0)
    int compositeLevel_ = 0;
    qint64 compositeLevelOf_ = 0; ///< cacheKey of the preview it was made from
    quint64 compositeLevelBytes_ = 0;

    // U038c paint statistics (measurement only)
    struct PaintStats {
        int count = 0, layerBuilds = 0, layerScrolls = 0;
        double lastMs = 0, maxMs = 0, totalMs = 0;
    } stats_;
};

} // namespace fkapp
