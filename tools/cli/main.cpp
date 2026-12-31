// fkcli — command-line front end over the same core API as the app (RFC-0001). Used for integration
// tests, detection evaluation and measurements.
#include "cli_common.hpp"

#include "detection/detect_internal.hpp"
#include "fk/composite.hpp"
#include "fk/detection.hpp"
#include "fk/export.hpp"
#include "fk/image_io.hpp"
#include "fk/memory.hpp"
#include "fk/project.hpp"
#include "fk/util.hpp"
#include "fk/version.hpp"

#include <chrono>
#include <cstdio>
#include <iostream>
#include <sstream>

using namespace fkcli;

namespace {

int usage() {
    std::cerr
        << fk::productNameAndVersion() << " — fkcli\n"
        << "  fkcli --version\n"
        << "  fkcli info <scan.tif>\n"
        << "  fkcli integrity <scan.tif>\n"
        << "  fkcli detect <scan.tif> [--expected N] [--dpi D] [--no-refine] [--perspective]\n"
        << "               [--json out.json] [--overlay out.png] [--detect-threads N]\n"
        << "  fkcli eval <corpus-dir> [--json report.json] [--enforce] [--overlays dir] [--limit N]\n"
        << "  fkcli realeval <gt.json>... --scans DIR [--json report.json] [--enforce]\n"
        << "  fkcli maskeval <scan.tif>... [--json report.json]   (composite mask at the image-area edge)\n"
        << "  fkcli export <scan.tif> --out-dir DIR [--what image|print] [--mode crop|straighten]\n"
        << "               [--format tif|png|jpg|dng] [--bits 8|16] [--allow-8bit] [--upright] [--expected "
           "N]\n"
        << "               [--perspective]   (prints photographed at an angle, corrected)\n"
           "               [--reduce-glare]  (reflected light taken out of the picture areas)\n"
           "               [--glare-at x,y,rx,ry[;…]]  (only at these places, in scan pixels)\n"
           "               [--glare-strength 0-100]  (share of the light found there, default 100)\n"
        << "  fkcli roundtrip <scan.tif> --out-dir DIR [--expected N] [--mode crop|straighten]\n"
        << "  fkcli perf <scan.tif> --out-dir DIR [--expected N]   (detect + export all + composite, "
           "memory)\n"
        << "  fkcli bench sha|proxy|reopen|detect|region|straighten|display <file> [--repeat N]   (timings + "
           "digests)\n"
        << "  fkcli bench diff <a> <b>   (max sample difference of two images)\n";
    return 2;
}

double secondsSince(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
}

json memJson() {
    const auto m = fk::currentMemoryStats();
    return json{{"residentMB", m.residentBytes / 1048576.0},
                {"peakResidentMB", m.peakResidentBytes / 1048576.0},
                {"privateMB", m.privateBytes / 1048576.0},
                {"accountedMB", m.accountedBytes / 1048576.0},
                {"accountedPeakMB", m.accountedPeakBytes / 1048576.0}};
}

struct Detected {
    std::unique_ptr<fk::TiffSource> src;
    fk::Proxy proxy;
    fk::DetectionResult det;
};

fk::Result<Detected> openAndDetect(const std::string& path, int expected, bool refine, double dpi = 0,
                                   bool perspective = false) {
    Detected d;
    auto s = fk::openScan(fk::pathFromUtf8(path));
    if (!s) return s.error();
    d.src = std::move(*s);
    fk::CancelToken c;
    auto p = fk::buildProxy(*d.src, 3000, c, {});
    if (!p) return p.error();
    d.proxy = std::move(*p);
    fk::DetectParams params;
    params.expectedCount = expected;
    params.refine = refine;
    params.dpiOverride = dpi;
    params.perspective = perspective;
    auto r = fk::detectPrints(*d.src, d.proxy, params, c, {});
    if (!r) return r.error();
    d.det = std::move(*r);
    return d;
}

fk::FileFormat formatFrom(const std::string& f) {
    if (f == "png") return fk::FileFormat::png;
    if (f == "jpg" || f == "jpeg") return fk::FileFormat::jpeg;
    if (f == "dng") return fk::FileFormat::dng;
    return fk::FileFormat::tiff;
}

int fail(const fk::Error& e) {
    // the core names its own field ("set allowDepthReduction …"); here it is an option
    const bool depth = e.detail.find("allowDepthReduction") != std::string::npos;
    const std::string detail = depth ? "add --allow-8bit to write 8 bits" : e.detail;
    std::cerr << "error [" << fk::errcName(e.code) << "]: " << e.message
              << (detail.empty() ? "" : " — " + detail) << "\n";
    return 1;
}

int cmdInfo(const Args& a) {
    auto s = fk::openScan(fk::pathFromUtf8(a.positional.at(0)));
    if (!s) return fail(s.error());
    json j = infoToJson((*s)->info());
    j["accessPath"] = fk::tiffAccessPathName((*s)->accessPath());
    json fields = json::array();
    for (auto& f : (*s)->metadata().fields)
        fields.push_back({{"name", f.name}, {"value", f.value}, {"class", fk::privacyClassName(f.cls)}});
    j["metadata"] = fields;
    std::cout << j.dump(2) << "\n";
    return 0;
}

int cmdIntegrity(const Args& a) {
    auto r = fk::checkTiffIntegrity(fk::pathFromUtf8(a.positional.at(0)));
    if (!r) return fail(r.error());
    std::cout << json{{"ok", r->ok}, {"problems", r->problems}}.dump(2) << "\n";
    return r->ok ? 0 : 1;
}

int cmdDetect(const Args& a) {
    // --detect-threads N: resolution guesses run at the same time (U075); 1 = one after the other
    if (a.has("detect-threads")) fk::detail::setDetectThreads(static_cast<int>(a.num("detect-threads", 0)));
    const auto t0 = std::chrono::steady_clock::now();
    auto d = openAndDetect(a.positional.at(0), static_cast<int>(a.num("expected", 4)), !a.has("no-refine"),
                           a.num("dpi", 0), a.has("perspective"));
    if (!d) return fail(d.error());
    json j = detectionToJson(d->det);
    j["seconds"] = secondsSince(t0);
    j["memory"] = memJson();
    if (a.has("overlay")) writeOverlay(fk::pathFromUtf8(a.get("overlay")), d->proxy, d->det.items);
    const std::string out = j.dump(2);
    if (a.has("json")) {
        FILE* f = std::fopen(a.get("json").c_str(), "wb");
        if (f) {
            std::fwrite(out.data(), 1, out.size(), f);
            std::fclose(f);
        }
    } else {
        std::cout << out << "\n";
    }
    return 0;
}

/// A card that runs out of the photo is exported as its picture (as in the app).
bool wantsPrint(const fk::DetectedItem& it, const Args& a) {
    return a.get("what", "image") == "print" &&
           std::find(it.reasons.begin(), it.reasons.end(), "frame_cut_off") == it.reasons.end();
}

/// --glare-at x,y,rx,ry[;…] and --glare-strength 0–100; an error text when they make no sense for the scan.
fk::Result<fk::GlareMarks> glareMarksFrom(const Args& a, const fk::ImageInfo& scan) {
    const auto wrong = [](const char* why) { return fk::makeError(fk::Errc::invalid_argument, why); };
    fk::GlareMarks marks;
    if (!a.has("glare-at")) {
        if (a.has("glare-strength")) return wrong("--glare-strength needs --glare-at");
        return marks;
    }
    if (!a.has("reduce-glare")) return wrong("--glare-at needs --reduce-glare");
    std::istringstream places(a.get("glare-at", ""));
    for (std::string place; std::getline(places, place, ';');) {
        fk::Ellipse e;
        int end = 0;
        if (std::sscanf(place.c_str(), "%lf,%lf,%lf,%lf %n", &e.c.x, &e.c.y, &e.rx, &e.ry, &end) != 4 ||
            static_cast<size_t>(end) != place.size() || !std::isfinite(e.c.x + e.c.y + e.rx + e.ry))
            return wrong("--glare-at takes x,y,rx,ry[;x,y,rx,ry…] in scan pixels");
        if (!fk::isValid(fk::Shape::fromEllipse(e))) return wrong("--glare-at: the radii must be above 0");
        if (e.c.x < 0 || e.c.y < 0 || e.c.x > static_cast<double>(scan.width) ||
            e.c.y > static_cast<double>(scan.height))
            return wrong("--glare-at: the centre lies outside the scan");
        marks.places.push_back(e);
    }
    if (marks.empty()) return wrong("--glare-at takes x,y,rx,ry[;x,y,rx,ry…] in scan pixels");
    if (a.has("glare-strength")) {
        const std::string text = a.get("glare-strength", "");
        double percent = 0;
        int end = 0;
        if (std::sscanf(text.c_str(), "%lf%n", &percent, &end) != 1 ||
            static_cast<size_t>(end) != text.size() || !(percent >= 0 && percent <= 100))
            return wrong("--glare-strength takes 0 to 100");
        marks.strength = percent / 100;
    }
    return marks;
}

fk::ExportRequest makeRequest(const fk::DetectedItem& it, const Args& a, const std::filesystem::path& out) {
    fk::ExportRequest r;
    const bool print = wantsPrint(it, a);
    r.target = print ? fk::ExportTarget::full_print : fk::ExportTarget::image_area;
    r.region = print ? it.outer : it.inner;
    r.frame = it.outer.quad;
    r.mode =
        a.get("mode", "crop") == "straighten" ? fk::GeometryMode::straightened : fk::GeometryMode::pixel_crop;
    r.upright = a.has("upright") ? it.upright : 0;
    r.write.format = formatFrom(a.get("format", "tif"));
    r.write.bits = static_cast<int>(a.num("bits", 0));
    r.write.compression = fk::Compression::lzw;
    r.allowDepthReduction = a.has("allow-8bit");
    if (a.has("reduce-glare") && fk::isValid(it.inner)) r.reduceGlareIn = it.inner;
    r.output = out;
    return r;
}

int cmdExport(const Args& a) {
    auto d = openAndDetect(a.positional.at(0), static_cast<int>(a.num("expected", 4)), true, 0,
                           a.has("perspective"));
    if (!d) return fail(d.error());
    const auto marks = glareMarksFrom(a, d->src->info());
    if (!marks) return fail(marks.error());
    const auto dir = fk::pathFromUtf8(a.get("out-dir", "."));
    std::filesystem::create_directories(dir);
    const std::string stem = fk::pathToUtf8(fk::pathFromUtf8(a.positional[0]).stem());
    json reps = json::array();
    int idx = 1;
    for (const auto& it : d->det.items) {
        const std::string kind = wantsPrint(it, a) ? "_FULL" : "_EDIT";
        const auto fmt = formatFrom(a.get("format", "tif"));
        const auto out =
            fk::nextFreeVersionPath(dir, stem + "_" + fk::itemLabel(idx++) + kind, fk::fileExtension(fmt));
        fk::ExportRequest req = makeRequest(it, a, out);
        req.glareMarks = *marks;
        if (std::find(it.reasons.begin(), it.reasons.end(), "perspective") != it.reasons.end()) {
            const fk::FilmType* t = fk::findFilmType(it.filmTypeId);
            const auto& info = d->src->info();
            req.mode = fk::GeometryMode::straightened; // as the app does for a corrected print
            req.perspectiveAspect = fk::perspectiveFrameAspect(req.frame, {info.width, info.height},
                                                               t ? t->widthMm : 0, t ? t->heightMm : 0);
        }
        auto rep = fk::exportRegion(*d->src, req, {}, {});
        if (!rep) return fail(rep.error());
        reps.push_back({{"output", fk::pathToUtf8(rep->output)},
                        {"size", {rep->size.w, rep->size.h}},
                        {"bits", rep->bits},
                        {"frameBitExact", rep->frameBitExact},
                        {"notExactReasons", rep->notExactReasons},
                        {"notes", rep->notes},
                        {"seconds", rep->seconds},
                        {"peakAccountedMB", rep->peakAccountedBytes / 1048576.0}});
    }
    std::cout << json{{"exports", reps}, {"memory", memJson()}}.dump(2) << "\n";
    return 0;
}

/// detect → export image area → re-import unchanged → composite → compare with a direct full-print export.
int cmdRoundtrip(const Args& a) {
    auto d = openAndDetect(a.positional.at(0), static_cast<int>(a.num("expected", 4)), true);
    if (!d) return fail(d.error());
    const auto dir = fk::pathFromUtf8(a.get("out-dir", "."));
    std::filesystem::create_directories(dir);
    const bool straight = a.get("mode", "crop") == "straighten";
    json results = json::array();
    bool allExact = true;
    int idx = 0;
    for (const auto& it : d->det.items) {
        ++idx;
        Args ea = a;
        fk::ExportRequest req = makeRequest(it, ea, dir / ("rt_" + std::to_string(idx) + "_edit.tif"));
        req.region = it.inner;
        auto edit = fk::exportRegion(*d->src, req, {}, {});
        if (!edit) return fail(edit.error());
        fk::ImageInfo ei;
        auto edited = fk::readImageFile(edit->output, &ei);
        if (!edited) return fail(edited.error());
        fk::CompositeRequest cr;
        cr.outerRegion = it.outer;
        cr.frame = it.outer.quad;
        cr.inner = it.inner;
        cr.scanToEdit = edit->geometry.scanToOut;
        cr.editSize = edit->size;
        cr.editExact = !edit->resampled;
        cr.edited = &*edited;
        cr.editedIcc = ei.icc;
        cr.outputMode = fk::GeometryMode::pixel_crop;
        cr.write.format = fk::FileFormat::tiff;
        cr.write.bits = 0;
        cr.output = dir / ("rt_" + std::to_string(idx) + "_final.tif");
        auto comp = fk::compositeItem(*d->src, cr, {}, {});
        if (!comp) return fail(comp.error());
        fk::ExportRequest pr = makeRequest(it, ea, dir / ("rt_" + std::to_string(idx) + "_direct.tif"));
        pr.region = it.outer;
        pr.mode = fk::GeometryMode::pixel_crop;
        pr.upright = 0;
        auto direct = fk::exportRegion(*d->src, pr, {}, {});
        if (!direct) return fail(direct.error());
        const bool exact = comp->pixelSha256 == direct->pixelSha256;
        allExact = allExact && (exact || straight);
        results.push_back({{"item", idx},
                           {"bitExact", exact},
                           {"compositeSeconds", comp->seconds},
                           {"peakAccountedMB", comp->peakAccountedBytes / 1048576.0}});
    }
    std::cout
        << json{{"mode", straight ? "straighten" : "crop"}, {"items", results}, {"memory", memJson()}}.dump(2)
        << "\n";
    return allExact ? 0 : 1;
}

int cmdPerf(const Args& a) {
    json j;
    const auto t0 = std::chrono::steady_clock::now();
    auto d = openAndDetect(a.positional.at(0), static_cast<int>(a.num("expected", 4)), true);
    if (!d) return fail(d.error());
    j["scan"] = infoToJson(d->src->info());
    j["accessPath"] = fk::tiffAccessPathName(d->src->accessPath());
    j["detectSeconds"] = secondsSince(t0);
    j["afterDetect"] = memJson();
    const auto dir = fk::pathFromUtf8(a.get("out-dir", "."));
    std::filesystem::create_directories(dir);
    json ex = json::array();
    int idx = 0;
    for (const auto& it : d->det.items) {
        ++idx;
        fk::ExportRequest r = makeRequest(it, a, dir / ("perf_" + std::to_string(idx) + ".tif"));
        r.region = it.outer;
        std::error_code ec;
        std::filesystem::remove(r.output, ec);
        auto rep = fk::exportRegion(*d->src, r, {}, {});
        if (!rep) return fail(rep.error());
        ex.push_back({{"seconds", rep->seconds},
                      {"peakAccountedMB", rep->peakAccountedBytes / 1048576.0},
                      {"size", {rep->size.w, rep->size.h}}});
        std::filesystem::remove(r.output, ec);
    }
    j["exports"] = ex;
    j["final"] = memJson();
    std::cout << j.dump(2) << "\n";
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) return usage();
    const std::string cmd = argv[1];
    if (cmd == "--version") {
        std::cout << fk::buildInfoLine() << "\n";
        return 0;
    }
    std::vector<std::string> rest(argv + 2, argv + argc);
    const Args a = Args::parse(rest);
    try {
        if (cmd == "eval") return cmdEval(rest);
        if (cmd == "realeval") return cmdRealEval(rest);
        if (cmd == "maskeval") return cmdMaskEval(rest);
        if (cmd == "bench") return cmdBench(a);
        if (a.positional.empty()) return usage();
        if (cmd == "info") return cmdInfo(a);
        if (cmd == "integrity") return cmdIntegrity(a);
        if (cmd == "detect") return cmdDetect(a);
        if (cmd == "export") return cmdExport(a);
        if (cmd == "roundtrip") return cmdRoundtrip(a);
        if (cmd == "perf") return cmdPerf(a);
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
    return usage();
}
