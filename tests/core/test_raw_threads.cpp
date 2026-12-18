// #124: LibRaw is built with OpenMP where the compiler has it; a camera raw file must develop to the same
// pixels on one thread and on many. The sample is an X-Trans (6 x 6 colour filter) mosaic DNG written here,
// large enough for several of LibRaw's demosaic tiles.
#include <gtest/gtest.h>

#include "fk/image_io.hpp"
#include "support/test_support.hpp"

#include <tiffio.h>

#include <cstring>
#include <vector>

#ifdef _OPENMP
#include <omp.h>
#endif

using namespace fk;
using fk::test::TempDir;

namespace {
void writeXTransDng(const std::filesystem::path& p, uint32_t w, uint32_t h) {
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
    TIFFSetField(t, TIFFTAG_MODEL, "Test X-Trans");
    TIFFSetField(t, TIFFTAG_DNGVERSION, ver);
    TIFFSetField(t, TIFFTAG_UNIQUECAMERAMODEL, "FrameKeeper Test X-Trans");
    const uint16_t dim[2] = {6, 6};
    TIFFSetField(t, TIFFTAG_CFAREPEATPATTERNDIM, dim);
    // Fujifilm X-Trans: 0 = red, 1 = green, 2 = blue
    const uint8_t pat[36] = {1, 2, 1, 1, 0, 1, 0, 1, 0, 2, 1, 2, 1, 2, 1, 1, 0, 1,
                             1, 0, 1, 1, 2, 1, 2, 1, 2, 0, 1, 0, 1, 0, 1, 1, 2, 1};
    TIFFSetField(t, TIFFTAG_CFAPATTERN, static_cast<uint16_t>(36), pat);
    float cm[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    TIFFSetField(t, TIFFTAG_COLORMATRIX1, static_cast<uint16_t>(9), cm);
    float neutral[3] = {1, 1, 1};
    TIFFSetField(t, TIFFTAG_ASSHOTNEUTRAL, static_cast<uint16_t>(3), neutral);
    uint32_t wl[1] = {4095};
    TIFFSetField(t, TIFFTAG_WHITELEVEL, static_cast<uint16_t>(1), wl);
    std::vector<uint16_t> row(w);
    uint32_t noise = 12345;
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) { // a gradient, a bright square with hard edges, and noise
            noise = noise * 1664525u + 1013904223u;
            const bool inside = x >= w / 3 && x < 2 * w / 3 && y >= h / 3 && y < 2 * h / 3;
            row[x] = static_cast<uint16_t>((inside ? 2600 : 500) + (x + 2 * y) % 700 + (noise >> 24));
        }
        ASSERT_EQ(TIFFWriteScanline(t, row.data(), y, 0), 1);
    }
    TIFFClose(t);
}
} // namespace

TEST(CameraRaw, SamePixelsOnOneThreadAndOnMany) {
    TempDir dir;
    const auto p = dir / "xtrans.dng";
    writeXTransDng(p, 1206, 804); // 3 x 2 demosaic tiles of 496 px
#ifdef _OPENMP
    const int many = std::max(4, omp_get_max_threads());
    omp_set_num_threads(1);
#endif
    ImageInfo info;
    auto one = readCameraRaw(p, &info);
    ASSERT_TRUE(one.ok()) << one.error().message << " " << one.error().detail;
    EXPECT_EQ(info.format, FileFormat::raw);
    EXPECT_GE(one->width(), 1190);
    EXPECT_GE(one->height(), 790);
#ifdef _OPENMP
    omp_set_num_threads(many);
    RecordProperty("threads", many);
#else
    RecordProperty("threads", 1); // no OpenMP in this build (Apple clang): the second run repeats the first
#endif
    auto again = readCameraRaw(p);
    ASSERT_TRUE(again.ok()) << again.error().message;
    ASSERT_EQ(again->width(), one->width());
    ASSERT_EQ(again->height(), one->height());
    EXPECT_EQ(std::memcmp(again->data(), one->data(), one->byteSize()), 0);
    // the picture is a picture: the bright square is brighter than the field around it
    uint16_t in = 0, out = 0;
    std::memcpy(&in, one->row(one->height() / 2) + static_cast<size_t>(one->width() / 2) * 6 + 2, 2);
    std::memcpy(&out, one->row(20) + 20 * 6 + 2, 2);
    EXPECT_GT(in, out + 5000);
}
