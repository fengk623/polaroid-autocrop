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
