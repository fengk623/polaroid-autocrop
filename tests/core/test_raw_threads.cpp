// #124: a camera raw file must develop to the same pixels on one thread and on many. LibRaw is built with
// OpenMP where the compiler has it; where it has not (macOS), the dependency build runs the tiles of the
// X-Trans demosaic on std::thread (cmake/deps/libraw/fk_tile_threads.h). The sample is an X-Trans (6 x 6
// colour filter) mosaic DNG written here, large enough for several rows of LibRaw's demosaic tiles.
#include <gtest/gtest.h>

#include "fk/image_io.hpp"
#include "support/test_support.hpp"

#include <tiffio.h>

#include <algorithm>
#include <cstring>
#include <vector>

#ifdef _OPENMP
#include <omp.h>
#endif
#ifdef FK_LIBRAW_THREADS
#include <fk_tile_threads.h>

#include <chrono>
#include <map>
#include <mutex>
#include <thread>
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
    writeXTransDng(p, 804, 2010); // 2 x 5 demosaic tiles of 496 px; the 5 rows are what the threads share
#if defined(FK_LIBRAW_THREADS)
    const int many = 4;
    fk_libraw_set_threads(1);
#elif defined(_OPENMP)
    const int many = std::max(4, omp_get_max_threads());
    omp_set_num_threads(1);
#endif
    ImageInfo info;
    auto one = readCameraRaw(p, &info);
    ASSERT_TRUE(one.ok()) << one.error().message << " " << one.error().detail;
    EXPECT_EQ(info.format, FileFormat::raw);
    EXPECT_GE(one->width(), 790);
    EXPECT_GE(one->height(), 1990);
#if defined(FK_LIBRAW_THREADS)
    fk_libraw_set_threads(many);
    RecordProperty("threads", many);
#elif defined(_OPENMP)
    omp_set_num_threads(many);
    RecordProperty("threads", many);
#else
    RecordProperty("threads", 1); // neither in this build: the second run repeats the first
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
    // and every tile was worked: a tile left out keeps the mosaic, where two of a pixel's three colours are 0
    uint16_t darkest = 65535;
    for (int y = 16; y < one->height() - 16; ++y) {
        const uint8_t* row = one->row(y);
        for (int x = 16 * 3; x < (one->width() - 16) * 3; ++x) {
            uint16_t v = 0;
            std::memcpy(&v, row + static_cast<size_t>(x) * 2, 2);
            darkest = std::min(darkest, v);
        }
    }
    EXPECT_GT(darkest, 2000);
#ifdef FK_LIBRAW_THREADS
    fk_libraw_set_threads(0);
#endif
}

#ifdef FK_LIBRAW_THREADS
// The loop that stands in for "#pragma omp parallel for": every tile once, and a thread number (it selects
// the buffer a tile is worked in) never in use by two threads.
TEST(CameraRaw, TileThreadsTakeEveryTileOnceEachWithItsOwnNumber) {
    struct Case {
        int first, end, step, threads;
    };
    for (const Case c :
         {Case{3, 2000, 496, 4}, Case{3, 2000, 496, 1}, Case{3, 500, 496, 8}, Case{3, 499, 496, 4},
          Case{3, 3, 496, 4}, Case{3, 30000, 496, 64}, Case{0, 40, 1, 3}, Case{5, 2, 7, 2}}) {
        SCOPED_TRACE(testing::Message() << c.first << " " << c.end << " " << c.step << " " << c.threads);
        std::vector<int> expected;
        for (int top = c.first; top < c.end; top += c.step)
            expected.push_back(top);
        std::mutex m;
        std::vector<int> tops;
        std::map<int, std::thread::id> owner;
        bool shared = false, outOfRange = false;
        fk_libraw_for_tiles(c.first, c.end, c.step, c.threads, [&](int top, int thread) {
            std::this_thread::sleep_for(
                std::chrono::milliseconds(2)); // a tile takes a while: the others get some
            const std::lock_guard<std::mutex> lock(m);
            tops.push_back(top);
            if (thread < 0 || thread >= c.threads) outOfRange = true;
            if (owner.emplace(thread, std::this_thread::get_id()).first->second != std::this_thread::get_id())
                shared = true;
        });
        // back only when every tile is done
        std::sort(tops.begin(), tops.end());
        EXPECT_EQ(tops, expected);
        EXPECT_FALSE(outOfRange);
        EXPECT_FALSE(shared);
        EXPECT_LE(owner.size(), expected.size());
        if (c.threads >= 2 && expected.size() >= 2 * static_cast<size_t>(c.threads)) {
            EXPECT_GE(owner.size(), 2u) << "one thread did all the tiles";
        }
    }
}

TEST(CameraRaw, TileThreadCountIsOnePerCoreUpToEightUnlessSet) {
    fk_libraw_set_threads(0);
    const int automatic = fk_libraw_threads();
    EXPECT_GE(automatic, 1);
    EXPECT_LE(automatic, 8);
    const int cores = static_cast<int>(std::thread::hardware_concurrency());
    if (cores > 0) {
        EXPECT_EQ(automatic, std::min(cores, 8));
    }
    fk_libraw_set_threads(3);
    EXPECT_EQ(fk_libraw_threads(), 3);
    fk_libraw_set_threads(-2);
    EXPECT_EQ(fk_libraw_threads(), automatic);
}
#endif
