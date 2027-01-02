#include "cv.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>
#include <numeric>

namespace fk::cv {

double medianInPlace(std::vector<double>& v) {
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
double median(std::vector<double> v) {
    return medianInPlace(v);
}

double madSigma(const std::vector<double>& v, double med) {
    std::vector<double> d(v.size());
    for (size_t i = 0; i < v.size(); ++i)
        d[i] = std::abs(v[i] - med);
    return 1.4826 * median(std::move(d));
}

double quantile(std::vector<double> v, double q) {
    if (v.empty()) return 0;
    const size_t k = std::min(v.size() - 1, static_cast<size_t>(std::clamp(q, 0.0, 1.0) * (v.size() - 1)));
    std::nth_element(v.begin(), v.begin() + k, v.end());
    return v[k];
}

double otsuThreshold(const std::vector<float>& values, double maxVal, int bins) {
    std::vector<double> hist(bins, 0.0);
    for (float f : values) {
        int b = static_cast<int>(f / maxVal * (bins - 1));
        hist[std::clamp(b, 0, bins - 1)] += 1;
    }
    const double total = static_cast<double>(values.size());
    double sum = 0;
    for (int i = 0; i < bins; ++i)
        sum += i * hist[i];
    double sumB = 0, wB = 0, best = -1;
    int bestT = 0;
    for (int t = 0; t < bins; ++t) {
        wB += hist[t];
        if (wB == 0) continue;
        const double wF = total - wB;
        if (wF == 0) break;
        sumB += t * hist[t];
        const double mB = sumB / wB, mF = (sum - sumB) / wF;
        const double between = wB * wF * (mB - mF) * (mB - mF);
        if (between > best) {
            best = between;
            bestT = t;
        }
    }
    return (bestT + 0.5) / (bins - 1) * maxVal;
}

double otsuThresholdOfCounts(const std::vector<uint64_t>& counts, double maxVal) {
    // the loop of otsuThreshold; its histogram held the same whole numbers as doubles
    const int bins = static_cast<int>(counts.size());
    double total = 0;
    for (uint64_t n : counts)
        total += static_cast<double>(n);
    double sum = 0;
    for (int i = 0; i < bins; ++i)
        sum += i * static_cast<double>(counts[static_cast<size_t>(i)]);
    double sumB = 0, wB = 0, best = -1;
    int bestT = 0;
    for (int t = 0; t < bins; ++t) {
        const double n = static_cast<double>(counts[static_cast<size_t>(t)]);
        wB += n;
        if (wB == 0) continue;
        const double wF = total - wB;
        if (wF == 0) break;
        sumB += t * n;
        const double mB = sumB / wB, mF = (sum - sumB) / wF;
        const double between = wB * wF * (mB - mF) * (mB - mF);
        if (between > best) {
            best = between;
            bestT = t;
        }
    }
    return (bestT + 0.5) / (bins - 1) * maxVal;
}

namespace {
// U079: erosion and dilation on bits, 64 pixels to a word (U072 counted set pixels per row and column, a
// byte a pixel). A pixel outside the image counts as set for the erosion and as clear for the dilation. The
// result is the same bit for bit: test_cv_masks compares with the code before U072.

/// A mask as bits (cv.hpp); the name of U079 stays for the code below.
using BitRows = BitMask;

/// bit i of the result = byte i of `bytes` (in memory order) is not 0
inline uint64_t bitsOfBytes(const uint8_t* bytes) {
    uint64_t x;
    std::memcpy(&x, bytes, 8);
    const uint64_t low7 = 0x7f7f7f7f7f7f7f7fULL, high = 0x8080808080808080ULL;
    const uint64_t nonZero = (((x & low7) + low7) | x) & high; // bit 7 of every byte that is not 0
    return ((nonZero >> 7) * 0x0102040810204080ULL) >> 56;
}

/// byte i (in memory order) = 1 if bit i of `bits` (8 bits) is set, else 0
inline void bytesOfBits(uint64_t bits, uint8_t* bytes) {
    const uint64_t each = (bits * 0x0101010101010101ULL) & 0x8040201008040201ULL; // byte i keeps bit i
    const uint64_t x = ((each + 0x7f7f7f7f7f7f7f7fULL) >> 7) & 0x0101010101010101ULL;
    std::memcpy(bytes, &x, 8);
}

const bool kLittleEndian = std::endian::native == std::endian::little;

/// The set pixels of `m` (any value but 0) as bits; `inverted`: the clear ones.
BitRows pack(const Mask& m, bool inverted) {
    BitRows b;
    b.w = m.w;
    b.h = m.h;
    b.words = (m.w + 63) / 64;
    b.v.assign(static_cast<size_t>(b.words * b.h), 0);
    const uint64_t flip = inverted ? ~uint64_t{0} : 0;
    for (int64_t y = 0; y < m.h; ++y) {
        const uint8_t* in = m.v.data() + y * m.w;
        uint64_t* row = b.row(y);
        int64_t x = 0;
        if (kLittleEndian)
            for (; x + 64 <= m.w; x += 64) {
                uint64_t v = 0;
                for (int k = 0; k < 8; ++k)
                    v |= bitsOfBytes(in + x + 8 * k) << (8 * k);
                row[x >> 6] = v ^ flip;
            }
        for (; x < m.w; ++x)
            if ((in[x] != 0) != inverted) row[x >> 6] |= uint64_t{1} << (x & 63);
    }
    return b;
}

/// The float f with (v > limit) == (v > f) for every float v: the largest one that is not above `limit`.
float limitAsFloat(double limit) {
    constexpr float kMax = std::numeric_limits<float>::max(), kInf = std::numeric_limits<float>::infinity();
    if (std::isnan(limit)) return std::numeric_limits<float>::quiet_NaN(); // nothing is above it
    if (limit >= static_cast<double>(kMax)) return std::isinf(limit) ? kInf : kMax;
    if (limit < -static_cast<double>(kMax)) return -kInf;
    float f = static_cast<float>(limit);
    if (static_cast<double>(f) > limit) f = std::nextafter(f, -kInf);
    return f;
}
} // namespace

void bitsAbove(const ImageF& im, double limitA, double limitB, BitMask& a, BitMask& b) {
    const int64_t w = im.w, h = im.h;
    for (BitMask* m : {&a, &b}) {
        m->w = w;
        m->h = h;
        m->words = (w + 63) / 64;
        m->v.assign(static_cast<size_t>(m->words * h), 0);
    }
    // a float compared with a float: eight to a step of the processor, where the double took a conversion
    // a pixel
    const float fa = limitAsFloat(limitA), fb = limitAsFloat(limitB);
    for (int64_t y = 0; y < h; ++y) {
        const float* d = im.v.data() + static_cast<size_t>(y * w);
        uint64_t* rowA = a.row(y);
        uint64_t* rowB = b.row(y);
        int64_t x = 0;
        if (kLittleEndian)
            for (; x + 64 <= w; x += 64) {
                uint8_t aboveA[64], aboveB[64];
                for (int i = 0; i < 64; ++i) {
                    aboveA[i] = d[x + i] > fa ? 1 : 0;
                    aboveB[i] = d[x + i] > fb ? 1 : 0;
                }
                uint64_t bitsA = 0, bitsB = 0;
                for (int k = 0; k < 8; ++k) {
                    bitsA |= bitsOfBytes(aboveA + 8 * k) << (8 * k);
                    bitsB |= bitsOfBytes(aboveB + 8 * k) << (8 * k);
                }
                rowA[x >> 6] = bitsA;
                rowB[x >> 6] = bitsB;
            }
        for (; x < w; ++x) {
            if (d[x] > fa) rowA[x >> 6] |= uint64_t{1} << (x & 63);
            if (d[x] > fb) rowB[x >> 6] |= uint64_t{1} << (x & 63);
        }
    }
}

namespace {
/// `m` (of the size of `b`) = 1 where the bit is set, 0 where not; `inverted`: the other way round.
void unpack(const BitRows& b, bool inverted, Mask& m) {
    const uint64_t flip = inverted ? ~uint64_t{0} : 0;
    for (int64_t y = 0; y < b.h; ++y) {
        const uint64_t* row = b.row(y);
        uint8_t* out = m.v.data() + y * b.w;
        int64_t x = 0;
        if (kLittleEndian)
            for (; x + 64 <= b.w; x += 64) {
                const uint64_t v = row[x >> 6] ^ flip;
                for (int k = 0; k < 8; ++k)
                    bytesOfBits((v >> (8 * k)) & 0xff, out + x + 8 * k);
            }
        for (; x < b.w; ++x)
            out[x] = (((row[x >> 6] >> (x & 63)) & 1) != 0) != inverted ? 1 : 0;
    }
}

void invert(BitRows& b) {
    const uint64_t last = b.lastWordMask();
    for (int64_t y = 0; y < b.h; ++y) {
        uint64_t* row = b.row(y);
        for (int64_t j = 0; j < b.words; ++j)
            row[j] = ~row[j];
        row[b.words - 1] &= last;
    }
}

/// a |= a shifted down by k bits (bit i takes bit i + k); the last of the n words is clear and stays clear.
inline void orShiftedDown(uint64_t* a, int64_t n, int64_t k) {
    const int64_t q = k >> 6;
    const int s = static_cast<int>(k & 63);
    if (s == 0) {
        for (int64_t j = 0; j + q < n; ++j)
            a[j] |= a[j + q];
        return;
    }
    for (int64_t j = 0; j + q + 1 < n; ++j)
        a[j] |= (a[j + q] >> s) | (a[j + q + 1] << (64 - s));
}

/// Every bit becomes the OR of the bits within ±r of it along its row and then along its column (what lies
/// outside is clear). A row is laid out with rx clear bits before it, so that the OR of the 2 rx + 1 bits
/// from bit x on is the dilation of pixel x; that OR is built by doubling: a window of 1, 2, 4, ... bits ORed
/// with itself shifted by its length, then once more by what is left. The columns likewise, with rows for
/// bits and ry clear rows before the first.
void dilateBits(BitRows& b, int r) {
    const int64_t w = b.w, h = b.h;
    // a window that covers the whole row (column) from every pixel is the same for any larger r
    const int64_t rx = std::min<int64_t>(r, w - 1), ry = std::min<int64_t>(r, h - 1);
    const int64_t words = (w + 2 * rx + 63) / 64 + 1, rows = h + 2 * ry; // one clear word ends every row
    std::vector<uint64_t> wide(static_cast<size_t>(words * rows), 0);
    const auto wideRow = [&](int64_t y) { return wide.data() + y * words; };
    const int64_t q = rx >> 6;
    const int s = static_cast<int>(rx & 63);
    for (int64_t y = 0; y < h; ++y) {
        const uint64_t* in = b.row(y);
        uint64_t* row = wideRow(y + ry);
        for (int64_t j = 0; j < b.words; ++j) {
            row[j + q] |= in[j] << s;
            if (s) row[j + q + 1] |= in[j] >> (64 - s);
        }
        const int64_t len = 2 * rx + 1;
        int64_t have = 1;
        for (; 2 * have <= len; have *= 2)
            orShiftedDown(row, words, have);
        if (len > have) orShiftedDown(row, words, len - have);
    }
    const auto orRowsBelow = [&](int64_t k) {
        for (int64_t y = 0; y + k < rows; ++y) {
            uint64_t* a = wideRow(y);
            const uint64_t* below = wideRow(y + k);
            for (int64_t j = 0; j < words; ++j)
                a[j] |= below[j];
        }
    };
    const int64_t len = 2 * ry + 1;
    int64_t have = 1;
    for (; 2 * have <= len; have *= 2)
        orRowsBelow(have);
    if (len > have) orRowsBelow(len - have);
    const uint64_t last = b.lastWordMask();
    for (int64_t y = 0; y < h; ++y) {
        uint64_t* out = b.row(y);
        std::memcpy(out, wideRow(y), static_cast<size_t>(b.words) * sizeof(uint64_t));
        out[b.words - 1] &=
            last; // for a dilation right after this one; today an inversion always comes first
    }
}

bool nothingToDo(const Mask& m, int r) {
    return r <= 0 || m.w <= 0 || m.h <= 0;
}
} // namespace

void dilate(Mask& m, int r) {
    if (nothingToDo(m, r)) return;
    BitRows b = pack(m, false);
    dilateBits(b, r);
    unpack(b, false, m);
}

// the erosion is the dilation of the clear pixels, inverted
void erode(Mask& m, int r) {
    if (nothingToDo(m, r)) return;
    BitRows b = pack(m, true);
    dilateBits(b, r);
    unpack(b, true, m);
}

// erosion, then dilation, without unpacking in between
void openMask(Mask& m, int r) {
    if (nothingToDo(m, r)) return;
    BitRows b = pack(m, true);
    dilateBits(b, r);
    invert(b);
    dilateBits(b, r);
    unpack(b, false, m);
}

// dilation, then erosion
void closeMask(Mask& m, int r) {
    if (nothingToDo(m, r)) return;
    BitRows b = pack(m, false);
    dilateBits(b, r);
    invert(b);
    dilateBits(b, r);
    unpack(b, true, m);
}

namespace {
int32_t findRoot(std::vector<int32_t>& parent, int32_t a) {
    while (parent[static_cast<size_t>(a)] != a) {
        parent[static_cast<size_t>(a)] = parent[static_cast<size_t>(parent[static_cast<size_t>(a)])];
        a = parent[static_cast<size_t>(a)];
    }
    return a;
}
} // namespace

void fillHoles(Mask& m) {
    // Background that the image border reaches through background (4-connected) stays; the rest is a hole.
    // U072: by runs of background pixels in a row, joined with the runs above that they overlap, instead of
    // a flood fill pixel by pixel; the result is the same (test_cv_masks compares with the earlier code).
    struct Run {
        int32_t x0, x1; ///< [x0, x1)
        int32_t id;
    };
    const int64_t w = m.w, h = m.h;
    if (w <= 0 || h <= 0) return;
    std::vector<Run> runs;
    std::vector<size_t> rowStart(static_cast<size_t>(h) + 1, 0);
    std::vector<int32_t> parent;
    std::vector<uint8_t> open; // per root: the border reaches it
    for (int64_t y = 0; y < h; ++y) {
        rowStart[static_cast<size_t>(y)] = runs.size();
        const uint8_t* row = m.v.data() + y * w;
        size_t above = y > 0 ? rowStart[static_cast<size_t>(y - 1)] : 0;
        const size_t aboveEnd = y > 0 ? rowStart[static_cast<size_t>(y)] : 0;
        for (int64_t x = 0; x < w;) {
            if (row[x]) {
                ++x;
                continue;
            }
            const int64_t a = x;
            while (x < w && !row[x])
                ++x;
            const int64_t b = x;
            const int32_t id = static_cast<int32_t>(parent.size());
            parent.push_back(id);
            open.push_back(y == 0 || y == h - 1 || a == 0 || b == w ? 1 : 0);
            while (above < aboveEnd && runs[above].x1 <= a)
                ++above;
            for (size_t k = above; k < aboveEnd && runs[k].x0 < b; ++k) {
                const int32_t r0 = findRoot(parent, runs[k].id), r1 = findRoot(parent, id);
                if (r0 == r1) continue;
                parent[static_cast<size_t>(r0)] = r1;
                open[static_cast<size_t>(r1)] = open[static_cast<size_t>(r1)] | open[static_cast<size_t>(r0)];
            }
            runs.push_back({static_cast<int32_t>(a), static_cast<int32_t>(b), id});
        }
    }
    rowStart[static_cast<size_t>(h)] = runs.size();
    for (int64_t y = 0; y < h; ++y) {
        uint8_t* row = m.v.data() + y * w;
        // set pixels become 1 (a pixel stored as 2 was the flood fill's own mark and came out clear)
        for (int64_t x = 0; x < w; ++x)
            row[x] = row[x] != 0 && row[x] != 2 ? 1 : 0;
        for (size_t k = rowStart[static_cast<size_t>(y)]; k < rowStart[static_cast<size_t>(y) + 1]; ++k)
            if (!open[static_cast<size_t>(findRoot(parent, runs[k].id))])
                std::fill(row + runs[k].x0, row + runs[k].x1, uint8_t{1});
    }
}

namespace {
/// The next run of non-zero bytes of row[0, w) at or after x: [a, b), with x left at b; false when there is
/// none. Eight bytes at a time while they are all zero or all non-zero (U083).
bool nextRun(const uint8_t* row, int64_t w, int64_t& x, int64_t& a, int64_t& b) {
    for (;;) {
        while (x + 8 <= w) {
            uint64_t v;
            std::memcpy(&v, row + x, 8);
            if (v != 0) break;
            x += 8;
        }
        if (x >= w) return false;
        if (row[x]) break;
        ++x;
    }
    a = x;
    for (;;) {
        while (x + 8 <= w) {
            uint64_t v;
            std::memcpy(&v, row + x, 8);
            // not 0 exactly when one of the eight bytes is 0
            if (((v - 0x0101010101010101ULL) & ~v & 0x8080808080808080ULL) != 0) break;
            x += 8;
        }
        if (x >= w || !row[x]) break;
        ++x;
    }
    b = x;
    return true;
}
} // namespace

void keepComponentsWith(Mask& m, const Mask& seed) {
    if (seed.w != m.w || seed.h != m.h) { // a seed of another size holds nothing
        std::fill(m.v.begin(), m.v.end(), uint8_t{0});
        return;
    }
    // U083: the runs and their joins are the ones of connectedComponents, without its label image: a run
    // only notes whether it holds a set pixel of `seed`, and a join passes that on to the root
    struct Run {
        int32_t x0, x1; ///< [x0, x1)
        int32_t label;  ///< provisional
    };
    const int64_t w = m.w, h = m.h;
    std::vector<Run> runs;
    std::vector<size_t> rowStart(static_cast<size_t>(h) + 1, 0);
    std::vector<int32_t> parent{0};
    std::vector<uint8_t> seeded{0}; ///< per root: a run of its component holds a set pixel of `seed`
    for (int64_t y = 0; y < h; ++y) {
        rowStart[static_cast<size_t>(y)] = runs.size();
        const uint8_t* row = m.v.data() + y * w;
        const uint8_t* seedRow = seed.v.data() + y * w;
        size_t above = y > 0 ? rowStart[static_cast<size_t>(y - 1)] : 0;
        const size_t aboveEnd = y > 0 ? rowStart[static_cast<size_t>(y)] : 0;
        int64_t a = 0, b = 0;
        for (int64_t x = 0; nextRun(row, w, x, a, b);) {
            while (above < aboveEnd && runs[above].x1 < a)
                ++above;
            int32_t best = 0;
            for (size_t k = above; k < aboveEnd && runs[k].x0 <= b; ++k) {
                const int32_t l = findRoot(parent, runs[k].label);
                if (!best)
                    best = l;
                else if (l != best) {
                    const int32_t lo = std::min(best, l), hi = std::max(best, l);
                    parent[static_cast<size_t>(hi)] = lo;
                    if (seeded[static_cast<size_t>(hi)]) seeded[static_cast<size_t>(lo)] = 1;
                    best = lo;
                }
            }
            if (!best) {
                best = static_cast<int32_t>(parent.size());
                parent.push_back(best);
                seeded.push_back(0);
            }
            if (!seeded[static_cast<size_t>(best)]) {
                int64_t sx = a, sa = 0, sb = 0;
                if (nextRun(seedRow, b, sx, sa, sb)) seeded[static_cast<size_t>(best)] = 1;
            }
            runs.push_back({static_cast<int32_t>(a), static_cast<int32_t>(b), best});
        }
    }
    rowStart[static_cast<size_t>(h)] = runs.size();
    for (int64_t y = 0; y < h; ++y)
        for (size_t k = rowStart[static_cast<size_t>(y)]; k < rowStart[static_cast<size_t>(y) + 1]; ++k) {
            const Run& r = runs[k];
            const uint8_t keep = seeded[static_cast<size_t>(findRoot(parent, r.label))] ? 1 : 0;
            std::fill(m.v.begin() + (y * w + r.x0), m.v.begin() + (y * w + r.x1), keep);
        }
}

// ---- U091: the same operations on bits ---------------------------------------------------------------

BitMask toBits(const Mask& m) {
    return pack(m, false);
}

Mask toMask(const BitMask& b) {
    Mask m;
    m.w = b.w;
    m.h = b.h;
    m.v.resize(static_cast<size_t>(b.w * b.h));
    unpack(b, false, m);
    return m;
}

namespace {
bool nothingToDo(const BitMask& b, int r) {
    return r <= 0 || b.w <= 0 || b.h <= 0;
}

/// the erosion is the dilation of the clear pixels, inverted
void erodeBits(BitMask& b, int r) {
    invert(b);
    dilateBits(b, r);
    invert(b);
}

/// The next run of set bits of row[0, w) at or after x: [a, b), with x left at b; false when there is none.
/// With `flip` all ones: the next run of clear bits (the bits from w on in the last word are no pixels).
inline bool nextRunOfBits(const uint64_t* row, uint64_t flip, int64_t w, int64_t& x, int64_t& a, int64_t& b) {
    if (x >= w) return false;
    const int64_t words = (w + 63) >> 6;
    int64_t j = x >> 6;
    uint64_t v = (row[j] ^ flip) & (~uint64_t{0} << (x & 63));
    while (v == 0) {
        if (++j >= words) return false;
        v = row[j] ^ flip;
    }
    a = (j << 6) + std::countr_zero(v);
    if (a >= w) return false;
    uint64_t u = ~v & (~uint64_t{0} << (a & 63)); // the bits from a on that end the run
    while (u == 0) {
        if (++j >= words) {
            b = x = w;
            return true;
        }
        u = ~(row[j] ^ flip);
    }
    b = x = std::min<int64_t>(w, (j << 6) + std::countr_zero(u));
    return true;
}

/// the word with the bits [a, b) of it set, 0 <= a < b <= 64
inline uint64_t bitsFromTo(int64_t a, int64_t b) {
    return (~uint64_t{0} << a) & (~uint64_t{0} >> (64 - b));
}

/// sets the bits [a, b) of a row, a < b
inline void setBits(uint64_t* row, int64_t a, int64_t b) {
    const int64_t ja = a >> 6, jb = (b - 1) >> 6;
    if (ja == jb) {
        row[ja] |= bitsFromTo(a & 63, ((b - 1) & 63) + 1);
        return;
    }
    row[ja] |= bitsFromTo(a & 63, 64);
    for (int64_t j = ja + 1; j < jb; ++j)
        row[j] = ~uint64_t{0};
    row[jb] |= bitsFromTo(0, ((b - 1) & 63) + 1);
}

/// true when one of the bits [a, b) of a row is set, a < b
inline bool anyBit(const uint64_t* row, int64_t a, int64_t b) {
    const int64_t ja = a >> 6, jb = (b - 1) >> 6;
    if (ja == jb) return (row[ja] & bitsFromTo(a & 63, ((b - 1) & 63) + 1)) != 0;
    if (row[ja] & bitsFromTo(a & 63, 64)) return true;
    for (int64_t j = ja + 1; j < jb; ++j)
        if (row[j]) return true;
    return (row[jb] & bitsFromTo(0, ((b - 1) & 63) + 1)) != 0;
}
} // namespace

// erosion, then dilation
void openMask(BitMask& b, int r) {
    if (nothingToDo(b, r)) return;
    erodeBits(b, r);
    dilateBits(b, r);
}

// dilation, then erosion
void closeMask(BitMask& b, int r) {
    if (nothingToDo(b, r)) return;
    dilateBits(b, r);
    erodeBits(b, r);
}

// The runs of clear pixels and their joins are the ones of fillHoles(Mask&), found a word at a time.
void fillHoles(BitMask& m) {
    struct Run {
        int32_t x0, x1; ///< [x0, x1)
        int32_t id;
    };
    const int64_t w = m.w, h = m.h;
    if (w <= 0 || h <= 0) return;
    std::vector<Run> runs;
    std::vector<size_t> rowStart(static_cast<size_t>(h) + 1, 0);
    std::vector<int32_t> parent;
    std::vector<uint8_t> open; // per root: the border reaches it
    for (int64_t y = 0; y < h; ++y) {
        rowStart[static_cast<size_t>(y)] = runs.size();
        const uint64_t* row = m.row(y);
        size_t above = y > 0 ? rowStart[static_cast<size_t>(y - 1)] : 0;
        const size_t aboveEnd = y > 0 ? rowStart[static_cast<size_t>(y)] : 0;
        int64_t a = 0, b = 0;
        for (int64_t x = 0; nextRunOfBits(row, ~uint64_t{0}, w, x, a, b);) {
            const int32_t id = static_cast<int32_t>(parent.size());
            parent.push_back(id);
            open.push_back(y == 0 || y == h - 1 || a == 0 || b == w ? 1 : 0);
            while (above < aboveEnd && runs[above].x1 <= a)
                ++above;
            for (size_t k = above; k < aboveEnd && runs[k].x0 < b; ++k) {
                const int32_t r0 = findRoot(parent, runs[k].id), r1 = findRoot(parent, id);
                if (r0 == r1) continue;
                parent[static_cast<size_t>(r0)] = r1;
                open[static_cast<size_t>(r1)] = open[static_cast<size_t>(r1)] | open[static_cast<size_t>(r0)];
            }
            runs.push_back({static_cast<int32_t>(a), static_cast<int32_t>(b), id});
        }
    }
    rowStart[static_cast<size_t>(h)] = runs.size();
    for (int64_t y = 0; y < h; ++y)
        for (size_t k = rowStart[static_cast<size_t>(y)]; k < rowStart[static_cast<size_t>(y) + 1]; ++k)
            if (!open[static_cast<size_t>(findRoot(parent, runs[k].id))])
                setBits(m.row(y), runs[k].x0, runs[k].x1);
}

BitMask lonePixels(const BitMask& m) {
    BitMask lone = m;
    if (m.words == 0) return lone;
    const std::vector<uint64_t> empty(static_cast<size_t>(m.words), 0);
    // the pixels of a row with a set pixel to their left, right or, `own` given, at their own place
    const auto spread = [&](const uint64_t* row, int64_t i, bool own) {
        const uint64_t before = i > 0 ? row[i - 1] >> 63 : 0;
        const uint64_t after = i + 1 < m.words ? row[i + 1] << 63 : 0;
        return (row[i] << 1) | before | (row[i] >> 1) | after | (own ? row[i] : 0);
    };
    for (int64_t y = 0; y < m.h; ++y) {
        const uint64_t* above = y > 0 ? m.row(y - 1) : empty.data();
        const uint64_t* below = y + 1 < m.h ? m.row(y + 1) : empty.data();
        const uint64_t* row = m.row(y);
        uint64_t* out = lone.row(y);
        for (int64_t i = 0; i < m.words; ++i)
            if (row[i])
                out[i] = row[i] & ~(spread(above, i, true) | spread(row, i, false) | spread(below, i, true));
    }
    return lone;
}

int64_t countSet(const BitMask& m) {
    int64_t n = 0;
    for (const uint64_t word : m.v)
        n += std::popcount(word);
    return n;
}

// The runs of set pixels and their joins are the ones of keepComponentsWith(Mask&, const Mask&).
void keepComponentsWith(BitMask& m, const BitMask& seed) {
    if (seed.w != m.w || seed.h != m.h) { // a seed of another size holds nothing
        std::fill(m.v.begin(), m.v.end(), uint64_t{0});
        return;
    }
    struct Run {
        int32_t x0, x1; ///< [x0, x1)
        int32_t label;  ///< provisional
    };
    const int64_t w = m.w, h = m.h;
    std::vector<Run> runs;
    std::vector<size_t> rowStart(static_cast<size_t>(h) + 1, 0);
    std::vector<int32_t> parent{0};
    std::vector<uint8_t> seeded{0}; ///< per root: a run of its component holds a set pixel of `seed`
    for (int64_t y = 0; y < h; ++y) {
        rowStart[static_cast<size_t>(y)] = runs.size();
        const uint64_t* row = m.row(y);
        const uint64_t* seedRow = seed.row(y);
        size_t above = y > 0 ? rowStart[static_cast<size_t>(y - 1)] : 0;
        const size_t aboveEnd = y > 0 ? rowStart[static_cast<size_t>(y)] : 0;
        int64_t a = 0, b = 0;
        for (int64_t x = 0; nextRunOfBits(row, 0, w, x, a, b);) {
            while (above < aboveEnd && runs[above].x1 < a)
                ++above;
            int32_t best = 0;
            for (size_t k = above; k < aboveEnd && runs[k].x0 <= b; ++k) {
                const int32_t l = findRoot(parent, runs[k].label);
                if (!best)
                    best = l;
                else if (l != best) {
                    const int32_t lo = std::min(best, l), hi = std::max(best, l);
                    parent[static_cast<size_t>(hi)] = lo;
                    if (seeded[static_cast<size_t>(hi)]) seeded[static_cast<size_t>(lo)] = 1;
                    best = lo;
                }
            }
            if (!best) {
                best = static_cast<int32_t>(parent.size());
                parent.push_back(best);
                seeded.push_back(0);
            }
            if (!seeded[static_cast<size_t>(best)] && anyBit(seedRow, a, b))
                seeded[static_cast<size_t>(best)] = 1;
            runs.push_back({static_cast<int32_t>(a), static_cast<int32_t>(b), best});
        }
    }
    rowStart[static_cast<size_t>(h)] = runs.size();
    for (int64_t y = 0; y < h; ++y) {
        uint64_t* row = m.row(y);
        std::fill(row, row + m.words, uint64_t{0});
        for (size_t k = rowStart[static_cast<size_t>(y)]; k < rowStart[static_cast<size_t>(y) + 1]; ++k)
            if (seeded[static_cast<size_t>(findRoot(parent, runs[k].label))])
                setBits(row, runs[k].x0, runs[k].x1);
    }
}

// ---- U092: 3 x 3 averages, row by row ---------------------------------------------------------------

namespace {
/// A row of n = w * ch values averaged along the row: `out` does not overlap `in`
void averageAlongRow(const float* in, float* out, int64_t w, int64_t ch) {
    const int64_t n = w * ch, last = n - ch;
    for (int64_t c = 0; c < ch; ++c) // the first pixel stands in for the one before it
        out[c] = ((in[c] + in[c]) + in[std::min(ch, last) + c]) / 3;
    for (int64_t k = ch; k < last; ++k)
        out[k] = ((in[k - ch] + in[k]) + in[k + ch]) / 3;
    if (w > 1)
        for (int64_t c = 0; c < ch; ++c) // the last pixel stands in for the one after it
            out[last + c] = ((in[last - ch + c] + in[last + c]) + in[last + c]) / 3;
}

/// Three rows averaged across: `out` may be one of them
void averageAcrossRows(const float* before, const float* row, const float* after, float* out, int64_t n) {
    for (int64_t k = 0; k < n; ++k)
        out[k] = ((before[k] + row[k]) + after[k]) / 3;
}
} // namespace

void average3x3Twice(const float* src, float* dst, int64_t w, int64_t h, int channels) {
    if (w <= 0 || h <= 0 || channels <= 0) return;
    const int64_t ch = channels, n = w * ch;
    // Row y of the result needs rows y - 1 to y + 1 of the first averaging, and those need rows y - 2 to
    // y + 2 of the source. Of each stage the three rows last made are kept: `a` holds the source's rows
    // averaged along the row, `b` the first averaging's rows averaged along the row.
    std::vector<float> rows(static_cast<size_t>(7 * n));
    float* const a = rows.data();
    float* const b = a + 3 * n;
    float* const first = b + 3 * n; // a row of the first averaging
    const auto clamped = [h](int64_t r) { return std::clamp<int64_t>(r, 0, h - 1); };
    int64_t aMade = 0, bMade = 0;
    for (int64_t y = 0; y < h; ++y) {
        for (; bMade <= clamped(y + 1); ++bMade) {
            for (; aMade <= clamped(bMade + 1); ++aMade)
                averageAlongRow(src + aMade * n, a + (aMade % 3) * n, w, ch);
            averageAcrossRows(a + (clamped(bMade - 1) % 3) * n, a + (bMade % 3) * n,
                              a + (clamped(bMade + 1) % 3) * n, first, n);
            averageAlongRow(first, b + (bMade % 3) * n, w, ch);
        }
        // (source rows up to y + 2 have been read: `dst` may be `src`)
        averageAcrossRows(b + (clamped(y - 1) % 3) * n, b + (y % 3) * n, b + (clamped(y + 1) % 3) * n,
                          dst + y * n, n);
    }
}

std::vector<Component> connectedComponents(const Mask& m, std::vector<int32_t>& labels, bool withBoundary) {
    // U072: labelled by runs of set pixels in a row instead of pixel by pixel (a run joins the runs of the
    // row above that it touches, also diagonally). The numbering is the earlier one, by a component's first
    // pixel in reading order, and so are the boundary corners (test_cv_masks compares with the earlier code).
    struct Run {
        int32_t x0, x1; ///< [x0, x1)
        int32_t label;  ///< provisional
    };
    const int64_t w = m.w, h = m.h;
    labels.assign(m.v.size(), 0);
    std::vector<Run> runs;
    std::vector<size_t> rowStart(static_cast<size_t>(h) + 1, 0);
    std::vector<int32_t> parent{0};
    for (int64_t y = 0; y < h; ++y) {
        rowStart[static_cast<size_t>(y)] = runs.size();
        const uint8_t* row = m.v.data() + y * w;
        size_t above = y > 0 ? rowStart[static_cast<size_t>(y - 1)] : 0;
        const size_t aboveEnd = y > 0 ? rowStart[static_cast<size_t>(y)] : 0;
        int64_t a = 0, b = 0; // [a, b)
        for (int64_t x = 0; nextRun(row, w, x, a, b);) {
            // runs above that end left of a - 1 touch neither this run nor a later one
            while (above < aboveEnd && runs[above].x1 < a)
                ++above;
            int32_t best = 0;
            for (size_t k = above; k < aboveEnd && runs[k].x0 <= b; ++k) {
                const int32_t l = findRoot(parent, runs[k].label);
                if (!best)
                    best = l;
                else if (l != best) {
                    parent[static_cast<size_t>(std::max(best, l))] = std::min(best, l);
                    best = std::min(best, l);
                }
            }
            if (!best) {
                best = static_cast<int32_t>(parent.size());
                parent.push_back(best);
            }
            runs.push_back({static_cast<int32_t>(a), static_cast<int32_t>(b), best});
        }
    }
    rowStart[static_cast<size_t>(h)] = runs.size();
    // compact labels: a component's root is its smallest provisional label, the one of its first pixel
    std::vector<int32_t> remap(parent.size(), 0);
    int32_t next = 0;
    for (size_t i = 1; i < parent.size(); ++i) {
        const int32_t r = findRoot(parent, static_cast<int32_t>(i));
        if (!remap[static_cast<size_t>(r)]) remap[static_cast<size_t>(r)] = ++next;
        remap[i] = remap[static_cast<size_t>(r)];
    }
    std::vector<Component> comps(static_cast<size_t>(next));
    for (int32_t i = 0; i < next; ++i) {
        comps[static_cast<size_t>(i)].label = i + 1;
        comps[static_cast<size_t>(i)].x0 = comps[static_cast<size_t>(i)].y0 =
            std::numeric_limits<int64_t>::max();
        comps[static_cast<size_t>(i)].x1 = comps[static_cast<size_t>(i)].y1 = -1;
    }
    for (int64_t y = 0; y < h; ++y)
        for (size_t k = rowStart[static_cast<size_t>(y)]; k < rowStart[static_cast<size_t>(y) + 1]; ++k) {
            Run& r = runs[k];
            r.label = remap[static_cast<size_t>(r.label)];
            std::fill(labels.begin() + (y * w + r.x0), labels.begin() + (y * w + r.x1), r.label);
            Component& c = comps[static_cast<size_t>(r.label - 1)];
            c.area += r.x1 - r.x0;
            c.x0 = std::min<int64_t>(c.x0, r.x0);
            c.y0 = std::min(c.y0, y);
            c.x1 = std::max<int64_t>(c.x1, r.x1 - 1);
            c.y1 = std::max(c.y1, y);
        }
    if (!withBoundary) return comps;
    for (int64_t y = 0; y < h; ++y)
        for (size_t k = rowStart[static_cast<size_t>(y)]; k < rowStart[static_cast<size_t>(y) + 1]; ++k) {
            const Run& r = runs[k];
            const int32_t l = r.label;
            auto& bc = comps[static_cast<size_t>(l - 1)].boundaryCorners;
            const int32_t* row = labels.data() + y * w;
            const bool borderRow = y == 0 || y == h - 1;
            for (int64_t x = r.x0; x < r.x1; ++x) {
                // within a run the neighbours left and right are the run itself, except at its two ends
                const bool edge =
                    borderRow || x == r.x0 || x == r.x1 - 1 || row[x - w] != l || row[x + w] != l;
                if (!edge) continue;
                const double fx = static_cast<double>(x), fy = static_cast<double>(y);
                bc.push_back({fx, fy});
                bc.push_back({fx + 1, fy});
                bc.push_back({fx + 1, fy + 1});
                bc.push_back({fx, fy + 1});
            }
        }
    return comps;
}

namespace {
bool lessXY(Vec2 a, Vec2 b) {
    return a.x < b.x || (a.x == b.x && a.y < b.y);
}

/// Monotone chain over points already in (x, y) order.
std::vector<Vec2> hullOfSorted(std::vector<Vec2> pts) {
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
    if (pts.size() < 3) return pts;
    std::vector<Vec2> h(2 * pts.size());
    size_t k = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        while (k >= 2 && cross(h[k - 1] - h[k - 2], pts[i] - h[k - 2]) <= 0)
            --k;
        h[k++] = pts[i];
    }
    for (size_t i = pts.size() - 1, t = k + 1; i > 0; --i) {
        while (k >= t && cross(h[k - 1] - h[k - 2], pts[i - 1] - h[k - 2]) <= 0)
            --k;
        h[k++] = pts[i - 1];
    }
    h.resize(k - 1);
    return h;
}
} // namespace

std::vector<Vec2> convexHull(std::vector<Vec2> pts) {
    std::sort(pts.begin(), pts.end(), lessXY);
    return hullOfSorted(std::move(pts));
}

std::vector<Vec2> convexHullSorted(std::vector<Vec2> pts) {
    return hullOfSorted(std::move(pts));
}

bool hullOrderLess(Vec2 a, Vec2 b) {
    return lessXY(a, b);
}

Quad RotRect::quad() const {
    const Vec2 u{std::cos(angle), std::sin(angle)}, v{-std::sin(angle), std::cos(angle)};
    const Vec2 a = u * (w / 2), b = v * (h / 2);
    return normalizeQuad({c - a - b, c + a - b, c + a + b, c - a + b});
}

RotRect minAreaRect(const std::vector<Vec2>& hull) {
    RotRect best;
    best.w = best.h = std::numeric_limits<double>::max() / 4;
    if (hull.size() < 3) return RotRect{};
    for (size_t i = 0; i < hull.size(); ++i) {
        const Vec2 e = normalized(hull[(i + 1) % hull.size()] - hull[i]);
        if (norm(e) == 0) continue;
        const Vec2 n = perp(e);
        double minU = std::numeric_limits<double>::max(), maxU = -minU, minV = minU, maxV = -minU;
        for (const Vec2& p : hull) {
            const double u = dot(p, e), v = dot(p, n);
            minU = std::min(minU, u);
            maxU = std::max(maxU, u);
            minV = std::min(minV, v);
            maxV = std::max(maxV, v);
        }
        const double area = (maxU - minU) * (maxV - minV);
        if (area < best.w * best.h) {
            best.w = maxU - minU;
            best.h = maxV - minV;
            best.c = e * ((minU + maxU) / 2) + n * ((minV + maxV) / 2);
            best.angle = std::atan2(e.y, e.x);
        }
    }
    // normalise angle to (-π/4, π/4], swapping w/h for quarter turns
    constexpr double kPi = std::numbers::pi;
    while (best.angle <= -kPi / 4) {
        best.angle += kPi / 2;
        std::swap(best.w, best.h);
    }
    while (best.angle > kPi / 4) {
        best.angle -= kPi / 2;
        std::swap(best.w, best.h);
    }
    return best;
}

RotRect rectWithoutBumps(const std::vector<Vec2>& boundary) {
    constexpr int kParts = 48;          // the parts of a side
    constexpr double kNear = 0.008;     // of the shorter side: no more than a mask's own raggedness
    constexpr double kMostOut = 0.25;   // of the parts: a longer piece is no bump
    constexpr double kLeastNear = 0.6;  // of the parts: the side is straight
    constexpr double kMostTurned = 0.1; // the side to its rectangle
    RotRect rect = minAreaRect(convexHull(boundary));
    std::vector<Vec2> kept;
    for (int round = 0; round < 3; ++round) {
        const std::vector<Vec2>& pts = round == 0 ? boundary : kept;
        const double tol = std::max(2.0, kNear * std::min(rect.w, rect.h));
        if (std::min(rect.w, rect.h) < 2 * kParts) break; // too small to tell
        const Quad q = rect.quad();
        std::vector<char> out(pts.size(), 0);
        bool any = false;
        for (size_t s = 0; s < 4; ++s) {
            const Vec2 a = q.p[s], b = q.p[(s + 1) % 4];
            const double len = norm(b - a);
            const Vec2 d = normalized(b - a), in = perp(d);
            const auto partOf = [&](const Vec2& p) {
                return std::clamp(static_cast<int>(dot(p - a, d) / len * kParts), 0, kParts - 1);
            };
            std::array<double, kParts> first; // how far inside the side the area begins
            first.fill(std::numeric_limits<double>::max());
            for (const Vec2& p : pts)
                first[static_cast<size_t>(partOf(p))] =
                    std::min(first[static_cast<size_t>(partOf(p))], dot(p - a, in));
            std::vector<Vec2> middle; // without the ends, where the neighbouring sides begin
            for (int k = 2; k < kParts - 2; ++k)
                if (first[static_cast<size_t>(k)] < len)
                    middle.push_back({k + 0.5, first[static_cast<size_t>(k)]});
            if (middle.size() < kParts / 2) continue;
            const auto line = fitLineRobust(middle);
            if (!line || std::abs(line->d.x) < 1e-6) continue;
            const double slope = line->d.y / line->d.x;
            if (std::abs(slope) * kParts > kMostTurned * len) continue;
            const auto at = [&](double k) { return line->p.y + (k - line->p.x) * slope; };
            int near = 0, outside = 0;
            std::array<bool, 2> atEnd{}; // both corners out: they are the thing's own, its margin has gaps
            for (int k = 0; k < kParts; ++k) {
                const double off = first[static_cast<size_t>(k)] - at(k + 0.5);
                near += std::abs(off) <= tol;
                if (off >= -tol) continue;
                ++outside;
                if (k < 3) atEnd[0] = true;
                if (k >= kParts - 3) atEnd[1] = true;
            }
            if (outside == 0 || outside > kMostOut * kParts || near < kLeastNear * kParts ||
                (atEnd[0] && atEnd[1]))
                continue;
            for (size_t i = 0; i < pts.size(); ++i)
                if (dot(pts[i] - a, in) < at(dot(pts[i] - a, d) / len * kParts) - tol) {
                    out[i] = 1;
                    any = true;
                }
        }
        if (!any) break;
        std::vector<Vec2> left;
        for (size_t i = 0; i < pts.size(); ++i)
            if (!out[i]) left.push_back(pts[i]);
        kept = std::move(left);
        rect = minAreaRect(convexHull(kept));
    }
    return rect;
}

size_t countNearLine(const std::vector<Vec2>& pts, const Line& l, double dist, size_t toBeat) {
    size_t on = 0;
    for (size_t q = 0; q < pts.size() && on + (pts.size() - q) > toBeat; ++q)
        on += std::abs(signedDistance(l, pts[q])) < dist;
    return on;
}

std::optional<Line> fitLineRobust(const std::vector<Vec2>& pts, std::vector<double>* weightsOut) {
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
                // A median below the best so far needs more than half of the distances below it (for an
                // even number the two middle ones: their mean is not below it unless the lower one is). A
                // line that cannot have that is left as soon as that shows, without its median (U089).
                size_t notBelow = 0;
                for (size_t q = 0; q < n && notBelow <= n / 2; ++q) {
                    absr[q] = std::abs(signedDistance(cand, pts[q]));
                    notBelow += absr[q] >= bestMed;
                }
                if (notBelow > n / 2) continue;
                const double med = medianInPlace(absr);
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
    std::vector<double> res(pts.size()), absr(pts.size());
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
        for (size_t i = 0; i < pts.size(); ++i) {
            res[i] = signedDistance(line, pts[i]);
            absr[i] = std::abs(res[i]);
        }
        const double s = std::max(0.25, 1.4826 * medianInPlace(absr));
        const double c = 4.685 * s;
        for (size_t i = 0; i < pts.size(); ++i) {
            const double u = res[i] / c;
            w[i] = std::abs(u) < 1 ? (1 - u * u) * (1 - u * u) : 0.0;
        }
    }
    if (weightsOut) *weightsOut = w;
    return line;
}

std::optional<Circle> fitCircleRobust(const std::vector<Vec2>& pts) {
    if (pts.size() < 3) return std::nullopt;
    std::vector<double> w(pts.size(), 1.0);
    Circle c{};
    for (int iter = 0; iter < 12; ++iter) {
        // Kasa: x² + y² + D x + E y + F = 0, weighted least squares (3×3 normal equations)
        double a[3][4] = {{0}};
        for (size_t i = 0; i < pts.size(); ++i) {
            const double x = pts[i].x, y = pts[i].y, z = -(x * x + y * y);
            const double row[3] = {x, y, 1.0};
            for (int r = 0; r < 3; ++r) {
                for (int k = 0; k < 3; ++k)
                    a[r][k] += w[i] * row[r] * row[k];
                a[r][3] += w[i] * row[r] * z;
            }
        }
        for (int col = 0; col < 3; ++col) {
            int piv = col;
            for (int r = col + 1; r < 3; ++r)
                if (std::abs(a[r][col]) > std::abs(a[piv][col])) piv = r;
            if (std::abs(a[piv][col]) < 1e-12) return std::nullopt;
            for (int k = 0; k < 4; ++k)
                std::swap(a[col][k], a[piv][k]);
            for (int r = 0; r < 3; ++r) {
                if (r == col) continue;
                const double f = a[r][col] / a[col][col];
                for (int k = col; k < 4; ++k)
                    a[r][k] -= f * a[col][k];
            }
        }
        const double D = a[0][3] / a[0][0], E = a[1][3] / a[1][1], F = a[2][3] / a[2][2];
        c.c = {-D / 2, -E / 2};
        const double r2 = c.c.x * c.c.x + c.c.y * c.c.y - F;
        if (r2 <= 0) return std::nullopt;
        c.r = std::sqrt(r2);
        std::vector<double> res(pts.size()), absr(pts.size());
        for (size_t i = 0; i < pts.size(); ++i) {
            res[i] = norm(pts[i] - c.c) - c.r;
            absr[i] = std::abs(res[i]);
        }
        const double s = std::max(0.25, 1.4826 * median(absr));
        const double k = 4.685 * s;
        for (size_t i = 0; i < pts.size(); ++i) {
            const double u = res[i] / k;
            w[i] = std::abs(u) < 1 ? (1 - u * u) * (1 - u * u) : 0.0;
        }
    }
    return c;
}

std::array<double, 6> fitPoly2(const std::vector<std::array<double, 3>>& xyz) {
    double a[6][7] = {{0}};
    for (const auto& p : xyz) {
        const double x = p[0], y = p[1];
        const double row[6] = {1, x, y, x * x, x * y, y * y};
        for (int r = 0; r < 6; ++r) {
            for (int k = 0; k < 6; ++k)
                a[r][k] += row[r] * row[k];
            a[r][6] += row[r] * p[2];
        }
    }
    for (int r = 0; r < 6; ++r)
        a[r][r] += 1e-9; // ridge for degenerate samples
    for (int col = 0; col < 6; ++col) {
        int piv = col;
        for (int r = col + 1; r < 6; ++r)
            if (std::abs(a[r][col]) > std::abs(a[piv][col])) piv = r;
        for (int k = 0; k < 7; ++k)
            std::swap(a[col][k], a[piv][k]);
        if (std::abs(a[col][col]) < 1e-15) continue;
        for (int r = 0; r < 6; ++r) {
            if (r == col) continue;
            const double f = a[r][col] / a[col][col];
            for (int k = col; k < 7; ++k)
                a[r][k] -= f * a[col][k];
        }
    }
    std::array<double, 6> c{};
    for (int i = 0; i < 6; ++i)
        c[i] = std::abs(a[i][i]) > 1e-15 ? a[i][6] / a[i][i] : 0.0;
    return c;
}

std::array<std::array<double, 6>, 3> Poly2Fit3::fit() const {
    // fitPoly2's elimination with three right-hand sides: the pivots and factors come from the left part,
    // which is the same for the three, and every right-hand column goes through the steps of the one there
    double a[6][9];
    for (int r = 0; r < 6; ++r)
        for (int k = 0; k < 9; ++k)
            a[r][k] = k < r ? a_[k][r] : a_[r][k];
    for (int r = 0; r < 6; ++r)
        a[r][r] += 1e-9; // ridge for degenerate samples
    for (int col = 0; col < 6; ++col) {
        int piv = col;
        for (int r = col + 1; r < 6; ++r)
            if (std::abs(a[r][col]) > std::abs(a[piv][col])) piv = r;
        for (int k = 0; k < 9; ++k)
            std::swap(a[col][k], a[piv][k]);
        if (std::abs(a[col][col]) < 1e-15) continue;
        for (int r = 0; r < 6; ++r) {
            if (r == col) continue;
            const double f = a[r][col] / a[col][col];
            for (int k = col; k < 9; ++k)
                a[r][k] -= f * a[col][k];
        }
    }
    std::array<std::array<double, 6>, 3> c{};
    for (int ch = 0; ch < 3; ++ch)
        for (int i = 0; i < 6; ++i)
            c[static_cast<size_t>(ch)][static_cast<size_t>(i)] =
                std::abs(a[i][i]) > 1e-15 ? a[i][6 + ch] / a[i][i] : 0.0;
    return c;
}

} // namespace fk::cv
