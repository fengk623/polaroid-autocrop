// RFC-0004 / PRD F02–F03 detection tests. Scenes are rendered here with a small, independent renderer
// (not the fkfixture generator) so that the oracle does not share code with the corpus tool.
#include <gtest/gtest.h>

#include "fk/color.hpp"
#include "fk/detection.hpp"
#include "fk/image_io.hpp"
#include "fk/memory.hpp"
#include "support/test_support.hpp"

#include "detection/cv.hpp"
#include "detection/detect_internal.hpp"
#include "parallel_read.hpp"

#include <tiffio.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <random>
#include <set>
#include <string>

using namespace fk;
using fk::test::TempDir;

namespace {

constexpr double kPi = std::numbers::pi;

struct Card {
    double cx = 0, cy = 0;   ///< centre (scan px)
    double angleDeg = 0;     ///< clockwise on screen, includes quarter turns
    double w = 54, h = 86;   ///< card size (mm), upright
    double ix = 4, iy = 6;   ///< image area origin (mm), upright
    double iw = 46, ih = 62; ///< image area size (mm)
    std::array<double, 3> frame{0.95, 0.95, 0.93};
    bool darkImage = false;
    std::optional<std::array<double, 3>> flatImage; ///< a picture of one colour
    /// dark text strokes (0.4 mm every 0.8 mm) in these card-local rectangles {x, y, w, h} (mm, upright): a
    /// printed label such as "ISO 800" on the thick border
    std::vector<std::array<double, 4>> labels;
    /// flat-coloured card-local rectangles {x, y, w, h} (mm, upright) painted over the frame or the picture
    std::vector<std::pair<std::array<double, 4>, std::array<double, 3>>> patches;
};

struct Scene {
    double dpi = 300;
    double wMm = 150, hMm = 120;
    double bg = 0.08;
    std::vector<Card> cards;
    /// A white print on a white lid (owner's scans): a dark band beyond the top and bottom edges, a dark edge
    /// line and a soft shade rising to the lid beyond the left and right edges (0 = none).
    double bandMm = 0, bandLevel = 0, lineMm = 0, lineLevel = 0, rampMm = 0;
    int blurPx = 0; ///< box blur radius applied after rendering (an out-of-focus edge)
    /// A shade beyond the card's right side only (lit from one side): from this level at the paper edge back
    /// to the background over `rightShadeMm` (0 = none).
    double rightShadeMm = 0, rightShadeLevel = 0;
    double grain = 0.006; ///< noise of every pixel and channel, from lowest to highest
    double bellNoise = 0; ///< σ of noise with a normal distribution, as a sensor's, on top of the grain
};

double pxPerMm(const Scene& s) {
    return s.dpi / 25.4;
}

// card-local (mm, upright) of a scan position
Vec2 toCard(const Scene& s, const Card& c, double x, double y) {
    const double a = c.angleDeg * kPi / 180;
    const double dx = x - c.cx, dy = y - c.cy;
    const double lx = std::cos(a) * dx + std::sin(a) * dy, ly = -std::sin(a) * dx + std::cos(a) * dy;
    return {lx / pxPerMm(s) + c.w / 2, ly / pxPerMm(s) + c.h / 2};
}
Vec2 toScan(const Scene& s, const Card& c, double u, double v) {
    const double a = c.angleDeg * kPi / 180;
    const double lx = (u - c.w / 2) * pxPerMm(s), ly = (v - c.h / 2) * pxPerMm(s);
    return {c.cx + std::cos(a) * lx - std::sin(a) * ly, c.cy + std::sin(a) * lx + std::cos(a) * ly};
}

/// 8-bit RGB scan with 4×4 supersampled edges and deterministic noise.
ImageBuffer render(const Scene& s) {
    const int64_t W = std::llround(s.wMm * pxPerMm(s)), H = std::llround(s.hMm * pxPerMm(s));
    ImageBuffer img = std::move(ImageBuffer::create(W, H, 3, 8).value());
    uint32_t rng = 12345;
    auto noise = [&]() {
        rng = rng * 1664525u + 1013904223u;
        return ((rng >> 8) & 0xffff) / 65535.0 - 0.5;
    };
    const auto bell = [&]() { // the sum of twelve values from -0.5 to 0.5 has σ 1
        double sum = 0;
        for (int i = 0; i < 12; ++i)
            sum += noise();
        return sum;
    };
    const double around = std::max({s.bandMm, s.lineMm + s.rampMm, s.rightShadeMm});
    for (int64_t y = 0; y < H; ++y)
        for (int64_t x = 0; x < W; ++x) {
            double acc[3] = {0, 0, 0};
            for (int sy = 0; sy < 4; ++sy)
                for (int sx = 0; sx < 4; ++sx) {
                    const double px = x + (sx + 0.5) / 4, py = y + (sy + 0.5) / 4;
                    double col[3] = {s.bg, s.bg, s.bg};
                    for (const Card& c : s.cards) {
                        // far from this card and from the shades around it (at most `around` mm wide)
                        const double far = (0.5 * (c.w + c.h) + around) * pxPerMm(s);
                        if (std::abs(px - c.cx) > far || std::abs(py - c.cy) > far) continue;
                        const Vec2 q = toCard(s, c, px, py);
                        if (q.x < 0 || q.y < 0 || q.x >= c.w || q.y >= c.h) {
                            const double dx = std::max({0.0, -q.x, q.x - c.w}),
                                         dy = std::max({0.0, -q.y, q.y - c.h});
                            double v = -1;
                            if (dx == 0 && dy < s.bandMm)
                                v = s.bandLevel;
                            else if (dy == 0 && dx < s.lineMm)
                                v = s.lineLevel;
                            else if (dy == 0 && dx < s.lineMm + s.rampMm)
                                v = c.frame[0] + (s.bg - c.frame[0]) * (dx - s.lineMm) / s.rampMm;
                            else if (dy == 0 && q.x > c.w && dx < s.rightShadeMm)
                                v = s.rightShadeLevel + (s.bg - s.rightShadeLevel) * dx / s.rightShadeMm;
                            if (v >= 0)
                                for (int i = 0; i < 3; ++i)
                                    col[i] = v;
                            continue;
                        }
                        if (q.x >= c.ix && q.y >= c.iy && q.x < c.ix + c.iw && q.y < c.iy + c.ih &&
                            c.flatImage) {
                            for (int i = 0; i < 3; ++i)
                                col[i] = (*c.flatImage)[i];
                        } else if (q.x >= c.ix && q.y >= c.iy && q.x < c.ix + c.iw && q.y < c.iy + c.ih) {
                            const double t = 0.5 + 0.35 * std::sin(q.x * 0.31) * std::cos(q.y * 0.17);
                            const double k = c.darkImage ? 0.25 : 1.0;
                            col[0] = k * t;
                            col[1] = k * (0.3 + 0.4 * t);
                            col[2] = k * (1.0 - t);
                        } else {
                            for (int i = 0; i < 3; ++i)
                                col[i] = c.frame[i];
                            for (const auto& l : c.labels)
                                if (q.x >= l[0] && q.y >= l[1] && q.x < l[0] + l[2] && q.y < l[1] + l[3] &&
                                    std::fmod(q.x - l[0], 0.8) < 0.4)
                                    col[0] = col[1] = col[2] = 0.2;
                        }
                        for (const auto& [r, pc] : c.patches)
                            if (q.x >= r[0] && q.y >= r[1] && q.x < r[0] + r[2] && q.y < r[1] + r[3])
                                for (int i = 0; i < 3; ++i)
                                    col[i] = pc[i];
                    }
                    for (int i = 0; i < 3; ++i)
                        acc[i] += col[i] / 16;
                }
            uint8_t* o = img.row(y) + x * 3;
            for (int i = 0; i < 3; ++i) {
                const double v = acc[i] + s.grain * noise() + (s.bellNoise > 0 ? s.bellNoise * bell() : 0);
                o[i] = static_cast<uint8_t>(std::clamp(std::lround(v * 255), 0L, 255L));
            }
        }
    return img;
}

struct Detected {
    std::unique_ptr<TiffSource> src;
    Proxy proxy;
    DetectionResult res;
};

Detected detect(const std::filesystem::path& p, int expected, const Template* tmpl = nullptr) {
    Detected d;
    auto s = openTiff(p);
    EXPECT_TRUE(s.ok());
    d.src = std::move(*s);
    CancelToken c;
    auto px = buildProxy(*d.src, 3000, c, {});
    EXPECT_TRUE(px.ok());
    d.proxy = std::move(*px);
    DetectParams params;
    params.expectedCount = expected;
    params.tmpl = tmpl;
    auto r = detectPrints(*d.src, d.proxy, params, c, {});
    EXPECT_TRUE(r.ok()) << (r.ok() ? "" : r.error().message);
    if (r.ok()) d.res = std::move(*r);
    return d;
}

std::filesystem::path writeScene(const TempDir& dir, const Scene& s, const std::string& name,
                                 double taggedDpi = 0) {
    const auto p = dir / name;
    fk::test::TestTiffOptions o;
    o.dpi = taggedDpi != 0 ? taggedDpi : s.dpi; // < 0: no resolution tag
    o.compression = COMPRESSION_LZW;
    ImageBuffer img = render(s);
    if (s.blurPx > 0) { // separable box blur
        const int r = s.blurPx;
        for (int pass = 0; pass < 2; ++pass) {
            const int64_t W = img.width(), H = img.height();
            std::vector<uint8_t> line(static_cast<size_t>(std::max(W, H) * 3));
            for (int64_t a = 0; a < (pass == 0 ? H : W); ++a) {
                const int64_t len = pass == 0 ? W : H;
                auto at = [&](int64_t k) -> uint8_t* {
                    return pass == 0 ? img.row(a) + k * 3 : img.row(k) + a * 3;
                };
                for (int64_t k = 0; k < len; ++k)
                    for (int c = 0; c < 3; ++c) {
                        int sum = 0;
                        for (int64_t t = k - r; t <= k + r; ++t)
                            sum += at(std::clamp<int64_t>(t, 0, len - 1))[c];
                        line[static_cast<size_t>(k * 3 + c)] = static_cast<uint8_t>(sum / (2 * r + 1));
                    }
                for (int64_t k = 0; k < len; ++k)
                    for (int c = 0; c < 3; ++c)
                        at(k)[c] = line[static_cast<size_t>(k * 3 + c)];
            }
        }
    }
    fk::test::writeTestTiff(p, img, o);
    return p;
}

/// The detected item nearest to the card centre.
const DetectedItem* nearest(const DetectionResult& r, const Card& c) {
    const DetectedItem* best = nullptr;
    double bd = 1e300;
    for (const auto& it : r.items) {
        const double d = norm(centroid(it.outer) - Vec2{c.cx, c.cy});
        if (d < bd) {
            bd = d;
            best = &it;
        }
    }
    return best;
}

/// Most negative signed distance of the card outline (sampled densely) to the detected outer quad.
double worstContainment(const Scene& s, const Card& c, const Shape& outer) {
    double worst = 1e300;
    for (int k = 0; k <= 200; ++k) {
        const double t = k / 200.0;
        for (const Vec2 uv : {Vec2{t * c.w, 0}, Vec2{c.w, t * c.h}, Vec2{t * c.w, c.h}, Vec2{0, t * c.h}})
            worst = std::min(worst, signedDistance(outer, toScan(s, c, uv.x, uv.y)));
    }
    return worst;
}

double maxCornerError(const Scene& s, const Card& c, const Shape& outer) {
    double worst = 0;
    for (const Vec2 uv : {Vec2{0, 0}, Vec2{c.w, 0}, Vec2{c.w, c.h}, Vec2{0, c.h}}) {
        const Vec2 g = toScan(s, c, uv.x, uv.y);
        double best = 1e300;
        for (const Vec2& p : outer.quad.p)
            best = std::min(best, norm(p - g));
        worst = std::max(worst, best);
    }
    return worst;
}

double maxInnerCornerError(const Scene& s, const Card& c, const Shape& inner) {
    double worst = 0;
    for (const Vec2 uv : {Vec2{c.ix, c.iy}, Vec2{c.ix + c.iw, c.iy}, Vec2{c.ix + c.iw, c.iy + c.ih},
                          Vec2{c.ix, c.iy + c.ih}}) {
        const Vec2 g = toScan(s, c, uv.x, uv.y);
        double best = 1e300;
        for (const Vec2& p : inner.quad.p)
            best = std::min(best, norm(p - g));
        worst = std::max(worst, best);
    }
    return worst;
}

Scene twoMinis() {
    Scene s;
    s.wMm = 165;
    Card a;
    a.cx = 40 * pxPerMm(s);
    a.cy = 60 * pxPerMm(s);
    a.angleDeg = 2.5;
    Card b = a;
    b.cx = 117 * pxPerMm(s);
    b.cy = 62 * pxPerMm(s);
    b.angleDeg = 90 - 1.5; // a quarter turn: upright = 3
    s.cards = {a, b};
    return s;
}

} // namespace

// ---- cv helpers --------------------------------------------------------------------------------------

TEST(DetectCv, MinAreaRectOfRotatedRectangle) {
    std::vector<Vec2> pts;
    const double a = 0.2;
    for (int i = 0; i <= 40; ++i)
        for (int j = 0; j <= 20; ++j) {
            const double x = i * 5.0 - 100, y = j * 5.0 - 50;
            pts.push_back({300 + std::cos(a) * x - std::sin(a) * y, 200 + std::sin(a) * x + std::cos(a) * y});
        }
    const auto r = cv::minAreaRect(cv::convexHull(pts));
    EXPECT_NEAR(std::max(r.w, r.h), 200, 1e-6);
    EXPECT_NEAR(std::min(r.w, r.h), 100, 1e-6);
    EXPECT_NEAR(r.c.x, 300, 1e-6);
    EXPECT_NEAR(r.c.y, 200, 1e-6);
    EXPECT_NEAR(std::fmod(r.angle + 2 * kPi, kPi / 2), 0.2, 1e-9);
}

// U154: a patch of the ground that the mask joined to a print (5 % of the side long, 12 px out) put the whole
// side 12 px out. What is part of the thing stays: a corner that sticks out over a third of the side.
TEST(DetectCv, ARectangleWithoutWhatSticksOutOfAStraightSide) {
    const double a = 0.1;
    const auto turned = [&](double x, double y) {
        return Vec2{400 + std::cos(a) * x - std::sin(a) * y, 400 + std::sin(a) * x + std::cos(a) * y};
    };
    const auto outline = [&](double from, double to,
                             double out) { // the right side is out from `from` to `to`
        std::vector<Vec2> pts;
        for (double x = -150; x <= 150; x += 1)
            for (const double y : {-180.0, 180.0})
                pts.push_back(turned(x, y));
        for (double y = -180; y <= 180; y += 1) {
            pts.push_back(turned(-150, y));
            pts.push_back(turned(150 + (y >= from && y <= to ? out : 0.0), y));
        }
        return pts;
    };
    const auto sides = [](const cv::RotRect& r) { return std::minmax(r.w, r.h); };
    for (const auto& pts : {outline(0, -1, 0), outline(20, 38, 12), outline(162, 180, 12)}) {
        const auto r = cv::rectWithoutBumps(pts);
        EXPECT_NEAR(sides(r).first, 300, 1.0);
        EXPECT_NEAR(sides(r).second, 360, 1.0);
        EXPECT_NEAR(r.c.x, 400, 1.0);
        EXPECT_NEAR(std::abs(std::remainder(r.angle, kPi / 2)), a, 0.005);
    }
    EXPECT_GT(cv::minAreaRect(cv::convexHull(outline(20, 38, 12))).area(), 1.02 * 300 * 360);
    // both corners of a side: the card's own, with a gap in its margin between them
    std::vector<Vec2> corners = outline(150, 180, 20);
    for (double y = -180; y <= -150; y += 1)
        corners.push_back(turned(170, y));
    EXPECT_NEAR(sides(cv::rectWithoutBumps(corners)).first, 320, 1.0);
    const auto part = outline(60, 180, 40);
    EXPECT_DOUBLE_EQ(cv::rectWithoutBumps(part).area(), cv::minAreaRect(cv::convexHull(part)).area());
}

TEST(DetectCv, RobustLineIgnoresOutliers) {
    std::vector<Vec2> pts;
    for (int i = 0; i < 100; ++i)
        pts.push_back({static_cast<double>(i), 0.5 * i + 3});
    for (int i = 0; i < 10; ++i)
        pts.push_back({i * 9.0, 200.0}); // 9 % gross outliers
    auto l = cv::fitLineRobust(pts);
    ASSERT_TRUE(l.has_value());
    for (int i = 0; i < 100; i += 10)
        EXPECT_NEAR(signedDistance(*l, {static_cast<double>(i), 0.5 * i + 3}), 0, 1e-3) << "x=" << i;
}

TEST(DetectCv, OtsuSplitsBimodal) {
    std::vector<float> v;
    for (int i = 0; i < 1000; ++i)
        v.push_back(10.f + (i % 7) * 0.5f);
    for (int i = 0; i < 1000; ++i)
        v.push_back(60.f + (i % 5) * 0.5f);
    const double t = cv::otsuThreshold(v, 100.0);
    EXPECT_GE(t, 13.0); // anything in [13, 60) separates the two modes
    EXPECT_LT(t, 60.0);
}

// ---- end-to-end detection ----------------------------------------------------------------------------

TEST(Detection, FindsAndContainsTwoTiltedPrints) {
    TempDir dir;
    const Scene s = twoMinis();
    const auto p = writeScene(dir, s, "two.tif");
    const auto d = detect(p, 2);
    ASSERT_EQ(d.res.items.size(), 2u);
    for (const Card& c : s.cards) {
        const DetectedItem* it = nearest(d.res, c);
        ASSERT_NE(it, nullptr);
        EXPECT_GE(worstContainment(s, c, it->outer), -0.5) << "rule: never cut the real frame";
        EXPECT_LE(maxCornerError(s, c, it->outer), 4.0);
        EXPECT_EQ(it->filmTypeId, "instax_mini");
        ASSERT_EQ(it->inner.kind, ShapeKind::quad);
        EXPECT_LE(maxInnerCornerError(s, c, it->inner), 3.0);
        EXPECT_GE(it->confidence, kHighConfidence);
    }
    EXPECT_EQ(nearest(d.res, s.cards[0])->upright, 0);
    EXPECT_EQ(nearest(d.res, s.cards[1])->upright, 3);
    // reading order: left to right in one row
    EXPECT_LT(centroid(d.res.items[0].outer).x, centroid(d.res.items[1].outer).x);
}

// #119/#121: Snap to edges gives the same outline from the detected corner and from that corner pulled
// 8 px (and 16 px) into the paper.
TEST(Detection, SnapToEdgesConvergesFromAPulledCorner) {
    TempDir dir;
    const Scene s = twoMinis();
    const auto p = writeScene(dir, s, "two.tif");
    const auto d = detect(p, 2);
    ASSERT_EQ(d.res.items.size(), 2u);
    CancelToken c;
    for (const DetectedItem& it : d.res.items) {
        auto ref = snapToEdges(*d.src, it, d.res.dpiUsed, c);
        ASSERT_TRUE(ref.ok());
        const Vec2 centre = centroid(it.outer);
        for (double pull : {8.0, 16.0}) {
            DetectedItem moved = it;
            Vec2& corner = moved.outer.quad.p[0];
            const Vec2 inward = centre - corner;
            const double len = std::hypot(inward.x, inward.y);
            corner = corner + inward * (pull * std::sqrt(2.0) / len);
            auto snapped = snapToEdges(*d.src, moved, d.res.dpiUsed, c);
            ASSERT_TRUE(snapped.ok());
            for (size_t k = 0; k < 4; ++k)
                EXPECT_LE(std::hypot(snapped->outer.quad.p[k].x - ref->outer.quad.p[k].x,
                                     snapped->outer.quad.p[k].y - ref->outer.quad.p[k].y),
                          2.0)
                    << "corner " << k << " after a pull of " << pull << " px";
        }
    }
}

// #119: a side snapping cannot measure stays where it is. Before, every pass moved it out by the proxy step
// and the safety margin (about 3 px a pass at 1237 dpi, 9 px after three passes on the owner's scan).
TEST(Detection, SnapToEdgesLeavesAnUnmeasuredSideInPlace) {
    TempDir dir;
    Scene s;
    Card a;
    a.cx = 40 * pxPerMm(s);
    a.cy = 60 * pxPerMm(s);
    a.angleDeg = 2.5;
    s.cards = {a};
    const auto p = writeScene(dir, s, "one.tif");
    const auto d = detect(p, 1);
    ASSERT_EQ(d.res.items.size(), 1u);
    // the same quad on the empty bed: no side has an edge to measure
    DetectedItem empty = d.res.items[0];
    for (auto& q : empty.outer.quad.p)
        q.x += 70 * pxPerMm(s);
    CancelToken c;
    auto snapped = snapToEdges(*d.src, empty, d.res.dpiUsed, c);
    ASSERT_TRUE(snapped.ok());
    for (size_t k = 0; k < 4; ++k)
        EXPECT_LE(std::hypot(snapped->outer.quad.p[k].x - empty.outer.quad.p[k].x,
                             snapped->outer.quad.p[k].y - empty.outer.quad.p[k].y),
                  0.5)
            << "corner " << k;
    // a corner pulled 8 px inward with nothing to measure: the detected side, further out, is where it goes
    DetectedItem pulled = empty;
    const Vec2 centre = centroid(empty.outer);
    Vec2& p0 = pulled.outer.quad.p[0];
    const Vec2 inward = centre - p0;
    p0 = p0 + inward * (8.0 * std::sqrt(2.0) / std::hypot(inward.x, inward.y));
    auto back = snapToEdges(*d.src, pulled, d.res.dpiUsed, c, &empty.outer);
    ASSERT_TRUE(back.ok());
    for (size_t k = 0; k < 4; ++k)
        EXPECT_LE(std::hypot(back->outer.quad.p[k].x - empty.outer.quad.p[k].x,
                             back->outer.quad.p[k].y - empty.outer.quad.p[k].y),
                  0.5)
            << "pulled, corner " << k;
}

// #140: a print that fills the scan has no edge to see; snapping leaves its box on the scan's border, however
// often it is repeated. Before, the corners went outside the file and further out with every snap.
TEST(Detection, SnapKeepsThePrintThatFillsTheScan) {
    TempDir dir;
    Scene s;
    s.wMm = 53;
    s.hMm = 85;
    Card a;
    a.cx = 26.5 * pxPerMm(s);
    a.cy = 42.5 * pxPerMm(s);
    a.angleDeg = 0.3;
    // darker along part of the long sides, as where a print does not lie flat: some profiles see a step near
    // the scan's border, the others see paper up to it
    for (const double at : {0.0, 53.0})
        a.patches.push_back({{at, 0, 1.0, 50}, {0.6, 0.6, 0.58}});
    s.cards = {a};
    const auto p = writeScene(dir, s, "full.tif");
    auto src = openScan(p);
    ASSERT_TRUE(src.ok());
    const auto w = static_cast<double>((*src)->info().width), h = static_cast<double>((*src)->info().height);
    DetectedItem it;
    it.outer = Shape::fromQuad(rectQuad(0, 0, w, h));
    it.inner = Shape::fromQuad(rectQuad(0.08 * w, 0.08 * h, 0.92 * w, 0.78 * h));
    const Shape whole = it.outer;
    CancelToken c;
    for (int n = 1; n <= 3; ++n) {
        auto r = snapToEdges(**src, it, pxPerMm(s) * 25.4, c, &whole);
        ASSERT_TRUE(r.ok());
        it = *r;
        for (size_t k = 0; k < 4; ++k) {
            EXPECT_NEAR(it.outer.quad.p[k].x, whole.quad.p[k].x, 0.5) << "snap " << n << ", corner " << k;
            EXPECT_NEAR(it.outer.quad.p[k].y, whole.quad.p[k].y, 0.5) << "snap " << n << ", corner " << k;
        }
    }
}

// #128: snapping keeps a side the user moved in onto the true edge (detection was too large there), and a box
// moved onto another print snaps to that print, although the detected outline is passed
TEST(Detection, SnapKeepsASideTheUserMovedInFromADetectionThatWasTooLarge) {
    TempDir dir;
    const Scene s = twoMinis();
    const auto p = writeScene(dir, s, "two.tif");
    const auto d = detect(p, 2);
    ASSERT_EQ(d.res.items.size(), 2u);
    CancelToken c;
    const DetectedItem& a = d.res.items[0];
    auto ref = snapToEdges(*d.src, a, d.res.dpiUsed, c);
    ASSERT_TRUE(ref.ok());
    for (size_t side = 0; side < 4; ++side) {
        Shape wrong = ref->outer; // what detection had: this side 60 px too far out
        const Vec2 out = (wrong.quad.p[side] + wrong.quad.p[(side + 1) % 4]) * 0.5 - centroid(wrong);
        const Vec2 step = out * (60.0 / std::hypot(out.x, out.y));
        wrong.quad.p[side] = wrong.quad.p[side] + step;
        wrong.quad.p[(side + 1) % 4] = wrong.quad.p[(side + 1) % 4] + step;
        DetectedItem seed = a;
        seed.outer = ref->outer; // the user put the side on the edge
        auto snapped = snapToEdges(*d.src, seed, d.res.dpiUsed, c, &wrong);
        ASSERT_TRUE(snapped.ok());
        for (size_t k = 0; k < 4; ++k)
            EXPECT_LE(std::hypot(snapped->outer.quad.p[k].x - ref->outer.quad.p[k].x,
                                 snapped->outer.quad.p[k].y - ref->outer.quad.p[k].y),
                      2.0)
                << "side " << side << ", corner " << k;
    }
}

// #119: a side pulled into the paper, where it has no edge to find, comes back to the detected side
TEST(Detection, SnapBringsASidePulledIntoThePaperBack) {
    TempDir dir;
    const Scene s = twoMinis();
    const auto p = writeScene(dir, s, "two.tif");
    const auto d = detect(p, 2);
    ASSERT_EQ(d.res.items.size(), 2u);
    CancelToken c;
    const DetectedItem& a = d.res.items[0];
    auto ref = snapToEdges(*d.src, a, d.res.dpiUsed, c);
    ASSERT_TRUE(ref.ok());
    for (double pull : {20.0, 80.0})
        for (size_t side = 0; side < 4; ++side) {
            DetectedItem seed = a;
            seed.outer = ref->outer;
            const Vec2 in =
                centroid(seed.outer) - (seed.outer.quad.p[side] + seed.outer.quad.p[(side + 1) % 4]) * 0.5;
            const Vec2 step = in * (pull / std::hypot(in.x, in.y));
            seed.outer.quad.p[side] = seed.outer.quad.p[side] + step;
            seed.outer.quad.p[(side + 1) % 4] = seed.outer.quad.p[(side + 1) % 4] + step;
            // the detected outline as stored, and with its corners listed from the next one
            Shape turned = ref->outer;
            for (size_t k = 0; k < 4; ++k)
                turned.quad.p[k] = ref->outer.quad.p[(k + 1) % 4];
            for (const Shape* det :
                 {static_cast<const Shape*>(&ref->outer), static_cast<const Shape*>(&turned)}) {
                auto snapped = snapToEdges(*d.src, seed, d.res.dpiUsed, c, det);
                ASSERT_TRUE(snapped.ok());
                for (size_t k = 0; k < 4; ++k)
                    EXPECT_LE(std::hypot(snapped->outer.quad.p[k].x - ref->outer.quad.p[k].x,
                                         snapped->outer.quad.p[k].y - ref->outer.quad.p[k].y),
                              3.0)
                        << "pull " << pull << ", side " << side << ", corner " << k
                        << (det == &turned ? " (corners listed from the next)" : "");
            }
        }
}

TEST(Detection, SnapOfABoxMovedOntoAnotherPrintFindsThatPrint) {
    TempDir dir;
    const Scene s = twoMinis();
    const auto p = writeScene(dir, s, "two.tif");
    const auto d = detect(p, 2);
    ASSERT_EQ(d.res.items.size(), 2u);
    CancelToken c;
    const DetectedItem &a = d.res.items[0], &b = d.res.items[1];
    auto refB = snapToEdges(*d.src, b, d.res.dpiUsed, c);
    ASSERT_TRUE(refB.ok());
    DetectedItem seed = b;
    seed.outer = refB->outer; // the user dragged A's box onto B, roughly on its edges
    for (auto& q : seed.outer.quad.p)
        q = q + Vec2{6, -5};
    auto snapped = snapToEdges(*d.src, seed, d.res.dpiUsed, c, &a.outer);
    ASSERT_TRUE(snapped.ok());
    for (size_t k = 0; k < 4; ++k)
        EXPECT_LE(std::hypot(snapped->outer.quad.p[k].x - refB->outer.quad.p[k].x,
                             snapped->outer.quad.p[k].y - refB->outer.quad.p[k].y),
                  3.0)
            << "corner " << k;
}

// U081: the lines the search for the picture's edges reads along a side are the ones of the earlier code,
// which kept a grid of all samples and took the sine and cosine of the rectangle's angle for every one:
// equal bit for bit, for rectangles at any angle (the walk is along or across the lines, whichever follows
// the image rows), partly outside the image, and on all four sides.
TEST(Detection, EdgeLinesAreTheOnesOfTheSampleGrid) {
    detail::LabImage lab;
    lab.w = 300;
    lab.h = 220;
    lab.v.resize(static_cast<size_t>(lab.w * lab.h) * 3);
    uint32_t seed = 81;
    const auto rnd = [&] {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed >> 8) / 16777216.f;
    };
    for (int64_t y = 0; y < lab.h; ++y)
        for (int64_t x = 0; x < lab.w; ++x) {
            float* v = lab.v.data() + static_cast<size_t>(y * lab.w + x) * 3;
            const bool picture = x > 70 && x < 230 && y > 50 && y < 170;
            v[0] = (picture ? 35.f : 90.f) + 8.f * rnd() + 0.05f * static_cast<float>(x);
            v[1] = 20.f * rnd() - 10.f;
            v[2] = (picture ? 25.f : 3.f) + 6.f * rnd();
        }
    const auto earlier = [&](const cv::RotRect& r, int side, double a0, int nAlong, double band0, int nDepth,
                             const float F[3], float t) {
        const auto localToProxy = [&](double s, double tt) {
            const Vec2 u{std::cos(r.angle), std::sin(r.angle)}, v{-std::sin(r.angle), std::cos(r.angle)};
            return r.c + u * (s - r.w / 2) + v * (tt - r.h / 2);
        };
        const auto pointAt = [&](double along, double depth) {
            switch (side) {
            case 0:
                return localToProxy(along, depth);
            case 1:
                return localToProxy(r.w - depth, along);
            case 2:
                return localToProxy(along, r.h - depth);
            default:
                return localToProxy(depth, along);
            }
        };
        std::vector<float> grid(static_cast<size_t>(nAlong) * (nDepth + 2) * 3);
        for (int di = -1; di <= nDepth; ++di)
            for (int ai = 0; ai < nAlong; ++ai)
                detail::sampleLab(lab, pointAt(a0 + ai, band0 + di), &grid[((di + 1) * nAlong + ai) * 3]);
        const auto at = [&](int di, int ai) { return &grid[((di + 1) * nAlong + ai) * 3]; };
        detail::EdgeLines out;
        for (int di = 0; di < nDepth; ++di) {
            int k = 0;
            double g = 0;
            for (int ai = 0; ai < nAlong; ++ai) {
                if (detail::deltaE(at(di, ai), F) > t) ++k;
                g += detail::deltaE(at(di + 1, ai), at(di - 1, ai));
            }
            out.frac.push_back(static_cast<double>(k) / nAlong);
            out.grad.push_back(g / nAlong);
        }
        return out;
    };
    const float F[3] = {96.f, 0.f, 6.f};
    int cases = 0, acrossRows = 0;
    for (double deg : {0.0, 2.5, -7.0, 44.0, 45.0, 46.0, 88.5, 90.0, 133.0, 180.0, 268.0, -30.0})
        for (const Vec2 centre : {Vec2{150, 110}, Vec2{40, 30}, Vec2{280, 200}}) // the last two reach outside
            for (int side = 0; side < 4; ++side) {
                cv::RotRect r;
                r.c = centre;
                r.w = 200;
                r.h = 150;
                r.angle = deg * kPi / 180;
                const double len = side == 0 || side == 2 ? r.w : r.h;
                const double a0 = 0.2 * len, band0 = 2.37;
                const int nAlong = static_cast<int>(0.6 * len);
                const int nDepth = static_cast<int>(0.47 * (side == 0 || side == 2 ? r.h : r.w) - band0);
                const detail::EdgeLines want = earlier(r, side, a0, nAlong, band0, nDepth, F, 12.f);
                const detail::EdgeLines got =
                    detail::edgeLines(lab, r, side, a0, nAlong, band0, nDepth, F, 12.f);
                ++cases;
                const bool sideAlongX =
                    (side == 0 || side == 2) == (std::abs(std::cos(r.angle)) >= std::abs(std::sin(r.angle)));
                if (!sideAlongX) ++acrossRows;
                EXPECT_EQ(got.frac, want.frac) << deg << " degrees, side " << side;
                EXPECT_EQ(got.grad, want.grad) << deg << " degrees, side " << side;
                // the lines are not flat: the picture's edge is in reach from the middle rectangle
                if (centre.x == 150 && deg == 0.0) {
                    EXPECT_GT(*std::max_element(want.frac.begin(), want.frac.end()), 0.9) << "side " << side;
                }
            }
    EXPECT_EQ(cases, 144);
    EXPECT_GT(acrossRows, 50); // both walks are used
    EXPECT_LT(acrossRows, 94);
    // the smallest sizes: one sample a line, three lines
    cv::RotRect r;
    r.c = {150, 110};
    r.w = 200;
    r.h = 150;
    r.angle = 0.3;
    for (int side = 0; side < 4; ++side) {
        const detail::EdgeLines want = earlier(r, side, 20.0, 1, 1.0, 3, F, 12.f);
        const detail::EdgeLines got = detail::edgeLines(lab, r, side, 20.0, 1, 1.0, 3, F, 12.f);
        EXPECT_EQ(got.frac, want.frac) << "side " << side;
        EXPECT_EQ(got.grad, want.grad) << "side " << side;
        EXPECT_EQ(got.frac.size(), 3u);
    }
}

// U082: toLab keeps the linear light of the proxy values seen last and converts bands of pixels on the
// detection threads. Every pixel's Lab is the one of the earlier code, which converted pixel after pixel with
// the formulas below: equal bit for bit, for proxies of few values and of all different values, on both
// sides of the tone curve's knee, for a linear source, for sizes around a band's, on 1 to 8 threads.
TEST(Detection, LabOfTheProxyIsTheOneOfEachPixel) {
    const auto earlier = [](const Proxy& p) {
        std::vector<float> out(p.rgb.size());
        for (size_t i = 0; i < p.rgb.size(); i += 3) {
            float e[3] = {p.rgb[i], p.rgb[i + 1], p.rgb[i + 2]};
            if (p.linearSource) {
                for (float& c : e)
                    c = detail::encodeSrgb(c);
            }
            auto lin = [](float c) {
                return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
            };
            const float r = lin(e[0]), g = lin(e[1]), b = lin(e[2]);
            const float X = (0.4124f * r + 0.3576f * g + 0.1805f * b) / 0.95047f;
            const float Y = 0.2126f * r + 0.7152f * g + 0.0722f * b;
            const float Z = (0.0193f * r + 0.1192f * g + 0.9505f * b) / 1.08883f;
            auto f = [](float t) { return t > 0.008856f ? std::cbrt(t) : 7.787f * t + 16.0f / 116.0f; };
            const float fx = f(X), fy = f(Y), fz = f(Z);
            out[i] = 116.0f * fy - 16.0f;
            out[i + 1] = 500.0f * (fx - fy);
            out[i + 2] = 200.0f * (fy - fz);
        }
        return out;
    };
    uint32_t seed = 82;
    const auto rnd = [&] {
        seed = seed * 1664525u + 1013904223u;
        return seed >> 8; // 24 bits
    };
    const float knee = 0.04045f;
    const std::vector<float> special = {0.0f,
                                        -0.0f,
                                        1.0f,
                                        knee,
                                        std::nextafter(knee, 0.0f),
                                        std::nextafter(knee, 1.0f),
                                        0.0031308f,
                                        std::nextafter(0.0031308f, 1.0f),
                                        1e-30f,
                                        std::numeric_limits<float>::denorm_min(),
                                        std::nextafter(1.0f, 0.0f),
                                        1.5f,
                                        -0.25f};
    // kinds of values: 0 = the 1021 a proxy of an 8-bit source averaged over 2 × 2 holds, 1 = all different,
    // 2 = dark (below the knee and around it), 3 = a few values and the special ones
    const auto make = [&](int64_t w, int64_t h, int kind, bool linear) {
        Proxy p;
        p.width = w;
        p.height = h;
        p.linearSource = linear;
        p.rgb.resize(static_cast<size_t>(w * h) * 3);
        for (float& c : p.rgb) {
            const uint32_t r = rnd();
            if (kind == 0) {
                c = static_cast<float>(r % 1021) / 1020.0f;
            } else if (kind == 1) {
                c = static_cast<float>(r) / 16777216.0f;
            } else if (kind == 2) {
                c = static_cast<float>(r % 4096) / 50000.0f;
            } else {
                c = r % 3 == 0 ? special[(r / 3) % special.size()] : static_cast<float>(r % 7) / 6.0f;
            }
        }
        return p;
    };
    struct Size {
        int64_t w, h;
    };
    // a band is 65536 pixels: none full, exactly one, one and a pixel, several with a last one not full
    const std::vector<Size> sizes = {{1, 1}, {7, 1}, {1, 7}, {256, 256}, {65537, 1}, {517, 301}};
    int proxies = 0;
    for (const Size& s : sizes)
        for (int kind = 0; kind < 4; ++kind)
            for (const bool linear : {false, true}) {
                const Proxy p = make(s.w, s.h, kind, linear);
                const std::vector<float> want = earlier(p);
                for (const int threads : {1, 2, 3, 8}) {
                    detail::setDetectThreads(threads);
                    const detail::LabImage lab = detail::toLab(p);
                    const std::string at = std::to_string(s.w) + " x " + std::to_string(s.h) + ", kind " +
                                           std::to_string(kind) + (linear ? ", linear" : "") + ", " +
                                           std::to_string(threads) + " threads";
                    EXPECT_EQ(lab.w, s.w) << at;
                    EXPECT_EQ(lab.h, s.h) << at;
                    ASSERT_EQ(lab.v.size(), want.size()) << at;
                    size_t different = 0, first = 0;
                    for (size_t i = 0; i < want.size(); ++i)
                        if (std::memcmp(&lab.v[i], &want[i], sizeof(float)) != 0 && different++ == 0)
                            first = i;
                    EXPECT_EQ(different, 0u) << at << ": first at value " << first << " (" << p.rgb[first]
                                             << "), " << lab.v[first] << " for " << want[first];
                }
                detail::setDetectThreads(0);
                ++proxies;
            }
    EXPECT_EQ(proxies, 48);
    // the conversion itself is the one the rest of the code uses
    const float grey[3] = {0.5f, 0.5f, 0.5f};
    float a[3], b[3];
    srgbToLab(grey, a);
    const float linearGrey[3] = {srgbToLinear(0.5f), srgbToLinear(0.5f), srgbToLinear(0.5f)};
    linearSrgbToLab(linearGrey, b);
    EXPECT_EQ(std::memcmp(a, b, sizeof a), 0);
    EXPECT_NEAR(a[0], 53.39, 0.01); // L* of sRGB mid grey
}

// U083: the distance of every proxy pixel from the background surfaces is computed row by row on the
// detection threads. Every value is the one of the earlier loop, which went through the pixels in reading
// order on one thread: equal bit for bit, for surfaces with all six coefficients, on 1 to 8 threads.
TEST(Detection, DistanceFromTheBackgroundIsTheOneOfEachPixel) {
    uint32_t seed = 83;
    const auto rnd = [&] {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<double>(seed >> 8) / 16777216.0;
    };
    struct Size {
        int64_t w, h;
    };
    int cases = 0;
    for (const Size& s : std::vector<Size>{{1, 1}, {9, 1}, {1, 9}, {2, 2}, {301, 217}, {64, 400}}) {
        detail::LabImage lab;
        lab.w = s.w;
        lab.h = s.h;
        lab.v.resize(static_cast<size_t>(s.w * s.h) * 3);
        for (size_t i = 0; i < lab.v.size(); i += 3) {
            lab.v[i] = static_cast<float>(100.0 * rnd());
            lab.v[i + 1] = static_cast<float>(60.0 * rnd() - 30.0);
            lab.v[i + 2] = static_cast<float>(60.0 * rnd() - 30.0);
        }
        for (int kind = 0; kind < 3; ++kind) {
            // 0 = a flat background, 1 = tilted, 2 = all six coefficients of each channel
            std::array<std::array<double, 6>, 3> poly{};
            for (int c = 0; c < 3; ++c) {
                poly[static_cast<size_t>(c)][0] = c == 0 ? 80.0 * rnd() + 10.0 : 20.0 * rnd() - 10.0;
                for (int k = 1; k < (kind == 0 ? 1 : kind == 1 ? 3 : 6); ++k)
                    poly[static_cast<size_t>(c)][static_cast<size_t>(k)] = 12.0 * rnd() - 6.0;
            }
            std::vector<float> want(static_cast<size_t>(s.w * s.h));
            for (int64_t y = 0; y < s.h; ++y)
                for (int64_t x = 0; x < s.w; ++x) {
                    const double u = 2.0 * (x + 0.5) / s.w - 1.0, v = 2.0 * (y + 0.5) / s.h - 1.0;
                    float b[3];
                    for (int c = 0; c < 3; ++c)
                        b[c] = static_cast<float>(cv::evalPoly2(poly[static_cast<size_t>(c)], u, v));
                    const float* a = lab.at(x, y);
                    const float d0 = a[0] - b[0], d1 = a[1] - b[1], d2 = a[2] - b[2];
                    want[static_cast<size_t>(y * s.w + x)] = std::sqrt(d0 * d0 + d1 * d1 + d2 * d2);
                }
            for (const int threads : {1, 2, 3, 8}) {
                detail::setDetectThreads(threads);
                const cv::ImageF dist = detail::distanceFromSurfaces(lab, poly);
                const std::string at = std::to_string(s.w) + " x " + std::to_string(s.h) + ", kind " +
                                       std::to_string(kind) + ", " + std::to_string(threads) + " threads";
                EXPECT_EQ(dist.w, s.w) << at;
                EXPECT_EQ(dist.h, s.h) << at;
                ASSERT_EQ(dist.v.size(), want.size()) << at;
                size_t different = 0, first = 0;
                for (size_t i = 0; i < want.size(); ++i)
                    if (std::memcmp(&dist.v[i], &want[i], sizeof(float)) != 0 && different++ == 0) first = i;
                EXPECT_EQ(different, 0u)
                    << at << ": first at pixel " << first << ", " << dist.v[first] << " for " << want[first];
            }
            detail::setDetectThreads(0);
            ++cases;
        }
    }
    EXPECT_EQ(cases, 18);
}

// ---- U092: the grain measure and the smoothed proxy, as they were (commit 3f6d3df), word for word --------
namespace {
bool oldGrainy(const Proxy& proxy) {
    std::vector<float> steps;
    for (int64_t y = 0; y < proxy.height; y += 3) {
        const float* row = proxy.rgb.data() + static_cast<size_t>(y * proxy.width) * 3;
        for (int64_t x = 0; x + 1 < proxy.width; x += 2) {
            const float *a = row + x * 3, *b = a + 3;
            steps.push_back((std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2])) / 3);
        }
    }
    if (steps.empty()) return false;
    const auto middle = steps.begin() + static_cast<std::ptrdiff_t>(steps.size() / 2);
    std::nth_element(steps.begin(), middle, steps.end());
    return *middle > 1.0F / 255;
}

Proxy oldSmoothed(const Proxy& proxy) {
    Proxy out;
    out.scale = proxy.scale;
    out.width = proxy.width;
    out.height = proxy.height;
    out.sourceWidth = proxy.sourceWidth;
    out.sourceHeight = proxy.sourceHeight;
    out.linearSource = proxy.linearSource;
    out.rgb = proxy.rgb;
    const auto average = [&](int64_t n, int64_t lines, int64_t step, int64_t lineStep) {
        std::vector<float> line(static_cast<size_t>(n));
        for (int64_t l = 0; l < lines; ++l)
            for (int64_t c = 0; c < 3; ++c) {
                float* v = out.rgb.data() + (l * lineStep) * 3 + c;
                for (int64_t i = 0; i < n; ++i)
                    line[static_cast<size_t>(i)] = v[i * step * 3];
                for (int64_t i = 0; i < n; ++i)
                    v[i * step * 3] =
                        (line[static_cast<size_t>(std::max<int64_t>(i - 1, 0))] +
                         line[static_cast<size_t>(i)] + line[static_cast<size_t>(std::min(i + 1, n - 1))]) /
                        3;
            }
    };
    for (int pass = 0; pass < 2; ++pass) {
        average(out.width, out.height, 1, out.width);
        average(out.height, out.width, out.width, 1);
    }
    return out;
}

Proxy proxyOf(int64_t w, int64_t h, float fill = 0.5F) {
    Proxy p;
    p.width = w;
    p.height = h;
    p.sourceWidth = w;
    p.sourceHeight = h;
    p.rgb.assign(static_cast<size_t>(w * h * 3), fill);
    return p;
}
} // namespace

// The grain measure counts the steps at or below the limit instead of putting all steps in order. It must
// say what the median said: with exactly half of the pairs rough, one more and one fewer, for even and odd
// numbers of pairs, with steps exactly at the limit and a hair beside it, and on noise of every strength.
TEST(Detection, GrainIsWhatTheMedianOfTheStepsSaid) {
    // one looked-at row of `pairs` pairs, `rough` of them 0.5 apart: grainy from half of them on
    for (int64_t pairs = 1; pairs <= 9; ++pairs)
        for (int64_t rough = 0; rough <= pairs; ++rough) {
            Proxy p = proxyOf(2 * pairs, 3);
            for (int64_t i = 0; i < rough; ++i)
                for (int c = 0; c < 3; ++c)
                    p.rgb[static_cast<size_t>((2 * i + 1) * 3 + c)] = 1.0F;
            const bool want = rough >= pairs - pairs / 2;
            ASSERT_EQ(detail::grainy(p), want) << pairs << " pairs, " << rough << " rough";
            ASSERT_EQ(oldGrainy(p), want) << pairs << " pairs, " << rough << " rough";
        }
    // every pair the same step, at the limit of 1 / 255 and beside it; in one value or in all three
    const float limit = 1.0F / 255;
    const float steps[] = {std::nextafter(limit, 0.0F),
                           limit,
                           std::nextafter(limit, 1.0F),
                           std::nextafter(3 * limit, 0.0F),
                           3 * limit,
                           std::nextafter(3 * limit, 1.0F),
                           0.0F,
                           std::numeric_limits<float>::denorm_min()};
    for (const float step : steps)
        for (int values = 1; values <= 3; ++values)
            for (const float base : {0.0F, 0.25F, 0.7F}) {
                Proxy p = proxyOf(8, 7, base);
                for (int64_t y = 0; y < p.height; ++y)
                    for (int64_t x = 1; x < p.width; x += 2)
                        for (int c = 0; c < values; ++c)
                            p.rgb[static_cast<size_t>((y * p.width + x) * 3 + c)] = base + step;
                ASSERT_EQ(detail::grainy(p), oldGrainy(p)) << "step " << step << ", " << values << " values";
            }
    // noise from none to strong on sizes whose last row and last pixel are and are not looked at
    std::mt19937 rng(92);
    int grainyOnes = 0, calmOnes = 0;
    for (const int64_t w : {1, 2, 3, 4, 5, 37, 64})
        for (const int64_t h : {1, 2, 3, 4, 7, 30})
            for (const float sigma : {0.0F, 0.001F, 0.003F, 0.0045F, 0.005F, 0.0055F, 0.006F, 0.01F, 0.05F}) {
                Proxy p = proxyOf(w, h);
                std::normal_distribution<float> noise(0.0F, sigma > 0 ? sigma : 1.0F);
                if (sigma > 0)
                    for (float& v : p.rgb)
                        v += noise(rng);
                const bool want = oldGrainy(p);
                ASSERT_EQ(detail::grainy(p), want) << w << " x " << h << " sigma " << sigma;
                (want ? grainyOnes : calmOnes) += 1;
            }
    EXPECT_GT(grainyOnes, 60); // both answers were asked for
    EXPECT_GT(calmOnes, 60);
    EXPECT_FALSE(detail::grainy(Proxy{})); // nothing to look at
}

// The smoothed proxy is the earlier one bit for bit, with the proxy's other fields.
TEST(Detection, ASmoothedProxyIsTheEarlierOne) {
    std::mt19937 rng(93);
    std::uniform_real_distribution<float> unit(0.0F, 1.0F);
    for (const int64_t w : {1, 2, 3, 5, 40, 257})
        for (const int64_t h : {1, 2, 3, 4, 33, 131}) {
            Proxy p = proxyOf(w, h);
            p.scale = 3;
            p.sourceWidth = 3 * w + 1;
            p.sourceHeight = 3 * h + 2;
            p.linearSource = (w + h) % 2 == 1;
            for (float& v : p.rgb)
                v = std::round(unit(rng) * 255) / 255 + (unit(rng) - 0.5F) * 0.01F;
            const Proxy want = oldSmoothed(p);
            const uint64_t before = currentMemoryStats().accountedBytes;
            const Proxy got = detail::smoothed(p);
            // its pixels are accounted like any proxy's
            EXPECT_EQ(currentMemoryStats().accountedBytes - before, got.rgb.size() * sizeof(float));
            ASSERT_EQ(got.rgb.size(), want.rgb.size());
            ASSERT_EQ(std::memcmp(got.rgb.data(), want.rgb.data(), want.rgb.size() * sizeof(float)), 0)
                << w << " x " << h;
            EXPECT_EQ(got.width, w);
            EXPECT_EQ(got.height, h);
            EXPECT_EQ(got.scale, 3);
            EXPECT_EQ(got.sourceWidth, p.sourceWidth);
            EXPECT_EQ(got.sourceHeight, p.sourceHeight);
            EXPECT_EQ(got.linearSource, p.linearSource);
        }
}

// U091: stage A hands the passes its two masks as bits. A patch of a print's size that is further from the
// ground than the weak threshold but nearer than the strong one holds no strong pixel, and is no print. With
// the weak pixels handed over as the strong ones it came back as a third print at 0.20, and no test saw it.
TEST(Detection, AFaintPatchWithoutAStrongPixelIsNoPrint) {
    TempDir dir;
    for (double level : {0.15}) {
        Scene s = twoMinis();
        s.wMm = 240;
        Card faint = s.cards[0];
        faint.cx = 195 * pxPerMm(s);
        faint.cy = 60 * pxPerMm(s);
        faint.angleDeg = 0;
        faint.frame = {level, level, level};
        faint.flatImage = faint.frame;
        s.cards.push_back(faint);
        const auto d = detect(writeScene(dir, s, "faint.tif"), 0);
        ASSERT_EQ(d.res.items.size(), 2u) << "level " << level;
        for (int k = 0; k < 2; ++k) {
            const DetectedItem* it = nearest(d.res, s.cards[static_cast<size_t>(k)]);
            ASSERT_NE(it, nullptr);
            EXPECT_EQ(it->filmTypeId, "instax_mini") << "level " << level;
            EXPECT_LT(maxCornerError(s, s.cards[static_cast<size_t>(k)], it->outer), 3.0)
                << "level " << level;
        }
    }
}

// U096: the strong threshold of stage A is Otsu's for the scan, and 20 at most. In most scans a bright frame
// puts Otsu's above 20, so nothing showed whether it was used at all: with 20 for every scan the whole suite
// passed. Here both prints differ from the ground by less than 20, frame and picture: they are found whole
// only at the scan's own threshold (at 20: one item, 5 mm off).
TEST(Detection, PaleCardsAreFoundAtTheScansOwnThreshold) {
    TempDir dir;
    for (const double frame : {0.18, 0.24})
        for (const double picture : {0.11, 0.13}) {
            Scene s = twoMinis();
            for (Card& c : s.cards) {
                c.frame = {frame, frame, frame};
                c.flatImage = std::array<double, 3>{picture, picture, picture};
            }
            SCOPED_TRACE("frame " + std::to_string(frame) + ", picture " + std::to_string(picture));
            const auto d = detect(writeScene(dir, s, "pale.tif"), 0);
            ASSERT_EQ(d.res.items.size(), 2u);
            for (const Card& c : s.cards) {
                const DetectedItem* it = nearest(d.res, c);
                ASSERT_NE(it, nullptr);
                EXPECT_EQ(it->filmTypeId, "instax_mini");
                EXPECT_LT(maxCornerError(s, c, it->outer), 3.0);
                EXPECT_GE(it->confidence, 0.9);
            }
        }
}

// U083: the foreground of a pass is made from the two masks stage A thresholded once, and the weak
// components are filtered by their runs. The earlier steps, word for word, are the oracle: thresholds in the
// pass, every weak component numbered, the ones holding a strong pixel kept. The pictures hold what the steps
// are for: faint areas with and without a strong core, strong specks too thin to survive the opening, rings
// (holes) and speckle. The test also counts the pictures in which leaving out the opening of the strong
// pixels, or the filter, would change the mask, so that it cannot pass on pictures where they do nothing.
TEST(Detection, ForegroundOfAPassIsTheOneOfTheEarlierSteps) {
    uint32_t seed = 8301;
    const auto rnd = [&] {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<double>(seed >> 8) / 16777216.0;
    };
    const double thr = 12.0, thrWeak = 5.0;
    const auto earlier = [&](const cv::ImageF& dist, int rOpen, int rClose, int rWide, bool open,
                             bool filter) {
        cv::Mask strong(dist.w, dist.h), mask(dist.w, dist.h);
        for (size_t i = 0; i < mask.v.size(); ++i) {
            strong.v[i] = dist.v[i] > thr ? 1 : 0;
            mask.v[i] = dist.v[i] > thrWeak ? 1 : 0;
        }
        if (open) cv::openMask(strong, rOpen);
        cv::closeMask(mask, rClose);
        cv::openMask(mask, rWide);
        if (filter) {
            std::vector<int32_t> wl;
            const auto wc = cv::connectedComponents(mask, wl, false); // labels only
            std::vector<uint8_t> keep(wc.size() + 1, 0);
            for (size_t i = 0; i < mask.v.size(); ++i)
                if (strong.v[i] && wl[i] > 0) keep[static_cast<size_t>(wl[i])] = 1;
            for (size_t i = 0; i < mask.v.size(); ++i)
                mask.v[i] = wl[i] > 0 && keep[static_cast<size_t>(wl[i])] ? 1 : 0;
        }
        cv::closeMask(mask, rClose);
        cv::fillHoles(mask);
        return mask;
    };
    struct Radii {
        int open, close, wide;
    };
    int cases = 0, openingMatters = 0, filterMatters = 0, set = 0;
    for (int picture = 0; picture < 24; ++picture) {
        const int64_t w = 150 + static_cast<int64_t>(rnd() * 120), h = 110 + static_cast<int64_t>(rnd() * 90);
        cv::ImageF dist(w, h);
        for (float& v : dist.v)
            v = static_cast<float>(3.0 * rnd()); // background noise below the weak threshold
        const auto fill = [&](int64_t x0, int64_t y0, int64_t x1, int64_t y1, double lo, double hi) {
            for (int64_t y = std::max<int64_t>(0, y0); y < std::min(h, y1); ++y)
                for (int64_t x = std::max<int64_t>(0, x0); x < std::min(w, x1); ++x)
                    dist.at(x, y) = static_cast<float>(lo + (hi - lo) * rnd());
        };
        for (int k = 0; k < 9; ++k) {
            const int64_t bw = 14 + static_cast<int64_t>(rnd() * 40),
                          bh = 14 + static_cast<int64_t>(rnd() * 40);
            const int64_t x0 = static_cast<int64_t>(rnd() * static_cast<double>(w)) - 8,
                          y0 = static_cast<int64_t>(rnd() * static_cast<double>(h)) - 8;
            fill(x0, y0, x0 + bw, y0 + bh, 6.0, 11.0); // a faint area: weak only
            switch (k % 4) {
            case 0: // a strong core that survives the opening
                fill(x0 + 3, y0 + 3, x0 + bw - 3, y0 + bh - 3, 14.0, 40.0);
                break;
            case 1: // a strong line one pixel wide: gone after the opening
                fill(x0 + 2, y0 + bh / 2, x0 + bw - 2, y0 + bh / 2 + 1, 14.0, 40.0);
                break;
            case 2: // a ring with a strong band: a hole to fill
                fill(x0 + 4, y0 + 4, x0 + bw - 4, y0 + bh - 4, 0.0, 3.0);
                fill(x0, y0, x0 + bw, y0 + 3, 14.0, 40.0);
                break;
            default: // weak only
                break;
            }
        }
        for (int k = 0; k < 40; ++k) // speckle, strong and weak
            dist.at(static_cast<int64_t>(rnd() * static_cast<double>(w - 1)),
                    static_cast<int64_t>(rnd() * static_cast<double>(h - 1))) =
                static_cast<float>(k % 2 ? 30.0 : 8.0);
        dist.at(0, 0) = static_cast<float>(thr);     // exactly at a threshold: not above it
        dist.at(1, 0) = static_cast<float>(thrWeak); // the same for the weak one
        cv::Mask strong{0, 0}, weak{0, 0};
        detail::thresholdMasks(dist, thr, thrWeak, strong, weak);
        ASSERT_EQ(strong.w, w);
        ASSERT_EQ(weak.h, h);
        const cv::BitMask strongBits = cv::toBits(strong), weakBits = cv::toBits(weak); // U091
        for (const Radii& r : {Radii{1, 1, 1}, Radii{1, 2, 3}, Radii{2, 4, 7}, Radii{3, 6, 10}}) {
            const cv::Mask want = earlier(dist, r.open, r.close, r.wide, true, true);
            const cv::Mask got = detail::foregroundOfPass(strongBits, weakBits, r.open, r.close, r.wide);
            ASSERT_EQ(got.v, want.v) << "picture " << picture << ", radii " << r.open << " " << r.close << " "
                                     << r.wide;
            openingMatters += earlier(dist, r.open, r.close, r.wide, false, true).v != want.v ? 1 : 0;
            filterMatters += earlier(dist, r.open, r.close, r.wide, true, false).v != want.v ? 1 : 0;
            set += std::count(want.v.begin(), want.v.end(), uint8_t{1}) > 0 ? 1 : 0;
            ++cases;
        }
        // stage A's masks are not changed by a pass
        cv::Mask strongAgain{0, 0}, weakAgain{0, 0};
        detail::thresholdMasks(dist, thr, thrWeak, strongAgain, weakAgain);
        ASSERT_EQ(strong.v, strongAgain.v);
        ASSERT_EQ(weak.v, weakAgain.v);
        ASSERT_EQ(strongBits.v, cv::toBits(strongAgain).v);
        ASSERT_EQ(weakBits.v, cv::toBits(weakAgain).v);
        EXPECT_EQ(strong.at(0, 0), 0);
        EXPECT_EQ(weak.at(1, 0), 0);
    }
    EXPECT_EQ(cases, 24 * 4);
    EXPECT_GT(set, 80);            // the masks were not empty
    EXPECT_GT(openingMatters, 40); // pictures in which the opening of the strong pixels decides
    EXPECT_GT(filterMatters, 40);  // and in which the filter does
}

// #129: on a print turned about 45 degrees, the corner a quad lists first (the one nearest the scan's origin)
// is another one after a small move. The sides of the user's box, of the detected outline and of the two
// searches are matched as sides of the print all the same: a pulled side or corner comes back to the edge.
TEST(Detection, SnapOnAPrintTurnedHalfwayMatchesSidesNotCornerNumbers) {
    for (double angle : {44.0, 45.0, 46.0, 135.0}) {
        TempDir dir;
        Scene s;
        Card a;
        a.cx = 75 * pxPerMm(s);
        a.cy = 60 * pxPerMm(s);
        a.angleDeg = angle;
        s.cards = {a};
        const auto p = writeScene(dir, s, "one.tif");
        const auto d = detect(p, 1);
        ASSERT_EQ(d.res.items.size(), 1u);
        CancelToken c;
        auto ref = snapToEdges(*d.src, d.res.items[0], d.res.dpiUsed, c);
        ASSERT_TRUE(ref.ok());
        // every corner of the snapped outline has a corner of `q` this near, whichever is listed first
        const auto off = [&](const Shape& q) {
            double worst = 0;
            for (const Vec2& g : ref->outer.quad.p) {
                double best = 1e300;
                for (const Vec2& v : q.quad.p)
                    best = std::min(best, norm(v - g));
                worst = std::max(worst, best);
            }
            return worst;
        };
        const auto snapped = [&](Shape moved) {
            DetectedItem seed = d.res.items[0];
            seed.outer = Shape::fromQuad(normalizeQuad(moved.quad.p)); // as the app stores an edited box
            auto r = snapToEdges(*d.src, seed, d.res.dpiUsed, c, &ref->outer);
            EXPECT_TRUE(r.ok());
            return r.ok() ? off(r->outer) : 1e300;
        };
        for (size_t k = 0; k < 4; ++k) {
            for (double pull : {20.0, 80.0}) { // side k
                Shape m = ref->outer;
                const Vec2 in = centroid(m) - (m.quad.p[k] + m.quad.p[(k + 1) % 4]) * 0.5;
                const Vec2 step = in * (pull / std::hypot(in.x, in.y));
                m.quad.p[k] = m.quad.p[k] + step;
                m.quad.p[(k + 1) % 4] = m.quad.p[(k + 1) % 4] + step;
                EXPECT_LE(snapped(m), 3.0) << "turned " << angle << ", side " << k << " pulled in " << pull;
            }
            for (double pull : {60.0, 90.0}) { // corner k
                Shape m = ref->outer;
                const Vec2 in = centroid(m) - m.quad.p[k];
                m.quad.p[k] = m.quad.p[k] + in * (pull / std::hypot(in.x, in.y));
                EXPECT_LE(snapped(m), 3.0) << "turned " << angle << ", corner " << k << " pulled in " << pull;
            }
        }
    }
}

// #130: one print with a small margin in a file whose tag is 4-5 % too high: the print measures exactly one
// card at the tag, but the scale is still corrected from the print (the #98 guard only stops a smaller part
// of the picture from rescaling a card-sized scan), so it is not cut into two Instax Mini
TEST(Detection, CardSizedScanWithATagTooHighIsOnePrint) {
    for (double factor : {1.04, 1.05}) {
        TempDir dir;
        Scene s;
        Card a;
        a.w = 88;
        a.h = 107;
        a.ix = 4.5;
        a.iy = 6;
        a.iw = 79;
        a.ih = 79;
        const double margin = 0.02;
        s.wMm = a.w * (1 + 2 * margin);
        s.hMm = a.h * (1 + 2 * margin);
        s.dpi = 1000.0 / s.hMm * 25.4;
        a.cx = s.wMm / 2 * pxPerMm(s);
        a.cy = s.hMm / 2 * pxPerMm(s);
        s.cards = {a};
        const auto p = writeScene(dir, s, "one.tif", s.dpi * factor);
        const auto d = detect(p, 0);
        ASSERT_EQ(d.res.items.size(), 1u) << "tag x" << factor;
        EXPECT_EQ(d.res.items[0].filmTypeId, "polaroid_600") << "tag x" << factor;
    }
}

// #127 (and its mirror #107): one print with a little background in a file without a usable resolution is
// typed by how well it fits a card, not by which card size is tried first. Instax Square (72 x 86, picture
// 62) and Polaroid 600 (88 x 107, picture 79) have nearly the same shape.
TEST(Detection, SinglePrintWithoutResolutionGetsTheCardItFitsBest) {
    struct Case {
        const char* type;
        double w, h, ix, iy, iw, ih;
    };
    for (const Case& c :
         {Case{"instax_square", 72, 86, 5, 7, 62, 62}, Case{"polaroid_600", 88, 107, 4.5, 6, 79, 79}})
        for (double margin : {0.02, 0.05, 0.08}) {
            TempDir dir;
            Scene s;
            Card a;
            a.w = c.w;
            a.h = c.h;
            a.ix = c.ix;
            a.iy = c.iy;
            a.iw = c.iw;
            a.ih = c.ih;
            s.wMm = a.w * (1 + 2 * margin);
            s.hMm = a.h * (1 + 2 * margin);
            s.dpi = 1000.0 / std::max(s.wMm, s.hMm) * 25.4;
            a.cx = s.wMm / 2 * pxPerMm(s);
            a.cy = s.hMm / 2 * pxPerMm(s);
            s.cards = {a};
            const auto p = writeScene(dir, s, "one.tif", 72);
            const auto d = detect(p, 0);
            ASSERT_EQ(d.res.items.size(), 1u) << c.type << " margin " << margin;
            EXPECT_EQ(d.res.items[0].filmTypeId, c.type) << "margin " << margin;
        }
}

// #131 follow-up (Mac: Instax Square and Scott's 0018 shown with a 5-8 % white margin, no usable tag): the
// card's frame is only a little darker than the margin, so the card is no object of its own. It is found
// inside the even margin, not taken as the whole file ("the print fills the scan").
TEST(Detection, SinglePrintInAWideWhiteMarginIsFoundInsideIt) {
    for (double margin : {0.05, 0.08}) {
        TempDir dir;
        Scene s;
        Card a;
        a.w = 72;
        a.h = 86;
        a.ix = 5;
        a.iy = 7;
        a.iw = 62;
        a.ih = 62;
        a.frame = {0.90, 0.90, 0.90};
        s.bg = 0.96;
        s.wMm = a.w + 2 * margin * a.w;
        s.hMm = a.h + 2 * margin * a.w;
        s.dpi = 1400.0 / s.hMm * 25.4;
        a.cx = s.wMm / 2 * pxPerMm(s);
        a.cy = s.hMm / 2 * pxPerMm(s);
        s.cards = {a};
        const auto p = writeScene(dir, s, "one.tif", 72);
        const auto d = detect(p, 0);
        ASSERT_EQ(d.res.items.size(), 1u) << "margin " << margin;
        const DetectedItem& it = d.res.items[0];
        EXPECT_EQ(it.filmTypeId, "instax_square") << "margin " << margin;
        EXPECT_TRUE(std::find(it.reasons.begin(), it.reasons.end(), "print_fills_scan") == it.reasons.end())
            << "margin " << margin;
        const double pad = margin * a.w * pxPerMm(s);
        double xmin = 1e9, ymin = 1e9;
        for (const Vec2& q : it.outer.quad.p) {
            xmin = std::min(xmin, q.x);
            ymin = std::min(ymin, q.y);
        }
        EXPECT_NEAR(xmin, pad, 1.0 * pxPerMm(s)) << "margin " << margin;
        EXPECT_NEAR(ymin, pad, 1.0 * pxPerMm(s)) << "margin " << margin;
    }
}

// #131 (Windows: an Instax Mini with a 2 % dark margin, no tag): the profiles across the top side are cut by
// the scan border; a few of them end on the printed lettering and see "paper up to the border".
// They must not push the measured side out to the border.
TEST(Detection, AFewProfilesCutByTheBorderDoNotPushASideOut) {
    TempDir dir;
    Scene s;
    Card a; // Instax Mini with film edge print ("INSTAX", "FUJIFILM") along the top
    a.darkImage = true;
    a.labels = {{0.5, 1.5, 14, 2.5}, {40, 1.5, 13.5, 2.5}};
    const double margin = 0.02;
    s.wMm = a.w * (1 + 2 * margin);
    s.hMm = a.h + 2 * margin * a.w;
    s.dpi = 1400.0 / s.hMm * 25.4;
    a.cx = s.wMm / 2 * pxPerMm(s);
    a.cy = s.hMm / 2 * pxPerMm(s);
    s.cards = {a};
    const auto p = writeScene(dir, s, "one.tif", 72);
    const auto d = detect(p, 0);
    ASSERT_EQ(d.res.items.size(), 1u);
    const double pad = margin * a.w * pxPerMm(s);
    for (const Vec2& q : d.res.items[0].outer.quad.p) {
        EXPECT_GT(q.y, pad - 4.0);
        EXPECT_GT(q.x, pad - 4.0);
    }
}

// #131 (Windows: Scott's white Polaroids in a white margin of 255, untagged): the frame is 7-12 levels below
// the margin, and with the margin the file has nearly a Polaroid card's shape, so it was taken as one card
// filling the file. The card is found inside the margin.
TEST(Detection, WhitePolaroidInAWhiteMarginIsFoundInsideIt) {
    for (double margin : {0.02, 0.05}) {
        TempDir dir;
        Scene s;
        Card a; // Polaroid 600
        a.w = 88;
        a.h = 107;
        a.ix = 4.5;
        a.iy = 6;
        a.iw = 79;
        a.ih = 79;
        a.frame = {0.955, 0.955, 0.955};
        s.bg = 0.996;
        s.wMm = a.w * (1 + 2 * margin);
        s.hMm = a.h + 2 * margin * a.w;
        s.dpi = 1400.0 / s.hMm * 25.4;
        a.cx = s.wMm / 2 * pxPerMm(s);
        a.cy = s.hMm / 2 * pxPerMm(s);
        s.cards = {a};
        const auto p = writeScene(dir, s, "one.tif", 72);
        const auto d = detect(p, 0);
        ASSERT_EQ(d.res.items.size(), 1u) << "margin " << margin;
        // told from an Instax Square, which has nearly this shape, by where the picture sits
        EXPECT_EQ(d.res.items[0].filmTypeId, "polaroid_600") << "margin " << margin;
        const double pad = margin * a.w * pxPerMm(s);
        for (const Vec2& q : d.res.items[0].outer.quad.p) {
            EXPECT_GT(q.x, pad - 1.0 * pxPerMm(s)) << "margin " << margin;
            EXPECT_GT(q.y, pad - 1.0 * pxPerMm(s)) << "margin " << margin;
        }
    }
}

// #127, #131 (Mac: Scott's Polaroid 600 cards whose edges the scan has cut, 0046 alone and 0018 in a white
// margin): with the wrong resolution their outline is an Instax Square's, and with the margin taken as part
// of the card a circle seems to fit. Where the picture sits says Polaroid 600; it is never a sure other type.
TEST(Detection, ACutPolaroidIsNoSureInstaxSquareOrRound) {
    struct Case {
        double margin, dpi, tag;
        int reduced;
    };
    for (const Case& c :
         {Case{0, 1200 / 3.0, 72, 1}, Case{0, 122, 122, 1}, Case{0, 78, 78, 1}, Case{5, 340, 323, 0},
          Case{5, 340, 340, 0}, Case{5, 340, 357, 0}, Case{5, 243, 231, 0}, Case{5, 243, 255, 0}}) {
        TempDir dir;
        Scene s;
        Card a;
        a.w = c.reduced ? 86.7 : 79.2;
        a.h = c.reduced ? 104 : 95.5;
        a.ix = c.reduced ? 5.1 : 4.5;
        a.iy = c.reduced ? 4.3 : 4.4;
        a.iw = c.reduced ? 77 : 70.2;
        a.ih = c.reduced ? 79 : 71.8;
        a.frame = {0.955, 0.955, 0.955};
        s.bg = 0.996;
        s.wMm = a.w + 2 * c.margin;
        s.hMm = a.h + 2 * c.margin;
        s.dpi = c.dpi;
        a.cx = s.wMm / 2 * pxPerMm(s);
        a.cy = s.hMm / 2 * pxPerMm(s);
        s.cards = {a};
        const auto d = detect(writeScene(dir, s, "one.tif", c.tag), 0);
        ASSERT_EQ(d.res.items.size(), 1u) << c.margin << " mm, tag " << c.tag;
        const DetectedItem& it = d.res.items[0];
        EXPECT_TRUE(it.filmTypeId == "polaroid_600" || it.confidence <= 0.7)
            << c.margin << " mm, tag " << c.tag << ": " << it.filmTypeId << " " << it.confidence;
    }
}

// #131: a cropped photo of a card with strips of dark ground beside it, set into an even white margin,
// untagged. It is not "the whole file is one print": the card inside is found, also as a tilted one, and a
// Polaroid 600 is told from an Instax Square, which has nearly its shape, by where the picture sits. A black
// frame around a dark picture on such a strip cannot be told from it; the card is unsure then.
TEST(Detection, ACardOnADarkStripIsFoundInAWhiteMargin) {
    struct Case {
        const char* type;
        double w, h, ix, iy, side, strip, margin, angle;
        bool black;
    };
    for (const Case& c : {Case{"instax_square", 72, 86, 5, 7, 62, 2, 5, 1.3, false},
                          Case{"polaroid_600", 88, 107, 4.5, 6, 79, 2, 7, 1.3, false},
                          Case{"polaroid_600", 88, 107, 4.5, 6, 79, 1, 5, 1.3, false},
                          Case{"instax_square", 72, 86, 5, 7, 62, 1.5, 7, 0, true}}) {
        const std::string which = std::string(c.type) + " strip " + std::to_string(c.strip);
        TempDir dir;
        Scene s;
        s.bg = 1.0;
        s.wMm = c.w + 2 * (c.strip + c.margin);
        s.hMm = c.h + 2 * (c.strip + c.margin);
        s.dpi = 1000.0 / s.hMm * 25.4;
        Card a;
        a.w = c.w;
        a.h = c.h;
        a.ix = c.ix;
        a.iy = c.iy;
        a.iw = a.ih = c.side;
        a.angleDeg = c.angle;
        a.frame = {0.88, 0.88, 0.91};
        if (c.black) {
            a.frame = {0.08, 0.08, 0.08};
            a.flatImage = {0.07, 0.07, 0.08};
        }
        a.cx = s.wMm / 2 * pxPerMm(s);
        a.cy = s.hMm / 2 * pxPerMm(s);
        Card ground = a; // the dark ground: a card of one colour under the print
        ground.angleDeg = 0;
        ground.w = c.w + 2 * c.strip;
        ground.h = c.h + 2 * c.strip;
        ground.ix = ground.iy = 1;
        ground.iw = ground.w - 2;
        ground.ih = ground.h - 2;
        ground.frame = {0.09, 0.09, 0.10};
        ground.flatImage = ground.frame;
        s.cards = {ground, a};
        const auto p = writeScene(dir, s, "one.tif", 72);
        const auto d = detect(p, 0);
        ASSERT_EQ(d.res.items.size(), 1u) << which;
        const DetectedItem& it = d.res.items[0];
        EXPECT_EQ(it.filmTypeId, c.type) << which;
        EXPECT_TRUE(std::find(it.reasons.begin(), it.reasons.end(), "print_fills_scan") == it.reasons.end())
            << which;
        if (c.black) {
            EXPECT_LT(it.confidence, 0.6);
            continue;
        }
        EXPECT_GE(it.confidence, 0.8) << which;
        const Vec2 middle{a.cx, a.cy};
        const double t = c.angle * kPi / 180;
        for (const Vec2& q : it.outer.quad.p) {
            const Vec2 r = q - middle; // turned back upright
            const double x = std::abs(std::cos(t) * r.x + std::sin(t) * r.y),
                         y = std::abs(-std::sin(t) * r.x + std::cos(t) * r.y);
            EXPECT_NEAR(x, c.w / 2 * pxPerMm(s), 5.0) << which;
            EXPECT_NEAR(y, c.h / 2 * pxPerMm(s), 5.0) << which;
        }
    }
}

// Several prints of one film type in a file without a resolution. #145: three Polaroid 600 were called Instax
// Square, which has nearly their shape, at 1.00; where the pictures sit decides for all prints together, and
// the resolution follows. Grainy pixels in a small file: the cards grew together with the speckled background
// or were missed, though they stand out clearly.
TEST(Detection, SeveralUntaggedPrintsGetTheirTypeAndResolution) {
    for (const bool polaroid : {true, false})
        for (const double grain : {0.006, 0.05}) {
            const std::string which =
                std::string(polaroid ? "polaroid_600" : "instax_square") + " grain " + std::to_string(grain);
            TempDir dir;
            Scene s;
            s.dpi = 162;
            s.wMm = 240;
            s.hMm = 265;
            s.bg = 0.07;
            s.grain = grain;
            const double angles[4] = {2, -1.5, 0, 2.5};
            for (int k = 0; k < 4; ++k) {
                Card a;
                a.w = polaroid ? 88 : 72;
                a.h = polaroid ? 107 : 86;
                a.ix = polaroid ? 4.5 : 5;
                a.iy = polaroid ? 6 : 7;
                a.iw = a.ih = polaroid ? 79 : 62;
                a.angleDeg = angles[k];
                a.cx = (62 + 115 * (k % 2)) * pxPerMm(s);
                a.cy = (68 + 128 * (k / 2)) * pxPerMm(s);
                s.cards.push_back(a);
            }
            const auto d = detect(writeScene(dir, s, "four.tif", 72), 0);
            ASSERT_EQ(d.res.items.size(), 4u) << which;
            EXPECT_NEAR(d.res.dpiUsed, s.dpi, 0.03 * s.dpi) << which;
            for (const Card& c : s.cards) {
                const DetectedItem* it = nearest(d.res, c);
                EXPECT_EQ(it->filmTypeId, polaroid ? "polaroid_600" : "instax_square") << which;
                EXPECT_GE(it->confidence, 0.8) << which;
                EXPECT_NEAR(std::sqrt(area(it->outer)), std::sqrt(c.w * c.h) * pxPerMm(s), 4.0) << which;
            }
        }
}

// Pale frames on a pale ground in a grainy file: the outlines first found lie inside the frames and have
// another card's shape. The types of that shape are tried at the resolutions they imply (RFC-0004).
TEST(Detection, PalePrintsOnAPaleGroundAreNotTakenForSmallerCards) {
    TempDir dir;
    Scene s;
    s.dpi = 162;
    s.wMm = 240;
    s.hMm = 265;
    s.bg = 0.86;
    s.grain = 0.05;
    for (int k = 0; k < 2; ++k) {
        Card a;
        a.w = 88;
        a.h = 107;
        a.ix = 4.5;
        a.iy = 6;
        a.iw = a.ih = 79;
        a.frame = {0.92, 0.92, 0.92};
        a.angleDeg = k ? -2 : 1.5;
        a.cx = (62 + 115 * k) * pxPerMm(s);
        a.cy = 68 * pxPerMm(s);
        s.cards.push_back(a);
    }
    const auto d = detect(writeScene(dir, s, "pale.tif", 72), 0);
    ASSERT_EQ(d.res.items.size(), 2u);
    EXPECT_NEAR(d.res.dpiUsed, s.dpi, 0.03 * s.dpi);
    for (const DetectedItem& it : d.res.items)
        EXPECT_EQ(it.filmTypeId, "polaroid_600");
}

// #132: a black-frame print with a dark picture in a light margin, tagged with its true resolution. The pass
// at the tag finds the card (its picture area only placed, below 0.5); "the whole file is one print" at a
// measured scale must not replace it.
TEST(Detection, ATrueTagKeepsACardItFoundOverTheWholeFile) {
    for (double margin : {0.05, 0.08}) {
        TempDir dir;
        Scene s;
        Card a; // Instax Wide, black frame, dark picture
        a.w = 108;
        a.h = 86;
        a.ix = 4.5;
        a.iy = 6.5;
        a.iw = 99;
        a.ih = 62;
        a.frame = {0.06, 0.06, 0.06};
        a.darkImage = true;
        s.bg = 0.96;
        s.wMm = a.w * (1 + 2 * margin);
        s.hMm = a.h + 2 * margin * a.w;
        s.dpi = 1400.0 / s.wMm * 25.4;
        a.cx = s.wMm / 2 * pxPerMm(s);
        a.cy = s.hMm / 2 * pxPerMm(s);
        s.cards = {a};
        const auto p = writeScene(dir, s, "one.tif");
        const auto d = detect(p, 0);
        ASSERT_EQ(d.res.items.size(), 1u) << "margin " << margin;
        const DetectedItem& it = d.res.items[0];
        EXPECT_TRUE(std::find(it.reasons.begin(), it.reasons.end(), "print_fills_scan") == it.reasons.end())
            << "margin " << margin;
        const double pad = margin * a.w * pxPerMm(s);
        for (const Vec2& q : it.outer.quad.p) {
            EXPECT_GT(q.x, pad - 1.0 * pxPerMm(s)) << "margin " << margin;
            EXPECT_GT(q.y, pad - 1.0 * pxPerMm(s)) << "margin " << margin;
        }
    }
}

// #131: the endings of the measured search. A guess whose picture area was found where its film type has it
// goes before one whose picture area was only placed from the layout, even when the card's shape alone fits
// the other type better; between guesses of the same kind the earlier stays unless the later fits clearly
// better, and another type within 0.03 is reported as uncertain.
TEST(Detection, AFoundPictureAreaOutweighsACardShapeAlone) {
    using fk::detail::TypeEnding;
    bool uncertain = false;
    // Windows: Scott's Instax Square 0109 with a 5 % dark margin, no tag
    std::vector<TypeEnding> e = {{0.0063, 236, 0.8, true, true, "polaroid_600"},
                                 {0.0449, 292, 0.8, false, false, "instax_square"}};
    EXPECT_EQ(fk::detail::pickTypeEnding(e, uncertain).type, "instax_square");
    EXPECT_TRUE(uncertain);
    // synthetic Instax Square with a coloured frame and an 8 % margin
    e = {{0.0261, 297, 0.8, true, true, "polaroid_600"}, {0.0240, 371, 0.8, false, false, "instax_square"}};
    EXPECT_EQ(fk::detail::pickTypeEnding(e, uncertain).type, "instax_square");
    EXPECT_TRUE(uncertain);
    // both picture areas found: the clearly better fit wins and is certain
    e = {{0.0727, 297, 0.8, false, false, "polaroid_600"}, {0.0100, 371, 0.8, false, false, "instax_square"}};
    EXPECT_EQ(fk::detail::pickTypeEnding(e, uncertain).type, "instax_square");
    EXPECT_FALSE(uncertain);
    // a found picture area that fits badly does not count as found
    e = {{0.0100, 332, 0.8, true, false, "polaroid_600"}, {0.0900, 407, 0.8, false, false, "instax_square"}};
    EXPECT_EQ(fk::detail::pickTypeEnding(e, uncertain).type, "polaroid_600");
    EXPECT_FALSE(uncertain);
    // neither picture area found: the earlier stays within 0.01
    e = {{0.0199, 332, 0.8, true, true, "polaroid_600"}, {0.0126, 407, 0.8, true, false, "instax_square"}};
    EXPECT_EQ(fk::detail::pickTypeEnding(e, uncertain).type, "polaroid_600");
    EXPECT_TRUE(uncertain);
}

// Perf audit #4 (U038a): the proxy and stage B decode row ranges in parallel with one reader each; the
// detection must be the same, value for value, as the serial pass.
TEST(Detection, ParallelDecodingGivesIdenticalDetection) {
    TempDir dir;
    const Scene s = twoMinis();
    const auto p = writeScene(dir, s, "two.tif");
    fk::detail::setDecodeThreads(1);
    const auto serial = detect(p, 2);
    fk::detail::setDecodeThreads(3);
    const auto parallel = detect(p, 2);
    fk::detail::setDecodeThreads(0);
    ASSERT_EQ(serial.proxy.rgb.size(), parallel.proxy.rgb.size());
    EXPECT_EQ(std::memcmp(serial.proxy.rgb.data(), parallel.proxy.rgb.data(),
                          serial.proxy.rgb.size() * sizeof(float)),
              0);
    ASSERT_EQ(serial.res.items.size(), 2u);
    ASSERT_EQ(parallel.res.items.size(), serial.res.items.size());
    for (size_t i = 0; i < serial.res.items.size(); ++i) {
        const DetectedItem &a = serial.res.items[i], &b = parallel.res.items[i];
        for (int k = 0; k < 4; ++k) {
            EXPECT_EQ(a.outer.quad.p[k].x, b.outer.quad.p[k].x);
            EXPECT_EQ(a.outer.quad.p[k].y, b.outer.quad.p[k].y);
            EXPECT_EQ(a.inner.quad.p[k].x, b.inner.quad.p[k].x);
            EXPECT_EQ(a.inner.quad.p[k].y, b.inner.quad.p[k].y);
        }
        EXPECT_EQ(a.confidence, b.confidence);
        EXPECT_EQ(a.upright, b.upright);
        EXPECT_EQ(a.filmTypeId, b.filmTypeId);
    }
}

// U075: the helper that runs the guesses of the resolution search. For every count of guesses, every count
// at the same time and every guess that ends the search: the results are taken in order, each once, none
// beyond the one that ends it, and no guess is made beyond the batch that holds it.
TEST(Detection, GuessBatchesAreTakenInOrderAndEndWhereTheLoopEnds) {
    for (size_t n = 0; n <= 18; ++n)
        for (size_t atOnce = 0; atOnce <= 6; ++atOnce)
            for (size_t end = 0; end <= n; ++end) { // end == n: no guess ends the search
                std::vector<std::atomic<int>> made(n);
                std::vector<size_t> taken;
                std::vector<int> values;
                fk::detail::inOrderAtOnce(
                    n, atOnce,
                    [&](size_t i) {
                        made[i].fetch_add(1);
                        return static_cast<int>(i * i + 7);
                    },
                    [&](size_t i, int&& v) {
                        taken.push_back(i);
                        values.push_back(v);
                        return i == end;
                    });
                const std::string at = "n " + std::to_string(n) + ", at once " + std::to_string(atOnce) +
                                       ", ends at " + std::to_string(end);
                const size_t want = std::min(n, end + 1);
                ASSERT_EQ(taken.size(), want) << at;
                for (size_t i = 0; i < want; ++i) {
                    EXPECT_EQ(taken[i], i) << at;
                    EXPECT_EQ(values[i], static_cast<int>(i * i + 7)) << at;
                }
                const size_t batch = std::max<size_t>(1, atOnce);
                const size_t reach = std::min(n, (want + batch - 1) / batch * batch);
                for (size_t i = 0; i < n; ++i)
                    EXPECT_EQ(made[i].load(), i < reach ? 1 : 0) << at << ", guess " << i;
            }
}

// U075: the search for the resolution of a file without a trusted tag runs several guesses at the same time.
// The result is the one of the guesses run one after the other, in every field: two prints, one print
// cropped to its card (the guess at which the print fills the scan), and a picture without prints (every
// guess is run, none wins).
TEST(Detection, GuessesOnSeveralThreadsGiveTheSameResult) {
    TempDir dir;
    std::vector<std::pair<std::filesystem::path, int>> files;
    const Scene two = twoMinis();
    files.emplace_back(writeScene(dir, two, "untagged.tif", -1), 2);
    files.emplace_back(writeScene(dir, two, "tag72.tif", 72), 0);
    {
        Scene s;
        Card a;
        s.wMm = a.w + 1.2;
        s.hMm = a.h + 1.2;
        s.bg = 0.05;
        a.cx = s.wMm / 2 * pxPerMm(s);
        a.cy = s.hMm / 2 * pxPerMm(s);
        s.cards = {a};
        files.emplace_back(writeScene(dir, s, "single.tif", -1), 0);
    }
    {
        const int W = 900, H = 640;
        ImageBuffer img = std::move(ImageBuffer::create(W, H, 3, 8).value());
        uint32_t seed = 777;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                seed = seed * 1664525u + 1013904223u;
                const double t = 0.5 + 0.3 * std::sin(x * 0.021 + std::sin(y * 0.009) * 2.5) +
                                 0.08 * (((seed >> 8) & 0xffff) / 65535.0 - 0.5);
                for (int k = 0; k < 3; ++k)
                    img.row(y)[x * 3 + k] =
                        static_cast<uint8_t>(std::clamp((140 - 30 * k) * t + 50, 0.0, 255.0));
            }
        const auto p = dir / "noprints.tif";
        fk::test::TestTiffOptions o;
        o.dpi = -1;
        fk::test::writeTestTiff(p, img, o);
        files.emplace_back(p, 0);
    }
    for (size_t f = 0; f < files.size(); ++f) {
        const auto& [p, expected] = files[f];
        const std::string name = p.filename().string();
        fk::detail::setDetectThreads(1);
        const auto one = detect(p, expected);
        // the scenes are the ones meant: prints where there are prints, none where there are none
        EXPECT_EQ(one.res.items.size(), f < 2 ? 2u : f == 2 ? 1u : 0u) << name;
        for (const int threads : f == 0 ? std::vector<int>{2, 3, 4} : std::vector<int>{4}) {
            fk::detail::setDetectThreads(threads);
            const auto many = detect(p, expected);
            const std::string at = name + ", " + std::to_string(threads) + " threads";
            EXPECT_EQ(one.res.warnings, many.res.warnings) << at;
            EXPECT_EQ(one.res.dpiUsed, many.res.dpiUsed) << at;
            EXPECT_EQ(one.res.proxyScale, many.res.proxyScale) << at;
            ASSERT_EQ(one.res.items.size(), many.res.items.size()) << at;
            for (size_t i = 0; i < one.res.items.size(); ++i) {
                const DetectedItem &a = one.res.items[i], &b = many.res.items[i];
                EXPECT_TRUE(a.outer == b.outer) << at;
                EXPECT_TRUE(a.inner == b.inner) << at;
                EXPECT_EQ(a.cornerRadiusPx, b.cornerRadiusPx) << at;
                EXPECT_EQ(a.filmTypeId, b.filmTypeId) << at;
                EXPECT_EQ(a.upright, b.upright) << at;
                EXPECT_EQ(a.confidence, b.confidence) << at;
                EXPECT_EQ(a.outerConfidence, b.outerConfidence) << at;
                EXPECT_EQ(a.innerConfidence, b.innerConfidence) << at;
                EXPECT_EQ(a.reasons, b.reasons) << at;
                EXPECT_EQ(a.refineOffsetPx, b.refineOffsetPx) << at;
                EXPECT_EQ(a.contrast, b.contrast) << at;
            }
        }
        fk::detail::setDetectThreads(0);
    }
}

// U095: the search for one card (a sharp print on a blurred ground, a bright card on a dark one) is asked up
// to four times for a reading of a file. A finder that found no card does not look again, and the passes at
// a found card's guesses run at the same time. The result is the one of looking every time with the passes
// one after the other.
TEST(Detection, TheSearchForOneCardLooksOnceAndFindsTheSame) {
    struct Reset {
        ~Reset() {
            fk::detail::setCardSearchReuse(true);
            fk::detail::setDetectThreads(0);
        }
    } reset;
    CancelToken cancel;
    int fewerSharp = 0, fewerBright = 0, severalPasses = 0;
    uint64_t sharpCards = 0, brightCards = 0;
    // one print that fills the file (no card: the bright one is asked for twice); a tag that finds nothing
    // and a page of text (no card, asked by both parts of the search); a dark margin; a re-photographed
    // print and prints on a blurred copy of themselves (a card with two guesses)
    for (const char* name :
         {"polaroid_13-2k.jpg", "synthetic-instax-mini-tag115.jpg", "synthetic-page-of-text-1400.jpg",
          "synthetic-polaroid-600-black-dark-e5.jpg", "raf-7431-2k.jpg", "patterned-491-1400.jpg",
          "patterned-494-2k.jpg", "phone-bed-1p-2k.jpg"}) {
        auto src = openScan(std::filesystem::path(FK_REAL_DIR) / name);
        ASSERT_TRUE(src.ok()) << name;
        auto proxy = buildProxy(**src, 3000, cancel, {});
        ASSERT_TRUE(proxy.ok()) << name;
        const auto run = [&](bool reuse, int threads, detail::CardSearchWork& work) {
            fk::detail::setCardSearchReuse(reuse);
            fk::detail::setDetectThreads(threads);
            const detail::CardSearchWork before = detail::cardSearchWork();
            auto r = detectPrints(**src, *proxy, DetectParams{}, cancel, {});
            const detail::CardSearchWork after = detail::cardSearchWork();
            work = {after.sharp - before.sharp, after.bright - before.bright, after.passes - before.passes,
                    after.sharpFound - before.sharpFound, after.brightFound - before.brightFound};
            return r;
        };
        detail::CardSearchWork a{}, b{};
        const auto one = run(false, 1, a);
        const auto many = run(true, 3, b);
        ASSERT_TRUE(one.ok()) << name;
        ASSERT_TRUE(many.ok()) << name;
        EXPECT_EQ(one->warnings, many->warnings) << name;
        EXPECT_EQ(one->dpiUsed, many->dpiUsed) << name;
        EXPECT_EQ(one->proxyScale, many->proxyScale) << name;
        ASSERT_EQ(one->items.size(), many->items.size()) << name;
        for (size_t i = 0; i < one->items.size(); ++i) {
            const DetectedItem &x = one->items[i], &y = many->items[i];
            EXPECT_TRUE(x.outer == y.outer) << name;
            EXPECT_TRUE(x.inner == y.inner) << name;
            EXPECT_EQ(x.cornerRadiusPx, y.cornerRadiusPx) << name;
            EXPECT_EQ(x.filmTypeId, y.filmTypeId) << name;
            EXPECT_EQ(x.upright, y.upright) << name;
            EXPECT_EQ(x.confidence, y.confidence) << name;
            EXPECT_EQ(x.outerConfidence, y.outerConfidence) << name;
            EXPECT_EQ(x.innerConfidence, y.innerConfidence) << name;
            EXPECT_EQ(x.reasons, y.reasons) << name;
            EXPECT_EQ(x.refineOffsetPx, y.refineOffsetPx) << name;
            EXPECT_EQ(x.contrast, y.contrast) << name;
        }
        // the search was asked (the files are the ones meant); what is left out is a finder, never a pass
        EXPECT_GT(a.sharp + a.bright, 0u) << name;
        EXPECT_LE(b.sharp, a.sharp) << name;
        EXPECT_LE(b.bright, a.bright) << name;
        EXPECT_EQ(b.passes, a.passes) << name;
        EXPECT_EQ(b.sharpFound, a.sharpFound) << name;
        EXPECT_EQ(b.brightFound, a.brightFound) << name;
        sharpCards += b.sharpFound;
        brightCards += b.brightFound;
        fewerSharp += b.sharp < a.sharp;
        fewerBright += b.bright < a.bright;
        severalPasses += a.passes >= 2;
    }
    EXPECT_GE(fewerSharp, 2);
    EXPECT_GE(fewerBright, 3);
    EXPECT_GE(severalPasses, 2);
    // both kinds of card are among the files: the two prints on a blurred copy of themselves and the one in
    // a dark margin are found by their sharpness, the re-photographed print as a bright card
    EXPECT_GE(sharpCards, 3u);
    EXPECT_GE(brightCards, 1u);
}

// U086: prints of different sizes in one photo (nearer to and further from a phone's camera) are refined in
// one pass over the file, each with its own resolution. What every print gets is what a call for that print
// alone gives, whatever else is in the call.
namespace {
/// The same card at three distances (1, 1.5 and 0.75 times the size) in one scan, or at four (1.2 times as
/// well), with the outlines as a search on a small copy leaves them: a little too large and a pixel or two
/// off.
struct ThreeSizes {
    Scene s;
    std::filesystem::path path;
    std::vector<DetectedItem> start;
    std::vector<double> dpi; ///< the resolution of each print
};
ThreeSizes threeSizes(const TempDir& dir, bool aFourth = false) {
    ThreeSizes made;
    Scene& s = made.s;
    s.wMm = 260;
    s.hMm = 200;
    const std::array<double, 4> size{1.0, 1.5, 0.75, 1.2};
    const std::array<std::array<double, 3>, 4> at{
        {{40, 60, 2.5}, {125, 95, -4.0}, {215, 50, 88.0}, {215, 140, 3.0}}};
    const size_t n = aFourth ? 4 : 3;
    for (size_t k = 0; k < n; ++k) {
        Card c;
        c.cx = at[k][0] * pxPerMm(s);
        c.cy = at[k][1] * pxPerMm(s);
        c.angleDeg = at[k][2];
        for (double* v : {&c.w, &c.h, &c.ix, &c.iy, &c.iw, &c.ih})
            *v *= size[k];
        s.cards.push_back(c);
    }
    made.path = writeScene(dir, s, "sizes.tif");
    for (size_t k = 0; k < n; ++k) {
        const Card& c = s.cards[k];
        const auto quad = [&](double x, double y, double w, double h, double grow, Vec2 shift) {
            std::array<Vec2, 4> q{toScan(s, c, x, y), toScan(s, c, x + w, y), toScan(s, c, x + w, y + h),
                                  toScan(s, c, x, y + h)};
            const Vec2 mid = (q[0] + q[2]) * 0.5;
            for (Vec2& v : q)
                v = mid + (v - mid) * grow + shift;
            return Shape::fromQuad(normalizeQuad(q));
        };
        DetectedItem it;
        it.outer = quad(0, 0, c.w, c.h, 1.012, {1.5, -1.0});
        it.inner = quad(c.ix, c.iy, c.iw, c.ih, 0.99, {-1.0, 1.5});
        it.innerConfidence = 0.7;
        made.dpi.push_back(s.dpi * size[k]);
        it.cornerRadiusPx = 1.5 * made.dpi.back() / 25.4;
        made.start.push_back(it);
    }
    return made;
}

void expectSameRefinement(const DetectedItem& a, const detail::RefineStats& sa, const DetectedItem& b,
                          const detail::RefineStats& sb, const std::string& what) {
    EXPECT_TRUE(a.outer == b.outer) << what;
    EXPECT_TRUE(a.inner == b.inner) << what;
    EXPECT_EQ(a.refineOffsetPx, b.refineOffsetPx) << what;
    EXPECT_EQ(a.innerConfidence, b.innerConfidence) << what;
    EXPECT_EQ(sa.validFraction, sb.validFraction) << what;
    EXPECT_EQ(sa.contrast, sb.contrast) << what;
    EXPECT_EQ(sa.residualSigma, sb.residualSigma) << what;
    EXPECT_EQ(sa.sidesLocked, sb.sidesLocked) << what;
    EXPECT_EQ(sa.measured, sb.measured) << what;
    EXPECT_EQ(sa.sidesKept, sb.sidesKept) << what;
    EXPECT_EQ(sa.sideMeasured, sb.sideMeasured) << what;
    EXPECT_EQ(sa.innerValidFraction, sb.innerValidFraction) << what;
    EXPECT_TRUE(sa.outside == sb.outside) << what;
}

/// A source that says itself whether it holds its picture, and counts the passes over it: a pass begins
/// where the rows asked for start again further up.
class CountingSource final : public TiffSource {
  public:
    CountingSource(TiffSource& in, bool holdsPicture) : in_(in), holdsPicture_(holdsPicture) {}
    const ImageInfo& info() const override { return in_.info(); }
    Status readRows(int64_t y0, int64_t rows, int64_t x0, int64_t width, uint8_t* dst,
                    size_t dstStride) override {
        if (y0 < last_) ++passes_;
        last_ = y0;
        return in_.readRows(y0, rows, x0, width, dst, dstStride);
    }
    const MetadataSet& metadata() const override { return in_.metadata(); }
    TiffAccessPath accessPath() const override { return in_.accessPath(); }
    void setCacheBudget(uint64_t bytes) override { in_.setCacheBudget(bytes); }
    uint64_t cachedBytes() const override {
        return holdsPicture_ ? static_cast<uint64_t>(info().rowBytes()) * static_cast<uint64_t>(info().height)
                             : 0;
    }
    uint64_t decodeCount() const override { return in_.decodeCount(); }
    uint64_t restartCount() const override { return in_.restartCount(); }
    int passes() const { return passes_; }

  private:
    TiffSource& in_;
    bool holdsPicture_;
    int64_t last_ = std::numeric_limits<int64_t>::max();
    int passes_ = 0;
};
} // namespace

TEST(Detection, RefinementWithAResolutionPerPrintIsTheOneOfEachPrintAlone) {
    TempDir dir;
    const ThreeSizes made = threeSizes(dir);
    const Scene& s = made.s;
    const std::vector<DetectedItem>& start = made.start;
    const std::vector<double>& dpi = made.dpi;
    auto src = openTiff(made.path);
    ASSERT_TRUE(src.ok());

    CancelToken cancel;
    const auto& expectSame = expectSameRefinement;
    struct Variant {
        int proxyScale;
        double reachMm;
        bool keepUnmeasured, lockASide;
        double innerOffPx = 0; ///< the large print's picture area starts this far off, along the card
        bool onTheEdge = false;
    };
    bool edgeDiffers = false;
    for (const Variant& v :
         {Variant{4, 3.0, false, false}, Variant{4, 0.0, false, false}, Variant{8, 3.0, true, false, 36.0},
          Variant{2, 3.0, false, true}, Variant{4, 3.0, false, false, 0.0, true}}) {
        const std::string what = "scale " + std::to_string(v.proxyScale) + ", reach " +
                                 std::to_string(v.reachMm) + (v.keepUnmeasured ? ", kept" : "") +
                                 (v.lockASide ? ", locked" : "") + (v.onTheEdge ? ", on the edge" : "");
        std::vector<std::array<bool, 4>> locked(3, std::array<bool, 4>{});
        locked[1][2] = true;
        const auto* lock = v.lockASide ? &locked : nullptr;

        // A picture area found 36 px off is within the large print's reach (3 mm at its resolution) and
        // beyond the first print's: how far a side may move is the print's own limit too.
        std::vector<DetectedItem> from = start;
        const double turn = s.cards[1].angleDeg * kPi / 180;
        for (Vec2& q : from[1].inner.quad.p)
            q = q + Vec2{std::cos(turn), std::sin(turn)} * v.innerOffPx;

        std::vector<DetectedItem> together = from;
        std::vector<detail::RefineStats> stats;
        ASSERT_TRUE(detail::refineItems(**src, together, dpi, v.proxyScale, 1.0, stats, cancel, {}, lock,
                                        v.keepUnmeasured, v.reachMm, v.onTheEdge)
                        .ok());
        ASSERT_EQ(stats.size(), 3u);
        for (size_t k = 0; k < 3; ++k) {
            std::vector<DetectedItem> alone{from[k]};
            std::vector<detail::RefineStats> st;
            const std::vector<std::array<bool, 4>> lockOne{locked[k]};
            ASSERT_TRUE(detail::refineItems(**src, alone, dpi[k], v.proxyScale, 1.0, st, cancel, {},
                                            v.lockASide ? &lockOne : nullptr, v.keepUnmeasured, v.reachMm,
                                            v.onTheEdge)
                            .ok());
            expectSame(together[k], stats[k], alone[0], st[0], what + ", print " + std::to_string(k));
            // the scene is the one meant: the sides are found, within a pixel and the safety margin
            EXPECT_TRUE(st[0].measured) << what;
            if (!v.keepUnmeasured && !v.lockASide) {
                // along the edge points, a side may cut them; the outline outside all of them does not
                const Shape& around = v.onTheEdge ? st[0].outside : alone[0].outer;
                EXPECT_GE(worstContainment(s, s.cards[k], around), -0.5) << what;
                EXPECT_LE(maxCornerError(s, s.cards[k], alone[0].outer), 6.0) << what;
            }
            if (v.onTheEdge && !(st[0].outside == alone[0].outer)) edgeDiffers = true;
        }
        // and the resolution matters: with the first print's resolution for all, the large print's result
        // is another one
        std::vector<DetectedItem> oneSize = from;
        std::vector<detail::RefineStats> st;
        ASSERT_TRUE(detail::refineItems(**src, oneSize, dpi[0], v.proxyScale, 1.0, st, cancel, {}, lock,
                                        v.keepUnmeasured, v.reachMm, v.onTheEdge)
                        .ok());
        expectSame(together[0], stats[0], oneSize[0], st[0], what + ", first print with its own resolution");
        if (v.reachMm > 0 && !v.keepUnmeasured && !v.lockASide) {
            EXPECT_FALSE(together[1].outer == oneSize[1].outer && stats[1].contrast == st[1].contrast &&
                         stats[1].validFraction == st[1].validFraction)
                << what;
        }
    }

    // the scene tells the two kinds of outline apart, so the comparison above covers both
    EXPECT_TRUE(edgeDiffers);

    // a resolution for every item, or an error
    std::vector<DetectedItem> items = start;
    std::vector<detail::RefineStats> stats;
    const auto bad =
        detail::refineItems(**src, items, std::vector<double>{300.0, 450.0}, 4, 1.0, stats, cancel, {});
    ASSERT_FALSE(bad.ok());
    EXPECT_EQ(bad.error().code, Errc::invalid_argument);
}

// U097: the refinement analysed every outer line twice, once to learn the print's contrast and once with it.
// Only a profile that the scan's border cuts off reads that contrast, so every other line keeps what it said
// alone; and several prints are analysed at the same time. The outlines must be the ones of the earlier way,
// every line twice and one print after the other, also where prints lie over the scan's border.
TEST(Detection, AnOutlineIsRefinedTheSameWithEveryLineAnalysedTwice) {
    TempDir dir;
    struct Reset {
        ~Reset() {
            detail::setRefineAsBefore(false);
            detail::setDetectThreads(0);
        }
    } reset;
    CancelToken cancel;

    struct Made {
        Scene s;
        std::filesystem::path path;
        std::vector<DetectedItem> start;
        std::vector<double> dpi;
        enum { inside, cut, fills, margin } kind = inside; ///< where the prints lie in the scan
    };
    std::vector<Made> scenes;
    {
        const ThreeSizes sizes = threeSizes(dir, true);
        scenes.push_back({sizes.s, sizes.path, sizes.start, sizes.dpi, Made::inside});
    }
    const auto startOf = [](const Scene& s, const Card& c) {
        const auto quad = [&](double x, double y, double w, double h, double grow, Vec2 shift) {
            std::array<Vec2, 4> q{toScan(s, c, x, y), toScan(s, c, x + w, y), toScan(s, c, x + w, y + h),
                                  toScan(s, c, x, y + h)};
            const Vec2 mid = (q[0] + q[2]) * 0.5;
            for (Vec2& v : q)
                v = mid + (v - mid) * grow + shift;
            return Shape::fromQuad(normalizeQuad(q));
        };
        DetectedItem it;
        it.outer = quad(0, 0, c.w, c.h, 1.012, {1.5, -1.0});
        it.inner = quad(c.ix, c.iy, c.iw, c.ih, 0.99, {-1.0, 1.5});
        it.innerConfidence = 0.7;
        it.cornerRadiusPx = 1.5 * pxPerMm(s);
        return it;
    };
    {
        // a print with a sliver of ground between it and the left border, one over the top border at an
        // angle, one whose paper goes on beyond the right border, and one that is whole, with a dark label
        // on its right edge: the profiles that end on it do not end on this side's paper
        Made made;
        made.kind = Made::cut;
        Scene& s = made.s;
        s.wMm = 260;
        s.hMm = 130;
        const double mm = pxPerMm(s);
        const std::array<std::array<double, 3>, 4> at{
            {{27.0 + 0.45, 70, 0.0}, {95, 38, 4.0}, {260.0 - 22.0, 75, 0.0}, {160, 68, -3.0}}};
        for (const auto& a : at) {
            Card c;
            c.cx = a[0] * mm;
            c.cy = a[1] * mm;
            c.angleDeg = a[2];
            s.cards.push_back(c);
        }
        s.cards[3].patches.push_back({{s.cards[3].w - 7.0, 30.0, 7.0, 12.0}, {0.30, 0.30, 0.33}});
        made.path = writeScene(dir, s, "cut.tif");
        for (const Card& c : s.cards) {
            made.start.push_back(startOf(s, c));
            made.dpi.push_back(s.dpi);
        }
        scenes.push_back(std::move(made));
    }
    {
        // a print that fills the scan: the border cuts every profile off, so no contrast is known
        Made made;
        made.kind = Made::fills;
        Scene& s = made.s;
        s.wMm = 54;
        s.hMm = 86;
        Card c;
        c.cx = 27 * pxPerMm(s);
        c.cy = 43 * pxPerMm(s);
        s.cards.push_back(c);
        made.path = writeScene(dir, s, "fills.tif");
        made.start.push_back(startOf(s, c));
        made.dpi.push_back(s.dpi);
        scenes.push_back(std::move(made));
    }
    {
        // a print with 1.2 mm of ground around it: the border cuts every profile off, but each one sees the
        // edge, and the print has no contrast from whole profiles to give them: every line keeps what it
        // said alone. A pale label on its right edge differs from the paper by less than a quarter of
        // the contrast: the lines that end on it are not taken, because no contrast of the side is known.
        Made made;
        made.kind = Made::margin;
        Scene& s = made.s;
        s.wMm = 54 + 2.4;
        s.hMm = 86 + 2.4;
        Card c;
        c.cx = 0.5 * s.wMm * pxPerMm(s);
        c.cy = 0.5 * s.hMm * pxPerMm(s);
        c.patches.push_back({{c.w - 7.0, 30.0, 7.0, 12.0}, {0.87, 0.87, 0.85}});
        s.cards.push_back(c);
        made.path = writeScene(dir, s, "margin.tif");
        made.start.push_back(startOf(s, c));
        made.dpi.push_back(s.dpi);
        scenes.push_back(std::move(made));
    }

    struct Variant {
        int proxyScale;
        double reachMm;
        bool keepUnmeasured, lockASide, onTheEdge;
    };
    uint64_t againWhereCut = 0;
    for (const Made& made : scenes) {
        auto src = openTiff(made.path);
        ASSERT_TRUE(src.ok());
        for (const Variant& v : {Variant{4, 0.0, false, false, false}, Variant{2, 3.0, false, false, false},
                                 Variant{4, 3.0, true, false, false}, Variant{4, 0.0, false, true, false},
                                 Variant{4, 3.0, false, false, true}}) {
            const std::string what = std::string(made.kind == Made::inside  ? "inside"
                                                 : made.kind == Made::cut   ? "over the border"
                                                 : made.kind == Made::fills ? "fills the scan"
                                                                            : "in a narrow margin") +
                                     ", scale " + std::to_string(v.proxyScale) + ", reach " +
                                     std::to_string(v.reachMm) + (v.keepUnmeasured ? ", kept" : "") +
                                     (v.lockASide ? ", locked" : "") + (v.onTheEdge ? ", on the edge" : "");
            std::vector<std::array<bool, 4>> locked(made.start.size(), std::array<bool, 4>{});
            locked.back()[2] = true;
            const auto* lock = v.lockASide ? &locked : nullptr;
            const auto refined = [&](bool asBefore, int threads, std::vector<detail::RefineStats>& stats,
                                     detail::RefineWork& work) {
                detail::setRefineAsBefore(asBefore);
                detail::setDetectThreads(threads);
                std::vector<DetectedItem> items = made.start;
                const detail::RefineWork before = detail::refineWork();
                EXPECT_TRUE(detail::refineItems(**src, items, made.dpi, v.proxyScale, 1.0, stats, cancel, {},
                                                lock, v.keepUnmeasured, v.reachMm, v.onTheEdge)
                                .ok());
                const detail::RefineWork after = detail::refineWork();
                work = {after.outerLines - before.outerLines, after.again - before.again};
                return items;
            };
            std::vector<detail::RefineStats> stEarlier, stNow, stOneThread;
            detail::RefineWork wEarlier, wNow, wOneThread;
            const auto earlier = refined(true, 1, stEarlier, wEarlier);
            const auto now = refined(false, 3, stNow, wNow);
            const auto oneThread = refined(false, 1, stOneThread, wOneThread);
            ASSERT_EQ(now.size(), made.start.size());
            ASSERT_EQ(stNow.size(), made.start.size());
            for (size_t k = 0; k < now.size(); ++k) {
                const std::string print = what + ", print " + std::to_string(k);
                expectSameRefinement(now[k], stNow[k], earlier[k], stEarlier[k], print);
                expectSameRefinement(oneThread[k], stOneThread[k], earlier[k], stEarlier[k], print);
                EXPECT_TRUE(stNow[k].measured) << print;
            }
            // the work: as many lines, and a second analysis for the ones that the border cuts off only
            EXPECT_GT(wNow.outerLines, 0u) << what;
            EXPECT_EQ(wNow.outerLines, wEarlier.outerLines) << what;
            EXPECT_EQ(wOneThread.again, wNow.again) << what;
            if (!v.lockASide)
                EXPECT_EQ(wEarlier.again, wEarlier.outerLines) << what;
            else
                EXPECT_LT(wEarlier.again, wEarlier.outerLines) << what;
            if (made.kind == Made::cut) {
                EXPECT_GT(wNow.again, 0u) << what;
                EXPECT_LT(4 * wNow.again, wNow.outerLines) << what;
                againWhereCut += wNow.again;
            } else {
                EXPECT_EQ(wNow.again, 0u) << what;
            }
            // the label is seen: some lines of the whole print's right side are not taken
            if (made.kind == Made::cut) {
                EXPECT_LT(stNow[3].validFraction, 0.97) << what;
                EXPECT_GT(stNow[3].validFraction, 0.80) << what;
            }
            // and so is the pale label of the print in the narrow margin, where no line is analysed again
            if (made.kind == Made::margin) {
                EXPECT_LT(stNow[0].validFraction, 0.97) << what;
                EXPECT_GT(stNow[0].validFraction, 0.90) << what;
            }
            // and the outlines are the cards': both ways are not wrong together
            if (made.kind != Made::fills && !v.keepUnmeasured && !v.lockASide && !v.onTheEdge) {
                for (size_t k = 0; k < now.size(); ++k) {
                    if (made.kind == Made::cut && k < 3) continue; // a side lies at or beyond the border
                    EXPECT_GE(worstContainment(made.s, made.s.cards[k], now[k].outer), -0.5) << what << k;
                    EXPECT_LE(maxCornerError(made.s, made.s.cards[k], now[k].outer), 6.0) << what << k;
                }
            }
        }
    }
    EXPECT_GT(againWhereCut, 0u);
}

// U097: the check of a scan's resolution tag refines outlines only. Without the lines of the picture areas
// an outline must be the one refined together with them, and the picture area stays as it was.
TEST(Detection, AnOutlineRefinedAloneIsTheOneRefinedWithItsPicture) {
    TempDir dir;
    const ThreeSizes made = threeSizes(dir, true);
    auto src = openTiff(made.path);
    ASSERT_TRUE(src.ok());
    CancelToken cancel;
    std::vector<DetectedItem> start = made.start;
    {
        // one round picture area among them
        const Card& c = made.s.cards[2];
        const Vec2 mid = toScan(made.s, c, c.ix + c.iw / 2, c.iy + c.ih / 2);
        const double r = 0.5 * c.iw * made.dpi[2] / 25.4 / 0.75 * 0.75;
        start[2].inner = Shape::fromEllipse({mid, r, r, 0});
    }
    for (const bool onTheEdge : {false, true}) {
        std::vector<DetectedItem> with = start, alone = start;
        std::vector<detail::RefineStats> stWith, stAlone;
        ASSERT_TRUE(detail::refineItems(**src, with, made.dpi, 4, 1.0, stWith, cancel, {}, nullptr, false,
                                        3.0, onTheEdge)
                        .ok());
        ASSERT_TRUE(detail::refineItems(**src, alone, made.dpi, 4, 1.0, stAlone, cancel, {}, nullptr, false,
                                        3.0, onTheEdge, false)
                        .ok());
        size_t picturesMoved = 0;
        for (size_t k = 0; k < start.size(); ++k) {
            const std::string what =
                std::string(onTheEdge ? "on the edge, " : "") + "print " + std::to_string(k);
            EXPECT_TRUE(alone[k].outer == with[k].outer) << what;
            EXPECT_FALSE(alone[k].outer == start[k].outer) << what;
            EXPECT_EQ(alone[k].refineOffsetPx, with[k].refineOffsetPx) << what;
            EXPECT_EQ(stAlone[k].validFraction, stWith[k].validFraction) << what;
            EXPECT_EQ(stAlone[k].contrast, stWith[k].contrast) << what;
            EXPECT_EQ(stAlone[k].residualSigma, stWith[k].residualSigma) << what;
            EXPECT_EQ(stAlone[k].sidesLocked, stWith[k].sidesLocked) << what;
            EXPECT_EQ(stAlone[k].measured, stWith[k].measured) << what;
            EXPECT_EQ(stAlone[k].sidesKept, stWith[k].sidesKept) << what;
            EXPECT_EQ(stAlone[k].sideMeasured, stWith[k].sideMeasured) << what;
            EXPECT_TRUE(stAlone[k].outside == stWith[k].outside) << what;
            EXPECT_TRUE(stAlone[k].measured) << what;
            EXPECT_EQ(stAlone[k].sidesKept, 0) << what;
            // the picture area: untouched and unread
            EXPECT_TRUE(alone[k].inner == start[k].inner) << what;
            EXPECT_EQ(alone[k].innerConfidence, start[k].innerConfidence) << what;
            EXPECT_EQ(stAlone[k].innerValidFraction, 0.0) << what;
            EXPECT_GT(stWith[k].innerValidFraction, 0.0) << what;
            picturesMoved += !(with[k].inner == start[k].inner);
        }
        EXPECT_GE(picturesMoved, 3u); // with its lines, a picture area is put on its edges
    }
}

// U086: once the proxy is built, a scan that fits the source's cache is held decoded. The refinement pass
// then reads from that cache alone. Before, a pass of 32 MB or more opened further readers, which decoded
// the file again: 0.36 s instead of 0.006 s for a 51 MB scan.
TEST(Detection, PrintsOfSeveralSizesShareOnePassUnlessTheSourceHoldsThePicture) {
    TempDir dir;
    const ThreeSizes made = threeSizes(dir, true);
    auto src = openTiff(made.path);
    ASSERT_TRUE(src.ok());
    CancelToken cancel;
    struct Run {
        std::vector<DetectedItem> items;
        std::vector<detail::RefineStats> stats;
        int passes = 0;
    };
    const auto run = [&](bool holdsPicture) {
        Run r;
        CountingSource counted(**src, holdsPicture);
        r.items = made.start;
        EXPECT_TRUE(detail::refineBySize(counted, r.items, 4, 1.0, r.stats, cancel).ok());
        r.passes = counted.passes();
        return r;
    };
    // Sizes 1.5 and 1.2 are within 1.3 of each other, 1 and 0.75 are not: three groups. From memory a pass
    // costs nothing; a file is decoded once.
    const Run fromMemory = run(true), fromFile = run(false);
    EXPECT_EQ(fromMemory.passes, 3);
    EXPECT_EQ(fromFile.passes, 1);
    ASSERT_EQ(fromMemory.stats.size(), 4u);
    ASSERT_EQ(fromFile.stats.size(), 4u);
    const std::array<size_t, 4> largestOfGroup{0, 1, 2, 1};
    for (size_t k = 0; k < 4; ++k) {
        const std::string what = "print " + std::to_string(k);
        expectSameRefinement(fromFile.items[k], fromFile.stats[k], fromMemory.items[k], fromMemory.stats[k],
                             what);
        // each is the print alone, looked for 3 mm around its sides at the resolution that makes the longest
        // side of its group's largest print 107 mm, along its edge points
        const Quad& q = made.start[largestOfGroup[k]].outer.quad;
        double longest = 0;
        for (size_t i = 0; i < 4; ++i)
            longest = std::max(longest, norm(q.p[(i + 1) % 4] - q.p[i]));
        std::vector<DetectedItem> alone{made.start[k]};
        std::vector<detail::RefineStats> st;
        ASSERT_TRUE(detail::refineItems(**src, alone, longest * 25.4 / 107.0, 4, 1.0, st, cancel, {}, nullptr,
                                        false, 3.0, true)
                        .ok());
        expectSameRefinement(fromFile.items[k], fromFile.stats[k], alone[0], st[0], what + ", alone");
        EXPECT_TRUE(st[0].measured) << what;
    }
}

// #150: a print held in the hand is bent, so its sides are curved in the photo. One line per side runs beside
// the paper at the corners; they come from the ends of the sides.
TEST(Detection, CornersOfABentPrintLieOnThePaper) {
    TempDir dir;
    const Vec2 tl{200, 150}, br{1000, 900};
    for (const double bow :
         {0.0, 10.0, -10.0}) { // how far the middle of the upper and lower side is bent down
        ImageBuffer img = fk::test::makePatternImage(1200, 1050, 3, 8);
        for (int64_t y = 0; y < img.height(); ++y)
            for (int64_t x = 0; x < img.width(); ++x) {
                const double u = (static_cast<double>(x) + 0.5 - tl.x) / (br.x - tl.x);
                const double down = bow * 4 * u * (1 - u), py = static_cast<double>(y) + 0.5 - down;
                const bool paper = u > 0 && u < 1 && py > tl.y && py < br.y;
                std::fill_n(img.row(y) + x * 3, 3, static_cast<uint8_t>(paper ? 225 : 70));
            }
        const auto p = dir / ("bent" + std::to_string(static_cast<int>(bow)) + ".tif");
        fk::test::writeTestTiff(p, img, {});
        auto src = openTiff(p);
        ASSERT_TRUE(src.ok());
        DetectedItem it;
        const std::array<Vec2, 4> corners{tl, Vec2{br.x, tl.y}, br, Vec2{tl.x, br.y}};
        it.outer = Shape::fromQuad(normalizeQuad(corners));
        it.inner =
            Shape::fromQuad(normalizeQuad({Vec2{260, 210}, Vec2{940, 210}, Vec2{940, 750}, Vec2{260, 750}}));
        const auto farthest = [&](bool onTheEdge) {
            std::vector<DetectedItem> items{it};
            std::vector<detail::RefineStats> stats;
            CancelToken cancel;
            EXPECT_TRUE(detail::refineItems(**src, items, 230.0, 4, 1.0, stats, cancel, {}, nullptr, false,
                                            3.0, onTheEdge)
                            .ok());
            double far = 0;
            for (const Vec2& c : corners) {
                double nearest = 1e9;
                for (const Vec2& q : items[0].outer.quad.p)
                    nearest = std::min(nearest, norm(q - c));
                far = std::max(far, nearest);
            }
            return far;
        };
        EXPECT_LT(farthest(true), 2.5) << "bent by " << bow;
        if (bow != 0) {
            EXPECT_GT(farthest(false), 5.0) << "one line per side misses the corners";
        }
    }
}

TEST(Detection, RefinementOfAScanHeldInMemoryOpensNoFurtherReader) {
    TempDir dir;
    fk::test::TestTiffOptions strips;
    strips.compression = COMPRESSION_LZW;
    strips.rowsPerStrip = 16;
    const auto p = dir / "held.tif";
    fk::test::writeTestTiff(p, fk::test::makePatternImage(3000, 2400, 3, 16, 5), strips); // 43 MB decoded
    // an outline over nearly all rows: the pass is large enough for several workers
    DetectedItem it;
    it.outer =
        Shape::fromQuad(normalizeQuad({Vec2{100, 40}, Vec2{2900, 40}, Vec2{2900, 2360}, Vec2{100, 2360}}));
    it.inner =
        Shape::fromQuad(normalizeQuad({Vec2{400, 300}, Vec2{2600, 300}, Vec2{2600, 1900}, Vec2{400, 1900}}));
    const bool several = detail::decodeThreadsFor(1ull << 30) > 1; // false on a machine with two threads
    CancelToken cancel;
    const auto refined = [&](bool readFirst, uint64_t& opened) {
        auto src = openTiff(p);
        EXPECT_TRUE(src.ok());
        if (readFirst) { // as the proxy does
            const size_t rowBytes = static_cast<size_t>((*src)->info().rowBytes());
            std::vector<uint8_t> rows(rowBytes * 64);
            for (int64_t y = 0; y < 2400; y += 64)
                EXPECT_TRUE((*src)
                                ->readRows(y, std::min<int64_t>(64, 2400 - y), 0, 3000, rows.data(), rowBytes)
                                .ok());
        }
        std::vector<DetectedItem> items{it};
        std::vector<detail::RefineStats> stats;
        const uint64_t before = detail::siblingReadersOpened();
        EXPECT_TRUE(detail::refineItems(**src, items, 300.0, 2, 1.0, stats, cancel, {}).ok());
        opened = detail::siblingReadersOpened() - before;
        return items[0];
    };
    uint64_t fresh = 0, held = 0;
    const DetectedItem a = refined(false, fresh);
    const DetectedItem b = refined(true, held);
    EXPECT_EQ(fresh > 0, several) << "a file not read yet is decoded by several readers";
    EXPECT_EQ(held, 0u) << "the picture is in the cache: no reader decodes it again";
    EXPECT_TRUE(a.outer == b.outer);
    EXPECT_TRUE(a.inner == b.inner);
    EXPECT_EQ(a.refineOffsetPx, b.refineOffsetPx);
}

// #142: thirty prints on a table, each 0.6 % of the photo and 190 px long: all are found, and none claims to
// be sure of its film type, which a pixel or two decide at this size.
TEST(Detection, ManySmallPrintsInOnePhotoAreFound) {
    TempDir dir;
    const FilmType* type = findFilmType("polaroid_600");
    ASSERT_NE(type, nullptr);
    Scene s;
    s.dpi = 45;
    s.wMm = 1100;
    s.hMm = 1430;
    for (int k = 0; k < 30; ++k) {
        Card c;
        c.w = type->widthMm;
        c.h = type->heightMm;
        c.ix = type->imageLeftMm;
        c.iy = type->imageTopMm;
        c.iw = type->imageWidthMm;
        c.ih = type->imageHeightMm;
        c.cx = (110 + 220 * (k % 5)) * pxPerMm(s);
        c.cy = (120 + 238.0 * (k / 5)) * pxPerMm(s);
        c.angleDeg = -12 + 5 * (k % 6);
        s.cards.push_back(c);
    }
    auto src = openTiff(writeScene(dir, s, "table.tif"));
    ASSERT_TRUE(src.ok());
    CancelToken cancel;
    auto proxy = buildProxy(**src, 3000, cancel, {});
    ASSERT_TRUE(proxy.ok());
    DetectParams params;
    params.expectedCount = 0;
    params.perspective = true;
    params.maxCount = 60;
    const auto r = detectPrints(**src, *proxy, params, cancel, {});
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r->items.size(), 30u);
    for (const DetectedItem& it : r->items) {
        EXPECT_GT(it.confidence, 0.3);
        EXPECT_LT(it.confidence, 0.6);
    }
}

// U087: with "any angle" on, the outlines of a photo, the cards placed around pictures and the reading of
// each outline run on the detection threads, and are taken in the order one thread would have found them. The
// result is the one of one thread: every item, in the same order, with every number equal.
TEST(Detection, PrintsAtAnAngleOnSeveralThreadsGiveTheSameResult) {
    CancelToken cancel;
    for (const char* name : {"phone-wood-3p-a-2k.jpg", "phone-bed-1p-2k.jpg"}) {
        const std::filesystem::path p = std::filesystem::path(FK_REAL_DIR) / name;
        const auto run = [&](int threads) {
            fk::detail::setDetectThreads(threads);
            auto src = openScan(p);
            EXPECT_TRUE(src.ok()) << name;
            auto proxy = buildProxy(**src, 3000, cancel, {});
            EXPECT_TRUE(proxy.ok()) << name;
            DetectParams params;
            params.expectedCount = 0;
            params.perspective = true;
            auto r = detectPrints(**src, *proxy, params, cancel, {});
            EXPECT_TRUE(r.ok()) << name;
            return r.ok() ? std::move(*r) : DetectionResult{};
        };
        const DetectionResult one = run(1);
        // the photos are the ones meant: three prints on wood, one white print on white bedding
        EXPECT_EQ(one.items.size(), std::string(name) == "phone-wood-3p-a-2k.jpg" ? 3u : 1u) << name;
        for (const DetectedItem& it : one.items)
            EXPECT_EQ(it.filmTypeId, "polaroid_600") << name;
        for (const int threads : {2, 4}) {
            const DetectionResult many = run(threads);
            const std::string at = std::string(name) + ", " + std::to_string(threads) + " threads";
            EXPECT_EQ(one.warnings, many.warnings) << at;
            EXPECT_EQ(one.dpiUsed, many.dpiUsed) << at;
            ASSERT_EQ(one.items.size(), many.items.size()) << at;
            for (size_t i = 0; i < one.items.size(); ++i) {
                const DetectedItem &a = one.items[i], &b = many.items[i];
                EXPECT_TRUE(a.outer == b.outer) << at;
                EXPECT_TRUE(a.inner == b.inner) << at;
                EXPECT_EQ(a.cornerRadiusPx, b.cornerRadiusPx) << at;
                EXPECT_EQ(a.filmTypeId, b.filmTypeId) << at;
                EXPECT_EQ(a.upright, b.upright) << at;
                EXPECT_EQ(a.confidence, b.confidence) << at;
                EXPECT_EQ(a.outerConfidence, b.outerConfidence) << at;
                EXPECT_EQ(a.innerConfidence, b.innerConfidence) << at;
                EXPECT_EQ(a.reasons, b.reasons) << at;
                EXPECT_EQ(a.refineOffsetPx, b.refineOffsetPx) << at;
                EXPECT_EQ(a.contrast, b.contrast) << at;
            }
        }
    }
    fk::detail::setDetectThreads(0);
}

// U087: the outlines of a photo come from a dozen cuts of its brightness and its distance from the table,
// made several at a time. An outline counts only where no earlier one is nearly the same, so the cuts are
// taken in their order whichever finishes first: the lists are the ones of one thread, entry for entry.
/// A distance from the table as stage A gives it, made here: how far a pixel is from the photo's median
/// lightness and colour, and what is further from it than `thr`.
struct FromTheTable {
    cv::ImageF dist;
    cv::Mask foreground;
};
FromTheTable fromTheTable(const detail::LabImage& lab, double thr) {
    std::array<std::vector<float>, 3> channel;
    for (int64_t i = 0; i < lab.w * lab.h; i += 7)
        for (size_t c = 0; c < 3; ++c)
            channel[c].push_back(lab.v[static_cast<size_t>(i) * 3 + c]);
    std::array<float, 3> table{};
    for (size_t c = 0; c < 3; ++c) {
        std::nth_element(channel[c].begin(), channel[c].begin() + channel[c].size() / 2, channel[c].end());
        table[c] = channel[c][channel[c].size() / 2];
    }
    FromTheTable t{cv::ImageF(lab.w, lab.h), cv::Mask(lab.w, lab.h)};
    for (int64_t y = 0; y < lab.h; ++y)
        for (int64_t x = 0; x < lab.w; ++x) {
            const float* v = lab.at(x, y);
            t.dist.at(x, y) = std::hypot(v[0] - table[0], std::hypot(v[1] - table[1], v[2] - table[2]));
            t.foreground.at(x, y) = t.dist.at(x, y) > thr ? 1 : 0;
        }
    return t;
}

TEST(Detection, OutlinesOfAPhotoAreTheSameOnAnyNumberOfThreads) {
    CancelToken cancel;
    size_t outlinesInAll = 0, picturesInAll = 0;
    for (const char* name :
         {"phone-wood-3p-a-2k.jpg", "phone-bed-1p-2k.jpg", "photo-3-polaroid-600-1600.jpg"}) {
        auto src = openScan(std::filesystem::path(FK_REAL_DIR) / name);
        ASSERT_TRUE(src.ok()) << name;
        auto proxy = buildProxy(**src, 3000, cancel, {});
        ASSERT_TRUE(proxy.ok()) << name;
        const detail::LabImage lab = detail::toLab(*proxy);
        const double thr = 12.0;
        const FromTheTable table = fromTheTable(lab, thr);
        const auto run = [&](int threads, std::vector<Quad>& pictures) {
            fk::detail::setDetectThreads(threads);
            return detail::cardOutlines(lab, table.dist, thr, table.foreground, pictures);
        };
        std::vector<Quad> pictures1;
        const std::vector<Quad> outlines1 = run(1, pictures1);
        outlinesInAll += outlines1.size();
        picturesInAll += pictures1.size();
        for (const int threads : {2, 4, 8}) {
            std::vector<Quad> pictures;
            const std::vector<Quad> outlines = run(threads, pictures);
            const std::string at = std::string(name) + ", " + std::to_string(threads) + " threads";
            const auto same = [&](const std::vector<Quad>& a, const std::vector<Quad>& b, const char* what) {
                ASSERT_EQ(a.size(), b.size()) << what << ", " << at;
                for (size_t i = 0; i < a.size(); ++i)
                    for (size_t k = 0; k < 4; ++k) {
                        EXPECT_EQ(a[i].p[k].x, b[i].p[k].x) << what << " " << i << ", " << at;
                        EXPECT_EQ(a[i].p[k].y, b[i].p[k].y) << what << " " << i << ", " << at;
                    }
            };
            same(outlines1, outlines, "outline");
            same(pictures1, pictures, "picture");
        }
    }
    fk::detail::setDetectThreads(0);
    // the photos give something to order: several outlines and several picture areas
    EXPECT_GE(outlinesInAll, 6u);
    EXPECT_GE(picturesInAll, 6u);
}

// U088. The search for a round picture area in a patterned frame is the last step of reading a card and the
// costly one. readCardStart leaves it out and says whether it is still to do, readCardRound does it: both
// together must give what readCard gives, whether the search finds a round picture, finds none, or does not
// apply; and the search must not change the score, which is what a print at an angle chooses its reading by.
TEST(Detection, ACardReadInTwoStepsIsTheCardReadAtOnce) {
    CancelToken cancel;
    int searchedAndRound = 0, searchedAndNot = 0, notSearched = 0;
    std::set<int> turnsOfRound;
    for (const char* name :
         {"patterned-491-2k.jpg", "patterned-494-2k.jpg", "patterned-496-2k.jpg", "polaroid_22.jpg",
          "synthetic-polaroid-600-black-dark-e12.jpg", "synthetic-instax-wide-white-white-e8.jpg"}) {
        auto src = openScan(std::filesystem::path(FK_REAL_DIR) / name);
        ASSERT_TRUE(src.ok()) << name;
        auto proxy = buildProxy(**src, 3000, cancel, {});
        ASSERT_TRUE(proxy.ok()) << name;
        const detail::LabImage lab = detail::toLab(*proxy);
        // the card where detection finds the print, and a little larger and smaller than that
        DetectParams params;
        params.expectedCount = 0;
        auto found = detectPrints(**src, *proxy, params, cancel, {});
        ASSERT_TRUE(found.ok()) << name;
        ASSERT_FALSE(found->items.empty()) << name;
        ASSERT_EQ(found->items[0].outer.kind, ShapeKind::quad) << name;
        const Quad& q = found->items[0].outer.quad;
        const double scale = static_cast<double>(proxy->scale);
        // as it lies and a little smaller, and seen from each of its four sides: the picture of a round frame
        // is then at the top, at the right, at the bottom and at the left of the rectangle
        for (const int view : {0, 1, 2, 3, 4}) {
            const double margin = view == 4 ? 0.03 : 0.0;
            const int turn = view % 4;
            cv::RotRect card;
            card.c = (q.p[0] + q.p[1] + q.p[2] + q.p[3]) / (4 * scale);
            card.w = norm(q.p[1] - q.p[0]) / scale * (1 - 2 * margin);
            card.h = norm(q.p[3] - q.p[0]) / scale * (1 - 2 * margin);
            if (turn % 2 == 1) std::swap(card.w, card.h);
            card.angle = std::atan2(q.p[1].y - q.p[0].y, q.p[1].x - q.p[0].x) + turn * kPi / 2;
            const double mmpp = 25.4 / found->dpiUsed * scale;
            for (const double cell : {0.5, 1.0}) {
                const std::string at =
                    std::string(name) + ", view " + std::to_string(view) + ", cell " + std::to_string(cell);
                const uint64_t before = detail::roundSearches();
                const detail::CardReading whole = detail::readCard(lab, card, mmpp, cell);
                const uint64_t searched = detail::roundSearches() - before;
                ASSERT_LE(searched, 1u) << at;
                EXPECT_TRUE(whole.roundTypeId.empty()) << at;
                detail::CardReading two = detail::readCardStart(lab, card, mmpp);
                EXPECT_EQ(detail::roundSearches(), before + searched) << at; // the start does not search
                EXPECT_EQ(!two.roundTypeId.empty(), searched == 1) << at;
                const detail::CardReading start = two;
                detail::readCardRound(lab, card, mmpp, cell, two);
                EXPECT_EQ(detail::roundSearches(), before + 2 * searched) << at;
                EXPECT_TRUE(two.roundTypeId.empty()) << at;
                EXPECT_EQ(two.filmTypeId, whole.filmTypeId) << at;
                EXPECT_EQ(two.quarterTurns, whole.quarterTurns) << at;
                EXPECT_EQ(two.typeScore, whole.typeScore) << at;
                EXPECT_EQ(two.innerConfidence, whole.innerConfidence) << at;
                EXPECT_TRUE(two.inner == whole.inner) << at;
                EXPECT_EQ(two.reasons, whole.reasons) << at;
                EXPECT_EQ(start.typeScore, whole.typeScore) << at;
                const bool round =
                    searched == 1 && whole.inner.kind == ShapeKind::ellipse && whole.innerConfidence == 0.85;
                if (round) {
                    EXPECT_EQ(whole.filmTypeId, start.roundTypeId) << at;
                    turnsOfRound.insert(whole.quarterTurns);
                } else {
                    // a search that finds nothing leaves the reading as it was
                    EXPECT_EQ(whole.filmTypeId, start.filmTypeId) << at;
                    EXPECT_EQ(whole.quarterTurns, start.quarterTurns) << at;
                    EXPECT_EQ(whole.innerConfidence, start.innerConfidence) << at;
                    EXPECT_TRUE(whole.inner == start.inner) << at;
                    EXPECT_EQ(whole.reasons, start.reasons) << at;
                }
                // whichever side the reading before it took for the top: a round picture that is found
                // says where the top is, and a search that finds none leaves that as well
                detail::CardReading other = start;
                other.quarterTurns = (start.quarterTurns + 2) % 4;
                detail::readCardRound(lab, card, mmpp, cell, other);
                EXPECT_EQ(other.quarterTurns, round ? whole.quarterTurns : (start.quarterTurns + 2) % 4)
                    << at;
                searchedAndRound += round;
                searchedAndNot += searched == 1 && !round;
                notSearched += searched == 0;
            }
        }
    }
    // the cards are the ones meant: round pictures in patterned frames, pictures not found without one, and
    // pictures found by their frame
    EXPECT_EQ(searchedAndRound, 20);
    EXPECT_EQ(searchedAndNot, 12);
    EXPECT_EQ(notSearched, 28);
    // and the round picture is found at each side of the rectangle
    EXPECT_EQ(turnsOfRound, (std::set<int>{0, 1, 2, 3}));
}

// U088. A print at an angle is read as each card size its outline can have, and the reading with the lowest
// score is taken. The search for a round picture area does not change the score, so it runs only for the
// readings that can be the one taken. The result must be the one with the search run for every reading:
// on a photo, on scans of round pictures in patterned frames, and on a table of small prints, where most
// searches belong to readings that are not taken.
/// A photo of the print in a scan (`scan`: its proxy, `card`: the print's outline there), `zoom` times its
/// size, turned by `angleDeg` on a grey table and seen a little from one side.
std::filesystem::path writePhotoOfThePrint(const TempDir& dir, const Proxy& scan, const Quad& card,
                                           double zoom, double angleDeg, const std::string& name) {
    const Vec2 mid = (card.p[0] + card.p[1] + card.p[2] + card.p[3]) / 4.0;
    double longest = 0;
    for (size_t i = 0; i < 4; ++i)
        longest = std::max(longest, norm(card.p[(i + 1) % 4] - card.p[i]));
    const int64_t W = std::llround(1.7 * longest * zoom), H = W;
    ImageBuffer img = std::move(ImageBuffer::create(W, H, 3, 8).value());
    uint32_t rng = 4711;
    const auto noise = [&]() {
        rng = rng * 1664525u + 1013904223u;
        return ((rng >> 8) & 0xffff) / 65535.0 - 0.5;
    };
    // inside the card, 3 scan px from its edge: nothing of the scanner's lid comes along
    const auto onTheCard = [&](const Vec2& q) {
        for (size_t i = 0; i < 4; ++i) {
            const Vec2 a = card.p[i], d = card.p[(i + 1) % 4] - a;
            if ((d.x * (q.y - a.y) - d.y * (q.x - a.x)) / norm(d) < 3.0) return false;
        }
        return true;
    };
    const double a = angleDeg * kPi / 180, lean = 0.16 / static_cast<double>(W);
    for (int64_t y = 0; y < H; ++y)
        for (int64_t x = 0; x < W; ++x) {
            const double u = (x + 0.5 - W / 2.0) / zoom, v = (y + 0.5 - H / 2.0) / zoom;
            const double w = 1 + lean * zoom * u; // further away at the right
            const Vec2 q{mid.x + (std::cos(a) * u - std::sin(a) * v) / w,
                         mid.y + (std::sin(a) * u + std::cos(a) * v) / w};
            double col[3] = {0.42, 0.44, 0.47};
            if (onTheCard(q)) {
                const double fx = std::clamp(q.x - 0.5, 0.0, static_cast<double>(scan.width - 1)),
                             fy = std::clamp(q.y - 0.5, 0.0, static_cast<double>(scan.height - 1));
                const int64_t x0 = std::min(static_cast<int64_t>(fx), scan.width - 2),
                              y0 = std::min(static_cast<int64_t>(fy), scan.height - 2);
                const double tx = fx - static_cast<double>(x0), ty = fy - static_cast<double>(y0);
                for (int i = 0; i < 3; ++i)
                    col[i] = (1 - ty) * ((1 - tx) * scan.px(x0, y0)[i] + tx * scan.px(x0 + 1, y0)[i]) +
                             ty * ((1 - tx) * scan.px(x0, y0 + 1)[i] + tx * scan.px(x0 + 1, y0 + 1)[i]);
            }
            uint8_t* o = img.row(y) + x * 3;
            for (int i = 0; i < 3; ++i)
                o[i] =
                    static_cast<uint8_t>(std::clamp(std::lround((col[i] + 0.006 * noise()) * 255), 0L, 255L));
        }
    fk::test::TestTiffOptions o;
    o.dpi = 300;
    o.compression = COMPRESSION_LZW;
    const auto p = dir / name;
    fk::test::writeTestTiff(p, img, o);
    return p;
}

TEST(Detection, RoundSearchOnlyWhereNeededGivesTheSame) {
    CancelToken cancel;
    TempDir dir;
    const FilmType* type = findFilmType("polaroid_600");
    ASSERT_NE(type, nullptr);
    Scene table;
    table.dpi = 45;
    table.wMm = 1100;
    table.hMm = 240;
    for (int k = 0; k < 5; ++k) {
        Card c;
        c.w = type->widthMm;
        c.h = type->heightMm;
        c.ix = type->imageLeftMm;
        c.iy = type->imageTopMm;
        c.iw = type->imageWidthMm;
        c.ih = type->imageHeightMm;
        c.cx = (110 + 220 * (k % 5)) * pxPerMm(table);
        c.cy = (120 + 238.0 * (k / 5)) * pxPerMm(table);
        c.angleDeg = -12 + 5 * (k % 6);
        table.cards.push_back(c);
    }
    std::vector<std::filesystem::path> files{writeScene(dir, table, "table.tif")};
    for (const char* name : {"patterned-491-1400.jpg", "patterned-494-2k.jpg", "photo-white-table-1.jpg"})
        files.push_back(std::filesystem::path(FK_REAL_DIR) / name);
    uint64_t searchesForAll = 0, searchesNeeded = 0, searchesOnTheTable = 0;
    size_t prints = 0, roundPrints = 0;
    const auto same = [](const std::vector<DetectedItem>& a, const std::vector<DetectedItem>& b,
                         const std::string& name) {
        ASSERT_EQ(a.size(), b.size()) << name;
        for (size_t i = 0; i < a.size(); ++i) {
            const DetectedItem &x = a[i], &y = b[i];
            EXPECT_TRUE(x.outer == y.outer) << name;
            EXPECT_TRUE(x.inner == y.inner) << name;
            EXPECT_EQ(x.cornerRadiusPx, y.cornerRadiusPx) << name;
            EXPECT_EQ(x.filmTypeId, y.filmTypeId) << name;
            EXPECT_EQ(x.upright, y.upright) << name;
            EXPECT_EQ(x.confidence, y.confidence) << name;
            EXPECT_EQ(x.outerConfidence, y.outerConfidence) << name;
            EXPECT_EQ(x.innerConfidence, y.innerConfidence) << name;
            EXPECT_EQ(x.reasons, y.reasons) << name;
            EXPECT_EQ(x.refineOffsetPx, y.refineOffsetPx) << name;
            EXPECT_EQ(x.contrast, y.contrast) << name;
        }
    };
    for (const std::filesystem::path& p : files) {
        const std::string name = p.filename().string();
        const auto run = [&](bool whenNeeded, uint64_t& searches) {
            detail::setRoundSearchWhenNeeded(whenNeeded);
            auto src = openScan(p);
            EXPECT_TRUE(src.ok()) << name;
            auto proxy = buildProxy(**src, 3000, cancel, {});
            EXPECT_TRUE(proxy.ok()) << name;
            DetectParams params;
            params.expectedCount = 0;
            params.perspective = true;
            params.maxCount = 60;
            const uint64_t before = detail::roundSearches();
            auto r = detectPrints(**src, *proxy, params, cancel, {});
            searches += detail::roundSearches() - before;
            EXPECT_TRUE(r.ok()) << name;
            return r.ok() ? std::move(*r) : DetectionResult{};
        };
        uint64_t forAll = 0, needed = 0;
        const DetectionResult a = run(false, forAll);
        const DetectionResult b = run(true, needed);
        detail::setRoundSearchWhenNeeded(true);
        EXPECT_LE(needed, forAll) << name;
        searchesForAll += forAll;
        searchesNeeded += needed;
        if (name == "table.tif") {
            searchesOnTheTable = needed;
            EXPECT_EQ(a.items.size(), 5u);
            EXPECT_LT(2 * needed, forAll); // not half of them are needed here
        }
        EXPECT_EQ(a.warnings, b.warnings) << name;
        EXPECT_EQ(a.dpiUsed, b.dpiUsed) << name;
        same(a.items, b.items, name);
        prints += a.items.size();
        for (const DetectedItem& x : a.items)
            roundPrints += x.filmTypeId == "polaroid_round";
    }
    // the pictures are the ones meant: searches that are needed and searches that are not, and the two round
    // pictures in patterned frames are still found
    EXPECT_GT(searchesNeeded, 0u);
    EXPECT_LT(searchesNeeded, searchesForAll);
    EXPECT_GT(searchesOnTheTable, 0u);
    // one for each print in each of two searches (U111: they are unsure, so the file is read again)
    EXPECT_LE(searchesOnTheTable, 2 * 5u);
    EXPECT_EQ(prints, 8u);
    EXPECT_EQ(roundPrints, 2u);

    // In a straight scan the ordinary passes read the print and their reading stays. So also photos of the
    // prints with a round picture in a patterned frame, as the reading at an angle alone gives them
    // (detectTilted): there the round picture is found by this search only.
    std::vector<std::filesystem::path> photos;
    for (const char* name : {"patterned-491-2k.jpg", "patterned-494-2k.jpg"}) {
        auto src = openScan(std::filesystem::path(FK_REAL_DIR) / name);
        ASSERT_TRUE(src.ok()) << name;
        auto proxy = buildProxy(**src, 3000, cancel, {});
        ASSERT_TRUE(proxy.ok()) << name;
        DetectParams params;
        params.expectedCount = 0;
        auto found = detectPrints(**src, *proxy, params, cancel, {});
        ASSERT_TRUE(found.ok()) << name;
        ASSERT_FALSE(found->items.empty()) << name;
        ASSERT_EQ(found->items[0].outer.kind, ShapeKind::quad) << name;
        Quad card = found->items[0].outer.quad;
        for (Vec2& q : card.p)
            q = q / static_cast<double>(proxy->scale);
        const std::string stem = std::filesystem::path(name).stem().string();
        // large, turned a quarter and more, and so small that the search takes its coarser step
        photos.push_back(writePhotoOfThePrint(dir, *proxy, card, 0.4, 118, stem + "-b.tif"));
        if (stem != "patterned-491-2k") continue;
        photos.push_back(writePhotoOfThePrint(dir, *proxy, card, 0.5, 17, stem + "-a.tif"));
        photos.push_back(writePhotoOfThePrint(dir, *proxy, card, 0.12, -24, stem + "-c.tif"));
    }
    photos.push_back(std::filesystem::path(FK_REAL_DIR) / "photo-3-polaroid-600-1600.jpg");
    uint64_t tiltedForAll = 0, tiltedNeeded = 0;
    size_t tiltedPrints = 0, tiltedRound = 0;
    for (const std::filesystem::path& p : photos) {
        const std::string name = p.filename().string();
        auto src = openScan(p);
        ASSERT_TRUE(src.ok()) << name;
        auto proxy = buildProxy(**src, 3000, cancel, {});
        ASSERT_TRUE(proxy.ok()) << name;
        const detail::LabImage lab = detail::toLab(*proxy);
        const double thr = 12.0;
        const FromTheTable away = fromTheTable(lab, thr);
        const auto run = [&](bool whenNeeded, uint64_t& searches) {
            detail::setRoundSearchWhenNeeded(whenNeeded);
            DetectParams params;
            params.expectedCount = 0;
            params.perspective = true;
            const uint64_t before = detail::roundSearches();
            auto r = detail::detectTilted(**src, lab, away.dist, thr, away.foreground, proxy->scale, params,
                                          cancel);
            searches += detail::roundSearches() - before;
            EXPECT_TRUE(r.ok()) << name;
            return r.ok() ? std::move(*r) : std::vector<DetectedItem>{};
        };
        uint64_t forAll = 0, needed = 0;
        const std::vector<DetectedItem> a = run(false, forAll);
        const std::vector<DetectedItem> b = run(true, needed);
        detail::setRoundSearchWhenNeeded(true);
        EXPECT_LE(needed, forAll) << name;
        tiltedForAll += forAll;
        tiltedNeeded += needed;
        same(a, b, name);
        tiltedPrints += a.size();
        for (const DetectedItem& x : a)
            tiltedRound += x.filmTypeId == "polaroid_round" && x.inner.kind == ShapeKind::ellipse &&
                           x.innerConfidence == 0.85;
    }
    // the three photos of the first print give its round picture, and half of the searches were not needed
    EXPECT_GT(tiltedNeeded, 0u);
    EXPECT_LE(2 * tiltedNeeded, tiltedForAll);
    EXPECT_LE(tiltedNeeded, photos.size()); // one for each photo, also for the one of three prints
    EXPECT_EQ(tiltedPrints, 7u);
    EXPECT_EQ(tiltedRound, 3u);
}

// U090: the refinement keeps the source's own numbers of the pixels it needs (six bytes a position) and reads
// them span by span in each band of rows, without the sorted list of all pixels. What an edge's analysis
// then gets must be what the earlier pass put into its store, for every kind of source: the earlier lines
// are the reference here, word for word, with every pixel read by itself.
TEST(Detection, TheSamplesOfALineAreTheOnesTheEarlierPassStored) {
    TempDir dir;
    std::mt19937 rng(90);
    struct Kind {
        const char* name;
        int channels, bits;
        bool linear;
    };
    for (const Kind kind :
         {Kind{"rgb8", 3, 8, false}, Kind{"rgb16", 3, 16, false}, Kind{"grey8", 1, 8, false},
          Kind{"grey16", 1, 16, false}, Kind{"rgb16 linear", 3, 16, true}, Kind{"rgb8 linear", 3, 8, true}}) {
        const int64_t w = 523, h = 391; // seven bands of 64 rows, the last one short
        fk::test::TestTiffOptions opt;
        opt.compression = COMPRESSION_LZW;
        opt.rowsPerStrip = 16;
        if (kind.linear) {
            auto lin = Profile::linearized(Profile::sRGB());
            ASSERT_TRUE(lin.ok());
            opt.icc = lin->icc();
        }
        const auto p = dir / (std::string(kind.name) + ".tif");
        const ImageBuffer img = fk::test::makePatternImage(w, h, kind.channels, kind.bits, 7);
        fk::test::writeTestTiff(p, img, opt);
        auto src = openTiff(p);
        ASSERT_TRUE(src.ok());
        const ImageInfo& info = (*src)->info();
        ASSERT_EQ(detail::linearEncoded(info), kind.linear) << kind.name;

        // spans as the refinement makes them, across the scan, out of it on every side, wholly outside, in
        // one row, in one column, of one position and of none; some twice
        std::vector<detail::ProfileSpan> spans;
        std::uniform_real_distribution<double> ux(-40.0, static_cast<double>(w) + 40.0),
            uy(-40.0, static_cast<double>(h) + 40.0), ua(0.0, 2 * std::numbers::pi);
        for (int i = 0; i < 400; ++i) {
            const double a = ua(rng);
            const int half = 3 + static_cast<int>(rng() % 60);
            spans.push_back({Vec2{ux(rng), uy(rng)}, Vec2{std::cos(a), std::sin(a)}, -half,
                             2 * half + 1 + static_cast<int>(rng() % 50)});
        }
        spans.push_back({Vec2{100.5, 200.5}, Vec2{1, 0}, -30, 61});
        spans.push_back({Vec2{100.5, 200.5}, Vec2{0, 1}, -30, 61});
        spans.push_back({Vec2{100.5, 200.5}, Vec2{0, -1}, -300, 601});
        spans.push_back({Vec2{-500, -500}, Vec2{0.6, 0.8}, -5, 11});
        spans.push_back({Vec2{0, 0}, Vec2{-1, 0}, 0, 1});
        spans.push_back({Vec2{static_cast<double>(w), static_cast<double>(h)}, Vec2{1, 0}, 0, 1});
        spans.push_back({Vec2{10, 10}, Vec2{1, 0}, 0, 0});
        spans.push_back(spans[3]);
        spans.push_back(
            {Vec2{261.2, 63.9}, Vec2{0, 1}, -1, 3}); // the last row of one band, the first of the next
        spans.push_back({Vec2{50, static_cast<double>(h) - 1}, Vec2{0.8, 0.6}, -70, 141});

        CancelToken cancel;
        std::vector<uint16_t> values;
        std::vector<double> reported;
        ASSERT_TRUE(detail::readSpans(**src, spans, values, cancel, [&](double f, std::string_view) {
                        reported.push_back(f);
                    }).ok());
        size_t total = 0;
        for (const detail::ProfileSpan& sp : spans)
            total += static_cast<size_t>(sp.count);
        ASSERT_EQ(values.size(), 3 * total);
        ASSERT_FALSE(reported.empty());
        EXPECT_EQ(*std::max_element(reported.begin(), reported.end()), 1.0) << kind.name;

        // --- the earlier pass, one pixel at a time ---
        const int ch = info.channels;
        const bool gray = ch <= 2;
        const int bps = info.bytesPerSample();
        const double normv = info.bitsPerSample == 16 ? 65535.0 : 255.0;
        const bool linear = detail::linearEncoded(info);
        std::vector<uint8_t> row(static_cast<size_t>(info.rowBytes()));
        std::vector<detail::ProfileSample> got;
        size_t at = 0, differ = 0;
        for (const detail::ProfileSpan& sp : spans) {
            detail::samplesOfSpan(sp, values.data() + 3 * at, info, linear, got);
            ASSERT_EQ(got.size(), static_cast<size_t>(sp.count));
            for (int k = 0; k < sp.count; ++k) {
                const int t = sp.first + k;
                const Vec2 pt = sp.base + sp.n * static_cast<double>(t);
                const int64_t uxi = static_cast<int64_t>(std::floor(pt.x)),
                              uyi = static_cast<int64_t>(std::floor(pt.y));
                const int64_t x = std::clamp<int64_t>(uxi, 0, info.width - 1);
                const int64_t y = std::clamp<int64_t>(uyi, 0, info.height - 1);
                const bool outside = uxi != x || uyi != y;
                const float tau =
                    static_cast<float>(outside ? t : dot(Vec2{x + 0.5, y + 0.5} - sp.base, sp.n));
                ASSERT_TRUE((*src)->readRows(y, 1, 0, info.width, row.data(), row.size()).ok());
                const uint8_t* px = row.data() + static_cast<size_t>(x) * ch * bps;
                float v[3];
                for (int c = 0; c < (gray ? 1 : 3); ++c) {
                    if (bps == 1)
                        v[c] = static_cast<float>(px[c] / normv);
                    else {
                        uint16_t u;
                        std::memcpy(&u, px + c * 2, 2);
                        v[c] = static_cast<float>(u / normv);
                    }
                }
                if (gray) v[1] = v[2] = v[0];
                if (linear)
                    for (float& f : v)
                        f = detail::encodeSrgb(f);
                const detail::ProfileSample& g = got[static_cast<size_t>(k)];
                if (std::memcmp(g.v, v, sizeof(v)) != 0 || std::memcmp(&g.tau, &tau, sizeof(tau)) != 0 ||
                    g.outside != outside)
                    ++differ;
            }
            at += static_cast<size_t>(sp.count);
        }
        EXPECT_EQ(differ, 0u) << kind.name << ": samples that are not the earlier ones, of " << total;
    }
}

// U090, #112: a scan with a linear tone curve is refined on its sRGB-encoded values, and the refinement is
// told so once for all its lines. A dim print on a dark table has a sixth of the contrast in linear numbers,
// too little for an edge: the refinement of the linear scan must find the edges it finds in the same picture
// stored sRGB-encoded.
TEST(Detection, RefinementOfALinearScanFindsTheEdgesOfTheEncodedOne) {
    TempDir dir;
    Scene s;
    s.wMm = 90;
    s.hMm = 120;
    s.bg = 0.05;
    Card c;
    c.cx = 45 * pxPerMm(s);
    c.cy = 60 * pxPerMm(s);
    c.angleDeg = 3;
    c.frame = {0.16, 0.16, 0.16};
    c.darkImage = true;
    s.cards.push_back(c);
    const ImageBuffer encoded = render(s);
    ImageBuffer linear = std::move(ImageBuffer::create(encoded.width(), encoded.height(), 3, 16).value());
    for (int64_t y = 0; y < encoded.height(); ++y)
        for (int64_t i = 0; i < encoded.width() * 3; ++i) {
            const double v = encoded.row(y)[i] / 255.0;
            const double lin = v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
            const auto u = static_cast<uint16_t>(std::lround(lin * 65535.0));
            std::memcpy(linear.row(y) + i * 2, &u, 2);
        }
    fk::test::TestTiffOptions o;
    o.dpi = s.dpi;
    o.compression = COMPRESSION_LZW;
    fk::test::writeTestTiff(dir / "encoded.tif", encoded, o);
    auto lin = Profile::linearized(Profile::sRGB());
    ASSERT_TRUE(lin.ok());
    o.icc = lin->icc();
    fk::test::writeTestTiff(dir / "linear.tif", linear, o);

    const auto quad = [&](double x, double y, double w, double h, double grow, Vec2 shift) {
        std::array<Vec2, 4> q{toScan(s, c, x, y), toScan(s, c, x + w, y), toScan(s, c, x + w, y + h),
                              toScan(s, c, x, y + h)};
        const Vec2 mid = (q[0] + q[2]) * 0.5;
        for (Vec2& v : q)
            v = mid + (v - mid) * grow + shift;
        return Shape::fromQuad(normalizeQuad(q));
    };
    DetectedItem start;
    start.outer = quad(0, 0, c.w, c.h, 1.012, {1.5, -1.0});
    start.inner = quad(c.ix, c.iy, c.iw, c.ih, 0.99, {-1.0, 1.5});
    start.innerConfidence = 0.7;
    start.cornerRadiusPx = 1.5 * s.dpi / 25.4;
    CancelToken cancel;
    const auto refined = [&](const char* name, bool isLinear, detail::RefineStats& st) {
        auto src = openTiff(dir / name);
        EXPECT_TRUE(src.ok());
        EXPECT_EQ(detail::linearEncoded((*src)->info()), isLinear) << name;
        std::vector<DetectedItem> items{start};
        std::vector<detail::RefineStats> stats;
        EXPECT_TRUE(detail::refineItems(**src, items, s.dpi, 4, 1.0, stats, cancel, {}).ok());
        st = stats[0];
        return items[0];
    };
    detail::RefineStats se, sl;
    const DetectedItem e = refined("encoded.tif", false, se), l = refined("linear.tif", true, sl);
    ASSERT_TRUE(se.measured);
    EXPECT_GT(se.validFraction, 0.9);
    EXPECT_TRUE(sl.measured) << "the linear scan was read in linear numbers";
    EXPECT_NEAR(sl.validFraction, se.validFraction, 0.02);
    EXPECT_NEAR(sl.contrast, se.contrast, 0.05 * se.contrast);
    for (size_t k = 0; k < 4; ++k)
        EXPECT_LT(norm(l.outer.quad.p[k] - e.outer.quad.p[k]), 0.5) << "corner " << k;
}

// U090: the bands of the pass are read several at a time on a large source. Every position lies in exactly
// one band, so the numbers must be those of one reader that takes the bands in turn.
TEST(Detection, SpansReadByOneReaderOrSeveralAreTheSame) {
    TempDir dir;
    fk::test::TestTiffOptions strips;
    strips.compression = COMPRESSION_LZW;
    strips.rowsPerStrip = 16;
    const auto p = dir / "large.tif";
    fk::test::writeTestTiff(p, fk::test::makePatternImage(3000, 2400, 3, 16, 5), strips); // 43 MB decoded
    std::mt19937 rng(91);
    std::vector<detail::ProfileSpan> spans;
    std::uniform_real_distribution<double> ux(-20.0, 3020.0), uy(-20.0, 2420.0),
        ua(0.0, 2 * std::numbers::pi);
    for (int i = 0; i < 6000; ++i) {
        const double a = ua(rng);
        spans.push_back({Vec2{ux(rng), uy(rng)}, Vec2{std::cos(a), std::sin(a)}, -32, 159});
    }
    CancelToken cancel;
    auto src = openTiff(p);
    ASSERT_TRUE(src.ok());
    const uint64_t before = detail::siblingReadersOpened();
    std::vector<uint16_t> several;
    ASSERT_TRUE(detail::readSpans(**src, spans, several, cancel, {}).ok());
    if (detail::decodeThreadsFor(1ull << 30) > 1) { // not on a machine with two threads
        EXPECT_GT(detail::siblingReadersOpened(), before)
            << "the pass was not large enough for several readers";
    }
    // one reader: a source that holds the whole picture is read by the caller alone (U086)
    auto heldSrc = openTiff(p);
    ASSERT_TRUE(heldSrc.ok());
    const size_t rowBytes = static_cast<size_t>((*heldSrc)->info().rowBytes());
    std::vector<uint8_t> rows(rowBytes * 64);
    for (int64_t y = 0; y < 2400; y += 64)
        ASSERT_TRUE(
            (*heldSrc)->readRows(y, std::min<int64_t>(64, 2400 - y), 0, 3000, rows.data(), rowBytes).ok());
    const uint64_t between = detail::siblingReadersOpened();
    std::vector<uint16_t> one;
    ASSERT_TRUE(detail::readSpans(**heldSrc, spans, one, cancel, {}).ok());
    EXPECT_EQ(detail::siblingReadersOpened(), between);
    EXPECT_TRUE(several == one);
}

// U089: the line of a card's side in a photo is the one with the most outline points near it. The count of a
// line now ends once it cannot be the most; the line taken must be the one the full counts gave, where two or
// three lines have nearly as many points too.
TEST(Detection, TheLineOfASideIsTheOneTheFullCountsGave) {
    // the search as it was before U089, word for word
    const auto before = [](const std::vector<Vec2>& near, const Line& l, double len) {
        const size_t every = std::max<size_t>(1, near.size() / 40);
        size_t most = 0;
        Line best = l;
        for (size_t m = 0; m < near.size(); m += every)
            for (size_t k = m + every; k < near.size(); k += every) {
                if (norm(near[k] - near[m]) < 0.3 * len) continue;
                const Line through{near[m], normalized(near[k] - near[m])};
                if (std::abs(dot(through.d, l.d)) < 0.9) continue;
                const auto on = static_cast<size_t>(std::count_if(near.begin(), near.end(), [&](Vec2 p) {
                    return std::abs(signedDistance(through, p)) < 1.5;
                }));
                if (on > most) {
                    most = on;
                    best = through;
                }
            }
        return best;
    };
    std::mt19937 rng(189);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    std::normal_distribution<double> bell(0.0, 1.0);
    int otherThanTheSide = 0, changedLater = 0;
    for (int round = 0; round < 300; ++round) {
        const double len = 60 + 900 * unit(rng);
        const double turn = 6.28 * unit(rng);
        const Line side{{500 * unit(rng), 500 * unit(rng)}, {std::cos(turn), std::sin(turn)}};
        // the outline of a side: points along up to three lines a few pixels and degrees apart, and strays
        const size_t n = round < 6 ? static_cast<size_t>(round) : 8 + static_cast<size_t>(rng() % 900);
        const int lines = 1 + round % 3;
        std::array<double, 3> off{}, slope{};
        for (int i = 0; i < lines; ++i) {
            off[static_cast<size_t>(i)] = 6 * (unit(rng) - 0.5);
            slope[static_cast<size_t>(i)] = 0.05 * (unit(rng) - 0.5);
        }
        const double noise = round % 4 == 0 ? 0.0 : 1.2 * unit(rng);
        std::vector<Vec2> near;
        for (size_t i = 0; i < n; ++i) {
            const double t = len * (0.1 + 0.8 * static_cast<double>(i) / static_cast<double>(n));
            const size_t which = static_cast<size_t>(rng() % static_cast<uint32_t>(lines));
            const double across = unit(rng) < 0.1 ? 0.2 * len * (unit(rng) - 0.5)
                                                  : off[which] + slope[which] * t + noise * bell(rng);
            near.push_back(side.p + side.d * t + perp(side.d) * across);
        }
        const Line was = before(near, side, len);
        const Line is = detail::lineThroughMost(near, side, len);
        EXPECT_EQ(is.p.x, was.p.x) << round;
        EXPECT_EQ(is.p.y, was.p.y) << round;
        EXPECT_EQ(is.d.x, was.d.x) << round;
        EXPECT_EQ(is.d.y, was.d.y) << round;
        otherThanTheSide += was.p.x != side.p.x || was.d.x != side.d.x;
        // the first line that was tried is not the one taken: later lines had to be counted right too
        if (!near.empty()) changedLater += was.p.x != near[0].x || was.p.y != near[0].y;
    }
    EXPECT_GT(otherThanTheSide, 280);
    EXPECT_GT(changedLater, 100);
}

TEST(Detection, TemplateReproducesItems) {
    TempDir dir;
    const Scene s = twoMinis();
    const auto p = writeScene(dir, s, "two.tif");
    const auto d = detect(p, 2);
    ASSERT_EQ(d.res.items.size(), 2u);
    const Template t = makeTemplate(d.res.items, {d.src->info().width, d.src->info().height}, s.dpi, "jig");
    const auto d2 = detect(p, 2, &t);
    ASSERT_EQ(d2.res.items.size(), 2u);
    for (size_t i = 0; i < 2; ++i) {
        for (int k = 0; k < 4; ++k)
            EXPECT_LE(norm(d2.res.items[i].outer.quad.p[k] - d.res.items[i].outer.quad.p[k]), 2.0);
        const auto& r = d2.res.items[i].reasons;
        EXPECT_NE(std::find(r.begin(), r.end(), "template"), r.end());
    }
}

TEST(Detection, TouchingPrintsAreSplitContainedAndFlagged) {
    TempDir dir;
    Scene s;
    Card a;
    a.cx = 500;
    a.cy = 650;
    a.angleDeg = 1.0;
    Card b = a;
    // share the right edge of `a` exactly, offset downward by 6 mm
    const Vec2 shift = toScan(s, a, a.w * 1.5, a.h / 2 + 6) - toScan(s, a, a.w / 2, a.h / 2);
    b.cx += shift.x;
    b.cy += shift.y;
    b.frame = {0.85, 0.83, 0.78};
    s.cards = {a, b};
    const auto p = writeScene(dir, s, "touching.tif");
    const auto d = detect(p, 2);
    ASSERT_EQ(d.res.items.size(), 2u);
    for (const Card& c : s.cards) {
        const DetectedItem* it = nearest(d.res, c);
        EXPECT_GE(worstContainment(s, c, it->outer), -0.5);
        EXPECT_LE(maxCornerError(s, c, it->outer), 30.0);
        EXPECT_LT(it->confidence, kLowConfidence) << "touching prints always need review";
    }
}

TEST(Detection, InvisibleFrameIsContainedAndFlagged) {
    TempDir dir;
    Scene s;
    s.bg = 0.06;
    Card a;
    a.cx = 600;
    a.cy = 650;
    a.angleDeg = -1.0;
    a.frame = {0.07, 0.07, 0.07}; // black frame on a black background
    s.cards = {a};
    const auto p = writeScene(dir, s, "black.tif");
    const auto d = detect(p, 1);
    if (d.res.items.empty()) {
        // allowed only with a scan-level warning
        ASSERT_FALSE(d.res.warnings.empty());
        return;
    }
    const DetectedItem* it = nearest(d.res, a);
    EXPECT_GE(worstContainment(s, a, it->outer), -0.5);
    EXPECT_LT(it->confidence, kLowConfidence);
}

TEST(Detection, CountMismatchIsReported) {
    TempDir dir;
    const Scene s = twoMinis();
    const auto p = writeScene(dir, s, "two.tif");
    const auto d = detect(p, 3);
    ASSERT_EQ(d.res.items.size(), 2u);
    bool warned = false;
    for (const auto& w : d.res.warnings)
        warned = warned || w.rfind("count_mismatch", 0) == 0;
    EXPECT_TRUE(warned);
    for (const auto& it : d.res.items)
        EXPECT_NE(std::find(it.reasons.begin(), it.reasons.end(), "count_mismatch"), it.reasons.end());
}

TEST(Detection, CancellationStops) {
    TempDir dir;
    const Scene s = twoMinis();
    const auto p = writeScene(dir, s, "two.tif");
    auto src = openTiff(p);
    ASSERT_TRUE(src.ok());
    CancelToken c;
    auto px = buildProxy(**src, 3000, c, {});
    ASSERT_TRUE(px.ok());
    c.cancel();
    auto r = detectPrints(**src, *px, DetectParams{}, c, {});
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, Errc::cancelled);
}

TEST(Detection, SinglePrintCroppedTightlyInTheScanner) {
    // Real scans are often cropped to one print in the scanner software: no background at all (the frame
    // is cut by the crop), or a thin dark sliver along some sides.
    for (const double marginMm : {-1.0, 0.0, 0.6}) {
        TempDir dir;
        Scene s;
        Card a;
        s.wMm = a.w + 2 * marginMm;
        s.hMm = a.h + 2 * marginMm;
        s.bg = 0.05;
        a.cx = s.wMm / 2 * pxPerMm(s);
        a.cy = s.hMm / 2 * pxPerMm(s);
        s.cards = {a};
        const auto p = writeScene(dir, s, "single.tif");
        const auto d = detect(p, 1);
        ASSERT_EQ(d.res.items.size(), 1u) << "margin " << marginMm;
        const DetectedItem& it = d.res.items[0];
        const double W = static_cast<double>(d.src->info().width),
                     H = static_cast<double>(d.src->info().height);
        for (const Vec2& q : it.outer.quad.p) {
            EXPECT_GE(q.x, -1e-9);
            EXPECT_GE(q.y, -1e-9);
            EXPECT_LE(q.x, W + 1e-9);
            EXPECT_LE(q.y, H + 1e-9);
        }
        // every part of the card that is inside the scan is inside the outer
        for (int k = 0; k <= 50; ++k)
            for (const Vec2 uv : {Vec2{k * a.w / 50, 0}, Vec2{a.w, k * a.h / 50}, Vec2{k * a.w / 50, a.h},
                                  Vec2{0, k * a.h / 50}}) {
                Vec2 q = toScan(s, a, uv.x, uv.y);
                q = {std::clamp(q.x, 0.0, W), std::clamp(q.y, 0.0, H)};
                EXPECT_GE(signedDistance(it.outer, q), -0.5) << "margin " << marginMm;
            }
        EXPECT_EQ(it.filmTypeId, "instax_mini") << "margin " << marginMm;
        ASSERT_EQ(it.inner.kind, ShapeKind::quad);
        EXPECT_LE(maxInnerCornerError(s, a, it.inner), 3.0) << "margin " << marginMm;
        EXPECT_GE(it.confidence, kLowConfidence) << "margin " << marginMm;
    }
}

TEST(Detection, InstaxMiniScanIsThePrintThickBorderAtTheBottom) {
    // BUG-MAC-1 (owner's 1200 dpi Instax Mini scan): the scan is the print, cropped inside the card (≈ 1 mm
    // off the right side, 3 mm off the thick bottom border), a dark picture in a white frame and a printed
    // label on the thick border. The margin search took the thin white side borders for background and
    // trimmed them off the outer; the film-type choice then put the thick border on top (upright 180°) with
    // the image area estimated from the film type. Both orientations of the print are checked.
    for (const int turns : {0, 2}) {
        TempDir dir;
        Scene s;
        s.dpi = 300;
        s.wMm = 52.8;
        s.hMm = 83.0;
        s.bg = 0.95;
        Card a;
        a.iy = 6.9;
        a.darkImage = true;
        a.labels = {{10.0, 76.2, 3.0, 4.6}, {20.0, 76.2, 13.0, 4.6}};
        a.angleDeg = 90.0 * turns;
        // card from the scan's top-left corner (upright); a half turn puts the cut-off sides at top-left
        const double ox = turns == 0 ? 0.0 : s.wMm - a.w, oy = turns == 0 ? 0.0 : s.hMm - a.h;
        a.cx = (ox + a.w / 2) * pxPerMm(s);
        a.cy = (oy + a.h / 2) * pxPerMm(s);
        s.cards = {a};
        const auto p = writeScene(dir, s, "mini-fills-scan.tif");
        const auto d = detect(p, 1);
        ASSERT_EQ(d.res.items.size(), 1u) << "turns " << turns;
        const DetectedItem& it = d.res.items[0];
        const double W = static_cast<double>(d.src->info().width),
                     H = static_cast<double>(d.src->info().height);
        // outer = the whole scan: the thin side borders are paper, not background
        const RectD ob = boundsOf(it.outer);
        EXPECT_LE(ob.x0, 0.5) << "turns " << turns;
        EXPECT_LE(ob.y0, 0.5) << "turns " << turns;
        EXPECT_GE(ob.x1, W - 0.5) << "turns " << turns;
        EXPECT_GE(ob.y1, H - 0.5) << "turns " << turns;
        EXPECT_EQ(it.filmTypeId, "instax_mini") << "turns " << turns;
        EXPECT_EQ(it.upright, (4 - turns) % 4) << "turns " << turns;
        const auto& r = it.reasons;
        EXPECT_EQ(std::find(r.begin(), r.end(), "inner_prior_fallback"), r.end()) << "turns " << turns;
        ASSERT_EQ(it.inner.kind, ShapeKind::quad);
        EXPECT_LE(maxInnerCornerError(s, a, it.inner), 0.5 * pxPerMm(s)) << "turns " << turns;
    }
}

// U098: the resolution tag confirms a file that is one print only when the file is not larger than the card.
// A Polaroid 600 cropped inside its frame and tagged 15 % too high is 74 × 90 mm at its tag: an Instax
// Square's shape, but 2 and 5 mm larger than that card with no ground in it. It was a sure Instax Square
// (0.9).
TEST(Detection, AFileLargerThanItsCardIsNotConfirmedByItsTag) {
    TempDir dir;
    Scene s;
    s.dpi = 300;
    Card a;
    a.w = 88;
    a.h = 107;
    a.ix = 4.5;
    a.iy = 6.0;
    a.iw = 79;
    a.ih = 79;
    a.darkImage = true;
    s.wMm = 0.97 * a.w; // the crop: 1.5 % inside the card on every side
    s.hMm = 0.97 * a.h;
    s.bg = 0.95;
    a.cx = 0.5 * s.wMm * pxPerMm(s);
    a.cy = 0.5 * s.hMm * pxPerMm(s);
    s.cards = {a};
    const auto says = [](const DetectedItem& it, const char* reason) {
        return std::find(it.reasons.begin(), it.reasons.end(), reason) != it.reasons.end();
    };
    {
        // at its true tag the file is the card: the tag confirms the type
        const auto d = detect(writeScene(dir, s, "p600-inside.tif"), 1);
        ASSERT_EQ(d.res.items.size(), 1u);
        const DetectedItem& it = d.res.items[0];
        EXPECT_EQ(it.filmTypeId, "polaroid_600");
        EXPECT_TRUE(says(it, "print_fills_scan"));
        EXPECT_FALSE(says(it, "film_type_uncertain"));
        EXPECT_GE(it.confidence, 0.8);
    }
    // a white Instax mini on a white lid, cropped with lid left in the file that cannot be told from the
    // frame: 2 mm on every side is within the card's size; 4 mm more on one side only is not
    // (an Instax Wide lies on its side: the card's longer side is its width)
    struct Lid {
        double wMm, hMm;
        bool confirmed;
        bool wide = false;
    };
    for (const Lid& l : {Lid{56.0, 88.0, true}, Lid{58.0, 86.0, false}, Lid{54.0, 91.0, false},
                         Lid{110.0, 88.0, true, true}, Lid{108.0, 91.0, false, true}}) {
        Scene m;
        m.dpi = 300;
        m.wMm = l.wMm;
        m.hMm = l.hMm;
        m.bg = 0.95;
        Card b;
        if (l.wide) {
            b.w = 108;
            b.h = 86;
            b.ix = 4.5;
            b.iy = 6.5;
            b.iw = 99;
            b.ih = 62;
        }
        b.darkImage = true;
        b.frame = {0.95, 0.95, 0.95};
        b.cx = 0.5 * m.wMm * pxPerMm(m);
        b.cy = 0.5 * m.hMm * pxPerMm(m);
        m.cards = {b};
        const auto d = detect(writeScene(dir, m, "mini-on-lid.tif"), 1);
        ASSERT_EQ(d.res.items.size(), 1u) << l.wMm;
        const DetectedItem& it = d.res.items[0];
        EXPECT_EQ(it.filmTypeId, l.wide ? "instax_wide" : "instax_mini") << l.wMm;
        EXPECT_TRUE(says(it, "print_fills_scan")) << l.wMm;
        EXPECT_EQ(says(it, "film_type_uncertain"), !l.confirmed) << l.wMm << " × " << l.hMm;
        if (l.confirmed)
            EXPECT_GE(it.confidence, 0.8) << l.wMm << " × " << l.hMm;
        else
            EXPECT_LE(it.confidence, 0.7) << l.wMm << " × " << l.hMm;
    }
    {
        // the whole card at a tag 4 % too high: 84.6 × 102.9 mm, smaller than its card. A file cropped inside
        // its frame looks the same, and the outline is all there is of the print: the type stays confirmed
        Scene whole = s;
        whole.wMm = a.w;
        whole.hMm = a.h;
        whole.cards[0].cx = 0.5 * whole.wMm * pxPerMm(whole);
        whole.cards[0].cy = 0.5 * whole.hMm * pxPerMm(whole);
        const auto d = detect(writeScene(dir, whole, "p600-smaller.tif", 1.04 * s.dpi), 1);
        ASSERT_EQ(d.res.items.size(), 1u);
        const DetectedItem& it = d.res.items[0];
        EXPECT_EQ(it.filmTypeId, "polaroid_600");
        EXPECT_TRUE(says(it, "print_fills_scan"));
        EXPECT_FALSE(says(it, "film_type_uncertain"));
        EXPECT_GE(it.confidence, 0.8);
    }
    for (const double factor : {1.15, 0.93}) {
        // 74.2 × 90.3 mm: larger than an Instax Square; 91.8 × 111.6 mm: larger than the Polaroid 600 it is
        const auto d = detect(writeScene(dir, s, "p600-tagged-off.tif", factor * s.dpi), 1);
        ASSERT_EQ(d.res.items.size(), 1u) << factor;
        const DetectedItem& it = d.res.items[0];
        EXPECT_TRUE(says(it, "print_fills_scan")) << factor;
        EXPECT_LE(it.confidence, 0.7) << factor << " " << it.filmTypeId;
        EXPECT_TRUE(says(it, "film_type_uncertain")) << factor << " " << it.filmTypeId;
    }
}

// #178: a scan without a resolution tag has its resolution measured by guesses, the nearest to an A4 scan
// first, and the first guess whose prints are all sure ended the search. In a scan 245 mm long the guess
// at 240 dpi comes before the one at 300; at 240 an Instax Square is a Polaroid 600 to 2 mm, and the Instax
// Wide beside it, a clean rectangle of a card's shape that is no card at 240, was not looked at.
TEST(Detection, ACardShapedRectangleThatFitsNoCardKeepsTheResolutionOpen) {
    TempDir dir;
    Scene s;
    s.dpi = 300;
    s.wMm = 216;
    s.hMm = 245;
    s.bg = 0.08;
    const auto card = [&](double w, double h, double ix, double iy, double iw, double ih, double cxMm,
                          double cyMm, double angle) {
        Card c;
        c.w = w;
        c.h = h;
        c.ix = ix;
        c.iy = iy;
        c.iw = iw;
        c.ih = ih;
        c.darkImage = true;
        c.angleDeg = angle;
        c.cx = cxMm * pxPerMm(s);
        c.cy = cyMm * pxPerMm(s);
        return c;
    };
    // two Instax Squares and an Instax Wide, at the scene's resolution
    const auto prints = [&] {
        return std::vector<Card>{card(72, 85.6, 5, 7, 62, 62, 56, 62, 1.5),
                                 card(72, 85.6, 5, 7, 62, 62, 158, 60, -2.0),
                                 card(108, 86, 4.5, 6.5, 99, 62, 80, 178, 1.0)};
    };
    // the three prints are found with their types, whatever else is in the scan
    const auto printsRight = [&](const Scene& scene, const char* name) {
        const uint64_t before = detail::guessesTaken();
        const auto d = detect(writeScene(dir, scene, name, -1), 0);
        EXPECT_NEAR(d.res.dpiUsed, scene.dpi, 0.02 * scene.dpi) << name;
        std::vector<std::string> sure;
        for (const DetectedItem& it : d.res.items)
            if (it.confidence >= 0.8) sure.push_back(it.filmTypeId);
        std::sort(sure.begin(), sure.end());
        EXPECT_EQ(sure, (std::vector<std::string>{"instax_square", "instax_square", "instax_wide"})) << name;
        return detail::guessesTaken() - before;
    };
    s.cards = prints();
    printsRight(s, "squares-and-wide.tif");

    // What keeps the search open, counted in guesses. On a scan as long as an A4 the first guess of a scan's
    // size is right and ends the search.
    // (The scenes from here on are at 150 dpi: a quarter of the pixels, the same sizes in mm.)
    // (U111: a thing whose frame is not seen has the whole search made once more with a higher weak limit,
    // which shows the same here and ends there.)
    s.hMm = 297;
    s.dpi = 150;
    s.cards = prints();
    const uint64_t plain = printsRight(s, "a4.tif");
    const std::array<double, 3> pale{0.9, 0.9, 0.88}, ground{0.08, 0.08, 0.08};
    // a thing that is not a print: its frame and picture are the ground's colour, its patches show
    const auto thing = [&](double w, double h, double cxMm, double cyMm) {
        Card c = card(w, h, 0, 0, w, h, cxMm, cyMm, 0);
        c.frame = ground;
        c.darkImage = false;
        c.flatImage = ground;
        return c;
    };
    {
        // a clean rectangle of an Instax Wide's shape, 65 × 52 mm: no card at any guess that fits the prints
        Scene with = s;
        Card c = thing(64.8, 51.6, 160, 250);
        c.patches = {{{0, 0, 64.8, 51.6}, pale}};
        with.cards.push_back(c);
        EXPECT_GT(printsRight(with, "a4-and-a-card-shaped-thing.tif"), plain);
    }
    {
        // the same rectangle as a U: all four corners are there, but only 0.6 of the rectangle is filled
        Scene with = s;
        Card c = thing(64.8, 51.6, 160, 250);
        c.patches = {{{0, 0, 14, 51.6}, pale}, {{50.8, 0, 14, 51.6}, pale}, {{0, 37.6, 64.8, 14}, pale}};
        with.cards.push_back(c);
        EXPECT_EQ(printsRight(with, "a4-and-a-u.tif"), 2 * plain);
    }
    {
        // a clean strip twice as long as wide: a third off the nearest card's shape
        Scene with = s;
        Card c = thing(30, 64.8, 160, 250);
        c.patches = {{{0, 0, 30, 64.8}, pale}};
        with.cards.push_back(c);
        EXPECT_EQ(printsRight(with, "a4-and-a-strip.tif"), 2 * plain);
    }
    {
        // the card-shaped rectangle cut by the scan's border: what is seen of it says nothing of its shape
        Scene with = s;
        Card c = thing(64.8, 80, 160, 297 - 51.6 + 40);
        c.patches = {{{0, 0, 64.8, 80}, pale}};
        with.cards.push_back(c);
        EXPECT_EQ(printsRight(with, "a4-and-a-thing-at-the-border.tif"), plain);
    }

    // The search is held open only for a resolution that explains every such rectangle with every print
    // sure. An Instax Square with two things beside it; no resolution does that, so the first one stands,
    // as it would have without the two.
    const auto onlyTheSquare = [&](const Card& a, const Card& b, const char* name) {
        Scene three = s;
        three.cards = {s.cards[0], a, b};
        const auto d = detect(writeScene(dir, three, name, -1), 0);
        EXPECT_NEAR(d.res.dpiUsed, three.dpi, 0.02 * three.dpi) << name;
        std::vector<std::string> sure;
        for (const DetectedItem& it : d.res.items)
            if (it.confidence >= 0.8) sure.push_back(it.filmTypeId);
        EXPECT_EQ(sure, std::vector<std::string>{"instax_square"}) << name;
    };
    // two prints of no film type, Instax Wides at three quarters of their size: at 0.75 of the resolution
    // they are two sure Instax Wides, and the Instax Square is no card
    onlyTheSquare(card(81, 64.5, 3.375, 4.875, 74.25, 46.5, 150, 60, -1.0),
                  card(81, 64.5, 3.375, 4.875, 74.25, 46.5, 80, 180, 1.0),
                  "a-square-and-two-small-wides.tif");
    // two blank cards of an Instax Mini's shape at 0.8 of its size: at 0.8 of the resolution everything is
    // a card (a Polaroid 600 and two Instax Minis) and the score is higher, but no print is sure
    {
        Card a = thing(43.2, 68.8, 150, 60), b = thing(43.2, 68.8, 80, 180);
        a.patches = {{{0, 0, 43.2, 68.8}, pale}};
        b.patches = a.patches;
        onlyTheSquare(a, b, "a-square-and-two-blank-small-cards.tif");
    }
}

// #179: on a dark ground with a little noise, single pixels above the weak limit lay so close that the
// closing joined them, and with them all prints, to one area. The quick passes that measure the resolution of
// a scan without a tag find no card in that area: one print of four was left.
TEST(Detection, NoisyPixelsOfADarkGroundDoNotJoinThePrints) {
    TempDir dir;
    for (const double noise : {0.0063, 0.010}) {
        Scene s;
        s.dpi = 300;
        s.wMm = 216;
        s.hMm = 245;
        s.bg = 0.08;
        s.bellNoise = noise;
        for (const auto& [cx, cy, angle] : {std::array{56.0, 68.0, 0.5}, std::array{155.0, 68.0, -1.0},
                                            std::array{52.0, 176.0, 1.5}, std::array{150.0, 176.0, -2.0}}) {
            Card c;
            c.w = 72;
            c.h = 85.6;
            c.ix = 5;
            c.iy = 7;
            c.iw = 62;
            c.ih = 62;
            c.angleDeg = angle;
            c.cx = cx * pxPerMm(s);
            c.cy = cy * pxPerMm(s);
            s.cards.push_back(c);
        }
        // an Instax Mini among them: only one resolution fits both
        Card& mini = s.cards[1];
        mini.w = 54;
        mini.h = 86;
        mini.ix = 4;
        mini.iw = 46;
        const auto d = detect(writeScene(dir, s, "noisy-ground.tif", -1), 0);
        EXPECT_NEAR(d.res.dpiUsed, 300, 10) << noise;
        ASSERT_EQ(d.res.items.size(), 4u) << noise;
        int squares = 0, minis = 0;
        for (const DetectedItem& it : d.res.items) {
            squares += it.filmTypeId == "instax_square" ? 1 : 0;
            minis += it.filmTypeId == "instax_mini" ? 1 : 0;
            EXPECT_GE(it.confidence, 0.8) << noise;
        }
        EXPECT_EQ(squares, 3) << noise;
        EXPECT_EQ(minis, 1) << noise;
    }
}

// #181: a print with a black frame put the strong limit of a white ground at its cap (20), and the pale
// prints with bright pictures beside it had no pixel above it: they were only counted as possibly missed.
TEST(Detection, PalePrintsBesideADarkFrameAreFound) {
    TempDir dir;
    Scene s;
    s.dpi = 150;
    s.wMm = 200;
    s.hMm = 200;
    s.bg = 0.92;
    const std::array<double, 3> cream{0.93, 0.89, 0.80}, black{0.06, 0.06, 0.06}, bright{0.85, 0.80, 0.72};
    for (const auto& [cx, cy, angle] : {std::array{52.0, 50.0, 0.5}, std::array{148.0, 50.0, -1.0},
                                        std::array{52.0, 150.0, 1.5}, std::array{148.0, 150.0, -2.0}}) {
        Card c;
        c.w = 72;
        c.h = 85.6;
        c.ix = 5;
        c.iy = 7;
        c.iw = 62;
        c.ih = 62;
        c.frame = s.cards.empty() ? black : cream;
        c.flatImage = bright;
        c.angleDeg = angle;
        c.cx = cx * pxPerMm(s);
        c.cy = cy * pxPerMm(s);
        s.cards.push_back(c);
    }
    const auto d = detect(writeScene(dir, s, "pale-beside-black.tif"), 0);
    ASSERT_EQ(d.res.items.size(), 4u);
    for (const DetectedItem& it : d.res.items) {
        EXPECT_EQ(it.filmTypeId, "instax_square");
        EXPECT_GE(it.confidence, 0.7);
    }
    EXPECT_TRUE(std::none_of(d.res.warnings.begin(), d.res.warnings.end(),
                             [](const std::string& w) { return w.rfind("possible_missed", 0) == 0; }));
}

namespace {
/// The prints of a real sample (any format), counted automatically.
DetectionResult printsOfSample(const char* name, bool perspective = false) {
    CancelToken cancel;
    auto src = openScan(std::filesystem::path(FK_REAL_DIR) / name);
    EXPECT_TRUE(src.ok()) << name;
    if (!src.ok()) return {};
    auto proxy = buildProxy(**src, 3000, cancel, {});
    EXPECT_TRUE(proxy.ok()) << name;
    if (!proxy.ok()) return {};
    DetectParams params;
    params.expectedCount = 0;
    params.perspective = perspective;
    auto r = detectPrints(**src, *proxy, params, cancel, {});
    EXPECT_TRUE(r.ok()) << name;
    return r.ok() ? std::move(*r) : DetectionResult{};
}
} // namespace

// #180 (U100): a real scan of four Polaroid 600 with a side cut off, scaled to 1000 px, no resolution. Real
// cards have a picture smaller than the published one, so no single print showed its layout clearly, and
// the reading as Instax Square (nearly the same shape, the scale 22 % off) won: by its score at the
// outlines' scale, or because its guess of the scan's size came first. Together the prints do show it.
TEST(Detection, PrintsOfOneScanShowTheirFilmTypeTogether) {
    // 5 mm cut off at the bottom; 95 mm at the right (the left two prints are whole); 10 mm at the top; the
    // whole scan at 2400 px, JPEG quality 30
    const std::array<std::tuple<const char*, size_t, double>, 4> scans{
        std::tuple{"mosaic-0001-bottom5-1000-q90.jpg", size_t{4}, 107.7},
        std::tuple{"mosaic-0001-right95-1000-q90.jpg", size_t{2}, 105.5},
        std::tuple{"mosaic-0001-top10-1000-q90.jpg", size_t{4}, 110.0},
        std::tuple{"mosaic-0001-2400-q30-tag247.jpg", size_t{4}, 250.0}};
    for (const auto& [name, prints, dpi] : scans) {
        const DetectionResult res = printsOfSample(name);
        ASSERT_EQ(res.items.size(), prints) << name;
        EXPECT_NEAR(res.dpiUsed, dpi, 0.03 * dpi) << name;
        for (const DetectedItem& it : res.items)
            EXPECT_EQ(it.filmTypeId, "polaroid_600") << name;
        // a print that does not show the layout by itself has the others' type, and is not sure of it (the
        // second print of the right 95 mm cut was one until U106 found the fourth edge of its picture, and
        // one of the scan at 2400 px until U154)
        const auto unsure = std::count_if(res.items.begin(), res.items.end(), [](const DetectedItem& it) {
            return it.confidence <= 0.7 &&
                   std::find(it.reasons.begin(), it.reasons.end(), "film_type_uncertain") != it.reasons.end();
        });
        EXPECT_EQ(unsure, 0) << name;
    }
    // A reading as the other type still counts when its own prints turn it back into theirs: in these coarse
    // copies of the whole scan the fourth picture is found at the Instax Square's scale and not at their own.
    for (const char* name : {"mosaic-0001-1200-q50.jpg", "mosaic-0001-3200-q50.jpg"}) {
        const DetectionResult res = printsOfSample(name);
        ASSERT_EQ(res.items.size(), 4u) << name;
        for (const DetectedItem& it : res.items) {
            EXPECT_EQ(it.filmTypeId, "polaroid_600") << name;
            EXPECT_TRUE(std::find(it.reasons.begin(), it.reasons.end(), "inner_prior_fallback") ==
                        it.reasons.end())
                << name;
        }
    }
    // One print alone does not decide this way: a fixture Instax Square with a black frame in a margin,
    // tagged 72 dpi, whose picture sits 1 to 3 mm nearer to the Polaroid's layout, stays what its outline
    // says.
    const DetectionResult one = printsOfSample("synthetic-instax-square-black-margin-1800.jpg");
    ASSERT_EQ(one.items.size(), 1u);
    EXPECT_EQ(one.items[0].filmTypeId, "instax_square");
}

// U100: an Instax Wide with a pale picture on a dark striped ground (fixture prints, JPEG, 150 dpi) was read
// as two Instax Mini that touch, split by guess. The reading with the narrow ground shows one card; it is
// asked for such a print as well.
TEST(Detection, APrintSplitByGuessAsksForTheNarrowGround) {
    const DetectionResult res = printsOfSample("synthetic-striped-ground-wide-150dpi.jpg");
    std::vector<std::string> types;
    for (const DetectedItem& it : res.items) {
        types.push_back(it.filmTypeId);
        EXPECT_GE(it.confidence, 0.8);
        EXPECT_TRUE(std::find(it.reasons.begin(), it.reasons.end(), "touching_split") == it.reasons.end());
    }
    std::sort(types.begin(), types.end());
    EXPECT_EQ(types,
              (std::vector<std::string>{"instax_wide", "instax_wide", "polaroid_600", "polaroid_600"}));
}

// U101: the narrow ground of #180 was read only for a few marks. Two cuts of the real scan had none of them.
// 25 mm off the bottom: the first reading shows three pictures without their frames as things of no film
// type, at a resolution 27 % too low. 50 mm off the left: the whole file as one Instax Mini; that its picture
// is not where it belongs is marked only by the checks that follow the readings.
TEST(Detection, PicturesAloneAndAFileReadAsOnePrintAskForTheNarrowGround) {
    const std::array<std::pair<const char*, double>, 3> scans{
        std::pair{"mosaic-0001-bottom25-1000-q90.jpg", 117.7},
        std::pair{"mosaic-0001-left50-1000-q90.jpg", 105.5},
        // 55 mm off the left, 1500 px: the one print the file was read as misses no margin, its picture
        // is not its type's size
        std::pair{"mosaic-0001-left55-1500-q88.jpg", 158.5}};
    for (const auto& [name, dpi] : scans) {
        const DetectionResult res = printsOfSample(name);
        EXPECT_NEAR(res.dpiUsed, dpi, 0.03 * dpi) << name;
        const auto sure = std::count_if(res.items.begin(), res.items.end(), [](const DetectedItem& it) {
            return it.filmTypeId == "polaroid_600" && it.confidence >= 0.8;
        });
        EXPECT_EQ(sure, 2) << name;
        for (const DetectedItem& it : res.items)
            EXPECT_TRUE(std::find(it.reasons.begin(), it.reasons.end(), "print_fills_scan") ==
                        it.reasons.end())
                << name;
    }
}

// U104 (#180): a file's tag below the trusted resolution is right when a preview program made the scan
// smaller and divided the tag with the pixels. The Mac round's cuts of a real scan, 1000 px, tagged 103 dpi:
// the guess at 106 dpi showed the two Polaroid 600 and lost by its score to a guess at 132 dpi with two or
// three sure Instax. Here: three Instax Square of the fixture, a 200 dpi scan made 1000 px high and tagged
// 86 dpi. The guess at 90 dpi showed one Instax Square (0.42, its picture placed), the guess at 75 dpi one
// Polaroid 600 (0.64) and won: 75 dpi, a Polaroid 600 and the other two prints as halves of no type's size.
TEST(Detection, AGuessNearATellingTagGoesBeforeOneAwayFromIt) {
    const DetectionResult res = printsOfSample("synthetic-instax-square-three-1000-tag86.jpg");
    EXPECT_NEAR(res.dpiUsed, 85.5, 0.08 * 85.5);
    int squares = 0;
    for (const DetectedItem& it : res.items) {
        EXPECT_TRUE(it.filmTypeId.empty() || it.filmTypeId == "instax_square") << it.filmTypeId;
        if (it.filmTypeId == "instax_square" && it.confidence >= 0.6) ++squares;
    }
    EXPECT_GE(squares, 2); // (U154: all three are squares now, one sure; two were sure and one was a hint)
}

// U104: the Mac round's cuts of the scan of `mosaic-0001-*` with their true tag, 1000 px, 103 dpi. 65 mm off
// the left: the narrow ground's guess at 106 dpi showed the two Polaroid 600 (0.80 and 0.64, the second on
// the border), the guess at 132 dpi two sure Instax Squares (1.60) and ended the search: two Instax Squares
// at 0.80. 40 mm off the left (see `ACutPrintDoesNotKeepTheOthersFromShowingTheirTypeTogether` for the same
// file without its tag): 1.44 against three sure Instax (2.40); the types came out right by U101's rule,
// one cut print as a Polaroid 600 at 0.55 with its picture placed, the other not shown. Each guess shows one
// print whole in the scan, at 0.80, so the guess near the tag stays.
TEST(Detection, ATellingTagKeepsTheGuessNearIt) {
    const DetectionResult l65 = printsOfSample("mosaic-0001-left65-1000-tag103.jpg");
    EXPECT_NEAR(l65.dpiUsed, 105.9, 0.03 * 105.9);
    ASSERT_EQ(l65.items.size(), 2u);
    for (const DetectedItem& it : l65.items) {
        EXPECT_EQ(it.filmTypeId, "polaroid_600");
        EXPECT_GE(it.confidence, 0.8);
    }
    const DetectionResult l40 = printsOfSample("mosaic-0001-left40-1000-tag103.jpg");
    EXPECT_NEAR(l40.dpiUsed, 105.9, 0.03 * 105.9);
    int sure = 0, noType = 0;
    for (const DetectedItem& it : l40.items) {
        if (it.filmTypeId.empty()) {
            ++noType; // the two prints cut to 66 mm
            EXPECT_LT(it.confidence, 0.5);
            continue;
        }
        EXPECT_EQ(it.filmTypeId, "polaroid_600");
        if (it.confidence >= 0.8) ++sure;
    }
    EXPECT_EQ(sure, 2);
    EXPECT_EQ(noType, 2);
}

// U104: which tags say something, and what they say between two guesses (the numbers of the Mac round's
// cuts: both guesses show one print whole in the scan at 0.80, the others touch its border).
TEST(Detection, ATellingTagBetweenTwoGuesses) {
    const auto info = [](int w, int h, double dpi) {
        ImageInfo i;
        i.width = w;
        i.height = h;
        i.dpiX = dpi;
        i.dpiY = dpi;
        return i;
    };
    EXPECT_EQ(fk::detail::tellingTag(info(567, 1000, 103)), 103.0);
    EXPECT_EQ(fk::detail::tellingTag(info(567, 1000, 72)), 0.0); // what phones and exports write
    EXPECT_EQ(fk::detail::tellingTag(info(567, 1000, 96)), 0.0);
    EXPECT_EQ(fk::detail::tellingTag(info(567, 1000, 0)), 0.0);
    EXPECT_EQ(fk::detail::tellingTag(info(2000, 3000, 300)), 0.0); // trusted: read at the tag
    EXPECT_EQ(fk::detail::tellingTag(info(567, 1000, 1200)), 0.0); // 21 mm: the tag of the scan it was
    EXPECT_EQ(fk::detail::tellingTag(info(3072, 4096, 100)), 0.0); // 1040 mm: no flatbed
    using fk::detail::tagBetweenGuesses;
    // near the tag first, then the guess away from it with as much: not taken, whatever its score
    EXPECT_EQ(tagBetweenGuesses(103, 106.2, 0.80, 132.1, 0.80), -1);
    // the other order: the guess near the tag is taken, whatever its score
    EXPECT_EQ(tagBetweenGuesses(103, 132.1, 0.80, 106.2, 0.80), +1);
    // a guess away from the tag with one more print: the scores decide, as without a tag
    EXPECT_EQ(tagBetweenGuesses(103, 106.2, 0.80, 132.1, 1.05), 0);
    EXPECT_EQ(tagBetweenGuesses(103, 132.1, 1.05, 106.2, 0.80), 0);
    // a guess near the tag that shows no print whole in the scan says nothing
    EXPECT_EQ(tagBetweenGuesses(103, 106.2, 0.0, 132.1, 0.10), 0);
    EXPECT_EQ(tagBetweenGuesses(103, 132.1, 0.10, 106.2, 0.0), 0);
    // two guesses near the tag, two away from it, no tag, no guess yet
    EXPECT_EQ(tagBetweenGuesses(103, 106.2, 0.80, 98.0, 0.80), 0);
    EXPECT_EQ(tagBetweenGuesses(103, 132.1, 0.80, 75.0, 0.80), 0);
    EXPECT_EQ(tagBetweenGuesses(0, 106.2, 0.80, 132.1, 0.80), 0);
    EXPECT_EQ(tagBetweenGuesses(103, 0, 0, 132.1, 0.80), 0);
}

// U104: the same cuts' strip 10 mm off the bottom, tagged 107 dpi, was read as one Instax Square filling the
// file at 297 dpi, 0.80. A result more than 20 % from a telling tag is sure of its film types only with a
// print that lies whole in the scan and is sure.
TEST(Detection, TypesReadFarFromATellingTagAreNotSure) {
    const auto item = [](const char* type, double confidence, std::vector<std::string> reasons = {}) {
        DetectedItem it;
        it.filmTypeId = type;
        it.confidence = confidence;
        it.reasons = std::move(reasons);
        return it;
    };
    const auto uncertain = [](const DetectedItem& it) {
        return std::find(it.reasons.begin(), it.reasons.end(), "film_type_uncertain") != it.reasons.end();
    };
    DetectionResult file; // the file as one print
    file.dpiUsed = 297;
    file.items = {item("instax_square", 0.8, {"print_fills_scan"})};
    DetectionResult r = file;
    fk::detail::doubtTypesFarFromTheTag(r, 107);
    EXPECT_EQ(r.items[0].confidence, 0.7);
    EXPECT_TRUE(uncertain(r.items[0]));
    r = file; // no telling tag, or a result within 20 % of it
    fk::detail::doubtTypesFarFromTheTag(r, 0);
    EXPECT_EQ(r.items[0].confidence, 0.8);
    fk::detail::doubtTypesFarFromTheTag(r, 250);
    EXPECT_EQ(r.items[0].confidence, 0.8);
    EXPECT_FALSE(uncertain(r.items[0]));
    DetectionResult cut; // prints that the border cuts, a thing of no type, a print below the limit
    cut.dpiUsed = 156;
    cut.items = {item("instax_square", 1.0, {"touches_scan_edge"}), item("", 0.9), item("instax_mini", 0.55)};
    fk::detail::doubtTypesFarFromTheTag(cut, 127);
    EXPECT_EQ(cut.items[0].confidence, 0.7);
    EXPECT_TRUE(uncertain(cut.items[0]));
    EXPECT_EQ(cut.items[1].confidence, 0.9);
    EXPECT_EQ(cut.items[2].confidence, 0.55);
    EXPECT_FALSE(uncertain(cut.items[2]));
    DetectionResult whole = cut; // one print whole in the scan and sure: the measurement stands
    whole.items = {item("instax_square", 1.0, {"touches_scan_edge"}), item("instax_square", 0.8)};
    fk::detail::doubtTypesFarFromTheTag(whole, 127);
    EXPECT_EQ(whole.items[0].confidence, 1.0);
    EXPECT_FALSE(uncertain(whole.items[0]));
    // in a reading: the fixture's Instax Mini that fills its file (628 x 1000 px, 295 dpi), tagged 110 dpi,
    // at which the file would be 231 mm long (with a tag of 72 it stays at 0.80)
    const DetectionResult res = printsOfSample("synthetic-instax-mini-file-tag110.jpg");
    ASSERT_EQ(res.items.size(), 1u);
    EXPECT_EQ(res.items[0].filmTypeId, "instax_mini");
    EXPECT_EQ(res.items[0].confidence, 0.7);
    EXPECT_TRUE(uncertain(res.items[0]));
}

// U103: since U101 a first reading in which nothing has a film type asks for the narrow ground, three more
// readings. A phone photo of one print (private; found by the Mac round) was read eight times instead of
// twice for the same result: its first reading shows one thing of no card's size, on the file's proxy and on
// the smoothed one. One thing is no set of pictures without their frames; the cut 130 mm off the bottom of
// the real scan, in which every print is cut, is read like that photo (one thing, 112 x 115 mm at a guess).
TEST(Detection, OneThingOfNoFilmTypeDoesNotAskForTheNarrowGround) {
    CancelToken cancel;
    auto src = openScan(std::filesystem::path(FK_REAL_DIR) / "mosaic-0001-bottom130-1000-q90.jpg");
    ASSERT_TRUE(src.ok());
    auto proxy = buildProxy(**src, 3000, cancel, {});
    ASSERT_TRUE(proxy.ok());
    DetectParams params;
    params.expectedCount = 0;
    const detail::GroundWork before = detail::groundWork();
    const uint64_t guessesBefore = detail::guessesTaken();
    auto res = detectPrints(**src, *proxy, params, cancel, {});
    ASSERT_TRUE(res.ok());
    // one reading of the file's proxy and one of the smoothed one (the file is small), 16 guesses each, and
    // since U126 one at any angle, as nothing clear was found
    EXPECT_EQ(detail::groundWork().stages - before.stages, 3u);
    EXPECT_EQ(detail::guessesTaken() - guessesBefore, 32u);
    // the result is the one of the eight readings
    ASSERT_EQ(res->items.size(), 1u);
    EXPECT_TRUE(res->items[0].filmTypeId.empty());
    EXPECT_LT(res->items[0].confidence, 0.5);
}

// U153 (#201): a small file that leaves a print unsure is read with three weak limits, each time the file's
// proxy and a smoothed copy of it. The limit changes neither copy nor what their ground looks like: both Lab
// images are made once (they were made anew for every limit, seven here).
TEST(Detection, AFileReadWithThreeWeakLimitsKeepsItsColors) {
    CancelToken cancel;
    auto src = openScan(std::filesystem::path(FK_REAL_DIR) / "synthetic-instax-square-three-1000-tag86.jpg");
    ASSERT_TRUE(src.ok());
    auto proxy = buildProxy(**src, 3000, cancel, {});
    ASSERT_TRUE(proxy.ok());
    DetectParams params;
    params.expectedCount = 0;
    const detail::GroundWork before = detail::groundWork();
    auto res = detectPrints(**src, *proxy, params, cancel, {});
    ASSERT_TRUE(res.ok());
    EXPECT_GE(detail::groundWork().stages - before.stages, 6u);
    EXPECT_EQ(detail::groundWork().labs - before.labs, 2u);
}

// U110: cuts of a real scan of four Polaroid 600 cards on a scanner's white lid, saved as JPEGs of middle
// quality. The pale paper is only 6 to 8 (ΔE) from the lid, and the model of the ground stopped halfway
// between the two: paper counted as ground, and whole prints came out as things of no type at 0.06 to 0.40,
// or were missing.
TEST(Detection, PalePaperOnAWhiteLidInAJpegOfMiddleQualityIsNoGround) {
    struct Case {
        const char* name;
        Vec2 left[4], right[4]; // the two whole prints' corners, as in a copy of quality 90
    };
    const Case cases[] = {
        // this one needs more than two rounds of the fit
        {"mosaic-0001-bottom20-1600-q50.jpg",
         {{54, 85}, {693, 62}, {719, 829}, {80, 851}},
         {{766, 48}, {1401, 32}, {1422, 798}, {785, 818}}},
        {"mosaic-0001-bottom25-1200-q70.jpg",
         {{41, 65}, {532, 47}, {552, 636}, {61, 653}},
         // (first corner: the measured paper is at 593, 44; the box lay at 586, 37 before U156)
         {{591, 41}, {1077, 23}, {1093, 612}, {601, 628}}},
        // only this one shows that a ground which had to settle asks for the reserve as a calm one does
        {"mosaic-0001-bottom50-2000-q75.jpg",
         {{78, 125}, {959, 92}, {994, 1148}, {112, 1178}},
         {{1062, 74}, {1940, 41}, {1968, 1104}, {1088, 1132}}},
    };
    for (const Case& c : cases) {
        SCOPED_TRACE(c.name);
        const DetectionResult res = printsOfSample(c.name);
        for (const Vec2(*want)[4] : {&c.left, &c.right}) {
            const auto found = std::find_if(res.items.begin(), res.items.end(), [&](const DetectedItem& it) {
                for (int k = 0; k < 4; ++k)
                    if (norm(it.outer.quad.p[k] - (*want)[k]) > 6) return false;
                return true;
            });
            ASSERT_NE(found, res.items.end());
            EXPECT_EQ(found->filmTypeId, "polaroid_600");
            EXPECT_GE(found->confidence, 0.8);
        }
    }
}

// U110: one made-up Instax Wide with a thin black margin and a black picture, read as one sure print of the
// file's size. It does not ask for the narrow ground, although that is found now. (The file is read once, and
// since U125 the part inside its margin once: a reading on the narrow ground would be one more for each.)
TEST(Detection, OnePrintOfTheFilesSizeIsNotReadAgainOnASettledGround) {
    const detail::GroundWork before = detail::groundWork();
    const DetectionResult res = printsOfSample("synthetic-instax-wide-black-margin-1400.jpg");
    EXPECT_EQ(detail::groundWork().stages - before.stages, 2u);
    ASSERT_EQ(res.items.size(), 1u);
    EXPECT_EQ(res.items[0].filmTypeId, "instax_wide");
    EXPECT_GE(res.items[0].confidence, 0.8);
    EXPECT_NEAR(boundsOf(res.items[0].outer).x0, 27, 3); // the margin is not part of it
}

// U112 (#180): the public mosaic scan with 8 mm cut off at the right, perspective correction on. Both prints
// there lose a strip of their frame. The search at an angle reads a cut card by its shape, which is an Instax
// Square's; at the file's resolution, which the two whole prints confirm, it is far too large for one.
TEST(Detection, ACardTheFileCutsOffIsNoLargerThanItsFilmType) {
    const DetectionResult res = printsOfSample("mosaic-0001-right8-2000-tag205.jpg", true);
    ASSERT_EQ(res.items.size(), 4u);
    size_t cut = 0;
    for (const DetectedItem& it : res.items) {
        EXPECT_EQ(it.filmTypeId, "polaroid_600");
        cut += std::count(it.reasons.begin(), it.reasons.end(), "frame_cut_off");
    }
    EXPECT_EQ(cut, 2u);

    const auto card = [](double w, double h, double pictureW, double pictureH, const char* type,
                         int upright = 0, const char* reason = "frame_cut_off") {
        DetectedItem it; // in tenths of a mm (254 dpi)
        const auto rect = [](double x, double y, double rw, double rh) {
            return Shape::fromQuad(Quad{Vec2{x, y}, {x + rw, y}, {x + rw, y + rh}, {x, y + rh}});
        };
        it.outer = rect(0, 0, 10 * w, 10 * h);
        it.inner = rect(50, 50, 10 * pictureW, 10 * pictureH);
        it.filmTypeId = type;
        it.upright = upright;
        it.reasons = {reason};
        return it;
    };
    const auto typed = [&](DetectedItem it, double dpi = 254) {
        fk::detail::typeOfACutCard(it, dpi);
        return it.filmTypeId;
    };
    EXPECT_EQ(typed(card(87, 107, 78, 78, "instax_square")), "polaroid_600");
    EXPECT_EQ(typed(card(107, 87, 78, 78, "instax_square", 1)), "polaroid_600");
    // what is left of it fits its type; the card is whole; no resolution; no type has such a picture
    EXPECT_EQ(typed(card(70, 86, 62, 62, "instax_square")), "instax_square");
    EXPECT_EQ(typed(card(87, 107, 78, 78, "instax_square", 0, "perspective")), "instax_square");
    EXPECT_EQ(typed(card(87, 107, 78, 78, "instax_square"), 0), "instax_square");
    EXPECT_EQ(typed(card(87, 107, 70, 70, "instax_square")), "instax_square");
}

// U112 (#180): two scans of four pale prints were read as one Instax Square of the file's size at 0.80, the
// dark parts of their pictures as its picture. That "picture" was no rectangle.
TEST(Detection, AFileWhosePictureIsNoRectangleIsNoSurePrint) {
    for (const bool perspective : {false, true})
        for (const DetectedItem& it :
             printsOfSample("synthetic-shape-no-rectangle-1000.jpg", perspective).items)
            EXPECT_LE(it.confidence, 0.7);

    const auto picture = [](Quad q) {
        DetectedItem it;
        it.inner = Shape::fromQuad(q);
        return fk::detail::pictureIsARectangle(it);
    };
    EXPECT_TRUE(picture(Quad{Vec2{0, 0}, {1000, 0}, {1000, 980}, {0, 1000}})); // 2 %
    EXPECT_FALSE(picture(Quad{Vec2{0, 0}, {1000, 0}, {1000, 960}, {0, 1000}}));
    EXPECT_FALSE(picture(Quad{Vec2{0, 0}, {1000, 0}, {1040, 1000}, {0, 1000}}));
}

// U116 (#180): the lower right print of this scan lies 1.4 mm from the scan's border, and its shade there is
// as light as the paper. The box's right side took it in and was 2.1 mm outside the print at the lower
// corner.
TEST(Detection, AShadeAsLightAsThePaperIsNoPartOfThePrint) {
    const DetectionResult res = printsOfSample("mosaic-0001-3300-q90-tag1200.jpg");
    const double pxPerMm = 342.0 / 25.4; // the card's 88 mm in this copy
    int found = 0;
    for (const DetectedItem& it : res.items) {
        const Quad& q = it.outer.quad;
        if (q.p[0].x < 1300 || q.p[0].y < 1500) continue;
        ++found;
        EXPECT_NEAR(q.p[2].x, 2719, 1.2 * pxPerMm); // its lower right corner, read off the picture
        EXPECT_NEAR(q.p[2].y, 3140, 1.2 * pxPerMm);
        EXPECT_GT(q.p[2].x, 2716); // and nothing of the print is cut off
    }
    EXPECT_EQ(found, 1);
}

TEST(Detection, TheHueSaysWhereAShadeBegins) {
    using fk::detail::ProfileSample;
    const std::array<float, 3> lid{0.93f, 0.93f, 0.95f}, paper{0.83f, 0.85f, 0.82f},
        shade{0.84f, 0.84f, 0.86f}, yellowed{0.85f, 0.84f, 0.76f};
    // 60 positions from the lid (0) to the paper: the lid to 20, then `strip` to 32, then the paper
    const auto end = [&](std::array<float, 3> strip, std::array<float, 3> beyond, int specks = 0) {
        std::vector<ProfileSample> s;
        for (int i = 0; i < 60; ++i) {
            const auto& c = i < 20 ? beyond : i < 32 ? strip : paper;
            s.push_back({{c[0], c[1], c[2]}, static_cast<float>(i), false});
        }
        for (int i = 0; i < specks; ++i)
            std::copy(paper.begin(), paper.end(), s[static_cast<size_t>(24 + 4 * i)].v);
        return fk::detail::endOfThePapersHue(s.data(), 60, 20.0, {paper[0], paper[1], paper[2]});
    };
    EXPECT_DOUBLE_EQ(end(shade, lid), 31.0);
    EXPECT_DOUBLE_EQ(end(shade, lid, 2), 31.0);              // stray pixels of the paper's hue do not end it
    EXPECT_DOUBLE_EQ(end(yellowed, lid), 20.0);              // a yellowed edge is paper
    EXPECT_DOUBLE_EQ(end(paper, lid), 20.0);                 // no strip at all
    EXPECT_DOUBLE_EQ(end(shade, {0.1f, 0.1f, 0.12f}), 20.0); // on a dark lid a shade is not lighter
}

// U114 (#167): one made-up print fills each file, up to 3 mm are cropped off every side, and the file has no
// resolution. The Instax Square was a Polaroid 600 at 0.80 (the file has a Polaroid's shape), the Polaroid
// 600 an Instax Square at 0.70 whose picture was placed, not found.
TEST(Detection, ACroppedPrintKeepsItsFilmType) {
    for (const auto& [name, type] : {std::pair{"synthetic-instax-square-cropped-500.jpg", "instax_square"},
                                     std::pair{"synthetic-polaroid-600-cropped-1000.jpg", "polaroid_600"}}) {
        const DetectionResult res = printsOfSample(name);
        ASSERT_EQ(res.items.size(), 1u) << name;
        EXPECT_EQ(res.items[0].filmTypeId, type) << name;
        EXPECT_GE(res.items[0].confidence, 0.8) << name;
    }
    // U122: with a square picture and margins that are not a whole Polaroid's, never sure: the type as which
    // the sides are cropped more alike. The first was a Polaroid 600 at 0.80. The second is a made-up
    // Polaroid 600 whose picture is 79 x 79 mm; real ones are higher than wide.
    for (const auto& [name, type] :
         {std::pair{"synthetic-instax-square-cropped-uneven-500.jpg", "instax_square"},
          std::pair{"synthetic-polaroid-600-cropped-800.jpg", "polaroid_600"}}) {
        const DetectionResult res = printsOfSample(name);
        ASSERT_EQ(res.items.size(), 1u) << name;
        EXPECT_EQ(res.items[0].filmTypeId, type) << name;
        EXPECT_LT(res.items[0].confidence, 0.8) << name;
    }
    // a pale round picture on a pale card, whole: placed, and still the best reading
    const DetectionResult round = printsOfSample("synthetic-polaroid-round-pale-500.jpg");
    ASSERT_EQ(round.items.size(), 1u);
    EXPECT_EQ(round.items[0].filmTypeId, "polaroid_round");
}

// U115: a black picture in a black frame, 320 px. The guess as a Polaroid 600 finds the picture, with doubt,
// and its margins say Instax Square; the guess as an Instax Square misses one side and has it placed.
TEST(Detection, APictureFoundWithDoubtDoesNotSpeakAgainstItsMargins) {
    const DetectionResult res = printsOfSample("synthetic-instax-square-black-320.jpg");
    ASSERT_EQ(res.items.size(), 1u);
    EXPECT_EQ(res.items[0].filmTypeId, "instax_square");
    EXPECT_LT(res.items[0].confidence, 0.8); // it stays marked for a look
}

// U118 (#180): the public mosaic scan with 10 mm cut off at the right, and with 15 mm cut off at the left.
// The upper print there goes on past the file's border. A few profiles of that side saw an edge (the
// picture's end, a shade) and turned the side up to 3.6 mm into the paper.
TEST(Detection, ASideTheBorderCutsStaysAtTheBorder) {
    const auto upper = [](const char* name, bool right) {
        const DetectionResult res = printsOfSample(name);
        const DetectedItem* cut = nullptr;
        for (const auto& it : res.items) {
            const auto& q = it.outer.quad.p;
            const double x = 0.25 * (q[0].x + q[1].x + q[2].x + q[3].x);
            if (q[0].y < 200 && (right ? x > 500 : x < 300)) cut = &it;
        }
        return cut ? std::optional<Quad>(cut->outer.quad) : std::nullopt;
    };
    const auto atRight = upper("mosaic-0001-right10-1000-q90.jpg", true); // 788 px wide
    ASSERT_TRUE(atRight);
    EXPECT_GE(atRight->p[1].x, 787);
    EXPECT_GE(atRight->p[2].x, 787);
    const auto atLeft = upper("mosaic-0001-left15-1000-q90.jpg", false);
    ASSERT_TRUE(atLeft);
    EXPECT_LE(atLeft->p[0].x, 1);
    EXPECT_LE(atLeft->p[3].x, 3); // was 11; the paper's corner is at 1
}

// U117 (#167): one print of the public mosaic scan, 4 mm cropped off its top or its bottom, no tag. The file
// has an Instax Square's shape. At the top its picture, read as that card, was 6 % wider than high; at the
// bottom three margins are a Polaroid 600's.
TEST(Detection, APrintCroppedAtOneSideKeepsItsFilmType) {
    for (const char* name :
         {"mosaic-0001-print-top4-1000-q88.jpg", "mosaic-0001-print-bottom4-1000-q88.jpg"}) {
        const DetectionResult res = printsOfSample(name);
        ASSERT_EQ(res.items.size(), 1u) << name;
        EXPECT_EQ(res.items[0].filmTypeId, "polaroid_600") << name;
    }
}

// U122 (#167): a print in 10 px a mm that was read as a Polaroid 600, by its picture and the margins left,
// top, right, bottom.
TEST(Detection, ASquarePictureInCroppedMarginsIsAnInstaxSquares) {
    const auto read = [](double w, double h, std::array<double, 4> margin,
                         const char* type = "polaroid_600") {
        const auto rect = [](double x, double y, double rw, double rh) {
            return Shape::fromQuad(Quad{Vec2{x, y}, {x + rw, y}, {x + rw, y + rh}, {x, y + rh}});
        };
        DetectedItem it;
        it.filmTypeId = type;
        it.confidence = 0.8;
        it.outer = rect(0, 0, 10 * (margin[0] + w + margin[2]), 10 * (margin[1] + h + margin[3]));
        it.inner = rect(10 * margin[0], 10 * margin[1], 10 * w, 10 * h);
        const auto dpi = fk::detail::typeByASquarePicture(it);
        if (dpi) {
            EXPECT_NEAR(*dpi, 254, 1.5);
            EXPECT_EQ(it.confidence, 0.7);
            EXPECT_EQ(it.filmTypeId, "instax_square");
        } else {
            EXPECT_EQ(it.filmTypeId, type);
        }
        return dpi ? it.upright : it.confidence < 0.8 ? -2 : -1; // -1: nothing changed, -2: not sure
    };
    EXPECT_EQ(read(62, 62, {3, 5, 3, 14.6}), 0);     // 2 mm off every side
    EXPECT_EQ(read(62, 62, {3, 14.6, 3, 5}), 2);     // upside down
    EXPECT_EQ(read(62.3, 61.8, {3, 5, 3, 14.6}), 0); // the picture's sides a little off
    EXPECT_EQ(read(79, 79, {4.5, 6, 4.5, 22}), -1);  // a whole Polaroid 600 with a square picture
    EXPECT_EQ(read(79, 79, {2.5, 4, 2.5, 20}), -2);  // the same with 2 mm off every side
    EXPECT_EQ(read(76.8, 78.94, {3, 4, 3, 19}), -1); // the picture is higher than wide
    EXPECT_EQ(read(62, 62, {3, 9, 3, 14.6}), -1);    // a margin that an Instax Square has not
    EXPECT_EQ(read(62, 62, {3, 5, 3, 14.6}, "instax_mini"), -1);
}

// U120 (#167): a Polaroid 600's picture is higher than wide by the maker's sizes, an Instax Square's is not.
TEST(Detection, ThePicturesShapeTellsAPolaroidFromAnInstaxSquare) {
    // a print in 10 px a mm: its type, its picture and the margins left, top, right, bottom
    struct Typed {
        std::string type;
        int upright = 0;
        std::optional<double> dpi;
    };
    const auto typed = [](const char* type, double w, double h, std::array<double, 4> margin) {
        const auto rect = [](double x, double y, double rw, double rh) {
            return Shape::fromQuad(Quad{Vec2{x, y}, {x + rw, y}, {x + rw, y + rh}, {x, y + rh}});
        };
        DetectedItem it;
        it.filmTypeId = type;
        it.confidence = 0.8;
        it.outer = rect(0, 0, 10 * (margin[0] + w + margin[2]), 10 * (margin[1] + h + margin[3]));
        it.inner = rect(10 * margin[0], 10 * margin[1], 10 * w, 10 * h);
        const auto dpi = fk::detail::typeByPictureShape(it);
        EXPECT_EQ(it.confidence, 0.8);
        return Typed{it.filmTypeId, it.upright, dpi};
    };
    // whole
    const Typed whole = typed("polaroid_600", 76.8, 78.94, {5.8, 7, 5.8, 21});
    EXPECT_EQ(whole.type, "polaroid_600");
    EXPECT_EQ(whole.dpi, 0.0);
    // cropped at three sides, upright and upside down
    for (const bool turned : {false, true}) {
        const Typed t = turned ? typed("instax_square", 76.8, 78.94, {2, 21, 4.5, 2})
                               : typed("instax_square", 76.8, 78.94, {4.5, 2, 2, 21});
        EXPECT_EQ(t.type, "polaroid_600");
        EXPECT_EQ(t.upright, turned ? 2 : 0);
        ASSERT_TRUE(t.dpi.has_value());
        EXPECT_NEAR(*t.dpi, 254, 0.1);
    }
    // a square picture, one wider than high, and one in margins too wide for a Polaroid: no answer
    for (const Typed& t :
         {typed("instax_square", 62, 62, {4, 5, 4, 15}), typed("instax_square", 63.7, 62, {4, 5, 4, 15}),
          typed("instax_square", 60.3, 62, {5, 8, 5, 16.6})}) {
        EXPECT_EQ(t.type, "instax_square");
        EXPECT_FALSE(t.dpi.has_value());
    }
    // an Instax Square whose picture is no square is not sure
    for (const auto& [w, confidence] :
         {std::pair{62.0, 0.8}, {61.0, 0.8}, {63.0, 0.8}, {60.0, 0.7}, {63.6, 0.7}}) {
        DetectedItem it;
        it.filmTypeId = "instax_square";
        it.confidence = 0.8;
        it.outer = Shape::fromQuad(Quad{Vec2{0, 0}, {720, 0}, {720, 856}, {0, 856}});
        it.inner = Shape::fromQuad(Quad{Vec2{50, 70}, {50 + 10 * w, 70}, {50 + 10 * w, 690}, {50, 690}});
        fk::detail::doubtASquareWithoutASquarePicture(it);
        EXPECT_EQ(it.confidence, confidence) << w;
    }
}

// U119 (#167): the same print with 4 and 5 mm cropped off its top. 2 and 1 mm of paper are left there, less
// than any film type has, and the picture's upper side was put on a line inside the picture or where the type
// has it, 1 to 5 mm too low and slanted.
TEST(Detection, ThePictureOfAPrintCroppedAtTheTopEndsAtThePaper) {
    // the upper side of its picture (px, read off the files; 9.4 px a mm)
    const std::array<std::pair<const char*, double>, 2> files{
        {{"mosaic-0001-print-top4-1000-q88.jpg", 22}, {"mosaic-0001-print-top5-1000-q88.jpg", 12}}};
    for (const auto& [name, top] : files) {
        const DetectionResult res = printsOfSample(name);
        ASSERT_EQ(res.items.size(), 1u) << name;
        const DetectedItem& it = res.items[0];
        EXPECT_EQ(it.filmTypeId, "polaroid_600") << name;
        ASSERT_EQ(it.inner.kind, ShapeKind::quad) << name;
        for (size_t k = 0; k < 2; ++k)
            EXPECT_NEAR(it.inner.quad.p[k].y, top, 4) << name;
    }
}

// U127 (#167): 0.4 mm of paper left at the top and margins of three shades, 5 to 10 levels (dE) apart. They
// were not taken for one paper, and the picture's upper side was put on the bright line inside it, 4.6 mm too
// low.
TEST(Detection, ThePictureEndsAtThePaperAlsoWithMarginsOfThreeShades) {
    const DetectionResult res = printsOfSample("made-top-cropped-shades-1000.jpg");
    ASSERT_EQ(res.items.size(), 1u);
    EXPECT_EQ(res.items[0].filmTypeId, "polaroid_600");
    const auto box = boundsOf(res.items[0].inner);
    EXPECT_NEAR(box.x0, 53.5, 4);
    EXPECT_NEAR(box.y0, 4.0, 4);
    EXPECT_NEAR(box.x1, 818.5, 4);
    EXPECT_NEAR(box.y1, 795.5, 4);
}

// U127 (#167): a real Polaroid 600 with its top cropped was sure at 0.80 with its picture's upper side 5 mm
// too low: the box was 5 % wider than high.
TEST(Detection, APictureOfAnotherShapeThanItsTypesIsNotSure) {
    const auto confidence = [](const char* type, double w, double h, int upright = 0,
                               const char* reason = "print_fills_scan") {
        DetectedItem it;
        it.filmTypeId = type;
        it.confidence = 0.8;
        it.upright = upright;
        it.outer = Shape::fromQuad(Quad{Vec2{0, 0}, {1200, 0}, {1200, 1200}, {0, 1200}});
        it.inner = Shape::fromQuad(
            Quad{Vec2{50, 60}, {50 + 10 * w, 60}, {50 + 10 * w, 60 + 10 * h}, {50, 60 + 10 * h}});
        it.reasons = {reason};
        fk::detail::doubtAPictureOfAnotherShape(it);
        EXPECT_EQ(it.confidence < 0.8, it.reasons.back() == "inner_asymmetric");
        return it.confidence;
    };
    EXPECT_EQ(confidence("polaroid_600", 76.8, 78.94), 0.8);
    EXPECT_EQ(confidence("polaroid_600", 78.94, 76.8, 1), 0.8); // lying on its side
    EXPECT_EQ(confidence("polaroid_600", 79, 79), 0.8);         // the type table's square
    EXPECT_EQ(confidence("polaroid_600", 76.8, 73.2), 0.7);     // the real one: 5.7 mm missing at the top
    EXPECT_EQ(confidence("polaroid_600", 76.8, 74.3), 0.7);     // ... and 4.6 mm
    EXPECT_EQ(confidence("polaroid_600", 72, 78.94), 0.7);      // a side missing
    EXPECT_EQ(confidence("instax_mini", 46, 62), 0.8);
    EXPECT_EQ(confidence("instax_mini", 46, 58), 0.7);
    // only a print that is the whole file
    EXPECT_EQ(confidence("polaroid_600", 76.8, 73.2, 0, "touching_neighbour"), 0.8);

    // U133: the proportions of a Polaroid 600's picture, but one side 25 px shorter than the one opposite: it
    // lies on something in the picture. Ten pixels are not enough to say so.
    const auto slanted = [](double by) {
        DetectedItem it;
        it.filmTypeId = "polaroid_600";
        it.confidence = 0.8;
        it.outer = Shape::fromQuad(Quad{Vec2{0, 0}, {960, 0}, {960, 1170}, {0, 1170}});
        it.inner = Shape::fromQuad(Quad{Vec2{60, 60}, {830, 60}, {830 - by, 860}, {60, 860}});
        it.reasons = {"print_fills_scan"};
        fk::detail::doubtAPictureOfAnotherShape(it);
        return it.confidence;
    };
    EXPECT_EQ(slanted(25), 0.7);
    EXPECT_EQ(slanted(9), 0.8);
}

// U114 (#167): cropping makes a margin narrower, never wider.
TEST(Detection, AMarginWiderThanTheTypesSaysAnotherType) {
    // a print in 10 px a mm: its picture and the margins left, top, right, bottom
    const auto print = [](const char* type, double w, double h, std::array<double, 4> margin) {
        const auto rect = [](double x, double y, double rw, double rh) {
            return Shape::fromQuad(Quad{Vec2{x, y}, {x + rw, y}, {x + rw, y + rh}, {x, y + rh}});
        };
        DetectedItem it;
        it.filmTypeId = type;
        it.confidence = 0.8;
        it.outer = rect(0, 0, 10 * (margin[0] + w + margin[2]), 10 * (margin[1] + h + margin[3]));
        it.inner = rect(10 * margin[0], 10 * margin[1], 10 * w, 10 * h);
        return it;
    };
    const FilmType& polaroid = *findFilmType("polaroid_600");
    const FilmType& square = *findFilmType("instax_square");
    const DetectedItem whole = print("polaroid_600", 79, 79, {4.5, 6, 4.5, 22});
    const auto fit = fk::detail::marginFit(whole, polaroid);
    EXPECT_NEAR(fit.widerMm, 0, 0.01);
    EXPECT_NEAR(fit.narrowerMm, 0, 0.01);
    EXPECT_NEAR(fit.pxPerMm, 10, 0.01);
    // its picture is not square
    EXPECT_EQ(fk::detail::marginFit(print("polaroid_600", 79, 74, {4.5, 6, 4.5, 22}), polaroid).pxPerMm, 0);

    const auto typed = [](DetectedItem it) {
        const auto dpi = fk::detail::typeByMargins(it, {4000, 4000});
        return std::tuple{it.filmTypeId, it.confidence, it.upright, dpi.value_or(0)};
    };
    // an Instax Square with 1 to 2.5 mm cropped off, also upside down: a margin 2.4 mm wider than a
    // Polaroid's
    for (const bool turned : {false, true}) {
        DetectedItem it = print("polaroid_600", 62, 62, {3.5, 6.6, 3.5, 14.1});
        if (turned) it = print("polaroid_600", 62, 62, {3.5, 14.1, 3.5, 6.6});
        const auto [type, confidence, upright, dpi] = typed(it);
        EXPECT_EQ(type, "instax_square");
        EXPECT_EQ(confidence, 0.8);
        EXPECT_EQ(upright, turned ? 2 : 0);
        EXPECT_NEAR(dpi, 254, 0.5);
    }
    // 1.2 mm wider: the other type, but not sure of it
    const auto [type, confidence, upright, dpi] = typed(print("polaroid_600", 62, 62, {3, 5.65, 3, 13}));
    EXPECT_EQ(type, "instax_square");
    EXPECT_EQ(confidence, 0.7);
    // whole and cropped Polaroids stay; so does a print whose margins are too wide for both types
    EXPECT_EQ(std::get<0>(typed(whole)), "polaroid_600");
    EXPECT_EQ(std::get<0>(typed(print("polaroid_600", 79, 79, {3, 3.5, 2, 20}))), "polaroid_600");
    EXPECT_EQ(std::get<0>(typed(print("polaroid_600", 62, 62, {7, 9, 7, 19}))), "polaroid_600");
    EXPECT_GT(fk::detail::marginFit(print("instax_square", 62, 62, {7, 9, 7, 19}), square).widerMm, 1.9);

    // U117: one side cropped. Three margins are a Polaroid's, the fourth is narrower; as an Instax Square all
    // four would be cropped.
    EXPECT_EQ(typed(print("instax_square", 79, 79, {4.5, 6, 4.5, 19})),
              (std::tuple{std::string("polaroid_600"), 0.8, 0, fit.pxPerMm * 25.4}));
    const auto far = typed(print("instax_square", 79, 79, {4.5, 6, 4.5, 17}));
    EXPECT_EQ(std::get<0>(far), "polaroid_600");
    EXPECT_EQ(std::get<1>(far), 0.7);
    // up to 1 mm more beside the picture counts when both sides are alike
    EXPECT_EQ(std::get<0>(typed(print("instax_square", 79, 79, {5.4, 6.3, 5.3, 17}))), "polaroid_600");
    EXPECT_EQ(std::get<0>(typed(print("instax_square", 79, 79, {5.4, 6.3, 4.6, 17}))), "instax_square");
    // U119: a real Polaroid 600's picture is 81 mm high, so the lower margin is narrower too
    EXPECT_EQ(std::get<0>(typed(print("instax_square", 78, 80, {4.8, 1.8, 4.3, 20.7}))), "polaroid_600");
    EXPECT_EQ(std::get<0>(typed(print("instax_square", 78, 80, {4.8, 1.8, 4.3, 19}))), "instax_square");
    // an Instax Square cropped evenly, and one with two sides cropped
    EXPECT_EQ(std::get<0>(typed(print("instax_square", 62, 62, {4, 6, 4, 15.6}))), "instax_square");
    EXPECT_EQ(std::get<0>(typed(print("instax_square", 62, 62, {5, 7, 3, 14}))), "instax_square");
    // how far the picture is from its type's shape
    EXPECT_NEAR(fk::detail::pictureShapeOff(whole), 0, 1e-9);
    EXPECT_NEAR(fk::detail::pictureShapeOff(print("instax_square", 66, 62, {4, 6, 4, 16})), 0.0625, 0.001);
    EXPECT_EQ(fk::detail::pictureShapeOff(print("polaroid_round", 75, 75, {6, 8, 6, 24})), -1);
}

// U113 (#180): the public mosaic scan with 55 mm cut off at the right. Two prints are whole, two are cut by
// the border. One of the whole ones was found at 0.80, and nothing asked for the other.
TEST(Detection, OnePrintInAPartOfTheFileAsksForTheOthers) {
    const DetectionResult res = printsOfSample("mosaic-0001-right55-1000-q90.jpg");
    ASSERT_GE(res.items.size(), 2u);
    for (size_t i = 0; i < 2; ++i) {
        EXPECT_EQ(res.items[i].filmTypeId, "polaroid_600");
        EXPECT_GE(res.items[i].confidence, 0.8);
    }
}

// U113 (#180): the same scan with 115 mm cut off at the bottom, perspective correction on. The search at an
// angle took the ground above the right print, up to the file's border, for a part of its card.
TEST(Detection, TheGroundBesideASurePrintIsNoPartOfItsCard) {
    const DetectionResult flat = printsOfSample("mosaic-0001-bottom115-1000-q90.jpg");
    const DetectionResult res = printsOfSample("mosaic-0001-bottom115-1000-q90.jpg", true);
    ASSERT_EQ(flat.items.size(), 2u);
    ASSERT_EQ(res.items.size(), 2u);
    const DetectedItem& right = res.items[1];
    EXPECT_GE(right.confidence, 0.8);
    EXPECT_NEAR(boundsOf(right.outer).y0, boundsOf(flat.items[1].outer).y0,
                5.0); // 1 mm; it was 4 to 8 mm off

    const auto item = [](double x, double y, double w, double h, double confidence = 1.0,
                         std::vector<std::string> reasons = {}) {
        DetectedItem it;
        it.filmTypeId = "polaroid_600";
        it.confidence = confidence;
        it.outer = Shape::fromQuad(Quad{{Vec2{x, y}, Vec2{x + w, y}, Vec2{x + w, y + h}, Vec2{x, y + h}}});
        it.reasons = std::move(reasons);
        return it;
    };
    const auto left = [](DetectedItem atAnAngle, const DetectedItem& print) {
        std::vector<DetectedItem> items{std::move(atAnAngle)};
        fk::detail::dropCardsLargerThanTheFlatPrint(items, {print}, {2000, 3000});
        return items.size();
    };
    EXPECT_EQ(left(item(100, 0, 880, 1130), item(100, 60, 880, 1070)), 0u);
    // not at the border; much larger; smaller; the print is unsure, has a mark or is at the border itself
    EXPECT_EQ(left(item(100, 40, 880, 1130), item(100, 100, 880, 1070)), 1u);
    EXPECT_EQ(left(item(100, 0, 880, 1400), item(100, 330, 880, 1070)), 1u);
    EXPECT_EQ(left(item(100, 0, 880, 1000), item(100, 60, 880, 1070)), 1u);
    EXPECT_EQ(left(item(100, 0, 880, 1130), item(100, 60, 880, 1070, 0.75)), 1u);
    EXPECT_EQ(left(item(100, 0, 880, 1130), item(100, 60, 880, 1070, 0.8, {"touches_scan_edge"})), 1u);
    EXPECT_EQ(left(item(100, 0, 880, 1080), item(100, 2, 880, 1070)), 1u);
}

// U123 (#167): a made-up Polaroid 600 with 4 mm cropped off its top, 2 mm of paper left there. Its sky is
// darker than the paper at the edge only; 3 mm further down it has the paper's colour. The edge was not
// found, and the picture's upper side was placed 26 px too low.
TEST(Detection, APaleSkyEndsWhereThePaperBegins) {
    const DetectionResult res = printsOfSample("synthetic-polaroid-600-sky-top4-1000.jpg");
    ASSERT_EQ(res.items.size(), 1u);
    const DetectedItem& it = res.items[0];
    EXPECT_EQ(it.filmTypeId, "polaroid_600");
    ASSERT_EQ(it.inner.kind, ShapeKind::quad);
    EXPECT_NEAR(it.inner.quad.p[0].y, 19.4, 2.5);
    EXPECT_NEAR(it.inner.quad.p[1].y, 19.4, 2.5);
    EXPECT_NEAR(it.inner.quad.p[2].y, 785.8, 2.5);
}

// U121 (#180): a friend's scan, a print 12 mm inside the file, whose own shape is nearly a card's. The flat
// search took the file for the card and the print for its picture, at 0.22; that must not keep out the print.
TEST(Detection, TheWholeFileAsACardDoesNotMakeAPrintItsPicture) {
    const auto rect = [](double l, double t, double r, double b) {
        return Shape::fromQuad(Quad{Vec2{l, t}, {r, t}, {r, b}, {l, b}});
    };
    const SizeI file{2385, 2886};
    DetectedItem print, whole;
    print.filmTypeId = "polaroid_600";
    print.confidence = 0.8;
    print.outer = rect(258, 309, 2127, 2577);
    print.inner = rect(374, 424, 2008, 2102);
    whole.filmTypeId = "instax_square";
    whole.confidence = 0.22;
    whole.reasons = {"touches_scan_edge", "refine_residual"};
    whole.outer = rect(-2.5, -2.5, 2387.5, 2888.5);
    whole.inner = rect(258, 309, 2126, 2577);
    EXPECT_FALSE(fk::detail::isThePictureOf(print, whole, file));
    // each of these says that it is the picture after all
    DetectedItem other = whole;
    other.confidence = 0.6;
    EXPECT_TRUE(fk::detail::isThePictureOf(print, other, file)) << "a surer card";
    other = whole;
    other.reasons.emplace_back("print_fills_scan");
    EXPECT_TRUE(fk::detail::isThePictureOf(print, other, file)) << "a file known to be one card";
    EXPECT_TRUE(fk::detail::isThePictureOf(print, whole, {2700, 3200})) << "a card inside the file";
    other = print;
    other.confidence = 0.6;
    EXPECT_TRUE(fk::detail::isThePictureOf(other, whole, file)) << "an unsure print";
    other = print;
    other.reasons = {"inner_prior_fallback"};
    EXPECT_TRUE(fk::detail::isThePictureOf(other, whole, file)) << "no picture found in it";
}

// U111 (#167): copies without a resolution of made-up scans, reduced and saved at JPEG quality 75 as
// messengers do. The ground is black and calm, and with the lowest weak limit the JPEG's marks around the
// cards counted as pale frames.
TEST(Detection, SmallJpegCopiesAreReadAgainWithAHigherWeakLimit) {
    struct Print {
        const char* type;
        Vec2 corners[4];
    };
    struct Case {
        const char* name;
        std::vector<Print> prints;
    };
    const Case cases[] = {
        // was a Polaroid 600 at 0.55, its box 7 % too small
        {"synthetic-polaroid-round-blue-1080-notag.jpg",
         {{"polaroid_round", {{241, 336}, {560, 310}, {590, 698}, {271, 723}}}}},
        // the third was a Polaroid 600 at 0.55
        {"synthetic-instax-wide-three-1440-notag.jpg",
         {{"instax_wide", {{152, 28}, {675, 48}, {659, 465}, {136, 445}}},
          {"instax_wide", {{277, 494}, {799, 538}, {764, 953}, {242, 909}}},
          {"instax_wide", {{363, 1001}, {887, 984}, {900, 1401}, {377, 1418}}}}},
        // no print at all was found; the other three are found now, but are not sure
        {"synthetic-gold-four-1080-notag.jpg",
         {{"instax_wide", {{359, 62}, {752, 47}, {764, 360}, {371, 375}}}}},
    };
    for (const Case& c : cases) {
        SCOPED_TRACE(c.name);
        const DetectionResult res = printsOfSample(c.name);
        for (const Print& want : c.prints) {
            const auto found = std::find_if(res.items.begin(), res.items.end(), [&](const DetectedItem& it) {
                return norm(centroid(it.outer) -
                            centroid(Shape::fromQuad(Quad{want.corners[0], want.corners[1], want.corners[2],
                                                          want.corners[3]}))) < 6;
            });
            ASSERT_NE(found, res.items.end());
            EXPECT_EQ(found->filmTypeId, want.type);
            EXPECT_GE(found->confidence, 0.8);
            for (size_t k = 0; k < 4; ++k)
                EXPECT_LT(norm(found->outer.quad.p[k] - want.corners[k]), 8);
        }
    }
}

// U111: a print that touches another and shows only as an unsure half stays in the result: the readings with
// the higher limits are surer of the other four, but do not show it.
TEST(Detection, AReadingAgainThatLosesAPrintIsNotTaken) {
    const DetectionResult res = printsOfSample("synthetic-instax-five-2000-notag.jpg");
    ASSERT_EQ(res.items.size(), 5u);
    for (const Vec2 centre : {Vec2{368, 464}, {984, 450}, {474, 1286}, {1189, 1494}, {478, 1711}})
        EXPECT_TRUE(std::any_of(res.items.begin(), res.items.end(),
                                [&](const DetectedItem& it) {
                                    return norm(centroid(it.outer) - centre) < 30 && !it.filmTypeId.empty();
                                }))
            << centre.x << ", " << centre.y;
}

TEST(Detection, WhatAReadingAgainMustShowToBeTaken) {
    using fk::detail::showsMoreAndLosesNothing;
    const auto item = [](double x, double w, double confidence, std::vector<std::string> reasons = {},
                         const char* type = "instax_mini") {
        DetectedItem it;
        it.outer = Shape::fromQuad(Quad{Vec2{x, 0}, {x + w, 0}, {x + w, 160}, {x, 160}});
        it.filmTypeId = type;
        it.confidence = confidence;
        it.reasons = std::move(reasons);
        return it;
    };
    const auto result = [](std::vector<DetectedItem> items) {
        DetectionResult r;
        r.items = std::move(items);
        return r;
    };
    const DetectionResult one = result({item(0, 100, 0.55)});
    using fk::detail::showsTheSame;
    EXPECT_TRUE(showsTheSame(one, result({item(0.5, 100, 0.56)})));
    EXPECT_FALSE(showsTheSame(one, result({item(0, 100, 0.6)})));
    EXPECT_FALSE(showsTheSame(one, result({item(4, 100, 0.55)})));
    EXPECT_FALSE(showsTheSame(one, result({item(-3, 106, 0.55)})));
    EXPECT_FALSE(showsTheSame(one, result({item(0, 100, 0.55, {}, "instax_wide")})));
    EXPECT_FALSE(showsTheSame(one, result({item(0, 100, 0.55), item(200, 100, 0.3)})));
    EXPECT_TRUE(showsMoreAndLosesNothing(result({item(5, 100, 0.8)}), one));
    EXPECT_FALSE(showsMoreAndLosesNothing(result({item(5, 100, 0.7)}), one)); // not clearly more
    EXPECT_FALSE(showsMoreAndLosesNothing(one, one));
    EXPECT_TRUE(showsMoreAndLosesNothing(one, result({})));
    // surer, but one print is gone; a thing whose frame is not seen may go
    const DetectionResult two = result({item(0, 100, 0.5), item(200, 100, 0.24)});
    EXPECT_FALSE(showsMoreAndLosesNothing(result({item(0, 100, 1.0)}), two));
    EXPECT_TRUE(showsMoreAndLosesNothing(result({item(0, 100, 0.8), item(200, 100, 0.24)}), two));
    EXPECT_TRUE(
        showsMoreAndLosesNothing(result({item(0, 100, 1.0)}),
                                 result({item(0, 100, 0.5), item(200, 100, 0.06, {"frame_not_visible"})})));
    // two halves found again as one print, and one print found again as two
    EXPECT_TRUE(showsMoreAndLosesNothing(result({item(0, 210, 1.0)}),
                                         result({item(0, 100, 0.3), item(110, 100, 0.3)})));
    EXPECT_TRUE(showsMoreAndLosesNothing(result({item(0, 100, 0.8), item(110, 100, 0.8)}),
                                         result({item(0, 210, 0.55)})));
    // one print that fills the file gives way to several, and to more than its own confidence
    const DetectionResult whole = result({item(0, 400, 0.7, {"print_fills_scan"})});
    EXPECT_FALSE(showsMoreAndLosesNothing(result({item(100, 100, 1.0)}), whole));
    EXPECT_FALSE(showsMoreAndLosesNothing(result({item(0, 100, 0.4), item(200, 100, 0.4)}), whole));
    EXPECT_TRUE(showsMoreAndLosesNothing(result({item(0, 100, 0.8), item(200, 100, 0.8)}), whole));
}

// U109 (#188): a made-up photo of 50 cards on wood (their pictures are coarse colour fields), tagged far too
// low: more things than a scan can hold prints. The narrow ground was read three times more, for nothing:
// four to five times the time.
TEST(Detection, MoreThingsThanPrintsDoNotAskForTheNarrowGround) {
    CancelToken cancel;
    auto src = openScan(std::filesystem::path(FK_REAL_DIR) / "table-50-cards-tag36.jpg");
    ASSERT_TRUE(src.ok());
    auto proxy = buildProxy(**src, 3000, cancel, {});
    ASSERT_TRUE(proxy.ok());
    DetectParams params;
    params.expectedCount = 0;
    const detail::GroundWork before = detail::groundWork();
    auto res = detectPrints(**src, *proxy, params, cancel, {});
    ASSERT_TRUE(res.ok());
    EXPECT_NE(std::find(res->warnings.begin(), res->warnings.end(), "too_many_candidates"),
              res->warnings.end());
    EXPECT_LE(detail::groundWork().stages - before.stages, 3u); // (one of them at any angle, U126)
}

// U101 (#180, the Mac's cut of the scan of `mosaic-0001-*`: 40 mm off the left, 1000 px). At 132 dpi its two
// whole Polaroid 600 are Instax Squares and the print cut to 66 mm is an Instax Mini. The prints' pictures
// show the Polaroid's layout together, but that was asked only when all prints had one type, and the cut
// one, its picture placed, had another: Instax Square at 1.00 and 0.80.
// (U104: the file without its tag. With its true tag of 103 dpi the search no longer takes the guess at 132
// dpi: `ATellingTagKeepsTheGuessNearIt`.)
TEST(Detection, ACutPrintDoesNotKeepTheOthersFromShowingTheirTypeTogether) {
    // that file: since U106 the guess at its own resolution is taken, and the cut prints are things without a
    // type there
    const DetectionResult res = printsOfSample("mosaic-0001-left40-1000-notag.jpg");
    EXPECT_NEAR(res.dpiUsed, 105.9, 0.03 * 105.9);
    int whole = 0;
    for (const DetectedItem& it : res.items) {
        if (it.filmTypeId.empty()) {
            EXPECT_LT(it.confidence, 0.5);
            continue;
        }
        EXPECT_EQ(it.filmTypeId, "polaroid_600");
        if (it.confidence >= 0.8) ++whole;
    }
    EXPECT_EQ(whole, 2);
    // the rule itself, with the reading of that file before U106: two whole Polaroid 600 at 106 dpi, taken
    // for Instax Squares at 132 dpi, and what is left of a third, 66 mm wide, taken for an Instax Mini
    const auto card = [](const char* shownAs, double x, double y, double w) {
        const FilmType& t = *findFilmType("polaroid_600");
        const double k = 106 / 25.4;
        const auto box = [&](double x0, double y0, double x1, double y1) {
            return Shape::fromQuad(Quad{{Vec2{x + x0 * k, y + y0 * k}, Vec2{x + x1 * k, y + y0 * k},
                                         Vec2{x + x1 * k, y + y1 * k}, Vec2{x + x0 * k, y + y1 * k}}});
        };
        DetectedItem it;
        it.filmTypeId = shownAs;
        it.confidence = 0.8;
        it.outer = box(0, 0, w, t.heightMm);
        it.inner = box(t.imageLeftMm, t.imageTopMm, std::min(w, t.imageLeftMm + t.imageWidthMm),
                       t.imageTopMm + t.imageHeightMm);
        return it;
    };
    const double width = findFilmType("polaroid_600")->widthMm;
    DetectionResult made;
    made.dpiUsed = 132;
    made.warnings = {"dpi_measured: 132"};
    made.items = {card("instax_mini", 0, 20, 54), card("instax_square", 300, 20, width),
                  card("instax_square", 300, 510, width)};
    made.items[0].reasons = {"touches_scan_edge", "inner_prior_fallback"};
    ImageInfo info;
    info.width = 700;
    info.height = 1000;
    DetectionResult found = made;
    found.items[0].reasons = {"touches_scan_edge"}; // with its picture found it does have a say
    fk::detail::typesTogether(found, info);
    EXPECT_EQ(found.items[1].filmTypeId, "instax_square");
    fk::detail::typesTogether(made, info);
    EXPECT_NEAR(made.dpiUsed, 106, 2);
    EXPECT_EQ(made.items[1].filmTypeId, "polaroid_600");
    EXPECT_EQ(made.items[2].filmTypeId, "polaroid_600");
    EXPECT_GE(made.items[1].confidence, 0.8);
    EXPECT_EQ(made.items[0].filmTypeId, "polaroid_600");
    EXPECT_LE(made.items[0].confidence, 0.7);
    // a print whose picture sits halfway between the two layouts has the other's type too, and is not sure
    const FilmType &p = *findFilmType("polaroid_600"), &q = *findFilmType("instax_square");
    const double k = 0.5 * 106 / 25.4, z = p.widthMm / q.widthMm; // the square as large as the card it is not
    const double x0 = 300 + k * (p.imageLeftMm + z * q.imageLeftMm),
                 y0 = 510 + k * (p.imageTopMm + z * q.imageTopMm),
                 x1 = x0 + k * (p.imageWidthMm + z * q.imageWidthMm),
                 y1 = y0 + k * (p.imageHeightMm + z * q.imageHeightMm);
    DetectionResult two;
    two.dpiUsed = 132;
    two.warnings = {"dpi_measured: 132"};
    two.items = {card("instax_square", 300, 20, width), card("instax_square", 300, 510, width)};
    two.items[1].inner = Shape::fromQuad(Quad{{Vec2{x0, y0}, Vec2{x1, y0}, Vec2{x1, y1}, Vec2{x0, y1}}});
    fk::detail::typesTogether(two, info);
    EXPECT_EQ(two.items[0].filmTypeId, "polaroid_600");
    EXPECT_GE(two.items[0].confidence, 0.8);
    EXPECT_EQ(two.items[1].filmTypeId, "polaroid_600");
    EXPECT_LE(two.items[1].confidence, 0.7);
}

// U106 (#180): small cuts of the same scan, 0.2 mm a pixel. The print at the border has its picture's edge a
// fifth of a pixel beyond the 3 mm in which a margin is looked for. Without a tag, 65 mm off the left: "no
// picture" at 106 dpi, which is right, and two sure Instax Squares at 132 dpi. 35 mm off the top, tagged with
// about its true resolution: the right one is taken, and the print at the border was at 0.70 with its type in
// doubt. An edge on the next pixel counts now.
TEST(Detection, APicturesEdgeOnePixelBeyondTheMarginsWindowCounts) {
    for (const auto& [name, dpi] : {std::pair{"mosaic-0001-left65-1000-notag.jpg", 105.9},
                                    std::pair{"mosaic-0001-top35-1000-tag120.jpg", 122.0}}) {
        const DetectionResult res = printsOfSample(name);
        EXPECT_NEAR(res.dpiUsed, dpi, 0.03 * dpi) << name;
        ASSERT_EQ(res.items.size(), 2u) << name;
        for (const DetectedItem& it : res.items) {
            EXPECT_EQ(it.filmTypeId, "polaroid_600") << name;
            EXPECT_GE(it.confidence, 0.8) << name;
        }
    }
}

// U106: that pixel counts only where the resolution is a guess and more than one thing is judged by it.
TEST(Detection, TheNextPixelCountsOnlyWhereTheResolutionIsAGuess) {
    ImageInfo info;
    info.width = 1600;
    info.height = 2300;
    EXPECT_TRUE(fk::detail::scaleIsGuessed(info, 2)); // no tag
    EXPECT_FALSE(fk::detail::scaleIsGuessed(info, 1));
    info.dpiX = 72;
    EXPECT_TRUE(fk::detail::scaleIsGuessed(info, 4));
    info.dpiX = 200; // a scanner's tag
    EXPECT_FALSE(fk::detail::scaleIsGuessed(info, 4));
}

// U101 (#180, the Mac's bottom cut of the same scan: 40 mm off, here at 5600 px): what is left of the lower
// left Polaroid 600 is 88 x 72 mm, an Instax Square's size, and with its picture placed by that type it was
// an Instax Square at 0.80. Nothing but the cut outline speaks for a type there.
TEST(Detection, ACutPrintWithoutAPictureIsNotSureOfItsType) {
    const DetectionResult res = printsOfSample("mosaic-0001-bottom40-5600-q55.jpg");
    const auto has = [](const DetectedItem& it, const char* why) {
        return std::find(it.reasons.begin(), it.reasons.end(), why) != it.reasons.end();
    };
    int whole = 0, cut = 0;
    for (const DetectedItem& it : res.items) {
        if (it.filmTypeId.empty()) continue;
        if (has(it, "touches_scan_edge") && has(it, "inner_prior_fallback")) {
            ++cut;
            EXPECT_LE(it.confidence, 0.7);
            EXPECT_TRUE(has(it, "film_type_uncertain"));
        } else if (it.filmTypeId == "polaroid_600" && it.confidence >= 0.8) {
            ++whole;
        }
    }
    EXPECT_EQ(whole, 2);
    EXPECT_EQ(cut, 1);
}

// U102 (#180, the same scan with 45 and 40 mm cut off at the left, at 1000 px, 105 dpi): the upper right
// print lies whole, 3 to 6 mm from the scan's right border. A profile across its right side reaches 5 mm out
// and 7 mm in at this size: the border cut some of them off, their inner end lay in the picture, and with
// that for paper they read "paper up to the border". More than a quarter of the side's profiles did, so the
// side went to the border: 5 mm out, the picture no longer in the middle, 0.55. The pass saw the side
// inside the scan, and the other profiles measured it where the pass saw it, so the paper ends there.
TEST(Detection, AProfileCutOffByTheBorderDoesNotMoveASideThatThePassSawInsideTheScan) {
    const auto has = [](const DetectedItem& it, const char* why) {
        return std::find(it.reasons.begin(), it.reasons.end(), why) != it.reasons.end();
    };
    const std::array<std::pair<const char*, double>, 2> scans{
        std::pair{"mosaic-0001-left45-1000-q90.jpg", 643.0},
        std::pair{"mosaic-0001-left40-1000-q90.jpg", 664.0}};
    for (const auto& [name, width] : scans) {
        const DetectionResult res = printsOfSample(name);
        const double pxPerMm = res.dpiUsed / 25.4;
        EXPECT_NEAR(res.dpiUsed, 105.5, 3.0) << name;
        int found = 0;
        for (const DetectedItem& it : res.items) {
            const Vec2 c = centroid(it.outer);
            if (it.filmTypeId != "polaroid_600" || c.y > 400 || c.x < width / 2)
                continue; // the upper right one
            ++found;
            EXPECT_GE(it.confidence, 0.8) << name;
            EXPECT_FALSE(has(it, "inner_asymmetric")) << name;
            const auto& q = it.outer.quad.p;
            EXPECT_LT(std::max(q[1].x, q[2].x), width - 2.0 * pxPerMm) << name;
            EXPECT_NEAR(0.5 * (norm(q[1] - q[0]) + norm(q[2] - q[3])) / pxPerMm, 88.0, 2.5) << name;
        }
        EXPECT_EQ(found, 1) << name;
    }
    // A side that the border does cut keeps it: the top of the second print, 3 mm of which are cut off. The
    // pass saw that side at the border. (A print that fills the scan:
    // Detection.SnapKeepsThePrintThatFillsTheScan.)
    const DetectionResult cut = printsOfSample("mosaic-0001-top10-1000-q90.jpg");
    ASSERT_EQ(cut.items.size(), 4u);
    int atTheBorder = 0;
    for (const DetectedItem& it : cut.items) {
        const Vec2 c = centroid(it.outer);
        if (c.y > 400 || c.x < 440) continue; // the upper right one
        ++atTheBorder;
        EXPECT_TRUE(has(it, "touches_scan_edge"));
        EXPECT_LT(std::min(it.outer.quad.p[0].y, it.outer.quad.p[1].y), 2.0);
    }
    EXPECT_EQ(atTheBorder, 1);
}

// U101: the two halves of a print split by guess counted 0.3 each for the reading that split it, so the
// narrow ground's reading with the print whole and sure gained 0.4 and was not taken (fixture prints, seed
// 14, on a dark wood ground, JPEG, 150 dpi: an Instax Wide as two Instax Mini).
TEST(Detection, TheHalvesOfASplitPrintAreNoEvidenceForTheirReading) {
    const DetectionResult res = printsOfSample("synthetic-wood-ground-wide-150dpi.jpg");
    std::vector<std::string> types;
    for (const DetectedItem& it : res.items) {
        types.push_back(it.filmTypeId);
        EXPECT_GE(it.confidence, 0.8);
        EXPECT_TRUE(std::find(it.reasons.begin(), it.reasons.end(), "touching_split") == it.reasons.end());
    }
    std::sort(types.begin(), types.end());
    EXPECT_EQ(types,
              (std::vector<std::string>{"instax_wide", "instax_wide", "polaroid_600", "polaroid_600"}));
}

// U101: what the halves of a split print count when two readings of a scan are compared. They count unless
// the other reading shows one print of a film type over two of them. (A table photo cut through a print,
// which may not be in the repository: one half found again as an Instax Mini at 0.58 was taken for it.)
TEST(Detection, HalvesOfASplitPrintCountUnlessTheOtherReadingShowsThePrintWhole) {
    const auto item = [](double x0, double y0, double x1, double y1, const char* type, double confidence,
                         std::vector<std::string> reasons = {}) {
        DetectedItem it;
        it.outer = Shape::fromQuad(Quad{{Vec2{x0, y0}, Vec2{x1, y0}, Vec2{x1, y1}, Vec2{x0, y1}}});
        it.filmTypeId = type;
        it.confidence = confidence;
        it.reasons = std::move(reasons);
        return it;
    };
    DetectionResult splitting; // a print apart, and an Instax Wide as two halves
    splitting.items = {item(0, 0, 100, 120, "polaroid_600", 1.0),
                       item(200, 0, 300, 160, "instax_mini", 0.3, {"touching_split"}),
                       item(300, 0, 400, 160, "instax_mini", 0.3, {"touching_split"})};
    const DetectedItem apart = splitting.items[0];
    const auto against = [&](DetectedItem other) {
        DetectionResult r;
        r.items = {apart, std::move(other)};
        return fk::detail::evidenceAgainst(splitting, r);
    };
    // one print over both halves: they do not count
    EXPECT_NEAR(against(item(200, 0, 400, 160, "instax_wide", 1.0)), 1.0, 1e-9);
    // one print over both halves and over the print apart: only the halves do not count
    EXPECT_NEAR(against(item(0, 0, 400, 160, "instax_wide", 1.0)), 1.0, 1e-9);
    // over one half only (that half found again as a print by itself): both count
    EXPECT_NEAR(against(item(195, 0, 305, 160, "instax_mini", 0.6)), 1.6, 1e-9);
    // a print somewhere else: both count
    EXPECT_NEAR(against(item(500, 0, 700, 160, "instax_wide", 1.0)), 1.6, 1e-9);
    // over both, but a half of a split itself, a thing of no type, a thing whose frame is not seen, or
    // the whole file: both count
    EXPECT_NEAR(against(item(200, 0, 400, 160, "instax_wide", 0.3, {"touching_split"})), 1.6, 1e-9);
    EXPECT_NEAR(against(item(200, 0, 400, 160, "", 0.4)), 1.6, 1e-9);
    EXPECT_NEAR(against(item(200, 0, 400, 160, "instax_wide", 0.2, {"frame_not_visible"})), 1.6, 1e-9);
    EXPECT_NEAR(against(item(0, 0, 400, 160, "instax_wide", 0.6, {"print_fills_scan"})), 1.6, 1e-9);
    // the reading with the print whole loses nothing to the one that split it
    DetectionResult whole;
    whole.items = {apart, item(200, 0, 400, 160, "instax_wide", 1.0)};
    EXPECT_NEAR(fk::detail::evidenceAgainst(whole, splitting), 2.0, 1e-9);
    // a piece that never counted (its frame is not seen) is not taken off and is no second half: the other
    // one stays
    DetectionResult unseen = splitting;
    unseen.items[1].reasons.emplace_back("frame_not_visible");
    EXPECT_NEAR(fk::detail::evidenceAgainst(unseen, whole), 1.3, 1e-9);
    // three halves under one print
    DetectionResult three = splitting;
    three.items.push_back(item(250, 160, 350, 200, "instax_mini", 0.2, {"touching_split"}));
    DetectionResult tall;
    tall.items = {apart, item(200, 0, 400, 300, "polaroid_600", 0.8)};
    EXPECT_NEAR(fk::detail::evidenceAgainst(three, tall), 1.0, 1e-9);
}

// U100: a scan that leaves things out or has an unsure print is read several times: with the ground read
// narrowly at three weak limits (#180), with the low strong limit (#181), at any angle, at the outlines'
// scale. Each reading made the Lab image and the ground's models again. They are made once a proxy, the
// readings at the outlines' scale share one stage A, and the result is the one of making each again.
TEST(Detection, TheReadingsOfAScanShareItsLabImageAndGround) {
    struct Reset {
        ~Reset() {
            fk::detail::setGroundReuse(true);
            fk::detail::setDetectThreads(0);
        }
    } reset;
    CancelToken cancel;
    int fewerLabs = 0, fewerModels = 0, fewerStages = 0;
    // cut scans (reserve readings, the outlines' scale: one with the narrow ground chosen); pale frames on a
    // white ground that is the narrow fit's whole ground; a small file (the smoothed proxy, any angle);
    // coarse JPEG colours (the wide reading); a phone photo and a table photo with the option on; one print
    // that fills its file; a striped ground (the reserve for a print split by guess); a print whose picture
    // was not found
    const std::array<std::pair<const char*, bool>, 11> scans{
        std::pair{"mosaic-0001-bottom5-1000-q90.jpg", false},
        std::pair{"mosaic-0001-left95-1000-q90.jpg", false},
        std::pair{"mosaic-0001-3200-q50.jpg", false},
        std::pair{"mosaic-0001-right-1000-q88.jpg", false},
        std::pair{"synthetic-polaroid-600-white-320.jpg", false},
        std::pair{"mosaic-0001-1800-q30.jpg", false},
        std::pair{"phone-wood-3p-b-2k.jpg", true},
        std::pair{"photo-3-polaroid-600-1600.jpg", true},
        std::pair{"polaroid_13-2k.jpg", false},
        std::pair{"synthetic-striped-ground-wide-150dpi.jpg", false},
        std::pair{"synthetic-150dpi-q85.jpg", false}};
    for (const auto& [name, perspective] : scans) {
        auto src = openScan(std::filesystem::path(FK_REAL_DIR) / name);
        ASSERT_TRUE(src.ok()) << name;
        auto proxy = buildProxy(**src, 3000, cancel, {});
        ASSERT_TRUE(proxy.ok()) << name;
        DetectParams params;
        params.expectedCount = 0;
        params.perspective = perspective;
        const auto run = [&](bool reuse, int threads, detail::GroundWork& work) {
            fk::detail::setGroundReuse(reuse);
            fk::detail::setDetectThreads(threads);
            const detail::GroundWork before = detail::groundWork();
            auto r = detectPrints(**src, *proxy, params, cancel, {});
            const detail::GroundWork after = detail::groundWork();
            work = {after.labs - before.labs, after.models - before.models, after.stages - before.stages};
            return r;
        };
        detail::GroundWork a{}, b{};
        const auto each = run(false, 1, a);
        const auto shared = run(true, 3, b);
        ASSERT_TRUE(each.ok()) << name;
        ASSERT_TRUE(shared.ok()) << name;
        EXPECT_EQ(each->warnings, shared->warnings) << name;
        EXPECT_EQ(each->dpiUsed, shared->dpiUsed) << name;
        EXPECT_EQ(each->proxyScale, shared->proxyScale) << name;
        ASSERT_EQ(each->items.size(), shared->items.size()) << name;
        for (size_t i = 0; i < each->items.size(); ++i) {
            const DetectedItem &x = each->items[i], &y = shared->items[i];
            EXPECT_TRUE(x.outer == y.outer) << name;
            EXPECT_TRUE(x.inner == y.inner) << name;
            EXPECT_EQ(x.cornerRadiusPx, y.cornerRadiusPx) << name;
            EXPECT_EQ(x.filmTypeId, y.filmTypeId) << name;
            EXPECT_EQ(x.upright, y.upright) << name;
            EXPECT_EQ(x.confidence, y.confidence) << name;
            EXPECT_EQ(x.outerConfidence, y.outerConfidence) << name;
            EXPECT_EQ(x.innerConfidence, y.innerConfidence) << name;
            EXPECT_EQ(x.reasons, y.reasons) << name;
            EXPECT_EQ(x.refineOffsetPx, y.refineOffsetPx) << name;
            EXPECT_EQ(x.contrast, y.contrast) << name;
        }
        // made again for every stage A without the sharing; with it once a proxy: the file's, the smoothed
        // one, and the file's again when the smoothed reading is not taken
        EXPECT_GE(a.labs, a.stages) << name;
        EXPECT_LE(b.labs, 3u) << name;
        EXPECT_LE(b.models, 6u) << name;
        EXPECT_LE(b.stages, a.stages) << name;
        fewerLabs += b.labs < a.labs ? 1 : 0;
        fewerModels += b.models < a.models ? 1 : 0;
        fewerStages += b.stages < a.stages ? 1 : 0;
    }
    EXPECT_GE(fewerLabs, 6);
    EXPECT_GE(fewerModels, 6);
    EXPECT_GE(fewerStages, 1);
}

TEST(Detection, ScaledOutputWithNominalDpiTag) {
    // The scanner software scaled the output to 103 % but tagged the nominal resolution.
    TempDir dir;
    Scene s = twoMinis();
    s.dpi = 309;
    for (Card& c : s.cards) {
        c.cx *= 309.0 / 300.0;
        c.cy *= 309.0 / 300.0;
    }
    const auto p = writeScene(dir, s, "scaled.tif", 300);
    const auto d = detect(p, 2);
    ASSERT_EQ(d.res.items.size(), 2u);
    bool rescaled = false;
    for (const auto& w : d.res.warnings)
        rescaled = rescaled || w.rfind("dpi_rescaled", 0) == 0;
    EXPECT_TRUE(rescaled);
    EXPECT_NEAR(d.res.dpiUsed, 309, 4);
    for (const Card& c : s.cards) {
        const DetectedItem* it = nearest(d.res, c);
        EXPECT_GE(worstContainment(s, c, it->outer), -0.5);
        EXPECT_EQ(it->filmTypeId, "instax_mini");
        EXPECT_LE(maxInnerCornerError(s, c, it->inner), 3.0);
    }
}

// #95 (Windows test, 2026-12-18): JPEGs from phones, WeChat and many exports are tagged 72 or 96 dpi (or not
// at all). The same pixels must give the same boxes whatever the tag: an implausible tag is not trusted and
// the resolution is measured from the prints.
TEST(Detection, UntrustedDpiTagGivesTheSameBoxes) {
    TempDir dir;
    const Scene s = twoMinis();
    for (const double tag : {72.0, -1.0}) {
        const auto p = writeScene(dir, s, "tag" + std::to_string(static_cast<int>(tag)) + ".tif", tag);
        const auto d = detect(p, 2);
        ASSERT_EQ(d.res.items.size(), 2u) << "tag " << tag;
        EXPECT_NEAR(d.res.dpiUsed, s.dpi, s.dpi * 0.02) << "tag " << tag;
        bool said = false;
        for (const auto& w : d.res.warnings)
            said = said || w.rfind("dpi_untrusted", 0) == 0 || w.rfind("dpi_measured", 0) == 0;
        EXPECT_TRUE(said) << "tag " << tag;
        for (const Card& c : s.cards) {
            const DetectedItem* it = nearest(d.res, c);
            ASSERT_NE(it, nullptr);
            EXPECT_GE(worstContainment(s, c, it->outer), -0.5) << "tag " << tag;
            EXPECT_LE(maxCornerError(s, c, it->outer), 4.0) << "tag " << tag;
            EXPECT_EQ(it->filmTypeId, "instax_mini") << "tag " << tag;
        }
    }
}

TEST(Detection, BuiltinFilmTypesAreConsistent) {
    const auto& types = builtinFilmTypes();
    ASSERT_GE(types.size(), 5u);
    for (const auto& t : types) {
        EXPECT_GT(t.widthMm, t.imageWidthMm) << t.id;
        EXPECT_GT(t.heightMm, t.imageHeightMm) << t.id;
        EXPECT_LE(t.imageLeftMm + t.imageWidthMm, t.widthMm) << t.id;
        EXPECT_LE(t.imageTopMm + t.imageHeightMm, t.heightMm) << t.id;
    }
}

// ---------------------------------------------------------------- UX-01: automatic count (U011)

namespace {
bool hasWarning(const DetectionResult& r, const std::string& prefix) {
    return std::any_of(r.warnings.begin(), r.warnings.end(),
                       [&](const std::string& w) { return w.rfind(prefix, 0) == 0; });
}
} // namespace

TEST(Detection, AutomaticCountHasNoCountWarning) {
    TempDir dir;
    const auto p = writeScene(dir, twoMinis(), "two.tif");
    const auto d = detect(p, 0);
    ASSERT_EQ(d.res.items.size(), 2u);
    EXPECT_FALSE(hasWarning(d.res, "count_mismatch"));
    EXPECT_FALSE(hasWarning(d.res, "possible_missed")) << "every object on the scan is a found print";
    EXPECT_FALSE(hasWarning(d.res, "no_prints_found"));
    for (const auto& it : d.res.items)
        EXPECT_EQ(std::find(it.reasons.begin(), it.reasons.end(), "count_mismatch"), it.reasons.end());
}

TEST(Detection, BlankScanReportsNoPrints) {
    TempDir dir;
    const auto p = writeScene(dir, Scene{}, "blank.tif");
    const auto automatic = detect(p, 0);
    EXPECT_TRUE(automatic.res.items.empty()) << "no print is made up";
    EXPECT_TRUE(hasWarning(automatic.res, "no_prints_found"));
    EXPECT_FALSE(hasWarning(automatic.res, "count_mismatch"));
    EXPECT_FALSE(hasWarning(automatic.res, "possible_missed"));
    const auto manual = detect(p, 4);
    EXPECT_TRUE(manual.res.items.empty()) << "a manual count never creates outlines";
    EXPECT_TRUE(hasWarning(manual.res, "count_mismatch"));
}

// #96 (Windows test, 2026-12-18): a phone picture with no print in it (72 dpi, objects on a textured
// table) must not get made-up prints; the scan then shows "no prints found".
TEST(Detection, PhonePhotoWithoutPrintsGetsNoPrints) {
    TempDir dir;
    const int W = 1600, H = 1200;
    auto made = ImageBuffer::create(W, H, 3, 8);
    ASSERT_TRUE(made.ok());
    ImageBuffer img = std::move(*made);
    uint32_t seed = 12345;
    auto rnd = [&] {
        seed = seed * 1664525u + 1013904223u;
        return (seed >> 8) / 16777216.0;
    };
    struct Blob {
        double cx, cy, rx, ry;
        uint8_t c[3];
        bool ellipse;
    };
    std::vector<Blob> blobs;
    for (int i = 0; i < 9; ++i) {
        Blob b{rnd() * W, rnd() * H, 60 + rnd() * 260, 50 + rnd() * 220, {}, i % 2 == 0};
        for (int k = 0; k < 3; ++k)
            b.c[k] = static_cast<uint8_t>(30 + rnd() * 200);
        blobs.push_back(b);
    }
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            // wood-like table: low-frequency stripes plus noise
            const double t = 0.5 + 0.25 * std::sin(x * 0.013 + std::sin(y * 0.004) * 3) + 0.1 * (rnd() - 0.5);
            double px[3] = {150 * t + 60, 110 * t + 40, 70 * t + 20};
            for (const Blob& b : blobs) {
                const double u = (x - b.cx) / b.rx, v = (y - b.cy) / b.ry;
                const bool in = b.ellipse ? u * u + v * v <= 1 : std::abs(u) <= 1 && std::abs(v) <= 1;
                if (in)
                    for (int k = 0; k < 3; ++k)
                        px[k] = b.c[k] * (0.85 + 0.3 * (u * 0.5 + 0.5)) + 8 * (rnd() - 0.5);
            }
            for (int k = 0; k < 3; ++k)
                img.row(y)[x * 3 + k] = static_cast<uint8_t>(std::clamp(px[k], 0.0, 255.0));
        }
    for (const double tag : {72.0, -1.0}) {
        const auto p = dir / ("decoy" + std::to_string(static_cast<int>(tag)) + ".tif");
        fk::test::TestTiffOptions o;
        o.dpi = tag;
        fk::test::writeTestTiff(p, img, o);
        const auto d = detect(p, 0);
        std::string what;
        for (const auto& it : d.res.items) {
            what += " [" + std::to_string(it.confidence) + " " + it.filmTypeId;
            for (const auto& r : it.reasons)
                what += " " + r;
            what += "]";
        }
        EXPECT_TRUE(d.res.items.empty())
            << "tag " << tag << ": " << d.res.items.size() << " made-up prints" << what;
        EXPECT_TRUE(hasWarning(d.res, "no_prints_found")) << "tag " << tag;
    }
}

TEST(Detection, FaintPrintIsReportedAsPossiblyMissed) {
    // frame and picture barely differ from the background (ΔE ≈ 2–3): below the detection threshold, but a
    // print-sized area is still reported when the count is automatic
    TempDir dir;
    Scene s;
    Card a;
    a.cx = 600;
    a.cy = 650;
    a.angleDeg = 2.0;
    a.frame = {0.095, 0.095, 0.095};
    a.flatImage = std::array<double, 3>{0.10, 0.10, 0.10};
    s.cards = {a};
    const auto d = detect(writeScene(dir, s, "faint.tif"), 0);
    if (!d.res.items.empty()) GTEST_SKIP() << "the faint print was detected";
    EXPECT_TRUE(hasWarning(d.res, "possible_missed: 1")) << ::testing::PrintToString(d.res.warnings);
}

TEST(Detection, PartlyVisibleObjectIsReportedAsPossiblyMissed) {
    // a 30 × 40 mm object: too large for dust, too small for any print (e.g. the visible part of a print
    // whose frame matches the background)
    TempDir dir;
    Scene s = twoMinis();
    Card part;
    s.hMm = 160;
    part.cx = 80 * pxPerMm(s);
    part.cy = 135 * pxPerMm(s); // below the two prints
    part.w = 30;
    part.h = 40;
    part.iw = 0;
    part.ih = 0;
    part.frame = {0.8, 0.3, 0.2};
    s.cards.push_back(part);
    const auto d = detect(writeScene(dir, s, "part.tif"), 0);
    EXPECT_EQ(d.res.items.size(), 2u);
    EXPECT_TRUE(hasWarning(d.res, "possible_missed: 1"));
}

// ---------------------------------------------------------------- UX-02: outer accuracy (U012)

namespace {
/// Mean signed distance (px) of the detected outer outside the card's side `side` (0 top … 3 left), over the
/// middle 80 %: positive = slack, negative = cut.
double sideSlack(const Scene& s, const Card& c, const Shape& outer, int side) {
    double sum = 0;
    for (int k = 0; k < 40; ++k) {
        const double t = 0.1 + 0.8 * (k + 0.5) / 40;
        const Vec2 uv = side == 0   ? Vec2{t * c.w, 0}
                        : side == 1 ? Vec2{c.w, t * c.h}
                        : side == 2 ? Vec2{t * c.w, c.h}
                                    : Vec2{0, t * c.h};
        sum += signedDistance(outer, toScan(s, c, uv.x, uv.y));
    }
    return sum / 40;
}
} // namespace

TEST(Detection, WhitePrintOnWhiteLidExcludesTheShadowBand) {
    // owner's 826 dpi scan: shadow band ≈ 0.5 mm beyond the top/bottom edges, a dark edge line and a soft
    // shade beyond the sides; the outer used to land 0.9–1.9 mm out, on the lid
    TempDir dir;
    Scene s;
    s.wMm = 110;
    s.hMm = 130;
    s.bg = 0.97;
    s.bandMm = 0.5;
    s.bandLevel = 0.78;
    s.lineMm = 0.25;
    s.lineLevel = 0.79;
    s.rampMm = 1.2;
    Card a;
    a.w = 88;
    a.h = 107;
    a.ix = 6;
    a.iy = 8;
    a.iw = 76;
    a.ih = 78;
    a.frame = {0.86, 0.86, 0.85};
    a.cx = 55 * pxPerMm(s);
    a.cy = 65 * pxPerMm(s);
    a.angleDeg = 0.6;
    s.cards = {a};
    const auto d = detect(writeScene(dir, s, "white-on-white.tif"), 0);
    ASSERT_EQ(d.res.items.size(), 1u);
    const DetectedItem& it = d.res.items[0];
    EXPECT_GE(worstContainment(s, a, it.outer), -0.5) << "never cut the paper";
    for (int side = 0; side < 4; ++side) {
        const double slackMm = sideSlack(s, a, it.outer, side) / pxPerMm(s);
        EXPECT_LE(slackMm, 0.30) << "side " << side << ": on the shadow band or the lid";
        EXPECT_GE(slackMm, 0.0) << "side " << side;
    }
}

TEST(Detection, DarkPrintOnLighterBackingIsNotCut) {
    // a soft (out-of-focus) step toward a lighter backing: only half way is past the paper — a quarter of the
    // way would cut into the blurred edge (found on a generated corpus scan: 0.74 px)
    TempDir dir;
    Scene s;
    s.bg = 0.35;
    s.blurPx = 4;
    Card a;
    a.cx = 600;
    a.cy = 650;
    a.angleDeg = 1.3;
    a.frame = {0.12, 0.12, 0.12};
    s.cards = {a};
    const auto d = detect(writeScene(dir, s, "dark-on-grey.tif"), 0);
    ASSERT_EQ(d.res.items.size(), 1u);
    EXPECT_GE(worstContainment(s, a, d.res.items[0].outer), -0.5);
    for (int side = 0; side < 4; ++side)
        EXPECT_LE(sideSlack(s, a, d.res.items[0].outer, side) / pxPerMm(s), 0.30) << "side " << side;
}

TEST(Detection, SinglePrintLeavingTheScanIsContained) {
    // owner's img001: a tightly cropped scan where one side of the print leaves the scan part of the way; the
    // side used to be turned between its clamped corners and cut up to 5 px of paper
    TempDir dir;
    Scene s;
    Card a;
    s.wMm = a.w + 1.0;
    s.hMm = a.h + 1.0;
    s.bg = 0.05;
    a.cx = (s.wMm / 2 - 0.3) * pxPerMm(s);
    a.cy = s.hMm / 2 * pxPerMm(s);
    a.angleDeg = 0.5;
    s.cards = {a};
    const auto p = writeScene(dir, s, "leaving.tif");
    const auto d = detect(p, 0);
    ASSERT_EQ(d.res.items.size(), 1u);
    const DetectedItem& it = d.res.items[0];
    const double W = static_cast<double>(d.src->info().width), H = static_cast<double>(d.src->info().height);
    for (const Vec2& q : it.outer.quad.p) {
        EXPECT_GE(q.x, -1e-9);
        EXPECT_GE(q.y, -1e-9);
        EXPECT_LE(q.x, W + 1e-9);
        EXPECT_LE(q.y, H + 1e-9);
    }
    for (int k = 0; k <= 80; ++k)
        for (const Vec2 uv : {Vec2{k * a.w / 80, 0}, Vec2{a.w, k * a.h / 80}, Vec2{k * a.w / 80, a.h},
                              Vec2{0, k * a.h / 80}}) {
            Vec2 q = toScan(s, a, uv.x, uv.y);
            if (q.x < 0 || q.y < 0 || q.x > W || q.y > H) continue; // outside the scan: nothing to contain
            EXPECT_GE(signedDistance(it.outer, q), -0.5) << "card (" << uv.x << ", " << uv.y << ") mm";
        }
}

// ---------------------------------------------------------------- Windows acceptance W-11 (#69, U055)

TEST(Detection, LightPictureStripAtTheFrameIsPartOfThePicture) {
    // W-11 (a 300 dpi Instax Square scan cropped to the print, turned 180°): the picture begins with a light
    // strip (≈ 2.8 mm, a pale ceiling) next to the thick border, then turns dark. The strip→dark edge is
    // stronger than the frame→strip edge and lies nearer the nominal border, so it was taken for the inner
    // edge and the top 2.8 mm of the picture were cut off the image area.
    TempDir dir;
    Scene s;
    s.dpi = 300;
    s.wMm = 69.4;
    s.hMm = 84.0;
    s.bg = 0.96;
    Card a;
    a.w = 72.0;
    a.h = 85.6;
    a.ix = 5.0;
    a.iy = 7.0;
    a.iw = 62.0;
    a.ih = 62.0;
    a.frame = {0.96, 0.96, 0.96};
    a.flatImage = std::array<double, 3>{0.10, 0.12, 0.10};
    const double stripMm = 2.8;
    a.patches = {{{a.ix, a.iy + a.ih - stripMm, a.iw, stripMm}, {0.78, 0.79, 0.77}},
                 // the far part of the thick border lies under the scanner lid's edge: a dimmer frame
                 {{0.0, a.h - 1.6 - 10.2, a.w, 10.2 + 1.6}, {0.915, 0.915, 0.915}}};
    a.angleDeg = 180.0;
    // card cut by 1.3 mm on both sides and 1.6 mm off the thick border (at the top of the scan)
    a.cx = s.wMm / 2 * pxPerMm(s);
    a.cy = (a.h / 2 - 1.6) * pxPerMm(s);
    s.cards = {a};
    const auto d = detect(writeScene(dir, s, "square-light-strip.tif"), 0);
    ASSERT_EQ(d.res.items.size(), 1u);
    const DetectedItem& it = d.res.items[0];
    EXPECT_EQ(it.filmTypeId, "instax_square");
    EXPECT_EQ(it.upright, 2);
    ASSERT_EQ(it.inner.kind, ShapeKind::quad);
    EXPECT_LE(maxInnerCornerError(s, a, it.inner), 0.5 * pxPerMm(s))
        << "the light strip belongs to the picture";
}

TEST(Detection, ShadeBetweenPrintAndScanBorderIsNotPaper) {
    // W-11 (P04 of a 1200 dpi scan of four Polaroid 600 prints on a white lid): a soft shade beyond the right
    // side of the print reaches the scan border 1–3 mm away. It joined the print in the detection mask, so
    // the outline ran along the scan border; refinement looks only ≈ 2 mm inside the outline and never
    // reached the paper, and the inner search then took the paper edge for the picture edge: the image area
    // included a strip of white frame (≈ 6 mm).
    TempDir dir;
    Scene s;
    s.dpi = 300;
    s.wMm = 100.0;
    s.hMm = 125.0;
    s.bg = 0.957;
    s.rightShadeMm = 8.0;
    s.rightShadeLevel = 0.87;
    Card a;
    a.w = 88.0;
    a.h = 107.0;
    a.ix = 5.6;
    a.iy = 7.9;
    a.iw = 88.0 - 5.6 - 6.8;
    a.ih = 107.0 - 7.9 - 21.0;
    a.frame = {0.83, 0.845, 0.83};
    a.darkImage = true;
    a.angleDeg = -1.4;
    // right side 3.2 mm from the scan border at the top corner, ≈ 0.6 mm at the bottom corner
    const double t = a.angleDeg * kPi / 180;
    a.cx = (s.wMm - 3.2 - (std::cos(t) * a.w / 2 + std::sin(t) * a.h / 2)) * pxPerMm(s);
    a.cy = s.hMm / 2 * pxPerMm(s);
    s.cards = {a};
    const auto d = detect(writeScene(dir, s, "shade-to-scan-border.tif"), 0);
    ASSERT_EQ(d.res.items.size(), 1u);
    const DetectedItem& it = d.res.items[0];
    EXPECT_GE(worstContainment(s, a, it.outer), -0.5) << "never cut the paper";
    // The outer's right side may still lie in the shade: where the print comes within ≈ 0.6 mm of the
    // border, the profiles reach the border with paper-like colour and stage B contains the border
    // (conservative by design, RFC-0004 stage B). The image area must not depend on that.
    EXPECT_LE(sideSlack(s, a, it.outer, 1) / pxPerMm(s), 3.0) << "outline along the scan border";
    EXPECT_EQ(it.filmTypeId, "polaroid_600");
    ASSERT_EQ(it.inner.kind, ShapeKind::quad);
    EXPECT_LE(maxInnerCornerError(s, a, it.inner), 0.5 * pxPerMm(s)) << "frame inside the image area";
}

// Equally large cards of one photo: the one whose margins were read badly takes the type of the others.
TEST(Detection, EquallyLargePrintsAgreeOnOneFilmType) {
    // the picture's place on a card of 880 x 1070 px, `toSquare` of the way from Polaroid 600 to Instax
    // Square
    const auto card = [](double x0, double toSquare, double size, const char* type) {
        const auto mix = [&](double polaroid, double square) {
            return size * (polaroid + toSquare * (square - polaroid));
        };
        const auto box = [&](double x, double y, double w, double h) {
            Quad q;
            q.p = {Vec2{x0 + x, 100 + y}, Vec2{x0 + x + w, 100 + y}, Vec2{x0 + x + w, 100 + y + h},
                   Vec2{x0 + x, 100 + y + h}};
            return Shape::fromQuad(q);
        };
        DetectedItem it;
        it.outer = box(0, 0, 880 * size, 1070 * size);
        const double left = mix(45, 880 * 5.0 / 72), top = mix(60, 1070 * 6.5 / 86);
        it.inner = box(left, top, 880 * size - 2 * left, mix(790, 1070 * 62.0 / 86));
        it.filmTypeId = type;
        it.confidence = 0.8;
        return it;
    };
    const SizeI photo{4000, 1400};
    std::vector<DetectedItem> items{card(50, 0, 1, "polaroid_600"), card(1000, 0, 1, "polaroid_600"),
                                    card(2000, 0.6, 1, "instax_square")};
    detail::oneTypeForOneSize(items, photo);
    EXPECT_EQ(items[0].confidence, 0.8);
    EXPECT_EQ(items[1].confidence, 0.8);
    EXPECT_EQ(items[2].filmTypeId, "polaroid_600");
    EXPECT_EQ(items[2].confidence, 0.7);
    // a smaller card beside them keeps its own
    items[2] = card(2000, 0.6, 0.82, "instax_square");
    detail::oneTypeForOneSize(items, photo);
    EXPECT_EQ(items[2].filmTypeId, "instax_square");
    EXPECT_EQ(items[2].confidence, 0.8);
    // seen at a steep angle it looks 12 % smaller; an unsure one still follows the sure ones, and stays
    // unsure
    items[2] = card(2000, 0.6, 0.88, "instax_square");
    items[2].confidence = 0.45;
    detail::oneTypeForOneSize(items, photo);
    EXPECT_EQ(items[2].filmTypeId, "polaroid_600");
    EXPECT_EQ(items[2].confidence, 0.45);
    // U128 (#145): one with a wrong outline, nearly a square, can only be an Instax Square. That ruled the
    // Polaroid 600 out for all: a photo of 13 of them was given 13 Instax Squares.
    DetectedItem wrong = card(3000, 0, 0.92, "instax_square");
    wrong.outer = Shape::fromQuad(rectQuad(3000, 100, 3000 + 0.99 * 0.92 * 1070, 100 + 0.92 * 1070));
    wrong.confidence = 0.55;
    items = {card(50, 0, 1, "instax_square"), card(1000, 0, 1, "instax_square"),
             card(2000, 0, 1, "polaroid_600"), wrong};
    detail::oneTypeForOneSize(items, photo);
    for (size_t i = 0; i < 3; ++i)
        EXPECT_EQ(items[i].filmTypeId, "polaroid_600") << i;
    EXPECT_EQ(items[3].filmTypeId, "instax_square");
    EXPECT_EQ(items[3].confidence, 0.55);
}

// A picture 6 mm longer than its film type's is not that type's picture; one 4 mm smaller (real Polaroid 600)
// is.
TEST(Detection, APictureOfTheWrongSizeIsNoticed) {
    const auto item = [](const char* type, int upright, double w, double h, double x, double y, double iw,
                         double ih) {
        const auto box = [](double x0, double y0, double x1, double y1) {
            Quad q;
            q.p = {Vec2{x0, y0}, Vec2{x1, y0}, Vec2{x1, y1}, Vec2{x0, y1}};
            return Shape::fromQuad(q);
        };
        DetectedItem it;
        it.filmTypeId = type;
        it.upright = upright;
        it.outer = box(100, 100, 100 + 10 * w, 100 + 10 * h);
        it.inner = box(100 + 10 * x, 100 + 10 * y, 100 + 10 * (x + iw), 100 + 10 * (y + ih));
        return it;
    };
    EXPECT_TRUE(detail::pictureOfItsTypesSize(item("instax_mini", 0, 54, 86, 4, 6, 46, 62)));
    EXPECT_FALSE(detail::pictureOfItsTypesSize(item("instax_mini", 0, 54, 86, 4, 6, 46, 68)));
    EXPECT_TRUE(detail::pictureOfItsTypesSize(item("instax_mini", 0, 54, 86, 4, 6, 46, 59), 0.05));
    EXPECT_FALSE(detail::pictureOfItsTypesSize(item("instax_mini", 0, 54, 86, 4, 6, 46, 58), 0.05));
    EXPECT_TRUE(detail::pictureOfItsTypesSize(item("instax_mini", 1, 86, 54, 18, 4, 62, 46)));
    EXPECT_FALSE(detail::pictureOfItsTypesSize(item("instax_mini", 1, 86, 54, 12, 4, 68, 46)));
    EXPECT_TRUE(detail::pictureOfItsTypesSize(item("polaroid_600", 0, 88, 107, 6.5, 7.4, 75, 77)));
}

// U105 (#144): a card that the photo's border cuts through its picture gets no box, and neither does what
// lies in that picture. Three Polaroid 600 on a wooden table, the right 22 % of the photo cut away, so that
// the third card's picture is cut: beside the two whole prints came an "Instax Square" at 0.45 (a window pane
// in that picture, with margins that are not that type's) and an "Instax Wide" at 0.55, over three times
// smaller than the two prints beside it (the rule for things far too small asked for three sure prints,
// the thing itself counted when it was one).
TEST(Detection, WhatLiesInThePictureOfACardCutByThePhotoGetsNoBox) {
    const DetectionResult res = printsOfSample("phone-wood-3p-a-right22-2500.jpg", true);
    EXPECT_EQ(res.items.size(), 2u);
    for (const DetectedItem& it : res.items) {
        EXPECT_NE(it.filmTypeId, "instax_square") << "the pane in the cut picture";
        EXPECT_NE(it.filmTypeId, "instax_wide") << "the thing far smaller than the two prints";
        EXPECT_EQ(it.filmTypeId, "polaroid_600");
        EXPECT_GE(it.confidence, 0.8);
    }
}

// U105 (#144): two cards on a white cloth, the right 22 % of the photo cut away, so that both pictures are
// cut. The paper cannot be told from the cloth; the dark half of the lower picture stood there as a thing of
// no film type (0.30), and the search at an angle saw a card in it only by placing a picture. With the
// option on nothing is returned; with it off the photo is read as before.
TEST(Detection, APartOfACutPictureInWhichNoPictureIsFoundGetsNoBox) {
    const DetectionResult res = printsOfSample("phone-bed-2p-close-right22-1200.jpg", true);
    EXPECT_TRUE(res.items.empty());
    EXPECT_TRUE(hasWarning(res, "no_prints_found"));
    const DetectionResult flat = printsOfSample("phone-bed-2p-close-right22-1200.jpg");
    ASSERT_EQ(flat.items.size(), 1u);
    EXPECT_TRUE(flat.items[0].filmTypeId.empty());
    EXPECT_LE(flat.items[0].confidence, 0.3);
}

// U107 (#144): the two photos of three Polaroid 600 on wood with 10 % cut off the left. The lower left card's
// picture runs out of the photo by one corner (7 and 2 % of the card's size); the search at an angle marked
// it as a card whose picture is complete and returned it at 0.80. The card at the right stays.
TEST(Detection, ACardWhosePictureHasACornerOutsideThePhotoGetsNoBox) {
    for (const char* name : {"phone-wood-3p-a-left10-1200.jpg", "phone-wood-3p-b-left10-1200.jpg"}) {
        const DetectionResult res = printsOfSample(name, true);
        ASSERT_EQ(res.items.size(), 1u) << name;
        const DetectedItem& it = res.items[0];
        EXPECT_EQ(it.filmTypeId, "polaroid_600") << name;
        EXPECT_GE(it.confidence, 0.6) << name;
        EXPECT_GT(centroid(it.outer).x, 500) << name;
        for (const Vec2& p : it.inner.quad.p) {
            EXPECT_GE(p.x, 0) << name;
            EXPECT_GE(p.y, 0) << name;
        }
    }
}

// #183: the photo above uncut, scaled down, read without the perspective option. The lower card runs out of
// the photo; the dark half of its picture stood there as an Instax Mini at 0.52, and the picture of the upper
// card, seen without its white frame, had a box that reached 57 px above the photo. Both cards lie straight
// on: the search at an angle reads them, and the cut one is marked for only its picture to be shown.
TEST(Detection, HalfAPictureInAPhotoIsNoPrintWithoutThePerspectiveOption) {
    const DetectionResult res = printsOfSample("phone-bed-2p-close-1200.jpg");
    // corners measured by hand in the photo of 3072 x 4096: the upper card, the lower card's picture
    const double k = 1200.0 / 4096;
    const std::array<Vec2, 4> card{Vec2{532, 185}, {2716, 202}, {2718, 2017}, {485, 2000}},
        picture{Vec2{840, 2172}, {2467, 2416}, {2223, 3995}, {605, 3742}};
    const auto near = [&](const Shape& s, const std::array<Vec2, 4>& truth, double tol) {
        ASSERT_EQ(s.kind, ShapeKind::quad);
        for (size_t i = 0; i < 4; ++i)
            EXPECT_LE(norm(s.quad.p[i] - truth[i] * k), tol) << "corner " << i;
    };
    ASSERT_EQ(res.items.size(), 2u);
    for (const DetectedItem& it : res.items)
        EXPECT_EQ(it.filmTypeId, "polaroid_600");
    near(res.items[0].outer, card, 12);
    near(res.items[1].inner, picture, 12);
    const auto& why = res.items[1].reasons;
    EXPECT_TRUE(std::find(why.begin(), why.end(), "frame_cut_off") != why.end());
}

// #183: the two rules with made-up items.
TEST(Detection, PartsOfPicturesAndHintsPastTheScan) {
    const auto item = [](const char* type, double confidence, double x, double y, double w, double h,
                         std::vector<std::string> reasons) {
        DetectedItem it;
        it.filmTypeId = type;
        it.confidence = confidence;
        it.outer = Shape::fromQuad(rectQuad(x, y, x + w, y + h));
        it.inner = Shape::fromQuad(rectQuad(x + 0.08 * w, y + 0.08 * h, x + 0.92 * w, y + 0.8 * h));
        it.reasons = std::move(reasons);
        return it;
    };
    const DetectedItem card = item("polaroid_600", 0.6, 100, 100, 880, 1070, {});
    const DetectedItem half = item("instax_mini", 0.52, 170, 190, 400, 700, {"inner_prior_fallback"});
    const DetectedItem hint = item("", 0.13, 80, 80, 900, 900, {"frame_not_visible"});
    const auto after = [&](std::vector<DetectedItem> items, const DetectedItem& seen) {
        detail::replacePartsOfPictures(items, {seen});
        return items;
    };
    // the card takes the place of the half and of the hint over it
    const auto both = after({half, hint}, card);
    ASSERT_EQ(both.size(), 1u);
    EXPECT_EQ(both[0].outer, card.outer);
    // U126: so it does of the hint alone, where nothing clear was found, and of the picture of no print's
    // size
    EXPECT_EQ(after({hint}, card)[0].outer, card.outer);
    const DetectedItem picture = item("", 0.3, 170, 190, 740, 760, {"size_implausible"});
    EXPECT_EQ(after({picture}, card)[0].outer, card.outer);
    // ... but not where one of the cards is seen at an angle: that needs the perspective correction
    {
        std::vector<DetectedItem> items{hint};
        EXPECT_FALSE(detail::replacePartsOfPictures(
            items, {card, item("polaroid_600", 0.6, 1200, 100, 880, 1070, {"perspective"})}));
        EXPECT_EQ(items[0].outer, hint.outer);
    }
    // U133: the picture of an Instax Wide, taken for an Instax Mini whose picture was not found, gives way to
    // the card around it, however sure it is; a Mini elsewhere in that picture does not
    const DetectedItem mini = item("instax_mini", 0.7, 190, 90, 825, 517, {"inner_prior_fallback"});
    DetectedItem wide = item("instax_wide", 0.8, 150, 30, 900, 717, {});
    wide.inner = Shape::fromQuad(rectQuad(189, 89, 1014, 606));
    const auto around = after({mini}, wide);
    ASSERT_EQ(around.size(), 1u);
    EXPECT_EQ(around[0].filmTypeId, "instax_wide");
    const DetectedItem inIt = item("instax_mini", 0.7, 210, 110, 410, 259, {"inner_prior_fallback"});
    EXPECT_EQ(after({inIt}, wide)[0].filmTypeId, "instax_mini");
    // U126: a type in doubt is settled by a sure card with the same outline, not by an unsure or another one
    const DetectedItem doubtful = item("instax_square", 0.7, 98, 98, 884, 1074, {"film_type_uncertain"});
    EXPECT_EQ(after({doubtful}, item("polaroid_600", 0.8, 100, 100, 880, 1070, {}))[0].filmTypeId,
              "polaroid_600");
    EXPECT_EQ(after({doubtful}, card)[0].filmTypeId, "instax_square");
    EXPECT_EQ(after({doubtful}, item("polaroid_600", 0.8, 100, 100, 820, 1000, {}))[0].filmTypeId,
              "instax_square");
    // kept as they were: a surer thing; one the scan's border cuts; one beside the picture
    EXPECT_EQ(
        after({item("instax_mini", 0.6, 170, 190, 400, 700, {"inner_prior_fallback"})}, card)[0].filmTypeId,
        "instax_mini");
    EXPECT_EQ(
        after({item("instax_mini", 0.52, 170, 190, 400, 700, {"inner_prior_fallback", "touches_scan_edge"})},
              card)[0]
            .filmTypeId,
        "instax_mini");
    EXPECT_EQ(
        after({item("instax_mini", 0.52, 1000, 190, 400, 700, {"inner_prior_fallback"})}, card)[0].filmTypeId,
        "instax_mini");
    // a card at an angle, or one whose own picture was only placed, says nothing
    for (const char* reason : {"perspective", "inner_prior_fallback"})
        EXPECT_EQ(after({half}, item("polaroid_600", 0.8, 100, 100, 880, 1070, {reason}))[0].filmTypeId,
                  "instax_mini")
            << reason;

    // a hint's box ends at the scan's border; a print's box that the border cuts stays as it is
    std::vector<DetectedItem> items{item("", 0.13, 50, -60, 300, 400, {"frame_not_visible"}),
                                    item("polaroid_600", 0.6, 600, -20, 300, 400, {"touches_scan_edge"}),
                                    item("", 0.13, 50, 500, 300, 400, {"frame_not_visible"})};
    items[2].outer = Shape::fromQuad(Quad{{Vec2{-20, 520}, Vec2{300, 500}, Vec2{330, 900}, Vec2{10, 920}}});
    const Shape print = items[1].outer;
    detail::keepHintsInsideTheScan(items, {1000, 1000});
    EXPECT_EQ(items[0].outer, Shape::fromQuad(rectQuad(50, 0, 350, 340)));
    EXPECT_EQ(items[1].outer, print);
    // turned: the side that leaves the scan becomes the border, the others keep their lines
    const Quad& turned = items[2].outer.quad;
    EXPECT_NEAR(turned.p[0].x, 0, 1e-9);
    EXPECT_NEAR(turned.p[0].y, 518.75, 1e-9);
    EXPECT_NEAR(turned.p[1].x, 300, 1e-9);
    EXPECT_NEAR(turned.p[3].x, 0, 1e-9);
    EXPECT_NEAR(turned.p[3].y, 920.625, 1e-9);
    // and in the results (U136: the hints of photo-cut-picture-2304, which this read too, are no longer
    // returned)
    for (const char* name : {"synthetic-six-black-mini-200dpi.jpg"}) {
        auto src = openScan(std::filesystem::path(FK_REAL_DIR) / name);
        ASSERT_TRUE(src.ok());
        const double w = (*src)->info().width, h = (*src)->info().height;
        int hints = 0;
        for (const DetectedItem& it : printsOfSample(name).items) {
            if (std::find(it.reasons.begin(), it.reasons.end(), "frame_not_visible") == it.reasons.end())
                continue;
            ++hints;
            for (const Vec2& p : it.outer.quad.p)
                EXPECT_TRUE(p.x >= 0 && p.y >= 0 && p.x <= w && p.y <= h) << name << " " << p.x << " " << p.y;
        }
        EXPECT_GT(hints, 0) << name;
    }
}

// U105: the two rules with made-up items, for what the two photos above do not show.
TEST(Detection, ThingsWithoutAPictureAndThingsFarTooSmall) {
    const auto item = [](const char* type, double confidence, double x, double y, double w, double h,
                         std::vector<std::string> reasons = {}) {
        DetectedItem it;
        it.filmTypeId = type;
        it.confidence = confidence;
        it.outer = Shape::fromQuad(Quad{{Vec2{x, y}, Vec2{x + w, y}, Vec2{x + w, y + h}, Vec2{x, y + h}}});
        it.reasons = std::move(reasons);
        return it;
    };
    // only a reading at an angle whose picture was placed says "no picture here"
    const std::vector<DetectedItem> atAnAngle{
        item("instax_mini", 0.26, 100, 100, 300, 500, {"inner_prior_fallback", "perspective"}),
        item("polaroid_600", 0.8, 1000, 100, 440, 535, {"perspective"})};
    const std::vector<Shape> noPicture = fk::detail::readWithoutAPicture(atAnAngle);
    ASSERT_EQ(noPicture.size(), 1u);
    EXPECT_EQ(noPicture[0], atAnAngle[0].outer);
    // there, a thing of no film type goes; a typed print, the file as one thing, a picture seen without its
    // frame, what the search at an angle returned, and a thing elsewhere stay
    std::vector<DetectedItem> items{
        item("", 0.30, 90, 90, 320, 520, {"size_implausible"}),
        item("instax_mini", 0.45, 90, 90, 320, 520),
        item("", 0.30, 0, 0, 2000, 3000, {"print_fills_scan"}),
        item("", 0.06, 80, 80, 340, 540, {"frame_not_visible", "size_implausible"}),
        item("", 0.30, 95, 95, 310, 510, {"perspective"}),
        item("", 0.30, 1000, 1000, 300, 500, {"size_implausible"})};
    const std::vector<DetectedItem> all = items;
    fk::detail::dropThingsWithoutAPicture(items, {});
    EXPECT_EQ(items.size(), all.size());
    fk::detail::dropThingsWithoutAPicture(items, noPicture);
    ASSERT_EQ(items.size(), 5u);
    for (size_t i = 0; i < items.size(); ++i)
        EXPECT_EQ(items[i].outer, all[i + 1].outer) << i;

    // far too small: a print at `scale` px/mm, by its film type's card
    const auto print = [&](const char* type, double confidence, double scale, double x) {
        const FilmType* t = findFilmType(type);
        return item(type, confidence, x, 0, t->widthMm * scale, t->heightMm * scale);
    };
    const auto left = [](std::vector<DetectedItem> v) {
        fk::detail::dropFarTooSmall(v);
        return v.size();
    };
    const DetectedItem a = print("polaroid_600", 0.8, 10, 0), b = print("polaroid_600", 0.8, 10, 2000);
    // 3.3 times smaller than the two sure prints beside it: gone, sure of itself or not (at 0.55 it stayed)
    EXPECT_EQ(left({a, b, print("instax_wide", 0.55, 3, 4000)}), 2u);
    EXPECT_EQ(left({a, b, print("instax_wide", 0.6, 3, 4000)}), 2u);
    // twice smaller is a print further away
    EXPECT_EQ(left({a, b, print("instax_wide", 0.55, 5, 4000)}), 3u);
    // beside a single sure print only an unsure one more than 4 times smaller goes (#158)
    EXPECT_EQ(left({a, print("instax_wide", 0.55, 3, 4000)}), 2u);
    EXPECT_EQ(left({a, print("instax_wide", 0.6, 3, 4000)}), 2u);
    EXPECT_EQ(left({a, print("instax_wide", 0.45, 3, 4000)}), 2u);
    EXPECT_EQ(left({a, print("instax_wide", 0.45, 2, 4000)}), 1u);
    EXPECT_EQ(left({a, print("instax_wide", 0.55, 2, 4000)}), 2u);
}

// U124 (#145): cards on one table lie in one plane. Two whose types are known give the size of the others in
// millimetres at any angle: a card of another type's size, and a picture whose card was not seen.
TEST(Detection, PrintsOnOneTableGiveEachOthersSize) {
    const SizeI photo{3000, 4000};
    // the photo of a table seen from the side: `x`, `y` mm on the table, a card turned by `angle`
    const auto seen = [](double x, double y, double angle) {
        return [=](Vec2 mm) {
            const double c = std::cos(angle), s = std::sin(angle);
            const Vec2 u{x + c * mm.x - s * mm.y, y + s * mm.x + c * mm.y};
            const double tilt = 0.5, away = 420 + u.y * -std::sin(tilt);
            return Vec2{1500 + 3000 * u.x / away, 2000 + 3000 * u.y * std::cos(tilt) / away};
        };
    };
    const auto print = [](const auto& at, const char* size, const char* type, double confidence,
                          bool picture) {
        const FilmType& t = *findFilmType(size);
        const auto box = [&](double l, double top, double w, double h) {
            Quad q;
            q.p = {at(Vec2{l, top}), at(Vec2{l + w, top}), at(Vec2{l + w, top + h}), at(Vec2{l, top + h})};
            return Shape::fromQuad(q);
        };
        DetectedItem it;
        const Shape image = box(t.imageLeftMm, t.imageTopMm, t.imageWidthMm, t.imageHeightMm);
        it.outer = picture ? image : box(0, 0, t.widthMm, t.heightMm);
        it.inner = picture ? expandShape(image, -40) : image;
        it.filmTypeId = type;
        it.confidence = confidence;
        return it;
    };
    std::vector<DetectedItem> items{
        print(seen(-140, -130, 0.1), "polaroid_600", "polaroid_600", 0.8, false),
        print(seen(20, -110, -0.2), "polaroid_600", "polaroid_600", 0.8, false),
        print(seen(-130, 40, 0.15), "instax_square", "polaroid_600", 0.6, false), // the wrong type
        print(seen(30, 40, -0.05), "polaroid_600", "instax_square", 0.4, true)};  // only its picture
    const auto of = [&](size_t item) -> std::optional<detail::OnTheTable> {
        for (const detail::OnTheTable& o : detail::sizesOnTheTable(items, photo))
            if (o.item == item) return o;
        return std::nullopt;
    };
    const auto square = of(2), picture = of(3);
    ASSERT_TRUE(square && square->type);
    EXPECT_EQ(square->type->id, "instax_square");
    EXPECT_FALSE(square->picture);
    ASSERT_TRUE(picture && picture->type);
    EXPECT_EQ(picture->type->id, "polaroid_600");
    EXPECT_TRUE(picture->picture);
    // its card is where it lies
    ASSERT_TRUE(picture->card);
    const Quad card = print(seen(30, 40, -0.05), "polaroid_600", "polaroid_600", 0.8, false).outer.quad;
    EXPECT_EQ(picture->upright, 0);
    for (size_t k = 0; k < 4; ++k)
        EXPECT_LT(norm(picture->card->p[k] - card.p[k]), 8.0) << k; // 1 mm
    // an outline that ends a sixth too early (88 x 89 mm) has no print's size; three others are needed for
    // that
    items[2] = print(seen(-130, 40, 0.15), "polaroid_600", "polaroid_600", 0.8, false);
    items[3] = print(seen(30, 40, -0.05), "polaroid_600", "polaroid_600", 0.8, false);
    Quad& cut = items[3].outer.quad;
    cut.p[2] = cut.p[1] + (cut.p[2] - cut.p[1]) * (5.0 / 6);
    cut.p[3] = cut.p[0] + (cut.p[3] - cut.p[0]) * (5.0 / 6);
    const auto wrong = of(3);
    ASSERT_TRUE(wrong);
    EXPECT_EQ(wrong->type, nullptr);
    EXPECT_GT(wrong->offMm, 4.0);
    // one other print says nothing: its own type may be the wrong one
    items.resize(2);
    EXPECT_TRUE(detail::sizesOnTheTable(items, photo).empty());
}

// The same in whole photos: six prints of four types on a wooden table, among them an Instax Square that was
// a Polaroid 600 at 0.70, and nine white cards on a white cloth, one of which was an Instax Square whose
// frame was the picture's edge.
TEST(Detection, PhotosOfSeveralPrintsTellTheirFilmTypes) {
    CancelToken cancel;
    const auto read = [&](const char* name) {
        auto src = openScan(std::filesystem::path(FK_REAL_DIR) / name);
        EXPECT_TRUE(src.ok()) << name;
        auto proxy = buildProxy(**src, 3000, cancel, {});
        EXPECT_TRUE(proxy.ok());
        DetectParams params;
        params.expectedCount = 0;
        params.perspective = true;
        const auto r = detectPrints(**src, *proxy, params, cancel, {});
        EXPECT_TRUE(r.ok());
        return r->items;
    };
    std::map<std::string, int> types;
    const auto mixed = read("synthetic-table-mixed-1536.jpg");
    for (const DetectedItem& it : mixed) {
        ++types[it.filmTypeId];
        if (it.filmTypeId == "instax_square") {
            const Vec2 c = centroid(it.outer);
            EXPECT_NEAR(c.x, 1045, 20);
            EXPECT_NEAR(c.y, 1028, 20);
        }
    }
    EXPECT_EQ(types, (std::map<std::string, int>{
                         {"instax_mini", 1}, {"instax_square", 1}, {"instax_wide", 1}, {"polaroid_600", 3}}));

    const auto nine = read("synthetic-table-white-nine-1815.jpg");
    ASSERT_EQ(nine.size(), 9u);
    double least = std::numeric_limits<double>::max(), most = 0;
    for (const DetectedItem& it : nine) {
        EXPECT_EQ(it.filmTypeId, "polaroid_600");
        EXPECT_LT(it.confidence, 0.8); // white on white: always for a look
        least = std::min(least, std::sqrt(area(it.outer)));
        most = std::max(most, std::sqrt(area(it.outer)));
    }
    EXPECT_LT(most / least, 1.15) << "all nine frames are whole cards";
}

// #131: a margin of one even colour that an editor added around a print (U125). White paper differs from it
// by one level or two; averaged along a side, that step is measured to the pixel.
TEST(Detection, AnEvenMarginEndsWhereThePaperBegins) {
    using Margin = detail::EvenMargin; // top, right, bottom, left
    // paper inside a margin of 245, with noise of about one level on both
    const auto file = [](const Margin& m, std::array<float, 4> paper, float marginNoise = 0) {
        Proxy p;
        p.width = p.sourceWidth = 500;
        p.height = p.sourceHeight = 600;
        p.rgb.resize(static_cast<size_t>(p.width * p.height) * 3);
        std::mt19937 rng(7);
        std::normal_distribution<float> noise(0, 1.2f);
        for (int64_t y = 0; y < p.height; ++y)
            for (int64_t x = 0; x < p.width; ++x) {
                const std::array<int64_t, 4> in{y - m[0], p.width - 1 - m[1] - x, p.height - 1 - m[2] - y,
                                                x - m[3]}; // how far inside each side
                float v = 245;
                if (*std::min_element(in.begin(), in.end()) >= 0) {
                    const auto near = std::min_element(in.begin(), in.end()) - in.begin();
                    v = in[static_cast<size_t>(near)] < 40 ? paper[static_cast<size_t>(near)] : 90;
                } else {
                    v += marginNoise * static_cast<float>(x) / static_cast<float>(p.width);
                }
                for (int q = 0; q < 3; ++q)
                    p.rgb[static_cast<size_t>(y * p.width + x) * 3 + static_cast<size_t>(q)] =
                        std::round(v + noise(rng)) / 255.0f;
            }
        return p;
    };
    const auto near = [](const Margin& got, const Margin& want) {
        for (size_t k = 0; k < 4; ++k)
            EXPECT_NEAR(static_cast<double>(got[k]), static_cast<double>(want[k]), 1.0) << "side " << k;
    };
    const auto even = detail::evenMargins(file({20, 20, 20, 20}, {243, 243, 243, 243}));
    ASSERT_EQ(even.size(), 1u);
    near(even[0], {20, 20, 20, 20});
    const auto uneven = detail::evenMargins(file({12, 30, 44, 21}, {243, 247, 242, 248}));
    ASSERT_EQ(uneven.size(), 1u);
    near(uneven[0], {12, 30, 44, 21});
    // paper of the margin's colour on one side, where the picture's edge is the first to be seen: that, or as
    // wide as the three others
    const auto unseen = detail::evenMargins(file({20, 20, 20, 20}, {243, 243, 245, 243}));
    ASSERT_EQ(unseen.size(), 2u);
    near(unseen[0], {20, 20, 60, 20});
    near(unseen[1], {20, 20, 20, 20});
    // U145: as many percent on each side are more pixels at the top and the bottom: the side that is not seen
    // is as wide as the one across from it
    const auto percent = detail::evenMargins(file({25, 20, 25, 20}, {243, 243, 245, 243}));
    EXPECT_TRUE(std::any_of(percent.begin(), percent.end(), [](const Margin& m) {
        return std::abs(m[0] - 25) <= 1 && std::abs(m[1] - 20) <= 1 && std::abs(m[2] - 25) <= 1 &&
               std::abs(m[3] - 20) <= 1;
    }));
    // U130: on some sides only, the others are the paper's. Real paper has steps of a level or two itself
    // (JPEG blocks), so its colour has to differ by three
    const auto top = detail::evenMargins(file({20, 0, 0, 0}, {240, 240, 240, 240}));
    ASSERT_FALSE(top.empty());
    EXPECT_TRUE(std::any_of(top.begin(), top.end(), [](const Margin& m) {
        return std::abs(m[0] - 20) <= 1 && m[1] == 0 && m[2] == 0 && m[3] == 0;
    }));
    const auto corner = detail::evenMargins(file({0, 170, 55, 0}, {240, 240, 240, 240}));
    ASSERT_FALSE(corner.empty());
    EXPECT_TRUE(std::any_of(corner.begin(), corner.end(), [](const Margin& m) {
        return m[0] == 0 && std::abs(m[1] - 170) <= 1 && std::abs(m[2] - 55) <= 1 && m[3] == 0;
    }));
    for (const Margin& m : detail::evenMargins(file({20, 0, 0, 0}, {243, 243, 243, 243})))
        EXPECT_GE(*std::max_element(m.begin(), m.end()), 39);
    // no margin: paper up to the border, where the first thing to be seen is the picture's edge (what is
    // inside has no paper around it and is not taken for a print); a ground whose brightness changes along
    // the file, as a lid's does
    for (const Margin& m : detail::evenMargins(file({0, 0, 0, 0}, {243, 247, 242, 248})))
        EXPECT_GE(*std::max_element(m.begin(), m.end()), 39);
    for (const Margin& m : detail::evenMargins(file({20, 20, 20, 20}, {235, 235, 235, 235}, 6)))
        EXPECT_TRUE(m[0] == 0 && m[2] == 0) << "it changes from left to right";
}

// The owner's scans of an Instax Mini and a Polaroid 600 in an added margin of 245, 8 and 5 % wide. The whole
// file was the print, an Instax Square at 0.70, and the Mini's picture was the picture of a Polaroid Round.
TEST(Detection, APrintInAnEvenMarginIsFoundWithoutIt) {
    CancelToken cancel;
    struct Case {
        const char* file;
        const char* type;
        std::array<double, 4> card; // left, top, right, bottom
    };
    for (const Case& c :
         {Case{"margin-245-polaroid-600-1400.jpg", "polaroid_600", {53.5, 53.5, 1128.2, 1346.5}},
          Case{"margin-245-instax-mini-1400.jpg", "instax_mini", {64.5, 64.5, 873.8, 1335.5}},
          // U130: the same prints, a margin of 255 on some sides only. The file was an Instax Mini at 0.55,
          // an Instax Square at 0.70, a thing of no print's size at 0.30.
          Case{"margin-top-polaroid-600-1000.jpg", "polaroid_600", {0, 231, 639.3, 1000}},
          Case{"margin-corner-polaroid-600-1000.jpg", "polaroid_600", {73.8, 73.8, 843.7, 1000}},
          Case{"margin-right-instax-mini-1000.jpg", "instax_mini", {0, 0, 636.2, 1000}}})
        for (const bool perspective : {false, true}) {
            SCOPED_TRACE(std::string(c.file) + (perspective ? " with perspective correction" : ""));
            auto src = openScan(std::filesystem::path(FK_REAL_DIR) / c.file);
            ASSERT_TRUE(src.ok());
            auto proxy = buildProxy(**src, 3000, cancel, {});
            ASSERT_TRUE(proxy.ok());
            DetectParams params;
            params.expectedCount = 0;
            params.perspective = perspective;
            const auto r = detectPrints(**src, *proxy, params, cancel, {});
            ASSERT_TRUE(r.ok());
            ASSERT_EQ(r->items.size(), 1u);
            const DetectedItem& it = r->items[0];
            EXPECT_EQ(it.filmTypeId, c.type);
            EXPECT_GE(it.confidence, 0.8);
            EXPECT_EQ(std::count(it.reasons.begin(), it.reasons.end(), "print_fills_scan"), 0);
            const auto box = boundsOf(it.outer);
            EXPECT_NEAR(box.x0, c.card[0], 2.0);
            EXPECT_NEAR(box.y0, c.card[1], 2.0);
            EXPECT_NEAR(box.x1, c.card[2], 2.0);
            EXPECT_NEAR(box.y1, c.card[3], 2.0);
        }
}

// #115 (U135): prints photographed at an angle are not returned without the perspective correction, but the
// file says that it holds them.
TEST(Detection, PrintsAtAnAngleAreAnnouncedWithoutThePerspectiveOption) {
    const auto told = [](const char* file, bool perspective = false) {
        std::vector<std::string> out;
        for (const std::string& w : printsOfSample(file, perspective).warnings)
            if (w.rfind("prints_at_an_angle", 0) == 0) out.push_back(w);
        return out;
    };
    const char* three = "phone-wood-3p-a-2k.jpg";
    EXPECT_TRUE(printsOfSample(three).items.empty());
    EXPECT_EQ(told(three), std::vector<std::string>{"prints_at_an_angle: 3"});
    EXPECT_TRUE(told(three, true).empty()); // they are returned
    // a photo taken straight from above, whose cards are taken from the same search
    EXPECT_TRUE(told("made-white-card-on-cloth-1500.jpg").empty());
}

// #144 (U136): what the search for upright cards makes of prints at an angle, or of the part of a cut one,
// was returned as a hint of a print beside the warning that tells of them.
TEST(Detection, APhotoOfPrintsAtAnAngleHasNoWrongHints) {
    struct Case {
        const char* file;
        const char* told;
        size_t whole; // found with the option on
    };
    // a whole print and the lower part of another one, whose corner was an Instax Mini of 0.24;
    // three prints that were taken for one, as large as the photo
    for (const Case& c : {Case{"phone-glass-1p-top22-1000.jpg", "prints_at_an_angle: 1", 1},
                          Case{"phone-wood-3p-a-top10-1000.jpg", "prints_at_an_angle: 3", 3}}) {
        SCOPED_TRACE(c.file);
        const DetectionResult off = printsOfSample(c.file);
        EXPECT_TRUE(off.items.empty());
        EXPECT_EQ(std::count(off.warnings.begin(), off.warnings.end(), c.told), 1);
        const DetectionResult on = printsOfSample(c.file, true);
        EXPECT_EQ(on.items.size(), c.whole);
        for (const DetectedItem& it : on.items)
            EXPECT_GE(it.confidence, 0.8);
    }
    // Only the hints go: without them another reading of this file, with one print, would look better.
    const DetectionResult upright = printsOfSample("photo-cut-picture-2304.jpg");
    EXPECT_EQ(std::count_if(upright.items.begin(), upright.items.end(),
                            [](const DetectedItem& it) { return it.confidence >= 0.7; }),
              4);
}

// #202 (U152): the same file is read again with a higher weak limit, as the first reading leaves prints
// unsure. The second one has three prints more, but made one untyped thing of each of the two whole prints at
// the top, which the first one had: both had no box.
TEST(Detection, APrintThatTheSecondReadingLosesStays) {
    const DetectionResult r = printsOfSample("photo-cut-picture-2304.jpg");
    EXPECT_EQ(r.items.size(), 5u);
    for (const Vec2& middle : {Vec2{582, 793}, {1712, 781}, {563, 1548}, {1155, 1538}, {1745, 1536}})
        EXPECT_EQ(std::count_if(r.items.begin(), r.items.end(),
                                [&](const DetectedItem& it) {
                                    return contains(it.outer, middle) && !it.filmTypeId.empty() &&
                                           it.confidence >= 0.4 && it.confidence < 0.8;
                                }),
                  1)
            << middle.x << ", " << middle.y;
}

// #201 (U152): small scans of prints of two sizes on a light ground (drawn; no resolution tag). The cards
// found at any angle, which take the place of unsure prints, were given their types one by one from the few
// pixels of their margins: an Instax Square became a Polaroid 600 at 0.80 to 1.00 and the others of its size
// followed, although the Instax Mini beside them is as high as they are.
TEST(Detection, PrintsOfTwoSizesKeepTheTypesOfOneResolution) {
    struct Print {
        const char* type;
        std::array<Vec2, 4> corners;
    };
    const std::vector<std::pair<const char*, std::vector<Print>>> scans{
        {"made-light-ground-square-mini-900.png",
         {{"instax_square", {Vec2{69.7, 69.9}, {334.2, 69.7}, {334.5, 385.7}, {69.9, 385.9}}},
          {"instax_square", {Vec2{455.4, 73.2}, {719.8, 66.5}, {727.8, 382.4}, {463.3, 389.1}}},
          {"instax_square", {Vec2{68.2, 515.8}, {332.7, 513.0}, {336.0, 829.0}, {71.5, 831.8}}},
          {"instax_mini", {Vec2{486.0, 518.6}, {684.3, 510.5}, {697.1, 826.2}, {498.9, 834.3}}}}},
        {"made-light-ground-square-mini-1080.png",
         {{"instax_square", {Vec2{91.3, 77.7}, {408.5, 90.1}, {393.7, 469.0}, {76.5, 456.6}}},
          {"instax_square", {Vec2{544.8, 89.3}, {862.1, 78.5}, {875.0, 457.5}, {557.7, 468.2}}},
          {"instax_mini", {Vec2{116.7, 621.7}, {354.6, 613.1}, {368.3, 992.1}, {130.4, 1000.7}}},
          {"instax_mini", {Vec2{585.5, 620.7}, {823.5, 614.0}, {834.2, 993.0}, {596.2, 999.8}}}}}};
    for (const auto& [name, prints] : scans) {
        const DetectionResult r = printsOfSample(name);
        EXPECT_EQ(r.items.size(), prints.size()) << name;
        for (const Print& print : prints) {
            const auto isIt = [&](const DetectedItem& it) {
                return it.filmTypeId == print.type && it.confidence >= 0.8 &&
                       it.outer.kind == ShapeKind::quad &&
                       std::all_of(print.corners.begin(), print.corners.end(), [&](const Vec2& corner) {
                           return std::any_of(it.outer.quad.p.begin(), it.outer.quad.p.end(),
                                              [&](const Vec2& p) { return norm(p - corner) < 4.0; });
                       });
            };
            EXPECT_EQ(std::count_if(r.items.begin(), r.items.end(), isIt), 1)
                << name << " " << print.type << " " << print.corners[0].x << ", " << print.corners[0].y;
        }
        // (the card's width is 72 mm for the first print of both)
        const double dpi = norm(prints[0].corners[1] - prints[0].corners[0]) / 72.0 * 25.4;
        EXPECT_NEAR(r.dpiUsed, dpi, 0.015 * dpi) << name;
    }
}

// #144 (U136): a slip of paper on a door has the proportions of a card. The photo holds no print.
TEST(Detection, ASmallThingInAPhotoWithoutAPrintIsNoCard) {
    // (the file as one print, 0.32, as without the correction: it could be cropped to its picture)
    for (const DetectedItem& it : printsOfSample("photo-kitchen-no-print-1600.jpg", true).items) {
        EXPECT_GT(area(it.outer), 0.5 * 1600 * 1326);
        EXPECT_LT(it.confidence, 0.5);
    }
}

// #131 (U134): the pixels of a margin that an editor added all have one value; paper has a grain, also when
// it is as bright as the margin. In a file from a scanner no side is like that, but for blown-out white.
TEST(Detection, AMarginOfOneValueEndsWhereTheGrainBegins) {
    using Margin = detail::EvenMargin; // top, right, bottom, left
    const auto file = [](const Margin& m, int margin, int paper, bool grainInTheMargin = false) {
        Proxy p;
        p.width = p.sourceWidth = 500;
        p.height = p.sourceHeight = 600;
        p.rgb.resize(static_cast<size_t>(p.width * p.height) * 3);
        std::mt19937 rng(7);
        std::normal_distribution<float> noise(0, 1.2f);
        for (int64_t y = 0; y < p.height; ++y)
            for (int64_t x = 0; x < p.width; ++x) {
                const bool print = y >= m[0] && x < p.width - m[1] && y < p.height - m[2] && x >= m[3];
                for (int q = 0; q < 3; ++q) {
                    const float v = static_cast<float>(print ? paper : margin) +
                                    (print || grainInTheMargin ? std::round(noise(rng)) : 0.0f);
                    p.rgb[static_cast<size_t>(y * p.width + x) * 3 + static_cast<size_t>(q)] =
                        std::min(v, 255.0f) / 255.0f;
                }
            }
        return p;
    };
    for (const Margin& m : {Margin{20, 20, 20, 20}, Margin{0, 0, 150, 0}, Margin{5, 0, 0, 90}})
        for (const int paper : {240, 245, 248}) {
            const auto got = detail::flatMargin(file(m, 245, paper));
            ASSERT_FALSE(got.empty()) << paper;
            for (size_t k = 0; k < 4; ++k)
                EXPECT_NEAR(static_cast<double>(got[0][k]), static_cast<double>(m[k]), 1.0)
                    << "side " << k << ", paper " << paper;
        }
    EXPECT_TRUE(detail::flatMargin(file({0, 0, 0, 0}, 245, 245)).empty());           // no margin
    EXPECT_TRUE(detail::flatMargin(file({20, 20, 20, 20}, 245, 245, true)).empty()); // a scanner's lid
    EXPECT_TRUE(detail::flatMargin(file({20, 20, 20, 20}, 255, 245)).empty());       // blown-out white
    EXPECT_TRUE(detail::flatMargin(file({300, 0, 0, 0}, 245, 245)).empty());         // half of the file
}

// #131 (U134): public prints whose paper was made as bright as the off-white margin (245) around them: 30 %
// at the bottom, before an Instax Mini at 0.80, and 8 % on three sides, before nothing at all.
TEST(Detection, APrintAsBrightAsItsAddedMarginIsFound) {
    struct Case {
        const char* file;
        std::array<double, 4> card; // left, top, right, bottom
    };
    for (const Case& c : {Case{"margin-off-white-polaroid-600-1000.jpg", {0, 0, 626.9, 769.2}},
                          Case{"margin-off-white-polaroid-600-1000-b.jpg", {0, 69.0, 704.3, 931.0}}})
        for (const bool perspective : {false, true}) {
            SCOPED_TRACE(std::string(c.file) + (perspective ? " with perspective correction" : ""));
            const auto r = printsOfSample(c.file, perspective);
            ASSERT_EQ(r.items.size(), 1u);
            EXPECT_EQ(r.items[0].filmTypeId, "polaroid_600");
            EXPECT_GE(r.items[0].confidence, 0.8);
            const auto box = boundsOf(r.items[0].outer);
            EXPECT_NEAR(box.x0, c.card[0], 3.0);
            EXPECT_NEAR(box.y0, c.card[1], 3.0);
            EXPECT_NEAR(box.x1, c.card[2], 3.0);
            EXPECT_NEAR(box.y1, c.card[3], 3.0);
        }
    // 1 % on three sides, and a print that is not read well by itself: the whole file (0.80 before) is not
    // sure
    const auto thin = printsOfSample("margin-off-white-polaroid-600-1000-c.jpg");
    ASSERT_EQ(thin.items.size(), 1u);
    EXPECT_TRUE(boundsOf(thin.items[0].outer).x1 < 802 || thin.items[0].confidence <= 0.7);
}

// #131 (U145): pale prints in an added white margin of 5 %. With the perspective correction on, the first two
// were an Instax Square at 0.80 whose top side lay 4 and 5 mm out in the margin; the third, whose paper is as
// white as the margin at the bottom, was the whole file at 0.80.
TEST(Detection, APalePrintInAWhiteMarginEndsWhereItsPaperDoes) {
    struct Case {
        const char* file;
        std::array<double, 4> card; // left, top, right, bottom
    };
    for (const Case& c : {Case{"margin-white-pale-print-1100.jpg", {42, 50, 878, 1048}},
                          Case{"margin-white-pale-print-1100-b.jpg", {42, 50, 878, 1057}},
                          Case{"margin-white-pale-print-1000.jpg", {37.3, 45.3, 780.0, 954.7}}})
        for (const bool perspective : {false, true}) {
            SCOPED_TRACE(std::string(c.file) + (perspective ? " with perspective correction" : ""));
            const auto r = printsOfSample(c.file, perspective);
            ASSERT_EQ(r.items.size(), 1u);
            EXPECT_EQ(r.items[0].filmTypeId, "polaroid_600");
            EXPECT_GE(r.items[0].confidence, 0.8);
            const auto box = boundsOf(r.items[0].outer);
            EXPECT_NEAR(box.x0, c.card[0], 4.0);
            EXPECT_NEAR(box.y0, c.card[1], 4.0);
            EXPECT_NEAR(box.x1, c.card[2], 4.0);
            EXPECT_NEAR(box.y1, c.card[3], 4.0);
        }
}

// #131 (U146): small copies in an added off-white margin (245). The first has 1 % at the bottom; its own dark
// edge at the top, 6 px, was cut off for a margin as wide. The second has 30 % all around, which can be read
// in two ways: the first was taken, an Instax Square at 0.70 and 3.8 mm off, though the second is sure.
TEST(Detection, ASmallCopyInAnOffWhiteMarginKeepsItsEdge) {
    struct Case {
        const char* file;
        std::array<double, 4> card; // left, top, right, bottom
    };
    for (const Case& c : {Case{"margin-off-white-polaroid-600-500-bottom.jpg", {0, 0, 403, 495}},
                          Case{"margin-off-white-polaroid-600-500-wide.jpg", {77, 94, 334, 406}}})
        for (const bool perspective : {false, true}) {
            SCOPED_TRACE(std::string(c.file) + (perspective ? " with perspective correction" : ""));
            const auto r = printsOfSample(c.file, perspective);
            ASSERT_EQ(r.items.size(), 1u);
            EXPECT_EQ(r.items[0].filmTypeId, "polaroid_600");
            EXPECT_GE(r.items[0].confidence, 0.8);
            const auto box = boundsOf(r.items[0].outer);
            EXPECT_NEAR(box.x0, c.card[0], 2.0);
            EXPECT_NEAR(box.y0, c.card[1], 2.0);
            EXPECT_NEAR(box.x1, c.card[2], 2.0);
            EXPECT_NEAR(box.y1, c.card[3], 2.0);
        }
}

// #131 (U147): a real Instax Square in an off-white margin of 1 % that was added on four and on three sides.
// With dark ground beside its paper it was taken for a photo of a table (U142): not returned at all with the
// perspective correction off, and with it on the second was a reading 1 mm off.
TEST(Detection, APrintInAThinAddedMarginIsNoPhotoOfATable) {
    for (const char* file :
         {"margin-thin-off-white-instax-square-520.jpg", "margin-thin-off-white-instax-square-500.jpg"})
        for (const bool perspective : {false, true}) {
            SCOPED_TRACE(std::string(file) + (perspective ? " with perspective correction" : ""));
            const auto r = printsOfSample(file, perspective);
            ASSERT_EQ(r.items.size(), 1u);
            EXPECT_EQ(r.items[0].filmTypeId, "instax_square");
            EXPECT_GE(r.items[0].confidence, 0.6);
        }
    const auto box =
        boundsOf(printsOfSample("margin-thin-off-white-instax-square-500.jpg", true).items[0].outer);
    EXPECT_NEAR(box.x0, 0, 2.0);
    EXPECT_NEAR(box.y0, 5, 2.0);
    EXPECT_NEAR(box.x1, 413, 2.0);
    EXPECT_NEAR(box.y1, 495, 2.0);
}

// #131 (U148): a card that lies turned by 0.3 degrees, cropped out of its photo, in an added dark margin. The
// margin has two ends, the photo's and one further in; for the second the right outline was doubted (0.70).
TEST(Detection, ACardTurnedALittleInADarkMarginStaysSure) {
    for (const bool perspective : {false, true}) {
        SCOPED_TRACE(perspective);
        const auto r = printsOfSample("margin-dark-instax-square-1000.jpg", perspective);
        ASSERT_EQ(r.items.size(), 1u);
        EXPECT_EQ(r.items[0].filmTypeId, "instax_square");
        EXPECT_GE(r.items[0].confidence, 0.8);
        const auto box = boundsOf(r.items[0].outer);
        EXPECT_NEAR(box.x0, 16 + 6, 6);
        EXPECT_NEAR(box.y0, 19 + 6, 6);
        EXPECT_NEAR(box.x1, 829 - 6, 6);
        EXPECT_NEAR(box.y1, 981 - 6, 6);
    }
}

// #131 (U149, U150): the same, turned by 0.6 degrees. Its outline is up to 4 px out in the margin at its
// corners; it was doubted, too. In the last two the photo's ground is nearly as dark as the margin, so that
// only the margin's end further in is measured.
TEST(Detection, ACardTurnedALittleMoreInADarkMarginStaysSure) {
    for (const char* file : {"margin-dark-instax-square-1009.jpg", "margin-dark-instax-square-m2-1000.jpg",
                             "margin-dark-instax-square-m5-1009.jpg"})
        for (const bool perspective : {false, true}) {
            SCOPED_TRACE(std::string(file) + (perspective ? " with perspective correction" : ""));
            const auto r = printsOfSample(file, perspective);
            ASSERT_EQ(r.items.size(), 1u);
            EXPECT_EQ(r.items[0].filmTypeId, "instax_square");
            EXPECT_GE(r.items[0].confidence, 0.8);
        }
}

// #131 (U148): small copies of a print with a wide margin on one side. Its reading was unsure, so the whole
// file stayed the print: an Instax Mini, whose shape it has.
TEST(Detection, AWideMarginOnOneSideIsNoPartOfAnUnsurePrint) {
    struct Case {
        const char* file;
        RectD print;
    };
    for (const Case& c : {Case{"margin-top-white-instax-square-500.jpg", {0, 115, 325, 500}},
                          Case{"margin-left-off-white-instax-square-1000.jpg", {260, 0, 1000, 876}}})
        for (const bool perspective : {false, true}) {
            SCOPED_TRACE(std::string(c.file) + (perspective ? " with perspective correction" : ""));
            const auto r = printsOfSample(c.file, perspective);
            ASSERT_EQ(r.items.size(), 1u);
            EXPECT_EQ(r.items[0].filmTypeId, "instax_square");
            const auto box = boundsOf(r.items[0].outer);
            EXPECT_NEAR(box.x0, c.print.x0, 6);
            EXPECT_NEAR(box.y0, c.print.y0, 6);
            EXPECT_NEAR(box.x1, c.print.x1, 6);
            EXPECT_NEAR(box.y1, c.print.y1, 6);
        }
}

// #167 (U151): a print cropped at the left and the top, whose paper is washed out to one value over the first
// 20 rows. That narrow strip was taken for an added margin, and the unsure box began below it.
TEST(Detection, ANarrowStripOfAnUnsurePrintsPaperIsNoMargin) {
    const auto r = printsOfSample("cropped-instax-square-washed-top-500.jpg");
    ASSERT_EQ(r.items.size(), 1u);
    EXPECT_LT(r.items[0].confidence, 0.8);
    const auto box = boundsOf(r.items[0].outer);
    EXPECT_NEAR(box.y0, 0, 3);
    EXPECT_NEAR(box.y1, 500, 3);
}

// #144 (U140): a scan of four prints, cropped between them. The file was an Instax Mini at 0.48 and a
// Polaroid 600 at 0.55, with the gap between the prints in its "picture".
TEST(Detection, AScanCroppedBetweenItsPrintsIsNotOnePrint) {
    for (const char* file : {"cut-between-four-prints-1000.jpg", "mosaic-0001-between-1000.jpg"})
        for (const bool perspective : {false, true}) {
            SCOPED_TRACE(std::string(file) + (perspective ? " with perspective correction" : ""));
            for (const DetectedItem& it : printsOfSample(file, perspective).items) {
                const auto box = boundsOf(it.outer);
                EXPECT_LT((box.x1 - box.x0) * (box.y1 - box.y0), 0.5 * 1000 * 600) << it.filmTypeId;
            }
        }
    // one print, cropped at the bottom, stays
    EXPECT_EQ(printsOfSample("mosaic-0001-print-bottom4-1000-q88.jpg").items.size(), 1u);
}

// #144 (U142): photos cropped to about a film type's proportions were read as one print: an Instax Square at
// 0.70 (two prints on a bed, one of them cut) and at 0.52 (three on a table, all at an angle).
TEST(Detection, APhotoOfATableIsNotOnePrint) {
    for (const char* file : {"phone-bed-2p-close-bottom35-700.jpg", "phone-bed-2p-close-bottom35-700-q80.jpg",
                             "phone-wood-3p-a-bottom15-800.jpg"})
        for (const bool perspective : {false, true}) {
            SCOPED_TRACE(std::string(file) + (perspective ? " with perspective correction" : ""));
            for (const DetectedItem& it : printsOfSample(file, perspective).items) {
                const auto box = boundsOf(it.outer);
                EXPECT_LT((box.x1 - box.x0) * (box.y1 - box.y0), 0.6 * 700 * 600) << it.filmTypeId;
            }
        }
    // The search at any angle is asked about such a photo, too, and the notice says what it saw.
    const auto table = printsOfSample("phone-wood-3p-a-bottom15-800.jpg");
    EXPECT_TRUE(std::any_of(table.warnings.begin(), table.warnings.end(),
                            [](const std::string& w) { return w.rfind("prints_at_an_angle", 0) == 0; }));
    // prints without a clear picture whose paper is at three sides, or at all four, stay
    EXPECT_EQ(printsOfSample("cropped-polaroid-600-top6-600.jpg").items.size(), 1u);
}

// #144 (U143): the same photo of two prints on a bed: with the perspective correction on, the whole print in
// it was not returned, since the file itself had been taken for one print of 0.70.
TEST(Detection, APrintInAPhotoTakenForOnePrintIsFound) {
    const auto r = printsOfSample("phone-bed-2p-close-bottom35-700.jpg", true);
    ASSERT_EQ(r.items.size(), 1u);
    EXPECT_EQ(r.items[0].filmTypeId, "polaroid_600");
    const auto box = boundsOf(r.items[0].outer);
    EXPECT_NEAR(box.x0, 112, 12);
    EXPECT_NEAR(box.y0, 42, 12);
    EXPECT_NEAR(box.x1, 620, 12);
    EXPECT_NEAR(box.y1, 458, 12);
}

// #144 (U143): a dark window in the picture of a print cut by the photo was an Instax Mini at 0.80. Beside
// the whole Polaroid 600 on the same table it is 10 mm too narrow for one.
TEST(Detection, OfTwoPrintsOnATableThatDoNotFitTheSmallerIsInDoubt) {
    const auto r = printsOfSample("phone-wood-3p-b-bottom38-1000.jpg", true);
    size_t sure = 0;
    for (const DetectedItem& it : r.items) {
        if (it.confidence < 0.8) continue;
        ++sure;
        EXPECT_EQ(it.filmTypeId, "polaroid_600");
    }
    EXPECT_EQ(sure, 1u);

    // a Polaroid 600 and an Instax Mini straight from above, 5 px for 1 mm
    const SizeI photo{1600, 1200};
    const auto card = [](double x, double y, const char* type, double w, double h) {
        DetectedItem it;
        it.filmTypeId = type;
        it.confidence = 0.8;
        it.outer = Shape::fromQuad(Quad{{Vec2{x, y}, Vec2{x + w, y}, Vec2{x + w, y + h}, Vec2{x, y + h}}});
        return it;
    };
    const FilmType *p = findFilmType("polaroid_600"), *m = findFilmType("instax_mini");
    const auto large = card(100, 100, "polaroid_600", 5 * p->widthMm, 5 * p->heightMm);
    const auto right =
        detail::offOnOneTable(large, card(900, 300, "instax_mini", 5 * m->widthMm, 5 * m->heightMm), photo);
    const auto narrow = detail::offOnOneTable(
        large, card(900, 300, "instax_mini", 5 * (m->widthMm - 10), 5 * m->heightMm), photo);
    ASSERT_TRUE(right && narrow);
    EXPECT_LT(*right, 0.1);
    EXPECT_GT(*narrow, *right + 1);
}

// #131 (U139): paper one to four levels off the off-white margin around it. The greatest step was the
// picture's side (an Instax Mini, 1 to 3 mm off) or lay where a pale rim of the paper ends (1 mm off).
TEST(Detection, PaperAsPaleAsItsMarginBeginsAtItsOwnSide) {
    struct Case {
        const char* file;
        const char* type;
        std::array<double, 4> card; // left, top, right, bottom
        double cardMm;              // its longer side
    };
    for (const Case& c :
         {Case{"margin-off-white-instax-mini-500.jpg", "instax_mini", {14.2, 14.2, 314.5, 485.8}, 86},
          Case{"margin-off-white-instax-mini-1000.jpg", "instax_mini", {9.8, 9.8, 634.1, 990.2}, 86},
          Case{"margin-off-white-instax-mini-1000-b.jpg", "instax_mini", {0.0, 187.5, 398.0, 812.5}, 86},
          Case{"margin-off-white-polaroid-600-1300-rim.jpg", "polaroid_600", {150, 150, 973, 1150}, 107},
          Case{"margin-off-white-polaroid-600-500-rim.jpg", "polaroid_600", {0.0, 4.9, 401.2, 495.1}, 107}}) {
        SCOPED_TRACE(c.file);
        const auto r = printsOfSample(c.file);
        ASSERT_EQ(r.items.size(), 1u);
        EXPECT_EQ(r.items[0].filmTypeId, c.type);
        EXPECT_GE(r.items[0].confidence, 0.8);
        const auto box = boundsOf(r.items[0].outer);
        const double most = 0.5 * (c.card[3] - c.card[1]) / c.cardMm; // half a millimetre
        EXPECT_NEAR(box.x0, c.card[0], most);
        EXPECT_NEAR(box.y0, c.card[1], most);
        EXPECT_NEAR(box.x1, c.card[2], most);
        EXPECT_NEAR(box.y1, c.card[3], most);
    }
}

// #131 (U131): a print that was sure although its outline did not end where the added margin does: the lower
// side seen at an angle, 19 mm off, with the perspective correction on; an Instax Square whose sides had no
// Instax Square's proportions; a side 4 mm out in the margin.
TEST(Detection, ASurePrintEndsWhereItsMarginDoes) {
    struct Case {
        const char* file;
        double confidence;
        std::array<double, 4> card; // left, top, right, bottom
    };
    for (const Case& c : {Case{"margin-all-polaroid-600-800.jpg", 0.8, {117.8, 117.8, 682.2, 582.4}},
                          Case{"margin-all-polaroid-600-800-b.jpg", 0.7, {138.3, 138.3, 565.8, 661.7}},
                          Case{"margin-all-polaroid-600-800-c.jpg", 0.8, {69.8, 69.8, 608.0, 730.2}}})
        for (const bool perspective : {false, true}) {
            SCOPED_TRACE(std::string(c.file) + (perspective ? " with perspective correction" : ""));
            const auto r = printsOfSample(c.file, perspective);
            ASSERT_EQ(r.items.size(), 1u);
            EXPECT_EQ(r.items[0].filmTypeId, "polaroid_600");
            EXPECT_GE(r.items[0].confidence, c.confidence);
            const auto box = boundsOf(r.items[0].outer);
            EXPECT_NEAR(box.x0, c.card[0], 5.0);
            EXPECT_NEAR(box.y0, c.card[1], 5.0);
            EXPECT_NEAR(box.x1, c.card[2], 5.0);
            EXPECT_NEAR(box.y1, c.card[3], 5.0);
        }
    // the margin is around a photo in which the print lies turned: its own outline stays
    const auto turned = printsOfSample("raf-7435-margin-grey-1000.jpg");
    ASSERT_EQ(turned.items.size(), 1u);
    for (const Vec2 c : {Vec2{103, 79}, Vec2{821, 99}, Vec2{797, 943}, Vec2{79, 923}}) {
        const auto& q = turned.items[0].outer.quad.p;
        EXPECT_TRUE(std::any_of(q.begin(), q.end(), [&](const Vec2& v) { return norm(v - c) < 5; }))
            << c.x << ", " << c.y;
    }
}

// #115, #116 (U126): what the search at any angle sees straight on is used with the perspective correction
// off too: a white card on a white cloth, of which only the picture was found, and a card of one colour on a
// blurred ground, whose margins the first reading could not tell apart (an Instax Square then, at 0.70).
TEST(Detection, AWholeCardSeenStraightOnTakesThePlaceOfAnUnclearReading) {
    struct Case {
        const char* file;
        double confidence;
        std::array<Vec2, 4> card;
    };
    for (const Case& c : {Case{"made-white-card-on-cloth-1500.jpg",
                               0.6,
                               {Vec2{181.9, 435.2}, {1281.5, 440.8}, {1271.5, 1772.8}, {178.2, 1767.1}}},
                          Case{"made-coloured-card-1600.jpg",
                               0.8,
                               {Vec2{141.7, 165.3}, {1181.7, 170.7}, {1175.0, 1434.7}, {135.0, 1429.3}}}})
        for (const bool perspective : {false, true}) {
            SCOPED_TRACE(std::string(c.file) + (perspective ? " with perspective correction" : ""));
            const auto r = printsOfSample(c.file, perspective);
            ASSERT_EQ(r.items.size(), 1u);
            const DetectedItem& it = r.items[0];
            EXPECT_EQ(it.filmTypeId, "polaroid_600");
            EXPECT_GE(it.confidence, c.confidence);
            ASSERT_EQ(it.outer.kind, ShapeKind::quad);
            for (const Vec2& corner : c.card) {
                double off = 1e9;
                for (const Vec2& p : it.outer.quad.p)
                    off = std::min(off, norm(p - corner));
                EXPECT_LE(off, 10.0) << corner.x << ", " << corner.y; // 1 % of the card's width
            }
        }
}

// #167 (U133): a Polaroid 600 cropped at the top and bottom, in whose picture a small print lies: nothing
// clear was found, and the small print became the reading of the whole file, at 0.80.
TEST(Detection, ASmallPrintInAPictureIsNotTheReadingOfTheFile) {
    const auto r = printsOfSample("cropped-polaroid-600-small-print-1702.jpg");
    for (const DetectedItem& it : r.items)
        EXPECT_GT(area(it.outer), 0.5 * 1634 * 1702) << it.filmTypeId << " " << it.confidence;
}

// #167 (U133): a photo of an Instax Wide whose picture was taken for an Instax Mini (0.64), which has the
// same shape. The picture may sit a little lower on the card than the type table has it.
TEST(Detection, AnInstaxWideIsFoundAroundItsPicture) {
    for (const bool perspective : {false, true}) {
        SCOPED_TRACE(perspective ? "with perspective correction" : "without");
        const auto r = printsOfSample("made-instax-wide-uneven-ground-1200.jpg", perspective);
        ASSERT_EQ(r.items.size(), 1u);
        EXPECT_EQ(r.items[0].filmTypeId, "instax_wide");
        EXPECT_GE(r.items[0].confidence, 0.8);
        const auto box = boundsOf(r.items[0].outer);
        EXPECT_NEAR(box.x0, 150.0, 6.0);
        EXPECT_NEAR(box.y0, 51.0, 6.0);
        EXPECT_NEAR(box.x1, 1050.0, 6.0);
        EXPECT_NEAR(box.y1, 768.0, 6.0);
    }
}

// #167 (U137): the same with the perspective correction. What the search for upright cards took for an Instax
// Mini gives way to the Instax Wide around it, which the search at any angle has read with its picture.
TEST(Detection, ThePictureOfAnInstaxWideGivesWayToItsCard) {
    const auto box = [](double x0, double y0, double x1, double y1) {
        return Shape::fromQuad(Quad{{Vec2{x0, y0}, Vec2{x1, y0}, Vec2{x1, y1}, Vec2{x0, y1}}});
    };
    const auto item = [&](const char* type, double confidence, Shape outer, Shape inner,
                          std::vector<std::string> reasons = {}) {
        DetectedItem it;
        it.filmTypeId = type;
        it.confidence = confidence;
        it.outer = std::move(outer);
        it.inner = std::move(inner);
        it.reasons = std::move(reasons);
        return it;
    };
    // 108 x 86 mm and 99 x 62 mm at 8 px/mm
    const Shape card = box(100, 100, 964, 788), picture = box(136, 156, 928, 652);
    const auto taken = [&](DetectedItem flat, DetectedItem wide, bool tagged = false) {
        std::vector<DetectedItem> items{std::move(flat)}, cards{std::move(wide)};
        detail::takeCardsAtAnAngle(items, std::move(cards), tagged);
        EXPECT_EQ(items.size(), 1u);
        return items[0].filmTypeId == "instax_wide";
    };
    const DetectedItem mini =
        item("instax_mini", 0.72, picture, box(200, 200, 800, 600), {"inner_prior_fallback"});
    EXPECT_TRUE(taken(mini, item("instax_wide", 0.6, card, picture)));
    // not without the evidence: a card whose own picture was only placed, or a print with a picture of its
    // own
    EXPECT_FALSE(taken(mini, item("instax_wide", 0.6, card, picture, {"inner_prior_fallback"})));
    EXPECT_FALSE(taken(item("instax_mini", 0.72, picture, box(200, 200, 800, 600)),
                       item("instax_wide", 0.6, card, picture)));
    // an outline that ends at two sides of the picture: equally sure, but only the card shows its picture
    const DetectedItem part =
        item("instax_mini", 0.8, box(100, 100, 928, 652), box(136, 156, 760, 590), {"inner_prior_fallback"});
    EXPECT_TRUE(taken(part, item("instax_wide", 0.8, card, picture)));
    EXPECT_FALSE(taken(part, item("instax_wide", 0.8, card, picture), true));
    EXPECT_FALSE(taken(part, item("instax_wide", 0.7, card, picture)));
}

// #167 (U141): a small thing of 0.60 in the picture of a cropped print was all that was left when both
// searches were merged, although the file had been read as one print.
TEST(Detection, ASmallThingIsNotLeftInThePlaceOfTheFile) {
    const auto item = [](const char* type, double confidence, double x0, double y0, double x1, double y1,
                         std::vector<std::string> reasons = {}) {
        DetectedItem it;
        it.filmTypeId = type;
        it.confidence = confidence;
        it.outer = Shape::fromQuad(Quad{{Vec2{x0, y0}, Vec2{x1, y0}, Vec2{x1, y1}, Vec2{x0, y1}}});
        it.inner = it.outer;
        it.reasons = std::move(reasons);
        return it;
    };
    const SizeI file{2000, 2500};
    const DetectedItem whole = item("polaroid_600", 0.4, 0, 0, 2000, 2500, {"print_fills_scan"}),
                       small = item("instax_mini", 0.6, 700, 1300, 930, 1670);
    const auto left = [&](std::vector<DetectedItem> items, const std::vector<DetectedItem>& upright) {
        detail::doubtWhatIsLeftAlone(items, upright, file);
        return items;
    };
    ASSERT_EQ(left({small}, {whole}).size(), 1u);
    EXPECT_EQ(left({small}, {whole})[0].filmTypeId, "polaroid_600");
    EXPECT_DOUBLE_EQ(left({small}, {whole})[0].confidence, 0.4);
    EXPECT_DOUBLE_EQ(left({small}, {})[0].confidence, 0.45); // a hint: a small print in a wide photo?
    DetectedItem sure = small;
    sure.confidence = 0.8;
    EXPECT_EQ(left({sure}, {whole})[0].filmTypeId, "instax_mini");
    const DetectedItem large = item("instax_mini", 0.6, 300, 300, 1300, 1900);
    EXPECT_EQ(left({small, large}, {whole}).size(), 2u);
}

// #167 (U137): with the perspective correction, a small card read at 0.55 in the picture of a cropped print
// is not the reading of the file, which the search for upright cards takes for one print. A small print that
// lies alone in a wide photo is read just like that; it stays, as a hint.
TEST(Detection, AnUnsureSmallCardAloneIsAHintWithThePerspectiveOption) {
    const auto cropped = printsOfSample("cropped-polaroid-600-small-card-1646.jpg", true);
    ASSERT_EQ(cropped.items.size(), 1u);
    EXPECT_GT(area(cropped.items[0].outer), 0.9 * 1646 * 1869);
    EXPECT_LT(cropped.items[0].confidence, 0.5);

    const auto wide = printsOfSample("made-one-small-print-2000.jpg", true);
    ASSERT_EQ(wide.items.size(), 1u);
    EXPECT_EQ(wide.items[0].filmTypeId, "polaroid_600");
    EXPECT_LT(wide.items[0].confidence, 0.5);
    const Vec2 middle = centroid(wide.items[0].outer);
    EXPECT_NEAR(middle.x, 647.5, 4.0);
    EXPECT_NEAR(middle.y, 560.0, 4.0);
}

// #127 (U138): a small copy of a cropped Instax Square is a Polaroid 600 of 0.70, whose card has nearly the
// same shape. The picture's box told them apart, and it is doubted: then the type is uncertain, too.
TEST(Detection, ASmallCopyWithADoubtedPictureHasAnUncertainType) {
    const auto r = printsOfSample("made-instax-square-cropped-320.jpg");
    ASSERT_EQ(r.items.size(), 1u);
    const DetectedItem& it = r.items[0];
    EXPECT_LE(it.confidence, 0.7);
    EXPECT_TRUE(it.filmTypeId == "instax_square" ||
                std::count(it.reasons.begin(), it.reasons.end(), "film_type_uncertain") == 1);
}

// U126: twelve white cards on a table, turned by up to 9 degrees: the first reading runs their shadows and
// the grain of the wood together and gave eight things without a frame, none above 0.40. Each card is seen
// straight on.
TEST(Detection, ManyCardsOnATableAreFoundWithoutThePerspectiveOption) {
    const std::vector<std::array<Vec2, 4>> cards{
        {Vec2{98.2, 67.7}, {395.2, 92.4}, {365.2, 453.1}, {68.2, 428.5}},
        {Vec2{585.9, 71.3}, {883.9, 66.5}, {889.6, 428.5}, {591.6, 433.2}},
        {Vec2{1086.8, 98.1}, {1382.3, 60.2}, {1428.4, 419.2}, {1132.8, 457.2}},
        {Vec2{73.6, 582.3}, {371.6, 576.0}, {379.2, 937.9}, {81.3, 944.2}},
        {Vec2{611.0, 556.6}, {909.0, 551.5}, {915.2, 913.5}, {617.2, 918.6}},
        {Vec2{1138.8, 541.9}, {1433.9, 583.4}, {1383.4, 941.9}, {1088.3, 900.3}},
        {Vec2{95.8, 1079.1}, {390.5, 1034.8}, {444.3, 1392.8}, {149.6, 1437.0}},
        {Vec2{596.4, 1087.9}, {894.2, 1076.7}, {907.7, 1438.5}, {609.9, 1449.6}},
        {Vec2{1061.8, 1090.6}, {1356.5, 1046.7}, {1409.9, 1404.7}, {1115.1, 1448.7}},
        {Vec2{86.8, 1567.3}, {384.8, 1566.9}, {385.3, 1928.9}, {87.3, 1929.3}},
        {Vec2{572.3, 1574.8}, {869.1, 1548.5}, {901.0, 1909.1}, {604.2, 1935.4}},
        {Vec2{1073.6, 1587.0}, {1368.2, 1542.4}, {1422.4, 1900.3}, {1127.8, 1945.0}}};
    const auto r = printsOfSample("made-table-12-cards-2000.jpg");
    EXPECT_EQ(r.items.size(), cards.size());
    for (const auto& card : cards) {
        const auto close = [&](const DetectedItem& it) {
            return it.filmTypeId == "polaroid_600" && it.confidence >= 0.8 &&
                   it.outer.kind == ShapeKind::quad &&
                   std::all_of(card.begin(), card.end(), [&](const Vec2& corner) {
                       return std::any_of(it.outer.quad.p.begin(), it.outer.quad.p.end(),
                                          [&](const Vec2& p) { return norm(p - corner) < 6.0; });
                   });
        };
        EXPECT_EQ(std::count_if(r.items.begin(), r.items.end(), close), 1) << card[0].x << ", " << card[0].y;
    }
}

// U129: cards on a table of which the first reading saw only some, without the perspective option. On the
// wood two cards were sure and two were hints of 0.05; on the dark cloth all six were Instax Squares, three
// of them at 1.00, as two pictures of six were no majority; on the red cloth a side of one lay on its shadow,
// at 0.80.
TEST(Detection, CardsBesideClearOnesAreFoundWithoutThePerspectiveOption) {
    using Cards = std::vector<std::array<Vec2, 4>>;
    const std::vector<std::pair<const char*, Cards>> photos{
        {"made-table-4-cards-wood-1200.jpg",
         {{Vec2{194.7, 36.0}, {480.5, 78.6}, {428.8, 425.8}, {142.9, 383.2}},
          {Vec2{778.9, 39.0}, {1067.2, 58.1}, {1044.0, 408.3}, {755.7, 389.2}},
          {Vec2{154.4, 488.9}, {443.3, 496.3}, {434.3, 847.2}, {145.4, 839.8}},
          {Vec2{769.3, 482.9}, {1056.5, 515.0}, {1017.5, 863.8}, {730.3, 831.7}}}},
        {"made-table-6-cards-dark-1200.jpg",
         {{Vec2{119.4, 29.4}, {377.4, 52.4}, {349.5, 366.1}, {91.6, 343.2}},
          {Vec2{571.0, 23.7}, {828.1, 55.7}, {789.2, 368.2}, {532.1, 336.3}},
          {Vec2{108.8, 425.6}, {367.2, 443.7}, {345.2, 757.9}, {86.8, 739.9}},
          {Vec2{550.5, 451.6}, {808.6, 430.6}, {834.2, 744.5}, {576.1, 765.5}},
          {Vec2{100.2, 837.5}, {359.1, 844.6}, {350.4, 1159.5}, {91.5, 1152.3}},
          {Vec2{542.2, 850.2}, {799.1, 817.4}, {839.0, 1129.8}, {582.1, 1162.6}}}},
        {"made-table-4-cards-red-1200.jpg",
         {{Vec2{58.8, 68.5}, {419.0, 92.7}, {389.5, 529.7}, {29.3, 505.5}},
          {Vec2{535.8, 52.6}, {893.6, 100.9}, {835.0, 534.9}, {477.2, 486.7}},
          {Vec2{19.1, 700.1}, {378.0, 660.9}, {425.5, 1096.3}, {66.6, 1135.5}},
          {Vec2{494.1, 702.5}, {854.4, 680.0}, {881.7, 1117.2}, {521.4, 1139.7}}}}};
    for (const auto& [name, cards] : photos) {
        const auto r = printsOfSample(name);
        EXPECT_EQ(r.items.size(), cards.size()) << name;
        for (const auto& card : cards) {
            const auto close = [&](const DetectedItem& it) {
                return it.filmTypeId == "polaroid_600" && it.confidence >= 0.7 &&
                       it.outer.kind == ShapeKind::quad &&
                       std::all_of(card.begin(), card.end(), [&](const Vec2& corner) {
                           return std::any_of(it.outer.quad.p.begin(), it.outer.quad.p.end(),
                                              [&](const Vec2& p) { return norm(p - corner) < 6.0; });
                       });
            };
            EXPECT_EQ(std::count_if(r.items.begin(), r.items.end(), close), 1)
                << name << " " << card[0].x << ", " << card[0].y;
        }
        // the resolution is the one at which these cards are Polaroid 600 (88 mm wide)
        EXPECT_NEAR(r.dpiUsed, norm(cards[0][1] - cards[0][0]) / 88.0 * 25.4, 0.02 * r.dpiUsed) << name;
    }
}

namespace {
using KnownPrints = std::vector<std::pair<const char*, std::array<Vec2, 4>>>;
/// Every known print is found once: its film type, its corners within 3 % of its width (at least `sure`), and
/// nothing else is found.
void expectPrints(const char* name, const KnownPrints& known, double sure) {
    const auto r = printsOfSample(name);
    EXPECT_EQ(r.items.size(), known.size()) << name;
    for (const auto& print : known) {
        const auto& type = print.first;
        const auto& corners = print.second;
        const double within = 0.03 * norm(corners[1] - corners[0]);
        const auto close = [&](const DetectedItem& it) {
            return it.filmTypeId == type && it.confidence >= sure && it.outer.kind == ShapeKind::quad &&
                   std::all_of(corners.begin(), corners.end(), [&](const Vec2& corner) {
                       return std::any_of(it.outer.quad.p.begin(), it.outer.quad.p.end(),
                                          [&](const Vec2& p) { return norm(p - corner) < within; });
                   });
        };
        EXPECT_EQ(std::count_if(r.items.begin(), r.items.end(), close), 1)
            << name << " " << type << " at " << corners[0].x << ", " << corners[0].y;
    }
    EXPECT_TRUE(std::none_of(r.warnings.begin(), r.warnings.end(), [](const std::string& w) {
        return w.rfind("possible_missed", 0) == 0;
    })) << name;
}
} // namespace

// U154 (#145): three prints on a grey table. Small patches of the table's grain hung on two of them in the
// mask, and a side of each lay out on the table, 12 % of the width for one: an Instax Square of 0.70, and a
// Polaroid 600 that was an Instax Wide.
TEST(Detection, APatchOfTheTableDoesNotMoveAPrintsSide) {
    expectPrints("made-table-3-cards-grey-1400.jpg",
                 {{"instax_square", {Vec2{138.3, 152.3}, {469.4, 125.0}, {511.0, 529.5}, {163.5, 558.2}}},
                  {"instax_square", {Vec2{835.0, 168.4}, {1166.4, 144.6}, {1203.8, 549.5}, {856.0, 574.6}}},
                  {"polaroid_600", {Vec2{106.9, 820.5}, {508.9, 763.7}, {589.6, 1263.0}, {167.7, 1322.6}}}},
                 0.8);
}

// U154: whole prints 1 to 4 mm from the border of a scan at 1200 dpi (cuts of the mosaic scan, full size).
// The strip of shaded lid between print and border hangs on the print in the mask. Taken off as a bump, it
// left the side 1 to 2 mm out at 0.80 (first file); and where the paper ended 2 mm inside the pass's side,
// the profiles that began at the edge itself pushed the measured side out (second file, also before U154).
TEST(Detection, AShadedStripAtTheBorderDoesNotMoveThePrintsSide) {
    for (const auto& [name, left] : {std::pair{"mosaic-0001-beside-the-border-1200dpi.jpg", 5180.0},
                                     std::pair{"mosaic-0001-beside-the-border-1200dpi-2.jpg", 5230.0}}) {
        const auto r = printsOfSample(name);
        ASSERT_EQ(r.items.size(), 1u) << name;
        EXPECT_EQ(r.items[0].filmTypeId, "polaroid_600") << name;
        ASSERT_EQ(r.items[0].outer.kind, ShapeKind::quad) << name;
        const Vec2 top = r.items[0].outer.quad.p[1], bottom = r.items[0].outer.quad.p[2];
        for (const double y : {300.0, 4900.0}) {
            const double x = top.x + (bottom.x - top.x) * (y - top.y) / (bottom.y - top.y);
            const double paper = 9483 - left + (9613 - 9483) * (y - 110) / (5217 - 110);
            EXPECT_NEAR(x, paper, 24) << name << " at " << y; // half a millimetre
        }
    }
}

// U155: the same two cuts, saved as JPEG at quality 76. The print's shade on the lid is 3 mm wide below it
// and counts as a part of the print in the pass, whose lower side lay so far out that its profiles hardly
// reached the paper: the side was 3 mm out at 0.80. The paper's corners are measured in the scan's pixels.
TEST(Detection, AWideShadeIsNotPartOfThePrintInAJpeg) {
    for (const auto& [name, left] : {std::pair{"mosaic-0001-beside-the-border-1200dpi.jpg", 5180.0},
                                     std::pair{"mosaic-0001-beside-the-border-1200dpi-2.jpg", 5230.0}}) {
        const auto r = printsOfSample(name);
        ASSERT_EQ(r.items.size(), 1u) << name;
        ASSERT_EQ(r.items[0].outer.kind, ShapeKind::quad) << name;
        const std::array<Vec2, 4> paper{Vec2{5293.3 - left, 270.0}, Vec2{9467.9 - left, 134.5},
                                        Vec2{9602.8 - left, 5207.9}, Vec2{5433.1 - left, 5342.7}};
        const Quad& q = r.items[0].outer.quad;
        for (size_t s = 0; s < 4; ++s) {
            const Line side{paper[s], normalized(paper[(s + 1) % 4] - paper[s])};
            for (const Vec2& corner : {q.p[s], q.p[(s + 1) % 4]}) {
                const double out = -signedDistance(side, corner) / 1200 * 25.4; // mm
                EXPECT_GT(out, -0.1) << name << " side " << s;
                EXPECT_LT(out, 0.6) << name << " side " << s;
            }
        }
    }
}

// U157: one print with a white margin on one side. Read with the margin, it is an unsure print that fills the
// file, and U154 then looked for whole cards at any angle, twice, which took most of the time and found none.
TEST(Detection, OnePictureThatCoversTheFileAsksForNoOtherPrints) {
    const detail::GroundWork before = detail::groundWork();
    const auto r = printsOfSample("polaroid-73-right-margin-1000.jpg");
    ASSERT_EQ(r.items.size(), 1u);
    EXPECT_EQ(r.items[0].filmTypeId, "polaroid_600");
    EXPECT_GE(r.items[0].confidence, 0.8);
    EXPECT_LE(detail::groundWork().stages - before.stages, 5u); // (7 with the two searches)
}

// U157: the rule by itself: pictures darker than the paper around them.
TEST(Detection, OnePictureCoversMostOfThePhoto) {
    const auto lab = [](std::initializer_list<std::array<int64_t, 4>> pictures, float picture) {
        detail::LabImage l;
        l.w = 800;
        l.h = 1000;
        for (int64_t y = 0; y < l.h; ++y)
            for (int64_t x = 0; x < l.w; ++x) {
                const bool in = std::any_of(pictures.begin(), pictures.end(), [&](const auto& p) {
                    return x >= p[0] && x < p[2] && y >= p[1] && y < p[3];
                });
                l.v.insert(l.v.end(), {in ? picture : x > 760 ? 97.0f : 88.0f, 0.0f, 0.0f});
            }
        return l;
    };
    EXPECT_TRUE(detail::onePictureCoversMost(lab({{50, 60, 720, 740}}, 40)));
    EXPECT_TRUE(detail::onePictureCoversMost(lab({{50, 60, 720, 740}}, 80))); // a light one
    EXPECT_FALSE(detail::onePictureCoversMost(lab({}, 40)));
    EXPECT_FALSE(detail::onePictureCoversMost(lab({{50, 60, 720, 400}}, 40))); // room for another
    EXPECT_FALSE(detail::onePictureCoversMost(
        lab({{40, 40, 360, 360}, {420, 40, 740, 360}, {40, 540, 360, 860}, {420, 540, 740, 860}}, 40)));
}

// U156: the same scan at 300 dpi. A thin dark line lies along the paper; where it is faint, a profile goes on
// to the shade 4 to 8 px further out, and a few of these moved whole sides out to 1 mm.
TEST(Detection, AFaintDarkLineAlongThePaperKeepsTheSideAtThePaper) {
    const std::array<std::array<Vec2, 4>, 4> papers{{
        {Vec2{105.9, 153.8}, Vec2{1150.2, 115.0}, Vec2{1193.4, 1383.3}, Vec2{147.5, 1422.5}},
        {Vec2{1296.5, 95.8}, Vec2{2343.8, 65.0}, Vec2{2373.8, 1334.3}, Vec2{1329.6, 1365.2}},
        {Vec2{163.8, 1583.2}, Vec2{1208.8, 1546.1}, Vec2{1249.8, 2814.4}, Vec2{202.9, 2852.7}},
        {Vec2{1323.3, 1542.5}, Vec2{2367.0, 1508.6}, Vec2{2400.7, 2777.0}, Vec2{1358.3, 2810.7}},
    }};
    const auto r = printsOfSample("mosaic-0001-300dpi.jpg");
    ASSERT_EQ(r.items.size(), 4u);
    for (const auto& paper : papers) {
        const auto it = std::min_element(r.items.begin(), r.items.end(), [&](const auto& x, const auto& y) {
            return norm(x.outer.quad.p[0] - paper[0]) < norm(y.outer.quad.p[0] - paper[0]);
        });
        ASSERT_EQ(it->outer.kind, ShapeKind::quad);
        for (size_t s = 0; s < 4; ++s) {
            const Line side{paper[s], normalized(paper[(s + 1) % 4] - paper[s])};
            for (const Vec2& corner : {it->outer.quad.p[s], it->outer.quad.p[(s + 1) % 4]}) {
                const double out = -signedDistance(side, corner) / 300 * 25.4; // mm
                EXPECT_GT(out, -0.1) << "print at " << paper[0].x << "," << paper[0].y << " side " << s;
                EXPECT_LT(out, 0.75) << "print at " << paper[0].x << "," << paper[0].y << " side " << s;
            }
        }
    }
}

// U156: the rule by itself, on profiles of 60 samples; the paper lies from sample 31 on.
TEST(Detection, ThePaperEndsAtTheDarkLineBeforeTheShade) {
    using fk::detail::ProfileSample;
    const auto end = [](const std::function<double(int)>& lightness, double edge) {
        std::vector<ProfileSample> s;
        for (int i = 0; i < 60; ++i) {
            const auto v = static_cast<float>(lightness(i));
            s.push_back({{v, v, v}, static_cast<float>(i), false});
        }
        return fk::detail::endAtTheDarkLine(s.data(), 60, edge, 30.0, 4.0, 300 / 25.4, {0.86, 0.86, 0.86});
    };
    // a shade that rises from the line to the lid: the paper ends at the line
    const auto shade = [](int i) { return i > 30 ? 0.86 : i > 28 ? 0.82 : 0.82 + 0.008 * (28 - i); };
    EXPECT_NEAR(end(shade, 22.0), 30.5, 1.0);
    // a pencil line on the paper, which goes on behind it
    const auto pencil = [](int i) { return i > 30 || (i > 20 && i < 28) ? 0.86 : i >= 28 ? 0.82 : 0.95; };
    EXPECT_DOUBLE_EQ(end(pencil, 20.0), 20.0);
    // no line, or a lid darker than the paper
    EXPECT_DOUBLE_EQ(end([](int i) { return i > 22 ? 0.86 : 0.95; }, 22.0), 22.0);
    EXPECT_DOUBLE_EQ(end([&](int i) { return i < 20 ? 0.3 : shade(i); }, 22.0), 22.0);
    // paper that darkens slowly toward its edge ends beside the darkest place, not where it begins to darken
    const auto rolled = [&](int i) { return i > 30 && i < 37 ? 0.86 - 0.005 * (37 - i) : shade(i); };
    EXPECT_NEAR(end(rolled, 22.0), 30.0, 1.5);
}

// U154: white cards on an off-white lid. One of four was found, at 0.80, with a notice that three may be
// missing: the search for cards at any angle sees them, and was not asked.
TEST(Detection, PrintsThatMayBeMissingAreLookedForAsCards) {
    expectPrints("made-lid-4-squares-1000.jpg",
                 {{"instax_square", {Vec2{68.4, 84.3}, {355.6, 84.0}, {356.0, 427.1}, {68.7, 427.4}}},
                  {"instax_square", {Vec2{475.4, 77.4}, {762.6, 70.2}, {771.3, 413.2}, {484.1, 420.4}}},
                  {"instax_square", {Vec2{57.0, 584.8}, {344.2, 586.6}, {342.1, 929.6}, {54.9, 927.8}}},
                  {"instax_square", {Vec2{482.7, 582.1}, {769.8, 589.6}, {760.9, 932.6}, {473.8, 925.1}}}},
                 0.6);
}

// U154: the same lid in a scan whose resolution is right (208 dpi). Both prints were hints of 0.06 around
// their pictures; without the tag they were found.
TEST(Detection, PalePrintsInATaggedScanAreLookedForAsCards) {
    expectPrints("made-lid-2-prints-tagged-1600.jpg",
                 {{"polaroid_600", {Vec2{38.2, 159.3}, {760.0, 143.1}, {779.7, 1020.9}, {57.9, 1037.1}}},
                  {"polaroid_600", {Vec2{839.5, 131.8}, {1561.4, 141.5}, {1549.7, 1019.4}, {827.7, 1009.7}}}},
                 0.6);
}

// U154: the shade around a print on a white lid, 2 px of half a millimetre at 99 dpi: the Polaroid 600 was
// sure (0.80) with its sides 11 px out in the shade.
TEST(Detection, AShadeInASmallScanIsNotPartOfThePrint) {
    expectPrints("made-lid-3-prints-shade-1000.jpg",
                 {{"instax_square", {Vec2{93.0, 83.4}, {371.4, 86.1}, {368.2, 418.5}, {89.8, 415.8}}},
                  {"polaroid_600", {Vec2{551.2, 46.2}, {891.6, 43.3}, {895.1, 456.8}, {554.8, 459.8}}},
                  {"instax_square", {Vec2{102.3, 576.5}, {380.7, 581.0}, {375.2, 913.4}, {96.9, 908.8}}}},
                 0.6);
}

// U154: the rules with made-up items.
TEST(Detection, CardsThatWereLeftOutAndTypesWithoutAPicture) {
    const auto item = [](const char* type, double confidence, double x, double y, double w, double h,
                         std::vector<std::string> reasons = {}) {
        DetectedItem it;
        it.filmTypeId = type;
        it.confidence = confidence;
        it.outer = Shape::fromQuad(rectQuad(x, y, x + w, y + h));
        it.inner = Shape::fromQuad(rectQuad(x + 0.08 * w, y + 0.08 * h, x + 0.92 * w, y + 0.8 * h));
        it.reasons = std::move(reasons);
        return it;
    };
    const DetectedItem one = item("polaroid_600", 0.8, 100, 100, 880, 1070),
                       two = item("polaroid_600", 0.6, 1100, 100, 880, 1070),
                       square = item("instax_square", 0.6, 1100, 100, 880, 1051),
                       whole = item("instax_square", 0.55, 0, 0, 2050, 2450, {"print_fills_scan"});
    const auto after = [](std::vector<DetectedItem> items, const std::vector<DetectedItem>& cards, bool out) {
        detail::replacePartsOfPictures(items, cards, out);
        return items;
    };
    EXPECT_EQ(after({one}, {one, two}, false).size(), 1u);
    EXPECT_EQ(after({one}, {one, two}, true).size(), 2u);
    // ... not one of another size than the sure print's resolution gives it
    EXPECT_EQ(after({one}, {item("instax_mini", 0.6, 1100, 100, 880, 1400)}, true).size(), 1u);
    // an unsure print that is the whole file gives way to two cards, not to one, and a sure one to none
    EXPECT_EQ(after({whole}, {one, two}, false).size(), 2u);
    EXPECT_EQ(after({whole}, {two}, false)[0].outer, whole.outer);
    DetectedItem sure = whole;
    sure.confidence = 0.8;
    EXPECT_EQ(after({sure}, {one, two}, false).size(), 1u);

    const auto doubted = [](std::vector<DetectedItem> items) {
        detail::doubtTypesWithoutAPicture(items);
        return items[0].confidence;
    };
    const DetectedItem placed = item("instax_square", 0.9, 100, 100, 720, 860, {"inner_prior_fallback"}),
                       seen = item("instax_square", 0.8, 1100, 100, 720, 860);
    EXPECT_DOUBLE_EQ(doubted({placed, placed}), 0.7);
    EXPECT_DOUBLE_EQ(doubted({placed, seen}), 0.9);
    EXPECT_DOUBLE_EQ(doubted({placed, item("instax_square", 0.8, 1100, 100, 860, 1030)}), 0.7);
    EXPECT_DOUBLE_EQ(
        doubted({item("instax_mini", 0.9, 100, 100, 540, 860, {"inner_prior_fallback"}), placed}),
        0.9); // no other card has that shape
}
