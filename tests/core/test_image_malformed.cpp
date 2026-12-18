// U070: PNG, JPEG, WebP, Linear DNG (U067) and camera raw scans against damaged files, as
// test_tiff_malformed.cpp does for TIFF. Every case asserts: no crash, no hang, no absurd allocation, and
// either a decode or an error with a message. Inputs are made here (the product's writers and libwebp write a
// small valid file, the test damages its bytes); no binary fixtures are committed. Under the sanitizer build
// (FK_SANITIZE) the same cases look for memory errors in the decoders' callers.
#include <gtest/gtest.h>

#include "fk/color.hpp"
#include "fk/detection.hpp"
#include "fk/image_io.hpp"
#include "fk/memory.hpp"
#include "fk/util.hpp"
#include "support/test_support.hpp"

#include <tiffio.h>
#include <webp/encode.h>
#include <webp/mux.h>

#include <array>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>

using namespace fk;
using fk::test::TempDir;

namespace {

std::vector<uint8_t> readBytes(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
void writeBytes(const std::filesystem::path& p, const std::vector<uint8_t>& b) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}

Status writeImage(const std::filesystem::path& p, const ImageBuffer& img, const WriteOptions& o) {
    auto s = createSink(p, o);
    if (!s) return s.error();
    FK_TRY((*s)->begin(img.size(), img.channels(), img.bits()));
    FK_TRY((*s)->writeRows(img.data(), img.height(), img.rowBytes()));
    return (*s)->finish();
}

struct Sample {
    std::string name; ///< file name with its extension
    std::vector<uint8_t> bytes;
    size_t pixelDataEnd = 0; ///< a cut before this offset loses pixels (0 = the whole file)
};

uint32_t rdLe32(const std::vector<uint8_t>& b, size_t o) {
    return b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (static_cast<uint32_t>(b[o + 3]) << 24);
}

/// A camera's mosaic DNG (one 12-bit sample per pixel under an RGGB colour filter), developed by LibRaw.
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
        for (uint32_t x = 0; x < w; ++x)
            row[x] = static_cast<uint16_t>(600 + (x * 37 + y * 91) % 2400);
        ASSERT_EQ(TIFFWriteScanline(t, row.data(), y, 0), 1);
    }
    TIFFClose(t);
}

std::vector<uint8_t> webp(const ImageBuffer& img, bool lossless, bool withProfile) {
    uint8_t* enc = nullptr;
    const int stride = static_cast<int>(img.rowBytes());
    const int w = static_cast<int>(img.width()), h = static_cast<int>(img.height());
    const size_t n = lossless ? WebPEncodeLosslessRGB(img.data(), w, h, stride, &enc)
                              : WebPEncodeRGB(img.data(), w, h, stride, 90, &enc);
    std::vector<uint8_t> out(enc, enc + n);
    if (withProfile) { // extended format: VP8X header, ICC profile before and XMP after the image
        WebPMux* mux = WebPMuxNew();
        const WebPData bits{enc, n};
        WebPMuxSetImage(mux, &bits, 1);
        const auto icc = Profile::sRGB().icc();
        const WebPData iccData{icc.data(), icc.size()};
        WebPMuxSetChunk(mux, "ICCP", &iccData, 1);
        const std::string xmp = "<x:xmpmeta xmlns:x='adobe:ns:meta/'/>";
        const WebPData xmpData{reinterpret_cast<const uint8_t*>(xmp.data()), xmp.size()};
        WebPMuxSetChunk(mux, "XMP ", &xmpData, 1);
        WebPData all{};
        WebPMuxAssemble(mux, &all);
        out.assign(all.bytes, all.bytes + all.size);
        WebPDataClear(&all);
        WebPMuxDelete(mux);
    }
    WebPFree(enc);
    return out;
}

/// One small valid file per reader path of openScan (not TIFF: test_tiff_malformed.cpp).
std::vector<Sample> samples(const TempDir& dir) {
    std::vector<Sample> out;
    const auto rgb8 = fk::test::makePatternImage(61, 43, 3, 8, 11);
    const auto rgb16 = fk::test::makePatternImage(61, 43, 3, 16, 12);
    const auto grey16 = fk::test::makePatternImage(61, 43, 1, 16, 13);
    struct W {
        const char* name;
        FileFormat format;
        const ImageBuffer* image;
        bool profile;
    };
    const W written[] = {{"rgb8.png", FileFormat::png, &rgb8, true},
                         {"rgb16.png", FileFormat::png, &rgb16, false},
                         {"grey16.png", FileFormat::png, &grey16, false},
                         {"q90.jpg", FileFormat::jpeg, &rgb8, true},
                         {"linear.dng", FileFormat::dng, &rgb16, true}};
    for (const W& w : written) {
        WriteOptions o;
        o.format = w.format;
        o.bits = w.image->bits();
        o.jpegQuality = 90;
        o.dpiX = o.dpiY = 300;
        if (w.profile) o.icc = Profile::sRGB().icc();
        if (w.format == FileFormat::dng) o.dngColorMatrix = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        const auto p = dir / w.name;
        const Status st = writeImage(p, *w.image, o);
        EXPECT_TRUE(st.ok()) << w.name << ": " << (st.ok() ? "" : st.error().message);
        Sample s{w.name, readBytes(p), 0};
        // TIFF layout of our writer: pixels, then the directory. A cut in the value of the directory's last
        // tag (the white level) is read with the tag's default, the pixels are all there
        if (w.format == FileFormat::dng) s.pixelDataEnd = rdLe32(s.bytes, 4);
        out.push_back(std::move(s));
    }
    out.push_back({"lossless.webp", webp(rgb8, true, false), 0});
    out.push_back({"lossy.webp", webp(rgb8, false, false), 0});
    Sample extended{"extended.webp", webp(rgb8, true, true), 0};
    // the XMP chunk follows the image: a cut inside it loses no pixel
    const std::array<uint8_t, 4> xmpTag{'X', 'M', 'P', ' '};
    const auto at = std::search(extended.bytes.begin(), extended.bytes.end(), xmpTag.begin(), xmpTag.end());
    extended.pixelDataEnd = static_cast<size_t>(at - extended.bytes.begin());
    out.push_back(std::move(extended));
    // a camera raw is read by LibRaw: through libtiff's refusal for .dng, at once for any other raw extension
    writeMosaicDng(dir / "mosaic.dng", 96, 64);
    Sample mosaic{"mosaic.dng", readBytes(dir / "mosaic.dng"), 0};
    mosaic.pixelDataEnd = rdLe32(mosaic.bytes, 4);
    out.push_back(mosaic);
    mosaic.name = "mosaic.nef";
    out.push_back(std::move(mosaic));
    return out;
}

struct Outcome {
    bool opened = false, decoded = false;
    std::string error;
};

/// Every reader entry point a scan goes through: open, all rows in bands, the proxy, the XMP packet.
Outcome exercise(const std::filesystem::path& p) {
    Outcome o;
    auto src = openScan(p);
    if (src) {
        o.opened = true;
        const ImageInfo& i = (*src)->info();
        EXPECT_GT(i.width, 0);
        EXPECT_GT(i.height, 0);
        o.decoded = true;
        if (static_cast<uint64_t>(i.rowBytes()) <= (64u << 20)) {
            std::vector<uint8_t> rows(static_cast<size_t>(i.rowBytes()) * 5);
            for (int64_t y = 0; y < i.height; y += 5) {
                const int64_t n = std::min<int64_t>(5, i.height - y);
                auto st = (*src)->readRows(y, n, 0, i.width, rows.data(), static_cast<size_t>(i.rowBytes()));
                if (!st) {
                    EXPECT_FALSE(st.error().message.empty());
                    o.decoded = false;
                    o.error = st.error().message;
                    break;
                }
            }
        } else {
            o.decoded = false;
        }
        CancelToken cancel;
        auto proxy = buildProxy(**src, 64, cancel, {});
        if (!proxy) {
            EXPECT_FALSE(proxy.error().message.empty());
        }
    } else {
        EXPECT_FALSE(src.error().message.empty());
        o.error = src.error().message;
    }
    auto xmp = readXmpPacket(p);
    if (!xmp) {
        EXPECT_FALSE(xmp.error().message.empty());
    }
    return o;
}

std::filesystem::path damagedPath(const TempDir& dir, const Sample& s) {
    return dir / ("damaged-" + s.name); // the extension stays: the reader also sniffs the content
}

class AllocationGuard {
  public:
    AllocationGuard() { BufferAccounting::instance().resetPeak(); }
    uint64_t peak() const { return BufferAccounting::instance().peak(); }
};

uint32_t crc32(const uint8_t* p, size_t n) { // PNG chunk checksum
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) {
        c ^= p[i];
        for (int k = 0; k < 8; ++k)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}
void wrBe32(std::vector<uint8_t>& b, size_t o, uint32_t v) {
    for (int i = 0; i < 4; ++i)
        b[o + i] = static_cast<uint8_t>(v >> (8 * (3 - i)));
}

} // namespace

TEST(ImageMalformed, IntactSamplesOpen) {
    TempDir dir;
    for (const Sample& s : samples(dir)) {
        SCOPED_TRACE(s.name);
        const auto p = dir / ("intact-" + s.name);
        writeBytes(p, s.bytes);
        const Outcome o = exercise(p);
        EXPECT_TRUE(o.opened) << o.error;
        EXPECT_TRUE(o.decoded) << o.error;
    }
}

// ---- a download or a copy that stopped early ----
TEST(ImageMalformed, TruncatedAtManyOffsetsIsNeverACompletePicture) {
    TempDir dir;
    for (const Sample& s : samples(dir)) {
        SCOPED_TRACE(s.name);
        const size_t end = s.pixelDataEnd ? s.pixelDataEnd : s.bytes.size();
        const size_t step = std::max<size_t>(1, s.bytes.size() / 60);
        for (size_t cut = 0; cut < s.bytes.size(); cut += step) {
            SCOPED_TRACE(cut);
            const auto p = damagedPath(dir, s);
            writeBytes(p, {s.bytes.begin(), s.bytes.begin() + static_cast<std::ptrdiff_t>(cut)});
            AllocationGuard g;
            const Outcome o = exercise(p);
            if (cut < end) {
                EXPECT_FALSE(o.opened && o.decoded) << "a cut file is never read as complete";
            }
            EXPECT_LT(g.peak(), 64ull << 20);
        }
    }
}

// ---- random byte damage anywhere in the file (headers, tables, compressed data, metadata) ----
TEST(ImageMalformed, RandomByteDamageIsAPictureOrAnErrorNotACrash) {
    TempDir dir;
    // FK_MALFORMED_TRIALS: more damaged copies per sample for a longer search (the sanitizer job in CI)
    const char* env = std::getenv("FK_MALFORMED_TRIALS");
    const int trials = env ? std::max(1, std::atoi(env)) : 120;
    std::mt19937 rng(70);
    for (const Sample& s : samples(dir)) {
        SCOPED_TRACE(s.name);
        for (int trial = 0; trial < trials; ++trial) {
            SCOPED_TRACE(trial);
            auto b = s.bytes;
            for (int k = 0; k < 1 + trial % 8; ++k)
                b[rng() % b.size()] = static_cast<uint8_t>(rng());
            const auto p = damagedPath(dir, s);
            writeBytes(p, b);
            AllocationGuard g;
            exercise(p);
            // a damaged size field may ask for a large picture; it must not be reserved from a file of a few
            // kB
            EXPECT_LT(g.peak(), 256ull << 20);
        }
    }
}

// ---- absurd dimensions in the header of a small file: refuse before allocating (#123: PNG reserved 21.6 GB,
// JPEG decoded 10.8 GB of grey in 15 s) ----
TEST(ImageMalformed, AbsurdDimensionsAreRefusedBeforeAllocating) {
    TempDir dir;
    const auto all = samples(dir);
    const auto find = [&](const char* name) -> const Sample& {
        for (const Sample& s : all)
            if (s.name == name) return s;
        ADD_FAILURE() << "no sample " << name;
        return all.front();
    };
    struct Case {
        std::string name;
        std::vector<uint8_t> bytes;
        uint64_t allowed = 256ull << 20;
    };
    std::vector<Case> cases;
    for (const uint32_t side : {60000u, 0x7FFFFFFFu}) { // PNG: IHDR width and height, checksum kept valid
        auto b = find("rgb16.png").bytes;
        wrBe32(b, 16, side);
        wrBe32(b, 20, side);
        wrBe32(b, 29, crc32(b.data() + 12, 17));
        cases.push_back({"png-" + std::to_string(side) + ".png", b});
    }
    for (const uint16_t side :
         {uint16_t{60000}, uint16_t{65535}}) { // JPEG: frame header (SOF0) height, width
        auto b = find("q90.jpg").bytes;
        for (size_t i = 2; i + 9 < b.size(); ++i)
            if (b[i] == 0xFF && b[i + 1] == 0xC0) {
                b[i + 5] = b[i + 7] = static_cast<uint8_t>(side >> 8);
                b[i + 6] = b[i + 8] = static_cast<uint8_t>(side & 0xFF);
                break;
            }
        cases.push_back({"jpeg-" + std::to_string(side) + ".jpg", b});
    }
    { // WebP lossless: 14-bit width-1 and height-1 after the 0x2f signature byte
        auto b = find("lossless.webp").bytes;
        const std::array<uint8_t, 4> tag{'V', 'P', '8', 'L'};
        const auto at = std::search(b.begin(), b.end(), tag.begin(), tag.end());
        ASSERT_NE(at, b.end());
        const size_t o = static_cast<size_t>(at - b.begin()) + 8 + 1;
        b[o] = b[o + 1] = b[o + 2] = 0xFF;
        b[o + 3] |= 0x0F;
        // lossless WebP has no smallest size (a plain picture of any size takes a few bytes), so the header
        // cannot be checked against the file: the format's own ceiling of 16384 x 16384 px bounds the buffer
        cases.push_back({"webp-16384.webp", b, 16384ull * 16384 * 4});
    }
    { // WebP extended: 24-bit canvas width-1 and height-1 in the VP8X header
        auto b = find("extended.webp").bytes;
        const std::array<uint8_t, 4> tag{'V', 'P', '8', 'X'};
        const auto at = std::search(b.begin(), b.end(), tag.begin(), tag.end());
        ASSERT_NE(at, b.end());
        const size_t o = static_cast<size_t>(at - b.begin()) + 8 + 4;
        for (size_t i = 0; i < 6; ++i)
            b[o + i] = 0xFF;
        cases.push_back({"webp-canvas-16777216.webp", b, 16384ull * 16384 * 4});
    }
    for (const Case& c : cases) {
        SCOPED_TRACE(c.name);
        const auto p = dir / c.name;
        writeBytes(p, c.bytes);
        AllocationGuard g;
        const Outcome o = exercise(p);
        EXPECT_FALSE(o.opened && o.decoded) << "a few kB cannot hold this picture";
        EXPECT_LE(g.peak(), c.allowed) << "the header's size was reserved before the data was checked";
    }
}
