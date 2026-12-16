#include "file_safety.hpp"

#include "fk/image_io.hpp"
#include "fk/util.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <mutex>
#include <set>
#include <vector>

#if defined(_WIN32)
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace fk::detail {

namespace fs = std::filesystem;

FileTestHooks& fileTestHooks() {
    static FileTestHooks h;
    return h;
}

Status syncFile(const fs::path& p) {
    if (fileTestHooks().failSync)
        return makeError(Errc::io_write, "The file could not be flushed to disk", "injected (test)");
#if defined(_WIN32)
    std::FILE* f = openFile(p, "rb+");
    if (!f) return makeError(Errc::io_write, "The file could not be flushed to disk", pathToUtf8(p));
    const bool ok = std::fflush(f) == 0 && _commit(_fileno(f)) == 0;
    const bool closed = std::fclose(f) == 0;
    if (!ok || !closed)
        return makeError(Errc::io_write, "The file could not be flushed to disk", std::strerror(errno));
#else
    const int fd = ::open(p.c_str(), O_RDONLY);
    if (fd < 0)
        return makeError(Errc::io_write, "The file could not be flushed to disk", std::strerror(errno));
    int rc = ::fsync(fd);
    const int err = errno;
    // a file system without fsync (some FUSE or special mounts) says EINVAL/ENOTSUP: nothing to flush there
    if (rc != 0 && (err == EINVAL || err == ENOTSUP || err == EOPNOTSUPP)) rc = 0;
    const int closed = ::close(fd);
    if (rc != 0)
        return makeError(Errc::io_write, "The file could not be flushed to disk", std::strerror(err));
    if (closed != 0)
        return makeError(Errc::io_write, "The file could not be flushed to disk", std::strerror(errno));
#endif
    return {};
}

namespace {
Error existsError(const fs::path& to) {
    return makeError(Errc::exists, "Output file already exists; it was not overwritten", pathToUtf8(to));
}
Error moveError(const std::string& why) {
    return makeError(Errc::io_write, "Cannot move the finished file into place", why);
}
#if !defined(_WIN32)
bool unsupported(int err) {
    return err == EINVAL || err == ENOSYS || err == ENOTSUP || err == EOPNOTSUPP || err == EPERM ||
           err == EXDEV || err == EMLINK;
}
#endif
} // namespace

Status renameNoReplace(const fs::path& from, const fs::path& to) {
#if defined(_WIN32)
    // without MOVEFILE_REPLACE_EXISTING the move fails when the target exists
    if (MoveFileExW(win32Path(from).c_str(), win32Path(to).c_str(), MOVEFILE_WRITE_THROUGH)) return {};
    const DWORD e = GetLastError();
    if (e == ERROR_ALREADY_EXISTS || e == ERROR_FILE_EXISTS) return existsError(to);
    return moveError("Windows error " + std::to_string(static_cast<unsigned long>(e)));
#else
#if defined(__linux__) && defined(RENAME_NOREPLACE)
    if (::renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0) return {};
    if (errno == EEXIST) return existsError(to);
    if (!unsupported(errno)) return moveError(std::strerror(errno));
#elif defined(__APPLE__) && defined(RENAME_EXCL)
    if (::renamex_np(from.c_str(), to.c_str(), RENAME_EXCL) == 0) return {};
    if (errno == EEXIST) return existsError(to);
    if (!unsupported(errno)) return moveError(std::strerror(errno));
#endif
    // a second name for the finished file fails when the target exists; then the temp name goes away
    if (::link(from.c_str(), to.c_str()) == 0) {
        ::unlink(from.c_str()); // a temp name left behind is removed later as a stale temp file
        return {};
    }
    if (errno == EEXIST) return existsError(to);
    if (!unsupported(errno)) return moveError(std::strerror(errno));
    // a file system with neither (FAT, some network mounts): check, then rename (best effort)
    std::error_code ec;
    if (fs::exists(to, ec)) return existsError(to);
    fs::rename(from, to, ec);
    if (ec) return moveError(ec.message());
    return {};
#endif
}

std::wstring windowsLongPath(std::wstring_view path) {
    if (path.size() < kLongPathThreshold) return std::wstring(path);
    if (path.substr(0, 4) == L"\\\\?\\" || path.substr(0, 4) == L"//?/" || path.substr(0, 4) == L"\\\\.\\")
        return std::wstring(path);
    std::wstring s(path);
    for (auto& c : s)
        if (c == L'/') c = L'\\';
    std::wstring prefix;
    size_t rest = 0;
    const bool unc = s.size() > 2 && s[0] == L'\\' && s[1] == L'\\';
    const bool drive = s.size() > 2 && ((s[0] >= L'A' && s[0] <= L'Z') || (s[0] >= L'a' && s[0] <= L'z')) &&
                       s[1] == L':' && s[2] == L'\\';
    if (unc) {
        // \\server\share\rest → \\?\UNC\server\share\rest
        const size_t server = s.find(L'\\', 2);
        if (server == std::wstring::npos) return std::wstring(path);
        const size_t share = s.find(L'\\', server + 1);
        const size_t end = share == std::wstring::npos ? s.size() : share;
        prefix = L"\\\\?\\UNC\\" + s.substr(2, end - 2);
        rest = end;
    } else if (drive) {
        prefix = L"\\\\?\\" + s.substr(0, 2);
        prefix[4] = static_cast<wchar_t>(std::towupper(prefix[4]));
        rest = 2;
    } else {
        return std::wstring(path); // relative or drive-relative: cannot be prefixed
    }
    std::vector<std::wstring> parts;
    size_t i = rest;
    while (i < s.size()) {
        const size_t j = std::min(s.find(L'\\', i), s.size());
        const std::wstring part = s.substr(i, j - i);
        if (part == L"..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!part.empty() && part != L".") {
            parts.push_back(part);
        }
        i = j + 1;
    }
    std::wstring out = prefix;
    for (const auto& part : parts)
        out += L"\\" + part;
    if (parts.empty()) out += L"\\";
    return out;
}

#if defined(_WIN32)
std::wstring win32Path(const fs::path& p) {
    const std::wstring w = p.wstring();
    if (w.size() < kLongPathThreshold) return w;
    if (p.is_absolute()) return windowsLongPath(w);
    std::error_code ec;
    const fs::path a = fs::absolute(p, ec);
    return ec ? w : windowsLongPath(a.wstring());
}
#endif

bool isOurTempFileName(std::string_view name) {
    static constexpr std::string_view kMark = ".fk-tmp-";
    const size_t at = name.rfind(kMark);
    if (at == std::string_view::npos || at == 0) return false;
    const std::string_view token = name.substr(at + kMark.size());
    if (token.size() != 8) return false;
    for (char c : token)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) return false;
    return true;
}

int removeStaleTempFiles(const fs::path& dir, std::chrono::seconds minAge) {
    int removed = 0;
    std::error_code ec;
    const auto now = fs::file_time_type::clock::now();
    for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code e2;
        if (!fs::is_regular_file(it->symlink_status(e2)) || e2) continue;
        if (!isOurTempFileName(pathToUtf8(it->path().filename()))) continue;
        const auto t = fs::last_write_time(it->path(), e2);
        if (e2 || now - t < minAge) continue;
        if (fs::remove(it->path(), e2) && !e2) ++removed;
    }
    return removed;
}

void removeStaleTempFilesOnce(const fs::path& dir) {
    static std::mutex m;
    static std::set<std::string> done;
    std::error_code ec;
    const fs::path d = dir.empty() ? fs::path(".") : dir;
    const std::string key = pathToUtf8(fs::absolute(d, ec).lexically_normal());
    {
        std::lock_guard<std::mutex> lk(m);
        if (!done.insert(key).second) return;
    }
    removeStaleTempFiles(d, kStaleTempAge);
}

} // namespace fk::detail
