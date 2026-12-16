// FrameKeeper core — small utilities (paths, UUIDs).
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace fk {

/// UTF-8 string of a path (portable; C++20 u8string → std::string).
std::string pathToUtf8(const std::filesystem::path& p);
/// Path from a UTF-8 string.
std::filesystem::path pathFromUtf8(const std::string& s);
/// Random UUID v4, lowercase, 36 chars.
std::string newUuid();
/// Random alphanumeric token for temp names.
std::string randomToken(size_t n = 8);
/// Standard base64 (RFC 4648, padded).
std::string base64Encode(const std::vector<uint8_t>& bytes);
/// nullopt on a character outside the alphabet.
std::optional<std::vector<uint8_t>> base64Decode(const std::string& text);
/// UTF-8 from UTF-16/32 `wchar_t` text (Windows API strings); invalid units become U+FFFD.
std::string wideToUtf8(const std::wstring& w);
/// The system's text for an error code, in UTF-8 ("" for no error). On Windows, system errors come from
/// FormatMessageW: `std::error_code::message()` there is in the ANSI code page (GBK on Chinese Windows),
/// which the UI showed garbled (audit M13). Use this for every error detail the user may see.
std::string systemErrorText(const std::error_code& ec);

} // namespace fk
