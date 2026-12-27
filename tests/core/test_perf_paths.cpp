// Fast paths of the performance audit (docs/design/audit-perf-2026-12-15.md, U038a) give the same results
// as the code they replace: SHA-256 back ends, parallel decoding, Lanczos-3 weights, optimised 8-bit-output
// colour transforms, exception-safe parallelFor.
#include <gtest/gtest.h>

#include "color_internal.hpp"
#include "detection/cv.hpp"
#include "detection/detect_internal.hpp"
#include "fk/color.hpp"
#include "fk/detection.hpp"
#include "fk/hash.hpp"
#include "fk/image_io.hpp"
#include "parallel_read.hpp"
#include "pixel_ops.hpp"
#include "sha256_impl.hpp"
#include "support/test_support.hpp"

#include <tiffio.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <limits>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace fk;
using fk::test::TempDir;

namespace {

/// Restores automatic choices when a test ends.
struct ResetKnobs {
    ~ResetKnobs() {
        detail::setDecodeThreads(0);
        detail::sha256ForceBackend("");
        detail::setTransformOptimisation(true);
    }
};

std::string digestWith(const detail::Sha256Backend& b, const std::vector<uint8_t>& data,
                       const std::vector<size_t>& chunks) {
    detail::sha256ForceBackend(b.name);
    Sha256 h;
    size_t pos = 0, k = 0;
    while (pos < data.size()) {
        const size_t n =
            chunks.empty() ? data.size() : std::min(chunks[k++ % chunks.size()], data.size() - pos);
        h.update(data.data() + pos, n);
        pos += n;
    }
    return h.finishHex();
}

std::vector<uint8_t> bytesOf(const std::string& s) {
    return {s.begin(), s.end()};
}

} // namespace

// ---- SHA-256 ------------------------------------------------------------------------------------------

TEST(Sha256Backends, NistVectorsOnEveryUsableBackend) {
    ResetKnobs reset;
    const auto backends = detail::sha256Backends();
    ASSERT_GE(backends.size(), 1u);
    ASSERT_STREQ(backends[0].name, "portable");
    std::string names;
    for (const auto& b : backends)
        names += std::string(b.name) + " ";
    std::cout << "SHA-256 back ends usable here: " << names
              << "(active: " << detail::sha256ActiveBackend().name << ")\n";
    RecordProperty("sha256Backends", names);
    const std::string million(1000000, 'a');
    for (const auto& b : backends) {
        SCOPED_TRACE(b.name);
        EXPECT_EQ(digestWith(b, {}, {}), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
        EXPECT_EQ(digestWith(b, bytesOf("abc"), {}),
                  "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
        EXPECT_EQ(digestWith(b, bytesOf("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"), {}),
                  "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
        EXPECT_EQ(
            digestWith(
                b,
                bytesOf("abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnop"
                        "qklmnopqrlmnopqrsmnopqrstnopqrstu"),
                {}),
            "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1");
        EXPECT_EQ(digestWith(b, bytesOf(million), {7, 64, 1000, 4096, 1}),
                  "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    }
}

TEST(Sha256Backends, RandomLengthsAndChunkingsMatchPortable) {
    ResetKnobs reset;
    const auto backends = detail::sha256Backends();
    std::mt19937 rng(20261215);
    for (int round = 0; round < 60; ++round) {
        std::vector<uint8_t> data(rng() % 5000 + (round == 0 ? 0 : 1) * (round % 7 == 0 ? 70000 : 0));
        for (auto& v : data)
            v = static_cast<uint8_t>(rng());
        std::vector<size_t> chunks;
        for (int k = 0; k < 5; ++k)
            chunks.push_back(rng() % 200 + 1);
        const std::string ref = digestWith(backends[0], data, {});
        for (const auto& b : backends) {
            EXPECT_EQ(digestWith(b, data, chunks), ref) << b.name << " length " << data.size();
            EXPECT_EQ(digestWith(b, data, {}), ref) << b.name << " length " << data.size();
        }
    }
}

TEST(Sha256Backends, FileDigestIsTheSameOnEveryBackend) {
    ResetKnobs reset;
    TempDir dir;
    const auto p = dir / "blob.bin";
    std::vector<uint8_t> data(3 * 1048576 + 123);
    std::mt19937 rng(7);
    for (auto& v : data)
        v = static_cast<uint8_t>(rng());
    std::FILE* f = std::fopen(p.string().c_str(), "wb");
    ASSERT_NE(f, nullptr);
    std::fwrite(data.data(), 1, data.size(), f);
    std::fclose(f);
    std::string first;
    for (const auto& b : detail::sha256Backends()) {
        ASSERT_TRUE(detail::sha256ForceBackend(b.name));
        auto d = sha256File(p);
        ASSERT_TRUE(d.ok());
        if (first.empty()) first = *d;
        EXPECT_EQ(*d, first) << b.name;
    }
    detail::sha256ForceBackend("");
    EXPECT_EQ(fk::test::sha256OfFile(p), first);
    EXPECT_FALSE(detail::sha256ForceBackend("no-such-backend"));
}

// ---- parallel decoding ----------------------------------------------------------------------------------

namespace {

struct Layout {
    const char* name;
    int channels, bits;
    fk::test::TestTiffOptions opt;
};

std::vector<Layout> layouts() {
    std::vector<Layout> v;
    auto add = [&](const char* n, int ch, int bits, fk::test::TestTiffOptions o) {
        v.push_back({n, ch, bits, o});
    };
    fk::test::TestTiffOptions strips;
    strips.compression = COMPRESSION_LZW;
    strips.rowsPerStrip = 16;
    add("rgb16-lzw-strips16", 3, 16, strips);
    fk::test::TestTiffOptions small = strips;
    small.rowsPerStrip = 1;
    add("rgb8-lzw-strips1", 3, 8, small);
    fk::test::TestTiffOptions tiles;
    tiles.layout = fk::test::TiffLayout::tiles;
    tiles.tile = 32;
    tiles.compression = COMPRESSION_ADOBE_DEFLATE;
    add("rgb16-deflate-tiles32", 3, 16, tiles);
    fk::test::TestTiffOptions planar = strips;
    planar.planarSeparate = true;
    add("rgb16-lzw-planar", 3, 16, planar);
    fk::test::TestTiffOptions white = strips;
    white.minIsWhite = true;
    add("grey8-miniswhite", 1, 8, white);
    add("grey16-lzw", 1, 16, strips);
    fk::test::TestTiffOptions single;
    single.layout = fk::test::TiffLayout::single_strip;
    single.compression = COMPRESSION_LZW;
    add("rgb16-single-strip (serial: scanline cursor)", 3, 16, single);
    fk::test::TestTiffOptions none;
    none.rowsPerStrip = 16;
    add("rgb16-uncompressed (serial)", 3, 16, none);
    return v;
}

std::string proxyDigest(const std::filesystem::path& p, int threads) {
    detail::setDecodeThreads(threads);
    auto s = openTiff(p);
    EXPECT_TRUE(s.ok());
    CancelToken c;
    auto px = buildProxy(**s, 100, c, {});
    EXPECT_TRUE(px.ok());
    return sha256Hex(px->rgb.data(), px->rgb.size() * sizeof(float));
}

std::string regionDigest(const std::filesystem::path& p, const RectI& r, int threads) {
    detail::setDecodeThreads(threads);
    auto s = openTiff(p);
    EXPECT_TRUE(s.ok());
    CancelToken c;
    AccountedBuffer buf;
    auto st = detail::loadRegion(**s, r, buf, c, {}, 0, 1);
    EXPECT_TRUE(st.ok());
    return sha256Hex(buf.data(), buf.size());
}

} // namespace

TEST(ParallelDecode, ProxyIsBitIdenticalWhateverTheSplit) {
    ResetKnobs reset;
    TempDir dir;
    const auto all = layouts();
    for (size_t li = 0; li < all.size(); ++li) {
        const Layout& l = all[li];
        SCOPED_TRACE(l.name);
        const auto img = fk::test::makePatternImage(733, 517, l.channels, l.bits, 11);
        const auto p = dir / ("p" + std::to_string(li) + ".tif");
        fk::test::writeTestTiff(p, img, l.opt);
        const std::string serial = proxyDigest(p, 1);
        for (int t : {2, 3, 4, 7})
            EXPECT_EQ(proxyDigest(p, t), serial) << "threads " << t;
    }
}

// The serial proxy of this pattern scan was computed by the pre-change code (fkcli bench proxy, baseline
// build of unit/U030-polish ce7c157, on the file this test writes with FK_KEEP_TEST_FILES): the parallel code
// keeps every value bit for bit.
TEST(ParallelDecode, ProxyMatchesThePreChangeGoldenHash) {
    ResetKnobs reset;
    TempDir dir;
    const auto img = fk::test::makePatternImage(3001, 2003, 3, 16, 5);
    fk::test::TestTiffOptions o;
    o.compression = COMPRESSION_LZW;
    o.rowsPerStrip = 16;
    const auto p = dir / "golden.tif";
    fk::test::writeTestTiff(p, img, o);
    if (std::getenv("FK_KEEP_TEST_FILES")) {
        std::filesystem::copy_file(p, std::filesystem::temp_directory_path() / "fk_golden_proxy.tif",
                                   std::filesystem::copy_options::overwrite_existing);
    }
    detail::setDecodeThreads(1);
    auto s = openTiff(p);
    ASSERT_TRUE(s.ok());
    CancelToken c;
    auto px = buildProxy(**s, 3000, c, {}); // scale 2 → 1501 × 1002
    ASSERT_TRUE(px.ok());
    const std::string golden = "f8f520423a947aee46f3f8bffdcd79a334b4046ff550a8a5f5834814e1944130";
    EXPECT_EQ(sha256Hex(px->rgb.data(), px->rgb.size() * sizeof(float)), golden);
    for (int t : {2, 4})
        EXPECT_EQ(proxyDigest(p, t), proxyDigest(p, 1));
}

namespace {

// U093. The proxy as buildProxy made it before: every sample of the source as a double, added to the sum of
// the proxy pixel that its column divided by the scale names.
std::vector<float> proxyBySamples(const ImageBuffer& img, int longSide) {
    const int64_t width = img.width(), height = img.height();
    const int ch = img.channels(), bps = img.bytesPerSample();
    const bool gray = ch <= 2;
    const double norm = img.bits() == 16 ? 65535.0 : 255.0;
    longSide = std::max(64, longSide);
    const int s = std::max<int>(
        1, static_cast<int>(std::ceil(static_cast<double>(std::max(width, height)) / longSide)));
    const int64_t pw = (width + s - 1) / s, ph = (height + s - 1) / s;
    std::vector<float> rgb(static_cast<size_t>(pw * ph * 3), 0.0f);
    std::vector<double> acc(static_cast<size_t>(pw) * 3);
    for (int64_t py = 0; py < ph; ++py) {
        const int64_t y0 = py * s;
        const int64_t rows = std::min<int64_t>(s, height - y0);
        std::fill(acc.begin(), acc.end(), 0.0);
        for (int64_t r = 0; r < rows; ++r) {
            const uint8_t* row = img.row(y0 + r);
            for (int64_t x = 0; x < width; ++x) {
                double v[3];
                for (int c = 0; c < (gray ? 1 : 3); ++c) {
                    if (bps == 1)
                        v[c] = row[x * ch + c];
                    else {
                        uint16_t t;
                        std::memcpy(&t, row + (x * ch + c) * 2, 2);
                        v[c] = t;
                    }
                }
                if (gray) v[1] = v[2] = v[0];
                double* a = &acc[static_cast<size_t>(x / s) * 3];
                a[0] += v[0];
                a[1] += v[1];
                a[2] += v[2];
            }
        }
        float* out = rgb.data() + static_cast<size_t>(py * pw) * 3;
        for (int64_t px = 0; px < pw; ++px) {
            const int64_t cols = std::min<int64_t>(s, width - px * s);
            const double cnt = static_cast<double>(cols * rows) * norm;
            for (int c = 0; c < 3; ++c)
                out[px * 3 + c] = static_cast<float>(acc[px * 3 + c] / cnt);
        }
    }
    return rgb;
}

} // namespace

namespace {
/// The blur as it was before U095, word for word: every line copied out, summed and written back.
void blurLineByLine(cv::ImageF& im, double sigma) {
    const int r =
        std::max(1, static_cast<int>(std::lround((std::sqrt(4.0 * sigma * sigma + 1.0) - 1.0) / 2.0)));
    std::vector<float> line, out;
    for (int pass = 0; pass < 3; ++pass)
        for (int axis = 0; axis < 2; ++axis) {
            const int64_t n = axis == 0 ? im.w : im.h, lines = axis == 0 ? im.h : im.w;
            line.resize(static_cast<size_t>(n));
            out.resize(static_cast<size_t>(n));
            for (int64_t l = 0; l < lines; ++l) {
                for (int64_t i = 0; i < n; ++i)
                    line[static_cast<size_t>(i)] = axis == 0 ? im.at(i, l) : im.at(l, i);
                double sum = 0;
                for (int64_t k = -r; k <= r; ++k)
                    sum += line[static_cast<size_t>(std::clamp<int64_t>(k, 0, n - 1))];
                for (int64_t i = 0; i < n; ++i) {
                    out[static_cast<size_t>(i)] = static_cast<float>(sum / (2 * r + 1));
                    sum += line[static_cast<size_t>(std::min<int64_t>(i + r + 1, n - 1))] -
                           line[static_cast<size_t>(std::max<int64_t>(i - r, 0))];
                }
                for (int64_t i = 0; i < n; ++i)
                    (axis == 0 ? im.at(i, l) : im.at(l, i)) = out[static_cast<size_t>(i)];
            }
        }
}
} // namespace

TEST(Detection, ABlurIsTheOneMadeLineByLine) {
    std::mt19937 rng(95);
    std::uniform_real_distribution<float> level(0.0f, 100.0f), wide(-1.0e6f, 1.0e6f);
    const std::pair<int64_t, int64_t> sizes[] = {{1, 1},  {1, 9},   {9, 1},     {2, 2},     {5, 3},
                                                 {17, 4}, {64, 64}, {301, 157}, {157, 301}, {850, 1169}};
    // radii 1, 1, 2, 6, 9 and 40: the last is wider than most of the images
    const double sigmas[] = {0.1, 1.5, 2.4, 6.0, 9.3, 40.0};
    for (const auto& [w, h] : sizes)
        for (const double sigma : sigmas) {
            if (w * h > 100000 && sigma != 1.5 && sigma != 6.0) continue; // the two that detection uses
            for (const int kind : {0, 1, 2}) {
                cv::ImageF a(w, h);
                for (size_t i = 0; i < a.v.size(); ++i)
                    a.v[i] = kind == 0   ? level(rng)
                             : kind == 1 ? wide(rng)
                                         : (i % 7 == 0 ? 1.0e-30f : static_cast<float>(i % 3) * 33.3f);
                cv::ImageF b = a;
                blurLineByLine(a, sigma);
                detail::blurApprox(b, sigma);
                ASSERT_EQ(a.v.size(), b.v.size());
                ASSERT_EQ(std::memcmp(a.v.data(), b.v.data(), a.v.size() * sizeof(float)), 0)
                    << w << " x " << h << ", sigma " << sigma << ", values " << kind;
            }
        }
    cv::ImageF none;
    detail::blurApprox(none, 1.5); // nothing to blur
    EXPECT_TRUE(none.v.empty());
}

// U096: stage A makes its two masks as bits in one go over the distances. They are the bits of the two masks
// of bytes it made before: a bit a pixel, set when the distance is above the threshold and not when it is at
// it, and no bit set past the right edge.
TEST(Detection, StageAsMasksAsBitsAreTheBitsOfTheThresholdMasks) {
    std::mt19937 rng(96);
    std::uniform_real_distribution<float> level(0.0f, 30.0f);
    const double thr = 9.25, thrWeak = 2.5;
    const double thirds[2] = {12.0 + 1.0 / 3.0, 4.0 + 2.0 / 3.0}; // no float holds these
    const float inf = std::numeric_limits<float>::infinity(), nan = std::numeric_limits<float>::quiet_NaN();
    int64_t strongSet = 0, weakOnly = 0, cases = 0;
    for (const int64_t w : {1, 2, 63, 64, 65, 127, 128, 129, 200, 850})
        for (const int64_t h : {1, 3, 70}) {
            for (const int kind : {0, 1, 2}) {
                const double t = kind == 2 ? thirds[0] : thr, tw = kind == 2 ? thirds[1] : thrWeak;
                cv::ImageF dist(w, h);
                for (size_t i = 0; i < dist.v.size(); ++i)
                    dist.v[i] = kind == 1 ? (i % 5 == 0 ? 20.0f : i % 5 == 1 ? 5.0f : 0.0f) : level(rng);
                // at a threshold, a step above and below it, and what is no number
                const float special[] = {static_cast<float>(t),
                                         std::nextafter(static_cast<float>(t), 100.0f),
                                         std::nextafter(static_cast<float>(t), 0.0f),
                                         static_cast<float>(tw),
                                         std::nextafter(static_cast<float>(tw), 100.0f),
                                         std::nextafter(static_cast<float>(tw), 0.0f),
                                         inf,
                                         -inf,
                                         nan,
                                         -0.0f};
                for (size_t k = 0; k < std::size(special); ++k) {
                    dist.v[(k * 7) % dist.v.size()] = special[k];
                    dist.v[dist.v.size() - 1 - (k * 11) % dist.v.size()] = special[k]; // the right edge too
                }
                cv::Mask strong{0, 0}, weak{0, 0};
                detail::thresholdMasks(dist, t, tw, strong, weak);
                const cv::BitMask wantStrong = cv::toBits(strong), wantWeak = cv::toBits(weak);
                cv::BitMask gotStrong, gotWeak;
                gotStrong.v.assign(7, ~uint64_t{0}); // what was there before does not show
                cv::bitsAbove(dist, t, tw, gotStrong, gotWeak);
                SCOPED_TRACE(std::to_string(w) + " x " + std::to_string(h) + ", values " +
                             std::to_string(kind));
                for (const auto& [got, want] : {std::pair{&gotStrong, &wantStrong}, {&gotWeak, &wantWeak}}) {
                    ASSERT_EQ(got->w, want->w);
                    ASSERT_EQ(got->h, want->h);
                    ASSERT_EQ(got->words, want->words);
                    ASSERT_EQ(got->v, want->v);
                }
                // and pixel by pixel what the rule says, whatever the masks of bytes held
                for (int64_t y = 0; y < h; ++y)
                    for (int64_t x = 0; x < w; ++x) {
                        const float v = dist.at(x, y);
                        const bool s = (gotStrong.row(y)[x >> 6] >> (x & 63)) & 1;
                        const bool k = (gotWeak.row(y)[x >> 6] >> (x & 63)) & 1;
                        ASSERT_EQ(s, v > t) << x << ", " << y;
                        ASSERT_EQ(k, v > tw) << x << ", " << y;
                        strongSet += s ? 1 : 0;
                        weakOnly += k && !s ? 1 : 0;
                    }
                if (w % 64 != 0) // nothing past the right edge
                    for (int64_t y = 0; y < h; ++y) {
                        ASSERT_EQ(gotStrong.row(y)[gotStrong.words - 1] >> (w % 64), 0u);
                        ASSERT_EQ(gotWeak.row(y)[gotWeak.words - 1] >> (w % 64), 0u);
                    }
                ++cases;
            }
        }
    EXPECT_EQ(cases, 90);
    EXPECT_GT(strongSet, 100000);
    EXPECT_GT(weakOnly, 30000);
    // limits that no float holds, that lie past the floats, and that are no number: the rule holds for each
    {
        const float big = std::numeric_limits<float>::max(), tiny = std::numeric_limits<float>::denorm_min();
        const std::vector<float> values = {0.0f,
                                           -0.0f,
                                           tiny,
                                           -tiny,
                                           1.0f,
                                           std::nextafter(1.0f, 2.0f),
                                           -1.0f,
                                           big,
                                           -big,
                                           inf,
                                           -inf,
                                           nan,
                                           0.1f,
                                           std::nextafter(0.1f, 1.0f),
                                           std::nextafter(0.1f, 0.0f),
                                           16777216.0f,
                                           3.0e38f,
                                           -3.0e38f};
        const std::vector<double> limits = {0.0,
                                            -0.0,
                                            0.1, // between two floats
                                            static_cast<double>(0.1f),
                                            std::nextafter(static_cast<double>(0.1f), 1.0),
                                            std::nextafter(static_cast<double>(0.1f), 0.0),
                                            1.0,
                                            std::nextafter(1.0, 2.0),
                                            std::nextafter(1.0, 0.0),
                                            static_cast<double>(tiny) / 2,
                                            -static_cast<double>(tiny) / 2,
                                            static_cast<double>(big),
                                            std::nextafter(static_cast<double>(big), 1e300),
                                            std::nextafter(static_cast<double>(big), 0.0),
                                            -static_cast<double>(big),
                                            std::nextafter(-static_cast<double>(big), -1e300),
                                            1.0e300,
                                            -1.0e300,
                                            static_cast<double>(inf),
                                            -static_cast<double>(inf),
                                            static_cast<double>(nan),
                                            16777217.0};
        int64_t setBits = 0, clearBits = 0;
        for (const int64_t w : {static_cast<int64_t>(values.size()), int64_t{64}, int64_t{150}}) {
            cv::ImageF im(w, 2);
            for (size_t i = 0; i < im.v.size(); ++i)
                im.v[i] =
                    values[(i * 5) % values.size()]; // 5 and 18 share no factor: every value, at many places
            for (size_t i = 0; i < limits.size(); ++i) {
                const double la = limits[i], lb = limits[(i + 7) % limits.size()];
                cv::BitMask a, b;
                cv::bitsAbove(im, la, lb, a, b);
                for (int64_t y = 0; y < im.h; ++y)
                    for (int64_t x = 0; x < w; ++x) {
                        const double v = im.at(x, y);
                        ASSERT_EQ(a.at(x, y), v > la) << "value " << v << ", limit " << la << ", width " << w;
                        ASSERT_EQ(b.at(x, y), v > lb) << "value " << v << ", limit " << lb << ", width " << w;
                        (a.at(x, y) ? setBits : clearBits) += 1;
                    }
            }
        }
        EXPECT_GT(setBits, 2000);
        EXPECT_GT(clearBits, 2000);
    }
    cv::ImageF none;
    cv::BitMask a, b;
    a.v.assign(3, 1);
    cv::bitsAbove(none, thr, thrWeak, a, b); // nothing to look at
    EXPECT_TRUE(a.v.empty());
    EXPECT_TRUE(b.v.empty());
    EXPECT_EQ(a.w, 0);
}

// U096: stage A's Otsu threshold counts the distances at every other pixel as it reads them. It is the one
// of the earlier code, which copied those values to a list first: the code below, word for word.
TEST(Detection, StageAsOtsuIsTheOneOfTheCopiedValues) {
    const auto earlier = [](const cv::ImageF& dist) {
        std::vector<float> sample;
        sample.reserve(static_cast<size_t>(dist.w * dist.h / 2 + 1));
        for (int64_t y = 0; y < dist.h; ++y)
            for (int64_t x = 0; x < dist.w; ++x)
                if (((x ^ y) & 1) == 0) sample.push_back(std::min(dist.at(x, y), 100.0f));
        return cv::otsuThreshold(sample, 100.0);
    };
    std::mt19937 rng(196);
    std::uniform_real_distribution<float> low(0.0f, 4.0f), high(15.0f, 160.0f), any(-5.0f, 250.0f);
    std::set<double> seen;
    int differsOnTheOtherPixels = 0;
    for (const auto& [w, h] : std::initializer_list<std::pair<int64_t, int64_t>>{{1, 1},
                                                                                 {2, 1},
                                                                                 {1, 2},
                                                                                 {2, 2},
                                                                                 {3, 3},
                                                                                 {7, 4},
                                                                                 {4, 7},
                                                                                 {64, 64},
                                                                                 {65, 33},
                                                                                 {301, 157},
                                                                                 {850, 1169}})
        for (const int kind : {0, 1, 2, 3, 4}) {
            cv::ImageF dist(w, h);
            for (int64_t y = 0; y < h; ++y)
                for (int64_t x = 0; x < w; ++x) {
                    float& v = dist.at(x, y);
                    switch (kind) {
                    case 0: // ground and cards
                        v = (x / 40 + y / 40) % 3 == 0 ? high(rng) : low(rng);
                        break;
                    case 1: // anything, below 0 and above 100 too
                        v = any(rng);
                        break;
                    case 2: // the values on the borders of bins, and the ends
                        v = static_cast<float>((x * 31 + y * 17) % 513) * (100.0f / 511.0f);
                        break;
                    case 3: // one value everywhere
                        v = 3.0f;
                        break;
                    default: // the pixels that are not counted say something else
                        v = ((x ^ y) & 1) == 0 ? ((x / 8) % 2 ? 60.0f + low(rng) : low(rng)) : 30.0f;
                        break;
                    }
                }
            const double want = earlier(dist);
            const double got = detail::otsuOfEveryOtherPixel(dist);
            ASSERT_EQ(got, want) << w << " x " << h << ", values " << kind;
            seen.insert(got);
            if (kind == 4 && w * h > 1000) {
                // the threshold of all pixels is another one: the uncounted ones are left out
                std::vector<float> all(dist.v.begin(), dist.v.end());
                differsOnTheOtherPixels += cv::otsuThreshold(all, 100.0) != got ? 1 : 0;
            }
        }
    EXPECT_GT(seen.size(), 12u); // the pictures gave different thresholds
    EXPECT_EQ(differsOnTheOtherPixels, 4);
    // the threshold from counts is the one from the values, with other numbers of bins and ends too
    for (const int bins : {2, 3, 64, 512, 1000})
        for (const double maxVal : {1.0, 100.0, 255.0}) {
            std::vector<float> values;
            std::vector<uint64_t> counts(static_cast<size_t>(bins), 0);
            std::uniform_real_distribution<float> v(static_cast<float>(-0.1 * maxVal),
                                                    static_cast<float>(1.1 * maxVal));
            for (int i = 0; i < 5000; ++i) {
                values.push_back(i % 3 ? v(rng) * 0.3f : v(rng));
                ++counts[static_cast<size_t>(cv::otsuBin(values.back(), maxVal, bins))];
            }
            ASSERT_EQ(cv::otsuThresholdOfCounts(counts, maxVal), cv::otsuThreshold(values, maxVal, bins))
                << bins << " bins, to " << maxVal;
        }
    EXPECT_EQ(cv::otsuThresholdOfCounts(std::vector<uint64_t>(512, 0), 100.0),
              cv::otsuThreshold(std::vector<float>{}, 100.0)); // nothing counted
}

namespace {
/// The background model as it was before U096, word for word: a list of samples a channel, and a surface
/// fitted to each list.
detail::BackgroundModel backgroundFromLists(const detail::LabImage& lab,
                                            double maxGate = std::numeric_limits<double>::max()) {
    struct Background {
        std::array<std::array<double, 6>, 3> poly{};
        double noise = 1.0;
        int64_t w = 1, h = 1;
        void at(int64_t x, int64_t y, float out[3]) const { detail::surfacesAt(poly, w, h, x, y, out); }
    };
    Background bg;
    bg.w = lab.w;
    bg.h = lab.h;
    const int64_t band = std::max<int64_t>(4, std::min(lab.w, lab.h) / 50);
    std::vector<double> Ls, As, Bs;
    for (int64_t y = 0; y < lab.h; y += 2)
        for (int64_t x = 0; x < lab.w; x += 2) {
            if (x >= band && y >= band && x < lab.w - band && y < lab.h - band) continue;
            const float* p = lab.at(x, y);
            Ls.push_back(p[0]);
            As.push_back(p[1]);
            Bs.push_back(p[2]);
        }
    const float med[3] = {static_cast<float>(cv::median(Ls)), static_cast<float>(cv::median(As)),
                          static_cast<float>(cv::median(Bs))};
    std::vector<double> d0;
    d0.reserve(Ls.size());
    for (size_t i = 0; i < Ls.size(); ++i) {
        const float p[3] = {static_cast<float>(Ls[i]), static_cast<float>(As[i]), static_cast<float>(Bs[i])};
        d0.push_back(detail::deltaE(p, med));
    }
    double sigma = std::max(0.5, cv::madSigma(d0, cv::median(d0)));
    for (int c = 0; c < 3; ++c)
        bg.poly[c] = {med[c], 0, 0, 0, 0, 0};
    // Two iterations: classify background against the current model, refit the quadratic surface.
    for (int iter = 0; iter < 2; ++iter) {
        const double gate = std::min(std::max(3.0 * sigma + 3.0, 6.0), maxGate);
        std::array<std::vector<std::array<double, 3>>, 3> samples;
        std::vector<double> dists;
        const int64_t step = std::max<int64_t>(2, std::min(lab.w, lab.h) / 300);
        for (int64_t y = 0; y < lab.h; y += step)
            for (int64_t x = 0; x < lab.w; x += step) {
                float b[3];
                bg.at(x, y, b);
                const float* p = lab.at(x, y);
                const double d = detail::deltaE(p, b);
                if (d > gate) continue;
                const double u = 2.0 * (x + 0.5) / lab.w - 1.0, v = 2.0 * (y + 0.5) / lab.h - 1.0;
                for (int c = 0; c < 3; ++c)
                    samples[c].push_back({u, v, static_cast<double>(p[c])});
                dists.push_back(d);
            }
        if (samples[0].size() < 50) break;
        for (int c = 0; c < 3; ++c)
            bg.poly[c] = cv::fitPoly2(samples[c]);
        sigma = std::max(0.5, cv::madSigma(dists, cv::median(dists)));
    }
    bg.noise = sigma;
    return {bg.poly, bg.noise};
}

bool sameBits(double a, double b) {
    return std::memcmp(&a, &b, sizeof a) == 0;
}
} // namespace

// U096: three surfaces fitted at once from sums are, bit for bit, the three fitted one after the other from
// three lists of the same points: on ordinary points, on few, and on points that leave the fit open.
TEST(CvFit, ThreeSurfacesAtOnceAreTheThreeFittedAlone) {
    std::mt19937 rng(296);
    std::uniform_real_distribution<double> pos(-1.0, 1.0), val(-128.0, 128.0);
    int open = 0, cases = 0;
    for (const int kind : {0, 1, 2, 3, 4, 5, 6, 7})
        for (const int n : {0, 1, 5, 6, 7, 50, 3000}) {
            std::array<std::vector<std::array<double, 3>>, 3> lists;
            cv::Poly2Fit3 fit;
            for (int i = 0; i < n; ++i) {
                double x = pos(rng), y = pos(rng);
                if (kind == 1) y = 0.25;                             // one line: nothing fixes the terms in y
                if (kind == 2) x = 0.5, y = -0.5;                    // one point
                if (kind == 3) y = x;                                // the diagonal
                if (kind == 4) x *= 1.0e-7, y *= 1.0e-7;             // all in one spot, nearly
                if (kind == 5) x = std::round(x), y = std::round(y); // nine places only
                if (kind == 7)
                    x = y = std::round(4000.0 * x); // the diagonal far out: sums that swallow the ridge
                double z[3] = {40.0 + 5.0 * x - 3.0 * y + 2.0 * x * y + 0.01 * val(rng), val(rng),
                               kind == 6 ? 0.0 : 7.0};
                for (size_t c = 0; c < 3; ++c)
                    lists[c].push_back({x, y, z[c]});
                fit.add(x, y, z);
            }
            ASSERT_EQ(fit.points(), n);
            const std::array<std::array<double, 6>, 3> got = fit.fit();
            for (size_t c = 0; c < 3; ++c) {
                const std::array<double, 6> want = cv::fitPoly2(lists[c]);
                for (size_t k = 0; k < 6; ++k) {
                    ASSERT_TRUE(sameBits(got[c][k], want[k]))
                        << "points " << kind << ", " << n << " of them, surface " << c << ", term " << k
                        << ": " << got[c][k] << " for " << want[k];
                }
            }
            open += kind >= 1 && kind <= 3 && n >= 50 ? 1 : 0;
            ++cases;
        }
    EXPECT_EQ(cases, 56);
    EXPECT_EQ(open, 6);
    // and a fit of ordinary points is the surface they lie on
    cv::Poly2Fit3 fit;
    for (int i = 0; i < 400; ++i) {
        const double x = pos(rng), y = pos(rng);
        const double z[3] = {1.0 + 2.0 * x + 3.0 * y + 4.0 * x * x + 5.0 * x * y + 6.0 * y * y, -x, 9.0};
        fit.add(x, y, z);
    }
    const auto c = fit.fit();
    for (int k = 0; k < 6; ++k)
        EXPECT_NEAR(c[0][static_cast<size_t>(k)], k + 1.0, 1e-6);
    EXPECT_NEAR(c[1][1], -1.0, 1e-6);
    EXPECT_NEAR(c[2][0], 9.0, 1e-6);
    EXPECT_NEAR(c[2][3], 0.0, 1e-6);
}

// U096: the background model of stage A (three surfaces over the image, and the noise of the ground) is, bit
// for bit, the one the earlier code made from three lists of samples: on calm, uneven and noisy grounds, with
// cards on them, with the narrow gate of the second reading, and on images too small for a fit.
TEST(Detection, TheBackgroundModelIsTheOneFittedFromLists) {
    std::mt19937 rng(396);
    std::normal_distribution<float> grain(0.0f, 1.0f);
    int fitted = 0, unfitted = 0, gateMatters = 0, cases = 0;
    for (const auto& [w, h] : std::initializer_list<std::pair<int64_t, int64_t>>{
             {1, 1}, {9, 7}, {12, 10}, {20, 14}, {61, 47}, {300, 200}, {640, 901}, {850, 1169}, {1700, 1200}})
        for (const int ground : {0, 1, 2, 3}) {
            detail::LabImage lab;
            lab.w = w;
            lab.h = h;
            lab.v.resize(static_cast<size_t>(w * h) * 3);
            const float noise = ground == 2 ? 2.5f : ground == 3 ? 0.0f : 0.4f;
            for (int64_t y = 0; y < h; ++y)
                for (int64_t x = 0; x < w; ++x) {
                    float* p = lab.v.data() + static_cast<size_t>(y * w + x) * 3;
                    const float u = static_cast<float>(x) / static_cast<float>(w),
                                v = static_cast<float>(y) / static_cast<float>(h);
                    // a ground that gets darker to one side and to the corners, or a level one
                    const float shade = ground == 1 ? 9.0f * u + 14.0f * (u - 0.5f) * (v - 0.5f) : 0.0f;
                    p[0] = 92.0f - shade + noise * grain(rng);
                    p[1] = 1.0f + 0.3f * shade + noise * grain(rng);
                    p[2] = -3.0f + noise * grain(rng);
                    // cards: a bright frame with a dark picture, some near the border
                    const int64_t cx = x % 400, cy = y % 380;
                    if (cx > 60 && cx < 330 && cy > 30 && cy < 350 && w > 100) {
                        const bool picture = cx > 80 && cx < 310 && cy > 50 && cy < 270;
                        p[0] = picture ? 30.0f + 20.0f * u : 97.0f;
                        p[1] = picture ? 12.0f : 0.0f;
                        p[2] = picture ? -20.0f * v : 2.0f;
                    }
                }
            for (const double maxGate : {std::numeric_limits<double>::max(), 6.0, 2.0}) {
                const detail::BackgroundModel want = backgroundFromLists(lab, maxGate);
                const detail::BackgroundModel got = detail::backgroundModel(lab, maxGate);
                SCOPED_TRACE(std::to_string(w) + " x " + std::to_string(h) + ", ground " +
                             std::to_string(ground) + ", gate " + std::to_string(maxGate));
                ASSERT_TRUE(sameBits(got.noise, want.noise)) << got.noise << " for " << want.noise;
                for (size_t c = 0; c < 3; ++c)
                    for (size_t k = 0; k < 6; ++k)
                        ASSERT_TRUE(sameBits(got.poly[c][k], want.poly[c][k]))
                            << "surface " << c << ", term " << k << ": " << got.poly[c][k] << " for "
                            << want.poly[c][k];
                const bool flat = got.poly[0][1] == 0 && got.poly[0][2] == 0 && got.poly[0][3] == 0;
                (flat ? unfitted : fitted) += 1;
                ++cases;
            }
            const auto wide = detail::backgroundModel(lab, std::numeric_limits<double>::max());
            const auto narrow = detail::backgroundModel(lab, 2.0);
            gateMatters += wide.poly != narrow.poly ? 1 : 0;
        }
    EXPECT_EQ(cases, 108);
    EXPECT_GE(fitted, 60);   // surfaces were fitted
    EXPECT_GE(unfitted, 24); // and on the small images none was: fewer than 50 samples
    EXPECT_GE(gateMatters, 8);
    // a fitted surface follows the ground: the darker side of the uneven ground is darker in the model
    detail::LabImage lab;
    lab.w = 600;
    lab.h = 400;
    lab.v.resize(static_cast<size_t>(lab.w * lab.h) * 3);
    for (int64_t y = 0; y < lab.h; ++y)
        for (int64_t x = 0; x < lab.w; ++x) {
            float* p = lab.v.data() + static_cast<size_t>(y * lab.w + x) * 3;
            p[0] = 90.0f - 10.0f * static_cast<float>(x) / 600.0f;
            p[1] = 2.0f;
            p[2] = -1.0f;
        }
    const auto model = detail::backgroundModel(lab, std::numeric_limits<double>::max());
    float left[3], right[3];
    detail::surfacesAt(model.poly, lab.w, lab.h, 10, 200, left);
    detail::surfacesAt(model.poly, lab.w, lab.h, 590, 200, right);
    EXPECT_NEAR(left[0], 90.0f - 10.0f * 10.0f / 600.0f, 0.05f);
    EXPECT_NEAR(right[0], 90.0f - 10.0f * 590.0f / 600.0f, 0.05f);
    EXPECT_NEAR(left[1], 2.0f, 0.05f);
    EXPECT_NEAR(right[2], -1.0f, 0.05f);
    EXPECT_DOUBLE_EQ(model.noise, 0.5); // a ground without noise has the least noise the model gives
}

TEST(Proxy, BoxSumsAreTheOnesAddedSampleBySample) {
    for (const int bits : {8, 16})
        for (int ch = 1; ch <= 4; ++ch)
            for (const int64_t width : {1, 2, 5, 64, 733})
                for (const int64_t scale : {1, 2, 3, 7, 64, 1000}) {
                    SCOPED_TRACE(std::to_string(bits) + " bits, " + std::to_string(ch) + " channels, width " +
                                 std::to_string(width) + ", scale " + std::to_string(scale));
                    const ImageBuffer img = fk::test::makePatternImage(width, 2, ch, bits, 7);
                    const int bps = bits / 8;
                    const size_t n = static_cast<size_t>((width + scale - 1) / scale) * 3;
                    // sample by sample, as doubles, two rows on top of each other
                    std::vector<double> want(n, 0.0);
                    for (int64_t y = 0; y < 2; ++y)
                        for (int64_t x = 0; x < width; ++x)
                            for (int c = 0; c < 3; ++c) {
                                const int from = ch <= 2 ? 0 : c;
                                double v;
                                if (bps == 1)
                                    v = img.row(y)[x * ch + from];
                                else {
                                    uint16_t t;
                                    std::memcpy(&t, img.row(y) + (x * ch + from) * 2, 2);
                                    v = t;
                                }
                                want[static_cast<size_t>(x / scale) * 3 + static_cast<size_t>(c)] += v;
                            }
                    // the sums keep what they held, and nothing is written behind them
                    std::vector<uint64_t> got(n + 3, 0);
                    got[n] = got[n + 1] = got[n + 2] = 12345;
                    for (int64_t y = 0; y < 2; ++y)
                        detail::addRowToBoxSums(img.row(y), width, ch, bps, scale, got.data());
                    for (size_t i = 0; i < n; ++i)
                        ASSERT_EQ(static_cast<double>(got[i]), want[i]) << "sum " << i;
                    EXPECT_EQ(got[n], 12345u);
                    EXPECT_EQ(got[n + 1], 12345u);
                    EXPECT_EQ(got[n + 2], 12345u);
                }
    // the largest samples do not run over: a whole 16-bit row of them in one proxy pixel
    std::vector<uint8_t> white(2 * 3 * 70000, 0xFF);
    std::vector<uint64_t> sums(3, 0);
    detail::addRowToBoxSums(white.data(), 70000, 3, 2, 70000, sums.data());
    EXPECT_EQ(sums[0], 70000ull * 65535ull);
    EXPECT_EQ(sums[1], 70000ull * 65535ull);
    EXPECT_EQ(sums[2], 70000ull * 65535ull);
}

TEST(Proxy, AProxyIsTheOneAddedSampleBySample) {
    ResetKnobs reset;
    struct Size {
        int64_t w, h;
    };
    for (const int bits : {8, 16})
        for (int ch = 1; ch <= 4; ++ch)
            // 2100 x 70 at long side 64: 33 x 33 samples a proxy pixel, 16-bit sums beyond what a float holds
            for (const Size size :
                 {Size{733, 517}, Size{64, 64}, Size{65, 129}, Size{1, 300}, Size{300, 1}, Size{2100, 70}})
                for (const int longSide : {64, 100, 517, 3000}) {
                    SCOPED_TRACE(std::to_string(bits) + " bits, " + std::to_string(ch) + " channels, " +
                                 std::to_string(size.w) + " x " + std::to_string(size.h) + ", long side " +
                                 std::to_string(longSide));
                    const ImageBuffer img = fk::test::makePatternImage(size.w, size.h, ch, bits, 3);
                    ImageInfo info;
                    info.width = size.w;
                    info.height = size.h;
                    info.channels = ch;
                    info.bitsPerSample = bits;
                    const std::vector<float> want = proxyBySamples(img, longSide);
                    for (const int threads : {1, 3}) {
                        detail::setDecodeThreads(threads);
                        const auto src = makeBufferSource(img, info);
                        CancelToken c;
                        auto px = buildProxy(*src, longSide, c, {});
                        ASSERT_TRUE(px.ok());
                        ASSERT_EQ(px->rgb.size(), want.size());
                        EXPECT_EQ(std::memcmp(px->rgb.data(), want.data(), want.size() * sizeof(float)), 0)
                            << "threads " << threads;
                    }
                }
}

TEST(ParallelDecode, RegionIsBitIdenticalWhateverTheSplit) {
    ResetKnobs reset;
    TempDir dir;
    const auto all = layouts();
    for (size_t li = 0; li < all.size(); ++li) {
        const Layout& l = all[li];
        SCOPED_TRACE(l.name);
        const auto img = fk::test::makePatternImage(640, 700, l.channels, l.bits, 3);
        const auto p = dir / ("r" + std::to_string(li) + ".tif");
        fk::test::writeTestTiff(p, img, l.opt);
        for (const RectI r : {RectI{0, 0, 640, 700}, RectI{37, 101, 411, 533}, RectI{600, 690, 40, 10}}) {
            const std::string serial = regionDigest(p, r, 1);
            for (int t : {2, 3, 5})
                EXPECT_EQ(regionDigest(p, r, t), serial) << "threads " << t << " rect " << r.x << "," << r.y;
        }
    }
}

TEST(ParallelDecode, ReplacedFileIsNeverMixedIn) {
    ResetKnobs reset;
    TempDir dir;
    const auto p = dir / "scan.tif";
    fk::test::TestTiffOptions o;
    o.compression = COMPRESSION_LZW;
    o.rowsPerStrip = 16;
    fk::test::writeTestTiff(p, fk::test::makePatternImage(300, 400, 3, 16, 1), o);
    auto s = openTiff(p);
    ASSERT_TRUE(s.ok());
    EXPECT_EQ(detail::openSiblingReaders(**s, 2).size(), 2u);
#ifndef _WIN32 // Windows cannot replace a file that is open: there the guard is covered by the layout check
               // alone
    // same size and layout, different pixels (a re-scan saved under the same name)
    const auto q = dir / "other.tif";
    fk::test::writeTestTiff(q, fk::test::makePatternImage(300, 400, 3, 16, 2), o);
    std::filesystem::rename(q, p);
    EXPECT_TRUE(detail::openSiblingReaders(**s, 2).empty());
    // the parallel pass falls back to the original reader alone
    detail::setDecodeThreads(3);
    CancelToken c;
    auto px = buildProxy(**s, 100, c, {});
    ASSERT_TRUE(px.ok());
    auto orig = fk::test::makePatternImage(300, 400, 3, 16, 1);
    const auto q2 = dir / "orig.tif";
    fk::test::writeTestTiff(q2, orig, o);
    EXPECT_EQ(sha256Hex(px->rgb.data(), px->rgb.size() * sizeof(float)), proxyDigest(q2, 1));
#endif
}

TEST(ParallelDecode, FirstFailingPartIsReportedAndExceptionsReachTheCaller) {
    ResetKnobs reset;
    TempDir dir;
    const auto p = dir / "scan.tif";
    fk::test::TestTiffOptions o;
    o.compression = COMPRESSION_LZW;
    fk::test::writeTestTiff(p, fk::test::makePatternImage(64, 64, 3, 8, 1), o);
    auto s = openTiff(p);
    ASSERT_TRUE(s.ok());
    std::atomic<int> ran{0};
    auto st =
        detail::runPartsInParallel(**s, 4, [&](ImageSource&, int part, int parts, const auto&) -> Status {
            EXPECT_EQ(parts, 4);
            ++ran;
            if (part >= 2) return makeError(Errc::damaged_file, "part " + std::to_string(part));
            return {};
        });
    ASSERT_FALSE(st.ok());
    EXPECT_EQ(st.error().message, "part 2");
    EXPECT_EQ(ran.load(), 4);
    EXPECT_THROW(detail::runPartsInParallel(**s, 3,
                                            [&](ImageSource&, int part, int, const auto&) -> Status {
                                                if (part == 1) throw std::runtime_error("boom");
                                                return {};
                                            }),
                 std::runtime_error);
}

TEST(ParallelDecode, CancellationStopsEveryPart) {
    ResetKnobs reset;
    TempDir dir;
    const auto p = dir / "scan.tif";
    fk::test::TestTiffOptions o;
    o.compression = COMPRESSION_LZW;
    fk::test::writeTestTiff(p, fk::test::makePatternImage(400, 400, 3, 16, 1), o);
    detail::setDecodeThreads(3);
    auto s = openTiff(p);
    ASSERT_TRUE(s.ok());
    CancelToken c;
    c.cancel();
    auto px = buildProxy(**s, 100, c, {});
    ASSERT_FALSE(px.ok());
    EXPECT_EQ(px.error().code, Errc::cancelled);
}

TEST(ParallelDecode, SplitRangeIsContiguousAndAligned) {
    const auto b = detail::splitRange(1000, 3, 128);
    ASSERT_EQ(b.size(), 4u);
    EXPECT_EQ(b.front(), 0);
    EXPECT_EQ(b.back(), 1000);
    for (size_t i = 1; i + 1 < b.size(); ++i) {
        EXPECT_EQ(b[i] % 128, 0);
        EXPECT_LE(b[i - 1], b[i]);
    }
    const auto tiny = detail::splitRange(2, 5, 1);
    EXPECT_EQ(tiny.back(), 2);
}

// U086: a scan that fits the source's cache is held decoded once it has been read (the proxy does that). A
// later pass over it copies rows from that cache; further readers would decode the file again, which made
// the refinement pass of a 51 MB scan take 0.36 s instead of 0.006 s.
TEST(ParallelDecode, ASourceHoldingItsWholePictureIsReadByOneWorker) {
    ResetKnobs reset;
    TempDir dir;
    fk::test::TestTiffOptions strips;
    strips.compression = COMPRESSION_LZW;
    strips.rowsPerStrip = 16;
    const auto img = fk::test::makePatternImage(640, 700, 3, 16, 3);
    const auto p = dir / "held.tif";
    fk::test::writeTestTiff(p, img, strips);
    auto s = openTiff(p);
    ASSERT_TRUE(s.ok());
    TiffSource& src = **s;
    const size_t rowBytes = static_cast<size_t>(src.info().rowBytes());
    std::vector<uint8_t> rows(rowBytes * 700);
    const uint64_t large = 1ull << 30; // a pass that gets several workers where the machine has them
    const int workers = detail::decodeThreadsFor(large);

    EXPECT_FALSE(detail::holdsWholePicture(src)) << "nothing read yet";
    EXPECT_EQ(detail::decodeThreadsFor(large, src), workers);
    ASSERT_TRUE(src.readRows(0, 350, 0, 640, rows.data(), rowBytes).ok());
    EXPECT_FALSE(detail::holdsWholePicture(src)) << "half of it read";
    EXPECT_EQ(detail::decodeThreadsFor(large, src), workers);
    ASSERT_TRUE(src.readRows(0, 700, 0, 640, rows.data(), rowBytes).ok());
    EXPECT_TRUE(detail::holdsWholePicture(src));
    EXPECT_EQ(detail::decodeThreadsFor(large, src), 1);
    EXPECT_EQ(detail::decodeThreadsFor(1, src), 1);

    // a count forced by a test or a benchmark is kept
    detail::setDecodeThreads(3);
    EXPECT_EQ(detail::decodeThreadsFor(large, src), 3);
    detail::setDecodeThreads(0);

    // a cache made too small for the picture (2.7 MB) lets go of it: the workers as before
    ASSERT_TRUE(src.readRows(0, 16, 0, 640, rows.data(), rowBytes).ok()); // what the last read used stays
    src.setCacheBudget(1ull << 20);
    EXPECT_FALSE(detail::holdsWholePicture(src));
    EXPECT_EQ(detail::decodeThreadsFor(large, src), workers);
}

// ---- parallelFor -----------------------------------------------------------------------------------------

TEST(ParallelFor, RunsEveryIndexOnceAndRethrowsTheFirstException) {
    std::vector<std::atomic<int>> hits(5000);
    detail::parallelFor(5000, [&](int64_t i) { ++hits[static_cast<size_t>(i)]; });
    for (auto& h : hits)
        EXPECT_EQ(h.load(), 1);
    EXPECT_THROW(detail::parallelFor(1000,
                                     [](int64_t i) {
                                         if (i == 17) throw std::bad_alloc();
                                     }),
                 std::bad_alloc);
    detail::parallelFor(0, [](int64_t) { FAIL(); });
}

// ---- Lanczos-3 -------------------------------------------------------------------------------------------

TEST(Lanczos3, WithinOneCodeOfTheReferenceImplementation) {
    std::mt19937 rng(42);
    std::uniform_real_distribution<double> uni(0.0, 1.0);
    for (const int bits : {8, 16}) {
        for (const int ch : {1, 3, 4}) {
            const auto img = fk::test::makePatternImage(97, 83, ch, bits, static_cast<uint32_t>(bits + ch));
            for (const double k : {1.0, 1.5, 2.1, 3.0}) {
                const detail::Lanczos3 kernel(k);
                int maxCode = 0;
                double maxF = 0;
                for (int i = 0; i < 6000; ++i) {
                    double x = uni(rng) * 107 - 5, y = uni(rng) * 93 - 5; // edges and beyond (clamping)
                    if (i % 10 == 0) x = std::floor(x) + 0.5;             // exact pixel centres
                    if (i % 13 == 0) y = std::floor(y);                   // pixel corners
                    float a[4], b[4];
                    kernel.sample(img.data(), img.width(), img.height(), ch, bits, x, y, a);
                    detail::lanczosSampleReference(img.data(), img.width(), img.height(), ch, bits, x, y, k,
                                                   b);
                    for (int c = 0; c < ch; ++c) {
                        maxF = std::max(maxF, static_cast<double>(std::abs(a[c] - b[c])));
                        uint8_t qa[2], qb[2];
                        detail::storeSample(qa, bits, a[c]);
                        detail::storeSample(qb, bits, b[c]);
                        int va = qa[0], vb = qb[0];
                        if (bits == 16) {
                            uint16_t ta, tb;
                            std::memcpy(&ta, qa, 2);
                            std::memcpy(&tb, qb, 2);
                            va = ta;
                            vb = tb;
                        }
                        maxCode = std::max(maxCode, std::abs(va - vb));
                    }
                }
                std::cout << "Lanczos3 bits " << bits << " ch " << ch << " kscale " << k
                          << ": max |Δ| = " << maxCode << " code(s), " << maxF << " normalised\n";
                EXPECT_LE(maxCode, 1) << "bits " << bits << " ch " << ch << " kscale " << k;
                EXPECT_LT(maxF, 1e-5);
            }
        }
    }
}

// ---- colour: optimised transforms to 8 bits ---------------------------------------------------------------

namespace {
/// Max |Δ| between the optimised and the full-precision transform over a dense sample of colours.
int maxDisplayError(const Profile& src, int inBits, const Profile& dst, Intent intent, bool bpc, int ch = 3) {
    std::vector<uint8_t> in;
    size_t n = 0;
    std::mt19937 rng(9);
    auto push = [&](uint32_t r, uint32_t g, uint32_t b) {
        const uint32_t v[3] = {r, g, b};
        for (int c = 0; c < ch; ++c) {
            if (inBits == 8) {
                in.push_back(static_cast<uint8_t>(v[c] >> 8));
            } else if (inBits == 16) {
                const uint16_t t = static_cast<uint16_t>(v[c]);
                in.insert(in.end(), reinterpret_cast<const uint8_t*>(&t),
                          reinterpret_cast<const uint8_t*>(&t) + 2);
            } else {
                const float f = static_cast<float>(v[c]) / 65535.0f;
                in.insert(in.end(), reinterpret_cast<const uint8_t*>(&f),
                          reinterpret_cast<const uint8_t*>(&f) + 4);
            }
        }
        ++n;
    };
    for (uint32_t v = 0; v < 65536; v += 7) // greys, every 7th code
        push(v, v, v);
    for (uint32_t v = 0; v < 4096; ++v) { // near black, every code, per channel
        push(v, 0, 0);
        push(0, v, 0);
        push(0, 0, v);
        push(v, v / 2, v / 3);
    }
    for (int i = 0; i < 200000; ++i) // random colours
        push(rng() & 0xFFFF, rng() & 0xFFFF, rng() & 0xFFFF);
    for (int i = 0; i < 20000; ++i) // random dark colours
        push(rng() & 0x0FFF, rng() & 0x0FFF, rng() & 0x0FFF);
    std::vector<uint8_t> a(n * 3), b(n * 3);
    detail::setTransformOptimisation(false);
    auto ref = Transform::create(src, {ch, inBits, false}, dst, {3, 8, false}, intent, bpc);
    detail::setTransformOptimisation(true);
    auto opt = Transform::create(src, {ch, inBits, false}, dst, {3, 8, false}, intent, bpc);
    EXPECT_TRUE(ref.ok() && opt.ok());
    if (!ref.ok() || !opt.ok()) return 999;
    EXPECT_FALSE(detail::usesFastPath(*ref));
    if (ch == 3 && inBits >= 16) {
        EXPECT_TRUE(detail::usesFastPath(*opt)) << "matrix-shaper RGB → 8-bit RGB should take the fast path";
    }
    ref->apply(in.data(), a.data(), n);
    opt->apply(in.data(), b.data(), n);
    int maxd = 0;
    for (size_t i = 0; i < a.size(); ++i)
        maxd = std::max(maxd, std::abs(int(a[i]) - int(b[i])));
    return maxd;
}
} // namespace

// 16-bit and float → 8-bit RGB between matrix-shaper profiles (the display) use a table-driven fast path that
// must stay within 1 code of the full-precision pipeline the pre-change code used for them. (8-bit → 8-bit
// transforms keep LittleCMS's own optimisation, unchanged by U038a; it is up to 3 codes off.)
TEST(Color, EightBitOutputOptimisedWithinOneCode) {
    ResetKnobs reset;
    const Profile rgb[] = {Profile::sRGB(), Profile::adobeRGB1998(), Profile::proPhoto()};
    for (const int inBits : {16, 32}) {
        for (const auto& s : rgb) {
            for (const auto& d : rgb) {
                for (const Intent it : {Intent::relative_colorimetric, Intent::perceptual}) {
                    const int e = maxDisplayError(s, inBits, d, it, true);
                    std::cout << "display transform " << inBits << "-bit " << s.description() << " → "
                              << d.description() << " (intent " << static_cast<int>(it)
                              << "): max |Δ| = " << e << "\n";
                    EXPECT_LE(e, 1) << inBits << "-bit " << s.description() << " → " << d.description();
                }
            }
        }
        const int g = maxDisplayError(Profile::gray22(), inBits, Profile::adobeRGB1998(),
                                      Intent::relative_colorimetric, true, 1);
        EXPECT_LE(g, 1) << "grey " << inBits << "-bit";
    }
}

TEST(Color, SixteenBitOutputsStayUnoptimised) {
    // T11: a 16-bit output must match the full-precision pipeline exactly (the optimisation is never used).
    ResetKnobs reset;
    std::vector<uint16_t> in(3 * 4096), a(in.size()), b(in.size());
    for (size_t i = 0; i < in.size(); ++i)
        in[i] = static_cast<uint16_t>((i * 2654435761u) & 0x0FFF);
    detail::setTransformOptimisation(false);
    auto ref = Transform::create(Profile::sRGB(), {3, 16, false}, Profile::proPhoto(), {3, 16, false});
    detail::setTransformOptimisation(true);
    auto opt = Transform::create(Profile::sRGB(), {3, 16, false}, Profile::proPhoto(), {3, 16, false});
    ASSERT_TRUE(ref.ok() && opt.ok());
    ref->apply(in.data(), a.data(), 4096);
    opt->apply(in.data(), b.data(), 4096);
    EXPECT_EQ(a, b);
}
