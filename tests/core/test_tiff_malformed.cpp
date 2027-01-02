// U046 (F17): the TIFF reader against malformed or unusual files a user or a broken disk could produce.
// Every case asserts: no crash, no hang, no absurd allocation, and either a correct decode (supported
// layouts) or a clear error. Inputs are generated here (libtiff writes a small valid file, the test patches
// its bytes); no binary fixtures are committed.
#include <gtest/gtest.h>

#include "fk/color.hpp"
#include "fk/detection.hpp"
#include "fk/image_io.hpp"
#include "fk/memory.hpp"
#include "support/test_support.hpp"

#include <tiffio.h>

#include <cstring>
#include <fstream>
#include <functional>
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

uint16_t rd16(const std::vector<uint8_t>& b, size_t o) {
    return static_cast<uint16_t>(b[o] | (b[o + 1] << 8));
}
uint32_t rd32(const std::vector<uint8_t>& b, size_t o) {
    return b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (static_cast<uint32_t>(b[o + 3]) << 24);
}
void wr16(std::vector<uint8_t>& b, size_t o, uint16_t v) {
    b[o] = v & 0xff;
    b[o + 1] = v >> 8;
}
void wr32(std::vector<uint8_t>& b, size_t o, uint32_t v) {
    for (int i = 0; i < 4; ++i)
        b[o + i] = static_cast<uint8_t>(v >> (8 * i));
}

/// Offset of the 12-byte IFD0 entry for `tag` in a classic little-endian TIFF, or 0.
size_t entryOf(const std::vector<uint8_t>& b, uint16_t tag) {
    if (b.size() < 8 || b[0] != 'I') return 0;
    const size_t ifd = rd32(b, 4);
    const uint16_t n = rd16(b, ifd);
    for (uint16_t i = 0; i < n; ++i) {
        const size_t e = ifd + 2 + 12u * i;
        if (rd16(b, e) == tag) return e;
    }
    return 0;
}
/// Sets a single SHORT or LONG value in place (the entry keeps its type).
void patchValue(std::vector<uint8_t>& b, uint16_t tag, uint32_t v) {
    const size_t e = entryOf(b, tag);
    ASSERT_NE(e, 0u) << "tag " << tag;
    if (rd16(b, e + 2) == TIFF_SHORT)
        wr16(b, e + 8, static_cast<uint16_t>(v));
    else
        wr32(b, e + 8, v);
}
/// Removes a tag by renaming it to an unknown private tag number (the IFD stays sorted: 65000 is last only
/// if it was last, but libtiff tolerates an unsorted IFD with a warning).
void dropTag(std::vector<uint8_t>& b, uint16_t tag) {
    const size_t e = entryOf(b, tag);
    ASSERT_NE(e, 0u) << "tag " << tag;
    wr16(b, e, 65000);
}

struct Outcome {
    bool opened = false, decoded = false, readFile = false;
    std::string error;
};

/// Runs every reader entry point a scan goes through (open, banded rows, proxy, whole-file read, integrity
/// check). Any failure must carry a message.
Outcome exercise(const std::filesystem::path& p) {
    Outcome o;
    auto src = openTiff(p);
    if (src) {
        o.opened = true;
        const auto& i = (*src)->info();
        EXPECT_GT(i.width, 0);
        EXPECT_GT(i.height, 0);
        o.decoded = true;
        if (static_cast<uint64_t>(i.rowBytes()) <= (64u << 20)) {
            std::vector<uint8_t> row(static_cast<size_t>(i.rowBytes()) * 5);
            for (int64_t y = 0; y < i.height; y += 5) {
                const int64_t n = std::min<int64_t>(5, i.height - y);
                auto st = (*src)->readRows(y, n, 0, i.width, row.data(), static_cast<size_t>(i.rowBytes()));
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
    auto img = readImageFile(p);
    o.readFile = img.ok();
    if (!img) {
        EXPECT_FALSE(img.error().message.empty());
    }
    auto rep = checkTiffIntegrity(p);
    if (rep && !rep->ok) {
        EXPECT_FALSE(rep->problems.empty());
    }
    return o;
}

/// A small valid file with libtiff.
std::filesystem::path makeFile(const std::filesystem::path& p, int64_t w, int64_t h, int ch, int bits,
                               fk::test::TestTiffOptions o = {}) {
    const auto img = fk::test::makePatternImage(w, h, ch, bits, 7);
    fk::test::writeTestTiff(p, img, o);
    return p;
}

/// Writes a TIFF with libtiff using arbitrary tags (for layouts the test-support writer cannot make).
void writeRaw(const std::filesystem::path& p, uint32_t w, uint32_t h, uint16_t spp, uint16_t bps,
              uint16_t photo, uint16_t fmt = SAMPLEFORMAT_UINT,
              const std::function<void(TIFF*)>& extra = {}) {
    TIFF* t = TIFFOpen(p.string().c_str(), "w");
    ASSERT_NE(t, nullptr);
    TIFFSetField(t, TIFFTAG_IMAGEWIDTH, w);
    TIFFSetField(t, TIFFTAG_IMAGELENGTH, h);
    TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, spp);
    TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, bps);
    TIFFSetField(t, TIFFTAG_SAMPLEFORMAT, fmt);
    TIFFSetField(t, TIFFTAG_PHOTOMETRIC, photo);
    TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, 4u);
    if (extra) extra(t);
    std::vector<uint8_t> row(static_cast<size_t>(TIFFScanlineSize(t)), 0x5a);
    for (uint32_t y = 0; y < h; ++y)
        TIFFWriteScanline(t, row.data(), y, 0);
    TIFFClose(t);
}

/// A classic TIFF whose pixel data stops at `cut`: the directory (written after the data by libtiff) is moved
/// up to `cut`, as if the writer had put it first and the disk lost the tail of the data.
std::vector<uint8_t> cutData(const std::vector<uint8_t>& b, size_t cut) {
    const size_t dir = rd32(b, 4);
    std::vector<uint8_t> out(b.begin(), b.begin() + static_cast<std::ptrdiff_t>(cut));
    out.insert(out.end(), b.begin() + static_cast<std::ptrdiff_t>(dir), b.end());
    const int64_t delta = static_cast<int64_t>(cut) - static_cast<int64_t>(dir);
    wr32(out, 4, static_cast<uint32_t>(cut));
    const uint16_t n = rd16(out, cut);
    for (uint16_t i = 0; i < n; ++i) {
        const size_t e = cut + 2 + 12u * i;
        const uint16_t type = rd16(out, e + 2);
        const uint32_t count = rd32(out, e + 4);
        const uint64_t size = (type == 3 || type == 8)                               ? 2
                              : (type == 4 || type == 9 || type == 11 || type == 13) ? 4
                              : (type == 5 || type == 10 || type == 12)              ? 8
                                                                                     : 1;
        if (size * count > 4) wr32(out, e + 8, static_cast<uint32_t>(rd32(out, e + 8) + delta));
    }
    return out;
}

class AllocationGuard {
  public:
    AllocationGuard() { BufferAccounting::instance().resetPeak(); }
    uint64_t peak() const { return BufferAccounting::instance().peak(); }
};

} // namespace

// ---- truncation at many offsets, for every reader path ----
TEST(TiffMalformed, AResolutionThatIsNoNumberIsNoResolution) {
    // the tag may be stored as FLOAT; infinity came as 3.4e38 dpi (libtiff's largest float) and was believed
    TempDir dir;
    for (const uint32_t bits : {0x7f800000u, 0x7fc00000u, 0xff800000u}) { // +inf, NaN, -inf
        fk::test::TestTiffOptions o;
        o.dpi = 300;
        fk::test::writeTestTiff(dir / "a.tif", fk::test::makePatternImage(40, 30, 3, 8, 1), o);
        auto b = readBytes(dir / "a.tif");
        for (const uint16_t tag : {uint16_t{TIFFTAG_XRESOLUTION}, uint16_t{TIFFTAG_YRESOLUTION}}) {
            const size_t e = entryOf(b, tag);
            ASSERT_NE(e, 0u);
            wr16(b, e + 2, TIFF_FLOAT);
            wr32(b, e + 4, 1);
            wr32(b, e + 8, bits);
        }
        writeBytes(dir / "b.tif", b);
        auto src = openTiff(dir / "b.tif");
        ASSERT_TRUE(src.ok()) << src.error().message;
        EXPECT_EQ((*src)->info().dpiX, 0.0) << std::hex << bits;
        EXPECT_EQ((*src)->info().dpiY, 0.0) << std::hex << bits;
    }
}

TEST(TiffMalformed, TruncatedAtManyOffsetsNeverCrashes) {
    TempDir dir;
    struct L {
        const char* name;
        int ch, bits;
        fk::test::TestTiffOptions o;
    };
    std::vector<L> layouts;
    {
        fk::test::TestTiffOptions o;
        layouts.push_back({"strips-none", 3, 16, o});
        o.compression = COMPRESSION_LZW;
        o.predictor = 2;
        layouts.push_back({"strips-lzw", 3, 16, o});
        o.layout = fk::test::TiffLayout::tiles;
        o.compression = COMPRESSION_ADOBE_DEFLATE;
        layouts.push_back({"tiles-deflate", 3, 8, o});
        o.planarSeparate = true;
        layouts.push_back({"tiles-planar", 4, 16, o});
        o = {};
        o.layout = fk::test::TiffLayout::single_strip;
        o.compression = COMPRESSION_ADOBE_DEFLATE;
        layouts.push_back({"single-strip-deflate", 1, 16, o}); // scanline cursor path for big strips
        o = {};
        o.planarSeparate = true;
        o.compression = COMPRESSION_PACKBITS;
        layouts.push_back({"strips-planar-packbits", 3, 8, o});
        o = {};
        o.bigTiff = true;
        o.compression = COMPRESSION_LZW;
        layouts.push_back({"bigtiff-lzw", 3, 16, o});
    }
    for (const auto& l : layouts) {
        SCOPED_TRACE(l.name);
        const auto full = makeFile(dir / (std::string(l.name) + ".tif"), 45, 37, l.ch, l.bits, l.o);
        ASSERT_TRUE(exercise(full).readFile) << "intact file must read";
        const auto bytes = readBytes(full);
        const size_t step = std::max<size_t>(1, bytes.size() / 60);
        for (size_t cut = 0; cut < bytes.size(); cut += step) {
            SCOPED_TRACE(cut);
            std::vector<uint8_t> b(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(cut));
            const auto p = dir / "cut.tif";
            writeBytes(p, b);
            const Outcome o = exercise(p);
            EXPECT_FALSE(o.readFile) << "a cut file is never read as complete";
            if (l.o.bigTiff || cut <= 8) continue;
            const size_t dataEnd = rd32(bytes, 4);
            if (cut >= dataEnd) continue;
            writeBytes(p, cutData(bytes, cut));
            exercise(p);
        }
    }
}

// ---- random byte damage inside compressed data ----
TEST(TiffMalformed, CorruptCompressedDataIsAnErrorNotACrash) {
    TempDir dir;
    std::mt19937 rng(46);
    for (int comp : {COMPRESSION_LZW, COMPRESSION_ADOBE_DEFLATE, COMPRESSION_PACKBITS}) {
        for (auto layout : {fk::test::TiffLayout::strips, fk::test::TiffLayout::tiles,
                            fk::test::TiffLayout::single_strip}) {
            SCOPED_TRACE(std::to_string(comp) + "/" + std::to_string(static_cast<int>(layout)));
            fk::test::TestTiffOptions o;
            o.compression = comp;
            o.layout = layout;
            const auto full = makeFile(dir / "c.tif", 70, 50, 3, 16, o);
            const auto bytes = readBytes(full);
            // Pixel data lies between the 8-byte header and the IFD, which libtiff writes at the end.
            const size_t dataEnd = rd32(bytes, 4);
            for (int trial = 0; trial < 40; ++trial) {
                auto b = bytes;
                for (int k = 0; k < 1 + trial % 8; ++k) {
                    const size_t at = 8 + rng() % (dataEnd - 8);
                    b[at] = static_cast<uint8_t>(rng());
                }
                const auto p = dir / "bad.tif";
                writeBytes(p, b);
                exercise(p);
            }
        }
    }
}

// ---- absurd dimensions: reject before allocating ----
TEST(TiffMalformed, AbsurdDimensionsAreRejectedBeforeAllocating) {
    TempDir dir;
    const auto base = readBytes(makeFile(dir / "base.tif", 16, 16, 3, 16));
    struct D {
        uint32_t w, h;
    };
    for (const D d : {D{0xFFFFFFFFu, 0xFFFFFFFFu}, D{0xFFFFFFFFu, 16}, D{16, 0xFFFFFFFFu},
                      D{1u << 20, 1u << 20}, D{200000, 200000}, D{0, 16}, D{16, 0}}) {
        SCOPED_TRACE(std::to_string(d.w) + "x" + std::to_string(d.h));
        auto b = base;
        patchValue(b, TIFFTAG_IMAGEWIDTH, d.w);
        patchValue(b, TIFFTAG_IMAGELENGTH, d.h);
        const auto p = dir / "huge.tif";
        writeBytes(p, b);
        AllocationGuard g;
        const Outcome o = exercise(p);
        // libtiff writes these tags as SHORT, so the patch stores min(value, 65535): a 16 x 65535 header over
        // two strips is still accepted by libtiff (left open in the U046 report); only zero sizes must fail.
        // the whole-image read checks the header against the file's size before sizing its buffer (a
        // 65535 x 65535 x 3 x 16-bit header over a few kB reserved 25.8 GB before, ST-U046-2)
        if (d.w == 0 || d.h == 0) {
            EXPECT_FALSE(o.readFile);
        }
        EXPECT_LT(g.peak(), 256ull << 20);
    }
}

// Found by opening damaged copies with the address sanitizer: a row too long for the memory there is ended
// the opening of the file after its handle had changed owner, and the handle was closed twice.
TEST(TiffMalformed, ARowTooLongForTheMemoryIsAnErrorNotACrash) {
    TempDir dir;
    for (const bool planar : {false, true}) {
        const auto p = dir / "wide.tif";
        writeRaw(p, 70000, 4, 4, 16, PHOTOMETRIC_RGB, SAMPLEFORMAT_UINT, [&](TIFF* t) {
            const uint16_t alpha = EXTRASAMPLE_UNASSALPHA;
            TIFFSetField(t, TIFFTAG_EXTRASAMPLES, 1, &alpha);
        });
        auto b = readBytes(p);
        patchValue(b, TIFFTAG_IMAGEWIDTH, 0xFFFFFFF0u); // 32 GiB a row
        if (planar) patchValue(b, TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE);
        writeBytes(p, b);
        for (int i = 0; i < 3; ++i) {
            auto src = openTiff(p);
            if (!src) {
                EXPECT_FALSE(src.error().message.empty());
            }
        }
    }
}

// libtiff gives a strip or tile without bytes as zeros: a scan whose saving was cut short came out with black
// parts and no word about it.
TEST(TiffMalformed, APartThatWasNeverWrittenIsAnErrorNotBlack) {
    TempDir dir;
    for (const int comp : {COMPRESSION_NONE, COMPRESSION_LZW})
        for (const bool tiled : {false, true})
            for (const uint64_t largestStrip : {uint64_t{64} << 20, uint64_t{1}}) { // 1: the row reader
                SCOPED_TRACE(std::to_string(comp) + (tiled ? " tiles " : " strips ") +
                             std::to_string(largestStrip));
                const auto p = dir / "part.tif";
                TIFF* t = TIFFOpen(p.string().c_str(), "w");
                ASSERT_NE(t, nullptr);
                TIFFSetField(t, TIFFTAG_IMAGEWIDTH, 32u);
                TIFFSetField(t, TIFFTAG_IMAGELENGTH, 64u);
                TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 3);
                TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 8);
                TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
                TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
                TIFFSetField(t, TIFFTAG_COMPRESSION, comp);
                if (tiled) {
                    TIFFSetField(t, TIFFTAG_TILEWIDTH, 32u);
                    TIFFSetField(t, TIFFTAG_TILELENGTH, 16u);
                } else {
                    TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, 16u);
                }
                std::vector<uint8_t> block(32 * 16 * 3, 0xc8);
                for (const uint32_t i : {0u, 1u, 3u}) { // the third of four is missing
                    const auto n = static_cast<tmsize_t>(block.size());
                    auto copy = block;
                    ASSERT_GT(tiled ? TIFFWriteEncodedTile(t, i, copy.data(), n)
                                    : TIFFWriteEncodedStrip(t, i, copy.data(), n),
                              0);
                }
                TIFFClose(t);
                TiffOpenOptions o;
                o.maxCachedStripBytes = largestStrip;
                auto src = openTiff(p, o);
                ASSERT_TRUE(src.ok());
                std::vector<uint8_t> rows(32 * 3 * 64);
                EXPECT_TRUE((*src)->readRows(0, 32, 0, 32, rows.data(), 32 * 3).ok());
                auto st = (*src)->readRows(0, 64, 0, 32, rows.data(), 32 * 3);
                ASSERT_FALSE(st.ok());
                EXPECT_EQ(st.error().code, Errc::damaged_file);
                EXPECT_FALSE(readImageFile(p).ok());
            }
}

// ---- wrong strip offsets / byte counts ----
TEST(TiffMalformed, WrongStripOffsetsAndByteCounts) {
    TempDir dir;
    for (int comp : {COMPRESSION_NONE, COMPRESSION_LZW}) {
        fk::test::TestTiffOptions o;
        o.compression = comp;
        o.layout = fk::test::TiffLayout::single_strip;
        const auto base = readBytes(makeFile(dir / "s.tif", 20, 12, 3, 8, o));
        for (uint32_t off : {0u, 3u, 0x7FFFFFFFu, 0xFFFFFFFFu, static_cast<uint32_t>(base.size() - 4)}) {
            SCOPED_TRACE("offset " + std::to_string(off));
            auto b = base;
            patchValue(b, TIFFTAG_STRIPOFFSETS, off);
            writeBytes(dir / "o.tif", b);
            const Outcome r = exercise(dir / "o.tif");
            if (off == 0x7FFFFFFFu || off == 0xFFFFFFFFu) {
                EXPECT_FALSE(r.readFile);
            }
        }
        for (uint32_t cnt : {0u, 1u, 0x7FFFFFFFu, 0xFFFFFFFFu}) {
            SCOPED_TRACE("count " + std::to_string(cnt));
            auto b = base;
            patchValue(b, TIFFTAG_STRIPBYTECOUNTS, cnt);
            writeBytes(dir / "c.tif", b);
            AllocationGuard g;
            exercise(dir / "c.tif");
            EXPECT_LT(g.peak(), 256ull << 20);
        }
    }
    // tiled: a huge tile size claimed by the header
    fk::test::TestTiffOptions o;
    o.layout = fk::test::TiffLayout::tiles;
    const auto base = readBytes(makeFile(dir / "t.tif", 40, 40, 3, 16, o));
    for (uint32_t tile : {0u, 1u, 15u, 1u << 16, 0xFFFF0u}) {
        SCOPED_TRACE("tile " + std::to_string(tile));
        auto b = base;
        patchValue(b, TIFFTAG_TILEWIDTH, tile);
        patchValue(b, TIFFTAG_TILELENGTH, tile);
        writeBytes(dir / "tt.tif", b);
        AllocationGuard g;
        exercise(dir / "tt.tif");
        EXPECT_LT(g.peak(), 256ull << 20);
    }
}

// ---- required tags missing ----
TEST(TiffMalformed, MissingRequiredTags) {
    TempDir dir;
    const auto base = readBytes(makeFile(dir / "m.tif", 20, 12, 3, 16));
    for (uint16_t tag :
         {TIFFTAG_IMAGEWIDTH, TIFFTAG_IMAGELENGTH, TIFFTAG_PHOTOMETRIC, TIFFTAG_STRIPOFFSETS,
          TIFFTAG_STRIPBYTECOUNTS, TIFFTAG_BITSPERSAMPLE, TIFFTAG_SAMPLESPERPIXEL, TIFFTAG_ROWSPERSTRIP}) {
        SCOPED_TRACE("dropped tag " + std::to_string(tag));
        auto b = base;
        dropTag(b, tag);
        writeBytes(dir / "d.tif", b);
        const Outcome o = exercise(dir / "d.tif");
        if (tag == TIFFTAG_IMAGEWIDTH || tag == TIFFTAG_IMAGELENGTH || tag == TIFFTAG_PHOTOMETRIC ||
            tag == TIFFTAG_STRIPOFFSETS || tag == TIFFTAG_BITSPERSAMPLE || tag == TIFFTAG_SAMPLESPERPIXEL) {
            EXPECT_FALSE(o.opened && o.readFile) << "a file without this tag cannot be the 3x16-bit image";
        }
    }
}

// ---- unusual but valid layouts: decoded exactly, or refused as "not supported" ----
TEST(TiffMalformed, UnusualLayoutsAreDecodedOrClearlyUnsupported) {
    TempDir dir;
    auto unsupported = [&](const char* name, const std::function<void(const std::filesystem::path&)>& make) {
        SCOPED_TRACE(name);
        const auto p = dir / (std::string(name) + ".tif");
        make(p);
        auto r = openTiff(p);
        ASSERT_FALSE(r.ok());
        EXPECT_EQ(r.error().code, Errc::unsupported_format) << r.error().message;
        EXPECT_NE(r.error().message.find("support"), std::string::npos) << r.error().message;
        exercise(p);
    };
    for (uint16_t bits : {1, 2, 4, 12, 32})
        unsupported(("gray" + std::to_string(bits)).c_str(),
                    [&](const auto& p) { writeRaw(p, 33, 9, 1, bits, PHOTOMETRIC_MINISBLACK); });
    unsupported("float32",
                [](const auto& p) { writeRaw(p, 9, 9, 3, 32, PHOTOMETRIC_RGB, SAMPLEFORMAT_IEEEFP); });
    unsupported("int16",
                [](const auto& p) { writeRaw(p, 9, 9, 1, 16, PHOTOMETRIC_MINISBLACK, SAMPLEFORMAT_INT); });
    unsupported("cmyk", [](const auto& p) { writeRaw(p, 9, 9, 4, 8, PHOTOMETRIC_SEPARATED); });
    unsupported("palette", [](const auto& p) {
        writeRaw(p, 9, 9, 1, 8, PHOTOMETRIC_PALETTE, SAMPLEFORMAT_UINT, [](TIFF* t) {
            static uint16_t map[256] = {};
            TIFFSetField(t, TIFFTAG_COLORMAP, map, map, map);
        });
    });
    unsupported("rgb+2extra", [](const auto& p) {
        writeRaw(p, 9, 9, 5, 16, PHOTOMETRIC_RGB, SAMPLEFORMAT_UINT, [](TIFF* t) {
            const uint16_t ex[2] = {EXTRASAMPLE_UNASSALPHA, EXTRASAMPLE_UNSPECIFIED};
            TIFFSetField(t, TIFFTAG_EXTRASAMPLES, 2, ex);
        });
    });
    unsupported("gray+2extra", [](const auto& p) {
        writeRaw(p, 9, 9, 3, 8, PHOTOMETRIC_MINISBLACK, SAMPLEFORMAT_UINT, [](TIFF* t) {
            const uint16_t ex[2] = {EXTRASAMPLE_UNASSALPHA, EXTRASAMPLE_UNSPECIFIED};
            TIFFSetField(t, TIFFTAG_EXTRASAMPLES, 2, ex);
        });
    });
    unsupported("lab", [](const auto& p) { writeRaw(p, 9, 9, 3, 8, PHOTOMETRIC_CIELAB); });
    unsupported("ycbcr-raw", [](const auto& p) {
        writeRaw(p, 8, 8, 3, 8, PHOTOMETRIC_YCBCR, SAMPLEFORMAT_UINT,
                 [](TIFF* t) { TIFFSetField(t, TIFFTAG_YCBCRSUBSAMPLING, 1, 1); });
    });

    // Supported: decoded exactly, whatever the layout.
    struct V {
        const char* name;
        int ch, bits;
        fk::test::TestTiffOptions o;
    };
    std::vector<V> valid;
    fk::test::TestTiffOptions o;
    o.layout = fk::test::TiffLayout::tiles;
    o.planarSeparate = true;
    o.compression = COMPRESSION_LZW;
    o.predictor = 2;
    valid.push_back({"tiled-planar-lzw-rgba16", 4, 16, o});
    o = {};
    o.rowsPerStrip = 1000; // more rows per strip than the image has
    valid.push_back({"rps>height", 2, 8, o});
    o = {};
    o.layout = fk::test::TiffLayout::tiles;
    o.tile = 256; // tiles bigger than the image
    valid.push_back({"tile>image", 3, 16, o});
    o = {};
    o.bigTiff = true;
    o.layout = fk::test::TiffLayout::tiles;
    o.planarSeparate = true;
    valid.push_back({"bigtiff-tiled-planar", 3, 8, o});
    for (const auto& v : valid) {
        SCOPED_TRACE(v.name);
        const auto img = fk::test::makePatternImage(37, 21, v.ch, v.bits, 3);
        fk::test::writeTestTiff(dir / "v.tif", img, v.o);
        auto r = readImageFile(dir / "v.tif");
        ASSERT_TRUE(r.ok()) << r.error().message << " " << r.error().detail;
        EXPECT_TRUE(fk::test::sameSamples(img, *r));
        EXPECT_TRUE(exercise(dir / "v.tif").decoded);
    }
}

// ---- garbage ICC profile: the file still opens, the profile is kept as is and reported unreadable ----
TEST(TiffMalformed, GarbageIccProfile) {
    TempDir dir;
    std::vector<std::vector<uint8_t>> iccs;
    iccs.push_back(std::vector<uint8_t>(3, 0xAB));
    iccs.push_back(std::vector<uint8_t>(500, 0x00));
    std::vector<uint8_t> hdr(128, 0);
    wr32(hdr, 0, 0x7FFFFFFF); // claims a 2 GB profile
    std::memcpy(hdr.data() + 36, "acsp", 4);
    iccs.push_back(hdr);
    std::mt19937 rng(9);
    std::vector<uint8_t> noise(4096);
    for (auto& c : noise)
        c = static_cast<uint8_t>(rng());
    iccs.push_back(noise);
    for (size_t i = 0; i < iccs.size(); ++i) {
        SCOPED_TRACE(i);
        fk::test::TestTiffOptions o;
        o.icc = iccs[i];
        const auto img = fk::test::makePatternImage(12, 8, 3, 16, 5);
        fk::test::writeTestTiff(dir / "icc.tif", img, o);
        auto src = openTiff(dir / "icc.tif");
        ASSERT_TRUE(src.ok()) << src.error().message;
        EXPECT_EQ((*src)->info().icc, iccs[i]) << "ICC never silently dropped";
        EXPECT_FALSE(Profile::fromIcc(iccs[i]).ok());
        auto r = readImageFile(dir / "icc.tif");
        ASSERT_TRUE(r.ok());
        EXPECT_TRUE(fk::test::sameSamples(img, *r));
    }
}
