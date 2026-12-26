// Export pipeline (RFC-0005): geometry → read → (resample) → (colour once) → (depth) → sink → verify.
#include "fk/export.hpp"

#include "fk/glare.hpp"
#include "fk/hash.hpp"
#include "fk/util.hpp"
#include "output_stage.hpp"
#include "pixel_ops.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>

namespace fk {
namespace {
constexpr const char* kGlareReason = "reflected light reduced";
}

const char* exportTargetName(ExportTarget t) {
    return t == ExportTarget::image_area ? "image_area" : "full_print";
}
const char* colorPolicyName(ColorPolicy::Kind k) {
    switch (k) {
    case ColorPolicy::keep:
        return "keep";
    case ColorPolicy::convert:
        return "convert";
    case ColorPolicy::assign:
        return "assign";
    case ColorPolicy::untagged:
        return "untagged";
    }
    return "keep";
}

std::string fileExtension(FileFormat f) {
    switch (f) {
    case FileFormat::tiff:
        return "tif";
    case FileFormat::png:
        return "png";
    case FileFormat::jpeg:
        return "jpg";
    case FileFormat::dng:
        return "dng";
    case FileFormat::webp: // read only (scans): never an export format
    case FileFormat::heic:
    case FileFormat::raw:
        break;
    }
    return "tif";
}

std::string exportStem(const std::string& scanPathUtf8) {
    std::string stem = pathToUtf8(pathFromUtf8(scanPathUtf8).stem());
    if (stem.size() <= kMaxExportStemBytes) return stem;
    size_t n = kMaxExportStemBytes;
    while (n > 0 && (static_cast<unsigned char>(stem[n]) & 0xC0) == 0x80) // never cut a UTF-8 sequence
        --n;
    stem.resize(n);
    return stem;
}

std::string itemLabel(int index) {
    char b[16];
    std::snprintf(b, sizeof(b), "P%02d", index);
    return b;
}

std::filesystem::path nextFreeVersionPath(const std::filesystem::path& dir, const std::string& base,
                                          const std::string& ext, int* versionOut) {
    for (int v = 1; v < 100000; ++v) {
        char suffix[16];
        std::snprintf(suffix, sizeof(suffix), "_v%03d", v);
        const auto p = dir / pathFromUtf8(base + suffix + "." + ext);
        std::error_code ec;
        if (!std::filesystem::exists(p, ec)) {
            if (versionOut) *versionOut = v;
            return p;
        }
    }
    return dir / pathFromUtf8(base + "_v" + randomToken(6) + "." + ext);
}

std::filesystem::path nextFreePath(const std::filesystem::path& dir, const std::string& base,
                                   const std::string& ext) {
    std::error_code ec;
    auto p = dir / pathFromUtf8(base + "." + ext);
    for (int i = 2; std::filesystem::exists(p, ec) && i < 100000; ++i)
        p = dir / pathFromUtf8(base + "-" + std::to_string(i) + "." + ext);
    return p;
}

Result<ExportPlan> planExport(const ImageSource& src, const ExportRequest& req) {
    auto plan = planExport(src.info(), req);
    if (!plan) return plan;
    const auto dir = req.output.parent_path().empty() ? std::filesystem::path(".") : req.output.parent_path();
    plan->freeBytes = freeDiskBytes(dir);
    if (!req.allowDepthReduction && plan->reducesDepth)
        return makeError(Errc::needs_confirmation, "This export would reduce 16-bit data to 8-bit",
                         "set allowDepthReduction after the user confirms");
    return plan;
}

Result<ExportPlan> planExport(const ImageInfo& in, const ExportRequest& req) {
    if (!isValid(req.region)) return makeError(Errc::invalid_argument, "The boundary is not a valid shape");
    ExportPlan plan;
    auto lay = detail::computeOutputLayout(in, req.write, true); // consent is checked by the caller
    if (!lay) return lay.error();
    plan.reducesDepth = lay->outBits < lay->srcBits;
    plan.notes = lay->notes;
    if (req.target == ExportTarget::image_area && req.region.kind == ShapeKind::ellipse && !lay->srcAlpha) {
        if (req.write.format == FileFormat::tiff || req.write.format == FileFormat::png) {
            plan.notes.push_back("round image area: transparent outside the circle");
            ++lay->outCh;
        } else if (req.write.format == FileFormat::jpeg) {
            plan.notes.push_back(
                "round image area: filled white outside the circle (JPEG has no transparency)");
        } else {
            plan.notes.push_back(
                "round image area: the corners keep the scanned frame (Linear DNG has no transparency)");
        }
    }
    plan.outChannels = lay->outCh;
    plan.outBits = lay->outBits;
    plan.geometry = computeExportGeometry(req.region, req.frame, req.mode, req.upright, req.standardSize,
                                          {in.width, in.height}, req.perspectiveAspect);
    if (plan.geometry.outSize.w <= 0 || plan.geometry.outSize.h <= 0 || plan.geometry.sourceRect.empty())
        return makeError(Errc::invalid_argument, "The boundary lies outside the scan");
    auto& r = plan.notExactReasons;
    if (req.mode == GeometryMode::straightened) r.push_back("resampled: straightened");
    if (req.mode == GeometryMode::standard_size) r.push_back("resampled: scaled to standard size");
    if (req.reduceGlareIn) r.push_back(kGlareReason);
    if (lay->outBits < lay->srcBits) r.push_back("bit depth reduced to 8-bit");
    if (req.color.kind == ColorPolicy::convert) r.push_back("colour converted to another profile");
    if (req.write.format == FileFormat::jpeg) r.push_back("lossy JPEG compression");
    if (req.write.format == FileFormat::dng) r.push_back("linearized for Linear DNG");
    plan.frameBitExact = r.empty();
    plan.interpolation = plan.geometry.resampled ? "Lanczos-3" : "none";
    WriteOptions w = req.write;
    w.bits = lay->outBits;
    plan.estimatedBytes = estimateOutputBytes(plan.geometry.outSize, lay->outCh, lay->outBits, w);
    const uint64_t region =
        static_cast<uint64_t>(plan.geometry.sourceRect.w) * plan.geometry.sourceRect.h * in.bytesPerPixel();
    const uint64_t band = static_cast<uint64_t>(plan.geometry.sourceRect.w) * 256 * in.bytesPerPixel() * 2;
    plan.estimatedPeakMemory =
        (req.mode == GeometryMode::pixel_crop && plan.geometry.upright == 0) ? band : region + band;
    switch (req.color.kind) {
    case ColorPolicy::keep:
        // F12: an untagged scan's assumed profile is what the output will carry
        plan.iccDescription = in.icc.empty() && in.iccDescription.empty() && !req.color.sourceIcc.empty()
                                  ? iccDescription(req.color.sourceIcc)
                                  : in.iccDescription;
        break;
    case ColorPolicy::untagged:
        break;
    default:
        plan.iccDescription = iccDescription(req.color.icc);
    }
    return plan;
}

namespace {
Result<ExportReport> exportOnce(ImageSource& src, const ExportRequest& req, const CancelToken& cancel,
                                const ProgressFn& progress) {
    const auto t0 = std::chrono::steady_clock::now();
    BufferAccounting::instance().resetPeak();
    const ImageInfo& in = src.info();
    if (!req.reviewed)
        return makeError(Errc::needs_review,
                         "This print has low detection confidence and must be reviewed first");
    auto planR = planExport(src, req);
    if (!planR) return planR.error();
    const ExportPlan& plan = *planR;
    if (plan.freeBytes > 0 && plan.estimatedBytes + plan.estimatedBytes / 10 > plan.freeBytes)
        return makeError(Errc::disk_full, "Not enough free disk space for this export",
                         "needed~" + std::to_string(plan.estimatedBytes) +
                             " free=" + std::to_string(plan.freeBytes));
    const ExportGeometry& g = plan.geometry;
    ExportReport rep;
    rep.resampled = g.resampled;
    rep.frameBitExact = plan.frameBitExact;
    rep.notExactReasons = plan.notExactReasons;
    rep.geometry = g;

    std::optional<GlareMap> glare;
    if (req.reduceGlareIn) {
        auto found = estimateGlare(src, *req.reduceGlareIn, req.glareMarks, cancel);
        if (!found) return found.error();
        glare = std::move(*found);
        if (!glare) {
            std::erase(rep.notExactReasons, kGlareReason);
            rep.frameBitExact = rep.notExactReasons.empty();
            const bool marked =
                std::any_of(req.glareMarks.places.begin(), req.glareMarks.places.end(),
                            [&](const Ellipse& e) { return contains(*req.reduceGlareIn, e.c); });
            rep.notes.push_back(marked ? "no reflected light at the marked places"
                                       : "no reflected light found");
        }
    }
    const double glareCurve = glare ? glareGamma(in) : 1.0;

    detail::OutputStage out;
    detail::OutputStage::Params op;
    op.srcInfo = &in;
    op.srcMeta = &src.metadata();
    op.write = req.write;
    op.color = req.color;
    op.privacy = req.privacy;
    op.ids = req.ids;
    op.output = req.output;
    op.outSize = g.outSize;
    op.dpiScale = g.scale;
    op.allowDepthReduction = req.allowDepthReduction;
    if (req.target == ExportTarget::image_area && req.region.kind == ShapeKind::ellipse) {
        op.clip = req.region.ellipse;
        op.outToScan = g.outToScan;
        op.outPerScanPx = g.scale > 0 ? g.scale : 1.0;
    }
    FK_TRY(out.open(op, rep));

    const size_t srcPx = in.bytesPerPixel();
    constexpr int64_t kBand = 128;
    auto workBand =
        AccountedBuffer::allocate(MemCategory::band, srcPx * static_cast<size_t>(g.outSize.w) * kBand);
    if (!workBand) return workBand.error();
    const size_t workRow = srcPx * static_cast<size_t>(g.outSize.w);
    auto fail = [&](Error e) -> Error {
        out.abort();
        return e;
    };

    const RectI& R = g.sourceRect;
    if (!g.resampled && g.upright == 0) {
        // (a) streamed pixel crop: memory = one band
        for (int64_t y = 0; y < R.h; y += kBand) {
            if (cancel.cancelled()) return fail(cancelledError());
            const int64_t n = std::min(kBand, R.h - y);
            auto st = src.readRows(R.y + y, n, R.x, R.w, workBand->data(), workRow);
            if (!st) return fail(st.error());
            if (glare)
                detail::parallelFor(n, [&](int64_t r) {
                    reduceGlare(*glare, glareCurve, g.outToScan, y + r,
                                workBand->data() + static_cast<size_t>(r) * workRow, R.w, in.channels,
                                in.bitsPerSample);
                });
            auto e = out.writeRows(workBand->data(), n, workRow);
            if (!e) return fail(e.error());
            report(progress, 0.9 * static_cast<double>(y + n) / R.h, "export");
        }
    } else {
        // (b) lossless 90° permutation or (c) Lanczos-3 resampling from a buffered region
        AccountedBuffer region;
        auto st = detail::loadRegion(src, R, region, cancel, progress, 0.0, 0.4);
        if (!st) return fail(st.error());
        const size_t regionRow = srcPx * static_cast<size_t>(R.w);
        const double kscale = std::max(1.0, 1.0 / g.scale);
        const int ch = in.channels, bits = in.bitsPerSample;
        const detail::Lanczos3 kernel(kscale);
        for (int64_t v0 = 0; v0 < g.outSize.h; v0 += kBand) {
            if (cancel.cancelled()) return fail(cancelledError());
            const int64_t n = std::min(kBand, g.outSize.h - v0);
            detail::parallelFor(n, [&](int64_t r) {
                const int64_t v = v0 + r;
                uint8_t* row = workBand->data() + static_cast<size_t>(r) * workRow;
                for (int64_t u = 0; u < g.outSize.w; ++u) {
                    const Vec2 p = g.outToScan.apply({u + 0.5, v + 0.5});
                    if (!g.resampled) {
                        const int64_t sx =
                            std::clamp<int64_t>(static_cast<int64_t>(std::floor(p.x)) - R.x, 0, R.w - 1);
                        const int64_t sy =
                            std::clamp<int64_t>(static_cast<int64_t>(std::floor(p.y)) - R.y, 0, R.h - 1);
                        std::memcpy(row + u * srcPx, region.data() + sy * regionRow + sx * srcPx, srcPx);
                    } else {
                        float vals[4];
                        kernel.sample(region.data(), R.w, R.h, ch, bits, p.x - R.x, p.y - R.y, vals);
                        for (int c = 0; c < ch; ++c)
                            detail::storeSample(row + u * srcPx + c * (bits / 8), bits, vals[c]);
                    }
                }
                if (glare) reduceGlare(*glare, glareCurve, g.outToScan, v, row, g.outSize.w, ch, bits);
            });
            auto e = out.writeRows(workBand->data(), n, workRow);
            if (!e) return fail(e.error());
            report(progress, 0.4 + 0.5 * static_cast<double>(v0 + n) / g.outSize.h, "export");
        }
    }
    FK_TRY(out.finish(req.verify, cancel, rep));
    rep.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    rep.peakAccountedBytes = BufferAccounting::instance().peak();
    report(progress, 1.0, "export");
    return rep;
}
} // namespace

Result<ExportReport> exportRegion(ImageSource& src, const ExportRequest& req, const CancelToken& cancel,
                                  const ProgressFn& progress) {
    return detail::withNextVersionOnCollision(req, [&](const ExportRequest& r) {
        return detail::errorsInsteadOfExceptions([&] { return exportOnce(src, r, cancel, progress); });
    });
}

namespace detail {
std::optional<std::pair<std::filesystem::path, int>>
nextVersionAfterCollision(const std::filesystem::path& out, int version) {
    const std::string stem = pathToUtf8(out.stem());
    const size_t at = stem.rfind("_v");
    if (version <= 0 || at == std::string::npos || at == 0) return std::nullopt;
    const std::string digits = stem.substr(at + 2);
    if (digits.size() < 3 || digits.size() > 6 ||
        !std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; }))
        return std::nullopt;
    if (std::stoi(digits) != version) return std::nullopt;
    std::string ext = pathToUtf8(out.extension());
    if (!ext.empty() && ext.front() == '.') ext.erase(ext.begin());
    int next = 0;
    auto p = nextFreeVersionPath(out.parent_path(), stem.substr(0, at), ext, &next);
    if (next <= 0) return std::nullopt;
    return std::make_pair(std::move(p), next);
}
} // namespace detail

} // namespace fk
