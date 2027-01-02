// In-house computer-vision primitives for detection (RFC-0004, ADR-0001). Deterministic, no allocation
// surprises: all buffers are sized from proxy dimensions.
#pragma once

#include "fk/geometry.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace fk::cv {

struct Mask {
    int64_t w = 0, h = 0;
    std::vector<uint8_t> v;
    Mask() = default;
    Mask(int64_t w_, int64_t h_) : w(w_), h(h_), v(static_cast<size_t>(w_ * h_), 0) {}
    uint8_t& at(int64_t x, int64_t y) { return v[static_cast<size_t>(y * w + x)]; }
    uint8_t at(int64_t x, int64_t y) const { return v[static_cast<size_t>(y * w + x)]; }
};

struct ImageF {
    int64_t w = 0, h = 0;
    std::vector<float> v;
    ImageF() = default;
    ImageF(int64_t w_, int64_t h_) : w(w_), h(h_), v(static_cast<size_t>(w_ * h_), 0.f) {}
    float& at(int64_t x, int64_t y) { return v[static_cast<size_t>(y * w + x)]; }
    float at(int64_t x, int64_t y) const { return v[static_cast<size_t>(y * w + x)]; }
};

double median(std::vector<double> v);
/// The same value without a copy; the order of `v` is not kept.
double medianInPlace(std::vector<double>& v);
/// Median absolute deviation scaled to σ (×1.4826).
double madSigma(const std::vector<double>& v, double med);
double quantile(std::vector<double> v, double q);

/// Otsu threshold over values in [0, maxVal].
double otsuThreshold(const std::vector<float>& values, double maxVal, int bins = 512);
/// U096: the bin of a value in otsuThreshold's histogram, and the threshold from the counts of the bins:
/// otsuThreshold(values, maxVal, counts.size()) for the values counted, without a copy of them.
inline int otsuBin(float value, double maxVal, int bins) {
    const int b = static_cast<int>(value / maxVal * (bins - 1));
    return b < 0 ? 0 : b > bins - 1 ? bins - 1 : b;
}
double otsuThresholdOfCounts(const std::vector<uint64_t>& counts, double maxVal);

/// Binary morphology with a (2r+1)² square structuring element (separable, O(N)). A pixel is set when it is
/// not 0; the result holds 0 and 1. Outside the image: set for the erosion, clear for the dilation.
void dilate(Mask& m, int r);
void erode(Mask& m, int r);
/// dilate, then erode
void closeMask(Mask& m, int r);
/// erode, then dilate
void openMask(Mask& m, int r);
/// Sets every 0-pixel not 4-connected to the image border to 1.
void fillHoles(Mask& m);

struct Component {
    int label = 0;
    int64_t area = 0;
    int64_t x0 = 0, y0 = 0, x1 = 0, y1 = 0; ///< inclusive bounds
    std::vector<Vec2> boundaryCorners;      ///< corners of boundary pixels (proxy coords)
};
/// 8-connected components of non-zero pixels, numbered by their first pixel in reading order. `labels`
/// receives a label per pixel (0 = background). Without `withBoundary` the boundary corners stay empty.
std::vector<Component> connectedComponents(const Mask& m, std::vector<int32_t>& labels,
                                           bool withBoundary = true);

/// U083: clears every 8-connected component of `m` that holds no set pixel of `seed` (a mask of the same
/// size) and sets the pixels of the others to 1: what the labels of connectedComponents(m) give, without the
/// label image.
void keepComponentsWith(Mask& m, const Mask& seed);

/// U091: a mask as bits, 64 pixels to a word: pixel (x, y) is bit x % 64 of word x / 64 of row y, `words`
/// words a row, and the bits from w on in a row's last word are clear. The two masks of stage A stay in this
/// form through every step of a pass (each opening and closing packed its mask into bits and unpacked it
/// again before, a byte a pixel in between).
struct BitMask {
    int64_t w = 0, h = 0, words = 0;
    std::vector<uint64_t> v;
    uint64_t* row(int64_t y) { return v.data() + y * words; }
    const uint64_t* row(int64_t y) const { return v.data() + y * words; }
    /// the bits of a row's last word that are pixels
    uint64_t lastWordMask() const { return (w & 63) ? (uint64_t{1} << (w & 63)) - 1 : ~uint64_t{0}; }
    bool at(int64_t x, int64_t y) const { return ((row(y)[x >> 6] >> (x & 63)) & 1) != 0; }
};
/// The set pixels of `m` (any value but 0) as bits.
BitMask toBits(const Mask& m);
/// U096: two masks of `im` at once, as bits: a bit of `a` is set where the value is above `limitA`, a bit of
/// `b` where it is above `limitB`; a value at a limit, or one that is no number, sets none.
void bitsAbove(const ImageF& im, double limitA, double limitB, BitMask& a, BitMask& b);
/// 1 where the bit is set, 0 where not.
Mask toMask(const BitMask& b);
/// The operations of the same names on a Mask, on bits: toMask(op(toBits(m))) is op(m) for every mask
/// (CvMasks.MasksAsBitsGiveTheMasksOfTheByteOperations).
void closeMask(BitMask& m, int r);
void openMask(BitMask& m, int r);
void fillHoles(BitMask& m);
void keepComponentsWith(BitMask& m, const BitMask& seed);
/// #179: the set pixels of `m` without a set pixel among their eight neighbours.
BitMask lonePixels(const BitMask& m);
/// The number of set pixels.
int64_t countSet(const BitMask& m);

/// U092: an image of `w` x `h` pixels with `channels` float values each, averaged over 3 x 3 pixels, twice.
/// One averaging takes each value with its two neighbours along the row, then the result with its two
/// neighbours along the column, `((before + itself) + after) / 3`; at an end the value itself stands in for
/// the missing neighbour. `dst` holds w * h * channels values and is `src` or does not overlap it. The image
/// is read once and written once, row by row.
void average3x3Twice(const float* src, float* dst, int64_t w, int64_t h, int channels);

std::vector<Vec2> convexHull(std::vector<Vec2> pts);
/// The same hull for points already sorted with hullOrderLess (no sort; #104: the split search sorts once).
std::vector<Vec2> convexHullSorted(std::vector<Vec2> pts);
/// The order convexHull sorts in: by x, then y.
bool hullOrderLess(Vec2 a, Vec2 b);

struct RotRect {
    Vec2 c{};
    double w = 0, h = 0; ///< along the rect's own axes
    double angle = 0;    ///< direction of the w axis, clockwise, normalised to (-π/4, π/4]
    Quad quad() const;
    double area() const { return w * h; }
};
RotRect minAreaRect(const std::vector<Vec2>& hull);
/// U154: the smallest rectangle around an area's `boundary`, without what sticks out of a side that is
/// straight otherwise: a patch of the ground beside a print (the table's grain, a shade, a crumb) that the
/// mask joined to it. One such patch a tenth of the side long puts the whole side out to its far end.
/// Without such a patch: the smallest rectangle.
RotRect rectWithoutBumps(const std::vector<Vec2>& boundary);

/// Robust total-least-squares line (Tukey IRLS). Needs ≥ 2 points.
std::optional<Line> fitLineRobust(const std::vector<Vec2>& pts, std::vector<double>* weightsOut = nullptr);
/// How many of `pts` lie less than `dist` from the line, when that is more than `toBeat`. When it is not,
/// the count ends as soon as that is certain and the result is some number that is not more than `toBeat`.
size_t countNearLine(const std::vector<Vec2>& pts, const Line& l, double dist, size_t toBeat);

struct Circle {
    Vec2 c{};
    double r = 0;
};
std::optional<Circle> fitCircleRobust(const std::vector<Vec2>& pts);

/// Least squares z = c0 + c1 x + c2 y + c3 x² + c4 xy + c5 y².
std::array<double, 6> fitPoly2(const std::vector<std::array<double, 3>>& xyz);
/// U096: fitPoly2 for three values a point, fed point by point: `fit()[c]` is fitPoly2 of the points
/// (x, y, z[c]) in the order they were added, bit for bit. The sums over x and y are the same for the three
/// and are made once, and no list of the points is kept.
class Poly2Fit3 {
  public:
    void add(double x, double y, const double z[3]) {
        const double row[6] = {1, x, y, x * x, x * y, y * y};
        for (int r = 0; r < 6; ++r) {
            for (int k = r; k < 6; ++k) // the sums below the diagonal are the same ones: fit() copies them
                a_[r][k] += row[r] * row[k];
            for (int c = 0; c < 3; ++c)
                a_[r][6 + c] += row[r] * z[c];
        }
        ++points_;
    }
    int64_t points() const { return points_; }
    std::array<std::array<double, 6>, 3> fit() const;

  private:
    double a_[6][9] = {{0}};
    int64_t points_ = 0;
};
inline double evalPoly2(const std::array<double, 6>& c, double x, double y) {
    return c[0] + c[1] * x + c[2] * y + c[3] * x * x + c[4] * x * y + c[5] * y * y;
}

} // namespace fk::cv
