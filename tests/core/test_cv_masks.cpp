// U072: the mask operations of detection were rewritten for speed. Detection results must not move by a
// pixel, so the earlier code is kept here, word for word, as the oracle: on random, striped, blocky, empty
// and full masks the faster erosion, dilation and component labelling must return exactly what it returned
// (the same pixels, the same numbering of components, the same boundary corners in the same order).
#include <gtest/gtest.h>

#include "detection/cv.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <random>
#include <vector>

using namespace fk;

namespace {

// ---- the code as it was before U072 (commit 1bbe840) ----------------------------------------------------
void oldMorphLine(const uint8_t* in, uint8_t* out, int64_t n, int64_t stride, int r, bool dilateOp) {
    int64_t count = 0;
    for (int64_t i = 0; i <= std::min<int64_t>(r, n - 1); ++i)
        count += in[i * stride] ? 1 : 0;
    for (int64_t i = 0; i < n; ++i) {
        const int64_t lo = i - r, hi = i + r;
        const int64_t windowLen = std::min(hi, n - 1) - std::max<int64_t>(lo, 0) + 1;
        if (dilateOp)
            out[i * stride] = count > 0 ? 1 : 0;
        else
            out[i * stride] = count == windowLen ? 1 : 0;
        if (hi + 1 < n) count += in[(hi + 1) * stride] ? 1 : 0;
        if (lo >= 0) count -= in[lo * stride] ? 1 : 0;
    }
}

void oldMorph(cv::Mask& m, int r, bool dilateOp) {
    if (r <= 0) return;
    std::vector<uint8_t> tmp(m.v.size());
    for (int64_t y = 0; y < m.h; ++y)
        oldMorphLine(m.v.data() + y * m.w, tmp.data() + y * m.w, m.w, 1, r, dilateOp);
    for (int64_t x = 0; x < m.w; ++x)
        oldMorphLine(tmp.data() + x, m.v.data() + x, m.h, m.w, r, dilateOp);
}

void oldFillHoles(cv::Mask& m) {
    std::vector<int64_t> stack;
    auto push = [&](int64_t x, int64_t y) {
        uint8_t& v = m.at(x, y);
        if (v == 0) {
            v = 2;
            stack.push_back(y * m.w + x);
        }
    };
    for (int64_t x = 0; x < m.w; ++x) {
        push(x, 0);
        push(x, m.h - 1);
    }
    for (int64_t y = 0; y < m.h; ++y) {
        push(0, y);
        push(m.w - 1, y);
    }
    while (!stack.empty()) {
        const int64_t i = stack.back();
        stack.pop_back();
        const int64_t x = i % m.w, y = i / m.w;
        if (x > 0) push(x - 1, y);
        if (x + 1 < m.w) push(x + 1, y);
        if (y > 0) push(x, y - 1);
        if (y + 1 < m.h) push(x, y + 1);
    }
    for (auto& v : m.v)
        v = (v == 2) ? 0 : 1;
}

int32_t oldFindRoot(std::vector<int32_t>& parent, int32_t a) {
    while (parent[a] != a) {
        parent[a] = parent[parent[a]];
        a = parent[a];
    }
    return a;
}

std::vector<cv::Component> oldConnectedComponents(const cv::Mask& m, std::vector<int32_t>& labels) {
    labels.assign(m.v.size(), 0);
    std::vector<int32_t> parent{0};
    for (int64_t y = 0; y < m.h; ++y)
        for (int64_t x = 0; x < m.w; ++x) {
            if (!m.at(x, y)) continue;
            int32_t best = 0;
            const int64_t nb[4][2] = {{x - 1, y}, {x - 1, y - 1}, {x, y - 1}, {x + 1, y - 1}};
            for (auto& p : nb) {
                if (p[0] < 0 || p[1] < 0 || p[0] >= m.w) continue;
                const int32_t l = labels[p[1] * m.w + p[0]];
                if (!l) continue;
                if (!best)
                    best = oldFindRoot(parent, l);
                else {
                    const int32_t a = oldFindRoot(parent, best), b = oldFindRoot(parent, l);
                    if (a != b) parent[std::max(a, b)] = std::min(a, b);
                    best = std::min(a, b);
                }
            }
            if (!best) {
                best = static_cast<int32_t>(parent.size());
                parent.push_back(best);
            }
            labels[y * m.w + x] = best;
        }
    std::vector<int32_t> remap(parent.size(), 0);
    int32_t next = 0;
    for (size_t i = 1; i < parent.size(); ++i) {
        const int32_t r = oldFindRoot(parent, static_cast<int32_t>(i));
        if (!remap[r]) remap[r] = ++next;
        remap[i] = remap[r];
    }
    std::vector<cv::Component> comps(next);
    for (int32_t i = 0; i < next; ++i) {
        comps[i].label = i + 1;
        comps[i].x0 = comps[i].y0 = std::numeric_limits<int64_t>::max();
        comps[i].x1 = comps[i].y1 = -1;
    }
    for (int64_t y = 0; y < m.h; ++y)
        for (int64_t x = 0; x < m.w; ++x) {
            int32_t& l = labels[y * m.w + x];
            if (!l) continue;
            l = remap[l];
            cv::Component& c = comps[l - 1];
            c.area++;
            c.x0 = std::min(c.x0, x);
            c.y0 = std::min(c.y0, y);
            c.x1 = std::max(c.x1, x);
            c.y1 = std::max(c.y1, y);
        }
    for (int64_t y = 0; y < m.h; ++y)
        for (int64_t x = 0; x < m.w; ++x) {
            const int32_t l = labels[y * m.w + x];
            if (!l) continue;
            const bool edge = x == 0 || y == 0 || x == m.w - 1 || y == m.h - 1 ||
                              labels[y * m.w + x - 1] != l || labels[y * m.w + x + 1] != l ||
                              labels[(y - 1) * m.w + x] != l || labels[(y + 1) * m.w + x] != l;
            if (!edge) continue;
            auto& bc = comps[l - 1].boundaryCorners;
            const double fx = static_cast<double>(x), fy = static_cast<double>(y);
            bc.push_back({fx, fy});
            bc.push_back({fx + 1, fy});
            bc.push_back({fx + 1, fy + 1});
            bc.push_back({fx, fy + 1});
        }
    return comps;
}
// ----------------------------------------------------------------------------------------------------------

/// Masks of the kinds detection meets: noise at several densities, blobs, stripes of one pixel, a frame on
/// the border, nothing, everything.
cv::Mask makeMask(int64_t w, int64_t h, int kind, std::mt19937& rng) {
    cv::Mask m(w, h);
    std::uniform_real_distribution<double> u(0, 1);
    switch (kind % 8) {
    case 0:   // sparse noise
    case 1:   // dense noise
    case 2: { // half
        const double p = kind % 8 == 0 ? 0.03 : kind % 8 == 1 ? 0.93 : 0.5;
        for (auto& v : m.v)
            v = u(rng) < p ? 1 : 0;
        break;
    }
    case 3: { // rectangles, some touching by a corner
        for (int k = 0; k < 12; ++k) {
            const int64_t x0 = static_cast<int64_t>(u(rng) * static_cast<double>(w)),
                          y0 = static_cast<int64_t>(u(rng) * static_cast<double>(h));
            const int64_t x1 =
                              std::min(w, x0 + 1 + static_cast<int64_t>(u(rng) * static_cast<double>(w) / 3)),
                          y1 =
                              std::min(h, y0 + 1 + static_cast<int64_t>(u(rng) * static_cast<double>(h) / 3));
            for (int64_t y = y0; y < y1; ++y)
                for (int64_t x = x0; x < x1; ++x)
                    m.at(x, y) = 1;
        }
        break;
    }
    case 4: // diagonal lines: joined only through corners
        for (int64_t y = 0; y < h; ++y)
            for (int64_t x = 0; x < w; ++x)
                m.at(x, y) = (x + y) % 5 == 0 || (x - y + 5 * h) % 7 == 0 ? 1 : 0;
        break;
    case 5: // a frame on the border and a comb whose teeth join at the bottom (labels merge late)
        for (int64_t y = 0; y < h; ++y)
            for (int64_t x = 0; x < w; ++x)
                m.at(x, y) = x == 0 || y == 0 || x == w - 1 || y == h - 1 ||
                                     (x % 3 == 0 && y > 1 && y < h - 2 && x > 1 && x < w - 2) || y == h - 3
                                 ? 1
                                 : 0;
        break;
    case 6: // nothing
        break;
    default: // everything, stored as 255 (any non-zero value is set)
        std::fill(m.v.begin(), m.v.end(), uint8_t{255});
        break;
    }
    return m;
}

struct Size {
    int64_t w, h;
};
const Size kSizes[] = {{1, 1},   {1, 9},   {9, 1},  {2, 2},  {7, 5},
                       {16, 16}, {37, 23}, {64, 3}, {3, 64}, {131, 97}};

} // namespace

TEST(CvMasks, ErodeAndDilateAreTheEarlierOnesBitForBit) {
    std::mt19937 rng(72);
    int cases = 0;
    for (const Size& s : kSizes)
        for (int kind = 0; kind < 8; ++kind)
            for (int r : {0, 1, 2, 3, 5, 8, 13, 40, 200})
                for (bool dilateOp : {true, false}) {
                    const cv::Mask src = makeMask(s.w, s.h, kind, rng);
                    cv::Mask want = src, got = src;
                    oldMorph(want, r, dilateOp);
                    if (dilateOp)
                        cv::dilate(got, r);
                    else
                        cv::erode(got, r);
                    ASSERT_EQ(got.v, want.v) << s.w << "x" << s.h << " kind " << kind << " r " << r
                                             << (dilateOp ? " dilate" : " erode");
                    ++cases;
                }
    EXPECT_EQ(cases, 10 * 8 * 9 * 2);
}

// U079: erosion and dilation work on 64 pixels to a word. Widths, heights and radii around the word size,
// radii larger than the mask, and any non-zero value counting as set.
TEST(CvMasks, ErodeAndDilateAcrossWordBoundariesAreTheEarlierOnes) {
    std::mt19937 rng(79);
    const Size sizes[] = {{63, 5},   {64, 64},  {65, 7},  {127, 3}, {128, 2},
                          {129, 66}, {200, 70}, {1, 130}, {191, 1}};
    int cases = 0;
    for (const Size& s : sizes)
        for (int kind : {0, 1, 2, 3, 4, 5, 6, 7})
            for (int r : {1, 2, 7, 31, 32, 33, 63, 64, 65, 100, 1000000})
                for (bool dilateOp : {true, false}) {
                    cv::Mask src = makeMask(s.w, s.h, kind, rng);
                    for (uint8_t& v : src.v) // set pixels with other values than 1
                        if (v != 0 && rng() % 3 == 0) v = static_cast<uint8_t>(2 + rng() % 254);
                    cv::Mask want = src, got = src;
                    oldMorph(want, r, dilateOp);
                    if (dilateOp)
                        cv::dilate(got, r);
                    else
                        cv::erode(got, r);
                    ASSERT_EQ(got.v, want.v) << s.w << "x" << s.h << " kind " << kind << " r " << r
                                             << (dilateOp ? " dilate" : " erode");
                    ++cases;
                }
    EXPECT_EQ(cases, 9 * 8 * 11 * 2);
}

TEST(CvMasks, OpenAndCloseChainsAreTheEarlierOnes) {
    // the order detection uses: open, close, open, close, on a mask the size of a proxy
    std::mt19937 rng(73);
    for (int kind : {0, 2, 3}) {
        const cv::Mask src = makeMask(701, 467, kind, rng);
        cv::Mask want = src, got = src;
        for (int r : {2, 4, 7, 4}) {
            oldMorph(want, r, false);
            oldMorph(want, r, true);
            oldMorph(want, r + 1, true);
            oldMorph(want, r + 1, false);
            cv::openMask(got, r);
            cv::closeMask(got, r + 1);
        }
        ASSERT_EQ(got.v, want.v) << "kind " << kind;
    }
}

TEST(CvMasks, ComponentsAreNumberedAndOutlinedAsBefore) {
    std::mt19937 rng(74);
    int components = 0;
    for (const Size& s : kSizes)
        for (int kind = 0; kind < 8; ++kind)
            for (int rep = 0; rep < 3; ++rep) {
                const cv::Mask m = makeMask(s.w, s.h, kind, rng);
                std::vector<int32_t> wantLabels, gotLabels, bareLabels;
                const auto want = oldConnectedComponents(m, wantLabels);
                const auto got = cv::connectedComponents(m, gotLabels);
                const auto bare = cv::connectedComponents(m, bareLabels, false);
                ASSERT_EQ(gotLabels, wantLabels) << s.w << "x" << s.h << " kind " << kind;
                ASSERT_EQ(bareLabels, wantLabels);
                ASSERT_EQ(got.size(), want.size());
                ASSERT_EQ(bare.size(), want.size());
                for (size_t i = 0; i < want.size(); ++i) {
                    ASSERT_EQ(got[i].label, want[i].label);
                    ASSERT_EQ(got[i].area, want[i].area);
                    ASSERT_EQ(got[i].x0, want[i].x0);
                    ASSERT_EQ(got[i].y0, want[i].y0);
                    ASSERT_EQ(got[i].x1, want[i].x1);
                    ASSERT_EQ(got[i].y1, want[i].y1);
                    ASSERT_EQ(got[i].boundaryCorners.size(), want[i].boundaryCorners.size());
                    for (size_t k = 0; k < want[i].boundaryCorners.size(); ++k) {
                        ASSERT_EQ(got[i].boundaryCorners[k].x, want[i].boundaryCorners[k].x);
                        ASSERT_EQ(got[i].boundaryCorners[k].y, want[i].boundaryCorners[k].y);
                    }
                    ASSERT_EQ(bare[i].area, want[i].area);
                    ASSERT_EQ(bare[i].x1, want[i].x1);
                    ASSERT_TRUE(bare[i].boundaryCorners.empty());
                }
                components += static_cast<int>(want.size());
            }
    EXPECT_GT(components, 1000); // the masks did have many components to number
}

// U083: detection keeps the weak components that hold a strong pixel. It used to number every component
// into a label image for that; cv::keepComponentsWith marks the runs instead. The earlier steps, word for
// word, are the oracle. The rows are read 8 pixels at a time now, so the sizes go around 8, 16 and 64, set
// pixels hold other values than 1, and seeds lie on the first and the last pixel of rows and runs.
TEST(CvMasks, ComponentsHoldingASeedAreKeptAsBefore) {
    const auto oldKeep = [](cv::Mask& mask, const cv::Mask& strong) {
        std::vector<int32_t> wl;
        const auto wc = oldConnectedComponents(mask, wl);
        std::vector<uint8_t> keep(wc.size() + 1, 0);
        for (size_t i = 0; i < mask.v.size(); ++i)
            if (strong.v[i] && wl[i] > 0) keep[static_cast<size_t>(wl[i])] = 1;
        for (size_t i = 0; i < mask.v.size(); ++i)
            mask.v[i] = wl[i] > 0 && keep[static_cast<size_t>(wl[i])] ? 1 : 0;
    };
    std::mt19937 rng(83);
    const Size sizes[] = {{1, 1},   {1, 9},  {9, 1},    {2, 2},    {7, 5},    {8, 8},    {15, 4},
                          {16, 16}, {17, 3}, {23, 2},   {24, 6},   {37, 23},  {63, 5},   {64, 3},
                          {65, 7},  {3, 64}, {131, 97}, {129, 66}, {200, 70}, {701, 467}};
    int cases = 0, kept = 0, dropped = 0;
    for (const Size& s : sizes)
        for (int kind = 0; kind < 8; ++kind)
            for (int seedKind = 0; seedKind < 8; ++seedKind) {
                if (s.w > 300 && (kind + seedKind) % 3 != 0) continue; // the proxy-sized mask: a third
                cv::Mask src = makeMask(s.w, s.h, kind, rng);
                for (uint8_t& v : src.v) // set pixels with other values than 1
                    if (v != 0 && rng() % 3 == 0) v = static_cast<uint8_t>(2 + rng() % 254);
                cv::Mask seed(s.w, s.h);
                const auto n = static_cast<unsigned>(src.v.size());
                switch (seedKind) {
                case 0: // one pixel anywhere
                    seed.v[rng() % n] = static_cast<uint8_t>(1 + rng() % 255);
                    break;
                case 1: // a few pixels anywhere
                    for (unsigned k = 0; k < 1 + n / 150; ++k)
                        seed.v[rng() % n] = 1;
                    break;
                case 2: // a few of the mask's own pixels (the strong pixels of detection lie in the weak
                        // ones)
                    for (size_t i = 0; i < src.v.size(); ++i)
                        if (src.v[i] && rng() % 97 == 0) seed.v[i] = static_cast<uint8_t>(1 + rng() % 255);
                    break;
                case 3: // another mask of the same kinds
                    seed = makeMask(s.w, s.h, static_cast<int>(rng() % 8), rng);
                    break;
                case 4: // only the last pixel of some runs
                    for (int64_t y = 0; y < s.h; ++y)
                        for (int64_t x = 0; x < s.w; ++x)
                            if (src.at(x, y) && (x + 1 == s.w || !src.at(x + 1, y)) && rng() % 9 == 0)
                                seed.at(x, y) = 1;
                    break;
                case 5: // only the first pixel of some runs
                    for (int64_t y = 0; y < s.h; ++y)
                        for (int64_t x = 0; x < s.w; ++x)
                            if (src.at(x, y) && (x == 0 || !src.at(x - 1, y)) && rng() % 9 == 0)
                                seed.at(x, y) = 1;
                    break;
                case 6: // nothing: every component goes
                    break;
                default: // everything: every component stays
                    std::fill(seed.v.begin(), seed.v.end(), uint8_t{200});
                    break;
                }
                cv::Mask want = src, got = src;
                oldKeep(want, seed);
                cv::keepComponentsWith(got, seed);
                ASSERT_EQ(got.v, want.v) << s.w << "x" << s.h << " kind " << kind << " seed " << seedKind;
                std::vector<int32_t> l;
                const int before = static_cast<int>(oldConnectedComponents(src, l).size());
                const int after = static_cast<int>(oldConnectedComponents(want, l).size());
                kept += after;
                dropped += before - after;
                ++cases;
            }
    EXPECT_GT(cases, 19 * 8 * 8);
    EXPECT_GT(kept, 1000);    // components were kept
    EXPECT_GT(dropped, 1000); // and components were dropped

    // a seed of another size holds no pixel of the mask
    cv::Mask m = makeMask(40, 30, 2, rng);
    cv::keepComponentsWith(m, cv::Mask(30, 40));
    EXPECT_EQ(std::count(m.v.begin(), m.v.end(), uint8_t{0}), 40 * 30);
}

TEST(CvMasks, HolesAreFilledAsBefore) {
    std::mt19937 rng(75);
    int filled = 0;
    for (const Size& s : kSizes)
        for (int kind = 0; kind < 8; ++kind)
            for (int rep = 0; rep < 4; ++rep) {
                cv::Mask src = makeMask(s.w, s.h, kind, rng);
                // closed rings (holes the border cannot reach), rings open by one pixel and rings open only
                // at a corner (background is 4-connected: a diagonal gap does not let the border in)
                if (rep >= 1 && s.w >= 16 && s.h >= 16)
                    for (int k = 0; k < 6; ++k) {
                        const int64_t x0 = static_cast<int64_t>(rng() % static_cast<unsigned>(s.w - 8)),
                                      y0 = static_cast<int64_t>(rng() % static_cast<unsigned>(s.h - 8));
                        const int64_t side = 3 + static_cast<int64_t>(rng() % 4);
                        for (int64_t i = 0; i < side; ++i) {
                            src.at(x0 + i, y0) = 1;
                            src.at(x0, y0 + i) = 1;
                            src.at(x0 + i, y0 + side - 1) = 1;
                            src.at(x0 + side - 1, y0 + i) = 1;
                        }
                        for (int64_t yy = 1; yy < side - 1; ++yy)
                            for (int64_t xx = 1; xx < side - 1; ++xx)
                                src.at(x0 + xx, y0 + yy) = 0;
                        if (rep == 2) src.at(x0 + 1, y0) = 0; // open by an edge
                        if (rep == 3) src.at(x0, y0) = 0;     // open by a corner only
                    }
                // the earlier flood fill marked reached background with 2: a pixel stored as 2 came out clear
                if (rep == 3 && src.v.size() > 4) src.v[src.v.size() / 2] = 2;
                cv::Mask want = src, got = src;
                oldFillHoles(want);
                cv::fillHoles(got);
                ASSERT_EQ(got.v, want.v) << s.w << "x" << s.h << " kind " << kind << " rep " << rep;
                for (size_t i = 0; i < src.v.size(); ++i)
                    filled += src.v[i] == 0 && got.v[i] == 1 ? 1 : 0;
            }
    EXPECT_GT(filled, 500); // there were holes to fill
}
