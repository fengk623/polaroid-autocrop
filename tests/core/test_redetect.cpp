// F17 H2 (U039b): re-detection keeps the identity and every per-print record of prints found again
// (RFC-0004 §Re-detection).
#include <gtest/gtest.h>

#include "fk/redetect.hpp"

#include <algorithm>

using namespace fk;

namespace {

DetectedItem detection(double x0, double y0, double x1, double y1, double confidence = 0.9) {
    DetectedItem d;
    d.outer = Shape::fromQuad(rectQuad(x0, y0, x1, y1));
    d.inner = Shape::fromQuad(rectQuad(x0 + 10, y0 + 10, x1 - 10, y1 - 30));
    d.filmTypeId = "instax_mini";
    d.confidence = d.outerConfidence = d.innerConfidence = confidence;
    return d;
}

/// Three prints side by side, as a first detection makes them.
std::vector<ItemRecord> firstDetection() {
    std::vector<ItemRecord> items;
    items.push_back(itemFromDetection(detection(0, 0, 100, 150), 1));
    items.push_back(itemFromDetection(detection(200, 0, 300, 150), 2));
    items.push_back(itemFromDetection(detection(400, 0, 500, 150), 3));
    return items;
}

/// What a user adds to a print.
void addUserData(ItemRecord& it) {
    it.library.rating = 4;
    it.library.pick = "picked";
    it.library.colorLabel = "green";
    it.library.textLabels = {"beach"};
    it.library.manualOrder = 7;
    EditVersion ev;
    ev.editVersionId = "ev-" + it.itemId;
    ev.version = 1;
    ev.path = "/x/scan_" + it.label + "_EDIT_v001.tif";
    ev.relinkedPath = "/x/graded.tif";
    it.edits.push_back(ev);
    it.finalExport = "/x/scan_" + it.label + "_FINAL_v001.tif";
    it.composite.strokes.push_back({{{1, 2}, {3, 4}}, 5, false});
    it.upright = 3;
    it.uprightSource = UprightSource::manual; // turned by hand
    it.excluded = true;
}

const ItemRecord* byId(const std::vector<ItemRecord>& v, const std::string& id) {
    for (const auto& it : v)
        if (it.itemId == id) return &it;
    return nullptr;
}

} // namespace

TEST(Redetect, ShapeIoUOfQuadsAndEllipses) {
    const Shape a = Shape::fromQuad(rectQuad(0, 0, 100, 100));
    EXPECT_DOUBLE_EQ(shapeIoU(a, a), 1.0);
    EXPECT_NEAR(shapeIoU(a, Shape::fromQuad(rectQuad(50, 0, 150, 100))), 1.0 / 3.0, 1e-12);
    EXPECT_DOUBLE_EQ(shapeIoU(a, Shape::fromQuad(rectQuad(200, 0, 300, 100))), 0.0);
    // a rotated square inside a square
    Quad diamond;
    diamond.p = {Vec2{50, 0}, Vec2{100, 50}, Vec2{50, 100}, Vec2{0, 50}};
    EXPECT_NEAR(shapeIoU(a, Shape::fromQuad(diamond)), 0.5, 1e-12);
    // a circle in its square: π/4 (64-gon: within 0.2 %)
    const Shape circle = Shape::fromEllipse({{50, 50}, 50, 50, 0});
    EXPECT_NEAR(shapeIoU(a, circle), 3.14159265358979 / 4, 0.002);
    EXPECT_DOUBLE_EQ(shapeIoU(a, Shape{}), 0.0);
}

TEST(Redetect, PrintsFoundAgainKeepTheirIdentityAndData) {
    std::vector<ItemRecord> old = firstDetection();
    for (auto& it : old)
        addUserData(it);
    // detected again in another order, each a few px off
    const std::vector<DetectedItem> found = {detection(402, 1, 501, 152), detection(1, 2, 99, 151),
                                             detection(203, 0, 302, 149)};
    const RedetectResult r = mergeRedetection(old, found);
    ASSERT_EQ(r.items.size(), 3u);
    EXPECT_TRUE(r.removedIds.empty());
    EXPECT_TRUE(r.addedIds.empty());
    EXPECT_EQ(r.keptIds.size(), 3u);
    for (const auto& was : old) {
        const ItemRecord* it = byId(r.items, was.itemId);
        ASSERT_NE(it, nullptr) << was.label;
        EXPECT_EQ(it->index, was.index);
        EXPECT_EQ(it->label, was.label);
        EXPECT_EQ(it->library, was.library);
        ASSERT_EQ(it->edits.size(), 1u);
        EXPECT_EQ(it->edits[0].editVersionId, was.edits[0].editVersionId);
        EXPECT_EQ(it->edits[0].relinkedPath, was.edits[0].relinkedPath);
        EXPECT_EQ(it->finalExport, was.finalExport);
        EXPECT_EQ(it->composite.strokes.size(), 1u);
        EXPECT_EQ(it->upright, 3);
        EXPECT_TRUE(it->excluded);
        EXPECT_FALSE(it->outer == was.outer); // automatic boundaries take the new detection
    }
    EXPECT_EQ(r.items[0].label, "P01");
    EXPECT_EQ(r.items[2].label, "P03");
}

TEST(Redetect, ManualBoundariesAreKeptUnlessReplacementWasChosen) {
    std::vector<ItemRecord> old = firstDetection();
    old[1].outer = Shape::fromQuad(rectQuad(195, -3, 305, 152));
    old[1].outerSource = BoundarySource::manual;
    old[1].reviewed = true;
    const std::vector<DetectedItem> found = {detection(0, 0, 100, 150), detection(201, 1, 301, 151),
                                             detection(400, 0, 500, 150)};
    const RedetectResult kept = mergeRedetection(old, found);
    const ItemRecord* it = byId(kept.items, old[1].itemId);
    ASSERT_NE(it, nullptr);
    EXPECT_EQ(it->outer, old[1].outer);
    EXPECT_EQ(it->outerSource, BoundarySource::manual);
    EXPECT_EQ(it->inner, found[1].inner); // the Inner was automatic
    RedetectOptions o;
    o.replaceManual = true;
    const RedetectResult replaced = mergeRedetection(old, found, o);
    it = byId(replaced.items, old[1].itemId);
    ASSERT_NE(it, nullptr);
    EXPECT_EQ(it->outer, found[1].outer);
    EXPECT_EQ(it->outerSource, BoundarySource::automatic);
    // the same detection again changes nothing, so nothing is reported changed
    const RedetectResult same = mergeRedetection(replaced.items, found);
    EXPECT_TRUE(same.changedIds.empty());
}

TEST(Redetect, PrintsNotFoundAgainAreReportedWithTheirDataOrKept) {
    std::vector<ItemRecord> old = firstDetection();
    addUserData(old[2]);
    old[0].library.rating = 2;
    // the third print is not found; a new one appears below the first
    const std::vector<DetectedItem> found = {detection(0, 0, 100, 150), detection(200, 0, 300, 150),
                                             detection(0, 300, 100, 450)};
    const RedetectResult r = mergeRedetection(old, found);
    ASSERT_EQ(r.removedIds, std::vector<std::string>{old[2].itemId});
    EXPECT_EQ(r.removedData.prints, 1);
    EXPECT_EQ(r.removedData.rated, 1);
    EXPECT_EQ(r.removedData.relinked, 1);
    EXPECT_EQ(r.removedData.exported, 1);
    EXPECT_EQ(r.removedData.finals, 1);
    EXPECT_TRUE(r.removedData.hasUserData());
    ASSERT_EQ(r.addedIds.size(), 1u);
    const ItemRecord* added = byId(r.items, r.addedIds[0]);
    ASSERT_NE(added, nullptr);
    // P03 was exported: its index stays taken so its export file names never point to the new print
    EXPECT_EQ(added->index, 4);
    EXPECT_EQ(added->label, "P04");
    EXPECT_EQ(byId(r.items, old[0].itemId)->library.rating, 2);

    RedetectOptions keep;
    keep.keepUnmatched = true;
    const RedetectResult k = mergeRedetection(old, found, keep);
    EXPECT_TRUE(k.removedIds.empty());
    EXPECT_EQ(k.items.size(), 4u);
    EXPECT_NE(byId(k.items, old[2].itemId), nullptr);
    EXPECT_EQ(byId(k.items, k.addedIds[0])->index, 4);
}

TEST(Redetect, NewIndexFillsTheGapOfAnUnexportedPrint) {
    std::vector<ItemRecord> old = firstDetection();
    const std::vector<DetectedItem> found = {detection(0, 0, 100, 150), detection(400, 0, 500, 150),
                                             detection(0, 300, 100, 450)};
    const RedetectResult r = mergeRedetection(old, found);
    ASSERT_EQ(r.addedIds.size(), 1u);
    EXPECT_EQ(byId(r.items, r.addedIds[0])->index, 2);
    EXPECT_FALSE(r.removedData.hasUserData());
    ASSERT_EQ(r.items.size(), 3u);
    EXPECT_EQ(r.items[0].index, 1);
    EXPECT_EQ(r.items[1].index, 2);
    EXPECT_EQ(r.items[2].index, 3);
}

TEST(Redetect, MatchingIsOneToOneAndDeterministic) {
    // one old print, two detections overlapping it equally (a split): the lower found index wins
    std::vector<ItemRecord> old;
    old.push_back(itemFromDetection(detection(0, 0, 200, 100), 1));
    const std::vector<DetectedItem> found = {detection(0, 0, 150, 100), detection(50, 0, 200, 100)};
    const RedetectPlan p = planRedetection(old, found);
    ASSERT_EQ(p.matched.size(), 1u);
    EXPECT_EQ(p.matched[0].foundIndex, 0u);
    EXPECT_EQ(p.unmatchedFound, std::vector<size_t>{1});
    // below the threshold nothing matches
    const std::vector<DetectedItem> far = {detection(150, 0, 350, 100)};
    const RedetectPlan q = planRedetection(old, far);
    EXPECT_TRUE(q.matched.empty());
    EXPECT_EQ(q.unmatchedOld, std::vector<size_t>{0});
    // the best overlap wins over input order
    std::vector<ItemRecord> two;
    two.push_back(itemFromDetection(detection(0, 0, 100, 100), 1));
    two.push_back(itemFromDetection(detection(10, 0, 110, 100), 2));
    const RedetectPlan b = planRedetection(two, {detection(10, 0, 110, 100)});
    ASSERT_EQ(b.matched.size(), 1u);
    EXPECT_EQ(b.matched[0].oldIndex, 1u);
}

// W-12 (#70, Windows acceptance): `reviewed` is a person's mark. Detection set it for every print at or above
// 0.6, so a "check recommended" print nobody looked at showed "建议检查 · 已复核" and a tick, and the export
// warning skipped it.
TEST(Redetect, DetectionNeverMarksAPrintReviewed) {
    for (const double c : {0.3, 0.7, 0.8, 0.95})
        EXPECT_FALSE(itemFromDetection(detection(0, 0, 100, 150, c), 1).reviewed) << "confidence " << c;
    // a print a person reviewed whose boundaries a new detection changes is no longer reviewed, however
    // confident the new detection is
    std::vector<ItemRecord> old = firstDetection();
    old[0].reviewed = true;
    const std::vector<DetectedItem> found = {detection(3, 2, 103, 152, 0.95), detection(200, 0, 300, 150),
                                             detection(400, 0, 500, 150)};
    const RedetectResult r = mergeRedetection(old, found);
    const ItemRecord* it = byId(r.items, old[0].itemId);
    ASSERT_NE(it, nullptr);
    EXPECT_FALSE(it->reviewed);
}

// M-10 (Mac acceptance r2): an upright that detection gave follows a new detection; the owner's Instax Mini
// scan kept the old detector's wrong 180° after Detect Again.
TEST(Redetect, AutomaticUprightFollowsTheNewDetection) {
    std::vector<ItemRecord> old = firstDetection();
    old[0].upright = 2; // what an older detector found (wrong), never turned by hand
    old[0].reviewed = true;
    std::vector<DetectedItem> found = {detection(0, 0, 100, 150), detection(200, 0, 300, 150),
                                       detection(400, 0, 500, 150)};
    found[0].upright = 0;
    const RedetectResult r = mergeRedetection(old, found);
    const ItemRecord* it = byId(r.items, old[0].itemId);
    ASSERT_NE(it, nullptr);
    EXPECT_EQ(it->upright, 0);
    // the boundaries are the same: only the turn changed, and it is reported (undo step, new thumbnail)
    EXPECT_NE(std::find(r.changedIds.begin(), r.changedIds.end(), old[0].itemId), r.changedIds.end());
    EXPECT_TRUE(it->reviewed); // a new upright alone keeps the review
}

// M-10: a turn by hand stays; "also replace what was edited by hand" replaces it and makes it automatic again
TEST(Redetect, UprightTurnedByHandIsKeptUnlessReplacementWasChosen) {
    std::vector<ItemRecord> old = firstDetection();
    old[1].upright = 1;
    old[1].uprightSource = UprightSource::manual;
    std::vector<DetectedItem> found = {detection(0, 0, 100, 150), detection(200, 0, 300, 150),
                                       detection(400, 0, 500, 150)};
    found[1].upright = 3;
    const RedetectResult kept = mergeRedetection(old, found);
    const ItemRecord* it = byId(kept.items, old[1].itemId);
    ASSERT_NE(it, nullptr);
    EXPECT_EQ(it->upright, 1);
    EXPECT_EQ(it->uprightSource, UprightSource::manual);
    EXPECT_EQ(std::find(kept.changedIds.begin(), kept.changedIds.end(), old[1].itemId),
              kept.changedIds.end());
    RedetectOptions o;
    o.replaceManual = true;
    const RedetectResult replaced = mergeRedetection(old, found, o);
    it = byId(replaced.items, old[1].itemId);
    ASSERT_NE(it, nullptr);
    EXPECT_EQ(it->upright, 3);
    EXPECT_EQ(it->uprightSource, UprightSource::automatic);
    EXPECT_NE(std::find(replaced.changedIds.begin(), replaced.changedIds.end(), old[1].itemId),
              replaced.changedIds.end());
    // a turn by hand is user data: counted with the hand-edited boundaries (the confirmation's check box)
    EXPECT_EQ(summarizeItemData(old[1]).manual, 1);
    EXPECT_TRUE(summarizeItemData(old[1]).hasUserData());
    EXPECT_EQ(summarizeItemData(old[0]).manual, 0);
}
