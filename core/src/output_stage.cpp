#include "output_stage.hpp"

#include "fk/util.hpp"
#include "sink_base.hpp"
#include "tiff_util.hpp"

#include <tiffio.h>

namespace fk::detail {

Result<OutputLayout> computeOutputLayout(const ImageInfo& in, const WriteOptions& write,
                                         const ColorPolicy& color, bool allowDepthReduction) {
    OutputLayout l;
    l.srcCh = in.channels;
    l.srcBits = in.bitsPerSample;
    l.srcAlpha = in.hasAlpha;
    l.outCh = in.channels;
    l.outBits = write.bits > 0 ? write.bits : in.bitsPerSample;
    if (in.extraChannelLeftOut) l.notes.push_back("extra channel left out (not transparency)");
    if (color.kind == ColorPolicy::convert && write.format != FileFormat::dng &&
        in.channels - (in.hasAlpha ? 1 : 0) == 1) {
        if (auto target = Profile::fromIcc(color.icc); target && target->isRgb()) l.outCh += 2;
    }
    if (write.format == FileFormat::jpeg) {
        l.outBits = 8;
        if (in.hasAlpha) {
            --l.outCh;
            l.notes.push_back("alpha channel dropped (JPEG has no alpha)");
        }
    }
    if (write.format == FileFormat::dng) {
        if (in.photometric != Photometric::rgb)
            return makeError(Errc::unsupported_format, "Linear DNG export needs an RGB scan");
        l.outCh = 3;
        l.outBits = 16;
        if (in.hasAlpha) l.notes.push_back("alpha channel dropped (Linear DNG)");
    }
    if (l.outBits != 8 && l.outBits != 16)
        return makeError(Errc::invalid_argument, "Output bit depth must be 8 or 16");
    if (l.outBits < l.srcBits && !allowDepthReduction)
        return makeError(Errc::needs_confirmation, "This export would reduce 16-bit data to 8-bit",
                         "set allowDepthReduction after the user confirms");
    return l;
}

const char* roundAreaNote(FileFormat f) {
    if (f == FileFormat::tiff || f == FileFormat::png)
        return "round image area: transparent outside the circle";
    if (f == FileFormat::jpeg)
        return "round image area: filled white outside the circle (JPEG has no transparency)";
    return "round image area: the corners keep the scanned frame (Linear DNG has no transparency)";
}

namespace {

Status verifyOutput(const std::filesystem::path& p, const ExportReport& rep, const WriteOptions& w,
                    const std::string& expectedPixelHash) {
    if (w.format == FileFormat::dng) {
        TIFF* t = tiffOpenPath(p, "rm");
        if (!t) return makeError(Errc::internal, "Verification failed: DNG cannot be reopened");
        uint32_t wd = 0, ht = 0;
        uint16_t spp = 0, bps = 0, photo = 0;
        TIFFGetField(t, TIFFTAG_IMAGEWIDTH, &wd);
        TIFFGetField(t, TIFFTAG_IMAGELENGTH, &ht);
        TIFFGetFieldDefaulted(t, TIFFTAG_SAMPLESPERPIXEL, &spp);
        TIFFGetFieldDefaulted(t, TIFFTAG_BITSPERSAMPLE, &bps);
        TIFFGetField(t, TIFFTAG_PHOTOMETRIC, &photo);
        uint8_t* ver = nullptr;
        const bool hasVer = TIFFGetField(t, TIFFTAG_DNGVERSION, &ver) && ver;
        TIFFClose(t);
        if (wd != rep.size.w || ht != rep.size.h || spp != 3 || bps != 16 || photo != 34892 || !hasVer)
            return makeError(Errc::internal, "Verification failed: DNG structure is not as written");
        return {};
    }
    ImageInfo ii;
    if (w.format == FileFormat::tiff) {
        auto src = openTiff(p);
        if (!src)
            return makeError(Errc::internal, "Verification failed: output cannot be reopened",
                             src.error().message);
        ii = (*src)->info();
        if (ii.width != rep.size.w || ii.height != rep.size.h || ii.bitsPerSample != rep.bits ||
            ii.channels != rep.channels)
            return makeError(Errc::internal, "Verification failed: size or depth differs");
        if (ii.icc != w.icc) return makeError(Errc::internal, "Verification failed: ICC profile differs");
        if (w.dpiX > 0 && std::abs(ii.dpiX - w.dpiX) > 0.01 * w.dpiX)
            return makeError(Errc::internal, "Verification failed: resolution differs");
        Sha256 h;
        std::vector<uint8_t> row(ii.rowBytes());
        for (int64_t y = 0; y < ii.height; ++y) {
            FK_TRY((*src)->readRows(y, 1, 0, ii.width, row.data(), row.size()));
            h.update(row.data(), row.size());
        }
        if (h.finishHex() != expectedPixelHash)
            return makeError(Errc::internal, "Verification failed: pixel data differs");
        return {};
    }
    MetadataSet meta;
    auto img = readImageFile(p, &ii, &meta);
    if (!img)
        return makeError(Errc::internal, "Verification failed: output cannot be decoded",
                         img.error().message);
    if (ii.width != rep.size.w || ii.height != rep.size.h)
        return makeError(Errc::internal, "Verification failed: size differs");
    if (ii.icc != (w.format == FileFormat::png ? profileForPng(w.icc, rep.channels) : w.icc))
        return makeError(Errc::internal, "Verification failed: ICC profile differs");
    if (w.format == FileFormat::png) {
        if (ii.bitsPerSample != rep.bits || ii.channels != rep.channels)
            return makeError(Errc::internal, "Verification failed: depth differs");
        Sha256 h;
        for (int64_t y = 0; y < img->height(); ++y)
            h.update(img->row(y), img->rowBytes());
        if (h.finishHex() != expectedPixelHash)
            return makeError(Errc::internal, "Verification failed: pixel data differs");
    }
    return {};
}

} // namespace

OutputStage::~OutputStage() {
    if (open_) abort();
}

Status OutputStage::open(const Params& p, ExportReport& rep) {
    const ImageInfo& in = *p.srcInfo;
    auto lay = computeOutputLayout(in, p.write, p.color, p.allowDepthReduction);
    if (!lay) return lay.error();
    lay_ = *lay;
    size_ = p.outSize;
    w_ = p.write;
    w_.bits = lay_.outBits;
    w_.meta = applyPrivacy(*p.srcMeta, p.privacy);
    w_.xmp = buildXmp(p.ids, &w_.meta);
    if (in.dpiX > 0) {
        w_.dpiX = in.dpiX * p.dpiScale;
        w_.dpiY = in.dpiY * p.dpiScale;
        if (p.quarterTurns % 2 != 0) std::swap(w_.dpiX, w_.dpiY);
    }
    std::optional<Transform> xf;
    // F12: an untagged scan is read with the profile the user gave it (or the default); a tagged one with
    // its own
    const std::vector<uint8_t>& srcIcc = in.icc.empty() ? p.color.sourceIcc : in.icc;
    if (p.write.format == FileFormat::dng) {
        if (srcIcc.empty())
            return makeError(Errc::color_profile,
                             "Linear DNG export needs a scan with an ICC profile (assign one first)");
        auto sp = Profile::fromIcc(srcIcc);
        if (!sp) return sp.error();
        auto lin = Profile::linearized(*sp);
        if (!lin) return lin.error();
        auto t = Transform::create(*sp, {3, lay_.srcBits, false}, *lin, {3, 16, false},
                                   Intent::relative_colorimetric, false);
        if (!t) return t.error();
        xf = *t;
        std::array<double, 9> m{};
        sp->colorants(m);
        const Mat3 M{{m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8]}};
        auto inv = M.inverse();
        if (!inv) return makeError(Errc::color_profile, "Profile colorants are singular");
        w_.dngColorMatrix.assign(inv->m.begin(), inv->m.end());
        w_.icc.clear();
    } else {
        switch (p.color.kind) {
        case ColorPolicy::keep:
            w_.icc = srcIcc; // an untagged scan's assumed profile is assigned to the output (F12)
            break;
        case ColorPolicy::untagged:
            w_.icc.clear();
            break;
        case ColorPolicy::assign:
            w_.icc = p.color.icc;
            break;
        case ColorPolicy::convert: {
            const int sColor = lay_.srcAlpha ? lay_.srcCh - 1 : lay_.srcCh;
            if (srcIcc.empty() && sColor != 1)
                return makeError(Errc::color_profile,
                                 "The scan has no ICC profile; assign one before converting");
            // an untagged grey scan is read as it is displayed: grey, gamma 2.2
            auto sp = srcIcc.empty() ? Result<Profile>(Profile::gray22()) : Profile::fromIcc(srcIcc);
            if (!sp) return sp.error();
            auto dp = Profile::fromIcc(p.color.icc);
            if (!dp) return dp.error();
            const bool outAlpha = lay_.outCh == 2 || lay_.outCh == 4;
            auto t = Transform::create(
                *sp, {sColor, lay_.srcBits, lay_.srcAlpha && outAlpha}, *dp,
                {outAlpha ? lay_.outCh - 1 : lay_.outCh, lay_.outBits, lay_.srcAlpha && outAlpha},
                p.color.intent, p.color.bpc);
            if (!t) return t.error();
            xf = *t;
            w_.icc = p.color.icc;
            break;
        }
        }
    }
    // UX-02: round image area — what happens outside the circle is decided here and stated in the report
    convCh_ = lay_.outCh;
    const bool keepsAlpha = lay_.srcAlpha && (lay_.outCh == 2 || lay_.outCh == 4);
    colorCh_ = keepsAlpha ? convCh_ - 1 : convCh_;
    if (p.clip) {
        ellipse_ = p.clip;
        outToScan_ = p.outToScan;
        outPerScanPx_ = p.outPerScanPx;
        if (p.write.format == FileFormat::tiff || p.write.format == FileFormat::png) {
            clip_ = Clip::alpha;
            lay_.outCh = colorCh_ + 1; // the scan's own transparency, if any, is multiplied by the circle
            w_.hasAlpha = true;
        } else if (p.write.format == FileFormat::jpeg) {
            clip_ = Clip::white;
        }
        lay_.notes.push_back(roundAreaNote(p.write.format));
    }
    if (p.write.format == FileFormat::png && !w_.icc.empty() && profileForPng(w_.icc, lay_.outCh).empty()) {
        w_.icc.clear();
        lay_.notes.push_back("damaged colour profile left out (PNG cannot carry it)");
    }
    rep.output = p.output;
    rep.size = p.outSize;
    rep.bits = lay_.outBits;
    rep.channels = lay_.outCh;
    rep.format = p.write.format;
    rep.notes.insert(rep.notes.end(), lay_.notes.begin(), lay_.notes.end());
    rep.iccDescription = iccDescription(w_.icc);
    rep.iccSha256 = w_.icc.empty() ? std::string() : sha256Hex(w_.icc.data(), w_.icc.size());
    rep.dpiX = w_.dpiX;
    rep.dpiY = w_.dpiY;
    FK_TRY(conv_.init(lay_.srcCh, lay_.srcBits, convCh_, lay_.outBits, xf, lay_.srcAlpha));
    if (clip_ != Clip::none) {
        auto cr = AccountedBuffer::allocate(MemCategory::band,
                                            static_cast<size_t>(p.outSize.w) * convCh_ * (lay_.outBits / 8));
        if (!cr) return cr.error();
        colorRow_ = std::move(cr.value());
    }
    auto sink = createSink(p.output, w_);
    if (!sink) return sink.error();
    sink_ = std::move(*sink);
    FK_TRY(sink_->begin(p.outSize, lay_.outCh, lay_.outBits));
    auto row = AccountedBuffer::allocate(MemCategory::band,
                                         static_cast<size_t>(p.outSize.w) * lay_.outCh * (lay_.outBits / 8));
    if (!row) return row.error();
    outRow_ = std::move(row.value());
    sig_ = std::make_unique<SignatureAccumulator>(p.outSize.w, p.outSize.h);
    open_ = true;
    return {};
}

namespace {
/// Coverage of output pixel (u, v) by the ellipse: 1 inside, 0 outside, a one-pixel ramp across the edge.
double ellipseCoverage(const Ellipse& e, const Mat3& outToScan, double outPerScanPx, double u, double v) {
    const Vec2 p = outToScan.apply({u + 0.5, v + 0.5});
    const double c = std::cos(e.angleRad), s = std::sin(e.angleRad);
    const double dx = p.x - e.c.x, dy = p.y - e.c.y;
    const double x = c * dx + s * dy, y = -s * dx + c * dy;
    if (e.rx <= 0 || e.ry <= 0) return 0;
    const double q = std::sqrt((x * x) / (e.rx * e.rx) + (y * y) / (e.ry * e.ry));
    const double distScan = (q - 1.0) * std::min(e.rx, e.ry); // signed, ≈ scan px outside the edge
    return std::clamp(0.5 - distScan * outPerScanPx, 0.0, 1.0);
}
} // namespace

Status OutputStage::writeRows(const uint8_t* rows, int64_t n, size_t stride) {
    for (int64_t r = 0; r < n; ++r) {
        if (clip_ != Clip::none) {
            conv_.convert(rows + static_cast<size_t>(r) * stride, colorRow_.data(), size_.w);
            const int bs = lay_.outBits / 8;
            const double maxV = lay_.outBits == 8 ? 255.0 : 65535.0;
            for (int64_t u = 0; u < size_.w; ++u) {
                const double cov = ellipseCoverage(*ellipse_, outToScan_, outPerScanPx_,
                                                   static_cast<double>(u), static_cast<double>(y_));
                const uint8_t* in = colorRow_.data() + static_cast<size_t>(u) * convCh_ * bs;
                uint8_t* out = outRow_.data() + static_cast<size_t>(u) * lay_.outCh * bs;
                for (int c = 0; c < colorCh_; ++c) {
                    double v =
                        bs == 1 ? in[c] : static_cast<double>(reinterpret_cast<const uint16_t*>(in)[c]);
                    if (clip_ == Clip::white) v = v * cov + maxV * (1.0 - cov);
                    if (bs == 1)
                        out[c] = static_cast<uint8_t>(std::lround(v));
                    else
                        reinterpret_cast<uint16_t*>(out)[c] = static_cast<uint16_t>(std::lround(v));
                }
                if (clip_ == Clip::alpha) {
                    double own = maxV; // the scan's own transparency
                    if (convCh_ > colorCh_)
                        own = bs == 1 ? in[colorCh_] : reinterpret_cast<const uint16_t*>(in)[colorCh_];
                    const double a = std::round(cov * own);
                    if (bs == 1)
                        out[colorCh_] = static_cast<uint8_t>(a);
                    else
                        reinterpret_cast<uint16_t*>(out)[colorCh_] = static_cast<uint16_t>(a);
                }
            }
        } else {
            conv_.convert(rows + static_cast<size_t>(r) * stride, outRow_.data(), size_.w);
        }
        hash_.update(outRow_.data(), outRow_.size());
        sig_->addRows(y_, 1, outRow_.data(), outRow_.size(), lay_.outCh, lay_.outBits);
        FK_TRY(sink_->writeRows(outRow_.data(), 1, outRow_.size()));
        ++y_;
    }
    return {};
}

Status OutputStage::finish(bool verify, const CancelToken& cancel, ExportReport& rep) {
    // the last moment to stop: from here on the file is in place and the export is done
    if (cancel.cancelled()) {
        abort();
        return cancelledError();
    }
    FK_TRY(sink_->finish());
    open_ = false;
    rep.pixelSha256 = hash_.finishHex();
    rep.signature = sig_->finish();
    if (verify) {
        auto v = verifyOutput(rep.output, rep, w_, rep.pixelSha256);
        if (!v) {
            std::error_code ec;
            std::filesystem::remove(rep.output, ec);
            return v.error();
        }
    }
    auto fh = sha256File(rep.output);
    if (!fh) {
        std::error_code ec;
        std::filesystem::remove(rep.output, ec); // a file nobody knows of is not left behind
        return fh.error();
    }
    rep.sha256 = *fh;
    return {};
}

void OutputStage::abort() {
    if (sink_) sink_->abort();
    open_ = false;
}

} // namespace fk::detail
