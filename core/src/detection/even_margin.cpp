// A margin of one even colour around a file, as an editor adds it: where it ends, and the file without it
// (U125, #131).
#include "detect_internal.hpp"

#include <algorithm>
#include <cmath>

namespace fk::detail {
namespace {
using Colour = std::array<float, 3>;
constexpr int kParts = 10;               ///< a side is looked at in this many parts of equal length
constexpr float kEven = 0.7f / 255.0f;   ///< a part's row that differs less from the margin is margin
constexpr float kStep = 0.6f / 255.0f;   ///< the least step from the margin to the paper
constexpr float kClear = 1.5f / 255.0f;  ///< a step whose place is measured well
constexpr int64_t kLeast = 3, kRows = 4; ///< the thinnest margin; rows compared before and after a step

float largest(const Colour& c) {
    return std::max({std::abs(c[0]), std::abs(c[1]), std::abs(c[2])});
}
float middle(std::array<float, kParts - 4> v) {
    std::sort(v.begin(), v.end());
    return 0.5f * (v[v.size() / 2 - 1] + v[v.size() / 2]);
}

/// The rows along one side of the file, from the border inwards: the mean colour of each part of each row.
class Side {
  public:
    Side(const Proxy& p, int side) : p_(p), side_(side) {}
    int64_t length() const { return side_ % 2 == 0 ? p_.width : p_.height; }
    /// Row `d` from the border.
    const std::array<Colour, kParts>& row(int64_t d) {
        while (static_cast<int64_t>(rows_.size()) <= d)
            rows_.push_back(read(static_cast<int64_t>(rows_.size())));
        return rows_[static_cast<size_t>(d)];
    }

  private:
    std::array<Colour, kParts> read(int64_t d) const {
        std::array<Colour, kParts> out{};
        for (int part = 0; part < kParts; ++part) {
            const int64_t from = length() * part / kParts, to = length() * (part + 1) / kParts;
            double sum[3] = {0, 0, 0};
            for (int64_t k = from; k < to; ++k) {
                const float* c = side_ == 0   ? p_.px(k, d)
                                 : side_ == 1 ? p_.px(p_.width - 1 - d, k)
                                 : side_ == 2 ? p_.px(k, p_.height - 1 - d)
                                              : p_.px(d, k);
                for (int q = 0; q < 3; ++q)
                    sum[q] += c[q];
            }
            for (int q = 0; q < 3; ++q)
                out[static_cast<size_t>(part)][static_cast<size_t>(q)] =
                    static_cast<float>(sum[q] / static_cast<double>(to - from));
        }
        return out;
    }
    const Proxy& p_;
    int side_;
    std::vector<std::array<Colour, kParts>> rows_;
};

/// The step between the rows before `d` and those from `d` on, when it lies straight across the middle of
/// the side: 0 when it does not.
float stepAt(Side& s, int64_t d) {
    std::array<std::array<float, kParts - 4>, 3> by{};
    for (size_t part = 0; part < kParts - 4; ++part)
        for (size_t q = 0; q < 3; ++q) {
            float in = 0, out = 0;
            for (int64_t k = 0; k < kRows; ++k)
                in += s.row(d + k)[part + 2][q];
            const int64_t before = std::min(d, kRows);
            for (int64_t k = 1; k <= before; ++k)
                out += s.row(d - k)[part + 2][q];
            by[q][part] = in / static_cast<float>(kRows) - out / static_cast<float>(before);
        }
    float step = 0;
    size_t q = 0;
    for (size_t c = 0; c < 3; ++c)
        if (const float m = middle(by[c]); std::abs(m) > std::abs(step)) {
            step = m;
            q = c;
        }
    if (std::abs(step) < kStep) return 0;
    const auto along = std::count_if(by[q].begin(), by[q].end(), [&](float v) { return v / step >= 0.4f; });
    return along >= kParts - 5 ? std::abs(step) : 0;
}
} // namespace

std::vector<EvenMargin> evenMargins(const Proxy& p) {
    const int64_t least = std::min(p.width, p.height);
    if (least < 100) return {};
    std::array<Side, 4> sides{Side(p, 0), Side(p, 1), Side(p, 2), Side(p, 3)};
    // the margin's colour, the same all around the file's border
    Colour margin{};
    for (Side& s : sides)
        for (int64_t d = 0; d < kLeast; ++d)
            for (const Colour& c : s.row(d))
                for (size_t q = 0; q < 3; ++q)
                    margin[q] += c[q] / static_cast<float>(4 * kLeast * kParts);
    const auto off = [&](const Colour& c) {
        return largest({c[0] - margin[0], c[1] - margin[1], c[2] - margin[2]});
    };
    for (Side& s : sides)
        for (int64_t d = 0; d < kLeast; ++d)
            if (std::count_if(s.row(d).begin(), s.row(d).end(),
                              [&](const Colour& c) { return off(c) > kEven; }) > 2)
                return {};
    const int64_t deepest = least / 4;
    // (a JPEG's blocks carry a trace of the paper up to 16 px out into the margin)
    const int64_t reach = std::clamp<int64_t>(least * 3 / 125, 4, 19);
    EvenMargin out{};
    std::array<float, 4> steps{};
    for (size_t side = 0; side < 4; ++side) {
        Side& s = sides[side];
        int64_t calm = kLeast; // so many rows are margin all along the side
        while (calm < deepest && std::count_if(s.row(calm).begin(), s.row(calm).end(),
                                               [&](const Colour& c) { return off(c) > kEven; }) <= 2)
            ++calm;
        for (int64_t d = kLeast; d < std::min(calm + reach, deepest); ++d) {
            const float g = stepAt(s, d);
            // the steepest place of the first step; a later one only when the first is no more than a trace
            if (g > 0 &&
                (steps[side] == 0 || (d <= out[side] + 3 ? g > steps[side] : g >= 3.0f * steps[side]))) {
                steps[side] = g;
                out[side] = d;
            }
        }
    }
    if (std::count(out.begin(), out.end(), 0) > 1) return {};
    // An editor's margin is mostly as wide on all sides. Where the paper has nearly the margin's colour, the
    // step is seen a few px off, or not at all: such a side has the width of those that are seen well.
    std::vector<int64_t> well;
    for (size_t side = 0; side < 4; ++side)
        if (steps[side] >= kClear) well.push_back(out[side]);
    std::sort(well.begin(), well.end());
    const bool alike = well.size() >= 2 && well.back() - well.front() <= 2;
    for (size_t side = 0; side < 4; ++side) {
        if (steps[side] >= kClear) continue;
        const bool seen = out[side] > 0;
        if (alike && (!seen || std::abs(out[side] - well[well.size() / 2]) <= reach))
            out[side] = well[well.size() / 2];
        else if (!seen)
            return {};
    }
    // Three sides alike and one wider: a margin that is wider there, or paper of the margin's colour, whose
    // step is not to be seen; what was found is then the picture's edge.
    std::vector<EvenMargin> all{out};
    std::array<size_t, 4> by{0, 1, 2, 3};
    std::sort(by.begin(), by.end(), [&](size_t a, size_t b) { return out[a] < out[b]; });
    if (out[by[2]] - out[by[0]] <= 2 && out[by[3]] - out[by[1]] > 2) {
        all.push_back(out);
        all[1][by[3]] = out[by[1]];
    }
    return all;
}

PartOfScan::PartOfScan(ImageSource& whole, int64_t x0, int64_t y0, int64_t width, int64_t height)
    : whole_(whole), info_(whole.info()), x0_(x0), y0_(y0) {
    info_.width = width;
    info_.height = height;
}
Status PartOfScan::readRows(int64_t y0, int64_t rows, int64_t x0, int64_t width, uint8_t* dst,
                            size_t dstStride) {
    if (y0 < 0 || x0 < 0 || rows < 0 || width < 0 || y0 + rows > info_.height || x0 + width > info_.width)
        return makeError(Errc::invalid_argument, "Row request outside the image");
    return whole_.readRows(y0_ + y0, rows, x0_ + x0, width, dst, dstStride);
}

Proxy partOf(const Proxy& p, int64_t x0, int64_t y0, SizeI part) {
    Proxy out;
    out.scale = p.scale;
    out.linearSource = p.linearSource;
    out.sourceWidth = part.w;
    out.sourceHeight = part.h;
    out.width = std::min(p.width - x0, (part.w + p.scale - 1) / p.scale);
    out.height = std::min(p.height - y0, (part.h + p.scale - 1) / p.scale);
    out.rgb.resize(static_cast<size_t>(out.width * out.height) * 3);
    for (int64_t y = 0; y < out.height; ++y)
        std::copy_n(p.px(x0, y0 + y), static_cast<size_t>(out.width) * 3,
                    out.rgb.data() + static_cast<size_t>(y * out.width) * 3);
    return out;
}

} // namespace fk::detail
