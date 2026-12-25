// FrameKeeper core — identity-preserving re-detection (F17 H2, RFC-0004 §Re-detection).
#include "fk/redetect.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace fk {

namespace {

using Polygon = std::vector<Vec2>;

double signedArea(const Polygon& p) {
    double a = 0;
    for (size_t i = 0; i < p.size(); ++i)
        a += cross(p[i], p[(i + 1) % p.size()]);
    return 0.5 * a;
}

/// The shape's outline with a positive signed area (consistent orientation for clipping).
Polygon polygonOf(const Shape& s) {
    Polygon p;
    if (s.kind == ShapeKind::ellipse) {
        constexpr int kSides = 64;
        const Ellipse& e = s.ellipse;
        const double c = std::cos(e.angleRad), sn = std::sin(e.angleRad);
        for (int i = 0; i < kSides; ++i) {
            const double t = 2.0 * 3.14159265358979323846 * i / kSides;
            const double x = e.rx * std::cos(t), y = e.ry * std::sin(t);
            p.push_back({e.c.x + c * x - sn * y, e.c.y + sn * x + c * y});
        }
    } else {
        p.assign(s.quad.p.begin(), s.quad.p.end());
    }
    if (signedArea(p) < 0) std::reverse(p.begin(), p.end());
    return p;
}

/// Sutherland–Hodgman: `subject` clipped by the convex polygon `clip` (both positively oriented).
Polygon clipConvex(Polygon subject, const Polygon& clip) {
    for (size_t i = 0; i < clip.size() && !subject.empty(); ++i) {
        const Vec2 a = clip[i], b = clip[(i + 1) % clip.size()];
        const Vec2 edge = b - a;
        auto inside = [&](Vec2 q) { return cross(edge, q - a) >= 0; };
        auto crossing = [&](Vec2 p, Vec2 q) {
            const double dp = cross(edge, p - a), dq = cross(edge, q - a);
            const double t = dp / (dp - dq);
            return p + (q - p) * t;
        };
        Polygon out;
        for (size_t j = 0; j < subject.size(); ++j) {
            const Vec2 cur = subject[j], prev = subject[(j + subject.size() - 1) % subject.size()];
            const bool ci = inside(cur), pi = inside(prev);
            if (ci) {
                if (!pi) out.push_back(crossing(prev, cur));
                out.push_back(cur);
            } else if (pi) {
                out.push_back(crossing(prev, cur));
            }
        }
        subject = std::move(out);
    }
    return subject;
}

bool hasRelink(const ItemRecord& it) {
    return std::any_of(it.edits.begin(), it.edits.end(),
                       [](const EditVersion& e) { return !e.relinkedPath.empty(); });
}

} // namespace

double shapeIoU(const Shape& a, const Shape& b) {
    if (!isValid(a) || !isValid(b)) return 0;
    const Polygon pa = polygonOf(a), pb = polygonOf(b);
    const double areaA = signedArea(pa), areaB = signedArea(pb);
    if (!(areaA > 0) || !(areaB > 0)) return 0;
    const Polygon inter = clipConvex(pa, pb);
    const double i = inter.size() >= 3 ? std::max(0.0, signedArea(inter)) : 0.0;
    const double u = areaA + areaB - i;
    return u > 0 ? std::clamp(i / u, 0.0, 1.0) : 0.0;
}

ItemDataSummary& ItemDataSummary::operator+=(const ItemDataSummary& o) {
    prints += o.prints;
    rated += o.rated;
    picked += o.picked;
    labelled += o.labelled;
    ordered += o.ordered;
    exported += o.exported;
    relinked += o.relinked;
    finals += o.finals;
    strokes += o.strokes;
    manual += o.manual;
    reviewed += o.reviewed;
    excluded += o.excluded;
    return *this;
}

ItemDataSummary summarizeItemData(const ItemRecord& it) {
    ItemDataSummary s;
    s.prints = 1;
    s.rated = it.library.rating > 0;
    s.picked = it.library.pick != "none" && !it.library.pick.empty();
    s.labelled =
        (it.library.colorLabel != "none" && !it.library.colorLabel.empty()) || !it.library.textLabels.empty();
    s.ordered = it.library.manualOrder != 0;
    s.exported = !it.edits.empty();
    s.relinked = hasRelink(it);
    s.finals = !it.finalExport.empty() || !it.composite.lastOutput.empty();
    s.strokes = !it.composite.strokes.empty();
    s.manual = it.outerSource == BoundarySource::manual || it.innerSource == BoundarySource::manual ||
               it.uprightSource == UprightSource::manual;
    s.reviewed = it.reviewed;
    s.excluded = it.excluded;
    return s;
}

ItemDataSummary summarizeItemData(const std::vector<ItemRecord>& items) {
    ItemDataSummary s;
    for (const auto& it : items)
        s += summarizeItemData(it);
    return s;
}

RedetectPlan planRedetection(const std::vector<ItemRecord>& old, const std::vector<DetectedItem>& found,
                             double minIoU) {
    std::vector<RedetectPair> candidates;
    for (size_t i = 0; i < old.size(); ++i)
        for (size_t j = 0; j < found.size(); ++j) {
            const double v = shapeIoU(old[i].outer, found[j].outer);
            if (v >= minIoU && v > 0) candidates.push_back({i, j, v});
        }
    std::sort(candidates.begin(), candidates.end(), [](const RedetectPair& a, const RedetectPair& b) {
        if (a.iou != b.iou) return a.iou > b.iou;
        if (a.oldIndex != b.oldIndex) return a.oldIndex < b.oldIndex;
        return a.foundIndex < b.foundIndex;
    });
    RedetectPlan plan;
    std::vector<bool> oldUsed(old.size(), false), foundUsed(found.size(), false);
    for (const auto& c : candidates) {
        if (oldUsed[c.oldIndex] || foundUsed[c.foundIndex]) continue;
        oldUsed[c.oldIndex] = foundUsed[c.foundIndex] = true;
        plan.matched.push_back(c);
    }
    std::sort(plan.matched.begin(), plan.matched.end(),
              [](const RedetectPair& a, const RedetectPair& b) { return a.oldIndex < b.oldIndex; });
    for (size_t i = 0; i < old.size(); ++i)
        if (!oldUsed[i]) plan.unmatchedOld.push_back(i);
    for (size_t j = 0; j < found.size(); ++j)
        if (!foundUsed[j]) plan.unmatchedFound.push_back(j);
    return plan;
}

RedetectResult mergeRedetection(const std::vector<ItemRecord>& old, const std::vector<DetectedItem>& found,
                                const RedetectOptions& options) {
    RedetectResult r;
    r.plan = planRedetection(old, found, options.minIoU);
    std::set<int> usedIndex;
    for (const auto& m : r.plan.matched) {
        const ItemRecord& was = old[m.oldIndex];
        const ItemRecord fresh = itemFromDetection(found[m.foundIndex], was.index);
        ItemRecord it = was; // id, index, label, edits, relinks, outputs, mask, strokes, library, history
        const bool keepOuter = was.outerSource == BoundarySource::manual && !options.replaceManual;
        const bool keepInner = was.innerSource == BoundarySource::manual && !options.replaceManual;
        // M-10: an automatic upright follows the new detection; a turn by hand stays unless replaced
        const bool keepUpright = was.uprightSource == UprightSource::manual && !options.replaceManual;
        if (!keepOuter) {
            it.outer = fresh.outer;
            it.cornerRadiusPx = fresh.cornerRadiusPx;
            it.outerSource = fresh.outerSource;
            it.perspective = fresh.perspective;
        }
        if (!keepInner) {
            it.inner = fresh.inner;
            it.innerSource = fresh.innerSource;
        }
        if (!keepUpright) {
            it.upright = fresh.upright;
            it.uprightSource = fresh.uprightSource;
        }
        it.detectedOuter = fresh.detectedOuter; // U040: Reset to Detected goes to what was found now
        it.detectedInner = fresh.detectedInner;
        it.filmType = fresh.filmType;
        it.confidence = fresh.confidence;
        it.outerConfidence = fresh.outerConfidence;
        it.innerConfidence = fresh.innerConfidence;
        it.reasons = fresh.reasons;
        const bool reshaped = !(it.outer == was.outer) || !(it.inner == was.inner);
        const bool turned = it.upright != was.upright;
        if (reshaped) it.reviewed = fresh.reviewed; // the user reviewed other boundaries
        if (reshaped || turned || it.perspective != was.perspective) r.changedIds.push_back(it.itemId);
        usedIndex.insert(it.index);
        r.keptIds.push_back(it.itemId);
        r.items.push_back(std::move(it));
    }
    for (size_t i : r.plan.unmatchedOld) {
        const ItemRecord& was = old[i];
        if (options.keepUnmatched) {
            usedIndex.insert(was.index);
            r.items.push_back(was);
        } else {
            // an exported print's index stays taken: export file names carry it (relink by file name)
            if (!was.edits.empty()) usedIndex.insert(was.index);
            r.removedIds.push_back(was.itemId);
            r.removedData += summarizeItemData(was);
        }
    }
    int next = 1;
    for (size_t j : r.plan.unmatchedFound) {
        while (usedIndex.count(next))
            ++next;
        ItemRecord it = itemFromDetection(found[j], next);
        usedIndex.insert(next);
        r.addedIds.push_back(it.itemId);
        r.items.push_back(std::move(it));
    }
    std::stable_sort(r.items.begin(), r.items.end(),
                     [](const ItemRecord& a, const ItemRecord& b) { return a.index < b.index; });
    return r;
}

} // namespace fk
