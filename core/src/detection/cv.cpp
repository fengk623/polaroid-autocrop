#include "cv.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>

namespace fk::cv {

double median(std::vector<double> v) {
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

namespace {
/// Running OR (dilate) / AND (erode) over ±r along the rows, then along the columns. A pixel outside the
/// image counts as set for the erosion and as clear for the dilation.
/// U072: counts per row from a prefix sum and per column from a row of running counts, so that every inner
/// loop walks memory in order (the earlier column pass stepped a whole row per pixel); the result is the same
/// bit for bit (test_cv_masks compares with the earlier code).
void morph(Mask& m, int r, bool dilateOp) {
    if (r <= 0 || m.w <= 0 || m.h <= 0) return;
    const int64_t w = m.w, h = m.h, R = r;
    std::vector<uint8_t> tmp(m.v.size());
    {
        // ext[k] = number of set pixels left of column clamp(k - R, 0, w): the window of column i is
        // ext[i + 2R + 1] - ext[i]
        std::vector<int32_t> ext(static_cast<size_t>(w + 2 * R + 1), 0), len(static_cast<size_t>(w));
        for (int64_t i = 0; i < w; ++i)
            len[static_cast<size_t>(i)] =
                static_cast<int32_t>(std::min(w, i + R + 1) - std::max<int64_t>(0, i - R));
        for (int64_t y = 0; y < h; ++y) {
            const uint8_t* in = m.v.data() + y * w;
            uint8_t* out = tmp.data() + y * w;
            int32_t* pre = ext.data() + R;
            int32_t run = 0;
            for (int64_t i = 0; i < w; ++i) {
                run += in[i] ? 1 : 0;
                pre[i + 1] = run;
            }
            for (int64_t k = w + 1; k <= w + R; ++k)
                pre[k] = run;
            const int32_t* lo = ext.data();
            const int32_t* hi = ext.data() + 2 * R + 1;
            if (dilateOp)
                for (int64_t i = 0; i < w; ++i)
                    out[i] = hi[i] != lo[i] ? 1 : 0;
            else
                for (int64_t i = 0; i < w; ++i)
                    out[i] = hi[i] - lo[i] == len[static_cast<size_t>(i)] ? 1 : 0;
        }
    }
    // columns: count[x] = set pixels of tmp in the rows [y - R, y + R] of the image
    std::vector<int32_t> count(static_cast<size_t>(w), 0);
    for (int64_t y = 0; y <= std::min(R, h - 1); ++y) {
        const uint8_t* row = tmp.data() + y * w;
        for (int64_t x = 0; x < w; ++x)
            count[static_cast<size_t>(x)] += row[x];
    }
    for (int64_t y = 0; y < h; ++y) {
        uint8_t* out = m.v.data() + y * w;
        const int32_t* c = count.data();
        if (dilateOp) {
            for (int64_t x = 0; x < w; ++x)
                out[x] = c[x] > 0 ? 1 : 0;
        } else {
            const int32_t windowLen =
                static_cast<int32_t>(std::min(h - 1, y + R) - std::max<int64_t>(0, y - R) + 1);
            for (int64_t x = 0; x < w; ++x)
                out[x] = c[x] == windowLen ? 1 : 0;
        }
        if (y + R + 1 < h) {
            const uint8_t* row = tmp.data() + (y + R + 1) * w;
            for (int64_t x = 0; x < w; ++x)
                count[static_cast<size_t>(x)] += row[x];
        }
        if (y - R >= 0) {
            const uint8_t* row = tmp.data() + (y - R) * w;
            for (int64_t x = 0; x < w; ++x)
                count[static_cast<size_t>(x)] -= row[x];
        }
    }
}
} // namespace

void dilate(Mask& m, int r) {
    morph(m, r, true);
}
void erode(Mask& m, int r) {
    morph(m, r, false);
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
        for (int64_t x = 0; x < w;) {
            if (!row[x]) {
                ++x;
                continue;
            }
            const int64_t a = x;
            while (x < w && row[x])
                ++x;
            const int64_t b = x; // [a, b)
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
                for (size_t q = 0; q < n; ++q)
                    absr[q] = std::abs(signedDistance(cand, pts[q]));
                const double med = median(absr);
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
        const double s = std::max(0.25, 1.4826 * median(absr));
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

} // namespace fk::cv
