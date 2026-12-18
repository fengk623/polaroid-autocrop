// U076: sources of one whole-file image (camera raw, PNG, JPEG, WebP, HEIC) that are open at the same time
// share one decoded copy; nothing is kept beyond the last source; a changed file is decoded again.
#include <gtest/gtest.h>

#include "decoded_share.hpp"
#include "fk/image_io.hpp"
#include "fk/memory.hpp"
#include "fk/util.hpp"
#include "support/test_support.hpp"

#include <atomic>
#include <chrono>
#include <fstream>
#include <stdexcept>
#include <thread>

using namespace fk;
using fk::detail::DecodedScan;
using fk::detail::decodedShareStats;
using fk::detail::sharedDecodedScan;
using fk::test::TempDir;

namespace {

Status writeImage(const std::filesystem::path& p, const ImageBuffer& img, FileFormat format) {
    WriteOptions o;
    o.format = format;
    o.bits = img.bits();
    o.dpiX = o.dpiY = 600;
    auto s = createSink(p, o);
    if (!s) return s.error();
    FK_TRY((*s)->begin(img.size(), img.channels(), img.bits()));
    FK_TRY((*s)->writeRows(img.data(), img.height(), img.rowBytes()));
    return (*s)->finish();
}

std::vector<uint8_t> allRows(ImageSource& src) {
    const ImageInfo& ii = src.info();
    std::vector<uint8_t> v(ii.rowBytes() * static_cast<size_t>(ii.height));
    EXPECT_TRUE(src.readRows(0, ii.height, 0, ii.width, v.data(), ii.rowBytes()).ok());
    return v;
}

void writeBytes(const std::filesystem::path& p, const std::vector<uint8_t>& bytes) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

/// A stand-in for a decoder: a 4 × 1 grey image whose first sample is `value`.
Result<DecodedScan> fakeScan(uint8_t value) {
    DecodedScan s;
    auto b = ImageBuffer::create(4, 1, 1, 8);
    if (!b) return b.error();
    s.pixels = std::move(*b);
    s.pixels.row(0)[0] = value;
    s.info.width = 4;
    s.info.height = 1;
    s.info.channels = 1;
    s.info.bitsPerSample = 8;
    return s;
}

struct Delta {
    detail::DecodedShareStats at = decodedShareStats();
    uint64_t decodes() const { return decodedShareStats().decodes - at.decodes; }
    uint64_t shared() const { return decodedShareStats().shared - at.shared; }
    uint64_t waited() const { return decodedShareStats().waited - at.waited; }
};

} // namespace

TEST(DecodedShare, ASecondSourceOfAnOpenFileTakesItsPixelsAndNothingStaysAfterTheLast) {
    TempDir dir;
    // the owner's file names: Chinese and Japanese as well as English
    for (const char* name : {"scan.png", "扫描 一.png", "スキャン 二.jpg"}) {
        const auto p = dir.path() / pathFromUtf8(name);
        const bool png = p.extension() == ".png";
        const auto img = fk::test::makePatternImage(301, 157, 3, png ? 16 : 8, 5);
        ASSERT_TRUE(writeImage(p, img, png ? FileFormat::png : FileFormat::jpeg).ok()) << name;
        const uint64_t held0 = BufferAccounting::instance().current(MemCategory::image);
        const Delta d;
        auto a = openScan(p);
        ASSERT_TRUE(a.ok()) << name << ": " << a.error().message;
        const uint64_t heldOne = BufferAccounting::instance().current(MemCategory::image);
        EXPECT_EQ(heldOne - held0, img.byteSize()) << name;
        auto b = openScan(p);
        ASSERT_TRUE(b.ok()) << name;
        EXPECT_EQ(d.decodes(), 1u) << name;
        EXPECT_EQ(d.shared(), 1u) << name;
        EXPECT_EQ(BufferAccounting::instance().current(MemCategory::image), heldOne) << name << ": one copy";
        const auto rowsA = allRows(**a);
        EXPECT_EQ(rowsA, allRows(**b)) << name;
        if (png) {
            EXPECT_EQ(std::memcmp(rowsA.data(), img.data(), rowsA.size()), 0) << name;
        }
        EXPECT_EQ((*a)->info().width, (*b)->info().width);
        EXPECT_EQ((*a)->info().bitsPerSample, (*b)->info().bitsPerSample);
        EXPECT_EQ((*a)->info().dpiX, (*b)->info().dpiX);
        EXPECT_EQ((*a)->info().icc, (*b)->info().icc);
        EXPECT_NEAR((*b)->info().dpiX, 600, 0.5) << name;
        // the second source outlives the first
        a->reset();
        EXPECT_EQ(allRows(**b), rowsA) << name;
        EXPECT_EQ(BufferAccounting::instance().current(MemCategory::image), heldOne) << name;
        b->reset();
        EXPECT_EQ(BufferAccounting::instance().current(MemCategory::image), held0) << name << ": freed";
        // nothing was kept: the next open decodes
        auto c = openScan(p);
        ASSERT_TRUE(c.ok()) << name;
        EXPECT_EQ(d.decodes(), 2u) << name;
        EXPECT_EQ(allRows(**c), rowsA) << name;
    }
}

TEST(DecodedShare, AChangedFileIsDecodedAgainAndTheOpenSourceKeepsWhatItRead) {
    TempDir dir;
    const auto p = dir / "scan.png";
    const auto first = fk::test::makePatternImage(120, 90, 3, 8, 1);
    const auto second = fk::test::makePatternImage(120, 90, 3, 8, 2);
    ASSERT_TRUE(writeImage(p, first, FileFormat::png).ok());
    auto a = openScan(p);
    ASSERT_TRUE(a.ok());
    std::filesystem::remove(p);
    ASSERT_TRUE(writeImage(p, second, FileFormat::png).ok());
    const Delta d;
    auto b = openScan(p);
    ASSERT_TRUE(b.ok());
    EXPECT_EQ(d.decodes(), 1u);
    EXPECT_EQ(d.shared(), 0u);
    const auto rowsA = allRows(**a), rowsB = allRows(**b);
    EXPECT_EQ(std::memcmp(rowsA.data(), first.data(), rowsA.size()), 0);
    EXPECT_EQ(std::memcmp(rowsB.data(), second.data(), rowsB.size()), 0);
}

// What tells a changed file: its size, its modification time, its first 64 KiB. Each alone is enough.
TEST(DecodedShare, SizeTimeAndFirstBytesEachTellAChangedFile) {
    TempDir dir;
    const auto p = dir / "file.bin";
    std::vector<uint8_t> bytes(100000, 7);
    writeBytes(p, bytes);
    const auto t0 = std::filesystem::last_write_time(p);
    uint8_t next = 1;
    const auto decode = [&] { return fakeScan(next++); };
    auto a = sharedDecodedScan(p, decode);
    ASSERT_TRUE(a.ok());
    EXPECT_EQ((*a)->pixels.row(0)[0], 1);
    {
        const Delta d; // unchanged: shared
        auto b = sharedDecodedScan(p, decode);
        ASSERT_TRUE(b.ok());
        EXPECT_EQ(b->get(), a->get());
        EXPECT_EQ(d.decodes(), 0u);
    }
    std::vector<std::shared_ptr<const DecodedScan>> alive{*a};
    const auto expectDecoded = [&](const char* what) {
        const Delta d;
        auto b = sharedDecodedScan(p, decode);
        ASSERT_TRUE(b.ok()) << what;
        EXPECT_EQ(d.decodes(), 1u) << what;
        for (const auto& old : alive)
            EXPECT_NE(b->get(), old.get()) << what;
        alive.push_back(*b);
    };
    // same size, same time, another first byte
    bytes[10] = 8;
    writeBytes(p, bytes);
    std::filesystem::last_write_time(p, t0);
    expectDecoded("first bytes");
    // same bytes, another time
    std::filesystem::last_write_time(p, t0 + std::chrono::seconds(5));
    expectDecoded("time");
    // one byte longer, same time
    bytes.push_back(7);
    writeBytes(p, bytes);
    std::filesystem::last_write_time(p, t0 + std::chrono::seconds(5));
    expectDecoded("size");
    // the file as it is now is shared again
    const Delta d;
    auto again = sharedDecodedScan(p, decode);
    ASSERT_TRUE(again.ok());
    EXPECT_EQ(again->get(), alive.back().get());
    EXPECT_EQ(d.decodes(), 0u);
}

TEST(DecodedShare, OpensAtTheSameTimeDecodeOnce) {
    TempDir dir;
    const auto p = dir / "file.bin";
    writeBytes(p, std::vector<uint8_t>(5000, 3));
    std::atomic<int> running{0}, most{0};
    const auto decode = [&]() -> Result<DecodedScan> {
        const int now = ++running;
        int seen = most.load();
        while (now > seen && !most.compare_exchange_weak(seen, now)) {
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        --running;
        return fakeScan(9);
    };
    const Delta d;
    constexpr int kThreads = 6;
    std::vector<std::shared_ptr<const DecodedScan>> got(kThreads);
    {
        std::vector<std::thread> ts;
        for (int i = 0; i < kThreads; ++i)
            ts.emplace_back([&, i] {
                auto r = sharedDecodedScan(p, decode);
                if (r) got[static_cast<size_t>(i)] = *r;
            });
        for (auto& t : ts)
            t.join();
    }
    EXPECT_EQ(d.decodes(), 1u);
    EXPECT_EQ(most.load(), 1);
    EXPECT_EQ(d.shared(), static_cast<uint64_t>(kThreads - 1));
    for (const auto& g : got) {
        ASSERT_TRUE(g);
        EXPECT_EQ(g.get(), got[0].get());
    }
    // the same through openScan, with a real decoder
    const auto png = dir / "scan.png";
    const auto img = fk::test::makePatternImage(400, 300, 3, 8, 4);
    ASSERT_TRUE(writeImage(png, img, FileFormat::png).ok());
    const Delta d2;
    std::vector<std::unique_ptr<TiffSource>> srcs(4);
    std::vector<std::vector<uint8_t>> rows(4);
    {
        std::vector<std::thread> ts;
        for (size_t i = 0; i < srcs.size(); ++i)
            ts.emplace_back([&, i] {
                auto r = openScan(png);
                if (!r) return;
                srcs[i] = std::move(*r);
                rows[i] = allRows(*srcs[i]);
            });
        for (auto& t : ts)
            t.join();
    }
    EXPECT_EQ(d2.decodes(), 1u);
    for (size_t i = 0; i < srcs.size(); ++i) {
        ASSERT_TRUE(srcs[i]);
        ASSERT_EQ(rows[i].size(), img.byteSize());
        EXPECT_EQ(std::memcmp(rows[i].data(), img.data(), img.byteSize()), 0);
    }
}

TEST(DecodedShare, AFailedOrThrowingDecodeIsNotSharedAndNobodyWaitsForIt) {
    TempDir dir;
    const auto p = dir / "file.bin";
    writeBytes(p, std::vector<uint8_t>(5000, 3));
    // every caller of a failing decode gets the error, from its own decode
    {
        const auto failing = [&]() -> Result<DecodedScan> {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            return makeError(Errc::damaged_file, "damaged");
        };
        const Delta d;
        std::atomic<int> errors{0};
        std::vector<std::thread> ts;
        for (int i = 0; i < 4; ++i)
            ts.emplace_back([&] {
                auto r = sharedDecodedScan(p, failing);
                if (!r && r.error().code == Errc::damaged_file) ++errors;
            });
        for (auto& t : ts)
            t.join();
        EXPECT_EQ(errors.load(), 4);
        EXPECT_EQ(d.decodes(), 4u);
        EXPECT_EQ(d.shared(), 0u);
    }
    // an exception (a failed allocation) reaches its caller; the callers that waited decode themselves
    {
        std::atomic<int> calls{0};
        const auto throwsOnce = [&]() -> Result<DecodedScan> {
            if (calls++ == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(40));
                throw std::bad_alloc();
            }
            return fakeScan(5);
        };
        std::atomic<int> thrown{0}, fine{0};
        std::vector<std::shared_ptr<const DecodedScan>> keep(4);
        std::vector<std::thread> ts;
        for (size_t i = 0; i < keep.size(); ++i)
            ts.emplace_back([&, i] {
                try {
                    auto r = sharedDecodedScan(p, throwsOnce);
                    if (r) {
                        keep[i] = *r;
                        ++fine;
                    }
                } catch (const std::bad_alloc&) {
                    ++thrown;
                }
            });
        for (auto& t : ts)
            t.join();
        EXPECT_EQ(thrown.load(), 1);
        EXPECT_EQ(fine.load(), 3);
    }
    // a real damaged file through openScan: an error each time, and a good file afterwards opens
    const auto bad = dir / "bad.png";
    writeBytes(bad, {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0, 1});
    EXPECT_FALSE(openScan(bad).ok());
    EXPECT_FALSE(openScan(bad).ok());
    const auto img = fk::test::makePatternImage(40, 30, 3, 8, 4);
    std::filesystem::remove(bad);
    ASSERT_TRUE(writeImage(bad, img, FileFormat::png).ok());
    auto ok = openScan(bad);
    ASSERT_TRUE(ok.ok());
    EXPECT_EQ(allRows(**ok).size(), img.byteSize());
}
