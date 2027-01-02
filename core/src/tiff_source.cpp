// TIFF reading (RFC-0003, ADR-0002): tiles / small strips / forward scanline cursor.
#include "fk/color.hpp"
#include "fk/geometry.hpp"
#include "fk/hash.hpp"
#include "fk/image_io.hpp"
#include "fk/util.hpp"
#include "parallel_read.hpp"
#include "tiff_util.hpp"

#include <tiffio.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

namespace fk {

const char* tiffAccessPathName(TiffAccessPath p) {
    switch (p) {
    case TiffAccessPath::tiles:
        return "tiles";
    case TiffAccessPath::strips:
        return "strips";
    case TiffAccessPath::scanlines:
        return "scanlines";
    }
    return "strips";
}

namespace {

std::string tagString(TIFF* t, uint32_t tag) {
    char* v = nullptr;
    if (TIFFGetField(t, tag, &v) && v) return std::string(v);
    return {};
}

void addField(MetadataSet& m, const char* name, const std::string& v, PrivacyClass c) {
    if (v.empty()) return;
    m.fields.push_back({name, v.size() > 200 ? v.substr(0, 200) : v, c});
}

/// Reads descriptive metadata. EXIF/GPS directories are read through a separate handle so that the
/// pixel handle's directory state is never disturbed.
MetadataSet readMetadata(TIFF* t, const std::filesystem::path& path) {
    MetadataSet m;
    m.make = tagString(t, TIFFTAG_MAKE);
    m.model = tagString(t, TIFFTAG_MODEL);
    m.dateTime = tagString(t, TIFFTAG_DATETIME);
    m.artist = tagString(t, TIFFTAG_ARTIST);
    m.copyright = tagString(t, TIFFTAG_COPYRIGHT);
    m.imageDescription = tagString(t, TIFFTAG_IMAGEDESCRIPTION);
    m.documentName = tagString(t, TIFFTAG_DOCUMENTNAME);
    m.hostComputer = tagString(t, TIFFTAG_HOSTCOMPUTER);
    addField(m, "Make", m.make, PrivacyClass::safe);
    addField(m, "Model", m.model, PrivacyClass::safe);
    addField(m, "Software", tagString(t, TIFFTAG_SOFTWARE), PrivacyClass::safe);
    addField(m, "DateTime", m.dateTime, PrivacyClass::safe);
    addField(m, "Artist", m.artist, PrivacyClass::identity);
    addField(m, "Copyright", m.copyright, PrivacyClass::safe);
    addField(m, "ImageDescription", m.imageDescription, PrivacyClass::safe);
    addField(m, "DocumentName", m.documentName, PrivacyClass::safe);
    addField(m, "HostComputer", m.hostComputer, PrivacyClass::identity);

    uint32_t xmpLen = 0;
    void* xmp = nullptr;
    if (TIFFGetField(t, TIFFTAG_XMLPACKET, &xmpLen, &xmp) && xmp && xmpLen) {
        m.sourceXmp.assign(static_cast<const char*>(xmp), xmpLen);
        m.fields.push_back({"XMP", std::to_string(xmpLen) + " bytes", PrivacyClass::unknown});
    }
    toff_t exifOff = 0, gpsOff = 0;
    const bool hasExif = TIFFGetField(t, TIFFTAG_EXIFIFD, &exifOff) && exifOff;
    m.hasGps = TIFFGetField(t, TIFFTAG_GPSIFD, &gpsOff) && gpsOff;
    if (m.hasGps) m.fields.push_back({"GPSInfo", "present", PrivacyClass::location});
    if (hasExif) {
        TIFF* e = detail::tiffOpenPath(path, "rm");
        if (e) {
            if (TIFFReadEXIFDirectory(e, exifOff)) {
                m.dateTimeOriginal = tagString(e, EXIFTAG_DATETIMEORIGINAL);
                addField(m, "Exif.DateTimeOriginal", m.dateTimeOriginal, PrivacyClass::safe);
                addField(m, "Exif.BodySerialNumber", tagString(e, EXIFTAG_BODYSERIALNUMBER),
                         PrivacyClass::identity);
                addField(m, "Exif.CameraOwnerName", tagString(e, EXIFTAG_CAMERAOWNERNAME),
                         PrivacyClass::identity);
                addField(m, "Exif.LensSerialNumber", tagString(e, EXIFTAG_LENSSERIALNUMBER),
                         PrivacyClass::identity);
            }
            TIFFClose(e);
        }
    }
    return m;
}

// ---- Linear DNG (U067) ----------------------------------------------------------------------------------

/// A DNG whose first IFD is a preview keeps its main image in a SubIFD (NewSubFileType 0). Selects it;
/// `offset` stays 0 when the first IFD is the image.
Status selectDngMainImage(TIFF* t, uint64_t& offset) {
    offset = 0;
    uint32_t nst = 0;
    TIFFGetFieldDefaulted(t, TIFFTAG_SUBFILETYPE, &nst);
    if ((nst & FILETYPE_REDUCEDIMAGE) == 0) return {};
    uint16_t n = 0;
    uint64_t* offs = nullptr;
    if (!TIFFGetField(t, TIFFTAG_SUBIFD, &n, &offs) || n == 0 || !offs)
        return makeError(Errc::unsupported_format, "This DNG holds only a preview, not the full image");
    const std::vector<uint64_t> list(offs, offs + n);
    for (uint64_t off : list) {
        if (!TIFFSetSubDirectory(t, off)) continue;
        uint32_t sub = 1;
        TIFFGetFieldDefaulted(t, TIFFTAG_SUBFILETYPE, &sub);
        if (sub == 0) {
            offset = off;
            return {};
        }
    }
    return makeError(Errc::unsupported_format, "This DNG holds only a preview, not the full image");
}

struct DngColorTags {
    bool isDng = false;
    std::vector<double> colorMatrix; ///< ColorMatrix1, XYZ → camera, row-major
    std::vector<double> neutral;     ///< AsShotNeutral
};

DngColorTags readDngColorTags(TIFF* t) {
    DngColorTags d;
    uint8_t* ver = nullptr;
    d.isDng = TIFFGetField(t, TIFFTAG_DNGVERSION, &ver) != 0;
    uint16_t n = 0;
    float* f = nullptr;
    if (TIFFGetField(t, TIFFTAG_COLORMATRIX1, &n, &f) && f) d.colorMatrix.assign(f, f + n);
    f = nullptr;
    if (TIFFGetField(t, TIFFTAG_ASSHOTNEUTRAL, &n, &f) && f) d.neutral.assign(f, f + n);
    return d;
}

/// Camera RGB → XYZ (D50) colourants: inverse(ColorMatrix1), adapted (Bradford) so that the as-shot neutral
/// becomes D50 white with Y = 1.
Result<Profile> dngCameraProfile(const DngColorTags& d) {
    if (d.colorMatrix.size() != 9)
        return makeError(Errc::unsupported_format, "This Linear DNG has no color matrix",
                         "ColorMatrix1 with " + std::to_string(d.colorMatrix.size()) + " values");
    Mat3 cm;
    for (int i = 0; i < 9; ++i)
        cm.m[static_cast<size_t>(i)] = d.colorMatrix[static_cast<size_t>(i)];
    const auto camToXyz = cm.inverse();
    if (!camToXyz) return makeError(Errc::unsupported_format, "This Linear DNG's color matrix is singular");
    std::array<double, 3> neutral{1, 1, 1};
    if (d.neutral.size() == 3)
        for (size_t i = 0; i < 3; ++i)
            if (d.neutral[i] > 0) neutral[i] = d.neutral[i];
    auto apply = [](const Mat3& m, const std::array<double, 3>& v) {
        return std::array<double, 3>{m.m[0] * v[0] + m.m[1] * v[1] + m.m[2] * v[2],
                                     m.m[3] * v[0] + m.m[4] * v[1] + m.m[5] * v[2],
                                     m.m[6] * v[0] + m.m[7] * v[1] + m.m[8] * v[2]};
    };
    const std::array<double, 3> w = apply(*camToXyz, neutral);
    if (!(w[1] > 0))
        return makeError(Errc::unsupported_format, "This Linear DNG's white balance is unusable");
    const Mat3 bradford{{0.8951, 0.2664, -0.1614, -0.7502, 1.7135, 0.0367, 0.0389, -0.0685, 1.0296}};
    const auto bradfordInv = bradford.inverse();
    const std::array<double, 3> d50{0.9642, 1.0, 0.8249};
    const std::array<double, 3> src = apply(bradford, {w[0] / w[1], 1.0, w[2] / w[1]});
    const std::array<double, 3> dst = apply(bradford, d50);
    Mat3 gain{{dst[0] / src[0], 0, 0, 0, dst[1] / src[1], 0, 0, 0, dst[2] / src[2]}};
    Mat3 c = *bradfordInv * gain * bradford * *camToXyz;
    std::array<double, 9> cols{};
    for (size_t i = 0; i < 9; ++i)
        cols[i] = c.m[i] / w[1];
    return Profile::linearFromColorants(cols, "Linear DNG camera RGB");
}

/// BlackLevel / WhiteLevel of the main image, per sample (3). Patterns and linearization tables are refused.
Status readDngLevels(TIFF* t, int bits, std::array<double, 3>& black, std::array<double, 3>& white) {
    const double full = bits == 16 ? 65535.0 : 255.0;
    black = {0, 0, 0};
    white = {full, full, full};
    uint16_t n = 0;
    uint16_t* u16 = nullptr;
    if (TIFFGetField(t, TIFFTAG_LINEARIZATIONTABLE, &n, &u16))
        return makeError(Errc::unsupported_format,
                         "Linear DNG files with a linearization table are not supported");
    uint16_t* dim = nullptr;
    if (TIFFGetField(t, TIFFTAG_BLACKLEVELREPEATDIM, &dim) && dim && (dim[0] > 1 || dim[1] > 1))
        return makeError(Errc::unsupported_format,
                         "Linear DNG files with a black level pattern are not supported");
    float* f = nullptr;
    if (TIFFGetField(t, TIFFTAG_BLACKLEVELDELTAH, &n, &f) ||
        TIFFGetField(t, TIFFTAG_BLACKLEVELDELTAV, &n, &f))
        return makeError(Errc::unsupported_format,
                         "Linear DNG files with black level changes across the image are not supported");
    f = nullptr;
    if (TIFFGetField(t, TIFFTAG_BLACKLEVEL, &n, &f) && f) {
        if (n == 1)
            black = {f[0], f[0], f[0]};
        else if (n == 3)
            black = {f[0], f[1], f[2]};
        else
            return makeError(Errc::unsupported_format, "Unsupported Linear DNG black level",
                             std::to_string(n) + " values");
    }
    uint32_t* wl = nullptr;
    if (TIFFGetField(t, TIFFTAG_WHITELEVEL, &n, &wl) && wl) {
        if (n == 1)
            white = {double(wl[0]), double(wl[0]), double(wl[0])};
        else if (n == 3)
            white = {double(wl[0]), double(wl[1]), double(wl[2])};
    }
    for (size_t c = 0; c < 3; ++c)
        if (!(white[c] > black[c]) || white[c] > full)
            return makeError(Errc::unsupported_format,
                             "This Linear DNG's black and white levels are unusable");
    return {};
}

class TiffSourceImpl final : public TiffSource {
  public:
    ~TiffSourceImpl() override {
        cache_.clear();
        for (TIFF* h : planeHandles_)
            if (h) TIFFClose(h);
        if (tif_) TIFFClose(tif_);
    }

    Status init(const std::filesystem::path& path, const TiffOpenOptions& opt, bool withMetadata = true) {
        path_ = path;
        budget_ = opt.cacheBudgetBytes;
        detail::clearTiffError();
        tif_ = detail::tiffOpenPath(path, "rm");
        if (!tif_) {
            std::error_code ec;
            if (!std::filesystem::exists(path, ec))
                return makeError(Errc::not_found, "File not found", pathToUtf8(path));
            return makeError(Errc::unsupported_format, "Not a readable TIFF file", detail::lastTiffError());
        }
        readLinearDng_ = opt.readLinearDng;
        DngColorTags dng;
        if (opt.readLinearDng) {
            dng = readDngColorTags(tif_); // IFD 0 holds the color tags
            if (dng.isDng) {
                if (withMetadata) meta_ = readMetadata(tif_, path);
                FK_TRY(selectDngMainImage(tif_, subIfd_));
            }
        }
        FK_TRY(detail::readTiffInfo(tif_, path, info_, raw_, opt.readLinearDng));
        if (withMetadata && !dng.isDng) meta_ = readMetadata(tif_, path);
        if (raw_.linearRaw) {
            auto prof = dngCameraProfile(dng);
            if (!prof) return prof.error();
            info_.icc = prof->icc();
            info_.iccDescription = prof->description();
            info_.format = FileFormat::dng;
            FK_TRY(readDngLevels(tif_, info_.bitsPerSample, black_, white_));
            const double full = info_.bitsPerSample == 16 ? 65535.0 : 255.0;
            for (size_t c = 0; c < 3; ++c)
                if (black_[c] != 0 || white_[c] != full) rescale_ = true;
        }
        TIFFGetFieldDefaulted(tif_, TIFFTAG_COMPRESSION, &compression_);
        if (raw_.ycbcrJpeg) TIFFSetField(tif_, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB);

        if (info_.tiled) {
            path_kind_ = TiffAccessPath::tiles;
        } else {
            const tmsize_t ss = TIFFStripSize(tif_);
            uint32_t rps = 0;
            TIFFGetFieldDefaulted(tif_, TIFFTAG_ROWSPERSTRIP, &rps);
            rowsPerStrip_ =
                std::max<uint32_t>(1, std::min<uint32_t>(rps, static_cast<uint32_t>(info_.height)));
            path_kind_ = (ss > 0 && static_cast<uint64_t>(ss) <= opt.maxCachedStripBytes)
                             ? TiffAccessPath::strips
                             : TiffAccessPath::scanlines;
        }
        if (path_kind_ == TiffAccessPath::scanlines) {
            const int planes = info_.planarSeparate ? raw_.spp : 1;
            planeHandles_.assign(planes, nullptr);
            planeRow_.assign(planes, -1);
            TIFF* const first = planeHandles_[0] =
                std::exchange(tif_, nullptr); // closed once, whatever fails
            for (int p = 1; p < planes; ++p) {
                planeHandles_[p] = detail::tiffOpenPath(path, "rm");
                if (!planeHandles_[p]) return makeError(Errc::io_open, "Cannot reopen TIFF for plane access");
                if (subIfd_ && !TIFFSetSubDirectory(planeHandles_[p], subIfd_))
                    return makeError(Errc::io_open, "Cannot reopen the DNG's main image");
            }
            const tmsize_t sl = TIFFScanlineSize(first);
            auto lb = AccountedBuffer::allocate(MemCategory::decode_cache, static_cast<size_t>(sl) * planes);
            if (!lb) return lb.error();
            lineBuf_ = std::move(lb.value());
        }
        return {};
    }

    const ImageInfo& info() const override { return info_; }
    const MetadataSet& metadata() const override { return meta_; }
    TiffAccessPath accessPath() const override { return path_kind_; }
    void setCacheBudget(uint64_t bytes) override {
        budget_ = bytes;
        evict(0);
    }
    uint64_t cachedBytes() const override { return used_ + lineBuf_.size(); }
    uint64_t decodeCount() const override { return decodes_; }
    uint64_t restartCount() const override { return restarts_; }

    Status readRows(int64_t y0, int64_t rows, int64_t x0, int64_t width, uint8_t* dst,
                    size_t stride) override {
        if (y0 < 0 || rows < 0 || x0 < 0 || width < 0 || y0 + rows > info_.height || x0 + width > info_.width)
            return makeError(Errc::invalid_argument, "Row request outside the image");
        if (raw_.dropExtra) {
            FK_TRY(readWithoutExtra(y0, rows, x0, width, dst, stride));
        } else {
            FK_TRY(readSamples(y0, rows, x0, width, dst, stride));
        }
        if (raw_.premultiplied) divideByAlpha(rows, width, dst, stride);
        if (raw_.minIsWhite) invertGray(rows, width, dst, stride);
        if (rescale_) applyLevels(rows, width, dst, stride);
        return {};
    }

  private:
    /// Rows as the file stores them: raw_.spp samples per pixel.
    Status readSamples(int64_t y0, int64_t rows, int64_t x0, int64_t width, uint8_t* dst, size_t stride) {
        ++requestId_;
        Status st;
        switch (path_kind_) {
        case TiffAccessPath::tiles:
            st = readTiles(y0, rows, x0, width, dst, stride);
            break;
        case TiffAccessPath::strips:
            st = readStrips(y0, rows, x0, width, dst, stride);
            break;
        case TiffAccessPath::scanlines:
            st = readScanlines(y0, rows, x0, width, dst, stride);
            break;
        }
        return st;
    }

    /// Rows without the last sample of every pixel (raw_.dropExtra), a few at a time.
    Status readWithoutExtra(int64_t y0, int64_t rows, int64_t x0, int64_t width, uint8_t* dst,
                            size_t stride) {
        constexpr int64_t kBand = 16;
        const size_t in = static_cast<size_t>(raw_.spp) * info_.bytesPerSample();
        const size_t out = info_.bytesPerPixel();
        const size_t rowIn = in * static_cast<size_t>(width);
        std::vector<uint8_t> band(rowIn * static_cast<size_t>(std::min(rows, kBand)));
        for (int64_t y = 0; y < rows; y += kBand) {
            const int64_t n = std::min(kBand, rows - y);
            FK_TRY(readSamples(y0 + y, n, x0, width, band.data(), rowIn));
            for (int64_t r = 0; r < n; ++r) {
                const uint8_t* s = band.data() + static_cast<size_t>(r) * rowIn;
                uint8_t* d = dst + static_cast<size_t>(y + r) * stride;
                for (int64_t x = 0; x < width; ++x, s += in, d += out)
                    std::memcpy(d, s, out);
            }
        }
        return {};
    }

    /// Premultiplied alpha → straight: colour · full / alpha. A fully transparent pixel keeps its values.
    void divideByAlpha(int64_t rows, int64_t width, uint8_t* dst, size_t stride) const {
        const int ch = info_.channels;
        auto run = [&]<class T>(T) {
            constexpr uint32_t full = std::numeric_limits<T>::max();
            for (int64_t y = 0; y < rows; ++y) {
                auto* p = reinterpret_cast<T*>(dst + static_cast<size_t>(y) * stride);
                for (int64_t x = 0; x < width; ++x, p += ch) {
                    const uint32_t a = p[ch - 1];
                    if (a == 0 || a == full) continue;
                    for (int c = 0; c < ch - 1; ++c)
                        p[c] = static_cast<T>(std::min<uint64_t>(full, (uint64_t{p[c]} * full + a / 2) / a));
                }
            }
        };
        if (info_.bitsPerSample == 16)
            run(uint16_t{});
        else
            run(uint8_t{});
    }

  public:
    /// Parallel decoding (parallel_read.hpp): independent readers of the same file, opened only when the file
    /// still matches this reader's layout and first/last data blocks.
    std::vector<std::unique_ptr<ImageSource>> openSiblings(int extra) {
        std::vector<std::unique_ptr<ImageSource>> out;
        if (extra <= 0 || path_kind_ == TiffAccessPath::scanlines || !tif_) return out;
        if (compression_ == COMPRESSION_NONE) return out; // I/O bound: parallel reads only add seeks
        const std::string sig = layoutSignature(tif_);
        if (sig.empty()) return out;
        const bool tiled = path_kind_ == TiffAccessPath::tiles;
        const int planes = info_.planarSeparate ? raw_.spp : 1;
        uint64_t rowOfChunks = 0; // bytes of one strip, or of one full-width row of tiles, over all planes
        if (tiled) {
            const uint64_t across =
                (static_cast<uint64_t>(info_.width) + info_.tileWidth - 1) / info_.tileWidth;
            rowOfChunks = static_cast<uint64_t>(TIFFTileSize(tif_)) * across * planes;
        } else {
            rowOfChunks = static_cast<uint64_t>(TIFFStripSize(tif_)) * planes;
        }
        TiffOpenOptions o;
        o.readLinearDng = readLinearDng_;
        o.cacheBudgetBytes = std::min<uint64_t>(budget_, std::max<uint64_t>(16ull << 20, 2 * rowOfChunks));
        for (int i = 0; i < extra; ++i) {
            auto s = std::make_unique<TiffSourceImpl>();
            if (!s->init(path_, o, false)) break;
            if (s->path_kind_ != path_kind_ || s->layoutSignature(s->tif_) != sig) break;
            out.push_back(std::move(s));
        }
        return out;
    }

  private:
    /// Linear DNG: (v − black) · full / (white − black), per sample, clamped.
    void applyLevels(int64_t rows, int64_t width, uint8_t* dst, size_t stride) const {
        const bool b16 = info_.bitsPerSample == 16;
        const double full = b16 ? 65535.0 : 255.0;
        std::array<double, 3> k{};
        for (size_t c = 0; c < 3; ++c)
            k[c] = full / (white_[c] - black_[c]);
        for (int64_t y = 0; y < rows; ++y) {
            uint8_t* row = dst + static_cast<size_t>(y) * stride;
            for (int64_t x = 0; x < width; ++x)
                for (size_t c = 0; c < 3; ++c) {
                    const size_t i = static_cast<size_t>(x) * 3 + c;
                    if (b16) {
                        uint16_t v;
                        std::memcpy(&v, row + i * 2, 2);
                        v = static_cast<uint16_t>(std::clamp((v - black_[c]) * k[c] + 0.5, 0.0, full));
                        std::memcpy(row + i * 2, &v, 2);
                    } else {
                        row[i] =
                            static_cast<uint8_t>(std::clamp((row[i] - black_[c]) * k[c] + 0.5, 0.0, full));
                    }
                }
        }
    }

    /// Size, layout and the raw bytes of the first and last data blocks ("" if they cannot be read).
    std::string layoutSignature(TIFF* t) const {
        if (!t) return {};
        Sha256 h;
        const uint64_t dims[3] = {static_cast<uint64_t>(info_.width), static_cast<uint64_t>(info_.height),
                                  compression_};
        h.update(dims, sizeof(dims));
        const bool tiled = TIFFIsTiled(t);
        const uint32_t n = tiled ? TIFFNumberOfTiles(t) : TIFFNumberOfStrips(t);
        for (uint32_t i = 0; i < n; ++i) {
            int err = 0;
            const uint64_t v[2] = {TIFFGetStrileOffsetWithErr(t, i, &err),
                                   TIFFGetStrileByteCountWithErr(t, i, &err)};
            if (err) return {};
            h.update(v, sizeof(v));
        }
        std::vector<uint8_t> raw(64 << 10);
        for (const uint32_t i : {0u, n ? n - 1 : 0u}) {
            const tmsize_t got = tiled
                                     ? TIFFReadRawTile(t, i, raw.data(), static_cast<tmsize_t>(raw.size()))
                                     : TIFFReadRawStrip(t, i, raw.data(), static_cast<tmsize_t>(raw.size()));
            if (got < 0) return {};
            h.update(raw.data(), static_cast<size_t>(got));
        }
        return h.finishHex();
    }

    struct Chunk {
        uint32_t index = 0;
        AccountedBuffer buf;
        tmsize_t bytes = 0;
        uint64_t lastUse = 0;
        uint64_t request = 0;
    };

    /// A strip or tile without bytes was never written (a program that stopped while saving) or its entry is
    /// lost: libtiff gives it as zeros, and part of the picture would be black without a word.
    static Status blockIsInTheFile(TIFF* t, uint32_t index) {
        int err = 0;
        if (TIFFGetStrileByteCountWithErr(t, index, &err) > 0 && !err) return {};
        return makeError(Errc::damaged_file, "The file is damaged: part of the picture is missing",
                         "data block " + std::to_string(index) + " has no bytes");
    }

    // ---- cache ----
    Result<const Chunk*> chunk(uint32_t index) {
        for (auto& c : cache_) {
            if (c.index == index) {
                c.lastUse = ++tick_;
                c.request = requestId_;
                return &c;
            }
        }
        const bool tiled = path_kind_ == TiffAccessPath::tiles;
        const tmsize_t size = tiled ? TIFFTileSize(tif_) : TIFFStripSize(tif_);
        if (size <= 0) return makeError(Errc::damaged_file, "Invalid strip/tile size");
        FK_TRY(blockIsInTheFile(tif_, index));
        evict(static_cast<uint64_t>(size));
        auto b = AccountedBuffer::allocate(MemCategory::decode_cache, static_cast<size_t>(size));
        if (!b) return b.error();
        detail::clearTiffError();
        const tmsize_t got = tiled ? TIFFReadEncodedTile(tif_, index, b->data(), size)
                                   : TIFFReadEncodedStrip(tif_, index, b->data(), size);
        if (got < 0)
            return makeError(Errc::damaged_file, "The file is damaged: a data block cannot be decoded",
                             detail::lastTiffError() + " (chunk " + std::to_string(index) + ")");
        ++decodes_;
        Chunk c;
        c.index = index;
        c.bytes = got;
        c.buf = std::move(b.value());
        c.lastUse = ++tick_;
        c.request = requestId_;
        used_ += c.buf.size();
        cache_.push_back(std::move(c));
        return &cache_.back();
    }

    void evict(uint64_t incoming) {
        while (!cache_.empty() && used_ + incoming > budget_) {
            auto victim = cache_.end();
            for (auto it = cache_.begin(); it != cache_.end(); ++it) {
                if (it->request == requestId_) continue; // needed by the current request
                if (victim == cache_.end() || it->lastUse < victim->lastUse) victim = it;
            }
            if (victim == cache_.end()) break;
            used_ -= victim->buf.size();
            cache_.erase(victim);
        }
    }

    // ---- strips ----
    Status readStrips(int64_t y0, int64_t rows, int64_t x0, int64_t width, uint8_t* dst, size_t stride) {
        const int bps = info_.bytesPerSample();
        const int spp = raw_.spp;
        const uint32_t stripsPerPlane = TIFFNumberOfStrips(tif_) / (info_.planarSeparate ? spp : 1);
        (void)stripsPerPlane;
        for (int64_t y = y0; y < y0 + rows; ++y) {
            const uint32_t s = static_cast<uint32_t>(y / rowsPerStrip_);
            const int64_t rowInStrip = y - static_cast<int64_t>(s) * rowsPerStrip_;
            uint8_t* out = dst + static_cast<size_t>(y - y0) * stride;
            if (!info_.planarSeparate) {
                auto c = chunk(s);
                if (!c) return c.error();
                const size_t rb = static_cast<size_t>(info_.width) * spp * bps;
                const size_t off = static_cast<size_t>(rowInStrip) * rb + static_cast<size_t>(x0) * spp * bps;
                if (off + static_cast<size_t>(width) * spp * bps > static_cast<size_t>((*c)->bytes))
                    return makeError(Errc::damaged_file, "The file is damaged: a strip is too short");
                std::memcpy(out, (*c)->buf.data() + off, static_cast<size_t>(width) * spp * bps);
            } else {
                const uint32_t spPlane = TIFFNumberOfStrips(tif_) / spp;
                for (int p = 0; p < spp; ++p) {
                    auto c = chunk(p * spPlane + s);
                    if (!c) return c.error();
                    const size_t rb = static_cast<size_t>(info_.width) * bps;
                    const size_t off = static_cast<size_t>(rowInStrip) * rb + static_cast<size_t>(x0) * bps;
                    if (off + static_cast<size_t>(width) * bps > static_cast<size_t>((*c)->bytes))
                        return makeError(Errc::damaged_file, "The file is damaged: a strip is too short");
                    const uint8_t* src = (*c)->buf.data() + off;
                    for (int64_t x = 0; x < width; ++x)
                        std::memcpy(out + (x * spp + p) * bps, src + x * bps, bps);
                }
            }
        }
        return {};
    }

    // ---- tiles ----
    Status readTiles(int64_t y0, int64_t rows, int64_t x0, int64_t width, uint8_t* dst, size_t stride) {
        const int bps = info_.bytesPerSample();
        const int spp = raw_.spp;
        const int64_t tw = info_.tileWidth, th = info_.tileHeight;
        const int planes = info_.planarSeparate ? spp : 1;
        const int sppInTile = info_.planarSeparate ? 1 : spp;
        for (int64_t ty = y0 / th; ty * th < y0 + rows; ++ty) {
            const int64_t ry0 = std::max(y0, ty * th), ry1 = std::min(y0 + rows, (ty + 1) * th);
            for (int64_t tx = x0 / tw; tx * tw < x0 + width; ++tx) {
                const int64_t cx0 = std::max(x0, tx * tw), cx1 = std::min(x0 + width, (tx + 1) * tw);
                for (int p = 0; p < planes; ++p) {
                    const uint32_t idx =
                        TIFFComputeTile(tif_, static_cast<uint32_t>(tx * tw), static_cast<uint32_t>(ty * th),
                                        0, static_cast<uint16_t>(p));
                    auto c = chunk(idx);
                    if (!c) return c.error();
                    const size_t tileRowBytes = static_cast<size_t>(tw) * sppInTile * bps;
                    for (int64_t y = ry0; y < ry1; ++y) {
                        const uint8_t* src = (*c)->buf.data() +
                                             static_cast<size_t>(y - ty * th) * tileRowBytes +
                                             static_cast<size_t>(cx0 - tx * tw) * sppInTile * bps;
                        uint8_t* out = dst + static_cast<size_t>(y - y0) * stride +
                                       static_cast<size_t>(cx0 - x0) * spp * bps;
                        if (planes == 1) {
                            std::memcpy(out, src, static_cast<size_t>(cx1 - cx0) * spp * bps);
                        } else {
                            for (int64_t x = 0; x < cx1 - cx0; ++x)
                                std::memcpy(out + (x * spp + p) * bps, src + x * bps, bps);
                        }
                    }
                }
            }
        }
        return {};
    }

    // ---- forward scanline cursor (huge strips) ----
    Status readScanlines(int64_t y0, int64_t rows, int64_t x0, int64_t width, uint8_t* dst, size_t stride) {
        const int bps = info_.bytesPerSample();
        const int spp = raw_.spp;
        const int planes = static_cast<int>(planeHandles_.size());
        const tmsize_t sl = TIFFScanlineSize(planeHandles_[0]);
        for (int64_t y = y0; y < y0 + rows; ++y) {
            uint8_t* out = dst + static_cast<size_t>(y - y0) * stride;
            for (int p = 0; p < planes; ++p) {
                TIFF* h = planeHandles_[p];
                uint8_t* lb = lineBuf_.data() + static_cast<size_t>(sl) * p;
                // Compressed strips can only be decoded sequentially from the strip start (libtiff codecs
                // have no forward seek): skip forward by decoding, restart the strip to go backward.
                const int64_t stripStart = (y / rowsPerStrip_) * rowsPerStrip_;
                int64_t next = planeRow_[p] + 1;
                if (planeRow_[p] >= y || planeRow_[p] < stripStart - 1) {
                    if (planeRow_[p] >= y) ++restarts_;
                    next = stripStart;
                }
                if (next == stripStart)
                    FK_TRY(blockIsInTheFile(
                        h, TIFFComputeStrip(h, static_cast<uint32_t>(y), static_cast<uint16_t>(p))));
                for (int64_t r = next; r <= y; ++r) {
                    detail::clearTiffError();
                    if (TIFFReadScanline(h, lb, static_cast<uint32_t>(r), static_cast<uint16_t>(p)) < 0)
                        return makeError(Errc::damaged_file, "The file is damaged: a row cannot be decoded",
                                         detail::lastTiffError() + " (row " + std::to_string(r) + ")");
                    planeRow_[p] = r;
                }
                planeRow_[p] = y;
                if (planes == 1) {
                    std::memcpy(out, lb + static_cast<size_t>(x0) * spp * bps,
                                static_cast<size_t>(width) * spp * bps);
                } else {
                    for (int64_t x = 0; x < width; ++x)
                        std::memcpy(out + (x * spp + p) * bps, lb + (x0 + x) * bps, bps);
                }
            }
        }
        return {};
    }

    void invertGray(int64_t rows, int64_t width, uint8_t* dst, size_t stride) {
        const int spp = info_.channels;
        for (int64_t y = 0; y < rows; ++y) {
            uint8_t* r = dst + static_cast<size_t>(y) * stride;
            if (info_.bitsPerSample == 8) {
                for (int64_t x = 0; x < width; ++x)
                    r[x * spp] = static_cast<uint8_t>(255 - r[x * spp]);
            } else {
                for (int64_t x = 0; x < width; ++x) {
                    uint16_t v;
                    std::memcpy(&v, r + x * spp * 2, 2);
                    v = static_cast<uint16_t>(65535 - v);
                    std::memcpy(r + x * spp * 2, &v, 2);
                }
            }
        }
    }

    std::filesystem::path path_;
    TIFF* tif_ = nullptr;
    std::vector<TIFF*> planeHandles_;
    std::vector<int64_t> planeRow_;
    AccountedBuffer lineBuf_;
    ImageInfo info_;
    MetadataSet meta_;
    detail::RawTiffLayout raw_;
    TiffAccessPath path_kind_ = TiffAccessPath::strips;
    uint32_t rowsPerStrip_ = 1;
    std::vector<Chunk> cache_;
    uint64_t budget_ = 0, used_ = 0, tick_ = 0, requestId_ = 0;
    uint64_t decodes_ = 0, restarts_ = 0;
    uint16_t compression_ = COMPRESSION_NONE;
    bool readLinearDng_ = false, rescale_ = false;
    uint64_t subIfd_ = 0; ///< the DNG main image's SubIFD (0 = first IFD)
    std::array<double, 3> black_{0, 0, 0}, white_{0, 0, 0};
};

} // namespace

Result<std::unique_ptr<TiffSource>> openTiff(const std::filesystem::path& path, const TiffOpenOptions& opt) {
    auto s = std::make_unique<TiffSourceImpl>();
    auto st = s->init(path, opt);
    if (!st) return st.error();
    return std::unique_ptr<TiffSource>(std::move(s));
}

namespace detail {
std::vector<std::unique_ptr<ImageSource>> openSiblingReaders(ImageSource& src, int extra) {
    if (auto* t = dynamic_cast<TiffSourceImpl*>(&src)) return t->openSiblings(extra);
    std::vector<std::unique_ptr<ImageSource>> readers;
    for (int i = 0; i < extra; ++i) {
        auto r = siblingOfDecoded(src);
        if (!r) break;
        readers.push_back(std::move(r));
    }
    return readers;
}
} // namespace detail

Result<IntegrityReport> checkTiffIntegrity(const std::filesystem::path& path) {
    IntegrityReport rep;
    std::error_code ec;
    const uint64_t fileSize = std::filesystem::file_size(path, ec);
    if (ec) return makeError(Errc::not_found, "File not found", pathToUtf8(path));
    detail::clearTiffError();
    TIFF* t = detail::tiffOpenPath(path, "rm");
    if (!t) {
        rep.ok = false;
        rep.problems.push_back("cannot open as TIFF: " + detail::lastTiffError());
        return rep;
    }
    const uint32_t n = TIFFIsTiled(t) ? TIFFNumberOfTiles(t) : TIFFNumberOfStrips(t);
    for (uint32_t i = 0; i < n; ++i) {
        int err = 0;
        const uint64_t off = TIFFGetStrileOffsetWithErr(t, i, &err);
        const uint64_t cnt = TIFFGetStrileByteCountWithErr(t, i, &err);
        if (err || off == 0 || off + cnt > fileSize) {
            rep.ok = false;
            rep.problems.push_back("data block " + std::to_string(i) + " lies outside the file (truncated?)");
            break;
        }
    }
    TIFFClose(t);
    if (!rep.ok) return rep;
    auto src = openTiff(path, {});
    if (!src) {
        rep.ok = false;
        rep.problems.push_back(src.error().message + ": " + src.error().detail);
        return rep;
    }
    const auto& inf = (*src)->info();
    std::vector<uint8_t> row(inf.rowBytes());
    for (int64_t y : {int64_t{0}, inf.height - 1}) {
        auto st = (*src)->readRows(y, 1, 0, inf.width, row.data(), row.size());
        if (!st) {
            rep.ok = false;
            rep.problems.push_back("row " + std::to_string(y) + ": " + st.error().message + " " +
                                   st.error().detail);
        }
    }
    return rep;
}

} // namespace fk
