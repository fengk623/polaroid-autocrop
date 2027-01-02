// PNG/JPEG readers and writers, whole-file decoding, sink factory (RFC-0003).
#include "decoded_share.hpp"
#include "file_safety.hpp"
#include "fk/color.hpp"
#include "fk/image_io.hpp"
#include "fk/metadata.hpp"
#include "fk/util.hpp"
#include "fk/version.hpp"
#include "sink_base.hpp"

// libpng/libjpeg report errors with longjmp; no object with a non-trivial destructor is created between
// setjmp and the library calls in this file (C4611), and the padded error struct is intended (C4324).
#if defined(_MSC_VER)
#pragma warning(disable : 4611 4324)
#endif

#include "platform_decode.hpp"
#include "tiff_util.hpp"

#include <jpeglib.h>
// after jpeglib.h: the JWRN_* message codes
#include <jerror.h>
#include <png.h>
#include <webp/decode.h>
#include <webp/demux.h>
#include <zlib.h>

#include <algorithm>
#include <bit>
#include <csetjmp>
#include <cstring>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace fk {

std::unique_ptr<ImageSink> makeTiffSink(const std::filesystem::path& p, const WriteOptions& o, bool dng);

std::FILE* openFile(const std::filesystem::path& p, const char* mode) {
#if defined(_WIN32)
    std::wstring wm(mode, mode + std::strlen(mode));
    return _wfopen(detail::win32Path(p).c_str(), wm.c_str()); // `\\?\` when long (A-L-M4)
#else
    return std::fopen(p.c_str(), mode);
#endif
}

uint64_t freeDiskBytes(const std::filesystem::path& dir) {
    std::error_code ec;
    const auto si = std::filesystem::space(dir, ec);
    if (ec) return 0;
    return si.available;
}

uint64_t estimateOutputBytes(SizeI size, int channels, int bits, const WriteOptions& opt) {
    const uint64_t raw = static_cast<uint64_t>(size.w) * size.h * channels * (bits / 8);
    uint64_t est = raw;
    if (opt.format == FileFormat::jpeg) est = raw / 2; // q100 4:4:4 upper estimate
    // LZW/Deflate can expand noisy data slightly; keep the uncompressed bound plus 2 %.
    if (opt.format != FileFormat::jpeg && opt.compression != Compression::none) est = raw + raw / 50;
    return est + opt.icc.size() + opt.xmp.size() + (64u << 10);
}

// ================================ PNG ======================================================
namespace {
struct PngErr {
    jmp_buf jb;
    char msg[256] = {0};
};
void pngError(png_structp p, png_const_charp m) {
    auto* e = static_cast<PngErr*>(png_get_error_ptr(p));
    std::snprintf(e->msg, sizeof(e->msg), "%s", m);
    longjmp(e->jb, 1);
}
void pngWarn(png_structp, png_const_charp) {}

struct PngBytes {
    std::vector<uint8_t> data;
    size_t at = 0;
};
void pngToBytes(png_structp p, png_bytep from, size_t n) {
    auto& out = static_cast<PngBytes*>(png_get_io_ptr(p))->data;
    out.insert(out.end(), from, from + n);
}
void pngFromBytes(png_structp p, png_bytep to, size_t n) {
    auto* in = static_cast<PngBytes*>(png_get_io_ptr(p));
    if (n > in->data.size() - in->at) png_error(p, "end of data");
    std::memcpy(to, in->data.data() + in->at, n);
    in->at += n;
}
/// A file of one pixel with the profile, written into `file` by libpng.
void writeProfileProbe(const std::vector<uint8_t>& icc, int channels, PngBytes& file) {
    PngErr err;
    png_infop info = nullptr;
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, &err, pngError, pngWarn);
    if (!png) return;
    if (!setjmp(err.jb)) {
        info = png_create_info_struct(png);
        png_set_benign_errors(png, 1);
        png_set_write_fn(png, &file, pngToBytes, nullptr);
        png_set_IHDR(png, info, 1, 1, 8, channels <= 2 ? PNG_COLOR_TYPE_GRAY : PNG_COLOR_TYPE_RGB,
                     PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
        png_set_iCCP(png, info, "ICC Profile", 0, icc.data(), static_cast<png_uint_32>(icc.size()));
        png_write_info(png, info);
        const png_byte pixel[3] = {0, 0, 0};
        png_write_row(png, pixel);
        png_write_end(png, info);
    }
    png_destroy_write_struct(&png, &info);
}
/// Whether libpng reads exactly this profile back from `file`.
bool readsProfileBack(PngBytes& file, const std::vector<uint8_t>& icc) {
    PngErr err;
    png_infop info = nullptr;
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, &err, pngError, pngWarn);
    if (!png) return false;
    volatile bool same = false;
    if (!setjmp(err.jb)) {
        info = png_create_info_struct(png);
        png_set_benign_errors(png, 1);
        png_set_read_fn(png, &file, pngFromBytes);
        png_read_info(png, info);
        png_charp name = nullptr;
        int method = 0;
        png_bytep profile = nullptr;
        png_uint_32 n = 0;
        same = png_get_iCCP(png, info, &name, &method, &profile, &n) != 0 && n == icc.size() &&
               std::memcmp(profile, icc.data(), n) == 0;
    }
    png_destroy_read_struct(&png, &info, nullptr);
    return same;
}
} // namespace

bool pngKeepsProfile(const std::vector<uint8_t>& icc, int channels) {
    return !detail::profileForPng(icc, channels).empty();
}

namespace detail {
std::vector<uint8_t> profileForPng(std::vector<uint8_t> icc, int channels) {
    if (icc.size() < 132) return {};
    size_t size = 0;
    for (size_t i = 0; i < 4; ++i)
        size = size << 8 | icc[i];
    if (size < 132 || size > icc.size()) return {};
    icc.resize(size);
    if (icc[8] > 3 && size % 4 != 0) {
        size = (size + 3) / 4 * 4;
        icc.resize(size);
        for (size_t i = 0; i < 4; ++i)
            icc[i] = static_cast<uint8_t>(size >> (8 * (3 - i)));
    }
    if (!Profile::fromIcc(icc)) return {};
    // libpng has more rules (its tag table, a colour space that fits the pixels): ask it
    PngBytes probe;
    writeProfileProbe(icc, channels, probe);
    if (!readsProfileBack(probe, icc)) return {};
    return icc;
}

bool sixteenBitRowsHoldEightBitData(const uint8_t* rows, int64_t n, size_t stride, int64_t width,
                                    int channels) {
    std::vector<uint64_t> seen(65536 / 64);
    bool told = false;
    for (int c = 0; c < channels; ++c) {
        std::fill(seen.begin(), seen.end(), uint64_t{0});
        for (int64_t y = 0; y < n; ++y) {
            const uint8_t* p = rows + static_cast<size_t>(y) * stride + static_cast<size_t>(c) * 2;
            for (int64_t x = 0; x < width; ++x, p += static_cast<size_t>(channels) * 2) {
                uint16_t v;
                std::memcpy(&v, p, 2);
                seen[v >> 6] |= uint64_t{1} << (v & 63);
            }
        }
        int values = 0, wideSteps = 0, last = -1;
        for (int w = 0; w < 1024; ++w) {
            for (uint64_t bits = seen[static_cast<size_t>(w)]; bits != 0; bits &= bits - 1) {
                const int v = w * 64 + std::countr_zero(bits);
                if (++values > 256) return false;
                if (last >= 0 && v - last >= 128) ++wideSteps;
                last = v;
            }
        }
        if (values < 2) continue; // flat: an alpha channel, a clipped border
        if (wideSteps * 10 < (values - 1) * 9) return false;
        told = true;
    }
    return told;
}
} // namespace detail

namespace {

/// ST-U046-2, #123: a damaged header (e.g. 60000 x 60000 px over a few kB) must not size the buffer. No
/// compression these files use shrinks pixels by more than ~1400:1 (Deflate's limit is ~1032:1 for TIFF and
/// PNG, a Huffman-coded JPEG needs a bit per 8 x 8 block), so pixels beyond 4096 x the file's size (+ 64 MB)
/// cannot be in the file. `rowBytes` is a row as the file stores it (a 1-bit PNG row, not its 8-bit
/// expansion).
bool pixelsFitFile(const std::filesystem::path& path, uint64_t rowBytes, uint64_t height) {
    std::error_code ec;
    const uint64_t fileBytes = std::filesystem::file_size(path, ec);
    const long double need = static_cast<long double>(rowBytes) * static_cast<long double>(height);
    return ec || need <= static_cast<long double>(fileBytes) * 4096.0L + 64.0L * 1024 * 1024;
}

class PngSink final : public detail::SinkBase {
  public:
    using SinkBase::SinkBase;
    ~PngSink() override {
        if (!done_) abort();
    }

    Status begin(SizeI size, int channels, int bits) override {
        if (bits != 8 && bits != 16)
            return makeError(Errc::invalid_argument, "PNG output supports 8 or 16 bits");
        size_ = size;
        channels_ = channels;
        bits_ = bits;
        f_ = openFile(temp_, "wb");
        if (!f_) return makeError(Errc::io_write, "Cannot create output file", pathToUtf8(temp_));
        png_ = png_create_write_struct(PNG_LIBPNG_VER_STRING, &err_, pngError, pngWarn);
        info_ = png_ ? png_create_info_struct(png_) : nullptr;
        if (!png_ || !info_) return makeError(Errc::internal, "libpng initialization failed");
        if (setjmp(err_.jb)) return makeError(Errc::io_write, "Writing PNG failed", err_.msg);
        png_set_benign_errors(png_, 1);
        png_init_io(png_, f_);
        png_set_compression_level(png_, opt_.pngCompressionLevel);
        // U073: scans and photographs after PNG's row filters hold short runs and no long repeats. zlib's
        // default search for repeats ran at 5 MB/s on real 8-bit prints (12 s for a 61 MB print); its
        // run-length strategy writes them at 60 MB/s and 0-9 % smaller (PERFORMANCE-BUDGET.md §3.9).
        png_set_compression_strategy(png_, Z_RLE);
        const int ct = channels == 1   ? PNG_COLOR_TYPE_GRAY
                       : channels == 2 ? PNG_COLOR_TYPE_GRAY_ALPHA
                       : channels == 3 ? PNG_COLOR_TYPE_RGB
                                       : PNG_COLOR_TYPE_RGB_ALPHA;
        png_set_IHDR(png_, info_, static_cast<png_uint_32>(size.w), static_cast<png_uint_32>(size.h), bits,
                     ct, PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
        icc_ = detail::profileForPng(opt_.icc, channels);
        if (!icc_.empty())
            png_set_iCCP(png_, info_, "ICC Profile", 0, icc_.data(), static_cast<png_uint_32>(icc_.size()));
        if (opt_.dpiX > 0 && opt_.dpiY > 0)
            png_set_pHYs(png_, info_, static_cast<png_uint_32>(opt_.dpiX / 0.0254 + 0.5),
                         static_cast<png_uint_32>(opt_.dpiY / 0.0254 + 0.5), PNG_RESOLUTION_METER);
        std::vector<png_text> texts;
        sw_ = productNameAndVersion();
        png_text sw{};
        sw.compression = PNG_TEXT_COMPRESSION_NONE;
        sw.key = const_cast<char*>("Software");
        sw.text = const_cast<char*>(sw_.c_str());
        texts.push_back(sw);
        if (!opt_.xmp.empty()) {
            png_text x{};
            x.compression = PNG_ITXT_COMPRESSION_NONE;
            x.key = const_cast<char*>("XML:com.adobe.xmp");
            x.text = const_cast<char*>(opt_.xmp.c_str());
            x.itxt_length = opt_.xmp.size();
            x.lang = const_cast<char*>("");
            x.lang_key = const_cast<char*>("");
            texts.push_back(x);
        }
        png_set_text(png_, info_, texts.data(), static_cast<int>(texts.size()));
        png_write_info(png_, info_);
        if (bits == 16 && std::endian::native == std::endian::little) png_set_swap(png_);
        begun_ = true;
        return {};
    }

    Status writeRows(const uint8_t* rows, int64_t n, size_t stride) override {
        FK_TRY(checkRows(n));
        // U077: 16-bit files that hold 8-bit data (a scan saved as 16 bit by other software) repeat byte
        // pairs that the run-length strategy cannot use: they came out 22-38 % larger than with zlib's
        // search for repeats. Its fastest level writes them about as fast as run-length and 10-13 %
        // smaller (PERFORMANCE-BUDGET.md §3.13). Told from the first rows written, before any is
        // compressed; real 16-bit data stays on run-length, which is as small as the full search there and
        // twice as fast as level 1.
        const bool eightBitData = rowsWritten_ == 0 && n > 0 && bits_ == 16 &&
                                  detail::sixteenBitRowsHoldEightBitData(rows, n, stride, size_.w, channels_);
        if (setjmp(err_.jb)) return makeError(Errc::io_write, "Writing PNG failed", err_.msg);
        if (eightBitData) {
            png_set_compression_strategy(png_, Z_DEFAULT_STRATEGY);
            png_set_compression_level(png_, 1);
        }
        for (int64_t i = 0; i < n; ++i)
            png_write_row(png_, const_cast<png_bytep>(rows + static_cast<size_t>(i) * stride));
        rowsWritten_ += n;
        return {};
    }

    Status finish() override {
        if (rowsWritten_ != size_.h) return makeError(Errc::internal, "finish before all rows were written");
        if (setjmp(err_.jb)) return makeError(Errc::io_write, "Writing PNG failed", err_.msg);
        png_write_end(png_, info_);
        png_destroy_write_struct(&png_, &info_);
        const bool ok = std::fflush(f_) == 0;
        std::fclose(f_);
        f_ = nullptr;
        if (!ok) {
            removeTemp();
            return makeError(Errc::io_write, "Writing PNG failed (disk full?)");
        }
        return commit();
    }

    void abort() override {
        if (png_) png_destroy_write_struct(&png_, &info_);
        if (f_) std::fclose(f_);
        f_ = nullptr;
        removeTemp();
        done_ = true;
    }

  private:
    std::FILE* f_ = nullptr;
    png_structp png_ = nullptr;
    png_infop info_ = nullptr;
    PngErr err_;
    std::string sw_;
    std::vector<uint8_t> icc_; ///< as libpng takes it (profileForPng)
};

// ================================ JPEG =====================================================
struct JpegErr {
    jpeg_error_mgr mgr;
    jmp_buf jb;
    char msg[JMSG_LENGTH_MAX] = {0};
    /// #100: the first warning that means picture data is missing or damaged (libjpeg fills the rest grey)
    char damage[JMSG_LENGTH_MAX] = {0};
};
void jpegErrorExit(j_common_ptr c) {
    auto* e = reinterpret_cast<JpegErr*>(c->err);
    (*c->err->format_message)(c, e->msg);
    longjmp(e->jb, 1);
}
void jpegOutputMessage(j_common_ptr) {}
/// #100: libjpeg reports a cut-off or damaged file as a warning and decodes the rest as grey. Those warnings
/// are kept; harmless ones (extra bytes between markers, odd JFIF versions, odd SOS parameters that some
/// phone cameras write and libjpeg decodes in full, #103) are not.
void jpegEmitMessage(j_common_ptr c, int level) {
    auto* e = reinterpret_cast<JpegErr*>(c->err);
    if (level >= 0) return; // trace messages
    ++c->err->num_warnings;
    switch (c->err->msg_code) {
    case JWRN_JPEG_EOF:
    case JWRN_HIT_MARKER:
    case JWRN_HUFF_BAD_CODE:
    case JWRN_MUST_RESYNC:
        if (!e->damage[0]) (*c->err->format_message)(c, e->damage);
        // #123: the file is refused whatever follows, so decoding stops here. Carrying on fills the rest of
        // the picture with grey: with a damaged size in the header that was 10 GB and 17 s for a 3 kB file
        longjmp(e->jb, 1);
    default:
        break;
    }
}

/// #101: Orientation and resolution from a JPEG's EXIF block ("Exif\0\0" + a TIFF header and IFD0).
struct ExifBasics {
    int orientation = 1;
    double dpiX = 0, dpiY = 0;
};
ExifBasics parseExif(const uint8_t* p, size_t n) {
    ExifBasics r;
    if (n < 14 || std::memcmp(p, "Exif\0\0", 6) != 0) return r;
    const uint8_t* t = p + 6;
    const size_t tn = n - 6;
    const bool le = t[0] == 'I' && t[1] == 'I';
    if (!le && !(t[0] == 'M' && t[1] == 'M')) return r;
    auto u16 = [&](size_t o) -> uint32_t {
        return o + 2 > tn ? 0 : le ? (t[o] | t[o + 1] << 8) : (t[o] << 8 | t[o + 1]);
    };
    auto u32 = [&](size_t o) -> uint32_t {
        return o + 4 > tn ? 0 : le ? (u16(o) | u16(o + 2) << 16) : (u16(o) << 16 | u16(o + 2));
    };
    if (u16(2) != 42) return r;
    const size_t ifd = u32(4);
    const uint32_t count = u16(ifd);
    double xr = 0, yr = 0;
    uint32_t unit = 2;
    auto rational = [&](size_t e) {
        const size_t off = u32(e + 8);
        const uint32_t num = u32(off), den = u32(off + 4);
        return den ? static_cast<double>(num) / den : 0.0;
    };
    for (uint32_t i = 0; i < count && ifd + 2 + (i + 1) * 12 <= tn; ++i) {
        const size_t e = ifd + 2 + i * 12;
        const uint32_t tag = u16(e), type = u16(e + 2);
        if (tag == 0x0112 && type == 3)
            r.orientation = static_cast<int>(u16(e + 8));
        else if (tag == 0x011A && type == 5)
            xr = rational(e);
        else if (tag == 0x011B && type == 5)
            yr = rational(e);
        else if (tag == 0x0128 && type == 3)
            unit = u16(e + 8);
    }
    if (r.orientation < 1 || r.orientation > 8) r.orientation = 1;
    const double k = unit == 3 ? 2.54 : 1.0;
    if ((unit == 2 || unit == 3) && detail::saysAResolution(xr * k, yr * k)) {
        r.dpiX = xr * k;
        r.dpiY = yr * k;
    }
    return r;
}

/// #101: the stored pixels turned the way EXIF says they are shown (as every photo viewer does)
Result<ImageBuffer> applyOrientation(const ImageBuffer& in, int o) {
    const int64_t W = in.width(), H = in.height();
    const bool swap = o >= 5;
    auto b = ImageBuffer::create(swap ? H : W, swap ? W : H, in.channels(), in.bits());
    if (!b) return b.error();
    const size_t px = in.bytesPerPixel();
    for (int64_t dy = 0; dy < b->height(); ++dy) {
        uint8_t* out = b->row(dy);
        for (int64_t dx = 0; dx < b->width(); ++dx) {
            int64_t sx = dx, sy = dy;
            switch (o) {
            case 2:
                sx = W - 1 - dx;
                break;
            case 3:
                sx = W - 1 - dx;
                sy = H - 1 - dy;
                break;
            case 4:
                sy = H - 1 - dy;
                break;
            case 5:
                sx = dy;
                sy = dx;
                break;
            case 6:
                sx = dy;
                sy = H - 1 - dx;
                break;
            case 7:
                sx = W - 1 - dy;
                sy = H - 1 - dx;
                break;
            case 8:
                sx = W - 1 - dy;
                sy = dx;
                break;
            default:
                break;
            }
            std::memcpy(out + dx * px, in.row(sy) + sx * px, px);
        }
    }
    return b;
}

class JpegSink final : public detail::SinkBase {
  public:
    using SinkBase::SinkBase;
    ~JpegSink() override {
        if (!done_) abort();
    }

    Status begin(SizeI size, int channels, int bits) override {
        if (bits != 8) return makeError(Errc::invalid_argument, "JPEG output is 8-bit only");
        if (channels != 1 && channels != 3)
            return makeError(Errc::invalid_argument, "JPEG output needs gray or RGB");
        size_ = size;
        channels_ = channels;
        bits_ = bits;
        f_ = openFile(temp_, "wb");
        if (!f_) return makeError(Errc::io_write, "Cannot create output file", pathToUtf8(temp_));
        c_.err = jpeg_std_error(&err_.mgr);
        err_.mgr.error_exit = jpegErrorExit;
        err_.mgr.output_message = jpegOutputMessage;
        if (setjmp(err_.jb)) return makeError(Errc::io_write, "Writing JPEG failed", err_.msg);
        jpeg_create_compress(&c_);
        created_ = true;
        jpeg_stdio_dest(&c_, f_);
        c_.image_width = static_cast<JDIMENSION>(size.w);
        c_.image_height = static_cast<JDIMENSION>(size.h);
        c_.input_components = channels;
        c_.in_color_space = channels == 1 ? JCS_GRAYSCALE : JCS_RGB;
        jpeg_set_defaults(&c_);
        jpeg_set_quality(&c_, std::clamp(opt_.jpegQuality, 1, 100), TRUE);
        for (int i = 0; i < c_.num_components; ++i) {
            c_.comp_info[i].h_samp_factor = 1;
            c_.comp_info[i].v_samp_factor = 1;
        }
        c_.optimize_coding = TRUE;
        if (opt_.dpiX > 0 && opt_.dpiY > 0) {
            c_.write_JFIF_header = TRUE;
            c_.density_unit = 1;
            c_.X_density = static_cast<UINT16>(std::min(65535.0, opt_.dpiX + 0.5));
            c_.Y_density = static_cast<UINT16>(std::min(65535.0, opt_.dpiY + 0.5));
        }
        jpeg_start_compress(&c_, TRUE);
        if (!opt_.xmp.empty()) {
            std::string app1 = std::string("http://ns.adobe.com/xap/1.0/") + '\0' + opt_.xmp;
            if (app1.size() <= 65533)
                jpeg_write_marker(&c_, JPEG_APP0 + 1, reinterpret_cast<const JOCTET*>(app1.data()),
                                  static_cast<unsigned>(app1.size()));
        }
        if (!opt_.icc.empty())
            jpeg_write_icc_profile(&c_, opt_.icc.data(), static_cast<unsigned>(opt_.icc.size()));
        begun_ = true;
        return {};
    }

    Status writeRows(const uint8_t* rows, int64_t n, size_t stride) override {
        FK_TRY(checkRows(n));
        if (setjmp(err_.jb)) return makeError(Errc::io_write, "Writing JPEG failed", err_.msg);
        for (int64_t i = 0; i < n; ++i) {
            JSAMPROW r = const_cast<JSAMPROW>(rows + static_cast<size_t>(i) * stride);
            jpeg_write_scanlines(&c_, &r, 1);
        }
        rowsWritten_ += n;
        return {};
    }

    Status finish() override {
        if (rowsWritten_ != size_.h) return makeError(Errc::internal, "finish before all rows were written");
        if (setjmp(err_.jb)) return makeError(Errc::io_write, "Writing JPEG failed", err_.msg);
        jpeg_finish_compress(&c_);
        jpeg_destroy_compress(&c_);
        created_ = false;
        const bool ok = std::fflush(f_) == 0;
        std::fclose(f_);
        f_ = nullptr;
        if (!ok) {
            removeTemp();
            return makeError(Errc::io_write, "Writing JPEG failed (disk full?)");
        }
        return commit();
    }

    void abort() override {
        if (created_) jpeg_destroy_compress(&c_);
        created_ = false;
        if (f_) std::fclose(f_);
        f_ = nullptr;
        removeTemp();
        done_ = true;
    }

  private:
    std::FILE* f_ = nullptr;
    jpeg_compress_struct c_{};
    JpegErr err_{};
    bool created_ = false;
};

// ================================ readers ==================================================
Result<ImageBuffer> readPng(const std::filesystem::path& path, ImageInfo* infoOut, MetadataSet* metaOut) {
    std::FILE* f = openFile(path, "rb");
    if (!f) return makeError(Errc::io_open, "Cannot open file", pathToUtf8(path));
    PngErr err;
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, &err, pngError, pngWarn);
    png_infop info = png ? png_create_info_struct(png) : nullptr;
    ImageBuffer buf;
    ImageInfo ii;
    MetadataSet meta;
    std::vector<png_bytep> rows;
    if (!png || !info) {
        std::fclose(f);
        return makeError(Errc::internal, "libpng initialization failed");
    }
    if (setjmp(err.jb)) {
        png_destroy_read_struct(&png, &info, nullptr);
        std::fclose(f);
        return makeError(Errc::damaged_file, "PNG cannot be decoded", err.msg);
    }
    png_set_benign_errors(png, 1);
    png_init_io(png, f);
    png_read_info(png, info);
    png_uint_32 w = 0, h = 0;
    int depth = 0, ct = 0;
    png_get_IHDR(png, info, &w, &h, &depth, &ct, nullptr, nullptr, nullptr);
    const uint64_t storedRowBytes = png_get_rowbytes(png, info); // before the expansions below
    if (ct == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png);
    if (ct == PNG_COLOR_TYPE_GRAY && depth < 8) png_set_expand_gray_1_2_4_to_8(png);
    if (png_get_valid(png, info, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png);
    if (depth == 16 && std::endian::native == std::endian::little) png_set_swap(png);
    png_set_interlace_handling(png);
    png_read_update_info(png, info);
    const int channels = png_get_channels(png, info);
    const int bits = png_get_bit_depth(png, info) == 16 ? 16 : 8;
    if (!pixelsFitFile(path, storedRowBytes, h)) { // #123
        png_destroy_read_struct(&png, &info, nullptr);
        std::fclose(f);
        return makeError(Errc::damaged_file,
                         "The image size in the PNG header does not fit the file (the file is damaged)",
                         pathToUtf8(path));
    }
    auto b = ImageBuffer::create(w, h, channels, bits);
    if (!b) {
        png_destroy_read_struct(&png, &info, nullptr);
        std::fclose(f);
        return b.error();
    }
    buf = std::move(b.value());
    rows.resize(h);
    for (png_uint_32 y = 0; y < h; ++y)
        rows[y] = buf.row(y);
    png_read_image(png, rows.data());
    png_read_end(png, info);
    png_charp name = nullptr;
    int comp = 0;
    png_bytep prof = nullptr;
    png_uint_32 plen = 0;
    if (png_get_iCCP(png, info, &name, &comp, &prof, &plen) && prof && plen) ii.icc.assign(prof, prof + plen);
    png_uint_32 rx = 0, ry = 0;
    int unit = 0;
    if (png_get_pHYs(png, info, &rx, &ry, &unit) && unit == PNG_RESOLUTION_METER &&
        detail::saysAResolution(rx * 0.0254, ry * 0.0254)) {
        ii.dpiX = rx * 0.0254;
        ii.dpiY = ry * 0.0254;
    }
    png_textp texts = nullptr;
    int nt = 0;
    if (png_get_text(png, info, &texts, &nt) > 0) {
        for (int i = 0; i < nt; ++i)
            if (std::strcmp(texts[i].key, "XML:com.adobe.xmp") == 0)
                meta.sourceXmp.assign(texts[i].text,
                                      texts[i].itxt_length ? texts[i].itxt_length : texts[i].text_length);
    }
    png_destroy_read_struct(&png, &info, nullptr);
    std::fclose(f);
    ii.width = w;
    ii.height = h;
    ii.channels = channels;
    ii.bitsPerSample = bits;
    ii.hasAlpha = channels == 2 || channels == 4;
    ii.photometric = channels <= 2 ? Photometric::min_is_black : Photometric::rgb;
    ii.format = FileFormat::png;
    ii.compression = Compression::deflate;
    ii.iccDescription = iccDescription(ii.icc);
    std::error_code ec;
    ii.fileSize = std::filesystem::file_size(path, ec);
    if (infoOut) *infoOut = ii;
    if (metaOut) *metaOut = meta;
    return buf;
}

Result<ImageBuffer> readJpeg(const std::filesystem::path& path, ImageInfo* infoOut, MetadataSet* metaOut) {
    std::FILE* f = openFile(path, "rb");
    if (!f) return makeError(Errc::io_open, "Cannot open file", pathToUtf8(path));
    jpeg_decompress_struct d{};
    JpegErr err{};
    d.err = jpeg_std_error(&err.mgr);
    err.mgr.error_exit = jpegErrorExit;
    err.mgr.output_message = jpegOutputMessage;
    err.mgr.emit_message = jpegEmitMessage;
    ImageBuffer buf;
    ImageInfo ii;
    MetadataSet meta;
    if (setjmp(err.jb)) {
        jpeg_destroy_decompress(&d);
        std::fclose(f);
        if (err.damage[0]) // #100: a cut-off or damaged file is refused, never shown with a grey part
            return makeError(Errc::damaged_file, "The JPEG file is cut off or damaged", err.damage);
        return makeError(Errc::damaged_file, "JPEG cannot be decoded", err.msg);
    }
    jpeg_create_decompress(&d);
    jpeg_stdio_src(&d, f);
    jpeg_save_markers(&d, JPEG_APP0 + 1, 0xFFFF);
    jpeg_save_markers(&d, JPEG_APP0 + 2, 0xFFFF);
    jpeg_read_header(&d, TRUE);
    if (d.jpeg_color_space == JCS_CMYK || d.jpeg_color_space == JCS_YCCK) {
        jpeg_destroy_decompress(&d);
        std::fclose(f);
        return makeError(Errc::unsupported_format, "CMYK JPEG files are not supported");
    }
    d.out_color_space = d.num_components == 1 ? JCS_GRAYSCALE : JCS_RGB;
    JOCTET* icc = nullptr;
    unsigned iccLen = 0;
    if (jpeg_read_icc_profile(&d, &icc, &iccLen) && icc) {
        ii.icc.assign(icc, icc + iccLen);
        std::free(icc);
    }
    ExifBasics exif;
    for (jpeg_saved_marker_ptr m = d.marker_list; m; m = m->next) {
        if (m->marker == JPEG_APP0 + 1 && exif.orientation == 1 && exif.dpiX == 0)
            exif = parseExif(m->data, m->data_length);
        static const char kXmp[] = "http://ns.adobe.com/xap/1.0/";
        if (m->marker == JPEG_APP0 + 1 && m->data_length > sizeof(kXmp) &&
            std::memcmp(m->data, kXmp, sizeof(kXmp)) == 0)
            meta.sourceXmp.assign(reinterpret_cast<const char*>(m->data) + sizeof(kXmp),
                                  m->data_length - sizeof(kXmp));
    }
    const bool density = d.saw_JFIF_marker && detail::saysAResolution(d.X_density, d.Y_density);
    if (density && d.density_unit == 1) {
        ii.dpiX = d.X_density;
        ii.dpiY = d.Y_density;
    } else if (density && d.density_unit == 2) {
        ii.dpiX = d.X_density * 2.54;
        ii.dpiY = d.Y_density * 2.54;
    }
    if (ii.dpiX <= 0 && exif.dpiX > 0) { // #101: the resolution only in EXIF (many cameras and apps)
        ii.dpiX = exif.dpiX;
        ii.dpiY = exif.dpiY;
    }
    // #123: before jpeg_start_decompress, which sizes and clears a progressive file's coefficient arrays.
    // An arithmetic-coded file has no such limit (rare, and never written by scanners)
    if (!d.arith_code &&
        !pixelsFitFile(path, static_cast<uint64_t>(d.image_width) * d.num_components, d.image_height)) {
        jpeg_destroy_decompress(&d);
        std::fclose(f);
        return makeError(Errc::damaged_file,
                         "The image size in the JPEG header does not fit the file (the file is damaged)",
                         pathToUtf8(path));
    }
    jpeg_start_decompress(&d);
    auto b = ImageBuffer::create(d.output_width, d.output_height, d.output_components, 8);
    if (!b) {
        jpeg_destroy_decompress(&d);
        std::fclose(f);
        return b.error();
    }
    buf = std::move(b.value());
    while (d.output_scanline < d.output_height) {
        JSAMPROW r = buf.row(d.output_scanline);
        jpeg_read_scanlines(&d, &r, 1);
    }
    jpeg_finish_decompress(&d);
    ii.width = d.output_width;
    ii.height = d.output_height;
    ii.channels = d.output_components;
    jpeg_destroy_decompress(&d);
    std::fclose(f);
    if (exif.orientation != 1) { // #101
        auto turned = applyOrientation(buf, exif.orientation);
        if (!turned) return turned.error();
        buf = std::move(turned.value());
        ii.width = buf.width();
        ii.height = buf.height();
        if (exif.orientation >= 5) std::swap(ii.dpiX, ii.dpiY);
    }
    ii.bitsPerSample = 8;
    ii.photometric = ii.channels == 1 ? Photometric::min_is_black : Photometric::rgb;
    ii.format = FileFormat::jpeg;
    ii.compression = Compression::jpeg;
    ii.iccDescription = iccDescription(ii.icc);
    std::error_code ec;
    ii.fileSize = std::filesystem::file_size(path, ec);
    if (infoOut) *infoOut = ii;
    if (metaOut) *metaOut = meta;
    return buf;
}

} // namespace
Result<ImageBuffer> readWebp(const std::filesystem::path& path, ImageInfo* infoOut, MetadataSet* metaOut);
Result<ImageBuffer> readHeic(const std::filesystem::path& path, ImageInfo* infoOut, MetadataSet* metaOut);
namespace {

FileFormat sniff(const std::filesystem::path& path) {
    std::FILE* f = openFile(path, "rb");
    uint8_t h[16] = {0};
    if (f) {
        const size_t n = std::fread(h, 1, sizeof(h), f);
        (void)n;
        std::fclose(f);
    }
    if (h[0] == 0x89 && h[1] == 'P' && h[2] == 'N' && h[3] == 'G') return FileFormat::png;
    if (h[0] == 0xFF && h[1] == 0xD8) return FileFormat::jpeg;
    if (std::memcmp(h, "RIFF", 4) == 0 && std::memcmp(h + 8, "WEBP", 4) == 0) return FileFormat::webp;
    if (std::memcmp(h + 4, "ftyp", 4) == 0) {
        static const char* const brands[] = {"heic", "heix", "heim", "heis", "hevc", "hevx", "mif1", "msf1"};
        for (const char* b : brands)
            if (std::memcmp(h + 8, b, 4) == 0) return FileFormat::heic;
    }
    return FileFormat::tiff;
}

/// #102: a TIFF (classic or BigTIFF, either byte order) by its first bytes
bool looksLikeTiff(const std::filesystem::path& path) {
    std::FILE* f = openFile(path, "rb");
    uint8_t h[4] = {0};
    if (f) {
        const size_t n = std::fread(h, 1, sizeof(h), f);
        (void)n;
        std::fclose(f);
    }
    return (h[0] == 'I' && h[1] == 'I' && (h[2] == 42 || h[2] == 43) && h[3] == 0) ||
           (h[0] == 'M' && h[1] == 'M' && h[2] == 0 && (h[3] == 42 || h[3] == 43));
}

Error notAnImage(const std::filesystem::path& path) {
    return makeError(Errc::unsupported_format,
                     "Not a supported image file. FrameKeeper reads TIFF, JPEG, PNG, WebP, HEIC, DNG and "
                     "camera raw files.",
                     pathToUtf8(path));
}

bool isDngExtension(const std::filesystem::path& path) {
    std::string e = pathToUtf8(path.extension());
    for (auto& c : e)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e == ".dng";
}

bool isMosaicDngError(const Error& e) {
    return e.code == Errc::unsupported_format && e.detail.find("32803") != std::string::npos;
}

class BufferSource final : public ImageSource {
  public:
    BufferSource(const ImageBuffer& b, ImageInfo i) : b_(b), info_(std::move(i)) {}
    const ImageInfo& info() const override { return info_; }
    const MetadataSet& metadata() const override { return meta_; }
    Status readRows(int64_t y0, int64_t rows, int64_t x0, int64_t width, uint8_t* dst,
                    size_t stride) override {
        if (y0 < 0 || x0 < 0 || y0 + rows > b_.height() || x0 + width > b_.width())
            return makeError(Errc::invalid_argument, "Row request outside the image");
        const size_t bpp = b_.bytesPerPixel();
        for (int64_t y = 0; y < rows; ++y)
            std::memcpy(dst + static_cast<size_t>(y) * stride, b_.row(y0 + y) + static_cast<size_t>(x0) * bpp,
                        static_cast<size_t>(width) * bpp);
        return {};
    }

  private:
    const ImageBuffer& b_;
    ImageInfo info_;
    MetadataSet meta_;
};

/// A PNG or JPEG scan, decoded once, served like a TIFF source (U067).
class DecodedScanSource final : public TiffSource {
  public:
    /// U076: the pixels may be those of another source of the same file (decoded_share.hpp); they are
    /// never written through a source.
    explicit DecodedScanSource(std::shared_ptr<const detail::DecodedScan> d) : d_(std::move(d)) {}
    const ImageInfo& info() const override { return d_->info; }
    const MetadataSet& metadata() const override { return d_->meta; }
    Status readRows(int64_t y0, int64_t rows, int64_t x0, int64_t width, uint8_t* dst,
                    size_t stride) override {
        const ImageBuffer& b = d_->pixels;
        if (y0 < 0 || x0 < 0 || rows < 0 || width < 0 || y0 + rows > b.height() || x0 + width > b.width())
            return makeError(Errc::invalid_argument, "Row request outside the image");
        const size_t bpp = b.bytesPerPixel();
        for (int64_t y = 0; y < rows; ++y)
            std::memcpy(dst + static_cast<size_t>(y) * stride, b.row(y0 + y) + static_cast<size_t>(x0) * bpp,
                        static_cast<size_t>(width) * bpp);
        return {};
    }
    TiffAccessPath accessPath() const override { return TiffAccessPath::strips; }
    void setCacheBudget(uint64_t) override {}
    uint64_t cachedBytes() const override {
        return static_cast<uint64_t>(d_->pixels.rowBytes()) * d_->pixels.height();
    }
    uint64_t decodeCount() const override { return 1; }
    uint64_t restartCount() const override { return 0; }
    /// U094: another reader of the same pixels, for a pass that reads on several threads. Nothing is decoded
    /// or copied; the pixels are never written through a source.
    std::unique_ptr<ImageSource> sibling() const { return std::make_unique<DecodedScanSource>(d_); }

  private:
    std::shared_ptr<const detail::DecodedScan> d_;
};

/// A scan of a format that is decoded whole: the pixels of a live source of the same file, or a decode.
template <class Read>
Result<std::unique_ptr<TiffSource>> openDecoded(const std::filesystem::path& path, Read&& read) {
    auto d = detail::sharedDecodedScan(path, [&]() -> Result<detail::DecodedScan> {
        detail::DecodedScan s;
        auto b = read(&s.info, &s.meta);
        if (!b) return b.error();
        s.pixels = std::move(b.value());
        return s;
    });
    if (!d) return d.error();
    return std::unique_ptr<TiffSource>(std::make_unique<DecodedScanSource>(std::move(*d)));
}

} // namespace

namespace detail {
std::unique_ptr<ImageSource> siblingOfDecoded(ImageSource& src) {
    const auto* d = dynamic_cast<const DecodedScanSource*>(&src);
    return d ? d->sibling() : nullptr;
}
} // namespace detail

Result<std::unique_ptr<TiffSource>> openScan(const std::filesystem::path& path, const TiffOpenOptions& opt) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec))
        return makeError(Errc::not_found, "File not found", pathToUtf8(path));
    const FileFormat f = sniff(path);
    const auto raw = [&](ImageInfo* info, MetadataSet* meta) { return readCameraRaw(path, info, meta); };
    if (isCameraRawExtension(path) && !isDngExtension(path) && f != FileFormat::jpeg && f != FileFormat::png)
        return openDecoded(path, raw);
    if (f == FileFormat::tiff || f == FileFormat::dng) {
        if (!looksLikeTiff(path)) return notAnImage(path); // #102: not "Not a readable TIFF file"
        TiffOpenOptions o = opt;
        o.readLinearDng = true;
        auto t = openTiff(path, o);
        // a camera's DNG: developed like any camera raw
        if (!t && isMosaicDngError(t.error())) return openDecoded(path, raw);
        return t;
    }
    return openDecoded(path, [&](ImageInfo* info, MetadataSet* meta) -> Result<ImageBuffer> {
        auto b = f == FileFormat::png    ? readPng(path, info, meta)
                 : f == FileFormat::jpeg ? readJpeg(path, info, meta)
                 : f == FileFormat::webp ? readWebp(path, info, meta)
                                         : readHeic(path, info, meta);
        if (!b) return b.error();
        info->width = b->width();
        info->height = b->height();
        info->channels = b->channels();
        info->bitsPerSample = b->bits();
        return b;
    });
}

Result<std::string> readXmpPacket(const std::filesystem::path& path) {
    const FileFormat f = sniff(path);
    if (isCameraRawExtension(path) && !isDngExtension(path) && f != FileFormat::jpeg && f != FileFormat::png)
        return std::string{}; // camera raw: scans only, never a graded file of ours
    if (f == FileFormat::tiff || f == FileFormat::dng) {
        TiffOpenOptions o;
        o.readLinearDng = true; // a graded Linear DNG carries our XMP too
        auto src = openTiff(path, o);
        if (!src && isMosaicDngError(src.error())) return std::string{};
        if (!src) return src.error();
        return (*src)->metadata().sourceXmp;
    }
    if (f == FileFormat::heic) return std::string{}; // scans only: never a graded file of ours
    if (f == FileFormat::webp) {
        MetadataSet meta;
        auto b = readWebp(path, nullptr, &meta);
        if (!b) return b.error();
        return meta.sourceXmp;
    }
    std::FILE* fp = openFile(path, "rb");
    if (!fp) return makeError(Errc::io_open, "Cannot open file", pathToUtf8(path));
    std::string out;
    auto rd = [&](void* b, size_t n) { return std::fread(b, 1, n, fp) == n; };
    if (f == FileFormat::png) {
        uint8_t sig[8];
        rd(sig, 8);
        for (;;) {
            uint8_t hdr[8];
            if (!rd(hdr, 8)) break;
            const uint32_t len =
                (uint32_t(hdr[0]) << 24) | (uint32_t(hdr[1]) << 16) | (uint32_t(hdr[2]) << 8) | hdr[3];
            const std::string type(reinterpret_cast<char*>(hdr + 4), 4);
            if (type == "IEND" || len > 0x7FFFFFF0u) break;
            if (type == "IDAT") { // some editors write the packet behind the picture (ExifTool does)
                if (std::fseek(fp, static_cast<long>(len) + 4, SEEK_CUR) != 0) break;
                continue;
            }
            if (len > (64u << 20)) break;
            std::string data(len, '\0');
            if (len && !rd(data.data(), len)) break;
            uint8_t crc[4];
            rd(crc, 4);
            if (type == "iTXt" && data.rfind("XML:com.adobe.xmp", 0) == 0) {
                // keyword\0 compflag compmethod lang\0 transkey\0 text
                size_t p = data.find('\0');
                if (p != std::string::npos && p + 2 < data.size() && data[p + 1] == 0) {
                    p += 3;
                    p = data.find('\0', p);
                    if (p != std::string::npos) p = data.find('\0', p + 1);
                    if (p != std::string::npos) out = data.substr(p + 1);
                }
                break;
            }
        }
    } else if (f == FileFormat::jpeg) {
        uint8_t m[2];
        rd(m, 2);
        for (;;) {
            if (!rd(m, 2) || m[0] != 0xFF) break;
            if (m[1] == 0xDA || m[1] == 0xD9) break;
            uint8_t l[2];
            if (!rd(l, 2)) break;
            const size_t len = (size_t(l[0]) << 8 | l[1]);
            if (len < 2) break;
            std::string data(len - 2, '\0');
            if (!rd(data.data(), data.size())) break;
            static const std::string kXmp = std::string("http://ns.adobe.com/xap/1.0/") + '\0';
            if (m[1] == 0xE1 && data.rfind(kXmp, 0) == 0) {
                out = data.substr(kXmp.size());
                break;
            }
        }
    }
    std::fclose(fp);
    return out;
}

std::unique_ptr<ImageSource> makeBufferSource(const ImageBuffer& buf, ImageInfo info) {
    info.width = buf.width();
    info.height = buf.height();
    info.channels = buf.channels();
    info.bitsPerSample = buf.bits();
    return std::make_unique<BufferSource>(buf, std::move(info));
}

/// U067: a still WebP, decoded whole to 8-bit RGB(A), with its ICCP and XMP chunks.
Result<ImageBuffer> readWebp(const std::filesystem::path& path, ImageInfo* infoOut, MetadataSet* metaOut) {
    std::FILE* f = openFile(path, "rb");
    if (!f) return makeError(Errc::io_open, "Cannot open file", pathToUtf8(path));
    std::vector<uint8_t> data;
    uint8_t chunk[1 << 16];
    for (size_t n; (n = std::fread(chunk, 1, sizeof(chunk), f)) > 0;)
        data.insert(data.end(), chunk, chunk + n);
    std::fclose(f);
    WebPBitstreamFeatures feat{};
    if (WebPGetFeatures(data.data(), data.size(), &feat) != VP8_STATUS_OK)
        return makeError(Errc::damaged_file, "WebP cannot be decoded", pathToUtf8(path));
    if (feat.has_animation)
        return makeError(Errc::unsupported_format, "Animated WebP files are not supported");
    ImageInfo ii;
    MetadataSet meta;
    const WebPData wd{data.data(), data.size()};
    if (WebPDemuxer* dmx = WebPDemux(&wd)) {
        WebPChunkIterator it{};
        if (WebPDemuxGetChunk(dmx, "ICCP", 1, &it)) {
            ii.icc.assign(it.chunk.bytes, it.chunk.bytes + it.chunk.size);
            WebPDemuxReleaseChunkIterator(&it);
        }
        if (WebPDemuxGetChunk(dmx, "XMP ", 1, &it)) {
            meta.sourceXmp.assign(reinterpret_cast<const char*>(it.chunk.bytes), it.chunk.size);
            WebPDemuxReleaseChunkIterator(&it);
        }
        WebPDemuxDelete(dmx);
    }
    const int ch = feat.has_alpha ? 4 : 3;
    auto b = ImageBuffer::create(feat.width, feat.height, ch, 8);
    if (!b) return b.error();
    const size_t bytes = b->rowBytes() * static_cast<size_t>(feat.height);
    const uint8_t* ok =
        ch == 4
            ? WebPDecodeRGBAInto(data.data(), data.size(), b->data(), bytes, static_cast<int>(b->rowBytes()))
            : WebPDecodeRGBInto(data.data(), data.size(), b->data(), bytes, static_cast<int>(b->rowBytes()));
    if (!ok) return makeError(Errc::damaged_file, "WebP cannot be decoded", pathToUtf8(path));
    ii.width = feat.width;
    ii.height = feat.height;
    ii.channels = ch;
    ii.hasAlpha = ch == 4;
    ii.bitsPerSample = 8;
    ii.photometric = Photometric::rgb;
    ii.format = FileFormat::webp;
    ii.compression = Compression::none;
    ii.iccDescription = iccDescription(ii.icc);
    std::error_code ec;
    ii.fileSize = std::filesystem::file_size(path, ec);
    if (infoOut) *infoOut = ii;
    if (metaOut) *metaOut = meta;
    return std::move(b.value());
}

/// U067: HEIC/HEIF through the system's decoder (macOS ImageIO, Windows WIC).
Result<ImageBuffer> readHeic(const std::filesystem::path& path, ImageInfo* infoOut, MetadataSet* metaOut) {
    ImageInfo ii;
    int orientation = 1;
    auto b = detail::decodeWithSystem(path, ii, orientation);
    if (b && orientation != 1) b = applyOrientation(*b, orientation); // as for a JPEG (#101)
    if (!b) return b.error();
    ii.width = b->width();
    ii.height = b->height();
    ii.channels = b->channels();
    ii.hasAlpha = b->channels() == 4;
    ii.bitsPerSample = b->bits();
    ii.photometric = Photometric::rgb;
    ii.format = FileFormat::heic;
    ii.compression = Compression::none;
    ii.iccDescription = iccDescription(ii.icc);
    std::error_code ec;
    ii.fileSize = std::filesystem::file_size(path, ec);
    if (infoOut) *infoOut = ii;
    if (metaOut) *metaOut = MetadataSet{};
    return b;
}

Result<ImageBuffer> readImageFile(const std::filesystem::path& path, ImageInfo* info, MetadataSet* meta) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec))
        return makeError(Errc::not_found, "File not found", pathToUtf8(path));
    const FileFormat sniffed = sniff(path);
    if (isCameraRawExtension(path) && !isDngExtension(path) && sniffed != FileFormat::jpeg &&
        sniffed != FileFormat::png)
        return readCameraRaw(path, info, meta);
    switch (sniffed) {
    case FileFormat::png:
        return readPng(path, info, meta);
    case FileFormat::jpeg:
        return readJpeg(path, info, meta);
    case FileFormat::webp:
        return readWebp(path, info, meta);
    case FileFormat::heic:
        return readHeic(path, info, meta);
    default:
        break;
    }
    if (!looksLikeTiff(path)) return notAnImage(path); // #102
    auto src = openTiff(path, {});
    if (!src && isMosaicDngError(src.error())) return readCameraRaw(path, info, meta);
    if (!src) return src.error();
    const ImageInfo& ii = (*src)->info();
    // ST-U046-2: a damaged header (e.g. 65535 x 65535 px over a few kB) must not size the buffer
    if (!pixelsFitFile(path, ii.rowBytes(), static_cast<uint64_t>(ii.height)))
        return makeError(Errc::damaged_file,
                         "The image size in the TIFF header does not fit the file (the file is damaged)",
                         pathToUtf8(path));
    auto b = ImageBuffer::create(ii.width, ii.height, ii.channels, ii.bitsPerSample);
    if (!b) return b.error();
    constexpr int64_t kBand = 256;
    for (int64_t y = 0; y < ii.height; y += kBand) {
        const int64_t n = std::min(kBand, ii.height - y);
        FK_TRY((*src)->readRows(y, n, 0, ii.width, b->row(y), b->rowBytes()));
    }
    if (info) *info = ii;
    if (meta) *meta = (*src)->metadata();
    return b;
}

Result<std::unique_ptr<ImageSink>> createSink(const std::filesystem::path& finalPath,
                                              const WriteOptions& opt) {
    std::error_code ec;
    if (std::filesystem::exists(finalPath, ec))
        return makeError(Errc::exists, "Output file already exists; it was not overwritten",
                         pathToUtf8(finalPath));
    const auto dir = finalPath.parent_path().empty() ? std::filesystem::path(".") : finalPath.parent_path();
    if (!std::filesystem::is_directory(dir, ec))
        return makeError(Errc::not_found, "Output folder does not exist", pathToUtf8(dir));
    detail::removeStaleTempFilesOnce(dir); // A-P-R3: ours, left by a crash, untouched for a day
    switch (opt.format) {
    case FileFormat::tiff:
        return makeTiffSink(finalPath, opt, false);
    case FileFormat::dng:
        return makeTiffSink(finalPath, opt, true);
    case FileFormat::png:
        return std::unique_ptr<ImageSink>(std::make_unique<PngSink>(finalPath, opt));
    case FileFormat::jpeg:
        return std::unique_ptr<ImageSink>(std::make_unique<JpegSink>(finalPath, opt));
    case FileFormat::webp:
    case FileFormat::heic:
    case FileFormat::raw:
        break; // read only
    }
    return makeError(Errc::invalid_argument, "Unknown output format");
}

} // namespace fk
