// FrameKeeper core — geometry (RFC-0002). Single source of truth for every boundary,
// mapping and mask used by canvas overlays, thumbnails, export and compositing.
//
// Coordinates: pixel (x,y) covers [x,x+1)×[y,y+1); its centre is (x+0.5, y+0.5); y points down.
#pragma once

#include "fk/common.hpp"

#include <array>
#include <cmath>
#include <optional>
#include <vector>

namespace fk {

struct Vec2 {
    double x = 0, y = 0;
    Vec2() = default;
    constexpr Vec2(double x_, double y_) : x(x_), y(y_) {}
    Vec2 operator+(Vec2 o) const { return {x + o.x, y + o.y}; }
    Vec2 operator-(Vec2 o) const { return {x - o.x, y - o.y}; }
    Vec2 operator*(double s) const { return {x * s, y * s}; }
    Vec2 operator/(double s) const { return {x / s, y / s}; }
    friend bool operator==(const Vec2&, const Vec2&) = default;
};
inline double dot(Vec2 a, Vec2 b) {
    return a.x * b.x + a.y * b.y;
}
inline double cross(Vec2 a, Vec2 b) {
    return a.x * b.y - a.y * b.x;
}
inline double norm(Vec2 a) {
    return std::sqrt(dot(a, a));
}
inline Vec2 normalized(Vec2 a) {
    const double n = norm(a);
    return n > 0 ? a / n : Vec2{0, 0};
}
inline Vec2 perp(Vec2 a) {
    return {-a.y, a.x};
} // rotate +90° (clockwise on screen, y down)

/// Corner order: clockwise on screen (y down), starting at the corner with the smallest x+y.
struct Quad {
    std::array<Vec2, 4> p{};
    friend bool operator==(const Quad&, const Quad&) = default;
};

struct Ellipse {
    Vec2 c{};
    double rx = 0, ry = 0;
    double angleRad = 0; ///< rotation of the rx axis, clockwise on screen
    friend bool operator==(const Ellipse&, const Ellipse&) = default;
};

/// Places of a photo marked as reflections by the user (RFC-0019), in scan coordinates.
struct GlareMarks {
    std::vector<Ellipse> places;
    double strength = 1; ///< the share of the reflected light found there that is taken away, 0–1
    [[nodiscard]] bool empty() const { return places.empty(); }
    friend bool operator==(const GlareMarks&, const GlareMarks&) = default;
};

enum class ShapeKind : int { quad = 0, ellipse = 1 };

struct Shape {
    ShapeKind kind = ShapeKind::quad;
    Quad quad{};
    Ellipse ellipse{};
    static Shape fromQuad(const Quad& q) { return Shape{ShapeKind::quad, q, {}}; }
    static Shape fromEllipse(const Ellipse& e) { return Shape{ShapeKind::ellipse, {}, e}; }
    friend bool operator==(const Shape&, const Shape&) = default;
};

struct RectD {
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    double width() const { return x1 - x0; }
    double height() const { return y1 - y0; }
};

/// Row-major 3×3 homogeneous matrix.
struct Mat3 {
    std::array<double, 9> m{1, 0, 0, 0, 1, 0, 0, 0, 1};
    static Mat3 identity() { return {}; }
    static Mat3 translate(double tx, double ty) { return Mat3{{1, 0, tx, 0, 1, ty, 0, 0, 1}}; }
    static Mat3 scale(double sx, double sy) { return Mat3{{sx, 0, 0, 0, sy, 0, 0, 0, 1}}; }
    /// Rotation by `a` radians, clockwise on screen (y down).
    static Mat3 rotate(double a) {
        const double c = std::cos(a), s = std::sin(a);
        return Mat3{{c, -s, 0, s, c, 0, 0, 0, 1}};
    }
    Mat3 operator*(const Mat3& o) const;
    Vec2 apply(Vec2 v) const;
    std::optional<Mat3> inverse() const;
    bool isAffine() const { return m[6] == 0 && m[7] == 0 && m[8] == 1; }
    friend bool operator==(const Mat3&, const Mat3&) = default;
};

// ---- shape helpers -------------------------------------------------------------------------
Quad normalizeQuad(const std::array<Vec2, 4>& corners);
/// A convex quad or an ellipse of more than one pixel, with every place within 1e9 pixels (no scan is larger;
/// a damaged project can hold any number).
bool isValid(const Shape& s);
bool isConvex(const Quad& q);
RectD boundsOf(const Shape& s);
/// Smallest integer rectangle containing the shape (floor/ceil), optionally clamped to `clampTo`.
RectI boundingRect(const Shape& s, std::optional<SizeI> clampTo = std::nullopt);
bool contains(const Shape& s, Vec2 p);
/// Signed distance in px, positive inside (exact for quads and circles, first-order for ellipses).
double signedDistance(const Shape& s, Vec2 p);
/// Moves every edge outward by `px` (negative = inward).
Shape expandShape(const Shape& s, double px);
/// Affine maps only. A circle stays an exact circle under maps that keep it round (rotation, uniform scale).
Shape transformShape(const Shape& s, const Mat3& m);
/// Projective maps: a quad's corners, and an ellipse as the ellipse it is seen as (exact, by its conic).
/// nullopt when part of the shape would lie beyond the map's horizon or the result is not a valid shape.
std::optional<Shape> projectShape(const Shape& s, const Mat3& m);
double area(const Shape& s);
Vec2 centroid(const Shape& s);
/// Tilt of the frame in radians, clockwise positive, in (-π/4, π/4].
double frameAngle(const Quad& q);
/// Average side lengths: {width (p0→p1, p3→p2), height (p1→p2, p0→p3)}.
std::array<double, 2> quadSideLengths(const Quad& q);
Quad rectQuad(double x0, double y0, double x1, double y1);
/// Largest angle (radians) between opposite sides of `q`: 0 for a parallelogram, larger the more the quad is
/// a rectangle seen at an angle (a phone photo of a print).
double perspectiveAngle(const Quad& q);
/// Width / height (p0→p1 over p1→p2) of the rectangle that `q` shows in a photo of size `image`, with the
/// optical axis at the photo's centre and square pixels (Zhang & He 2004, "whiteboard scanning"). The focal
/// length comes from the quad when both pairs of sides converge enough to show it; else `focalPx` (from EXIF)
/// or a phone's main camera (kPhoneFocal of the diagonal). nullopt for a degenerate quad.
std::optional<double> rectifiedAspect(const Quad& q, SizeI image,
                                      std::optional<double> focalPx = std::nullopt);
/// Focal length of a phone's main camera (26 mm equivalent) as a part of the photo's diagonal.
inline constexpr double kPhoneFocal = 26.0 / 43.27;
/// The aspect for computeExportGeometry's `perspectiveAspect`: nullopt for a frame seen straight on; else the
/// card's own proportions (`cardW` × `cardH` mm, either way round) when the quad shows them within 15 %, and
/// what the quad shows for an unknown card (0 × 0) or another shape.
std::optional<double> perspectiveFrameAspect(const Quad& frame, SizeI image, double cardW, double cardH,
                                             std::optional<double> focalPx = std::nullopt);
/// Projective map of the unit square onto `q` ((0,0)→p0, (1,0)→p1, (1,1)→p2, (0,1)→p3), nullopt when `q` is
/// degenerate.
std::optional<Mat3> squareToQuad(const Quad& q);
/// `k` quarter turns clockwise of a w×h image: maps its coordinates to the turned image's (exact: integer
/// permutations of pixel corners). Used for export upright and the whole-scan view rotation (UX-04).
Mat3 quarterTurnMatrix(int k, double w, double h);
/// Size of a w×h image after `k` quarter turns (w and h swap for odd k).
SizeI quarterTurnSize(int k, SizeI s);

// ---- boundary editing (RFC-0002 §Editing, UX-03) ------------------------------------------
/// Handles the canvas drags. Quads: corner i (p[i]), edge i (p[i]→p[i+1]), move. Ellipses: centre, the end of
/// the rotated rx axis (radiusX), of the ry axis (radiusY), move.
enum class EditHandle : int { corner = 0, edge = 1, move = 2, center = 3, radiusX = 4, radiusY = 5 };
struct EditInput {
    EditHandle handle = EditHandle::move;
    int index = 0;          ///< corner / edge index of a quad
    Vec2 delta{};           ///< pointer movement since the press, scan px
    bool constrain = false; ///< Shift held: a corner keeps the rectangle's aspect ratio, right angles and
                            ///< rotation about the opposite corner; move/centre lock to the dominant axis;
                            ///< an ellipse's radii scale together
};
/// Smallest side or radius an edit leaves (scan px).
inline constexpr double kMinEditSize = 4.0;
/// The shape after dragging a handle of `start` by `in.delta`, or nullopt when the result would be invalid
/// (a quad that is not convex). Without `constrain` a corner moves freely and an edge moves along its normal.
/// Circles (rx = ry) stay circles; radius handles act along the rotated axes.
std::optional<Shape> editShape(const Shape& start, const EditInput& in);
/// Position of an ellipse's radius handle: the end of the rotated rx (`xAxis`) or ry axis.
Vec2 ellipseHandle(const Ellipse& e, bool xAxis);
/// rx = ry up to floating-point noise (relative 1e-9): edited as a circle, kept a circle by transforms.
bool isCircle(const Ellipse& e);

// ---- lines ---------------------------------------------------------------------------------
struct Line {
    Vec2 p{}; ///< a point on the line
    Vec2 d{}; ///< unit direction
};
std::optional<Vec2> intersect(const Line& a, const Line& b);
/// Positive on the side of perp(d). Inline: detection calls it for every point of every line it tries.
inline double signedDistance(const Line& l, Vec2 q) {
    return dot(q - l.p, perp(l.d));
}

// ---- export geometry -----------------------------------------------------------------------
enum class GeometryMode : int { pixel_crop = 0, straightened = 1, standard_size = 2 };
const char* geometryModeName(GeometryMode m);

struct ExportGeometry {
    SizeI outSize{};
    Mat3 outToScan{};
    Mat3 scanToOut{};
    RectI sourceRect{}; ///< scan pixels that must be read (includes kernel support when resampled)
    bool resampled = false;
    int upright = 0; ///< 90° clockwise turns applied to the output
    GeometryMode mode = GeometryMode::pixel_crop;
    double angleRad = 0;
    double scale = 1;
};

/// Kernel support (pixels) added around resampled source rectangles (Lanczos-3).
inline constexpr int kResampleSupport = 4;

/// `perspectiveAspect` (straightened and standard size only; from perspectiveFrameAspect): width / height of
/// the rectangle a frame photographed at an angle shows. The output then takes the region's size in that
/// rectangle, so the print keeps its proportions instead of its foreshortened ones. The mapping itself is the
/// same with and without it: the region's quad onto the output rectangle.
/// A region or frame out of reach (isValid) gives no size (outSize 0 × 0).
ExportGeometry computeExportGeometry(const Shape& region, const Quad& frame, GeometryMode mode, int upright,
                                     std::optional<SizeI> standard, SizeI scan,
                                     std::optional<double> perspectiveAspect = std::nullopt);
/// Opposite sides that differ by this much or more: a print photographed at an angle (scanner shear reaches
/// 0.3°).
inline constexpr double kTiltedPrintAngle = 1.0 * 3.14159265358979323846 / 180.0;
/// Below this angle between opposite sides (radians, 0.5°) a quad is taken as seen straight on.
inline constexpr double kPerspectiveMinAngle = 0.5 * 3.14159265358979323846 / 180.0;

// ---- masks ---------------------------------------------------------------------------------
enum class MaskMode : int { hard_edge = 0, feather = 1, preserve_edge = 2 };
const char* maskModeName(MaskMode m);

struct MaskParams {
    MaskMode mode = MaskMode::hard_edge;
    double featherPx = 0;      ///< ramp width inside the shape (0–5)
    double preserveEdgePx = 0; ///< shrink before masking
};

/// Weight in [0,1] with which the graded image replaces the scan at scan position (x,y).
/// Never > 0 outside the shape: frame pixels are never touched.
double maskWeight(const Shape& s, const MaskParams& p, double x, double y);
/// maskWeight from what it reads of the shape: `signedDist` = signedDistance(s, q), `inside` = contains(s, q)
/// (U038e: the composite preview keeps both per pixel, so another mask only blends again).
double maskWeightAt(double signedDist, bool inside, const MaskParams& p);

} // namespace fk
