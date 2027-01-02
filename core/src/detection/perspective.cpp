// Prints photographed at an angle: four-sided outlines, straightened before they are read.
#include "detect_internal.hpp"
#include "parallel_read.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>

namespace fk::detail {

Line lineThroughMost(const std::vector<Vec2>& near, const Line& side, double len) {
    const size_t every = std::max<size_t>(1, near.size() / 40);
    size_t most = 0;
    Line best = side;
    for (size_t m = 0; m < near.size(); m += every)
        for (size_t k = m + every; k < near.size(); k += every) {
            if (norm(near[k] - near[m]) < 0.3 * len) continue;
            const Line through{near[m], normalized(near[k] - near[m])};
            if (std::abs(dot(through.d, side.d)) < 0.9) continue;
            // counted until the points that are left cannot make it more than the most so far (U089)
            const size_t on = cv::countNearLine(near, through, 1.5, most);
            if (on > most) {
                most = on;
                best = through;
            }
        }
    return best;
}

namespace {

/// An outline covers at least this share of the photo (50 prints on a table with gaps: 0.5 % each, #142).
constexpr double kMinShare = 0.004;
/// A picture inside its paper frame: of 50 such prints 0.25 % each.
constexpr double kMinPictureShare = 0.0018;
/// Photo px: the film type of a shorter print is not sure (#142).
constexpr double kSmallPrintPx = 290;

/// The quadrilateral around a convex hull: the side whose removal adds the least area goes first, until four
/// are left; each is then fitted to the hull's boundary along it (rounded corners left out).
/// Something that touches the card (a reflection, a finger, a neighbour) bends the hull, not most of the
/// side: each side is the line that most of the outline along it lies on.
std::optional<Quad> quadAround(const std::vector<Vec2>& outline) {
    std::vector<Vec2> hull = cv::convexHull(outline);
    if (hull.size() < 4) return std::nullopt;
    while (hull.size() > 4) {
        const size_t n = hull.size();
        double best = std::numeric_limits<double>::max();
        size_t side = n;
        Vec2 corner;
        for (size_t i = 0; i < n; ++i) {
            const Vec2 a = hull[(i + n - 1) % n], b = hull[i], c = hull[(i + 1) % n], d = hull[(i + 2) % n];
            // the sides before and after b–c, extended, must meet beyond it
            const Vec2 u = b - a, v = c - d;
            const double den = cross(u, v);
            if (std::abs(den) < 1e-12) continue;
            const double t = cross(c - b, v) / den, s = cross(c - b, u) / den;
            if (t < 0 || s < 0) continue;
            const Vec2 x = b + u * t;
            const double added = 0.5 * std::abs(cross(x - b, c - b));
            if (added < best) {
                best = added;
                side = i;
                corner = x;
            }
        }
        if (side == n) return std::nullopt;
        hull[side] = corner;
        hull.erase(hull.begin() + static_cast<std::ptrdiff_t>((side + 1) % n));
    }
    std::array<Line, 4> lines;
    for (size_t i = 0; i < 4; ++i) {
        const Vec2 a = hull[i], b = hull[(i + 1) % 4];
        const double len = norm(b - a);
        if (len < 16) return std::nullopt;
        const Line l{a, normalized(b - a)};
        std::vector<Vec2> near;
        for (const Vec2 p : outline) {
            const double t = dot(p - a, l.d);
            if (t > 0.1 * len && t < 0.9 * len && std::abs(signedDistance(l, p)) < 0.12 * len)
                near.push_back(p);
        }
        const Line best = lineThroughMost(near, l, len);
        std::erase_if(near, [&](Vec2 p) { return std::abs(signedDistance(best, p)) >= 1.5; });
        const auto fit = near.size() >= 8 ? cv::fitLineRobust(near) : std::nullopt;
        lines[i] = fit ? *fit : best;
    }
    std::array<Vec2, 4> c;
    for (size_t i = 0; i < 4; ++i) {
        const auto x = intersect(lines[(i + 3) % 4], lines[i]);
        if (!x) return std::nullopt;
        c[i] = *x;
    }
    return normalizeQuad(c);
}

/// A card seen from in front of the table: convex, no corner sharper than 50° or flatter than 130°, and the
/// two sides of each pair not more than 1 : 1.8.
bool looksLikeACard(const Quad& q) {
    if (!isConvex(q)) return false;
    std::array<double, 4> len{};
    for (size_t i = 0; i < 4; ++i)
        len[i] = norm(q.p[(i + 1) % 4] - q.p[i]);
    for (size_t i = 0; i < 4; ++i) {
        const Vec2 a = q.p[(i + 3) % 4] - q.p[i], b = q.p[(i + 1) % 4] - q.p[i];
        const double angle = std::atan2(std::abs(cross(a, b)), dot(a, b));
        if (angle < 50 * std::numbers::pi / 180 || angle > 130 * std::numbers::pi / 180) return false;
    }
    const auto within = [](double a, double b) { return std::max(a, b) <= 1.8 * std::min(a, b); };
    return within(len[0], len[2]) && within(len[1], len[3]);
}

bool sideOnBorder(const Quad& q, int64_t w, int64_t h) {
    const double nearBy = 0.01 * static_cast<double>(std::min(w, h)) + 1;
    for (size_t i = 0; i < 4; ++i) {
        const Vec2 m = (q.p[i] + q.p[(i + 1) % 4]) * 0.5;
        if (std::min({m.x, m.y, static_cast<double>(w) - m.x, static_cast<double>(h) - m.y}) < nearBy)
            return true;
    }
    return false;
}

/// The card-like outlines of a mask's parts, in the order of the parts.
std::vector<Quad> outlinesOf(const cv::Mask& mask, double toProxy, double minShare) {
    std::vector<Quad> found;
    std::vector<int32_t> labels;
    const int64_t margin = 1;
    for (const auto& c : cv::connectedComponents(mask, labels)) {
        if (static_cast<double>(c.area) < minShare * static_cast<double>(mask.w * mask.h)) continue;
        const bool cut = c.x0 < margin || c.y0 < margin || c.x1 >= mask.w - margin || c.y1 >= mask.h - margin;
        const auto q = quadAround(c.boundaryCorners);
        if (!q || !looksLikeACard(*q)) continue;
        // a corner may lie outside the photo, but the photo's own border is not a side of a card
        if (cut && sideOnBorder(*q, mask.w, mask.h)) continue;
        // rounded corners and a rough edge leave a card about 98 % of its quadrilateral
        const double filled = static_cast<double>(c.area) / area(Shape::fromQuad(*q));
        if (filled < 0.93 || filled > 1.05) continue;
        Quad p = *q;
        for (auto& v : p.p)
            v = v * toProxy;
        found.push_back(p);
    }
    return found;
}

/// Adds the outlines that are not there yet, in their order.
void addNew(const std::vector<Quad>& found, std::vector<Quad>& out) {
    for (const Quad& p : found) {
        const Shape s = Shape::fromQuad(p);
        const bool known = std::any_of(out.begin(), out.end(), [&](const Quad& o) {
            const double ratio = area(s) / area(Shape::fromQuad(o));
            double apart = 0;
            for (size_t i = 0; i < 4; ++i)
                apart = std::max(apart, norm(o.p[i] - p.p[i]));
            return std::abs(ratio - 1.0) < 0.03 && apart < 0.02 * std::sqrt(area(s));
        });
        if (!known) out.push_back(p);
    }
}

void addOutlines(const cv::Mask& mask, double toProxy, double minShare, std::vector<Quad>& out) {
    addNew(outlinesOf(mask, toProxy, minShare), out);
}

/// How much of an outline shows an edge: each side in 12 pieces, averaged along the side, with a step of 2 ΔE
/// or more across it within 1.5 % of the print's size. `support` is the share of the side that shows least;
/// `outline` has the sides moved to those steps. Pieces outside the photo do not count; at least two sides
/// have to be mostly inside.
struct EdgeFit {
    double support = 0;
    Quad outline{};
    bool cutOff = false;  ///< part of it lies outside the photo
    int judged = 0;       ///< sides that are mostly inside
    bool further = false; ///< a side was only found further away than the others are looked for
};
EdgeFit fitToEdges(const LabImage& lab, const Quad& q) {
    constexpr int kPieces = 12, kAlong = 24;
    const double step = std::max(0.5, 0.0015 * std::sqrt(area(Shape::fromQuad(q))));
    EdgeFit out{1.0, q, false, 0};
    const bool runsOut = std::any_of(q.p.begin(), q.p.end(), [&](Vec2 v) {
        return v.x < 0 || v.y < 0 || v.x > static_cast<double>(lab.w) || v.y > static_cast<double>(lab.h);
    });
    std::array<Line, 4> lines;
    for (size_t s = 0; s < 4; ++s) {
        const Vec2 a = q.p[s], b = q.p[(s + 1) % 4];
        const Vec2 n = perp(normalized(b - a));
        std::vector<Vec2> steps;
        int inside = 0;
        const auto search = [&](int reach) {
            steps.clear();
            inside = 0;
            for (int k = 0; k < kPieces; ++k) {
                const auto within = [&](double t) {
                    const Vec2 p = a + (b - a) * t;
                    const double m = (reach + 1) * step;
                    return p.x > m && p.y > m && p.x < static_cast<double>(lab.w) - m &&
                           p.y < static_cast<double>(lab.h) - m;
                };
                if (!within(0.05 + 0.9 * k / kPieces) || !within(0.05 + 0.9 * (k + 1.0) / kPieces)) continue;
                ++inside;
                std::vector<std::array<double, 3>> mean(static_cast<size_t>(2 * reach + 1));
                for (int d = -reach; d <= reach; ++d)
                    for (int i = 0; i < kAlong; ++i) {
                        const double t = 0.05 + 0.9 * (k + (i + 0.5) / kAlong) / kPieces;
                        const Vec2 p = a + (b - a) * t + n * (d * step);
                        float v[3];
                        sampleLab(lab, p, v);
                        for (size_t c = 0; c < 3; ++c)
                            mean[static_cast<size_t>(d + reach)][c] += v[c] / kAlong;
                    }
                double most = 0, where = 0;
                for (size_t d = 0; d + 3 < mean.size(); ++d) {
                    double e = 0;
                    for (size_t c = 0; c < 3; ++c)
                        e += (mean[d + 3][c] - mean[d][c]) * (mean[d + 3][c] - mean[d][c]);
                    if (std::sqrt(e) > most) {
                        most = std::sqrt(e);
                        where = static_cast<double>(d) + 1.5 - reach;
                    }
                }
                if (most >= 2.0)
                    steps.push_back(a + (b - a) * (0.05 + 0.9 * (k + 0.5) / kPieces) + n * (where * step));
            }
        };
        search(10);
        // The margins of real cards differ, the wide one by up to 3 % of the print's size. A whole card is
        // found by its own outline; one that runs out of the photo is only found here, so a side of it that
        // shows too little where its film type puts it is looked for a little further away (#154).
        if (runsOut && 2 * inside >= kPieces && 10 * steps.size() < 7 * static_cast<size_t>(inside)) {
            const std::vector<Vec2> nearSteps = steps;
            const int nearInside = inside;
            search(24);
            if (steps.size() <= nearSteps.size()) {
                steps = nearSteps;
                inside = nearInside;
            } else {
                out.further = true;
            }
        }
        if (2 * inside >= kPieces) {
            ++out.judged;
            out.support = std::min(out.support, static_cast<double>(steps.size()) / inside);
        }
        const auto fit = steps.size() >= 6 ? cv::fitLineRobust(steps) : std::nullopt;
        lines[s] = fit ? *fit : Line{a, normalized(b - a)};
    }
    if (out.judged < 2) return {0.0, q, true, out.judged};
    std::array<Vec2, 4> c;
    for (size_t s = 0; s < 4; ++s) {
        const auto x = intersect(lines[(s + 3) % 4], lines[s]);
        if (!x) return out;
        c[s] = *x;
    }
    if (const Quad moved = normalizeQuad(c); looksLikeACard(moved)) out.outline = moved;
    const double slack = 3 * step;
    for (const Vec2 v : out.outline.p)
        out.cutOff |= v.x < -slack || v.y < -slack || v.x > static_cast<double>(lab.w) + slack ||
                      v.y > static_cast<double>(lab.h) + slack;
    return out;
}

/// How often the values turn by `atLeast` or more: 0 while they only rise or only fall.
int turningPoints(const std::vector<double>& v, double atLeast) {
    int turns = 0, way = 0;
    double high = v.front(), low = v.front();
    for (const double x : v) {
        high = std::max(high, x);
        low = std::min(low, x);
        if (way >= 0 && x <= high - atLeast) {
            turns += way > 0;
            way = -1;
            low = x;
        } else if (way <= 0 && x >= low + atLeast) {
            turns += way < 0;
            way = 1;
            high = x;
        }
    }
    return turns;
}

/// Whether the ring between a picture and the card around it is plain paper: the lightness along the middle
/// of each margin, averaged in pieces, changes evenly (within 3 of a straight line through each half of it,
/// for paper that does not lie flat) and by no more than 25, and by no more than 30 over all four margins. A
/// patterned table goes up and down. Something may lie on one of the margins (a thumb).
bool plainMargins(const LabImage& lab, const Quad& picture, const Quad& card) {
    std::vector<double> all;
    int covered = 0;
    for (size_t s = 0; s < 4; ++s) {
        const Vec2 a = (picture.p[s] + card.p[s]) * 0.5,
                   b = (picture.p[(s + 1) % 4] + card.p[(s + 1) % 4]) * 0.5;
        std::vector<double> light;
        for (int k = 0; k < 24; ++k) {
            double sum = 0;
            int n = 0;
            for (int i = 0; i < 8; ++i) {
                const Vec2 p = a + (b - a) * ((k + (i + 0.5) / 8) / 24);
                if (p.x < 0 || p.y < 0 || p.x >= static_cast<double>(lab.w) ||
                    p.y >= static_cast<double>(lab.h))
                    continue;
                float v[3];
                sampleLab(lab, p, v);
                sum += v[0];
                ++n;
            }
            if (n) light.push_back(sum / n);
        }
        if (light.size() < 6) continue;
        if (cv::quantile(light, 0.9) - cv::quantile(light, 0.1) > 40.0) {
            if (++covered > 1) return false;
            continue;
        }
        std::vector<double> off;
        const size_t half = light.size() / 2;
        for (const auto& [from, to] : {std::pair{size_t{0}, half}, std::pair{half, light.size()}}) {
            const double n = static_cast<double>(to - from), mid = (n - 1) / 2;
            double mean = 0, up = 0, sq = 0;
            for (size_t k = from; k < to; ++k)
                mean += light[k] / n;
            for (size_t k = from; k < to; ++k) {
                const double x = static_cast<double>(k - from) - mid;
                up += x * (light[k] - mean);
                sq += x * x;
            }
            for (size_t k = from; k < to; ++k)
                off.push_back(std::abs(light[k] - mean - up / sq * (static_cast<double>(k - from) - mid)));
        }
        if (cv::quantile(off, 0.8) > 3.0 && turningPoints(light, 6.0) > 1) {
            if (++covered > 1) return false;
            continue;
        }
        all.insert(all.end(), light.begin(), light.end());
    }
    return !all.empty() && cv::quantile(all, 0.95) - cv::quantile(all, 0.05) <= 45.0;
}

/// Whether a card goes on past one of its ends to the photo's border (#144): beyond both corners of that end
/// the margin is still the same paper, with something else beside it, all the way. The end is then a line
/// across the picture, and the photo shows only a part of the card.
bool goesOnToTheBorder(const LabImage& lab, const Quad& picture, const Quad& card) {
    const double w = static_cast<double>(lab.w), h = static_cast<double>(lab.h);
    const double size = std::sqrt(area(Shape::fromQuad(card)));
    const auto colour = [&](Vec2 p) {
        std::array<double, 3> sum{};
        for (const Vec2 d : {Vec2{0, 0}, Vec2{1, 0}, Vec2{-1, 0}, Vec2{0, 1}, Vec2{0, -1}}) {
            float v[3];
            sampleLab(lab, {std::clamp(p.x + d.x, 0.0, w - 1), std::clamp(p.y + d.y, 0.0, h - 1)}, v);
            for (size_t c = 0; c < 3; ++c)
                sum[c] += v[c] / 5.0;
        }
        return sum;
    };
    const auto apart = [](const std::array<double, 3>& a, const std::array<double, 3>& b) {
        return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    };
    // from corner `from` of the card along the side that ends in corner `to`
    const auto paperAfter = [&](size_t from, size_t to) {
        const Vec2 along = (card.p[to] - card.p[from]) * (1.0 / norm(card.p[to] - card.p[from]));
        Vec2 in = picture.p[to] - card.p[to];
        in = in - along * dot(in, along); // across the margin, to the picture
        const double margin = norm(in);
        if (margin < 3 || margin > 0.2 * size) return false;
        const std::array<double, 3> paper = colour(card.p[to] - along * (0.06 * size) + in * 0.5);
        int seen = 0, same = 0;
        for (double d = std::max(2.0, 0.01 * size); d < 0.6 * size; d += std::max(1.0, 0.01 * size)) {
            const Vec2 mid = card.p[to] + along * d + in * 0.5, beside = mid - in;
            if (mid.x < 1 || mid.y < 1 || mid.x > w - 2 || mid.y > h - 2)
                return seen >= 3 && same >= 0.9 * seen;
            const std::array<double, 3> here = colour(mid);
            ++seen;
            same += apart(here, paper) < 8.0 && apart(here, colour(beside)) > 12.0;
        }
        return false; // the border is not near: whatever goes on there is not this card
    };
    for (size_t s = 0; s < 4; ++s) // the end between corners s and s + 1
        if (paperAfter((s + 3) % 4, s) && paperAfter((s + 2) % 4, (s + 1) % 4)) return true;
    return false;
}

/// A card placed around a picture area: its film type is the one whose layout fits.
struct PlacedCard {
    Quad picture{}, outline{};
    const FilmType* type = nullptr;
    int turns = 0; ///< CW quarter turns from upright to how the card lies
    bool cutOff = false;
    int sidesSeen = 0;
    double support = 0;   ///< how much of its sides shows an edge
    bool further = false; ///< EdgeFit::further
};

/// U133 (#167): the margins (left, top, right, bottom, mm) of an Instax Wide whose picture sits 1 mm lower on
/// the card. The type table's place is approximate, and `fitToEdges` looks only 1.4 mm to each side.
constexpr std::array<double, 4> kLowerWideMargins{4.5, 7.5, 4.5, 16.5};

/// White paper on a white table: only the picture stands out. An outline that has the proportions of a film
/// type's picture area gives the card around it, where the photo shows an edge along its sides. Cards that
/// touch or overlap, or whose corner is covered or outside the photo, are found the same way.
std::vector<PlacedCard> cardsAroundPictures(const LabImage& lab, const std::vector<Quad>& pictures) {
    std::vector<PlacedCard> cards;
    const SizeI photo{lab.w, lab.h};
    const auto around = [&](const Quad& picture) {
        PlacedCard card;
        const auto shown = rectifiedAspect(picture, photo);
        const auto unit = squareToQuad(picture);
        if (!shown || !unit) return card;
        double best = 0.7;
        for (const FilmType& t : builtinFilmTypes()) {
            if (t.innerShape != ShapeKind::quad) continue;
            // (turns 4 to 7: with the picture 1 mm lower)
            for (int turn = 0; turn < (t.id == "instax_wide" ? 8 : 4); ++turn) {
                const int turns = turn % 4;
                const bool swap = turns % 2 != 0;
                const double iw = swap ? t.imageHeightMm : t.imageWidthMm,
                             ih = swap ? t.imageWidthMm : t.imageHeightMm;
                if (std::abs(std::log(*shown / (iw / ih))) > std::log(1.15)) continue;
                const double right = t.widthMm - t.imageLeftMm - t.imageWidthMm,
                             bottom = t.heightMm - t.imageTopMm - t.imageHeightMm;
                // the margins left, top, right, bottom of the picture as the card lies
                const std::array<double, 4> m =
                    turn < 4 ? std::array<double, 4>{t.imageLeftMm, t.imageTopMm, right, bottom}
                             : kLowerWideMargins;
                const auto at = [&](int k) { return m[static_cast<size_t>((k + 4 - turns) % 4)]; };
                const Quad mm = rectQuad(-at(0), -at(1), iw + at(2), ih + at(3));
                const auto placed =
                    projectShape(Shape::fromQuad(mm), *unit * Mat3::scale(1.0 / iw, 1.0 / ih));
                if (!placed || !looksLikeACard(placed->quad)) continue;
                const EdgeFit fit = fitToEdges(lab, placed->quad);
                // a layout whose sides are where it puts them goes before one that had to be moved
                const bool better =
                    !card.type || fit.further == card.further ? fit.support > best : card.further;
                if (better && fit.support > 0.7 && plainMargins(lab, picture, fit.outline)) {
                    best = fit.support;
                    card = {picture,    fit.outline, &t,          turns,
                            fit.cutOff, fit.judged,  fit.support, fit.further};
                }
            }
        }
        return card;
    };
    // one picture does not depend on another: several at a time, taken in their order
    inOrderAtOnce(
        pictures.size(), static_cast<size_t>(std::max(1, detectThreads())),
        [&](size_t i) { return around(pictures[i]); },
        [&](size_t, PlacedCard&& card) {
            if (card.type) cards.push_back(card);
            return false;
        });
    return cards;
}

/// Clears the parts of the mask that reach the photo's border.
void keepEnclosed(cv::Mask& m) {
    cv::Mask rest(m.w, m.h);
    for (size_t i = 0; i < m.v.size(); ++i)
        rest.v[i] = m.v[i] ? 0 : 1;
    cv::fillHoles(rest); // everything not connected to the border through `m`
    for (size_t i = 0; i < m.v.size(); ++i)
        if (!rest.v[i]) m.v[i] = 0;
}

/// The photo seen square to `card` (proxy px): the card's rectangle, w × h px, with `border` px around it.
LabImage straightened(const LabImage& lab, const Mat3& rectToPhoto, int64_t w, int64_t h, int64_t border) {
    LabImage out;
    out.w = w + 2 * border;
    out.h = h + 2 * border;
    out.v.resize(static_cast<size_t>(out.w * out.h * 3));
    for (int64_t y = 0; y < out.h; ++y)
        for (int64_t x = 0; x < out.w; ++x) {
            const Vec2 p = rectToPhoto.apply(
                {static_cast<double>(x - border) + 0.5, static_cast<double>(y - border) + 0.5});
            sampleLab(lab, p, &out.v[static_cast<size_t>((y * out.w + x) * 3)]);
        }
    return out;
}

/// Margins measured on real prints (left, top, right, bottom of the upright card, as shares of its side)
/// where they differ from the published picture sizes: a Polaroid 600 can show 75 x 77 mm of picture instead
/// of 79 x 79 (img20260702_0001 and _0003, 8 prints), which by the published sizes alone is nearer to an
/// Instax Square; the cards in phone photos lie between the two (#145). An Instax Square's picture sits lower
/// (DSCF7431, DSCF7435).
struct MeasuredLayout {
    std::string_view type;
    std::array<double, 4> margins;
    bool inPhotos; ///< measured in phone photos, and only believed there
};
constexpr std::array<MeasuredLayout, 3> kMeasuredLayouts{
    {{"polaroid_600", {0.074, 0.069, 0.074, 0.205}, false},
     {"polaroid_600", {0.065, 0.061, 0.065, 0.201}, true},
     {"instax_square", {0.076, 0.096, 0.077, 0.186}, false}}};

/// How far the margins `seen` around a picture (left, top, right, bottom as the card lies, as shares of the
/// card's side) are from those of a film type turned `turns` quarter turns clockwise, on average: from the
/// published or the measured ones, whichever are nearer.
double misplacedPicture(const FilmType& t, int turns, const std::array<double, 4>& seen,
                        bool inPhoto = true) {
    const auto from = [&](const std::array<double, 4>& m) {
        double sum = 0;
        for (int k = 0; k < 4; ++k)
            sum += std::abs(seen[static_cast<size_t>(k)] - m[static_cast<size_t>((k + 4 - turns) % 4)]);
        return sum / 4;
    };
    double off = from({t.imageLeftMm / t.widthMm, t.imageTopMm / t.heightMm,
                       (t.widthMm - t.imageLeftMm - t.imageWidthMm) / t.widthMm,
                       (t.heightMm - t.imageTopMm - t.imageHeightMm) / t.heightMm});
    for (const MeasuredLayout& l : kMeasuredLayouts)
        if (l.type == t.id && (inPhoto || !l.inPhotos)) off = std::min(off, from(l.margins));
    return off;
}
/// How far a picture's sides may be from the published ones: real Polaroid 600 cards show 75 mm of 79 (5 %).
/// What that weighs against the score of the reading (mm).
constexpr double kMisplaced = 400;

/// Film type, orientation and picture area of a print whose outline in the photo is known.
/// `known`: read it as this type only.
bool readTilted(const LabImage& lab, int proxyScale, SizeI photo, const FilmType* known, DetectedItem& it) {
    const Quad& q = it.outer.quad;
    const auto shown = rectifiedAspect(q, photo);
    if (!shown) return false;
    Quad pq = q;
    double longest = 0;
    for (size_t i = 0; i < 4; ++i) {
        pq.p[i] = q.p[i] / static_cast<double>(proxyScale);
        longest = std::max(longest, norm(q.p[(i + 1) % 4] - q.p[i]) / static_cast<double>(proxyScale));
    }
    const auto unit = squareToQuad(pq);
    if (!unit) return false;
    constexpr double kNever = std::numeric_limits<double>::max();
    /// The card straightened as one film type's size, and what is read there.
    struct Reading {
        const FilmType* t = nullptr;
        bool turned = false;
        double off = 0, pxPerMm = 0;
        int64_t w = 0, h = 0, border = 0;
        Mat3 cardToPhoto{};
        cv::RotRect r{};
        CardReading c;
        // of a complete reading (`c.roundTypeId` empty): what it says and how well it fits, lower = better
        const FilmType* found = nullptr;
        int quarterTurns = 0;
        double score = kNever;
        bool projected = false; ///< `inner` holds the picture area in the photo, or nothing if it has none
        std::optional<Shape> inner;
    };
    const auto flatOf = [&](const Reading& x) {
        return straightened(lab, x.cardToPhoto, x.w, x.h, x.border);
    };
    const auto roundCellOf = [](const Reading& x) {
        // 1 mm is as fine as a print this small is seen, and takes a seventh of the time (#142)
        return x.pxPerMm < 2.5 ? 1.0 : 0.5;
    };
    const auto sizeOf = [](const Reading& x, const FilmType* f) {
        return f && f->widthMm == x.t->widthMm && f->heightMm == x.t->heightMm;
    };
    // The picture not found, only placed: what a reading scores then, and also with a round picture area
    // found by readCardRound, so before that search has run.
    const auto placedScore = [](const Reading& x) {
        return x.c.typeScore + 10.0 * x.off + kMisplaced * 0.02;
    };
    /// What a complete reading says. False: it is the reading of a neighbouring card size.
    const auto judge = [&](Reading& x) {
        const CardReading& c = x.c;
        x.found = findFilmType(c.filmTypeId);
        x.quarterTurns = c.quarterTurns;
        // a neighbouring card size is read with its own proportions in its own turn
        if (!sizeOf(x, x.found)) return false;
        const bool placed = std::any_of(c.reasons.begin(), c.reasons.end(), [](const std::string& s) {
            return s == "inner_prior_fallback" || s == "inner_circle_prior";
        });
        x.score = placedScore(x);
        if (!placed && c.inner.kind == ShapeKind::quad) {
            // Where the picture sits in the card tells card sizes of nearly the same shape apart (Instax
            // Square and Polaroid 600), and unlike the shape it does not depend on the focal length. A
            // picture found while reading the card as one size may fit the other better.
            const double b0 = static_cast<double>(x.border);
            const Quad& i = c.inner.quad;
            const std::array<double, 4> seen{(0.5 * (i.p[0].x + i.p[3].x) - b0) / x.r.w,
                                             (0.5 * (i.p[0].y + i.p[1].y) - b0) / x.r.h,
                                             1 - (0.5 * (i.p[1].x + i.p[2].x) - b0) / x.r.w,
                                             1 - (0.5 * (i.p[2].y + i.p[3].y) - b0) / x.r.h};
            x.score = kNever;
            for (const FilmType& u : builtinFilmTypes()) {
                if ((known && &u != known) || u.innerShape != ShapeKind::quad) continue;
                for (int turns = x.turned ? 1 : 0; turns < 4; turns += 2) {
                    const double shape = x.turned ? u.heightMm / u.widthMm : u.widthMm / u.heightMm;
                    const double away = std::abs(std::log(*shown / shape));
                    if (away > std::log(1.2)) continue;
                    const double fits =
                        c.typeScore + 10.0 * away + kMisplaced * misplacedPicture(u, turns, seen);
                    if (fits < x.score) {
                        x.score = fits;
                        x.found = &u;
                        x.quarterTurns = turns;
                    }
                }
            }
        }
        return true;
    };
    const auto innerOf = [&](Reading& x) -> const std::optional<Shape>& {
        if (!x.projected) {
            const double b = static_cast<double>(x.border), s = static_cast<double>(proxyScale);
            x.inner = projectShape(x.c.inner, Mat3::scale(s, s) * x.cardToPhoto * Mat3::translate(-b, -b));
            x.projected = true;
        }
        return x.inner;
    };
    // A straightened card is as large as the card in the photo, and every thread that reads cards has one:
    // it counts in the memory budget while it is there (U090).
    const auto held = [](const LabImage& flat) {
        return accountBytes(MemCategory::other, flat.v.size() * sizeof(float));
    };
    const auto complete = [&](Reading& x) {
        const LabImage flat = flatOf(x);
        const auto counted = held(flat);
        readCardRound(flat, x.r, 1.0 / x.pxPerMm, roundCellOf(x), x.c);
    };

    std::vector<Reading> readings;
    // Film types of one card size (Polaroid 600 and Polaroid Round) are read from the same straightened
    // card with the same result: once is enough, the second reading could never score better.
    std::vector<std::pair<double, double>> sizesRead;
    for (const FilmType& t : builtinFilmTypes()) {
        if (known && &t != known) continue;
        const std::pair<double, double> size{t.widthMm, t.heightMm};
        if (std::find(sizesRead.begin(), sizesRead.end(), size) != sizesRead.end()) continue;
        sizesRead.push_back(size);
        for (const bool turned : {false, true}) {
            const double wmm = turned ? t.heightMm : t.widthMm, hmm = turned ? t.widthMm : t.heightMm;
            // The proportions depend on the focal length, which a photo taken square to one side of the
            // print does not show: a card within 20 % is tried, and the further off the worse.
            const double off = std::abs(std::log(*shown / (wmm / hmm)));
            if (off > std::log(1.2)) continue;
            Reading x;
            x.t = &t;
            x.turned = turned;
            x.off = off;
            x.pxPerMm = longest / std::max(wmm, hmm);
            x.w = static_cast<int64_t>(std::lround(wmm * x.pxPerMm));
            x.h = static_cast<int64_t>(std::lround(hmm * x.pxPerMm));
            x.border = static_cast<int64_t>(std::lround(4 * x.pxPerMm)) + 2;
            x.cardToPhoto =
                *unit * Mat3::scale(1.0 / static_cast<double>(x.w), 1.0 / static_cast<double>(x.h));
            x.r.w = static_cast<double>(x.w);
            x.r.h = static_cast<double>(x.h);
            x.r.c = {static_cast<double>(x.border) + x.r.w / 2, static_cast<double>(x.border) + x.r.h / 2};
            {
                const LabImage flat = flatOf(x);
                const auto counted = held(flat);
                // the reading as it was before U088, search and all, stays as the reference of the tests
                x.c = roundSearchWhenNeeded()
                          ? readCardStart(flat, x.r, 1.0 / x.pxPerMm)
                          : readCard(flat, x.r, 1.0 / x.pxPerMm, x.pxPerMm < 2.5 ? 1.0 : 0.5);
            }
            readings.push_back(std::move(x));
        }
    }

    // U088. The reading that is taken below is the first of those with the lowest score that are of their
    // card's size and whose picture area can be shown in the photo. The search for a round picture area
    // (readCardRound) cannot change a reading's score, so the readings are gone through from the lowest score
    // up to the first that will be taken, and only those on the way get the search: 79 of 251 on a photo of
    // 50 small prints (PERFORMANCE-BUDGET.md §3.23).
    if (roundSearchWhenNeeded()) {
        std::vector<size_t> inOrder;
        bool plain = true; // every score is a number: the lowest one is taken
        for (size_t i = 0; i < readings.size(); ++i) {
            Reading& x = readings[i];
            const bool open = !x.c.roundTypeId.empty();
            if (!open && !judge(x)) continue;
            if (open) x.score = placedScore(x);
            if (std::isnan(x.score)) plain = false;
            if (x.score < kNever) inOrder.push_back(i);
        }
        if (plain) {
            std::stable_sort(inOrder.begin(), inOrder.end(),
                             [&](size_t a, size_t b) { return readings[a].score < readings[b].score; });
            for (const size_t i : inOrder) {
                Reading& x = readings[i];
                if (!x.c.roundTypeId.empty()) {
                    complete(x);
                    if (!judge(x)) continue;
                }
                if (innerOf(x)) break;
            }
        } else {
            for (Reading& x : readings)
                if (!x.c.roundTypeId.empty()) complete(x);
        }
    }

    double best = kNever;
    for (Reading& x : readings) {
        if (!x.c.roundTypeId.empty()) continue; // could not be taken: see above
        if (!judge(x)) continue;
        if (x.score >= best) continue;
        const std::optional<Shape>& inner = innerOf(x);
        if (!inner) continue;
        best = x.score;
        it.filmTypeId = x.found->id;
        it.upright = (4 - x.quarterTurns) % 4;
        it.inner = *inner;
        it.innerConfidence = x.c.innerConfidence;
        it.cornerRadiusPx = x.found->cornerRadiusMm * x.pxPerMm * static_cast<double>(proxyScale);
        it.reasons = x.c.reasons;
    }
    return best < kNever;
}

double longestSide(const DetectedItem& it) {
    double longest = 0;
    for (size_t i = 0; i < 4; ++i)
        longest = std::max(longest, norm(it.outer.quad.p[(i + 1) % 4] - it.outer.quad.p[i]));
    return longest;
}
/// The resolution at which a print would be 107 mm long: only for how far around a side refinement looks.
double nominalDpi(const DetectedItem& it) {
    return longestSide(it) * 25.4 / 107.0;
}

} // namespace

Status refineBySize(ImageSource& src, std::vector<DetectedItem>& items, int proxyScale, double safetyPx,
                    std::vector<RefineStats>& stats, const CancelToken& cancel) {
    std::vector<size_t> order(items.size());
    std::iota(order.begin(), order.end(), size_t{0});
    std::vector<double> dpi;
    for (const DetectedItem& it : items)
        dpi.push_back(nominalDpi(it));
    std::sort(order.begin(), order.end(),
              [&](size_t a, size_t b) { return dpi[a] != dpi[b] ? dpi[a] > dpi[b] : a < b; });
    const bool onePass = !holdsWholePicture(src);
    std::vector<double> dpiOf(items.size());
    stats.assign(items.size(), RefineStats{});
    for (size_t from = 0; from < order.size();) {
        size_t to = from;
        std::vector<DetectedItem> group;
        while (to < order.size() && dpi[order[to]] * 1.3 >= dpi[order[from]]) {
            dpiOf[order[to]] = dpi[order[from]];
            if (!onePass) group.push_back(items[order[to]]);
            ++to;
        }
        if (!onePass) {
            std::vector<RefineStats> st;
            FK_TRY(refineItems(src, group, dpi[order[from]], proxyScale, safetyPx, st, cancel, {}, nullptr,
                               false, 3.0, true));
            for (size_t k = from; k < to; ++k) {
                items[order[k]] = std::move(group[k - from]);
                stats[order[k]] = st[k - from];
            }
        }
        from = to;
    }
    if (onePass)
        FK_TRY(refineItems(src, items, dpiOf, proxyScale, safetyPx, stats, cancel, {}, nullptr, false, 3.0,
                           true));
    return {};
}

std::vector<Quad> cardOutlines(const LabImage& lab, const cv::ImageF& dist, double thr,
                               const cv::Mask& foreground, std::vector<Quad>& pictures) {
    std::vector<Quad> out;
    addOutlines(foreground, 1.0, kMinShare, out);
    // The foreground keeps weak pixels, which on a photo with a light falloff join the print to the border;
    // and a paper frame may differ from the table in lightness alone. So: the distance from the table and
    // the lightness, averaged to about 1200 px, cut at a few levels.
    const int64_t f = std::max<int64_t>(1, (std::max(lab.w, lab.h) + 1199) / 1200);
    const int64_t w = lab.w / f, h = lab.h / f;
    if (w < 64 || h < 64) return out;
    std::vector<float> light(static_cast<size_t>(w * h)), away(static_cast<size_t>(w * h)),
        white(static_cast<size_t>(w * h));
    for (int64_t y = 0; y < h; ++y)
        for (int64_t x = 0; x < w; ++x) {
            double sum = 0, far = 0, colour = 0;
            for (int64_t j = 0; j < f; ++j)
                for (int64_t i = 0; i < f; ++i) {
                    const float* v = lab.at(x * f + i, y * f + j);
                    sum += v[0];
                    colour += std::hypot(v[1], v[2]);
                    far += std::min(dist.at(x * f + i, y * f + j), 100.0f);
                }
            const double n = static_cast<double>(f * f);
            light[static_cast<size_t>(y * w + x)] = static_cast<float>(sum / n);
            white[static_cast<size_t>(y * w + x)] =
                static_cast<float>(std::clamp((sum - 1.5 * colour) / n, 0.0, 100.0));
            away[static_cast<size_t>(y * w + x)] = static_cast<float>(far / n);
        }
    const int64_t side = std::min(w, h);
    struct Cut {
        const std::vector<float>* values;
        double level;
        bool above;
    };
    struct CutFound {
        std::vector<Quad> pictures, apart, cards;
    };
    std::vector<Cut> cuts;
    const auto cutAt = [&](const Cut& c) {
        const std::vector<float>& v = *c.values;
        const double level = c.level;
        const bool above = c.above;
        CutFound found;
        cv::Mask m(w, h);
        for (size_t i = 0; i < v.size(); ++i)
            m.v[i] = (v[i] > level) == above ? 1 : 0;
        // what the paper encloses: the pictures, which stay apart where the cards touch or overlap
        cv::Mask holes(w, h);
        for (size_t i = 0; i < v.size(); ++i)
            holes.v[i] = m.v[i] ? 0 : 1;
        keepEnclosed(holes);
        cv::fillHoles(holes);
        cv::openMask(holes, static_cast<int>(std::max<int64_t>(1, side / 200)));
        found.pictures = outlinesOf(holes, static_cast<double>(f), kMinPictureShare);
        // holes first: a thin frame would not survive the opening that cuts bridges to other things
        cv::fillHoles(m);
        cv::openMask(m, static_cast<int>(std::max<int64_t>(2, side / 60)));
        found.apart =
            outlinesOf(m, static_cast<double>(f), kMinShare); // cards a narrow gap apart, before it closes
        cv::closeMask(m, static_cast<int>(std::max<int64_t>(2, side / 80)));
        cv::fillHoles(m);
        found.cards = outlinesOf(m, static_cast<double>(f), kMinShare);
        return found;
    };
    const auto cut = [&](const std::vector<float>& v, double level, bool above) {
        cuts.push_back({&v, level, above});
    };
    for (const double k : {0.5, 1.0, 2.0})
        cut(away, k * thr, true);
    // light, dark and white (light without colour: paper on wood), each at the split of the whole photo and
    // at the splits of its two halves
    for (const auto* v : {&light, &white}) {
        const double first = cv::otsuThreshold(*v, 100.0);
        std::vector<float> upper, lower;
        for (const float x : *v)
            (x > first ? upper : lower).push_back(x);
        cut(*v, first, true);
        if (v == &light) cut(*v, first, false);
        if (upper.size() > v->size() / 20) cut(*v, cv::otsuThreshold(upper, 100.0), true);
        if (v == &light && lower.size() > v->size() / 20) cut(*v, cv::otsuThreshold(lower, 100.0), false);
    }
    // the cuts do not depend on each other: several at a time, taken in their order
    const auto atOnce = static_cast<size_t>(std::max(1, detectThreads()));
    inOrderAtOnce(
        cuts.size(), atOnce, [&](size_t i) { return cutAt(cuts[i]); },
        [&](size_t, CutFound&& found) {
            addNew(found.pictures, pictures);
            addNew(found.apart, out);
            addNew(found.cards, out);
            return false;
        });
    // A picture whose bright side is as light as its paper: the edge around it still encloses it. So: the
    // even areas of the photo, and what each of them runs around.
    std::vector<float> edge(light.size(), 100.0f);
    for (int64_t y = 1; y + 1 < h; ++y)
        for (int64_t x = 1; x + 1 < w; ++x) {
            const auto i = static_cast<size_t>(y * w + x), row = static_cast<size_t>(w);
            edge[i] =
                std::max(std::abs(light[i + 1] - light[i - 1]), std::abs(light[i + row] - light[i - row]));
        }
    for (const float level : {3.0f, 6.0f}) {
        cv::Mask even(w, h);
        for (size_t i = 0; i < edge.size(); ++i)
            even.v[i] = edge[i] < level ? 1 : 0;
        std::vector<int32_t> labels;
        const auto parts = cv::connectedComponents(even, labels);
        std::vector<size_t> large;
        for (size_t k = 0; k < parts.size(); ++k)
            if (static_cast<double>(parts[k].area) >= kMinPictureShare * static_cast<double>(w * h))
                large.push_back(k);
        inOrderAtOnce(
            large.size(), atOnce,
            [&](size_t n) {
                cv::Mask holes(w, h);
                for (size_t i = 0; i < labels.size(); ++i)
                    holes.v[i] = labels[i] == parts[large[n]].label ? 0 : 1;
                keepEnclosed(holes);
                cv::openMask(holes, static_cast<int>(std::max<int64_t>(1, side / 200)));
                return outlinesOf(holes, static_cast<double>(f), kMinPictureShare);
            },
            [&](size_t, std::vector<Quad>&& found) {
                addNew(found, pictures);
                return false;
            });
    }
    return out;
}

bool onePictureCoversMost(const LabImage& lab) {
    const int64_t f = std::max<int64_t>(1, (std::max(lab.w, lab.h) + 399) / 400);
    const int64_t w = lab.w / f, h = lab.h / f;
    if (w < 64 || h < 64) return false;
    std::vector<float> light;
    light.reserve(static_cast<size_t>(w * h));
    for (int64_t y = 0; y < h; ++y)
        for (int64_t x = 0; x < w; ++x) {
            double sum = 0;
            for (int64_t j = 0; j < f; ++j)
                for (int64_t i = 0; i < f; ++i)
                    sum += lab.at(x * f + i, y * f + j)[0];
            light.push_back(static_cast<float>(sum / static_cast<double>(f * f)));
        }
    // the split of the whole photo, of its lighter part, and of that one's: a light picture needs the last
    std::vector<double> levels;
    for (std::vector<float> lighter = light; levels.size() < 3 && lighter.size() > light.size() / 20;) {
        levels.push_back(cv::otsuThreshold(lighter, 100.0));
        std::erase_if(lighter, [&](float x) { return x <= levels.back(); });
    }
    return std::any_of(levels.begin(), levels.end(), [&](double level) {
        cv::Mask holes(w, h);
        for (size_t i = 0; i < light.size(); ++i)
            holes.v[i] = light[i] > level ? 0 : 1;
        keepEnclosed(holes);
        cv::fillHoles(holes);
        cv::openMask(holes, 2);
        return !outlinesOf(holes, 1.0, 0.45).empty();
    });
}

bool holdsSeveralPrints(const DetectedItem& it, const std::vector<DetectedItem>& others, double sure) {
    const double whole = area(it.outer);
    std::vector<const DetectedItem*> in;
    double sum = 0;
    for (const DetectedItem& o : others) {
        const double a = area(o.outer);
        if (&o == &it || o.filmTypeId.empty() || o.confidence < sure || a > 0.55 * whole ||
            a < 0.03 * whole || !contains(it.outer, centroid(o.outer)))
            continue;
        if (std::any_of(in.begin(), in.end(), [&](const DetectedItem* k) {
                return contains(k->outer, centroid(o.outer)) || contains(o.outer, centroid(k->outer));
            }))
            continue; // another reading of the same print
        in.push_back(&o);
        sum += a;
    }
    return in.size() >= 2 && sum > 0.3 * whole;
}

namespace {
/// How far a print is from the layout of one film type, and by how many quarter turns it lies.
struct LayoutFit {
    const FilmType* type = nullptr;
    double off = std::numeric_limits<double>::max();
    int quarterTurns = 0;
};
/// One entry for each film type with a rectangular picture; none when the print cannot be measured.
std::vector<LayoutFit> layoutFits(const DetectedItem& it, SizeI photo, bool inPhoto = true) {
    std::vector<LayoutFit> fits;
    if (it.outer.kind != ShapeKind::quad || it.inner.kind != ShapeKind::quad) return fits;
    const Quad &q = it.outer.quad, &picture = it.inner.quad;
    const auto shown = rectifiedAspect(q, photo);
    const auto unit = squareToQuad(q);
    const auto back = unit ? unit->inverse() : std::nullopt;
    if (!shown || !back) return fits;
    std::array<Vec2, 4> p;
    for (size_t k = 0; k < 4; ++k)
        p[k] = back->apply(picture.p[k]);
    const std::array<double, 4> seen{0.5 * (p[0].x + p[3].x), 0.5 * (p[0].y + p[1].y),
                                     1 - 0.5 * (p[1].x + p[2].x), 1 - 0.5 * (p[2].y + p[3].y)};
    for (const FilmType& t : builtinFilmTypes()) {
        if (t.innerShape != ShapeKind::quad) continue;
        LayoutFit fit{&t};
        for (int turns = 0; turns < 4; ++turns) {
            const double shape = turns % 2 != 0 ? t.heightMm / t.widthMm : t.widthMm / t.heightMm;
            const double off = std::abs(std::log(*shown / shape));
            const double f = 10.0 * off + kMisplaced * misplacedPicture(t, turns, seen, inPhoto);
            if (off <= std::log(1.2) && f < fit.off) {
                fit.off = f;
                fit.quarterTurns = turns;
            }
        }
        fits.push_back(fit);
    }
    return fits;
}
void doubtType(DetectedItem& it) {
    if (it.confidence <= 0.7) return;
    it.confidence = 0.7;
    if (std::find(it.reasons.begin(), it.reasons.end(), "film_type_uncertain") == it.reasons.end())
        it.reasons.emplace_back("film_type_uncertain");
}
} // namespace

std::vector<LayoutOff> layoutOffs(const DetectedItem& it, SizeI photo, bool inPhoto) {
    std::vector<LayoutOff> offs;
    for (const LayoutFit& fit : layoutFits(it, photo, inPhoto))
        if (fit.off < std::numeric_limits<double>::max())
            offs.push_back({fit.type, fit.off, fit.quarterTurns});
    return offs;
}

MarginFit marginFit(const DetectedItem& it, const FilmType& t) {
    MarginFit best;
    if (t.innerShape != ShapeKind::quad || it.outer.kind != ShapeKind::quad ||
        it.inner.kind != ShapeKind::quad)
        return best;
    const auto unit = squareToQuad(it.outer.quad);
    const auto back = unit ? unit->inverse() : std::nullopt;
    if (!back) return best;
    std::array<Vec2, 4> p;
    for (size_t k = 0; k < 4; ++k)
        p[k] = back->apply(it.inner.quad.p[k]);
    const auto& o = it.outer.quad.p;
    const double w = 0.5 * (norm(o[1] - o[0]) + norm(o[2] - o[3])),
                 h = 0.5 * (norm(o[2] - o[1]) + norm(o[3] - o[0]));
    const std::array<double, 4> seen{0.5 * (p[0].x + p[3].x) * w, 0.5 * (p[0].y + p[1].y) * h,
                                     (1 - 0.5 * (p[1].x + p[2].x)) * w, (1 - 0.5 * (p[2].y + p[3].y)) * h};
    const double pictureW = w - seen[0] - seen[2], pictureH = h - seen[1] - seen[3];
    if (pictureW <= 0 || pictureH <= 0) return best;
    const std::array<double, 4> its{t.imageLeftMm, t.imageTopMm, t.widthMm - t.imageLeftMm - t.imageWidthMm,
                                    t.heightMm - t.imageTopMm - t.imageHeightMm};
    const double pxPerMm = std::sqrt(pictureW * pictureH / (t.imageWidthMm * t.imageHeightMm));
    for (size_t turns = 0; turns < 4; ++turns) {
        const double asTheType =
            turns % 2 != 0 ? t.imageHeightMm / t.imageWidthMm : t.imageWidthMm / t.imageHeightMm;
        if (std::abs(pictureW / pictureH / asTheType - 1.0) > 0.035) continue;
        double wider = -1e9, narrower = -1e9;
        std::array<double, 4> off{};
        for (size_t k = 0; k < 4; ++k) {
            const double more = seen[k] / pxPerMm - its[(k + 4 - turns) % 4];
            wider = std::max(wider, more);
            narrower = std::max(narrower, -more);
            off[k] = more;
        }
        if (best.pxPerMm > 0 && wider + narrower >= best.widerMm + best.narrowerMm) continue;
        best = {wider, narrower, pxPerMm, off, turns};
    }
    return best;
}

double pictureShapeOff(const DetectedItem& it) {
    const FilmType* t = findFilmType(it.filmTypeId);
    if (!t || t->innerShape != ShapeKind::quad || it.outer.kind != ShapeKind::quad ||
        it.inner.kind != ShapeKind::quad)
        return -1;
    const auto& q = it.inner.quad.p;
    const double w = 0.5 * (norm(q[1] - q[0]) + norm(q[2] - q[3])),
                 h = 0.5 * (norm(q[2] - q[1]) + norm(q[3] - q[0]));
    if (w <= 0 || h <= 0) return -1;
    const double shape = std::log(t->imageWidthMm / t->imageHeightMm), shown = std::log(w / h);
    return std::min(std::abs(shown - shape), std::abs(shown + shape));
}

namespace {
/// How many of a print's margins are the type's (0.6 mm).
int asTheType(const MarginFit& f) {
    return static_cast<int>(
        std::count_if(f.moreMm.begin(), f.moreMm.end(), [](double m) { return std::abs(m) <= 0.6; }));
}
/// Three margins are the type's, the fourth is narrower. Real Polaroid 600 cards have up to 1 mm more beside
/// the picture than the type (a picture of 77 mm): that much counts when the two sides beside the cropped one
/// are alike, as they are on a card and seldom on one cropped all round. Their picture is also 81 mm high,
/// not 79, which leaves the margin opposite the cropped one up to 1.6 mm less (U119).
bool oneSideCropped(const MarginFit& f) {
    if (asTheType(f) == 3 && f.widerMm <= 0.6) return true;
    const auto least =
        static_cast<size_t>(std::min_element(f.moreMm.begin(), f.moreMm.end()) - f.moreMm.begin());
    const double a = f.moreMm[(least + 1) % 4], b = f.moreMm[(least + 3) % 4],
                 opposite = f.moreMm[(least + 2) % 4];
    if (f.moreMm[least] >= -0.6 || opposite < -1.6 || opposite > 1.0) return false;
    if (std::abs(a) <= 0.6 && std::abs(b) <= 0.6) return true;
    return std::min(a, b) >= -0.6 && std::max(a, b) <= 1.0 && std::abs(a - b) <= 0.4;
}
} // namespace

// 40 real Polaroid 600 (scans and photos): 0.968 to 0.980; three real Instax Squares: 0.993 to 1.002.
std::optional<double> typeByPictureShape(DetectedItem& it) {
    const FilmType* polaroid = findFilmType("polaroid_600");
    if (!polaroid || (it.filmTypeId != "instax_square" && it.filmTypeId != "polaroid_600"))
        return std::nullopt;
    const MarginFit fit = marginFit(it, *polaroid);
    if (fit.pxPerMm <= 0 || fit.widerMm > 1.6) return std::nullopt;
    const auto& q = it.inner.quad.p;
    const double w = 0.5 * (norm(q[1] - q[0]) + norm(q[2] - q[3])),
                 h = 0.5 * (norm(q[2] - q[1]) + norm(q[3] - q[0]));
    const double across = fit.turns % 2 != 0 ? h / w : w / h; // its width / its height, the card upright
    if (across < 0.963 || across > 0.984) return std::nullopt;
    if (it.filmTypeId == polaroid->id) return 0.0;
    it.filmTypeId = polaroid->id;
    it.upright = static_cast<int>((4 - fit.turns) % 4);
    // from the picture's true size: the outline is cropped
    return 25.4 * std::sqrt(w * h / (76.8 * 78.94));
}

std::optional<double> typeByASquarePicture(DetectedItem& it) {
    const FilmType* polaroid = findFilmType("polaroid_600");
    const FilmType* square = findFilmType("instax_square");
    if (!polaroid || !square || it.filmTypeId != polaroid->id) return std::nullopt;
    const MarginFit asPolaroid = marginFit(it, *polaroid), asSquare = marginFit(it, *square);
    if (asPolaroid.pxPerMm <= 0 || asSquare.pxPerMm <= 0 || asSquare.widerMm > 1.2) return std::nullopt;
    const auto& q = it.inner.quad.p;
    const double w = norm(q[1] - q[0]) + norm(q[2] - q[3]), h = norm(q[2] - q[1]) + norm(q[3] - q[0]);
    if (std::abs(std::log(w / h)) > 0.01) return std::nullopt;
    if (asPolaroid.widerMm <= 1.0 && asPolaroid.narrowerMm <= 1.0) return std::nullopt; // a whole one
    doubtType(it);
    // the type as which about the same is cropped off every side
    if (asPolaroid.widerMm + asPolaroid.narrowerMm < asSquare.widerMm + asSquare.narrowerMm)
        return std::nullopt;
    it.filmTypeId = square->id;
    it.upright = static_cast<int>((4 - asSquare.turns) % 4);
    return asSquare.pxPerMm * 25.4;
}

void doubtASquareWithoutASquarePicture(DetectedItem& it) {
    if (it.filmTypeId == "instax_square" && pictureShapeOff(it) > 0.02) doubtType(it);
}

void doubtAPictureOfAnotherShape(DetectedItem& it) {
    const auto says = [&](const char* x) {
        return std::find(it.reasons.begin(), it.reasons.end(), x) != it.reasons.end();
    };
    const double off = pictureShapeOff(it);
    if (it.confidence <= 0.7 || off < 0 || !says("print_fills_scan")) return;
    const auto& q = it.inner.quad.p;
    // U133: opposite sides of unlike length: one side lies on something in the picture. (Two pixels are 2 %
    // on a small copy.)
    const auto unlike = [](double a, double b) {
        return std::abs(a - b) > std::max(10.0, 0.02 * std::max(a, b));
    };
    if (unlike(norm(q[1] - q[0]), norm(q[2] - q[3])) || unlike(norm(q[2] - q[1]), norm(q[3] - q[0]))) {
        // (doubted below, whatever its proportions)
    } else if (it.filmTypeId == "polaroid_600") {
        double across = (norm(q[1] - q[0]) + norm(q[2] - q[3])) /
                        (norm(q[2] - q[1]) + norm(q[3] - q[0])); // width / height
        if (it.upright % 2 != 0) across = 1 / across;
        if (across > 0.945 && across < 1.012) return;
    } else if (off < 0.04) {
        return;
    }
    it.confidence = 0.7;
    if (!says("inner_asymmetric")) it.reasons.emplace_back("inner_asymmetric");
}

std::optional<double> typeByMargins(DetectedItem& it, SizeI photo) {
    const FilmType* own = findFilmType(it.filmTypeId);
    if (!own) return std::nullopt;
    const MarginFit mine = marginFit(it, *own);
    // Real Polaroid 600 cards, whole, have margins up to 0.7 mm wider than the type's.
    if (mine.pxPerMm <= 0) return std::nullopt;
    // U117: three margins as another type has them and the fourth narrower: that type with one side cropped.
    // As its own type nearly every side would be cropped.
    if (mine.widerMm < 1.0) {
        if (asTheType(mine) > 1) return std::nullopt;
        for (const LayoutOff& o : layoutOffs(it, photo, false)) {
            if (o.type->id == own->id) continue;
            const MarginFit fit = marginFit(it, *o.type);
            if (fit.pxPerMm <= 0 || !oneSideCropped(fit)) continue;
            DetectedItem byLayout = it; // sure of it where the whole layout says the same
            typeByLayout(byLayout, photo, 5.0, false);
            it.filmTypeId = o.type->id;
            it.upright = (4 - o.quarterTurns) % 4;
            if (byLayout.filmTypeId == it.filmTypeId && fit.narrowerMm <= (fit.widerMm <= 0.6 ? 4.0 : 2.0))
                it = std::move(byLayout);
            else
                doubtType(it);
            return fit.pxPerMm * 25.4;
        }
        return std::nullopt;
    }
    for (const LayoutOff& o : layoutOffs(it, photo, false)) {
        if (o.type->id == own->id) continue;
        const MarginFit fit = marginFit(it, *o.type);
        if (fit.pxPerMm <= 0 || fit.widerMm > 0.5) continue;
        it.filmTypeId = o.type->id;
        it.upright = (4 - o.quarterTurns) % 4;
        if (mine.widerMm < 1.5) doubtType(it);
        return fit.pxPerMm * 25.4;
    }
    return std::nullopt;
}

void typeByLayout(DetectedItem& it, SizeI photo, double within, bool inPhoto) {
    constexpr double clearly = 1.0;
    const FilmType* type = nullptr;
    int quarterTurns = 0;
    double best = std::numeric_limits<double>::max(), next = best;
    for (const LayoutFit& fit : layoutFits(it, photo, inPhoto)) {
        if (fit.off < best) {
            next = best;
            best = fit.off;
            type = fit.type;
            quarterTurns = fit.quarterTurns;
        } else {
            next = std::min(next, fit.off);
        }
    }
    if (!type) return;
    if (next < best + 0.5) doubtType(it);
    if (type->id == it.filmTypeId || best > within) return;
    if (next < best + (best > 2.0 ? 3.0 : clearly)) {
        doubtType(it); // another type fits better, though not clearly
        return;
    }
    it.filmTypeId = type->id;
    it.upright = (4 - quarterTurns) % 4;
}

void oneTypeForOneSize(std::vector<DetectedItem>& items, SizeI photo) {
    constexpr double kFarthestOff = 10.0;
    const std::vector<DetectedItem> before = items;
    for (size_t i = 0; i < items.size(); ++i) {
        std::vector<LayoutFit> sum;
        std::vector<LayoutFit> own;
        bool mixed = false;
        for (size_t k = 0; k < before.size(); ++k) {
            const double sides = std::sqrt(area(before[k].outer) / std::max(1.0, area(before[i].outer)));
            // (seen at a steep angle, equal cards look less equal: enough for an unsure print to follow sure
            // ones)
            const bool follows = before[i].confidence < 0.6 && before[k].confidence >= 0.8;
            if (std::abs(sides - 1.0) > (follows ? 0.15 : 0.08)) continue;
            auto fits = layoutFits(before[k], photo);
            if (fits.empty()) continue;
            // U128 (#145): an outline with a wrong side has the shape of no card, or of another type's only.
            // It speaks against the type of all others, but must not rule that type out.
            for (LayoutFit& f : fits)
                f.off = std::min(f.off, kFarthestOff);
            mixed = mixed || before[k].filmTypeId != before[i].filmTypeId;
            if (k == i) own = fits;
            if (sum.empty()) {
                sum = fits;
                continue;
            }
            for (size_t t = 0; t < sum.size(); ++t)
                sum[t].off += fits[t].off;
        }
        if (!mixed || own.empty()) continue;
        const auto least = std::min_element(
            sum.begin(), sum.end(), [](const LayoutFit& a, const LayoutFit& b) { return a.off < b.off; });
        const LayoutFit& mine = own[static_cast<size_t>(least - sum.begin())];
        if (mine.off > 5.0 || mine.type->id == before[i].filmTypeId) continue;
        items[i].filmTypeId = mine.type->id;
        items[i].upright = (4 - mine.quarterTurns) % 4;
        doubtType(items[i]);
    }
}

bool pictureOfItsTypesSize(const DetectedItem& it, double off) {
    const FilmType* t = findFilmType(it.filmTypeId);
    if (!t || t->innerShape != ShapeKind::quad || it.outer.kind != ShapeKind::quad ||
        it.inner.kind != ShapeKind::quad)
        return true;
    const auto unit = squareToQuad(it.outer.quad);
    const auto back = unit ? unit->inverse() : std::nullopt;
    if (!back) return true;
    std::array<Vec2, 4> p;
    for (size_t k = 0; k < 4; ++k)
        p[k] = back->apply(it.inner.quad.p[k]);
    double w = 0.5 * (norm(p[1] - p[0]) + norm(p[2] - p[3])),
           h = 0.5 * (norm(p[2] - p[1]) + norm(p[3] - p[0]));
    if (it.upright % 2 != 0) std::swap(w, h);
    return std::abs(w * t->widthMm / t->imageWidthMm - 1.0) < off &&
           std::abs(h * t->heightMm / t->imageHeightMm - 1.0) < off;
}

bool pictureIsARectangle(const DetectedItem& it, double off) {
    if (it.inner.kind != ShapeKind::quad) return true;
    const auto& p = it.inner.quad.p;
    const auto differ = [](double a, double b) { return std::abs(a - b) / std::max(1.0, std::min(a, b)); };
    return differ(norm(p[1] - p[0]), norm(p[2] - p[3])) < off &&
           differ(norm(p[3] - p[0]), norm(p[2] - p[1])) < off;
}

void typeOfACutCard(DetectedItem& it, double dpi) {
    if (std::find(it.reasons.begin(), it.reasons.end(), "frame_cut_off") == it.reasons.end() || dpi <= 0 ||
        it.outer.kind != ShapeKind::quad || it.inner.kind != ShapeKind::quad)
        return;
    const auto sizeOf = [&](const Quad& q) {
        const auto& p = q.p;
        Vec2 mm{0.5 * (norm(p[1] - p[0]) + norm(p[2] - p[3])), 0.5 * (norm(p[3] - p[0]) + norm(p[2] - p[1]))};
        if (it.upright % 2 != 0) std::swap(mm.x, mm.y);
        return mm * (25.4 / dpi);
    };
    const Vec2 card = sizeOf(it.outer.quad), picture = sizeOf(it.inner.quad);
    // how far the picture is from the type's, or more than any type may be when the card is larger than its
    const auto off = [&](const FilmType& t) {
        if (t.innerShape != ShapeKind::quad || card.x > 1.05 * t.widthMm || card.y > 1.05 * t.heightMm)
            return 1.0;
        return std::max(std::abs(picture.x / t.imageWidthMm - 1.0),
                        std::abs(picture.y / t.imageHeightMm - 1.0));
    };
    const FilmType* now = findFilmType(it.filmTypeId);
    if (!now || off(*now) < 1.0) return; // what is left of the card fits its type
    const auto& types = builtinFilmTypes();
    const auto best = std::min_element(types.begin(), types.end(),
                                       [&](const FilmType& a, const FilmType& b) { return off(a) < off(b); });
    if (best != types.end() && off(*best) < 0.06) it.filmTypeId = best->id;
}

Status readPicturesAgain(ImageSource& src, const LabImage& lab, int proxyScale, const DetectParams& params,
                         std::vector<DetectedItem>& items, const CancelToken& cancel, bool asGiven) {
    const SizeI photo{src.info().width, src.info().height};
    const std::vector<DetectedItem> asked = items;
    items.clear();
    for (const DetectedItem& was : asked) {
        DetectedItem it = was;
        const FilmType* known = asGiven ? findFilmType(it.filmTypeId) : nullptr;
        if (it.outer.kind != ShapeKind::quad || !readTilted(lab, proxyScale, photo, known, it)) continue;
        for (const std::string& x : was.reasons) // what was said about the outline still holds
            if (x.rfind("inner_", 0) != 0 &&
                std::find(it.reasons.begin(), it.reasons.end(), x) == it.reasons.end())
                it.reasons.push_back(x);
        items.push_back(std::move(it));
    }
    if (cancel.cancelled()) return cancelledError();
    if (params.refine && !items.empty()) {
        std::vector<DetectedItem> refined = items; // the outlines stay as they are
        std::vector<RefineStats> stats;
        FK_TRY(refineBySize(src, refined, proxyScale, params.safetyMarginPx, stats, cancel));
        for (size_t i = 0; i < items.size(); ++i)
            if (items[i].inner.kind == ShapeKind::quad) {
                items[i].inner = refined[i].inner;
                items[i].innerConfidence = refined[i].innerConfidence;
            }
    }
    for (DetectedItem& it : items)
        it.confidence = std::min({0.8, it.outerConfidence, it.innerConfidence});
    return {};
}

Result<std::vector<DetectedItem>> detectTilted(ImageSource& src, const LabImage& lab, const cv::ImageF& dist,
                                               double thr, const cv::Mask& foreground, int proxyScale,
                                               const DetectParams& params, const CancelToken& cancel) {
    const ImageInfo& info = src.info();
    const SizeI photo{info.width, info.height};
    std::vector<DetectedItem> items;
    std::vector<Quad> pictures;
    std::vector<Quad> outlines = cardOutlines(lab, dist, thr, foreground, pictures);
    const size_t seen = outlines.size();
    // an outline may itself be a picture whose paper is as white as the table
    pictures.insert(pictures.end(), outlines.begin(), outlines.end());
    const std::vector<PlacedCard> placed = cardsAroundPictures(lab, pictures);
    for (const PlacedCard& p : placed)
        outlines.push_back(p.outline);
    const Mat3 toPhoto = Mat3::scale(proxyScale, proxyScale);
    for (size_t k = 0; k < outlines.size(); ++k) {
        DetectedItem it;
        it.outer = transformShape(Shape::fromQuad(outlines[k]), toPhoto);
        it.inner = k < seen ? expandShape(it.outer, -0.1 * std::sqrt(area(it.outer)))
                            : transformShape(Shape::fromQuad(placed[k - seen].picture), toPhoto);
        items.push_back(std::move(it));
    }
    std::vector<DetectedItem> out;
    std::vector<bool> fromPicture;
    if (items.empty()) return out;
    const std::vector<DetectedItem> found = items;
    std::vector<RefineStats> stats;
    if (params.refine) {
        FK_TRY(refineBySize(src, items, proxyScale, params.safetyMarginPx, stats, cancel));
    }
    // What becomes of one outline does not depend on the others: several at a time, taken in their order.
    const auto read = [&](size_t i) -> std::optional<DetectedItem> {
        DetectedItem it = items[i];
        const PlacedCard* card = i < seen ? nullptr : &placed[i - seen];
        // White paper on a white table: the step at the edge is too faint for the lines of the refinement,
        // but the averages along the sides have shown it.
        const bool faint = card && params.refine && (!stats[i].measured || stats[i].validFraction < 0.8);
        if (card && (faint || card->cutOff)) it.outer = found[i].outer;
        // a side refined on something else in the photo: keep the outline as it was found
        const auto strays = [&](const Shape& outline) {
            double moved = 0;
            for (size_t k = 0; k < 4; ++k)
                moved = std::max(moved, norm(outline.quad.p[k] - normalizeQuad(found[i].outer.quad.p).p[k]));
            return moved > 0.03 * std::sqrt(area(found[i].outer));
        };
        bool strayed = strays(it.outer);
        if (strayed && params.refine && !strays(stats[i].outside)) {
            // most of a side's points lie on something inside the card; the outermost ones are its edge
            it.outer = stats[i].outside;
            strayed = false;
        }
        if (strayed) it.outer = found[i].outer;
        if (!looksLikeACard(it.outer.quad)) return std::nullopt;
        // it was placed around a picture, so that picture must be found in it
        if (!readTilted(lab, proxyScale, photo, card ? card->type : nullptr, it) ||
            (card &&
             std::find(it.reasons.begin(), it.reasons.end(), "inner_prior_fallback") != it.reasons.end())) {
            if (!card || faint)
                return std::nullopt; // a faint outline counts only with its picture found in it
            it.filmTypeId = card->type->id;
            it.upright = (4 - card->turns) % 4;
            it.inner = items[i].inner;
            it.innerConfidence = 0.7;
            it.cornerRadiusPx = card->type->cornerRadiusMm * nominalDpi(it) / 25.4;
            it.reasons.clear();
        }
        double c = 0.8; // "check recommended" at best
        if (card && card->cutOff) {
            // the picture is complete, the card is not: its outline is where the film type puts it
            it.reasons.push_back("frame_cut_off");
            // #149: a side may follow a fold of the cloth; one found further away, another film type's edge
            if (card->support < 0.95 || card->further) c = 0.6;
            if (card->sidesSeen < 4) c = 0.55; // then the film type is a guess as well
        } else if (faint) {
            c = 0.6;
            it.reasons.push_back("low_frame_contrast");
        } else if (params.refine && stats[i].measured) {
            it.contrast = stats[i].contrast;
            if (stats[i].validFraction < 0.6 || strayed) {
                c *= 0.6;
                it.reasons.push_back("refine_residual");
            }
            if (stats[i].contrast < 5.0) {
                c *= 0.3;
                it.reasons.push_back("low_contrast");
            }
        }
        // An outline that ends at the photo's border may be a part of a card: a card placed around its
        // picture goes first.
        const double close = 0.006 * std::sqrt(area(it.outer));
        if (!card && std::any_of(it.outer.quad.p.begin(), it.outer.quad.p.end(), [&](Vec2 v) {
                return v.x < close || v.y < close || v.x > static_cast<double>(info.width) - close ||
                       v.y > static_cast<double>(info.height) - close;
            }))
            c = std::min(c, 0.5);
        // neither the edge nor the picture is clear: something else in the photo
        const auto has = [&](const char* x) {
            return std::find(it.reasons.begin(), it.reasons.end(), x) != it.reasons.end();
        };
        if ((has("inner_prior_fallback") || has("inner_circle_prior")) &&
            (has("refine_residual") || has("low_contrast")))
            return std::nullopt;
        // #142: the margins that tell Instax Square from Polaroid 600 differ by a pixel or two on a print
        // this small
        if (longestSide(it) < kSmallPrintPx) {
            c = std::min(c, 0.55);
            it.reasons.push_back("film_type_uncertain");
        }
        it.outerConfidence = c;
        // a faint outline is only known to a pixel or two, which alone can look like a slight tilt
        if (perspectiveAngle(it.outer.quad) >= (faint ? 2.0 : 1.0) * kTiltedPrintAngle)
            it.reasons.push_back("perspective");
        return it;
    };
    inOrderAtOnce(items.size(), static_cast<size_t>(std::max(1, detectThreads())), read,
                  [&](size_t i, std::optional<DetectedItem>&& it) {
                      if (it) {
                          out.push_back(std::move(*it));
                          fromPicture.push_back(i >= seen);
                      }
                      return false;
                  });
    if (cancel.cancelled()) return cancelledError();
    // the picture area at full resolution, from where the straightened card shows it
    if (params.refine && !out.empty()) {
        std::vector<DetectedItem> again = out; // the outlines stay as they are
        std::vector<RefineStats> innerStats;
        FK_TRY(refineBySize(src, again, proxyScale, params.safetyMarginPx, innerStats, cancel));
        for (size_t i = 0; i < out.size(); ++i)
            if (out[i].inner.kind == ShapeKind::quad) { // a tilted circle is no circle: it stays as projected
                out[i].inner = again[i].inner;
                out[i].innerConfidence = again[i].innerConfidence;
            }
    }
    for (auto& it : out) {
        it.confidence = std::min(it.outerConfidence, it.innerConfidence);
        // something small in a picture or on the table, not a print
        if (longestSide(it) < kSmallPrintPx && it.confidence < 0.3) it.confidence = 0;
    }
    // #143: the paper around a picture is plain. A patterned ring is a tablecloth around something else, or a
    // printed frame: not sure either way.
    for (size_t i = 0; i < out.size(); ++i) {
        DetectedItem& it = out[i];
        if (fromPicture[i] || it.inner.kind != ShapeKind::quad) continue;
        const Mat3 back = Mat3::scale(1.0 / proxyScale, 1.0 / proxyScale);
        const Quad picture = transformShape(it.inner, back).quad, card = transformShape(it.outer, back).quad;
        if (goesOnToTheBorder(lab, picture, card)) {
            it.confidence = 0;
            continue;
        }
        if (plainMargins(lab, picture, card)) continue;
        it.confidence = it.confidence < 0.3 ? 0.0 : std::min(it.confidence, 0.45);
    }
    // #143: one outline around several prints (stripes of the table join them) is not a print
    std::vector<bool> aroundPrints(out.size(), false);
    for (size_t i = 0; i < out.size(); ++i)
        aroundPrints[i] = holdsSeveralPrints(out[i], out, 0.6);
    // A picture can pass for a card without a picture in it: not where a card was found around it.
    for (size_t i = 0; i < out.size(); ++i)
        if (std::find(out[i].reasons.begin(), out[i].reasons.end(), "inner_prior_fallback") !=
            out[i].reasons.end())
            for (size_t k = 0; k < out.size(); ++k) {
                if (!fromPicture[k] || out[k].confidence < 0.6 || out[k].inner.kind != ShapeKind::quad)
                    continue;
                const double same = area(out[i].outer) / area(out[k].inner);
                if (same > 0.85 && same < 1.15 &&
                    norm(centroid(out[i].outer) - centroid(out[k].inner)) <
                        0.05 * std::sqrt(area(out[k].inner)))
                    out[i].confidence = 0;
            }
    // Several outlines of one print: the surer one, then the one whose film type fits the picture found
    // first, then the larger.
    std::vector<size_t> order(out.size());
    std::iota(order.begin(), order.end(), size_t{0});
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        if (out[a].confidence != out[b].confidence) return out[a].confidence > out[b].confidence;
        if (fromPicture[a] != fromPicture[b]) return static_cast<bool>(fromPicture[a]);
        const double sa = area(out[a].outer), sb = area(out[b].outer);
        return sa != sb ? sa > sb : a < b;
    });
    std::vector<DetectedItem> kept;
    for (const size_t i : order)
        if (!aroundPrints[i] && out[i].confidence > 0 &&
            std::none_of(kept.begin(), kept.end(), [&](const DetectedItem& k) {
                return contains(k.outer, centroid(out[i].outer)) || contains(out[i].outer, centroid(k.outer));
            }))
            kept.push_back(std::move(out[i]));
    // #142: an outline that is a little too large must not make one of many small prints a sure one
    const auto small = [&](const DetectedItem& it) { return longestSide(it) < kSmallPrintPx; };
    if (2 * std::count_if(kept.begin(), kept.end(), small) > static_cast<int64_t>(kept.size()))
        for (DetectedItem& it : kept)
            if (!small(it) && longestSide(it) < 1.15 * kSmallPrintPx) {
                it.confidence = std::min(it.confidence, 0.55);
                it.reasons.emplace_back("film_type_uncertain");
            }
    return kept;
}

} // namespace fk::detail
