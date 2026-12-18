// U074: the coarse stage of the split search of touching prints was a loop over about 2900 candidate cuts
// that classified every boundary point for every cut. It is now a sweep: per tilt, a point enters one part
// once and leaves the other once, and the hulls grow from step to step. The earlier loop stays in the library
// as the reference, and both must return the same cuts to the last bit: the same list in the same order with
// the same rank, position, tilt and card excess. Any difference would move a split by a pixel or choose
// another cut.
#include <gtest/gtest.h>

#include "detection/cv.hpp"
#include "detection/detect_internal.hpp"

#include <cmath>
#include <numbers>
#include <random>
#include <vector>

using namespace fk;

namespace {

struct Box {
    double cx, cy, w, h, angleDeg;
};

/// Boundary corners of the largest component of a mask made of rotated rectangles, as stage A hands them to
/// the split search.
std::vector<Vec2> blobBoundary(int64_t w, int64_t h, const std::vector<Box>& boxes, std::mt19937& rng,
                               double speckle) {
    cv::Mask m(w, h);
    std::uniform_real_distribution<double> u(0, 1);
    for (const Box& b : boxes) {
        const double a = b.angleDeg * std::numbers::pi / 180, c = std::cos(a), s = std::sin(a);
        for (int64_t y = 0; y < h; ++y)
            for (int64_t x = 0; x < w; ++x) {
                const double dx = static_cast<double>(x) + 0.5 - b.cx,
                             dy = static_cast<double>(y) + 0.5 - b.cy;
                if (std::abs(dx * c + dy * s) <= b.w / 2 && std::abs(-dx * s + dy * c) <= b.h / 2)
                    m.at(x, y) = 1;
            }
    }
    // a ragged outline: single pixels knocked out of and added to the mask
    for (auto& v : m.v)
        if (u(rng) < speckle) v = v ? 0 : 1;
    cv::closeMask(m, 1);
    std::vector<int32_t> labels;
    auto comps = cv::connectedComponents(m, labels);
    const cv::Component* best = nullptr;
    for (const auto& c : comps)
        if (!best || c.area > best->area) best = &c;
    return best ? best->boundaryCorners : std::vector<Vec2>{};
}

void expectSameCuts(const std::vector<Vec2>& pts, double mmpp, const char* what, size_t* cutsSeen) {
    const auto want = detail::splitCoarseCutsForTest(pts, mmpp, true);
    const auto got = detail::splitCoarseCutsForTest(pts, mmpp, false);
    ASSERT_EQ(got.size(), want.size()) << what << ", " << pts.size() << " points";
    for (size_t i = 0; i < want.size(); ++i) {
        ASSERT_EQ(got[i].axis, want[i].axis) << what << " cut " << i;
        ASSERT_EQ(got[i].x, want[i].x) << what << " cut " << i;
        ASSERT_EQ(got[i].phi, want[i].phi) << what << " cut " << i;
        ASSERT_EQ(got[i].key, want[i].key) << what << " cut " << i;
        ASSERT_EQ(got[i].other, want[i].other) << what << " cut " << i;
    }
    *cutsSeen += want.size();
}

} // namespace

TEST(SplitSearch, SweepFindsTheCutsOfTheEarlierSearchBitForBit) {
    std::mt19937 rng(74);
    std::uniform_real_distribution<double> u(-1, 1);
    size_t cuts = 0, blobs = 0, sampled = 0;
    // cards in proxy pixels at 0.25 and 0.4 mm per pixel: Instax Mini 54 × 86, Polaroid 600 88 × 107,
    // Instax Wide 108 × 86 mm
    for (double mmpp : {0.25, 0.4}) {
        const double mini[2] = {54 / mmpp, 86 / mmpp}, pol[2] = {88 / mmpp, 107 / mmpp},
                     wide[2] = {108 / mmpp, 86 / mmpp};
        for (int rep = 0; rep < 3; ++rep) {
            const double t0 = 4 * u(rng), t1 = 4 * u(rng), t2 = 4 * u(rng), off = 12 * u(rng);
            const std::vector<std::vector<Box>> scenes = {
                // two prints side by side, each with its own tilt, the second shifted along the seam
                {{60 + mini[0] / 2, 80 + mini[1] / 2, mini[0], mini[1], t0},
                 {60 + mini[0] * 1.5 - 2, 80 + mini[1] / 2 + off, mini[0], mini[1], t1}},
                // one above the other
                {{80 + pol[0] / 2, 60 + pol[1] / 2, pol[0], pol[1], t0},
                 {80 + pol[0] / 2 + off, 60 + pol[1] * 1.5 - 2, pol[0], pol[1], t1}},
                // three in a row
                {{50 + mini[0] / 2, 70 + mini[1] / 2, mini[0], mini[1], t0},
                 {50 + mini[0] * 1.5 - 2, 70 + mini[1] / 2 + off, mini[0], mini[1], t1},
                 {50 + mini[0] * 2.5 - 4, 70 + mini[1] / 2 - off, mini[0], mini[1], t2}},
                // an L of two different film types (no single straight cut leaves two cards)
                {{70 + wide[0] / 2, 70 + wide[1] / 2, wide[0], wide[1], t0},
                 {70 + mini[0] / 2 + off, 70 + wide[1] + mini[1] / 2 - 3, mini[0], mini[1], t1}},
                // one print alone (nothing to cut: both searches must return nothing, or the same)
                {{90 + pol[0] / 2, 90 + pol[1] / 2, pol[0], pol[1], 10 * t0}},
            };
            for (size_t k = 0; k < scenes.size(); ++k) {
                const int64_t w = static_cast<int64_t>(3.2 * 110 / mmpp),
                              h = static_cast<int64_t>(2.4 * 110 / mmpp);
                const auto pts = blobBoundary(w, h, scenes[k], rng, rep == 2 ? 0.01 : 0.0);
                ASSERT_GE(pts.size(), 8u);
                const std::string what = "scene " + std::to_string(k) + " rep " + std::to_string(rep) +
                                         " at " + std::to_string(mmpp) + " mm/px";
                expectSameCuts(pts, mmpp, what.c_str(), &cuts);
                if (HasFatalFailure()) return;
                ++blobs;
                sampled += pts.size() > 2400 ? 1 : 0;
            }
        }
    }
    EXPECT_EQ(blobs, 30u);
    EXPECT_GT(cuts, 500u);  // the searches did find cuts to compare
    EXPECT_GT(sampled, 5u); // some blobs had more points than the coarse stage looks at (every n-th is taken)
}

TEST(SplitSearch, SweepAgreesOnShapesThatAreNoPrints) {
    // leaves, a horizon, a room: components of any shape reach the split search too
    std::mt19937 rng(75);
    std::uniform_real_distribution<double> u(0, 1);
    size_t cuts = 0;
    for (int rep = 0; rep < 6; ++rep) {
        std::vector<Box> boxes;
        for (int k = 0; k < 9; ++k)
            boxes.push_back(
                {150 + 420 * u(rng), 120 + 300 * u(rng), 60 + 260 * u(rng), 30 + 180 * u(rng), 180 * u(rng)});
        const auto pts = blobBoundary(760, 560, boxes, rng, rep % 2 ? 0.02 : 0.0);
        ASSERT_GE(pts.size(), 8u);
        const std::string what = "random shape " + std::to_string(rep);
        expectSameCuts(pts, rep < 3 ? 0.3 : 0.6, what.c_str(), &cuts);
        if (HasFatalFailure()) return;
    }
    // a blob too small to hold 8 points on each side of any cut, and no points at all
    std::vector<Vec2> tiny = {{0, 0}, {1, 0}, {1, 1}, {0, 1}, {2, 0}, {2, 1}, {3, 0}, {3, 1}, {4, 0}, {4, 1}};
    expectSameCuts(tiny, 0.3, "tiny", &cuts);
    expectSameCuts({}, 0.3, "empty", &cuts);
}
