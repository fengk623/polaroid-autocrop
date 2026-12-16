// Internal: file-system primitives behind "writes are temp → flush → rename" and "exports never overwrite"
// (AGENTS.md §4, RFC-0003): checked flush, a move that never replaces, Windows long paths, stale temp files.
#pragma once

#include "fk/common.hpp"

#include <chrono>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace fk::detail {

/// Flushes a file's contents to stable storage. A deferred write error (network share, quota, a drive that
/// was disconnected) is returned as Errc::io_write.
Status syncFile(const std::filesystem::path& p);

/// Moves `from` to `to` only when `to` does not exist; the file system arbitrates a race (Linux
/// renameat2(RENAME_NOREPLACE), macOS renamex_np(RENAME_EXCL), Windows MoveFileExW without
/// MOVEFILE_REPLACE_EXISTING, else link() + unlink()). Errc::exists when `to` exists — `from` is kept then
/// and `to` is untouched. Only a file system with neither primitive falls back to check-then-rename.
Status renameNoReplace(const std::filesystem::path& from, const std::filesystem::path& to);

/// Injected failures for tests (all off in the product).
struct FileTestHooks {
    bool failClose = false;                                       ///< fclose of a temp file reports an error
    bool failSync = false;                                        ///< syncFile reports an error
    std::function<void(const std::filesystem::path&)> beforeMove; ///< runs just before a sink's final move
};
FileTestHooks& fileTestHooks();

/// `\\?\` (or `\\?\UNC\`) form of an absolute Windows path of at least kLongPathThreshold UTF-16 units, with
/// `/` turned into `\` and `.`/`..` resolved (the prefix turns off that normalisation in Windows). Shorter,
/// relative or already prefixed text is returned unchanged. Pure, so every OS can test it.
inline constexpr size_t kLongPathThreshold = 240; ///< MAX_PATH (260) less room for our temp suffixes
std::wstring windowsLongPath(std::wstring_view path);
#if defined(_WIN32)
/// Path for a Windows wide-character file API: absolute and long → windowsLongPath, else p.wstring().
std::wstring win32Path(const std::filesystem::path& p);
#endif

/// True for names of our temp files: `<name>.fk-tmp-` followed by 8 of [a-z0-9] (randomToken(8)).
bool isOurTempFileName(std::string_view fileName);
/// Removes regular files in `dir` (not below it) whose name isOurTempFileName and whose last write is at
/// least `minAge` ago. Returns how many were removed. Folders and other names are never touched.
int removeStaleTempFiles(const std::filesystem::path& dir, std::chrono::seconds minAge);
/// A temp file untouched this long belongs to a writer that ended (a crash or a kill).
inline constexpr std::chrono::hours kStaleTempAge{24};
/// removeStaleTempFiles(dir, kStaleTempAge) once per folder and process (the first write into it).
void removeStaleTempFilesOnce(const std::filesystem::path& dir);

} // namespace fk::detail
