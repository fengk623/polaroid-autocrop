#include "fk/glare.hpp"

#include "detection/detect_internal.hpp"
#include "fk/memory.hpp"
#include "pixel_ops.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <numeric>
#include <utility>

namespace fk {
namespace {
constexpr int kGrid = 64; ///< cells along each side of the picture
constexpr int kSub = 6;   ///< samples along each side of a cell
/// #157: the share of what shows dark detail that is taken for the picture's own. A light sky or a white car
/// has no darker parts than a reflection leaves, and nothing in one picture tells them apart: only what is
/// lighter than most of the picture counts.
constexpr double kOwnShare = 0.7;

/// The picture area as a quad: itself, or the box around a round one.
std::optional<Quad> quadAround(const Shape& s) {
    if (!isValid(s)) return std::nullopt;
    if (s.kind == ShapeKind::quad) return s.quad;
    const RectD b = boundsOf(s);
    return rectQuad(b.x0, b.y0, b.x1, b.y1);
}

double quantile(std::vector<float>& v, double q) {
    const auto k = static_cast<size_t>(std::lround(q * static_cast<double>(v.size() - 1)));
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(k), v.end());
    return v[k];
}

using Grid = std::vector<float>;
size_t cell(int x, int y) {
    return static_cast<size_t>(y) * kGrid + static_cast<size_t>(x);
}

/// A quantile of the (2r + 1)² cells around each cell.
Grid quantileAround(const Grid& g, int r, double q) {
    Grid out(g.size());
    std::vector<float> near;
    for (int y = 0; y < kGrid; ++y)
        for (int x = 0; x < kGrid; ++x) {
            near.clear();
            for (int j = std::max(0, y - r); j <= std::min(kGrid - 1, y + r); ++j)
                for (int i = std::max(0, x - r); i <= std::min(kGrid - 1, x + r); ++i)
                    near.push_back(g[cell(i, j)]);
            out[cell(x, y)] = static_cast<float>(quantile(near, q));
        }
    return out;
}

/// Gaussian blur; the grid's border cells continue outwards.
Grid blurred(const Grid& g, double sigma) {
    const int r = static_cast<int>(std::ceil(3 * sigma));
    std::vector<double> k(static_cast<size_t>(r) + 1);
    double sum = 0;
    for (int i = 0; i <= r; ++i) {
        k[static_cast<size_t>(i)] = std::exp(-0.5 * i * i / (sigma * sigma));
        sum += i ? 2 * k[static_cast<size_t>(i)] : k[0];
    }
    const auto pass = [&](const Grid& in, bool across) {
        Grid out(in.size());
        for (int y = 0; y < kGrid; ++y)
            for (int x = 0; x < kGrid; ++x) {
                double v = 0;
                for (int i = -r; i <= r; ++i) {
                    const int a = std::clamp((across ? x : y) + i, 0, kGrid - 1);
                    v += k[static_cast<size_t>(std::abs(i))] * in[across ? cell(a, y) : cell(x, a)];
                }
                out[cell(x, y)] = static_cast<float>(v / sum);
            }
        return out;
    };
    return pass(pass(g, true), false);
}

/// How dark the darkest things around each place are, and how much that says. Reflected light lifts the dark
/// ones; an even part of the picture (a sky) has none, and says nothing about it.
struct Detail {
    Grid dark, weight;
};
constexpr size_t kPerCell = static_cast<size_t>(kSub) * kSub;

Detail detailOf(const Shape& picture, const std::vector<float>& darkest, int around) {
    Grid dark(static_cast<size_t>(kGrid) * kGrid), bright(dark.size());
    std::vector<float> v;
    for (size_t c = 0; c < dark.size(); ++c) {
        const auto from = darkest.begin() + static_cast<std::ptrdiff_t>(c * kPerCell);
        v.assign(from, from + static_cast<std::ptrdiff_t>(kPerCell));
        dark[c] = static_cast<float>(quantile(v, 0.08));
        bright[c] = static_cast<float>(quantile(v, 0.92));
    }
    dark = quantileAround(dark, around, 0.06);
    bright = quantileAround(bright, around, 0.90);
    Grid weight(dark.size());
    for (size_t c = 0; c < dark.size(); ++c) {
        const double t = std::clamp((bright[c] - dark[c] - 0.12) / 0.23, 0.0, 1.0);
        weight[c] = static_cast<float>(t * t + 1e-4);
        if (picture.kind == ShapeKind::ellipse) {
            const double x = (static_cast<double>(c % kGrid) + 0.5) / kGrid - 0.5,
                         y = (static_cast<double>(c / kGrid) + 0.5) / kGrid - 0.5;
            if (std::hypot(x, y) > 0.46) weight[c] = 0; // the frame in the corners of the box
        }
    }
    return {std::move(dark), std::move(weight)};
}

/// The darkness that `share` of the weight of `cells` does not exceed.
double darkLevel(const Detail& d, std::vector<size_t> cells, double share) {
    std::sort(cells.begin(), cells.end(), [&](size_t a, size_t b) { return d.dark[a] < d.dark[b]; });
    double all = 0, seen = 0, level = 0;
    for (const size_t c : cells)
        all += d.weight[c];
    for (const size_t c : cells) {
        level = d.dark[c];
        seen += d.weight[c];
        if (seen >= share * all) break;
    }
    return level;
}

/// Reflected light looked for in the whole picture.
Grid lightFound(const Detail& d) {
    std::vector<size_t> all(d.dark.size());
    std::iota(all.begin(), all.end(), size_t{0});
    const double own = darkLevel(d, std::move(all), kOwnShare); // what the picture's own dark parts have
    Grid lifted(d.dark.size());
    for (size_t c = 0; c < lifted.size(); ++c)
        lifted[c] = d.weight[c] * static_cast<float>(std::max(0.0, d.dark[c] - own));
    const Grid sum = blurred(lifted, 0.07 * kGrid), known = blurred(d.weight, 0.07 * kGrid);
    Grid light(d.dark.size());
    for (size_t c = 0; c < light.size(); ++c)
        light[c] = 0.95f * std::min(sum[c] / (known[c] + 0.02f), d.dark[c] + 0.02f);
    return blurred(light, 1.0);
}

/// The highest smooth bump that fits under what is lifted inside a mark: 1 = the mark's centre, 0 = its edge.
/// Reflected light is such a bump. Without this limit a light subject under a generous mark, or a mark
/// without a reflection, would lose its own light (#157): the dark parts it does have keep the bump low.
class Bump {
  public:
    Bump(const Detail& d, const std::vector<double>& away, double own) {
        constexpr double kCore = 0.75;  // beyond it the bump is too low to tell its height
        constexpr double kUnder = 0.10; // share of what is seen that may lie below the bump
        constexpr double kRoom = 1.2;   // reflections are not exactly this shape
        for (size_t i = 0; i < kPowers.size(); ++i) {
            std::vector<std::pair<double, double>> heights; // the height each place allows, its weight
            double all = 0, seen = 0;
            for (size_t c = 0; c < away.size(); ++c) {
                if (away[c] >= kCore) continue;
                const double part = std::pow(1 - away[c] * away[c], kPowers[i]);
                heights.emplace_back(std::max(0.0, d.dark[c] - own) / part, d.weight[c] * part);
                all += heights.back().second;
            }
            std::sort(heights.begin(), heights.end());
            for (const auto& [height, weight] : heights) {
                height_[i] = kRoom * height;
                seen += weight;
                if (seen >= kUnder * all) break;
            }
        }
    }
    [[nodiscard]] double at(double away) const {
        double most = 0;
        for (size_t i = 0; i < kPowers.size(); ++i)
            most = std::max(most, height_[i] * std::pow(1 - away * away, kPowers[i]));
        return most;
    }

  private:
    static constexpr std::array<double, 3> kPowers{1.5, 3, 6}; // as wide as the mark, narrower, narrow
    std::array<double, 3> height_{};
};

/// Reflected light in the places the user marked. Up to half `strength` it is a share of the light found:
/// what lies above the dark parts right around the mark, fading out towards its edge. From there on it grows
/// to all that keeps the darkest parts from being black, whether or not it looks like a reflection. Nothing
/// outside a mark changes; marks that overlap do not add up.
Grid lightMarked(const Shape& picture, const std::vector<float>& darkest, const Mat3& toScan,
                 const GlareMarks& marks) {
    constexpr double kRing = 1.7;       // the surroundings, in radii of the mark
    constexpr double kRingShare = 0.25; // the part of them taken for the picture's own dark
    constexpr double kCellsPerStep = 6; // small marks are looked at closely, large ones over 5 x 5 cells
    const auto share = static_cast<float>(std::clamp(2 * marks.strength, 0.0, 1.0)),
               beyond = static_cast<float>(std::clamp(2 * marks.strength - 1, 0.0, 1.0));
    std::array<std::optional<Detail>, 3> details;
    Grid light(static_cast<size_t>(kGrid) * kGrid);
    std::vector<double> away(light.size()); // from the mark's centre, 1 = its edge
    for (const Ellipse& mark : marks.places) {
        if (!isValid(Shape::fromEllipse(mark))) continue;
        const double co = std::cos(mark.angleRad), si = std::sin(mark.angleRad);
        size_t inside = 0;
        for (int y = 0; y < kGrid; ++y)
            for (int x = 0; x < kGrid; ++x) {
                const size_t c = cell(x, y);
                const Vec2 v = toScan.apply({(x + 0.5) / kGrid, (y + 0.5) / kGrid}) - mark.c;
                away[c] = std::hypot((co * v.x + si * v.y) / mark.rx, (co * v.y - si * v.x) / mark.ry);
                if (away[c] < 1) ++inside;
            }
        if (inside == 0) continue;                                                       // on another print
        const double radius = std::sqrt(static_cast<double>(inside) / std::numbers::pi); // in cells
        const int around = std::clamp(static_cast<int>(radius / kCellsPerStep), 0, 2);
        auto& kept = details[static_cast<size_t>(around)];
        if (!kept) kept = detailOf(picture, darkest, around);
        const Detail& d = *kept;
        std::vector<size_t> ring;
        for (size_t c = 0; c < away.size(); ++c)
            if (away[c] >= 1 && away[c] < kRing && d.weight[c] > 0) ring.push_back(c);
        // a mark all over the picture has nothing around it: only `beyond` acts
        const double own = ring.empty() ? 1.0 : darkLevel(d, std::move(ring), kRingShare);
        Grid lifted(light.size()), weight(light.size());
        for (size_t c = 0; c < lifted.size(); ++c)
            if (away[c] < 1) {
                weight[c] = d.weight[c];
                lifted[c] = weight[c] * static_cast<float>(std::max(0.0, d.dark[c] - own));
            }
        const double sigma = std::max(1.0, 0.4 * radius);
        const Grid sum = blurred(lifted, sigma), known = blurred(weight, sigma);
        const Bump bump(d, away, own);
        Detail even = d; // even parts of the picture count as much as the others
        for (float& w : even.weight)
            w = w > 0 ? 1.0F : 0.0F;
        const Bump whole(even, away, 0);
        for (size_t c = 0; c < light.size(); ++c) {
            if (away[c] >= 1) continue;
            const auto fade = static_cast<float>(std::min(1.0, 1.15 * (1 - away[c] * away[c])));
            const float most = d.dark[c] + 0.003f; // never much below black
            const float found =
                std::min({fade * sum[c] / (known[c] + 0.002f), static_cast<float>(bump.at(away[c])), most});
            const float every = std::max(found, std::min(static_cast<float>(whole.at(away[c])), most));
            light[c] = std::max(light[c], 0.95f * (share * found + beyond * (every - found)));
        }
    }
    return light;
}
} // namespace

std::vector<Vec2> GlareMap::samplePoints(const Shape& picture) {
    std::vector<Vec2> out;
    const auto q = quadAround(picture);
    const auto m = q ? squareToQuad(*q) : std::nullopt;
    if (!m) return out;
    out.reserve(static_cast<size_t>(kGrid * kGrid * kSub * kSub));
    // a cell's samples follow each other
    for (int y = 0; y < kGrid; ++y)
        for (int x = 0; x < kGrid; ++x)
            for (int j = 0; j < kSub; ++j)
                for (int i = 0; i < kSub; ++i)
                    out.push_back(m->apply({(x + (i + 0.5) / kSub) / kGrid, (y + (j + 0.5) / kSub) / kGrid}));
    return out;
}

std::optional<GlareMap> GlareMap::fromSamples(const Shape& picture, const std::vector<float>& darkest,
                                              const GlareMarks& marks) {
    const auto q = quadAround(picture);
    const auto m = q ? squareToQuad(*q) : std::nullopt;
    const auto back = m ? m->inverse() : std::nullopt;
    if (!back || darkest.size() != kPerCell * kGrid * kGrid) return std::nullopt;

    GlareMap out;
    out.picture_ = picture;
    out.box_ = boundsOf(picture);
    out.toGrid_ = Mat3::scale(kGrid, kGrid) * *back;
    out.light_ =
        marks.empty() ? lightFound(detailOf(picture, darkest, 3)) : lightMarked(picture, darkest, *m, marks);
    if (out.strongest() < (marks.empty() ? 0.01f : 0.001f)) return std::nullopt;
    return out;
}

float GlareMap::at(Vec2 scan) const {
    if (light_.empty() || scan.x < box_.x0 || scan.x > box_.x1 || scan.y < box_.y0 || scan.y > box_.y1 ||
        !contains(picture_, scan))
        return 0;
    const Vec2 g = toGrid_.apply(scan);
    const double x = std::clamp(g.x - 0.5, 0.0, kGrid - 1.0), y = std::clamp(g.y - 0.5, 0.0, kGrid - 1.0);
    const int x0 = std::min(static_cast<int>(x), kGrid - 2), y0 = std::min(static_cast<int>(y), kGrid - 2);
    const auto fx = static_cast<float>(x - x0), fy = static_cast<float>(y - y0);
    const float a = light_[cell(x0, y0)] * (1 - fx) + light_[cell(x0 + 1, y0)] * fx,
                b = light_[cell(x0, y0 + 1)] * (1 - fx) + light_[cell(x0 + 1, y0 + 1)] * fx;
    return a * (1 - fy) + b * fy;
}

float GlareMap::strongest() const {
    return light_.empty() ? 0 : *std::max_element(light_.begin(), light_.end());
}

double glareGamma(const ImageInfo& info) {
    return detail::linearEncoded(info) ? 1.0 : 2.2;
}

void reduceGlare(const GlareMap& map, double gamma, const Mat3& toScan, int64_t y, uint8_t* row, int64_t n,
                 int channels, int bits) {
    const int colours = channels <= 2 ? 1 : 3;
    const size_t bytes = static_cast<size_t>(bits / 8);
    const auto power = static_cast<float>(gamma), root = static_cast<float>(1 / gamma);
    for (int64_t x = 0; x < n; ++x) {
        const float light =
            map.at(toScan.apply({static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5}));
        if (light <= 0) continue;
        uint8_t* p = row + static_cast<size_t>(x) * static_cast<size_t>(channels) * bytes;
        for (int c = 0; c < colours; ++c) {
            const float v = std::pow(detail::sampleAt(p, 0, channels, bits, 0, 0, c), power) - light;
            detail::storeSample(p + static_cast<size_t>(c) * bytes, bits, v <= 0 ? 0 : std::pow(v, root));
        }
    }
}

Result<std::optional<GlareMap>> estimateGlare(ImageSource& src, const Shape& picture, const GlareMarks& marks,
                                              const CancelToken& cancel) {
    const std::vector<Vec2> at = GlareMap::samplePoints(picture);
    if (at.empty()) return std::optional<GlareMap>{};
    const ImageInfo& in = src.info();
    if (in.width <= 0 || in.height <= 0) return makeError(Errc::invalid_argument, "Empty image");
    const double gamma = glareGamma(in);
    // the samples in the order of the file's rows
    const auto column = [&](size_t i) {
        return std::clamp<int64_t>(static_cast<int64_t>(std::floor(at[i].x)), 0, in.width - 1);
    };
    const auto row = [&](size_t i) {
        return std::clamp<int64_t>(static_cast<int64_t>(std::floor(at[i].y)), 0, in.height - 1);
    };
    std::vector<size_t> order(at.size());
    std::iota(order.begin(), order.end(), size_t{0});
    std::sort(order.begin(), order.end(),
              [&](size_t a, size_t b) { return row(a) != row(b) ? row(a) < row(b) : a < b; });
    int64_t x0 = in.width, x1 = 0;
    for (size_t i = 0; i < at.size(); ++i) {
        x0 = std::min(x0, column(i));
        x1 = std::max(x1, column(i) + 1);
    }
    const size_t px = in.bytesPerPixel(), rowBytes = px * static_cast<size_t>(x1 - x0);
    auto line = AccountedBuffer::allocate(MemCategory::band, rowBytes);
    if (!line) return line.error();
    const int colours = in.channels <= 2 ? 1 : 3;
    std::vector<float> darkest(at.size());
    int64_t loaded = -1;
    for (const size_t i : order) {
        if (row(i) != loaded) {
            if (cancel.cancelled()) return cancelledError();
            loaded = row(i);
            FK_TRY(src.readRows(loaded, 1, x0, x1 - x0, line->data(), rowBytes));
        }
        const uint8_t* p = line->data() + static_cast<size_t>(column(i) - x0) * px;
        float least = 1;
        for (int c = 0; c < colours; ++c)
            least = std::min(least, detail::sampleAt(p, 0, colours, in.bitsPerSample, 0, 0, c));
        darkest[i] = static_cast<float>(std::pow(least, gamma));
    }
    return GlareMap::fromSamples(picture, darkest, marks);
}

} // namespace fk
