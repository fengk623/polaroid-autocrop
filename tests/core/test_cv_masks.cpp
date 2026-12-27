// U072: the mask operations of detection were rewritten for speed. Detection results must not move by a
// pixel, so the earlier code is kept here, word for word, as the oracle: on random, striped, blocky, empty
// and full masks the faster erosion, dilation and component labelling must return exactly what it returned
// (the same pixels, the same numbering of components, the same boundary corners in the same order).
#include <gtest/gtest.h>

#include "detection/cv.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <random>
#include <string>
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

// U091: the masks of a pass stay bits from stage A to the pass's foreground. Every operation on bits must
// give the mask the code before U072 gave on bytes, for widths below, at and above a multiple of 64.
namespace {
const Size kBitSizes[] = {{1, 1},    {1, 9},   {9, 1},   {2, 2},   {7, 5},   {63, 5},
                          {64, 3},   {65, 7},  {3, 64},  {127, 4}, {128, 9}, {129, 66},
                          {131, 97}, {191, 3}, {192, 2}, {193, 5}, {320, 33}};

cv::Mask zeroOrOne(const cv::Mask& m) {
    cv::Mask out = m;
    for (uint8_t& v : out.v)
        v = v ? 1 : 0;
    return out;
}

/// the bits from w on in every row's last word are clear
bool tailsClear(const cv::BitMask& b) {
    if (b.w % 64 == 0) return true;
    for (int64_t y = 0; y < b.h; ++y)
        if (b.row(y)[b.words - 1] >> (b.w % 64)) return false;
    return true;
}

void oldKeepComponentsWith(cv::Mask& mask, const cv::Mask& seed) {
    std::vector<int32_t> wl;
    const auto wc = oldConnectedComponents(mask, wl);
    std::vector<uint8_t> keep(wc.size() + 1, 0);
    for (size_t i = 0; i < mask.v.size(); ++i)
        if (seed.v[i] && wl[i] > 0) keep[static_cast<size_t>(wl[i])] = 1;
    for (size_t i = 0; i < mask.v.size(); ++i)
        mask.v[i] = wl[i] > 0 && keep[static_cast<size_t>(wl[i])] ? 1 : 0;
}

/// square rings: closed, open by an edge pixel, open by a corner only (as in HolesAreFilledAsBefore)
void addRings(cv::Mask& src, int how, std::mt19937& rng) {
    if (src.w < 16 || src.h < 16) return;
    for (int k = 0; k < 6; ++k) {
        const int64_t x0 = static_cast<int64_t>(rng() % static_cast<unsigned>(src.w - 8)),
                      y0 = static_cast<int64_t>(rng() % static_cast<unsigned>(src.h - 8));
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
        if (how == 1) src.at(x0 + 1, y0) = 0;
        if (how == 2) src.at(x0, y0) = 0;
    }
}
} // namespace

TEST(CvMasks, BitsAndBytesHoldTheSameMask) {
    std::mt19937 rng(91);
    for (const Size& s : kBitSizes)
        for (int kind = 0; kind < 8; ++kind) {
            cv::Mask src = makeMask(s.w, s.h, kind, rng);
            for (uint8_t& v : src.v) // set pixels with other values than 1
                if (v && rng() % 3 == 0) v = static_cast<uint8_t>(2 + rng() % 254);
            const cv::BitMask bits = cv::toBits(src);
            ASSERT_EQ(bits.w, s.w);
            ASSERT_EQ(bits.h, s.h);
            ASSERT_EQ(bits.words, (s.w + 63) / 64);
            ASSERT_EQ(bits.v.size(), static_cast<size_t>(bits.words * s.h));
            ASSERT_TRUE(tailsClear(bits)) << s.w << "x" << s.h << " kind " << kind;
            for (int64_t y = 0; y < s.h; ++y)
                for (int64_t x = 0; x < s.w; ++x)
                    ASSERT_EQ(bits.at(x, y), src.at(x, y) != 0) << x << "," << y;
            const cv::Mask back = cv::toMask(bits);
            ASSERT_EQ(back.w, s.w);
            ASSERT_EQ(back.h, s.h);
            ASSERT_EQ(back.v, zeroOrOne(src).v) << s.w << "x" << s.h << " kind " << kind;
        }
    const cv::BitMask none = cv::toBits(cv::Mask(0, 0));
    EXPECT_EQ(none.v.size(), 0u);
    EXPECT_EQ(cv::toMask(none).v.size(), 0u);
}

TEST(CvMasks, OpeningAndClosingOnBitsAreTheEarlierOnes) {
    std::mt19937 rng(92);
    int cases = 0, changed = 0;
    for (const Size& s : kBitSizes)
        for (int kind = 0; kind < 8; ++kind) {
            const cv::Mask src = makeMask(s.w, s.h, kind, rng);
            for (int r : {-1, 0, 1, 2, 3, 5, 9, 31, 32, 33, 64, 70, 400})
                for (bool opening : {true, false}) {
                    cv::Mask want = zeroOrOne(src);
                    oldMorph(want, r, !opening); // an opening erodes first
                    oldMorph(want, r, opening);
                    cv::BitMask got = cv::toBits(src);
                    if (opening)
                        cv::openMask(got, r);
                    else
                        cv::closeMask(got, r);
                    ASSERT_TRUE(tailsClear(got));
                    ASSERT_EQ(cv::toMask(got).v, want.v) << s.w << "x" << s.h << " kind " << kind << " r "
                                                         << r << (opening ? " open" : " close");
                    changed += want.v != zeroOrOne(src).v ? 1 : 0;
                    ++cases;
                }
        }
    EXPECT_EQ(cases, 17 * 8 * 13 * 2);
    EXPECT_GT(changed, 800);
    // nothing to do on a mask without pixels
    cv::BitMask none = cv::toBits(cv::Mask(0, 0));
    cv::openMask(none, 3);
    cv::closeMask(none, 3);
    EXPECT_EQ(none.v.size(), 0u);
}

TEST(CvMasks, HolesAreFilledOnBitsAsBefore) {
    std::mt19937 rng(93);
    int filled = 0, cases = 0;
    for (const Size& s : kBitSizes)
        for (int kind = 0; kind < 8; ++kind)
            for (int rep = 0; rep < 4; ++rep) {
                cv::Mask src = makeMask(s.w, s.h, kind, rng);
                if (rep >= 1) addRings(src, rep - 1, rng);
                cv::Mask want = src;
                oldFillHoles(want);
                cv::BitMask got = cv::toBits(src);
                cv::fillHoles(got);
                ASSERT_TRUE(tailsClear(got));
                ASSERT_EQ(cv::toMask(got).v, want.v)
                    << s.w << "x" << s.h << " kind " << kind << " rep " << rep;
                for (size_t i = 0; i < src.v.size(); ++i)
                    filled += src.v[i] == 0 && want.v[i] == 1 ? 1 : 0;
                ++cases;
            }
    EXPECT_EQ(cases, 17 * 8 * 4);
    EXPECT_GT(filled, 500); // there were holes to fill
    cv::BitMask none = cv::toBits(cv::Mask(0, 0));
    cv::fillHoles(none);
    EXPECT_EQ(none.v.size(), 0u);
}

TEST(CvMasks, ComponentsHoldingASeedAreKeptOnBitsAsBefore) {
    std::mt19937 rng(94);
    int cases = 0, kept = 0, dropped = 0;
    for (const Size& s : kBitSizes)
        for (int kind = 0; kind < 8; ++kind)
            for (int seedKind = 0; seedKind < 8; ++seedKind) {
                const cv::Mask src = makeMask(s.w, s.h, kind, rng);
                cv::Mask seed = makeMask(s.w, s.h, seedKind, rng);
                if (seedKind % 2 == 1) { // a few single seed pixels instead: components with and without one
                    std::fill(seed.v.begin(), seed.v.end(), uint8_t{0});
                    for (int k = 0; k < 5; ++k)
                        seed.v[rng() % seed.v.size()] = 200;
                }
                cv::Mask want = src;
                oldKeepComponentsWith(want, seed);
                cv::BitMask got = cv::toBits(src);
                const cv::BitMask seedBits = cv::toBits(seed);
                cv::keepComponentsWith(got, seedBits);
                ASSERT_TRUE(tailsClear(got));
                ASSERT_EQ(cv::toMask(got).v, want.v)
                    << s.w << "x" << s.h << " kind " << kind << " seed " << seedKind;
                ASSERT_EQ(seedBits.v, cv::toBits(seed).v); // the seed is only read
                for (size_t i = 0; i < src.v.size(); ++i) {
                    kept += src.v[i] && want.v[i] ? 1 : 0;
                    dropped += src.v[i] && !want.v[i] ? 1 : 0;
                }
                ++cases;
            }
    EXPECT_EQ(cases, 17 * 8 * 8);
    EXPECT_GT(kept, 10000);
    EXPECT_GT(dropped, 10000);
    // a seed of another size holds nothing
    cv::BitMask m = cv::toBits(makeMask(70, 20, 1, rng));
    cv::keepComponentsWith(m, cv::toBits(makeMask(69, 20, 7, rng)));
    EXPECT_EQ(std::count(m.v.begin(), m.v.end(), uint64_t{0}), static_cast<std::ptrdiff_t>(m.v.size()));
}

// #179
TEST(CvMasks, LonePixelsHaveNoSetNeighbour) {
    std::mt19937 rng(179);
    int64_t lonely = 0, others = 0;
    for (const Size& s : kBitSizes)
        for (int density : {2, 6, 20, 100}) {
            cv::Mask src(s.w, s.h);
            for (uint8_t& v : src.v)
                v = rng() % static_cast<uint32_t>(density) == 0 ? 1 : 0;
            const auto set = [&](int64_t x, int64_t y) {
                return x >= 0 && y >= 0 && x < s.w && y < s.h && src.at(x, y) != 0;
            };
            const cv::BitMask bits = cv::toBits(src), lone = cv::lonePixels(bits);
            ASSERT_TRUE(tailsClear(lone));
            int64_t all = 0;
            for (int64_t y = 0; y < s.h; ++y)
                for (int64_t x = 0; x < s.w; ++x) {
                    int around = 0;
                    for (int64_t dy = -1; dy <= 1; ++dy)
                        for (int64_t dx = -1; dx <= 1; ++dx)
                            around += (dx != 0 || dy != 0) && set(x + dx, y + dy) ? 1 : 0;
                    ASSERT_EQ(lone.at(x, y), set(x, y) && around == 0)
                        << s.w << "x" << s.h << " at " << x << "," << y;
                    all += set(x, y) ? 1 : 0;
                    (lone.at(x, y) ? lonely : others) += set(x, y) ? 1 : 0;
                }
            ASSERT_EQ(cv::countSet(bits), all);
        }
    EXPECT_GT(lonely, 1000);
    EXPECT_GT(others, 1000);
    const cv::BitMask none = cv::toBits(cv::Mask(0, 0));
    EXPECT_EQ(cv::countSet(cv::lonePixels(none)), 0);
}

TEST(CvMasks, TheStepsOfAPassOnBitsAreTheEarlierOnes) {
    // the order of a pass on a mask the size of a proxy: the strong mask opened; the weak one closed, opened
    // wide, its components with a strong pixel kept, closed again, holes filled
    std::mt19937 rng(95);
    for (int kind : {0, 2, 3, 5})
        for (int unit : {1, 2, 3}) {
            cv::Mask weak = makeMask(701, 467, kind, rng);
            addRings(weak, 0, rng);
            cv::Mask strong = weak;
            for (uint8_t& v : strong.v) // a part of the weak pixels is strong
                if (v && rng() % 4 != 0) v = 0;
            cv::Mask wantStrong = zeroOrOne(strong), want = zeroOrOne(weak);
            oldMorph(wantStrong, unit, false);
            oldMorph(wantStrong, unit, true);
            oldMorph(want, 2 * unit, true);
            oldMorph(want, 2 * unit, false);
            oldMorph(want, 3 * unit, false);
            oldMorph(want, 3 * unit, true);
            oldKeepComponentsWith(want, wantStrong);
            oldMorph(want, 2 * unit, true);
            oldMorph(want, 2 * unit, false);
            oldFillHoles(want);
            cv::BitMask gotStrong = cv::toBits(strong), got = cv::toBits(weak);
            cv::openMask(gotStrong, unit);
            cv::closeMask(got, 2 * unit);
            cv::openMask(got, 3 * unit);
            cv::keepComponentsWith(got, gotStrong);
            cv::closeMask(got, 2 * unit);
            cv::fillHoles(got);
            ASSERT_EQ(cv::toMask(got).v, want.v) << "kind " << kind << " unit " << unit;
        }
}

// U089: the robust line fit leaves a candidate line as soon as it cannot beat the best one, and takes its
// medians without copying. The fit as it was before (commit 6872076) is kept here, word for word, as the
// oracle: line and weights must be the same bit for bit.
namespace {
double oldMedian(std::vector<double> v) {
    if (v.empty()) return 0;
    const size_t n = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + n, v.end());
    double m = v[n];
    if (v.size() % 2 == 0) {
        const double lo = *std::max_element(v.begin(), v.begin() + n);
        m = 0.5 * (m + lo);
    }
    return m;
}
std::optional<Line> oldFitLineRobust(const std::vector<Vec2>& pts, std::vector<double>* weightsOut) {
    if (pts.size() < 2) return std::nullopt;
    std::vector<double> w(pts.size(), 1.0);
    Line line{};
    // Least-median-of-squares initialisation over deterministic point pairs: IRLS started from a plain
    // least-squares fit can settle on a compromise when gross outliers pull the first estimate.
    if (pts.size() >= 6) {
        const size_t n = pts.size();
        double bestMed = std::numeric_limits<double>::max();
        Line best{};
        std::vector<double> absr(n);
        const size_t K = std::min<size_t>(64, n);
        for (size_t k = 0; k < K; ++k) {
            const size_t i = k * n / K;
            for (const size_t off : {n / 2, n / 3, n / 5 + 1}) {
                const size_t j = (i + off) % n;
                const Vec2 d = pts[j] - pts[i];
                const double len = std::hypot(d.x, d.y);
                if (len < 1e-9) continue;
                const Line cand{pts[i], {d.x / len, d.y / len}};
                for (size_t q = 0; q < n; ++q)
                    absr[q] = std::abs(signedDistance(cand, pts[q]));
                const double med = oldMedian(absr);
                if (med < bestMed) {
                    bestMed = med;
                    best = cand;
                }
            }
        }
        if (bestMed < std::numeric_limits<double>::max()) {
            const double s0 = std::max(0.25, 1.4826 * bestMed), c0 = 4.685 * s0;
            for (size_t q = 0; q < n; ++q) {
                const double u = signedDistance(best, pts[q]) / c0;
                w[q] = std::abs(u) < 1 ? (1 - u * u) * (1 - u * u) : 0.0;
            }
        }
    }
    for (int iter = 0; iter < 12; ++iter) {
        double sw = 0, mx = 0, my = 0;
        for (size_t i = 0; i < pts.size(); ++i) {
            sw += w[i];
            mx += w[i] * pts[i].x;
            my += w[i] * pts[i].y;
        }
        if (sw <= 0) return std::nullopt;
        mx /= sw;
        my /= sw;
        double sxx = 0, sxy = 0, syy = 0;
        for (size_t i = 0; i < pts.size(); ++i) {
            const double dx = pts[i].x - mx, dy = pts[i].y - my;
            sxx += w[i] * dx * dx;
            sxy += w[i] * dx * dy;
            syy += w[i] * dy * dy;
        }
        const double theta = 0.5 * std::atan2(2 * sxy, sxx - syy);
        line = Line{{mx, my}, {std::cos(theta), std::sin(theta)}};
        std::vector<double> res(pts.size());
        for (size_t i = 0; i < pts.size(); ++i)
            res[i] = signedDistance(line, pts[i]);
        std::vector<double> absr(res.size());
        for (size_t i = 0; i < res.size(); ++i)
            absr[i] = std::abs(res[i]);
        const double s = std::max(0.25, 1.4826 * oldMedian(absr));
        const double c = 4.685 * s;
        for (size_t i = 0; i < pts.size(); ++i) {
            const double u = res[i] / c;
            w[i] = std::abs(u) < 1 ? (1 - u * u) * (1 - u * u) : 0.0;
        }
    }
    if (weightsOut) *weightsOut = w;
    return line;
}

std::vector<Vec2> pointsNearALine(std::mt19937& rng, size_t n, double noise, double outliers) {
    std::uniform_real_distribution<double> u(0, 1);
    std::normal_distribution<double> g(0, 1);
    const double angle = u(rng) * 6.283185307179586, x0 = 2000 * u(rng), y0 = 2000 * u(rng);
    std::vector<Vec2> pts;
    for (size_t i = 0; i < n; ++i) {
        const double t = 800 * u(rng) - 400;
        Vec2 p{x0 + t * std::cos(angle) - noise * g(rng) * std::sin(angle),
               y0 + t * std::sin(angle) + noise * g(rng) * std::cos(angle)};
        if (u(rng) < outliers) p = {x0 + 800 * u(rng) - 400, y0 + 800 * u(rng) - 400};
        pts.push_back(p);
    }
    return pts;
}

void expectSameFit(const std::vector<Vec2>& pts, const std::string& what) {
    std::vector<double> w, oldW;
    const auto l = cv::fitLineRobust(pts, &w);
    const auto o = oldFitLineRobust(pts, &oldW);
    ASSERT_EQ(l.has_value(), o.has_value()) << what;
    EXPECT_EQ(w, oldW) << what;
    if (!l) return;
    EXPECT_EQ(l->p.x, o->p.x) << what;
    EXPECT_EQ(l->p.y, o->p.y) << what;
    EXPECT_EQ(l->d.x, o->d.x) << what;
    EXPECT_EQ(l->d.y, o->d.y) << what;
}
} // namespace

TEST(CvLines, RobustLineFitIsTheEarlierOneBitForBit) {
    std::mt19937 rng(89);
    int fits = 0;
    // few and many points, odd and even numbers of them, clean edges and edges with many points elsewhere
    for (const size_t n :
         {0u, 1u, 2u, 5u, 6u, 7u, 8u, 9u, 16u, 63u, 64u, 65u, 100u, 101u, 500u, 1501u, 4000u})
        for (const double noise : {0.0, 0.3, 2.0})
            for (const double outliers : {0.0, 0.1, 0.45, 0.8}) {
                expectSameFit(pointsNearALine(rng, n, noise, outliers),
                              std::to_string(n) + " points, noise " + std::to_string(noise) + ", outliers " +
                                  std::to_string(outliers));
                ++fits;
            }
    // the same point many times (pairs of no length), whole-pixel positions with many equal distances, two
    // edges in one set
    expectSameFit(std::vector<Vec2>(40, Vec2{3, 4}), "one point 40 times");
    std::vector<Vec2> steps;
    for (int i = 0; i < 300; ++i)
        steps.push_back({static_cast<double>(i), static_cast<double>(i / 7)});
    expectSameFit(steps, "a staircase");
    std::vector<Vec2> corner;
    for (int i = 0; i < 200; ++i) {
        corner.push_back({static_cast<double>(i), 10.0});
        if (i % 2 == 0) corner.push_back({200.0, 10.0 + i});
    }
    expectSameFit(corner, "two sides of a corner");
    EXPECT_EQ(fits, 17 * 3 * 4);
}

TEST(CvLines, MedianInPlaceIsTheMedian) {
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> u(-50, 50);
    for (const size_t n : {0u, 1u, 2u, 3u, 4u, 9u, 10u, 257u, 1000u}) {
        std::vector<double> v(n);
        for (double& x : v)
            x = std::round(u(rng)); // many equal values
        std::vector<double> inPlace = v;
        EXPECT_EQ(cv::medianInPlace(inPlace), oldMedian(v)) << n;
        EXPECT_EQ(cv::median(v), oldMedian(v)) << n;
        std::sort(inPlace.begin(), inPlace.end());
        std::sort(v.begin(), v.end());
        EXPECT_EQ(inPlace, v) << n; // the same values, in another order
    }
}

TEST(CvLines, CountNearALineEndsOnlyWhenItCannotBeTheMost) {
    std::mt19937 rng(11);
    int more = 0, notMore = 0, endedEarly = 0;
    for (int round = 0; round < 400; ++round) {
        const size_t n = static_cast<size_t>(rng() % 300);
        const std::vector<Vec2> pts = pointsNearALine(rng, n, 1.0, 0.3);
        const std::vector<Vec2> two = pointsNearALine(rng, 2, 0.0, 0.0);
        const Vec2 d = two[1] - two[0];
        const double len = std::hypot(d.x, d.y);
        if (len < 1) continue;
        // through two of the points for half of the rounds, anywhere for the others
        const Line l = round % 2 == 0 && n >= 2 ? Line{pts[0], normalized(pts[n - 1] - pts[0])}
                                                : Line{two[0], {d.x / len, d.y / len}};
        const auto all = static_cast<size_t>(std::count_if(
            pts.begin(), pts.end(), [&](Vec2 p) { return std::abs(signedDistance(l, p)) < 1.5; }));
        for (const size_t toBeat : {size_t{0}, all / 2, all > 0 ? all - 1 : 0, all, all + 1, n, n + 5}) {
            const size_t got = cv::countNearLine(pts, l, 1.5, toBeat);
            if (all > toBeat) {
                EXPECT_EQ(got, all) << round;
                ++more;
            } else {
                EXPECT_LE(got, toBeat) << round;
                EXPECT_LE(got, all) << round;
                ++notMore;
                endedEarly += got < all;
            }
        }
    }
    EXPECT_GT(more, 300);
    EXPECT_GT(notMore, 300);
    EXPECT_GT(endedEarly, 100);
    // a point at the distance itself is not near
    const Line along{{0, 0}, {1, 0}};
    std::vector<Vec2> rows;
    for (int i = 0; i < 20; ++i) {
        rows.push_back({static_cast<double>(i), 1.5});
        rows.push_back({static_cast<double>(i), -1.5});
    }
    EXPECT_EQ(cv::countNearLine(rows, along, 1.5, 0), 0u);
    for (int i = 0; i < 7; ++i)
        rows.push_back({static_cast<double>(i), i % 2 == 0 ? 1.25 : -1.25});
    EXPECT_EQ(cv::countNearLine(rows, along, 1.5, 0), 7u);
}

// ---- U092: 3 x 3 averages -------------------------------------------------------------------------------
namespace {
// The smoothing as it was before U092 (commit 3f6d3df), word for word but for `ch` values a pixel where it
// had 3: four passes over the whole image, a line at a time, two of them down the columns.
std::vector<float> oldAverageTwice(std::vector<float> rgb, int64_t width, int64_t height, int64_t ch) {
    const auto average = [&](int64_t n, int64_t lines, int64_t step, int64_t lineStep) {
        std::vector<float> line(static_cast<size_t>(n));
        for (int64_t l = 0; l < lines; ++l)
            for (int64_t c = 0; c < ch; ++c) {
                float* v = rgb.data() + (l * lineStep) * ch + c;
                for (int64_t i = 0; i < n; ++i)
                    line[static_cast<size_t>(i)] = v[i * step * ch];
                for (int64_t i = 0; i < n; ++i)
                    v[i * step * ch] =
                        (line[static_cast<size_t>(std::max<int64_t>(i - 1, 0))] +
                         line[static_cast<size_t>(i)] + line[static_cast<size_t>(std::min(i + 1, n - 1))]) /
                        3;
            }
    };
    for (int pass = 0; pass < 2; ++pass) {
        average(width, height, 1, width);
        average(height, width, width, 1);
    }
    return rgb;
}

/// Values as a proxy holds them (0 to 1), or of very different sizes and signs, where every rounding shows
std::vector<float> valuesOf(int kind, size_t n, uint32_t seed) {
    std::mt19937 rng(seed);
    std::vector<float> v(n);
    std::uniform_real_distribution<float> unit(0.0F, 1.0F);
    std::uniform_int_distribution<int> exponent(-30, 30);
    for (float& x : v) {
        if (kind == 0)
            x = unit(rng);
        else if (kind == 1)
            x = std::round(unit(rng) * 255) / 255; // 8-bit levels: many equal neighbours
        else
            x = std::ldexp(unit(rng) - 0.5F, exponent(rng));
    }
    return v;
}

bool sameBits(const std::vector<float>& a, const std::vector<float>& b) {
    return a.size() == b.size() &&
           (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0);
}
} // namespace

// Bit for bit what the four passes gave, for every size from one pixel on (ends of rows and columns, images
// lower or narrower than the three rows kept), 1 to 4 values a pixel, and into the image itself.
TEST(CvAverages, TwoAveragingsInOnePassAreTheFourEarlierPasses) {
    const int64_t sizes[] = {1, 2, 3, 4, 5, 6, 7, 9, 16, 31};
    uint32_t seed = 1;
    for (const int64_t w : sizes)
        for (const int64_t h : sizes)
            for (int ch = 1; ch <= 4; ++ch)
                for (int kind = 0; kind < 3; ++kind) {
                    const std::vector<float> in = valuesOf(kind, static_cast<size_t>(w * h * ch), seed++);
                    const std::vector<float> want = oldAverageTwice(in, w, h, ch);
                    std::vector<float> got(in.size(), -7.0F);
                    cv::average3x3Twice(in.data(), got.data(), w, h, ch);
                    ASSERT_TRUE(sameBits(got, want))
                        << w << " x " << h << ", " << ch << " values, kind " << kind;
                    std::vector<float> inPlace = in;
                    cv::average3x3Twice(inPlace.data(), inPlace.data(), w, h, ch);
                    ASSERT_TRUE(sameBits(inPlace, want))
                        << w << " x " << h << ", " << ch << " values, kind " << kind << ", in place";
                }
}

// What the averaging is, said without the earlier code: a flat image stays flat, and one bright pixel is
// spread over 5 x 5 pixels with the weights (1 2 3 2 1) x (1 2 3 2 1) / 81.
TEST(CvAverages, OneBrightPixelIsSpreadOverFiveByFive) {
    const int64_t w = 11, h = 9;
    std::vector<float> flat(static_cast<size_t>(w * h * 3), 0.25F), out(flat.size());
    cv::average3x3Twice(flat.data(), out.data(), w, h, 3);
    for (const float v : out)
        ASSERT_NEAR(v, 0.25F, 1e-6F);
    std::vector<float> dot(static_cast<size_t>(w * h * 3), 0.0F);
    dot[static_cast<size_t>((4 * w + 5) * 3 + 1)] = 81.0F; // row 4, column 5, second value
    cv::average3x3Twice(dot.data(), out.data(), w, h, 3);
    const float weights[5] = {1, 2, 3, 2, 1};
    for (int64_t y = 0; y < h; ++y)
        for (int64_t x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) {
                const int64_t dx = x - 5, dy = y - 4;
                const float want = c == 1 && std::abs(dx) <= 2 && std::abs(dy) <= 2
                                       ? weights[dx + 2] * weights[dy + 2]
                                       : 0.0F;
                ASSERT_NEAR(out[static_cast<size_t>((y * w + x) * 3 + c)], want, 1e-4F)
                    << "x " << x << " y " << y << " value " << c;
            }
    // nothing is read or written for an image without pixels
    cv::average3x3Twice(nullptr, nullptr, 0, 5, 3);
    cv::average3x3Twice(nullptr, nullptr, 5, 0, 3);
}
