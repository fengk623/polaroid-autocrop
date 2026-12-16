// U039a: file-system and pixel-loop robustness found by the 2026-12-15 audits (docs/v1/BUGLOG.md A-L-*,
// A-P-*).
#include <gtest/gtest.h>

#include "file_safety.hpp"
#include "fk/util.hpp"
#include "pixel_ops.hpp"
#include "support/test_support.hpp"

#include <atomic>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <vector>

using namespace fk;
using fk::test::TempDir;
namespace fs = std::filesystem;

// ---------------------------------------------------------------- A-L-M9: one stored form for a path

TEST(Paths, WindowsFormsAreStoredInOneForm) {
    const auto w = PathStyle::windows;
    EXPECT_EQ(normalizePathText("C:\\x\\scans\\a.tif", w), "C:/x/scans/a.tif");
    EXPECT_EQ(normalizePathText("C:/x\\scans/a.tif", w), "C:/x/scans/a.tif") << "relocated: mixed";
    EXPECT_EQ(normalizePathText("c:\\x\\", w), "C:/x") << "drive letter upper case, no trailing separator";
    EXPECT_EQ(normalizePathText("C:\\", w), "C:/") << "a root keeps its separator";
    EXPECT_EQ(normalizePathText("C:\\x\\\\scans", w), "C:/x/scans");
    EXPECT_EQ(normalizePathText("\\\\server\\share\\scans\\a.tif", w), "//server/share/scans/a.tif");
    EXPECT_EQ(normalizePathText("\\\\?\\C:\\x\\a.tif", w), "C:/x/a.tif") << "long-path prefix";
    EXPECT_EQ(normalizePathText("\\\\?\\UNC\\server\\share\\a.tif", w), "//server/share/a.tif");
    EXPECT_EQ(normalizePathText("C:/x/scans/a.tif", w), "C:/x/scans/a.tif") << "Qt's form is the stored form";
    EXPECT_EQ(normalizePathText("", w), "");
}

TEST(Paths, WindowsComparisonIgnoresSeparatorAndCase) {
    const auto w = PathStyle::windows;
    EXPECT_TRUE(samePathText("C:\\x\\scans", "C:/x/scans", w));
    EXPECT_TRUE(samePathText("c:/X/Scans/", "C:\\x\\scans", w));
    EXPECT_FALSE(samePathText("C:/x/scans", "C:/x/scans2", w));
    EXPECT_FALSE(samePathText("C:/x/scans", "D:/x/scans", w));
}

TEST(Paths, PosixPathsAreKeptAsTheyAre) {
    const auto p = PathStyle::posix;
    // on macOS and Linux a backslash is part of a name, and names differ by case
    EXPECT_EQ(normalizePathText("/Users/a/scan\\1.tif", p), "/Users/a/scan\\1.tif");
    EXPECT_EQ(normalizePathText("/Users/a/Scans", p), "/Users/a/Scans");
    EXPECT_FALSE(samePathText("/a/Scans", "/a/scans", p));
    EXPECT_TRUE(samePathText("/a/scans", "/a/scans", p));
}

// ---------------------------------------------------------------- A-L-M4: Windows paths over 260 characters

TEST(LongPaths, LongAbsolutePathsGetTheExtendedPrefix) {
    const std::wstring dir = L"C:\\Users\\me\\" + std::wstring(240, L'a');
    EXPECT_EQ(detail::windowsLongPath(dir + L"\\scan.tif"), L"\\\\?\\" + dir + L"\\scan.tif");
    // forward slashes and . / .. are resolved: Windows does not normalise a prefixed path
    EXPECT_EQ(detail::windowsLongPath(L"c:/Users/me/" + std::wstring(240, L'a') + L"/./x/../scan.tif"),
              L"\\\\?\\" + dir + L"\\scan.tif");
    const std::wstring unc = L"\\\\server\\share\\" + std::wstring(240, L'b') + L"\\scan.tif";
    EXPECT_EQ(detail::windowsLongPath(unc),
              L"\\\\?\\UNC\\server\\share\\" + std::wstring(240, L'b') + L"\\scan.tif");
}

TEST(LongPaths, ShortRelativeOrPrefixedPathsAreUnchanged) {
    EXPECT_EQ(detail::windowsLongPath(L"C:\\x\\scan.tif"), L"C:\\x\\scan.tif");
    const std::wstring rel = std::wstring(250, L'r') + L"\\scan.tif";
    EXPECT_EQ(detail::windowsLongPath(rel), rel);
    const std::wstring pre = L"\\\\?\\C:\\" + std::wstring(250, L'p');
    EXPECT_EQ(detail::windowsLongPath(pre), pre);
}

#if defined(_WIN32)
TEST(LongPaths, FilesOverMaxPathAreWrittenAndRead) {
    TempDir t;
    fs::path dir = t.path();
    while (dir.wstring().size() < 300)
        dir /= std::wstring(40, L'd');
    // the folders are made through the `\\?\` form: the test program has no long-path manifest
    const fs::path longDir(detail::windowsLongPath(dir.wstring()));
    std::error_code ec;
    fs::create_directories(longDir, ec);
    ASSERT_FALSE(ec) << ec.message();
    const fs::path f = dir / L"scan.bin";
    std::FILE* out = openFile(f, "wb");
    ASSERT_NE(out, nullptr);
    std::fputs("long", out);
    std::fclose(out);
    std::FILE* in = openFile(f, "rb");
    ASSERT_NE(in, nullptr);
    char buf[8] = {};
    EXPECT_EQ(std::fread(buf, 1, 4, in), 4u);
    std::fclose(in);
    EXPECT_STREQ(buf, "long");
    fs::remove_all(fs::path(L"\\\\?\\" + fs::path(t.path()).lexically_normal().make_preferred().wstring()),
                   ec);
}
#endif

// ---------------------------------------------------------------- A-P-R8: a throwing worker

TEST(ParallelFor, AWorkerExceptionReachesTheCaller) {
    std::atomic<int> ran{0};
    bool caught = false;
    try {
        detail::parallelFor(
            10000,
            [&](int64_t i) {
                ++ran;
                if (i == 17) throw std::runtime_error("worker failed");
            },
            4); // threads, whatever this machine has
    } catch (const std::runtime_error& e) {
        caught = std::string(e.what()) == "worker failed";
    }
    EXPECT_TRUE(caught) << "the first exception is rethrown on the calling thread (no std::terminate)";
    EXPECT_GT(ran.load(), 0);
}

// ---------------------------------------------------------------- A-P-R9: Lanczos kernels over 64 taps

namespace {
/// Straightforward Lanczos-3 with the whole kernel (reference).
double referenceSample(const std::vector<uint8_t>& img, int64_t w, int64_t h, double x, double y, double k) {
    auto l3 = [](double v) {
        v = std::abs(v);
        if (v < 1e-9) return 1.0;
        if (v >= 3.0) return 0.0;
        const double pv = 3.14159265358979323846 * v;
        return 3.0 * std::sin(pv) * std::sin(pv / 3.0) / (pv * pv);
    };
    const double cx = x - 0.5, cy = y - 0.5;
    double acc = 0, ws = 0;
    for (int64_t j = static_cast<int64_t>(std::floor(cy - 3 * k)) + 1; j <= std::floor(cy + 3 * k); ++j)
        for (int64_t i = static_cast<int64_t>(std::floor(cx - 3 * k)) + 1; i <= std::floor(cx + 3 * k); ++i) {
            const double wgt = l3((i - cx) / k) * l3((j - cy) / k);
            const int64_t xx = std::clamp<int64_t>(i, 0, w - 1), yy = std::clamp<int64_t>(j, 0, h - 1);
            acc += wgt * img[static_cast<size_t>(yy * w + xx)] / 255.0;
            ws += wgt;
        }
    return std::clamp(acc / ws, 0.0, 1.0);
}
} // namespace

TEST(Lanczos, LargeDownscalesUseTheWholeKernel) {
    // a vertical edge: a kernel cut on one side moves the result
    const int64_t w = 400, h = 40;
    std::vector<uint8_t> img(static_cast<size_t>(w * h));
    for (int64_t y = 0; y < h; ++y)
        for (int64_t x = 0; x < w; ++x)
            img[static_cast<size_t>(y * w + x)] = static_cast<uint8_t>(x < 200 ? 0 : (x * 7 + y) % 256);
    for (double k : {1.0, 3.0, 10.0, 12.0, 25.0}) {
        float v = 0;
        detail::lanczosSample(img.data(), w, h, 1, 8, 205.3, 20.0, k, &v);
        EXPECT_NEAR(v, referenceSample(img, w, h, 205.3, 20.0, k), 1e-5) << "kscale " << k;
    }
}

// ---------------------------------------------------------------- A-P-R3: temp files left by a crash

TEST(TempFiles, OnlyOurOwnStaleTempFilesAreRemoved) {
    TempDir t;
    const auto old = fs::file_time_type::clock::now() - std::chrono::hours(48);
    auto make = [&](const std::string& name, bool stale) {
        std::ofstream(t / name) << "x";
        if (stale) fs::last_write_time(t / name, old);
    };
    make("catalog.fkproj.fk-tmp-abc12345", true);             // ours, stale → removed
    make("scan_P01_EDIT_v001.tif.fk-tmp-zz99aa00", true);     // ours, stale → removed
    make("catalog.fkproj.fk-tmp-abc12346", false);            // ours, being written now → kept
    make("notes.fk-tmp-ABC12345", true);                      // not our token alphabet → kept
    make("notes.fk-tmp-abc1234", true);                       // 7 characters → kept
    make(".fk-tmp-abc12345", true);                           // no name before the mark → kept
    make("scan.tif", true);                                   // a user's file → kept
    fs::create_directory(t / ".L.fklibrary.fk-tmp-abc12345"); // a folder → kept
    std::ofstream(t / ".L.fklibrary.fk-tmp-abc12345" / "inside.fk-tmp-abc12345") << "x";
    fs::last_write_time(t / ".L.fklibrary.fk-tmp-abc12345" / "inside.fk-tmp-abc12345", old);
    EXPECT_EQ(detail::removeStaleTempFiles(t.path(), detail::kStaleTempAge), 2);
    EXPECT_FALSE(fs::exists(t / "catalog.fkproj.fk-tmp-abc12345"));
    EXPECT_FALSE(fs::exists(t / "scan_P01_EDIT_v001.tif.fk-tmp-zz99aa00"));
    for (const char* kept : {"catalog.fkproj.fk-tmp-abc12346", "notes.fk-tmp-ABC12345",
                             "notes.fk-tmp-abc1234", ".fk-tmp-abc12345", "scan.tif"})
        EXPECT_TRUE(fs::exists(t / kept)) << kept;
    EXPECT_TRUE(fs::exists(t / ".L.fklibrary.fk-tmp-abc12345" / "inside.fk-tmp-abc12345")) << "not recursive";
}

TEST(TempFiles, WritingIntoAFolderClearsItsStaleTempFiles) {
    TempDir t;
    std::ofstream(t / "p.fkproj.fk-tmp-0123abcd") << "{ half";
    fs::last_write_time(t / "p.fkproj.fk-tmp-0123abcd",
                        fs::file_time_type::clock::now() - std::chrono::hours(30));
    std::ofstream(t / "p.fkproj.fk-tmp-0123abce") << "{ half";
    WriteOptions o;
    o.bits = 8;
    o.compression = Compression::none;
    auto sink = createSink(t / "out.tif", o);
    ASSERT_TRUE(sink.ok());
    EXPECT_FALSE(fs::exists(t / "p.fkproj.fk-tmp-0123abcd"));
    EXPECT_TRUE(fs::exists(t / "p.fkproj.fk-tmp-0123abce")) << "a recent one may belong to a running writer";
    (*sink)->abort();
}
