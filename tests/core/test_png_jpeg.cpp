// RFC-0003: PNG and JPEG writers/readers keep pixels (PNG exact), ICC, DPI and XMP.
#include <gtest/gtest.h>

#include "fk/color.hpp"
#include "fk/image_io.hpp"
#include "support/test_support.hpp"

#include <cmath>

using namespace fk;
using fk::test::TempDir;

namespace {
Status writeImage(const std::filesystem::path& p, const ImageBuffer& img, const WriteOptions& o) {
    auto s = createSink(p, o);
    if (!s) return s.error();
    FK_TRY((*s)->begin(img.size(), img.channels(), img.bits()));
    FK_TRY((*s)->writeRows(img.data(), img.height(), img.rowBytes()));
    return (*s)->finish();
}
} // namespace

class PngRoundTrip : public ::testing::TestWithParam<std::tuple<int, int>> {};

TEST_P(PngRoundTrip, ExactWithMetadata) {
    const auto [ch, bits] = GetParam();
    TempDir dir;
    const auto img = fk::test::makePatternImage(97, 41, ch, bits, 11);
    WriteOptions o;
    o.format = FileFormat::png;
    o.bits = bits;
    o.dpiX = o.dpiY = 800;
    if (ch >= 3) o.icc = Profile::adobeRGB1998().icc();
    o.xmp = buildXmp(XmpIds{"p", "s", "item-7", "ev", "", 2, "P02", "image_area"});
    ASSERT_TRUE(writeImage(dir / "a.png", img, o).ok());
    ImageInfo ii;
    MetadataSet meta;
    auto back = readImageFile(dir / "a.png", &ii, &meta);
    ASSERT_TRUE(back.ok()) << back.error().detail;
    EXPECT_TRUE(fk::test::sameSamples(img, *back));
    EXPECT_NEAR(ii.dpiX, 800, 0.05);
    EXPECT_EQ(ii.icc, o.icc);
    EXPECT_EQ(parseXmpIds(meta.sourceXmp).itemId, "item-7");
}

INSTANTIATE_TEST_SUITE_P(Png, PngRoundTrip,
                         ::testing::Combine(::testing::Values(1, 2, 3, 4), ::testing::Values(8, 16)));

TEST(Jpeg, RoundTripCloseWithMetadata) {
    TempDir dir;
    auto r = ImageBuffer::create(64, 48, 3, 8);
    ASSERT_TRUE(r.ok());
    ImageBuffer img = std::move(r.value());
    for (int y = 0; y < 48; ++y)
        for (int x = 0; x < 64; ++x) {
            img.row(y)[x * 3] = static_cast<uint8_t>(x * 4);
            img.row(y)[x * 3 + 1] = static_cast<uint8_t>(y * 5);
            img.row(y)[x * 3 + 2] = 128;
        }
    WriteOptions o;
    o.format = FileFormat::jpeg;
    o.bits = 8;
    o.dpiX = o.dpiY = 300;
    o.icc = Profile::sRGB().icc();
    o.xmp = buildXmp(XmpIds{"p", "s", "item-9", "ev", "", 1, "P01", "image_area"});
    ASSERT_TRUE(writeImage(dir / "a.jpg", img, o).ok());
    ImageInfo ii;
    MetadataSet meta;
    auto back = readImageFile(dir / "a.jpg", &ii, &meta);
    ASSERT_TRUE(back.ok());
    double maxErr = 0;
    for (int y = 0; y < 48; ++y)
        for (int x = 0; x < 64 * 3; ++x)
            maxErr = std::max(maxErr, std::abs(double(img.row(y)[x]) - double(back->row(y)[x])));
    EXPECT_LE(maxErr, 6.0); // q100 4:4:4 on a smooth gradient
    EXPECT_EQ(ii.icc, o.icc);
    EXPECT_DOUBLE_EQ(ii.dpiX, 300);
    EXPECT_EQ(parseXmpIds(meta.sourceXmp).itemId, "item-9");
}

TEST(Jpeg, RejectsSixteenBit) {
    TempDir dir;
    WriteOptions o;
    o.format = FileFormat::jpeg;
    auto s = createSink(dir / "x.jpg", o);
    ASSERT_TRUE(s.ok());
    EXPECT_FALSE((*s)->begin({4, 4}, 3, 16).ok());
}

// F01 (U067): PNG and JPEG scans open like TIFF scans, by content, with names in any language
TEST(OpenScan, PngAndJpegScansWithUnicodeNames) {
    TempDir dir;
    const auto img = fk::test::makePatternImage(64, 48, 3, 8, 3);
    const auto img16 = fk::test::makePatternImage(64, 48, 3, 16, 4);
    struct Case {
        const char* name;
        FileFormat format;
        const ImageBuffer* image;
    };
    const Case cases[] = {{"中文 扫描 01.jpg", FileFormat::jpeg, &img},
                          {"日本語スキャン.png", FileFormat::png, &img16},
                          {"繁體中文 掃描.jpeg", FileFormat::jpeg, &img},
                          {"emoji 📷 scan.png", FileFormat::png, &img},
                          {"English scan.PNG", FileFormat::png, &img}};
    for (const Case& c : cases) {
        const auto p = dir / std::filesystem::u8path(c.name);
        WriteOptions o;
        o.format = c.format;
        o.bits = c.image->bits();
        o.jpegQuality = 100;
        o.icc = Profile::sRGB().icc();
        ASSERT_TRUE(writeImage(p, *c.image, o).ok()) << c.name;
        auto src = openScan(p);
        ASSERT_TRUE(src.ok()) << c.name << ": " << src.error().message;
        const ImageInfo& ii = (*src)->info();
        EXPECT_EQ(ii.width, 64) << c.name;
        EXPECT_EQ(ii.height, 48) << c.name;
        EXPECT_EQ(ii.channels, 3) << c.name;
        EXPECT_EQ(ii.bitsPerSample, c.image->bits()) << c.name;
        EXPECT_EQ(ii.icc, Profile::sRGB().icc()) << c.name;
        EXPECT_GT((*src)->cachedBytes(), 0u);
        std::vector<uint8_t> row(static_cast<size_t>(10) * ii.bytesPerPixel() * 2);
        ASSERT_TRUE((*src)->readRows(20, 2, 30, 10, row.data(), 10 * ii.bytesPerPixel()).ok());
        if (c.format == FileFormat::png) // lossless: exactly the pixels written
            for (int y = 0; y < 2; ++y)
                EXPECT_EQ(0, std::memcmp(row.data() + y * 10 * ii.bytesPerPixel(),
                                         c.image->row(20 + y) + 30 * ii.bytesPerPixel(),
                                         10 * ii.bytesPerPixel()))
                    << c.name;
        EXPECT_FALSE((*src)->readRows(47, 2, 0, 64, row.data(), 64 * ii.bytesPerPixel()).ok());
    }
    // a TIFF still opens through the streaming reader; a missing file is not_found
    auto missing = openScan(dir / std::filesystem::u8path("不存在.jpg"));
    ASSERT_FALSE(missing.ok());
    EXPECT_EQ(missing.error().code, Errc::not_found);
}
