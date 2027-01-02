// Stage B: full-resolution edge refinement in one increasing-row pass (RFC-0004).
//
// Outer sides: for each sampled line perpendicular to a side, find the outermost paper position, fit a
// robust line, then translate it outward until every accepted edge point is inside — containment by
// construction — plus the safety margin. Inner edges: frame→image transition, robust fit, no shift.
#include "detect_internal.hpp"
#include "parallel_read.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <functional>
#include <mutex>
#include <numbers>
#include <numeric>

namespace fk::detail {

namespace {
// pixelOf, for the loops of this file (U097: a call for every position of every span took a fifth of the
// refinement's time)
inline SpanPixel pixelAt(const ProfileSpan& span, int k, const ImageInfo& info) {
    const Vec2 p = span.base + span.n * static_cast<double>(span.first + k);
    const int64_t ux = static_cast<int64_t>(std::floor(p.x)), uy = static_cast<int64_t>(std::floor(p.y));
    SpanPixel at;
    at.x = std::clamp<int64_t>(ux, 0, info.width - 1);
    at.y = std::clamp<int64_t>(uy, 0, info.height - 1);
    at.outside = ux != at.x || uy != at.y;
    return at;
}
/// The first k in [0, count) from which on `past(row of position k)` holds: the rows of a span's positions
/// never turn back, so it holds from one position on (or for none: count).
template <class Past> int firstPast(const ProfileSpan& span, const ImageInfo& info, Past&& past) {
    int lo = 0, hi = span.count;
    while (lo < hi) {
        const int mid = lo + (hi - lo) / 2;
        if (past(pixelAt(span, mid, info).y))
            hi = mid;
        else
            lo = mid + 1;
    }
    return lo;
}
} // namespace

SpanPixel pixelOf(const ProfileSpan& span, int k, const ImageInfo& info) {
    return pixelAt(span, k, info);
}

Status readSpans(ImageSource& src, const std::vector<ProfileSpan>& spans, std::vector<uint16_t>& values,
                 const CancelToken& cancel, const ProgressFn& progress) {
    const ImageInfo& info = src.info();
    constexpr int64_t kBand = 64;
    // where each span's numbers begin, the rows it lies in, and how many positions each row of the scan has
    std::vector<size_t> offset(spans.size());
    std::vector<int64_t> top(spans.size()), bottom(spans.size());
    std::vector<uint32_t> inRow(static_cast<size_t>(info.height), 0);
    size_t total = 0;
    for (size_t i = 0; i < spans.size(); ++i) {
        offset[i] = total;
        total += static_cast<size_t>(spans[i].count);
        for (int k = 0; k < spans[i].count; ++k) {
            const int64_t y = pixelAt(spans[i], k, info).y;
            ++inRow[static_cast<size_t>(y)];
            top[i] = k == 0 ? y : std::min(top[i], y);
            bottom[i] = k == 0 ? y : std::max(bottom[i], y);
        }
    }
    values.assign(3 * total, 0);
    // bands: each starts at the first row that is needed and not yet read
    struct Band {
        int64_t y0 = 0, rows = 0;
        size_t positions = 0;
        std::vector<uint32_t> spans; ///< those with a position in it
    };
    std::vector<Band> bands;
    for (int64_t y = 0; y < info.height;) {
        if (inRow[static_cast<size_t>(y)] == 0) {
            ++y;
            continue;
        }
        Band b;
        b.y0 = y;
        b.rows = std::min<int64_t>(kBand, info.height - y);
        for (; y < b.y0 + b.rows; ++y)
            b.positions += inRow[static_cast<size_t>(y)];
        bands.push_back(std::move(b));
    }
    for (size_t i = 0; i < spans.size(); ++i) {
        if (spans[i].count <= 0) continue;
        // the band of the span's first row, then every band down to its last row
        auto b = std::upper_bound(bands.begin(), bands.end(), top[i],
                                  [](int64_t y, const Band& band) { return y < band.y0; });
        for (--b; b != bands.end() && b->y0 <= bottom[i]; ++b)
            b->spans.push_back(static_cast<uint32_t>(i));
    }

    const int ch = info.channels;
    const bool gray = ch <= 2;
    const int bps = info.bytesPerSample();
    // Contiguous groups of bands are read in parallel with one reader each (perf audit #4); every position
    // lies in exactly one band, so the numbers are those of a serial pass.
    const uint64_t decodeBytes = static_cast<uint64_t>(bands.size()) * kBand * info.rowBytes();
    const int wanted = detail::decodeThreadsFor(decodeBytes, src);
    std::mutex progressMutex;
    size_t done = 0;
    return detail::runPartsInParallel(
        src, wanted,
        [&](ImageSource& reader, int part, int parts, const std::function<bool()>& stopped) -> Status {
            const auto groups = detail::splitRange(static_cast<int64_t>(bands.size()), parts, 1);
            auto rowsOfBand = AccountedBuffer::allocate(MemCategory::band, info.rowBytes() * kBand);
            if (!rowsOfBand) return rowsOfBand.error();
            for (int64_t b = groups[part]; b < groups[part + 1]; ++b) {
                if (cancel.cancelled()) return cancelledError();
                if (stopped()) return {};
                const Band& band = bands[static_cast<size_t>(b)];
                FK_TRY(
                    reader.readRows(band.y0, band.rows, 0, info.width, rowsOfBand->data(), info.rowBytes()));
                const int64_t yEnd = band.y0 + band.rows;
                for (const uint32_t i : band.spans) {
                    const ProfileSpan& span = spans[i];
                    // U097. A span that lies in several bands: only its positions in this one. Along a span
                    // the rows only rise or only fall, so these lie one after the other.
                    int from = 0, to = span.count;
                    if (top[i] < band.y0 || bottom[i] >= yEnd) {
                        const bool rising = pixelAt(span, 0, info).y <= pixelAt(span, span.count - 1, info).y;
                        if (rising) {
                            from = firstPast(span, info, [&](int64_t y) { return y >= band.y0; });
                            to = firstPast(span, info, [&](int64_t y) { return y >= yEnd; });
                        } else {
                            from = firstPast(span, info, [&](int64_t y) { return y < yEnd; });
                            to = firstPast(span, info, [&](int64_t y) { return y < band.y0; });
                        }
                    }
                    uint16_t* out = values.data() + 3 * (offset[i] + static_cast<size_t>(from));
                    for (int k = from; k < to; ++k, out += 3) {
                        const SpanPixel at = pixelAt(span, k, info);
                        const uint8_t* px = rowsOfBand->data() +
                                            static_cast<size_t>(at.y - band.y0) * info.rowBytes() +
                                            static_cast<size_t>(at.x) * ch * bps;
                        for (int c = 0; c < (gray ? 1 : 3); ++c) {
                            if (bps == 1)
                                out[c] = px[c];
                            else
                                std::memcpy(&out[c], px + c * 2, 2);
                        }
                    }
                }
                std::lock_guard<std::mutex> lk(progressMutex);
                done += band.positions;
                report(progress, static_cast<double>(done) / static_cast<double>(total), "refine");
            }
            return {};
        });
}

void samplesOfSpan(const ProfileSpan& span, const uint16_t* numbers, const ImageInfo& info, bool linear,
                   std::vector<ProfileSample>& out) {
    const bool gray = info.channels <= 2;
    const double normv = info.bitsPerSample == 16 ? 65535.0 : 255.0;
    out.resize(static_cast<size_t>(span.count));
    for (int k = 0; k < span.count; ++k, numbers += 3) {
        ProfileSample& s = out[static_cast<size_t>(k)];
        const SpanPixel at = pixelAt(span, k, info);
        s.outside = at.outside;
        s.tau = static_cast<float>(s.outside ? span.first + k
                                             : dot(Vec2{at.x + 0.5, at.y + 0.5} - span.base, span.n));
        for (int c = 0; c < (gray ? 1 : 3); ++c)
            s.v[c] = static_cast<float>(numbers[c] / normv);
        if (gray) s.v[1] = s.v[2] = s.v[0];
        if (linear)
            for (float& x : s.v)
                x = encodeSrgb(x);
    }
}

namespace {

constexpr double kPi = std::numbers::pi;
/// How far from the pass's outline a measured side may lie and still be the side that the pass saw, and how
/// far inside the scan's border the pass must have seen it to have seen ground beyond it (mm): the pass is
/// good to a proxy pixel and a scanner shadow of about 1 mm; the picture's edge is 4 mm and more inside the
/// paper's.
constexpr double kPassAgreesMm = 1.5;
/// Outer edge on a backing lighter than the paper: fraction of the backing–paper luminance difference by
/// which the luminance must drop below the paper's to end the paper (shadow band, dark edge line). On the
/// owner's 826 dpi white-on-white scan the band is 0.3–1.0 of that difference darker than the paper.
constexpr double kPaperDeparture = 0.3;

enum class Kind : uint8_t { outer = 0, inner = 1, innerCircle = 2 };

struct ProfileLine {
    size_t item = 0;
    int side = 0; ///< 0..3 for quads (edge p_side → p_side+1); ray index for circles
    Kind kind = Kind::outer;
    Vec2 base{};       ///< point on the current boundary estimate
    Vec2 n{};          ///< unit normal pointing inside (paper for outer, image for inner)
    double along = 0;  ///< position along the side (0..1)
    int half = 0;      ///< samples on each side of base
    int extraIn = 0;   ///< additional samples beyond `half` on the inside (outer lines: reach real paper)
    size_t offset = 0; ///< index of the first sample in the value store
};

using Sample = ProfileSample;

double medianOf(std::vector<double> v) {
    return cv::median(std::move(v));
}

/// Inner edge: frame at the start of the profile (τ < 0), picture at the end; the crossing is the first
/// position where the 3-px smoothed distance to the frame exceeds half the contrast for persist+1 samples.
/// Returns τ or NaN.
double analyse(const Sample* s, int n, double& contrastOut, double& noiseOut, int persist) {
    const int q = std::max(3, n / 5);
    std::vector<double> c0[3], c1[3];
    for (int c = 0; c < 3; ++c) {
        c0[c].reserve(static_cast<size_t>(q));
        c1[c].reserve(static_cast<size_t>(q));
    }
    for (int i = 0; i < q; ++i)
        for (int c = 0; c < 3; ++c) {
            c0[c].push_back(s[i].v[c]);
            c1[c].push_back(s[n - 1 - i].v[c]);
        }
    double a[3], b[3];
    for (int c = 0; c < 3; ++c) {
        a[c] = medianOf(std::move(c0[c]));
        b[c] = medianOf(std::move(c1[c]));
    }
    std::vector<double> dist(n);
    for (int i = 0; i < n; ++i) {
        double d2 = 0;
        for (int c = 0; c < 3; ++c)
            d2 += (s[i].v[c] - a[c]) * (s[i].v[c] - a[c]);
        dist[i] = std::sqrt(d2) * 100.0;
    }
    double C2 = 0;
    for (int c = 0; c < 3; ++c)
        C2 += (b[c] - a[c]) * (b[c] - a[c]);
    const double C = std::sqrt(C2) * 100.0;
    std::vector<double> head(dist.begin(), dist.begin() + q);
    const double medHead = cv::median(head);
    const double noise = std::max(0.3, cv::madSigma(head, medHead) + 0.5 * medHead);
    contrastOut = C;
    noiseOut = noise;
    if (C < std::max(4.0 * noise, 4.0)) return std::numeric_limits<double>::quiet_NaN();
    std::vector<double> sm(n);
    for (int i = 0; i < n; ++i) {
        const int i0 = std::max(0, i - 1), i1 = std::min(n - 1, i + 1);
        sm[i] = (dist[i0] + dist[i] + dist[i1]) / 3.0;
    }
    const double thr = 0.5 * C;
    for (int i = 1; i + persist < n; ++i) {
        bool ok = true;
        for (int k = 0; k <= persist; ++k)
            if (sm[i + k] <= thr) {
                ok = false;
                break;
            }
        if (!ok) continue;
        const double f = (thr - sm[i - 1]) / std::max(1e-9, sm[i] - sm[i - 1]);
        return s[i - 1].tau + std::clamp(f, 0.0, 1.0) * (s[i].tau - s[i - 1].tau);
    }
    return std::numeric_limits<double>::quiet_NaN();
}

/// How many samples at the inner end of an outer profile of `n` samples say what the paper looks like.
int paperSamples(int n) {
    return std::max(3, n / 5);
}

/// Outer edge, paper side first (UX-02, U012; RFC-0004 §Stage B). Walking from the paper end of the profile
/// outward, the paper ends at the first of:
///  - **toward the backing**: the colour, projected on the paper→backing direction, passes half way (a
///  quarter
///    on a backing lighter than the paper), persisting persist+1 samples. On a clean step this is the
///    crossing seen from the backing side; on a darker backing a rolled, darker paper edge ("shoulder") stays
///    paper until the step; on a lighter backing the soft shade the print casts rises to the lid from the
///    paper edge.
///  - **darker than the paper on a lighter backing**: the luminance drops below the paper's by
///    `kPaperDeparture` of the backing–paper luminance difference for persist samples — the shadow band and
///    the dark edge line along a print on a white lid (≈ 0.5–2 mm, darker than both). A colour shift
///    without darkening (yellowed paper) stays paper; an edge darkened by more than that fraction would be
///    cut (RFC-0004 §Known limits).
/// Positions beyond the scan border: when the paper reaches the border, the edge is the border (`atBorder`) —
/// the paper continues outside the scan and must be contained; such profiles use the print's contrast
/// (`contrastHint`, from complete profiles) and only the "toward" rule. Returns τ or NaN.
double analyseOuter(const Sample* s, int n, double contrastHint, double& contrastOut, double& noiseOut,
                    int persist, double rampMinPx, bool& atBorder, bool& truncated,
                    std::array<double, 3>& paperOut) {
    atBorder = false;
    truncated = false;
    contrastOut = std::numeric_limits<double>::quiet_NaN();
    int k0 = 0;
    while (k0 < n && s[k0].outside)
        ++k0;
    const int q = paperSamples(n);
    if (k0 >= n - 2 * q) return std::numeric_limits<double>::quiet_NaN();
    double a[3], b[3];
    for (int c = 0; c < 3; ++c) {
        std::vector<double> c0, c1;
        c0.reserve(static_cast<size_t>(q));
        c1.reserve(static_cast<size_t>(q));
        for (int i = 0; i < q; ++i) {
            c0.push_back(s[k0 + i].v[c]);
            c1.push_back(s[n - 1 - i].v[c]);
        }
        a[c] = medianOf(std::move(c0));
        b[c] = medianOf(std::move(c1));
    }
    paperOut = {b[0], b[1], b[2]};
    std::vector<double> distB(n), smB(n);
    for (int i = 0; i < n; ++i) {
        double d2 = 0;
        for (int c = 0; c < 3; ++c)
            d2 += (s[i].v[c] - b[c]) * (s[i].v[c] - b[c]);
        distB[i] = std::sqrt(d2) * 100.0;
    }
    for (int i = 0; i < n; ++i) {
        const int i0 = std::max(k0, i - 1), i1 = std::min(n - 1, i + 1);
        smB[i] = (distB[i0] + distB[i] + distB[i1]) / 3.0;
    }
    // A profile cut off by the scan border may keep only a sliver of background (or none): its first q
    // samples mix in paper. Its background is then its most distant in-scan samples (median of three) and,
    // for the threshold, the print's contrast from complete profiles (`contrastHint`) when there is one.
    if (k0 > 0) {
        std::vector<std::pair<double, int>> far;
        for (int i = k0; i < (k0 + n) / 2; ++i)
            far.push_back({distB[i], i});
        std::sort(far.begin(), far.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
        far.resize(std::min<size_t>(3, far.size()));
        for (int c = 0; c < 3; ++c) {
            std::vector<double> v;
            for (const auto& f : far)
                v.push_back(s[f.second].v[c]);
            a[c] = medianOf(v);
        }
    }
    double C2 = 0;
    for (int c = 0; c < 3; ++c)
        C2 += (b[c] - a[c]) * (b[c] - a[c]);
    const double own = std::sqrt(C2) * 100.0;
    const double C = k0 > 0 && contrastHint > 0 ? contrastHint : own;
    std::vector<double> tail(distB.end() - q, distB.end());
    const double medTail = cv::median(tail);
    const double noise = std::max(0.3, cv::madSigma(tail, medTail) + 0.5 * medTail);
    contrastOut = own;
    truncated = k0 > 0;
    noiseOut = noise;
    // the contrast is judged against the backing's noise (as before U012): the paper's own texture (dust,
    // handwriting) must not discard a measurable edge
    double noiseBg = noise;
    if (k0 == 0) {
        std::vector<double> head;
        head.reserve(static_cast<size_t>(q));
        for (int i = 0; i < q; ++i) {
            double d2 = 0;
            for (int c = 0; c < 3; ++c)
                d2 += (s[i].v[c] - a[c]) * (s[i].v[c] - a[c]);
            head.push_back(std::sqrt(d2) * 100.0);
        }
        const double medHead = cv::median(head);
        noiseBg = std::max(0.3, cv::madSigma(head, medHead) + 0.5 * medHead);
    }
    if (C < std::max(4.0 * noiseBg, 3.0) || (k0 > 0 && own < std::max(4.0 * noise, 3.0))) {
        if (k0 > 0) { // nothing but paper up to the scan border
            atBorder = true;
            return s[k0].tau - 0.5;
        }
        return std::numeric_limits<double>::quiet_NaN();
    }
    // projection on the paper→background direction (0 = paper, 1 = background), smoothed like smB
    const bool ownBackground = k0 == 0;
    std::vector<double> proj(n, 0.0);
    if (ownBackground) {
        double ab2 = 0;
        for (int c = 0; c < 3; ++c)
            ab2 += (a[c] - b[c]) * (a[c] - b[c]);
        std::vector<double> raw(n);
        for (int i = 0; i < n; ++i) {
            double d = 0;
            for (int c = 0; c < 3; ++c)
                d += (s[i].v[c] - b[c]) * (a[c] - b[c]);
            raw[i] = d / std::max(1e-12, ab2);
        }
        for (int i = 0; i < n; ++i) {
            const int i0 = std::max(0, i - 1), i1 = std::min(n - 1, i + 1);
            proj[i] = (raw[i0] + raw[i] + raw[i1]) / 3.0;
        }
    }
    // darkening relative to the paper (luminance, scaled like the RGB distances: √3·ΔL·100); the "away" rule
    // applies only on a backing lighter than the paper (a shadow band is darker than both)
    std::vector<double> dark(n, 0.0);
    const double Lb = (b[0] + b[1] + b[2]) / 3.0, La = (a[0] + a[1] + a[2]) / 3.0;
    const double kL = std::sqrt(3.0) * 100.0;
    const bool lighterBacking = ownBackground && (La - Lb) * kL > std::max(4.0 * noise, 3.0);
    if (lighterBacking) {
        std::vector<double> raw(n);
        for (int i = 0; i < n; ++i)
            raw[i] = (Lb - (s[i].v[0] + s[i].v[1] + s[i].v[2]) / 3.0) * kL;
        for (int i = 0; i < n; ++i) {
            const int i0 = std::max(0, i - 1), i1 = std::min(n - 1, i + 1);
            dark[i] = (raw[i0] + raw[i] + raw[i1]) / 3.0;
        }
    }
    const double thrAway = std::max({kPaperDeparture * (La - Lb) * kL, 4.0 * noise, 3.0});
    const double thrToward = 0.5 * C;
    // On a lighter backing the print casts a soft shade: the colour rises to the lid over a ramp that starts
    // at the paper edge, so a quarter of the way is already past the paper — but only on a ramp (a quarter to
    // three quarters wider than `rampMinPx`); on a sharp step a quarter of the way is still inside the
    // blurred edge, and half way is the edge. On a darker backing a rolled, darker paper edge ("shoulder")
    // darkens toward the backing: half way.
    const double towardLevel = lighterBacking ? 0.25 : 0.5;
    auto crossing = [&](const std::vector<double>& v, int i, double level) {
        const double f = (level - v[i + 1]) / (std::abs(v[i] - v[i + 1]) < 1e-12 ? 1e-12 : v[i] - v[i + 1]);
        return s[i + 1].tau + std::clamp(f, 0.0, 1.0) * (s[i].tau - s[i + 1].tau);
    };
    // first position at or beyond index `from` (walking outward) where proj exceeds `level`, or NaN
    auto beyond = [&](int from, double level) {
        for (int j = from; j >= k0; --j)
            if (proj[j] > level) return j + 1 < n ? crossing(proj, j, level) : s[j].tau;
        return std::numeric_limits<double>::quiet_NaN();
    };
    for (int i = n - 2; i >= k0 + persist; --i) {
        bool toward = true;
        for (int k = 0; k <= persist; ++k)
            if (ownBackground ? proj[i - k] <= towardLevel : smB[i - k] <= thrToward) toward = false;
        // darkening: persist samples, or — the edge line on the lit sides is only 2–3 px wide — two samples
        // reaching 1.5× the threshold
        bool away = false;
        if (lighterBacking && dark[i] > thrAway) {
            int run = 0;
            double peak = 0;
            for (int j = i; j >= k0 && dark[j] > thrAway && run < persist; --j, ++run)
                peak = std::max(peak, dark[j]);
            away = run >= persist || (run >= 2 && peak >= 1.5 * thrAway);
        }
        if (toward) {
            if (!ownBackground) return crossing(smB, i, thrToward);
            const double t25 = crossing(proj, i, towardLevel);
            if (!lighterBacking) return t25;
            const double t50 = beyond(i, 0.5), t75 = beyond(i, 0.75);
            if (!std::isnan(t75) && std::abs(t25 - t75) > rampMinPx) return t25; // shade ramp
            return std::isnan(t50) ? t25 : t50;                                  // step: half way
        }
        if (away) return crossing(dark, i, thrAway);
    }
    if (k0 > 0) { // paper all the way to the scan border
        atBorder = true;
        return s[k0].tau - 0.5;
    }
    return std::numeric_limits<double>::quiet_NaN();
}

/// A card that does not lie flat has curved sides: one line per side misses the corners. The lines along the
/// first and the last part of the edge points `pts` of the side from `a` to `b`, where these lie on a line
/// better than on `side`; otherwise `side`.
std::array<Line, 2> endsOf(const Line& side, const std::vector<Vec2>& pts, Vec2 a, Vec2 b, double safetyPx) {
    const Line whole{side.p - perp(side.d) * safetyPx, side.d};
    std::array<Line, 2> out{whole, whole};
    const double t0 = dot(a - side.p, side.d), len = dot(b - side.p, side.d) - t0;
    if (len <= 0) return out;
    constexpr double kPart = 0.3;
    for (const bool atEnd : {false, true}) {
        std::vector<Vec2> part;
        double nearest = 1;
        for (const Vec2& p : pts) {
            const double t = (dot(p - side.p, side.d) - t0) / len, from = atEnd ? 1 - t : t;
            if (from > kPart) continue;
            part.push_back(p);
            nearest = std::min(nearest, from);
        }
        if (part.size() < 12 || nearest > 0.12) continue;
        auto l = cv::fitLineRobust(part);
        if (!l) continue;
        if (dot(l->d, side.d) < 0) l->d = l->d * -1.0;
        std::vector<double> off, offSide;
        for (const Vec2& p : part) {
            off.push_back(std::abs(signedDistance(*l, p)));
            offSide.push_back(std::abs(signedDistance(side, p)));
        }
        // #155: paper bends without a jump. Points that still lie on `side` where the line has left it mean
        // that the line runs along something in the card's pattern.
        const double clear = std::max(5.0, 0.004 * len);
        const auto onSide = std::count_if(part.begin(), part.end(), [&](const Vec2& p) {
            const Vec2 foot = side.p + side.d * dot(p - side.p, side.d);
            const double gap = std::abs(signedDistance(*l, foot));
            return gap > clear && std::abs(signedDistance(side, p)) < 0.3 * gap;
        });
        if (onSide >= 2 && 10 * static_cast<size_t>(onSide) >= part.size()) continue;
        const double sigma = 1.4826 * medianOf(off), before = 1.4826 * medianOf(offSide);
        const double turn = std::abs(side.d.x * l->d.y - side.d.y * l->d.x);
        if (sigma > 0.0015 * len || before < 2 * sigma || before < 0.002 * len || before > 0.03 * len ||
            turn > 0.1)
            continue;
        out[atEnd ? 1 : 0] = {l->p - perp(l->d) * safetyPx, l->d};
    }
    return out;
}

std::atomic<bool> g_refineAsBefore{false};
std::atomic<uint64_t> g_outerLines{0}, g_outerLinesAgain{0};

} // namespace

double endAtTheDarkLine(const Sample* s, int n, double edge, double near, double reach, double pxPerMm,
                        const std::array<double, 3>& paper) {
    if (std::isnan(edge) || n < 12) return edge;
    const double scale = std::sqrt(3.0) * 100.0; // as the edge search counts luminance
    const double ofPaper = (paper[0] + paper[1] + paper[2]) / 3.0;
    const auto light = [&](int i) { // lighter than the paper, over three samples
        double sum = 0;
        int count = 0;
        for (int j = std::max(0, i - 1); j <= std::min(n - 1, i + 1); ++j)
            if (!s[j].outside) sum += (s[j].v[0] + s[j].v[1] + s[j].v[2]) / 3.0, ++count;
        return count ? (sum / count - ofPaper) * scale : 0.0;
    };
    // only a lid lighter than the paper shows a dark line between them
    std::vector<double> lid;
    for (int i = 0; i < n && static_cast<int>(lid.size()) < paperSamples(n); ++i)
        if (!s[i].outside) lid.push_back(light(i));
    if (lid.size() < 3 || cv::median(lid) < 3.0) return edge;
    int darkest = -1;
    for (int i = 1; i + 1 < n; ++i)
        if (s[i].tau > edge && std::abs(s[i].tau - near) <= reach &&
            (darkest < 0 || light(i) < light(darkest)))
            darkest = i;
    if (darkest < 0) return edge;
    std::vector<double> inside;
    for (int i = darkest + 4; i < n; ++i)
        inside.push_back(light(i));
    if (inside.size() < 6) return edge;
    const double level = cv::median(inside), depth = level - light(darkest);
    if (depth < std::max(1.5, 3.0 * cv::madSigma(inside, level))) return edge;
    // paper beyond a dark line keeps the paper's lightness; a shade only passes it on its way to the lid's
    std::vector<double> asPaper;
    for (int i = darkest - 1; i >= 0 && s[i].tau > edge; --i)
        if (std::abs(light(i) - level) < 0.3 * depth) asPaper.push_back(light(i));
    if (asPaper.size() > 3) {
        const auto half = static_cast<std::ptrdiff_t>(asPaper.size() / 2);
        const double nearer = std::accumulate(asPaper.begin(), asPaper.begin() + half, 0.0) / half;
        const double further = std::accumulate(asPaper.end() - half, asPaper.end(), 0.0) / half;
        if (further - nearer < 0.15 * depth) return edge;
    }
    // The paper ends half way down into the line; where it darkens slowly toward its edge, just beside it.
    const double atMost = s[darkest].tau + std::max(1.0, 0.08 * pxPerMm), half = level - 0.5 * depth;
    for (int i = darkest; i + 1 < n; ++i)
        if (light(i + 1) > half) {
            const double f = (half - light(i)) / std::max(1e-9, light(i + 1) - light(i));
            return std::min(atMost, s[i].tau + std::clamp(f, 0.0, 1.0) * (s[i + 1].tau - s[i].tau));
        }
    return edge;
}

double endOfThePapersHue(const Sample* s, int n, double edge, const std::array<double, 3>& paper) {
    if (std::isnan(edge)) return edge;
    const auto hue = [](double r, double g, double b) {
        const double m = (r + g + b) / 3.0;
        return std::array<double, 3>{(r - m) * 100.0, (g - m) * 100.0, (b - m) * 100.0};
    };
    // the lid: the samples of the outer fifth that lie in the scan
    int k0 = 0;
    while (k0 < n && s[k0].outside)
        ++k0;
    const int q = std::max(3, n / 5);
    if (k0 >= n - 2 * q) return edge;
    std::array<double, 3> lid{};
    for (int c = 0; c < 3; ++c) {
        std::vector<double> v;
        for (int i = k0; i < k0 + q; ++i)
            v.push_back(s[i].v[c]);
        lid[c] = medianOf(std::move(v));
    }
    // a lid hardly lighter than the paper has no shade as light as it: the edge by lightness stands
    if (lid[0] + lid[1] + lid[2] < paper[0] + paper[1] + paper[2] + 3 * 0.04) return edge;
    const auto hp = hue(paper[0], paper[1], paper[2]), hl = hue(lid[0], lid[1], lid[2]);
    double d2 = 0;
    for (int c = 0; c < 3; ++c)
        d2 += (hl[c] - hp[c]) * (hl[c] - hp[c]);
    if (d2 < 1.5 * 1.5) return edge; // paper and lid of one hue
    // 0 = the paper's hue, 1 = the lid's
    const auto towardLid = [&](int i) {
        const auto h = hue(s[i].v[0], s[i].v[1], s[i].v[2]);
        double along = 0;
        for (int c = 0; c < 3; ++c)
            along += (h[c] - hp[c]) * (hl[c] - hp[c]);
        return along / d2;
    };
    std::vector<double> tail;
    for (int i = n - q; i < n; ++i)
        tail.push_back(towardLid(i));
    if (cv::madSigma(tail, cv::median(tail)) > 0.25) return edge; // lost in the paper's own colour noise
    int i = k0;
    while (i < n && s[i].tau < edge)
        ++i;
    // a sample or two of the other hue (a JPEG's blocks, a speck) do not end the shade
    double end = edge;
    for (int paperInARow = 0; i < n && paperInARow < 3; ++i) {
        if (towardLid(i) < 0.5) {
            ++paperInARow;
        } else {
            paperInARow = 0;
            end = s[i].tau;
        }
    }
    return end;
}

void setRefineAsBefore(bool on) {
    g_refineAsBefore.store(on, std::memory_order_relaxed);
}
RefineWork refineWork() {
    return {g_outerLines.load(std::memory_order_relaxed), g_outerLinesAgain.load(std::memory_order_relaxed)};
}

Status refineItems(ImageSource& src, std::vector<DetectedItem>& items, double dpi, int proxyScale,
                   double safetyPx, std::vector<RefineStats>& stats, const CancelToken& cancel,
                   const ProgressFn& progress, const std::vector<std::array<bool, 4>>* locked,
                   bool keepUnmeasured, double reachMm, bool onTheEdge, bool picture) {
    return refineItems(src, items, std::vector<double>(items.size(), dpi), proxyScale, safetyPx, stats,
                       cancel, progress, locked, keepUnmeasured, reachMm, onTheEdge, picture);
}

Status refineItems(ImageSource& src, std::vector<DetectedItem>& items, const std::vector<double>& dpiOfItem,
                   int proxyScale, double safetyPx, std::vector<RefineStats>& stats,
                   const CancelToken& cancel, const ProgressFn& progress,
                   const std::vector<std::array<bool, 4>>* locked, bool keepUnmeasured, double reachMm,
                   bool onTheEdge, bool picture, const ProfileSpanMm* span) {
    const ImageInfo& info = src.info();
    if (dpiOfItem.size() != items.size())
        return makeError(Errc::invalid_argument, "refineItems: one resolution per item is needed");
    const int widest = 4 * proxyScale + 16;
    // What follows from an item's resolution. Nothing else in an item's result depends on the other items:
    // they only share the pass over the source.
    struct Reach {
        double pxPerMm = 0;
        int half = 0;    ///< search this far on each side of a line
        int extraIn = 0; ///< and this much further inside on an outer line
    };
    std::vector<Reach> reachOf(items.size());
    for (size_t i = 0; i < items.size(); ++i) {
        Reach& r = reachOf[i];
        r.pxPerMm = dpiOfItem[i] / 25.4;
        r.half =
            reachMm > 0 ? std::clamp(static_cast<int>(std::lround(reachMm * r.pxPerMm)), 6, widest) : widest;
        // The proxy estimate may include a scanner shadow (~1 mm) along the edge: outer profiles reach 2 mm
        // further inside so that their inner end is real paper.
        r.extraIn = static_cast<int>(std::lround(2.0 * r.pxPerMm));
        if (span) {
            r.half = std::max(6, static_cast<int>(std::lround(span->out * r.pxPerMm)));
            r.extraIn = static_cast<int>(std::lround(span->in * r.pxPerMm)) - r.half;
        }
    }
    stats.assign(items.size(), RefineStats{});

    // ---- 1. build profile lines ----
    // An item's lines lie one after the other: those of its outer sides 0 to 3, then its picture's (the sides
    // of a quad, or all the rays of a circle). Side s has the lines from [s] up to [s + 1].
    struct LinesOf {
        std::array<size_t, 5> outer{}, inner{};
    };
    std::vector<LinesOf> linesOf(items.size());
    std::vector<ProfileLine> lines;
    for (size_t i = 0; i < items.size(); ++i) {
        const int half = reachOf[i].half, extraIn = reachOf[i].extraIn;
        // start from the proxy quad expanded by one proxy pixel (outside the paper)
        const Shape outer = expandShape(items[i].outer, proxyScale * 0.5);
        for (int s = 0; s < 4; ++s) {
            linesOf[i].outer[static_cast<size_t>(s)] = lines.size();
            const Vec2 a = outer.quad.p[s], b = outer.quad.p[(s + 1) % 4];
            const double len = norm(b - a);
            const Vec2 d = normalized(b - a);
            const int count = std::clamp(static_cast<int>(len / std::max(4.0, len / 160.0)), 8, 200);
            for (int k = 0; k < count; ++k) {
                const double t = (k + 0.5) / count;
                lines.push_back({i, s, Kind::outer, a + (b - a) * t, perp(d), t, half, extraIn, 0});
            }
        }
        linesOf[i].outer[4] = lines.size();
        linesOf[i].inner.fill(lines.size());
        if (!picture) continue;
        const Shape& in = items[i].inner;
        if (in.kind == ShapeKind::quad) {
            for (int s = 0; s < 4; ++s) {
                linesOf[i].inner[static_cast<size_t>(s)] = lines.size();
                const Vec2 a = in.quad.p[s], b = in.quad.p[(s + 1) % 4];
                const double len = norm(b - a);
                const Vec2 d = normalized(b - a);
                const int count = std::clamp(static_cast<int>(len / std::max(6.0, len / 100.0)), 8, 120);
                for (int k = 0; k < count; ++k) {
                    const double t = 0.15 + 0.7 * (k + 0.5) / count;
                    lines.push_back({i, s, Kind::inner, a + (b - a) * t, perp(d), t, half, 0, 0});
                }
            }
        } else {
            const Ellipse& e = in.ellipse;
            for (int k = 0; k < 180; ++k) {
                const double th = k * 2 * kPi / 180;
                const Vec2 dir{std::cos(th), std::sin(th)};
                lines.push_back({i, k, Kind::innerCircle, e.c + dir * e.rx, dir * -1.0, th, half, 0, 0});
            }
        }
        linesOf[i].inner[4] = lines.size();
    }

    // ---- 2. the pixels of the lines, read in one increasing-row pass ----
    std::vector<ProfileSpan> spans;
    spans.reserve(lines.size());
    size_t total = 0;
    for (auto& l : lines) {
        l.offset = total;
        total += static_cast<size_t>(2 * l.half + 1 + l.extraIn);
        spans.push_back({l.base, l.n, -l.half, 2 * l.half + 1 + l.extraIn});
    }
    const auto held = accountBytes(MemCategory::other, 3 * total * sizeof(uint16_t));
    std::vector<uint16_t> values;
    FK_TRY(detail::readSpans(src, spans, values, cancel, progress));

    // ---- 3. a line's samples as the analysis reads them ----
    const bool linear = detail::linearEncoded(info); // #112

    // ---- 4. analysis per item ----
    // U097: several items at the same time. An item's analysis reads the lines and the values, and writes its
    // own item and its own stats.
    const bool asBefore = g_refineAsBefore.load(std::memory_order_relaxed);
    const auto analyseItem = [&](size_t i) {
        std::vector<Sample> profile;
        const auto samplesOf = [&](const ProfileLine& l) -> const Sample* {
            samplesOfSpan({l.base, l.n, -l.half, 2 * l.half + 1 + l.extraIn}, values.data() + 3 * l.offset,
                          info, linear, profile);
            return profile.data();
        };
        const LinesOf& mine = linesOf[i];
        // This item's lines of one kind, on side `s` or on every side (-1), in their order. `asBefore`
        // (tests): found among all lines, as before U097.
        const auto forLines = [&](Kind kind, int s, const auto& fn) {
            if (asBefore) {
                for (size_t k = 0; k < lines.size(); ++k)
                    if (lines[k].item == i && lines[k].kind == kind && (s < 0 || lines[k].side == s)) fn(k);
                return;
            }
            const std::array<size_t, 5>& at = kind == Kind::outer ? mine.outer : mine.inner;
            const size_t to = at[s < 0 ? 4 : static_cast<size_t>(s) + 1];
            for (size_t k = at[s < 0 ? 0 : static_cast<size_t>(s)]; k < to; ++k)
                fn(k);
        };
        DetectedItem& item = items[i];
        RefineStats& st = stats[i];
        const Shape start = expandShape(item.outer, proxyScale * 0.5);
        const double pxPerMm = reachOf[i].pxPerMm;
        const int half = reachOf[i].half;
        const double cornerZone = std::max(4.0 * pxPerMm, item.cornerRadiusPx + 1.0 * pxPerMm);
        std::array<Line, 4> finalLines{};
        std::array<std::array<Line, 2>, 4> ends{};
        std::array<Line, 4> outside{}; // the same, moved out until every edge point is inside
        int validTotal = 0, linesTotal = 0;
        std::vector<double> contrasts, residAll;
        // (U154: a shade half a millimetre wide is 2 px at 100 dpi, where 6 px took the shade for a blurred
        // step and the print's side out to the middle of it)
        const double rampMin = std::max(std::clamp(0.5 * pxPerMm, 3.0, 6.0), 0.2 * pxPerMm);
        // What the profile of each outer line says by itself (U097: kept for the sides below), and the
        // print's paper–background contrast from the profiles that lie wholly inside the scan.
        struct OuterEdge {
            double tau = 0, C = 0, noise = 1;
            bool atBorder = false, truncated = false;
            std::array<double, 3> paper{};
        };
        const auto edgeOf = [&](const ProfileLine& l, double contrastHint) {
            OuterEdge e;
            e.tau = analyseOuter(samplesOf(l), 2 * l.half + 1 + l.extraIn, contrastHint, e.C, e.noise, 3,
                                 rampMin, e.atBorder, e.truncated, e.paper);
            return e;
        };
        std::vector<OuterEdge> alone(asBefore ? 0 : mine.outer[4] - mine.outer[0]);
        double itemC = 0;
        uint64_t outerLines = 0, again = 0;
        {
            std::vector<double> cs;
            forLines(Kind::outer, -1, [&](size_t k) {
                const OuterEdge e = edgeOf(lines[k], 0);
                if (!asBefore) alone[k - mine.outer[0]] = e;
                if (!e.truncated && !std::isnan(e.C)) cs.push_back(e.C);
                ++outerLines;
            });
            if (!cs.empty()) itemC = cv::median(cs);
        }
        for (int s = 0; s < 4; ++s) {
            const Vec2 a = start.quad.p[s], b = start.quad.p[(s + 1) % 4];
            const double len = norm(b - a);
            const Line startLine{a, normalized(b - a)};
            // where an unmeasured side ends up: the outward proxy estimate plus the safety margin, or, when
            // snapping, exactly where it was (#119: each pass would push it out by both again)
            const Line keptLine = keepUnmeasured && item.outer.kind == ShapeKind::quad
                                      ? Line{item.outer.quad.p[s], normalized(item.outer.quad.p[(s + 1) % 4] -
                                                                              item.outer.quad.p[s])}
                                      : Line{startLine.p - perp(startLine.d) * safetyPx, startLine.d};
            if (locked && i < locked->size() && (*locked)[i][s]) {
                // abuts a neighbour or the scan border: nothing to measure against
                finalLines[s] = keptLine;
                st.sidesLocked++;
                continue;
            }
            // the inner end of every profile must be this side's paper: near the corners a profile may end in
            // the neighbouring side's shadow band or on the backing (its "edge" would be meaningless)
            struct OuterHit {
                const ProfileLine* l;
                double tau, C, noise;
                bool atBorder, truncated;
                std::array<double, 3> paper;
            };
            std::vector<OuterHit> hits;
            forLines(Kind::outer, s, [&](size_t k) {
                const ProfileLine& l = lines[k];
                ++linesTotal;
                OuterEdge e;
                if (asBefore) {
                    e = edgeOf(l, itemC);
                    ++again;
                } else {
                    // The print's contrast is read only by a profile that the scan's border cuts off, where
                    // there is one: every other profile says with it what it said alone.
                    e = alone[k - mine.outer[0]];
                    if (e.truncated && itemC > 0) {
                        e = edgeOf(l, itemC);
                        ++again;
                    }
                }
                OuterHit h{&l, e.tau, e.C, e.noise, e.atBorder, e.truncated, e.paper};
                if (h.noise > 0 && !std::isnan(h.C)) contrasts.push_back(h.C / h.noise);
                hits.push_back(h);
            });
            std::array<double, 3> sidePaper{};
            double sideC = 0;
            {
                std::array<std::vector<double>, 3> pc;
                std::vector<double> cs;
                for (const auto& h : hits)
                    if (!std::isnan(h.tau)) {
                        for (int c = 0; c < 3; ++c)
                            pc[c].push_back(h.paper[c]);
                        if (!h.truncated && !std::isnan(h.C)) cs.push_back(h.C);
                    }
                for (int c = 0; c < 3; ++c)
                    sidePaper[c] = pc[c].empty() ? 0.0 : cv::median(pc[c]);
                sideC = cs.empty() ? 0.0 : cv::median(cs);
            }
            std::vector<Vec2> pts, fitPts;
            std::vector<double> alongs;
            std::vector<bool> toBorder;      // the profile saw paper up to the scan border
            std::vector<const OuterHit*> of; // whose point it is
            std::vector<std::array<double, 3>> paperOf;
            std::vector<const ProfileLine*> lineOf;
            const auto inFit = [&](double along) {
                return along * len > cornerZone && along * len < len - cornerZone;
            };
            for (const auto& h : hits) {
                if (std::isnan(h.tau)) continue;
                double d2 = 0;
                for (int c = 0; c < 3; ++c)
                    d2 += (h.paper[c] - sidePaper[c]) * (h.paper[c] - sidePaper[c]);
                if (std::sqrt(d2) * 100.0 > std::max(0.25 * sideC, 4.0 * h.noise)) continue; // not this paper
                ++validTotal;
                const ProfileLine& l = *h.l;
                const Vec2 p = l.base + l.n * h.tau;
                pts.push_back(p);
                alongs.push_back(l.along);
                toBorder.push_back(h.atBorder);
                of.push_back(&h);
                paperOf.push_back(h.paper);
                lineOf.push_back(&l);
                if (inFit(l.along) && !h.atBorder) fitPts.push_back(p);
            }
            // U118 (#180): a side that the scan's border cuts. Most of its profiles see no edge; the few that
            // do see something else (the picture's edge, a shade) and would turn the side into the paper.
            const Vec2 middle = (a + b) * 0.5;
            const double toEdge =
                std::min({middle.x, middle.y, static_cast<double>(src.info().width) - middle.x,
                          static_cast<double>(src.info().height) - middle.y});
            const bool cutByTheBorder = 2 * pts.size() < hits.size() && toEdge <= 0;
            if (fitPts.size() < 6 || cutByTheBorder) {
                // cannot refine this side: keep the (outward) proxy estimate, or where it was when snapping
                finalLines[s] = keptLine;
                st.sidesKept++;
                continue;
            }
            auto fit = cv::fitLineRobust(fitPts);
            Line L = fit ? *fit : startLine;
            if (dot(L.d, startLine.d) < 0) L.d = L.d * -1.0;
            // U116 (#180): a point outside the side's line may be the far end of a shade as light as the
            // paper. Where the hue says so, the paper ends where the shade begins, and the line is fitted
            // again.
            for (int round = 0; round < 3; ++round) {
                bool moved = false;
                for (size_t k = 0; k < pts.size(); ++k) {
                    if (!of[k] || -signedDistance(L, pts[k]) < std::max(2.0, 0.15 * pxPerMm)) continue;
                    const OuterHit& h = *of[k];
                    of[k] = nullptr; // asked once
                    const double end =
                        endOfThePapersHue(samplesOf(*h.l), 2 * h.l->half + 1 + h.l->extraIn, h.tau, h.paper);
                    if (end - h.tau < std::max(4.0, 0.3 * pxPerMm) || end - h.tau > 2.5 * pxPerMm)
                        continue; // no shade is wider
                    pts[k] = h.l->base + h.l->n * end;
                    toBorder[k] = false;
                    moved = true;
                }
                if (!moved) break;
                fitPts.clear();
                for (size_t k = 0; k < pts.size(); ++k)
                    if (inFit(alongs[k]) && !toBorder[k]) fitPts.push_back(pts[k]);
                fit = cv::fitLineRobust(fitPts);
                if (!fit) break;
                L = *fit;
                if (dot(L.d, startLine.d) < 0) L.d = L.d * -1.0;
            }
            // U156: a thin dark line lies between the paper and a lighter lid, and most profiles end there.
            // Where it is faint, a profile goes on to the shade behind it, 0.3 to 0.8 mm further out. Each
            // point is asked for a dark line just inside it: first all of them, for a side that most of them
            // saw too far out; then those outside the line that the others agree on.
            const auto toTheDarkLine = [&](size_t k, double in, double reach) {
                const ProfileLine& l = *lineOf[k];
                const double tau = dot(pts[k] - l.base, l.n);
                return l.base + l.n * endAtTheDarkLine(samplesOf(l), 2 * l.half + 1 + l.extraIn, tau,
                                                       tau + in, reach, pxPerMm, paperOf[k]);
            };
            {
                const double reach = std::max(3.0, 0.5 * pxPerMm), on = std::max(1.5, 0.1 * pxPerMm);
                std::vector<Vec2> moved = pts, fitMoved;
                for (size_t k = 0; k < pts.size(); ++k) {
                    if (toBorder[k]) continue;
                    moved[k] = toTheDarkLine(k, reach, reach);
                    if (inFit(alongs[k])) fitMoved.push_back(moved[k]);
                }
                const auto agree = [&](const Line& l, const std::vector<Vec2>& v) {
                    return static_cast<double>(std::count_if(v.begin(), v.end(), [&](const Vec2& p) {
                        return std::abs(signedDistance(l, p)) <= on;
                    }));
                };
                if (auto inner = cv::fitLineRobust(fitMoved)) {
                    if (dot(inner->d, L.d) < 0) inner->d = inner->d * -1.0;
                    const double now = agree(*inner, fitMoved), all = static_cast<double>(fitMoved.size());
                    const double in =
                        signedDistance(L, inner->p + inner->d * dot(middle - inner->p, inner->d));
                    if (in > on && now >= 0.6 * all && (now > agree(L, fitPts) || now >= 0.8 * all)) {
                        L = *inner;
                        pts = moved;
                        fitPts = fitMoved;
                    }
                }
            }
            {
                std::vector<double> off;
                for (const Vec2& p : fitPts)
                    off.push_back(signedDistance(L, p));
                const double wide = cv::madSigma(off, cv::median(off));
                // (points that lie far apart say nothing about where the line is)
                if (wide <= std::max(1.5, 0.09 * pxPerMm))
                    for (size_t k = 0; k < pts.size(); ++k) {
                        const double out = -signedDistance(L, pts[k]);
                        if (!toBorder[k] && out >= std::max(2.0, 0.15 * pxPerMm))
                            pts[k] = toTheDarkLine(k, out, 3.0 * wide + 1.5);
                    }
            }
            // residual spread
            std::vector<double> res;
            for (const Vec2& p : fitPts)
                res.push_back(signedDistance(L, p));
            const double med = cv::median(res);
            const double sig = cv::madSigma(res, med);
            residAll.push_back(sig);
            // containment: accepted outward residuals (isolated single-line outliers ignored)
            std::vector<double> outward(pts.size());
            for (size_t k = 0; k < pts.size(); ++k)
                outward[k] = -signedDistance(L, pts[k]);
            double shift = 0;
            const double outlierGate = 4.0 * sig + 2.0;
            // #131 (Windows, an Instax Mini with a 2 % dark margin): a few profiles cut by the scan border
            // reached the picture before the paper's edge and saw "paper up to the border"; they pushed the
            // measured side 18 px out to the border. Where most of the side's profiles found its edge inside
            // the scan, such a profile is no evidence of paper beyond it.
            const auto nBorder = static_cast<size_t>(std::count(toBorder.begin(), toBorder.end(), true));
            const bool borderFew = 4 * nBorder <= pts.size();
            // U102 (#180, a whole print 3 to 6 mm from the border of a scan at 105 dpi): there a profile
            // reaches 5 mm out and 7 mm in, so the border cut off a third of the side's profiles and their
            // inner end lay in the picture. Where the pass saw the side inside the scan, with ground between
            // it and the border, and the measured line lies where the pass saw it, the paper ends there,
            // however many such profiles say otherwise. A side that the border cuts, or a print that fills
            // the scan, is no such side: the pass saw it at the border.
            const auto seenInsideTheScan = [&](size_t k) {
                const Vec2 onLine = pts[k] - perp(L.d) * signedDistance(L, pts[k]);
                const double agrees = kPassAgreesMm * pxPerMm;
                return std::abs(signedDistance(startLine, onLine)) <= agrees &&
                       -signedDistance(startLine, pts[k]) > agrees;
            };
            // U154 (a whole print 1 to 2 mm from the scan's border at 1200 dpi): the pass took the strip of
            // shaded lid for a part of the print, and toward one corner the paper ended 2 mm inside the
            // pass's side. The profiles there begin at the edge itself: what they took for paper holds its
            // shade, and they find the next step further out. Where most of the side's profiles agree on its
            // line, such a profile is no evidence of paper beyond it.
            const auto agreeing = std::count_if(outward.begin(), outward.end(),
                                                [&](double o) { return std::abs(o + med) <= outlierGate; });
            const bool mostAgree = 2 * static_cast<size_t>(agreeing) > hits.size();
            const auto beginsAtTheEdge = [&](size_t k) {
                const ProfileLine& l = *lineOf[k];
                const int n = 2 * l.half + 1 + l.extraIn;
                const double inside = -signedDistance(L, l.base);
                // (a line further inside, in a small file, may be the picture's edge)
                return inside > l.half + l.extraIn - paperSamples(n) && inside < 3.0 * pxPerMm;
            };
            for (size_t k = 0; k < pts.size(); ++k) {
                double o = outward[k];
                if (o <= shift) continue;
                if (mostAgree && o - (-med) > outlierGate && beginsAtTheEdge(k)) continue;
                if (toBorder[k] && o - (-med) > outlierGate && (borderFew || seenInsideTheScan(k))) continue;
                if (o - (-med) > outlierGate) {
                    // corner zones: profiles there cross the neighbouring side's shadow band or the rounded
                    // corner, and the corner itself is contained by the two side lines — an outlier there is
                    // not paper beyond the line
                    const double along = alongs[k] * len;
                    if (along < cornerZone || along > len - cornerZone) continue;
                    const bool prev = k > 0 && outward[k - 1] > o - 2.0;
                    const bool next = k + 1 < pts.size() && outward[k + 1] > o - 2.0;
                    if (!prev && !next) continue; // isolated speck, not paper
                }
                shift = o;
            }
            outside[s] = Line{L.p - perp(L.d) * (shift + safetyPx), L.d};
            ends[s] = onTheEdge ? endsOf(L, fitPts, a, b, safetyPx) : std::array<Line, 2>{L, L};
            finalLines[s] = onTheEdge ? Line{L.p - perp(L.d) * safetyPx, L.d} : outside[s];
            if (keepUnmeasured) {
                // #140: a print that fills the scan has no edge to see there. What was measured at the scan's
                // border is no edge when it puts the side outside the file: the side stays where it was.
                const Line& f = finalLines[s];
                const Vec2 mid = f.p + f.d * dot((a + b) * 0.5 - f.p, f.d);
                if (mid.x < 0 || mid.y < 0 || mid.x > static_cast<double>(src.info().width) ||
                    mid.y > static_cast<double>(src.info().height)) {
                    finalLines[s] = keptLine;
                    st.sidesKept++;
                    continue;
                }
            }
            st.sideMeasured[static_cast<size_t>(s)] = true;
            const auto farOut = std::count_if(hits.begin(), hits.end(), [](const OuterHit& h) {
                return h.tau > h.l->half + 0.5 * h.l->extraIn; // (no, for a NaN)
            });
            const auto all = static_cast<double>(hits.size());
            std::vector<double> inward = outward;
            const auto sixth = inward.begin() + static_cast<std::ptrdiff_t>(inward.size() / 6);
            std::nth_element(inward.begin(), sixth, inward.end());
            st.side[static_cast<size_t>(s)] = {L,
                                               sig,
                                               static_cast<double>(pts.size()) / all,
                                               static_cast<double>(farOut) / all,
                                               shift,
                                               std::max(0.0, -*sixth)};
        }
        g_outerLines.fetch_add(outerLines, std::memory_order_relaxed);
        g_outerLinesAgain.fetch_add(again, std::memory_order_relaxed);
        st.measured = linesTotal > 0;
        st.validFraction = linesTotal ? static_cast<double>(validTotal) / linesTotal : 0.0;
        st.contrast = contrasts.empty() ? 0.0 : cv::median(contrasts);
        st.residualSigma = residAll.empty() ? 0.0 : *std::max_element(residAll.begin(), residAll.end());
        const Shape fallback = keepUnmeasured ? item.outer : expandShape(start, safetyPx);
        const auto enclosed = [&](const std::array<Line, 4>& sides) {
            std::array<Vec2, 4> corners;
            for (size_t s = 0; s < 4; ++s) {
                const auto c = intersect(sides[(s + 3) % 4], sides[s]);
                if (!c) return fallback;
                corners[s] = *c;
            }
            const Shape q = Shape::fromQuad(normalizeQuad(corners));
            return isValid(q) ? q : fallback;
        };
        Shape refined = enclosed(finalLines);
        if (onTheEdge) {
            for (size_t s = 0; s < 4; ++s)
                if (!st.sideMeasured[s]) ends[s] = {finalLines[s], finalLines[s]};
            std::array<Vec2, 4> corners;
            bool ok = true;
            for (size_t s = 0; s < 4 && ok; ++s) {
                const auto c = intersect(ends[(s + 3) % 4][1], ends[s][0]);
                if (c) corners[s] = *c;
                ok = c.has_value();
            }
            const Shape bent = ok ? Shape::fromQuad(normalizeQuad(corners)) : refined;
            if (isValid(bent)) refined = bent;
        }
        if (onTheEdge) {
            for (size_t s = 0; s < 4; ++s)
                if (!st.sideMeasured[s]) outside[s] = finalLines[s];
            st.outside = enclosed(outside);
        }
        for (int s = 0; s < 4; ++s) {
            const Vec2 a = item.outer.quad.p[s], b = item.outer.quad.p[(s + 1) % 4];
            const Line orig{a, normalized(b - a)};
            const Vec2 mid = (refined.quad.p[s] + refined.quad.p[(s + 1) % 4]) * 0.5;
            item.refineOffsetPx[s] = -signedDistance(orig, mid);
        }
        item.outer = refined;
        if (!picture) return;

        // ---- inner ----
        Shape& in = item.inner;
        int innerValid = 0, innerTotal = 0;
        if (in.kind == ShapeKind::quad) {
            std::array<Line, 4> il{};
            bool allOk = true;
            for (int s = 0; s < 4; ++s) {
                const Vec2 a = in.quad.p[s], b = in.quad.p[(s + 1) % 4];
                const Line startLine{a, normalized(b - a)};
                std::vector<Vec2> pts;
                forLines(Kind::inner, s, [&](size_t k) {
                    const ProfileLine& l = lines[k];
                    ++innerTotal;
                    double C = 0, noise = 1;
                    // orientation: inner normal points into the image; frame is at τ < 0
                    const double tau = analyse(samplesOf(l), 2 * l.half + 1, C, noise, 2);
                    if (std::isnan(tau)) return;
                    ++innerValid;
                    pts.push_back(l.base + l.n * tau);
                });
                if (pts.size() < 6) {
                    il[s] = startLine;
                    continue;
                }
                auto fit = cv::fitLineRobust(pts);
                if (!fit) {
                    il[s] = startLine;
                    continue;
                }
                Line L = *fit;
                if (dot(L.d, startLine.d) < 0) L.d = L.d * -1.0;
                // do not move further than half the search window from the proxy estimate
                const double moved = signedDistance(startLine, L.p);
                if (std::abs(moved) > half * 0.9) {
                    il[s] = startLine;
                    continue;
                }
                il[s] = L;
            }
            std::array<Vec2, 4> c;
            for (int s = 0; s < 4 && allOk; ++s) {
                auto v = intersect(il[(s + 3) % 4], il[s]);
                if (!v)
                    allOk = false;
                else
                    c[s] = *v;
            }
            if (allOk) {
                Shape ni2 = Shape::fromQuad(normalizeQuad(c));
                if (isValid(ni2)) in = ni2;
            }
        } else {
            std::vector<Vec2> pts;
            forLines(Kind::innerCircle, -1, [&](size_t k) {
                const ProfileLine& l = lines[k];
                ++innerTotal;
                double C = 0, noise = 1;
                const double tau = analyse(samplesOf(l), 2 * l.half + 1, C, noise, 2);
                if (std::isnan(tau)) return;
                ++innerValid;
                pts.push_back(l.base + l.n * tau);
            });
            if (pts.size() >= 40) {
                auto circ = cv::fitCircleRobust(pts);
                if (circ && std::abs(circ->r - in.ellipse.rx) < half && norm(circ->c - in.ellipse.c) < half)
                    in = Shape::fromEllipse({circ->c, circ->r, circ->r, 0});
            }
        }
        st.innerValidFraction = innerTotal ? static_cast<double>(innerValid) / innerTotal : 0.0;
        // inner confidence nudged by full-resolution evidence
        if (st.innerValidFraction < 0.4)
            item.innerConfidence = std::min(item.innerConfidence, 0.55);
        else if (st.innerValidFraction > 0.8)
            item.innerConfidence = std::min(1.0, item.innerConfidence + 0.1);
    };
    parallelFor(
        static_cast<int64_t>(items.size()), [&](int64_t i) { analyseItem(static_cast<size_t>(i)); },
        static_cast<int64_t>(std::max(1, detail::detectThreads())));
    return {};
}

} // namespace fk::detail

namespace fk {

Result<DetectedItem> snapToEdges(ImageSource& src, const DetectedItem& seed, double dpi,
                                 const CancelToken& cancel, const Shape* detectedOuter) {
    const int scale = std::max(1, static_cast<int>(std::round(dpi / 300.0)));
    // #119/#121: one pass searches a window around where the side starts; a side pulled far inside the paper
    // may stop short, so the pass repeats from its own result (at most 3 times) until no corner moves more
    // than half a pixel. A side with no edge to measure stays where it is.
    // Every quad below lists its corners as the one the search started from does (`listedLike`), so that side
    // s is the same side of the print in all of them and in `measured`: a pass returns its quad listed from
    // the corner nearest the scan's origin, which on a print turned about 45 degrees is another corner after
    // a small move (#129).
    struct Snapped {
        DetectedItem item;
        std::array<bool, 4> measured{};
    };
    const auto lineOf = [](const Shape& q, size_t s) {
        const Vec2 a = q.quad.p[s], b = q.quad.p[(s + 1) % 4];
        return Line{a, normalized(b - a)};
    };
    // `q` with its corners listed so that side s runs the same way as side s of `like`, whichever corner
    // either lists first
    const auto listedLike = [&](const Shape& like, const Shape& q) {
        size_t bestShift = 0;
        double bestDot = -1e9;
        for (size_t k = 0; k < 4; ++k) {
            double dot = 0;
            for (size_t s = 0; s < 4; ++s) {
                const Line a = lineOf(like, s), b = lineOf(q, (s + k) % 4);
                dot += a.d.x * b.d.x + a.d.y * b.d.y;
            }
            if (dot > bestDot) {
                bestDot = dot;
                bestShift = k;
            }
        }
        Shape r = q;
        for (size_t s = 0; s < 4; ++s)
            r.quad.p[s] = q.quad.p[(s + bestShift) % 4];
        return r;
    };
    const auto snapFrom = [&](const DetectedItem& start) -> Result<Snapped> {
        std::vector<DetectedItem> items{start};
        std::vector<detail::RefineStats> st;
        for (int pass = 0; pass < 3; ++pass) {
            const Shape before = items[0].outer;
            FK_TRY(detail::refineItems(src, items, dpi, scale, 1.0, st, cancel, {}, nullptr, true));
            if (before.kind != ShapeKind::quad || items[0].outer.kind != ShapeKind::quad) break;
            items[0].outer = listedLike(before, items[0].outer);
            double moved = 0;
            for (size_t i = 0; i < 4; ++i)
                moved = std::max(moved, std::hypot(items[0].outer.quad.p[i].x - before.quad.p[i].x,
                                                   items[0].outer.quad.p[i].y - before.quad.p[i].y));
            if (moved < 0.5) break;
        }
        return Snapped{items[0], st.empty() ? std::array<bool, 4>{} : st[0].sideMeasured};
    };
    auto mine = snapFrom(seed);
    if (!mine) return mine.error();
    // what the caller gets when the detected outline has no say: the quad as a pass returns it
    const auto asSnapped = [&] {
        DetectedItem r = mine->item;
        if (r.outer.kind == ShapeKind::quad) r.outer = Shape::fromQuad(normalizeQuad(r.outer.quad.p));
        return r;
    };
    // #119/#128: with the detected outline known and the box still on that print, the search also runs from
    // the detected sides (where they lie further out than the user's). Per side: an edge found from only one
    // start wins; found from both, the outer one (a side pulled into the paper may stop on the picture's
    // edge; the paper's edge is outside it); found from neither, the user's side. So a side the user put on
    // the true edge inside a too-large detection stays, a side pulled into the paper comes back out, and a
    // box moved onto another print snaps to that print.
    const Shape& u = mine->item.outer;
    if (!detectedOuter || detectedOuter->kind != ShapeKind::quad || seed.outer.kind != ShapeKind::quad ||
        u.kind != ShapeKind::quad || !contains(*detectedOuter, centroid(seed.outer)))
        return asSnapped();
    const Shape det = listedLike(seed.outer, *detectedOuter);
    const Vec2 c = centroid(seed.outer);
    std::array<Line, 4> outerStart;
    bool differs = false;
    for (size_t s = 0; s < 4; ++s) {
        const Line m = lineOf(seed.outer, s), f = lineOf(det, s);
        const bool detectedOut = std::abs(signedDistance(f, c)) > std::abs(signedDistance(m, c)) + 0.5;
        outerStart[s] = detectedOut ? f : m;
        differs = differs || detectedOut;
    }
    if (!differs) return asSnapped();
    std::array<Vec2, 4> corners;
    for (size_t s = 0; s < 4; ++s) {
        auto p = intersect(outerStart[(s + 3) % 4], outerStart[s]);
        if (!p) return asSnapped();
        corners[s] = *p;
    }
    DetectedItem fromDetected = seed;
    fromDetected.outer = listedLike(seed.outer, Shape::fromQuad(normalizeQuad(corners)));
    if (!isValid(fromDetected.outer)) return asSnapped();
    auto theirs = snapFrom(fromDetected);
    if (!theirs) return theirs.error();
    const Shape& v = theirs->item.outer;
    if (v.kind != ShapeKind::quad) return asSnapped();
    // an edge found from the detected side confirms it only near it: further away it is another print's edge
    // or the picture's (#128: a neighbour 23 px beyond a side detected 60 px too far out)
    const double confirmPx = std::max(8.0, dpi / 25.4);
    std::array<Line, 4> sides;
    for (size_t s = 0; s < 4; ++s) {
        const Line lu = lineOf(u, s), lv = lineOf(v, s), ld = lineOf(det, s);
        const Vec2 mid = (v.quad.p[s] + v.quad.p[(s + 1) % 4]) * 0.5;
        const bool confirms = std::abs(signedDistance(ld, mid)) <= confirmPx;
        if (mine->measured[s] && theirs->measured[s])
            sides[s] =
                confirms && std::abs(signedDistance(lv, c)) > std::abs(signedDistance(lu, c)) ? lv : lu;
        else if (mine->measured[s])
            sides[s] = lu;
        else if (theirs->measured[s])
            sides[s] = confirms ? lv : lu;
        else {
            // no edge anywhere: back to the detected side if the user's lies just inside it (no cut), but a
            // side placed by hand further in, on a print whose edge cannot be seen, stays
            const Vec2 m = (u.quad.p[s] + u.quad.p[(s + 1) % 4]) * 0.5;
            sides[s] = std::abs(signedDistance(ld, m)) <= 2.0 * dpi / 25.4 ? outerStart[s] : lu;
        }
    }
    for (size_t s = 0; s < 4; ++s) {
        auto p = intersect(sides[(s + 3) % 4], sides[s]);
        if (!p) return asSnapped();
        corners[s] = *p;
    }
    DetectedItem out = mine->item;
    out.outer = Shape::fromQuad(normalizeQuad(corners));
    return isValid(out.outer) ? out : asSnapped();
}

} // namespace fk
