// Internal detection structures shared by stage A (detect.cpp) and stage B (refine.cpp).
#pragma once

#include "cv.hpp"
#include "fk/detection.hpp"
#include "pixel_ops.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>

namespace fk::detail {

/// Interleaved approximate CIELAB of the proxy (detection only; ADR-0003).
struct LabImage {
    int64_t w = 0, h = 0;
    std::vector<float> v;
    const float* at(int64_t x, int64_t y) const { return v.data() + (static_cast<size_t>(y) * w + x) * 3; }
};
LabImage toLab(const Proxy& p);
/// #112: true when the image's profile has a (near) linear tone curve: mid grey 0.5 lands above 0.65 in sRGB.
bool linearEncoded(const ImageInfo& info);
/// Linear light [0,1] → sRGB encoding.
inline float encodeSrgb(float v) {
    v = v < 0.f ? 0.f : (v > 1.f ? 1.f : v);
    return v <= 0.0031308f ? 12.92f * v : 1.055f * std::pow(v, 1.f / 2.4f) - 0.055f;
}
/// U091: for the few small functions that run tens of millions of times a file from loops in other functions.
/// The compilers leave such a function a call when it has several callers, whatever `inline` says.
#if defined(_MSC_VER)
#define FK_ALWAYS_INLINE __forceinline
#elif defined(__GNUC__) || defined(__clang__)
#define FK_ALWAYS_INLINE inline __attribute__((always_inline))
#else
#define FK_ALWAYS_INLINE inline
#endif

/// Bilinear sample with edge clamping. U091: in the header and always in line: the loops over the lines of a
/// print's side take tens of millions of samples a file.
FK_ALWAYS_INLINE void sampleLab(const LabImage& lab, Vec2 p, float out[3]) {
    const double x = std::clamp(p.x - 0.5, 0.0, static_cast<double>(lab.w - 1));
    const double y = std::clamp(p.y - 0.5, 0.0, static_cast<double>(lab.h - 1));
    const int64_t x0 = static_cast<int64_t>(x), y0 = static_cast<int64_t>(y);
    const int64_t x1 = std::min(x0 + 1, lab.w - 1), y1 = std::min(y0 + 1, lab.h - 1);
    const float fx = static_cast<float>(x - x0), fy = static_cast<float>(y - y0);
    const float *a = lab.at(x0, y0), *b = lab.at(x1, y0), *c = lab.at(x0, y1), *d = lab.at(x1, y1);
    for (int k = 0; k < 3; ++k)
        out[k] = (a[k] * (1 - fx) + b[k] * fx) * (1 - fy) + (c[k] * (1 - fx) + d[k] * fx) * fy;
}
inline float deltaE(const float* a, const float* b) {
    const float d0 = a[0] - b[0], d1 = a[1] - b[1], d2 = a[2] - b[2];
    return std::sqrt(d0 * d0 + d1 * d1 + d2 * d2);
}

/// U093: one row of a source (`width` pixels of `channels` samples, each `bytesPerSample` bytes in the
/// machine's order) added to the box sums of a proxy row: `sums` holds red, green and blue for every proxy
/// pixel, which covers `scale` source columns (the last one what is left). A grey source (one or two
/// channels) gives its value to all three; a fourth channel is not read. The sums are whole numbers, so they
/// are the numbers that buildProxy once added up as doubles, one sample at a time
/// (Proxy.BoxSumsAreTheOnesAddedSampleBySample).
void addRowToBoxSums(const uint8_t* row, int64_t width, int channels, int bytesPerSample, int64_t scale,
                     uint64_t* sums);

/// A background model's colour at proxy pixel (x, y) of a w × h proxy: one quadratic surface per Lab channel
/// (cv::evalPoly2) over the pixel centre's coordinates scaled to [−1, 1].
inline void surfacesAt(const std::array<std::array<double, 6>, 3>& poly, int64_t w, int64_t h, int64_t x,
                       int64_t y, float out[3]) {
    const double u = 2.0 * (x + 0.5) / w - 1.0, v = 2.0 * (y + 0.5) / h - 1.0;
    for (int c = 0; c < 3; ++c)
        out[c] = static_cast<float>(cv::evalPoly2(poly[c], u, v));
}
/// U083: the colour difference (deltaE) of every pixel of `lab` from the background surfaces `poly`, the
/// image stage A thresholds. The rows are computed on the detection threads; every value is the one of
/// deltaE(lab.at(x, y), surfacesAt(…, x, y)) (Detection.DistanceFromTheBackgroundIsTheOneOfEachPixel).
cv::ImageF distanceFromSurfaces(const LabImage& lab, const std::array<std::array<double, 6>, 3>& poly);

/// U083: the pixels further from the background than `thr` (strong) and than `thrWeak` (weak), 1 or 0. They
/// are the same for every resolution a file is tried at, so stage A makes them once: as bits, with
/// cv::bitsAbove (U096; Detection.StageAsMasksAsBitsAreTheBitsOfTheThresholdMasks).
void thresholdMasks(const cv::ImageF& dist, double thr, double thrWeak, cv::Mask& strong, cv::Mask& weak);

/// U096: Otsu's threshold of stage A: of the values of `dist`, none above 100, at the pixels with x + y even,
/// in 512 bins. The values are counted as they are read (Detection.StageAsOtsuIsTheOneOfTheCopiedValues).
double otsuOfEveryOtherPixel(const cv::ImageF& dist);

/// Tests: the background model of stage A (three surfaces over the image and the noise of the ground);
/// `maxGate` as for the narrow reading of the ground (U096:
/// Detection.TheBackgroundModelIsTheOneFittedFromLists).
struct BackgroundModel {
    std::array<std::array<double, 6>, 3> poly{};
    double noise = 1.0;
};
BackgroundModel backgroundModel(const LabImage& lab, double maxGate);

/// U083: the foreground of one pass from the two masks of stage A: the strong pixels opened by `rOpen`; the
/// weak ones closed by `rClose` and opened by `rWide`, of which the components holding a strong pixel stay;
/// closed by `rClose` again, holes filled. Pixel for pixel the mask of the earlier steps, which thresholded
/// the distances in every pass and numbered every weak component
/// (Detection.ForegroundOfAPassIsTheOneOfTheEarlierSteps). U091: the two masks come as bits and stay bits
/// until the result.
cv::Mask foregroundOfPass(const cv::BitMask& strong, const cv::BitMask& weak, int rOpen, int rClose,
                          int rWide);

/// U081: what the search for the picture's edges reads along one side of a print's rectangle `r` on the
/// proxy (`sideProfiles` in detect.cpp). Side 0 is the top of the rectangle, 1 its right, 2 its bottom, 3 its
/// left; `nAlong` samples lie at a0, a0 + 1, … (proxy px) along the side, on each of the lines at depth
/// band0 − 1, band0, …, band0 + nDepth inside it. For the depth band0 + i (i < nDepth), `frac[i]` is the
/// share of samples that differ from the frame colour `F` by more than `t`, and `grad[i]` the mean ΔE between
/// the lines one further in and one further out. Each sample is taken once
/// (Detection.EdgeLinesAreTheOnesOfTheSampleGrid).
struct EdgeLines {
    std::vector<double> frac, grad;
};
EdgeLines edgeLines(const LabImage& lab, const cv::RotRect& r, int side, double a0, int nAlong, double band0,
                    int nDepth, const float F[3], float t);

/// U074, for tests: a candidate cut of the coarse stage of the split search of touching prints (rank, axis
/// of the merged rectangle, position along it in proxy px, tilt in degrees, card excess of the worse part in
/// mm), and the stage itself: by the sweep the detection uses (`reference` false) and by the earlier search
/// that classified every point for every cut (`reference` true). The two must return the same cuts.
struct SplitCut {
    double key = 0;
    int axis = 0;
    double x = 0, phi = 0;
    double other = 0;
};
std::vector<SplitCut> splitCoarseCutsForTest(const std::vector<Vec2>& pts, double mmpp, bool reference);

/// #127/#131: one single-print guess of the measured search that would have ended it. `fit` is how far the
/// print's card and found picture area are from its film type's (0 = exact); `partLike` says the picture
/// area was placed from the type's layout, not found, so its fit rests on the card's shape alone.
struct TypeEnding {
    double fit = 1, dpi = 0, score = 0;
    bool partLike = false, weak = false;
    std::string type;
};
/// The ending the search keeps: among the ones whose picture area was found and that fit within 0.08 (all
/// endings if there is none), the one that fits its type best; an earlier one stays unless a later fits
/// clearly (0.01) better. `uncertain` is set when another film type fits within 0.03. `endings` is not empty.
const TypeEnding& pickTypeEnding(const std::vector<TypeEnding>& endings, bool& uncertain);

/// U075: how many resolution guesses of the measured search run at the same time: min(3, hardware threads −
/// 1), at least 1; or the count forced by setDetectThreads (benchmarks and tests; 0 = automatic). The result
/// of detectPrints does not depend on it (Detection.GuessesOnSeveralThreadsGiveTheSameResult).
int detectThreads();
void setDetectThreads(int n);

/// U075: the loop `for (i = 0; i < n; ++i) if (take(i, make(i))) break;` with up to `atOnce` calls of make
/// running at the same time. take runs on the calling thread, in the order of i, and its `true` ends the
/// loop as in the plain one: no later result is taken, the ones already made beyond it are dropped. So for a
/// make(i) that depends on i only, the outcome does not depend on `atOnce`
/// (Detection.GuessBatchesAreTakenInOrderAndEndWhereTheLoopEnds).
template <class Make, class Take> void inOrderAtOnce(size_t n, size_t atOnce, Make&& make, Take&& take) {
    using Made = std::invoke_result_t<Make&, size_t>;
    for (size_t next = 0; next < n;) {
        const size_t m = std::min(std::max<size_t>(1, atOnce), n - next);
        std::vector<std::optional<Made>> made(m);
        parallelFor(
            static_cast<int64_t>(m),
            [&](int64_t k) { made[static_cast<size_t>(k)].emplace(make(next + static_cast<size_t>(k))); },
            static_cast<int64_t>(m));
        for (size_t k = 0; k < m; ++k)
            if (take(next + k, std::move(*made[k]))) return;
        next += m;
    }
}

/// What stage A reads inside one card's rectangle: film type, orientation and picture area.
struct CardReading {
    std::string filmTypeId; ///< empty: no film type of this size
    int quarterTurns = 0;   ///< CW turns from upright to how the rectangle shows the card
    double typeScore = 0;   ///< chooseType's score, lower = better
    double innerConfidence = 0;
    Shape inner{}; ///< in the coordinates of `lab`
    std::vector<std::string> reasons;
    /// readCardStart only: the round film type that readCardRound has still to look for. Empty: the reading
    /// is complete.
    std::string roundTypeId;
};
/// `roundCell` (mm): how finely a round picture area in a patterned frame is looked for.
CardReading readCard(const LabImage& lab, const cv::RotRect& card, double mmpp, double roundCell = 0.5);

/// U088. readCard in two steps: all of it but the search for a round picture area in a patterned frame, and
/// that search, which runs only for a print whose picture area was not found by its frame colour and then
/// takes most of the reading's time. It can change the film type (to `roundTypeId`), the turn, the picture
/// area, its confidence and the reasons, never `typeScore`. Both steps give what readCard gives
/// (Detection.ACardReadInTwoStepsIsTheCardReadAtOnce).
CardReading readCardStart(const LabImage& lab, const cv::RotRect& card, double mmpp);
void readCardRound(const LabImage& lab, const cv::RotRect& card, double mmpp, double roundCell,
                   CardReading& reading);
/// How many of these searches have run in this process (tests and benchmarks).
uint64_t roundSearches();
/// Whether a print at an angle gets the search only for the reading that is taken (the default), or for
/// every reading as before U088. The result is the same (Detection.RoundSearchOnlyWhereNeededGivesTheSame).
bool roundSearchWhenNeeded();
void setRoundSearchWhenNeeded(bool on);

/// Four-sided outlines of card-like things in a photo (proxy px): the parts of `foreground` and the bright
/// or dark parts of `lab` (`dist`: ΔE from the background, `thr` its threshold) whose hull is a quadrilateral
/// that they fill. `pictures` receives what such a
/// part encloses: the outlines of possible picture areas.
std::vector<Quad> cardOutlines(const LabImage& lab, const cv::ImageF& dist, double thr,
                               const cv::Mask& foreground, std::vector<Quad>& pictures);

/// U157: whether one thing darker than what runs around it, shaped like a picture, covers 45 % of the photo
/// or more, which leaves no room for a second print. Read on a copy of at most 400 px: a few milliseconds.
bool onePictureCoversMost(const LabImage& lab);

/// Whether the outline of `it` lies around two or more of the prints `others` that are at least `sure`.
bool holdsSeveralPrints(const DetectedItem& it, const std::vector<DetectedItem>& others, double sure);

/// Prints in a photo (DetectParams::perspective): each outline is refined at full resolution, its perspective
/// removed, and film type and picture area are read in the straightened card. Prints whose opposite sides
/// differ by 1° or more get the reason "perspective". A print whose picture is complete but whose card is not
/// gets "frame_cut_off"; one whose picture is cut by the photo's border is not returned.
Result<std::vector<DetectedItem>> detectTilted(ImageSource& src, const LabImage& lab, const cv::ImageF& dist,
                                               double thr, const cv::Mask& foreground, int proxyScale,
                                               const DetectParams& params, const CancelToken& cancel);

/// Reads film type, turn and picture area of `items` again inside their outlines, which stay. An item that
/// cannot be read is left out. `asGiven`: each is read as the film type it has.
Status readPicturesAgain(ImageSource& src, const LabImage& lab, int proxyScale, const DetectParams& params,
                         std::vector<DetectedItem>& items, const CancelToken& cancel, bool asGiven = false);
constexpr double kPictureSizeOff = 0.08;
/// Whether both sides of the picture found are within `off` of the film type's (true when there is none).
bool pictureOfItsTypesSize(const DetectedItem& it, double off = kPictureSizeOff);
/// U112 (#180): whether opposite sides of the picture found are equally long to `off` (true for a round one).
bool pictureIsARectangle(const DetectedItem& it, double off = 0.03);
/// U112 (#180): the film type of a card that runs out of the file (`frame_cut_off`) in a file of a known
/// resolution. What is left of a card is no larger than its type: where it is, the type whose picture has the
/// size of the one found (to 6 %) takes its place; without one nothing changes.
void typeOfACutCard(DetectedItem& it, double dpi);

/// Without a resolution, card sizes of nearly the same shape are told apart by where the picture sits in the
/// card, once both are measured: another film type whose layout fits clearly better replaces the one found
/// first (#145). Where two fit almost equally well, the print says so and is less sure.
/// `within`: how badly the type taken may fit (mm); it must be 1 mm better than the next, 3 mm when it does
/// not fit well (2 mm). `inPhoto`: also compare with the margins measured on phone photos.
void typeByLayout(DetectedItem& it, SizeI photo, double within = 3.0, bool inPhoto = true);
/// U114 (#167): how the margins around a print's picture compare with a film type's, in mm at the scale that
/// the picture's size gives. Cropping a file makes a margin narrower, never wider.
struct MarginFit {
    double widerMm = 0;    ///< the most by which a margin is wider than the type's (negative: none is)
    double narrowerMm = 0; ///< the most by which one is narrower
    double pxPerMm = 0;    ///< 0: the picture has not the type's shape (3.5 %)
    std::array<double, 4> moreMm{}; ///< each side's margin (left, top, right, bottom) less the type's
    size_t turns = 0;               ///< quarter turns clockwise from upright at which it fits best
};
MarginFit marginFit(const DetectedItem& it, const FilmType& t);
/// U114 (#167): one print that fills a file of unknown resolution, its picture found: when a margin is wider
/// than its film type's, and another type has all of them as wide or wider, the print is of that type, with a
/// few millimetres cropped off. Returns the resolution as that type, or nothing when the type stays.
std::optional<double> typeByMargins(DetectedItem& it, SizeI photo);
/// U120 (#167): one print that fills a file of unknown resolution, its picture found. A Polaroid 600's
/// picture is 76.8 mm wide and 78.9 mm high (the maker's sizes; the type table has the older 79 x 79), an
/// Instax Square's is a square. A picture of that shape in margins no wider than a Polaroid's is a
/// Polaroid's, whatever is cropped off the card. Returns the resolution as that type (0: it was of that type
/// already), or nothing when the shape does not say so.
std::optional<double> typeByPictureShape(DetectedItem& it);
/// U122 (#167): the same print as a Polaroid 600 with a square picture whose margins are not a whole
/// Polaroid's: not sure (0.70), and an Instax Square where as that type the sides are cropped more alike.
/// (The data sheet of Polaroid's older film gives 79 x 79 mm: a square alone does not settle it.) Returns the
/// resolution as an Instax Square, or nothing when the type stays.
std::optional<double> typeByASquarePicture(DetectedItem& it);
/// U120: an Instax Square whose picture is more than 2 % off a square is not sure (0.70): its type or one
/// side of its picture is wrong.
void doubtASquareWithoutASquarePicture(DetectedItem& it);
/// U127 (#167): a print that is the whole file (`print_fills_scan`) and whose picture's box has not the shape
/// of its film type's picture (4 % off; for a Polaroid 600, whose real pictures are 2 to 3 % higher than
/// wide, wider than high by 1.2 % or higher by 5.5 %) is not sure (0.70, `inner_asymmetric`): a side of that
/// box is wrong, or the type.
void doubtAPictureOfAnotherShape(DetectedItem& it);
/// U117: how far the picture's sides are from the ratio of the type's (log); -1: nothing to compare.
double pictureShapeOff(const DetectedItem& it);
/// typeByLayout's measure for every film type with a rectangular picture whose shape the print's outline can
/// have: how far the outline and the picture's place are from that type's (mm), and the quarter turns at
/// which they are nearest. Empty when the print cannot be measured.
struct LayoutOff {
    const FilmType* type = nullptr;
    double off = 0;
    int quarterTurns = 0;
};
std::vector<LayoutOff> layoutOffs(const DetectedItem& it, SizeI photo, bool inPhoto);
/// Equally large prints of one photo (sides within 8 %, 15 % from an unsure one to a sure one) with different
/// film types take the type whose layout fits all of them best; one that changes is unsure of its type (0.7).
void oneTypeForOneSize(std::vector<DetectedItem>& items, SizeI photo);
/// U124 (#145): prints on one table lie in one plane, so the prints whose types are known give the size of
/// every other one in millimetres, at any angle.
struct OnTheTable {
    size_t item = 0;
    /// The type whose size the outline has, the one it was given if that fits. None: it has no type's size.
    const FilmType* type = nullptr;
    bool onItsSide = false;   ///< whether the card's width lies along the outline's second side
    bool picture = false;     ///< the outline has the size of that type's picture, not of its card
    std::optional<Quad> card; ///< then the card around it, lying the same way up as the others
    int upright = 0;          ///< and how it lies
    double offMm = 0;         ///< how far its corners are from that size, on average
    size_t types = 0;         ///< how many film types have this size
    bool scaleSure = false;   ///< the others are of different sizes, which only the right types explain
};
/// One entry for every print whose size is clearly that of one card or picture, or clearly not that of the
/// type it was given; at least two others whose types agree must be there. Not for those others, unless their
/// type is in doubt.
std::vector<OnTheTable> sizesOnTheTable(const std::vector<DetectedItem>& items, SizeI photo);
/// U143 (#144): how far the corners of two prints are, in mm and on average, from the sizes of their types
/// when both lie on one table. Nothing when they cannot.
std::optional<double> offOnOneTable(const DetectedItem& a, const DetectedItem& b, SizeI photo);

/// A row of pixels across an edge that the refinement reads: `count` positions, the k-th at
/// `base + n * (first + k)`.
struct ProfileSpan {
    Vec2 base{}, n{};
    int first = 0, count = 0;
};
/// The pixel of the scan for a position, and whether the position itself lies outside the scan (it then
/// stands for the nearest pixel of the scan).
struct SpanPixel {
    int64_t x = 0, y = 0;
    bool outside = false;
};
SpanPixel pixelOf(const ProfileSpan& span, int k, const ImageInfo& info);
/// The source's own numbers at every position of the spans, three for each (of a grey source the first one
/// only, the other two stay 0; an 8-bit number as it is), the spans one after the other. One pass through
/// the rows of the source, in bands of 64 rows from each first row that is needed, several bands at a time
/// where the source allows. U090: the pass kept a sorted list of all pixels and a converted value for each,
/// 44 bytes a position (141 MB for the 20 outlines of a 1200 dpi flatbed scan with the perspective option
/// on); the six bytes here are converted when a line is analysed, and nothing is sorted.
Status readSpans(ImageSource& src, const std::vector<ProfileSpan>& spans, std::vector<uint16_t>& values,
                 const CancelToken& cancel, const ProgressFn& progress);
/// A position of a span as the analysis of an edge reads it.
struct ProfileSample {
    float v[3];           ///< sRGB-encoded, 0..1 (a grey source: three times its value)
    float tau;            ///< projection of the pixel centre on the span's `n`, relative to `base`
    bool outside = false; ///< the position lies outside the scan (the value repeats the border pixel)
};
/// The samples of a span from the numbers that readSpans gave for it (three a position). `linear`: what
/// linearEncoded says of the source (it opens the profile, so it is asked once for all spans).
void samplesOfSpan(const ProfileSpan& span, const uint16_t* numbers, const ImageInfo& info, bool linear,
                   std::vector<ProfileSample>& out);
/// U116 (#180): beside a pale card the shade on a lighter lid can be as light as the paper, and only its hue
/// tells it: it is the lid's, for a shade darkens and does not colour. `edge` is the end of the paper by
/// lightness on a profile across a side (positions grow towards the paper), `paper` the paper's colour. Where
/// everything from there inwards to some position has a hue nearer to the lid's than to the paper's, the
/// paper ends at that position. Returns `edge` when nothing says so.
double endOfThePapersHue(const ProfileSample* s, int n, double edge, const std::array<double, 3>& paper);

/// U156: between the paper and a lid lighter than it lies a thin dark line, where the paper's edge casts its
/// shade. The end of the paper at the darkest sample within `reach` of position `near` on a profile across a
/// side, where that one is darker than the paper inside it and the samples from there out to `edge`, the end
/// found so far, rise like a shade; otherwise, and where the paper goes on behind a dark line, `edge`.
double endAtTheDarkLine(const ProfileSample* s, int n, double edge, double near, double reach, double pxPerMm,
                        const std::array<double, 3>& paper);

/// The line through two of up to 40 of the points `near` (every k-th of them, at least 0.3 `len` apart and
/// within 26° of `side`) that has the most points within 1.5 px; of lines with as many, the first; `side`
/// where there is none. For the sides of a card's outline in a photo (U089: the count of a line ends as soon
/// as it cannot be the most).
Line lineThroughMost(const std::vector<Vec2>& near, const Line& side, double len);

struct RefineStats {
    double validFraction = 0; ///< fraction of outer profile lines with a detectable edge
    double contrast = 0;      ///< median paper/background distance divided by noise
    double residualSigma = 0; ///< robust spread of edge points around the fitted lines (px)
    int sidesLocked = 0;      ///< sides abutting a neighbour or the scan border (kept at the proxy estimate)
    bool measured = false;    ///< at least one outer side was measured (stats above are meaningful)
    int sidesKept = 0;        ///< sides that could not be refined (proxy estimate kept)
    std::array<bool, 4> sideMeasured{}; ///< outer side s was fitted to measured edge points
    double innerValidFraction = 0;
    /// An outer side that was measured: its fitted line, the spread of its points, the part of its profiles
    /// that saw an edge, and the part that began so far out that they hardly reached the paper (U155).
    struct Side {
        Line line{};
        double sigma = 0, seen = 0, beganFarOut = 0;
        double shift = 0;     ///< how far out (px) points beyond the line moved the side
        double innerStep = 0; ///< how far inside the line (px) the innermost sixth of the points begins
    };
    std::array<Side, 4> side{};
    Shape outside{}; ///< with `onTheEdge`: the outline outside all its edge points
};

/// Tests: whether the search for one card (a sharp print on a blurred ground, a bright card on a dark one)
/// remembers for a stage A that a finder found no card, and does not look again (U095; on by default).
void setCardSearchReuse(bool on);
/// Runs of that search's two finders and of its passes, and the cards each finder found, since the start of
/// the process (tests).
struct CardSearchWork {
    uint64_t sharp = 0, bright = 0, passes = 0, sharpFound = 0, brightFound = 0;
};
CardSearchWork cardSearchWork();

/// U100: whether the readings of one proxy share what stage A makes of it whatever the reading (the Lab
/// image, the ground's models) and the checks at the outlines' scale share one stage A. On by default; off
/// makes each of them again as before (tests: the results must be the same).
void setGroundReuse(bool on);
/// What stage A has made since the start of the process (tests): Lab images, models of the ground, and
/// stage A's themselves.
struct GroundWork {
    uint64_t labs = 0, models = 0, stages = 0;
};
GroundWork groundWork();

/// What the reading `d` of a scan shows, for comparing it with the reading `against` of the same scan (U101):
/// the summed confidence of its prints of a film type (things without a visible frame or of no card's size
/// and a print that fills the file do not count), less the halves of a print split by guess
/// (`touching_split`) where `against` shows one such print, not split itself, over two or more of them
/// (their centres inside its outline). One half found again as a print takes nothing from the other half.
double evidenceAgainst(const DetectionResult& d, const DetectionResult& against);

/// U111: whether two results show the same things in the same order: film types, confidences, and boxes to
/// 1 % of their size.
bool showsTheSame(const DetectionResult& a, const DetectionResult& b);
/// U111 (#167): whether the finished result `d` of a file read again is taken before `than`: its evidence is
/// at least 0.2 more, and where `than` shows a print that counts, `d` shows something too. One print that
/// fills the file gives way to several things only, whose evidence is 0.2 above its confidence.
bool showsMoreAndLosesNothing(const DetectionResult& d, const DetectionResult& than);
/// U152 (#202): puts the prints of the reading `left` back into `taken` where that one has only a thing of no
/// film type (a print that grew together with the marks around it).
void keepPrintsGoneInAThing(DetectionResult& taken, const DetectionResult& left);

/// U104 (#180): the resolution tag of a file whose tag is not trusted (`dpiTagTrusted`) when it still says
/// something, else 0. Phones, chat programs and many exports write 72 or 96 whatever the picture is; any
/// other tag at which the file is a flatbed's size (60 to 450 mm) was most likely carried along when a scan
/// was made smaller, as a preview program does that divides the tag with the pixels.
double tellingTag(const ImageInfo& info);

/// U104 (#180): what such a tag says when two guesses of the measured resolution are compared. A guess
/// within 10 % of the tag that shows a print of a film type lying whole in the scan is near it; a guess
/// further from the tag goes before a near one only when its whole prints sum to 0.25 more (one print more
/// that is sure instead of placed). `whole`: the summed confidence of a guess's prints that count as evidence
/// and do not touch the scan's border (what the border cuts has the size of what is left of it).
/// Returns +1 when the new guess is taken whatever its score, -1 when it is not, 0 when the scores decide.
int tagBetweenGuesses(double tagDpi, double bestDpi, double bestWhole, double dpi, double whole);

/// U106 (#180): whether a picture's edge may lie one pixel of the proxy beyond the window of its margin: the
/// resolution is a guess, and more than one of the `things` found is judged by it. With one print alone
/// nothing refutes a wrong guess: a lone Instax Square cut at the top became a Polaroid 600 at 80 instead of
/// 100 dpi.
bool scaleIsGuessed(const ImageInfo& info, size_t things);

/// #131, #180: the film types of a scan's prints, decided by where all their pictures sit (without a trusted
/// resolution); what the scan's border cuts and shows no picture has no say (U101) and gets the others' type.
void typesTogether(DetectionResult& r, const ImageInfo& info);

/// U104 (#180): a result read more than 20 % from the file's telling tag `tagDpi` that shows no print of a
/// film type lying whole in the scan and sure (0.8): its film types are at most 0.7 with
/// `film_type_uncertain`. The file read as one print, or prints that the border cuts, do not outweigh a tag.
void doubtTypesFarFromTheTag(DetectionResult& r, double tagDpi);

/// U104: whether `dpi` is more than 20 % from the telling tag `tagDpi` (false without one).
bool farFromTheTag(double tagDpi, double dpi);

/// #141: whether `t`, found at an angle, is the picture of the flat reading `flat` and no print. U121: not
/// where that is the whole file, unsure, and `t` is sure with a picture of its own.
bool isThePictureOf(const DetectedItem& t, const DetectedItem& flat, SizeI file);
/// U113 (#180): leaves out what the search at an angle found at the file's border where the search for
/// rectangles found a sure print inside the file that is a little smaller: the strip of ground between the
/// print and the border was taken for a part of the card.
void dropCardsLargerThanTheFlatPrint(std::vector<DetectedItem>& atAnAngle,
                                     const std::vector<DetectedItem>& flat, SizeI file);

/// #143, #158: takes out what would be a print far smaller than the sure ones (0.6) beside it: more than 2.5
/// times smaller than two or more of them, or, below 0.5, more than 4 times smaller than a single one.
/// (U105: the thing itself is not one of the two.)
void dropFarTooSmall(std::vector<DetectedItem>& items);

/// U105 (#144): the outlines of the readings at an angle in which no picture was found (it was placed by
/// the film type, `inner_prior_fallback`).
std::vector<Shape> readWithoutAPicture(const std::vector<DetectedItem>& atAnAngle);

/// Puts the cards of the search at any angle in the place of the prints they overlap, each when it is the
/// better reading of all of them; `tagged`: the file's resolution is trusted. U137 (#167): a print that is
/// the very picture of such a card gives way, however sure it is.
void takeCardsAtAnAngle(std::vector<DetectedItem>& items, std::vector<DetectedItem>&& cards, bool tagged);
/// U141 (#167): when all that is left covers less than 4 % of the file and nothing is sure, the file is the
/// print again if the search for upright cards took it for one; otherwise the small things are hints. (The
/// same is asked before the two searches are merged; there a larger card that did not stay spoke for the
/// small ones.)
void doubtWhatIsLeftAlone(std::vector<DetectedItem>& items, const std::vector<DetectedItem>& upright,
                          SizeI file);

/// U105 (#144): takes out the things of no film type that lie where the search at an angle found no picture
/// either (`noPicture`, from readWithoutAPicture): a part of something, as the dark half of the picture of
/// a card that runs out of the photo. Kept: a file read as one thing, a picture seen without its frame
/// (`frame_not_visible`), and what the search at an angle returned itself.
void dropThingsWithoutAPicture(std::vector<DetectedItem>& items, const std::vector<Shape>& noPicture);

/// #183: takes out what is a part of a card's picture: a thing of a film type, unsure and with its picture
/// only placed, whose centre lies in the picture of a clearly larger card among `cards` (what the search at
/// an angle found) that is seen straight on with its picture found. Such cards then take its place and that
/// of the unsure things they overlap.
/// U126 (#115, #116): the cards are also taken when `items` holds nothing at 0.5 or more, unless one of them
/// is seen at an angle (that needs the perspective correction); a thing of no print's size
/// (`size_implausible`) counts as such a part; and a print whose type is in doubt takes the type of a card
/// with the same outline that is sure of it. False: `items` is unchanged.
/// U154: an unsure print that is the whole file gives way to two such cards or more in it, and with `leftOut`
/// (the search saw things that it took for no print) the cards that lie free are added.
bool replacePartsOfPictures(std::vector<DetectedItem>& items, const std::vector<DetectedItem>& cards,
                            bool leftOut = false);

/// U154: of several prints at a measured resolution, one whose picture was only placed and whose shape
/// another film type has as well is not sure of its type, unless a print of the file shows its picture at the
/// same resolution: three Polaroid 600 were Instax Squares at 0.90.
void doubtTypesWithoutAPicture(std::vector<DetectedItem>& items);

/// #183: the box around a picture seen without its frame (`frame_not_visible`) is that picture and the widest
/// frame there is, which may lie outside the scan: a side with an end outside becomes the scan's border.
void keepHintsInsideTheScan(std::vector<DetectedItem>& items, SizeI scan);

/// The resolution guesses whose results the measurement of a scan's resolution has looked at since the start
/// of the process (tests; #178: a guess that leaves a rectangle of a card's shape as no card holds the
/// search open, which shows in this count).
uint64_t guessesTaken();

/// Gaussian blur approximated by three passes of a box mean along x and along y, edges clamped; the box is
/// 2r + 1 wide with r = max(1, round((sqrt(4 sigma² + 1) - 1) / 2)).
void blurApprox(cv::ImageF& im, double sigma);

/// Whether the pixels of the proxy differ from their neighbours nearly everywhere: grain or sensor noise that
/// no reduction has averaged out (a small file). Of the pairs of neighbours looked at (every second pair of
/// every third row), more than half differ by more than 1 of 255 then, taken as the mean over the channels.
bool grainy(const Proxy& proxy);
/// The proxy averaged over 3 x 3 pixels, twice (cv::average3x3Twice).
Proxy smoothed(const Proxy& proxy);

/// Stage B: refines outer quads (containment by construction) and inner shapes of all items in one
/// increasing-row pass over the source.
/// `reachMm`: search at most this far on each side of a line (0: a fixed number of pixels, which on a print
/// of a few hundred pixels reaches past its paper margin). `locked[i][s]`: outer side s of item i abuts other
/// material (a touching neighbour); it is not refined inward (no background to measure against) and keeps its
/// proxy estimate plus the safety margin. `keepUnmeasured`: a side that cannot be measured stays exactly
/// where it starts (no outward proxy step, no safety margin); snapping uses it, so repeated passes do not
/// push such a side out (#119). `onTheEdge`: a side lies along its edge points instead of outside all of
/// them: in a photo, a shadow beside the card or paper that does not lie flat would push it out (#150).
/// `picture` false: the outline only. No line of the picture area is read; the area, its confidence and
/// `innerValidFraction` stay as they are, and all else is what it is with them.
/// U097: an outer line's profile is analysed once, and once more only where the scan's border cuts it off and
/// the print's contrast is known, since no other profile reads that contrast; up to detectThreads() items
/// are analysed at the same time. The result does not depend on either
/// (Detection.AnOutlineIsRefinedTheSameWithEveryLineAnalysedTwice).
Status refineItems(ImageSource& src, std::vector<DetectedItem>& items, double dpi, int proxyScale,
                   double safetyPx, std::vector<RefineStats>& stats, const CancelToken& cancel,
                   const ProgressFn& progress, const std::vector<std::array<bool, 4>>* locked = nullptr,
                   bool keepUnmeasured = false, double reachMm = 0, bool onTheEdge = false,
                   bool picture = true);

/// How far the profiles of the outer sides reach from where a side is thought to be (U155). Without it: a few
/// pixels of the proxy to both sides, and 2 mm further in.
struct ProfileSpanMm {
    double out = 0, in = 0;
};
/// The same for items of different sizes in one photo (prints nearer to and further from a phone's camera):
/// `dpiOfItem[i]` is the resolution of item i. One pass over the source, and each item's result is the one
/// of a call with that item's resolution alone.
Status refineItems(ImageSource& src, std::vector<DetectedItem>& items, const std::vector<double>& dpiOfItem,
                   int proxyScale, double safetyPx, std::vector<RefineStats>& stats,
                   const CancelToken& cancel, const ProgressFn& progress,
                   const std::vector<std::array<bool, 4>>* locked = nullptr, bool keepUnmeasured = false,
                   double reachMm = 0, bool onTheEdge = false, bool picture = true,
                   const ProfileSpanMm* span = nullptr);

/// Tests: refineItems works as before U097. It finds the lines of an item's side by going through all lines,
/// and analyses every outer line a second time. Off by default.
void setRefineAsBefore(bool on);
/// The outer lines that refineItems has analysed since the start of the process, and how many of them it
/// analysed a second time (tests).
struct RefineWork {
    uint64_t outerLines = 0, again = 0;
};
RefineWork refineWork();

/// refineItems for the prints of a photo taken at an angle, which differ in size: each group of similar size
/// (within 1.3) with the resolution of its largest print, since a search as wide as the largest outline needs
/// reaches the neighbours of a small one; a side lies along its edge points (`onTheEdge`). A photo that
/// `src` holds decoded (a JPEG, a TIFF that fits its cache) is read group by group, which costs nothing and
/// keeps only one group's samples in memory. Any other file would be decoded once per group: there all
/// groups share one pass. The results are the same.
Status refineBySize(ImageSource& src, std::vector<DetectedItem>& items, int proxyScale, double safetyPx,
                    std::vector<RefineStats>& stats, const CancelToken& cancel);

/// How wide a margin is on each side of a file: top, right, bottom, left; proxy px.
using EvenMargin = std::array<int64_t, 4>;
/// U125 (#131): the margin of one even colour around the file, as an editor adds it. Averaged along a side, a
/// step of less than one level shows, where no single pixel tells the margin from white paper. Three sides
/// must show it; one whose paper has nearly the margin's colour is as wide as those that show it well. When
/// one side is wider than three equal ones, a second answer has it as wide as these. Empty: the file has no
/// such margin. `plainOnly` (U131): only a margin whose every end is a step of 6 levels or more that runs
/// straight along its side.
std::vector<EvenMargin> evenMargins(const Proxy& p, bool plainOnly = false);
/// U134 (#131): the margin whose pixels all have exactly one value, on one side or more: an editor's, never a
/// scan's, whose paper has a grain. It ends where the pixels leave that value, also when the paper is as
/// bright as the margin. None for white of 255 (paper that is brighter than the scanner reads) and black.
/// U139: a second answer where the first took a strong step for the picture's side (it may be a dark card's).
std::vector<EvenMargin> flatMargin(const Proxy& p);

/// U140 (#144): whether a gap runs through the file from one side to the other, 1 % wide or more, between two
/// sides that both cut through something: a scan of several prints, cropped between them, not one print.
bool hasAGapAcross(const Proxy& p);

/// U142 (#144): whether two of the file's sides or more are of one colour each, as a print's paper is. A
/// print cropped at one side, or at two, still has two such sides; a photo with a table around the prints has
/// none.
bool hasPaperAtItsSides(const Proxy& p);

/// A part of a scan, read as a file of its own.
class PartOfScan final : public ImageSource {
  public:
    PartOfScan(ImageSource& whole, int64_t x0, int64_t y0, int64_t width, int64_t height);
    const ImageInfo& info() const override { return info_; }
    const MetadataSet& metadata() const override { return whole_.metadata(); }
    Status readRows(int64_t y0, int64_t rows, int64_t x0, int64_t width, uint8_t* dst,
                    size_t dstStride) override;

  private:
    ImageSource& whole_;
    ImageInfo info_;
    int64_t x0_, y0_;
};
/// The proxy of the part of `part` (scan px) that begins at proxy pixel x0, y0.
Proxy partOf(const Proxy& p, int64_t x0, int64_t y0, SizeI part);

} // namespace fk::detail
