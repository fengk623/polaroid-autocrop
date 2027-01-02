// RFC-0003: PNG and JPEG writers/readers keep pixels (PNG exact), ICC, DPI and XMP.
#include <gtest/gtest.h>

#include "fk/color.hpp"
#include "fk/export.hpp"
#include "fk/hash.hpp"
#include "fk/image_io.hpp"
#include "fk/util.hpp"
#include "support/test_support.hpp"

#include <webp/encode.h>
#include <webp/mux.h>

#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#endif

#include <cmath>
#include <cstdio>
#include <fstream>
#include <vector>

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

// ExifTool and some editors write the XMP packet behind the picture: the print's id was not found there.
TEST(Png, TheXmpPacketIsFoundBehindThePicture) {
    TempDir dir;
    WriteOptions o;
    o.format = FileFormat::png;
    o.xmp = buildXmp(XmpIds{"p", "s", "item-7", "ev", "", 2, "P02", "image_area"});
    ASSERT_TRUE(writeImage(dir / "a.png", fk::test::makePatternImage(97, 41, 3, 8, 11), o).ok());
    std::ifstream in(dir / "a.png", std::ios::binary);
    std::string b((std::istreambuf_iterator<char>(in)), {});
    const auto byte = [&](size_t i) { return static_cast<uint32_t>(static_cast<unsigned char>(b[i])); };
    const size_t at = b.find("iTXt") - 4;
    const size_t n = (byte(at) << 24 | byte(at + 1) << 16 | byte(at + 2) << 8 | byte(at + 3)) + 12;
    const std::string chunk = b.substr(at, n);
    b.erase(at, n);
    b.insert(b.size() - 12, chunk); // before IEND
    std::ofstream(dir / "b.png", std::ios::binary) << b;
    auto x = readXmpPacket(dir / "b.png");
    ASSERT_TRUE(x.ok());
    EXPECT_EQ(parseXmpIds(*x).itemId, "item-7");
}

INSTANTIATE_TEST_SUITE_P(Png, PngRoundTrip,
                         ::testing::Combine(::testing::Values(1, 2, 3, 4), ::testing::Values(8, 16)));

// A resolution in one direction only, or one no picture can have, says nothing. Such a scan was
// read and then could not be exported: the writers leave the tag out, and the check of the written file
// missed it.
TEST(ImageFile, AResolutionThatSaysNothingIsNone) {
    TempDir dir;
    const std::tuple<FileFormat, double> cases[] = {{FileFormat::png, 0.001}, // written as 0
                                                    {FileFormat::jpeg, 0.001},
                                                    {FileFormat::tiff, 0.001},
                                                    {FileFormat::png, 5e7}};
    for (const auto& [in, dpiY] : cases) {
        WriteOptions o;
        o.format = in;
        o.bits = 8;
        o.dpiX = 300;
        o.dpiY = dpiY;
        const auto path = dir / (std::to_string(dpiY) + "." + fileExtension(in));
        ASSERT_TRUE(writeImage(path, fk::test::makePatternImage(97, 61, 3, 8, 11), o).ok());
        auto src = openScan(path);
        ASSERT_TRUE(src.ok()) << src.error().message;
        EXPECT_EQ((*src)->info().dpiX, 0.0);
        EXPECT_EQ((*src)->info().dpiY, 0.0);
        for (const FileFormat out : {FileFormat::tiff, FileFormat::png, FileFormat::jpeg}) {
            ExportRequest r;
            r.region = Shape::fromQuad(rectQuad(5, 5, 60, 50));
            r.frame = r.region.quad;
            r.write.format = out;
            r.output = dir / (std::to_string(dpiY) + fileExtension(in) + "." + fileExtension(out));
            auto rep = exportRegion(**src, r, {}, {});
            EXPECT_TRUE(rep.ok()) << fileExtension(in) << " " << fileExtension(out) << " "
                                  << (rep.ok() ? "" : rep.error().message);
        }
    }
}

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

// U084: libjpeg-turbo's SIMD code (SSE2 and AVX2 on x86-64, NEON on arm64) is built in. A JPEG must still
// open as the pixels the library's plain C code gives, and be written as the same bytes, on every platform:
// the digests below were taken with the C build (cmake/deps with -DFK_JPEG_SIMD=OFF) on Linux x86-64.
// tests/data/jpeg holds one small file per chroma layout, since each layout runs other SIMD routines;
// polaroid_23-1k is a real phone picture (4:2:0).
// A new libjpeg-turbo version may change the written bytes: compare the pixels of the files with those of the
// version before, then replace the digests.
namespace {
std::string pixelDigest(const ImageBuffer& img) {
    Sha256 h;
    const std::string head = std::to_string(img.width()) + "x" + std::to_string(img.height()) + "x" +
                             std::to_string(img.channels()) + "x" + std::to_string(img.bits()) + ":";
    h.update(head.data(), head.size());
    h.update(img.data(), img.rowBytes() * static_cast<size_t>(img.height()));
    return h.finishHex();
}
} // namespace

TEST(Jpeg, PixelsAndBytesAreTheSameOnEveryBuild) {
    struct Opened {
        const char* dir;
        const char* file;
        const char* pixels;
    };
    const Opened opened[] = {
        {FK_JPEG_DIR, "s420.jpg", "df34544d12cf55a011efcd0389bc2e2a985dc1820c5841c8a2aa385cd2731bb0"},
        {FK_JPEG_DIR, "s422.jpg", "be6fa117e95c3c1adbf4c4e9348e2a2ee66590148a7502761768a14ca8a4e52a"},
        {FK_JPEG_DIR, "s440.jpg", "df3d83cce3be95ea06de4b24e970c83e49272d1d7d2e271b0e240101e1d0d13c"},
        {FK_JPEG_DIR, "s411.jpg", "c4cc44a61a8236c6546825c0eefb579a76ffb7ffe88f0645e195214ca32ca326"},
        {FK_JPEG_DIR, "s420-restart.jpg", "df34544d12cf55a011efcd0389bc2e2a985dc1820c5841c8a2aa385cd2731bb0"},
        {FK_JPEG_DIR, "s420-progressive.jpg",
         "3f55903053f7f6f003d0c70fd9f4773c45da4e20fc3a6fcd5ff6f2ce0b8f5015"},
        {FK_JPEG_DIR, "s444-progressive.jpg",
         "46ec272e05ad697c41633ef39d607d8217728db3b54808f1965fe5964d272911"},
        {FK_JPEG_DIR, "gray.jpg", "94cd17912acc1acb3cbc85c25690f63613cc78eb17593a494c6d6ba82fa78cde"},
        {FK_REAL_DIR, "polaroid_23-1k.jpg",
         "216bede16a64312045d6b4a802f6a9ad352e2dbc81f17511f8deb8cef89644f2"},
    };
    for (const Opened& c : opened) {
        auto img = readImageFile(std::filesystem::path(c.dir) / c.file);
        ASSERT_TRUE(img.ok()) << c.file << ": " << img.error().detail;
        EXPECT_EQ(pixelDigest(*img), c.pixels) << c.file;
    }

    // written as the exporter writes (4:4:4, optimised Huffman tables), then opened again
    struct Written {
        int w, h, channels, quality;
        const char* bytes;
        const char* pixels;
    };
    const Written written[] = {
        {257, 131, 3, 92, "1bbd6c6768002aaf4114ec9447c824e84294c71051139ab10763421b4644ee19",
         "19f79d8dd172783a7a1f224186f91a3743f614e47fdbaac3a818bc2430169521"},
        {257, 131, 3, 100, "ae5c44e11ea0170bba513fa97fe4e109cd7336333fae319ee681f515ff8d6f5f",
         "bf0fbc1fe6cd947ebc4d8a7a82107087dc8f4b5faddd0d3e81fa15b1e4b7406a"},
        {64, 40, 3, 60, "80909e9de2050e90749a24eccef5d068d2d13a8a72157c873836d20220c72bdf",
         "41751fa7b0bd2aa45f451aa445b073aa690050b3567e5809c75220e0614c2dee"},
        {131, 257, 1, 92, "09bd0b15ef68944498c622d3cc92dd51ace37804fa1964edcd11062600562eac",
         "e83b2a4e0f15872a810bb950a083b08b77a0f061d736a475482f4322787d8062"},
        {1, 1, 3, 92, "225c6c1f811f4fb42c43bc7894a5ac863e4ab0ebe6a2b895ae77c3c3fb5e9e21",
         "fdcfd48c16f2c7f37e5a2ab49f777d83d4c35b4e35397f0d9b95e729c08aa3b3"},
    };
    TempDir dir;
    for (const Written& c : written) {
        const std::string name = std::to_string(c.w) + "x" + std::to_string(c.h) + "x" +
                                 std::to_string(c.channels) + " q" + std::to_string(c.quality);
        // smooth colour with texture, like a picture: the pattern image alone is noise in every sample
        ImageBuffer img = fk::test::makePatternImage(c.w, c.h, c.channels, 8, 5);
        for (int64_t y = 0; y < img.height(); ++y)
            for (int64_t x = 0; x < img.width(); ++x)
                for (int ch = 0; ch < c.channels; ++ch) {
                    uint8_t& v = img.row(y)[x * c.channels + ch];
                    v = static_cast<uint8_t>(((x * 3 + y * 2 + ch * 60) % 200) + v % 24);
                }
        WriteOptions o;
        o.format = FileFormat::jpeg;
        o.bits = 8;
        o.jpegQuality = c.quality;
        const auto p = dir / (name + ".jpg");
        ASSERT_TRUE(writeImage(p, img, o).ok()) << name;
        auto sha = sha256File(p);
        ASSERT_TRUE(sha.ok()) << name;
        EXPECT_EQ(*sha, c.bytes) << name << " (file bytes)";
        auto back = readImageFile(p);
        ASSERT_TRUE(back.ok()) << name << ": " << back.error().detail;
        EXPECT_EQ(pixelDigest(*back), c.pixels) << name << " (pixels)";
    }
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
        const auto p = dir.path() / fk::pathFromUtf8(c.name);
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
        if (c.format == FileFormat::png) { // lossless: exactly the pixels written
            for (int y = 0; y < 2; ++y)
                EXPECT_EQ(0, std::memcmp(row.data() + y * 10 * ii.bytesPerPixel(),
                                         c.image->row(20 + y) + 30 * ii.bytesPerPixel(),
                                         10 * ii.bytesPerPixel()))
                    << c.name;
        }
        EXPECT_FALSE((*src)->readRows(47, 2, 0, 64, row.data(), 64 * ii.bytesPerPixel()).ok());
    }
    // a TIFF still opens through the streaming reader; a missing file is not_found
    auto missing = openScan(dir.path() / fk::pathFromUtf8("不存在.jpg"));
    ASSERT_FALSE(missing.ok());
    EXPECT_EQ(missing.error().code, Errc::not_found);
}

// U067: a still WebP scan (lossless, with an ICC profile and XMP), names in any language; HEIC goes through
// the system decoder (macOS, Windows) or is refused with an explanation (other systems)
TEST(OpenScan, WebpScanWithProfileAndUnicodeName) {
    TempDir dir;
    const auto img = fk::test::makePatternImage(64, 48, 3, 8, 5);
    uint8_t* enc = nullptr;
    const size_t n = WebPEncodeLosslessRGB(img.data(), 64, 48, static_cast<int>(img.rowBytes()), &enc);
    ASSERT_GT(n, 0u);
    WebPMux* mux = WebPMuxNew();
    const WebPData bits{enc, n};
    ASSERT_EQ(WebPMuxSetImage(mux, &bits, 1), WEBP_MUX_OK);
    const auto icc = Profile::sRGB().icc();
    const WebPData iccData{icc.data(), icc.size()};
    ASSERT_EQ(WebPMuxSetChunk(mux, "ICCP", &iccData, 1), WEBP_MUX_OK);
    const std::string xmp = "<x:xmpmeta xmlns:x='adobe:ns:meta/'/>";
    const WebPData xmpData{reinterpret_cast<const uint8_t*>(xmp.data()), xmp.size()};
    ASSERT_EQ(WebPMuxSetChunk(mux, "XMP ", &xmpData, 1), WEBP_MUX_OK);
    WebPData out{};
    ASSERT_EQ(WebPMuxAssemble(mux, &out), WEBP_MUX_OK);
    WebPMuxDelete(mux);
    WebPFree(enc);
    for (const char* name : {"夏の写真.webp", "中文扫描.WEBP"}) {
        const auto p = dir.path() / fk::pathFromUtf8(name);
        {
            std::ofstream f(p, std::ios::binary);
            f.write(reinterpret_cast<const char*>(out.bytes), static_cast<std::streamsize>(out.size));
        }
        auto src = openScan(p);
        ASSERT_TRUE(src.ok()) << name << ": " << src.error().message;
        const ImageInfo& ii = (*src)->info();
        EXPECT_EQ(ii.width, 64);
        EXPECT_EQ(ii.height, 48);
        EXPECT_EQ(ii.channels, 3);
        EXPECT_EQ(ii.format, FileFormat::webp);
        EXPECT_EQ(ii.icc, icc);
        EXPECT_EQ((*src)->metadata().sourceXmp, xmp);
        std::vector<uint8_t> rows(img.rowBytes() * 48);
        ASSERT_TRUE((*src)->readRows(0, 48, 0, 64, rows.data(), img.rowBytes()).ok());
        EXPECT_EQ(0, std::memcmp(rows.data(), img.data(), rows.size())) << name; // lossless
        auto x = readXmpPacket(p);
        ASSERT_TRUE(x.ok());
        EXPECT_EQ(*x, xmp);
    }
    WebPDataClear(&out);
}

#if defined(__APPLE__)
// ImageIO gives the pixels as the sensor did: an upright phone photo stood on its side.
TEST(OpenScan, AHeicPhotoIsTurnedAsItsOrientationSays) {
    TempDir dir;
    const int w = 64, h = 48;
    std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4, 255); // white, the left half black
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w / 2; ++x)
            for (int c = 0; c < 3; ++c)
                px[static_cast<size_t>(y * w + x) * 4 + c] = 0;
    const auto p = dir / "photo.heic";
    const std::string u8 = pathToUtf8(p);
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef ctx = CGBitmapContextCreate(px.data(), w, h, 8, static_cast<size_t>(w) * 4, cs,
                                             static_cast<CGBitmapInfo>(kCGImageAlphaNoneSkipLast));
    CGImageRef img = CGBitmapContextCreateImage(ctx);
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8*>(u8.data()),
                                                           static_cast<CFIndex>(u8.size()), false);
    bool written = false;
    if (CGImageDestinationRef to = CGImageDestinationCreateWithURL(url, CFSTR("public.heic"), 1, nullptr)) {
        const int six = 6; // turned a quarter clockwise to be seen upright
        CFNumberRef o = CFNumberCreate(nullptr, kCFNumberIntType, &six);
        const void* keys[] = {kCGImagePropertyOrientation};
        const void* values[] = {o};
        CFDictionaryRef props = CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks,
                                                   &kCFTypeDictionaryValueCallBacks);
        CGImageDestinationAddImage(to, img, props);
        written = CGImageDestinationFinalize(to);
        CFRelease(props);
        CFRelease(o);
        CFRelease(to);
    }
    CFRelease(url);
    CGImageRelease(img);
    CGContextRelease(ctx);
    CGColorSpaceRelease(cs);
    if (!written) GTEST_SKIP() << "this Mac cannot write HEIC";
    auto src = openScan(p);
    ASSERT_TRUE(src.ok()) << src.error().message;
    ASSERT_EQ((*src)->info().width, h);
    ASSERT_EQ((*src)->info().height, w);
    auto b = readImageFile(p);
    ASSERT_TRUE(b.ok());
    EXPECT_LT(b->sample16(h / 2, 8, 0), 8000) << "the left side is the top now";
    EXPECT_GT(b->sample16(h / 2, w - 8, 0), 57000);
}
#endif

TEST(OpenScan, HeicGoesThroughTheSystemDecoder) {
    TempDir dir;
    // a minimal ISO-BMFF header with the "heic" brand: recognised as HEIC, then decoded by the system
    const unsigned char ftyp[] = {0, 0, 0, 24, 'f', 't', 'y', 'p', 'h', 'e', 'i', 'c',
                                  0, 0, 0, 0,  'm', 'i', 'f', '1', 'h', 'e', 'i', 'c'};
    const auto p = dir.path() / fk::pathFromUtf8("日本語の写真.heic");
    {
        std::ofstream f(p, std::ios::binary);
        f.write(reinterpret_cast<const char*>(ftyp), sizeof(ftyp));
    }
    auto src = openScan(p);
    ASSERT_FALSE(src.ok()); // a header without an image never opens, and never crashes
#if defined(__APPLE__) || defined(_WIN32)
    EXPECT_TRUE(src.error().code == Errc::damaged_file || src.error().code == Errc::capability)
        << src.error().message;
#else
    EXPECT_EQ(src.error().code, Errc::unsupported_format);
    EXPECT_NE(src.error().message.find("HEIC"), std::string::npos);
#endif
}

namespace {
/// An 8-bit RGB picture whose every pixel is different enough to find where it went
ImageBuffer gradient(int w, int h) {
    auto r = ImageBuffer::create(w, h, 3, 8);
    ImageBuffer img = std::move(r.value());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t* p = img.row(y) + x * 3;
            p[0] = static_cast<uint8_t>(x * 255 / (w - 1));
            p[1] = static_cast<uint8_t>(y * 255 / (h - 1));
            p[2] = 128;
        }
    return img;
}

std::string readBytes(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

void writeBytes(const std::filesystem::path& p, const std::string& b) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(b.data(), static_cast<std::streamsize>(b.size()));
}

/// An APP1 EXIF segment (little-endian TIFF) with Orientation and, when dpi > 0, X/YResolution in inches
std::string exifSegment(int orientation, unsigned dpi) {
    std::string t = "II";
    auto u16 = [&](unsigned v) {
        t.push_back(static_cast<char>(v & 0xFF));
        t.push_back(static_cast<char>(v >> 8 & 0xFF));
    };
    auto u32 = [&](unsigned v) {
        u16(v & 0xFFFF);
        u16(v >> 16);
    };
    u16(42);
    u32(8);
    const unsigned n = dpi ? 4 : 1;
    u16(n);
    const unsigned data = 8 + 2 + n * 12 + 4; // the two rationals after IFD0
    u16(0x0112);
    u16(3);
    u32(1);
    u16(static_cast<unsigned>(orientation));
    u16(0);
    if (dpi) {
        u16(0x011A);
        u16(5);
        u32(1);
        u32(data);
        u16(0x011B);
        u16(5);
        u32(1);
        u32(data + 8);
        u16(0x0128);
        u16(3);
        u32(1);
        u16(2);
        u16(0);
    }
    u32(0);
    if (dpi) {
        u32(dpi);
        u32(1);
        u32(dpi);
        u32(1);
    }
    const std::string body = std::string("Exif\0\0", 6) + t;
    const size_t len = body.size() + 2;
    return std::string("\xFF\xE1", 2) + static_cast<char>(len >> 8) + static_cast<char>(len & 0xFF) + body;
}
} // namespace

// #100 (backend test, 2026-12-18): a cut-off JPEG (interrupted copy or download) is refused, never shown with
// a grey lower part in which a print can be "found".
TEST(Jpeg, CutOffFileIsRefusedAsDamaged) {
    TempDir dir;
    WriteOptions o;
    o.format = FileFormat::jpeg;
    o.bits = 8;
    o.jpegQuality = 95;
    ASSERT_TRUE(writeImage(dir / "whole.jpg", gradient(640, 480), o).ok());
    const std::string whole = readBytes(dir / "whole.jpg");
    ASSERT_TRUE(readImageFile(dir / "whole.jpg").ok());
    for (const size_t keep : {whole.size() / 2, whole.size() - 1024}) {
        const auto p = dir.path() / pathFromUtf8("切れた " + std::to_string(keep) + ".jpg");
        writeBytes(p, whole.substr(0, keep));
        auto r = readImageFile(p);
        ASSERT_FALSE(r.ok()) << keep << " of " << whole.size() << " bytes";
        EXPECT_EQ(r.error().code, Errc::damaged_file);
        auto s = openScan(p);
        ASSERT_FALSE(s.ok());
        EXPECT_EQ(s.error().code, Errc::damaged_file);
    }
}

// #103 (backend test, 2026-12-18): odd SOS parameters for a sequential JPEG (Se = 0, written by some phone
// cameras) are a warning only: libjpeg decodes the whole picture, so the file opens.
TEST(Jpeg, OddSosParametersStillOpen) {
    TempDir dir;
    WriteOptions o;
    o.format = FileFormat::jpeg;
    o.bits = 8;
    o.jpegQuality = 95;
    ASSERT_TRUE(writeImage(dir / "ok.jpg", gradient(320, 200), o).ok());
    std::string b = readBytes(dir / "ok.jpg");
    const size_t sos = b.find("\xFF\xDA");
    ASSERT_NE(sos, std::string::npos);
    const size_t n = static_cast<unsigned char>(b[sos + 4]); // components in the scan
    const size_t se = sos + 5 + 2 * n + 1;                   // after Ss
    ASSERT_EQ(static_cast<unsigned char>(b[se]), 63u);
    b[se] = 0;
    writeBytes(dir / "se0.jpg", b);
    auto r = readImageFile(dir / "se0.jpg");
    ASSERT_TRUE(r.ok()) << r.error().message << " — " << r.error().detail;
    EXPECT_EQ(r->width(), 320);
}

// #101 (backend test, 2026-12-18): a JPEG is shown the way EXIF Orientation says (as in every viewer), and a
// resolution that is only in EXIF is read.
TEST(Jpeg, ExifOrientationAndResolutionAreApplied) {
    TempDir dir;
    const ImageBuffer upright = gradient(64, 40);
    WriteOptions o;
    o.format = FileFormat::jpeg;
    o.bits = 8;
    o.jpegQuality = 100;
    o.dpiX = o.dpiY = 0;
    ASSERT_TRUE(writeImage(dir / "plain.jpg", upright, o).ok());
    auto plain = readImageFile(dir / "plain.jpg");
    ASSERT_TRUE(plain.ok());
    const std::string bytes = readBytes(dir / "plain.jpg");
    // the stored pixels for each orientation are those of `plain` turned back, so after the turn every
    // orientation gives `plain` again; here: the stored file is `plain`, and the pixel the viewer shows at
    // the top left is checked against where that orientation takes it from
    for (int orientation = 1; orientation <= 8; ++orientation) {
        const auto p = dir.path() / pathFromUtf8("向き" + std::to_string(orientation) + ".jpg");
        writeBytes(p, bytes.substr(0, 2) + exifSegment(orientation, 300) + bytes.substr(2));
        ImageInfo ii;
        auto r = readImageFile(p, &ii);
        ASSERT_TRUE(r.ok()) << orientation << ": " << r.error().message;
        const bool swap = orientation >= 5;
        EXPECT_EQ(r->width(), swap ? 40 : 64) << orientation;
        EXPECT_EQ(r->height(), swap ? 64 : 40) << orientation;
        EXPECT_EQ(ii.width, r->width());
        EXPECT_NEAR(ii.dpiX, 300, 0.01) << orientation;
        // shown top-left pixel: which stored corner it comes from
        const int64_t W = 64, H = 40;
        int64_t sx = 0, sy = 0;
        switch (orientation) {
        case 2:
            sx = W - 1;
            break;
        case 3:
            sx = W - 1;
            sy = H - 1;
            break;
        case 4:
            sy = H - 1;
            break;
        case 6:
            sy = H - 1;
            break;
        case 7:
            sx = W - 1;
            sy = H - 1;
            break;
        case 8:
            sx = W - 1;
            break;
        default:
            break;
        }
        for (int c = 0; c < 3; ++c)
            EXPECT_EQ(r->row(0)[c], plain->row(sy)[sx * 3 + c])
                << "orientation " << orientation << " channel " << c;
        // and the shown top-right pixel
        int64_t tx = W - 1, ty = 0;
        switch (orientation) {
        case 2:
            tx = 0;
            break;
        case 3:
            tx = 0;
            ty = H - 1;
            break;
        case 4:
            ty = H - 1;
            break;
        case 5:
            tx = 0;
            ty = H - 1;
            break;
        case 6:
            tx = 0;
            ty = 0;
            break;
        case 7:
            tx = W - 1;
            ty = 0;
            break;
        case 8:
            tx = W - 1;
            ty = H - 1;
            break;
        default:
            break;
        }
        const int64_t rx = r->width() - 1;
        for (int c = 0; c < 3; ++c)
            EXPECT_EQ(r->row(0)[rx * 3 + c], plain->row(ty)[tx * 3 + c])
                << "orientation " << orientation << " channel " << c;
    }
}

// #102 (backend test, 2026-12-18): a file that is no image at all, named as a picture, is "not a supported
// image file", not "Not a readable TIFF file".
TEST(OpenScan, NonImageFilesAreNotCalledTiff) {
    TempDir dir;
    const std::pair<std::string, std::string> files[] = {
        {"空.jpg", ""},
        {"text.png", "hello, this is not a picture\n"},
        {"box.heic", std::string("\0\0\0\x18"
                                 "ftypavif\0\0\0\0avifmif1",
                                 24)},
        {"empty.webp", ""},
    };
    for (const auto& [name, content] : files) {
        const auto p = dir.path() / pathFromUtf8(name);
        writeBytes(p, content);
        for (const auto& msg :
             {openScan(p).ok() ? std::string("opened") : openScan(p).error().message,
              readImageFile(p).ok() ? std::string("opened") : readImageFile(p).error().message}) {
            EXPECT_EQ(msg.find("TIFF file"), std::string::npos) << name << ": " << msg;
            EXPECT_NE(msg.find("Not a supported image file"), std::string::npos) << name << ": " << msg;
        }
    }
}
