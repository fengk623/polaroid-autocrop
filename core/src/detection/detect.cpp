// Stage A detection on the proxy (RFC-0004): background model, mask, components, rectangles,
// film type + orientation + inner shape. Then stage B (refine.cpp), confidence and ordering.
#include "detect_internal.hpp"
#include "fk/color.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <thread>

namespace fk {
namespace detail {

namespace {
/// U082: the linear light of a proxy value, kept for the values seen last. A proxy of an 8-bit source holds
/// about a thousand different values in millions of places (911 in the 15.4 million of a 12 MP phone photo),
/// and the power function of each was a third of toLab's time (PERFORMANCE-BUDGET.md §3.17). A slot holds
/// one value's bits and its result, so a value that was not seen, or whose slot another value took, is
/// computed as before: the result for a value is the one of `compute` in every case.
class LinearOfProxyValue {
  public:
    explicit LinearOfProxyValue(bool linearSource) : linearSource_(linearSource) {
        const Slot zero{0u, compute(0.0f)}; // every slot starts as the entry of +0.0f, whose bits are 0
        for (Slot& s : slots_)
            s = zero;
    }
    float operator()(float c) {
        const uint32_t bits = std::bit_cast<uint32_t>(c);
        Slot& s = slots_[(bits * 2654435761u) >> (32 - kSlotBits)];
        if (s.bits != bits) s = Slot{bits, compute(c)};
        return s.linear;
    }

  private:
    float compute(float c) const { return srgbToLinear(linearSource_ ? encodeSrgb(c) : c); }
    struct Slot {
        uint32_t bits;
        float linear;
    };
    static constexpr int kSlotBits = 11; // 2048 slots, 16 kB: stays in the first-level cache
    std::array<Slot, size_t{1} << kSlotBits> slots_;
    bool linearSource_;
};
} // namespace

LabImage toLab(const Proxy& p) {
    LabImage lab;
    lab.w = p.width;
    lab.h = p.height;
    lab.v.resize(p.rgb.size());
    // U082: a pixel's Lab depends on that pixel only, so the bands are converted on the detection threads;
    // toLab runs before the resolution guesses start, when those threads have nothing to do
    const int64_t pixels = static_cast<int64_t>(p.rgb.size() / 3);
    const int64_t kBand = 1 << 16;
    parallelFor((pixels + kBand - 1) / kBand,
                [&](int64_t band) {
                    LinearOfProxyValue linear(p.linearSource);
                    const size_t end = static_cast<size_t>(std::min(pixels, (band + 1) * kBand)) * 3;
                    for (size_t i = static_cast<size_t>(band * kBand) * 3; i < end; i += 3) {
                        const float l[3] = {linear(p.rgb[i]), linear(p.rgb[i + 1]), linear(p.rgb[i + 2])};
                        linearSrgbToLab(l, &lab.v[i]);
                    }
                },
                detectThreads());
    return lab;
}

namespace {
std::atomic<bool> g_cardSearchReuse{true};
struct {
    std::atomic<uint64_t> sharp{0}, bright{0}, passes{0}, sharpFound{0}, brightFound{0};
} g_cardSearchWork;
} // namespace
void setCardSearchReuse(bool on) {
    g_cardSearchReuse.store(on, std::memory_order_relaxed);
}
CardSearchWork cardSearchWork() {
    const auto count = [](const std::atomic<uint64_t>& n) { return n.load(std::memory_order_relaxed); };
    return {count(g_cardSearchWork.sharp), count(g_cardSearchWork.bright), count(g_cardSearchWork.passes),
            count(g_cardSearchWork.sharpFound), count(g_cardSearchWork.brightFound)};
}

namespace {
std::atomic<bool> g_groundReuse{true};
struct {
    std::atomic<uint64_t> labs{0}, models{0}, stages{0};
} g_groundWork;
} // namespace
void setGroundReuse(bool on) {
    g_groundReuse.store(on, std::memory_order_relaxed);
}
GroundWork groundWork() {
    const auto count = [](const std::atomic<uint64_t>& n) { return n.load(std::memory_order_relaxed); };
    return {count(g_groundWork.labs), count(g_groundWork.models), count(g_groundWork.stages)};
}

namespace {
std::atomic<uint64_t> g_guessesTaken{0};
} // namespace
uint64_t guessesTaken() {
    return g_guessesTaken.load(std::memory_order_relaxed);
}

void blurApprox(cv::ImageF& im, double sigma) {
    const int r =
        std::max(1, static_cast<int>(std::lround((std::sqrt(4.0 * sigma * sigma + 1.0) - 1.0) / 2.0)));
    const int64_t w = im.w, h = im.h;
    if (w <= 0 || h <= 0) return;
    const int window = 2 * r + 1;
    // U095: a line's running sum is the one of the earlier loop, value for value. Along x a row is copied
    // and written back in place. Along y every column has its sum and the rows go by one after the other
    // (the earlier loop went down each column, 4 x width bytes from one value to the next), with the last
    // r + 1 rows as they were before the pass kept in a ring: a row is still needed after it is written.
    std::vector<float> line(static_cast<size_t>(w));
    std::vector<double> sums(static_cast<size_t>(w));
    std::vector<float> ring(static_cast<size_t>(w) * static_cast<size_t>(r + 1));
    for (int pass = 0; pass < 3; ++pass) {
        for (int64_t y = 0; y < h; ++y) {
            float* row = im.v.data() + static_cast<size_t>(y * w);
            std::copy(row, row + w, line.begin());
            double sum = 0;
            for (int64_t k = -r; k <= r; ++k)
                sum += line[static_cast<size_t>(std::clamp<int64_t>(k, 0, w - 1))];
            for (int64_t i = 0; i < w; ++i) {
                row[i] = static_cast<float>(sum / window);
                sum += line[static_cast<size_t>(std::min<int64_t>(i + r + 1, w - 1))] -
                       line[static_cast<size_t>(std::max<int64_t>(i - r, 0))];
            }
        }
        std::fill(sums.begin(), sums.end(), 0.0);
        for (int64_t k = -r; k <= r; ++k) {
            const float* at = im.v.data() + static_cast<size_t>(std::clamp<int64_t>(k, 0, h - 1) * w);
            for (int64_t x = 0; x < w; ++x)
                sums[static_cast<size_t>(x)] += at[x];
        }
        for (int64_t i = 0; i < h; ++i) {
            float* row = im.v.data() + static_cast<size_t>(i * w);
            std::copy(row, row + w, ring.begin() + static_cast<std::ptrdiff_t>((i % (r + 1)) * w));
            for (int64_t x = 0; x < w; ++x)
                row[x] = static_cast<float>(sums[static_cast<size_t>(x)] / window);
            if (i == h - 1) break; // the sums are not read again
            const float* ahead = im.v.data() + static_cast<size_t>(std::min<int64_t>(i + r + 1, h - 1) * w);
            const float* behind =
                ring.data() + static_cast<size_t>((std::max<int64_t>(i - r, 0) % (r + 1)) * w);
            for (int64_t x = 0; x < w; ++x)
                sums[static_cast<size_t>(x)] += ahead[x] - behind[x];
        }
    }
}

cv::ImageF distanceFromSurfaces(const LabImage& lab, const std::array<std::array<double, 6>, 3>& poly) {
    cv::ImageF dist(lab.w, lab.h);
    // U083: a pixel's distance depends on that pixel only; the rows run on the detection threads, which are
    // idle while stage A runs
    parallelFor(
        lab.h,
        [&](int64_t y) {
            for (int64_t x = 0; x < lab.w; ++x) {
                float b[3];
                surfacesAt(poly, lab.w, lab.h, x, y, b);
                dist.at(x, y) = deltaE(lab.at(x, y), b);
            }
        },
        detectThreads());
    return dist;
}

void thresholdMasks(const cv::ImageF& dist, double thr, double thrWeak, cv::Mask& strong, cv::Mask& weak) {
    strong = cv::Mask(dist.w, dist.h);
    weak = cv::Mask(dist.w, dist.h);
    for (size_t i = 0; i < dist.v.size(); ++i) {
        strong.v[i] = dist.v[i] > thr ? 1 : 0;
        weak.v[i] = dist.v[i] > thrWeak ? 1 : 0;
    }
}

double otsuOfEveryOtherPixel(const cv::ImageF& dist) {
    constexpr int kBins = 512;
    std::vector<uint64_t> counts(kBins, 0);
    for (int64_t y = 0; y < dist.h; ++y) {
        const float* d = dist.v.data() + static_cast<size_t>(y * dist.w);
        for (int64_t x = y & 1; x < dist.w; x += 2) // (x ^ y) even: a chessboard's fields of one colour
            ++counts[static_cast<size_t>(cv::otsuBin(std::min(d[x], 100.0f), 100.0, kBins))];
    }
    return cv::otsuThresholdOfCounts(counts, 100.0);
}

cv::Mask foregroundOfPass(const cv::BitMask& strongOfStageA, const cv::BitMask& weakOfStageA, int rOpen,
                          int rClose, int rWide) {
    cv::BitMask strong = strongOfStageA, mask = weakOfStageA;
    cv::openMask(strong, rOpen);
    // weak pixels: close first (a faint frame is speckled with noise holes), then a wide opening (frames
    // are ≥ 4 mm wide; dust and scratches are thin)
    cv::closeMask(mask, rClose);
    cv::openMask(mask, rWide);
    cv::keepComponentsWith(mask, strong); // weak components that hold a strong pixel
    cv::closeMask(mask, rClose);
    cv::fillHoles(mask);
    return cv::toMask(mask);
}

bool linearEncoded(const ImageInfo& info) {
    if (info.icc.empty() || info.channels < 3) return false;
    auto prof = Profile::fromIcc(info.icc);
    if (!prof || !prof->isRgb()) return false;
    PixelLayout f32;
    f32.bits = 32;
    auto t = Transform::create(*prof, f32, Profile::sRGB(), f32, Intent::relative_colorimetric, false);
    if (!t) return false;
    const float in[3] = {0.5f, 0.5f, 0.5f};
    float out[3] = {0, 0, 0};
    t->apply(in, out, 1);
    return (out[0] + out[1] + out[2]) / 3.f > 0.65f;
}

} // namespace detail

namespace {

using detail::LabImage;
constexpr double kPi = std::numbers::pi;

struct Background {
    std::array<std::array<double, 6>, 3> poly{}; ///< L, a, b surfaces over normalised coords
    double noise = 1.0;                          ///< σ of ΔE on background
    int64_t w = 1, h = 1;
    void at(int64_t x, int64_t y, float out[3]) const { detail::surfacesAt(poly, w, h, x, y, out); }
};

/// `maxGate`: pixels that differ by more (ΔE) from the model so far are not ground, however noisy the ground
/// is. `rounds`: how often the pixels are chosen anew and the surface is fitted to them.
Background modelBackground(const LabImage& lab, double maxGate = std::numeric_limits<double>::max(),
                           int rounds = 2) {
    Background bg;
    bg.w = lab.w;
    bg.h = lab.h;
    const int64_t band = std::max<int64_t>(4, std::min(lab.w, lab.h) / 50);
    std::vector<double> Ls, As, Bs;
    for (int64_t y = 0; y < lab.h; y += 2)
        for (int64_t x = 0; x < lab.w; x += 2) {
            if (x >= band && y >= band && x < lab.w - band && y < lab.h - band) continue;
            const float* p = lab.at(x, y);
            Ls.push_back(p[0]);
            As.push_back(p[1]);
            Bs.push_back(p[2]);
        }
    const float med[3] = {static_cast<float>(cv::median(Ls)), static_cast<float>(cv::median(As)),
                          static_cast<float>(cv::median(Bs))};
    std::vector<double> d0;
    d0.reserve(Ls.size());
    for (size_t i = 0; i < Ls.size(); ++i) {
        const float p[3] = {static_cast<float>(Ls[i]), static_cast<float>(As[i]), static_cast<float>(Bs[i])};
        d0.push_back(detail::deltaE(p, med));
    }
    double sigma = std::max(0.5, cv::madSigma(d0, cv::median(d0)));
    for (int c = 0; c < 3; ++c)
        bg.poly[c] = {med[c], 0, 0, 0, 0, 0};
    // Classify background against the current model, refit the quadratic surface.
    for (int iter = 0; iter < rounds; ++iter) {
        const double gate = std::min(std::max(3.0 * sigma + 3.0, 6.0), maxGate);
        // U096: the three surfaces are fitted from sums made as the pixels go by (cv::Poly2Fit3), not from
        // three lists of them
        cv::Poly2Fit3 fit;
        std::vector<double> dists;
        const int64_t step = std::max<int64_t>(2, std::min(lab.w, lab.h) / 300);
        dists.reserve(static_cast<size_t>(((lab.w + step - 1) / step) * ((lab.h + step - 1) / step)));
        for (int64_t y = 0; y < lab.h; y += step)
            for (int64_t x = 0; x < lab.w; x += step) {
                float b[3];
                bg.at(x, y, b);
                const float* p = lab.at(x, y);
                const double d = detail::deltaE(p, b);
                if (d > gate) continue;
                const double u = 2.0 * (x + 0.5) / lab.w - 1.0, v = 2.0 * (y + 0.5) / lab.h - 1.0;
                const double z[3] = {p[0], p[1], p[2]};
                fit.add(u, v, z);
                dists.push_back(d);
            }
        if (fit.points() < 50) break;
        bg.poly = fit.fit();
        sigma = std::max(0.5, cv::madSigma(dists, cv::median(dists)));
    }
    bg.noise = sigma;
    return bg;
}

} // namespace
namespace detail {
BackgroundModel backgroundModel(const LabImage& lab, double maxGate) {
    const Background bg = modelBackground(lab, maxGate);
    return {bg.poly, bg.noise};
}
} // namespace detail
namespace {

/// Objects of at least this fraction of the smallest image area (Instax Mini, 46 × 62 mm) that are not
/// prints are reported as possible missed prints (UX-01): dust, scratches and labels are much smaller.
constexpr double kPossibleMissFraction = 0.25;
/// Mean colour difference (ΔE, 1 mm cells) above which a print-sized area is a faint object, and how much
/// of its bounding rectangle it must fill (cards and image areas fill ≥ 0.8; background unevenness ≤ 0.6).
constexpr double kFaintDeltaE = 1.5;
constexpr double kFaintRectangularity = 0.7;

struct Candidate {
    cv::RotRect rect; ///< proxy coordinates
    double rectangularity = 0;
    bool touchesEdge = false;
    bool split = false;
    bool imageOnly = false;
    bool fillsScan = false; ///< the scan is a single print (cropped tightly in the scanner software)
    const FilmType* type = nullptr;
    int quarterTurns = 0; ///< CW turns from upright to current
    double innerConf = 0;
    double typeScore = 0;
    Shape innerLocal{};           ///< in rect-local coords (proxy px)
    bool pictureFollowed = false; ///< U119: a side of the picture is not where the film type has it
    std::vector<std::string> reasons;
};

bool insideRect(const cv::RotRect& r, Vec2 p) {
    const Vec2 d = p - r.c;
    const double s = d.x * std::cos(r.angle) + d.y * std::sin(r.angle);
    const double t = -d.x * std::sin(r.angle) + d.y * std::cos(r.angle);
    return std::abs(s) <= r.w / 2 && std::abs(t) <= r.h / 2;
}

/// UX-01: print-sized objects that differ from the background only faintly (a black frame and a dark picture
/// on a black background) stay below the detection threshold. They are counted on a 1 mm grid, where scanner
/// noise averages out, against a background surface fitted to the scan's border only (the detection's
/// background model also fits faint objects, which hides them). Only compact, card-like areas count: an
/// uneven background is irregular.
int countFaintObjects(const LabImage& lab, double mmpp, double minAreaPx,
                      const std::vector<Candidate>& cands) {
    const int64_t cell = std::max<int64_t>(1, std::lround(1.0 / mmpp));
    const int64_t gw = lab.w / cell, gh = lab.h / cell;
    if (gw < 16 || gh < 16) return 0;
    std::vector<std::array<float, 3>> mean(static_cast<size_t>(gw * gh));
    std::vector<uint8_t> covered(mean.size(), 0);
    const double n = static_cast<double>(cell * cell);
    for (int64_t gy = 0; gy < gh; ++gy)
        for (int64_t gx = 0; gx < gw; ++gx) {
            const Vec2 c{(gx + 0.5) * cell, (gy + 0.5) * cell};
            const size_t i = static_cast<size_t>(gy * gw + gx);
            covered[i] = std::any_of(cands.begin(), cands.end(),
                                     [&](const Candidate& k) { return insideRect(k.rect, c); });
            double sum[3] = {0, 0, 0};
            for (int64_t y = gy * cell; y < (gy + 1) * cell; ++y)
                for (int64_t x = gx * cell; x < (gx + 1) * cell; ++x) {
                    const float* p = lab.at(x, y);
                    for (int k = 0; k < 3; ++k)
                        sum[k] += p[k];
                }
            for (int k = 0; k < 3; ++k)
                mean[i][k] = static_cast<float>(sum[k] / n);
        }
    // background surface from the border cells (5 mm band), refitted once without outliers
    const int64_t band = 5;
    auto uv = [&](int64_t gx, int64_t gy) {
        return std::pair<double, double>{2.0 * (gx + 0.5) / gw - 1.0, 2.0 * (gy + 0.5) / gh - 1.0};
    };
    std::array<std::array<double, 6>, 3> poly{};
    auto residual = [&](int64_t gx, int64_t gy) {
        const auto [u, v] = uv(gx, gy);
        const auto& m = mean[static_cast<size_t>(gy * gw + gx)];
        double d2 = 0;
        for (int k = 0; k < 3; ++k) {
            const double d = m[k] - cv::evalPoly2(poly[k], u, v);
            d2 += d * d;
        }
        return std::sqrt(d2);
    };
    double sigma = 0;
    for (int iter = 0; iter < 2; ++iter) {
        std::array<std::vector<std::array<double, 3>>, 3> samples;
        std::vector<double> res;
        for (int64_t gy = 0; gy < gh; ++gy)
            for (int64_t gx = 0; gx < gw; ++gx) {
                if (gx >= band && gy >= band && gx < gw - band && gy < gh - band) continue;
                if (covered[static_cast<size_t>(gy * gw + gx)]) continue;
                if (iter > 0 && residual(gx, gy) > std::max(3.0 * sigma, 1.0)) continue;
                const auto [u, v] = uv(gx, gy);
                const auto& m = mean[static_cast<size_t>(gy * gw + gx)];
                for (int k = 0; k < 3; ++k)
                    samples[k].push_back({u, v, m[k]});
            }
        if (samples[0].size() < 50) return 0;
        for (int k = 0; k < 3; ++k)
            poly[k] = cv::fitPoly2(samples[k]);
        for (int64_t gy = 0; gy < gh; ++gy)
            for (int64_t gx = 0; gx < gw; ++gx)
                if (!(gx >= band && gy >= band && gx < gw - band && gy < gh - band) &&
                    !covered[static_cast<size_t>(gy * gw + gx)])
                    res.push_back(residual(gx, gy));
        sigma = cv::madSigma(res, cv::median(res)) + cv::median(res);
    }
    const double thr = std::max(kFaintDeltaE, 4.0 * sigma);
    cv::Mask m(gw, gh);
    for (int64_t gy = 0; gy < gh; ++gy)
        for (int64_t gx = 0; gx < gw; ++gx)
            m.at(gx, gy) = !covered[static_cast<size_t>(gy * gw + gx)] && residual(gx, gy) > thr ? 1 : 0;
    cv::openMask(m, 2); // dust, scratches and handwriting are thinner than 5 mm
    cv::closeMask(m, 2);
    std::vector<int32_t> labels;
    const auto comps = cv::connectedComponents(m, labels);
    const double minCells = minAreaPx / static_cast<double>(cell * cell);
    int found = 0;
    for (const auto& c : comps) {
        if (static_cast<double>(c.area) < minCells) continue;
        const cv::RotRect r = cv::minAreaRect(cv::convexHull(c.boundaryCorners));
        if (static_cast<double>(c.area) >= kFaintRectangularity * r.area()) ++found;
    }
    return found;
}

// rect-local (s,t) → proxy coords
Vec2 localToProxy(const cv::RotRect& r, double s, double t) {
    const Vec2 u{std::cos(r.angle), std::sin(r.angle)}, v{-std::sin(r.angle), std::cos(r.angle)};
    return r.c + u * (s - r.w / 2) + v * (t - r.h / 2);
}

/// `localToProxy` for many points of one rectangle: the sine and cosine are taken once. The same value for
/// every point (the same expression on the same numbers).
struct RectToProxy {
    Vec2 c, u, v;
    double w, h, halfW, halfH;
    explicit RectToProxy(const cv::RotRect& r)
        : c(r.c), u{std::cos(r.angle), std::sin(r.angle)}, v{-std::sin(r.angle), std::cos(r.angle)}, w(r.w),
          h(r.h), halfW(r.w / 2), halfH(r.h / 2) {}
    Vec2 at(double s, double t) const { return c + u * (s - halfW) + v * (t - halfH); }
    /// The point `along` side 0 (top), 1 (right), 2 (bottom) or 3 (left) of the rectangle, `depth` inside it.
    Vec2 inFrom(int side, double along, double depth) const {
        switch (side) {
        case 0:
            return at(along, depth);
        case 1:
            return at(w - depth, along);
        case 2:
            return at(along, h - depth);
        default:
            return at(depth, along);
        }
    }
};

/// Per-side inner-edge profiles, measured inward from each side of the print rectangle.
struct SideProfile {
    double band0 = 0;         ///< depth (proxy px) of the first sample
    std::vector<double> frac; ///< fraction of non-frame pixels on the line at depth band0 + i
    std::vector<double> grad; ///< line-averaged |ΔE| between depth+1 and depth−1 (straight edges peak)
    double gbase = 1;         ///< typical gradient inside the frame band (texture level)
    double mmpp = 1;          ///< mm per proxy px
    double fracEdgeMm =
        std::numeric_limits<double>::quiet_NaN(); ///< first sustained frac ≥ 0.5 (round frames)
};

struct EdgePick {
    bool found = false;
    double depthPx = 0;
    double strength = 0; ///< gradient peak / frame texture level
};

std::array<SideProfile, 4> sideProfiles(const LabImage& lab, const cv::RotRect& r, double mmpp,
                                        std::array<std::array<float, 3>, 4>& frameColor,
                                        std::array<float, 4>& tau) {
    std::array<SideProfile, 4> out{};
    const double band0 = 1.0 / mmpp, band1 = 3.0 / mmpp;
    const RectToProxy toProxy(r);
    for (int side = 0; side < 4; ++side) {
        const bool horiz = side == 0 || side == 2;
        const double len = horiz ? r.w : r.h;
        const double depthMax = 0.47 * (horiz ? r.h : r.w);
        auto pointAt = [&](double along, double depth) { return toProxy.inFrom(side, along, depth); };
        const double a0 = 0.2 * len, a1 = 0.8 * len;
        std::vector<double> L, A, B;
        for (double d = band0; d <= band1; d += 1.0)
            for (double a = a0; a <= a1; a += 1.0) {
                float c[3];
                detail::sampleLab(lab, pointAt(a, d), c);
                L.push_back(c[0]);
                A.push_back(c[1]);
                B.push_back(c[2]);
            }
        std::array<float, 3> F = {static_cast<float>(cv::median(L)), static_cast<float>(cv::median(A)),
                                  static_cast<float>(cv::median(B))};
        std::vector<double> dd;
        for (size_t i = 0; i < L.size(); ++i) {
            const float c[3] = {static_cast<float>(L[i]), static_cast<float>(A[i]), static_cast<float>(B[i])};
            dd.push_back(detail::deltaE(c, F.data()));
        }
        const float t = static_cast<float>(std::max(10.0, 4.0 * cv::madSigma(dd, cv::median(dd))));
        frameColor[side] = F;
        tau[side] = t;
        SideProfile& sp = out[side];
        sp.band0 = band0;
        sp.mmpp = mmpp;
        const int nAlong = std::max(1, static_cast<int>(a1 - a0));
        const int nDepth = std::max(3, static_cast<int>(depthMax - band0));
        detail::EdgeLines lines = detail::edgeLines(lab, r, side, a0, nAlong, band0, nDepth, F.data(), t);
        sp.frac = std::move(lines.frac);
        sp.grad = std::move(lines.grad);
        const int bandN = std::max(2, static_cast<int>(band1 - band0));
        std::vector<double> gb(sp.grad.begin(), sp.grad.begin() + std::min<size_t>(sp.grad.size(), bandN));
        sp.gbase = std::max(0.5, cv::median(gb));
        for (size_t i = 1; i + 2 < sp.frac.size(); ++i) {
            if (sp.frac[i] >= 0.5 && sp.frac[i + 1] >= 0.5 && sp.frac[i + 2] >= 0.5 && sp.frac[i - 1] < 0.5) {
                const double t0 = static_cast<double>(i - 1) +
                                  (0.5 - sp.frac[i - 1]) / std::max(1e-9, sp.frac[i] - sp.frac[i - 1]);
                sp.fracEdgeMm = (band0 + t0) * mmpp;
                break;
            }
        }
    }
    return out;
}

/// True when the lines just outside a profile edge (0.3–1 mm, at least 2 px) are mostly picture (non-frame
/// fraction ≥ 0.5): the frame already ended further out, so the edge lies inside the picture.
bool pictureOutside(const SideProfile& sp, size_t i) {
    const int n0 = std::max(2, static_cast<int>(std::lround(0.3 / sp.mmpp)));
    const int n1 = std::max(n0 + 1, static_cast<int>(std::lround(1.0 / sp.mmpp)));
    double sum = 0;
    int n = 0;
    for (int k = n0; k <= n1; ++k) {
        if (static_cast<int>(i) - k < 0) break;
        sum += sp.frac[i - static_cast<size_t>(k)];
        ++n;
    }
    return n > 0 && sum / n >= 0.5;
}

/// Strongest straight edge near the predicted depth (gradient peak weighted by distance to the prior).
EdgePick edgeNear(const SideProfile& sp, double predPx, double tolPx) {
    // Strongest straight edge (peak/texture ≥ 2.5) near the prediction; weak texture peaks never win over a
    // real edge because they are only considered when no real edge exists in the window. A real edge with
    // picture already outside it is an edge inside the picture (W-11: a light strip along the frame, then a
    // dark picture: the strip→dark edge is stronger than the frame→strip edge); it is used only when no real
    // edge has frame outside it.
    EdgePick best, inside, weak;
    double bestScore = 0, insideScore = 0, weakScore = 0;
    for (size_t i = 1; i + 1 < sp.grad.size(); ++i) {
        const double d = sp.band0 + static_cast<double>(i);
        if (std::abs(d - predPx) > tolPx) continue;
        if (sp.grad[i] < sp.grad[i - 1] || sp.grad[i] < sp.grad[i + 1]) continue; // local maximum
        const double strength = sp.grad[i] / sp.gbase;
        const double z = (d - predPx) / tolPx;
        const double score = strength * std::exp(-z * z);
        // parabolic sub-pixel peak
        const double ym = sp.grad[i - 1], y0 = sp.grad[i], yp = sp.grad[i + 1];
        const double den = ym - 2 * y0 + yp;
        const double off = std::abs(den) > 1e-12 ? 0.5 * (ym - yp) / den : 0.0;
        const EdgePick e{strength >= 2.5, d + std::clamp(off, -0.5, 0.5), strength};
        if (e.found && !pictureOutside(sp, i)) {
            if (score > bestScore) {
                bestScore = score;
                best = e;
            }
        } else if (e.found) {
            if (score > insideScore) {
                insideScore = score;
                inside = e;
            }
        } else if (score > weakScore) {
            weakScore = score;
            weak = e;
        }
    }
    return best.found ? best : inside.found ? inside : weak;
}

/// Upright border depths of a film type: top, right, bottom, left (mm).
std::array<double, 4> uprightBorders(const FilmType& t) {
    return {t.imageTopMm, t.widthMm - t.imageLeftMm - t.imageWidthMm,
            t.heightMm - t.imageTopMm - t.imageHeightMm, t.imageLeftMm};
}

struct TypeChoice {
    const FilmType* type = nullptr;
    int quarterTurns = 0;
    double score = std::numeric_limits<double>::max();
    std::array<double, 4> border{}; ///< predicted true border per current side (mm)
    std::array<EdgePick, 4> edges{};
    double kx = 1, ky = 1;
    /// #136: kept over the round type, whose card fits less well, because the picture area is frame-coloured
    /// in its corners and its middle (no evidence of its shape)
    bool pictureLikeFrame = false;
    bool byShape = false; ///< #136: chosen among cards of one size by `separation`
    double sizeErr = 0;   ///< mm
};

double frameLikeFraction(const LabImage& lab, const cv::RotRect& r, const std::vector<Vec2>& localPts,
                         const std::array<float, 3>& F, float tau) {
    if (localPts.empty()) return 0;
    const RectToProxy toProxy(r);
    int k = 0;
    for (const Vec2& p : localPts) {
        float c[3];
        detail::sampleLab(lab, toProxy.at(p.x, p.y), c);
        if (detail::deltaE(c, F.data()) < tau) ++k;
    }
    return static_cast<double>(k) / localPts.size();
}

/// U106: how far beyond the window's inner end an edge still counts where none was found within, in samples
/// of the profile (pixels of the proxy). Only where `scaleIsGuessed`: at a trusted tag the millimetres
/// are known, and a tag 20 % off had its wrong types at 1.00 instead of 0.70 with it.
constexpr double kOneSampleMore = 1.0;

/// Search window around a predicted border: real prints deviate from nominal borders by up to ~2 mm
/// (measured on Polaroid 600/i-Type scans); the peak choice is weighted towards the prediction.
double borderTolMm(double border) {
    return std::max(3.0, 0.5 * border);
}

/// Depth (mm) of lines that are mostly picture (non-frame fraction ≥ 0.5) between the outer edge and 1 mm
/// before a candidate inner edge at `innerMm`: a border wrongly predicted on the thin side runs into the
/// picture (BUG-MAC-1: an Instax Mini turned 180° by the film-type choice).
double imageInBorderMm(const SideProfile& sp, double mmpp, double innerMm) {
    int n = 0;
    for (size_t i = 0; i < sp.frac.size(); ++i) {
        const double d = (sp.band0 + static_cast<double>(i)) * mmpp;
        if (d > innerMm - 1.0) break;
        if (sp.frac[i] >= 0.5) ++n;
    }
    return n * mmpp;
}

/// #136: how well a film type's picture area, lying as `tc` says, separates the colours of a print whose
/// picture is almost as dark (or light) as its frame: the squared distance (ΔE²) between the mean colours
/// inside and outside it, weighted with both areas. Each point says nothing by itself, thousands do.
double separation(const LabImage& lab, const cv::RotRect& r, double mmpp, const TypeChoice& tc) {
    const double wmm = r.w * mmpp, hmm = r.h * mmpp;
    const double x0 = tc.border[3], y0 = tc.border[0], x1 = wmm - tc.border[1], y1 = hmm - tc.border[2];
    const bool round = tc.type->innerShape == ShapeKind::ellipse;
    const Vec2 mid{(x0 + x1) / 2, (y0 + y1) / 2};
    const double radius = std::min(x1 - x0, y1 - y0) / 2;
    const RectToProxy toProxy(r);
    std::array<std::array<double, 3>, 2> sum{};
    std::array<double, 2> n{};
    for (double y = 2; y < hmm - 2; y += 0.5)
        for (double x = 2; x < wmm - 2; x += 0.5) { // the outermost 2 mm: the card's edge and its shadow
            const size_t in = round ? norm(Vec2{x, y} - mid) < radius : x > x0 && x < x1 && y > y0 && y < y1;
            float c[3];
            detail::sampleLab(lab, toProxy.at(x / mmpp, y / mmpp), c);
            for (size_t k = 0; k < 3; ++k)
                sum[in][k] += c[k];
            ++n[in];
        }
    const double all = n[0] + n[1];
    if (n[0] < 1 || n[1] < 1) return 0;
    double apart = 0;
    for (size_t k = 0; k < 3; ++k) {
        const double d = sum[0][k] / n[0] - sum[1][k] / n[1];
        apart += d * d;
    }
    return apart * n[0] * n[1] / (all * all);
}

TypeChoice chooseType(const LabImage& lab, Candidate& cand, double mmpp,
                      const std::array<SideProfile, 4>& prof, const std::array<std::array<float, 3>, 4>& F,
                      const std::array<float, 4>& tau, bool guessedScale) {
    const double wmm = cand.rect.w * mmpp, hmm = cand.rect.h * mmpp;
    TypeChoice best, bestLikeFrameQuad;
    std::vector<TypeChoice> likeFrames;
    std::array<float, 3> Fall{};
    for (int c = 0; c < 3; ++c)
        Fall[c] = (F[0][c] + F[1][c] + F[2][c] + F[3][c]) / 4;
    const float tauAll = std::max({tau[0], tau[1], tau[2], tau[3]});
    for (const FilmType& t : builtinFilmTypes()) {
        for (int o = 0; o < 4; ++o) {
            const double Wc = (o & 1) ? t.heightMm : t.widthMm, Hc = (o & 1) ? t.widthMm : t.heightMm;
            const double sizeErr = std::max(std::abs(wmm - Wc), std::abs(hmm - Hc));
            if (sizeErr > t.toleranceMm + 0.03 * std::max(Wc, Hc)) continue;
            TypeChoice tc;
            tc.type = &t;
            tc.quarterTurns = o;
            tc.kx = wmm / Wc;
            tc.ky = hmm / Hc;
            const auto ub = uprightBorders(t);
            double score = sizeErr * 0.5;
            for (int i = 0; i < 4; ++i) {
                const double k = (i == 0 || i == 2) ? tc.ky : tc.kx;
                const double b = ub[((i - o) % 4 + 4) % 4] * k;
                tc.border[i] = b;
                if (t.innerShape == ShapeKind::ellipse) {
                    const double rad = 0.5 * t.imageWidthMm * std::min(tc.kx, tc.ky);
                    const double half = 0.15 * ((i == 0 || i == 2) ? wmm : hmm);
                    const double pred = b + rad - std::sqrt(std::max(0.0, rad * rad - half * half));
                    if (std::isnan(prof[i].fracEdgeMm))
                        score += 3.0;
                    else
                        score += std::min(8.0, std::abs(prof[i].fracEdgeMm - pred));
                } else {
                    const double tolPx = borderTolMm(b) / mmpp;
                    EdgePick e = edgeNear(prof[i], b / mmpp, tolPx);
                    // U106 (#180): the window ends on a sample of the profile, and an edge is read to a
                    // pixel at best. Where nothing was found, an edge on the next sample inside counts: in a
                    // 1000 px copy of a scan (0.24 mm a pixel) the picture's edge of a real Polaroid 600 lay
                    // a fifth of a pixel beyond the 3 mm, the print had "no picture", and the guess of the
                    // resolution 24 % off, where the Instax Square's margins fit, was the clean one.
                    if (!e.found && guessedScale) {
                        const EdgePick next =
                            edgeNear(prof[i], b / mmpp + tolPx + 0.5 * kOneSampleMore, 0.5 * kOneSampleMore);
                        if (next.found) e = next;
                    }
                    tc.edges[i] = e;
                    const double img = imageInBorderMm(prof[i], mmpp, e.found ? e.depthPx * mmpp : b);
                    score += std::min(6.0, 0.5 * img);
                    if (!e.found)
                        score += 3.0;
                    else
                        score +=
                            std::min(6.0, std::abs(e.depthPx * mmpp - b)) - std::min(1.0, 0.1 * e.strength);
                }
            }
            // Corner evidence: image-area corners are frame-coloured for round frames, image for squares.
            const double ix0 = tc.border[3], iy0 = tc.border[0], ix1 = wmm - tc.border[1],
                         iy1 = hmm - tc.border[2];
            const double inset = 3.0;
            std::vector<Vec2> corners = {{(ix0 + inset) / mmpp, (iy0 + inset) / mmpp},
                                         {(ix1 - inset) / mmpp, (iy0 + inset) / mmpp},
                                         {(ix1 - inset) / mmpp, (iy1 - inset) / mmpp},
                                         {(ix0 + inset) / mmpp, (iy1 - inset) / mmpp}};
            const double fl = frameLikeFraction(lab, cand.rect, corners, Fall, tauAll);
            // #136: a picture as dark as its black frame (or as light as a white one) is frame-coloured in
            // its middle as well; its corners then say nothing about its shape. The round type still wins
            // among cards of its size (as before), but not over a rectangular type whose card fits clearly
            // better
            const double mx = (ix0 + ix1) / 2, my = (iy0 + iy1) / 2, qx = (ix1 - ix0) / 6,
                         qy = (iy1 - iy0) / 6;
            std::vector<Vec2> middle = {{mx / mmpp, my / mmpp},
                                        {(mx - qx) / mmpp, (my - qy) / mmpp},
                                        {(mx + qx) / mmpp, (my - qy) / mmpp},
                                        {(mx + qx) / mmpp, (my + qy) / mmpp},
                                        {(mx - qx) / mmpp, (my + qy) / mmpp}};
            const bool likeFrame =
                fl >= 0.75 && frameLikeFraction(lab, cand.rect, middle, Fall, tauAll) >= 0.75;
            tc.sizeErr = sizeErr;
            if (t.innerShape == ShapeKind::ellipse)
                score += fl >= 0.75 ? -2.0 : 6.0;
            else
                score += fl >= 0.75 ? 6.0 : 0.0;
            tc.score = score;
            tc.pictureLikeFrame = likeFrame;
            if (likeFrame && t.innerShape != ShapeKind::ellipse && score < bestLikeFrameQuad.score)
                bestLikeFrameQuad = tc;
            if (likeFrame) likeFrames.push_back(tc);
            if (score < best.score) best = tc;
        }
    }
    if (best.type && best.type->innerShape == ShapeKind::ellipse && best.pictureLikeFrame &&
        bestLikeFrameQuad.type && bestLikeFrameQuad.sizeErr < best.sizeErr - 0.5)
        return bestLikeFrameQuad;
    if (best.type && best.type->innerShape == ShapeKind::ellipse && best.pictureLikeFrame) {
        // cards of one size: the shape that separates picture and frame best, square or round (under 0.05 the
        // print is of one colour, which is no evidence)
        TypeChoice* quad = nullptr;
        double quadBy = 0, roundBy = 0;
        for (TypeChoice& tc : likeFrames) {
            if (std::abs(tc.type->widthMm - best.type->widthMm) > 0.5 ||
                std::abs(tc.type->heightMm - best.type->heightMm) > 0.5)
                continue;
            const double by = separation(lab, cand.rect, mmpp, tc);
            if (tc.type->innerShape == ShapeKind::ellipse) {
                roundBy = std::max(roundBy, by);
            } else if (by > quadBy) {
                quadBy = by;
                quad = &tc;
            }
        }
        if (quad && quadBy > 0.05 && quadBy > 1.15 * roundBy) {
            quad->byShape = true;
            return *quad;
        }
    }
    best.pictureLikeFrame = false;
    return best;
}

/// Radial refinement of a round image area on the proxy. `doubt`: none when the edges are not on a circle; a
/// square picture has one that fits it best as well (#131).
std::optional<cv::Circle> refineCircleProxy(const LabImage& lab, const cv::RotRect& r, Vec2 centerLocal,
                                            double radiusPx, const std::array<float, 3>& F, float tau,
                                            bool doubt) {
    std::vector<Vec2> pts;
    const RectToProxy toProxy(r);
    for (int k = 0; k < 180; ++k) {
        const double th = k * 2 * kPi / 180;
        const Vec2 dir{std::cos(th), std::sin(th)};
        int run = 0;
        for (double rr = 0.75 * radiusPx; rr <= 1.25 * radiusPx; rr += 0.5) {
            const Vec2 p = centerLocal + dir * rr;
            float c[3];
            detail::sampleLab(lab, toProxy.at(p.x, p.y), c);
            if (detail::deltaE(c, F.data()) < tau) {
                if (++run >= 3) {
                    pts.push_back(centerLocal + dir * (rr - 1.0));
                    break;
                }
            } else {
                run = 0;
            }
        }
    }
    if (pts.size() < 40) return std::nullopt;
    const auto circle = cv::fitCircleRobust(pts);
    if (!circle || !doubt) return circle;
    const auto on = std::count_if(pts.begin(), pts.end(), [&](const Vec2& p) {
        return std::abs(norm(p - circle->c) - circle->r) < std::max(1.5, 0.03 * circle->r);
    });
    if (static_cast<double>(on) < 0.35 * static_cast<double>(pts.size())) return std::nullopt;
    return circle;
}

/// Mean colour step (ΔE across ±1.5 mm, blurred) around a round picture area in a patterned frame, above the
/// step 3 mm inside and outside it (friend's round prints: 23–25; whole-image guesses on photos: ≤ 8.5).
constexpr double kRoundStepDeltaE = 14.0;

/// A print's rectangle as cells of `cell` mm, blurred over 1.5 mm: stripes and patterns average out, the step
/// between picture and frame stays. What findCircleByStep looks at.
struct StepGrid {
    int64_t gw = 0, gh = 0;
    double cell = 0, cellPx = 0; ///< a cell in mm and in proxy px
    std::vector<float> lab;      ///< four values a cell: L, a, b and 0 (U153: read together)
};
/// Nothing for a rectangle of fewer than 40 cells either way.
std::optional<StepGrid> stepGridOf(const LabImage& lab, const cv::RotRect& r, double mmpp, double cell) {
    const int64_t gw = static_cast<int64_t>(r.w * mmpp / cell), gh = static_cast<int64_t>(r.h * mmpp / cell);
    if (gw < 40 || gh < 40) return std::nullopt;
    StepGrid grid{gw, gh, cell, cell / mmpp, {}};
    std::array<cv::ImageF, 3> g{cv::ImageF(gw, gh), cv::ImageF(gw, gh), cv::ImageF(gw, gh)};
    const double cellPx = grid.cellPx;
    const RectToProxy toProxy(r);
    for (int64_t y = 0; y < gh; ++y)
        for (int64_t x = 0; x < gw; ++x) {
            double acc[3] = {0, 0, 0};
            for (int j = 0; j < 3; ++j)
                for (int i = 0; i < 3; ++i) {
                    float c[3];
                    detail::sampleLab(
                        lab, toProxy.at((x + (i + 0.5) / 3) * cellPx, (y + (j + 0.5) / 3) * cellPx), c);
                    for (int k = 0; k < 3; ++k)
                        acc[k] += c[k];
                }
            for (int k = 0; k < 3; ++k)
                g[static_cast<size_t>(k)].at(x, y) = static_cast<float>(acc[k] / 9);
        }
    for (auto& ch : g)
        detail::blurApprox(ch, 1.5 / cell);
    grid.lab.resize(static_cast<size_t>(gw * gh) * 4);
    for (int64_t y = 0; y < gh; ++y)
        for (int64_t x = 0; x < gw; ++x)
            for (size_t k = 0; k < 3; ++k)
                grid.lab[static_cast<size_t>(y * gw + x) * 4 + k] = g[k].at(x, y);
    return grid;
}

/// #97 (patterned frames, friend's round prints): the round image area as the circle with the strongest
/// colour step across it, on a copy of the print blurred over 1.5 mm (`grid`). Searched near the film type's
/// circle. Returns the circle (rect-local proxy px) and its mean step (ΔE). The grid's cell is how finely it
/// looks: 3 mm must be a whole number of half cells.
std::pair<cv::Circle, double> findCircleByStep(const StepGrid& grid, Vec2 priorCenter, double priorRadius) {
    const int64_t gw = grid.gw, gh = grid.gh;
    const double cell = grid.cell, cellPx = grid.cellPx;
    using Color = std::array<float, 4>;
    const double right = static_cast<double>(gw - 1), bottom = static_cast<double>(gh - 1);
    const auto at = [&](Vec2 q) { // q in cells
        const double x = std::clamp(q.x - 0.5, 0.0, right), y = std::clamp(q.y - 0.5, 0.0, bottom);
        const int64_t x0 = std::min<int64_t>(static_cast<int64_t>(x), gw - 2),
                      y0 = std::min<int64_t>(static_cast<int64_t>(y), gh - 2);
        const auto fx = static_cast<float>(x - static_cast<double>(x0)),
                   fy = static_cast<float>(y - static_cast<double>(y0));
        const float* upper = grid.lab.data() + static_cast<size_t>(y0 * gw + x0) * 4;
        const float* lower = upper + static_cast<size_t>(gw) * 4;
        const float w00 = (1 - fy) * (1 - fx), w10 = (1 - fy) * fx, w01 = fy * (1 - fx), w11 = fy * fx;
        Color out;
        for (size_t k = 0; k < 4; ++k)
            out[k] = w00 * upper[k] + w10 * upper[k + 4] + w01 * lower[k] + w11 * lower[k + 4];
        return out;
    };
    const double toCells = 1.0 / cellPx;
    const Vec2 c0 = priorCenter * toCells;
    const double r0 = priorRadius * toCells, half = 1.5 / cell; // step measured ±1.5 mm across the circle
    constexpr int kAngles = 120;
    std::array<Vec2, kAngles> dirs;
    for (int k = 0; k < kAngles; ++k)
        dirs[static_cast<size_t>(k)] = Vec2{std::cos(k * 2 * kPi / kAngles), std::sin(k * 2 * kPi / kAngles)};
    const auto step = [](const Color& a, const Color& b) {
        return std::min(40.0, static_cast<double>(detail::deltaE(a.data(), b.data())));
    };
    const auto score = [&](Vec2 c, double rad) {
        double sum = 0;
        for (const Vec2 d : dirs)
            sum += step(at(c + d * (rad - half)), at(c + d * (rad + half)));
        return sum / kAngles;
    };
    double best = -1;
    Vec2 bc = c0;
    double br = r0;
    const double reach = 4.0 / cell; // centre within 4 mm of the film type's
    // U153: the radii are half a cell apart, so the place outside one circle is the place inside a later one:
    // along every direction each place is looked at once.
    constexpr double kRadiusStep = 0.5;
    std::vector<double> radii;
    for (double rr = 0.88 * r0; rr <= 1.12 * r0; rr += kRadiusStep)
        radii.push_back(rr);
    const auto across = static_cast<size_t>(std::lround(2 * half / kRadiusStep));
    std::vector<Color> ray(radii.size() + across);
    std::vector<double> sums(radii.size());
    for (double dy = -reach; dy <= reach; dy += 1.0)
        for (double dx = -reach; dx <= reach; dx += 1.0) {
            const Vec2 c = c0 + Vec2{dx, dy};
            std::fill(sums.begin(), sums.end(), 0.0);
            for (const Vec2 d : dirs) {
                for (size_t i = 0; i < ray.size(); ++i)
                    ray[i] = at(c + d * (radii.front() - half + kRadiusStep * static_cast<double>(i)));
                for (size_t i = 0; i < sums.size(); ++i)
                    sums[i] += step(ray[i], ray[i + across]);
            }
            for (size_t i = 0; i < sums.size(); ++i)
                if (sums[i] / kAngles > best) {
                    best = sums[i] / kAngles;
                    bc = c;
                    br = radii[i];
                }
        }
    // finer pass around the best
    const Vec2 coarse = bc;
    const double coarseR = br;
    for (double dy = -1.0; dy <= 1.0; dy += 0.25)
        for (double dx = -1.0; dx <= 1.0; dx += 0.25)
            for (double rr = coarseR - 0.5; rr <= coarseR + 0.5; rr += 0.125) {
                const double sc = score(coarse + Vec2{dx, dy}, rr);
                if (sc > best) {
                    best = sc;
                    bc = coarse + Vec2{dx, dy};
                    br = rr;
                }
            }
    // A picture's edge is a ridge in radius: 3 mm inside and outside it the step is small. Picture content
    // (a square image area's corners, things in the photo) gives about as much step at any radius.
    const double off = 3.0 / cell;
    const double around = 0.5 * (score(bc, br - off) + score(bc, br + off));
    return std::make_pair(cv::Circle{bc * cellPx, br * cellPx}, best - around);
}

/// #97: the round film type that roundFrameByStep looks for in a print: one of the print's card size, when
/// the picture area was not found by its frame colour. nullptr: there is nothing to look for. Reads the
/// candidate's film type and reasons only.
const FilmType* roundTypeToLookFor(const Candidate& cand) {
    if (!cand.type) return nullptr;
    const auto has = [&](const char* x) {
        return std::find(cand.reasons.begin(), cand.reasons.end(), x) != cand.reasons.end();
    };
    const bool ellipse = cand.type->innerShape == ShapeKind::ellipse;
    if (ellipse ? !has("inner_circle_prior") : !has("inner_prior_fallback")) return nullptr;
    const FilmType* round = nullptr;
    for (const FilmType& t : builtinFilmTypes())
        if (t.innerShape == ShapeKind::ellipse && std::abs(t.widthMm - cand.type->widthMm) < 0.5 &&
            std::abs(t.heightMm - cand.type->heightMm) < 0.5)
            round = &t;
    return round;
}

std::atomic<uint64_t> g_roundSearches{0};

/// #97: a print whose picture area was not found by its frame colour (patterned frames) may be a round
/// frame: if a strong circular step sits where a round frame's picture would be, it is one. Returns whether
/// it is; the candidate is changed only then. Of the candidate it reads the film type, the reasons and the
/// rectangle (readCardRound relies on that).
bool roundFrameByStep(const LabImage& lab, Candidate& cand, double mmpp, double cell) {
    const FilmType* round = roundTypeToLookFor(cand);
    if (!round) return false;
    g_roundSearches.fetch_add(1, std::memory_order_relaxed);
    const double wmm = cand.rect.w * mmpp, hmm = cand.rect.h * mmpp;
    const bool portrait = hmm >= wmm;
    const double k = std::max(wmm, hmm) / std::max(round->widthMm, round->heightMm);
    const double up =
        (std::max(round->widthMm, round->heightMm) / 2 - (round->imageTopMm + round->imageHeightMm / 2)) * k;
    const double radius = 0.5 * round->imageWidthMm * k / mmpp;
    const Vec2 mid{cand.rect.w / 2, cand.rect.h / 2};
    std::optional<std::pair<cv::Circle, double>> best;
    int bestTurns = 0;
    // the blurred copy is the same for both places the picture can be: made once (U088)
    if (const std::optional<StepGrid> grid = stepGridOf(lab, cand.rect, mmpp, cell))
        for (int sgn : {-1, 1}) {
            const Vec2 c = portrait ? mid + Vec2{0, sgn * up / mmpp} : mid + Vec2{sgn * up / mmpp, 0};
            const auto f = findCircleByStep(*grid, c, radius);
            if (!best || f.second > best->second) {
                best = f;
                bestTurns = portrait ? (sgn < 0 ? 0 : 2) : (sgn > 0 ? 1 : 3);
            }
        }
    if (!best || best->second < kRoundStepDeltaE) return false;
    cand.reasons.erase(std::remove_if(cand.reasons.begin(), cand.reasons.end(),
                                      [](const std::string& x) {
                                          return x == "inner_prior_fallback" || x == "inner_asymmetric" ||
                                                 x == "inner_circle_prior";
                                      }),
                       cand.reasons.end());
    cand.type = round;
    cand.quarterTurns = bestTurns;
    cand.innerLocal = Shape::fromEllipse(Ellipse{best->first.c, best->first.r, best->first.r, 0});
    cand.innerConf = 0.85;
    return true;
}

/// U119 (#167): where the picture really ends on the sides of a print that is the whole file. With a few mm
/// cropped off one side its margin is thinner than any film type's. The edge is looked for where the film
/// type has it, so a line inside the picture (a horizon, the end of a dark strip) is taken for it, or none is
/// found; and the frame's colour, measured 1 to 3 mm inside the file, may be the picture's own. The other
/// three margins tell the paper's colour: where the lines outside the edge taken are not of it, one after the
/// other, the picture goes on, up to the first line of paper. `depth` in mm, as in innerByFrame; `found`
/// becomes true for a side placed there. Returns whether one was.
bool followPictureOut(const LabImage& lab, const Candidate& cand, double mmpp,
                      const std::array<std::array<float, 3>, 4>& F, const std::array<float, 4>& tau,
                      std::array<double, 4>& depth, std::array<bool, 4>& found) {
    constexpr double kLeastMm = 1.5; // the picture goes on for at least this much
    constexpr double kAlikeDeltaE = 8.0, kShadesDeltaE = 25.0;
    bool any = false;
    for (int side = 0; side < 4; ++side) {
        std::array<float, 3> paper{};
        float t = 0;
        for (size_t c = 0; c < 3; ++c) {
            std::array<float, 3> of{};
            for (size_t k = 0; k < 3; ++k)
                of[k] = F[(static_cast<size_t>(side) + 1 + k) % 4][c];
            std::sort(of.begin(), of.end());
            paper[c] = of[1];
        }
        double apart = 0;
        for (size_t k = 1; k < 4; ++k) {
            const size_t other = (static_cast<size_t>(side) + k) % 4;
            apart = std::max<double>(apart, detail::deltaE(F[other].data(), paper.data()));
            t = std::max(t, tau[other]);
        }
        const bool alike = apart <= kAlikeDeltaE;
        // U127: a scanner's light falls off towards a side, so its margin is a shade darker. A picture far
        // darker than all three margins is told from paper of any of these shades.
        if (apart > kShadesDeltaE) continue;
        if (!alike) t += static_cast<float>(apart);
        const bool horiz = side == 0 || side == 2;
        const double len = horiz ? cand.rect.w : cand.rect.h;
        const double first = 1.0;
        const int n = static_cast<int>(depth[static_cast<size_t>(side)] / mmpp - first);
        if (n < 3) continue;
        const detail::EdgeLines lines =
            detail::edgeLines(lab, cand.rect, side, 0.2 * len, std::max(1, static_cast<int>(0.6 * len)),
                              first, n, paper.data(), t);
        // U123: a pale picture (a sky) is of the paper's colour a few lines on, and then no edge is found.
        // The first line across the margin that is not of it, after paper up to the file's border, is the
        // picture's edge all the same.
        if (alike && !found[static_cast<size_t>(side)]) {
            const detail::EdgeLines finer =
                detail::edgeLines(lab, cand.rect, side, 0.2 * len, std::max(1, static_cast<int>(0.6 * len)),
                                  first, n, paper.data(), 0.6F * t);
            const auto frac = [&](size_t k) { return finer.frac[k]; };
            size_t at = 0;
            while (at < finer.frac.size() && frac(at) < 0.5)
                ++at;
            size_t rise = at; // where the lines begin to leave the paper
            while (rise > 0 && frac(rise - 1) > 0.1)
                --rise;
            const double end = (first + static_cast<double>(at)) * mmpp;
            if (at < finer.frac.size() && rise >= 2 && static_cast<double>(rise) * mmpp >= 0.2 &&
                static_cast<double>(at - rise) * mmpp <= 0.6 &&
                depth[static_cast<size_t>(side)] - end >= kLeastMm) {
                depth[static_cast<size_t>(side)] = end;
                found[static_cast<size_t>(side)] = true;
                any = true;
                continue;
            }
        }
        // the two lines at the edge itself may show either side of it
        int i = static_cast<int>(lines.frac.size()) - 3;
        const int from = i;
        while (i >= 0 && lines.frac[static_cast<size_t>(i)] >= 0.5)
            --i;
        // (i < 0: the picture reaches the file's border, no margin is left to end it)
        if (i < 0 || (from - i) * mmpp < kLeastMm) continue;
        const double out = lines.frac[static_cast<size_t>(i)], in = lines.frac[static_cast<size_t>(i) + 1];
        depth[static_cast<size_t>(side)] = (first + i + (0.5 - out) / std::max(1e-9, in - out)) * mmpp;
        found[static_cast<size_t>(side)] = true;
        any = true;
    }
    return any;
}

/// Film type, orientation and picture area of a print by the colour of its frame: detectInner without the
/// search for a round picture area in a patterned frame. `guessedScale`: `mmpp` was measured, not tagged.
void innerByFrame(const LabImage& lab, Candidate& cand, double mmpp, bool guessedScale) {
    std::array<std::array<float, 3>, 4> F{};
    std::array<float, 4> tau{};
    const auto prof = sideProfiles(lab, cand.rect, mmpp, F, tau);
    const TypeChoice tc = chooseType(lab, cand, mmpp, prof, F, tau, guessedScale);
    const double wmm = cand.rect.w * mmpp, hmm = cand.rect.h * mmpp;
    std::array<double, 4> depth{};
    if (!tc.type) {
        cand.reasons.push_back("size_implausible");
        for (int i = 0; i < 4; ++i) {
            const double side = (i == 0 || i == 2) ? hmm : wmm;
            const double fallback = 0.08 * side;
            const EdgePick e = edgeNear(prof[i], fallback / mmpp, 0.3 * side / mmpp);
            depth[i] = e.found ? e.depthPx * mmpp : fallback;
        }
        cand.innerConf = 0.3;
    } else {
        cand.type = tc.type;
        cand.quarterTurns = tc.quarterTurns;
        cand.typeScore = tc.score;
        int strong = 0, weak = 0;
        for (int i = 0; i < 4; ++i) {
            if (tc.type->innerShape == ShapeKind::ellipse) {
                depth[i] = tc.border[i];
                continue;
            }
            const EdgePick& e = tc.edges[i];
            if (e.found) {
                depth[i] = e.depthPx * mmpp;
                if (e.strength >= 4.0)
                    ++strong;
                else
                    ++weak;
            } else {
                depth[i] = tc.border[i];
            }
        }
        if (tc.type->innerShape == ShapeKind::quad) {
            if (cand.fillsScan) {
                std::array<bool, 4> found{};
                for (size_t i = 0; i < 4; ++i)
                    found[i] = tc.edges[i].found;
                const bool followed = followPictureOut(lab, cand, mmpp, F, tau, depth, found);
                weak = static_cast<int>(std::count(found.begin(), found.end(), true)) - strong;
                cand.pictureFollowed = followed;
            }
            if (strong + weak < 4) cand.reasons.push_back("inner_prior_fallback");
            cand.innerConf = std::clamp(0.2 + 0.2 * strong + 0.12 * weak, 0.0, 1.0);
            // #136: kept over the round type by its card size; its picture area, placed by the film type, is
            // as sure as the round one placed by its circle prior (0.45)
            if (tc.pictureLikeFrame) cand.innerConf = std::max(cand.innerConf, 0.45);
            // the edges in such a print are faint, and can be another card's outline: no surer than that
            if (tc.byShape) cand.innerConf = 0.45;
            // left/right symmetry check (all supported types are centred horizontally when upright)
            const int o = tc.quarterTurns;
            const int a = (o & 1) ? 0 : 1, b = (o & 1) ? 2 : 3;
            if (std::abs(depth[a] - depth[b]) > std::max(1.5, 0.35 * std::max(depth[a], depth[b]))) {
                cand.reasons.push_back("inner_asymmetric");
                cand.innerConf *= 0.8;
            }
        }
    }
    const double x0 = depth[3] / mmpp, y0 = depth[0] / mmpp, x1 = cand.rect.w - depth[1] / mmpp,
                 y1 = cand.rect.h - depth[2] / mmpp;
    if (cand.type && cand.type->innerShape == ShapeKind::ellipse) {
        const Vec2 c{(x0 + x1) / 2, (y0 + y1) / 2};
        const double rad = 0.25 * ((x1 - x0) + (y1 - y0));
        std::array<float, 3> Fall{};
        for (int k = 0; k < 3; ++k)
            Fall[k] = (F[0][k] + F[1][k] + F[2][k] + F[3][k]) / 4;
        const float t = std::max({tau[0], tau[1], tau[2], tau[3]});
        auto circ = refineCircleProxy(lab, cand.rect, c, rad, Fall, t, cand.fillsScan);
        Ellipse e{c, rad, rad, 0};
        if (circ && std::abs(circ->r - rad) < 0.12 * rad && norm(circ->c - c) < 3.0 / mmpp) {
            e = Ellipse{circ->c, circ->r, circ->r, 0};
            cand.innerConf = 0.9;
        } else {
            cand.reasons.push_back("inner_circle_prior");
            cand.innerConf = 0.45;
        }
        cand.innerLocal = Shape::fromEllipse(e);
    } else {
        cand.innerLocal = Shape::fromQuad(rectQuad(x0, y0, x1, y1));
    }
}

void detectInner(const LabImage& lab, Candidate& cand, double mmpp, bool guessedScale,
                 double roundCell = 0.5) {
    innerByFrame(lab, cand, mmpp, guessedScale);
    roundFrameByStep(lab, cand, mmpp, roundCell);
}

/// Splits a component whose rectangle matches k prints side by side along one axis.
/// Card size tolerance used to accept a component as one card. Cards are cut precisely (±0.5 mm) and
/// scanner resolution is accurate; the outline may include ~1 mm of scanner shadow. When the resolution is
/// unknown (estimated), sizes are only roughly right and the tolerance is wide.
struct SizeTol {
    double mm = 2.5;
    double frac = 0.01;
    double of(const FilmType& t) const {
        return std::min(t.toleranceMm, mm) + frac * std::max(t.widthMm, t.heightMm);
    }
};

std::vector<cv::RotRect> trySplit(const cv::RotRect& r, double mmpp, const SizeTol& tol) {
    for (int k = 2; k <= 4; ++k)
        for (int axis = 0; axis < 2; ++axis) {
            const double w = axis == 0 ? r.w / k : r.w, h = axis == 1 ? r.h / k : r.h;
            for (const FilmType& t : builtinFilmTypes()) {
                const double a = std::min(w, h) * mmpp, b = std::max(w, h) * mmpp;
                const double ta = std::min(t.widthMm, t.heightMm), tb = std::max(t.widthMm, t.heightMm);
                if (std::abs(a - ta) < tol.of(t) && std::abs(b - tb) < tol.of(t)) {
                    std::vector<cv::RotRect> parts;
                    const Vec2 u{std::cos(r.angle), std::sin(r.angle)},
                        v{-std::sin(r.angle), std::cos(r.angle)};
                    for (int i = 0; i < k; ++i) {
                        cv::RotRect p = r;
                        p.w = w;
                        p.h = h;
                        const double off = (i - (k - 1) / 2.0);
                        p.c = r.c + (axis == 0 ? u * (off * w) : v * (off * h));
                        parts.push_back(p);
                    }
                    return parts;
                }
            }
        }
    return {};
}

bool matchesAnyCard(const cv::RotRect& r, double mmpp, const SizeTol& tol) {
    const double a = std::min(r.w, r.h) * mmpp, b = std::max(r.w, r.h) * mmpp;
    for (const FilmType& t : builtinFilmTypes()) {
        const double ta = std::min(t.widthMm, t.heightMm), tb = std::max(t.widthMm, t.heightMm);
        if (std::abs(a - ta) < tol.of(t) && std::abs(b - tb) < tol.of(t)) return true;
    }
    return false;
}

/// Whether a rectangle has the shape of a card of some film type, whatever its size (#178).
bool hasACardsShape(const cv::RotRect& r) {
    const double a = std::min(r.w, r.h), b = std::max(r.w, r.h);
    if (a <= 0) return false;
    for (const FilmType& t : builtinFilmTypes()) {
        const double ta = std::min(t.widthMm, t.heightMm), tb = std::max(t.widthMm, t.heightMm);
        if (std::abs((b / a) / (tb / ta) - 1.0) < 0.03) return true;
    }
    return false;
}

/// How far (mm) a rectangle is from the nearest card size beyond that card's tolerance (≤ 0 = matches).
double cardExcessMm(const cv::RotRect& r, double mmpp, const SizeTol& tolerance) {
    const double a = std::min(r.w, r.h) * mmpp, b = std::max(r.w, r.h) * mmpp;
    double best = std::numeric_limits<double>::max();
    for (const FilmType& t : builtinFilmTypes()) {
        const double ta = std::min(t.widthMm, t.heightMm), tb = std::max(t.widthMm, t.heightMm);
        best = std::min(best, std::max(std::abs(a - ta), std::abs(b - tb)) - tolerance.of(t));
    }
    return best;
}

cv::RotRect rectOfPoints(const std::vector<Vec2>& pts) {
    return cv::minAreaRect(cv::convexHull(pts));
}

Vec2 proxyToLocal(const cv::RotRect& r, Vec2 p) {
    const Vec2 u{std::cos(r.angle), std::sin(r.angle)}, v{-std::sin(r.angle), std::cos(r.angle)};
    const Vec2 d = p - r.c;
    return {dot(d, u) + r.w / 2, dot(d, v) + r.h / 2};
}

/// A candidate cut of the split search: its rank, the axis of the merged rectangle it crosses, its position
/// along that axis (proxy px, local) and tilt (degrees), and the card excess (mm) of the worse part.
using Cut = detail::SplitCut;

/// The coarse stage of the split search: straight cuts across the merged rectangle `r` at 13 tilts and up to
/// 113 positions per axis, each scored by how well the hulls of the points on its two sides fit a card.
/// `local` are the points in the rectangle's frame and `coarse` the indices of the points looked at, in hull
/// order. Points within `band` of a cut belong to the seam and to neither part.
///
/// U074: for one tilt the signed distance of a point from the cut only falls as the cut moves along the
/// axis, so a point enters the low part once and leaves the high part once. The two steps are found per
/// point (bisection with the very expression that classified it before) and the hull of each part grows
/// from its hull one step earlier plus the points that came in: hull(hull(A) ∪ B) = hull(A ∪ B), exactly,
/// because pixel corners are integers. Before, every one of about 2900 cuts classified every point and
/// built both hulls from all of them. `reference` runs that earlier search; the two must agree to the last
/// bit (test_split_search).
std::vector<Cut> coarseCuts(const std::vector<Vec2>& pts, const std::vector<Vec2>& local,
                            const std::vector<size_t>& coarse, const cv::RotRect& r, double band, double mmpp,
                            const SizeTol& tol, bool reference) {
    std::vector<Cut> cuts;
    const auto excessOfHull = [&](const std::vector<Vec2>& hull) {
        return cardExcessMm(cv::minAreaRect(hull), mmpp, tol);
    };
    const auto pushCut = [&](int axis, double x, double phi, double ea, double eb) {
        if (std::min(ea, eb) > 0) return;
        const double key = std::max(ea, eb) <= 0 ? std::max(ea, eb) - 100 : std::min(ea, eb);
        cuts.push_back({key, axis, x, phi, std::max(ea, eb)});
    };
    std::vector<Vec2> lo, hi;
    std::vector<double> xs;
    std::vector<uint32_t> loFrom, hiCount; // per coarse point: first step in `lo`, number of steps in `hi`
    std::vector<uint32_t> start, order;    // coarse points grouped by step
    std::vector<double> ea, eb;
    std::vector<size_t> nLo, nHi;
    for (int axis = 0; axis < 2; ++axis) {
        const double L = axis == 0 ? r.w : r.h;
        const double step = std::max(1.0, L / 160);
        xs.clear();
        for (double x = 0.15 * L; x <= 0.85 * L; x += step)
            xs.push_back(x);
        const size_t nx = xs.size();
        for (double phi = -6; phi <= 6.01; phi += 1.0) {
            const double c = std::cos(phi * kPi / 180), s = std::sin(phi * kPi / 180);
            const auto dist = [&](size_t i, double x) {
                const double a = axis == 0 ? local[i].x - x : local[i].y - x;
                const double b = axis == 0 ? local[i].y - r.h / 2 : local[i].x - r.w / 2;
                return a * c + b * s;
            };
            if (reference) {
                for (double x : xs) {
                    lo.clear();
                    hi.clear();
                    for (size_t i : coarse) {
                        const double d = dist(i, x);
                        if (std::abs(d) < band) continue;
                        (d < 0 ? lo : hi).push_back(pts[i]);
                    }
                    if (lo.size() < 8 || hi.size() < 8) continue;
                    const double a = excessOfHull(cv::convexHullSorted(lo)),
                                 b = excessOfHull(cv::convexHullSorted(hi));
                    pushCut(axis, x, phi, a, b);
                }
                continue;
            }
            // dist(i, x) does not rise with x (the cosine of at most 6° is positive): "in lo" (d ≤ −band)
            // turns true once, "in hi" (d ≥ band) turns false once
            loFrom.resize(coarse.size());
            hiCount.resize(coarse.size());
            for (size_t k = 0; k < coarse.size(); ++k) {
                const size_t i = coarse[k];
                size_t a = 0, b = nx; // first step with d ≤ −band
                while (a < b) {
                    const size_t m = (a + b) / 2;
                    const double d = dist(i, xs[m]);
                    if (!(std::abs(d) < band) && d < 0)
                        b = m;
                    else
                        a = m + 1;
                }
                loFrom[k] = static_cast<uint32_t>(a);
                a = 0, b = nx; // first step without d ≥ band
                while (a < b) {
                    const size_t m = (a + b) / 2;
                    const double d = dist(i, xs[m]);
                    if (!(std::abs(d) < band) && !(d < 0))
                        a = m + 1;
                    else
                        b = m;
                }
                hiCount[k] = static_cast<uint32_t>(a);
            }
            ea.assign(nx, 0.0);
            eb.assign(nx, 0.0);
            nLo.assign(nx, 0);
            nHi.assign(nx, 0);
            // one sweep per part: `at(k)` is the step at which coarse point k joins the part (nx = never),
            // steps are visited in the order `first, first + dir, …`
            const auto sweep = [&](const auto& at, bool ascending, std::vector<double>& excess,
                                   std::vector<size_t>& count) {
                start.assign(nx + 2, 0);
                for (size_t k = 0; k < coarse.size(); ++k)
                    ++start[at(k) + 1];
                for (size_t j = 0; j <= nx; ++j)
                    start[j + 1] += start[j];
                order.resize(coarse.size());
                {
                    std::vector<uint32_t> fill(start.begin(), start.end() - 1);
                    for (size_t k = 0; k < coarse.size(); ++k)
                        order[fill[at(k)]++] = static_cast<uint32_t>(k);
                }
                std::vector<Vec2> hull, joined;
                size_t n = 0;
                double e = 0;
                for (size_t t = 0; t < nx; ++t) {
                    const size_t j = ascending ? t : nx - 1 - t;
                    if (start[j + 1] > start[j]) {
                        joined = hull;
                        for (uint32_t q = start[j]; q < start[j + 1]; ++q)
                            joined.push_back(pts[coarse[order[q]]]);
                        n += start[j + 1] - start[j];
                        std::sort(joined.begin(), joined.end(), cv::hullOrderLess);
                        hull = cv::convexHullSorted(joined);
                        if (n >= 8) e = excessOfHull(hull);
                    }
                    count[j] = n;
                    excess[j] = e;
                }
            };
            sweep([&](size_t k) { return static_cast<size_t>(loFrom[k]); }, true, ea, nLo);
            // in hi for the steps below hiCount: joins, counting down, at step hiCount − 1
            sweep([&](size_t k) { return hiCount[k] == 0 ? nx : static_cast<size_t>(hiCount[k] - 1); }, false,
                  eb, nHi);
            for (size_t j = 0; j < nx; ++j) {
                if (nLo[j] < 8 || nHi[j] < 8) continue;
                pushCut(axis, xs[j], phi, ea[j], eb[j]);
            }
        }
    }
    return cuts;
}

/// What the split search of one merged component works in: the points in the frame of their rectangle, the
/// width of the seam band and the points the coarse stage looks at (every `stride`-th, in hull order: #104).
struct SplitFrame {
    cv::RotRect r;
    size_t stride = 1;
    double band = 0;
    std::vector<Vec2> local;
    std::vector<size_t> coarse;
};
SplitFrame splitFrame(const std::vector<Vec2>& pts, const cv::RotRect& r, double mmpp) {
    SplitFrame f;
    f.r = r;
    f.stride = std::max<size_t>(1, pts.size() / 1200);
    f.band = 0.8 / mmpp;
    f.local.resize(pts.size());
    for (size_t i = 0; i < pts.size(); ++i)
        f.local[i] = proxyToLocal(r, pts[i]);
    for (size_t i = 0; i < pts.size(); i += f.stride)
        f.coarse.push_back(i);
    std::sort(f.coarse.begin(), f.coarse.end(),
              [&](size_t a, size_t b) { return cv::hullOrderLess(pts[a], pts[b]); });
    return f;
}

/// Splits the boundary points of a merged component (touching prints, possibly offset or differently
/// tilted) with straight cuts so that every part is card sized. The cut may be tilted up to ±6° against the
/// merged rectangle (each print has its own tilt). Points within ±0.8 mm of a cut belong to the shared seam
/// and are ignored when sizing the parts; each part's seam side is then moved onto the cut line.
/// Recurses for up to four prints; prefers cuts where both parts fit a card directly.
std::vector<cv::RotRect> splitByHull(const std::vector<Vec2>& pts, double mmpp, int depth,
                                     const SizeTol& tol) {
    if (pts.size() < 8) return {};
    const cv::RotRect r = rectOfPoints(pts);
    if (cardExcessMm(r, mmpp, tol) <= 0) return {r};
    if (depth == 0) return {};
    const SplitFrame frame = splitFrame(pts, r, mmpp);
    const double band = frame.band;
    const std::vector<Vec2>& local = frame.local;
    const Vec2 u{std::cos(r.angle), std::sin(r.angle)}, v{-std::sin(r.angle), std::cos(r.angle)};
    std::vector<Vec2> lo, hi;
    auto partition = [&](int axis, double x, double phiDeg, size_t step) {
        lo.clear();
        hi.clear();
        const double c = std::cos(phiDeg * kPi / 180), s = std::sin(phiDeg * kPi / 180);
        for (size_t i = 0; i < pts.size(); i += step) {
            const double a = axis == 0 ? local[i].x - x : local[i].y - x;
            const double b = axis == 0 ? local[i].y - r.h / 2 : local[i].x - r.w / 2;
            const double d = a * c + b * s;
            if (std::abs(d) < band) continue;
            (d < 0 ? lo : hi).push_back(pts[i]);
        }
    };
    // cut line in proxy coordinates: point + unit normal (pointing towards `hi`)
    auto cutLine = [&](int axis, double x, double phiDeg, Vec2& p0, Vec2& nrm) {
        const double c = std::cos(phiDeg * kPi / 180), s = std::sin(phiDeg * kPi / 180);
        const Vec2 ax = axis == 0 ? u : v, other = axis == 0 ? v : u;
        p0 = axis == 0 ? localToProxy(r, x, r.h / 2) : localToProxy(r, r.w / 2, x);
        nrm = normalized(ax * c + other * s);
    };
    // move the side of `part` that faces the cut onto the cut line
    auto snapToCut = [&](cv::RotRect part, Vec2 p0, Vec2 nrm, double dir) {
        const Vec2 pu{std::cos(part.angle), std::sin(part.angle)},
            pv{-std::sin(part.angle), std::cos(part.angle)};
        const Vec2 n = nrm * dir; // from the part towards the cut
        const bool alongU = std::abs(dot(pu, n)) >= std::abs(dot(pv, n));
        const Vec2 axisDir = alongU ? (dot(pu, n) >= 0 ? pu : pu * -1.0) : (dot(pv, n) >= 0 ? pv : pv * -1.0);
        const double half = alongU ? part.w / 2 : part.h / 2;
        const Vec2 sideMid = part.c + axisDir * half;
        const double gap = dot(p0 - sideMid, nrm) * dir; // > 0: the cut lies beyond the side
        if (gap > 0 && gap < 2 * band) {
            if (alongU)
                part.w += gap;
            else
                part.h += gap;
            part.c = part.c + axisDir * (gap / 2);
        }
        return part;
    };
    std::vector<Cut> cuts = coarseCuts(pts, local, frame.coarse, r, band, mmpp, tol, false);
    // #105: many cuts have exactly the same key (the part that fits is the same set of points for a range of
    // positions), and only the first four are refined. The order of equal keys is therefore chosen here, not
    // left to the standard library's sort (it differed between Windows and macOS/Linux): the cut most
    // parallel to the blob's sides first, then the one whose other part is nearest to a card, then the search
    // order.
    std::stable_sort(cuts.begin(), cuts.end(), [](const Cut& a, const Cut& b) {
        if (a.key != b.key) return a.key < b.key;
        if (std::abs(a.phi) != std::abs(b.phi)) return std::abs(a.phi) < std::abs(b.phi);
        return a.other < b.other;
    });
    double bestScore = std::numeric_limits<double>::max();
    std::vector<cv::RotRect> best;
    int tried = 0;
    for (size_t k = 0; k < cuts.size() && tried < 4; ++k) {
        bool dup = false;
        for (size_t j = 0; j < k; ++j)
            if (cuts[j].axis == cuts[k].axis && std::abs(cuts[j].x - cuts[k].x) < 2 * band) dup = true;
        if (dup) continue;
        ++tried;
        Cut c = cuts[k];
        const double L = c.axis == 0 ? r.w : r.h;
        const double step = std::max(1.0, L / 160);
        double bestLocal = std::numeric_limits<double>::max();
        // #104: the refinement moves the cut by at most ±step and ±0.75°. A point further from the first cut
        // than that movement (plus the seam band) is on the same side for every refined cut, so only the hull
        // of those points is kept; the points near the cut are sorted into the parts per cut. The hull of a
        // part is the hull of (hull of its fixed points + its points near the cut): the same rectangles as
        // from all points (pixel corners are integers, so the hull is exact), found from a few hundred points
        // instead of all of them.
        const double c0 = std::cos(cuts[k].phi * kPi / 180), s0 = std::sin(cuts[k].phi * kPi / 180);
        const double dxMax = step + 1e-6, dphiMax = (0.76 + 1e-6) * kPi / 180;
        std::vector<Vec2> fixedLo, fixedHi;
        std::vector<size_t> nearCut;
        for (size_t i = 0; i < pts.size(); ++i) {
            const double a0 = c.axis == 0 ? local[i].x - cuts[k].x : local[i].y - cuts[k].x;
            const double b = c.axis == 0 ? local[i].y - r.h / 2 : local[i].x - r.w / 2;
            const double d0 = a0 * c0 + b * s0;
            // |d − d0| ≤ |dx| + |dphi| · distance from the cut's pivot, over the whole refinement range
            const double reach = dxMax + std::hypot(std::abs(a0) + dxMax, b) * dphiMax + 1e-6;
            if (d0 + reach < -band)
                fixedLo.push_back(pts[i]);
            else if (d0 - reach > band)
                fixedHi.push_back(pts[i]);
            else
                nearCut.push_back(i);
        }
        const size_t nFixedLo = fixedLo.size(), nFixedHi = fixedHi.size();
        const std::vector<Vec2> hullLo = cv::convexHull(std::move(fixedLo)),
                                hullHi = cv::convexHull(std::move(fixedHi));
        for (double dphi = -0.75; dphi <= 0.76; dphi += 0.25)
            for (double dx = -step; dx <= step + 1e-9; dx += 0.5) {
                const double x = cuts[k].x + dx, phiDeg = cuts[k].phi + dphi;
                const double cc = std::cos(phiDeg * kPi / 180), ss = std::sin(phiDeg * kPi / 180);
                lo = hullLo;
                hi = hullHi;
                size_t nLo = nFixedLo, nHi = nFixedHi; // sizes of the whole parts, as partition() gives
                for (size_t i : nearCut) {
                    const double a = c.axis == 0 ? local[i].x - x : local[i].y - x;
                    const double b = c.axis == 0 ? local[i].y - r.h / 2 : local[i].x - r.w / 2;
                    const double d = a * cc + b * ss;
                    if (std::abs(d) < band) continue;
                    if (d < 0) {
                        lo.push_back(pts[i]);
                        ++nLo;
                    } else {
                        hi.push_back(pts[i]);
                        ++nHi;
                    }
                }
                if (nLo < 8 || nHi < 8) continue;
                const double e = std::max(cardExcessMm(rectOfPoints(lo), mmpp, tol),
                                          cardExcessMm(rectOfPoints(hi), mmpp, tol));
                if (e < bestLocal) {
                    bestLocal = e;
                    c.x = cuts[k].x + dx;
                    c.phi = cuts[k].phi + dphi;
                }
            }
        partition(c.axis, c.x, c.phi, 1);
        const std::vector<Vec2> loPts = lo, hiPts = hi;
        auto a = splitByHull(loPts, mmpp, depth - 1, tol);
        auto b = splitByHull(hiPts, mmpp, depth - 1, tol);
        if (a.empty() || b.empty() || a.size() + b.size() > 4) continue;
        Vec2 p0, nrm;
        cutLine(c.axis, c.x, c.phi, p0, nrm);
        if (a.size() == 1) a[0] = snapToCut(a[0], p0, nrm, 1.0);
        if (b.size() == 1) b[0] = snapToCut(b[0], p0, nrm, -1.0);
        double score = -std::numeric_limits<double>::max();
        for (auto* vv : {&a, &b})
            for (auto& p : *vv)
                score = std::max(score, cardExcessMm(p, mmpp, tol));
        score += 0.5 * static_cast<double>(a.size() + b.size()); // prefer fewer parts
        if (score < bestScore) {
            bestScore = score;
            best = a;
            best.insert(best.end(), b.begin(), b.end());
        }
    }
    return best;
}

} // namespace

namespace detail {
namespace {
std::atomic<int> g_detectThreads{0};
}
int detectThreads() {
    const int forced = g_detectThreads.load(std::memory_order_relaxed);
    if (forced > 0) return forced;
    // one hardware thread is left to the UI and the other lanes (as decodeThreadsFor). At most 3: each pass
    // at the same time holds its own masks and labels, 7–10 bytes per proxy pixel (54 and 63 MB on average on
    // 7.4 and 6.4 MP proxies, PERFORMANCE-BUDGET.md §3.11), and the fourth saved 2–7 % more on 4 vCPU
    const int hw = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
    return std::clamp(hw - 1, 1, 3);
}
void setDetectThreads(int n) {
    g_detectThreads.store(std::max(0, n), std::memory_order_relaxed);
}

// U081. Each sample is taken once and no grid of them is kept: half of every print is sampled from each
// side, on a proxy whose Lab values take tens of MB, so the samples are walked the way they lie in memory:
// along the lines where these run along image rows, else across them, depth by depth. Both orders add the
// same numbers in the same order for every depth.
EdgeLines edgeLines(const LabImage& lab, const cv::RotRect& r, int side, double a0, int nAlong, double band0,
                    int nDepth, const float F[3], float t) {
    const RectToProxy toProxy(r);
    // U091: a sample `along` the side at `depth` lies at toProxy.inFrom(side, along, depth) = at(s, t), where
    // one of s and t is `along` and the other comes from the depth. Along a line and across the lines one of
    // the two stays, and with it one term of at(s, t) = c + u (s - halfW) + v (t - halfH): that term is taken
    // once for the run instead of once a sample. The sums are the ones of at(), in its order.
    const bool sIsAlong = side == 0 || side == 2;
    const bool depthFromFar = side == 1 || side == 2;
    const double farEdge = side == 1 ? toProxy.w : toProxy.h;
    const auto ofDepth = [&](double depth) { return depthFromFar ? farEdge - depth : depth; };
    // n samples to `to`: s runs and t is `fixed`, or the other way round; `running(i)` is the i-th value
    const auto sampleRun = [&](int n, bool sRuns, double fixed, const auto& running, float* to) {
        if (sRuns) {
            const Vec2 vt = toProxy.v * (fixed - toProxy.halfH);
            for (int i = 0; i < n; ++i)
                sampleLab(lab, toProxy.c + toProxy.u * (running(i) - toProxy.halfW) + vt, to + i * 3);
        } else {
            const Vec2 cu = toProxy.c + toProxy.u * (fixed - toProxy.halfW);
            for (int i = 0; i < n; ++i)
                sampleLab(lab, cu + toProxy.v * (running(i) - toProxy.halfH), to + i * 3);
        }
    };
    std::vector<int> notFrame(static_cast<size_t>(nDepth), 0);
    std::vector<double> step(static_cast<size_t>(nDepth), 0.0);
    const Vec2 alongDir = side == 0 || side == 2 ? toProxy.u : toProxy.v;
    if (std::abs(alongDir.x) >= std::abs(alongDir.y)) {
        const size_t line = static_cast<size_t>(nAlong) * 3;
        std::vector<float> rows(3 * line);
        float *before = rows.data(), *here = before + line, *after = here + line;
        const auto sampleLine = [&](int di, float* to) {
            sampleRun(nAlong, sIsAlong, ofDepth(band0 + di), [&](int ai) { return a0 + ai; }, to);
        };
        sampleLine(-1, before);
        sampleLine(0, here);
        for (int di = 0; di < nDepth; ++di) {
            sampleLine(di + 1, after);
            int k = 0;
            double g = 0;
            for (int ai = 0; ai < nAlong; ++ai) {
                if (deltaE(here + ai * 3, F) > t) ++k;
                g += deltaE(after + ai * 3, before + ai * 3);
            }
            notFrame[static_cast<size_t>(di)] = k;
            step[static_cast<size_t>(di)] = g;
            float* const freed = before;
            before = here;
            here = after;
            after = freed;
        }
    } else {
        std::vector<float> across(static_cast<size_t>(nDepth + 2) * 3);
        for (int ai = 0; ai < nAlong; ++ai) {
            sampleRun(
                nDepth + 2, !sIsAlong, a0 + ai, [&](int i) { return ofDepth(band0 + (i - 1)); },
                across.data());
            for (int di = 0; di < nDepth; ++di) {
                const float* const here = &across[static_cast<size_t>(di + 1) * 3];
                if (deltaE(here, F) > t) ++notFrame[static_cast<size_t>(di)];
                step[static_cast<size_t>(di)] += deltaE(here + 3, here - 3);
            }
        }
    }
    EdgeLines out;
    out.frac.reserve(static_cast<size_t>(nDepth));
    out.grad.reserve(static_cast<size_t>(nDepth));
    for (int di = 0; di < nDepth; ++di) {
        out.frac.push_back(static_cast<double>(notFrame[static_cast<size_t>(di)]) / nAlong);
        out.grad.push_back(step[static_cast<size_t>(di)] / nAlong);
    }
    return out;
}

std::vector<SplitCut> splitCoarseCutsForTest(const std::vector<Vec2>& pts, double mmpp, bool reference) {
    if (pts.size() < 8) return {};
    const SplitFrame f = splitFrame(pts, rectOfPoints(pts), mmpp);
    return coarseCuts(pts, f.local, f.coarse, f.r, f.band, mmpp, SizeTol{}, reference);
}
} // namespace detail

namespace {

/// Line-averaged outward search for frame edges the threshold mask missed (black frame on a dark
/// background, frame colour close to the background). For each side returns the outward growth in proxy
/// pixels, or NaN when no frame→background transition is found within `maxGrowPx`.
std::array<double, 4> growToFrame(const LabImage& lab, const Background& bg, const cv::RotRect& r,
                                  double maxGrowPx, double mmpp) {
    std::array<double, 4> out;
    out.fill(std::numeric_limits<double>::quiet_NaN());
    const Vec2 u{std::cos(r.angle), std::sin(r.angle)}, v{-std::sin(r.angle), std::cos(r.angle)};
    const double mm = 1.0 / mmpp;
    for (int side = 0; side < 4; ++side) {
        const bool horiz = side == 0 || side == 2;
        const double len = horiz ? r.w : r.h;
        const Vec2 n = side == 0 ? v * -1.0 : side == 1 ? u : side == 2 ? v : u * -1.0;
        const Vec2 along = horiz ? u : v;
        const Vec2 base = r.c + n * (0.5 * (horiz ? r.h : r.w));
        const int nAlong = std::max(8, static_cast<int>(0.6 * len));
        std::vector<double> D;
        for (double d = 0; d <= maxGrowPx; d += 1.0) {
            double s[3] = {0, 0, 0}, b[3] = {0, 0, 0};
            int cnt = 0;
            for (int k = 0; k < nAlong; ++k) {
                const Vec2 p = base + n * (d + 0.5) + along * ((k + 0.5) / nAlong - 0.5) * (0.6 * len);
                const int64_t px = static_cast<int64_t>(p.x), py = static_cast<int64_t>(p.y);
                if (px < 0 || py < 0 || px >= lab.w || py >= lab.h) continue;
                const float* c = lab.at(px, py);
                float m[3];
                bg.at(px, py, m);
                for (int q = 0; q < 3; ++q) {
                    s[q] += c[q];
                    b[q] += m[q];
                }
                ++cnt;
            }
            if (cnt < nAlong / 2) break; // left the scan
            const float A[3] = {static_cast<float>(s[0] / cnt), static_cast<float>(s[1] / cnt),
                                static_cast<float>(s[2] / cnt)};
            const float B[3] = {static_cast<float>(b[0] / cnt), static_cast<float>(b[1] / cnt),
                                static_cast<float>(b[2] / cnt)};
            D.push_back(detail::deltaE(A, B));
        }
        if (D.size() < static_cast<size_t>(3 * mm)) continue;
        // 3-tap smoothing, then compare the level right outside the seed with the background level of
        // this profile (lowest third: the residual of the background model, not zero).
        std::vector<double> S(D.size());
        for (size_t i = 0; i < D.size(); ++i)
            S[i] = (D[i > 0 ? i - 1 : i] + D[i] + D[i + 1 < D.size() ? i + 1 : i]) / 3;
        std::vector<double> sorted = S;
        std::sort(sorted.begin(), sorted.end());
        sorted.resize(std::max<size_t>(3, sorted.size() / 3));
        const double dFar = cv::median(sorted);
        const double sFar = std::max(0.03, cv::madSigma(sorted, dFar));
        const int n0 = static_cast<int>(0.3 * mm), n1 = std::max(n0 + 1, static_cast<int>(1.3 * mm));
        std::vector<double> near(S.begin() + n0, S.begin() + std::min<size_t>(S.size(), n1));
        const double dNear = cv::median(near);
        if (dNear - dFar < std::max(0.25, 5.0 * sFar)) {
            out[side] = 0; // nothing distinguishable right outside the seed
            continue;
        }
        const double theta = dFar + 0.5 * std::min(dNear - dFar, 6.0);
        D = S;
        const int run = std::max(3, static_cast<int>(1.0 * mm));
        for (size_t i = 1; i + run < D.size(); ++i) {
            if (D[i] >= theta || D[i - 1] < theta) continue;
            bool stays = true;
            for (int k = 1; k <= run; ++k)
                if (D[i + k] >= theta) stays = false;
            if (!stays) continue;
            const double t = (D[i - 1] - theta) / std::max(1e-9, D[i - 1] - D[i]);
            out[side] = static_cast<double>(i - 1) + t + 0.5;
            break;
        }
    }
    return out;
}

/// True when `seed` has the size of some film type's image area and the growth on every side matches that
/// type's border for one orientation (the faint frame found around a visible picture is plausible).
bool imageAreaConsistent(const cv::RotRect& seed, const std::array<double, 4>& g, double mmpp) {
    const double wmm = seed.w * mmpp, hmm = seed.h * mmpp;
    for (const FilmType& t : builtinFilmTypes()) {
        const auto ub = uprightBorders(t);
        for (int o = 0; o < 4; ++o) {
            const double iw = (o & 1) ? t.imageHeightMm : t.imageWidthMm,
                         ih = (o & 1) ? t.imageWidthMm : t.imageHeightMm;
            if (std::abs(wmm - iw) > 2.5 || std::abs(hmm - ih) > 2.5) continue;
            bool ok = true;
            for (int i = 0; i < 4 && ok; ++i) {
                const double b = ub[((i - o) % 4 + 4) % 4];
                ok = std::abs(g[i] * mmpp - b) <= std::max(1.5, 0.3 * b);
            }
            if (ok) return true;
        }
    }
    return false;
}

cv::RotRect growRect(const cv::RotRect& r, const std::array<double, 4>& g) {
    const Vec2 u{std::cos(r.angle), std::sin(r.angle)}, v{-std::sin(r.angle), std::cos(r.angle)};
    cv::RotRect o = r;
    o.w = r.w + g[1] + g[3];
    o.h = r.h + g[0] + g[2];
    o.c = r.c + u * ((g[1] - g[3]) / 2) + v * ((g[2] - g[0]) / 2);
    return o;
}

/// A candidate cut by the scan border may have absorbed a non-paper band between the print and the border
/// (a soft shade beyond the print that the border cuts off: weak foreground joined to the paper). Stage B
/// looks only ≈ 2 mm inside the outline and cannot reach the paper there (W-11, #69). For each side lying on
/// the scan border, the line-averaged colour from the side inward is compared with the frame colour of the
/// sides not on the border (mean of their 1–3 mm bands, which must agree within ΔE 6); when the side starts
/// with a band of another colour (ΔE > 4 for 0.5 mm) and the frame colour begins within 6 mm (ΔE below
/// max(2.5, half the band's) for 1 mm), the side moves inward to 0.5 mm short of that point — only if the
/// rectangle still is a card. Sides whose band is already frame coloured (paper continuing past the border)
/// are left alone.
void trimBorderBand(const LabImage& lab, Candidate& c, double mmpp, const SizeTol& tol) {
    using Col = std::array<double, 3>;
    auto dE = [](const Col& a, const Col& b) {
        const double x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
        return std::sqrt(x * x + y * y + z * z);
    };
    const cv::RotRect r = c.rect;
    const double W = static_cast<double>(lab.w), H = static_cast<double>(lab.h);
    const RectToProxy toProxy(r);
    auto pointAt = [&](int side, double along, double depth) { return toProxy.inFrom(side, along, depth); };
    auto inScan = [&](Vec2 p) { return p.x >= 0 && p.y >= 0 && p.x <= W && p.y <= H; };
    const int maxD = static_cast<int>(6.0 / mmpp);
    std::array<std::vector<Col>, 4> prof;
    std::array<bool, 4> onBorder{};
    for (int side = 0; side < 4; ++side) {
        const double len = (side == 0 || side == 2) ? r.w : r.h;
        const double a0 = 0.2 * len, a1 = 0.8 * len;
        int near = 0, total = 0;
        for (double a = a0; a <= a1; a += 1.0) {
            const Vec2 p = pointAt(side, a, 0);
            ++total;
            if (p.x < 2 || p.y < 2 || p.x > W - 2 || p.y > H - 2) ++near;
        }
        onBorder[side] = total > 0 && near >= 0.25 * total;
        for (int d = 0; d <= maxD; ++d) {
            Col acc{0, 0, 0};
            int n = 0;
            for (double a = a0; a <= a1; a += 1.0) {
                const Vec2 p = pointAt(side, a, d + 0.5);
                if (!inScan(p)) continue;
                float v[3];
                detail::sampleLab(lab, p, v);
                for (int q = 0; q < 3; ++q)
                    acc[q] += v[q];
                ++n;
            }
            if (n < 0.2 * total || n == 0) {
                prof[side].push_back({std::nan(""), 0, 0});
                continue;
            }
            prof[side].push_back({acc[0] / n, acc[1] / n, acc[2] / n});
        }
    }
    const int b0 = static_cast<int>(1.0 / mmpp), b1 = static_cast<int>(3.0 / mmpp);
    std::vector<Col> refs;
    for (int side = 0; side < 4; ++side) {
        if (onBorder[side]) continue;
        Col m{0, 0, 0};
        int n = 0;
        for (int d = b0; d <= b1 && d < static_cast<int>(prof[side].size()); ++d) {
            if (std::isnan(prof[side][d][0])) continue;
            for (int q = 0; q < 3; ++q)
                m[q] += prof[side][d][q];
            ++n;
        }
        if (n == 0) continue;
        for (int q = 0; q < 3; ++q)
            m[q] /= n;
        refs.push_back(m);
    }
    if (refs.empty()) return;
    for (size_t i = 0; i < refs.size(); ++i)
        for (size_t j = i + 1; j < refs.size(); ++j)
            if (dE(refs[i], refs[j]) > 6.0) return; // frame colour not uniform: no reference
    Col F{0, 0, 0};
    for (const Col& m : refs)
        for (int q = 0; q < 3; ++q)
            F[q] += m[q] / static_cast<double>(refs.size());
    const int run = std::max(2, static_cast<int>(1.0 / mmpp));
    const int start = std::max(1, static_cast<int>(0.5 / mmpp));
    std::array<double, 4> trim{0, 0, 0, 0};
    for (int side = 0; side < 4; ++side) {
        if (!onBorder[side]) continue;
        const auto& P = prof[side];
        // first depth inside the scan (the side may run beyond the border)
        int first = 0;
        while (first < static_cast<int>(P.size()) && std::isnan(P[first][0]))
            ++first;
        if (first > static_cast<int>(1.0 / mmpp)) continue;
        bool band = true; // the side starts with a band that is not frame coloured
        for (int d = first; d < first + start && band; ++d)
            band = d < static_cast<int>(P.size()) && !std::isnan(P[d][0]) && dE(P[d], F) > 4.0;
        if (!band) continue;
        const double match = std::max(2.5, 0.5 * dE(P[first], F));
        for (int d = first + start; d + run < static_cast<int>(P.size()); ++d) {
            bool frame = true;
            for (int k = d; k < d + run && frame; ++k)
                frame = !std::isnan(P[k][0]) && dE(P[k], F) < match;
            if (!frame) continue;
            // 0.5 mm short of the frame colour: the paper edge (often a darker line) stays outside; stage B
            // finds it from there
            trim[side] = std::max(0.0, d - 0.5 / mmpp);
            break;
        }
    }
    if (trim == std::array<double, 4>{0, 0, 0, 0}) return;
    std::array<double, 4> grow;
    for (int i = 0; i < 4; ++i)
        grow[i] = -trim[i];
    const cv::RotRect t = growRect(r, grow);
    if (matchesAnyCard(t, mmpp, tol)) c.rect = t;
}

double maxBorderMm() {
    double m = 0;
    for (const FilmType& t : builtinFilmTypes()) {
        const auto ub = uprightBorders(t);
        m = std::max(m, *std::max_element(ub.begin(), ub.end()));
    }
    return m;
}

/// True when the scan itself has the size of one card (± a few mm): the user cropped one print in the
/// scanner software.
bool scanIsOneCard(double wmm, double hmm) {
    for (const FilmType& t : builtinFilmTypes())
        for (int o = 0; o < 2; ++o) {
            const double W = o ? t.heightMm : t.widthMm, H = o ? t.widthMm : t.heightMm;
            if (wmm >= W - 8 && wmm <= W + 12 && hmm >= H - 8 && hmm <= H + 12) return true;
        }
    return false;
}

/// #131 (Mac: Instax Square and Scott's 0018 shown with a 5-8 % white margin, no tag): a wide even margin
/// around a single print whose frame hardly differs from it, so the print is no object of its own. Per side
/// (top, right, bottom, left; proxy px): the band at the border keeps one colour up to a step of at least 2
/// (ΔE) into another colour that is even along the side 1-2 mm further in (a frame, not the picture). All
/// four sides must have such a step at least 1 mm and within 15 % of the scan's short side, the four margins
/// one colour and the four frames one colour; otherwise all are 0.
std::array<double, 4> wideScanMargins(const LabImage& lab, double mmpp) {
    std::array<double, 4> none{0, 0, 0, 0}, out{};
    using Col = std::array<double, 3>;
    const auto dE = [](const Col& a, const Col& b) {
        const double x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
        return std::sqrt(x * x + y * y + z * z);
    };
    const double mm = 1.0 / mmpp;
    const int maxD = static_cast<int>(0.15 * static_cast<double>(std::min(lab.w, lab.h)) + 2.0 * mm);
    std::array<Col, 4> margin{}, frame{};
    for (int side = 0; side < 4; ++side) {
        const bool horiz = side == 0 || side == 2;
        const int64_t len = horiz ? lab.w : lab.h;
        std::vector<Col> P;
        std::vector<double> spread; // standard deviation of L along the side
        for (int d = 0; d < maxD; ++d) {
            double acc[3] = {0, 0, 0}, l2 = 0;
            int n = 0;
            for (int64_t k = len / 5; k < len * 4 / 5; k += 2) {
                const int64_t x = side == 1 ? lab.w - 1 - d : side == 3 ? d : k;
                const int64_t y = side == 0 ? d : side == 2 ? lab.h - 1 - d : k;
                if (x < 0 || y < 0 || x >= lab.w || y >= lab.h) continue;
                const float* c = lab.at(x, y);
                for (int q = 0; q < 3; ++q)
                    acc[q] += c[q];
                l2 += static_cast<double>(c[0]) * c[0];
                ++n;
            }
            if (n == 0) return none;
            const Col m{acc[0] / n, acc[1] / n, acc[2] / n};
            P.push_back(m);
            spread.push_back(std::sqrt(std::max(0.0, l2 / n - m[0] * m[0])));
        }
        const int lead = std::max(2, static_cast<int>(0.5 * mm));
        if (static_cast<int>(P.size()) < lead + static_cast<int>(2.0 * mm)) return none;
        Col M{0, 0, 0};
        for (int d = 0; d < lead; ++d)
            for (int q = 0; q < 3; ++q)
                M[q] += P[static_cast<size_t>(d)][q] / lead;
        // the first depth from which the colour stays at least 2 away from the margin for 0.5 mm
        const int hold = std::max(2, static_cast<int>(0.5 * mm));
        int d0 = -1;
        for (int d = lead; d + hold + static_cast<int>(2.0 * mm) < static_cast<int>(P.size()); ++d) {
            bool away = true;
            for (int k = 0; k <= hold && away; ++k)
                away = dE(P[static_cast<size_t>(d + k)], M) >= 2.0;
            if (away) {
                d0 = d;
                break;
            }
        }
        if (d0 < 0) return none;
        Col F{0, 0, 0};
        double sp = 0;
        int nf = 0;
        for (int d = d0 + static_cast<int>(mm); d < d0 + static_cast<int>(2.0 * mm); ++d, ++nf) {
            for (int q = 0; q < 3; ++q)
                F[q] += P[static_cast<size_t>(d)][q];
            sp = std::max(sp, spread[static_cast<size_t>(d)]);
        }
        if (nf == 0) return none;
        for (int q = 0; q < 3; ++q)
            F[q] /= nf;
        const double step = dE(M, F);
        if (step < 2.0 || sp > 0.5 * step + 2.0) return none; // no step, or the picture rather than a frame
        int d = std::max(1, d0 - hold);
        while (d < d0 + hold && dE(P[static_cast<size_t>(d)], M) < 0.5 * step)
            ++d;
        // #135 (polaroid_23 at 815 x 1000 px, filling the file): a sliver of 1-4 px at the scanner's edge is
        // no margin; the print is then not "filling the scan" and its sides were refined out past the file
        if (d < mm) return none;
        out[side] = static_cast<double>(d);
        margin[side] = M;
        frame[side] = F;
    }
    for (int a = 0; a < 4; ++a)
        for (int b = a + 1; b < 4; ++b)
            if (dE(margin[a], margin[b]) > 6.0 || dE(frame[a], frame[b]) > 8.0) return none;
    return out;
}

/// Thin background margins along the scan border of a single-print scan (proxy px per side: top, right,
/// bottom, left). A margin is a band at the border whose colour differs from the frame band 3–4 mm inside
/// and that ends within 3 mm. A band coloured like another side's frame band is frame, not background: on a
/// print with thin side borders (an Instax Mini cropped in the scanner, ≈ 3 mm) the band 3–4 mm inside is
/// already the picture, and the whole border would otherwise be trimmed off the outer (BUG-MAC-1).
std::array<double, 4> scanMargins(const LabImage& lab, double mmpp) {
    std::array<double, 4> out{0, 0, 0, 0};
    const double mm = 1.0 / mmpp;
    const int maxD = static_cast<int>(4.0 * mm);
    using Col = std::array<double, 3>;
    auto dE = [](const Col& a, const Col& b) {
        const double x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
        return std::sqrt(x * x + y * y + z * z);
    };
    std::array<Col, 4> frame{}, margin{};
    std::array<bool, 4> measured{false, false, false, false};
    for (int side = 0; side < 4; ++side) {
        const bool horiz = side == 0 || side == 2;
        const int64_t len = horiz ? lab.w : lab.h;
        std::vector<Col> P;
        for (int d = 0; d < maxD; ++d) {
            double acc[3] = {0, 0, 0};
            int n = 0;
            for (int64_t k = len / 5; k < len * 4 / 5; k += 2) {
                int64_t x = 0, y = 0;
                switch (side) {
                case 0:
                    x = k;
                    y = d;
                    break;
                case 1:
                    x = lab.w - 1 - d;
                    y = k;
                    break;
                case 2:
                    x = k;
                    y = lab.h - 1 - d;
                    break;
                default:
                    x = d;
                    y = k;
                    break;
                }
                if (x < 0 || y < 0 || x >= lab.w || y >= lab.h) continue;
                const float* c = lab.at(x, y);
                for (int q = 0; q < 3; ++q)
                    acc[q] += c[q];
                ++n;
            }
            if (n == 0) break;
            P.push_back({acc[0] / n, acc[1] / n, acc[2] / n});
        }
        if (P.size() < static_cast<size_t>(3.5 * mm)) continue;
        Col F{0, 0, 0};
        int nf = 0;
        for (size_t d = static_cast<size_t>(3.0 * mm); d < P.size(); ++d, ++nf)
            for (int q = 0; q < 3; ++q)
                F[q] += P[d][q];
        for (int q = 0; q < 3; ++q)
            F[q] /= std::max(1, nf);
        frame[side] = F;
        measured[side] = true;
        const double edge = dE(P[0], F);
        if (edge < 6.0) continue; // the border is frame coloured: no margin
        for (size_t d = 1; d < static_cast<size_t>(3.0 * mm); ++d)
            if (dE(P[d], F) < 0.5 * edge && (d + 1 >= P.size() || dE(P[d + 1], F) < 0.5 * edge)) {
                out[side] = static_cast<double>(d);
                Col m{0, 0, 0};
                for (size_t k = 0; k < d; ++k)
                    for (int q = 0; q < 3; ++q)
                        m[q] += P[k][q] / static_cast<double>(d);
                margin[side] = m;
                break;
            }
    }
    for (int side = 0; side < 4; ++side) {
        if (out[side] <= 0) continue;
        for (int other = 0; other < 4; ++other)
            if (other != side && measured[other] && dE(margin[side], frame[other]) < 6.0) out[side] = 0;
    }
    return out;
}

DetectedItem toItem(const Candidate& c, int scale, double mmpp) {
    DetectedItem it;
    const double s = static_cast<double>(scale);
    const Quad pq = c.rect.quad();
    std::array<Vec2, 4> sq;
    for (int i = 0; i < 4; ++i)
        sq[i] = pq.p[i] * s;
    it.outer = Shape::fromQuad(normalizeQuad(sq));
    // inner: local → proxy → scan
    const Mat3 localToProxyM = Mat3::translate(c.rect.c.x, c.rect.c.y) * Mat3::rotate(c.rect.angle) *
                               Mat3::translate(-c.rect.w / 2, -c.rect.h / 2);
    it.inner = transformShape(c.innerLocal, Mat3::scale(s, s) * localToProxyM);
    if (c.type) {
        it.filmTypeId = c.type->id;
        it.cornerRadiusPx = c.type->cornerRadiusMm / mmpp * s;
    }
    it.upright = (4 - c.quarterTurns) % 4;
    it.innerConfidence = c.innerConf;
    it.reasons = c.reasons;
    return it;
}

void orderReading(std::vector<DetectedItem>& items) {
    if (items.empty()) return;
    std::vector<double> hs;
    for (auto& it : items)
        hs.push_back(boundsOf(it.outer).height());
    const double tol = 0.5 * cv::median(hs);
    std::sort(items.begin(), items.end(), [](const DetectedItem& a, const DetectedItem& b) {
        return centroid(a.outer).y < centroid(b.outer).y;
    });
    std::vector<std::vector<DetectedItem>> rows;
    double rowY = 0;
    for (auto& it : items) {
        const double y = centroid(it.outer).y;
        if (rows.empty() || std::abs(y - rowY) > tol) {
            rows.emplace_back();
            rowY = y;
        }
        rows.back().push_back(it);
        double sum = 0;
        for (auto& r : rows.back())
            sum += centroid(r.outer).y;
        rowY = sum / rows.back().size();
    }
    items.clear();
    for (auto& r : rows) {
        std::sort(r.begin(), r.end(), [](const DetectedItem& a, const DetectedItem& b) {
            return centroid(a.outer).x < centroid(b.outer).x;
        });
        for (auto& it : r)
            items.push_back(it);
    }
}

double elapsed(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

} // namespace

/// U155: a scan's shade may be as wide as 3 mm and count as a part of the print in the pass. The profiles of
/// such a side begin so far out that their inner end, which stands for the paper, hardly reaches it: a part
/// of them finds the paper's edge, the others the shade's own steps, and the points spread. Such a side is
/// measured once more, with profiles from 2 mm inside the innermost of those steps to 3.5 mm outside it,
/// which is past any shade. What they see is taken over when it is the better measurement: most profiles see
/// an edge, and their points lie closer together.
static Status lookAgainInsideTheShade(ImageSource& src, std::vector<DetectedItem>& items, double dpi,
                                      int proxyScale, double safetyPx,
                                      std::vector<detail::RefineStats>& stats,
                                      const std::vector<std::array<bool, 4>>& locked,
                                      const CancelToken& cancel) {
    const double pxPerMm = dpi / 25.4;
    if (4 * proxyScale + 16 > 1.5 * pxPerMm) return {}; // the first look reached past the shade
    const auto sidesOf = [](const Quad& q) {
        std::array<Line, 4> sides;
        for (size_t s = 0; s < 4; ++s)
            sides[s] = {q.p[s], normalized(q.p[(s + 1) % 4] - q.p[s])};
        return sides;
    };
    const auto outlineOf = [](const std::array<Line, 4>& sides) -> std::optional<Shape> {
        std::array<Vec2, 4> corners;
        for (size_t s = 0; s < 4; ++s) {
            const auto c = intersect(sides[(s + 3) % 4], sides[s]);
            if (!c) return std::nullopt;
            corners[s] = *c;
        }
        const Shape shape = Shape::fromQuad(normalizeQuad(corners));
        return isValid(shape) ? std::optional(shape) : std::nullopt;
    };
    const auto spread = [&](const detail::RefineStats::Side& side) {
        return side.beganFarOut >= 0.1 && (side.sigma > 0.15 * pxPerMm || side.shift > 0.3 * pxPerMm);
    };
    std::vector<size_t> which;
    std::vector<DetectedItem> again;
    std::vector<std::array<bool, 4>> notThese;
    for (size_t i = 0; i < items.size(); ++i) {
        auto sides = sidesOf(items[i].outer.quad);
        std::array<bool, 4> leave{true, true, true, true};
        for (size_t s = 0; s < 4; ++s) {
            const auto& side = stats[i].side[s];
            if (locked[i][s] || !stats[i].sideMeasured[s] || !spread(side)) continue;
            leave[s] = false;
            sides[s] = {side.line.p + perp(side.line.d) * side.innerStep, side.line.d};
        }
        if (leave == std::array<bool, 4>{true, true, true, true}) continue;
        const auto outline = outlineOf(sides);
        if (!outline) continue;
        which.push_back(i);
        again.push_back(items[i]);
        again.back().outer = *outline;
        notThese.push_back(leave);
    }
    if (which.empty()) return {};
    std::vector<detail::RefineStats> st(again.size());
    const detail::ProfileSpanMm span{3.5, 2.0};
    FK_TRY(detail::refineItems(src, again, std::vector<double>(again.size(), dpi), proxyScale, safetyPx, st,
                               cancel, {}, &notThese, false, 0, false, false, &span));
    for (size_t k = 0; k < which.size(); ++k) {
        DetectedItem& item = items[which[k]];
        detail::RefineStats& stat = stats[which[k]];
        const auto was = sidesOf(item.outer.quad), found = sidesOf(again[k].outer.quad);
        auto sides = was;
        auto measured = stat.side;
        for (size_t s = 0; s < 4; ++s) {
            const auto &before = stat.side[s], &now = st[k].side[s];
            if (notThese[k][s] || !st[k].sideMeasured[s] || now.seen < 0.8 || now.sigma > before.sigma ||
                std::abs(cross(before.line.d, now.line.d)) > 0.05 || dot(was[s].d, found[s].d) < 0.9)
                continue;
            sides[s] = found[s];
            measured[s] = now;
        }
        const auto outline = outlineOf(sides);
        if (!outline) continue;
        for (size_t s = 0; s < 4; ++s)
            item.refineOffsetPx[s] -=
                signedDistance(was[s], (outline->quad.p[s] + outline->quad.p[(s + 1) % 4]) * 0.5);
        item.outer = *outline;
        stat.side = measured;
        stat.residualSigma = 0;
        for (size_t s = 0; s < 4; ++s)
            if (stat.sideMeasured[s]) stat.residualSigma = std::max(stat.residualSigma, stat.side[s].sigma);
    }
    return {};
}

namespace {
/// How the ground was read: only one way, or the narrower of two ways, which may be the wrong one, or the
/// wider one because much of the file's border stands out from the narrower (`wideForTheBorder`).
/// U110: `wideSettled` is `wideForTheBorder` whose narrower range was calm only after more rounds.
enum class Ground { plain, narrow, narrowUnclear, wideForTheBorder, wideWithReserve, wideSettled };
/// The part of stage A that does not depend on the resolution (#95: computed once for every guess).
enum class OneGround { no, unclear, yes }; ///< see isTheWholeGround
/// U100: what stage A makes of a proxy however its ground is read: the Lab image, the ground's two models
/// and whether the narrow one is the whole ground. A scan that leaves things out is read up to five times
/// (the reserve readings of #180, the low strong limit of #181), then by the search at any angle and by
/// the checks at the outlines' scale, and each of them made these again: 7 Lab images for one noisy scan
/// of four prints. Kept only as long as the proxy it was made from is the one being read: stage A starts
/// anew when it is handed what was made from another proxy.
struct ProxyGround {
    const Proxy* of = nullptr; ///< the proxy the rest was made from
    std::shared_ptr<const LabImage> lab;
    std::optional<Background> wide, strict; ///< modelBackground(lab) and modelBackground(lab, 6.0)
    std::optional<OneGround> one;           ///< isTheWholeGround(lab, *strict)
    bool settled = false;                   ///< U110: `strict` shows a calm ground only since it was settled
    bool calm = false; ///< U111: the last reading had one calm ground, and none asked for the narrow model
};
struct StageA {
    std::shared_ptr<const LabImage> lab; ///< U100: shared with the other readings of its proxy
    Background bg;
    Ground ground = Ground::plain;
    cv::ImageF dist{0, 0};
    double thr = 0, thrWeak = 0;
    /// U083: dist > thr and dist > thrWeak per pixel, the masks every pass starts from (U091: as bits)
    cv::BitMask strong, weak;
    /// #97: foreground found by sharpness instead of by difference from the background (composed shots)
    std::optional<cv::Mask> sharpMask;
    /// U095: which finder of the search for one card (sharpCardFallback) found no card in `lab`. A finder
    /// reads `lab` alone, so a later call with this stage A would find none again and does not look.
    struct CardSearch {
        bool noSharpCard = false, noBrightCard = false; ///< findSharpCard, findBrightCard
    };
    CardSearch cards;
};
StageA stageA(const Proxy& proxy, const DetectParams& params, ProxyGround* seen = nullptr);
/// What the pass of one guess of the resolution hands back beside its result.
struct GuessNotes {
    int cardShapedLeft = 0;       ///< #178: rectangles of a card's shape that the guess leaves as no card
    bool pictureFollowed = false; ///< U119: a side of a print's picture is not where its film type has it
};
Result<DetectionResult> detectWithDpi(ImageSource& src, const Proxy& proxy, const DetectParams& params,
                                      const CancelToken& cancel, const ProgressFn& progress,
                                      const StageA* pre = nullptr, bool scaleProbe = false,
                                      bool keepScale = false, GuessNotes* notes = nullptr);

/// #95 (Windows test, 2026-12-18): phones, WeChat and many exports tag 72 or 96 dpi (or nothing). Such a tag
/// cannot be a scan's resolution when it is low or makes the scan larger than an A3 flatbed. Neither can the
/// scanner's tag on a small copy, when it makes the whole file smaller than the picture of the smallest card
/// (46 x 62 mm, #167).
bool dpiTagTrusted(const ImageInfo& info) {
    if (info.dpiX <= 0) return false;
    const double longMm = static_cast<double>(std::max(info.width, info.height)) * 25.4 / info.dpiX;
    return info.dpiX >= 150 && longMm <= 450 && longMm >= 60;
}

/// A guess backed only by prints in which no picture area was found
bool weakEvidence(const DetectionResult& r) {
    bool any = false;
    for (const auto& it : r.items) {
        const auto has = [&](const char* x) {
            return std::find(it.reasons.begin(), it.reasons.end(), x) != it.reasons.end();
        };
        if (it.filmTypeId.empty() || has("frame_not_visible") || has("size_implausible") ||
            has("print_fills_scan"))
            continue;
        if (!has("inner_prior_fallback")) return false;
        any = true;
    }
    return any;
}

/// Evidence that a resolution guess is right: the summed confidence of prints whose frame was found and whose
/// size fits a film type.
bool countsAsEvidence(const DetectedItem& it) {
    const auto has = [&](const char* x) {
        return std::find(it.reasons.begin(), it.reasons.end(), x) != it.reasons.end();
    };
    if (it.filmTypeId.empty() || has("frame_not_visible") || has("size_implausible")) return false;
    // #99: "the whole scan is one print" is the fallback of every card-sized guess, not evidence for it
    return !has("print_fills_scan");
}
double probeScore(const DetectionResult& r) {
    double s = 0;
    for (const auto& it : r.items)
        if (countsAsEvidence(it)) s += it.confidence;
    return s;
}
} // namespace

namespace detail {
bool scaleIsGuessed(const ImageInfo& info, size_t things) {
    return things >= 2 && !dpiTagTrusted(info);
}

double evidenceAgainst(const DetectionResult& d, const DetectionResult& against) {
    const auto split = [](const DetectedItem& it) {
        return std::find(it.reasons.begin(), it.reasons.end(), "touching_split") != it.reasons.end();
    };
    double sum = probeScore(d);
    for (const DetectedItem& whole : against.items) {
        if (split(whole) || !countsAsEvidence(whole)) continue;
        double halves = 0;
        int n = 0;
        for (const DetectedItem& it : d.items)
            if (split(it) && countsAsEvidence(it) && contains(whole.outer, centroid(it.outer))) {
                halves += it.confidence;
                ++n;
            }
        if (n >= 2) sum -= halves;
    }
    return sum;
}

bool showsTheSame(const DetectionResult& a, const DetectionResult& b) {
    return std::equal(a.items.begin(), a.items.end(), b.items.begin(), b.items.end(),
                      [](const DetectedItem& x, const DetectedItem& y) {
                          const double side = std::sqrt(area(y.outer));
                          return x.filmTypeId == y.filmTypeId &&
                                 std::abs(x.confidence - y.confidence) < 0.02 &&
                                 norm(centroid(x.outer) - centroid(y.outer)) < 0.01 * side &&
                                 std::abs(std::sqrt(area(x.outer)) - side) < 0.01 * side;
                      });
}
bool showsMoreAndLosesNothing(const DetectionResult& d, const DetectionResult& than) {
    // (a print that fills the file does not count as evidence: here it does)
    const bool wholeFile =
        than.items.size() == 1 &&
        std::count(than.items[0].reasons.begin(), than.items[0].reasons.end(), "print_fills_scan") > 0;
    if (wholeFile && d.items.size() < 2) return false;
    const double before = wholeFile ? than.items[0].confidence : evidenceAgainst(than, d);
    if (evidenceAgainst(d, than) < before + 0.2) return false;
    return std::all_of(than.items.begin(), than.items.end(), [&](const DetectedItem& it) {
        return !countsAsEvidence(it) ||
               std::any_of(d.items.begin(), d.items.end(), [&](const DetectedItem& other) {
                   return contains(other.outer, centroid(it.outer)) ||
                          contains(it.outer, centroid(other.outer));
               });
    });
}
void keepPrintsGoneInAThing(DetectionResult& taken, const DetectionResult& left) {
    std::vector<DetectedItem> kept;
    for (const DetectedItem& it : left.items) {
        if (!countsAsEvidence(it) || it.confidence < 0.4) continue;
        const Vec2 middle = centroid(it.outer);
        double surest = 0;
        bool stays = false;
        for (const DetectedItem& other : taken.items) {
            if (other.filmTypeId.empty()) continue;
            stays = stays || contains(other.outer, middle) || contains(it.outer, centroid(other.outer));
            if (other.filmTypeId == it.filmTypeId) surest = std::max(surest, other.confidence);
        }
        if (stays) continue;
        std::erase_if(taken.items, [&](const DetectedItem& other) {
            return contains(other.outer, middle) || contains(it.outer, centroid(other.outer));
        });
        kept.push_back(it);
        // (its type is no surer than in the reading that was taken)
        if (surest > 0 && kept.back().confidence > surest) {
            kept.back().confidence = surest;
            if (surest < 0.8) kept.back().reasons.emplace_back("film_type_uncertain");
        }
    }
    if (kept.empty()) return;
    taken.items.insert(taken.items.end(), std::make_move_iterator(kept.begin()),
                       std::make_move_iterator(kept.end()));
    orderReading(taken.items);
}
double tellingTag(const ImageInfo& info) {
    if (info.dpiX <= 0 || dpiTagTrusted(info)) return 0;
    if (std::abs(info.dpiX - 72.0) < 0.5 || std::abs(info.dpiX - 96.0) < 0.5) return 0;
    const double longMm = static_cast<double>(std::max(info.width, info.height)) * 25.4 / info.dpiX;
    return longMm >= 60 && longMm <= 450 ? info.dpiX : 0;
}
namespace {
constexpr double kNearTheTag = 0.10, kFarFromTheTag = 0.20;
double offTheTag(double tagDpi, double dpi) {
    return std::abs(dpi / tagDpi - 1.0);
}
} // namespace
bool farFromTheTag(double tagDpi, double dpi) {
    return tagDpi > 0 && dpi > 0 && offTheTag(tagDpi, dpi) > kFarFromTheTag;
}
int tagBetweenGuesses(double tagDpi, double bestDpi, double bestWhole, double dpi, double whole) {
    if (tagDpi <= 0 || bestDpi <= 0 || dpi <= 0) return 0;
    constexpr double kClearly = 0.25;
    const auto near = [&](double d, double w) { return w > 0 && offTheTag(tagDpi, d) <= kNearTheTag; };
    const auto away = [&](double d) { return offTheTag(tagDpi, d) > kNearTheTag; };
    if (near(bestDpi, bestWhole) && away(dpi)) return whole >= bestWhole + kClearly ? 0 : -1;
    if (near(dpi, whole) && away(bestDpi)) return bestWhole >= whole + kClearly ? 0 : +1;
    return 0;
}
void doubtTypesFarFromTheTag(DetectionResult& r, double tagDpi) {
    if (!farFromTheTag(tagDpi, r.dpiUsed)) return;
    const auto says = [](const DetectedItem& it, const char* x) {
        return std::find(it.reasons.begin(), it.reasons.end(), x) != it.reasons.end();
    };
    if (std::any_of(r.items.begin(), r.items.end(), [&](const DetectedItem& it) {
            return !it.filmTypeId.empty() && it.confidence >= 0.8 && !says(it, "touches_scan_edge") &&
                   !says(it, "print_fills_scan");
        }))
        return;
    for (DetectedItem& it : r.items) {
        if (it.filmTypeId.empty() || it.confidence <= 0.7) continue;
        it.confidence = 0.7;
        if (!says(it, "film_type_uncertain")) it.reasons.emplace_back("film_type_uncertain");
    }
}
} // namespace detail

namespace {
/// `pre` is stage A of this proxy. `tagPass`, when given, is the result of the pass at the file's own tag
/// with the same parameters: the search falls back to that pass and takes it instead of running it again.
Result<DetectionResult> detectMeasured(ImageSource& src, const Proxy& proxy, const DetectParams& params,
                                       const CancelToken& cancel, const ProgressFn& progress,
                                       const StageA& pre, const DetectionResult* tagPass);

/// #96 (real decoys, testdata/real-2026-12): without a trusted resolution, a thing of no film type and of no
/// print's size whose edge is weak or does not fit a card's outline is not a print (phone and film photos of
/// trees, rooms, the sea). A print with an invisible frame inside the scan stays, and so does one cut by the
/// scan's edge whose edge is clear.
void dropUnsizedThings(DetectionResult& r) {
    const auto unsized = [](const DetectedItem& it) {
        const auto has = [&](const char* x) {
            return std::find(it.reasons.begin(), it.reasons.end(), x) != it.reasons.end();
        };
        const bool invisibleFrameInside = has("frame_not_visible") && !has("touches_scan_edge");
        return it.filmTypeId.empty() && has("size_implausible") &&
               (has("low_contrast") || has("refine_residual")) && !invisibleFrameInside;
    };
    const size_t before = r.items.size();
    r.items.erase(std::remove_if(r.items.begin(), r.items.end(), unsized), r.items.end());
    if (before && r.items.empty() &&
        std::find(r.warnings.begin(), r.warnings.end(), "no_prints_found") == r.warnings.end())
        r.warnings.push_back("no_prints_found");
    if (r.items.size() != before)
        r.warnings.erase(
            std::remove_if(r.warnings.begin(), r.warnings.end(),
                           [](const std::string& x) { return x.rfind("possible_missed", 0) == 0; }),
            r.warnings.end());
}
} // namespace

namespace {
/// #97: the print's outline from the steepest step of lightness across each side of a first guess. The
/// guess comes from blurred detail, which spills over the print's edge into drop shadows; the print's own
/// edge is the sharpest step near it. `brightInside`: only steps up into the guess count (#131: a bright card
/// on a narrow strip of dark ground; the step from the strip to a white margin behind it is the steeper one).
std::optional<Quad> snapToSteps(const cv::ImageF& L, const cv::RotRect& guess, bool brightInside) {
    const auto sample = [&](Vec2 p) {
        const double x = std::clamp(p.x - 0.5, 0.0, static_cast<double>(L.w - 1));
        const double y = std::clamp(p.y - 0.5, 0.0, static_cast<double>(L.h - 1));
        const int64_t x0 = std::min<int64_t>(static_cast<int64_t>(x), L.w - 2);
        const int64_t y0 = std::min<int64_t>(static_cast<int64_t>(y), L.h - 2);
        const double fx = x - static_cast<double>(x0), fy = y - static_cast<double>(y0);
        return (1 - fy) * ((1 - fx) * L.at(x0, y0) + fx * L.at(x0 + 1, y0)) +
               fy * ((1 - fx) * L.at(x0, y0 + 1) + fx * L.at(x0 + 1, y0 + 1));
    };
    const Quad q = guess.quad();
    const double reach = 0.05 * std::min(guess.w, guess.h);
    std::array<Line, 4> lines;
    for (int side = 0; side < 4; ++side) {
        const Vec2 a = q.p[static_cast<size_t>(side)], b = q.p[static_cast<size_t>((side + 1) % 4)];
        Vec2 n = normalized(perp(b - a));
        if (dot(n, (a + b) * 0.5 - guess.c) < 0) n = n * -1.0;
        std::vector<Vec2> pts;
        for (int k = 0; k < 64; ++k) {
            const Vec2 base = a + (b - a) * (0.1 + 0.8 * k / 63.0);
            double bestStep = 0, bestO = 0;
            for (double o = -reach; o <= reach; o += 0.5) {
                const double up = sample(base + n * (o - 1.0)) - sample(base + n * (o + 1.0));
                const double step = brightInside ? up : std::abs(up);
                if (step > bestStep) {
                    bestStep = step;
                    bestO = o;
                }
            }
            if (bestStep > 2.0) pts.push_back(base + n * bestO);
        }
        if (pts.size() < 16) return std::nullopt;
        const auto line = cv::fitLineRobust(pts);
        if (!line) return std::nullopt;
        lines[static_cast<size_t>(side)] = *line;
    }
    Quad out;
    for (int i = 0; i < 4; ++i) {
        const auto c = intersect(lines[static_cast<size_t>((i + 3) % 4)], lines[static_cast<size_t>(i)]);
        if (!c) return std::nullopt;
        out.p[static_cast<size_t>(i)] = *c;
    }
    return out;
}

struct SharpCard {
    cv::Mask mask;                  ///< proxy size
    std::vector<double> dpiGuesses; ///< one per film type whose card has the outline's aspect
};

/// #97 (friend's patterned prints, testdata/real-2026-12): product shots of one print on a blurred, enlarged
/// copy of itself. The background model cannot separate them (the background has the print's colours), but
/// the print is sharp and the background is not: the print is the one sharp, card-shaped area away from the
/// image edges. Scans and phone photos have sharp detail at their edges and are left alone.
std::optional<SharpCard> finishCard(const cv::ImageF& L, const cv::RotRect& guess, int64_t f, int proxyScale,
                                    const LabImage& lab, double aspectTol, bool brightInside);

/// The proxy's lightness reduced to at most 1200 px (factor `f`).
cv::ImageF reducedLightness(const LabImage& lab, int64_t& f) {
    f = std::max<int64_t>(1, (std::max(lab.w, lab.h) + 1199) / 1200);
    const int64_t w = lab.w / f, h = lab.h / f;
    cv::ImageF L(w, h);
    for (int64_t y = 0; y < h; ++y)
        for (int64_t x = 0; x < w; ++x) {
            double sum = 0;
            for (int64_t j = 0; j < f; ++j)
                for (int64_t i = 0; i < f; ++i)
                    sum += lab.at(x * f + i, y * f + j)[0];
            L.at(x, y) = static_cast<float>(sum / static_cast<double>(f * f));
        }
    return L;
}

/// #115: a photo of one print (a camera or phone re-photograph): the print's frame is the brightest large
/// area. Lightness above Otsu's threshold, thin bridges to other bright things (a laptop edge, key labels)
/// opened away, the frame's inside filled; the largest part clear of the image edges that is a rectangle
/// of a card's shape (perspective: aspect within 4 %).
std::optional<SharpCard> findBrightCard(const LabImage& lab, const cv::ImageF& L, int64_t f, int proxyScale) {
    const int64_t w = L.w, h = L.h;
    if (w < 64 || h < 64) return std::nullopt;
    // the frame against a dark background: Otsu's threshold; against a light one (a cloth, a table): Otsu's
    // threshold again among the pixels above the first
    std::vector<float> values(L.v.begin(), L.v.end());
    const double thr1 = cv::otsuThreshold(values, 100.0);
    std::vector<float> upper;
    for (float v : values)
        if (v > thr1) upper.push_back(v);
    std::vector<double> thresholds{std::max(50.0, thr1)};
    if (upper.size() > values.size() / 10)
        thresholds.push_back(std::max(50.0, cv::otsuThreshold(upper, 100.0)));
    const int64_t margin = std::max<int64_t>(2, std::min(w, h) / 100);
    std::optional<SharpCard> best;
    int64_t bestArea = 0;
    for (double thr : thresholds) {
        cv::Mask m(w, h);
        for (size_t i = 0; i < m.v.size(); ++i)
            m.v[i] = L.v[i] > thr ? 1 : 0;
        cv::openMask(m, static_cast<int>(std::max<int64_t>(2, std::min(w, h) / 60)));
        std::vector<int32_t> labels;
        // #131: what reaches the image's edge is not the card. A bright margin all round it goes before gaps
        // and holes are filled: the card on the dark ground inside it would become part of the margin.
        {
            const auto all = cv::connectedComponents(m, labels);
            std::vector<char> atEdge(all.size() + 1, 0);
            for (const auto& c : all)
                atEdge[static_cast<size_t>(c.label)] =
                    c.x0 < margin || c.y0 < margin || c.x1 >= w - margin || c.y1 >= h - margin;
            for (size_t i = 0; i < m.v.size(); ++i)
                if (m.v[i] && atEdge[static_cast<size_t>(labels[i])]) m.v[i] = 0;
        }
        cv::closeMask(m,
                      static_cast<int>(std::max<int64_t>(2, std::min(w, h) / 80))); // a smudge on the frame
        cv::fillHoles(m);
        const auto comps = cv::connectedComponents(m, labels);
        for (const auto& c : comps) {
            if (c.area <= bestArea) continue;
            if (c.x0 < margin || c.y0 < margin || c.x1 >= w - margin || c.y1 >= h - margin) continue;
            const double frac = static_cast<double>(c.area) / static_cast<double>(w * h);
            if (frac < 0.05 || frac > 0.9) continue;
            const cv::RotRect guess = cv::minAreaRect(cv::convexHull(c.boundaryCorners));
            if (static_cast<double>(c.area) < 0.9 * guess.area()) {
                // a frame ring whose inside did not fill (a dark smudge breaks it): its band just inside the
                // rectangle must be this component nearly all round
                const Quad q = guess.quad();
                const double inset = 0.02 * std::min(guess.w, guess.h);
                int hit = 0, n = 0;
                for (size_t i = 0; i < 4; ++i)
                    for (int k = 0; k < 50; ++k) {
                        Vec2 pt = q.p[i] + (q.p[(i + 1) % 4] - q.p[i]) * ((k + 0.5) / 50.0);
                        const Vec2 d = guess.c - pt;
                        const double len = std::hypot(d.x, d.y);
                        if (len > 0) pt = pt + d * (inset / len);
                        const auto px = static_cast<int64_t>(pt.x), py = static_cast<int64_t>(pt.y);
                        ++n;
                        if (px >= 0 && py >= 0 && px < w && py < h &&
                            labels[static_cast<size_t>(py * w + px)] == c.label)
                            ++hit;
                    }
                if (hit < 0.7 * n) continue;
            }
            if (auto card = finishCard(L, guess, f, proxyScale, lab, 0.04, true)) {
                best = std::move(card);
                bestArea = c.area;
            }
        }
        if (best) break;
    }
    return best;
}

std::optional<SharpCard> findSharpCard(const LabImage& lab, const cv::ImageF& L, int64_t f, int proxyScale) {
    const int64_t w = L.w, h = L.h;
    if (w < 64 || h < 64) return std::nullopt;
    const double unit = 1200.0 / static_cast<double>(std::max(w, h)); // sigmas below are for 1200 px
    cv::ImageF fine = L;
    detail::blurApprox(fine, 1.5 / unit);
    for (size_t i = 0; i < fine.v.size(); ++i)
        fine.v[i] = std::abs(L.v[i] - fine.v[i]);
    cv::ImageF detail = fine;
    detail::blurApprox(detail, 6.0 / unit);
    const int64_t band = std::max<int64_t>(2, std::min(w, h) / 20);
    std::vector<double> edge;
    for (int64_t y = 0; y < h; ++y)
        for (int64_t x = 0; x < w; ++x)
            if (x < band || y < band || x >= w - band || y >= h - band) edge.push_back(detail.at(x, y));
    const double edgeLevel = cv::median(edge);
    if (edgeLevel > 0.25) return std::nullopt; // sharp detail at the image edges: not a blurred background
    const double thr = std::max(3.0 * edgeLevel, 0.15);
    cv::Mask m(w, h);
    for (size_t i = 0; i < m.v.size(); ++i)
        m.v[i] = detail.v[i] > thr ? 1 : 0;
    cv::closeMask(m, 2);
    cv::fillHoles(m);
    cv::openMask(m, static_cast<int>(std::max<int64_t>(2, std::min(w, h) / 12))); // picture lines leaking out
    std::vector<int32_t> labels;
    const auto comps = cv::connectedComponents(m, labels);
    const cv::Component* best = nullptr;
    for (const auto& c : comps)
        if (!best || c.area > best->area) best = &c;
    if (!best) return std::nullopt;
    const int64_t margin = std::max<int64_t>(2, std::min(w, h) / 100);
    if (best->x0 < margin || best->y0 < margin || best->x1 >= w - margin || best->y1 >= h - margin)
        return std::nullopt;
    const double frac = static_cast<double>(best->area) / static_cast<double>(w * h);
    if (frac < 0.08 || frac > 0.9) return std::nullopt;
    // The wide blur that bridges the print's flat border also widens it: the outline comes from the fine
    // detail inside the found area, holes filled.
    cv::Mask tight(w, h);
    for (size_t i = 0; i < tight.v.size(); ++i)
        tight.v[i] = labels[i] == best->label && fine.v[i] > thr ? 1 : 0;
    cv::closeMask(tight, 3);
    cv::fillHoles(tight);
    std::vector<int32_t> tightLabels;
    const auto tightComps = cv::connectedComponents(tight, tightLabels);
    const cv::Component* card = nullptr;
    for (const auto& c : tightComps)
        if (!card || c.area > card->area) card = &c;
    if (!card) return std::nullopt;
    const cv::RotRect guess = cv::minAreaRect(cv::convexHull(card->boundaryCorners));
    if (static_cast<double>(card->area) < 0.85 * guess.area()) return std::nullopt;
    return finishCard(L, guess, f, proxyScale, lab, 0.03, false);
}

/// The card outline snapped to its lightness steps, the DPI of every film type of its shape (aspect within
/// `aspectTol`), and its mask at proxy size. `f`: the reduction of `L` from the proxy.
std::optional<SharpCard> finishCard(const cv::ImageF& L, const cv::RotRect& guess, int64_t f, int proxyScale,
                                    const LabImage& lab, double aspectTol, bool brightInside) {
    const auto outline = snapToSteps(L, guess, brightInside);
    if (!outline) return std::nullopt;
    const cv::RotRect r = cv::minAreaRect(cv::convexHull({outline->p.begin(), outline->p.end()}));
    SharpCard out;
    const double shortPx = std::min(r.w, r.h), longPx = std::max(r.w, r.h);
    for (const FilmType& t : builtinFilmTypes()) {
        const double ta = std::min(t.widthMm, t.heightMm), tb = std::max(t.widthMm, t.heightMm);
        if (std::abs((longPx / shortPx) / (tb / ta) - 1.0) > aspectTol) continue;
        const double dpi = longPx * static_cast<double>(f * proxyScale) * 25.4 / tb;
        if (std::none_of(out.dpiGuesses.begin(), out.dpiGuesses.end(),
                         [&](double d) { return std::abs(d / dpi - 1.0) < 0.01; }))
            out.dpiGuesses.push_back(dpi);
    }
    if (out.dpiGuesses.empty()) return std::nullopt;
    Quad proxyQuad;
    for (size_t i = 0; i < 4; ++i)
        proxyQuad.p[i] = outline->p[i] * static_cast<double>(f);
    const Shape shape = Shape::fromQuad(proxyQuad);
    out.mask = cv::Mask(lab.w, lab.h);
    for (int64_t y = 0; y < lab.h; ++y)
        for (int64_t x = 0; x < lab.w; ++x)
            out.mask.at(x, y) = contains(shape, Vec2{x + 0.5, y + 0.5}) ? 1 : 0;
    return out;
}

bool hasTypedPrint(const DetectionResult& r) {
    return std::any_of(r.items.begin(), r.items.end(),
                       [](const DetectedItem& it) { return !it.filmTypeId.empty(); });
}

/// #97: when nothing of a film type was found, look for one sharp print on a blurred background.
/// `sa` is stage A of this proxy; it receives the found print's mask, so it is of no use to other passes
/// after. `type`: the film type that another reading gave, which wins between two that fit as well.
/// `brightOnly`: only the bright card on a dark ground is looked for.
std::optional<Result<DetectionResult>>
sharpCardFallback(ImageSource& src, const Proxy& proxy, const DetectParams& params, const CancelToken& cancel,
                  StageA& sa, const std::string& type = {}, bool brightOnly = false) {
    if (cancel.cancelled()) return Result<DetectionResult>(cancelledError());
    // U095: the lightness both finders work on is reduced once, and a finder that found no card for this
    // stage A does not look again (a file that is one print asks up to four times)
    StageA::CardSearch none;
    StageA::CardSearch& known = detail::g_cardSearchReuse.load(std::memory_order_relaxed) ? sa.cards : none;
    int64_t f = 1;
    std::optional<cv::ImageF> L;
    const auto lightness = [&]() -> const cv::ImageF& {
        if (!L) L = reducedLightness(*sa.lab, f);
        return *L;
    };
    std::optional<SharpCard> card;
    if (!brightOnly && !known.noSharpCard) {
        detail::g_cardSearchWork.sharp.fetch_add(1, std::memory_order_relaxed);
        const cv::ImageF& reduced = lightness(); // first: it sets `f`
        card = findSharpCard(*sa.lab, reduced, f, proxy.scale);
        known.noSharpCard = !card;
        if (card) detail::g_cardSearchWork.sharpFound.fetch_add(1, std::memory_order_relaxed);
    }
    // #115: a re-photographed print
    if (!card && !known.noBrightCard) {
        detail::g_cardSearchWork.bright.fetch_add(1, std::memory_order_relaxed);
        const cv::ImageF& reduced = lightness();
        card = findBrightCard(*sa.lab, reduced, f, proxy.scale);
        known.noBrightCard = !card;
        if (card) detail::g_cardSearchWork.brightFound.fetch_add(1, std::memory_order_relaxed);
    }
    L.reset();
    if (!card) return std::nullopt;
    sa.sharpMask = std::move(card->mask);
    std::vector<double> guesses = std::move(card->dpiGuesses);
    const ImageInfo& info = src.info();
    const bool trusted = dpiTagTrusted(info);
    if (trusted) guesses = {info.dpiX}; // a scanner's resolution: the outline only finds the print
    // a pass without refinement reads the proxy and stage A and writes nothing shared (as the guesses of the
    // measured search, U075), so the guesses run at the same time and are taken in their order
    std::vector<Result<DetectionResult>> passes;
    std::optional<Error> stopped;
    const StageA& fixed = sa;
    detail::inOrderAtOnce(
        guesses.size(), static_cast<size_t>(std::max(1, detail::detectThreads())),
        [&](size_t i) {
            DetectParams p = params;
            p.dpiOverride = guesses[i];
            // the full-resolution edge search follows drop shadows; the found outline is exact
            p.refine = false;
            detail::g_cardSearchWork.passes.fetch_add(1, std::memory_order_relaxed);
            return detectWithDpi(src, proxy, p, cancel, {}, &fixed);
        },
        [&](size_t, Result<DetectionResult>&& r) {
            if (!r && r.error().code == Errc::cancelled) {
                stopped = r.error();
                return true;
            }
            passes.push_back(std::move(r));
            return false;
        });
    if (stopped) return Result<DetectionResult>(*stopped);
    std::optional<Result<DetectionResult>> best;
    for (Result<DetectionResult>& r : passes) {
        if (!r || !hasTypedPrint(*r)) continue;
        // #115: two film types of one card shape (Instax Square and Polaroid 600 are both 1 : 1.2) differ in
        // where the picture sits: the guess whose picture area was found, not placed by the prior, wins a tie
        auto cardScore = [&](const DetectionResult& d) {
            const bool placed = std::any_of(d.items.begin(), d.items.end(), [](const DetectedItem& it) {
                return std::any_of(it.reasons.begin(), it.reasons.end(), [](const std::string& x) {
                    return x == "inner_prior_fallback" || x == "inner_circle_prior" || x == "refine_residual";
                });
            });
            const bool agrees = !type.empty() && d.items.size() == 1 && d.items[0].filmTypeId == type;
            return probeScore(d) - (placed ? 0.05 : 0.0) + (agrees ? 0.02 : 0.0);
        };
        if (!best || cardScore(*r) > cardScore(**best)) best = std::move(r);
    }
    if (!best || trusted) return best;
    auto& w = (*best)->warnings;
    char buf[96];
    if (info.dpiX > 0)
        std::snprintf(buf, sizeof buf, "dpi_untrusted: tagged %.0f, measured %.0f", info.dpiX,
                      (*best)->dpiUsed);
    else
        std::snprintf(buf, sizeof buf, "dpi_measured: %.0f", (*best)->dpiUsed);
    w.push_back(buf);
    return best;
}
} // namespace

namespace {
/// How well a reading shows one print of a film type away from the file's border.
enum class InsideCard {
    no,
    placed, ///< with as much margin on all four sides, its picture area placed by the film type (#131: a
            ///< black-frame print on a white margin, whose dark picture does not show; a white frame around a
            ///< picture that was taken for a card is wider below)
    sure    ///< its picture area found where the type has it
};
InsideCard cardInsideTheFile(const DetectionResult& d, const ImageInfo& info) {
    if (d.items.size() != 1) return InsideCard::no;
    const DetectedItem& it = d.items[0];
    const auto says = [&](const char* x) {
        return std::find(it.reasons.begin(), it.reasons.end(), x) != it.reasons.end();
    };
    if (it.filmTypeId.empty() || says("refine_residual") || says("print_fills_scan")) return InsideCard::no;
    const RectD b = boundsOf(it.outer);
    const auto [least, most] = std::minmax(
        {b.x0, b.y0, static_cast<double>(info.width) - b.x1, static_cast<double>(info.height) - b.y1});
    const double shortSide = static_cast<double>(std::min(info.width, info.height));
    if (least <= 0.01 * shortSide) return InsideCard::no;
    if (it.confidence >= 0.5 && !says("inner_prior_fallback") && !says("inner_circle_prior"))
        return InsideCard::sure;
    return it.confidence >= 0.3 && least > 0.02 * shortSide && most - least < 0.1 * most + 2.0
               ? InsideCard::placed
               : InsideCard::no;
}

Result<DetectionResult> detectEveryPass(ImageSource& src, const Proxy& proxy, const DetectParams& params,
                                        const CancelToken& cancel, const ProgressFn& progress, Ground* ground,
                                        ProxyGround& seen) {
    const ImageInfo& info = src.info();
    if (params.dpiOverride > 0 || params.tmpl) return detectWithDpi(src, proxy, params, cancel, progress);
    // too small for any pass: the one pass says so
    if (proxy.width < 16 || proxy.height < 16) return detectWithDpi(src, proxy, params, cancel, progress);
    // U072: stage A does not depend on the resolution; it is computed once for the pass at the tag, the
    // measured search, the shrunk-scan check and the sharp-print fallback (it was computed for each of them)
    StageA pre = stageA(proxy, params, &seen);
    if (cancel.cancelled()) return cancelledError();
    *ground = pre.ground;
    auto r = dpiTagTrusted(info) ? detectWithDpi(src, proxy, params, cancel, progress, &pre)
                                 : detectMeasured(src, proxy, params, cancel, progress, pre, nullptr);
    if (!r) return r;
    // #110: a scan made smaller in an editor often keeps its scanner's tag. When the tag finds nothing of a
    // film type with some confidence, or only "the whole scan is one print" (a shrunk multi-print scan can be
    // a card's size at the old tag), the measured scale is tried as for an untrusted tag.
    auto surePrints = [](const DetectionResult& d) {
        return std::count_if(d.items.begin(), d.items.end(), [](const DetectedItem& it) {
            return !it.filmTypeId.empty() && it.confidence >= 0.5;
        });
    };
    const auto says = [](const DetectedItem& it, const char* x) {
        return std::find(it.reasons.begin(), it.reasons.end(), x) != it.reasons.end();
    };
    const bool onlyWholeScan = r->items.size() == 1 && says(r->items[0], "print_fills_scan");
    // #138: the same with a frame that hardly shows around nearly the whole scan
    const bool nearlyWholeScan =
        r->items.size() == 1 && says(r->items[0], "low_frame_contrast") &&
        area(r->items[0].outer) > 0.8 * static_cast<double>(info.width) * static_cast<double>(info.height);
    if (dpiTagTrusted(info) && (surePrints(*r) == 0 || onlyWholeScan || nearlyWholeScan)) {
        Result<DetectionResult> m = makeError(Errc::not_found, "No prints found");
        if (surePrints(*r) == 0) {
            // U072: `r` is the pass the search falls back to; it is handed over instead of being run again
            m = detectMeasured(src, proxy, params, cancel, {}, pre, &*r);
        } else {
            // a sure whole-scan print: only a shrunk flatbed scan (A4, US Letter) can be read otherwise; two
            // quick guesses instead of the full search, which would make every scanner-cropped print slow
            const double longPx = static_cast<double>(std::max(info.width, info.height));
            double bestDpi = 0;
            bool several = false; // more than one thing in the scan, whatever its size
            // A4 and US Letter both within the ±6 % the card sizes then correct; then (#138) a sheet of 2 × 2
            // cards cut out of a scan, only when the first guess shows that there are several things
            for (double mm : {290.0, 230.0}) {
                if (mm < 290.0 && (!several || bestDpi > 0)) break;
                DetectParams p = params;
                p.dpiOverride = longPx * 25.4 / mm;
                p.refine = false; // the count decides; the winner is refined below
                auto g = detectWithDpi(src, proxy, p, cancel, {}, &pre);
                if (!g && g.error().code == Errc::cancelled) return g;
                several = several || (g && g->items.size() > 1);
                if (g && surePrints(*g) > surePrints(*r) && (!m || surePrints(*g) > surePrints(*m))) {
                    bestDpi = p.dpiOverride;
                    m = std::move(g);
                }
            }
            if (bestDpi > 0 && params.refine) {
                DetectParams p = params;
                p.dpiOverride = bestDpi;
                m = detectWithDpi(src, proxy, p, cancel, {}, &pre);
            }
        }
        if (!m && m.error().code == Errc::cancelled) return m;
        // only a clean reading replaces the tag's: every print of a film type and sure, and no fewer than
        // the tag found (low-visibility or touching prints at the true scale must keep their flags)
        // #132: "the whole file is one print" does not replace a print of a film type that the tag found as
        // an object of a card's size (a black-frame print with a dark picture in a margin: its picture area
        // is not found, so it is below 0.5, but its card is); #110 is about tags that find no card at all
        const auto fillsOnly = [](const DetectionResult& d) {
            return d.items.size() == 1 && std::find(d.items[0].reasons.begin(), d.items[0].reasons.end(),
                                                    "print_fills_scan") != d.items[0].reasons.end();
        };
        // (#134: a card, not a guess at one: 0.45-0.56 in #132, while a frame-not-visible guess at a tag 7-15
        // % too high is 0.11-0.20 and may be boxed outside the file)
        const bool tagFoundACard =
            !onlyWholeScan && std::any_of(r->items.begin(), r->items.end(), [](const DetectedItem& it) {
                return !it.filmTypeId.empty() && it.confidence >= 0.4 &&
                       std::find(it.reasons.begin(), it.reasons.end(), "frame_not_visible") ==
                           it.reasons.end();
            });
        // #132 (instax_wide_white_white_e8): a white card on a white margin that the tag finds only by its
        // picture; the outline of the card at the tag (the #97 fallback, run below only for a weak reading)
        // goes before "the whole file is one print" at a measured scale, also when it is not sure (black
        // frames on a dark margin: their card at 0.45, as before d3d34b2)
        // instax_mini_black_dark_e18 (an 18 % dark margin): the measured reading is one print of another card
        // at another scale; the card's outline at the tag goes first when it is at least as sure
        if (m && m->items.size() == 1 && !tagFoundACard)
            if (auto sc = sharpCardFallback(src, proxy, params, cancel, pre); sc && *sc && !fillsOnly(**sc)) {
                const double need = fillsOnly(*m) ? 0.4 : m->items[0].confidence;
                if (std::any_of((**sc).items.begin(), (**sc).items.end(), [&](const DetectedItem& it) {
                        return !it.filmTypeId.empty() && it.confidence >= need;
                    }))
                    return std::move(*sc);
            }
        if (m && !m->items.empty() && surePrints(*m) == static_cast<std::ptrdiff_t>(m->items.size()) &&
            m->items.size() >= r->items.size() && surePrints(*m) > surePrints(*r) &&
            !(fillsOnly(*m) && tagFoundACard)) {
            dropUnsizedThings(*m);
            auto& w = m->warnings;
            w.erase(std::remove_if(w.begin(), w.end(),
                                   [](const std::string& x) { return x.rfind("dpi_", 0) == 0; }),
                    w.end());
            char buf[96];
            std::snprintf(buf, sizeof buf, "dpi_untrusted: tagged %.0f, measured %.0f", info.dpiX,
                          m->dpiUsed);
            w.push_back(buf);
            r = std::move(m);
        }
    }
    if (!dpiTagTrusted(info)) dropUnsizedThings(*r);
    // #97: also when the only thing found is a weak guess (the whole image, or a print cut by its edge)
    const bool weakOnly =
        r->items.size() <= 1 && std::none_of(r->items.begin(), r->items.end(), [](const DetectedItem& it) {
            return !it.filmTypeId.empty() && it.confidence >= 0.5;
        });
    if (weakOnly)
        if (auto s = sharpCardFallback(src, proxy, params, cancel, pre);
            s && (!*s || probeScore(**s) > probeScore(*r)))
            return std::move(*s);
    // #131: a card on a background of its own (a photo of a card, set into a margin) is not the whole file
    if (r->items.size() == 1 && says(r->items[0], "print_fills_scan")) {
        std::optional<DetectionResult> placed;
        for (const bool brightOnly : {false, true})
            if (auto s =
                    sharpCardFallback(src, proxy, params, cancel, pre, r->items[0].filmTypeId, brightOnly)) {
                if (!*s && s->error().code == Errc::cancelled) return std::move(*s);
                const InsideCard card = *s ? cardInsideTheFile(**s, info) : InsideCard::no;
                if (card == InsideCard::sure) return std::move(*s);
                if (card == InsideCard::placed && !placed) placed = std::move(**s);
            }
        if (placed) return std::move(*placed);
    }
    return r;
}
/// #137: a first box a few % too large (a colour frame on a dark margin) settled the resolution and the type
/// (a Polaroid 600 read as Instax Wide at 258 dpi for its 244 dpi tag; at any other tag the same). The
/// refined box is the card; when its shape is that of one card size (aspect within 0.6 %) and not of the type
/// chosen (2 % off), the pass at the resolution that card implies is run without rescaling and kept when it
/// finds a card of that size with as much confidence. Returns no result when nothing changes.
Result<std::optional<DetectionResult>> recheckOneCard(ImageSource& src, const Proxy& proxy,
                                                      const DetectParams& params, const CancelToken& cancel,
                                                      const DetectionResult& r, ProxyGround& seen) {
    if (r.items.size() != 1) return std::optional<DetectionResult>{};
    const DetectedItem& it = r.items[0];
    if (it.filmTypeId.empty() || it.outer.kind != ShapeKind::quad ||
        std::find(it.reasons.begin(), it.reasons.end(), "print_fills_scan") != it.reasons.end())
        return std::optional<DetectionResult>{};
    const auto& q = it.outer.quad.p;
    const double a = 0.5 * (norm(q[1] - q[0]) + norm(q[2] - q[3])),
                 b = 0.5 * (norm(q[3] - q[0]) + norm(q[2] - q[1]));
    const double longPx = std::max(a, b), shortPx = std::min(a, b);
    if (shortPx < 16) return std::optional<DetectionResult>{};
    const double aspect = longPx / shortPx;
    const auto aspectOf = [](const FilmType& t) {
        return std::max(t.widthMm, t.heightMm) / std::min(t.widthMm, t.heightMm);
    };
    const FilmType* card = nullptr;
    for (const FilmType& t : builtinFilmTypes()) {
        if (std::abs(aspectOf(t) / aspect - 1.0) > 0.006) continue;
        if (t.id == it.filmTypeId) return std::optional<DetectionResult>{}; // the chosen type has this shape
        if (card &&
            (std::abs(card->widthMm - t.widthMm) > 0.5 || std::abs(card->heightMm - t.heightMm) > 0.5))
            return std::optional<DetectionResult>{}; // two card sizes have this shape
        if (!card) card = &t;
    }
    if (!card) return std::optional<DetectionResult>{};
    for (const FilmType& t : builtinFilmTypes())
        if (t.id == it.filmTypeId && std::abs(aspectOf(t) / aspect - 1.0) < 0.02)
            return std::optional<DetectionResult>{};
    DetectParams p = params;
    p.dpiOverride = 0.5 *
                    (longPx / std::max(card->widthMm, card->heightMm) +
                     shortPx / std::min(card->widthMm, card->heightMm)) *
                    25.4;
    // U100: its stage A takes what is known of the proxy (without the sharing the pass makes its own)
    std::optional<StageA> sa;
    if (detail::g_groundReuse.load(std::memory_order_relaxed)) {
        sa = stageA(proxy, p, &seen);
        if (cancel.cancelled()) return cancelledError();
    }
    auto t = detectWithDpi(src, proxy, p, cancel, {}, sa ? &*sa : nullptr, false, true);
    if (!t) {
        if (t.error().code == Errc::cancelled) return t.error();
        return std::optional<DetectionResult>{};
    }
    if (t->items.size() != 1 || t->items[0].confidence < it.confidence)
        return std::optional<DetectionResult>{};
    const FilmType* found = nullptr;
    for (const FilmType& f : builtinFilmTypes())
        if (f.id == t->items[0].filmTypeId) found = &f;
    if (!found || std::abs(found->widthMm - card->widthMm) > 0.5 ||
        std::abs(found->heightMm - card->heightMm) > 0.5)
        return std::optional<DetectionResult>{};
    // the resolution warnings of the first reading, with the resolution measured now (a true tag within
    // 1.5 % needs none)
    const ImageInfo& info = src.info();
    const double dpi = t->dpiUsed;
    char buf[96];
    bool said = false;
    for (const std::string& w : r.warnings) {
        said = said || w.rfind("dpi_untrusted", 0) == 0 || w.rfind("dpi_measured", 0) == 0;
        if (w.rfind("dpi_untrusted", 0) == 0) {
            std::snprintf(buf, sizeof buf, "dpi_untrusted: tagged %.0f, measured %.0f", info.dpiX, dpi);
            t->warnings.emplace_back(buf);
        } else if (w.rfind("dpi_measured", 0) == 0) {
            std::snprintf(buf, sizeof buf, "dpi_measured: %.0f", dpi);
            t->warnings.emplace_back(buf);
        }
    }
    if (!said && dpiTagTrusted(info) && std::abs(dpi / info.dpiX - 1.0) >= 0.015) {
        std::snprintf(buf, sizeof buf, "dpi_rescaled: tagged %.0f, measured %.0f", info.dpiX, dpi);
        t->warnings.emplace_back(buf);
    }
    return std::optional<DetectionResult>{std::move(*t)};
}
/// Whether the card of `t` has the sides' ratio of the card of `own`, within 3 %, at another size.
bool ofItsShape(const FilmType& t, const FilmType& own) {
    const auto ratio = [](const FilmType& x) {
        return std::max(x.widthMm, x.heightMm) / std::min(x.widthMm, x.heightMm);
    };
    return t.innerShape == own.innerShape && std::abs(t.widthMm - own.widthMm) > 1.0 &&
           std::abs(ratio(t) / ratio(own) - 1.0) < 0.03;
}
/// Whether a card of another film type has the sides' ratio of the print's own type, within 3 %.
bool anotherTypeOfItsShape(const DetectedItem& it) {
    const FilmType* own = findFilmType(it.filmTypeId);
    return own && std::any_of(builtinFilmTypes().begin(), builtinFilmTypes().end(),
                              [&](const FilmType& t) { return ofItsShape(t, *own); });
}
constexpr double kLayoutWithin = 5.0;  // how badly the layout of the type taken may fit (mm)
constexpr double kLayoutClearly = 1.0; // how much nearer several prints together must be to it (mm a print)
/// What the prints of one film type show together of another type of their shape.
struct Together {
    const FilmType* type = nullptr;
    double own = 0, its = 0; // summed distance from the layout of the type found, and from this one's
    std::vector<std::pair<size_t, int>> prints; // item, quarter turns as this type
    std::vector<size_t> nearer;                 // items that are nearer to this type's layout
    /// The prints are, on average, clearly nearer to this type's layout: at least two, and a third of the
    /// `typed` ones. (U129: it was more than half. Cards on a table: two whose picture was measured showed
    /// a Polaroid 600, the three others said nothing, and all stayed Instax Squares, the two at 1.00.)
    bool clearlyThisType(size_t typed) const {
        const double n = static_cast<double>(prints.size());
        return prints.size() >= 2 && 3 * prints.size() >= typed && its <= kLayoutWithin * n &&
               own - its >= kLayoutClearly * n;
    }
    /// The same for the type they were found as.
    bool clearlyTheirOwn(size_t typed) const {
        const double n = static_cast<double>(prints.size());
        return prints.size() >= 2 && 2 * prints.size() > typed && own <= kLayoutWithin * n &&
               its - own >= kLayoutClearly * n;
    }
};
/// For each film type of the shape of `own`: the layouts of the prints found as `own` whose picture was
/// found (not placed), taken together. A print that fits neither layout was not measured well (a card cut
/// by the scan's border) and is left out.
std::vector<Together> layoutsTogether(const std::vector<DetectedItem>& items, const FilmType& own,
                                      SizeI photo) {
    std::vector<Together> together;
    const auto says = [](const DetectedItem& it, const char* x) {
        return std::find(it.reasons.begin(), it.reasons.end(), x) != it.reasons.end();
    };
    for (size_t i = 0; i < items.size(); ++i) {
        const DetectedItem& it = items[i];
        if (it.filmTypeId != own.id || it.outer.kind != ShapeKind::quad || says(it, "inner_prior_fallback") ||
            says(it, "inner_circle_prior") || says(it, "inner_asymmetric"))
            continue;
        const auto offs = detail::layoutOffs(it, photo, false);
        const auto mine = std::find_if(offs.begin(), offs.end(),
                                       [&](const detail::LayoutOff& o) { return o.type->id == own.id; });
        if (mine == offs.end()) continue;
        for (const detail::LayoutOff& o : offs) {
            if (o.type->id == own.id || !ofItsShape(*o.type, own) ||
                std::min(o.off, mine->off) > kLayoutWithin)
                continue;
            auto t = std::find_if(together.begin(), together.end(),
                                  [&](const Together& x) { return x.type == o.type; });
            if (t == together.end()) t = together.insert(together.end(), Together{o.type, 0, 0, {}, {}});
            t->own += mine->off;
            t->its += o.off;
            t->prints.emplace_back(i, o.quarterTurns);
            if (o.off < mine->off) t->nearer.push_back(i);
        }
    }
    return together;
}
/// A print cut by the scan's border whose picture was placed by its type, not found: only what is left of
/// its outline speaks for the type.
bool cutWithoutAPicture(const DetectedItem& it) {
    const auto says = [&](const char* x) {
        return std::find(it.reasons.begin(), it.reasons.end(), x) != it.reasons.end();
    };
    return !it.filmTypeId.empty() && says("touches_scan_edge") && says("inner_prior_fallback");
}
/// #131, #145: without a known resolution, card sizes of nearly the same shape (Instax Square, Polaroid 600)
/// are told apart by where the picture sits in the card. All prints of a scan share one resolution, so this
/// is for prints that were all taken for one type: when more than half of them show the layout of another
/// one, with an outline of its shape, all are of that type and the resolution is the one their outlines then
/// give.
/// #180: one print alone must show the other layout clearly. Several prints of one scan are one type, so
/// what each shows is also taken together: when the layouts of more than half of them, on average, are
/// `kLayoutClearly` nearer to another type of their shape, all are of that type. (Cut scans: the order of
/// the guesses, or a reading at the outlines' scale that scores higher, gave real Polaroid 600 cards as
/// Instax Square at 0.80 to 1.00 with every print's layout nearer to the Polaroid's, none of them clearly.)
void typeAllByLayout(DetectionResult& r, const ImageInfo& info) {
    const auto measured = std::find_if(r.warnings.begin(), r.warnings.end(), [](const std::string& w) {
        return w.rfind("dpi_untrusted", 0) == 0 || w.rfind("dpi_measured", 0) == 0 ||
               w.rfind("dpi_rescaled", 0) == 0;
    });
    if (measured == r.warnings.end()) return;
    const auto says = [](const DetectedItem& it, const char* x) {
        return std::find(it.reasons.begin(), it.reasons.end(), x) != it.reasons.end();
    };
    std::string before, after;
    std::vector<std::optional<DetectedItem>> retyped(r.items.size());
    std::vector<double> dpis;
    size_t typed = 0;
    const SizeI photo{info.width, info.height};
    // the dpi at which the outline is a card of `t`, when it has that card's shape
    const auto dpiAs = [](const DetectedItem& it, const FilmType& t) -> std::optional<double> {
        const auto& q = it.outer.quad.p;
        const double a = 0.5 * (norm(q[1] - q[0]) + norm(q[2] - q[3])),
                     b = 0.5 * (norm(q[3] - q[0]) + norm(q[2] - q[1]));
        const double alongLong = std::max(a, b) / std::max(t.widthMm, t.heightMm),
                     alongShort = std::min(a, b) / std::min(t.widthMm, t.heightMm);
        if (std::abs(alongLong / alongShort - 1.0) >= 0.03) return std::nullopt;
        return 0.5 * (alongLong + alongShort) * 25.4;
    };
    const auto measuredAt = [&](double dpi) {
        r.dpiUsed = dpi;
        char buf[96];
        if (measured->rfind("dpi_untrusted", 0) == 0)
            std::snprintf(buf, sizeof buf, "dpi_untrusted: tagged %.0f, measured %.0f", info.dpiX, dpi);
        else if (measured->rfind("dpi_rescaled", 0) == 0)
            std::snprintf(buf, sizeof buf, "dpi_rescaled: tagged %.0f, measured %.0f", info.dpiX, dpi);
        else
            std::snprintf(buf, sizeof buf, "dpi_measured: %.0f", dpi);
        *measured = buf;
    };
    if (r.items.size() == 1 && says(r.items[0], "print_fills_scan") &&
        !says(r.items[0], "inner_prior_fallback") && !says(r.items[0], "inner_circle_prior")) {
        if (const auto dpi = detail::typeByPictureShape(r.items[0])) {
            if (*dpi > 0) measuredAt(*dpi);
            return;
        }
        detail::doubtASquareWithoutASquarePicture(r.items[0]);
        if (const auto dpi = detail::typeByMargins(r.items[0], photo)) {
            measuredAt(*dpi);
            return;
        }
        if (const auto dpi = detail::typeByASquarePicture(r.items[0])) {
            measuredAt(*dpi);
            return;
        }
    }
    for (size_t i = 0; i < r.items.size(); ++i) {
        const DetectedItem& it = r.items[i];
        if (it.filmTypeId.empty()) continue;
        // U101: a print that the scan's border cuts has its type from what is left of its outline. With its
        // picture placed, not found, it says nothing of the others: a Polaroid 600 cut to 66 mm is an Instax
        // Mini at the resolution at which the whole ones are Instax Squares. It gets their type below.
        if (r.items.size() > 1 && cutWithoutAPicture(it)) continue;
        ++typed;
        if (before.empty()) before = it.filmTypeId;
        if (it.filmTypeId != before || (says(it, "print_fills_scan") && r.items.size() != 1)) return;
        if (it.outer.kind != ShapeKind::quad || says(it, "inner_prior_fallback") ||
            says(it, "inner_circle_prior") || says(it, "inner_asymmetric")) {
            // its outline alone fits two types, and no picture says which
            if (r.items.size() == 1 && it.confidence > 0.7 && anotherTypeOfItsShape(it)) {
                r.items[i].confidence = 0.7;
                r.items[i].reasons.emplace_back("film_type_uncertain");
            }
            continue;
        }
        DetectedItem other = it;
        // a real Polaroid 600 misses its own layout by 4.2, an Instax Square's by 7.5
        detail::typeByLayout(other, photo, kLayoutWithin, false);
        if (other.filmTypeId == before) {
            // one print whose picture sits between two layouts is not sure of its type (#170)
            if (r.items.size() == 1) r.items[i] = std::move(other);
            continue;
        }
        if (after.empty()) after = other.filmTypeId;
        if (other.filmTypeId != after) return;
        const auto dpi = dpiAs(it, *findFilmType(after));
        if (!dpi) continue;
        dpis.push_back(*dpi);
        retyped[i] = std::move(other);
    }
    if (2 * dpis.size() <= typed) {
        // no majority of prints that each show another layout clearly: what they show together
        const FilmType* own = findFilmType(before);
        if (!own) return;
        const std::vector<Together> together = layoutsTogether(r.items, *own, photo);
        const Together* all = nullptr;
        for (const Together& t : together)
            if (t.clearlyThisType(typed) && (!all || t.own - t.its > all->own - all->its)) all = &t;
        if (!all) return;
        after = all->type->id;
        dpis.clear();
        std::fill(retyped.begin(), retyped.end(), std::nullopt);
        for (const auto& [i, quarterTurns] : all->prints) {
            const auto dpi = dpiAs(r.items[i], *all->type);
            if (!dpi) continue;
            dpis.push_back(*dpi);
            DetectedItem other = r.items[i];
            detail::typeByLayout(other, photo, kLayoutWithin, false);
            if (other.filmTypeId != after) {
                // not clearly by itself: of the others' type, and not sure of it
                other = r.items[i];
                other.filmTypeId = after;
                other.upright = (4 - quarterTurns) % 4;
                other.confidence = std::min(other.confidence, 0.7);
                if (!says(other, "film_type_uncertain")) other.reasons.emplace_back("film_type_uncertain");
            }
            retyped[i] = std::move(other);
        }
        if (dpis.empty()) return; // (one right outline is enough for the resolution)
    }
    for (size_t i = 0; i < r.items.size(); ++i) {
        DetectedItem& it = r.items[i];
        if (retyped[i]) {
            it = std::move(*retyped[i]);
        } else if (!it.filmTypeId.empty()) {
            it.filmTypeId = after;
            it.confidence = std::min(it.confidence, 0.7);
            if (!says(it, "film_type_uncertain")) it.reasons.emplace_back("film_type_uncertain");
        }
    }
    measuredAt(cv::median(dpis));
}
/// Whether the print `t`, found at an angle, is a better reading than `it`, which the search for rectangles
/// found in the same place: the surer one, or as sure with the same outline and its picture area found. The
/// picture of a flat print can look like a tilted card: a part of a surer print is not one.
bool gives(const DetectedItem& it, const char* reason) {
    return std::find(it.reasons.begin(), it.reasons.end(), reason) != it.reasons.end();
}
/// The two sides of an outline (px): the shorter, the longer.
std::array<double, 2> sidesOfOutline(const DetectedItem& it) {
    const auto& q = it.outer.quad.p;
    const double a = 0.5 * (norm(q[1] - q[0]) + norm(q[2] - q[3])),
                 b = 0.5 * (norm(q[3] - q[0]) + norm(q[2] - q[1]));
    return {std::min(a, b), std::max(a, b)};
}
/// U133 (#167): a print without a picture in it that has the shape of another type's picture. The picture of
/// an Instax Wide (99 x 62 mm) has the shape of a whole Instax Mini (86 x 54 mm).
bool mayBeAWholePicture(const DetectedItem& it) {
    const FilmType* own = findFilmType(it.filmTypeId);
    if (!own || !gives(it, "inner_prior_fallback") || it.outer.kind != ShapeKind::quad ||
        gives(it, "touches_scan_edge") || gives(it, "print_fills_scan"))
        return false;
    const auto side = sidesOfOutline(it);
    const auto& all = builtinFilmTypes();
    return std::any_of(all.begin(), all.end(), [&](const FilmType& t) {
        if (t.id == own->id || t.innerShape != ShapeKind::quad) return false;
        const double shape =
            std::max(t.imageWidthMm, t.imageHeightMm) / std::min(t.imageWidthMm, t.imageHeightMm);
        return std::abs(side[1] / side[0] / shape - 1.0) < 0.03;
    });
}
/// U133, U137: whether an unsure print is the picture of this card, whatever its confidence.
bool isTheVeryPictureOf(const DetectedItem& it, const DetectedItem& card) {
    return card.inner.kind == ShapeKind::quad && mayBeAWholePicture(it) &&
           std::abs(area(it.outer) / area(card.inner) - 1.0) < 0.06 &&
           norm(centroid(it.outer) - centroid(card.inner)) < 0.02 * std::sqrt(area(it.outer));
}
bool tiltedIsBetter(const DetectedItem& t, const DetectedItem& it, bool tagged) {
    if (t.confidence > it.confidence) return true;
    // Without a resolution the search for rectangles tells card sizes of nearly the same shape apart by the
    // outline alone; the straightened card also shows where the picture sits (#145).
    if (!tagged && t.confidence >= 0.8 && t.filmTypeId != it.filmTypeId && t.reasons.empty()) {
        const double same = area(t.outer) / area(it.outer);
        if (same > 0.93 && same < 1.07) return true;
    }
    // U137 (#167): of two readings that are equally sure, one without its picture and the other, larger one
    // with it and without any doubt: the first ends at the picture of an Instax Wide, whose shape is that of
    // a whole Instax Mini.
    if (!tagged && t.confidence >= it.confidence && t.reasons.empty() && gives(it, "inner_prior_fallback") &&
        area(t.outer) > area(it.outer) && contains(t.outer, centroid(it.outer)))
        return true;
    if (t.confidence < it.confidence ||
        std::find(t.reasons.begin(), t.reasons.end(), "perspective") == t.reasons.end())
        return false;
    const double ratio = area(t.outer) / area(it.outer);
    const bool pictureFound = std::none_of(t.reasons.begin(), t.reasons.end(), [](const std::string& x) {
        return x == "inner_prior_fallback" || x == "inner_circle_prior" || x == "refine_residual";
    });
    return pictureFound && ratio > 0.93 && ratio < 1.07;
}

/// #141: what was found at an angle and cannot be a print beside what the search for rectangles found: an
/// outline around several prints, the picture of a flat print, and, where the file's resolution is right for
/// a sure print, a card of another size than its film type has.
bool contradicted(const DetectedItem& t, const DetectionResult& r, bool scaleKnown, SizeI file) {
    // halves of a cluster that was cut without finding a picture in them do not outweigh a print whose
    // picture was found (#154)
    std::vector<DetectedItem> parts = r.items;
    if (!gives(t, "inner_prior_fallback"))
        std::erase_if(parts, [](const DetectedItem& it) {
            return gives(it, "touching_split") && gives(it, "inner_prior_fallback");
        });
    if (detail::holdsSeveralPrints(t, parts, 0.1)) return true;
    if (std::any_of(r.items.begin(), r.items.end(),
                    [&](const DetectedItem& it) { return detail::isThePictureOf(t, it, file); }))
        return true;
    const FilmType* type = findFilmType(t.filmTypeId);
    if (!scaleKnown || !type || gives(t, "frame_cut_off")) return false;
    const double mm2 = area(t.outer) * 25.4 * 25.4 / (r.dpiUsed * r.dpiUsed);
    return std::abs(std::sqrt(mm2 / (type->widthMm * type->heightMm)) - 1.0) > 0.1;
}
/// Pixels per mm of a print, from its area and its film type's; 0 without a film type.
double printScale(const DetectedItem& it) {
    const FilmType* t = findFilmType(it.filmTypeId);
    return t ? std::sqrt(area(it.outer) / (t->widthMm * t->heightMm)) : 0.0;
}
/// #142: where three or more prints lie square to the camera, an unsure one at an angle that covers less than
/// a third of what they do is a part of something (a straight scan with a print that was not found).
void dropUnsureParts(std::vector<DetectedItem>& items) {
    std::vector<double> flat;
    for (const auto& it : items)
        if (it.confidence >= 0.35 && !gives(it, "perspective")) flat.push_back(area(it.outer));
    if (flat.size() < 3) return;
    std::sort(flat.begin(), flat.end());
    const double usual = flat[flat.size() / 2];
    std::erase_if(items, [&](const DetectedItem& it) {
        return it.confidence < 0.5 && gives(it, "perspective") && area(it.outer) < 0.3 * usual;
    });
}
/// #144: only prints whose picture is complete in the photo are returned, whichever search found them. A
/// card that runs out of the photo with its picture complete is marked, for only the picture's box to be
/// shown.
void onlyCompletePictures(std::vector<DetectedItem>& items, const ImageInfo& info) {
    const double w = static_cast<double>(info.width), h = static_cast<double>(info.height);
    const auto borderAt = [&](const Shape& s, double margin) {
        const auto& p = s.quad.p;
        return s.kind == ShapeKind::quad && std::any_of(p.begin(), p.end(), [&](Vec2 v) {
                   return v.x < margin || v.y < margin || v.x > w - margin || v.y > h - margin;
               });
    };
    std::erase_if(items, [&](DetectedItem& it) {
        if (gives(it, "print_fills_scan") || it.outer.kind != ShapeKind::quad) return false;
        const double side = std::sqrt(area(it.outer));
        // The search at an angle marks a card that runs out of the photo by the sides of its picture; their
        // corner can lie outside as well, and then the picture is not complete. (Of 39 such cards in the six
        // public phone photos and 150 cuts of them, nine had a corner 2 to 18 % of the card's size outside,
        // up to 0.80; the pictures of the other thirty end inside.)
        if (gives(it, "frame_cut_off")) return borderAt(it.inner, -0.01 * side);
        const FilmType* t = findFilmType(it.filmTypeId);
        const bool placed = !t || gives(it, "inner_prior_fallback") || gives(it, "inner_circle_prior");
        // (what the search at an angle takes for the end of the card can be a line across the picture)
        const bool part = gives(it, "perspective") && gives(it, "inner_prior_fallback");
        const double near = !placed ? 0.006 : part ? 0.3 : 0.02;
        if (!borderAt(it.outer, near * side)) return false;
        if (placed) return true; // a part of a card, read as a smaller one
        if (borderAt(it.inner, 0.01 * side)) return true;
        // margins that differ from the film type's: the picture's end is a line across the picture of a
        // larger card that runs out of the photo. (U105: left out; it was kept at 0.45. Of 565 prints whole
        // or with only their card cut in crops of table photos none had these margins; the four things that
        // had them were parts of cut pictures: a window pane inside the picture of a Polaroid 600 as an
        // Instax Square.)
        if (gives(it, "inner_asymmetric")) return true;
        it.reasons.emplace_back("frame_cut_off");
        return false;
    });
}

/// #144: the visible part of a card that runs out of the photo can pass for a whole card of another type. A
/// print right at the photo's border that alone has another film type than the sure ones is not sure.
void doubtPartsAtTheBorder(std::vector<DetectedItem>& items, const ImageInfo& info) {
    const auto atBorder = [&](const DetectedItem& it) {
        const double near = 0.1 * std::sqrt(area(it.outer));
        const RectI b = boundingRect(it.outer);
        return static_cast<double>(b.x) < near || static_cast<double>(b.y) < near ||
               static_cast<double>(info.width - b.right()) < near ||
               static_cast<double>(info.height - b.bottom()) < near;
    };
    for (DetectedItem& it : items) {
        if (it.confidence <= 0.45 || gives(it, "frame_cut_off") || !atBorder(it)) continue;
        size_t others = 0;
        bool alike = true; // the others are all of one type, and not of this one's
        bool atAnAngle = true;
        const std::string* type = nullptr;
        for (const DetectedItem& o : items) {
            if (&o == &it || o.confidence < 0.6) continue;
            ++others;
            alike = alike && o.filmTypeId != it.filmTypeId && (!type || *type == o.filmTypeId);
            type = &o.filmTypeId;
            atAnAngle = atAnAngle && gives(o, "perspective");
        }
        // (a scan of mixed film types has no print at an angle)
        if (!alike || others < 2 || (!atAnAngle && !gives(it, "perspective"))) continue;
        it.confidence = 0.45;
        if (!gives(it, "film_type_uncertain")) it.reasons.emplace_back("film_type_uncertain");
    }
}

/// #166: a card seen straight on has the proportions of its film type. A sheet of paper with text does not
/// (1 : 1.41, an Instax Square is 1 : 1.19), whatever sits where the picture would be.
void doubtWrongShapes(std::vector<DetectedItem>& items) {
    for (DetectedItem& it : items) {
        const FilmType* t = findFilmType(it.filmTypeId);
        if (!t || it.confidence <= 0.45 || it.outer.kind != ShapeKind::quad || gives(it, "perspective") ||
            gives(it, "frame_cut_off") || gives(it, "print_fills_scan"))
            continue;
        const auto& q = it.outer.quad.p;
        const double a = 0.5 * (norm(q[1] - q[0]) + norm(q[2] - q[3])),
                     b = 0.5 * (norm(q[3] - q[0]) + norm(q[2] - q[1]));
        const double type = std::max(t->widthMm, t->heightMm) / std::min(t->widthMm, t->heightMm);
        if (std::abs(std::max(a, b) / std::max(1.0, std::min(a, b)) / type - 1.0) <= 0.1) continue;
        it.confidence = 0.45;
        if (!gives(it, "film_type_uncertain")) it.reasons.emplace_back("film_type_uncertain");
    }
}
/// #144: half of a Polaroid 600 has the size of an Instax Mini. An unsure print whose picture was only placed
/// is a part of a card that runs out of the photo when a card of a sure print's type, with one side in common
/// with it, would leave the photo there (a card further away looks smaller, by up to a fifth). So is one half
/// of a cut cluster whose other half is gone: that one was left out at the border.
void dropPartsOfCutCards(std::vector<DetectedItem>& items, const ImageInfo& info) {
    const double w = static_cast<double>(info.width), h = static_cast<double>(info.height);
    const auto placed = [](const DetectedItem& it) {
        return it.confidence < 0.6 && it.outer.kind == ShapeKind::quad && gives(it, "inner_prior_fallback");
    };
    // the smallest distance between a corner of one outline and a side of the other
    const auto gap = [](const DetectedItem& m, const DetectedItem& n) {
        double least = std::numeric_limits<double>::max();
        const auto cornersToSides = [&](const Quad& u, const Quad& v) {
            for (const Vec2 c : u.p)
                for (size_t i = 0; i < 4; ++i) {
                    const Vec2 from = v.p[i], along = v.p[(i + 1) % 4] - from;
                    const double t =
                        std::clamp(dot(c - from, along) / std::max(1e-9, dot(along, along)), 0.0, 1.0);
                    least = std::min(least, norm(c - (from + along * t)));
                }
        };
        cornersToSides(m.outer.quad, n.outer.quad);
        cornersToSides(n.outer.quad, m.outer.quad);
        return least;
    };
    std::vector<bool> lone(items.size());
    for (size_t i = 0; i < items.size(); ++i) {
        const DetectedItem& it = items[i];
        lone[i] = placed(it) && gives(it, "touching_split") &&
                  std::none_of(items.begin(), items.end(), [&](const DetectedItem& o) {
                      return &o != &it && (o.outer.kind != ShapeKind::quad ||
                                           gap(o, it) < 0.06 * std::sqrt(area(it.outer)));
                  });
    }
    size_t at = 0;
    std::erase_if(items, [&](const DetectedItem&) { return lone[at++]; });
    std::vector<double> scales; // px per mm of the sure prints
    std::vector<const FilmType*> types;
    for (const DetectedItem& it : items) {
        if (it.confidence < 0.6 || printScale(it) <= 0 || gives(it, "inner_prior_fallback") ||
            gives(it, "inner_circle_prior") || gives(it, "frame_cut_off"))
            continue;
        scales.push_back(printScale(it));
        types.push_back(findFilmType(it.filmTypeId));
    }
    if (scales.empty()) return;
    const double scale = cv::median(scales);
    const auto isPart = [&](const DetectedItem& it) {
        if (!placed(it) || gives(it, "touching_split")) return false; // (its other half is there)
        const auto& p = it.outer.quad.p;
        for (size_t side = 0; side < 4; ++side) { // the card goes on beyond this side
            const Vec2 a = p[side], b = p[(side + 1) % 4], c = p[(side + 2) % 4], d = p[(side + 3) % 4];
            const double along = 0.5 * (norm(b - a) + norm(c - d)), deep = 0.5 * (norm(a - d) + norm(b - c));
            if (along < 1 || deep < 1) continue;
            for (const FilmType* t : types)
                for (const auto& [cardAlong, cardDeep] :
                     {std::pair{t->widthMm, t->heightMm}, std::pair{t->heightMm, t->widthMm}}) {
                    const double smaller = along / (cardAlong * scale);
                    if (smaller < 0.8 || smaller > 1.12 || deep > 0.9 * cardDeep * scale * smaller) continue;
                    const double k = cardDeep * scale * smaller / deep;
                    for (const Vec2 v : {d + (a - d) * k, c + (b - c) * k})
                        if (v.x < 0 || v.y < 0 || v.x > w || v.y > h) return true;
                }
        }
        return false;
    };
    std::erase_if(items, isPart);
}

/// The messages about the count speak of the prints there are now.
void countAgain(DetectionResult& r, const DetectParams& params) {
    auto& w = r.warnings;
    w.erase(std::remove_if(w.begin(), w.end(),
                           [](const std::string& x) {
                               return x == "no_prints_found" || x.rfind("count_mismatch", 0) == 0;
                           }),
            w.end());
    const int n = static_cast<int>(r.items.size());
    const bool off = params.expectedCount > 0 && n != params.expectedCount;
    for (auto& it : r.items) {
        std::erase(it.reasons, "count_mismatch");
        if (off) it.reasons.push_back("count_mismatch");
    }
    if (off)
        w.push_back("count_mismatch: found " + std::to_string(n) + ", expected " +
                    std::to_string(params.expectedCount));
    if (n == 0) w.emplace_back("no_prints_found"); // #154
}

/// U133 (#167): a card seen at any angle is no reading of a file when it is less than 4 % of it and nothing
/// else was found there with some confidence: a cropped Instax Square in which only the picture's edges are
/// left became something small in its picture with the shape of an Instax Mini. (One Mini is 7 % of an A4
/// scan.)
void dropASmallCardAlone(std::vector<DetectedItem>& cards, const std::vector<DetectedItem>& items,
                         const ImageInfo& info) {
    if (std::any_of(items.begin(), items.end(), [](const DetectedItem& it) { return it.confidence >= 0.5; }))
        return;
    double covered = 0;
    for (const DetectedItem& c : cards)
        if (c.confidence >= 0.6 && !c.filmTypeId.empty()) covered += area(c.outer);
    if (covered < 0.04 * static_cast<double>(info.width) * static_cast<double>(info.height)) cards.clear();
}
/// U137 (#167): the same with the perspective correction, for cards of which none is sure. Where the search
/// for upright cards takes the file for one print, unsure as well, that is the reading: a small thing in the
/// picture of a cropped print says nothing against it. Otherwise they can be small prints in a wide photo as
/// well as things in a picture, and stay as hints.
void doubtSmallCardsAlone(std::vector<DetectedItem>& cards, const std::vector<DetectedItem>& items,
                          const ImageInfo& info) {
    const double all = static_cast<double>(info.width) * static_cast<double>(info.height);
    double covered = 0;
    for (const DetectedItem& c : cards) {
        if (c.confidence >= 0.8) return;
        covered += area(c.outer);
    }
    if (covered >= 0.04 * all ||
        std::any_of(items.begin(), items.end(), [](const DetectedItem& it) { return it.confidence >= 0.5; }))
        return;
    if (std::any_of(items.begin(), items.end(),
                    [&](const DetectedItem& it) { return gives(it, "print_fills_scan"); })) {
        cards.clear();
        return;
    }
    for (DetectedItem& c : cards)
        c.confidence = std::min(c.confidence, 0.45);
}
/// The prints found at an angle take the place of whatever the search for rectangles made of them.
/// Returns whether the scale of the photo is known.
bool replaceByTilted(DetectionResult& r, std::vector<DetectedItem>&& tilted, const DetectParams& params,
                     const ImageInfo& info) {
    const auto overlap = [](const DetectedItem& a, const DetectedItem& b) {
        return contains(a.outer, centroid(b.outer)) || contains(b.outer, centroid(a.outer));
    };
    detail::dropCardsLargerThanTheFlatPrint(tilted, r.items, {info.width, info.height});
    // A photo that shows one print clearly at an angle shows the others at that angle too: a rectangle is
    // then only an approximation, however sharp its edges are. (Not where the tilted one is much smaller:
    // that is the picture of a flat print.)
    if (std::any_of(tilted.begin(), tilted.end(), [](const DetectedItem& t) {
            return t.confidence >= 0.8 &&
                   std::find(t.reasons.begin(), t.reasons.end(), "perspective") != t.reasons.end();
        }))
        for (auto& it : r.items)
            if (std::none_of(tilted.begin(), tilted.end(), [&](const DetectedItem& t) {
                    return overlap(t, it) && t.confidence >= 0.8 && area(t.outer) < 0.7 * area(it.outer);
                }))
                it.confidence = std::min(it.confidence, 0.75);
    const bool scaleKnown =
        std::none_of(r.warnings.begin(), r.warnings.end(),
                     [](const std::string& x) {
                         // a tag up to 6 % off is measured, and right then (#158)
                         return x.rfind("dpi_", 0) == 0 && x.rfind("dpi_rescaled", 0) != 0;
                     }) &&
        std::any_of(r.items.begin(), r.items.end(), [](const DetectedItem& it) {
            return !it.filmTypeId.empty() && it.confidence >= 0.8 && !gives(it, "print_fills_scan");
        });
    // U105 (#144): as they come from the search, before any of them is left out
    const std::vector<Shape> noPicture = detail::readWithoutAPicture(tilted);
    // before they are compared: a part of a card must not keep out the reading of the whole one (#154)
    onlyCompletePictures(r.items, info);
    onlyCompletePictures(tilted, info);
    if (scaleKnown)
        for (DetectedItem& t : tilted)
            detail::typeOfACutCard(t, r.dpiUsed);
    std::erase_if(tilted, [&](const DetectedItem& t) {
        return contradicted(t, r, scaleKnown, {info.width, info.height});
    });
    const std::vector<DetectedItem> upright = r.items;
    detail::takeCardsAtAnAngle(r.items, std::move(tilted), dpiTagTrusted(info));
    detail::dropThingsWithoutAPicture(r.items, noPicture);
    if (!scaleKnown) {
        for (auto& it : r.items)
            detail::typeByLayout(it, {info.width, info.height});
        detail::oneTypeForOneSize(r.items, {info.width, info.height});
    }
    detail::dropFarTooSmall(r.items);
    dropUnsureParts(r.items);
    if (!scaleKnown) dropPartsOfCutCards(r.items, info);
    doubtPartsAtTheBorder(r.items, info);
    doubtWrongShapes(r.items);
    detail::doubtWhatIsLeftAlone(r.items, upright, {info.width, info.height});
    // a scanner's bed holds maxCount prints at most, a table more (a photo of 49 prints)
    const auto most = static_cast<size_t>(std::max(params.maxCount, 60));
    if (params.maxCount > 0 && r.items.size() > most) {
        std::sort(r.items.begin(), r.items.end(),
                  [](const DetectedItem& a, const DetectedItem& b) { return area(a.outer) > area(b.outer); });
        r.items.resize(most);
    }
    orderReading(r.items);
    countAgain(r, params);
    return scaleKnown;
}
} // namespace

namespace detail {
void typesTogether(DetectionResult& r, const ImageInfo& info) {
    typeAllByLayout(r, info);
}
bool isThePictureOf(const DetectedItem& t, const DetectedItem& flat, SizeI file) {
    if (flat.filmTypeId.empty() || flat.confidence < 0.2 || flat.inner.kind != ShapeKind::quad) return false;
    // U121 (#180): the whole file taken for a card is no evidence of one, and a sure print with a picture of
    // its own is not that card's picture
    const auto says = [](const DetectedItem& it, const char* reason) {
        return std::find(it.reasons.begin(), it.reasons.end(), reason) != it.reasons.end();
    };
    const bool theFile = area(flat.outer) > 0.97 * static_cast<double>(file.w) * static_cast<double>(file.h);
    if (theFile && flat.confidence < 0.5 && !says(flat, "print_fills_scan") && t.confidence >= 0.8 &&
        !says(t, "inner_prior_fallback") && !says(t, "inner_circle_prior") && !says(t, "refine_residual"))
        return false;
    const double ratio = area(t.outer) / area(flat.inner);
    return ratio > 0.85 && ratio < 1.15 && area(t.outer) < 0.85 * area(flat.outer) &&
           norm(centroid(t.outer) - centroid(flat.inner)) < 0.05 * std::sqrt(area(flat.inner));
}
void dropCardsLargerThanTheFlatPrint(std::vector<DetectedItem>& atAnAngle,
                                     const std::vector<DetectedItem>& flat, SizeI file) {
    const auto atTheBorder = [&](const DetectedItem& it) {
        const double margin = 0.006 * std::sqrt(area(it.outer));
        const auto& p = it.outer.quad.p;
        return std::any_of(p.begin(), p.end(), [&](Vec2 v) {
            return v.x < margin || v.y < margin || v.x > static_cast<double>(file.w) - margin ||
                   v.y > static_cast<double>(file.h) - margin;
        });
    };
    std::erase_if(atAnAngle, [&](const DetectedItem& t) {
        if (t.outer.kind != ShapeKind::quad || !atTheBorder(t)) return false;
        return std::any_of(flat.begin(), flat.end(), [&](const DetectedItem& it) {
            if (it.filmTypeId.empty() || it.confidence < 0.8 || !it.reasons.empty() ||
                it.outer.kind != ShapeKind::quad || atTheBorder(it))
                return false;
            const double ratio = area(t.outer) / area(it.outer);
            return ratio > 1.0 && ratio < 1.2 && contains(t.outer, centroid(it.outer));
        });
    });
}
/// #143: prints on one table are at about the same distance from the camera. What would be a print more than
/// 2.5 times smaller than two or more sure ones is something else (a square of the tablecloth), and so is an
/// unsure one more than 4 times smaller than a single sure one (keys of a laptop beside it, #158).
void dropFarTooSmall(std::vector<DetectedItem>& items) {
    std::vector<double> sure;
    for (const auto& it : items)
        if (it.confidence >= 0.6 && printScale(it) > 0) sure.push_back(printScale(it));
    if (sure.empty()) return;
    std::sort(sure.begin(), sure.end());
    const double usual = sure[sure.size() / 2];
    std::erase_if(items, [&](const DetectedItem& it) {
        const double s = printScale(it);
        // (U105: two sure ones beside it. Three sure ones were asked for, the thing itself counted when it
        // was one: at 0.55 it needed three prints beside it, so a thing in the picture of a cut card, over
        // three times smaller than the two prints beside it, stayed.)
        const bool several = sure.size() >= (it.confidence >= 0.6 ? 3u : 2u);
        return s > 0 && ((several && s * 2.5 < usual) || (it.confidence < 0.5 && s * 4 < usual));
    });
}
// U105 (#144): where the search at an angle found no picture in a thing (it could only place one), a thing of
// no film type there is a part of something: the dark half of the picture of a card that runs out of the
// photo, white paper on a white cloth.
std::vector<Shape> readWithoutAPicture(const std::vector<DetectedItem>& atAnAngle) {
    std::vector<Shape> out;
    for (const DetectedItem& t : atAnAngle)
        if (gives(t, "inner_prior_fallback")) out.push_back(t.outer);
    return out;
}
void doubtWhatIsLeftAlone(std::vector<DetectedItem>& items, const std::vector<DetectedItem>& upright,
                          SizeI file) {
    double covered = 0;
    for (const DetectedItem& it : items) {
        if (it.confidence >= 0.8) return;
        covered += area(it.outer);
    }
    if (items.empty() || covered >= 0.04 * static_cast<double>(file.w) * static_cast<double>(file.h)) return;
    for (const DetectedItem& it : upright)
        if (!it.filmTypeId.empty() && gives(it, "print_fills_scan")) {
            items.assign(1, it);
            return;
        }
    for (DetectedItem& it : items)
        it.confidence = std::min(it.confidence, 0.45);
}
void takeCardsAtAnAngle(std::vector<DetectedItem>& items, std::vector<DetectedItem>&& cards, bool tagged) {
    const auto overlap = [](const DetectedItem& a, const DetectedItem& b) {
        return contains(a.outer, centroid(b.outer)) || contains(b.outer, centroid(a.outer));
    };
    for (DetectedItem& t : cards) {
        const bool itsPicture = t.confidence >= 0.6 && !gives(t, "inner_prior_fallback") &&
                                !gives(t, "inner_asymmetric") && !gives(t, "refine_residual");
        if (std::any_of(items.begin(), items.end(), [&](const DetectedItem& it) {
                return overlap(t, it) && !tiltedIsBetter(t, it, tagged) &&
                       !(itsPicture && isTheVeryPictureOf(it, t));
            }))
            continue;
        std::erase_if(items, [&](const DetectedItem& it) { return overlap(t, it); });
        items.push_back(std::move(t));
    }
}
void dropThingsWithoutAPicture(std::vector<DetectedItem>& items, const std::vector<Shape>& noPicture) {
    std::erase_if(items, [&](const DetectedItem& it) {
        // (a picture seen without its frame is a print whose paper cannot be told from the ground: the
        // search for rectangles has its own evidence of it)
        return it.filmTypeId.empty() && !gives(it, "print_fills_scan") && !gives(it, "frame_not_visible") &&
               !gives(it, "perspective") &&
               std::any_of(noPicture.begin(), noPicture.end(), [&](const Shape& s) {
                   return contains(s, centroid(it.outer)) || contains(it.outer, centroid(s));
               });
    });
}
// U092: the median of the steps is above the limit exactly when at most half of them (as many as lie before
// the median in order) are at or below it. They are counted; no list of them is kept or put in order.
bool grainy(const Proxy& proxy) {
    const float limit = 1.0F / 255;
    size_t steps = 0, calm = 0;
    for (int64_t y = 0; y < proxy.height; y += 3) {
        const float* row = proxy.rgb.data() + static_cast<size_t>(y * proxy.width) * 3;
        for (int64_t x = 0; x + 1 < proxy.width; x += 2) {
            const float *a = row + x * 3, *b = a + 3;
            const float step = (std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2])) / 3;
            ++steps;
            calm += step <= limit ? 1 : 0;
        }
    }
    return steps > 0 && calm <= steps / 2;
}

Proxy smoothed(const Proxy& proxy) {
    Proxy out;
    out.scale = proxy.scale;
    out.width = proxy.width;
    out.height = proxy.height;
    out.sourceWidth = proxy.sourceWidth;
    out.sourceHeight = proxy.sourceHeight;
    out.linearSource = proxy.linearSource;
    out.rgb.resize(proxy.rgb.size());
    out.ticket = accountBytes(MemCategory::proxy, out.rgb.size() * sizeof(float));
    // U092: both averagings in one pass over the rows (it was four passes, two of them down the columns)
    cv::average3x3Twice(proxy.rgb.data(), out.rgb.data(), out.width, out.height, 3);
    return out;
}
} // namespace detail

namespace {
/// Without a known resolution, cards of nearly the same shape (Polaroid 600, Instax Square, Instax Wide) can
/// be taken for one another, and a scale a few % off cuts a card in two. When a print's picture was not
/// found, only placed or off its place, or the prints are of several types, each type of the sure outlines'
/// shape is tried at the resolution those outlines then give. The reading is taken when all its prints are of
/// that type and more pictures are found, or the same number and surer.
Result<std::optional<DetectionResult>> atTheOutlinesScale(ImageSource& src, const Proxy& proxy,
                                                          const DetectParams& params,
                                                          const CancelToken& cancel, const DetectionResult& r,
                                                          ProxyGround& seen) {
    using Nothing = std::optional<DetectionResult>;
    const auto measured = std::find_if(r.warnings.begin(), r.warnings.end(), [](const std::string& w) {
        return w.rfind("dpi_untrusted", 0) == 0 || w.rfind("dpi_measured", 0) == 0;
    });
    if (measured == r.warnings.end() || r.items.empty()) return Nothing{};
    const auto says = [](const DetectedItem& it, const char* x) {
        return std::find(it.reasons.begin(), it.reasons.end(), x) != it.reasons.end();
    };
    const auto pictureFound = [&](const DetectedItem& it) {
        return !it.filmTypeId.empty() && it.confidence >= 0.5 && !says(it, "inner_prior_fallback") &&
               !says(it, "inner_circle_prior") && !says(it, "refine_residual");
    };
    const auto found = [&](const DetectionResult& d) {
        return std::count_if(d.items.begin(), d.items.end(), pictureFound);
    };
    std::vector<double> longs, shorts;
    bool clean = true;
    for (const DetectedItem& it : r.items) {
        if (says(it, "print_fills_scan")) return Nothing{};
        clean = clean && pictureFound(it) && !says(it, "inner_asymmetric") &&
                it.filmTypeId == r.items[0].filmTypeId;
        if (it.filmTypeId.empty() || it.confidence < 0.5 || it.outer.kind != ShapeKind::quad ||
            says(it, "touching_split"))
            continue;
        const auto& q = it.outer.quad.p;
        const double a = 0.5 * (norm(q[1] - q[0]) + norm(q[2] - q[3])),
                     b = 0.5 * (norm(q[3] - q[0]) + norm(q[2] - q[1]));
        longs.push_back(std::max(a, b));
        shorts.push_back(std::min(a, b));
    }
    if (clean || longs.empty()) return Nothing{};
    const std::ptrdiff_t foundNow = found(r);
    std::vector<double> dpis;
    const auto addGuess = [&](double dpi) {
        if (std::none_of(dpis.begin(), dpis.end(), [&](double d) { return std::abs(d / dpi - 1.0) < 0.003; }))
            dpis.push_back(dpi);
    };
    const double longPx = cv::median(longs), shortPx = cv::median(shorts);
    for (size_t i = 0; i < longs.size(); ++i) // cards of several sizes
        if (std::abs(longs[i] / longPx - 1.0) > 0.04 || std::abs(shorts[i] / shortPx - 1.0) > 0.04)
            return Nothing{};
    const auto longOf = [](const FilmType& t) { return std::max(t.widthMm, t.heightMm); };
    const auto shortOf = [](const FilmType& t) { return std::min(t.widthMm, t.heightMm); };
    for (const FilmType& t : builtinFilmTypes()) {
        const double alongLong = longPx / longOf(t), alongShort = shortPx / shortOf(t);
        if (t.innerShape == ShapeKind::quad && std::abs(alongLong / alongShort - 1.0) <= 0.03)
            addGuess(0.5 * (alongLong + alongShort) * 25.4);
    }
    // Outlines can be off themselves (a pale frame on a pale ground). When most pictures of prints of one
    // type are only placed, the types of its shape are tried at the resolution found so far, too.
    const FilmType* type = findFilmType(r.items[0].filmTypeId);
    if (type && 2 * foundNow <= static_cast<std::ptrdiff_t>(r.items.size()) &&
        std::all_of(r.items.begin(), r.items.end(),
                    [&](const DetectedItem& it) { return it.filmTypeId == type->id; }))
        for (const FilmType& t : builtinFilmTypes())
            if (t.innerShape == ShapeKind::quad && std::abs(t.widthMm / type->widthMm - 1.0) >= 0.02 &&
                std::abs(longOf(t) / shortOf(t) * shortOf(*type) / longOf(*type) - 1.0) <= 0.03)
                addGuess(r.dpiUsed * longOf(*type) / longOf(t));
    // #180: prints of one type that together show their own layout clearly are not of another type of
    // their shape, however such a reading scores (a cut scan: four Polaroid 600, three pictures found, read
    // as four Instax Square with two outlines 5 mm off). Such a reading counts only when what its own prints
    // show turns it back into their type: at the other scale a picture can be found that was not found at
    // theirs (coarse JPEG copies of a real scan).
    std::vector<const FilmType*> ruledOut;
    if (type && std::all_of(r.items.begin(), r.items.end(), [&](const DetectedItem& it) {
            return it.filmTypeId == type->id || it.filmTypeId.empty();
        })) {
        const size_t typed = static_cast<size_t>(std::count_if(
            r.items.begin(), r.items.end(), [](const DetectedItem& it) { return !it.filmTypeId.empty(); }));
        for (const Together& t : layoutsTogether(r.items, *type, {src.info().width, src.info().height}))
            if (t.clearlyTheirOwn(typed)) ruledOut.push_back(t.type);
    }
    // what this check hands back for the reading at one of the scales
    const auto handedBack = [&](DetectionResult d) {
        std::erase_if(d.warnings, [](const std::string& w) { return w.rfind("dpi_", 0) == 0; });
        char buf[96];
        if (measured->rfind("dpi_untrusted", 0) == 0)
            std::snprintf(buf, sizeof buf, "dpi_untrusted: tagged %.0f, measured %.0f", src.info().dpiX,
                          d.dpiUsed);
        else
            std::snprintf(buf, sizeof buf, "dpi_measured: %.0f", d.dpiUsed);
        d.warnings.emplace_back(buf);
        typeAllByLayout(d, src.info());
        return d;
    };
    Nothing best;
    // U100: stage A does not depend on the scale: one for every scale tried here (each pass made its own)
    std::optional<StageA> sa;
    for (const double dpi : dpis) {
        DetectParams p = params;
        p.dpiOverride = dpi;
        if (!sa && detail::g_groundReuse.load(std::memory_order_relaxed)) {
            sa = stageA(proxy, p, &seen);
            if (cancel.cancelled()) return cancelledError();
        }
        auto other = detectWithDpi(src, proxy, p, cancel, {}, sa ? &*sa : nullptr, false, true);
        if (!other && other.error().code == Errc::cancelled) return other.error();
        if (!other || other->items.empty()) continue;
        if (std::any_of(ruledOut.begin(), ruledOut.end(),
                        [&](const FilmType* t) { return t->id == other->items[0].filmTypeId; })) {
            const DetectionResult back = handedBack(*other);
            if (std::any_of(back.items.begin(), back.items.end(), [&](const DetectedItem& it) {
                    return !it.filmTypeId.empty() && it.filmTypeId != type->id;
                }))
                continue;
        }
        const std::ptrdiff_t n = found(*other);
        const double gain = probeScore(*other) - probeScore(r);
        if (2 * n <= static_cast<std::ptrdiff_t>(other->items.size()) ||
            n < static_cast<std::ptrdiff_t>(longs.size()) || n < foundNow ||
            gain < (n > foundNow ? 0.0 : 0.05) ||
            std::any_of(other->items.begin(), other->items.end(),
                        [&](const DetectedItem& it) {
                            return it.filmTypeId != other->items[0].filmTypeId || it.filmTypeId.empty();
                        }) ||
            (best && probeScore(*other) <= probeScore(*best)))
            continue;
        best = std::move(*other);
    }
    if (!best) return Nothing{};
    return Nothing{handedBack(std::move(*best))};
}

/// #168: a print whose picture was not found cannot be told from another film type with a card of the same
/// size (Polaroid 600 88 x 107 mm, Instax Wide 108 x 86 mm): it is not sure of its type.
void doubtTypesOfOneSize(DetectionResult& r) {
    const auto sidesOf = [](const FilmType& t) { return std::minmax(t.widthMm, t.heightMm); };
    for (DetectedItem& it : r.items) {
        const FilmType* type = findFilmType(it.filmTypeId);
        if (!type || it.confidence <= 0.7 ||
            std::find(it.reasons.begin(), it.reasons.end(), "inner_prior_fallback") == it.reasons.end())
            continue;
        const auto [w, h] = sidesOf(*type);
        // (photographed at an angle, the card's own shape is only known to a few %: any type may be another;
        // #170)
        if (!gives(it, "perspective") &&
            std::none_of(builtinFilmTypes().begin(), builtinFilmTypes().end(), [&](const FilmType& t) {
                const auto [tw, th] = sidesOf(t);
                return t.id != type->id && t.innerShape == ShapeKind::quad && std::abs(tw / w - 1.0) < 0.03 &&
                       std::abs(th / h - 1.0) < 0.03;
            }))
            continue;
        it.confidence = 0.7;
        if (std::find(it.reasons.begin(), it.reasons.end(), "film_type_uncertain") == it.reasons.end())
            it.reasons.emplace_back("film_type_uncertain");
    }
}

/// U124 (#145): a photo of several prints on a table. The prints whose types are known give the size of the
/// others in millimetres (detail::sizesOnTheTable), which tells an Instax Square (72 x 86 mm) from a Polaroid
/// 600 (88 x 107 mm) at any angle, while their proportions and margins are nearly the same. A print of
/// another type's size is read as that type inside its outline; an outline of no type's size is wrong
/// somewhere, so not sure. An outline of a picture's size is the picture of a card that cannot be seen (white
/// paper on white cloth): the card is placed around it.
Status typesOnTheTable(ImageSource& src, int proxyScale, const DetectParams& params,
                       const CancelToken& cancel, DetectionResult& r,
                       const std::function<const LabImage&()>& lab) {
    const auto without = [](DetectedItem& it, const char* reason) {
        std::erase_if(it.reasons, [&](const std::string& x) { return x == reason; });
    };
    const auto placed = [](const DetectedItem& it) {
        return gives(it, "inner_prior_fallback") || gives(it, "inner_circle_prior");
    };
    const SizeI photo{src.info().width, src.info().height};
    for (const detail::OnTheTable& o : detail::sizesOnTheTable(r.items, photo)) {
        DetectedItem& it = r.items[o.item];
        if (!o.type) {
            if (it.confidence <= 0.55) continue;
            it.confidence = 0.55;
            if (!gives(it, "size_implausible")) it.reasons.emplace_back("size_implausible");
            continue;
        }
        const bool typeOnly = it.confidence == 0.7 && gives(it, "film_type_uncertain");
        if (!o.picture && o.type->id == it.filmTypeId && o.onItsSide == (it.upright % 2 != 0)) {
            if (!typeOnly || !o.scaleSure || o.types > 1 || placed(it)) continue;
            it.confidence = std::min({0.8, it.outerConfidence, it.innerConfidence});
            without(it, "film_type_uncertain");
            continue;
        }
        std::vector<DetectedItem> again{it};
        DetectedItem& now = again[0];
        now.filmTypeId = o.type->id;
        without(now, "film_type_uncertain");
        if (o.picture) {
            if (it.confidence >= 0.8 || !o.card) continue;
            now.outer = Shape::fromQuad(*o.card);
            now.upright = o.upright;
            const double side = std::sqrt(area(now.outer));
            const Shape within = expandShape(now.outer, -0.04 * side);
            const bool free =
                std::all_of(o.card->p.begin(), o.card->p.end(),
                            [&](Vec2 p) {
                                return p.x >= 0 && p.y >= 0 && p.x <= static_cast<double>(photo.w) &&
                                       p.y <= static_cast<double>(photo.h);
                            }) &&
                std::none_of(r.items.begin(), r.items.end(), [&](const DetectedItem& other) {
                    if (&other == &it) return false;
                    const auto& a = other.outer.quad.p;
                    return contains(now.outer, centroid(other.outer)) ||
                           contains(other.outer, centroid(now.outer)) ||
                           std::any_of(within.quad.p.begin(), within.quad.p.end(),
                                       [&](Vec2 p) { return contains(other.outer, p); }) ||
                           (other.outer.kind == ShapeKind::quad &&
                            std::any_of(a.begin(), a.end(), [&](Vec2 p) { return contains(within, p); }));
                });
            if (!free) continue;
        }
        const double was = it.confidence;
        FK_TRY(detail::readPicturesAgain(src, lab(), proxyScale, params, again, cancel, true));
        if (again.empty() || now.filmTypeId != o.type->id) continue;
        if (o.picture) {
            if (placed(now)) continue;
            now.confidence = std::min(now.confidence, 0.55); // only placed: always review
            if (!gives(now, "low_frame_contrast")) now.reasons.emplace_back("low_frame_contrast");
        } else if (!typeOnly || !o.scaleSure || o.types > 1) {
            // its own picture said another type than its size
            now.confidence = std::min({now.confidence, 0.7, placed(now) ? was : 0.7});
            now.reasons.emplace_back("film_type_uncertain");
        }
        it = std::move(now);
    }
    return {};
}

/// U143 (#144): two sure prints of a photo lie on one table. Where no plane gives both the sizes of their
/// types, within the millimetre or two that real cards are bent by, the smaller one is in doubt: a dark
/// window in the picture of a cut print had an Instax Mini's shape (0.80, 10 mm too narrow beside a Polaroid
/// 600). With more prints `typesOnTheTable` asks all of them.
void doubtTheSmallerOfTwo(std::vector<DetectedItem>& items, const ImageInfo& info) {
    std::vector<DetectedItem*> sure;
    for (DetectedItem& it : items)
        if (it.confidence > 0.7 && !it.filmTypeId.empty()) sure.push_back(&it);
    if (sure.size() != 2) return;
    const auto off = detail::offOnOneTable(*sure[0], *sure[1], {info.width, info.height});
    if (!off || *off <= 2.4) return;
    DetectedItem& it = area(sure[0]->outer) < area(sure[1]->outer) ? *sure[0] : *sure[1];
    it.confidence = 0.55;
    if (!gives(it, "size_implausible")) it.reasons.emplace_back("size_implausible");
}

/// Whether a side of the picture found lies on the card's own edge: every film type leaves a margin there, so
/// either the card's edge or the picture's was taken for the other one. (Not at the border of the scan, which
/// may cut the card.)
bool missesAMargin(const DetectedItem& it, const ImageInfo& info) {
    const FilmType* t = findFilmType(it.filmTypeId);
    if (!t || t->innerShape != ShapeKind::quad || it.outer.kind != ShapeKind::quad ||
        it.inner.kind != ShapeKind::quad || gives(it, "frame_cut_off"))
        return false;
    const double least =
        std::min({t->imageLeftMm, t->imageTopMm, t->widthMm - t->imageLeftMm - t->imageWidthMm,
                  t->heightMm - t->imageTopMm - t->imageHeightMm}) /
        std::max(t->widthMm, t->heightMm);
    const auto& o = it.outer.quad.p;
    const double longSide = std::max(norm(o[1] - o[0]), norm(o[2] - o[1]));
    const double w = info.width, h = info.height, border = 0.01 * longSide;
    for (size_t k = 0; k < 4; ++k) {
        const Vec2 a = o[k], b = o[(k + 1) % 4];
        const Vec2 mid = (a + b) * 0.5;
        if (mid.x < border || mid.y < border || mid.x > w - border || mid.y > h - border) continue;
        const auto& i = it.inner.quad.p;
        const Vec2 side = b - a, in = (i[k] + i[(k + 1) % 4]) * 0.5 - a;
        const double away = std::abs(side.x * in.y - side.y * in.x) / std::max(1.0, norm(side));
        if (away < 0.3 * least * longSide) return true;
    }
    return false;
}
/// A print without one of its margins, or with a picture of another size than its film type's, is unsure,
/// whatever else was measured: its outline or its picture area is wrong, and with them often the film type
/// (small files, #167).
void doubtMisplacedPictures(DetectionResult& r, const ImageInfo& info) {
    for (DetectedItem& it : r.items)
        if (it.confidence > 0.55 && (missesAMargin(it, info) || !detail::pictureOfItsTypesSize(it))) {
            it.confidence = 0.55;
            if (!gives(it, "inner_asymmetric")) it.reasons.emplace_back("inner_asymmetric");
        }
}
/// U101 (#180): a print that the scan's border cuts off has its type from what is left of its outline, and
/// with its picture placed, not found, nothing else speaks for it: a Polaroid 600 with 35 mm cut off its
/// length is the size of an Instax Square.
void doubtCutPrintsWithoutAPicture(DetectionResult& r) {
    for (DetectedItem& it : r.items)
        if (cutWithoutAPicture(it)) {
            it.confidence = std::min(it.confidence, 0.7);
            if (!gives(it, "film_type_uncertain")) it.reasons.emplace_back("film_type_uncertain");
        }
}
/// #131: a file that is one print has its type from its shape when its resolution is not known. A white
/// margin that cannot be told from the paper (1 or 2 levels) makes a Polaroid 600 the shape of an Instax
/// Square; its picture is then a little small for that type.
/// (U112, #180: or its picture is no rectangle. Two scans of four Polaroid 600 on a white lid, read as one
/// print of the file's size, had an Instax Square's margins by chance; opposite sides of the "picture"
/// differed by 4 and 5 %. In 95 real pictures of one print they differ by 1.8 % at most.)
void doubtTheShapeOfTheFile(DetectionResult& r) {
    if (r.items.size() != 1 || std::none_of(r.warnings.begin(), r.warnings.end(),
                                            [](const std::string& w) { return w.rfind("dpi_", 0) == 0; }))
        return;
    DetectedItem& it = r.items[0];
    if (it.confidence <= 0.7 || !gives(it, "print_fills_scan") ||
        (detail::pictureOfItsTypesSize(it, 0.05) && detail::pictureIsARectangle(it)))
        return;
    it.confidence = 0.7;
    if (!gives(it, "film_type_uncertain")) it.reasons.emplace_back("film_type_uncertain");
}

/// U098: a file that is one print at its resolution tag was confirmed by that tag (0.9) whatever its size: it
/// only had to lie within 8 mm below and 12 mm above a card (`scanIsOneCard`), which leaves room for a
/// margin. With no margin found the outline is the file. A file smaller than its card is a print cropped
/// inside its frame, and the outline is all there is of it. A file larger than its card by more than the size
/// tolerance holds something that is not that card, so its outline lies outside the card and the tag confirms
/// nothing: a crop inside a Polaroid 600 tagged 15 % too high (74 × 90 mm) is an Instax Square's shape but 2
/// and 5 mm larger than one (9 of the 20 sure wrong types of the tagged set).
void doubtAFileLargerThanItsCard(DetectionResult& r) {
    if (r.items.size() != 1 || r.dpiUsed <= 0 ||
        std::any_of(r.warnings.begin(), r.warnings.end(),
                    [](const std::string& w) { return w.rfind("dpi_", 0) == 0; }))
        return; // (a file whose resolution was not taken from its tag: `doubtTheShapeOfTheFile`)
    DetectedItem& it = r.items[0];
    const FilmType* type = findFilmType(it.filmTypeId);
    if (!type || it.confidence <= 0.7 || !gives(it, "print_fills_scan") || it.outer.kind != ShapeKind::quad)
        return;
    const auto& q = it.outer.quad.p;
    const double mm = 25.4 / r.dpiUsed;
    const double w = 0.5 * (norm(q[1] - q[0]) + norm(q[2] - q[3])) * mm,
                 h = 0.5 * (norm(q[3] - q[0]) + norm(q[2] - q[1])) * mm;
    const double off = SizeTol{}.of(*type);
    const auto [a, b] = std::minmax(w, h);
    const auto [ta, tb] = std::minmax(type->widthMm, type->heightMm);
    if (a - ta < off && b - tb < off) return;
    it.confidence = 0.7;
    if (!gives(it, "film_type_uncertain")) it.reasons.emplace_back("film_type_uncertain");
}

/// A print without one of its margins takes the reading `again` made as in the search at an angle, which
/// looks for the picture inside the outline alone, when that one lies in the same place and has all margins
/// and a picture of the type's size. The film type stays, except for a single print in a file without a
/// trusted resolution, whose type came from the same mistake.
void takeMissingMargins(DetectionResult& r, const std::vector<DetectedItem>& again, const ImageInfo& info) {
    const bool alone = r.items.size() == 1 && !dpiTagTrusted(info);
    for (DetectedItem& it : r.items) {
        if (!missesAMargin(it, info)) continue;
        const auto& o = it.outer.quad.p;
        const double longSide = std::max(norm(o[1] - o[0]), norm(o[2] - o[1]));
        const auto samePlace = [&](const DetectedItem& t) {
            if (t.outer.kind != ShapeKind::quad) return false;
            // (the outline itself may be the wrong one of the two, by one margin)
            for (const Vec2 c : o)
                if (std::none_of(t.outer.quad.p.begin(), t.outer.quad.p.end(), [&](const Vec2 d) {
                        return norm(c - d) < (alone ? 0.08 : 0.01) * longSide;
                    }))
                    return false;
            return true;
        };
        for (const DetectedItem& t : again) {
            const FilmType* type = findFilmType(t.filmTypeId);
            if (!type || t.confidence < 0.7 || t.inner.kind != ShapeKind::quad ||
                (t.filmTypeId != it.filmTypeId && !alone) || !samePlace(t) || missesAMargin(t, info) ||
                !detail::pictureOfItsTypesSize(t) || gives(t, "frame_cut_off") || gives(t, "perspective") ||
                gives(t, "inner_prior_fallback"))
                continue;
            if (t.filmTypeId != it.filmTypeId) {
                const auto& q = t.outer.quad.p;
                r.dpiUsed = std::max(norm(q[1] - q[0]), norm(q[2] - q[1])) /
                            std::max(type->widthMm, type->heightMm) * 25.4;
                std::erase_if(r.warnings, [](const std::string& w) { return w.rfind("dpi_", 0) == 0; });
                char buf[96];
                if (info.dpiX > 0)
                    std::snprintf(buf, sizeof buf, "dpi_untrusted: tagged %.0f, measured %.0f", info.dpiX,
                                  r.dpiUsed);
                else
                    std::snprintf(buf, sizeof buf, "dpi_measured: %.0f", r.dpiUsed);
                r.warnings.emplace_back(buf);
            }
            it = t;
            break;
        }
    }
}

/// The checks of what the search for upright rectangles found in `proxy`.
Result<DetectionResult> checked(ImageSource& src, const Proxy& proxy, const DetectParams& params,
                                const CancelToken& cancel, DetectionResult r, ProxyGround& seen) {
    if (params.dpiOverride > 0 || params.tmpl) return r;
    auto other = atTheOutlinesScale(src, proxy, params, cancel, r, seen);
    if (!other) return other.error();
    if (*other) r = std::move(**other);
    auto c = recheckOneCard(src, proxy, params, cancel, r, seen);
    if (!c) return c.error();
    if (*c) r = std::move(**c);
    doubtMisplacedPictures(r, src.info());
    doubtCutPrintsWithoutAPicture(r);
    doubtTypesOfOneSize(r);
    doubtTheShapeOfTheFile(r);
    doubtAFileLargerThanItsCard(r);
    detail::doubtTypesFarFromTheTag(r, detail::tellingTag(src.info()));
    for (DetectedItem& it : r.items) {
        const double before = it.confidence;
        detail::doubtAPictureOfAnotherShape(it);
        // U138 (#127): the cards of a Polaroid 600 and an Instax Square have nearly one shape. Where no tag
        // gives the size, the picture's box is what told them apart.
        if (it.confidence < before && !dpiTagTrusted(src.info()) &&
            (it.filmTypeId == "polaroid_600" || it.filmTypeId == "instax_square") &&
            !gives(it, "film_type_uncertain"))
            it.reasons.emplace_back("film_type_uncertain");
    }
    return r;
}
/// The search for upright rectangles. Its checks follow once the proxy is chosen (`checked`).
/// `ground`: how the ground was read.
Result<DetectionResult> detectUpright(ImageSource& src, const Proxy& proxy, const DetectParams& params,
                                      const CancelToken& cancel, const ProgressFn& progress, Ground* ground,
                                      ProxyGround& seen) {
    auto r = detectEveryPass(src, proxy, params, cancel, progress, ground, seen);
    if (r && params.dpiOverride <= 0 && !params.tmpl) typeAllByLayout(*r, src.info());
    return r;
}
bool leavesThingsOut(const DetectionResult& r) {
    return std::any_of(r.warnings.begin(), r.warnings.end(),
                       [](const std::string& w) { return w.rfind("possible_missed", 0) == 0; });
}
/// detectUpright with the reading of the ground that shows more; `params.wideGround` says which one it was.
/// A ground of two levels (a sheet under the prints that ends inside the scan) looks to the narrow reading
/// like one ground and a large thing on it, and prints are lost: when a print is unsure there or the ground
/// looks like two levels, the wide reading is tried as well.
Result<DetectionResult> readTheGround(ImageSource& src, const Proxy& proxy, DetectParams& params,
                                      const CancelToken& cancel, const ProgressFn& progress,
                                      ProxyGround& seen) {
    Ground ground = Ground::plain;
    auto r = detectUpright(src, proxy, params, cancel, progress, &ground, seen);
    if (!r || params.tmpl || ground == Ground::plain) return r;
    if (ground == Ground::wideForTheBorder || ground == Ground::wideWithReserve ||
        ground == Ground::wideSettled) {
        // #177: what stands out along the border may be prints that the file cuts off, not a second ground:
        // tried when the wide reading shows none, an unsure one, leaves things out, or gives the whole file
        // as one print
        const bool wholeFile = r->items.size() == 1 && gives(r->items[0], "print_fills_scan");
        // U109 (#188): nor where the wide reading holds more things than a scan can hold prints. They are the
        // pieces of something else, or small pictures of prints (a photo of 50 cards tagged 96 dpi, where a
        // card would fill half of it), and a lower limit makes more of them: three more readings took 5 s of
        // 7 and none was ever taken.
        if (std::find(r->warnings.begin(), r->warnings.end(), "too_many_candidates") != r->warnings.end())
            return r;
        // the reserve is for pale frames taken for ground: nothing found, things left out, pictures alone, or
        // several prints read as one (its picture is not where it belongs)
        // (U100: also prints that touch and were split by guess: on patterned grounds the reserve reads them
        // as whole cards. A thing on the scan's border that is no card does not ask for it: in 600 scans on
        // patterned grounds that brought one print back and split another.)
        // (U101: a whole file whose picture is not where it belongs gets its mark only from the checks that
        // follow the readings (`doubtMisplacedPictures`), so the same is asked here. And pictures alone may
        // have no mark at all: things of no film type's size and nothing else. Cuts of a real scan of four
        // Polaroid 600 with one or two prints whole gave the file as one Instax Mini, or two pictures of no
        // type at a resolution 27 % off.)
        // (U104: and a whole file read far from a tag that says something: at the tag the file is larger
        // than any card.)
        const bool farFromTheTag = detail::farFromTheTag(detail::tellingTag(src.info()), r->dpiUsed);
        const auto framesMayBeLost = [&](const DetectedItem& it) {
            return gives(it, "frame_not_visible") ||
                   (gives(it, "print_fills_scan") &&
                    (gives(it, "inner_asymmetric") || missesAMargin(it, src.info()) ||
                     !detail::pictureOfItsTypesSize(it) || !detail::pictureIsARectangle(it) ||
                     farFromTheTag)) ||
                   gives(it, "touching_split");
        };
        // (U103: pictures alone are several things. One thing of no film type and nothing else is the scan's
        // subject, a photo of one print or of none: a phone photo of one print was read eight times instead
        // of twice for the same result, on the file's proxy and on the smoothed one. In 1600 scans and
        // photos read with this reserve, it was taken for things without a mark only where there were three.)
        const bool picturesAlone =
            r->items.size() >= 2 && std::all_of(r->items.begin(), r->items.end(),
                                                [](const DetectedItem& it) { return it.filmTypeId.empty(); });
        // (U110: a ground that had to settle first asks as a calm one does, except for one thing alone that
        // has no film type or is the whole file.)
        const bool oneThing = r->items.size() == 1 && (wholeFile || r->items[0].filmTypeId.empty());
        if ((ground == Ground::wideWithReserve || (ground == Ground::wideSettled && oneThing)) &&
            !r->items.empty() && !leavesThingsOut(*r) && !picturesAlone &&
            std::none_of(r->items.begin(), r->items.end(), framesMayBeLost))
            return r;
        // (U113: or gives one print in less than half of the file. Something stood out along the border, so
        // the rest is not empty: four pale prints with the right half cut off were one of them at 0.80.)
        const bool onePartOfTheFile =
            r->items.size() == 1 && area(r->items[0].outer) < 0.5 * static_cast<double>(src.info().width) *
                                                                  static_cast<double>(src.info().height);
        if (!wholeFile && !onePartOfTheFile && !leavesThingsOut(*r) && !r->items.empty() &&
            std::all_of(r->items.begin(), r->items.end(),
                        [](const DetectedItem& it) { return it.confidence >= 0.6; }))
            return r;
        // #180: prints that nearly touch on a pale ground stay joined at the usual weak limit of that reading
        // (the shade between them), so it is read with a higher one when it shows nothing more
        // (U101: compared by `evidenceAgainst`: the halves of a print split by guess counted 0.3 each, so a
        // reading that shows the print whole and sure gained 0.4 and was not taken.)
        std::optional<DetectParams> chosen;
        for (const double weakLimit : {1.0, 1.2, 1.4}) {
            DetectParams narrow = params;
            narrow.narrowGround = true;
            narrow.weakLimit = weakLimit;
            auto other = detectUpright(src, proxy, narrow, cancel, {}, &ground, seen);
            if (!other && other.error().code == Errc::cancelled) return other;
            if (!other || (wholeFile && other->items.size() < 2)) continue;
            if (detail::evidenceAgainst(*other, *r) <
                detail::evidenceAgainst(*r, *other) + (chosen ? 1e-9 : 0.5))
                continue;
            r = std::move(other);
            chosen = narrow;
            if (std::all_of(r->items.begin(), r->items.end(),
                            [](const DetectedItem& it) { return it.confidence >= 0.8; }))
                break;
        }
        if (chosen) params = *chosen;
        return r;
    }
    if (ground == Ground::narrow && std::all_of(r->items.begin(), r->items.end(),
                                                [](const DetectedItem& it) { return it.confidence >= 0.6; }))
        return r;
    DetectParams wide = params;
    wide.wideGround = true;
    auto other = detectUpright(src, proxy, wide, cancel, {}, &ground, seen);
    if (!other && other.error().code == Errc::cancelled) return other;
    if (!other) return r;
    // clearly more, or as much with fewer unsure prints (a card that the narrow reading cuts in two)
    const auto unsure = [](const DetectionResult& d) {
        return std::count_if(d.items.begin(), d.items.end(),
                             [](const DetectedItem& it) { return it.confidence < 0.6; });
    };
    const double gain = probeScore(*other) - probeScore(*r);
    if (gain < 0.5 && (gain < 0 || unsure(*other) >= unsure(*r))) return r;
    params.wideGround = true;
    return other;
}
/// #181: one dark frame in a scan puts the strong limit at its cap, far above a pale card with a bright
/// picture beside it: that card has no strong pixel and is only counted as possibly missed. A second reading
/// takes the limit a scan of pale prints alone has.
Result<DetectionResult> detectOnTheGround(ImageSource& src, const Proxy& proxy, DetectParams& params,
                                          const CancelToken& cancel, const ProgressFn& progress,
                                          ProxyGround& seen) {
    auto r = readTheGround(src, proxy, params, cancel, progress, seen);
    if (!r || params.tmpl || !leavesThingsOut(*r)) return r;
    DetectParams low = params;
    low.strongAtFloor = true;
    Ground ground = Ground::plain;
    auto other = detectUpright(src, proxy, low, cancel, {}, &ground, seen);
    if (!other && other.error().code == Errc::cancelled) return other;
    if (!other || probeScore(*other) < probeScore(*r) + 0.5) return r;
    params = low;
    return other;
}
/// #183: a thing of a film type whose picture was only placed, in a file without a trusted resolution: its
/// type and the resolution rest on its outline alone, and the dark half of a picture has a card's shape too.
/// (One that the scan's border cuts keeps its box: nothing here says what it is.)
/// U126 (#115): so is a thing of no print's size (`size_implausible`): the picture of a white card on a white
/// cloth, whose paper was taken for the cloth.
bool mayBePartOfAPicture(const DetectedItem& it) {
    return (it.filmTypeId.empty() ? gives(it, "size_implausible") : gives(it, "inner_prior_fallback")) &&
           it.confidence < 0.6 && it.outer.kind == ShapeKind::quad && !gives(it, "frame_not_visible") &&
           !gives(it, "touches_scan_edge") && !gives(it, "print_fills_scan");
}
/// U126 (#116): a print whose type is in doubt between two cards of nearly the same shape.
bool typeInDoubt(const DetectedItem& it) {
    return !it.filmTypeId.empty() && it.confidence < 0.8 && gives(it, "film_type_uncertain") &&
           it.outer.kind == ShapeKind::quad && !gives(it, "print_fills_scan") &&
           !gives(it, "touches_scan_edge");
}
/// U129: a print whose picture is not where its film type has it. Without a trusted resolution the type may
/// be wrong: every card of a table was found as an Instax Square, with no picture in its place.
bool pictureOffItsPlace(const DetectedItem& it) {
    return !it.filmTypeId.empty() && it.confidence < 0.6 && gives(it, "inner_asymmetric") &&
           it.outer.kind == ShapeKind::quad && !gives(it, "print_fills_scan") &&
           !gives(it, "touches_scan_edge");
}
/// U129: one print alone does not decide the type of the others, but where one is nearer to another type of
/// its shape no print is sure of this one, unless its own picture shows it: all have one resolution.
void doubtTypesOneSpeaksAgainst(DetectionResult& r, const ImageInfo& info) {
    const bool measured = std::any_of(r.warnings.begin(), r.warnings.end(), [](const std::string& w) {
        return w.rfind("dpi_untrusted", 0) == 0 || w.rfind("dpi_measured", 0) == 0;
    });
    // (the type of a hint says nothing)
    const auto hasType = [](const DetectedItem& it) {
        return !it.filmTypeId.empty() && it.confidence >= 0.5;
    };
    const auto first = std::find_if(r.items.begin(), r.items.end(), hasType);
    if (!measured || r.items.size() < 2 || first == r.items.end()) return;
    detail::doubtTypesWithoutAPicture(r.items);
    const std::string own = first->filmTypeId;
    if (std::any_of(r.items.begin(), r.items.end(),
                    [&](const DetectedItem& it) { return hasType(it) && it.filmTypeId != own; }))
        return;
    const FilmType* type = findFilmType(own);
    if (!type) return;
    const auto typed = static_cast<size_t>(std::count_if(r.items.begin(), r.items.end(), hasType));
    for (const Together& t : layoutsTogether(r.items, *type, {info.width, info.height})) {
        if (t.nearer.empty() || t.clearlyTheirOwn(typed)) continue;
        for (size_t i = 0; i < r.items.size(); ++i) {
            DetectedItem& it = r.items[i];
            const bool showsItsType = std::any_of(t.prints.begin(), t.prints.end(),
                                                  [&](const auto& print) { return print.first == i; }) &&
                                      std::find(t.nearer.begin(), t.nearer.end(), i) == t.nearer.end();
            if (it.filmTypeId != own || it.confidence <= 0.7 || showsItsType) continue;
            it.confidence = 0.7;
            if (!gives(it, "film_type_uncertain")) it.reasons.emplace_back("film_type_uncertain");
        }
    }
}
/// Whether the outline of a print is all of its card, seen straight on.
bool wholeCard(const DetectedItem& it) {
    return !it.filmTypeId.empty() && it.confidence >= 0.5 && it.outer.kind == ShapeKind::quad &&
           !gives(it, "perspective") && !gives(it, "touches_scan_edge") && !gives(it, "frame_cut_off") &&
           !gives(it, "touching_split");
}
/// U129: the resolution (px/mm) on which the outlines of the whole prints of a file agree, each as a card of
/// its film type: along the short sides and along the long ones. `but`: left out. Nothing for fewer than two
/// prints, or when not two thirds of them are within 1.5 %.
std::optional<std::array<double, 2>> scaleOfThePrints(const std::vector<DetectedItem>& items,
                                                      const DetectedItem* but) {
    std::array<std::vector<double>, 2> scales;
    for (const DetectedItem& o : items) {
        const FilmType* t = findFilmType(o.filmTypeId);
        if (&o == but || !t || !wholeCard(o)) continue;
        const auto px = sidesOfOutline(o);
        scales[0].push_back(px[0] / std::min(t->widthMm, t->heightMm));
        scales[1].push_back(px[1] / std::max(t->widthMm, t->heightMm));
    }
    if (scales[0].size() < 2) return std::nullopt;
    std::array<double, 2> all{};
    for (size_t k = 0; k < 2; ++k) {
        all[k] = cv::median(scales[k]);
        const auto near = std::count_if(scales[k].begin(), scales[k].end(),
                                        [&](double x) { return std::abs(x / all[k] - 1.0) <= 0.015; });
        if (3 * static_cast<size_t>(near) < 2 * scales[k].size()) return std::nullopt;
    }
    return all;
}
/// U129: whether the print `it` is 4 % or more off its card's size at the resolution on which the others
/// agree. All prints of one file share it: a side of this one lies on its shadow or on something beside it,
/// or it is of another type.
bool offTheOthersSize(const DetectedItem& it, const std::vector<DetectedItem>& items) {
    const FilmType* t = findFilmType(it.filmTypeId);
    if (!t || !wholeCard(it)) return false;
    const auto others = scaleOfThePrints(items, &it);
    if (!others) return false;
    const auto px = sidesOfOutline(it);
    const double shorter = px[0] / std::min(t->widthMm, t->heightMm) / (*others)[0],
                 longer = px[1] / std::max(t->widthMm, t->heightMm) / (*others)[1];
    return std::max(std::abs(shorter - 1.0), std::abs(longer - 1.0)) >= 0.04;
}
/// Such a print is not sure.
void doubtOddSizes(std::vector<DetectedItem>& items) {
    std::vector<size_t> odd;
    for (size_t i = 0; i < items.size(); ++i)
        if (offTheOthersSize(items[i], items)) odd.push_back(i);
    for (const size_t i : odd) {
        items[i].confidence = std::min(items[i].confidence, 0.7);
        if (!gives(items[i], "size_implausible")) items[i].reasons.emplace_back("size_implausible");
    }
}
/// U152 (#201): the film types by which whole prints of different sizes have one resolution (2 %), as all
/// prints of a flat file do. An Instax Mini beside a square card of its height (86 mm) makes that one an
/// Instax Square, while the few pixels of a small file's margins may look more like a Polaroid 600's. At
/// least two thirds of the prints must agree, and no other set of types may do as well. Sets those types and
/// returns the prints they were settled for.
std::vector<size_t> typesOfOneScale(std::vector<DetectedItem>& items, SizeI photo) {
    constexpr double kWithin = 0.02, kFarthestOff = 5.0;
    struct May {
        const FilmType* type = nullptr;
        double off = 0;
        int upright = 0;
        std::array<double, 2> scale{}; // px/mm along the short sides and along the long ones
    };
    std::vector<std::pair<size_t, std::vector<May>>> prints;
    for (size_t i = 0; i < items.size(); ++i) {
        if (!wholeCard(items[i])) continue;
        const auto px = sidesOfOutline(items[i]);
        std::vector<May> may;
        for (const detail::LayoutOff& o : detail::layoutOffs(items[i], photo, true))
            if (o.off <= kFarthestOff || o.type->id == items[i].filmTypeId)
                may.push_back({o.type,
                               o.off,
                               (4 - o.quarterTurns) % 4,
                               {px[0] / std::min(o.type->widthMm, o.type->heightMm),
                                px[1] / std::max(o.type->widthMm, o.type->heightMm)}});
        prints.emplace_back(i, std::move(may));
    }
    struct Agreed {
        std::vector<std::pair<size_t, May>> of;
        double off = 0;
    };
    const auto sameTypes = [](const Agreed& a, const Agreed& b) {
        return a.of.size() == b.of.size() &&
               std::equal(a.of.begin(), a.of.end(), b.of.begin(), [](const auto& x, const auto& y) {
                   return x.first == y.first && x.second.type == y.second.type;
               });
    };
    Agreed best, next;
    for (const auto& [from, mays] : prints)
        for (const May& at : mays) {
            Agreed a;
            for (const auto& [i, others] : prints) {
                const May* fits = nullptr;
                for (const May& m : others)
                    if (std::abs(m.scale[0] / at.scale[0] - 1.0) <= kWithin &&
                        std::abs(m.scale[1] / at.scale[1] - 1.0) <= kWithin && (!fits || m.off < fits->off))
                        fits = &m;
                if (!fits) continue;
                a.of.emplace_back(i, *fits);
                a.off += fits->off;
            }
            // (prints of one size agree as any type)
            const bool twoSizes = std::any_of(a.of.begin(), a.of.end(), [&](const auto& x) {
                return std::abs(x.second.type->widthMm * x.second.type->heightMm /
                                    (a.of[0].second.type->widthMm * a.of[0].second.type->heightMm) -
                                1.0) > 0.1;
            });
            if (!twoSizes || sameTypes(a, best)) continue;
            if (a.of.size() > best.of.size() || (a.of.size() == best.of.size() && a.off < best.off)) {
                next = std::move(best);
                best = std::move(a);
            } else if (a.of.size() > next.of.size()) {
                next = std::move(a);
            }
        }
    std::vector<size_t> settled;
    if (3 * best.of.size() < 2 * prints.size() || next.of.size() == best.of.size()) return settled;
    for (const auto& [i, m] : best.of) {
        if (items[i].filmTypeId != m.type->id) items[i].upright = m.upright;
        items[i].filmTypeId = m.type->id;
        settled.push_back(i);
    }
    return settled;
}
/// The prints were given their types anew: the resolution is the one their outlines then agree on.
void measureAgain(DetectionResult& r, const ImageInfo& info) {
    const auto measured = std::find_if(r.warnings.begin(), r.warnings.end(), [](const std::string& w) {
        return w.rfind("dpi_untrusted", 0) == 0 || w.rfind("dpi_measured", 0) == 0;
    });
    const auto scale = scaleOfThePrints(r.items, nullptr);
    if (measured == r.warnings.end() || !scale) return;
    const double dpi = 0.5 * ((*scale)[0] + (*scale)[1]) * 25.4;
    if (std::abs(dpi / r.dpiUsed - 1.0) < 0.005) return;
    r.dpiUsed = dpi;
    char buf[96];
    if (measured->rfind("dpi_untrusted", 0) == 0)
        std::snprintf(buf, sizeof buf, "dpi_untrusted: tagged %.0f, measured %.0f", info.dpiX, dpi);
    else
        std::snprintf(buf, sizeof buf, "dpi_measured: %.0f", dpi);
    *measured = buf;
}
/// U142 (#144): a photo that was cropped to about a film type's proportions was read as one print of that
/// type: up to 0.70 without a picture found in it. Where the resolution tag does not say so too, such a print
/// needs paper at the file's sides.
bool isAPhotoTakenForAPrint(const DetectionResult& r, const Proxy& proxy) {
    if (r.items.size() != 1 || !gives(r.items[0], "print_fills_scan") ||
        std::none_of(r.warnings.begin(), r.warnings.end(),
                     [](const std::string& w) { return w.rfind("dpi_", 0) == 0; }))
        return false;
    // (a frame with a pattern has no such paper, either: there the picture that was found speaks for the
    // print)
    const bool pictureFound =
        !gives(r.items[0], "inner_prior_fallback") && !gives(r.items[0], "inner_circle_prior");
    if (pictureFound && !(gives(r.items[0], "film_type_uncertain") && r.items[0].confidence < 0.8))
        return false;
    return !detail::hasPaperAtItsSides(proxy);
}
/// U135 (#115): prints that were photographed at an angle are not returned without the perspective
/// correction, but the file is told to hold them: `prints_at_an_angle: N`. (Only where no print was found in
/// their place. A photo that is taken for one print, and leaves later, is not in anything's place.)
void tellOfPrintsAtAnAngle(DetectionResult& r, const std::vector<DetectedItem>& cards, bool photo) {
    const auto n = std::count_if(cards.begin(), cards.end(), [&](const DetectedItem& c) {
        return c.confidence >= 0.6 && !c.filmTypeId.empty() && gives(c, "perspective") &&
               (photo || std::none_of(r.items.begin(), r.items.end(), [&](const DetectedItem& it) {
                    return it.confidence >= 0.5 &&
                           (contains(c.outer, centroid(it.outer)) || contains(it.outer, centroid(c.outer)));
                }));
    });
    if (n > 0) r.warnings.push_back("prints_at_an_angle: " + std::to_string(n));
}
/// U126 (#116), U129: a thing that says no more than that something is there.
bool onlyAHint(const DetectedItem& it) {
    return it.confidence < 0.5;
}
/// U154: whether a card is as large as its film type at the file's resolution (6 %: a tag may be that far
/// off).
bool ofItsSize(const DetectedItem& it, double dpi) {
    const FilmType* t = findFilmType(it.filmTypeId);
    if (!t || dpi <= 0) return false;
    const auto px = sidesOfOutline(it);
    return std::abs(px[0] * 25.4 / dpi / std::min(t->widthMm, t->heightMm) - 1.0) <= 0.06 &&
           std::abs(px[1] * 25.4 / dpi / std::max(t->widthMm, t->heightMm) - 1.0) <= 0.06;
}
/// U154: the prints that came to the `had` ones of before are no longer missed.
void foundAfterAll(DetectionResult& r, size_t had) {
    const auto at = std::find_if(r.warnings.begin(), r.warnings.end(),
                                 [](const std::string& w) { return w.rfind("possible_missed: ", 0) == 0; });
    if (at == r.warnings.end() || r.items.size() <= had) return;
    const int left = std::atoi(at->c_str() + 17) - static_cast<int>(r.items.size() - had);
    if (left > 0)
        *at = "possible_missed: " + std::to_string(left);
    else
        r.warnings.erase(at);
}
/// U136 (#144): a photo that shows a print clearly at an angle was not made on a scanner's glass. What the
/// search for upright cards makes of such prints, or of prints that run out of the photo, is no hint of a
/// print but a wrong box: over several of them, across one, or around the part of a cut one. It is marked
/// here and leaves with `dropMarkedHints` when the reading is chosen: which one is taken must not depend on
/// it.
constexpr const char* kWrongHint = "wrong_hint";
/// Whether these two outlines have the same corners, within 3 % of the longer side.
bool sameCorners(const Shape& a, const Shape& b) {
    if (a.kind != ShapeKind::quad || b.kind != ShapeKind::quad) return false;
    const RectD box = boundsOf(a);
    const double most = 0.03 * std::max(box.x1 - box.x0, box.y1 - box.y0);
    return std::all_of(a.quad.p.begin(), a.quad.p.end(), [&](const Vec2& p) {
        return std::any_of(b.quad.p.begin(), b.quad.p.end(),
                           [&](const Vec2& q) { return norm(p - q) <= most; });
    });
}
void markHintsInAPhotoAtAnAngle(std::vector<DetectedItem>& items, const std::vector<DetectedItem>& cards,
                                const ImageInfo& info) {
    std::vector<const DetectedItem*> turned;
    for (const DetectedItem& c : cards)
        if (c.confidence >= 0.6 && !c.filmTypeId.empty() && gives(c, "perspective")) turned.push_back(&c);
    if (turned.empty()) return;
    for (DetectedItem& it : items) {
        if (!onlyAHint(it)) continue;
        // (U152, #202: the outline of a whole print that both searches agree on is no wrong box)
        if (!it.filmTypeId.empty() && std::any_of(turned.begin(), turned.end(), [&](const DetectedItem* c) {
                return sameCorners(c->outer, it.outer);
            }))
            continue;
        std::vector<DetectedItem> alone{it};
        onlyCompletePictures(alone, info);
        if (alone.empty() || std::any_of(turned.begin(), turned.end(), [&](const DetectedItem* c) {
                return contains(c->outer, centroid(it.outer)) || contains(it.outer, centroid(c->outer));
            }))
            it.reasons.emplace_back(kWrongHint);
    }
}
void dropMarkedHints(DetectionResult& r, const DetectParams& params) {
    if (std::erase_if(r.items, [](const DetectedItem& it) { return gives(it, kWrongHint); }) > 0)
        countAgain(r, params);
}
/// U140 (#144): a scan of several prints, cropped between them, has about the shape of one, with the gap in
/// its "picture". An unsure print that is the whole file is left out then.
void dropAFileOfCutPrints(DetectionResult& r, const Proxy& proxy, const ImageInfo& info,
                          const DetectParams& params) {
    const double all = static_cast<double>(info.width) * static_cast<double>(info.height);
    const auto isTheFile = [&](const DetectedItem& it) {
        return it.confidence < 0.6 && !it.filmTypeId.empty() && area(it.outer) > 0.8 * all;
    };
    if (std::none_of(r.items.begin(), r.items.end(), isTheFile) || !detail::hasAGapAcross(proxy)) return;
    std::erase_if(r.items, isTheFile);
    countAgain(r, params);
}
void dropAPhotoTakenForAPrint(DetectionResult& r, const Proxy& proxy, const DetectParams& params) {
    if (!isAPhotoTakenForAPrint(r, proxy)) return;
    r.items.clear();
    countAgain(r, params);
}
} // namespace

namespace detail {
void doubtTypesWithoutAPicture(std::vector<DetectedItem>& items) {
    const auto shows = [](const DetectedItem& o) {
        return !gives(o, "inner_prior_fallback") && !gives(o, "inner_circle_prior") &&
               !gives(o, "inner_asymmetric") && !gives(o, "film_type_uncertain") && wholeCard(o);
    };
    for (DetectedItem& it : items) {
        if (it.confidence < 0.8 || !gives(it, "inner_prior_fallback") || !anotherTypeOfItsShape(it) ||
            std::any_of(items.begin(), items.end(), [&](const DetectedItem& o) {
                return shows(o) && std::abs(printScale(o) / printScale(it) - 1.0) <= 0.03;
            }))
            continue;
        it.confidence = 0.7;
        if (!gives(it, "film_type_uncertain")) it.reasons.emplace_back("film_type_uncertain");
    }
}
bool replacePartsOfPictures(std::vector<DetectedItem>& items, const std::vector<DetectedItem>& cards,
                            bool leftOut) {
    // (not one at an angle: that correction was not asked for, and without that card's box its place would be
    // empty: a whole print split by guess, whose halves are the only hint of it)
    // U129: beside sure prints a card has their resolution: its size is that of its own type or of one of
    // theirs (which of two types of nearly the same shape they are is settled with all prints)
    const std::vector<DetectedItem> clear = [&] {
        std::vector<DetectedItem> sure = items;
        std::erase_if(sure, [](const DetectedItem& it) { return it.confidence < 0.8 || !wholeCard(it); });
        return sure;
    }();
    const auto asLarge = [&](const DetectedItem& c) {
        const auto agrees = [&](const FilmType* t, const DetectedItem& o) {
            const FilmType* its = findFilmType(o.filmTypeId);
            const auto a = sidesOfOutline(c), b = sidesOfOutline(o);
            const auto off = [](double x, double y) { return std::abs(x / y - 1.0) >= 0.04; };
            return t && its &&
                   !off(a[0] / std::min(t->widthMm, t->heightMm),
                        b[0] / std::min(its->widthMm, its->heightMm)) &&
                   !off(a[1] / std::max(t->widthMm, t->heightMm),
                        b[1] / std::max(its->widthMm, its->heightMm));
        };
        return clear.empty() || std::any_of(clear.begin(), clear.end(), [&](const DetectedItem& o) {
                   return agrees(findFilmType(c.filmTypeId), o) || agrees(findFilmType(o.filmTypeId), o);
               });
    };
    std::vector<const DetectedItem*> whole;
    for (const DetectedItem& c : cards)
        if (c.confidence >= 0.6 && !gives(c, "perspective") && !c.filmTypeId.empty() &&
            c.outer.kind == ShapeKind::quad && c.inner.kind == ShapeKind::quad &&
            !gives(c, "inner_prior_fallback") && !gives(c, "inner_circle_prior") &&
            !gives(c, "inner_asymmetric") && !gives(c, "refine_residual") &&
            !holdsSeveralPrints(c, items, 0.3) && asLarge(c))
            whole.push_back(&c);
    const auto partOf = [&](const DetectedItem& it, const DetectedItem& card) {
        if (isTheVeryPictureOf(it, card)) return true;
        return mayBePartOfAPicture(it) && contains(card.inner, centroid(it.outer)) &&
               area(it.outer) < 0.85 * area(card.outer);
    };
    // the same outline, seen as another type without any doubt: the straightened card shows its margins
    size_t settled = 0;
    for (DetectedItem& it : items)
        for (const DetectedItem* c : whole)
            // (U129: where the picture is out of its place a side of the outline can be, too)
            if ((typeInDoubt(it) || pictureOffItsPlace(it)) && c->confidence >= 0.8 && c->reasons.empty() &&
                std::abs(area(c->outer) / area(it.outer) - 1.0) < (pictureOffItsPlace(it) ? 0.2 : 0.05) &&
                norm(centroid(c->outer) - centroid(it.outer)) <
                    (pictureOffItsPlace(it) ? 0.08 : 0.02) * std::sqrt(area(it.outer))) {
                it = *c;
                ++settled;
            }
    // U129: a print that is not as large as the others: the card found there, when that one is
    for (size_t i = 0; i < items.size(); ++i) {
        if (!offTheOthersSize(items[i], items)) continue;
        for (const DetectedItem* c : whole) {
            if (c->confidence < 0.8 || !contains(items[i].outer, centroid(c->outer)) ||
                std::abs(area(c->outer) / area(items[i].outer) - 1.0) > 0.2)
                continue;
            // (its size counts, as a card of any type found here; which one is settled with the others')
            std::vector<DetectedItem> with = items;
            const bool aCard = std::any_of(items.begin(), items.end(), [&](const DetectedItem& o) {
                with[i] = *c;
                with[i].filmTypeId = o.filmTypeId;
                return !o.filmTypeId.empty() && !offTheOthersSize(with[i], with);
            });
            if (!aCard) continue;
            items[i] = *c;
            ++settled;
            break;
        }
    }
    const size_t before = items.size();
    // U154: several pale prints on a pale lid, read as one print that fills the file
    std::erase_if(items, [&](const DetectedItem& it) {
        std::vector<DetectedItem> in;
        for (const DetectedItem* c : whole)
            in.push_back(*c);
        return it.confidence < 0.8 && gives(it, "print_fills_scan") && holdsSeveralPrints(it, in, 0.6);
    });
    // (a photo taken at an angle needs the perspective correction, also for a print that looks straight in
    // it)
    const bool unclear = (items.empty() || leftOut || std::any_of(items.begin(), items.end(), onlyAHint)) &&
                         std::none_of(cards.begin(), cards.end(), [](const auto& c) {
                             return c.confidence >= 0.5 && gives(c, "perspective");
                         });
    std::erase_if(items, [&](const DetectedItem& it) {
        return std::any_of(whole.begin(), whole.end(), [&](const DetectedItem* c) { return partOf(it, *c); });
    });
    if (items.size() == before && (!unclear || whole.empty())) return settled > 0;
    for (const DetectedItem* c : whole) {
        const auto overlaps = [&](const DetectedItem& it) {
            return contains(c->outer, centroid(it.outer)) || contains(it.outer, centroid(c->outer));
        };
        if (std::any_of(items.begin(), items.end(),
                        [&](const DetectedItem& it) { return overlaps(it) && it.confidence >= 0.6; }))
            continue;
        std::erase_if(items, overlaps);
        items.push_back(*c);
    }
    dropFarTooSmall(items);
    return true;
}
void keepHintsInsideTheScan(std::vector<DetectedItem>& items, SizeI scan) {
    const double w = static_cast<double>(scan.w), h = static_cast<double>(scan.h);
    for (DetectedItem& it : items) {
        if (!gives(it, "frame_not_visible") || it.outer.kind != ShapeKind::quad) continue;
        const std::array<Line, 4> border{Line{{0, 0}, {1, 0}}, Line{{w, 0}, {0, 1}}, Line{{w, h}, {-1, 0}},
                                         Line{{0, h}, {0, -1}}};
        const auto past = [&](size_t s, Vec2 p) { // beyond border s (top, right, bottom, left)
            return s == 0 ? p.y < 0 : s == 1 ? p.x > w : s == 2 ? p.y > h : p.x < 0;
        };
        Quad q = it.outer.quad;
        std::array<Line, 4> sides;
        for (size_t s = 0; s < 4; ++s)
            sides[s] = Line{q.p[s], normalized(q.p[(s + 1) % 4] - q.p[s])};
        // (a side that becomes the border can move the end of the next one past another border)
        std::array<bool, 4> cut{};
        for (bool more = true; more;) {
            more = false;
            for (size_t s = 0; s < 4; ++s)
                if (!cut[s] && (past(s, q.p[s]) || past(s, q.p[(s + 1) % 4]))) {
                    sides[s] = border[s];
                    cut[s] = more = true;
                }
            for (size_t s = 0; more && s < 4; ++s)
                if (const auto c = intersect(sides[(s + 3) % 4], sides[s])) q.p[s] = *c;
        }
        if (std::none_of(cut.begin(), cut.end(), [](bool c) { return c; })) continue;
        for (Vec2& p : q.p)
            p = {std::clamp(p.x, 0.0, w), std::clamp(p.y, 0.0, h)};
        if (isValid(Shape::fromQuad(q))) it.outer = Shape::fromQuad(q);
    }
}
} // namespace detail

namespace {
/// U153 (#201): what the search of a small file keeps for the next weak limit, which changes none of it: the
/// smoothed proxy and what stage A made of both proxies (some 13 MB at 900 px).
struct SmallFile {
    std::optional<Proxy> soft;
    ProxyGround ofSoft, ofProxy;
};
/// The whole search with one weak limit (`asked`), its checks included. `ground`: what stage A made of the
/// proxy that was read last. `calmFile`: the file has one calm ground, which no reading had to fit again.
Result<DetectionResult> detectOnce(ImageSource& src, const Proxy& proxy, const DetectParams& asked,
                                   const CancelToken& cancel, const ProgressFn& progress, ProxyGround& ground,
                                   bool& calmFile, SmallFile& kept) {
    DetectParams params = asked;
    // U100: `ground` is of the proxy that is being read: `proxy`, then the smoothed one when its reading is
    // taken
    auto r = detectOnTheGround(src, proxy, params, cancel, progress, ground);
    calmFile = ground.calm;
    if (r && !params.tmpl) {
        const auto atAnyAngle = [&](const Proxy& seen,
                                    ProxyGround& its) -> Result<std::vector<DetectedItem>> {
            if (seen.width < 16 || seen.height < 16) return std::vector<DetectedItem>{};
            const StageA sa = stageA(seen, params, &its);
            const int unit = static_cast<int>(std::max<int64_t>(1, std::min(sa.lab->w, sa.lab->h) / 400));
            const cv::Mask fg = detail::foregroundOfPass(sa.strong, sa.weak, unit, 2 * unit, 2 * unit);
            return detail::detectTilted(src, *sa.lab, sa.dist, sa.thr, fg, seen.scale, params, cancel);
        };
        std::vector<DetectedItem> tilted;
        if (params.perspective) {
            auto found = atAnyAngle(proxy, ground);
            if (!found) return found.error();
            tilted = std::move(*found);
        }
        // Grain speckles the masks: cards that stand out clearly grow together with it or are missed. When a
        // grainy file leaves a print unsure or gives none, a smoothed proxy is tried; it must show clearly
        // more. (Not for a photo taken at an angle: what the search for rectangles finds there is replaced.)
        // One print that fills the file is sure when its picture sits where it belongs: several prints read
        // as one do not have that.
        const auto sure = [&](const DetectedItem& it) {
            return !it.filmTypeId.empty() && it.confidence >= 0.8 &&
                   !(gives(it, "print_fills_scan") && gives(it, "inner_asymmetric"));
        };
        const bool allSure = !r->items.empty() && std::all_of(r->items.begin(), r->items.end(), sure);
        const bool small = proxy.scale == 1 && std::max(proxy.width, proxy.height) <= 1000;
        const bool atAnAngle = std::any_of(tilted.begin(), tilted.end(), [](const DetectedItem& t) {
            return t.confidence >= 0.5 && gives(t, "perspective");
        });
        const Proxy* soft = nullptr;
        if (!allSure && !atAnAngle && (small || detail::grainy(proxy))) {
            // (the Lab image of `proxy` is given back first, but for a small file: both at once would raise
            // the peak)
            if (small) kept.ofProxy = ground;
            ground = ProxyGround{};
            if (!kept.soft) kept.soft = detail::smoothed(proxy);
            DetectParams calmParams = asked;
            ProxyGround calmGround = kept.ofSoft;
            auto calm = detectOnTheGround(src, *kept.soft, calmParams, cancel, {}, calmGround);
            if (!calm && calm.error().code == Errc::cancelled) return calm;
            if (small) kept.ofSoft = calmGround;
            // (one print that is the whole file gives way to several prints only)
            const bool wholeFile = r->items.size() == 1 && gives(r->items[0], "print_fills_scan");
            if (calm && probeScore(*calm) >= probeScore(*r) + 0.5 && (!wholeFile || calm->items.size() > 1)) {
                r = std::move(calm);
                params = calmParams;
                ground = std::move(calmGround);
                soft = &*kept.soft;
            } else {
                ground = kept.ofProxy;
                if (!small) kept.soft.reset();
            }
        }
        r = checked(src, soft ? *soft : proxy, params, cancel, std::move(*r), ground);
        if (!r) return r;
        const auto labOf = [&](const Proxy& seen) -> const LabImage& {
            if (ground.of != &seen || !ground.lab || !detail::g_groundReuse.load(std::memory_order_relaxed)) {
                ground = ProxyGround{};
                ground.of = &seen;
                ground.lab = std::make_shared<const LabImage>(detail::toLab(seen));
                detail::g_groundWork.labs.fetch_add(1, std::memory_order_relaxed);
            }
            return *ground.lab;
        };
        if (params.perspective) {
            doubtSmallCardsAlone(tilted, r->items, src.info());
            // U143: a photo that is taken for one print does not stand in the way of a print seen in it
            if (isAPhotoTakenForAPrint(*r, soft ? *soft : proxy) &&
                std::any_of(tilted.begin(), tilted.end(), [](const DetectedItem& it) {
                    return !it.filmTypeId.empty() && it.confidence >= 0.5;
                }))
                r->items.clear();
            const bool scaleKnown = replaceByTilted(*r, std::move(tilted), params, src.info());
            if (!scaleKnown && params.dpiOverride <= 0) {
                const Proxy& seen = soft ? *soft : proxy;
                FK_TRY(typesOnTheTable(src, seen.scale, params, cancel, *r,
                                       [&]() -> const LabImage& { return labOf(seen); }));
                doubtTheSmallerOfTwo(r->items, src.info());
            }
            doubtMisplacedPictures(*r, src.info());
            doubtTypesOfOneSize(*r);
        } else {
            std::vector<DetectedItem> again;
            for (const DetectedItem& it : r->items)
                if (missesAMargin(it, src.info())) again.push_back(it);
            const Proxy& seen = soft ? *soft : proxy;
            if (!again.empty() && r->items.size() == 1 && !dpiTagTrusted(src.info())) {
                auto found = atAnyAngle(seen, ground); // its outline may be the wrong one
                if (!found) return found.error();
                again = std::move(*found);
            } else if (!again.empty()) {
                FK_TRY(detail::readPicturesAgain(src, labOf(seen), seen.scale, params, again, cancel));
            }
            takeMissingMargins(*r, again, src.info());
            doubtTypesOneSpeaksAgainst(*r, src.info());
            // U154: at a trusted resolution, too, where a thing is no more than a hint, or something was left
            // out: pale prints on a pale lid have no paper that the search for rectangles sees
            const bool tagged = dpiTagTrusted(src.info());
            const bool leftOut = leavesThingsOut(*r);
            const auto anyItem = [&](const auto& is) {
                return std::any_of(r->items.begin(), r->items.end(), is);
            };
            const bool nothingClear =
                r->items.empty() || isAPhotoTakenForAPrint(*r, seen) ||
                anyItem([](const DetectedItem& it) { return onlyAHint(it) || mayBePartOfAPicture(it); });
            const bool unclear = !tagged && (nothingClear || anyItem([&](const DetectedItem& it) {
                                                 return (it.confidence < 0.8 && mayBeAWholePicture(it)) ||
                                                        typeInDoubt(it) || pictureOffItsPlace(it) ||
                                                        offTheOthersSize(it, r->items);
                                             }));
            // U157: most files that ask for more prints than were found show one print with a margin, which
            // was taken for a print that fills the file. Its picture leaves no room for another one. (Several
            // prints read as one do not have a picture where it belongs.)
            const auto fills = [](const DetectedItem& it) {
                return it.confidence < 0.8 && gives(it, "print_fills_scan");
            };
            const bool forMore =
                nothingClear || leftOut || anyItem([&](const DetectedItem& it) {
                    return fills(it) && (gives(it, "inner_asymmetric") || gives(it, "inner_prior_fallback") ||
                                         gives(it, "inner_circle_prior"));
                });
            if (unclear || (forMore && !(anyItem(fills) && detail::onePictureCoversMost(labOf(seen))))) {
                auto cards = atAnyAngle(seen, ground);
                if (!cards) return cards.error();
                onlyCompletePictures(*cards, src.info());
                doubtWrongShapes(*cards); // (a page of text, #166)
                dropASmallCardAlone(*cards, r->items, src.info());
                if (tagged)
                    std::erase_if(*cards, [&](const DetectedItem& c) { return !ofItsSize(c, r->dpiUsed); });
                const size_t had = r->items.size();
                std::vector<DetectedItem> split; // prints that touch need a look, whoever parted them
                if (tagged)
                    std::copy_if(r->items.begin(), r->items.end(), std::back_inserter(split),
                                 [](const DetectedItem& it) { return gives(it, "touching_split"); });
                const bool taken = detail::replacePartsOfPictures(r->items, *cards, leftOut);
                if (taken && leftOut) foundAfterAll(*r, had);
                if (taken && tagged) {
                    for (DetectedItem& it : r->items) {
                        if (std::none_of(split.begin(), split.end(), [&](const DetectedItem& o) {
                                return contains(o.outer, centroid(it.outer)) ||
                                       contains(it.outer, centroid(o.outer));
                            }))
                            continue;
                        it.confidence = std::min(it.confidence, 0.55);
                        if (!gives(it, "touching_split")) it.reasons.emplace_back("touching_split");
                    }
                    orderReading(r->items);
                    countAgain(*r, params);
                } else if (taken) {
                    const SizeI scan{src.info().width, src.info().height};
                    const std::vector<size_t> settled = typesOfOneScale(r->items, scan);
                    const std::vector<DetectedItem> ofOneScale = r->items;
                    for (DetectedItem& it : r->items)
                        if (!it.filmTypeId.empty()) detail::typeByLayout(it, scan);
                    detail::oneTypeForOneSize(r->items, scan);
                    for (const size_t i : settled)
                        r->items[i] = ofOneScale[i];
                    measureAgain(*r, src.info());
                    orderReading(r->items);
                    countAgain(*r, params);
                }
                if (!tagged) markHintsInAPhotoAtAnAngle(r->items, *cards, src.info());
                if (!tagged) tellOfPrintsAtAnAngle(*r, *cards, isAPhotoTakenForAPrint(*r, seen));
            }
            detail::keepHintsInsideTheScan(r->items, {src.info().width, src.info().height});
        }
        if (soft) { // (`ground` is of that proxy)
            ground = kept.ofProxy;
            if (!small) kept.soft.reset();
        }
    }
    return r;
}

/// The search over a file as it is, once more with a higher weak limit where that may help.
Result<DetectionResult> detectWithEveryLimit(ImageSource& src, const Proxy& proxy, const DetectParams& asked,
                                             const CancelToken& cancel, const ProgressFn& progress) {
    ProxyGround ground;
    bool calm = false;
    SmallFile kept;
    auto r = detectOnce(src, proxy, asked, cancel, progress, ground, calm, kept);
    // U111 (#167): a small JPEG copy, as messengers send them, has a calm ground (its noise is at the least
    // that is assumed), and the lowest weak limit that goes with it takes the JPEG's own marks around the
    // prints for pale frames: cards that stand out clearly grow together, or lose their shape. A file that is
    // read at its own pixels and leaves a print unsure is read again with a higher limit. (Decided on what
    // the checks leave, not on the readings: many of these prints were sure until the checks looked at them.
    // A larger file's proxy is the mean of several pixels, which takes these marks away.)
    if (r && !asked.tmpl && calm && proxy.scale == 1) {
        // (Not for a photo taken at an angle, as with the smoothed proxy. And a thing of no film type beside
        // sure prints is most often no print: a ruler, a strip of paper.)
        const auto asks = [&] {
            const auto any = [&](const auto& what) {
                return std::any_of(r->items.begin(), r->items.end(), what);
            };
            if (any([](const DetectedItem& it) { return it.confidence >= 0.5 && gives(it, "perspective"); }))
                return false;
            const auto sure = [](const DetectedItem& it) {
                return !it.filmTypeId.empty() && it.confidence >= 0.8;
            };
            return !any(sure) || leavesThingsOut(*r) || any([&](const DetectedItem& it) {
                return !sure(it) && (!it.filmTypeId.empty() || gives(it, "frame_not_visible"));
            });
        };
        for (const double weakLimit : {2.0, 3.0}) {
            if (!asks()) break;
            DetectParams higher = asked;
            higher.weakLimit = weakLimit;
            auto other = detectOnce(src, proxy, higher, cancel, {}, ground, calm, kept);
            if (!other && other.error().code == Errc::cancelled) return other;
            if (!other) continue;
            // the marks are not what leaves the print unsure: a still higher limit changes nothing either
            if (detail::showsTheSame(*other, *r)) break;
            // (paper as light as the ground can be lost at the higher limit: a trusted resolution stays)
            if (dpiTagTrusted(src.info()) && std::abs(other->dpiUsed / r->dpiUsed - 1.0) > 0.06) continue;
            if (!detail::showsMoreAndLosesNothing(*other, *r)) continue;
            detail::keepPrintsGoneInAThing(*other, *r);
            countAgain(*other, asked);
            r = std::move(other);
        }
    }
    return r;
}

/// Whether the corners of this outline are those of the upright rectangle, within 1 % of its longer side.
bool cornersAreAt(const Shape& outline, double x0, double y0, double x1, double y1) {
    if (outline.kind != ShapeKind::quad) return true;
    const double most = 0.01 * std::max(x1 - x0, y1 - y0);
    for (const Vec2 c : {Vec2{x0, y0}, Vec2{x1, y0}, Vec2{x1, y1}, Vec2{x0, y1}})
        if (std::none_of(outline.quad.p.begin(), outline.quad.p.end(),
                         [&](const Vec2& p) { return norm(p - c) <= most; }))
            return false;
    return true;
}

/// How far these two sides are from a card's proportions (0.04 = 4 %).
double offACardsShape(double a, double b, const FilmType& t) {
    return std::abs(std::max(a, b) / std::min(a, b) * std::min(t.widthMm, t.heightMm) /
                        std::max(t.widthMm, t.heightMm) -
                    1.0);
}

/// How far the sides of this print are from its type's proportions.
double offItsTypesShape(const DetectedItem& it) {
    const FilmType* t = findFilmType(it.filmTypeId);
    if (!t || it.outer.kind != ShapeKind::quad) return 0;
    const auto& q = it.outer.quad.p;
    const double a = norm(q[1] - q[0]) + norm(q[2] - q[3]), b = norm(q[2] - q[1]) + norm(q[3] - q[0]);
    if (a <= 0 || b <= 0) return 0;
    return offACardsShape(a, b, *t);
}

/// The box through the middles of the outline's four sides; for an outline that is no quad its bounds.
RectD middlesOf(const Shape& outline) {
    const RectD all = boundsOf(outline);
    if (outline.kind != ShapeKind::quad) return all;
    const Vec2 c{(all.x0 + all.x1) / 2, (all.y0 + all.y1) / 2};
    RectD out{c.x, c.y, c.x, c.y};
    for (size_t k = 0; k < 4; ++k) {
        const Vec2 a = outline.quad.p[k], b = outline.quad.p[(k + 1) % 4];
        const Vec2 mid{(a.x + b.x) / 2, (a.y + b.y) / 2};
        out = {std::min(out.x0, mid.x), std::min(out.y0, mid.y), std::max(out.x1, mid.x),
               std::max(out.y1, mid.y)};
    }
    return out;
}

/// Whether every side of this outline is upright or level within 0.3 % (or `within`) of its length.
bool isUpright(const Shape& outline, double within = 0.003) {
    if (outline.kind != ShapeKind::quad) return false;
    for (size_t k = 0; k < 4; ++k) {
        const Vec2 along = outline.quad.p[(k + 1) % 4] - outline.quad.p[k];
        const double x = std::abs(along.x), y = std::abs(along.y);
        if (std::min(x, y) > within * std::max(x, y)) return false;
    }
    return true;
}

/// U125 (#131): one print in a margin that an editor added. White paper in a margin of 245 or 255 differs
/// from it by one to ten levels: the outline was the whole file (sure, or of another type), or the print was
/// found and marked for its faint frame. The margin's end can be measured (`detail::evenMargins`), and what
/// lies inside is a file that is one print, whose type is told by its picture and its margins. Taken when
/// that reading is one print of a known type that fills the part, with paper on all sides of its picture
/// (else the "margin" is the print's own white paper, or a part of it). Returns no result when nothing
/// changes.
Result<std::optional<DetectionResult>> insideTheEvenMargin(ImageSource& src, const Proxy& proxy,
                                                           const DetectParams& asked,
                                                           const CancelToken& cancel,
                                                           const DetectionResult& r) {
    const bool wholeFile = r.items.size() == 1 && gives(r.items[0], "print_fills_scan");
    double before = 0; // (U130: more than one thing too, when none is sure: a print and its own margin)
    for (const DetectedItem& it : r.items)
        if (!it.filmTypeId.empty()) before = std::max(before, it.confidence);
    // U131 (#131): a sure print gives way only when the margin's ends lie elsewhere (its corner was out in
    // the margin, or the print was seen at an angle): to plain and straight ends, or, when it is upright,
    // also to faint ones that show a sure print.
    const bool sure = !wholeFile && before >= 0.8;
    // (U134: beside it no more than hints: one lay across the lower half of a sure print of the wrong type)
    const auto most =
        std::max_element(r.items.begin(), r.items.end(), [](const DetectedItem& a, const DetectedItem& b) {
            return a.confidence < b.confidence;
        });
    if (sure && std::any_of(r.items.begin(), r.items.end(),
                            [&](const DetectedItem& it) { return &it != &*most && it.confidence >= 0.3; }))
        return std::optional<DetectionResult>{};
    auto margins = detail::evenMargins(proxy, sure);
    // U134: a margin whose pixels all have one value was never scanned, however little the paper differs
    const auto flat = detail::flatMargin(proxy);
    // (a photo of a sure print that lies turned, in such a margin, is right already; U145: unless its
    // outline, nearly level, holds a part of the margin)
    const auto plain = margins;
    if (!sure || isUpright(most->outer, 0.02)) {
        if (sure && margins.empty()) margins = detail::evenMargins(proxy);
        margins.insert(margins.begin(), flat.begin(), flat.end());
    }
    // (0.7 is enough beside an outline that cannot be its type's card. A photo of a print that lies turned,
    // with a margin around the photo, has the right outline already.)
    const double leastInside = sure && offItsTypesShape(*most) <= 0.04 ? 0.8 : 0.7;
    const auto partInside = [&](const detail::EvenMargin& m) {
        const auto s = static_cast<double>(proxy.scale);
        return RectD{
            static_cast<double>(m[3]) * s, static_cast<double>(m[0]) * s,
            std::min(static_cast<double>(src.info().width), static_cast<double>(proxy.width - m[1]) * s),
            std::min(static_cast<double>(src.info().height), static_cast<double>(proxy.height - m[2]) * s)};
    };
    const auto isTheOutline = [&](const detail::EvenMargin& m) {
        const RectD in = partInside(m);
        return sure && cornersAreAt(most->outer, in.x0, in.y0, in.x1, in.y1);
    };
    // U145: a sure outline with a side out in a margin that goes all around holds a part of that margin.
    // U148: measured at the middle of the side: at one of its corners the outline of a card that lies turned
    // a little in its photo is always further out.
    const auto holdsMargin = [&](const detail::EvenMargin& m) {
        if (!sure || std::any_of(m.begin(), m.end(), [](int64_t d) { return d == 0; })) return false;
        const RectD in = partInside(m);
        const RectD box = middlesOf(most->outer);
        const double far = 0.01 * static_cast<double>(std::max(src.info().width, src.info().height));
        return box.y0 < in.y0 - far || box.x1 > in.x1 + far || box.y1 > in.y1 + far || box.x0 < in.x0 - far;
    };
    const bool wrongOutline = std::none_of(margins.begin(), margins.end(), isTheOutline) &&
                              std::any_of(margins.begin(), margins.end(), holdsMargin);
    if (sure && !wrongOutline && !isUpright(most->outer)) margins = plain;
    const auto isAPrint = [&](const DetectionResult& d, SizeI part, double leastSure) {
        if (d.items.size() != 1) return false;
        const DetectedItem& it = d.items[0];
        if (it.filmTypeId.empty() || !gives(it, "print_fills_scan") || it.confidence < leastSure ||
            (!wholeFile && !sure && it.confidence <= before))
            return false;
        const RectD picture = boundsOf(it.inner);
        const double least = 0.015 * static_cast<double>(std::min(part.w, part.h));
        return picture.x0 >= least && picture.y0 >= least &&
               static_cast<double>(part.w) - picture.x1 >= least &&
               static_cast<double>(part.h) - picture.y1 >= least;
    };
    // U148: beside an unsure reading of a file that has not its type's shape an unsure one of the inside
    // counts as well, when the inside has that shape: a small copy of a print whose picture was not found,
    // with a wide margin on one side. (A file of the right shape may be the print, with its own white paper.)
    const bool faint = wholeFile && before < 0.7 && offItsTypesShape(r.items[0]) > 0.02;
    // (U146: the first sure reading, else the surest)
    std::optional<DetectionResult> best;
    for (const auto& [top, right, bottom, left] : margins) {
        const int64_t s = proxy.scale;
        const int64_t x0 = left * s, y0 = top * s, x1 = std::min(src.info().width, (proxy.width - right) * s),
                      y1 = std::min(src.info().height, (proxy.height - bottom) * s);
        const SizeI size{x1 - x0, y1 - y0};
        if (isTheOutline({top, right, bottom, left})) break;
        detail::PartOfScan part(src, x0, y0, size.w, size.h);
        auto d = detectWithEveryLimit(part, detail::partOf(proxy, left, top, size), asked, cancel, {});
        if (!d && d.error().code == Errc::cancelled) return d.error();
        if (!d || !isAPrint(*d, size, faint ? 0.3 : wrongOutline ? 0.7 : leastInside)) continue;
        DetectedItem& it = d->items[0];
        // (U151: a narrow strip of it is as likely the print's own paper, beside a side that was cut)
        const bool wide = 10 * (top + right + bottom + left) >= std::max(proxy.width, proxy.height);
        if (faint && it.confidence < leastInside && (!wide || offItsTypesShape(it) > 0.02)) continue;
        std::erase(it.reasons, "print_fills_scan"); // (its sides were measured)
        // U130: so was its shape. That of another card says that the resolution, and with it the type, is
        // wrong (an Instax Square with a tag that makes it nearly as large as a Polaroid 600).
        double own = 0, other = 1;
        const auto longer = static_cast<double>(std::max(size.w, size.h)),
                   shorter = static_cast<double>(std::min(size.w, size.h));
        for (const FilmType& t : builtinFilmTypes()) {
            const double off = std::abs(
                longer / shorter * std::min(t.widthMm, t.heightMm) / std::max(t.widthMm, t.heightMm) - 1.0);
            if (t.id == it.filmTypeId)
                own = off;
            else
                other = std::min(other, off);
        }
        if (own > 0.02 && other < 0.01 && it.confidence > 0.7) {
            it.confidence = 0.7;
            if (!gives(it, "film_type_uncertain")) it.reasons.emplace_back("film_type_uncertain");
        }
        const Mat3 shift = Mat3::translate(static_cast<double>(x0), static_cast<double>(y0));
        it.outer = transformShape(it.outer, shift);
        it.inner = transformShape(it.inner, shift);
        const double confidence = it.confidence;
        if (!best || confidence > best->items[0].confidence + 0.03) best = std::move(*d);
        if (confidence >= 0.8) break;
    }
    if (best) return best;
    // U139 (#131): the inside was not read as a print, but the outline is that print's, a little off: its
    // sides are where the margin's one value ends, when this gives its type's proportions better.
    if (!flat.empty() && r.items.size() == 1 && r.items[0].outer.kind == ShapeKind::quad &&
        (wholeFile || isUpright(r.items[0].outer))) {
        const auto s = static_cast<double>(proxy.scale);
        const RectD in = partInside(flat[0]);
        const RectD was = boundsOf(r.items[0].outer), picture = boundsOf(r.items[0].inner);
        const double longer = std::max(in.x1 - in.x0, in.y1 - in.y0), least = 0.015 * longer;
        const FilmType* type = findFilmType(r.items[0].filmTypeId);
        const double off = type ? offACardsShape(in.x1 - in.x0, in.y1 - in.y0, *type) : 1;
        const double farthest = std::max({std::abs(was.x0 - in.x0), std::abs(was.y0 - in.y0),
                                          std::abs(was.x1 - in.x1), std::abs(was.y1 - in.y1)});
        if (off <= 0.03 && (wholeFile || off < offItsTypesShape(r.items[0])) && farthest <= 0.04 * longer &&
            farthest > 2 * s && picture.x0 >= in.x0 + least && picture.y0 >= in.y0 + least &&
            picture.x1 <= in.x1 - least && picture.y1 <= in.y1 - least) {
            DetectionResult moved = r;
            DetectedItem& it = moved.items[0];
            it.outer.quad.p = {Vec2{in.x0, in.y0}, Vec2{in.x1, in.y0}, Vec2{in.x1, in.y1},
                               Vec2{in.x0, in.y1}};
            std::erase(it.reasons, "print_fills_scan");
            if (wholeFile && it.confidence > 0.7) {
                it.confidence = 0.7;
                if (!gives(it, "low_frame_contrast")) it.reasons.emplace_back("low_frame_contrast");
            }
            return std::optional<DetectionResult>{std::move(moved)};
        }
    }
    if (wrongOutline) {
        DetectionResult doubted = r;
        for (DetectedItem& it : doubted.items)
            if (it.confidence > 0.7) {
                it.confidence = 0.7;
                if (!gives(it, "film_type_uncertain")) it.reasons.emplace_back("film_type_uncertain");
            }
        return std::optional<DetectionResult>{std::move(doubted)};
    }
    if (!flat.empty() && wholeFile && r.items[0].confidence > 0.7) {
        // the print is smaller than the file, but its sides were not found
        DetectionResult doubted = r;
        doubted.items[0].confidence = 0.7;
        if (!gives(doubted.items[0], "low_frame_contrast"))
            doubted.items[0].reasons.emplace_back("low_frame_contrast");
        return std::optional<DetectionResult>{std::move(doubted)};
    }
    return std::optional<DetectionResult>{};
}
} // namespace

Result<DetectionResult> detectPrints(ImageSource& src, const Proxy& proxy, const DetectParams& asked,
                                     const CancelToken& cancel, const ProgressFn& progress) {
    const auto t0 = std::chrono::steady_clock::now();
    auto r = detectWithEveryLimit(src, proxy, asked, cancel, progress);
    if (r && !asked.tmpl) {
        auto inside = insideTheEvenMargin(src, proxy, asked, cancel, *r);
        if (!inside) return inside.error();
        if (*inside) r = std::move(**inside);
    }
    if (r && !asked.tmpl) {
        dropAFileOfCutPrints(*r, proxy, src.info(), asked);
        dropAPhotoTakenForAPrint(*r, proxy, asked);
    }
    // U129: (after every reading, so that this doubt does not decide which reading is taken)
    if (r && !asked.tmpl && !asked.perspective) {
        dropMarkedHints(*r, asked);
        doubtOddSizes(r->items);
    }
    // U072: the time of every pass. Each pass timed itself, so a file without a trusted resolution reported
    // the last of up to 18 passes (0.2 s of 4 s for a 26 MP camera raw file).
    if (r) r->secondsDetect = std::max(r->secondsDetect, elapsed(t0) - r->secondsRefine);
    return r;
}

namespace {
Result<DetectionResult> detectMeasured(ImageSource& src, const Proxy& proxy, const DetectParams& params,
                                       const CancelToken& cancel, const ProgressFn& progress,
                                       const StageA& pre, const DetectionResult* tagPass) {
    const ImageInfo& info = src.info();
    // #95: measure the resolution from the prints. Stage A at scan sizes from a small print's card to an A3
    // flatbed (steps of 11 %, within the ±6 % that the card-size measurement then corrects); the guess whose
    // prints are found best wins. Without any such print the old estimate (an A4 scan) stays.
    const double longPx = static_cast<double>(std::max(info.width, info.height));
    double minLongMm = std::numeric_limits<double>::max();
    for (const auto& t : builtinFilmTypes())
        minLongMm = std::min(minLongMm, std::max(t.widthMm, t.heightMm));
    DetectParams probe = params;
    probe.refine = false;
    probe.expectedCount = 0;
    // nearest to an A4 flatbed first: a guess whose prints are all found with confidence ends the search
    std::vector<double> sizes;
    for (double mm = minLongMm * 1.02; mm <= 450.0; mm *= 1.11)
        sizes.push_back(mm);
    std::stable_sort(sizes.begin(), sizes.end(), [](double a, double b) {
        return std::abs(std::log(a / 297.0)) < std::abs(std::log(b / 297.0));
    });
    // a photo or scan of one print (phones, WeChat) has about the card's shape: its card sizes go first
    const double shortPx = static_cast<double>(std::min(info.width, info.height));
    std::vector<double> first;
    std::vector<std::string> firstType; // the film type whose card size each of `first` comes from
    for (const auto& t : builtinFilmTypes()) {
        const double cl = std::max(t.widthMm, t.heightMm), cs = std::min(t.widthMm, t.heightMm);
        if (std::abs((longPx / shortPx) / (cl / cs) - 1.0) > 0.15) continue;
        for (double f : {1.0, 1.02, 1.12, 1.25, 1.4}) {
            first.push_back(cl * f);
            firstType.push_back(t.id);
        }
    }
    // the guesses in the order they are tried: one within 3 % of an earlier one is skipped
    std::vector<double> plan;
    std::vector<std::string> planType; // for the card-size guesses at the front; empty for the others
    const auto add = [&](double mm, const std::string& type) {
        if (std::any_of(plan.begin(), plan.end(), [&](double t) { return std::abs(t / mm - 1.0) < 0.03; }))
            return;
        plan.push_back(mm);
        planType.push_back(type);
    };
    for (size_t k = 0; k < first.size(); ++k)
        add(first[k], firstType[k]);
    const size_t nFirst = plan.size();
    for (double mm : sizes)
        add(mm, {});
    // #127: a single print found with confidence at one card's size may fit another card of nearly the same
    // shape better (Instax Square 72 x 86 and Polaroid 88 x 107): such a guess does not end the search while
    // a card-size guess of another film type is still to come; the one whose print fits its type best wins,
    // the table's order breaks only a tie
    using Ending = detail::TypeEnding;
    std::vector<Ending> endings;
    const auto typeFit = [](const DetectedItem& it) {
        const FilmType* t = findFilmType(it.filmTypeId);
        if (!t || it.outer.kind != ShapeKind::quad) return 1.0;
        const auto& q = it.outer.quad.p;
        const auto len = [](Vec2 a, Vec2 b) { return std::hypot(a.x - b.x, a.y - b.y); };
        const double w = 0.5 * (len(q[0], q[1]) + len(q[2], q[3])),
                     h = 0.5 * (len(q[1], q[2]) + len(q[3], q[0]));
        const double ol = std::max(w, h), os = std::min(w, h);
        const double cl = std::max(t->widthMm, t->heightMm), cs = std::min(t->widthMm, t->heightMm);
        if (os <= 0 || cs <= 0) return 1.0;
        double fit = std::abs((ol / os) / (cl / cs) - 1.0);
        const bool innerPlaced = std::any_of(it.reasons.begin(), it.reasons.end(), [](const std::string& x) {
            return x == "inner_prior_fallback" || x == "inner_circle_prior" || x == "refine_residual";
        });
        if (!innerPlaced && it.inner.kind == ShapeKind::quad) {
            const auto& p = it.inner.quad.p;
            const double iw = 0.5 * (len(p[0], p[1]) + len(p[2], p[3])),
                         ih = 0.5 * (len(p[1], p[2]) + len(p[3], p[0]));
            const double tis = std::min(t->imageWidthMm, t->imageHeightMm);
            if (tis > 0) fit += std::abs((std::min(iw, ih) / os) / (tis / cs) - 1.0);
        }
        return fit;
    };
    double bestDpi = 0, bestScore = 0;
    // U104: of the best guess, the prints that lie whole in the scan (see detail::tagBetweenGuesses)
    double bestWhole = 0;
    const double tellingTag = detail::tellingTag(info);
    const auto wholePrints = [](const DetectionResult& d) {
        double sum = 0;
        for (const DetectedItem& it : d.items)
            if (countsAsEvidence(it) &&
                std::find(it.reasons.begin(), it.reasons.end(), "touches_scan_edge") == it.reasons.end())
                sum += it.confidence;
        return sum;
    };
    bool bestPartLike = false; // a single print that may be part of the picture (#108)
    bool bestWeak = false;
    // a scan or photo cropped to one print: the guess at which the whole scan is one print of a film type
    // whose card has the scan's shape (#99 left this no score, so 72-dpi single-print scans fell back to the
    // tag)
    double fillsDpi = 0, fillsConf = 0, fillsDev = 1;
    bool fillsPlaced = true; // its picture was placed by the film type, not found
    bool fillsRound = false; // a round one was placed
    double fillsShape = -1;  // how far its picture is from the type's shape; -1: nothing to compare
    std::vector<GuessNotes> notes(plan.size()); // written by each guess's own pass
    bool held = false; // a guess with every print sure left such a rectangle: see below
    const auto passAt = [&](size_t i) {
        DetectParams q = probe;
        q.dpiOverride = longPx * 25.4 / plan[i];
        return detectWithDpi(src, proxy, q, cancel, {}, &pre, true, false, &notes[i]);
    };
    // U075: a guess's pass reads the proxy and stage A and writes nothing shared, so the next few guesses run
    // at the same time, one per thread. Their results are taken in the order of `plan`, and the guess that
    // ends the search ends it as before: the passes begun beyond it are dropped. The result is the one of
    // the passes run one after the other (Detection.GuessesOnSeveralThreadsGiveTheSameResult).
    std::optional<Error> stopped;
    detail::inOrderAtOnce(
        plan.size(), static_cast<size_t>(std::max(1, detail::detectThreads())),
        [&](size_t i) { return passAt(i); },
        [&](size_t i, Result<DetectionResult>&& r) {
            if (!r) {
                if (r.error().code == Errc::cancelled) stopped = r.error();
                return stopped.has_value();
            }
            detail::g_guessesTaken.fetch_add(1, std::memory_order_relaxed);
            const double sc = probeScore(*r);
            const bool fills = std::any_of(r->items.begin(), r->items.end(), [](const DetectedItem& it) {
                return std::find(it.reasons.begin(), it.reasons.end(), "print_fills_scan") !=
                       it.reasons.end();
            });
            // every print of this guess is sure: such a guess ends the search
            const bool sure = !fills && sc >= 0.75 && sc >= 0.75 * static_cast<double>(r->items.size());
            const auto takeIfBetter = [&] {
                // U104 (#180): the file's tag between a guess near it and one far from it. Cuts of a real
                // scan, 1000 px, tagged 103 dpi, which is right: the guess at 106 dpi showed the two Polaroid
                // 600 (0.80, and 0.64 for the one on the border), the guess at 132 dpi two or three sure
                // Instax (1.60 and 2.40 against 1.44) and ended the search. Of the prints whole in the scan
                // both guesses showed one, at 0.80.
                const double whole = wholePrints(*r);
                const int tag = detail::tagBetweenGuesses(tellingTag, bestDpi, bestWhole, r->dpiUsed, whole);
                if (tag < 0 || (tag == 0 && sc <= bestScore + 1e-9)) return;
                bestScore = sc;
                bestWhole = whole;
                bestDpi = r->dpiUsed;
                bestPartLike = r->items.size() == 1 &&
                               std::any_of(r->items[0].reasons.begin(), r->items[0].reasons.end(),
                                           [](const std::string& x) {
                                               return x == "inner_prior_fallback" ||
                                                      x == "inner_circle_prior" || x == "refine_residual" ||
                                                      x == "touches_scan_edge";
                                           });
                bestWeak = weakEvidence(*r);
            };
            if (held) {
                // #178: the search is open only for a guess that explains those rectangles as well, with
                // every print sure. Any other guess counts for nothing, so a scan without such a guess is
                // read as if the search had ended where it was held.
                if (!sure || notes[i].cardShapedLeft > 0) return false;
                takeIfBetter();
                return true;
            }
            takeIfBetter();
            if (fills && r->items.size() == 1) {
                const DetectedItem& it = r->items.front();
                const bool implausible =
                    std::find(it.reasons.begin(), it.reasons.end(), "size_implausible") != it.reasons.end();
                for (const auto& t : builtinFilmTypes()) {
                    if (t.id != it.filmTypeId || implausible) continue;
                    const double cardAspect =
                        std::max(t.widthMm, t.heightMm) / std::min(t.widthMm, t.heightMm);
                    const double dev = std::abs((longPx / shortPx) / cardAspect - 1.0);
                    // the card whose shape the scan has most closely (Polaroid 0.82 vs Instax Square 0.84);
                    // U114 (#167): first the card in which the picture was found. A few millimetres cropped
                    // off a side make an Instax Square's file a Polaroid's shape, not its picture.
                    // (Not beside a round picture that was placed: in a pale one a rectangle is found
                    // easily.)
                    // U115: nor does a picture found with doubt speak for a card whose margins say another
                    // type (a black picture in a black frame).
                    DetectedItem byMargins = it;
                    // U119: nor does one of which a side is not where the type has it.
                    const bool placed =
                        notes[i].pictureFollowed || gives(it, "inner_prior_fallback") ||
                        (it.confidence < 0.795 &&
                         detail::typeByMargins(byMargins, {src.info().width, src.info().height}).has_value());
                    const bool round = gives(it, "inner_circle_prior");
                    const bool nearer =
                        dev < fillsDev - 0.005 || (dev < fillsDev + 0.005 && it.confidence > fillsConf);
                    const bool alike = placed == fillsPlaced || round || fillsRound;
                    // U117: a file whose top is cropped has the shape of an Instax Square, and as that card
                    // its picture is no square: the lower margin is right, the upper one is not. Such a
                    // reading does not replace one whose picture has its type's shape.
                    const double shape = detail::pictureShapeOff(it);
                    const bool worse = shape > 0.04 && fillsShape >= 0 && fillsShape <= 0.035;
                    if (dev <= 0.05 && worse) fillsConf = std::min(fillsConf, it.confidence);
                    if (dev <= 0.05 && !worse && (alike ? nearer : fillsPlaced)) {
                        fillsShape = shape;
                        fillsRound = round;
                        fillsPlaced = placed;
                        fillsDev = dev;
                        fillsConf = it.confidence;
                        fillsDpi = r->dpiUsed;
                    }
                }
            }
            if (sure && i < nFirst && r->items.size() == 1) {
                const DetectedItem& it = r->items.front();
                endings.push_back({typeFit(it), r->dpiUsed, sc,
                                   std::any_of(it.reasons.begin(), it.reasons.end(),
                                               [](const std::string& x) {
                                                   return x == "inner_prior_fallback" ||
                                                          x == "inner_circle_prior" ||
                                                          x == "refine_residual" || x == "touches_scan_edge";
                                               }),
                                   weakEvidence(*r), it.filmTypeId});
                // another film type's card-size guess still to come: try it before ending (compared with the
                // types found, not the guesses': with an 8 % margin a Polaroid guess can find an Instax
                // Square)
                for (size_t j = i + 1; j < nFirst; ++j)
                    if (std::none_of(endings.begin(), endings.end(),
                                     [&](const Ending& e) { return e.type == planType[j]; }))
                        return false;
                return true;
            }
            // #178: a guess that would end the search leaves a rectangle of a card's shape as no card. A
            // later guess may explain it too: the search is held open for that one. (Not once a card-size
            // guess has ended with one print: those endings decide whatever comes after.)
            if (sure && notes[i].cardShapedLeft > 0 && endings.empty()) {
                held = true;
                return false;
            }
            return sure || (!endings.empty() && i + 1 >= nFirst);
        });
    if (stopped) return *stopped;
    bool typeUncertain = false;
    if (!endings.empty()) {
        // #127 (Mac, img20260702_0002): a resolution tag that is near one of the endings decides between film
        // types of nearly the same shape (Polaroid at 1257 for a 1200 tag, Instax Square at 1538); a 72 dpi
        // tag is near none and decides nothing
        if (info.dpiX > 0) {
            const auto nearTag = [&](const Ending& e) { return std::abs(e.dpi / info.dpiX - 1.0) <= 0.10; };
            if (std::any_of(endings.begin(), endings.end(), nearTag) &&
                !std::all_of(endings.begin(), endings.end(), nearTag))
                endings.erase(std::remove_if(endings.begin(), endings.end(),
                                             [&](const Ending& e) { return !nearTag(e); }),
                              endings.end());
        }
        // the best fit (the guesses run after the first ending do not count otherwise)
        const Ending* pick = &detail::pickTypeEnding(endings, typeUncertain);
        bestScore = pick->score;
        bestDpi = pick->dpi;
        bestPartLike = pick->partLike;
        bestWeak = pick->weak;
    }
    // One print filling the scan, at its card's size: also over a single weaker print inside it (#107: part
    // of the picture taken for a smaller card, 0.32–0.48, in scaled copies of Polaroid crops)
    if (fillsDpi > 0 && (bestScore < 0.3 || (bestPartLike && fillsConf >= bestScore))) {
        bestScore = fillsConf;
        bestDpi = fillsDpi;
        bestWeak = false;
    }
    // the pass without a guess: at the A4 estimate, or at the file's tag
    const auto plainPass = [&](const ProgressFn& pf) -> Result<DetectionResult> {
        if (tagPass) return *tagPass;
        return detectWithDpi(src, proxy, params, cancel, pf, &pre);
    };
    if (bestScore < 0.3) return plainPass(progress);
    DetectParams p = params;
    p.dpiOverride = bestDpi;
    auto r = detectWithDpi(src, proxy, p, cancel, progress, &pre);
    if (!r) return r;
    if (bestWeak) {
        // #99 follow-up: the guess rests only on prints without a found picture area (touching prints that
        // only the full pass splits, seed-11 scans 20/24/32). The full pass at the A4 estimate decides: the
        // one whose prints fit film types better wins; on a tie the measured guess stays (phone photos
        // without prints).
        auto a4 = plainPass({});
        if (!a4 && a4.error().code == Errc::cancelled) return a4.error();
        if (a4 && probeScore(*a4) > probeScore(*r) + 1e-9) return a4;
    }
    if (typeUncertain && r->items.size() == 1) {
        DetectedItem& it = r->items.front();
        it.confidence = std::min(it.confidence, 0.8); // "check": below kHighConfidence
        it.reasons.push_back("film_type_uncertain");
    }
    auto& w = r->warnings;
    w.erase(std::remove_if(
                w.begin(), w.end(),
                [](const std::string& x) { return x == "dpi_unknown" || x.rfind("dpi_rescaled", 0) == 0; }),
            w.end());
    if (info.dpiX > 0) {
        char buf[96];
        std::snprintf(buf, sizeof buf, "dpi_untrusted: tagged %.0f, measured %.0f", info.dpiX, r->dpiUsed);
        w.push_back(buf);
    } else {
        char buf[64];
        std::snprintf(buf, sizeof buf, "dpi_measured: %.0f", r->dpiUsed);
        w.push_back(buf);
    }
    return r;
}
} // namespace

namespace {
/// #168: whether a scale measured from the first outlines (`dpi_rescaled`) is refuted by the paper's edges:
/// at the tagged resolution the cards then have their types' size within 1.2 %. In a JPEG of 150 dpi the
/// first outlines take in the soft shadow around the cards and are 4 to 5 % too large. When it is, the
/// outlines of these cards are put on the edges.
Result<bool> tagFitsTheEdges(ImageSource& src, int proxyScale, std::vector<Candidate>& cands, double dpiTag,
                             const CancelToken& cancel) {
    std::vector<size_t> of;
    std::vector<DetectedItem> items;
    for (size_t i = 0; i < cands.size(); ++i) {
        const Candidate& c = cands[i];
        if (c.fillsScan || c.imageOnly || c.touchesEdge) continue;
        Candidate card = c;
        const double in = 0.05 * std::min(c.rect.w, c.rect.h);
        const double x1 = c.rect.w - in, y1 = c.rect.h - in;
        card.innerLocal = Shape::fromQuad(Quad{{Vec2{in, in}, Vec2{x1, in}, Vec2{x1, y1}, Vec2{in, y1}}});
        items.push_back(toItem(card, proxyScale, proxyScale * 25.4 / dpiTag));
        of.push_back(i);
    }
    if (items.empty()) return false;
    std::vector<detail::RefineStats> stats(items.size());
    // the outlines only (U097): the picture areas above are stand-ins that nothing reads
    FK_TRY(detail::refineItems(src, items, dpiTag, proxyScale, 0, stats, cancel, {}, nullptr, false, 0, false,
                               false));
    std::vector<double> ratios;
    std::vector<std::pair<size_t, cv::RotRect>> onEdges;
    for (size_t k = 0; k < items.size(); ++k) {
        if (items[k].outer.kind != ShapeKind::quad || stats[k].sidesKept > 0) continue;
        std::vector<Vec2> corners;
        for (const Vec2& p : items[k].outer.quad.p)
            corners.push_back(p / static_cast<double>(proxyScale));
        const cv::RotRect r = cv::minAreaRect(corners);
        const double mmpp = proxyScale * 25.4 / dpiTag;
        const double a = std::min(r.w, r.h) * mmpp, b = std::max(r.w, r.h) * mmpp;
        double best = 0;
        for (const FilmType& t : builtinFilmTypes()) {
            const auto [ta, tb] = std::minmax(t.widthMm, t.heightMm);
            const double ratio = std::sqrt(a * b / (ta * tb));
            if (std::abs((b / a) / (tb / ta) - 1.0) < 0.02 && std::abs(ratio - 1.0) < 0.06 &&
                (best == 0 || std::abs(ratio - 1.0) < std::abs(best - 1.0)))
                best = ratio;
        }
        if (best == 0) continue;
        ratios.push_back(best);
        if (std::abs(best - 1.0) <= 0.012) onEdges.emplace_back(of[k], r);
    }
    if (ratios.empty() || std::abs(cv::median(ratios) - 1.0) > 0.012) return false;
    for (const auto& [i, r] : onEdges)
        cands[i].rect = r;
    return true;
}

/// Whether the narrow model of the ground leaves out no ground of its own: a sheet under the prints that ends
/// inside the scan is a second level, which reaches the scan's border; prints hardly do. Along the border, at
/// most 5 % of the pixels may stand out from the model. It is unclear when more than 15 % of the stretches of
/// 16 pixels lie more than 2 beside it on average: a faint step, which single pixels do not show, or the
/// coarse colours of a JPEG of quality 30.
OneGround isTheWholeGround(const LabImage& lab, const Background& narrow) {
    int64_t n = 0, left = 0, stretches = 0, beside = 0;
    const double weak = 3.5 * narrow.noise + 1.5;
    std::array<double, 3> sum{};
    int inStretch = 0;
    const auto look = [&](int64_t x, int64_t y) {
        float a[3];
        narrow.at(x, y, a);
        const float* p = lab.at(x, y);
        ++n;
        if (detail::deltaE(p, a) > weak) ++left;
        for (size_t c = 0; c < 3; ++c)
            sum[c] += static_cast<double>(p[c]) - static_cast<double>(a[c]);
        if (++inStretch < 16) return;
        ++stretches;
        if (std::hypot(sum[0], sum[1], sum[2]) > 2.0 * 16) ++beside;
        sum = {};
        inStretch = 0;
    };
    const auto startSide = [&] {
        sum = {};
        inStretch = 0;
    };
    const int64_t in = std::max<int64_t>(2, std::min(lab.w, lab.h) / 200);
    for (const int64_t y : {in, lab.h - 1 - in}) {
        startSide();
        for (int64_t x = in; x < lab.w - in; ++x)
            look(x, y);
    }
    for (const int64_t x : {in, lab.w - 1 - in}) {
        startSide();
        for (int64_t y = in; y < lab.h - in; ++y)
            look(x, y);
    }
    if (static_cast<double>(left) > 0.05 * static_cast<double>(n)) return OneGround::no;
    return static_cast<double>(beside) > 0.15 * static_cast<double>(stretches) ? OneGround::unclear
                                                                               : OneGround::yes;
}

/// The noise (ΔE) below which a ground is calm: a scanner's lid or a plain sheet, no wood, cloth or pattern.
constexpr double kCalmGround = 1.0;

StageA stageA(const Proxy& proxy, const DetectParams& params, ProxyGround* seen) {
    StageA a;
    // U100: what does not depend on the reading is made once a proxy (`seen`)
    ProxyGround alone;
    ProxyGround& known = seen && detail::g_groundReuse.load(std::memory_order_relaxed) ? *seen : alone;
    detail::g_groundWork.stages.fetch_add(1, std::memory_order_relaxed);
    if (known.of != &proxy) known = ProxyGround{};
    known.of = &proxy;
    if (!known.lab) {
        known.lab = std::make_shared<const LabImage>(detail::toLab(proxy));
        detail::g_groundWork.labs.fetch_add(1, std::memory_order_relaxed);
    }
    a.lab = known.lab;
    const LabImage& lab = *a.lab;
    if (!known.wide) {
        known.wide = modelBackground(lab);
        detail::g_groundWork.models.fetch_add(1, std::memory_order_relaxed);
    }
    a.bg = *known.wide;
    // Noise widens the range of what counts as ground, until pale frames on a white ground (ΔE 7 to 9) are
    // taken in and raise the noise further: a JPEG's coarse colours start that (#138). When a narrow range
    // shows a calm ground, that is the ground. A ground with a real texture (wood, cloth, a pattern) stays
    // above 1.1 there.
    if (!params.wideGround && a.bg.noise > 0.9) {
        if (!known.strict) {
            known.strict = modelBackground(lab, 6.0);
            detail::g_groundWork.models.fetch_add(1, std::memory_order_relaxed);
            // U110: with pale paper only 6 to 8 from the ground, the surface can stop halfway between the two
            // (a scan saved as a JPEG of quality 70). A narrower range and more rounds let go of the paper.
            // It counts only when it shows a calm ground, which one with a real texture does not become.
            if (known.strict->noise >= kCalmGround && known.strict->noise < 3.0) {
                const Background settled = modelBackground(lab, 5.0, 4);
                if (settled.noise < kCalmGround && settled.noise < 0.75 * known.strict->noise) {
                    known.strict = settled;
                    known.settled = true;
                }
            }
        }
        const Background& strict = *known.strict;
        if (strict.noise < kCalmGround && strict.noise < 0.75 * a.bg.noise) {
            if (!known.one && !known.settled) known.one = isTheWholeGround(lab, strict);
            // U110: a ground that had to settle first is read with the reserve only, so the wide reading
            // stands unless the narrow one shows clearly more
            const OneGround one = known.settled ? OneGround::no : *known.one;
            if (one != OneGround::no || params.narrowGround) a.bg = strict;
            a.ground = one == OneGround::yes       ? Ground::narrow
                       : one == OneGround::unclear ? Ground::narrowUnclear
                       : known.settled             ? Ground::wideSettled
                                                   : Ground::wideForTheBorder;
        } else if (a.bg.noise < 3.0 && strict.noise < a.bg.noise) {
            // #180: no calm ground in either reading, but the narrow one leaves something out
            if (params.narrowGround) a.bg = strict;
            a.ground = Ground::wideWithReserve;
        }
    }
    a.dist = detail::distanceFromSurfaces(lab, a.bg.poly);
    const double otsu = detail::otsuOfEveryOtherPixel(a.dist); // U096: counted, not copied first
    a.thr = std::max(6.0 * a.bg.noise + 3.0, params.strongAtFloor ? 0.0 : std::min(otsu, 20.0));
    // Hysteresis: weak pixels (low-contrast frames, e.g. a black frame on a dark background) are kept
    // when their cleaned component touches a strong component.
    a.thrWeak = std::min(a.thr, params.weakLimit * std::max(3.5 * a.bg.noise + 1.5, 2.5));
    if (seen) seen->calm = a.ground == Ground::plain && !known.strict && a.bg.noise < kCalmGround;
    cv::bitsAbove(a.dist, a.thr, a.thrWeak, a.strong, a.weak); // U096: as bits at once
    // #179: on a calm ground whose noise reaches the weak limit now and then, single pixels lie so close that
    // the closing (0.6 mm, 7 px at 300 dpi) joins them to one area, and that area joins the prints. A single
    // pixel shows nothing there. A ground that is no even surface (a picture, cloth) keeps its pixels.
    if (a.bg.noise < 2.2)
        if (const cv::BitMask lone = cv::lonePixels(a.weak);
            static_cast<double>(cv::countSet(lone)) > 0.002 * static_cast<double>(lab.w * lab.h))
            for (size_t i = 0; i < lone.v.size(); ++i)
                a.weak.v[i] &= ~lone.v[i];
    return a;
}

Result<DetectionResult> detectWithDpi(ImageSource& src, const Proxy& proxy, const DetectParams& params,
                                      const CancelToken& cancel, const ProgressFn& progress,
                                      const StageA* pre, bool scaleProbe, bool keepScale, GuessNotes* notes) {
    const auto t0 = std::chrono::steady_clock::now();
    DetectionResult res;
    res.proxyScale = proxy.scale;
    const ImageInfo& info = src.info();
    double dpi = params.dpiOverride > 0 ? params.dpiOverride : info.dpiX;
    if (dpi <= 0) {
        dpi = std::max(info.width, info.height) / (297.0 / 25.4);
        res.warnings.push_back("dpi_unknown");
    }
    res.dpiUsed = dpi;
    SizeTol tol;
    if (params.dpiOverride <= 0 && info.dpiX <= 0) tol = SizeTol{4.0, 0.03}; // resolution estimated
    double mmpp = proxy.scale * 25.4 / dpi;                                  // mm per proxy pixel
    if (proxy.width < 16 || proxy.height < 16) return makeError(Errc::invalid_argument, "Scan is too small");

    std::vector<Candidate> cands;
    std::vector<cv::Component> leftovers; // see kPossibleMissFraction
    cv::Mask finalMask(0, 0);
    if (params.tmpl) {
        for (const auto& slot : params.tmpl->slots) {
            std::array<Vec2, 4> q;
            for (int i = 0; i < 4; ++i)
                q[i] = Vec2{slot.outer[i].x * proxy.width, slot.outer[i].y * proxy.height};
            const auto hull = cv::convexHull({q.begin(), q.end()});
            Candidate c;
            c.rect = cv::minAreaRect(hull);
            c.rectangularity = 1.0;
            c.reasons.push_back("template");
            cands.push_back(c);
        }
    } else {
        std::optional<StageA> own;
        if (!pre) {
            own = stageA(proxy, params);
            if (cancel.cancelled()) return cancelledError();
        }
        const StageA& sa = pre ? *pre : *own;
        const LabImage& lab = *sa.lab;
        const Background& bg = sa.bg;
        const int rOpen = std::max(1, static_cast<int>(std::lround(0.3 / mmpp)));
        const int rClose = std::max(1, static_cast<int>(std::lround(0.6 / mmpp)));
        // U083: the two thresholded masks are the same for every resolution; stage A made them once
        // U091: a mask found by sharpness replaces the pass's own, which is then not made
        const int rWide = std::max(rOpen, static_cast<int>(std::lround(1.0 / mmpp)));
        cv::Mask mask =
            sa.sharpMask ? *sa.sharpMask : detail::foregroundOfPass(sa.strong, sa.weak, rOpen, rClose, rWide);
        // U095: the label image (four bytes a pixel) is needed for the components alone, and the mask only
        // once more at the end: neither is kept beside a copy for the rest of the pass
        std::vector<cv::Component> comps;
        {
            std::vector<int32_t> labels;
            comps = cv::connectedComponents(mask, labels);
        }
        finalMask = std::move(mask);
        double minCard = std::numeric_limits<double>::max();
        for (const auto& t : builtinFilmTypes())
            minCard = std::min(minCard, t.imageWidthMm * t.imageHeightMm);
        const double minArea = 0.6 * minCard / (mmpp * mmpp);
        // Effective resolution: scanner software may scale the output (e.g. 103 %) while the file keeps the
        // nominal DPI. Components with a card's aspect ratio (±2 %) and size (±6 %) measure the scale.
        // #98: a scan that is itself the size of one card at its tagged DPI is a print cropped in the
        // scanner; the tag is right, and a component inside it (the dark part of the picture) must not
        // rescale it
        // (#122: only for a tagged DPI; the measured guesses start from "the scan is one card" by
        // construction)
        const bool scanSizedAsCard =
            params.dpiOverride <= 0 &&
            scanIsOneCard(static_cast<double>(lab.w) * mmpp, static_cast<double>(lab.h) * mmpp);
        // U072: a component's rectangle is needed by the resolution measurement and again by the candidates
        std::vector<std::optional<cv::RotRect>> rectOfComp(comps.size());
        const auto compRect = [&](const cv::Component& comp) -> const cv::RotRect& {
            auto& slot = rectOfComp[static_cast<size_t>(&comp - comps.data())];
            if (!slot) {
                slot = cv::minAreaRect(cv::convexHull(comp.boundaryCorners));
                const cv::RotRect r = cv::rectWithoutBumps(comp.boundaryCorners);
                // What joins a print to the scan's border close to it, a strip of shaded lid, is no bump:
                // trimBorderBand takes it off, and needs the rectangle around all of it.
                bool stripAtBorder = false;
                if (comp.x0 == 0 || comp.y0 == 0 || comp.x1 == lab.w - 1 || comp.y1 == lab.h - 1) {
                    const Quad q = r.quad();
                    for (size_t k = 0; k < 4; ++k) {
                        const Vec2 m = (q.p[k] + q.p[(k + 1) % 4]) * 0.5;
                        const double gap = std::min(
                            {m.x, m.y, static_cast<double>(lab.w) - m.x, static_cast<double>(lab.h) - m.y});
                        stripAtBorder = stripAtBorder || gap * mmpp < 4.0;
                    }
                }
                // (of a thing that fills its rectangle, as a print does)
                if (comp.area >= 0.93 * r.area() && !stripAtBorder) slot = r;
            }
            return *slot;
        };
        // #130: in a scan that is one card's size, a component that is itself nearly the whole scan is the
        // print (a small margin and a tag a few % too high cancel out): it may still correct the scale; a
        // smaller one (the picture's dark part, #98) may not
        const double scanShortMm = static_cast<double>(std::min(lab.w, lab.h)) * mmpp,
                     scanLongMm = static_cast<double>(std::max(lab.w, lab.h)) * mmpp;
        bool rescaled = false;
        if (tol.mm < 4.0 && !keepScale) {
            std::vector<double> ratios;
            for (const auto& comp : comps) {
                if (comp.area < minArea) continue;
                const cv::RotRect r = compRect(comp);
                const double a = std::min(r.w, r.h) * mmpp, b = std::max(r.w, r.h) * mmpp;
                if (scanSizedAsCard && (a < 0.85 * scanShortMm || b < 0.85 * scanLongMm)) continue;
                double best = 0, bestDev = 1;
                for (const FilmType& t : builtinFilmTypes()) {
                    const double ta = std::min(t.widthMm, t.heightMm), tb = std::max(t.widthMm, t.heightMm);
                    const double aspectErr = std::abs((b / a) / (tb / ta) - 1.0);
                    const double ratio = std::sqrt(a * b / (ta * tb));
                    if (aspectErr < 0.02 && std::abs(ratio - 1.0) < 0.06 && std::abs(ratio - 1.0) < bestDev) {
                        best = ratio;
                        bestDev = std::abs(ratio - 1.0);
                    }
                }
                if (best > 0) ratios.push_back(best);
            }
            if (!ratios.empty()) {
                const double k = cv::median(ratios);
                if (std::abs(k - 1.0) >= 0.015) {
                    char buf[96];
                    std::snprintf(buf, sizeof buf, "dpi_rescaled: tagged %.0f, measured %.0f", dpi, dpi * k);
                    res.warnings.push_back(buf);
                    dpi *= k;
                    rescaled = params.dpiOverride <= 0 && dpiTagTrusted(info);
                    res.dpiUsed = dpi;
                    mmpp = proxy.scale * 25.4 / dpi;
                }
            }
        }
        double maxCardLongMm = 0, minCardShortMm = std::numeric_limits<double>::max();
        for (const auto& t : builtinFilmTypes()) {
            maxCardLongMm = std::max(maxCardLongMm, std::max(t.widthMm, t.heightMm));
            minCardShortMm = std::min(minCardShortMm, std::min(t.widthMm, t.heightMm));
        }
        // UX-01 (automatic count): objects too large for dust but too small for a print may be prints whose
        // frame matches the background; they are counted once the candidates are final.
        const double missArea = kPossibleMissFraction * minCard / (mmpp * mmpp);
        for (auto& comp : comps) {
            if (comp.area < minArea) {
                if (comp.area >= missArea) leftovers.push_back(comp);
                continue;
            }
            cv::RotRect r = compRect(comp);
            Candidate c;
            c.rect = r;
            c.rectangularity = comp.area / std::max(1.0, r.area());
            c.touchesEdge = comp.x0 == 0 || comp.y0 == 0 || comp.x1 == lab.w - 1 || comp.y1 == lab.h - 1;
            // #95 scale probe: only objects that are a card at this resolution count (splitting and frame
            // searches are what make a wrong guess slow)
            if (scaleProbe && !matchesAnyCard(r, mmpp, tol)) {
                // #178: a clean rectangle inside the scan with a card's shape that is no card at this
                // resolution may be a print of another type at another one
                if (notes && !c.touchesEdge && c.rectangularity >= 0.95 && hasACardsShape(r))
                    ++notes->cardShapedLeft;
                continue;
            }
            if (!matchesAnyCard(r, mmpp, tol)) {
                // 1. merged touching prints: split by geometry, then fall back to equal division
                auto parts = splitByHull(comp.boundaryCorners, mmpp, 3, tol);
                if (parts.size() < 2) parts = trySplit(r, mmpp, tol);
                if (parts.size() >= 2) {
                    for (auto& p : parts) {
                        Candidate pc = c;
                        pc.rect = p;
                        pc.split = true;
                        pc.reasons.push_back("touching_split");
                        cands.push_back(pc);
                    }
                    continue;
                }
                // 2. smaller than a card: look for a faint frame around it (line-averaged profiles)
                const bool small = std::max(r.w, r.h) * mmpp < maxCardLongMm - 2.0 ||
                                   std::min(r.w, r.h) * mmpp < minCardShortMm - 2.0;
                if (small) {
                    const double maxGrow = (maxBorderMm() + 4.0) / mmpp;
                    const auto g = growToFrame(lab, bg, r, maxGrow, mmpp);
                    bool all = true;
                    for (double x : g)
                        all = all && !std::isnan(x);
                    if (all && imageAreaConsistent(r, g, mmpp) && matchesAnyCard(growRect(r, g), mmpp, tol)) {
                        c.rect = growRect(r, g);
                        c.reasons.push_back("low_frame_contrast");
                    } else {
                        // 3. frame indistinguishable from the background: expand by the largest border on
                        // every side so that the real card is certainly contained (rule 3); needs review.
                        std::array<double, 4> grow;
                        for (int i = 0; i < 4; ++i)
                            grow[i] = std::max(std::isnan(g[i]) ? 0.0 : g[i], maxBorderMm() / mmpp);
                        c.rect = growRect(r, grow);
                        c.imageOnly = true;
                        c.reasons.push_back("frame_not_visible");
                    }
                }
            }
            if (c.touchesEdge) c.reasons.push_back("touches_scan_edge");
            cands.push_back(c);
        }
        // A scan cropped to one print: the "background" sampled at the border is the frame itself.
        const bool anyCard = std::any_of(cands.begin(), cands.end(), [&](const Candidate& c) {
            return !c.imageOnly && matchesAnyCard(c.rect, mmpp, tol);
        });
        if (!anyCard && scanIsOneCard(static_cast<double>(lab.w) * mmpp, static_cast<double>(lab.h) * mmpp)) {
            auto m = scanMargins(lab, mmpp);
            Candidate c;
            bool wideMargin = false;
            const auto place = [&](const std::array<double, 4>& g) {
                c.rect.angle = 0;
                c.rect.w = static_cast<double>(lab.w) - g[1] - g[3];
                c.rect.h = static_cast<double>(lab.h) - g[0] - g[2];
                c.rect.c = {g[3] + c.rect.w / 2, g[0] + c.rect.h / 2};
            };
            place(m);
            // A margin wider than the thin one, also where the whole file has a card's shape (at a measured
            // scale it has one by construction; Windows: white Polaroids in a white margin). #133 (Mac: a
            // four-print scan tagged at twice its resolution is one card's size at the tag): the lid around
            // the four prints and their white frames look like a margin around one print that is a few %
            // off a card. So at a trusted tag the card inside must match as it is; only a measured scale is
            // corrected from it, and that search also tries the scales at which the prints are prints.
            const bool noThinMargin = m[0] <= 0 && m[1] <= 0 && m[2] <= 0 && m[3] <= 0;
            const bool measuredScale = params.dpiOverride > 0;
            if ((!matchesAnyCard(c.rect, mmpp, tol) || noThinMargin) &&
                (measuredScale || dpiTagTrusted(info))) {
                // a margin wider than the thin one: kept only where it leaves a card
                const auto wide = wideScanMargins(lab, mmpp);
                Candidate keep = c;
                const double keepDpi = dpi, keepMmpp = mmpp;
                const size_t keepWarnings = res.warnings.size();
                place(wide);
                if (wide[0] > 0 && measuredScale && !matchesAnyCard(c.rect, mmpp, tol)) {
                    // a guessed resolution a few % off: the card inside the margin measures it, as the
                    // components above do
                    const double a = std::min(c.rect.w, c.rect.h) * mmpp,
                                 b = std::max(c.rect.w, c.rect.h) * mmpp;
                    double k = 0;
                    for (const FilmType& t : builtinFilmTypes()) {
                        const double ta = std::min(t.widthMm, t.heightMm),
                                     tb = std::max(t.widthMm, t.heightMm);
                        const double ratio = std::sqrt(a * b / (ta * tb));
                        if (std::abs((b / a) / (tb / ta) - 1.0) < 0.025 && std::abs(ratio - 1.0) < 0.06 &&
                            (k == 0 || std::abs(ratio - 1.0) < std::abs(k - 1.0)))
                            k = ratio;
                    }
                    if (k > 0 && tol.mm < 4.0 && !keepScale) {
                        char buf[96];
                        std::snprintf(buf, sizeof buf, "dpi_rescaled: tagged %.0f, measured %.0f", dpi,
                                      dpi * k);
                        res.warnings.push_back(buf);
                        dpi *= k;
                        res.dpiUsed = dpi;
                        mmpp = proxy.scale * 25.4 / dpi;
                    }
                }
                if (wide[0] <= 0 || !matchesAnyCard(c.rect, mmpp, tol)) {
                    c = keep; // and the resolution as it was
                    dpi = keepDpi;
                    mmpp = keepMmpp;
                    res.dpiUsed = dpi;
                    res.warnings.resize(keepWarnings);
                } else
                    wideMargin = true;
            }
            c.rectangularity = 1.0;
            if (wideMargin) {
                // a card inside an even margin: measured on all four sides like any print, only its frame
                // hardly differs from the background
                c.reasons.push_back("low_frame_contrast");
            } else {
                c.fillsScan = true;
                c.reasons.push_back("print_fills_scan");
            }
            cands.assign(1, c);
        }
        // Expected-count sanity: very small leftovers beyond maxCount are dropped (largest first).
        std::sort(cands.begin(), cands.end(),
                  [](const Candidate& a, const Candidate& b) { return a.rect.area() > b.rect.area(); });
        if (static_cast<int>(cands.size()) > params.maxCount) {
            res.warnings.push_back("too_many_candidates");
            cands.resize(params.maxCount);
        }
        // UX-01: objects that may be prints the detection left out (shown also when counting automatically)
        int missed = scaleProbe ? 0 : countFaintObjects(lab, mmpp, minArea, cands);
        for (const auto& comp : leftovers) {
            const Vec2 p{(comp.x0 + comp.x1) / 2.0, (comp.y0 + comp.y1) / 2.0};
            if (std::none_of(cands.begin(), cands.end(),
                             [&](const Candidate& c) { return insideRect(c.rect, p); }))
                ++missed;
        }
        if (missed > 0) res.warnings.push_back("possible_missed: " + std::to_string(missed));
        // (a larger file's first outlines are true to 1 %, and reading it once more would take a quarter
        // longer)
        if (rescaled && proxy.scale == 1 && !scaleProbe && params.refine) {
            auto fits = tagFitsTheEdges(src, proxy.scale, cands, info.dpiX, cancel);
            if (!fits) return fits.error();
            if (*fits) {
                dpi = res.dpiUsed = info.dpiX;
                mmpp = proxy.scale * 25.4 / dpi;
                std::erase_if(res.warnings,
                              [](const std::string& w) { return w.rfind("dpi_rescaled", 0) == 0; });
            }
        }
        // Inner detection, film type and orientation per candidate.
        const bool guessedScale = detail::scaleIsGuessed(info, cands.size());
        for (auto& c : cands) {
            if (c.touchesEdge && !c.fillsScan && !c.imageOnly && !c.split) trimBorderBand(lab, c, mmpp, tol);
            // expand by one proxy pixel: partially covered edge pixels may have been below the threshold
            if (!c.fillsScan) {
                c.rect.w += 2.0;
                c.rect.h += 2.0;
            }
            detectInner(lab, c, mmpp, guessedScale);
            if (notes && c.pictureFollowed) notes->pictureFollowed = true;
            if (cancel.cancelled()) return cancelledError();
        }
        report(progress, 0.3, "detect");
    }
    if (params.tmpl) {
        const LabImage lab = detail::toLab(proxy);
        for (auto& c : cands)
            detectInner(lab, c, mmpp, detail::scaleIsGuessed(info, cands.size()));
    }

    for (const auto& c : cands)
        res.items.push_back(toItem(c, proxy.scale, mmpp));
    res.secondsDetect = elapsed(t0);

    // Sides abutting other material (touching neighbours): more than 30 % of the probes 1.5 mm outside the
    // side are foreground in the detection mask.
    std::vector<std::array<bool, 4>> locked(res.items.size(),
                                            std::array<bool, 4>{false, false, false, false});
    std::vector<bool> neighbour(res.items.size(), false);
    const double W = static_cast<double>(info.width), H = static_cast<double>(info.height);
    for (size_t i = 0; i < res.items.size(); ++i) {
        if (!cands[i].fillsScan) continue;
        // sides on the scan border cannot be measured (the frame may continue beyond the scan)
        for (int s = 0; s < 4; ++s) {
            const Vec2 mid = (res.items[i].outer.quad.p[s] + res.items[i].outer.quad.p[(s + 1) % 4]) * 0.5;
            const double tolPx = proxy.scale * 1.5;
            locked[i][s] = mid.x < tolPx || mid.y < tolPx || mid.x > W - tolPx || mid.y > H - tolPx;
        }
    }
    if (finalMask.w > 0) {
        const double off = 1.5 / mmpp;
        for (size_t i = 0; i < res.items.size(); ++i)
            for (int s = 0; s < 4; ++s) {
                if (cands[i].fillsScan) continue;
                const Vec2 a = res.items[i].outer.quad.p[s] / static_cast<double>(proxy.scale),
                           b = res.items[i].outer.quad.p[(s + 1) % 4] / static_cast<double>(proxy.scale);
                const Vec2 out = perp(normalized(b - a)) * -1.0;
                int hit = 0, n = 0;
                for (int k = 0; k < 40; ++k) {
                    const Vec2 p = a + (b - a) * (0.15 + 0.7 * (k + 0.5) / 40) + out * off;
                    const int64_t x = static_cast<int64_t>(p.x), y = static_cast<int64_t>(p.y);
                    if (x < 0 || y < 0 || x >= finalMask.w || y >= finalMask.h) continue;
                    ++n;
                    if (finalMask.at(x, y)) ++hit;
                }
                locked[i][s] = n > 0 && hit > 0.3 * n;
                if (locked[i][s]) {
                    neighbour[i] = true;
                    auto& r = res.items[i].reasons;
                    if (std::find(r.begin(), r.end(), "touching_neighbour") == r.end())
                        r.push_back("touching_neighbour");
                }
            }
    }

    // Stage B
    std::vector<detail::RefineStats> stats(res.items.size());
    if (params.refine && !res.items.empty()) {
        const auto t1 = std::chrono::steady_clock::now();
        ProgressFn sub = [&](double f, std::string_view) { report(progress, 0.3 + 0.7 * f, "refine"); };
        FK_TRY(detail::refineItems(src, res.items, dpi, proxy.scale, params.safetyMarginPx, stats, cancel,
                                   sub, &locked));
        FK_TRY(lookAgainInsideTheShade(src, res.items, dpi, proxy.scale, params.safetyMarginPx, stats, locked,
                                       cancel));
        res.secondsRefine = elapsed(t1);
    } else {
        for (auto& it : res.items)
            it.outer = expandShape(it.outer, proxy.scale + params.safetyMarginPx);
    }

    // A single-print scan: the outer cannot extend beyond the scan. A side whose line leaves the scan (the
    // paper continues past the border there) becomes that scan border: clamping its corners instead would
    // turn the side and cut the paper between them (U012, owner's img001).
    for (size_t i = 0; i < res.items.size(); ++i) {
        if (!cands[i].fillsScan) continue;
        auto& q = res.items[i].outer.quad;
        const Line border[4] = {{{0, 0}, {1, 0}}, {{W, 0}, {0, 1}}, {{0, H}, {1, 0}}, {{0, 0}, {0, 1}}};
        std::array<Line, 4> sides;
        for (int s = 0; s < 4; ++s) {
            const Vec2 a = q.p[s], b = q.p[(s + 1) % 4];
            const Vec2 d = b - a;
            // where the side's line meets the scan's extent across it: past its own border → that border
            bool past = false;
            if (s == 1 || s == 3) {
                for (double y : {0.0, H}) {
                    const double x = std::abs(d.y) < 1e-9 ? a.x : a.x + d.x * (y - a.y) / d.y;
                    past = past || (s == 3 ? x < -0.5 : x > W + 0.5);
                }
            } else {
                for (double x : {0.0, W}) {
                    const double y = std::abs(d.x) < 1e-9 ? a.y : a.y + d.y * (x - a.x) / d.x;
                    past = past || (s == 0 ? y < -0.5 : y > H + 0.5);
                }
            }
            sides[s] = past ? border[s] : Line{a, normalized(d)};
        }
        for (int s = 0; s < 4; ++s)
            if (auto c = intersect(sides[(s + 3) % 4], sides[s])) q.p[s] = *c;
        for (auto& p : q.p)
            p = {std::clamp(p.x, 0.0, W), std::clamp(p.y, 0.0, H)};
        if (res.items[i].outer.quad.p[0].x > 0.5 || res.items[i].outer.quad.p[0].y > 0.5 ||
            std::abs(res.items[i].outer.quad.p[2].x - W) > 0.5 ||
            std::abs(res.items[i].outer.quad.p[2].y - H) > 0.5)
            res.items[i].reasons.push_back("scan_margin_trimmed");
    }

    if (params.tmpl) {
        const double far = 1.5 * dpi / 25.4;
        for (auto& it : res.items)
            for (double o : it.refineOffsetPx)
                if (std::abs(o) > far) {
                    it.reasons.push_back("template_snap_far");
                    break;
                }
    }

    // Confidence. Scott 2026-12-18: a scan that is exactly one card's size at a trusted DPI tag is a print
    // cropped by the scanner software; its outline at the scan border is then measured, not guessed (all 23
    // such real scans were right), so it may reach "high" when everything else is sure.
    const bool sizeFromTag = params.dpiOverride <= 0 && dpiTagTrusted(src.info()) &&
                             std::none_of(res.warnings.begin(), res.warnings.end(), [](const std::string& w) {
                                 return w.rfind("dpi_rescaled", 0) == 0;
                             });
    for (size_t i = 0; i < res.items.size(); ++i) {
        DetectedItem& it = res.items[i];
        const Candidate& c = cands[i];
        double oc = 1.0;
        auto has = [&](const char* r) {
            return std::find(it.reasons.begin(), it.reasons.end(), r) != it.reasons.end();
        };
        if (params.refine && stats[i].measured) {
            const auto& st = stats[i];
            it.contrast = st.contrast;
            if (st.contrast < 5.0) {
                oc *= 0.3;
                if (!has("low_contrast")) it.reasons.push_back("low_contrast");
            } else if (st.contrast < 10.0) {
                oc *= 0.75;
            }
            if (st.validFraction < 0.6) {
                oc *= 0.6;
                if (!has("refine_residual")) it.reasons.push_back("refine_residual");
            }
            if (st.residualSigma > 3.0) oc *= 0.8;
            if (st.sidesKept > 0) oc *= 0.6;
        } else if (!(c.fillsScan && sizeFromTag &&
                     c.type)) { // a scanner-cropped print has no edge to measure
            oc *= 0.8;
        }
        if (neighbour[i]) oc = std::min(oc, 0.55); // edge against a neighbour: always review
        if (c.rectangularity < 0.9 && !c.imageOnly) oc *= 0.8;
        if (c.split) oc *= 0.55;
        if (c.imageOnly) oc = std::min(oc, 0.3);
        if (c.fillsScan) // outline = scan border: check recommended, unless the tagged size confirms the card
            oc = std::min(oc, sizeFromTag && c.type ? 0.9 : 0.8);
        if (has("low_frame_contrast")) oc = std::min(oc, 0.55); // found by averaging only: always review
        if (c.touchesEdge) oc = std::min(oc, 0.8); // may continue beyond the scan: check recommended
        if (!c.type) oc *= 0.6;
        if (has("template_snap_far")) oc *= 0.6;
        it.outerConfidence = std::clamp(oc, 0.0, 1.0);
        it.confidence = std::min(it.outerConfidence, it.innerConfidence);
    }
    // #96 (Windows test, 2026-12-18): an object with a card's size whose edge has no contrast at full
    // resolution and in which no picture area was found is not a print (decoys: things on a table in a phone
    // picture). A print whose frame is invisible keeps its outline: its picture area was found
    // (frame_not_visible).
    {
        std::vector<DetectedItem> kept;
        std::vector<Candidate> keptC;
        for (size_t i = 0; i < res.items.size(); ++i) {
            const auto& r = res.items[i].reasons;
            const auto has = [&](const char* x) { return std::find(r.begin(), r.end(), x) != r.end(); };
            if (has("low_contrast") && has("inner_prior_fallback") && !has("frame_not_visible") &&
                !params.tmpl)
                continue;
            kept.push_back(std::move(res.items[i]));
            keptC.push_back(cands[i]);
        }
        res.items = std::move(kept);
        cands = std::move(keptC);
    }
    orderReading(res.items);
    if (params.expectedCount > 0 && static_cast<int>(res.items.size()) != params.expectedCount) {
        res.warnings.push_back("count_mismatch: found " + std::to_string(res.items.size()) + ", expected " +
                               std::to_string(params.expectedCount));
        for (auto& it : res.items)
            it.reasons.push_back("count_mismatch");
    }
    if (res.items.empty()) res.warnings.push_back("no_prints_found");
    report(progress, 1.0, "detect");
    return res;
}
} // namespace

Template makeTemplate(const std::vector<DetectedItem>& items, SizeI scanSize, double dpi,
                      const std::string& name) {
    Template t;
    t.name = name;
    t.createdDpi = dpi;
    t.scanSize = scanSize;
    const double W = static_cast<double>(scanSize.w), H = static_cast<double>(scanSize.h);
    const Mat3 toRel = Mat3::scale(1.0 / W, 1.0 / H);
    int idx = 1;
    for (const auto& it : items) {
        TemplateSlot s;
        s.index = idx++;
        s.filmType = it.filmTypeId;
        for (int i = 0; i < 4; ++i)
            s.outer[i] = toRel.apply(it.outer.quad.p[i]);
        s.inner = it.inner;
        if (s.inner.kind == ShapeKind::quad) {
            for (auto& p : s.inner.quad.p)
                p = toRel.apply(p);
        } else {
            s.inner.ellipse.c = toRel.apply(s.inner.ellipse.c);
            s.inner.ellipse.rx /= W;
            s.inner.ellipse.ry /= W;
        }
        t.slots.push_back(s);
    }
    return t;
}

} // namespace fk

namespace fk::detail {
namespace {
/// The picture area of a candidate (rect-local) in the coordinates of the image its card lies in.
Shape innerInImage(const Candidate& c, const cv::RotRect& card) {
    return transformShape(c.innerLocal, Mat3::translate(card.c.x, card.c.y) * Mat3::rotate(card.angle) *
                                            Mat3::translate(-card.w / 2, -card.h / 2));
}
CardReading readingOf(Candidate&& c, const cv::RotRect& card) {
    CardReading r;
    if (c.type) r.filmTypeId = c.type->id;
    r.quarterTurns = c.quarterTurns;
    r.typeScore = c.typeScore;
    r.innerConfidence = c.innerConf;
    r.inner = innerInImage(c, card);
    r.reasons = std::move(c.reasons);
    return r;
}
} // namespace

CardReading readCard(const LabImage& lab, const cv::RotRect& card, double mmpp, double roundCell) {
    Candidate c;
    c.rect = card;
    detectInner(lab, c, mmpp, false, roundCell);
    return readingOf(std::move(c), card);
}

CardReading readCardStart(const LabImage& lab, const cv::RotRect& card, double mmpp) {
    Candidate c;
    c.rect = card;
    innerByFrame(lab, c, mmpp, false);
    const FilmType* round = roundTypeToLookFor(c);
    CardReading r = readingOf(std::move(c), card);
    if (round) r.roundTypeId = round->id;
    return r;
}

void readCardRound(const LabImage& lab, const cv::RotRect& card, double mmpp, double roundCell,
                   CardReading& r) {
    if (r.roundTypeId.empty()) return;
    r.roundTypeId.clear();
    // the search reads the film type, the reasons and the rectangle, and changes the candidate only when it
    // finds a round picture area
    Candidate c;
    c.rect = card;
    c.type = findFilmType(r.filmTypeId);
    c.reasons = r.reasons;
    if (!roundFrameByStep(lab, c, mmpp, roundCell)) return;
    r.filmTypeId = c.type->id;
    r.quarterTurns = c.quarterTurns;
    r.innerConfidence = c.innerConf;
    r.inner = innerInImage(c, card);
    r.reasons = std::move(c.reasons);
}

namespace {
std::atomic<bool> g_roundSearchWhenNeeded{true};
}
uint64_t roundSearches() {
    return g_roundSearches.load(std::memory_order_relaxed);
}
bool roundSearchWhenNeeded() {
    return g_roundSearchWhenNeeded.load(std::memory_order_relaxed);
}
void setRoundSearchWhenNeeded(bool on) {
    g_roundSearchWhenNeeded.store(on, std::memory_order_relaxed);
}

const TypeEnding& pickTypeEnding(const std::vector<TypeEnding>& endings, bool& uncertain) {
    // #131 (Windows, Scott's Instax Square 0109 with a 5 or 8 % dark margin): at the Polaroid guess the
    // picture area was not found, and the card's shape alone fitted Polaroid (0.006) better than card and
    // found picture area fitted Instax Square (0.045). The Polaroid guess stayed, and as a print that may be
    // part of the picture it gave way to "the print fills the scan" (the whole file). A guess whose picture
    // area was found where its film type has it confirms the type; one whose picture area was only placed
    // does not, so a found one that fits within 0.08 goes first.
    const auto found = [](const TypeEnding& e) { return !e.partLike && e.fit <= 0.08; };
    const bool anyFound = std::any_of(endings.begin(), endings.end(), found);
    const TypeEnding* pick = nullptr;
    for (const TypeEnding& e : endings) {
        if (anyFound && !found(e)) continue;
        // an earlier guess stays unless a later one fits clearly better
        if (!pick || e.fit < pick->fit - 0.01) pick = &e;
    }
    // another film type fits nearly as well, by its card's shape alone or with its picture area: say so
    // instead of claiming certainty
    uncertain = std::any_of(endings.begin(), endings.end(), [&](const TypeEnding& e) {
        return e.type != pick->type && e.fit < pick->fit + 0.03;
    });
    return *pick;
}
} // namespace fk::detail
