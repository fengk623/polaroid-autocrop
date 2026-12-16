#include "fk/util.hpp"

#include <cstring>

#include <algorithm>
#include <array>
#include <cstdio>
#include <mutex>
#include <random>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fk {

std::string pathToUtf8(const std::filesystem::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::filesystem::path pathFromUtf8(const std::string& s) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

namespace {
PathStyle resolved(PathStyle s) {
    if (s != PathStyle::native) return s;
#if defined(_WIN32)
    return PathStyle::windows;
#else
    return PathStyle::posix;
#endif
}
char asciiLower(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}
} // namespace

std::string normalizePathText(std::string_view utf8, PathStyle style) {
    if (resolved(style) == PathStyle::posix) return std::string(utf8);
    std::string s(utf8);
    std::replace(s.begin(), s.end(), '\\', '/');
    if (s.rfind("//?/UNC/", 0) == 0)
        s = "//" + s.substr(8);
    else if (s.rfind("//?/", 0) == 0)
        s = s.substr(4);
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        // repeated separators collapse; a leading "//" (a UNC path) stays
        if (s[i] == '/' && !out.empty() && out.back() == '/' && i != 1) continue;
        out += s[i];
    }
    if (out.size() >= 2 && out[1] == ':' && out[0] >= 'a' && out[0] <= 'z')
        out[0] = static_cast<char>(out[0] - 'a' + 'A');
    const auto isRoot = [&] { return out == "/" || out == "//" || (out.size() == 3 && out[1] == ':'); };
    while (out.size() > 1 && out.back() == '/' && !isRoot())
        out.pop_back();
    return out;
}

bool samePathText(std::string_view a, std::string_view b, PathStyle style) {
    const std::string na = normalizePathText(a, style), nb = normalizePathText(b, style);
    if (resolved(style) == PathStyle::posix) return na == nb;
    return na.size() == nb.size() && std::equal(na.begin(), na.end(), nb.begin(), [](char x, char y) {
               return asciiLower(x) == asciiLower(y);
           });
}

namespace {
std::mt19937_64& rng() {
    static std::mt19937_64 g{[] {
        std::random_device rd;
        return (static_cast<uint64_t>(rd()) << 32) ^ rd();
    }()};
    return g;
}
std::mutex& rngMutex() {
    static std::mutex m;
    return m;
}
} // namespace

std::string newUuid() {
    uint64_t a, b;
    {
        std::lock_guard<std::mutex> lk(rngMutex());
        a = rng()();
        b = rng()();
    }
    a = (a & 0xFFFFFFFFFFFF0FFFull) | 0x0000000000004000ull; // version 4
    b = (b & 0x3FFFFFFFFFFFFFFFull) | 0x8000000000000000ull; // variant 10
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%08x-%04x-%04x-%04x-%012llx", static_cast<unsigned>(a >> 32),
                  static_cast<unsigned>((a >> 16) & 0xFFFF), static_cast<unsigned>(a & 0xFFFF),
                  static_cast<unsigned>(b >> 48), static_cast<unsigned long long>(b & 0xFFFFFFFFFFFFull));
    return buf;
}

std::string randomToken(size_t n) {
    static const char* chars = "abcdefghijklmnopqrstuvwxyz0123456789";
    std::string s(n, 'x');
    std::lock_guard<std::mutex> lk(rngMutex());
    for (auto& c : s)
        c = chars[rng()() % 36];
    return s;
}

namespace {
constexpr const char* kBase64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
}

std::string base64Encode(const std::vector<uint8_t>& bytes) {
    std::string out;
    out.reserve(bytes.size() * 4 / 3 + 4);
    for (size_t i = 0; i < bytes.size(); i += 3) {
        const uint32_t n = (uint32_t(bytes[i]) << 16) |
                           (i + 1 < bytes.size() ? uint32_t(bytes[i + 1]) << 8 : 0) |
                           (i + 2 < bytes.size() ? uint32_t(bytes[i + 2]) : 0);
        out += kBase64[(n >> 18) & 63];
        out += kBase64[(n >> 12) & 63];
        out += i + 1 < bytes.size() ? kBase64[(n >> 6) & 63] : '=';
        out += i + 2 < bytes.size() ? kBase64[n & 63] : '=';
    }
    return out;
}

std::optional<std::vector<uint8_t>> base64Decode(const std::string& text) {
    std::vector<uint8_t> out;
    out.reserve(text.size() * 3 / 4);
    uint32_t buf = 0;
    int bits = 0;
    for (char c : text) {
        if (c == '=') break;
        if (c == '\n' || c == '\r') continue;
        const char* p = c ? std::strchr(kBase64, c) : nullptr;
        if (!p) return std::nullopt;
        buf = (buf << 6) | static_cast<uint32_t>(p - kBase64);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>(buf >> bits));
        }
    }
    return out;
}

std::string wideToUtf8(const std::wstring& w) {
    std::string out;
    out.reserve(w.size());
    auto put = [&](char32_t c) {
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else if (c < 0x800) {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            out += static_cast<char>(0xE0 | (c >> 12));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (c >> 18));
            out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    };
    for (size_t i = 0; i < w.size(); ++i) {
        auto c = static_cast<char32_t>(w[i]);
        if constexpr (sizeof(wchar_t) == 2) {
            c &= 0xFFFF;
            if (c >= 0xD800 && c < 0xDC00 && i + 1 < w.size()) {
                const auto lo = static_cast<char32_t>(w[i + 1]) & 0xFFFF;
                if (lo >= 0xDC00 && lo < 0xE000) {
                    put(0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00));
                    ++i;
                    continue;
                }
            }
        }
        if ((c >= 0xD800 && c < 0xE000) || c > 0x10FFFF) c = 0xFFFD;
        put(c);
    }
    return out;
}

std::string systemErrorText(const std::error_code& ec) {
    if (!ec) return {};
    std::string s;
#ifdef _WIN32
    if (ec.category() == std::system_category()) {
        wchar_t* buf = nullptr;
        const DWORD n = FormatMessageW(
            FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
            nullptr, static_cast<DWORD>(ec.value()), 0, reinterpret_cast<wchar_t*>(&buf), 0, nullptr);
        if (n > 0 && buf) s = wideToUtf8(std::wstring(buf, n));
        if (buf) LocalFree(buf);
    }
#endif
    if (s.empty()) s = ec.message();
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '.'))
        s.pop_back();
    return s.empty() ? "error " + std::to_string(ec.value()) : s;
}

} // namespace fk
