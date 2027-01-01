// Libraries (RFC-0018, PRD F16, docs/project-format.md §Libraries).
#include "fk/library.hpp"

#include "file_safety.hpp"
#include "fk/color.hpp"
#include "fk/image_io.hpp"
#include "fk/metadata.hpp"
#include "fk/product_info.hpp"
#include "fk/util.hpp"
#include "sink_base.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <sstream>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#else
#if defined(__APPLE__)
#include <libproc.h>
#endif
#include <fcntl.h>
#include <pwd.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fk {

namespace {
/// a lock is written by its process once it runs; clocks of file systems and of processes differ a little
constexpr int64_t kLockProcessStartSlackSeconds = 5;
} // namespace

using json = nlohmann::ordered_json;
namespace fs = std::filesystem;

namespace {

constexpr const char* kManifestFile = "library.json";
constexpr const char* kCatalogFile = "catalog.fkproj";
constexpr const char* kLockFile = "library.lock";
constexpr const char* kBackupDir = "backups";
constexpr const char* kCacheDir = "cache";
constexpr const char* kBackupPrefix = "catalog-";

/// JSON text whatever the strings hold (as in project.cpp): bytes that are no UTF-8 become U+FFFD.
std::string jsonText(const json& j, int indent = -1) {
    return j.dump(indent, ' ', false, json::error_handler_t::replace);
}

std::string now(const std::string& nowUtc) {
    return nowUtc.empty() ? isoDateTimeNowUtc() : nowUtc;
}

// 2026-11-12T21:58:03Z → 20261112-215803 (file names: sortable, no ':' for Windows)
std::string stampOf(const std::string& iso) {
    std::string s;
    for (char c : iso)
        if (std::isdigit(static_cast<unsigned char>(c))) s += c;
    if (s.size() < 14) return s;
    return s.substr(0, 8) + "-" + s.substr(8, 6);
}
int64_t epochOfStamp(const std::string& stamp) { // inverse of stampOf
    if (stamp.size() < 15 || stamp[8] != '-') return -1;
    const std::string iso = stamp.substr(0, 4) + "-" + stamp.substr(4, 2) + "-" + stamp.substr(6, 2) + "T" +
                            stamp.substr(9, 2) + ":" + stamp.substr(11, 2) + ":" + stamp.substr(13, 2) + "Z";
    return isoUtcToEpoch(iso);
}

std::string genericRelative(const fs::path& target, const fs::path& base) {
    std::error_code ec;
    const fs::path rel = fs::relative(target, base, ec);
    if (ec || rel.empty()) return {};
    const auto g = rel.generic_u8string();
    return std::string(reinterpret_cast<const char*>(g.data()), g.size());
}

int schemaNumber(const std::string& schema, const std::string& prefix) {
    if (schema.rfind(prefix, 0) != 0) return -1;
    try {
        return std::stoi(schema.substr(prefix.size()));
    } catch (...) {
        return -1;
    }
}

// ---- manifest
// -----------------------------------------------------------------------------------------------
const std::vector<std::string> kManifestKeys = {"schema",     "libraryId", "name",      "cover",
                                                "sources",    "sort",      "createdAt", "openedAt",
                                                "modifiedAt", "counts",    "app"};

std::string manifestToJson(const LibraryManifest& m) {
    json j;
    j["schema"] = "fk.library/" + std::to_string(kLibrarySchemaVersion);
    j["libraryId"] = m.libraryId;
    j["name"] = m.name;
    j["cover"] = m.cover;
    j["sources"] = json::array();
    for (const auto& s : m.sources)
        j["sources"].push_back({{"path", normalizePathText(s.path)}, {"relPath", s.relPath}});
    j["sort"] = json::object();
    if (!m.sortJson.empty()) {
        try {
            const json s = json::parse(m.sortJson);
            if (s.is_object()) j["sort"] = s;
        } catch (...) {
        }
    }
    j["createdAt"] = m.createdAt;
    j["openedAt"] = m.openedAt;
    j["modifiedAt"] = m.modifiedAt;
    if (m.scanCount >= 0) j["counts"] = {{"scans", m.scanCount}, {"prints", m.printCount}};
    j["app"] = {{"name", product::kName}, {"version", product::kVersion}};
    if (!m.unknownJson.empty()) {
        try {
            const json extra = json::parse(m.unknownJson);
            for (auto it = extra.begin(); it != extra.end(); ++it)
                if (!j.contains(it.key())) j[it.key()] = it.value();
        } catch (...) {
        }
    }
    return jsonText(j, 2);
}

Result<LibraryManifest> manifestFromJson(const std::string& text, OpenMode* mode) {
    json j;
    try {
        j = json::parse(text);
    } catch (const std::exception& e) {
        return makeError(Errc::parse_error, "The library file is damaged", e.what());
    }
    try {
        if (!j.is_object()) return makeError(Errc::parse_error, "The library file is damaged");
        const int v = schemaNumber(j.value("schema", ""), "fk.library/");
        if (v < 1) return makeError(Errc::parse_error, "Not a FrameKeeper library file");
        if (mode) *mode = v > kLibrarySchemaVersion ? OpenMode::read_only : OpenMode::read_write;
        LibraryManifest m;
        m.libraryId = j.at("libraryId").get<std::string>();
        m.name = j.value("name", "");
        m.cover = j.value("cover", "");
        for (const auto& s : j.value("sources", json::array()))
            if (s.is_object())
                m.sources.push_back({normalizePathText(s.value("path", "")), s.value("relPath", "")});
        if (j.contains("sort") && j["sort"].is_object() && !j["sort"].empty())
            m.sortJson = jsonText(j["sort"]);
        m.createdAt = j.value("createdAt", "");
        m.openedAt = j.value("openedAt", "");
        m.modifiedAt = j.value("modifiedAt", "");
        if (j.contains("counts") && j["counts"].is_object()) {
            const json sc = j["counts"].value("scans", json(-1)), pc = j["counts"].value("prints", json(-1));
            m.scanCount = sc.is_number_integer() ? sc.get<int>() : -1;
            m.printCount = pc.is_number_integer() ? pc.get<int>() : -1;
        }
        if (j.contains("app") && j["app"].is_object() && j["app"].contains("version") &&
            j["app"]["version"].is_string())
            m.savedBy = j["app"]["version"].get<std::string>();
        json extra = json::object();
        for (auto it = j.begin(); it != j.end(); ++it)
            if (std::find(kManifestKeys.begin(), kManifestKeys.end(), it.key()) == kManifestKeys.end())
                extra[it.key()] = it.value();
        if (!extra.empty()) m.unknownJson = jsonText(extra);
        return m;
    } catch (const std::exception& e) {
        return makeError(Errc::parse_error, "The library file is damaged", e.what());
    }
}

Result<LibraryManifest> readManifest(const fs::path& file, OpenMode* mode) {
    auto text = readTextFile(file);
    if (!text) return text.error();
    return manifestFromJson(*text, mode);
}

std::string folderStem(const fs::path& folder) {
    std::string n = pathToUtf8(folder.filename());
    const std::string ext = std::string(".") + product::kLibraryExt;
    if (n.size() > ext.size() && n.compare(n.size() - ext.size(), ext.size(), ext) == 0)
        n.resize(n.size() - ext.size());
    return n;
}

// A UUID (version 4 layout) derived from the catalog's project id, so a rebuilt manifest keeps one id
std::string rebuiltLibraryId(const Project& catalog) {
    if (catalog.projectId.empty()) return newUuid();
    const std::string key = "fk.library-id/" + catalog.projectId;
    std::string h = sha256Hex(key.data(), key.size()).substr(0, 32);
    h[12] = '4';
    h[16] = "89ab"[std::stoi(h.substr(16, 1), nullptr, 16) & 3];
    return h.substr(0, 8) + "-" + h.substr(8, 4) + "-" + h.substr(12, 4) + "-" + h.substr(16, 4) + "-" +
           h.substr(20, 12);
}

bool containsId(const Project& p, const std::string& id) {
    for (const auto& s : p.scans) {
        if (s.scanId == id) return true;
        for (const auto& it : s.items)
            if (it.itemId == id) return true;
    }
    return false;
}

// ---- backups
// ------------------------------------------------------------------------------------------------
// `catalog-YYYYMMDD-HHMMSS[-n].fkproj`: the stamp, then n (the plain name is n = 1; written first)
std::pair<std::string, long> backupOrder(const fs::path& file) {
    const std::string n = pathToUtf8(file.filename());
    const size_t at = std::strlen(kBackupPrefix);
    const std::string stamp = n.substr(at, 15);
    long seq = 1;
    if (n.size() > at + 16 && n[at + 15] == '-') {
        const size_t dot = n.find('.', at + 16);
        const std::string digits =
            n.substr(at + 16, dot == std::string::npos ? std::string::npos : dot - at - 16);
        if (!digits.empty() && digits.size() < 9 &&
            std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; }))
            seq = std::stol(digits);
    }
    return {stamp, seq};
}

// newest first: by stamp, then by suffix (A-L-L8: "…-2" was written after the plain name)
std::vector<fs::path> backupFiles(const fs::path& folder) {
    std::vector<fs::path> out;
    std::error_code ec;
    const fs::path dir = libraryBackupDir(folder);
    if (!fs::is_directory(dir, ec)) return out;
    const std::string ext = std::string(".") + product::kProjectExt;
    for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const std::string n = pathToUtf8(it->path().filename());
        if (n.rfind(kBackupPrefix, 0) == 0 && n.size() > ext.size() &&
            n.compare(n.size() - ext.size(), ext.size(), ext) == 0 && it->is_regular_file(ec))
            out.push_back(it->path());
    }
    std::sort(out.begin(), out.end(),
              [](const fs::path& a, const fs::path& b) { return backupOrder(a) > backupOrder(b); });
    return out;
}

int64_t backupEpoch(const fs::path& file) {
    const std::string n = pathToUtf8(file.filename());
    return epochOfStamp(n.substr(std::strlen(kBackupPrefix), 15));
}

bool readsAsProject(const fs::path& file) {
    auto text = readTextFile(file);
    return text && projectFromJson(*text).ok();
}

Status rotateBackups(const fs::path& folder, const std::string& nowIso) {
    std::error_code ec;
    fs::create_directories(libraryBackupDir(folder), ec);
    if (ec)
        return makeError(Errc::io_write, "Cannot create the library's backup folder", systemErrorText(ec));
    const auto existing = backupFiles(folder);
    const int64_t t = isoUtcToEpoch(nowIso);
    // A-L-L8: entries stamped after now were written before the clock was set back; the hour is measured
    // from the newest entry that is not "in the future" (none: the history goes on now)
    auto inFuture = [t](const fs::path& f) {
        const int64_t e = backupEpoch(f);
        return t >= 0 && e > t;
    };
    for (const auto& f : existing) {
        if (inFuture(f)) continue;
        const int64_t last = backupEpoch(f);
        if (last >= 0 && t >= 0 && t - last < kLibraryBackupIntervalSeconds) return {};
        break;
    }
    auto text = readTextFile(libraryCatalogPath(folder));
    if (!text) return text.error();
    const std::string ext = std::string(".") + product::kProjectExt;
    fs::path target = libraryBackupDir(folder) / (std::string(kBackupPrefix) + stampOf(nowIso) + ext);
    for (int i = 2; fs::exists(target, ec); ++i)
        target = libraryBackupDir(folder) /
                 (std::string(kBackupPrefix) + stampOf(nowIso) + "-" + std::to_string(i) + ext);
    FK_TRY(writeFileAtomic(target, *text, false));
    // the oldest go only after the new entry is written; after a clock change the entries written since
    // count as the newest, so the work saved now is not the first to go
    auto all = backupFiles(folder);
    std::stable_partition(all.begin(), all.end(), [&](const fs::path& f) { return !inFuture(f); });
    for (size_t i = kLibraryBackupsKept; i < all.size(); ++i)
        fs::remove(all[i], ec);
    return {};
}

// ---- lock
// ---------------------------------------------------------------------------------------------------
std::string lockToJson(const LockOwner& o, const std::string& startedAt, const std::string& heartbeatAt) {
    json j{
        {"schema", "fk.lock/1"}, {"pid", o.pid},     {"host", o.host},         {"user", o.user},
        {"app", o.app},          {"token", o.token}, {"startedAt", startedAt}, {"heartbeatAt", heartbeatAt}};
    return jsonText(j, 2);
}

bool processAlive(int64_t pid) {
    if (pid <= 0) return false;
#if defined(_WIN32)
    HANDLE h = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (!h) return GetLastError() == ERROR_ACCESS_DENIED; // exists, not ours to query
    const bool alive = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
    CloseHandle(h);
    return alive;
#else
    return ::kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM;
#endif
}

/// When process `pid` started, in seconds since the epoch; −1 when it cannot be told (gone, not ours to
/// query, or a system that does not say).
int64_t processStartEpoch(int64_t pid) {
    if (pid <= 0) return -1;
#if defined(_WIN32)
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (!h) return -1;
    FILETIME created{}, exited{}, kernel{}, user{};
    const BOOL ok = GetProcessTimes(h, &created, &exited, &kernel, &user);
    CloseHandle(h);
    if (!ok) return -1;
    const uint64_t t = (static_cast<uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
    return static_cast<int64_t>(t / 10000000ULL) - 11644473600LL; // 100 ns since 1601 → seconds since 1970
#elif defined(__APPLE__)
    proc_bsdinfo info{};
    if (proc_pidinfo(static_cast<int>(pid), PROC_PIDTBSDINFO, 0, &info, sizeof(info)) != sizeof(info))
        return -1;
    return static_cast<int64_t>(info.pbi_start_tvsec);
#elif defined(__linux__)
    auto stat = readTextFile(fs::path("/proc") / std::to_string(pid) / "stat");
    auto sys = readTextFile(fs::path("/proc/stat"));
    if (!stat || !sys) return -1;
    const size_t close = stat->rfind(')'); // the command name may hold spaces and brackets
    if (close == std::string::npos) return -1;
    std::istringstream fields(stat->substr(close + 1));
    std::string f;
    for (int i = 3; i <= 22 && (fields >> f); ++i)
        if (i == 22) break; // field 22: start time in clock ticks after boot
    const size_t b = sys->find("\nbtime ");
    const long ticks = ::sysconf(_SC_CLK_TCK);
    if (f.empty() || b == std::string::npos || ticks <= 0) return -1;
    try {
        return std::stoll(sys->substr(b + 7)) + std::stoll(f) / ticks;
    } catch (...) {
        return -1;
    }
#else
    return -1;
#endif
}

int64_t fileAgeEpoch(const fs::path& p) {
    std::error_code ec;
    const auto ft = fs::last_write_time(p, ec);
    if (ec) return -1;
    // portable file_clock → system_clock (std::chrono::clock_cast is missing from Apple's libc++, T16)
    const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        ft - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
    return std::chrono::duration_cast<std::chrono::seconds>(sys.time_since_epoch()).count();
}

/// Creates `p` only when it does not exist yet (O_EXCL / _O_EXCL) and writes `content` into it.
/// 1 = written, 0 = it already exists, −1 = another error (errno text in `why`).
int createExclusive(const fs::path& p, const std::string& content, std::string& why) {
#if defined(_WIN32)
    const int fd = _wopen(detail::win32Path(p).c_str(), _O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY,
                          _S_IREAD | _S_IWRITE);
    if (fd < 0) {
        if (errno == EEXIST) return 0;
        why = std::strerror(errno);
        return -1;
    }
    const bool ok =
        _write(fd, content.data(), static_cast<unsigned>(content.size())) == static_cast<int>(content.size());
    _commit(fd);
    _close(fd);
#else
    const int fd = ::open(p.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0644);
    if (fd < 0) {
        if (errno == EEXIST) return 0;
        why = std::strerror(errno);
        return -1;
    }
    const bool ok = ::write(fd, content.data(), content.size()) == static_cast<ssize_t>(content.size());
    ::fsync(fd);
    ::close(fd);
#endif
    if (!ok) {
        std::error_code ec;
        fs::remove(p, ec);
        why = "writing the lock failed";
        return -1;
    }
    return 1;
}

std::string hostName() {
#if defined(_WIN32)
    wchar_t buf[MAX_COMPUTERNAME_LENGTH + 1] = {};
    DWORD n = MAX_COMPUTERNAME_LENGTH + 1;
    if (GetComputerNameW(buf, &n)) return pathToUtf8(fs::path(std::wstring(buf, n)));
    return {};
#else
    char buf[256] = {};
    if (::gethostname(buf, sizeof(buf) - 1) == 0) return buf;
    return {};
#endif
}

std::string userName() {
#if defined(_WIN32)
    if (const wchar_t* u = _wgetenv(L"USERNAME")) return pathToUtf8(fs::path(std::wstring(u)));
    return {};
#else
    if (const char* u = std::getenv("USER"); u && *u) return u;
    if (const passwd* pw = ::getpwuid(::getuid())) return pw->pw_name;
    return {};
#endif
}

int64_t currentPid() {
#if defined(_WIN32)
    return static_cast<int64_t>(GetCurrentProcessId());
#else
    return static_cast<int64_t>(::getpid());
#endif
}

// ---- migration
// ---------------------------------------------------------------------------------------------- The parts of
// a project that must read back identically: everything but the name, the save time, the writing app and the
// relative paths (rewritten for the new place).
json comparable(const Project& p) {
    json j = json::parse(projectToJson(p));
    for (const char* k : {"name", "modifiedAt", "app"})
        j.erase(k);
    for (auto& s : j["scans"])
        s.erase("relPath");
    return j;
}

} // namespace

// ---- time
// ---------------------------------------------------------------------------------------------------
int64_t isoUtcToEpoch(const std::string& iso) {
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    char z = 0;
    if (std::sscanf(iso.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d%c", &y, &mo, &d, &h, &mi, &s, &z) != 7 || z != 'Z')
        return -1;
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || s > 60) return -1;
    // days from civil (H. Hinnant)
    const int64_t yy = y - (mo <= 2 ? 1 : 0);
    const int64_t era = (yy >= 0 ? yy : yy - 399) / 400;
    const int64_t yoe = yy - era * 400;
    const int64_t doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const int64_t days = era * 146097 + doe - 719468;
    return days * 86400 + h * 3600 + mi * 60 + s;
}

std::string epochToIsoUtc(int64_t t) {
    int64_t days = t >= 0 ? t / 86400 : (t - 86399) / 86400;
    int64_t sec = t - days * 86400;
    days += 719468;
    const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    const int64_t doe = days - era * 146097;
    const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int64_t mp = (5 * doy + 2) / 153;
    const int64_t d = doy - (153 * mp + 2) / 5 + 1;
    const int64_t m = mp < 10 ? mp + 3 : mp - 9;
    const int64_t y = yoe + era * 400 + (m <= 2 ? 1 : 0);
    char buf[96];
    std::snprintf(buf, sizeof(buf), "%04lld-%02lld-%02lldT%02lld:%02lld:%02lldZ", static_cast<long long>(y),
                  static_cast<long long>(m), static_cast<long long>(d), static_cast<long long>(sec / 3600),
                  static_cast<long long>(sec / 60 % 60), static_cast<long long>(sec % 60));
    return buf;
}

// ---- layout
// -------------------------------------------------------------------------------------------------
fs::path libraryManifestPath(const fs::path& folder) {
    return folder / kManifestFile;
}
fs::path libraryCatalogPath(const fs::path& folder) {
    return folder / kCatalogFile;
}
fs::path libraryLockPath(const fs::path& folder) {
    return folder / kLockFile;
}
fs::path libraryBackupDir(const fs::path& folder) {
    return folder / kBackupDir;
}
fs::path libraryCacheDir(const fs::path& folder) {
    return folder / kCacheDir;
}

bool isLibraryFolder(const fs::path& folder) {
    std::error_code ec;
    return fs::is_directory(folder, ec) && (fs::is_regular_file(libraryManifestPath(folder), ec) ||
                                            fs::is_regular_file(libraryCatalogPath(folder), ec));
}

std::string libraryFolderName(const std::string& name) {
    std::string n;
    for (unsigned char c : name)
        n += (c < 0x20 || std::strchr("<>:\"/\\|?*", c)) ? '_' : static_cast<char>(c);
    while (!n.empty() && (n.back() == '.' || n.back() == ' '))
        n.pop_back();
    while (!n.empty() && n.front() == ' ')
        n.erase(n.begin());
    if (n.empty()) n = "Library";
    std::string upper;
    for (char c : n.substr(0, n.find('.')))
        upper += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    static const std::set<std::string> reserved = {
        "CON",  "PRN",  "AUX",  "NUL",  "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7",
        "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    if (reserved.count(upper)) n += "_";
    return n + "." + product::kLibraryExt;
}

// ---- create, open, save
// -------------------------------------------------------------------------------------
Result<Library> createLibrary(const fs::path& parent, const std::string& name) {
    std::error_code ec;
    if (!fs::is_directory(parent, ec))
        return makeError(Errc::io_write, "The folder for the new library does not exist", pathToUtf8(parent));
    const fs::path dest = parent / pathFromUtf8(libraryFolderName(name));
    if (fs::exists(dest, ec))
        return makeError(Errc::exists, "A folder with this name already exists", pathToUtf8(dest));
    const fs::path tmp = parent / pathFromUtf8("." + libraryFolderName(name) + ".fk-tmp-" + randomToken(8));
    if (!fs::create_directory(tmp, ec) || ec)
        return makeError(Errc::io_write, "Cannot create the library folder", systemErrorText(ec));
    auto fail = [&](Error e) -> Result<Library> {
        std::error_code ignored;
        fs::remove_all(tmp, ignored); // only the folder made here
        return e;
    };
    Library lib;
    const std::string t = isoDateTimeNowUtc();
    lib.manifest.libraryId = newUuid();
    lib.manifest.name = name;
    lib.manifest.createdAt = lib.manifest.openedAt = lib.manifest.modifiedAt = t;
    lib.catalog = newProject(name);
    fs::create_directory(libraryBackupDir(tmp), ec);
    if (auto st = saveProject(lib.catalog, libraryCatalogPath(tmp)); !st) return fail(st.error());
    if (auto st = writeFileAtomic(libraryManifestPath(tmp), manifestToJson(lib.manifest), false); !st)
        return fail(st.error());
    fs::rename(tmp, dest, ec);
    if (ec)
        return fail(makeError(Errc::io_write, "Cannot move the new library into place", systemErrorText(ec)));
    lib.folder = dest;
    lib.manifest.savedBy = product::kVersion;
    return lib;
}

Result<Library> openLibrary(const fs::path& folder, LibraryOpenInfo* info) {
    std::error_code ec;
    if (!fs::is_directory(folder, ec))
        return makeError(Errc::not_found, "Library not found", pathToUtf8(folder));
    LibraryOpenInfo local;
    LibraryOpenInfo& in = info ? *info : local;
    in = {};
    OpenMode catalogMode = OpenMode::read_write;
    auto catalog = loadProject(libraryCatalogPath(folder), &catalogMode);
    if (!catalog) {
        const Errc code = catalog.error().code;
        if (code != Errc::not_found && code != Errc::parse_error) return catalog.error();
        const auto candidates = libraryRestoreCandidates(folder);
        const std::string detail =
            candidates.empty() ? std::string("no readable copy to restore")
                               : "a copy can be restored: " + pathToUtf8(candidates.front().filename());
        if (code == Errc::not_found)
            return makeError(Errc::parse_error, "The library has no catalog", detail);
        return makeError(Errc::parse_error, "The library's catalog is damaged", detail);
    }
    Library lib;
    lib.folder = folder;
    lib.catalog = std::move(*catalog);
    OpenMode manifestMode = OpenMode::read_write;
    auto m = readManifest(libraryManifestPath(folder), &manifestMode);
    if (!m) {
        fs::path bak = libraryManifestPath(folder);
        bak += ".bak";
        m = readManifest(bak, &manifestMode);
        in.manifestSource = "backup";
    }
    if (m) {
        lib.manifest = std::move(*m);
    } else {
        // nothing unique lives only in the manifest except cover, sources and sort, which are lost
        in.manifestSource = "catalog";
        manifestMode = OpenMode::read_write;
        // A-L-L10: the same id at every open until it is saved (recovery snapshots are keyed by it)
        lib.manifest.libraryId = rebuiltLibraryId(lib.catalog);
        lib.manifest.name = folderStem(folder);
        lib.manifest.createdAt = lib.catalog.createdAt;
        lib.manifest.modifiedAt = lib.catalog.modifiedAt;
    }
    if (!lib.manifest.cover.empty() && !containsId(lib.catalog, lib.manifest.cover))
        lib.manifest.cover.clear();
    in.mode = (catalogMode == OpenMode::read_only || manifestMode == OpenMode::read_only)
                  ? OpenMode::read_only
                  : OpenMode::read_write;
    return lib;
}

Status saveLibrary(Library& lib, const std::string& nowUtc) {
    std::error_code ec;
    if (!fs::is_directory(lib.folder, ec))
        return makeError(Errc::not_found, "The library folder is gone", pathToUtf8(lib.folder));
    const std::string t = now(nowUtc);
    FK_TRY(saveProject(lib.catalog, libraryCatalogPath(lib.folder)));
    lib.catalog.modifiedAt = t;
    FK_TRY(rotateBackups(lib.folder, t));
    if (!lib.manifest.cover.empty() && !containsId(lib.catalog, lib.manifest.cover))
        lib.manifest.cover.clear();
    for (auto& s : lib.manifest.sources)
        if (auto rel = genericRelative(pathFromUtf8(s.path), lib.folder); !rel.empty()) s.relPath = rel;
    lib.manifest.scanCount = static_cast<int>(lib.catalog.scans.size());
    lib.manifest.printCount = 0;
    for (const auto& sc : lib.catalog.scans)
        lib.manifest.printCount += static_cast<int>(sc.items.size());
    LibraryManifest m = lib.manifest;
    m.modifiedAt = t;
    FK_TRY(writeFileAtomic(libraryManifestPath(lib.folder), manifestToJson(m), true));
    lib.manifest.modifiedAt = t;
    lib.manifest.savedBy = product::kVersion;
    return {};
}

// ---- home page
// ----------------------------------------------------------------------------------------------
Result<LibraryManifest> readLibraryManifest(const fs::path& folder) {
    std::error_code ec;
    if (!fs::is_directory(folder, ec))
        return makeError(Errc::not_found, "Library not found", pathToUtf8(folder));
    auto m = readManifest(libraryManifestPath(folder), nullptr);
    if (m) return m;
    fs::path bak = libraryManifestPath(folder);
    bak += ".bak";
    auto b = readManifest(bak, nullptr);
    if (b) return b;
    return m.error();
}

Status touchLibraryOpened(const fs::path& folder, const std::string& nowUtc) {
    auto text = readTextFile(libraryManifestPath(folder));
    if (!text) return text.error();
    OpenMode mode = OpenMode::read_write;
    auto m = manifestFromJson(*text, &mode);
    if (!m) return m.error();
    if (mode == OpenMode::read_only) return {}; // a later version's file is never rewritten
    m->openedAt = now(nowUtc);
    return writeFileAtomic(libraryManifestPath(folder), manifestToJson(*m), false);
}

Status writeLibrarySort(const fs::path& folder, const std::string& sortJson) {
    auto text = readTextFile(libraryManifestPath(folder));
    if (!text) return text.error();
    OpenMode mode = OpenMode::read_write;
    auto m = manifestFromJson(*text, &mode);
    if (!m) return m.error();
    if (mode == OpenMode::read_only) return {}; // a later version's file is never rewritten
    m->sortJson = sortJson;
    return writeFileAtomic(libraryManifestPath(folder), manifestToJson(*m), false);
}

Status renameLibrary(const fs::path& folder, const std::string& name, const LockOwner& me) {
    const LibraryLock l = readLibraryLock(folder, me);
    if (l.present && !l.ours && !l.stale)
        return makeError(Errc::conflict, "The library is open in another FrameKeeper", l.owner.host);
    auto text = readTextFile(libraryManifestPath(folder));
    if (!text) return text.error();
    OpenMode mode = OpenMode::read_write;
    auto m = manifestFromJson(*text, &mode);
    if (!m) return m.error();
    if (mode == OpenMode::read_only)
        return makeError(Errc::version_too_new, "The library was saved by a newer version");
    m->name = name;
    return writeFileAtomic(libraryManifestPath(folder), manifestToJson(*m), true);
}

// ---- backups and restore
// ------------------------------------------------------------------------------------
std::vector<fs::path> libraryBackups(const fs::path& folder) {
    std::vector<fs::path> out;
    for (const auto& f : backupFiles(folder))
        if (readsAsProject(f)) out.push_back(f);
    return out;
}

std::vector<fs::path> libraryRestoreCandidates(const fs::path& folder) {
    std::vector<fs::path> out;
    if (auto bak = usableBackup(libraryCatalogPath(folder))) out.push_back(*bak);
    for (const auto& f : libraryBackups(folder))
        out.push_back(f);
    // the most recent save first: a history entry is a copy of the catalog as saved, so the newest one can be
    // newer than `.bak` (the save before the last); on equal save times `.bak` comes first
    std::vector<std::pair<int64_t, fs::path>> keyed;
    for (const auto& f : out) {
        auto text = readTextFile(f);
        auto p = text ? projectFromJson(*text) : Result<Project>(text.error());
        keyed.emplace_back(p ? isoUtcToEpoch(p->modifiedAt) : -1, f);
    }
    std::stable_sort(keyed.begin(), keyed.end(),
                     [](const auto& a, const auto& b) { return a.first > b.first; });
    out.clear();
    for (auto& k : keyed)
        out.push_back(std::move(k.second));
    return out;
}

Result<fs::path> restoreLibraryCatalog(const fs::path& folder, const fs::path& from) {
    auto text = readTextFile(from);
    if (!text) return text.error();
    if (!projectFromJson(*text))
        return makeError(Errc::parse_error, "The copy to restore is not readable", pathToUtf8(from));
    std::error_code ec;
    fs::path aside;
    if (fs::exists(libraryCatalogPath(folder), ec)) {
        auto a = setAsideDamaged(libraryCatalogPath(folder));
        if (!a) return a.error();
        aside = *a;
    }
    FK_TRY(writeFileAtomic(libraryCatalogPath(folder), *text, false));
    return aside;
}

// ---- lock
// ---------------------------------------------------------------------------------------------------
LockOwner thisLockOwner() {
    LockOwner o;
    o.pid = currentPid();
    o.host = hostName();
    o.user = userName();
    o.app = std::string(product::kName) + " " + product::kVersion;
    o.token = newUuid();
    return o;
}

const char* lockStateName(LockState s) {
    switch (s) {
    case LockState::acquired:
        return "acquired";
    case LockState::held:
        return "held";
    case LockState::stale:
        return "stale";
    }
    return "held";
}

LibraryLock readLibraryLock(const fs::path& folder, const LockOwner& me, const std::string& nowUtc) {
    LibraryLock l;
    const fs::path p = libraryLockPath(folder);
    std::error_code ec;
    if (!fs::exists(p, ec)) return l;
    l.present = true;
    const int64_t t = isoUtcToEpoch(now(nowUtc));
    auto text = readTextFile(p);
    try {
        const json j = text ? json::parse(*text) : json();
        if (j.is_object() && j.contains("token")) {
            l.owner.pid = j.value("pid", int64_t{0});
            l.owner.host = j.value("host", "");
            l.owner.user = j.value("user", "");
            l.owner.app = j.value("app", "");
            l.owner.token = j.value("token", "");
            l.startedAt = j.value("startedAt", "");
            l.heartbeatAt = j.value("heartbeatAt", "");
            l.readable = true;
        }
    } catch (...) { // no JSON, or a value of another kind
    }
    if (!l.readable) {
        l.owner = {};
        l.startedAt.clear();
        // being written right now, or damaged: stale only once nobody has touched it for a while
        const int64_t age = fileAgeEpoch(p);
        l.stale = age >= 0 && t >= 0 && t - age > kLibraryLockStaleSeconds;
        return l;
    }
    l.ours = !me.token.empty() && l.owner.token == me.token;
    if (l.ours) return l;
    const int64_t beat = isoUtcToEpoch(l.heartbeatAt);
    const bool thisComputer = !l.owner.host.empty() && l.owner.host == me.host;
    bool alive = thisComputer && processAlive(l.owner.pid);
    // M-6: after a restart (or long after the owner quit) its process id can belong to another program. A
    // process that started after the lock was written is not the one that wrote it. Only with the real
    // clock (no `nowUtc` given): the lock's times and the process's start must be on the same clock.
    if (alive && nowUtc.empty()) {
        const int64_t started = processStartEpoch(l.owner.pid), written = isoUtcToEpoch(l.startedAt);
        if (started >= 0 && written >= 0 && started > written + kLockProcessStartSlackSeconds) alive = false;
    }
    // A-L-L13: a live process on this computer may only be napping (App Nap, a debugger): a longer limit
    const int64_t limit = alive ? kLibraryLockSuspendedGraceSeconds : kLibraryLockStaleSeconds;
    const bool silent = beat < 0 || (t >= 0 && t - beat > limit);
    l.ended = thisComputer && !alive;
    l.stale = silent || l.ended;
    return l;
}

Result<LockAttempt> acquireLibraryLock(const fs::path& folder, const LockOwner& me,
                                       const std::string& nowUtc) {
    const std::string t = now(nowUtc);
    std::string why;
    const int r = createExclusive(libraryLockPath(folder), lockToJson(me, t, t), why);
    if (r < 0) return makeError(Errc::io_write, "The library folder cannot be written", why);
    LockAttempt a;
    a.lock = readLibraryLock(folder, me, nowUtc);
    if (r == 1 || a.lock.ours)
        a.state = LockState::acquired;
    else
        a.state = a.lock.stale ? LockState::stale : LockState::held;
    return a;
}

Status refreshLibraryLock(const fs::path& folder, const LockOwner& me, const std::string& nowUtc) {
    const std::string t = now(nowUtc);
    const fs::path path = libraryLockPath(folder);
    LibraryLock l = readLibraryLock(folder, me, nowUtc);
    // A-L-M8: a lock that is briefly unreadable (antivirus, a share coming back, a writer half-way) is read
    // again before anything is decided
    for (int retry = 0; retry < 3 && l.present && !l.readable; ++retry) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        l = readLibraryLock(folder, me, nowUtc);
    }
    if (l.ours) return writeFileAtomic(path, lockToJson(me, l.startedAt, t), false);
    if (l.readable) return makeError(Errc::conflict, "Another app instance took over this library");
    if (!l.present) {
        // removed (a sync tool, a share that dropped it): recreated only if nobody else created one meanwhile
        std::string why;
        const int r = createExclusive(path, lockToJson(me, t, t), why);
        if (r < 0) return makeError(Errc::io_write, "The library lock could not be renewed", why);
        if (r == 1) return {};
        const LibraryLock now2 = readLibraryLock(folder, me, nowUtc);
        if (now2.ours) return {};
        if (now2.readable) return makeError(Errc::conflict, "Another app instance took over this library");
        return makeError(Errc::io_read, "The library lock could not be read", pathToUtf8(path));
    }
    // still unreadable: nobody else's token is in it. Being written right now → try again at the next
    // heartbeat; untouched for a while (damaged) → our lock is written again
    std::error_code ec;
    const auto mtime = fs::last_write_time(path, ec);
    if (!ec && fs::file_time_type::clock::now() - mtime > std::chrono::seconds(kUnreadableLockSettleSeconds))
        return writeFileAtomic(path, lockToJson(me, t, t), false);
    return makeError(Errc::io_read, "The library lock could not be read", pathToUtf8(path));
}

Result<LockAttempt> takeOverLibraryLock(const fs::path& folder, const LockOwner& me, const LibraryLock& seen,
                                        const std::string& nowUtc) {
    const std::string t = now(nowUtc);
    LockAttempt a;
    a.lock = readLibraryLock(folder, me, nowUtc);
    if (a.lock.ours) {
        a.state = LockState::acquired;
        return a;
    }
    if (!a.lock.present) return acquireLibraryLock(folder, me, nowUtc); // released meanwhile
    // the user was asked about a particular lock: a lock renewed or replaced since is asked about again
    const bool same = a.lock.owner.token == seen.owner.token && a.lock.heartbeatAt == seen.heartbeatAt;
    if (!a.lock.stale || !same) {
        a.state = a.lock.stale ? LockState::stale : LockState::held;
        return a;
    }
    FK_TRY(writeFileAtomic(libraryLockPath(folder), lockToJson(me, t, t), false));
    a.lock = readLibraryLock(folder, me,
                             nowUtc); // another instance taking over at the same moment wins or loses here
    a.state = a.lock.ours ? LockState::acquired : (a.lock.stale ? LockState::stale : LockState::held);
    return a;
}

void releaseLibraryLock(const fs::path& folder, const LockOwner& me) {
    if (!readLibraryLock(folder, me).ours) return;
    std::error_code ec;
    fs::remove(libraryLockPath(folder), ec);
}

// ---- migration
// ----------------------------------------------------------------------------------------------
Result<MigrationCheck> checkProjectMigration(const fs::path& project, const fs::path& parent,
                                             const std::string& name) {
    auto text = readTextFile(project);
    if (!text) return text.error();
    OpenMode mode = OpenMode::read_write;
    auto p = projectFromJson(*text, &mode);
    if (!p)
        return makeError(Errc::parse_error,
                         "The project file is damaged; restore its backup before importing it",
                         p.error().detail);
    if (mode == OpenMode::read_only)
        return makeError(Errc::version_too_new,
                         "The project was saved by a newer version; import it with that version");
    std::error_code ec;
    if (!fs::is_directory(parent, ec))
        return makeError(Errc::io_write, "The folder for the new library does not exist", pathToUtf8(parent));
    MigrationCheck c;
    c.destination = parent / pathFromUtf8(libraryFolderName(name));
    if (fs::exists(c.destination, ec))
        return makeError(Errc::exists, "A folder with this name already exists", pathToUtf8(c.destination));
    c.projectBytes = text->size();
    const auto space = fs::space(parent, ec);
    if (!ec) {
        c.freeBytes = space.available;
        if (c.freeBytes < 2 * c.projectBytes + (1u << 20))
            return makeError(Errc::disk_full, "Not enough free space for the new library",
                             pathToUtf8(parent));
    }
    resolveScanPaths(*p, project.parent_path());
    c.scans = static_cast<int>(p->scans.size());
    for (const auto& s : p->scans) {
        c.prints += static_cast<int>(s.items.size());
        if (s.missing) ++c.missingScans;
    }
    c.exportRecords = static_cast<int>(p->exportRecords.size());
    return c;
}

Result<Library> migrateProjectToLibrary(const fs::path& project, const fs::path& parent,
                                        const std::string& name, const MigrateOptions& options) {
    auto check = checkProjectMigration(project, parent, name);
    if (!check) return check.error();
    auto source = loadProject(project);
    if (!source) return source.error();
    const fs::path dest = check->destination;
    const fs::path tmp =
        parent / pathFromUtf8("." + pathToUtf8(dest.filename()) + ".fk-tmp-" + randomToken(8));
    std::error_code ec;
    if (!fs::create_directory(tmp, ec) || ec)
        return makeError(Errc::io_write, "Cannot create the library folder", systemErrorText(ec));
    auto fail = [&](Error e) -> Result<Library> {
        std::error_code ignored;
        fs::remove_all(tmp, ignored); // only the folder made here; the project is never touched
        return e;
    };
    Library lib;
    const std::string t = isoDateTimeNowUtc();
    lib.manifest.libraryId = newUuid();
    lib.manifest.name = name;
    lib.manifest.createdAt = lib.manifest.openedAt = lib.manifest.modifiedAt = t;
    // the catalog keeps the project id: exports carry it, so their graded files still relink (RFC-0006)
    lib.catalog = *source;
    lib.catalog.name = name;
    // folders the scans came from, for the folder list (references only)
    for (const auto& s : lib.catalog.scans) {
        const fs::path dir = pathFromUtf8(s.path).parent_path();
        LibrarySource src{normalizePathText(pathToUtf8(dir)), genericRelative(dir, dest)};
        if (!dir.empty() && std::find(lib.manifest.sources.begin(), lib.manifest.sources.end(), src) ==
                                lib.manifest.sources.end())
            lib.manifest.sources.push_back(src);
    }
    fs::create_directory(libraryBackupDir(tmp), ec);
    // tmp and dest are both direct children of `parent`: relative paths written here are those of dest
    if (auto st = saveProject(lib.catalog, libraryCatalogPath(tmp)); !st) return fail(st.error());
    if (options.failAt == "write") return fail(makeError(Errc::io_write, "Writing failed (test)"));
    if (auto st = writeFileAtomic(libraryManifestPath(tmp), manifestToJson(lib.manifest), false); !st)
        return fail(st.error());
    if (auto st = rotateBackups(tmp, t); !st)
        return fail(st.error()); // history starts with the imported state
    auto back = loadProject(libraryCatalogPath(tmp));
    if (!back) return fail(back.error());
    if (comparable(*back) != comparable(lib.catalog) || options.failAt == "verify")
        return fail(makeError(Errc::internal, "The new library does not read back as the project",
                              pathToUtf8(libraryCatalogPath(tmp))));
    if (options.failAt == "rename") return fail(makeError(Errc::io_write, "Renaming failed (test)"));
    fs::rename(tmp, dest, ec);
    if (ec)
        return fail(makeError(Errc::io_write, "Cannot move the new library into place", systemErrorText(ec)));
    return openLibrary(dest);
}

} // namespace fk
