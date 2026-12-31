// Prints that lie on one table: the plane they share, and the size of each of them in millimetres (U124,
// #145).
#include "detect_internal.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace fk::detail {
namespace {
using Corners = std::array<Vec2, 4>;

bool gives(const DetectedItem& it, const char* reason) {
    return std::find(it.reasons.begin(), it.reasons.end(), reason) != it.reasons.end();
}
/// Width and height of a film type's card along the first and the second side of an outline that lies as
/// `it`.
Vec2 sizeAs(const DetectedItem& it, const FilmType& t) {
    return it.upright % 2 != 0 ? Vec2{t.heightMm, t.widthMm} : Vec2{t.widthMm, t.heightMm};
}

/// A rectangle of a known size whose corners were seen in the photo.
struct Known {
    Corners seen;
    Vec2 mm;
};
/// The table: how the camera looks at it (two tilts, and the logarithm of the focal length as a part of the
/// one that phones have), and what fits it.
struct Plane {
    std::array<double, 3> p{};
    double cost = std::numeric_limits<double>::max(); ///< sum of the squares of what the corners are off (mm)
    double lastCost = 0;                              ///< the last rectangle's share of it
    double mmPerUnit = 0;
};

class Camera {
  public:
    explicit Camera(SizeI photo)
        : centre_{0.5 * static_cast<double>(photo.w), 0.5 * static_cast<double>(photo.h)},
          focal_(kPhoneFocal * std::hypot(static_cast<double>(photo.w), static_cast<double>(photo.h))) {}

    struct View {
        std::array<double, 9> r{}; // plane to camera, by rows
        double f = 1;
    };
    View view(const std::array<double, 3>& p) const {
        const double cx = std::cos(p[0]), sx = std::sin(p[0]), cy = std::cos(p[1]), sy = std::sin(p[1]);
        return {{cy, 0, sy, sx * sy, cx, -sx * cy, -cx * sy, sx, cx * cy},
                focal_ * std::exp(std::clamp(p[2], -0.7, 1.6))};
    }
    /// From the photo to the plane (at distance 1); nothing at or beyond its horizon.
    std::optional<Vec2> toPlane(const View& v, Vec2 q) const {
        const std::array<double, 3> ray{(q.x - centre_.x) / v.f, (q.y - centre_.y) / v.f, 1};
        const auto along = [&](size_t column) {
            return ray[0] * v.r[column] + ray[1] * v.r[3 + column] + ray[2] * v.r[6 + column];
        };
        const double away = along(2);
        if (away <= 0.05) return std::nullopt;
        return Vec2{along(0) / away, along(1) / away};
    }
    std::optional<Vec2> toPhoto(const View& v, Vec2 u) const {
        const auto row = [&](size_t k) { return v.r[k] * u.x + v.r[k + 1] * u.y + v.r[k + 2]; };
        const double z = row(6);
        if (z <= 0.05) return std::nullopt;
        return Vec2{centre_.x + v.f * row(0) / z, centre_.y + v.f * row(3) / z};
    }

  private:
    Vec2 centre_;
    double focal_;
};

Corners rectangle(Vec2 mm) {
    return {Vec2{-0.5 * mm.x, -0.5 * mm.y}, Vec2{0.5 * mm.x, -0.5 * mm.y}, Vec2{0.5 * mm.x, 0.5 * mm.y},
            Vec2{-0.5 * mm.x, 0.5 * mm.y}};
}
Vec2 middleOf(const Corners& c) {
    return (c[0] + c[1] + c[2] + c[3]) * 0.25;
}
/// How far to turn `from` (around its middle) to lie as `to` does: the cosine and sine, not normalized.
Vec2 turnTo(const Corners& from, const Corners& to) {
    const Vec2 a = middleOf(from), b = middleOf(to);
    Vec2 t{};
    for (size_t k = 0; k < 4; ++k) {
        t.x += dot(from[k] - a, to[k] - b);
        t.y += cross(from[k] - a, to[k] - b);
    }
    return t;
}
Vec2 turned(Vec2 v, Vec2 by) {
    return {by.x * v.x - by.y * v.y, by.y * v.x + by.x * v.y};
}

/// What the corners of all `known` rectangles are off by on the plane `p`, in mm; one scale holds for all of
/// them, and each may lie anywhere at any angle. False where one of them is beyond the horizon.
bool residuals(const Camera& camera, const std::vector<Known>& known, const std::array<double, 3>& p,
               std::vector<double>& out, double& mmPerUnit) {
    const Camera::View v = camera.view(p);
    std::vector<Corners> flat(known.size()), laid(known.size());
    double with = 0, own = 0;
    for (size_t i = 0; i < known.size(); ++i) {
        for (size_t k = 0; k < 4; ++k) {
            const auto u = camera.toPlane(v, known[i].seen[k]);
            if (!u) return false;
            flat[i][k] = *u;
        }
        const Corners r = rectangle(known[i].mm);
        const Vec2 t = turnTo(r, flat[i]), c = middleOf(flat[i]);
        const double length = norm(t);
        if (!(length > 0)) return false;
        for (size_t k = 0; k < 4; ++k) {
            laid[i][k] = turned(r[k], t * (1 / length));
            flat[i][k] = flat[i][k] - c;
            with += dot(flat[i][k], laid[i][k]);
            own += dot(flat[i][k], flat[i][k]);
        }
    }
    if (!(own > 0)) return false;
    mmPerUnit = with / own;
    out.clear();
    for (size_t i = 0; i < known.size(); ++i)
        for (size_t k = 0; k < 4; ++k) {
            const Vec2 d = flat[i][k] * mmPerUnit - laid[i][k];
            out.push_back(d.x);
            out.push_back(d.y);
        }
    out.push_back(0.5 * p[2]); // a phone's focal length unless the prints say otherwise
    return true;
}

/// The plane on which `known` are nearest to their sizes, from the plane `from` on (Levenberg-Marquardt).
Plane fitPlane(const Camera& camera, const std::vector<Known>& known, const std::array<double, 3>& from,
               int rounds) {
    Plane best;
    best.p = from;
    std::vector<double> r, moved;
    double scale = 0;
    if (!residuals(camera, known, best.p, r, scale)) return best;
    const auto take = [&] {
        best.cost = 0;
        for (const double x : r)
            best.cost += x * x;
        best.lastCost = 0;
        for (size_t k = r.size() - 9; k + 1 < r.size(); ++k)
            best.lastCost += r[k] * r[k];
        best.mmPerUnit = scale;
    };
    take();
    double damping = 1e-3;
    std::array<std::vector<double>, 3> slope;
    for (int round = 0; round < rounds; ++round) {
        constexpr double step = 1e-5;
        for (size_t c = 0; c < 3; ++c) {
            auto p = best.p;
            p[c] += step;
            double ignored = 0;
            if (!residuals(camera, known, p, slope[c], ignored)) return best;
            for (size_t k = 0; k < r.size(); ++k)
                slope[c][k] = (slope[c][k] - r[k]) / step;
        }
        std::array<std::array<double, 3>, 3> a{};
        std::array<double, 3> g{};
        for (size_t c = 0; c < 3; ++c)
            for (size_t k = 0; k < r.size(); ++k) {
                g[c] += slope[c][k] * r[k];
                for (size_t d = 0; d < 3; ++d)
                    a[c][d] += slope[c][k] * slope[d][k];
            }
        bool better = false;
        const double was = best.cost;
        for (int attempt = 0; attempt < 8 && !better; ++attempt) {
            Mat3 m;
            for (size_t c = 0; c < 3; ++c)
                for (size_t d = 0; d < 3; ++d)
                    m.m[3 * c + d] = a[c][d] + (c == d ? damping * a[c][c] + 1e-9 : 0.0);
            const auto back = m.inverse();
            damping *= 5;
            if (!back) continue;
            auto p = best.p;
            for (size_t c = 0; c < 3; ++c)
                p[c] -= back->m[3 * c] * g[0] + back->m[3 * c + 1] * g[1] + back->m[3 * c + 2] * g[2];
            double s = 0;
            if (!residuals(camera, known, p, moved, s)) continue;
            double cost = 0;
            for (const double x : moved)
                cost += x * x;
            if (!(cost < best.cost)) continue;
            best.p = p;
            r.swap(moved);
            scale = s;
            take();
            damping /= 25;
            better = true;
        }
        if (!better || was - best.cost < 1e-6 * was) break;
    }
    return best;
}

/// The prints whose types agree with each other: those that have the size of their type when the surest of
/// them is taken as the measure. Nothing where the prints are split between two such groups.
std::vector<size_t> agreeing(const std::vector<DetectedItem>& items) {
    constexpr double same = 0.05;
    struct Measure {
        size_t item = 0;
        Mat3 toMm{};
        double weight = 0, sum = 0;
        std::vector<size_t> others;
    };
    std::vector<Measure> all;
    for (size_t i = 0; i < items.size(); ++i) {
        const DetectedItem& it = items[i];
        const FilmType* t = findFilmType(it.filmTypeId);
        // (a picture that was only placed says nothing about the type)
        if (!t || it.outer.kind != ShapeKind::quad || it.confidence < 0.6 ||
            gives(it, "inner_prior_fallback") || gives(it, "inner_circle_prior"))
            continue;
        const auto unit = squareToQuad(it.outer.quad);
        const auto back = unit ? unit->inverse() : std::nullopt;
        if (!back) continue;
        const Vec2 mm = sizeAs(it, *t);
        Measure m;
        m.item = i;
        m.toMm = Mat3::scale(mm.x, mm.y) * *back;
        m.weight = it.confidence - (gives(it, "film_type_uncertain") ? 0.4 : 0.0);
        m.sum = m.weight;
        all.push_back(std::move(m));
    }
    const auto measured = [&](const Measure& m, const DetectedItem& it) {
        // (not with projectShape, which may start at another corner)
        const auto depth = [&](Vec2 q) { return m.toMm.m[6] * q.x + m.toMm.m[7] * q.y + m.toMm.m[8]; };
        const double here = depth(centroid(items[m.item].outer));
        Quad shown;
        for (size_t k = 0; k < 4; ++k) {
            if (!(depth(it.outer.quad.p[k]) * here > 0)) return false; // beyond the horizon
            shown.p[k] = m.toMm.apply(it.outer.quad.p[k]);
        }
        const auto [w, h] = quadSideLengths(shown);
        const Vec2 its = sizeAs(it, *findFilmType(it.filmTypeId));
        return std::max(std::abs(std::log(w / its.x)), std::abs(std::log(h / its.y))) <= same;
    };
    for (Measure& m : all)
        for (const Measure& o : all)
            if (o.item != m.item && measured(m, items[o.item])) {
                m.sum += o.weight;
                m.others.push_back(o.item);
            }
    std::vector<size_t> group;
    const auto best = std::max_element(all.begin(), all.end(),
                                       [](const Measure& a, const Measure& b) { return a.sum < b.sum; });
    if (best == all.end()) return group;
    if (!best->others.empty()) {
        group = best->others;
        group.push_back(best->item);
        std::sort(group.begin(), group.end());
        for (const Measure& m : all)
            if (!std::binary_search(group.begin(), group.end(), m.item) && m.sum > best->sum / 1.5) return {};
        return group;
    }
    // Real cards are not quite flat, and a print a table's length away is measured badly by one alone: sure
    // prints of one type are taken together.
    for (const Measure& m : all)
        if (items[m.item].confidence >= 0.8) group.push_back(m.item);
    for (const size_t i : group)
        if (items[i].filmTypeId != items[group[0]].filmTypeId) return {};
    return group;
}
/// The best plane for `known`, from five views of a table.
Plane tableOf(const Camera& camera, const std::vector<Known>& known) {
    Plane table;
    for (const std::array<double, 3>& from :
         {std::array<double, 3>{0, 0, 0}, {0.4, 0, 0}, {-0.4, 0, 0}, {0, 0.4, 0}, {0, -0.4, 0}}) {
        const Plane p = fitPlane(camera, known, from, 25);
        if (p.cost < table.cost) table = p;
    }
    return table;
}
} // namespace

std::optional<double> offOnOneTable(const DetectedItem& a, const DetectedItem& b, SizeI photo) {
    std::vector<Known> both;
    for (const DetectedItem* it : {&a, &b}) {
        const FilmType* t = findFilmType(it->filmTypeId);
        if (!t || it->outer.kind != ShapeKind::quad) return std::nullopt;
        both.push_back({it->outer.quad.p, sizeAs(*it, *t)});
    }
    const Plane table = tableOf(Camera(photo), both);
    if (!(table.cost < std::numeric_limits<double>::max())) return std::nullopt;
    return std::sqrt(table.cost / 8);
}

std::vector<OnTheTable> sizesOnTheTable(const std::vector<DetectedItem>& items, SizeI photo) {
    std::vector<OnTheTable> out;
    const std::vector<size_t> group = agreeing(items);
    if (group.size() < 2) return out;
    const Camera camera(photo);
    const auto knownWithout = [&](size_t left) {
        std::vector<Known> known;
        for (const size_t i : group)
            if (i != left)
                known.push_back(
                    {items[i].outer.quad.p, sizeAs(items[i], *findFilmType(items[i].filmTypeId))});
        return known;
    };
    const Plane table = tableOf(camera, knownWithout(items.size()));
    if (!(table.cost < std::numeric_limits<double>::max())) return out;

    for (size_t i = 0; i < items.size(); ++i) {
        const DetectedItem& it = items[i];
        if (it.outer.kind != ShapeKind::quad) continue;
        // (it is one of the measures and nothing about it is in doubt)
        if (std::binary_search(group.begin(), group.end(), i) && !gives(it, "film_type_uncertain")) continue;
        std::vector<Known> known = knownWithout(i);
        if (known.size() < 2) continue;
        const double alone = fitPlane(camera, known, table.p, 8).cost;
        known.push_back({it.outer.quad.p, {}});
        struct Fit {
            Plane plane;
            const FilmType* type = nullptr;
            bool picture = false, onItsSide = false;
            Vec2 mm;
        };
        std::vector<Fit> fits;
        for (const FilmType& t : builtinFilmTypes()) {
            if (t.innerShape != ShapeKind::quad) continue;
            for (const bool picture : {false, true})
                for (const bool onItsSide : {false, true}) {
                    const Vec2 mm =
                        picture ? Vec2{t.imageWidthMm, t.imageHeightMm} : Vec2{t.widthMm, t.heightMm};
                    if (onItsSide && mm.x == mm.y) continue;
                    known.back().mm = onItsSide ? Vec2{mm.y, mm.x} : mm;
                    fits.push_back(
                        {fitPlane(camera, known, table.p, 8), &t, picture, onItsSide, known.back().mm});
                }
        }
        std::sort(fits.begin(), fits.end(),
                  [](const Fit& a, const Fit& b) { return a.plane.cost < b.plane.cost; });
        const Fit& first = fits.front();
        const double corners = 4.0 * static_cast<double>(known.size());
        const auto lies = [&](const Fit& f) { return std::sqrt(f.plane.lastCost / 4); };
        // (real cards are bent by a millimetre or two; an outline further off all sizes is wrong somewhere)
        if (lies(first) > 2.5 || std::sqrt(first.plane.cost / corners) > 3.0) {
            const auto given = std::find_if(fits.begin(), fits.end(), [&](const Fit& f) {
                return !f.picture && f.type->id == it.filmTypeId && f.onItsSide == (it.upright % 2 != 0);
            });
            if (known.size() >= 4 && given != fits.end() && lies(*given) > 4.0) {
                OnTheTable none;
                none.item = i;
                none.offMm = lies(*given);
                out.push_back(none);
            }
            continue;
        }
        // an Instax Wide has the size of a Polaroid 600 that lies on its side
        const auto alike = [&](const Fit& f) {
            return f.picture == first.picture && std::abs(f.mm.x - first.mm.x) <= 3 &&
                   std::abs(f.mm.y - first.mm.y) <= 3;
        };
        const auto next = std::find_if_not(fits.begin(), fits.end(), alike);
        const double misfit = std::max(first.plane.cost - alone, 1.0);
        if (next == fits.end() || next->plane.cost - alone < 1.8 * 1.8 * misfit) continue;
        // of two types with this size, the one it was given, or else the one that more of the others have
        const Fit* taken = &first;
        size_t most = 0;
        bool own = false;
        OnTheTable o;
        for (const Fit& f : fits) {
            if (!alike(f)) continue;
            ++o.types;
            const auto count = static_cast<size_t>(std::count_if(group.begin(), group.end(), [&](size_t k) {
                return k != i && items[k].filmTypeId == f.type->id;
            }));
            const bool given = f.type->id == it.filmTypeId && f.onItsSide == (it.upright % 2 != 0);
            if (own || (!given && count <= most)) continue;
            own = given;
            most = count;
            taken = &f;
        }
        o.item = i;
        o.type = taken->type;
        o.picture = taken->picture;
        o.onItsSide = taken->onItsSide;
        o.offMm = lies(*taken);
        for (const size_t k : group)
            for (const size_t l : group) {
                const FilmType *a = findFilmType(items[k].filmTypeId), *b = findFilmType(items[l].filmTypeId);
                if (k != i && l != i &&
                    std::abs(a->widthMm * a->heightMm / (b->widthMm * b->heightMm) - 1) > 0.1)
                    o.scaleSure = true;
            }
        if (o.picture) {
            // Its card: prints side by side lie the same way up, and where the picture sits in the card is
            // known.
            const Camera::View v = camera.view(taken->plane.p);
            Corners flat;
            Vec2 up{};
            const auto onPlane = [&](const Quad& q, Corners& c) {
                for (size_t k = 0; k < 4; ++k) {
                    const auto u = camera.toPlane(v, q.p[k]);
                    if (!u) return false;
                    c[k] = *u * taken->plane.mmPerUnit;
                }
                return true;
            };
            double others = 0;
            for (const size_t k : group) {
                if (k == i || items[k].filmTypeId != taken->type->id || !onPlane(items[k].outer.quad, flat))
                    continue;
                const auto top = static_cast<size_t>((4 - items[k].upright) % 4);
                up = up + normalized(
                              (flat[top] + flat[(top + 1) % 4] - flat[(top + 2) % 4] - flat[(top + 3) % 4]));
                ++others;
            }
            if (others < 2 || norm(up) < 0.9 * others || !onPlane(it.outer.quad, flat)) continue;
            up = normalized(up);
            const Vec2 c = middleOf(flat);
            for (size_t top = 0; top < 4; ++top) {
                if (dot(normalized((flat[top] + flat[(top + 1) % 4]) * 0.5 - c), up) < 0.87) continue;
                const FilmType& t = *taken->type;
                Corners picture, asSeen;
                for (size_t k = 0; k < 4; ++k)
                    asSeen[k] = flat[(top + k) % 4];
                picture = rectangle({t.imageWidthMm, t.imageHeightMm});
                const Vec2 turn = normalized(turnTo(picture, asSeen));
                const Vec2 corner{-t.imageLeftMm - 0.5 * t.imageWidthMm,
                                  -t.imageTopMm - 0.5 * t.imageHeightMm};
                const Corners card{corner, corner + Vec2{t.widthMm, 0}, corner + Vec2{t.widthMm, t.heightMm},
                                   corner + Vec2{0, t.heightMm}};
                Quad q;
                bool shown = true;
                for (size_t k = 0; k < 4; ++k) {
                    const auto p =
                        camera.toPhoto(v, (c + turned(card[k], turn)) * (1 / taken->plane.mmPerUnit));
                    if (p)
                        q.p[(top + k) % 4] = *p;
                    else
                        shown = false;
                }
                if (!shown) continue;
                o.card = q;
                o.upright = static_cast<int>((4 - top) % 4);
            }
            if (!o.card) continue;
        }
        out.push_back(o);
    }
    return out;
}

} // namespace fk::detail
