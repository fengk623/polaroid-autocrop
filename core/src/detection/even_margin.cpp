// A margin of one even colour around a file, as an editor adds it: where it ends, and the file without it
// (U125, #131).
#include "detect_internal.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace fk::detail {
namespace {
using Colour = std::array<float, 3>;
constexpr int kParts = 10;               ///< a side is looked at in this many parts of equal length
constexpr float kEven = 0.7f / 255.0f;   ///< a part's row that differs less from the margin is margin
constexpr float kStep = 0.6f / 255.0f;   ///< the least step from the margin to the paper
constexpr float kClear = 1.5f / 255.0f;  ///< a step whose place is measured well
constexpr float kPlain = 6.0f / 255.0f;  ///< a step whose place is measured in each part by itself
constexpr float kPaper = 48.0f / 255.0f; ///< white paper differs from an added margin by no more than this
constexpr float kOther = 3.0f / 255.0f;  ///< a side of another colour than the margin differs by this much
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

namespace {
using Sides = std::array<Side, 4>;
/// The colour of the `kLeast` outermost rows of side `s`.
Colour colourOf(Side& s) {
    Colour mean{};
    for (int64_t d = 0; d < kLeast; ++d)
        for (const Colour& c : s.row(d))
            for (size_t q = 0; q < 3; ++q)
                mean[q] += c[q] / static_cast<float>(kLeast * kParts);
    return mean;
}
float between(const Colour& a, const Colour& b) {
    return largest({a[0] - b[0], a[1] - b[1], a[2] - b[2]});
}
/// Whether row `d` of side `s` is margin of this colour (up to two of its parts may hold something else).
bool isMargin(Side& s, int64_t d, const Colour& margin) {
    return std::count_if(s.row(d).begin(), s.row(d).end(),
                         [&](const Colour& c) { return between(c, margin) > kEven; }) <= 2;
}
bool beginsWith(Side& s, const Colour& margin) {
    for (int64_t d = 0; d < kLeast; ++d)
        if (!isMargin(s, d, margin)) return false;
    return true;
}

/// Whether the step at row `at` runs along the side: an editor's margin does. The ground around a print that
/// lies a little turned (half a degree is 6 px of 700) ends in the same few rows, but nearer at one end.
bool isStraight(Side& s, int64_t at, const Colour& margin) {
    const auto away = [&](size_t part, int64_t d) { return between(s.row(d)[part], margin); };
    std::array<float, kParts> full{}; // how far each part gets from the margin
    for (size_t k = 0; k < full.size(); ++k)
        for (int64_t d = at; d <= at + 7; ++d)
            full[k] = std::max(full[k], away(k, d));
    auto sorted = full;
    std::sort(sorted.begin(), sorted.end());
    std::vector<double> row; // where each part is half way there
    for (size_t k = 1; k + 1 < full.size(); ++k) {
        const float half = std::min(full[k], 1.4f * sorted[sorted.size() / 2]) / 2;
        int64_t d = std::max<int64_t>(at - 7, 1);
        while (d < at + 7 && away(k, d) < half)
            ++d;
        const float a = away(k, d - 1), b = away(k, d);
        row.push_back(static_cast<double>(d) - (b > a ? std::clamp((b - half) / (b - a), 0.0f, 1.0f) : 0));
    }
    std::vector<double> slopes; // (the middle one: single parts may hold something else)
    for (size_t a = 0; a < row.size(); ++a)
        for (size_t b = a + 1; b < row.size(); ++b)
            slopes.push_back((row[b] - row[a]) / static_cast<double>(b - a));
    std::nth_element(slopes.begin(), slopes.begin() + static_cast<std::ptrdiff_t>(slopes.size() / 2),
                     slopes.end());
    return std::abs(slopes[slopes.size() / 2]) * kParts <= 1.5;
}

/// Where a margin ends on the sides `on` (at least one), whose outermost rows have these colours; 0 on the
/// others. `clearOnly`: each end has to be a clear step, or as far in as the clear ones; `plainOnly`: a plain
/// one, straight along the side.
std::vector<EvenMargin> marginOn(Sides& sides, const std::vector<size_t>& on,
                                 const std::array<Colour, 4>& margin, int64_t least,
                                 const std::array<int64_t, 4>& deepest, bool clearOnly, bool plainOnly) {
    // (a JPEG's blocks carry a trace of the paper up to 16 px out into the margin)
    const int64_t reach = std::clamp<int64_t>(least * 3 / 125, 4, 19);
    EvenMargin out{};
    std::array<float, 4> steps{};
    for (const size_t side : on) {
        Side& s = sides[side];
        int64_t calm = kLeast; // so many rows are margin all along the side
        while (calm < deepest[side] && isMargin(s, calm, margin[side]))
            ++calm;
        for (int64_t d = kLeast; d < std::min(calm + reach, deepest[side]); ++d) {
            const float g = stepAt(s, d);
            // the steepest place of the first step; a later one only when the first is no more than a trace
            if (g > 0 &&
                (steps[side] == 0 || (d <= out[side] + 3 ? g > steps[side] : g >= 3.0f * steps[side]))) {
                steps[side] = g;
                out[side] = d;
            }
        }
    }
    for (const size_t side : on)
        if ((clearOnly || plainOnly) && steps[side] >= kPlain &&
            !isStraight(sides[side], out[side], margin[side]))
            return {};
    if (plainOnly && std::any_of(on.begin(), on.end(), [&](size_t side) { return steps[side] < kPlain; }))
        return {};
    const auto notSeen = std::count_if(on.begin(), on.end(), [&](size_t side) { return out[side] == 0; });
    if (notSeen > (on.size() > 2 ? 1 : 0)) return {};
    // An editor's margin is mostly as wide on all sides. Where the paper has nearly the margin's colour, the
    // step is seen a few px off, or not at all: such a side has the width of those that are seen well.
    std::vector<int64_t> well;
    for (const size_t side : on)
        if (steps[side] >= kClear) well.push_back(out[side]);
    std::sort(well.begin(), well.end());
    const bool alike = well.size() >= 2 && well.back() - well.front() <= 2;
    // U145: the sides across from each other may have the same width instead: an editor that adds 5 % adds
    // more at the top and the bottom of an upright picture than at its left and right. Only when the three
    // others end at paper: an Instax Mini's own frame looks like that too, and ends at its picture.
    const auto asAcross = [&](size_t side) {
        const size_t a = (side + 1) % 4, b = (side + 3) % 4;
        return on.size() == 4 && std::abs(out[a] - out[b]) <= 2 &&
               std::max({steps[a], steps[b], steps[(side + 2) % 4]}) <= kPaper;
    };
    for (const size_t side : on) {
        if (steps[side] >= kClear) continue;
        const bool seen = out[side] > 0;
        const bool byPairs = !alike && well.size() == 3 && asAcross(side);
        const int64_t width = alike ? well[well.size() / 2] : byPairs ? out[(side + 2) % 4] : 0;
        if (width > 0 && (!seen || std::abs(out[side] - width) <= reach))
            out[side] = width;
        else if (!seen || clearOnly)
            return {};
    }
    // Three sides alike and one wider: a margin that is wider there, or paper of the margin's colour, whose
    // step is not to be seen; what was found is then the picture's edge.
    std::vector<EvenMargin> all{out};
    if (on.size() < 4) return all;
    std::array<size_t, 4> by{0, 1, 2, 3};
    std::sort(by.begin(), by.end(), [&](size_t a, size_t b) { return out[a] < out[b]; });
    if (out[by[2]] - out[by[0]] <= 2 && out[by[3]] - out[by[1]] > 2) {
        all.push_back(out);
        all[1][by[3]] = out[by[1]];
    } else {
        for (size_t side = 0; side < 4; ++side) {
            const size_t opposite = (side + 2) % 4;
            if (out[side] - out[opposite] <= 2 || !asAcross(side)) continue;
            all.push_back(out);
            all.back()[side] = out[opposite];
        }
    }
    return all;
}
} // namespace

std::vector<EvenMargin> flatMargin(const Proxy& p) {
    const int64_t least = std::min(p.width, p.height);
    if (least < 100) return {};
    // Pixel `k` along row `d` from the border of side `side`.
    const auto at = [&](size_t side, int64_t d, int64_t k) {
        return side == 0   ? p.px(k, d)
               : side == 1 ? p.px(p.width - 1 - d, k)
               : side == 2 ? p.px(k, p.height - 1 - d)
                           : p.px(d, k);
    };
    const auto away = [](const float* a, const Colour& b) {
        return largest({a[0] - b[0], a[1] - b[1], a[2] - b[2]});
    };
    // a JPEG's blocks (16 px with halved colours) hold a trace of the paper out in the margin
    const int64_t block = std::max<int64_t>(2, 18 / p.scale), inside = std::max<int64_t>(4, 20 / p.scale);
    const auto lengthOf = [&](size_t side) { return side % 2 == 0 ? p.width : p.height; };
    const auto depthOf = [&](size_t side) { return side % 2 == 0 ? p.height : p.width; };
    std::array<int64_t, 4> flat{}; // so many rows are of one value
    std::optional<Colour> margin;
    for (size_t side = 0; side < 4; ++side) {
        const int64_t length = lengthOf(side), deepest = depthOf(side) * 2 / 5;
        const float* first = at(side, 0, length / 2);
        const Colour c{first[0], first[1], first[2]};
        // (white paper that is brighter than the scanner reads, or a black ground, is flat, too)
        if (std::min({c[0], c[1], c[2]}) > 254.5f / 255 || std::max({c[0], c[1], c[2]}) < 1.5f / 255)
            continue;
        const auto isFlat = [&](int64_t d) {
            int64_t other = 0;
            for (int64_t k = 0; k < length && other * 60 <= length; ++k)
                other += away(at(side, d, k), c) > 1e-4f ? 1 : 0;
            return other * 60 <= length;
        };
        while (flat[side] < deepest && isFlat(flat[side]))
            ++flat[side];
        if (flat[side] < 2) continue;
        if (flat[side] == deepest) return {};                 // no paper to be seen
        if (margin && between(c, *margin) > 1e-4f) return {}; // two colours: no one margin
        margin = c;
    }
    if (!margin) return {};
    for (int64_t& rows : flat)
        rows = rows < 2 ? 0 : rows;
    std::vector<EvenMargin> out(2);
    std::array<bool, 4> unclear{};
    std::array<std::vector<float>, 4> levels; // (of the unclear sides, from the file's border inwards)
    for (size_t side = 0; side < 4; ++side) {
        const int64_t length = lengthOf(side), from = flat[side], rows = block + inside;
        if (from + rows >= depthOf(side)) return {};
        // How many levels the pixels of a row are from the margin, on average: also where the paper is as
        // bright as the margin its grain shows.
        const auto levelsOff = [&](int64_t begin, int64_t end) {
            std::vector<float> off;
            for (int64_t d = from; d < from + rows; ++d) {
                double sum = 0;
                for (int64_t k = begin; k < end; ++k)
                    sum += away(at(side, d, k), *margin);
                off.push_back(static_cast<float>(sum * 255 / static_cast<double>(end - begin)));
            }
            return off;
        };
        const auto off = levelsOff(length * 36 / 100, length * 64 / 100);
        const auto row = [&](int64_t d) { return d < 0 ? 0.0f : off[static_cast<size_t>(d)]; };
        std::vector<float> paper(off.end() - static_cast<std::ptrdiff_t>(inside), off.end());
        std::nth_element(paper.begin(), paper.begin() + static_cast<std::ptrdiff_t>(paper.size() / 2),
                         paper.end());
        if (from == 0) {
            // A margin so thin that a JPEG's outermost blocks hold paper, too: its colour with less than the
            // grain. U139: and no more than two levels off it, or a tenth of a strong step, with a row that
            // has its colour, unless the margin is as wide here as on another side. (Paper two levels off the
            // margin that got darker further in was cut there.)
            const float ends = off[0] + off[1], within = paper[paper.size() / 2];
            const auto begin = off.begin(), end = begin + std::max<int64_t>(3, 12 / p.scale);
            if (ends > 0.7f * within) continue;
            unclear[side] = ends > std::max(4.0f, 0.1f * within) || *std::min_element(begin, end) >= 0.5f;
            if (unclear[side]) levels[side] = off;
        }
        // U139 (#131): the picture begins up to 4 mm from the paper's side, in a small file within these
        // rows, and a hundred levels hide a step of two. At the paper's corners there is no picture: the rows
        // that are far off the margin only in the middle, and those that a JPEG block shares with them, say
        // nothing.
        const int64_t before = flat[side % 2 == 0 ? 3 : 0], behind = flat[side % 2 == 0 ? 1 : 2],
                      corner = std::max<int64_t>(4, (length - before - behind) * 45 / 1000);
        if (before + corner > length - behind - corner) return {};
        const auto corner1 = levelsOff(before, before + corner),
                   corner2 = levelsOff(length - behind - corner, length - behind);
        int64_t last = block;
        for (int64_t d = 0; d < rows; ++d) {
            const auto i = static_cast<size_t>(d);
            if (off[i] > 15 && off[i] > 4 * std::max(corner1[i], corner2[i])) {
                last = std::clamp<int64_t>(d - std::max<int64_t>(1, 10 / p.scale), 1, block);
                break;
            }
        }
        // The paper begins at the first step that is half of the greatest one, or 7 levels in two rows (U139:
        // the greatest was where a pale rim of the paper gives way to the rest of it), but not before rows
        // that have the margin's value again: up to there it was the trace of a JPEG's block.
        const auto step = [&](int64_t d) { return row(d) + row(d + 1) - row(d - 1) - row(d - 2); };
        const auto beginsWithin = [&](int64_t end) {
            int64_t d = from == 0 ? 1 : 0;
            for (int64_t i = d; i < end; ++i)
                if (row(i) < 0.3f) d = i + 1;
            d = std::min(d, end - 1);
            float most = 0;
            for (int64_t i = d; i < end; ++i)
                most = std::max(most, step(i));
            if (most <= 0) return from > 0 ? from + d : 0;
            const float enough = std::min(0.5f * most, 7.0f);
            while (step(d) < enough || (d + 1 < end && step(d + 1) > step(d)))
                ++d;
            return from + d;
        };
        out[0][side] = beginsWithin(last);
        out[1][side] = beginsWithin(block);
    }
    for (EvenMargin& m : out)
        for (size_t side = 0; side < 4; ++side) {
            if (!unclear[side]) continue;
            bool same = false;
            for (size_t other = 0; other < 4; ++other)
                same = same || (flat[other] > 0 && std::abs(m[other] - m[side]) <= 2);
            // U146: and what lies before the paper is nearer to the margin's colour than the paper: a print's
            // own dark edge, 6 px wide in a file of 500, was cut off for a margin of 5 px across from it.
            const auto& off = levels[side];
            const auto end = std::min(m[side], static_cast<int64_t>(off.size()) - 4);
            const float before = std::accumulate(off.begin(), off.begin() + end, 0.0f),
                        after = std::accumulate(off.begin() + end, off.begin() + end + 4, 0.0f) / 4;
            if (!same || before > 0.6f * after * static_cast<float>(end)) m[side] = 0;
        }
    if (out[1] == out[0]) out.pop_back();
    return out;
}

namespace {
/// The file at 1000 px on its longer side: the scan's grain does not count.
struct SmallFile {
    int64_t w = 0, h = 0;
    std::vector<Colour> px;

    explicit SmallFile(const Proxy& p) {
        const int64_t cell = std::max<int64_t>(1, (std::max(p.width, p.height) + 999) / 1000);
        w = p.width / cell;
        h = p.height / cell;
        px.resize(static_cast<size_t>(w * h));
        for (int64_t y = 0; y < h * cell; ++y)
            for (int64_t x = 0; x < w * cell; ++x) {
                const float* c = p.px(x, y);
                Colour& to = px[static_cast<size_t>(y / cell * w + x / cell)];
                for (size_t q = 0; q < 3; ++q)
                    to[q] += c[q] / static_cast<float>(cell * cell);
            }
    }
    /// How much of the rows (columns) `begin` to `end`, without `off` pixels at both ends, is of one colour:
    /// within `levels` of its median.
    double even(bool rows, int64_t begin, int64_t end, float levels, int64_t off = 0) const {
        std::vector<const Colour*> in;
        for (int64_t d = begin; d < end; ++d)
            for (int64_t k = off; k < (rows ? w : h) - off; ++k)
                in.push_back(&px[static_cast<size_t>(rows ? d * w + k : k * w + d)]);
        Colour middle{};
        std::vector<float> one(in.size());
        for (size_t q = 0; q < 3; ++q) {
            std::transform(in.begin(), in.end(), one.begin(), [q](const Colour* c) { return (*c)[q]; });
            const auto mid = one.begin() + static_cast<std::ptrdiff_t>(one.size() / 2);
            std::nth_element(one.begin(), mid, one.end());
            middle[q] = *mid;
        }
        const auto near = std::count_if(in.begin(), in.end(),
                                        [&](const Colour* c) { return between(*c, middle) <= levels / 255; });
        return static_cast<double>(near) / static_cast<double>(in.size());
    }
};
} // namespace

bool hasAGapAcross(const Proxy& p) {
    const SmallFile f(p);
    const int64_t least = std::min(f.w, f.h);
    if (least < 60) return false;
    const int64_t side = std::max<int64_t>(3, least / 100), enough = side;
    for (const bool rows : {true, false}) {
        const int64_t depth = rows ? f.h : f.w;
        if (f.even(rows, 1, 1 + side, 14) >= 0.8 || f.even(rows, depth - 1 - side, depth - 1, 14) >= 0.8)
            continue;
        int64_t run = 0;
        for (int64_t d = depth / 10; d < depth - depth / 10; ++d) {
            run = f.even(rows, d, d + 1, 14) >= 0.92 ? run + 1 : 0;
            if (run >= enough) return true;
        }
    }
    return false;
}

bool hasPaperAtItsSides(const Proxy& p) {
    const SmallFile f(p);
    const int64_t least = std::min(f.w, f.h);
    if (least < 60) return true;
    // (every type's paper is at least 4 % wide; the file's very border may be another print's or a shade's)
    // U147: or further in: a margin of 1 % that was added, or a sliver of the ground, lies before the paper.
    struct Strip {
        int64_t from, to;
        double enough;
    };
    const Strip outer{std::max<int64_t>(1, least * 6 / 1000), std::max<int64_t>(4, least * 3 / 100), 0.57};
    const Strip inner{least * 20 / 1000, std::max<int64_t>(least * 20 / 1000 + 3, least * 44 / 1000), 0.7};
    const auto hasPaper = [&](bool rows, bool atTheEnd) {
        const int64_t depth = rows ? f.h : f.w;
        for (const Strip& t : {outer, inner})
            if (f.even(rows, atTheEnd ? depth - t.to : t.from, atTheEnd ? depth - t.from : t.to, 8, t.to) >=
                t.enough)
                return true;
        return false;
    };
    const int sides =
        hasPaper(true, false) + hasPaper(true, true) + hasPaper(false, false) + hasPaper(false, true);
    return sides >= 2;
}

std::vector<EvenMargin> evenMargins(const Proxy& p, bool plainOnly) {
    const int64_t least = std::min(p.width, p.height);
    if (least < 100) return {};
    Sides sides{Side(p, 0), Side(p, 1), Side(p, 2), Side(p, 3)};
    std::array<Colour, 4> colours{};
    Colour around{};
    for (size_t side = 0; side < 4; ++side) {
        colours[side] = colourOf(sides[side]);
        for (size_t q = 0; q < 3; ++q)
            around[q] += colours[side][q] / 4;
    }
    if (std::all_of(sides.begin(), sides.end(), [&](Side& s) { return beginsWith(s, around); }))
        return marginOn(sides, {0, 1, 2, 3}, {around, around, around, around}, least,
                        {least / 4, least / 4, least / 4, least / 4}, false, plainOnly);
    // U130 (#131): a margin on some sides only. The others show the print's paper, which can be as even (a
    // print drawn by an app): each colour is tried, the one of the most sides first. Real paper is nearly
    // even, too, and has steps of less than a level: only a clear step counts.
    std::vector<std::vector<size_t>> groups;
    for (size_t side = 0; side < 4; ++side) {
        if (!beginsWith(sides[side], colours[side])) continue;
        const auto same = std::find_if(groups.begin(), groups.end(), [&](const std::vector<size_t>& g) {
            return between(colours[g[0]], colours[side]) <= kEven;
        });
        if (same == groups.end())
            groups.push_back({side});
        else
            same->push_back(side);
    }
    std::stable_sort(groups.begin(), groups.end(),
                     [](const auto& a, const auto& b) { return a.size() > b.size(); });
    // (a third of a card's length beside an Instax Mini is a third of the file)
    const int64_t down = p.height * 2 / 5, across = p.width * 2 / 5;
    const std::array<int64_t, 4> deepest{down, across, down, across};
    // (a margin that is a little brighter on one side than on the other, as a scanner's lid: all sides at
    // once)
    size_t even = 0;
    for (const std::vector<size_t>& on : groups)
        even += on.size();
    if (even == 4) groups.insert(groups.begin(), {0, 1, 2, 3});
    std::vector<EvenMargin> all;
    for (const std::vector<size_t>& on : groups) {
        // (a side of nearly this colour: a margin all around that is not quite even, or simply the paper)
        const bool alone = std::all_of(sides.begin(), sides.end(), [&](const Side& s) {
            const auto side = static_cast<size_t>(&s - sides.data());
            return std::find(on.begin(), on.end(), side) != on.end() ||
                   between(colours[on[0]], colours[side]) >= kOther;
        });
        if (!alone) continue;
        for (const EvenMargin& m : marginOn(sides, on, colours, least, deepest, true, plainOnly))
            all.push_back(m);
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
