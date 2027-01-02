// Projects, sidecars, templates (RFC-0009, docs/project-format.md).
#include "fk/project.hpp"

#include "file_safety.hpp"
#include "fk/color.hpp"
#include "fk/hash.hpp"
#include "fk/product_info.hpp"
#include "fk/util.hpp"
#include "fk/version.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace fk {

using json = nlohmann::ordered_json;

namespace {
/// JSON text whatever the strings hold: bytes that are no UTF-8 (a file name of another system, damaged
/// metadata) become U+FFFD. The default handler throws, and a project that cannot be written is lost work.
std::string jsonText(const json& j, int indent = -1) {
    return j.dump(indent, ' ', false, json::error_handler_t::replace);
}
/// A number that is none (NaN, infinity) is written as 0: JSON has no word for it, the writer puts `null`,
/// and reading a null where a number belongs makes the whole file count as damaged.
void finiteNumbers(json& j) {
    if (j.is_number_float()) {
        if (!std::isfinite(j.get<double>())) j = 0.0;
    } else if (j.is_structured()) {
        for (auto& v : j)
            finiteNumbers(v);
    }
}
json sidecarJson(const Sidecar& s);
Result<Sidecar> sidecarFromJson(const json& j);
} // namespace

const char* boundarySourceName(BoundarySource s) {
    switch (s) {
    case BoundarySource::automatic:
        return "auto";
    case BoundarySource::templated:
        return "template";
    case BoundarySource::manual:
        return "manual";
    }
    return "auto";
}
const char* uprightSourceName(UprightSource s) {
    return s == UprightSource::manual ? "manual" : "auto";
}

static UprightSource uprightSourceFrom(const std::string& s) {
    return s == "manual" ? UprightSource::manual : UprightSource::automatic;
}

static BoundarySource boundarySourceFrom(const std::string& s) {
    if (s == "template") return BoundarySource::templated;
    if (s == "manual") return BoundarySource::manual;
    return BoundarySource::automatic;
}

const char* matchSourceName(MatchSource m) {
    switch (m) {
    case MatchSource::xmp:
        return "xmp";
    case MatchSource::sidecar:
        return "sidecar";
    case MatchSource::file_name:
        return "file_name";
    case MatchSource::manual:
        return "manual";
    case MatchSource::none:
        return "none";
    }
    return "none";
}

// ---------------------------------------------------------------------------------------------------
// file helpers
Status writeFileAtomic(const std::filesystem::path& path, const std::string& content, bool keepBackup) {
    detail::removeStaleTempFilesOnce(path.parent_path());
    auto tmp = path;
    tmp += ".fk-tmp-" + randomToken(8);
    std::FILE* f = openFile(tmp, "wb");
    if (!f) return makeError(Errc::io_write, "Cannot write file", pathToUtf8(path));
    const size_t n = std::fwrite(content.data(), 1, content.size(), f);
    const bool written = n == content.size() && std::fflush(f) == 0;
    // network shares often report a deferred write error only here
    const bool closed = std::fclose(f) == 0 && !detail::fileTestHooks().failClose;
    std::error_code cleanup; // never reported: the error of the failed step is
    if (!written || !closed) {
        std::filesystem::remove(tmp, cleanup);
        return makeError(Errc::disk_full, "Writing the file failed (disk full?)", pathToUtf8(path));
    }
    if (auto st = detail::syncFile(tmp); !st) {
        std::filesystem::remove(tmp, cleanup);
        return st.error();
    }
    std::error_code ec;
    const uint64_t size = std::filesystem::file_size(tmp, ec);
    if (ec || size != content.size()) {
        std::filesystem::remove(tmp, cleanup);
        return makeError(Errc::io_write, "The written file is incomplete", pathToUtf8(path));
    }
    if (keepBackup && std::filesystem::exists(path, ec)) {
        // copied beside the earlier backup first: a copy that fails half-way (disk full) never costs that one
        auto bak = path;
        bak += ".bak";
        auto copy = bak;
        copy += ".fk-tmp-" + randomToken(8);
        std::filesystem::copy_file(path, copy, ec);
        const bool copied = !ec && detail::syncFile(copy).ok();
        if (copied) std::filesystem::rename(copy, bak, ec);
        if (!copied || ec) std::filesystem::remove(copy, cleanup);
    }
    std::error_code moved;
    std::filesystem::rename(tmp, path, moved);
    if (moved) {
        std::filesystem::remove(tmp, cleanup);
        return makeError(Errc::io_write, "Cannot replace the file",
                         systemErrorText(moved) + ": " + pathToUtf8(path));
    }
    return {};
}

Result<std::string> readTextFile(const std::filesystem::path& path) {
    std::FILE* f = openFile(path, "rb");
    if (!f) {
        // "not there" only when the system says so: a folder that may not be read or a share that is away
        // also answers exists() with false
        std::error_code ec;
        if (!std::filesystem::exists(path, ec) && !ec)
            return makeError(Errc::not_found, "File not found", pathToUtf8(path));
        return makeError(Errc::io_open, "Cannot open file", pathToUtf8(path));
    }
    std::string s;
    char buf[1 << 16];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
        s.append(buf, n);
    const bool failed = std::ferror(f) != 0;
    std::fclose(f);
    // never the part read so far: a project cut short would count as damaged and be replaced by an older copy
    if (failed) return makeError(Errc::io_read, "Cannot read the file.", pathToUtf8(path));
    return s;
}

Result<Fingerprint> fingerprintFile(const std::filesystem::path& p, bool full, const CancelToken* cancel) {
    std::error_code ec;
    Fingerprint fp;
    fp.size = std::filesystem::file_size(p, ec);
    if (ec) return makeError(Errc::not_found, "File not found", pathToUtf8(p));
    const auto ft = std::filesystem::last_write_time(p, ec);
    if (!ec) {
        // portable file_clock → system_clock (std::chrono::clock_cast is missing from Apple's libc++)
        const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
            ft - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
        const std::time_t t = std::chrono::system_clock::to_time_t(sys);
        std::tm tm{};
#if defined(_WIN32)
        gmtime_s(&tm, &t);
#else
        gmtime_r(&t, &tm);
#endif
        char b[32];
        std::strftime(b, sizeof(b), "%Y-%m-%dT%H:%M:%SZ", &tm);
        fp.mtime = b;
    }
    std::FILE* f = openFile(p, "rb");
    if (!f) return makeError(Errc::io_open, "Cannot open file", pathToUtf8(p));
    Sha256 h;
    const std::string sz = std::to_string(fp.size);
    h.update(sz.data(), sz.size());
    std::vector<uint8_t> buf(1 << 20);
    // A-P-R6: a short read (an I/O error, a file shorter than its size) is an error, never the hash of a part
    auto readError = [&] {
        std::fclose(f);
        return makeError(Errc::io_read, "Cannot read the file.", pathToUtf8(p));
    };
    const size_t head = static_cast<size_t>(std::min<uint64_t>(buf.size(), fp.size));
    size_t n = std::fread(buf.data(), 1, buf.size(), f);
    if (n != head) return readError();
    h.update(buf.data(), n);
    if (fp.size > buf.size()) {
        const uint64_t tail = std::min<uint64_t>(buf.size(), fp.size - buf.size());
#if defined(_WIN32)
        const int sought = _fseeki64(f, -static_cast<int64_t>(tail), SEEK_END);
#else
        const int sought = fseeko(f, -static_cast<off_t>(tail), SEEK_END);
#endif
        if (sought != 0) return readError();
        n = std::fread(buf.data(), 1, static_cast<size_t>(tail), f);
        if (n != tail) return readError();
        h.update(buf.data(), n);
    }
    std::fclose(f);
    fp.quickSha256 = h.finishHex();
    if (full) {
        auto fh = sha256File(p, cancel);
        if (!fh) return fh.error();
        fp.fullSha256 = *fh;
    }
    return fp;
}

FileStamp fileStamp(const std::filesystem::path& p) {
    FileStamp st;
    std::error_code ec;
    st.size = std::filesystem::file_size(p, ec);
    if (ec) return {};
    const auto t = std::filesystem::last_write_time(p, ec);
    if (ec) return {};
    st.exists = true;
    st.mtimeNs = std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count();
    return st;
}

IdentityCheck verifyFileIdentity(const std::filesystem::path& p, const Fingerprint& expected,
                                 const CancelToken* cancel) {
    IdentityCheck r;
    std::error_code ec;
    if (!std::filesystem::exists(p, ec)) return {Identity::missing, "missing", false};
    const uint64_t size = std::filesystem::file_size(p, ec);
    if (ec) return {Identity::missing, "missing", false};
    if (expected.size != 0 && size != expected.size) return {Identity::changed, "size", false};
    auto quick = fingerprintFile(p, false);
    if (!quick) return {Identity::missing, "missing", false};
    if (!expected.quickSha256.empty() && quick->quickSha256 != expected.quickSha256)
        return {Identity::changed, "quick", false};
    if (!expected.fullSha256.empty()) {
        auto full = sha256File(p, cancel);
        if (!full) {
            if (cancel && cancel->cancelled()) return {Identity::same, "cancelled", false};
            return {Identity::missing, "missing", false};
        }
        r.fullChecked = true;
        if (*full != expected.fullSha256) return {Identity::changed, "full", true};
    }
    return r;
}

// ---------------------------------------------------------------------------------------------------
// JSON helpers
namespace {

json vec(Vec2 v) {
    return json::array({v.x, v.y});
}
Vec2 vecFrom(const json& j) {
    return {j.at(0).get<double>(), j.at(1).get<double>()};
}

json shapeJson(const Shape& s) {
    json j;
    if (s.kind == ShapeKind::quad) {
        j["kind"] = "quad";
        j["points"] = json::array();
        for (auto& p : s.quad.p)
            j["points"].push_back(vec(p));
    } else {
        j["kind"] = "ellipse";
        j["center"] = vec(s.ellipse.c);
        j["rx"] = s.ellipse.rx;
        j["ry"] = s.ellipse.ry;
        j["angle"] = s.ellipse.angleRad;
    }
    return j;
}

Shape shapeFrom(const json& j) {
    if (j.value("kind", "quad") == "ellipse") {
        return Shape::fromEllipse({vecFrom(j.at("center")), j.at("rx").get<double>(),
                                   j.at("ry").get<double>(), j.value("angle", 0.0)});
    }
    Quad q;
    for (int i = 0; i < 4; ++i)
        q.p[i] = vecFrom(j.at("points").at(i));
    return Shape::fromQuad(q);
}

json matJson(const Mat3& m) {
    json a = json::array();
    for (double v : m.m)
        a.push_back(v);
    return a;
}
Mat3 matFrom(const json& j) {
    Mat3 m;
    for (int i = 0; i < 9; ++i)
        m.m[i] = j.at(i).get<double>();
    return m;
}

json fpJson(const Fingerprint& f) {
    return json{{"size", f.size},
                {"mtime", f.mtime},
                {"quickSha256", f.quickSha256},
                {"fullSha256", f.fullSha256.empty() ? json(nullptr) : json(f.fullSha256)}};
}
Fingerprint fpFrom(const json& j) {
    Fingerprint f;
    f.size = j.value("size", uint64_t{0});
    f.mtime = j.value("mtime", "");
    f.quickSha256 = j.value("quickSha256", "");
    if (j.contains("fullSha256") && j["fullSha256"].is_string())
        f.fullSha256 = j["fullSha256"].get<std::string>();
    return f;
}

json strokesJson(const std::vector<MaskStroke>& ss) {
    json a = json::array();
    for (const auto& s : ss) {
        json pts = json::array();
        for (auto& p : s.points)
            pts.push_back(vec(p));
        a.push_back({{"points", pts}, {"radius", s.radiusPx}, {"add", s.add}});
    }
    return a;
}
std::vector<MaskStroke> strokesFrom(const json& a) {
    std::vector<MaskStroke> out;
    for (const auto& s : a) {
        MaskStroke m;
        for (const auto& p : s.at("points"))
            m.points.push_back(vecFrom(p));
        m.radiusPx = s.value("radius", 10.0);
        m.add = s.value("add", true);
        out.push_back(m);
    }
    return out;
}

MaskMode maskModeFrom(const std::string& s) {
    if (s == "feather") return MaskMode::feather;
    if (s == "preserve_edge") return MaskMode::preserve_edge;
    return MaskMode::hard_edge;
}

// FK-014 (rollback): a later version only adds keys (the schema number stays 1). What this version does not
// read is kept as the "unknown part" of the object it belongs to and written back unchanged, so opening and
// saving a project here after a rollback keeps everything the later version wrote. Objects are compared key
// by key, nested objects recursively; list entries (edit versions, strokes) are not.
json unknownPart(const json& raw, const json& known) {
    json out = json::object();
    if (!raw.is_object()) return out;
    for (auto it = raw.begin(); it != raw.end(); ++it) {
        const auto k = known.is_object() ? known.find(it.key()) : known.end();
        if (!known.is_object() || k == known.end()) {
            out[it.key()] = it.value();
        } else if (it.value().is_object() && k->is_object()) {
            json sub = unknownPart(it.value(), *k);
            if (!sub.empty()) out[it.key()] = std::move(sub);
        }
    }
    return out;
}
std::string unknownOf(const json& raw, const json& known) {
    const json u = unknownPart(raw, known);
    return u.empty() ? std::string() : jsonText(u);
}
// adds the keys this version did not read; a key this version writes keeps this version's value
void mergeInto(json& j, const json& extra) {
    for (auto it = extra.begin(); it != extra.end(); ++it) {
        const auto k = j.find(it.key());
        if (k == j.end())
            j[it.key()] = it.value();
        else if (k->is_object() && it.value().is_object())
            mergeInto(*k, it.value());
    }
}
void mergeUnknown(json& j, const std::string& unknown) {
    if (unknown.empty()) return;
    try {
        const json extra = json::parse(unknown);
        if (extra.is_object()) mergeInto(j, extra);
    } catch (...) {
    }
}

// UX-05 (RFC-0018 §2): the whole object when anything is set, so a value cleared here is not revived from the
// unknown part of the file
json libraryMetaJson(const LibraryMeta& m) {
    return json{{"rating", m.rating},           {"pick", m.pick},
                {"colorLabel", m.colorLabel},   {"textLabels", m.textLabels},
                {"manualOrder", m.manualOrder}, {"addedAt", m.addedAt},
                {"editedAt", m.editedAt},       {"editCount", m.editCount},
                {"capturedAt", m.capturedAt}};
}
LibraryMeta libraryMetaFrom(const json& j) {
    LibraryMeta m;
    if (!j.is_object()) return m;
    const json r = j.value("rating", json(0));
    m.rating = r.is_number_integer() ? std::clamp(r.get<int>(), 0, 5) : 0;
    m.pick = j.value("pick", "none");
    m.colorLabel = j.value("colorLabel", "none");
    m.textLabels = j.value("textLabels", std::vector<std::string>{});
    const json o = j.value("manualOrder", json(0));
    m.manualOrder = o.is_number_integer() ? o.get<int64_t>() : 0;
    m.addedAt = j.value("addedAt", "");
    m.editedAt = j.value("editedAt", "");
    const json n = j.value("editCount", json(0));
    m.editCount = n.is_number_integer() ? std::max(0, n.get<int>()) : 0;
    m.capturedAt = j.value("capturedAt", "");
    return m;
}

json itemJson(const ItemRecord& it) {
    json edits = json::array();
    for (const auto& e : it.edits) {
        json r = json(nullptr);
        if (!e.relinkedPath.empty()) {
            r = json{{"path", e.relinkedPath},
                     {"sha256", e.relinkedSha256},
                     {"matchedBy", e.matchedBy},
                     {"at", e.relinkedAt}};
            if (const RelinkTransform& t = e.relinkTransform; t.set) {
                r["transform"] = {{"rotate", t.rotate},
                                  {"rotateSource", t.rotateSource},
                                  {"scale", t.scale},
                                  {"lowerDepth", t.lowerDepth},
                                  {"contentScore", t.contentScore},
                                  {"gradedSize", json::array({t.gradedSize.w, t.gradedSize.h})},
                                  {"iccSource", t.iccSource},
                                  {"iccSha256", t.iccSha256}};
                if (t.gradedIccRecorded) r["transform"]["gradedIccSha256"] = t.gradedIccSha256;
            }
        }
        edits.push_back({{"editVersionId", e.editVersionId},
                         {"version", e.version},
                         {"path", normalizePathText(e.path)},
                         {"sidecar", e.sidecar},
                         {"exportedAt", e.exportedAt},
                         {"fileSha256", e.fileSha256},
                         {"format", e.format},
                         {"relinked", r}});
    }
    json outer = shapeJson(it.outer);
    outer["source"] = boundarySourceName(it.outerSource);
    outer["cornerRadiusPx"] = it.cornerRadiusPx;
    json inner = shapeJson(it.inner);
    inner["source"] = boundarySourceName(it.innerSource);
    json out{
        {"itemId", it.itemId},
        {"index", it.index},
        {"label", it.label},
        {"filmType", it.filmType},
        {"outer", outer},
        {"inner", inner},
        {"upright", it.upright},
        {"uprightSource", uprightSourceName(it.uprightSource)},
        {"confidence", it.confidence},
        {"outerConfidence", it.outerConfidence},
        {"innerConfidence", it.innerConfidence},
        {"reasons", it.reasons},
        {"reviewed", it.reviewed},
        {"excluded", it.excluded},
        {"edits", edits},
        {"composite",
         {{"mask", it.composite.maskSet ? json{{"mode", maskModeName(it.composite.mask.mode)},
                                               {"width", it.composite.mask.width},
                                               {"unit", it.composite.mask.mm ? "mm" : "px"}}
                                        : json(nullptr)},
          {"strokes", strokesJson(it.composite.strokes)},
          {"lastOutput", it.composite.lastOutput.empty() ? json(nullptr) : json(it.composite.lastOutput)},
          {"lastOutputAt", it.composite.lastOutputAt}}},
        {"finalExport", it.finalExport},
        {"history", {{"undo", it.undo}, {"redo", it.redo}}}};
    if (it.perspective) out["perspective"] = true;
    if (!it.library.empty()) out["library"] = libraryMetaJson(it.library);
    if (it.detectedOuter && it.detectedInner)
        out["detected"] = {{"outer", shapeJson(*it.detectedOuter)}, {"inner", shapeJson(*it.detectedInner)}};
    mergeUnknown(out, it.unknownJson);
    return out;
}

ItemRecord itemFrom(const json& j) {
    ItemRecord it;
    it.itemId = j.at("itemId").get<std::string>();
    it.index = j.value("index", 0);
    it.label = j.value("label", "");
    it.filmType = j.value("filmType", "");
    it.outer = shapeFrom(j.at("outer"));
    it.outerSource = boundarySourceFrom(j.at("outer").value("source", "auto"));
    it.cornerRadiusPx = j.at("outer").value("cornerRadiusPx", 0.0);
    it.inner = shapeFrom(j.at("inner"));
    it.innerSource = boundarySourceFrom(j.at("inner").value("source", "auto"));
    it.perspective = j.value("perspective", false);
    it.upright = j.value("upright", 0);
    // M-10: absent in files before 1.0.0-rc.3 — automatic (see docs/project-format.md for why)
    it.uprightSource = uprightSourceFrom(j.value("uprightSource", "auto"));
    it.confidence = j.value("confidence", 0.0);
    it.outerConfidence = j.value("outerConfidence", 0.0);
    it.innerConfidence = j.value("innerConfidence", 0.0);
    it.reasons = j.value("reasons", std::vector<std::string>{});
    it.reviewed = j.value("reviewed", false);
    it.excluded = j.value("excluded", false);
    for (const auto& e : j.value("edits", json::array())) {
        EditVersion ev;
        ev.editVersionId = e.value("editVersionId", "");
        ev.version = e.value("version", 0);
        ev.path = normalizePathText(e.value("path", ""));
        ev.sidecar = e.value("sidecar", "");
        ev.exportedAt = e.value("exportedAt", "");
        ev.fileSha256 = e.value("fileSha256", "");
        ev.format = e.value("format", "");
        if (e.contains("relinked") && e["relinked"].is_object()) {
            ev.relinkedPath = e["relinked"].value("path", "");
            ev.relinkedSha256 = e["relinked"].value("sha256", "");
            ev.matchedBy = e["relinked"].value("matchedBy", "");
            ev.relinkedAt = e["relinked"].value("at", "");
            if (e["relinked"].contains("transform") && e["relinked"]["transform"].is_object()) {
                const auto& t = e["relinked"]["transform"];
                RelinkTransform& x = ev.relinkTransform;
                x.set = true;
                x.rotate = ((t.value("rotate", 0) % 4) + 4) % 4;
                x.rotateSource = t.value("rotateSource", "");
                x.scale = t.value("scale", false);
                x.lowerDepth = t.value("lowerDepth", false);
                x.contentScore = t.value("contentScore", 0.0);
                x.iccSource = t.value("iccSource", "");
                x.iccSha256 = t.value("iccSha256", "");
                x.gradedIccRecorded = t.contains("gradedIccSha256");
                x.gradedIccSha256 = t.value("gradedIccSha256", "");
                if (t.contains("gradedSize") && t["gradedSize"].is_array() && t["gradedSize"].size() == 2)
                    x.gradedSize = {t["gradedSize"][0].get<int64_t>(), t["gradedSize"][1].get<int64_t>()};
            }
        }
        it.edits.push_back(ev);
    }
    if (j.contains("composite")) {
        const auto& c = j["composite"];
        // UX-08 (0.7.0-alpha.5): the print's own mask; older files carry unused maskMode/featherPx
        // placeholders
        if (c.contains("mask") && c["mask"].is_object()) {
            const auto& m = c["mask"];
            it.composite.mask.mode = maskModeFrom(m.value("mode", "hard_edge"));
            it.composite.mask.width = std::max(0.0, m.value("width", 0.0));
            it.composite.mask.mm = m.value("unit", "px") == "mm";
            it.composite.maskSet = true;
        }
        it.composite.strokes = strokesFrom(c.value("strokes", json::array()));
        if (c.contains("lastOutput") && c["lastOutput"].is_string())
            it.composite.lastOutput = c["lastOutput"].get<std::string>();
        it.composite.lastOutputAt = c.value("lastOutputAt", "");
    }
    it.finalExport = j.value("finalExport", "");
    if (j.contains("history")) {
        it.undo = j["history"].value("undo", std::vector<std::string>{});
        it.redo = j["history"].value("redo", std::vector<std::string>{});
    }
    if (j.contains("library")) it.library = libraryMetaFrom(j["library"]);
    if (j.contains("detected") && j["detected"].is_object() && j["detected"].contains("outer") &&
        j["detected"].contains("inner")) {
        it.detectedOuter = shapeFrom(j["detected"]["outer"]);
        it.detectedInner = shapeFrom(j["detected"]["inner"]);
    }
    // retired keys are not carried along: the per-print placeholders of versions before 0.7.0-alpha.5
    json raw = j;
    if (raw.contains("composite") && raw["composite"].is_object())
        for (const char* key : {"maskMode", "featherPx", "preserveEdgePx"})
            raw["composite"].erase(key);
    it.unknownJson = unknownOf(raw, itemJson(it));
    return it;
}

json scanJson(const ScanRecord& s) {
    json items = json::array();
    for (const auto& it : s.items)
        items.push_back(itemJson(it));
    json out{{"scanId", s.scanId},
             {"path", normalizePathText(s.path)}, // A-L-M9: the stored form, also for paths set in memory
             {"relPath", s.relPath},
             {"fingerprint", fpJson(s.fingerprint)},
             {"info",
              {{"width", s.info.width},
               {"height", s.info.height},
               {"channels", s.info.channels},
               {"bits", s.info.bitsPerSample},
               {"compression", compressionName(s.info.compression)},
               {"dpiX", s.info.dpiX},
               {"dpiY", s.info.dpiY},
               {"iccDescription", s.info.iccDescription},
               {"iccSha256", s.iccSha256}}},
             {"detection",
              {{"at", s.detectedAt},
               {"expectedCount", s.expectedCount},
               {"autoCount", s.autoCount},
               {"dpiUsed", s.dpiUsed},
               {"proxyScale", s.proxyScale},
               {"warnings", s.warnings}}},
             {"view", {{"rotation", s.rotation}}},
             {"items", items}};
    if (!s.library.empty()) out["library"] = libraryMetaJson(s.library);
    if (!s.colorReadAs.empty()) out["colorReadAs"] = s.colorReadAs; // F12, U066
    if (!s.captureSource.empty()) out["captureSource"] = s.captureSource;
    if (s.reduceGlare) out["reduceGlare"] = true;
    for (const Ellipse& e : s.glareMarks.places)
        out["glareMarks"].push_back(shapeJson(Shape::fromEllipse(e)));
    if (!s.glareMarks.empty() && s.glareMarks.strength != GlareMarks{}.strength)
        out["glareStrength"] = s.glareMarks.strength;
    if (!s.correctPerspective) out["correctPerspective"] = false;
    mergeUnknown(out, s.unknownJson);
    return out;
}

ScanRecord scanFrom(const json& j) {
    ScanRecord s;
    s.scanId = j.at("scanId").get<std::string>();
    s.path = normalizePathText(j.value("path", "")); // A-L-M9: one stored form
    s.relPath = j.value("relPath", "");
    s.fingerprint = fpFrom(j.value("fingerprint", json::object()));
    const auto& in = j.value("info", json::object());
    // (a damaged project: no size below zero, which every later calculation relies on)
    s.info.width = std::clamp<int64_t>(in.value("width", int64_t{0}), 0, 1'000'000'000);
    s.info.height = std::clamp<int64_t>(in.value("height", int64_t{0}), 0, 1'000'000'000);
    s.info.channels = std::clamp(in.value("channels", 0), 0, 64);
    s.info.bitsPerSample = std::clamp(in.value("bits", 0), 0, 64);
    const std::string comp = in.value("compression", "none");
    for (Compression c : {Compression::none, Compression::lzw, Compression::deflate, Compression::packbits,
                          Compression::jpeg, Compression::other})
        if (comp == compressionName(c)) s.info.compression = c;
    s.info.dpiX = in.value("dpiX", 0.0);
    s.info.dpiY = in.value("dpiY", 0.0);
    s.info.iccDescription = in.value("iccDescription", "");
    s.iccSha256 = in.value("iccSha256", "");
    const auto& d = j.value("detection", json::object());
    s.detectedAt = d.value("at", "");
    s.expectedCount = d.value("expectedCount", 4);
    s.autoCount = d.value("autoCount", false);
    s.dpiUsed = d.value("dpiUsed", 0.0);
    s.proxyScale = d.value("proxyScale", 1);
    s.warnings = d.value("warnings", std::vector<std::string>{});
    // UX-04 (0.7.0-alpha.4): absent in older projects = not rotated; any integer is taken modulo 4
    const auto& v = j.value("view", json::object());
    const json rot = v.is_object() ? v.value("rotation", json(0)) : json(0);
    s.rotation = rot.is_number_integer() ? ((rot.get<int>() % 4) + 4) % 4 : 0;
    for (const auto& it : j.value("items", json::array()))
        s.items.push_back(itemFrom(it));
    if (j.contains("library")) s.library = libraryMetaFrom(j["library"]);
    if (j.contains("colorReadAs") && j["colorReadAs"].is_string())
        s.colorReadAs = j["colorReadAs"].get<std::string>();
    if (j.contains("captureSource") && j["captureSource"].is_string())
        if (const auto from = j["captureSource"].get<std::string>();
            from == "scan" || from == "copy" || from == "phone")
            s.captureSource = from; // a later version's value stays an unknown key
    s.reduceGlare = j.contains("reduceGlare") && j["reduceGlare"] == true;
    if (j.contains("glareMarks") && j["glareMarks"].is_array())
        for (const json& m : j["glareMarks"])
            if (m.is_object() && m.value("kind", "") == "ellipse")
                if (const Shape e = shapeFrom(m); isValid(e)) s.glareMarks.places.push_back(e.ellipse);
    if (j.contains("glareStrength") && j["glareStrength"].is_number())
        s.glareMarks.strength = std::clamp(j["glareStrength"].get<double>(), 0.0, 1.0);
    s.correctPerspective = !(j.contains("correctPerspective") && j["correctPerspective"] == false);
    s.unknownJson = unknownOf(j, scanJson(s));
    return s;
}

json settingsJson(const ProjectSettings& s) {
    json j = {{"expectedCount", s.expectedCount},
              {"autoCount", s.autoCount},
              {"safetyMarginPx", s.safetyMarginPx},
              {"exportFolder", s.exportFolder},
              {"exportFormat", s.exportFormat},
              {"exportBits", s.exportBits},
              {"exportCompression", s.exportCompression},
              {"colorPolicy", s.colorPolicy},
              {"privacy", s.privacy}};
    if (!s.outputJson.empty()) {
        try {
            j["output"] = json::parse(s.outputJson);
        } catch (...) {
        }
    }
    mergeUnknown(j, s.unknownJson);
    return j;
}

int schemaVersion(const std::string& schema, const std::string& prefix) {
    if (schema.rfind(prefix, 0) != 0) return -1;
    try {
        return std::stoi(schema.substr(prefix.size()));
    } catch (...) {
        return -1;
    }
}

const std::vector<std::string> kKnownProjectKeys = {"schema",        "projectId",  "name",     "createdAt",
                                                    "modifiedAt",    "app",        "settings", "scans",
                                                    "exportRecords", "iccProfiles"};

} // namespace

// ---------------------------------------------------------------------------------------------------
Project newProject(const std::string& name) {
    Project p;
    p.projectId = newUuid();
    p.name = name;
    p.createdAt = p.modifiedAt = isoDateTimeNowUtc();
    return p;
}

std::string projectToJson(const Project& p) {
    json j;
    j["schema"] = "fk.project/" + std::to_string(kProjectSchemaVersion);
    j["projectId"] = p.projectId;
    j["name"] = p.name;
    j["createdAt"] = p.createdAt;
    j["modifiedAt"] = p.modifiedAt;
    j["app"] = {{"name", product::kName}, {"version", product::kVersion}};
    j["settings"] = settingsJson(p.settings);
    j["scans"] = json::array();
    for (const auto& s : p.scans)
        j["scans"].push_back(scanJson(s));
    // export records (UX-07, U003): the geometry, colour and file identity of every export, so relinking
    // needs no sidecar next to the graded file. A top-level key: older versions keep it verbatim (unknown
    // keys).
    if (!p.exportRecords.empty() || !p.unparsedExportRecords.empty()) {
        json recs = json::array();
        for (const auto& r : p.exportRecords)
            recs.push_back(sidecarJson(r));
        for (const auto& raw : p.unparsedExportRecords) {
            try {
                recs.push_back(json::parse(raw));
            } catch (...) {
            }
        }
        j["exportRecords"] = std::move(recs);
    }
    // FK-003: profiles chosen to interpret graded files (a new top-level key; earlier versions keep it
    // verbatim)
    if (!p.iccProfiles.empty()) {
        json profiles = json::array();
        for (const auto& [sha, bytes] : p.iccProfiles)
            profiles.push_back(
                {{"sha256", sha}, {"description", iccDescription(bytes)}, {"data", base64Encode(bytes)}});
        j["iccProfiles"] = std::move(profiles);
    }
    if (!p.unknownJson.empty()) {
        try {
            const json extra = json::parse(p.unknownJson);
            for (auto it = extra.begin(); it != extra.end(); ++it)
                j[it.key()] = it.value();
        } catch (...) {
        }
    }
    finiteNumbers(j);
    return jsonText(j, 2);
}

Result<Project> projectFromJson(const std::string& text, OpenMode* mode) {
    json j;
    try {
        j = json::parse(text);
    } catch (const std::exception& e) {
        return makeError(Errc::parse_error, "The project file is damaged", e.what());
    }
    try {
        const int v = schemaVersion(j.value("schema", ""), "fk.project/");
        if (v < 1) return makeError(Errc::parse_error, "Not a FrameKeeper project file");
        if (mode) *mode = v > kProjectSchemaVersion ? OpenMode::read_only : OpenMode::read_write;
        // (v1 is the first schema; future migrations vN→vN+1 run here.)
        Project p;
        p.schema = j["schema"].get<std::string>();
        p.projectId = j.at("projectId").get<std::string>();
        p.name = j.value("name", "");
        p.createdAt = j.value("createdAt", "");
        p.modifiedAt = j.value("modifiedAt", "");
        if (j.contains("app") && j["app"].is_object() && j["app"].contains("version") &&
            j["app"]["version"].is_string())
            p.savedBy = j["app"]["version"].get<std::string>();
        if (j.contains("settings")) {
            const auto& s = j["settings"];
            p.settings.expectedCount = s.value("expectedCount", 4);
            p.settings.autoCount = s.value("autoCount", true);
            p.settings.safetyMarginPx = s.value("safetyMarginPx", 1.0);
            p.settings.exportFolder = s.value("exportFolder", "");
            p.settings.exportFormat = s.value("exportFormat", "tif");
            p.settings.exportBits = s.value("exportBits", 0);
            p.settings.exportCompression = s.value("exportCompression", "lzw");
            p.settings.colorPolicy = s.value("colorPolicy", "keep");
            p.settings.privacy = s.value("privacy", "keep_all_safe");
            if (s.contains("output") && s["output"].is_object())
                p.settings.outputJson = jsonText(s["output"]);
            p.settings.unknownJson = unknownOf(s, settingsJson(p.settings));
        }
        for (const auto& s : j.value("scans", json::array()))
            p.scans.push_back(scanFrom(s));
        for (const auto& r : j.value("exportRecords", json::array())) {
            auto rec = sidecarFromJson(r);
            if (rec)
                p.exportRecords.push_back(std::move(*rec));
            else
                p.unparsedExportRecords.push_back(jsonText(r)); // kept verbatim (e.g. a newer record schema)
        }
        for (const auto& e : j.value("iccProfiles", json::array())) {
            if (!e.is_object()) continue;
            auto bytes = base64Decode(e.value("data", ""));
            // kept only when the bytes are what the key says (a damaged entry is dropped, never guessed)
            if (bytes && !bytes->empty() && sha256Hex(bytes->data(), bytes->size()) == e.value("sha256", ""))
                p.iccProfiles[e.value("sha256", "")] = std::move(*bytes);
        }
        json extra = json::object();
        for (auto it = j.begin(); it != j.end(); ++it)
            if (std::find(kKnownProjectKeys.begin(), kKnownProjectKeys.end(), it.key()) ==
                kKnownProjectKeys.end())
                extra[it.key()] = it.value();
        if (!extra.empty()) p.unknownJson = jsonText(extra);
        return p;
    } catch (const std::exception& e) {
        return makeError(Errc::parse_error, "The project file is damaged", e.what());
    }
}

Result<Project> loadProject(const std::filesystem::path& path, OpenMode* mode) {
    auto text = readTextFile(path);
    if (!text) return text.error();
    auto p = projectFromJson(*text, mode);
    if (!p) {
        Error e = p.error();
        if (e.code == Errc::parse_error)
            if (auto bak = usableBackup(path))
                e.detail = "a backup from the last save is available: " + pathToUtf8(bak->filename()) +
                           (e.detail.empty() ? std::string() : "; " + e.detail);
        return e;
    }
    resolveScanPaths(*p, path.parent_path());
    importSidecarRecords(*p);
    return p;
}

int importSidecarRecords(Project& p) {
    // Projects from before U003 kept export geometry only in `.fk.json` files beside the exports. Copy each
    // one that is still readable into the project so relinking no longer depends on it (saved with the
    // project).
    int n = 0;
    for (const auto& s : p.scans)
        for (const auto& it : s.items)
            for (const auto& ev : it.edits) {
                if (ev.sidecar.empty() || findExportRecord(p, ev.editVersionId)) continue;
                auto sc = loadSidecar(pathFromUtf8(ev.sidecar));
                if (!sc || sc->editVersionId != ev.editVersionId) continue;
                p.exportRecords.push_back(std::move(*sc));
                ++n;
            }
    return n;
}

std::optional<std::filesystem::path> usableBackup(const std::filesystem::path& projectPath) {
    auto bak = projectPath;
    bak += ".bak";
    std::error_code ec;
    if (!std::filesystem::exists(bak, ec)) return std::nullopt;
    auto text = readTextFile(bak);
    if (!text || !projectFromJson(*text)) return std::nullopt;
    return bak;
}

Result<std::filesystem::path> setAsideDamaged(const std::filesystem::path& projectPath) {
    std::string stamp = isoDateTimeNowUtc(); // 2026-10-30T18:00:00Z → 20261030-180000
    stamp.erase(
        std::remove_if(stamp.begin(), stamp.end(), [](char c) { return c == '-' || c == ':' || c == 'Z'; }),
        stamp.end());
    std::replace(stamp.begin(), stamp.end(), 'T', '-');
    auto aside = projectPath;
    aside += ".damaged-" + stamp;
    std::error_code ec;
    for (int i = 2; std::filesystem::exists(aside, ec); ++i) {
        aside = projectPath;
        aside += ".damaged-" + stamp + "-" + std::to_string(i);
    }
    std::filesystem::rename(projectPath, aside, ec);
    if (ec) return makeError(Errc::io_write, "Cannot move the damaged project aside", systemErrorText(ec));
    return aside;
}

Status saveProject(const Project& p, const std::filesystem::path& path) {
    Project copy = p;
    copy.modifiedAt = isoDateTimeNowUtc();
    // keep relative paths current for portability, always with '/' (RFC-0018 §7: a folder moved between macOS
    // and Windows with its scans still resolves; Windows reads '/' as well)
    for (auto& s : copy.scans) {
        std::error_code ec;
        auto rel = std::filesystem::relative(pathFromUtf8(s.path), path.parent_path(), ec);
        if (!ec && !rel.empty()) {
            const auto g = rel.generic_u8string();
            s.relPath = std::string(reinterpret_cast<const char*>(g.data()), g.size());
        }
    }
    // FK-008: the previous file becomes the backup only when it is a readable project — a damaged file never
    // replaces a good backup
    bool previousIsGood = false;
    std::error_code ec;
    if (std::filesystem::exists(path, ec)) {
        auto text = readTextFile(path);
        previousIsGood = text && projectFromJson(*text).ok();
    }
    return writeFileAtomic(path, projectToJson(copy), previousIsGood);
}

void resolveScanPaths(Project& p, const std::filesystem::path& projectDir) {
    for (auto& s : p.scans) {
        std::error_code ec;
        // A-L-L12: only a path that is absolute here is looked at as it is. A Mac path (/Users/…) means the
        // current drive on Windows and a Windows path (C:\…) a name in the working folder on macOS: either
        // can find another file of the same name; the relative path finds the scan
        const std::filesystem::path recorded = pathFromUtf8(s.path);
        if (recorded.is_absolute() && std::filesystem::exists(recorded, ec)) {
            s.missing = false;
            // cheap here (no reading): a different size is a different file; content is verified by
            // verifyScans
            const uint64_t size = std::filesystem::file_size(recorded, ec);
            if (!ec && s.fingerprint.size != 0 && size != s.fingerprint.size) {
                s.changed = true;
                s.changeReason = "size";
            }
            continue;
        }
        if (!s.relPath.empty()) {
            // versions before 0.8 wrote Windows separators on Windows; on macOS a '\' is part of a name
            std::string slashed = s.relPath;
            std::replace(slashed.begin(), slashed.end(), '\\', '/');
            bool found = false;
            for (const std::string& rel : {s.relPath, slashed}) {
                const auto cand = projectDir / pathFromUtf8(rel);
                if (std::filesystem::exists(cand, ec)) {
                    s.path = normalizePathText(pathToUtf8(std::filesystem::weakly_canonical(cand, ec)));
                    s.missing = false;
                    found = true;
                    break;
                }
            }
            if (found) continue;
        }
        s.missing = true;
    }
}

void updateCountWarning(ScanRecord& s) {
    auto isCount = [](const std::string& w) { return w.rfind("count_mismatch", 0) == 0; };
    s.warnings.erase(std::remove_if(s.warnings.begin(), s.warnings.end(), isCount), s.warnings.end());
    for (auto& it : s.items)
        it.reasons.erase(std::remove(it.reasons.begin(), it.reasons.end(), "count_mismatch"),
                         it.reasons.end());
    if (s.autoCount || (s.items.empty() && s.detectedAt.empty())) return;
    if (static_cast<int>(s.items.size()) != s.expectedCount) {
        s.warnings.push_back("count_mismatch: found " + std::to_string(s.items.size()) + ", expected " +
                             std::to_string(s.expectedCount));
        for (auto& it : s.items)
            it.reasons.push_back("count_mismatch");
    }
}

int exportTurns(const ScanRecord& scan, const ItemRecord& item, bool applyUpright) {
    return ((applyUpright ? item.upright : scan.rotation) % 4 + 4) % 4;
}

void rotateScanView(ScanRecord& s, int delta) {
    s.rotation = ((s.rotation + delta) % 4 + 4) % 4;
}

int verifyScans(Project& p, const CancelToken* cancel) {
    int n = 0;
    for (auto& s : p.scans) {
        if (s.missing || (cancel && cancel->cancelled())) continue;
        const IdentityCheck c = verifyFileIdentity(pathFromUtf8(s.path), s.fingerprint, cancel);
        s.changed = c.state == Identity::changed;
        s.changeReason = s.changed ? c.reason : std::string();
        if (c.state == Identity::missing) s.missing = true;
        if (s.changed) ++n;
    }
    return n;
}

int relocateScans(Project& p, const std::filesystem::path& projectDir, const std::filesystem::path& folder,
                  const CancelToken* cancel) {
    namespace fs = std::filesystem;
    resolveScanPaths(p, projectDir);
    int found = 0;
    std::error_code ec;
    auto stopped = [cancel] { return cancel && cancel->cancelled(); };
    auto take = [&](ScanRecord& s, const fs::path& hit) {
        s.path = normalizePathText(pathToUtf8(hit));
        s.missing = false;
        s.changed = false;
        s.changeReason.clear();
        ++found;
    };
    std::vector<ScanRecord*> wanted;
    for (auto& s : p.scans) {
        if (stopped()) return found;
        if (!s.missing && !s.changed) continue; // FK-007: a replaced file is looked for like a missing one
        const auto direct = folder / pathFromUtf8(s.path).filename();
        if (fs::is_regular_file(direct, ec)) {
            auto fp = fingerprintFile(direct);
            if (fp && *fp == s.fingerprint) {
                take(s, direct);
                continue;
            }
        }
        wanted.push_back(&s);
    }
    // one walk for all of them, folder by folder: a folder that cannot be read (.Spotlight-V100, System
    // Volume Information, a share that went away) is passed over, where a recursive iterator ends. Links to
    // folders are not followed.
    std::vector<fs::path> folders{folder};
    while (!wanted.empty() && !folders.empty() && !stopped()) {
        const fs::path dir = std::move(folders.back());
        folders.pop_back();
        std::error_code walk;
        for (auto it = fs::directory_iterator(dir, walk); !walk && it != fs::directory_iterator();
             it.increment(walk)) {
            if (wanted.empty() || stopped()) break;
            if (fs::is_directory(it->symlink_status(ec))) {
                folders.push_back(it->path());
                continue;
            }
            if (!it->is_regular_file(ec)) continue;
            const uint64_t size = it->file_size(ec);
            if (ec || std::none_of(wanted.begin(), wanted.end(),
                                   [size](const ScanRecord* s) { return s->fingerprint.size == size; }))
                continue;
            const auto fp = fingerprintFile(it->path());
            if (!fp) continue;
            std::erase_if(wanted, [&](ScanRecord* s) {
                if (!(*fp == s->fingerprint)) return false;
                take(*s, it->path());
                return true;
            });
        }
    }
    return found;
}

ItemRecord itemFromDetection(const DetectedItem& d, int index) {
    ItemRecord it;
    it.itemId = newUuid();
    it.index = index;
    it.label = itemLabel(index);
    it.filmType = d.filmTypeId;
    it.outer = d.outer;
    it.cornerRadiusPx = d.cornerRadiusPx;
    it.inner = d.inner;
    it.detectedOuter = d.outer;
    it.detectedInner = d.inner;
    it.upright = d.upright;
    it.confidence = d.confidence;
    it.outerConfidence = d.outerConfidence;
    it.innerConfidence = d.innerConfidence;
    it.reasons = d.reasons;
    it.reviewed = false; // W-12 (#70): a person's mark only; detection never sets it, however confident
    it.perspective = std::find(d.reasons.begin(), d.reasons.end(), "perspective") != d.reasons.end();
    const bool templ = std::find(d.reasons.begin(), d.reasons.end(), "template") != d.reasons.end();
    it.outerSource = it.innerSource = templ ? BoundarySource::templated : BoundarySource::automatic;
    return it;
}

ScanRecord* findScan(Project& p, const std::string& scanId) {
    for (auto& s : p.scans)
        if (s.scanId == scanId) return &s;
    return nullptr;
}

ItemRecord* findItem(Project& p, const std::string& itemId, ScanRecord** scanOut) {
    for (auto& s : p.scans)
        for (auto& it : s.items)
            if (it.itemId == itemId) {
                if (scanOut) *scanOut = &s;
                return &it;
            }
    return nullptr;
}

// ---------------------------------------------------------------------------------------------------
// sidecar
Sidecar makeSidecar(const Project& p, const ScanRecord& s, const ItemRecord& it, const EditVersion& ev,
                    const ExportReport& rep) {
    Sidecar sc;
    sc.projectId = p.projectId;
    sc.scanId = s.scanId;
    sc.itemId = it.itemId;
    sc.editVersionId = ev.editVersionId;
    sc.label = it.label;
    sc.version = ev.version;
    sc.scanFile = pathToUtf8(pathFromUtf8(s.path).filename());
    sc.scanFingerprint = s.fingerprint;
    sc.inner = it.inner;
    sc.outer = it.outer;
    sc.geometry = rep.geometry;
    sc.sourceSize = {s.info.width, s.info.height};
    sc.exportSize = rep.size;
    sc.bits = rep.bits;
    sc.channels = rep.channels;
    sc.iccDescription = rep.iccDescription;
    sc.iccSha256 = rep.iccSha256;
    sc.dpiX = rep.dpiX;
    sc.dpiY = rep.dpiY;
    sc.fileName = pathToUtf8(rep.output.filename());
    sc.fileSha256 = rep.sha256;
    sc.signature = rep.signature;
    sc.software = productNameAndVersion();
    sc.exportedAt = ev.exportedAt.empty() ? isoDateTimeNowUtc() : ev.exportedAt;
    return sc;
}

namespace {
json sidecarJson(const Sidecar& s) {
    json j;
    j["schema"] = "fk.sidecar/" + std::to_string(kSidecarSchemaVersion);
    j["projectId"] = s.projectId;
    j["scanId"] = s.scanId;
    j["scanFingerprint"] = fpJson(s.scanFingerprint);
    j["scanFile"] = s.scanFile;
    j["itemId"] = s.itemId;
    j["editVersionId"] = s.editVersionId;
    j["version"] = s.version;
    j["label"] = s.label;
    j["inner"] = shapeJson(s.inner);
    j["outer"] = shapeJson(s.outer);
    j["geometry"] = {{"mode", geometryModeName(s.geometry.mode)},
                     {"upright", s.geometry.upright},
                     {"angle", s.geometry.angleRad},
                     {"scale", s.geometry.scale},
                     {"resampled", s.geometry.resampled},
                     {"outToScan", matJson(s.geometry.outToScan)},
                     {"scanToOut", matJson(s.geometry.scanToOut)},
                     {"sourceRect", json::array({s.geometry.sourceRect.x, s.geometry.sourceRect.y,
                                                 s.geometry.sourceRect.w, s.geometry.sourceRect.h})}};
    j["sourceSize"] = json::array({s.sourceSize.w, s.sourceSize.h});
    j["exportSize"] = json::array({s.exportSize.w, s.exportSize.h});
    j["bits"] = s.bits;
    j["channels"] = s.channels;
    j["icc"] = {{"description", s.iccDescription}, {"sha256", s.iccSha256}};
    j["dpi"] = json::array({s.dpiX, s.dpiY});
    j["file"] = {{"name", s.fileName}, {"sha256", s.fileSha256}};
    j["signature"] = encodeSignature(s.signature);
    j["software"] = s.software;
    j["exportedAt"] = s.exportedAt;
    if (s.origin != "export") j["origin"] = s.origin; // absent = export (files of earlier versions)
    mergeUnknown(j, s.unknownJson);
    return j;
}

Result<Sidecar> sidecarFromJson(const json& j) {
    try {
        const int v = schemaVersion(j.value("schema", ""), "fk.sidecar/");
        if (v < 1) return makeError(Errc::parse_error, "Not a FrameKeeper sidecar");
        if (v > kSidecarSchemaVersion)
            return makeError(Errc::version_too_new, "Sidecar was written by a newer version");
        Sidecar s;
        s.projectId = j.at("projectId").get<std::string>();
        s.scanId = j.at("scanId").get<std::string>();
        s.scanFingerprint = fpFrom(j.value("scanFingerprint", json::object()));
        s.scanFile = j.value("scanFile", "");
        s.itemId = j.at("itemId").get<std::string>();
        s.editVersionId = j.value("editVersionId", "");
        s.version = j.value("version", 0);
        s.label = j.value("label", "");
        s.inner = shapeFrom(j.at("inner"));
        s.outer = shapeFrom(j.at("outer"));
        const auto& g = j.at("geometry");
        const std::string mode = g.value("mode", "pixel_crop");
        s.geometry.mode = mode == "straightened"    ? GeometryMode::straightened
                          : mode == "standard_size" ? GeometryMode::standard_size
                                                    : GeometryMode::pixel_crop;
        s.geometry.upright = g.value("upright", 0);
        s.geometry.angleRad = g.value("angle", 0.0);
        s.geometry.scale = g.value("scale", 1.0);
        s.geometry.resampled = g.value("resampled", false);
        s.geometry.outToScan = matFrom(g.at("outToScan"));
        s.geometry.scanToOut = matFrom(g.at("scanToOut"));
        const auto& sr = g.at("sourceRect");
        s.geometry.sourceRect = {sr.at(0).get<int64_t>(), sr.at(1).get<int64_t>(), sr.at(2).get<int64_t>(),
                                 sr.at(3).get<int64_t>()};
        s.sourceSize = {j.at("sourceSize").at(0).get<int64_t>(), j.at("sourceSize").at(1).get<int64_t>()};
        s.exportSize = {j.at("exportSize").at(0).get<int64_t>(), j.at("exportSize").at(1).get<int64_t>()};
        s.geometry.outSize = s.exportSize;
        s.bits = j.value("bits", 0);
        s.channels = j.value("channels", 0);
        s.iccDescription = j.value("icc", json::object()).value("description", "");
        s.iccSha256 = j.value("icc", json::object()).value("sha256", "");
        s.dpiX = j.at("dpi").at(0).get<double>();
        s.dpiY = j.at("dpi").at(1).get<double>();
        s.fileName = j.value("file", json::object()).value("name", "");
        s.fileSha256 = j.value("file", json::object()).value("sha256", "");
        if (j.contains("signature")) {
            auto sig = decodeSignature(j["signature"].get<std::string>());
            if (sig) s.signature = *sig;
        }
        s.software = j.value("software", "");
        s.exportedAt = j.value("exportedAt", "");
        s.origin = j.value("origin", "export");
        json known = sidecarJson(s);
        known["origin"] = s.origin; // read even when it is the default
        s.unknownJson = unknownOf(j, known);
        return s;
    } catch (const std::exception& e) {
        return makeError(Errc::parse_error, "The sidecar file is damaged", e.what());
    }
}
} // namespace

Status saveSidecar(const Sidecar& s, const std::filesystem::path& path) {
    json j = sidecarJson(s);
    finiteNumbers(j);
    return writeFileAtomic(path, jsonText(j, 2), false);
}

Result<Sidecar> loadSidecar(const std::filesystem::path& path) {
    auto text = readTextFile(path);
    if (!text) return text.error();
    json j;
    try {
        j = json::parse(*text);
    } catch (const std::exception& e) {
        return makeError(Errc::parse_error, "The sidecar file is damaged", e.what());
    }
    return sidecarFromJson(j);
}

const Sidecar* findExportRecord(const Project& p, const std::string& editVersionId) {
    if (editVersionId.empty()) return nullptr;
    for (const auto& r : p.exportRecords)
        if (r.editVersionId == editVersionId) return &r;
    return nullptr;
}

Result<Sidecar> exportRecordFor(const Project& p, const EditVersion& ev) {
    if (const Sidecar* r = findExportRecord(p, ev.editVersionId)) return *r;
    if (!ev.sidecar.empty()) return loadSidecar(pathFromUtf8(ev.sidecar));
    return makeError(Errc::not_found, "No export record for this file in the project");
}

std::string sidecarPathFor(const std::string& imagePathUtf8) {
    const auto p = pathFromUtf8(imagePathUtf8);
    return pathToUtf8(p.parent_path() / pathFromUtf8(pathToUtf8(p.stem()) + product::kSidecarSuffix));
}

// ---------------------------------------------------------------------------------------------------
// relink
RelinkCandidate findMatch(const std::filesystem::path& edited, const Project& p) {
    RelinkCandidate c;
    auto fill = [&](const std::string& itemId, const std::string& evId, MatchSource src) -> bool {
        for (const auto& s : p.scans)
            for (const auto& it : s.items) {
                if (it.itemId != itemId) continue;
                c.source = src;
                c.scanId = s.scanId;
                c.itemId = it.itemId;
                c.editVersionId = evId;
                const EditVersion* ev = nullptr;
                for (const auto& e : it.edits)
                    if (e.editVersionId == evId) ev = &e;
                if (!ev && !it.edits.empty()) ev = &it.edits.back();
                if (ev) {
                    if (c.editVersionId.empty()) c.editVersionId = ev->editVersionId;
                    auto sc = exportRecordFor(p, *ev);
                    if (sc) c.sidecar = *sc;
                }
                return true;
            }
        return false;
    };
    // 1. XMP
    auto xmp = readXmpPacket(edited);
    if (xmp && !xmp->empty()) {
        const XmpIds ids = parseXmpIds(*xmp);
        if (!ids.itemId.empty() && fill(ids.itemId, ids.editVersionId, MatchSource::xmp)) return c;
    }
    // 2. sidecar next to the file (editor suffixes stripped)
    const std::string stem = pathToUtf8(edited.stem());
    for (const std::string& cand : sidecarStemCandidates(stem)) {
        const auto sp = edited.parent_path() / pathFromUtf8(cand + product::kSidecarSuffix);
        auto sc = loadSidecar(sp);
        if (!sc) continue;
        if (fill(sc->itemId, sc->editVersionId, MatchSource::sidecar)) {
            c.sidecar = *sc;
            return c;
        }
    }
    // 3. file name pattern
    if (auto e = parseEditFileName(stem)) {
        for (const auto& s : p.scans) {
            if (exportStem(s.path) != e->scanStem) continue;
            for (const auto& it : s.items) {
                if (it.index != e->itemIndex) continue;
                std::string evId;
                int latest = 0; // N-1b (#89): no version in the name: the latest export
                for (const auto& ev : it.edits)
                    if (e->version > 0 ? ev.version == e->version : ev.version > latest) {
                        evId = ev.editVersionId;
                        latest = ev.version;
                    }
                fill(it.itemId, evId, MatchSource::file_name);
                return c;
            }
        }
    }
    return c;
}

RelinkCheck checkEdited(const Sidecar& sc, const ImageBuffer& edited, const ImageInfo& info) {
    RelinkCheck r;
    const SizeI e{edited.width(), edited.height()};
    const SizeI ex = sc.exportSize;
    const CompositeCheck g = checkEditedGeometry(ex, edited, sc.bits);
    r.sizeMatches = g.sizeMatches;
    r.aspectMatches = g.aspectMatches;
    r.depthLower = edited.bits() < sc.bits;
    r.iccMissing = info.icc.empty() && !sc.iccSha256.empty();
    r.iccInvalid = !info.icc.empty() && !Profile::fromIcc(info.icc).ok();
    r.iccDiffers = !info.icc.empty() && sha256Hex(info.icc.data(), info.icc.size()) != sc.iccSha256;
    // turns whose size fits: same orientation {0,2}, swapped {1,3}, both for a square image area
    auto fits = [&](SizeI t) {
        if (e.w <= 0 || e.h <= 0 || t.w <= 0 || t.h <= 0) return false;
        return std::abs((static_cast<double>(e.w) / e.h) / (static_cast<double>(t.w) / t.h) - 1.0) < 0.005;
    };
    if (fits(ex)) r.allowedRotations.insert(r.allowedRotations.end(), {0, 2});
    if (fits({ex.h, ex.w})) r.allowedRotations.insert(r.allowedRotations.end(), {1, 3});
    std::sort(r.allowedRotations.begin(), r.allowedRotations.end());
    const Signature es = computeSignature(edited);
    for (int k = 0; k < 4; ++k)
        r.rotationScores[static_cast<size_t>(k)] = compareSignatures(rotateSignature(sc.signature, k), es);
    std::vector<int> cand = r.allowedRotations;
    if (cand.empty()) cand = {0, 1, 2, 3};
    int bestK = cand.front();
    for (int k : cand)
        if (r.rotationScores[static_cast<size_t>(k)] > r.rotationScores[static_cast<size_t>(bestK)])
            bestK = k;
    double second = -2;
    for (int k : cand)
        if (k != bestK) second = std::max(second, r.rotationScores[static_cast<size_t>(k)]);
    r.suggestedRotate = bestK;
    r.signatureScore = r.rotationScores[static_cast<size_t>(bestK)];
    r.signaturePass = r.signatureScore >= kSignatureMatchThreshold;
    r.rotationReliable = r.signaturePass && r.signatureScore - second >= kOrientationMargin;
    if (r.allowedRotations.empty()) {
        r.actionsNeeded.push_back("manual_alignment");
    } else {
        if (!r.rotationReliable)
            r.actionsNeeded.push_back("choose_rotation");
        else if (bestK != 0)
            r.actionsNeeded.push_back("rotate");
        const SizeI target = (bestK & 1) ? SizeI{ex.h, ex.w} : ex;
        if (!(e == target)) r.actionsNeeded.push_back("scale");
    }
    if (r.depthLower) r.actionsNeeded.push_back("accept_lower_depth");
    if (r.iccMissing || r.iccInvalid) r.actionsNeeded.push_back("choose_icc");
    if (!r.signaturePass) r.actionsNeeded.push_back("confirm_content");
    return r;
}

// ---------------------------------------------------------------------------------------------------
// templates
Status saveTemplate(const Template& t, const std::filesystem::path& path) {
    json j;
    j["schema"] = "fk.template/" + std::to_string(kTemplateSchemaVersion);
    j["templateId"] = t.templateId.empty() ? newUuid() : t.templateId;
    j["name"] = t.name;
    j["createdDpi"] = t.createdDpi;
    j["scanSize"] = json::array({t.scanSize.w, t.scanSize.h});
    j["slots"] = json::array();
    for (const auto& s : t.slots) {
        json outer = json::array();
        for (auto& p : s.outer)
            outer.push_back(vec(p));
        j["slots"].push_back(
            {{"index", s.index}, {"filmType", s.filmType}, {"outer", outer}, {"inner", shapeJson(s.inner)}});
    }
    finiteNumbers(j);
    return writeFileAtomic(path, jsonText(j, 2), false);
}

Result<Template> loadTemplate(const std::filesystem::path& path, OpenMode* mode) {
    auto text = readTextFile(path);
    if (!text) return text.error();
    try {
        const json j = json::parse(*text);
        const int v = schemaVersion(j.value("schema", ""), "fk.template/");
        if (v < 1) return makeError(Errc::parse_error, "Not a FrameKeeper template");
        if (mode) *mode = v > kTemplateSchemaVersion ? OpenMode::read_only : OpenMode::read_write;
        Template t;
        t.schema = j["schema"].get<std::string>();
        t.templateId = j.value("templateId", "");
        t.name = j.value("name", "");
        t.createdDpi = j.value("createdDpi", 0.0);
        t.scanSize = {j.at("scanSize").at(0).get<int64_t>(), j.at("scanSize").at(1).get<int64_t>()};
        for (const auto& s : j.at("slots")) {
            TemplateSlot sl;
            sl.index = s.value("index", 0);
            sl.filmType = s.value("filmType", "");
            for (int i = 0; i < 4; ++i)
                sl.outer[i] = vecFrom(s.at("outer").at(i));
            sl.inner = shapeFrom(s.at("inner"));
            t.slots.push_back(sl);
        }
        if (t.slots.empty()) return makeError(Errc::parse_error, "Template has no slots");
        return t;
    } catch (const std::exception& e) {
        return makeError(Errc::parse_error, "The template file is damaged", e.what());
    }
}

} // namespace fk
