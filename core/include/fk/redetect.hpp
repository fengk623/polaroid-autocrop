// FrameKeeper core — re-detection that keeps the identity of prints found again (F17 H2, RFC-0004
// §Re-detection, API-SPEC-core §7). Pure functions: no I/O, no clock.
#pragma once

#include "fk/detection.hpp"
#include "fk/geometry.hpp"
#include "fk/project.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace fk {

/// Smallest overlap (intersection over union of the Outers) at which a new detection is the same print.
/// Prints on a flatbed never overlap each other, so a print found again overlaps its old Outer far more than
/// this, and a neighbour never reaches it.
inline constexpr double kRedetectMinIoU = 0.5;

/// Intersection over union of the areas of two shapes in scan coordinates: quads exactly (convex clipping),
/// ellipses as 64-sided polygons. 0 when either shape is invalid or has no area.
double shapeIoU(const Shape& a, const Shape& b);

/// What a print carries beyond its detected boundaries, counted over a set of prints (what removing them
/// loses).
struct ItemDataSummary {
    int prints = 0;
    int rated = 0;    ///< library rating > 0
    int picked = 0;   ///< library pick "picked" or "rejected"
    int labelled = 0; ///< colour label or text labels
    int ordered = 0;  ///< placed in the manual order
    int exported = 0; ///< has at least one export (edit version)
    int relinked = 0; ///< has at least one relinked graded file
    int finals = 0;   ///< has a final output
    int strokes = 0;  ///< has mask strokes
    int manual = 0;   ///< an Outer or Inner edited by hand, or the upright turned by hand (M-10)
    int reviewed = 0; ///< marked reviewed
    int excluded = 0; ///< excluded from exports
    /// Anything a fresh detection would not give back (every field above but `prints`).
    bool hasUserData() const {
        return rated + picked + labelled + ordered + exported + relinked + finals + strokes + manual > 0;
    }
    ItemDataSummary& operator+=(const ItemDataSummary& o);
    friend bool operator==(const ItemDataSummary&, const ItemDataSummary&) = default;
};
ItemDataSummary summarizeItemData(const ItemRecord& it);
ItemDataSummary summarizeItemData(const std::vector<ItemRecord>& items);

/// Pairs of an existing print and a new detection that are the same print.
struct RedetectPair {
    size_t oldIndex = 0, foundIndex = 0;
    double iou = 0;
};
struct RedetectPlan {
    std::vector<RedetectPair> matched;  ///< ordered by oldIndex
    std::vector<size_t> unmatchedOld;   ///< existing prints not found again (ascending)
    std::vector<size_t> unmatchedFound; ///< new detections that match no existing print (ascending)
};
/// Matches by the IoU of the Outers (old as it is now, manual edits included): every pair with
/// IoU ≥ `minIoU`, best first, one partner each. Ties: lower old index, then lower found index — the same
/// inputs always give the same plan.
RedetectPlan planRedetection(const std::vector<ItemRecord>& old, const std::vector<DetectedItem>& found,
                             double minIoU = kRedetectMinIoU);

struct RedetectOptions {
    /// Boundaries edited by hand (BoundarySource::manual) and uprights turned by hand (UprightSource::manual)
    /// take the new detection too. Default: kept.
    bool replaceManual = false;
    /// Prints that were not found again stay as they are (the user chose to keep them). Default: removed.
    bool keepUnmatched = false;
    double minIoU = kRedetectMinIoU;
};
struct RedetectResult {
    /// The scan's prints after re-detection, ordered by index.
    std::vector<ItemRecord> items;
    RedetectPlan plan;
    std::vector<std::string> keptIds;    ///< matched prints (same id, all their data)
    std::vector<std::string> changedIds; ///< matched prints whose Outer, Inner or upright changed
    std::vector<std::string> addedIds;   ///< new prints (new ids)
    std::vector<std::string> removedIds; ///< prints not found again and not kept
    ItemDataSummary removedData;         ///< what the removed prints carried
};
/// Re-detection that keeps the identity of every print found again: its id, index, label, review/exclude
/// flags, exports, relinks, final output, mask and strokes, library data and history stay; only automatic
/// and template boundaries, the automatic upright (M-10) and the detection's film type, confidences and
/// reasons are replaced. Boundaries edited by hand and an upright turned by hand are kept unless
/// `replaceManual` (then they take the new detection and become automatic again). A print whose boundaries
/// changed is no longer marked reviewed (W-12: `reviewed` is a person's mark; detection never sets it); a new
/// upright alone keeps the review flag. New detections get
/// new ids (`newUuid`), `itemFromDetection` defaults and the smallest index not used by a kept print nor by a
/// removed print that was exported (export file names carry the index).
RedetectResult mergeRedetection(const std::vector<ItemRecord>& old, const std::vector<DetectedItem>& found,
                                const RedetectOptions& options = {});

} // namespace fk
