// RFC-0005 / PRD F05 export tests.
#include <gtest/gtest.h>

#include "file_safety.hpp"
#include "fk/color.hpp"
#include "fk/export.hpp"
#include "fk/glare.hpp"
#include "fk/hash.hpp"
#include "fk/metadata.hpp"
#include "sink_base.hpp"
#include "support/test_support.hpp"

#include <tiffio.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <numbers>

using namespace fk;
using fk::test::TempDir;

namespace {

struct Scan {
    TempDir dir;
    std::filesystem::path path;
    ImageBuffer img;
};

std::unique_ptr<Scan> makeScan(int ch, int bits, int compression = COMPRESSION_LZW, double dpi = 800,
                               std::vector<uint8_t> icc = Profile::adobeRGB1998().icc()) {
    auto s = std::make_unique<Scan>();
    s->img = fk::test::makePatternImage(320, 240, ch, bits, 5);
    fk::test::TestTiffOptions o;
    o.compression = compression;
    o.predictor = compression == COMPRESSION_LZW ? 2 : 1;
    o.dpi = dpi;
    if (ch >= 3) o.icc = std::move(icc);
    s->path = s->dir / "scan.tif";
    fk::test::writeTestTiff(s->path, s->img, o);
    return s;
}

ExportRequest cropRequest(const std::filesystem::path& out, double x0, double y0, double x1, double y1) {
    ExportRequest r;
    r.region = Shape::fromQuad(rectQuad(x0, y0, x1, y1));
    r.frame = r.region.quad;
    r.mode = GeometryMode::pixel_crop;
    r.output = out;
    r.write.format = FileFormat::tiff;
    r.write.compression = Compression::lzw;
    r.write.bits = 0; // = source
    r.ids = XmpIds{"proj", "scan", "item", "ev1", "inst", 1, "P01", "image_area"};
    return r;
}

} // namespace

TEST(Export, PixelCropIsBitExactAllDepths) {
    for (int bits : {8, 16})
        for (int ch : {1, 3, 4}) {
            auto s = makeScan(ch, bits);
            auto src = openTiff(s->path);
            ASSERT_TRUE(src.ok());
            const auto out = s->dir / "crop.tif";
            auto rep = exportRegion(**src, cropRequest(out, 10.2, 20.7, 150.0, 199.9), {}, {});
            ASSERT_TRUE(rep.ok()) << rep.error().message << " " << rep.error().detail;
            EXPECT_TRUE(rep->frameBitExact);
            EXPECT_FALSE(rep->resampled);
            EXPECT_EQ(rep->size, (SizeI{140, 180}));
            auto back = readImageFile(out);
            ASSERT_TRUE(back.ok());
            for (int64_t y = 0; y < 180; ++y)
                ASSERT_EQ(0, std::memcmp(back->row(y), s->img.row(20 + y) + 10 * s->img.bytesPerPixel(),
                                         140 * s->img.bytesPerPixel()))
                    << "bits=" << bits << " ch=" << ch << " y=" << y;
        }
}

// RFC-0019: light added to a textured picture is mostly taken out, the frame around it keeps its pixels
TEST(Export, ReducesReflectedLightInsideThePictureOnly) {
    TempDir dir;
    auto made = ImageBuffer::create(640, 640, 3, 16);
    ASSERT_TRUE(made.ok());
    ImageBuffer clean = std::move(*made);
    ImageBuffer lit = std::move(*ImageBuffer::create(640, 640, 3, 16));
    const auto value = [](const ImageBuffer& im, int64_t x, int64_t y, int c) {
        uint16_t v;
        std::memcpy(&v, im.row(y) + (x * 3 + c) * 2, 2);
        return v / 65535.0;
    };
    const auto inside = [](int64_t x, int64_t y) { return x >= 70 && x < 570 && y >= 70 && y < 570; };
    for (int64_t y = 0; y < 640; ++y)
        for (int64_t x = 0; x < 640; ++x) {
            const bool dark = ((x / 9) + (y / 9)) % 2 == 0;
            const double light =
                inside(x, y)
                    ? 0.3 * std::exp(-(std::pow((x - 400) / 110.0, 2) + std::pow((y - 250) / 110.0, 2)))
                    : 0;
            for (int c = 0; c < 3; ++c) {
                const double v = inside(x, y) ? (dark ? 0.12 : 0.62) + 0.03 * c : 0.9;
                const auto put = [&](ImageBuffer& im, double to) {
                    const auto t = static_cast<uint16_t>(std::lround(to * 65535));
                    std::memcpy(im.row(y) + (x * 3 + c) * 2, &t, 2);
                };
                put(clean, v);
                put(lit, std::pow(std::min(1.0, std::pow(v, 2.2) + light), 1 / 2.2));
            }
        }
    const Shape picture = Shape::fromQuad(rectQuad(70, 70, 570, 570));
    GlareMarks marks;
    const auto exported = [&](const ImageBuffer& im, const char* name) {
        const auto scan = dir / (std::string(name) + ".tif");
        fk::test::writeTestTiff(scan, im, {});
        auto src = openTiff(scan);
        EXPECT_TRUE(src.ok());
        ExportRequest r = cropRequest(dir / (std::string(name) + "-out.tif"), 0, 0, 640, 640);
        r.reduceGlareIn = picture;
        r.glareMarks = marks;
        auto rep = exportRegion(**src, r, {}, {});
        EXPECT_TRUE(rep.ok());
        return std::make_pair(*rep, std::move(*readImageFile(r.output)));
    };
    const auto [report, better] = exported(lit, "lit");
    EXPECT_FALSE(report.frameBitExact);
    double before = 0, after = 0;
    for (int64_t y = 0; y < 640; ++y)
        for (int64_t x = 0; x < 640; ++x)
            for (int c = 0; c < 3; ++c) {
                if (!inside(x, y)) {
                    ASSERT_EQ(value(better, x, y, c), value(lit, x, y, c)) << x << "," << y;
                    continue;
                }
                before += std::abs(value(lit, x, y, c) - value(clean, x, y, c));
                after += std::abs(value(better, x, y, c) - value(clean, x, y, c));
            }
    EXPECT_LT(after, 0.75 * before);

    // marked by the user: more of it goes, and only the marked place changes
    marks.places = {{{400, 250}, 190, 190, 0}};
    const auto [marked, best] = exported(lit, "marked");
    EXPECT_FALSE(marked.frameBitExact);
    double left = 0;
    for (int64_t y = 0; y < 640; ++y)
        for (int64_t x = 0; x < 640; ++x)
            for (int c = 0; c < 3; ++c) {
                if (std::hypot(x + 0.5 - 400, y + 0.5 - 250) > 200) { // one cell (8 px) of the light's grid
                    ASSERT_EQ(value(best, x, y, c), value(lit, x, y, c)) << x << "," << y;
                }
                if (inside(x, y)) left += std::abs(value(best, x, y, c) - value(clean, x, y, c));
            }
    EXPECT_LT(left, 0.65 * before);
    // a mark on another print, or over all of this one, changes nothing
    for (const Ellipse& e : {Ellipse{{2000, 2000}, 50, 50, 0}, Ellipse{{320, 320}, 900, 900, 0}}) {
        marks.places = {e};
        const auto rep = exported(lit, e.rx < 100 ? "elsewhere" : "allover").first;
        EXPECT_TRUE(rep.frameBitExact);
        EXPECT_EQ(rep.notes,
                  std::vector<std::string>{e.rx < 100 ? "no reflected light found"
                                                      : "no reflected light at the marked places"});
    }
    marks = {};

    // without reflected light the picture stays exactly as scanned, and the report says so
    const auto [same, untouched] = exported(clean, "clean");
    EXPECT_TRUE(same.frameBitExact);
    EXPECT_EQ(0, std::memcmp(untouched.row(300), clean.row(300), clean.rowBytes()));
}

// #157: a light subject under a generous mark has dark parts of its own, so there is little light to take out
TEST(Export, AMarkOnALightSubjectKeepsItsOwnLight) {
    const Shape picture = Shape::fromQuad(rectQuad(0, 0, 640, 640));
    const Ellipse mark{{320, 320}, 200, 200, 0};
    const auto strongest = [&](bool reflection, double strength = 1) {
        std::vector<float> darkest;
        for (const Vec2& at : GlareMap::samplePoints(picture)) {
            const Vec2 v = at - mark.c;
            const bool fine = (static_cast<int>(at.x / 9) + static_cast<int>(at.y / 9)) % 2 == 0;
            const bool subject = !reflection && norm(v) < 170 && std::abs(v.x + v.y) > 60; // a crease in it
            const double own = std::pow(fine ? (subject ? 0.40 : 0.12) : 0.75, 2.2);
            const double light = reflection ? 0.12 * std::exp(-dot(v, v) / (110.0 * 110.0)) : 0;
            darkest.push_back(static_cast<float>(own + light));
        }
        const auto map = GlareMap::fromSamples(picture, darkest, {{mark}, strength});
        return map ? map->strongest() : 0.0F;
    };
    EXPECT_GT(strongest(true), 0.035F);
    EXPECT_LT(strongest(false), 0.01F);
    // the strength: the share of what was found
    EXPECT_EQ(strongest(true, 0), 0.0F);
    EXPECT_NEAR(strongest(true, 0.5), strongest(true) / 2, 0.002F);
}

TEST(Export, LosslessUprightIsAPermutation) {
    auto s = makeScan(3, 16);
    auto src = openTiff(s->path);
    ASSERT_TRUE(src.ok());
    auto req = cropRequest(s->dir / "up.tif", 30, 40, 90, 140); // 60×100
    req.upright = 1;                                            // 90° clockwise
    auto rep = exportRegion(**src, req, {}, {});
    ASSERT_TRUE(rep.ok()) << rep.error().message;
    EXPECT_TRUE(rep->frameBitExact);
    EXPECT_EQ(rep->size, (SizeI{100, 60}));
    auto back = readImageFile(s->dir / "up.tif");
    ASSERT_TRUE(back.ok());
    // output (u,v) = scan (30 + v, 40 + (100-1-u))
    for (int v = 0; v < 60; v += 7)
        for (int u = 0; u < 100; u += 9)
            for (int c = 0; c < 3; ++c)
                ASSERT_EQ(back->sample16(u, v, c), s->img.sample16(30 + v, 40 + 99 - u, c)) << u << "," << v;
}

TEST(Export, StraightenedResamplesAndIsLabelled) {
    auto s = makeScan(3, 16);
    auto src = openTiff(s->path);
    ASSERT_TRUE(src.ok());
    const double a = 2.0 * std::numbers::pi / 180;
    const Mat3 m = Mat3::translate(160, 120) * Mat3::rotate(a);
    const Quad q =
        normalizeQuad({m.apply({-80, -60}), m.apply({80, -60}), m.apply({80, 60}), m.apply({-80, 60})});
    ExportRequest req = cropRequest(s->dir / "st.tif", 0, 0, 1, 1);
    req.region = Shape::fromQuad(q);
    req.frame = q;
    req.mode = GeometryMode::straightened;
    auto rep = exportRegion(**src, req, {}, {});
    ASSERT_TRUE(rep.ok()) << rep.error().message;
    EXPECT_TRUE(rep->resampled);
    EXPECT_FALSE(rep->frameBitExact);
    EXPECT_EQ(rep->size, (SizeI{160, 120}));
}

TEST(Export, DepthReductionNeedsConsent) {
    auto s = makeScan(3, 16);
    auto src = openTiff(s->path);
    ASSERT_TRUE(src.ok());
    auto req = cropRequest(s->dir / "j.jpg", 0, 0, 64, 64);
    req.write.format = FileFormat::jpeg;
    auto r1 = exportRegion(**src, req, {}, {});
    ASSERT_FALSE(r1.ok());
    EXPECT_EQ(r1.error().code, Errc::needs_confirmation);
    EXPECT_FALSE(std::filesystem::exists(s->dir / "j.jpg"));
    req.allowDepthReduction = true;
    auto r2 = exportRegion(**src, req, {}, {});
    ASSERT_TRUE(r2.ok()) << r2.error().message;
    EXPECT_EQ(r2->bits, 8);
    EXPECT_FALSE(r2->frameBitExact);
}

TEST(Export, IccPoliciesKeepAssignConvertUntagged) {
    auto s = makeScan(3, 16);
    auto src = openTiff(s->path);
    ASSERT_TRUE(src.ok());
    const auto adobe = Profile::adobeRGB1998().icc();
    const auto srgb = Profile::sRGB().icc();
    {
        auto rep = exportRegion(**src, cropRequest(s->dir / "keep.tif", 0, 0, 32, 32), {}, {});
        ASSERT_TRUE(rep.ok());
        ImageInfo ii;
        auto b = readImageFile(s->dir / "keep.tif", &ii);
        EXPECT_EQ(ii.icc, adobe); // byte-identical
    }
    {
        auto req = cropRequest(s->dir / "assign.tif", 0, 0, 32, 32);
        req.color.kind = ColorPolicy::assign;
        req.color.icc = srgb;
        auto rep = exportRegion(**src, req, {}, {});
        ASSERT_TRUE(rep.ok());
        EXPECT_TRUE(rep->frameBitExact); // numbers unchanged
        ImageInfo ii;
        auto b = readImageFile(s->dir / "assign.tif", &ii);
        EXPECT_EQ(ii.icc, srgb);
        EXPECT_EQ(0, std::memcmp(b->row(0), s->img.row(0), 32 * 6));
    }
    {
        auto req = cropRequest(s->dir / "conv.tif", 0, 0, 32, 32);
        req.color.kind = ColorPolicy::convert;
        req.color.icc = srgb;
        auto rep = exportRegion(**src, req, {}, {});
        ASSERT_TRUE(rep.ok());
        EXPECT_FALSE(rep->frameBitExact);
        ImageInfo ii;
        auto b = readImageFile(s->dir / "conv.tif", &ii);
        EXPECT_EQ(ii.icc, srgb);
        EXPECT_NE(0, std::memcmp(b->row(0), s->img.row(0), 32 * 6));
    }
    {
        auto req = cropRequest(s->dir / "untag.tif", 0, 0, 32, 32);
        req.color.kind = ColorPolicy::untagged;
        ASSERT_TRUE(exportRegion(**src, req, {}, {}).ok());
        ImageInfo ii;
        auto b = readImageFile(s->dir / "untag.tif", &ii);
        EXPECT_TRUE(ii.icc.empty());
    }
}

// F12 (U066): an untagged scan is read with the profile the user gave it (ColorPolicy::sourceIcc)
TEST(Export, UntaggedScanUsesAssumedProfile) {
    auto s = makeScan(3, 16, COMPRESSION_LZW, 800, {});
    auto src = openTiff(s->path);
    ASSERT_TRUE(src.ok());
    ASSERT_TRUE((*src)->info().icc.empty());
    const auto srgb = Profile::sRGB().icc();
    const auto adobe = Profile::adobeRGB1998().icc();
    {
        // keep: the assumed profile is assigned to the output, numbers unchanged
        auto req = cropRequest(s->dir / "keep.tif", 0, 0, 32, 32);
        req.color.sourceIcc = srgb;
        auto plan = planExport((*src)->info(), req);
        ASSERT_TRUE(plan.ok());
        EXPECT_EQ(plan->iccDescription, iccDescription(srgb));
        auto rep = exportRegion(**src, req, {}, {});
        ASSERT_TRUE(rep.ok()) << rep.error().message;
        EXPECT_TRUE(rep->frameBitExact);
        ImageInfo ii;
        auto b = readImageFile(s->dir / "keep.tif", &ii);
        ASSERT_TRUE(b.ok());
        EXPECT_EQ(ii.icc, srgb);
        EXPECT_EQ(0, std::memcmp(b->row(0), s->img.row(0), 32 * 6));
    }
    {
        // convert: from the assumed profile, once
        auto req = cropRequest(s->dir / "conv.tif", 0, 0, 32, 32);
        req.color.kind = ColorPolicy::convert;
        req.color.icc = adobe;
        req.color.sourceIcc = srgb;
        auto rep = exportRegion(**src, req, {}, {});
        ASSERT_TRUE(rep.ok()) << rep.error().message;
        ImageInfo ii;
        auto b = readImageFile(s->dir / "conv.tif", &ii);
        ASSERT_TRUE(b.ok());
        EXPECT_EQ(ii.icc, adobe);
        EXPECT_NE(0, std::memcmp(b->row(0), s->img.row(0), 32 * 6));
    }
    {
        // no assumed profile: converting still needs one; keep stays untagged (as before)
        auto req = cropRequest(s->dir / "conv2.tif", 0, 0, 32, 32);
        req.color.kind = ColorPolicy::convert;
        req.color.icc = adobe;
        auto rep = exportRegion(**src, req, {}, {});
        ASSERT_FALSE(rep.ok());
        EXPECT_EQ(rep.error().code, Errc::color_profile);
        ASSERT_TRUE(exportRegion(**src, cropRequest(s->dir / "keep2.tif", 0, 0, 32, 32), {}, {}).ok());
        ImageInfo ii;
        ASSERT_TRUE(readImageFile(s->dir / "keep2.tif", &ii).ok());
        EXPECT_TRUE(ii.icc.empty());
    }
    {
        // a tagged scan ignores sourceIcc
        auto t = makeScan(3, 16);
        auto tsrc = openTiff(t->path);
        ASSERT_TRUE(tsrc.ok());
        auto req = cropRequest(t->dir / "tagged.tif", 0, 0, 32, 32);
        req.color.sourceIcc = srgb;
        ASSERT_TRUE(exportRegion(**tsrc, req, {}, {}).ok());
        ImageInfo ii;
        ASSERT_TRUE(readImageFile(t->dir / "tagged.tif", &ii).ok());
        EXPECT_EQ(ii.icc, adobe);
    }
}

TEST(Export, DpiPreservedAndScaledForStandardSize) {
    auto s = makeScan(3, 16, COMPRESSION_LZW, 1200);
    auto src = openTiff(s->path);
    ASSERT_TRUE(src.ok());
    auto rep = exportRegion(**src, cropRequest(s->dir / "a.tif", 0, 0, 100, 100), {}, {});
    ASSERT_TRUE(rep.ok());
    EXPECT_DOUBLE_EQ(rep->dpiX, 1200);
    auto req = cropRequest(s->dir / "b.tif", 0, 0, 100, 100);
    req.mode = GeometryMode::standard_size;
    req.standardSize = SizeI{50, 50};
    auto rep2 = exportRegion(**src, req, {}, {});
    ASSERT_TRUE(rep2.ok());
    EXPECT_EQ(rep2->size, (SizeI{50, 50}));
    EXPECT_NEAR(rep2->dpiX, 600, 1e-6);
}

TEST(Export, NeverOverwritesAndNeedsReview) {
    auto s = makeScan(3, 8);
    auto src = openTiff(s->path);
    ASSERT_TRUE(src.ok());
    {
        std::ofstream f(s->dir / "exists.tif");
        f << "x";
    }
    auto r = exportRegion(**src, cropRequest(s->dir / "exists.tif", 0, 0, 10, 10), {}, {});
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, Errc::exists);
    auto req = cropRequest(s->dir / "rev.tif", 0, 0, 10, 10);
    req.reviewed = false;
    auto r2 = exportRegion(**src, req, {}, {});
    ASSERT_FALSE(r2.ok());
    EXPECT_EQ(r2.error().code, Errc::needs_review);
    int v = 0;
    const auto p = nextFreeVersionPath(s->dir.path(), "scan_P01_EDIT", "tif", &v);
    EXPECT_EQ(v, 1);
    EXPECT_EQ(p.filename().string(), "scan_P01_EDIT_v001.tif");
}

TEST(Export, PngSixteenBitExactAndXmp) {
    auto s = makeScan(3, 16);
    auto src = openTiff(s->path);
    ASSERT_TRUE(src.ok());
    auto req = cropRequest(s->dir / "a.png", 5, 5, 105, 55);
    req.write.format = FileFormat::png;
    auto rep = exportRegion(**src, req, {}, {});
    ASSERT_TRUE(rep.ok()) << rep.error().message;
    EXPECT_TRUE(rep->frameBitExact);
    MetadataSet meta;
    auto b = readImageFile(s->dir / "a.png", nullptr, &meta);
    ASSERT_TRUE(b.ok());
    EXPECT_EQ(b->bits(), 16);
    EXPECT_EQ(parseXmpIds(meta.sourceXmp).editVersionId, "ev1");
    EXPECT_EQ(0, std::memcmp(b->row(0), s->img.row(5) + 5 * 6, 100 * 6));
}

// #156: phone photos carry a few bytes behind Apple's Display P3 profile, and libpng takes no profile that is
// not as long as its header says: the PNG gets the profile alone.
TEST(Export, PngTakesAProfileWithBytesBehindIt) {
    const std::vector<uint8_t> icc = Profile::adobeRGB1998().icc();
    std::vector<uint8_t> longer = icc;
    longer.insert(longer.end(), {'F', 'P', 'X', 'R', 0, 0, 0, 0});
    auto s = makeScan(3, 8, COMPRESSION_LZW, 800, longer);
    auto src = openTiff(s->path);
    ASSERT_TRUE(src.ok());
    ASSERT_EQ((*src)->info().icc, longer);
    auto req = cropRequest(s->dir / "p3.png", 5, 5, 105, 55);
    req.write.format = FileFormat::png;
    auto rep = exportRegion(**src, req, {}, {});
    ASSERT_TRUE(rep.ok()) << rep.error().message << " " << rep.error().detail;
    ImageInfo info;
    ASSERT_TRUE(readImageFile(s->dir / "p3.png", &info).ok());
    EXPECT_EQ(info.icc, icc);
}

// #160: a profile cut off in the middle, or no profile at all, does not stop the PNG export; the report says
// that it was left out.
TEST(Export, PngIsWrittenWithoutADamagedProfile) {
    const std::vector<uint8_t> icc = Profile::adobeRGB1998().icc();
    const std::vector<uint8_t> cut(icc.begin(), icc.begin() + 300), begun(icc.begin(), icc.begin() + 100);
    std::vector<uint8_t> none(600, 7);
    none[0] = none[1] = 0;            // "1799 bytes"
    std::vector<uint8_t> early = icc; // the header gives 200 bytes: the tags lie behind the end
    early[0] = early[1] = early[2] = 0;
    early[3] = 200;
    std::vector<uint8_t> overwritten = icc, cmyk = icc; // the header is whole, the tag table is not
    std::fill(overwritten.begin() + 132, overwritten.end(), uint8_t{0xEE});
    std::copy_n("CMYK", 4, cmyk.begin() + 16); // for other pixels than these
    for (const auto& damaged : {cut, begun, none, early, overwritten, cmyk}) {
        auto s = makeScan(3, 8, COMPRESSION_LZW, 800, damaged);
        auto src = openTiff(s->path);
        ASSERT_TRUE(src.ok());
        auto req = cropRequest(s->dir / "damaged.png", 5, 5, 105, 55);
        req.write.format = FileFormat::png;
        auto rep = exportRegion(**src, req, {}, {});
        ASSERT_TRUE(rep.ok()) << rep.error().message << " " << rep.error().detail;
        EXPECT_TRUE(std::any_of(rep->notes.begin(), rep->notes.end(), [](const std::string& n) {
            return n.find("damaged colour profile") != std::string::npos;
        }));
        ImageInfo info;
        ASSERT_TRUE(readImageFile(s->dir / "damaged.png", &info).ok());
        EXPECT_TRUE(info.icc.empty());
    }
}

// U073: photographs filtered by PNG's row filters have no long repeats for Deflate to find; searching for
// them cost 10 s per 60 MB print. The writer asks zlib for its run-length strategy (as fast as storing, and
// the files of real prints came out 0-9 % smaller). zlib records the choice in the stream header: the level
// hint of the first IDAT chunk is 0 ("fastest") for this strategy and was 2 for the default search.
namespace {
/// 16-bit RGB rows of `w` x `h` made by `value(x, y, c)`.
template <class F> ImageBuffer sixteenBit(int64_t w, int64_t h, int channels, F&& value) {
    ImageBuffer img = std::move(ImageBuffer::create(w, h, channels, 16).value());
    for (int64_t y = 0; y < h; ++y)
        for (int64_t x = 0; x < w; ++x)
            for (int c = 0; c < channels; ++c) {
                const uint16_t v = static_cast<uint16_t>(std::clamp<int64_t>(value(x, y, c), 0, 65535));
                std::memcpy(img.row(y) + (static_cast<size_t>(x) * channels + c) * 2, &v, 2);
            }
    return img;
}
/// deterministic noise in [0, n)
struct Noise {
    uint32_t s = 2024;
    int64_t operator()(int64_t n) {
        s = s * 1664525u + 1013904223u;
        return static_cast<int64_t>((s >> 8) % static_cast<uint32_t>(n));
    }
};
/// a photograph-like 8-bit value: slow waves and a little noise
int64_t eightBitPicture(int64_t x, int64_t y, int c, Noise& noise) {
    return std::clamp<int64_t>(
        std::llround(128 + 60 * std::sin(x / 37.0 + c) + 40 * std::cos(y / 23.0 - c)) + noise(7) - 3, 0, 255);
}
bool told(const ImageBuffer& img, int64_t rows) {
    return fk::detail::sixteenBitRowsHoldEightBitData(img.data(), rows, img.rowBytes(), img.width(),
                                                      img.channels());
}
} // namespace

// U077: what the PNG writer takes for 8-bit data in a 16-bit file, from one row and from many.
TEST(Export, SixteenBitRowsOfEightBitDataAreTold) {
    for (const int64_t rows : {int64_t{1}, int64_t{64}}) {
        Noise n;
        // 8-bit data times 257
        EXPECT_TRUE(told(
            sixteenBit(900, 64, 3, [&](auto x, auto y, int c) { return eightBitPicture(x, y, c, n) * 257; }),
            rows));
        // 8-bit data through a tone curve
        EXPECT_TRUE(told(sixteenBit(900, 64, 3,
                                    [&](auto x, auto y, int c) {
                                        return std::llround(
                                            65535 * std::pow(eightBitPicture(x, y, c, n) / 255.0, 1.1));
                                    }),
                         rows));
        // the white border of such a scan: a few levels
        EXPECT_TRUE(told(sixteenBit(900, 64, 3, [&](auto, auto, int) { return (243 + n(4)) * 257; }), rows));
        // with a flat alpha channel
        EXPECT_TRUE(told(sixteenBit(900, 64, 4,
                                    [&](auto x, auto y, int c) {
                                        return c == 3 ? 65535 : eightBitPicture(x, y, c, n) * 257;
                                    }),
                         rows));
        // real 16-bit data: sensor noise of some hundred levels
        EXPECT_FALSE(told(sixteenBit(900, 64, 3,
                                     [&](auto x, auto y, int c) {
                                         return eightBitPicture(x, y, c, n) * 257 + n(401) - 200;
                                     }),
                          rows));
        // real 16-bit data of a clean border: neighbouring values
        EXPECT_FALSE(told(sixteenBit(900, 64, 3, [&](auto, auto, int) { return 62000 + n(41); }), rows));
        // 12 bits padded to 16: steps of 16
        EXPECT_FALSE(told(sixteenBit(900, 64, 3,
                                     [&](auto x, auto y, int c) {
                                         return ((eightBitPicture(x, y, c, n) * 257 + n(401) - 200) >> 4)
                                                << 4;
                                     }),
                          rows));
        // one channel of real 16-bit data is enough
        EXPECT_FALSE(told(sixteenBit(900, 64, 3,
                                     [&](auto x, auto y, int c) {
                                         return eightBitPicture(x, y, c, n) * 257 +
                                                (c == 1 ? n(401) - 200 : 0);
                                     }),
                          rows));
        // 9 bits padded to 16: wide steps, but more than 256 values
        EXPECT_FALSE(told(sixteenBit(900, 64, 3, [&](auto x, auto, int) { return (x % 512) << 7; }), rows));
        // flat: nothing can be told
        EXPECT_FALSE(told(sixteenBit(900, 64, 3, [&](auto, auto, int) { return 65535; }), rows));
    }
}

// U077: a 16-bit PNG of 8-bit data is written with zlib's fastest level instead of the run-length strategy
// and is smaller for it. The same picture under one first row of real 16-bit data is written with
// run-length (the writer decides at its first rows): that file is the larger one.
TEST(Export, SixteenBitPngOfEightBitDataIsSmallerThanWithRunLengthAndReadsBackExactly) {
    TempDir dir;
    Noise n;
    const ImageBuffer picture =
        sixteenBit(700, 500, 3, [&](auto x, auto y, int c) { return eightBitPicture(x, y, c, n) * 257; });
    ImageBuffer underNoise = sixteenBit(700, 500, 3, [](auto, auto, int) { return 0; });
    std::memcpy(underNoise.data(), picture.data(), picture.byteSize());
    for (int64_t x = 0; x < 700 * 3; ++x) {
        const uint16_t v = static_cast<uint16_t>(30000 + n(401));
        std::memcpy(underNoise.row(0) + static_cast<size_t>(x) * 2, &v, 2);
    }
    const auto write = [&](const ImageBuffer& img, const char* name, int64_t band) {
        WriteOptions o;
        o.format = FileFormat::png;
        o.bits = 16;
        const auto p = dir / name;
        auto sink = createSink(p, o);
        EXPECT_TRUE(sink.ok());
        EXPECT_TRUE((*sink)->begin(img.size(), img.channels(), img.bits()).ok());
        for (int64_t y = 0; y < img.height(); y += band)
            EXPECT_TRUE(
                (*sink)->writeRows(img.row(y), std::min(band, img.height() - y), img.rowBytes()).ok());
        EXPECT_TRUE((*sink)->finish().ok());
        auto back = readImageFile(p);
        EXPECT_TRUE(back.ok());
        if (back.ok()) {
            EXPECT_EQ(back->bits(), 16);
            EXPECT_EQ(back->byteSize(), img.byteSize());
            EXPECT_EQ(std::memcmp(back->data(), img.data(), img.byteSize()), 0) << name;
        }
        return std::filesystem::file_size(p);
    };
    // row by row, as the export writes, and in bands
    const auto byRow = write(picture, "rows.png", 1);
    const auto byBand = write(picture, "bands.png", 128);
    const auto runLength = write(underNoise, "noise-first.png", 1);
    EXPECT_EQ(byRow, byBand);
    EXPECT_LT(static_cast<double>(byRow), 0.93 * static_cast<double>(runLength))
        << byRow << " bytes against " << runLength << " with run-length";
}

TEST(Export, PngIsWrittenWithTheRunLengthStrategyAndReadsBackExactly) {
    TempDir dir;
    for (int bits : {8, 16}) {
        const auto img = fk::test::makePatternImage(257, 131, 3, bits, 73);
        WriteOptions o;
        o.format = FileFormat::png;
        o.bits = bits;
        const auto p = dir / (bits == 8 ? "a8.png" : "a16.png");
        {
            auto sink = createSink(p, o);
            ASSERT_TRUE(sink.ok()) << sink.error().message;
            ASSERT_TRUE((*sink)->begin(img.size(), img.channels(), img.bits()).ok());
            ASSERT_TRUE((*sink)->writeRows(img.data(), img.height(), img.rowBytes()).ok());
            const Status st = (*sink)->finish();
            ASSERT_TRUE(st.ok()) << st.error().message;
        }
        std::vector<uint8_t> bytes;
        {
            std::ifstream f(p, std::ios::binary);
            bytes.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        }
        // chunks after the 8-byte signature: length (4, big-endian), type (4), data, CRC (4)
        size_t at = 8;
        const uint8_t* idat = nullptr;
        while (at + 12 <= bytes.size()) {
            const size_t len = (static_cast<size_t>(bytes[at]) << 24) |
                               (static_cast<size_t>(bytes[at + 1]) << 16) |
                               (static_cast<size_t>(bytes[at + 2]) << 8) | bytes[at + 3];
            if (std::memcmp(bytes.data() + at + 4, "IDAT", 4) == 0) {
                ASSERT_GE(len, 2u);
                idat = bytes.data() + at + 8;
                break;
            }
            at += 12 + len;
        }
        ASSERT_NE(idat, nullptr) << bits;
        EXPECT_EQ(idat[0] & 0x0f, 8) << "Deflate";
        EXPECT_EQ((idat[0] * 256 + idat[1]) % 31, 0) << "zlib header check";
        EXPECT_EQ(idat[1] >> 6, 0) << bits << "-bit: level hint of the zlib stream (0 = run-length strategy)";
        auto back = readImageFile(p);
        ASSERT_TRUE(back.ok()) << back.error().message;
        ASSERT_EQ(back->bits(), bits);
        ASSERT_EQ(back->width(), img.width());
        ASSERT_EQ(back->height(), img.height());
        for (int64_t y = 0; y < img.height(); ++y)
            ASSERT_EQ(
                0, std::memcmp(back->row(y), img.row(y), static_cast<size_t>(img.width()) * 3 * (bits / 8)))
                << bits << "-bit row " << y;
    }
}

TEST(Export, LinearDngStructure) {
    auto s = makeScan(3, 16);
    auto src = openTiff(s->path);
    ASSERT_TRUE(src.ok());
    auto req = cropRequest(s->dir / "a.dng", 0, 0, 64, 48);
    req.write.format = FileFormat::dng;
    req.write.compression = Compression::none;
    auto rep = exportRegion(**src, req, {}, {});
    ASSERT_TRUE(rep.ok()) << rep.error().message << " " << rep.error().detail;
    TIFF* t = TIFFOpen((s->dir / "a.dng").string().c_str(), "r");
    ASSERT_NE(t, nullptr);
    uint16_t photo = 0;
    TIFFGetField(t, TIFFTAG_PHOTOMETRIC, &photo);
    EXPECT_EQ(photo, 34892);
    uint16_t n = 0;
    float* cm = nullptr;
    EXPECT_TRUE(TIFFGetField(t, TIFFTAG_COLORMATRIX1, &n, &cm));
    EXPECT_EQ(n, 9);
    TIFFClose(t);
}

TEST(Export, SourceFileUntouched) {
    auto s = makeScan(3, 16);
    const auto before = fk::test::sha256OfFile(s->path);
    {
        auto src = openTiff(s->path);
        ASSERT_TRUE(src.ok());
        ASSERT_TRUE(exportRegion(**src, cropRequest(s->dir / "o.tif", 0, 0, 50, 50), {}, {}).ok());
    }
    EXPECT_EQ(before, fk::test::sha256OfFile(s->path));
}

// ---- FK-004 (U009): privacy presets on every output format, read back independently
// ---------------------------

namespace {
/// A scan carrying identity in every channel FrameKeeper reads: TIFF Artist/HostComputer and an XMP
/// dc:creator.
std::filesystem::path scanWithIdentity(const std::filesystem::path& dir) {
    const auto p = dir / "identity.tif";
    const ImageBuffer img = fk::test::makePatternImage(200, 150, 3, 8, 3);
    TIFF* t = TIFFOpen(p.string().c_str(), "w");
    EXPECT_NE(t, nullptr);
    TIFFSetField(t, TIFFTAG_IMAGEWIDTH, 200u);
    TIFFSetField(t, TIFFTAG_IMAGELENGTH, 150u);
    TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
    TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, 16u);
    TIFFSetField(t, TIFFTAG_MAKE, "EPSON");
    TIFFSetField(t, TIFFTAG_MODEL, "Perfection V750");
    TIFFSetField(t, TIFFTAG_ARTIST, "Ann Example");
    TIFFSetField(t, TIFFTAG_HOSTCOMPUTER, "ann-host-1234");
    TIFFSetField(t, TIFFTAG_COPYRIGHT, "(c) Rights Holder");
    const std::string xmp = "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\"><rdf:RDF><rdf:Description>"
                            "<dc:creator><rdf:Seq><rdf:li>Ann Example</rdf:li></rdf:Seq></dc:creator>"
                            "<dc:title><rdf:Alt><rdf:li>Beach day</rdf:li></rdf:Alt></dc:title>"
                            "</rdf:Description></rdf:RDF></x:xmpmeta>";
    TIFFSetField(t, TIFFTAG_XMLPACKET, static_cast<uint32_t>(xmp.size()), xmp.data());
    const std::vector<uint8_t> icc = Profile::sRGB().icc(); // DNG export needs the scan's profile
    TIFFSetField(t, TIFFTAG_ICCPROFILE, static_cast<uint32_t>(icc.size()), icc.data());
    for (uint32_t y = 0; y < 150; ++y)
        TIFFWriteScanline(t, const_cast<uint8_t*>(img.row(y)), y, 0);
    TIFFClose(t);
    return p;
}

std::string fileBytes(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}
} // namespace

TEST(Privacy, RemoveIdentityLeavesNoIdentityInAnyFormat) {
    TempDir dir;
    auto src = openTiff(scanWithIdentity(dir.path()));
    ASSERT_TRUE(src.ok());
    EXPECT_EQ((*src)->metadata().artist, "Ann Example");
    struct Case {
        FileFormat fmt;
        const char* ext;
    };
    for (const Case c : {Case{FileFormat::tiff, "tif"}, Case{FileFormat::png, "png"},
                         Case{FileFormat::jpeg, "jpg"}, Case{FileFormat::dng, "dng"}})
        for (PrivacyPreset preset :
             {PrivacyPreset::keep_all_safe, PrivacyPreset::remove_location, PrivacyPreset::remove_identity}) {
            ExportRequest r = cropRequest(
                dir / (std::string("out_") + privacyPresetName(preset) + "." + c.ext), 10, 10, 190, 140);
            r.write.format = c.fmt;
            r.privacy = preset;
            if (c.fmt == FileFormat::jpeg) r.allowDepthReduction = true;
            auto rep = exportRegion(**src, r, {}, {});
            ASSERT_TRUE(rep.ok()) << c.ext << " " << rep.error().message;
            // independent read-back: the raw bytes of the written file
            const std::string bytes = fileBytes(rep->output);
            const bool identityGone = preset == PrivacyPreset::remove_identity;
            EXPECT_EQ(bytes.find("Ann Example") == std::string::npos, identityGone)
                << c.ext << " " << privacyPresetName(preset);
            const bool tiffTags = c.fmt == FileFormat::tiff || c.fmt == FileFormat::dng;
            EXPECT_EQ(bytes.find("ann-host-1234") != std::string::npos, tiffTags && !identityGone) << c.ext;
            // safe fields stay (title in XMP everywhere; scanner make in TIFF/DNG tags)
            EXPECT_NE(bytes.find("Beach day"), std::string::npos) << c.ext;
            if (c.fmt == FileFormat::tiff) {
                EXPECT_NE(bytes.find("EPSON"), std::string::npos) << c.ext;
            }
            // the list shown to the user matches what was written
            const MetadataSet filtered = applyPrivacy((*src)->metadata(), preset);
            const auto listed = writtenMetadata(filtered, c.fmt == FileFormat::tiff  ? TagChannel::tiff
                                                          : c.fmt == FileFormat::dng ? TagChannel::dng
                                                                                     : TagChannel::none);
            for (const auto& f : listed)
                EXPECT_NE(bytes.find(f.value), std::string::npos)
                    << c.ext << " lists " << f.name << " = " << f.value;
            const bool listsIdentity = std::any_of(listed.begin(), listed.end(), [](const MetadataField& f) {
                return f.cls == PrivacyClass::identity;
            });
            EXPECT_EQ(listsIdentity, !identityGone) << c.ext;
        }
}

// ---- FK-010 / UX-02 (U010): the output plan is what gets written
// -------------------------------------------------

namespace {
/// An outer frame tilted by 2°, so "straightened" really rotates.
Quad rotatedRectFrame() {
    const double a = 2.0 * std::numbers::pi / 180.0;
    const Vec2 c{110, 105};
    std::array<Vec2, 4> q;
    const Vec2 d[4] = {{-100, -80}, {100, -80}, {100, 80}, {-100, 80}};
    for (int i = 0; i < 4; ++i)
        q[i] = {c.x + std::cos(a) * d[i].x - std::sin(a) * d[i].y,
                c.y + std::sin(a) * d[i].x + std::cos(a) * d[i].y};
    return normalizeQuad(q);
}
} // namespace

TEST(ExportPlan, PromptsFollowTheRealOutputAcrossFormatsDepthsAndGeometry) {
    for (int srcBits : {8, 16}) {
        auto s = makeScan(3, srcBits);
        auto src = openTiff(s->path);
        ASSERT_TRUE(src.ok());
        for (FileFormat fmt : {FileFormat::tiff, FileFormat::png, FileFormat::jpeg, FileFormat::dng})
            for (int bits : {0, 8, 16})
                for (GeometryMode mode : {GeometryMode::pixel_crop, GeometryMode::straightened})
                    for (bool convert : {false, true}) {
                        const std::string tag = std::string(fileExtension(fmt)) + " src" +
                                                std::to_string(srcBits) + " out" + std::to_string(bits) +
                                                " " + geometryModeName(mode) +
                                                (convert ? " convert" : " keep");
                        ExportRequest r = cropRequest(s->dir / ("p." + std::string(fileExtension(fmt))), 20.3,
                                                      30.6, 200.2, 180.4);
                        r.frame = rotatedRectFrame();
                        r.mode = mode;
                        r.write.format = fmt;
                        r.write.bits = bits;
                        if (convert) {
                            r.color.kind = ColorPolicy::convert;
                            r.color.icc = Profile::sRGB().icc();
                        }
                        auto plan = planExport((*src)->info(), r);
                        ASSERT_TRUE(plan.ok()) << tag << " " << plan.error().message;
                        r.allowDepthReduction = plan->reducesDepth; // the user's explicit consent
                        auto rep = exportRegion(**src, r, {}, {});
                        ASSERT_TRUE(rep.ok()) << tag << " " << rep.error().message;
                        EXPECT_EQ(rep->size, plan->geometry.outSize) << tag;
                        EXPECT_EQ(rep->bits, plan->outBits) << tag;
                        EXPECT_EQ(rep->channels, plan->outChannels) << tag;
                        EXPECT_EQ(rep->frameBitExact, plan->frameBitExact) << tag;
                        EXPECT_EQ(rep->notExactReasons, plan->notExactReasons) << tag;
                        EXPECT_EQ(plan->reducesDepth, plan->outBits < srcBits) << tag;
                        EXPECT_EQ(plan->interpolation,
                                  mode == GeometryMode::pixel_crop ? "none" : "Lanczos-3")
                            << tag;
                        // FK-010: "bit-identical" is never claimed when the depth is reduced
                        if (plan->reducesDepth) {
                            EXPECT_FALSE(plan->frameBitExact) << tag;
                        }
                        // independent read-back (Linear DNG: libtiff tags, the image readers do not decode
                        // it)
                        if (fmt == FileFormat::dng) {
                            TIFF* t = TIFFOpen(rep->output.string().c_str(), "r");
                            ASSERT_NE(t, nullptr) << tag;
                            uint32_t w = 0, h = 0;
                            uint16_t bps = 0, spp = 0;
                            TIFFGetField(t, TIFFTAG_IMAGEWIDTH, &w);
                            TIFFGetField(t, TIFFTAG_IMAGELENGTH, &h);
                            TIFFGetField(t, TIFFTAG_BITSPERSAMPLE, &bps);
                            TIFFGetField(t, TIFFTAG_SAMPLESPERPIXEL, &spp);
                            TIFFClose(t);
                            EXPECT_EQ(static_cast<int64_t>(w), plan->geometry.outSize.w) << tag;
                            EXPECT_EQ(static_cast<int64_t>(h), plan->geometry.outSize.h) << tag;
                            EXPECT_EQ(bps, plan->outBits) << tag;
                            EXPECT_EQ(spp, plan->outChannels) << tag;
                        } else {
                            ImageInfo back;
                            auto img = readImageFile(rep->output, &back);
                            ASSERT_TRUE(img.ok()) << tag;
                            EXPECT_EQ(back.width, plan->geometry.outSize.w) << tag;
                            EXPECT_EQ(back.height, plan->geometry.outSize.h) << tag;
                            EXPECT_EQ(back.bitsPerSample, plan->outBits) << tag;
                            EXPECT_EQ(back.channels, plan->outChannels) << tag;
                        }
                        std::filesystem::remove(rep->output);
                    }
    }
}

TEST(ExportPlan, DepthReductionNeedsConsent) {
    auto s = makeScan(3, 16);
    auto src = openTiff(s->path);
    ASSERT_TRUE(src.ok());
    ExportRequest r = cropRequest(s->dir / "e.tif", 10, 10, 100, 100);
    r.write.bits = 8;
    auto plan = planExport((*src)->info(), r);
    ASSERT_TRUE(plan.ok());
    EXPECT_TRUE(plan->reducesDepth);
    EXPECT_FALSE(plan->frameBitExact);
    auto refused = exportRegion(**src, r, {}, {});
    ASSERT_FALSE(refused.ok());
    EXPECT_EQ(refused.error().code, Errc::needs_confirmation);
    r.allowDepthReduction = true;
    EXPECT_TRUE(exportRegion(**src, r, {}, {}).ok());
}

TEST(ExportPlan, RoundImageAreaIsTransparentOrFilledAndSaysSo) {
    auto s = makeScan(3, 16);
    auto src = openTiff(s->path);
    ASSERT_TRUE(src.ok());
    for (FileFormat fmt : {FileFormat::tiff, FileFormat::png, FileFormat::jpeg, FileFormat::dng}) {
        ExportRequest r = cropRequest(s->dir / ("round." + std::string(fileExtension(fmt))), 0, 0, 1, 1);
        r.target = ExportTarget::image_area;
        r.region = Shape::fromEllipse({{160, 120}, 80, 80, 0});
        r.frame = rectQuad(60, 20, 260, 220);
        r.write.format = fmt;
        r.allowDepthReduction = true;
        auto plan = planExport((*src)->info(), r);
        ASSERT_TRUE(plan.ok());
        auto rep = exportRegion(**src, r, {}, {});
        ASSERT_TRUE(rep.ok()) << fileExtension(fmt) << " " << rep.error().message;
        EXPECT_EQ(rep->channels, plan->outChannels);
        auto has = [](const std::vector<std::string>& v, const char* what) {
            return std::any_of(v.begin(), v.end(),
                               [&](const std::string& n) { return n.find(what) != std::string::npos; });
        };
        if (fmt == FileFormat::dng) {
            EXPECT_TRUE(has(plan->notes, "keep the scanned frame"));
            EXPECT_EQ(rep->channels, 3);
            continue;
        }
        auto img = readImageFile(rep->output);
        ASSERT_TRUE(img.ok());
        const int64_t w = img->width(), h = img->height();
        if (fmt == FileFormat::tiff || fmt == FileFormat::png) {
            EXPECT_TRUE(has(plan->notes, "transparent"));
            EXPECT_TRUE(has(rep->notes, "transparent"));
            ASSERT_EQ(img->channels(), 4);
            EXPECT_EQ(img->sample16(0, 0, 3), 0) << "corner outside the circle is transparent";
            EXPECT_EQ(img->sample16(w / 2, h / 2, 3), 65535) << "centre is opaque";
        } else if (fmt == FileFormat::jpeg) {
            EXPECT_TRUE(has(plan->notes, "filled white"));
            EXPECT_GT(img->sample16(0, 0, 0), 64000);
            EXPECT_GT(img->sample16(1, 1, 1), 64000);
        } else {
            EXPECT_TRUE(has(plan->notes, "keep the scanned frame"));
        }
    }
}

// ---------------------------------------------------------------- A-L-M3: the final move never replaces

namespace {
struct HookReset {
    ~HookReset() { detail::fileTestHooks() = {}; }
};
std::string fileText(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}
int tempFiles(const std::filesystem::path& dir) {
    int n = 0;
    for (const auto& e : std::filesystem::directory_iterator(dir))
        if (e.path().filename().string().find(".fk-tmp-") != std::string::npos) ++n;
    return n;
}
} // namespace

TEST(Export, CommitNeverReplacesAFileCreatedMeanwhile) {
    HookReset reset;
    TempDir t;
    const auto out = t / "print_v001.tif";
    WriteOptions o;
    o.bits = 8;
    o.compression = Compression::none;
    auto sink = createSink(out, o); // the name is free here
    ASSERT_TRUE(sink.ok());
    ASSERT_TRUE((*sink)->begin({4, 4}, 3, 8));
    std::vector<uint8_t> rows(4 * 4 * 3, 128);
    ASSERT_TRUE((*sink)->writeRows(rows.data(), 4, 4 * 3));
    // another app (a second instance, a sync client) writes the same name before our final move
    detail::fileTestHooks().beforeMove = [](const std::filesystem::path& p) {
        std::ofstream(p) << "planted";
    };
    const auto st = (*sink)->finish();
    ASSERT_FALSE(st.ok());
    EXPECT_EQ(st.error().code, Errc::exists);
    EXPECT_TRUE(fileText(out) == "planted") << "the file created meanwhile was replaced";
    EXPECT_EQ(tempFiles(t.path()), 0);
}

TEST(Export, ACollisionAtTheFinalMoveTakesTheNextVersion) {
    HookReset reset;
    auto s = makeScan(3, 8);
    auto src = openTiff(s->path);
    ASSERT_TRUE(src.ok());
    int v = 0;
    auto req = cropRequest(nextFreeVersionPath(s->dir.path(), "scan_P01_EDIT", "tif", &v), 0, 0, 40, 30);
    req.ids.version = v;
    ASSERT_EQ(v, 1);
    bool planted = false;
    detail::fileTestHooks().beforeMove = [&](const std::filesystem::path& p) {
        if (planted) return;
        planted = true;
        std::ofstream(p) << "planted";
    };
    auto rep = exportRegion(**src, req, {}, {});
    ASSERT_TRUE(rep.ok()) << rep.error().message;
    EXPECT_TRUE(fileText(s->dir / "scan_P01_EDIT_v001.tif") == "planted") << "replaced";
    EXPECT_EQ(rep->output.filename().string(), "scan_P01_EDIT_v002.tif");
    EXPECT_EQ(rep->version, 2);
    auto xmp = readXmpPacket(rep->output);
    ASSERT_TRUE(xmp.ok());
    EXPECT_EQ(parseXmpIds(*xmp).version, 2) << "the file says which version it is";
    EXPECT_EQ(tempFiles(s->dir.path()), 0);
}

// U040 ST-U040-2: a very long scan name still leaves room for the label, kind, version and extension
TEST(ExportNames, LongScanStemIsCutAtACharacterBoundary) {
    EXPECT_EQ(fk::exportStem("/a/b/scan 01.tif"), "scan 01");
    const std::string longAscii(245, 'x');
    EXPECT_EQ(fk::exportStem("/a/" + longAscii + ".tif"), std::string(fk::kMaxExportStemBytes, 'x'));
    std::string cjk;
    for (int i = 0; i < 80; ++i)
        cjk += "\xE6\x89\xAB"; // 扫, three bytes each: 240 bytes
    const std::string cut = fk::exportStem("/a/" + cjk + ".tif");
    EXPECT_LE(cut.size(), fk::kMaxExportStemBytes);
    EXPECT_EQ(cut.size() % 3, 0u);
    EXPECT_EQ(cut, cjk.substr(0, cut.size()));
    EXPECT_LE(cut.size() + std::string("_P100_FRAMED_v99999.tif").size(), 255u);
}

// ---------------------------------------------------------------- a fourth channel, turned tags, grey,
// cancel

namespace {
bool hasNote(const std::vector<std::string>& v, const char* what) {
    return std::any_of(v.begin(), v.end(),
                       [&](const std::string& n) { return n.find(what) != std::string::npos; });
}
constexpr const char* kExtraNote = "extra channel left out";

/// Changes tags of a file written by writeTestTiff.
template <class F> void editTags(const std::filesystem::path& p, F f) {
#if defined(_WIN32)
    TIFF* t = TIFFOpenW(p.c_str(), "r+");
#else
    TIFF* t = TIFFOpen(p.c_str(), "r+");
#endif
    ASSERT_NE(t, nullptr);
    f(t);
    ASSERT_EQ(TIFFRewriteDirectory(t), 1);
    TIFFClose(t);
}
void setExtraSample(const std::filesystem::path& p, uint16_t kind) {
    editTags(p, [&](TIFF* t) { TIFFSetField(t, TIFFTAG_EXTRASAMPLES, 1, &kind); });
}
/// The colour channels of `img` (its last channel left out).
ImageBuffer colourOf(const ImageBuffer& img) {
    const int ch = img.channels() - 1, bs = img.bits() / 8;
    ImageBuffer out = std::move(ImageBuffer::create(img.width(), img.height(), ch, img.bits()).value());
    for (int64_t y = 0; y < img.height(); ++y)
        for (int64_t x = 0; x < img.width(); ++x)
            std::memcpy(out.row(y) + x * ch * bs, img.row(y) + x * (ch + 1) * bs,
                        static_cast<size_t>(ch * bs));
    return out;
}
} // namespace

TEST(TiffRead, AFourthChannelThatIsNotTransparencyIsLeftOut) {
    // a scanner's infrared channel: ExtraSamples 0 (unspecified)
    using fk::test::TiffLayout;
    for (const TiffLayout layout : {TiffLayout::strips, TiffLayout::single_strip, TiffLayout::tiles})
        for (const bool planar : {false, true})
            for (const int ch : {4, 2}) {
                TempDir dir;
                const ImageBuffer img = fk::test::makePatternImage(150, 90, ch, 16, 7);
                fk::test::TestTiffOptions o;
                o.layout = layout;
                o.planarSeparate = planar;
                o.compression = COMPRESSION_LZW;
                o.dpi = 600;
                const auto p = dir / "ir.tif";
                fk::test::writeTestTiff(p, img, o);
                ASSERT_NO_FATAL_FAILURE(setExtraSample(p, EXTRASAMPLE_UNSPECIFIED));
                TiffOpenOptions strict;
                strict.maxCachedStripBytes =
                    layout == TiffLayout::single_strip ? 1 : strict.maxCachedStripBytes;
                auto src = openTiff(p, strict);
                ASSERT_TRUE(src.ok()) << src.error().message;
                ASSERT_EQ((*src)->info().channels, ch - 1);
                EXPECT_FALSE((*src)->info().hasAlpha);
                const ImageBuffer want = colourOf(img);
                std::vector<uint8_t> row(static_cast<size_t>(70) * (ch - 1) * 2 * 80);
                const size_t stride = static_cast<size_t>(70) * (ch - 1) * 2;
                ASSERT_TRUE((*src)->readRows(5, 80, 33, 70, row.data(), stride).ok());
                for (int64_t y = 0; y < 80; ++y)
                    ASSERT_EQ(
                        0, std::memcmp(row.data() + y * stride, want.row(5 + y) + 33 * (ch - 1) * 2, stride))
                        << "row " << y;
                auto whole = readImageFile(p);
                ASSERT_TRUE(whole.ok());
                EXPECT_TRUE(fk::test::sameSamples(*whole, want));
            }
}

TEST(TiffRead, PremultipliedColourIsReadAsStraightColour) {
    TempDir dir;
    for (const int bits : {8, 16}) {
        const int maxV = bits == 8 ? 255 : 65535;
        ImageBuffer img = std::move(ImageBuffer::create(4, 1, 4, bits).value());
        const double alpha[4] = {1.0, 0.5, 0.0, 0.25};
        auto put = [&](int x, int c, long v) {
            if (bits == 8)
                img.row(0)[x * 4 + c] = static_cast<uint8_t>(v);
            else
                reinterpret_cast<uint16_t*>(img.row(0))[x * 4 + c] = static_cast<uint16_t>(v);
        };
        for (int x = 0; x < 4; ++x) {
            for (int c = 0; c < 3; ++c)
                put(x, c, std::lround(alpha[x] * maxV * 0.2 * (c + 1)));
            put(x, 3, std::lround(alpha[x] * maxV));
        }
        const auto p = dir / ("pre" + std::to_string(bits) + ".tif");
        fk::test::writeTestTiff(p, img, {});
        ASSERT_NO_FATAL_FAILURE(setExtraSample(p, EXTRASAMPLE_ASSOCALPHA));
        ImageInfo info;
        auto got = readImageFile(p, &info);
        ASSERT_TRUE(got.ok());
        EXPECT_TRUE(info.hasAlpha);
        ASSERT_EQ(got->channels(), 4);
        for (const int x : {0, 1, 3})
            for (int c = 0; c < 3; ++c)
                EXPECT_NEAR(got->samplef(x, 0, c), 0.2 * (c + 1), 3.0 / maxV) << bits << " " << x << " " << c;
        EXPECT_EQ(got->sample16(2, 0, 0), 0) << "nothing is known of a fully transparent pixel";
        EXPECT_EQ(got->sample16(2, 0, 3), 0);
    }
}

TEST(Export, AnInfraredChannelIsNotWrittenAsTransparency) {
    auto s = makeScan(4, 16);
    ASSERT_NO_FATAL_FAILURE(setExtraSample(s->path, EXTRASAMPLE_UNSPECIFIED));
    auto src = openTiff(s->path);
    ASSERT_TRUE(src.ok());
    const ImageBuffer colour = colourOf(s->img);
    for (const FileFormat fmt : {FileFormat::tiff, FileFormat::png, FileFormat::jpeg, FileFormat::dng}) {
        ExportRequest r = cropRequest(s->dir / ("ir." + fileExtension(fmt)), 10, 20, 150, 200);
        r.write.format = fmt;
        r.allowDepthReduction = true;
        auto plan = planExport(**src, r);
        ASSERT_TRUE(plan.ok());
        EXPECT_TRUE(hasNote(plan->notes, kExtraNote));
        EXPECT_EQ(plan->outChannels, 3);
        auto rep = exportRegion(**src, r, {}, {});
        ASSERT_TRUE(rep.ok()) << rep.error().message;
        EXPECT_EQ(rep->channels, 3);
        EXPECT_TRUE(hasNote(rep->notes, kExtraNote));
        if (fmt != FileFormat::tiff && fmt != FileFormat::png) continue;
        auto img = readImageFile(rep->output);
        ASSERT_TRUE(img.ok());
        ASSERT_EQ(img->channels(), 3);
        for (int64_t y = 0; y < img->height(); ++y)
            ASSERT_EQ(0, std::memcmp(img->row(y), colour.row(20 + y) + 10 * 6, img->rowBytes()));
    }
    // a real transparency (as this program writes it) stays
    auto a = makeScan(4, 16);
    auto srcA = openTiff(a->path);
    ASSERT_TRUE(srcA.ok());
    auto rep = exportRegion(**srcA, cropRequest(a->dir / "a.tif", 10, 20, 150, 200), {}, {});
    ASSERT_TRUE(rep.ok());
    EXPECT_EQ(rep->channels, 4);
    EXPECT_FALSE(hasNote(rep->notes, kExtraNote));
}

TEST(Export, ARoundImageAreaIsCutOutOfAScanWithTransparencyToo) {
    // the same picture with and without an opaque alpha channel gives the same file content
    TempDir dir;
    const ImageBuffer rgb = fk::test::makePatternImage(320, 240, 3, 16, 5);
    ImageBuffer rgba = std::move(ImageBuffer::create(320, 240, 4, 16).value());
    for (int64_t y = 0; y < 240; ++y)
        for (int64_t x = 0; x < 320; ++x) {
            const uint16_t opaque = x < 160 ? 65535 : 30000;
            std::memcpy(rgba.row(y) + x * 8, rgb.row(y) + x * 6, 6);
            std::memcpy(rgba.row(y) + x * 8 + 6, &opaque, 2);
        }
    ImageInfo i3, i4;
    i3.photometric = i4.photometric = Photometric::rgb;
    i3.icc = i4.icc = Profile::sRGB().icc();
    i4.hasAlpha = true;
    auto s3 = makeBufferSource(rgb, i3), s4 = makeBufferSource(rgba, i4);
    for (const FileFormat fmt : {FileFormat::tiff, FileFormat::png, FileFormat::jpeg, FileFormat::dng})
        for (const bool convert : {false, true}) {
            if (convert && fmt == FileFormat::dng) continue;
            const std::string name = (convert ? "c." : "k.") + fileExtension(fmt);
            ExportRequest r = cropRequest(dir / ("rgb_" + name), 0, 0, 1, 1);
            r.region = Shape::fromEllipse({{160, 120}, 80, 80, 0});
            r.frame = rectQuad(60, 20, 260, 220);
            r.write.format = fmt;
            r.allowDepthReduction = true;
            if (convert) {
                r.color.kind = ColorPolicy::convert;
                r.color.icc = Profile::displayP3().icc();
            }
            auto a = exportRegion(*s3, r, {}, {});
            ASSERT_TRUE(a.ok()) << a.error().message;
            r.output = dir / ("rgba_" + name);
            auto plan = planExport(*s4, r);
            ASSERT_TRUE(plan.ok());
            auto b = exportRegion(*s4, r, {}, {});
            ASSERT_TRUE(b.ok()) << b.error().message;
            EXPECT_EQ(b->channels, a->channels);
            EXPECT_EQ(plan->outChannels, b->channels);
            const char* note = fmt == FileFormat::jpeg  ? "filled white"
                               : fmt == FileFormat::dng ? "keep the scanned frame"
                                                        : "transparent outside";
            EXPECT_TRUE(hasNote(plan->notes, note)) << name;
            EXPECT_TRUE(hasNote(b->notes, note)) << name;
            if (fmt == FileFormat::dng) continue;
            auto ia = readImageFile(a->output), ib = readImageFile(b->output);
            ASSERT_TRUE(ia.ok() && ib.ok());
            ASSERT_EQ(ia->size(), ib->size());
            ASSERT_EQ(ia->channels(), ib->channels());
            for (int64_t y = 0; y < ia->height(); ++y)
                for (int64_t x = 0; x < ia->width(); ++x)
                    for (int c = 0; c < ia->channels(); ++c) {
                        const double want = c == 3 && x >= 80 ? ia->sample16(x, y, 3) * (30000.0 / 65535.0)
                                                              : ia->sample16(x, y, c);
                        ASSERT_NEAR(ib->sample16(x, y, c), want, 1.0)
                            << name << " " << x << "," << y << " " << c;
                    }
        }
}

TEST(Export, ATurnedExportSwapsUnequalResolutions) {
    for (const FileFormat fmt : {FileFormat::tiff, FileFormat::png, FileFormat::jpeg})
        for (int k = 0; k < 4; ++k) {
            auto s = makeScan(3, 8, COMPRESSION_LZW, 600);
            ASSERT_NO_FATAL_FAILURE(
                editTags(s->path, [](TIFF* t) { TIFFSetField(t, TIFFTAG_YRESOLUTION, 300.0f); }));
            auto src = openTiff(s->path);
            ASSERT_TRUE(src.ok());
            ExportRequest r = cropRequest(s->dir / ("t." + fileExtension(fmt)), 10, 20, 150, 200);
            r.write.format = fmt;
            r.upright = k;
            auto rep = exportRegion(**src, r, {}, {});
            ASSERT_TRUE(rep.ok()) << rep.error().message;
            ImageInfo ii;
            ASSERT_TRUE(readImageFile(rep->output, &ii).ok());
            EXPECT_NEAR(ii.dpiX, k % 2 ? 300 : 600, 0.5) << k;
            EXPECT_NEAR(ii.dpiY, k % 2 ? 600 : 300, 0.5) << k;
            EXPECT_NEAR(rep->dpiX, ii.dpiX, 0.5);
            EXPECT_NEAR(rep->dpiY, ii.dpiY, 0.5);
        }
}

TEST(Export, GreyScansAreConvertedToAnRgbProfile) {
    for (const int bits : {8, 16})
        for (const int ch : {1, 2})
            for (const bool tagged : {false, true}) {
                TempDir dir;
                ImageBuffer img = std::move(ImageBuffer::create(256, 40, ch, bits).value());
                for (int64_t y = 0; y < 40; ++y)
                    for (int64_t x = 0; x < 256; ++x)
                        for (int c = 0; c < ch; ++c) {
                            const auto v = static_cast<uint16_t>(c == 1 ? 40000 : x * 257);
                            if (bits == 8)
                                img.row(y)[x * ch + c] = static_cast<uint8_t>(v / 257);
                            else
                                std::memcpy(img.row(y) + (x * ch + c) * 2, &v, 2);
                        }
                fk::test::TestTiffOptions o;
                if (tagged) o.icc = Profile::gray22().icc();
                fk::test::writeTestTiff(dir / "g.tif", img, o);
                auto src = openTiff(dir / "g.tif");
                ASSERT_TRUE(src.ok());
                for (const FileFormat fmt : {FileFormat::tiff, FileFormat::png, FileFormat::jpeg}) {
                    ExportRequest r = cropRequest(dir / ("o." + fileExtension(fmt)), 0, 0, 256, 40);
                    r.write.format = fmt;
                    r.allowDepthReduction = true;
                    r.color.kind = ColorPolicy::convert;
                    r.color.icc = Profile::sRGB().icc();
                    auto plan = planExport(**src, r);
                    ASSERT_TRUE(plan.ok());
                    auto rep = exportRegion(**src, r, {}, {});
                    ASSERT_TRUE(rep.ok()) << rep.error().message << " " << bits << " " << ch << " " << tagged;
                    const int want = ch == 2 && fmt != FileFormat::jpeg ? 4 : 3;
                    EXPECT_EQ(rep->channels, want);
                    EXPECT_EQ(plan->outChannels, want);
                    ImageInfo ii;
                    auto got = readImageFile(rep->output, &ii);
                    ASSERT_TRUE(got.ok());
                    EXPECT_EQ(ii.icc, Profile::sRGB().icc());
                    for (int64_t x = 0; x < 256; x += 5) {
                        // gamma 2.2 read, the sRGB curve written
                        const double lin = std::pow(x / 255.0, 2.2);
                        const double srgb =
                            lin <= 0.0031308 ? 12.92 * lin : 1.055 * std::pow(lin, 1 / 2.4) - 0.055;
                        for (int c = 0; c < 3; ++c)
                            EXPECT_NEAR(got->samplef(x, 20, c), srgb, 0.008) << x << " " << c;
                        if (want == 4) {
                            EXPECT_NEAR(got->samplef(x, 20, 3), 40000 / 65535.0, 0.003);
                        }
                    }
                }
            }
}

TEST(Export, ACancelledExportLeavesNoFile) {
    auto s = makeScan(3, 16);
    auto src = openTiff(s->path);
    ASSERT_TRUE(src.ok());
    const auto out = s->dir / "cancel_v001.tif";
    CancelToken c;
    // after the last rows were written, before the file is put in place
    auto rep = exportRegion(**src, cropRequest(out, 10, 20, 150, 60), c,
                            [&](double, std::string_view) { c.cancel(); });
    ASSERT_FALSE(rep.ok());
    EXPECT_EQ(rep.error().code, Errc::cancelled);
    EXPECT_FALSE(std::filesystem::exists(out));
    EXPECT_EQ(tempFiles(s->dir.path()), 0);
}
