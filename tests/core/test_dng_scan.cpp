// F01 (U067): Linear DNG scans open through openScan: the main image (also from a SubIFD behind a preview),
// black and white levels applied, ColorMatrix1 + AsShotNeutral turned into a linear camera profile. Camera
// raw (mosaic) DNGs are developed by LibRaw (camera white balance, ProPhoto RGB); a broken one is refused;
// graded-file reading (openTiff) still refuses DNG.
#include <gtest/gtest.h>

#include "fk/color.hpp"
#include "fk/geometry.hpp"
#include "fk/image_io.hpp"
#include "fk/util.hpp"
#include "support/test_support.hpp"

#include <tiffio.h>

#include <array>
#include <cmath>
#include <cstring>
#include <vector>

using namespace fk;
using fk::test::TempDir;

namespace {
struct DngSpec {
    uint16_t photometric = 34892;
    std::vector<float> colorMatrix;
    std::vector<float> neutral;
    float black = 0;
    uint32_t white = 65535;
    bool previewFirst = false;
};

/// Writes a 16-bit, 3-sample DNG with libtiff (ASCII path).
void writeDng(const std::filesystem::path& p, const std::vector<uint16_t>& px, uint32_t w, uint32_t h,
              const DngSpec& s) {
    TIFF* t = TIFFOpen(p.string().c_str(), "w");
    ASSERT_NE(t, nullptr);
    static const uint8_t ver[4] = {1, 4, 0, 0};
    auto colorTags = [&] {
        TIFFSetField(t, TIFFTAG_DNGVERSION, ver);
        if (!s.colorMatrix.empty())
            TIFFSetField(t, TIFFTAG_COLORMATRIX1, static_cast<uint16_t>(s.colorMatrix.size()),
                         s.colorMatrix.data());
        if (!s.neutral.empty())
            TIFFSetField(t, TIFFTAG_ASSHOTNEUTRAL, static_cast<uint16_t>(s.neutral.size()), s.neutral.data());
    };
    auto mainImage = [&](uint32_t subfile) {
        TIFFSetField(t, TIFFTAG_SUBFILETYPE, subfile);
        TIFFSetField(t, TIFFTAG_IMAGEWIDTH, w);
        TIFFSetField(t, TIFFTAG_IMAGELENGTH, h);
        TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, static_cast<uint16_t>(3));
        TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, static_cast<uint16_t>(16));
        TIFFSetField(t, TIFFTAG_PHOTOMETRIC, s.photometric);
        TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, h);
        if (s.black != 0) {
            float b[1] = {s.black};
            TIFFSetField(t, TIFFTAG_BLACKLEVEL, static_cast<uint16_t>(1), b);
        }
        uint32_t wl[1] = {s.white};
        TIFFSetField(t, TIFFTAG_WHITELEVEL, static_cast<uint16_t>(1), wl);
        for (uint32_t y = 0; y < h; ++y)
            TIFFWriteScanline(t, const_cast<uint16_t*>(px.data() + static_cast<size_t>(y) * w * 3), y, 0);
    };
    if (s.previewFirst) {
        uint64_t sub[1] = {0};
        TIFFSetField(t, TIFFTAG_SUBIFD, static_cast<uint16_t>(1), sub);
        colorTags();
        TIFFSetField(t, TIFFTAG_SUBFILETYPE, static_cast<uint32_t>(FILETYPE_REDUCEDIMAGE));
        TIFFSetField(t, TIFFTAG_IMAGEWIDTH, 2u);
        TIFFSetField(t, TIFFTAG_IMAGELENGTH, 2u);
        TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, static_cast<uint16_t>(3));
        TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, static_cast<uint16_t>(8));
        TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
        TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        uint8_t prev[6] = {255, 0, 0, 0, 255, 0};
        TIFFWriteScanline(t, prev, 0, 0);
        TIFFWriteScanline(t, prev, 1, 0);
        ASSERT_TRUE(TIFFWriteDirectory(t));
        mainImage(0);
    } else {
        colorTags();
        mainImage(0);
    }
    TIFFClose(t);
}

std::array<double, 3> mul(const std::array<double, 9>& m, const std::array<double, 3>& v) {
    return {m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[3] * v[0] + m[4] * v[1] + m[5] * v[2],
            m[6] * v[0] + m[7] * v[1] + m[8] * v[2]};
}
} // namespace

// the app's own Linear DNG export opens as a scan with the same pixels and the source's colorants
TEST(DngScan, OwnLinearDngExportRoundTrips) {
    TempDir dir;
    const auto img = fk::test::makePatternImage(40, 30, 3, 16, 7);
    auto lin = Profile::linearized(Profile::sRGB());
    ASSERT_TRUE(lin.ok());
    std::array<double, 9> m{};
    ASSERT_TRUE(lin->colorants(m));
    const auto inv = Mat3{m}.inverse();
    ASSERT_TRUE(inv.has_value());
    WriteOptions o;
    o.format = FileFormat::dng;
    o.bits = 16;
    o.compression = Compression::none;
    o.dngColorMatrix.assign(inv->m.begin(), inv->m.end());
    const auto p = dir.path() / fk::pathFromUtf8("夏の写真 線形.dng");
    auto sink = createSink(p, o);
    ASSERT_TRUE(sink.ok()) << sink.error().message;
    ASSERT_TRUE((*sink)->begin(img.size(), 3, 16).ok());
    ASSERT_TRUE((*sink)->writeRows(img.data(), img.height(), img.rowBytes()).ok());
    ASSERT_TRUE((*sink)->finish().ok());

    auto src = openScan(p);
    ASSERT_TRUE(src.ok()) << src.error().message << " / " << src.error().detail;
    const ImageInfo& ii = (*src)->info();
    EXPECT_EQ(ii.width, 40);
    EXPECT_EQ(ii.height, 30);
    EXPECT_EQ(ii.bitsPerSample, 16);
    EXPECT_EQ(ii.iccDescription, "Linear DNG camera RGB");
    auto prof = Profile::fromIcc(ii.icc);
    ASSERT_TRUE(prof.ok());
    std::array<double, 9> got{};
    ASSERT_TRUE(prof->colorants(got));
    for (size_t i = 0; i < 9; ++i)
        EXPECT_NEAR(got[i], m[i], 2e-3) << i;
    std::vector<uint8_t> rows(img.rowBytes() * 30);
    ASSERT_TRUE((*src)->readRows(0, 30, 0, 40, rows.data(), img.rowBytes()).ok());
    EXPECT_EQ(0, std::memcmp(rows.data(), img.data(), rows.size()));

    // graded-file reading still refuses a DNG, with its explanation
    auto graded = openTiff(p);
    ASSERT_FALSE(graded.ok());
    EXPECT_EQ(graded.error().code, Errc::unsupported_format);
}

// a third-party Linear DNG: preview in IFD 0, main image in a SubIFD, black/white levels, a white balance
TEST(DngScan, SubIfdLevelsAndNeutral) {
    TempDir dir;
    const uint32_t w = 8, h = 4;
    std::vector<uint16_t> px(static_cast<size_t>(w) * h * 3);
    for (size_t i = 0; i < px.size(); ++i)
        px[i] = static_cast<uint16_t>(1000 + (i * 977) % 59001);
    DngSpec s;
    s.colorMatrix = {1.2f, -0.3f, -0.1f, -0.4f, 1.3f, 0.1f, 0.0f, 0.2f, 0.8f};
    s.neutral = {0.5f, 1.0f, 0.8f};
    s.black = 1000;
    s.white = 60000;
    s.previewFirst = true;
    const auto p = dir / "third_party.dng";
    writeDng(p, px, w, h, s);

    auto src = openScan(p);
    ASSERT_TRUE(src.ok()) << src.error().message << " / " << src.error().detail;
    EXPECT_EQ((*src)->info().width, 8); // the main image, not the 2×2 preview
    std::vector<uint16_t> out(px.size());
    {
        auto st = (*src)->readRows(0, h, 0, w, reinterpret_cast<uint8_t*>(out.data()), w * 6);
        ASSERT_TRUE(st.ok()) << st.error().message << " / " << st.error().detail;
    }
    for (size_t i = 0; i < px.size(); ++i) {
        const double want = std::clamp((px[i] - 1000.0) * 65535.0 / 59000.0 + 0.5, 0.0, 65535.0);
        EXPECT_EQ(out[i], static_cast<uint16_t>(want)) << i;
    }
    // the as-shot neutral maps to D50 white
    auto prof = Profile::fromIcc((*src)->info().icc);
    ASSERT_TRUE(prof.ok());
    std::array<double, 9> c{};
    ASSERT_TRUE(prof->colorants(c));
    const auto white = mul(c, {0.5, 1.0, 0.8});
    EXPECT_NEAR(white[0], 0.9642, 2e-3);
    EXPECT_NEAR(white[1], 1.0, 2e-3);
    EXPECT_NEAR(white[2], 0.8249, 2e-3);
}

namespace {
/// A camera's mosaic DNG: one 16-bit sample per pixel under an RGGB colour filter, 12-bit white level, the
/// camera seeing XYZ directly (ColorMatrix1 = identity) and neutral white balance. A bright square in the
/// middle of a mid-grey field.
void writeMosaicDng(const std::filesystem::path& p, uint32_t w, uint32_t h) {
    TIFF* t = TIFFOpen(p.string().c_str(), "w");
    ASSERT_NE(t, nullptr);
    static const uint8_t ver[4] = {1, 4, 0, 0};
    TIFFSetField(t, TIFFTAG_SUBFILETYPE, 0u);
    TIFFSetField(t, TIFFTAG_IMAGEWIDTH, w);
    TIFFSetField(t, TIFFTAG_IMAGELENGTH, h);
    TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, static_cast<uint16_t>(1));
    TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, static_cast<uint16_t>(16));
    TIFFSetField(t, TIFFTAG_PHOTOMETRIC, static_cast<uint16_t>(32803));
    TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, h);
    TIFFSetField(t, TIFFTAG_MAKE, "FrameKeeper");
    TIFFSetField(t, TIFFTAG_MODEL, "Test Mosaic");
    TIFFSetField(t, TIFFTAG_DNGVERSION, ver);
    TIFFSetField(t, TIFFTAG_UNIQUECAMERAMODEL, "FrameKeeper Test Mosaic");
    const uint16_t dim[2] = {2, 2};
    TIFFSetField(t, TIFFTAG_CFAREPEATPATTERNDIM, dim);
    const uint8_t pat[4] = {0, 1, 1, 2}; // R G / G B
    TIFFSetField(t, TIFFTAG_CFAPATTERN, static_cast<uint16_t>(4), pat);
    float cm[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    TIFFSetField(t, TIFFTAG_COLORMATRIX1, static_cast<uint16_t>(9), cm);
    float neutral[3] = {1, 1, 1};
    TIFFSetField(t, TIFFTAG_ASSHOTNEUTRAL, static_cast<uint16_t>(3), neutral);
    uint32_t wl[1] = {4095};
    TIFFSetField(t, TIFFTAG_WHITELEVEL, static_cast<uint16_t>(1), wl);
    std::vector<uint16_t> row(w);
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            const bool inside = x >= w / 4 && x < 3 * w / 4 && y >= h / 4 && y < 3 * h / 4;
            row[x] = inside ? 3000 : 600;
        }
        ASSERT_EQ(TIFFWriteScanline(t, row.data(), y, 0), 1);
    }
    TIFFClose(t);
}

uint16_t sampleAt(const ImageBuffer& b, int64_t x, int64_t y, int c) {
    uint16_t v;
    std::memcpy(&v, b.row(y) + (static_cast<size_t>(x) * 3 + c) * 2, 2);
    return v;
}
} // namespace

TEST(DngScan, CameraMosaicDngIsDeveloped) {
    TempDir dir;
    writeMosaicDng(dir / "mosaic.dng", 96, 64);
    // a Chinese / Japanese file name reaches LibRaw intact (wide-character open on Windows)
    const auto named = dir.path() / pathFromUtf8("相片_写真_mosaic.dng");
    std::filesystem::rename(dir / "mosaic.dng", named);
    auto src = openScan(named);
    ASSERT_TRUE(src.ok()) << src.error().message << " " << src.error().detail;
    const ImageInfo& ii = (*src)->info();
    EXPECT_EQ(ii.format, FileFormat::raw);
    EXPECT_EQ(ii.channels, 3);
    EXPECT_EQ(ii.bitsPerSample, 16);
    EXPECT_GE(ii.width, 90);
    EXPECT_GE(ii.height, 60);
    EXPECT_NE(ii.iccDescription.find("ProPhoto"), std::string::npos) << ii.iccDescription;
    auto img = readImageFile(named);
    ASSERT_TRUE(img.ok()) << img.error().message;
    const int64_t cx = img->width() / 2, cy = img->height() / 2;
    for (int c = 0; c < 3; ++c) {
        EXPECT_GT(sampleAt(*img, cx, cy, c), sampleAt(*img, 4, 4, c) + 5000) << "channel " << c;
        // neutral grey stays neutral (camera white balance 1:1:1, identity matrix)
        EXPECT_NEAR(sampleAt(*img, 4, 4, c), sampleAt(*img, 4, 4, 1), 2500) << "channel " << c;
    }
}

TEST(DngScan, CameraRawThatIsNotOneIsRefused) {
    TempDir dir;
    {
        std::FILE* f = std::fopen((dir / "junk.nef").string().c_str(), "wb");
        ASSERT_NE(f, nullptr);
        for (int i = 0; i < 4096; ++i)
            std::fputc((i * 37) & 0xff, f);
        std::fclose(f);
    }
    auto a = openScan(dir / "junk.nef");
    ASSERT_FALSE(a.ok());
    EXPECT_EQ(a.error().code, Errc::unsupported_format);
    EXPECT_NE(a.error().message.find("camera raw"), std::string::npos) << a.error().message;
}

TEST(DngScan, BrokenMosaicAndMissingMatrixAreRefused) {
    TempDir dir;
    std::vector<uint16_t> px(4 * 2 * 3, 100);
    DngSpec cfa; // three samples per pixel under a colour filter: not a camera's file
    cfa.photometric = 32803;
    cfa.colorMatrix = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    writeDng(dir / "mosaic.dng", px, 4, 2, cfa);
    auto a = openScan(dir / "mosaic.dng");
    ASSERT_FALSE(a.ok());

    DngSpec noMatrix;
    writeDng(dir / "nomatrix.dng", px, 4, 2, noMatrix);
    auto b = openScan(dir / "nomatrix.dng");
    ASSERT_FALSE(b.ok());
    EXPECT_EQ(b.error().code, Errc::unsupported_format);
}
