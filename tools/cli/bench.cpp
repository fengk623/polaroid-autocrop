// fkcli bench — micro/macro measurements of core hot paths (PERFORMANCE-BUDGET.md, AGENTS §3.8).
// Every subcommand prints JSON with the timing and a digest of the result, so that a before/after pair of
// builds can be compared for speed *and* for identical output.
#include "cli_common.hpp"

#include "color_internal.hpp"
#include "decoded_share.hpp"
#include "fk/color.hpp"
#include "fk/detection.hpp"
#include "fk/export.hpp"
#include "fk/hash.hpp"
#include "fk/image_io.hpp"
#include "fk/memory.hpp"
#include "fk/util.hpp"
#include "parallel_read.hpp"
#include "pixel_ops.hpp"
#include "sha256_impl.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <thread>

namespace fkcli {
namespace {

using Clock = std::chrono::steady_clock;

double since(Clock::time_point t) {
    return std::chrono::duration<double>(Clock::now() - t).count();
}

int benchFail(const fk::Error& e) {
    std::cerr << "error [" << fk::errcName(e.code) << "]: " << e.message
              << (e.detail.empty() ? "" : " — " + e.detail) << "\n";
    return 1;
}

json machine() {
    return json{{"hardwareThreads", std::thread::hardware_concurrency()},
                {"decodeThreadsFor1GB", fk::detail::decodeThreadsFor(1ull << 30)},
                {"sha256Backend", fk::detail::sha256ActiveBackend().name}};
}

/// Best (minimum) of `repeat` runs: the least disturbed by other processes on a shared machine.
template <class F> double bestOf(int repeat, F&& f) {
    double best = 1e300;
    for (int i = 0; i < std::max(1, repeat); ++i) {
        const auto t = Clock::now();
        f();
        best = std::min(best, since(t));
    }
    return best;
}

int benchSha(const Args& a) {
    const auto path = fk::pathFromUtf8(a.positional.at(1));
    std::error_code ec;
    const double mb = static_cast<double>(std::filesystem::file_size(path, ec)) / 1048576.0;
    std::string digest;
    const double s = bestOf(static_cast<int>(a.num("repeat", 3)), [&] {
        auto r = fk::sha256File(path);
        digest = r ? *r : "error";
    });
    std::cout << json{{"bench", "sha"},
                      {"file", fk::pathToUtf8(path)},
                      {"MB", mb},
                      {"seconds", s},
                      {"MBps", mb / s},
                      {"sha256", digest},
                      {"machine", machine()}}
                     .dump(2)
              << "\n";
    return 0;
}

int benchProxy(const Args& a) {
    auto src = fk::openScan(fk::pathFromUtf8(a.positional.at(1)));
    if (!src) return benchFail(src.error());
    const std::string accessPath = fk::tiffAccessPathName((*src)->accessPath());
    // closed before the timing: a second source of an open PNG, JPEG or raw file takes its pixels (U076),
    // and this benchmark times the decode
    src->reset();
    fk::CancelToken c;
    fk::Proxy p;
    const double s = bestOf(static_cast<int>(a.num("repeat", 3)), [&] {
        auto src2 = fk::openScan(fk::pathFromUtf8(a.positional.at(1)));
        auto r = fk::buildProxy(**src2, 3000, c, {});
        if (r) p = std::move(*r);
    });
    std::cout << json{{"bench", "proxy"},
                      {"accessPath", accessPath},
                      {"proxy", {p.width, p.height, p.scale}},
                      {"seconds", s},
                      {"proxySha256", fk::sha256Hex(p.rgb.data(), p.rgb.size() * sizeof(float))},
                      {"memory",
                       {{"accountedPeakMB", fk::currentMemoryStats().accountedPeakBytes / 1048576.0}}},
                      {"machine", machine()}}
                     .dump(2)
              << "\n";
    return 0;
}

/// U076: the time to open a scan, to open it again while the first source is open, and again after both
/// are closed; and how many decodes that took.
int benchReopen(const Args& a) {
    const auto path = fk::pathFromUtf8(a.positional.at(1));
    const auto timed = [&](std::unique_ptr<fk::TiffSource>& out) {
        const auto t0 = std::chrono::steady_clock::now();
        auto s = fk::openScan(path);
        if (s) out = std::move(*s);
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    };
    const auto before = fk::detail::decodedShareStats();
    std::unique_ptr<fk::TiffSource> first, second, third;
    const double tFirst = timed(first);
    if (!first) return benchFail(fk::openScan(path).error());
    const uint64_t heldOne = fk::BufferAccounting::instance().current();
    const double tSecond = timed(second);
    const uint64_t heldTwo = fk::BufferAccounting::instance().current();
    first.reset();
    second.reset();
    const uint64_t heldNone = fk::BufferAccounting::instance().current();
    const double tThird = timed(third);
    const auto after = fk::detail::decodedShareStats();
    std::cout << json{{"bench", "reopen"},
                      {"firstOpenSeconds", tFirst},
                      {"secondOpenWhileOpenSeconds", tSecond},
                      {"openAfterCloseSeconds", tThird},
                      {"decodes", after.decodes - before.decodes},
                      {"shared", after.shared - before.shared},
                      {"accountedMB",
                       {{"oneSource", heldOne / 1048576.0},
                        {"twoSources", heldTwo / 1048576.0},
                        {"closed", heldNone / 1048576.0}}},
                      {"memory", {{"peakRssMB", fk::currentMemoryStats().peakResidentBytes / 1048576.0}}},
                      {"machine", machine()}}
                     .dump(2)
              << "\n";
    return 0;
}

/// proxy → stage A only → stage A + B; stage B ≈ full − stage A.
int benchDetect(const Args& a) {
    const auto path = fk::pathFromUtf8(a.positional.at(1));
    fk::CancelToken c;
    const int expected = static_cast<int>(a.num("expected", 4));
    const int repeat = static_cast<int>(a.num("repeat", 1));
    fk::Proxy proxy;
    const double tProxy = bestOf(repeat, [&] {
        auto s = fk::openScan(path);
        auto r = fk::buildProxy(**s, 3000, c, {});
        if (r) proxy = std::move(*r);
    });
    auto run = [&](bool refine, fk::DetectionResult& out) {
        return bestOf(repeat, [&] {
            auto s = fk::openScan(path);
            fk::DetectParams params;
            params.expectedCount = expected;
            params.refine = refine;
            auto r = fk::detectPrints(**s, proxy, params, c, {});
            if (r) out = std::move(*r);
        });
    };
    fk::DetectionResult a0, a1;
    const double tA = run(false, a0);
    const double tAB = run(true, a1);
    json res = detectionToJson(a1);
    res.erase("secondsDetect"); // timings differ per run; the digest covers the detection itself
    res.erase("secondsRefine");
    const std::string items = res.dump();
    std::cout << json{{"bench", "detect"},
                      {"proxySeconds", tProxy},
                      {"stageASeconds", tA},
                      {"stageABSeconds", tAB},
                      {"stageBSeconds", tAB - tA},
                      {"secondsDetect", a1.secondsDetect},
                      {"secondsRefine", a1.secondsRefine},
                      {"detectSeconds", tProxy + tAB},
                      {"items", a1.items.size()},
                      {"resultSha256", fk::sha256Hex(items.data(), items.size())},
                      {"proxySha256", fk::sha256Hex(proxy.rgb.data(), proxy.rgb.size() * sizeof(float))},
                      {"memory",
                       {{"accountedPeakMB", fk::currentMemoryStats().accountedPeakBytes / 1048576.0},
                        {"peakResidentMB", fk::currentMemoryStats().peakResidentBytes / 1048576.0}}},
                      {"machine", machine()}}
                     .dump(2)
              << "\n";
    return 0;
}

fk::Result<fk::DetectionResult> detectOnce(const std::filesystem::path& path, int expected) {
    auto s = fk::openScan(path);
    if (!s) return s.error();
    fk::CancelToken c;
    auto p = fk::buildProxy(**s, 3000, c, {});
    if (!p) return p.error();
    fk::DetectParams params;
    params.expectedCount = expected;
    return fk::detectPrints(**s, *p, params, c, {});
}

/// detail::loadRegion of every print's outer bounding box (the read step of export and composite).
int benchRegion(const Args& a) {
    const auto path = fk::pathFromUtf8(a.positional.at(1));
    auto det = detectOnce(path, static_cast<int>(a.num("expected", 4)));
    if (!det) return benchFail(det.error());
    auto info = fk::openScan(path);
    if (!info) return benchFail(info.error());
    const fk::SizeI size{(*info)->info().width, (*info)->info().height};
    info->reset(); // closed before the timing, as in benchProxy (U076)
    json rows = json::array();
    double total = 0;
    for (const auto& it : det->items) {
        const fk::RectI r = fk::boundingRect(it.outer, size);
        std::string digest;
        const double s = bestOf(static_cast<int>(a.num("repeat", 2)), [&] {
            auto src = fk::openScan(path);
            fk::AccountedBuffer buf;
            fk::CancelToken c;
            auto st = fk::detail::loadRegion(**src, r, buf, c, {}, 0, 1);
            digest = st ? fk::sha256Hex(buf.data(), buf.size()) : "error";
        });
        total += s;
        rows.push_back({{"rect", {r.x, r.y, r.w, r.h}}, {"seconds", s}, {"sha256", digest}});
    }
    std::cout << json{{"bench", "region"}, {"regions", rows}, {"totalSeconds", total}, {"machine", machine()}}
                     .dump(2)
              << "\n";
    return 0;
}

/// Straightened export of every print (Lanczos-3 resampling + encode), uncompressed 16-bit TIFF.
int benchStraighten(const Args& a) {
    const auto path = fk::pathFromUtf8(a.positional.at(1));
    auto det = detectOnce(path, static_cast<int>(a.num("expected", 4)));
    if (!det) return benchFail(det.error());
    auto src = fk::openScan(path);
    if (!src) return benchFail(src.error());
    const auto dir = fk::pathFromUtf8(a.get("out-dir", "."));
    std::filesystem::create_directories(dir);
    const bool keep = a.has("keep");
    json rows = json::array();
    double total = 0;
    int idx = 0;
    for (const auto& it : det->items) {
        ++idx;
        fk::ExportRequest r;
        r.target = fk::ExportTarget::full_print;
        r.region = it.outer;
        r.frame = it.outer.quad;
        r.mode = fk::GeometryMode::straightened;
        r.write.format = fk::FileFormat::tiff;
        r.write.bits = 0;
        r.write.compression = fk::Compression::none;
        r.output = dir / ("straight_" + std::to_string(idx) + ".tif");
        std::error_code ec;
        std::filesystem::remove(r.output, ec);
        const auto t = Clock::now();
        auto rep = fk::exportRegion(**src, r, {}, {});
        const double s = since(t);
        if (!rep) return benchFail(rep.error());
        total += s;
        rows.push_back({{"size", {rep->size.w, rep->size.h}},
                        {"seconds", s},
                        {"reportSeconds", rep->seconds},
                        {"pixelSha256", rep->pixelSha256}});
        if (!keep) std::filesystem::remove(r.output, ec);
    }
    std::cout << json{{"bench", "straighten"},
                      {"exports", rows},
                      {"totalSeconds", total},
                      {"machine", machine()}}
                     .dump(2)
              << "\n";
    return 0;
}

/// Max |a − b| per sample between two images of the same size/layout (TIFF/PNG/JPEG).
int benchDiff(const Args& a) {
    fk::ImageInfo ia, ib;
    auto A = fk::readImageFile(fk::pathFromUtf8(a.positional.at(1)), &ia);
    if (!A) return benchFail(A.error());
    auto B = fk::readImageFile(fk::pathFromUtf8(a.positional.at(2)), &ib);
    if (!B) return benchFail(B.error());
    if (A->width() != B->width() || A->height() != B->height() || A->channels() != B->channels() ||
        A->bits() != B->bits()) {
        std::cout << json{{"bench", "diff"}, {"sameLayout", false}}.dump(2) << "\n";
        return 1;
    }
    int maxd = 0;
    uint64_t differing = 0, total = 0;
    const int bs = A->bits() / 8;
    for (int64_t y = 0; y < A->height(); ++y) {
        const uint8_t* ra = A->row(y);
        const uint8_t* rb = B->row(y);
        const int64_t n = A->width() * A->channels();
        for (int64_t i = 0; i < n; ++i) {
            int va, vb;
            if (bs == 1) {
                va = ra[i];
                vb = rb[i];
            } else {
                uint16_t ta, tb;
                std::memcpy(&ta, ra + i * 2, 2);
                std::memcpy(&tb, rb + i * 2, 2);
                va = ta;
                vb = tb;
            }
            const int d = std::abs(va - vb);
            maxd = std::max(maxd, d);
            differing += d != 0;
            ++total;
        }
    }
    std::cout << json{{"bench", "diff"},
                      {"sameLayout", true},
                      {"bits", A->bits()},
                      {"maxAbsDiff", maxd},
                      {"differingSamples", differing},
                      {"samples", total}}
                     .dump(2)
              << "\n";
    return 0;
}

/// Display conversion: a 4096×2048 16-bit region of the scan → 8-bit RGB in a wide-gamut display profile
/// (Adobe RGB stands in for a wide-gamut monitor), plus the proxy (float) → 8-bit.
int benchDisplay(const Args& a) {
    const auto path = fk::pathFromUtf8(a.positional.at(1));
    auto src = fk::openScan(path);
    if (!src) return benchFail(src.error());
    const fk::ImageInfo& info = (*src)->info();
    if (info.channels != 3) return benchFail(fk::makeError(fk::Errc::invalid_argument, "RGB scan needed"));
    const int64_t w = std::min<int64_t>(4096, info.width), h = std::min<int64_t>(2048, info.height);
    std::vector<uint8_t> in(static_cast<size_t>(w * h) * info.bytesPerPixel());
    auto st = (*src)->readRows(0, h, 0, w, in.data(), static_cast<size_t>(w) * info.bytesPerPixel());
    if (!st) return benchFail(st.error());
    auto sp =
        info.icc.empty() ? fk::Result<fk::Profile>(fk::Profile::sRGB()) : fk::Profile::fromIcc(info.icc);
    if (!sp) return benchFail(sp.error());
    const fk::Profile dp = fk::Profile::adobeRGB1998();
    const auto tc = Clock::now();
    auto t16 = fk::Transform::create(*sp, {3, info.bitsPerSample, false}, dp, {3, 8, false},
                                     fk::Intent::relative_colorimetric, true);
    const double createSeconds = since(tc);
    if (!t16) return benchFail(t16.error());
    std::vector<uint8_t> out(static_cast<size_t>(w * h) * 3);
    const int repeat = static_cast<int>(a.num("repeat", 3));
    const double s16 = bestOf(repeat, [&] { t16->apply(in.data(), out.data(), static_cast<size_t>(w * h)); });
    const std::string d16 = fk::sha256Hex(out.data(), out.size());
    // proxy-sized float buffer (5 Mpx) → 8-bit
    const size_t pn = 2500 * 2000;
    std::vector<float> pf(pn * 3);
    for (size_t i = 0; i < pf.size(); ++i)
        pf[i] = static_cast<float>((i * 2654435761u) % 65536) / 65535.0f;
    auto tf = fk::Transform::create(*sp, {3, 32, false}, dp, {3, 8, false}, fk::Intent::relative_colorimetric,
                                    true);
    if (!tf) return benchFail(tf.error());
    std::vector<uint8_t> pout(pn * 3);
    const double sf = bestOf(repeat, [&] { tf->apply(pf.data(), pout.data(), pn); });
    std::cout << json{{"bench", "display"},
                      {"createSeconds", createSeconds},
                      {"fastPath", fk::detail::usesFastPath(*t16)},
                      {"region16Mpx", w * h / 1e6},
                      {"region16Seconds", s16},
                      {"region16MpxPerS", w * h / 1e6 / s16},
                      {"region16Sha256", d16},
                      {"proxyFloatMpx", pn / 1e6},
                      {"proxyFloatSeconds", sf},
                      {"proxyFloatMpxPerS", pn / 1e6 / sf},
                      {"proxyFloatSha256", fk::sha256Hex(pout.data(), pout.size())},
                      {"machine", machine()}}
                     .dump(2)
              << "\n";
    return 0;
}

} // namespace

int cmdBench(const Args& a) {
    if (a.positional.size() < 2) {
        std::cerr << "fkcli bench sha|proxy|reopen|detect|region|straighten|display <file> [--repeat N] "
                     "[--threads N]\n"
                     "      [--sha portable|x86-sha-ni|armv8-sha2] [--reference-color]\n"
                     "fkcli bench diff <a> <b>\n";
        return 2;
    }
    const std::string what = a.positional[0];
    // --threads N: decode workers (perf audit #4); --sha portable|x86-sha-ni|armv8-sha2;
    // --reference-color: unoptimised colour transforms (the pre-change behaviour of 8-bit outputs)
    if (a.has("threads")) fk::detail::setDecodeThreads(static_cast<int>(a.num("threads", 0)));
    if (a.has("sha") && !fk::detail::sha256ForceBackend(a.get("sha").c_str())) {
        std::cerr << "SHA-256 back end not available here: " << a.get("sha") << "\n";
        return 2;
    }
    if (a.has("reference-color")) fk::detail::setTransformOptimisation(false);
    if (what == "sha") return benchSha(a);
    if (what == "proxy") return benchProxy(a);
    if (what == "reopen") return benchReopen(a);
    if (what == "detect") return benchDetect(a);
    if (what == "region") return benchRegion(a);
    if (what == "straighten") return benchStraighten(a);
    if (what == "display") return benchDisplay(a);
    if (what == "diff" && a.positional.size() >= 3) return benchDiff(a);
    std::cerr << "unknown bench: " << what << "\n";
    return 2;
}

} // namespace fkcli
