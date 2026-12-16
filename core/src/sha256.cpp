// SHA-256 (FIPS 180-4). The compression function has three back ends chosen at run time: x86 SHA-NI,
// ARMv8 SHA2 instructions, and a portable C++ fallback. All three must give identical digests
// (tests/core/test_hash.cpp checks NIST vectors and random data against each usable back end).
#include "fk/hash.hpp"
#include "fk/image_io.hpp"
#include "fk/util.hpp"
#include "sha256_impl.hpp"

#include <atomic>
#include <cstring>
#include <string_view>
#include <vector>

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#define FK_SHA_X86 1
#include <immintrin.h>
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#define FK_SHA_TARGET
#else
#include <cpuid.h>
#define FK_SHA_TARGET __attribute__((target("sha,sse4.1,ssse3")))
#endif
#endif

#if (defined(__aarch64__) || defined(_M_ARM64)) &&                                                           \
    (defined(__ARM_FEATURE_SHA2) || defined(__ARM_FEATURE_CRYPTO))
#define FK_SHA_ARM 1
#include <arm_neon.h>
#endif

namespace fk {
namespace {
alignas(16) constexpr uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

inline uint32_t rotr(uint32_t x, int n) {
    return (x >> n) | (x << (32 - n));
}
inline uint32_t loadBe(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

// ---- portable: fully unrolled rounds, 16-word rolling message schedule, no register shuffling ----
#define FK_S0(x) (rotr(x, 2) ^ rotr(x, 13) ^ rotr(x, 22))
#define FK_S1(x) (rotr(x, 6) ^ rotr(x, 11) ^ rotr(x, 25))
#define FK_s0(x) (rotr(x, 7) ^ rotr(x, 18) ^ ((x) >> 3))
#define FK_s1(x) (rotr(x, 17) ^ rotr(x, 19) ^ ((x) >> 10))
#define FK_CH(e, f, g) ((g) ^ ((e) & ((f) ^ (g))))
#define FK_MAJ(a, b, c) (((a) & (b)) | ((c) & ((a) | (b))))
#define FK_ROUND(a, b, c, d, e, f, g, h, i, wi)                                                              \
    do {                                                                                                     \
        const uint32_t t1 = h + FK_S1(e) + FK_CH(e, f, g) + K[i] + (wi);                                     \
        d += t1;                                                                                             \
        h = t1 + FK_S0(a) + FK_MAJ(a, b, c);                                                                 \
    } while (0)
#define FK_W(i) (w[(i) & 15] += FK_s1(w[((i) - 2) & 15]) + w[((i) - 7) & 15] + FK_s0(w[((i) - 15) & 15]))
#define FK_R8(i, W)                                                                                          \
    FK_ROUND(a, b, c, d, e, f, g, h, (i) + 0, W((i) + 0));                                                   \
    FK_ROUND(h, a, b, c, d, e, f, g, (i) + 1, W((i) + 1));                                                   \
    FK_ROUND(g, h, a, b, c, d, e, f, (i) + 2, W((i) + 2));                                                   \
    FK_ROUND(f, g, h, a, b, c, d, e, (i) + 3, W((i) + 3));                                                   \
    FK_ROUND(e, f, g, h, a, b, c, d, (i) + 4, W((i) + 4));                                                   \
    FK_ROUND(d, e, f, g, h, a, b, c, (i) + 5, W((i) + 5));                                                   \
    FK_ROUND(c, d, e, f, g, h, a, b, (i) + 6, W((i) + 6));                                                   \
    FK_ROUND(b, c, d, e, f, g, h, a, (i) + 7, W((i) + 7))
#define FK_W0(i) w[i]

void compressPortable(uint32_t* st, const uint8_t* p, size_t blocks) {
    for (; blocks; --blocks, p += 64) {
        uint32_t w[16];
        for (int i = 0; i < 16; ++i)
            w[i] = loadBe(p + 4 * i);
        uint32_t a = st[0], b = st[1], c = st[2], d = st[3], e = st[4], f = st[5], g = st[6], h = st[7];
        FK_R8(0, FK_W0);
        FK_R8(8, FK_W0);
        FK_R8(16, FK_W);
        FK_R8(24, FK_W);
        FK_R8(32, FK_W);
        FK_R8(40, FK_W);
        FK_R8(48, FK_W);
        FK_R8(56, FK_W);
        st[0] += a;
        st[1] += b;
        st[2] += c;
        st[3] += d;
        st[4] += e;
        st[5] += f;
        st[6] += g;
        st[7] += h;
    }
}
#undef FK_W0
#undef FK_R8
#undef FK_W
#undef FK_ROUND
#undef FK_MAJ
#undef FK_CH
#undef FK_s1
#undef FK_s0
#undef FK_S1
#undef FK_S0

#if FK_SHA_X86
bool cpuHasShaNi() {
#if defined(_MSC_VER) && !defined(__clang__)
    int r[4];
    __cpuid(r, 0);
    if (r[0] < 7) return false;
    __cpuid(r, 1);
    const bool sse41 = (r[2] >> 19) & 1, ssse3 = (r[2] >> 9) & 1;
    __cpuidex(r, 7, 0);
    return sse41 && ssse3 && ((r[1] >> 29) & 1);
#else
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (!__get_cpuid(1, &a, &b, &c, &d)) return false;
    const bool sse41 = (c >> 19) & 1, ssse3 = (c >> 9) & 1;
    if (!__get_cpuid_count(7, 0, &a, &b, &c, &d)) return false;
    return sse41 && ssse3 && ((b >> 29) & 1);
#endif
}

// Intel SHA extensions. The state is kept as ABEF / CDGH halves as the instructions expect.
FK_SHA_TARGET void compressShaNi(uint32_t* st, const uint8_t* p, size_t blocks) {
    const __m128i mask = _mm_set_epi64x(0x0c0d0e0f08090a0bULL, 0x0405060700010203ULL);
    __m128i tmp = _mm_loadu_si128(reinterpret_cast<const __m128i*>(st));
    __m128i s1 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(st + 4));
    tmp = _mm_shuffle_epi32(tmp, 0xB1);       // CDAB
    s1 = _mm_shuffle_epi32(s1, 0x1B);         // EFGH
    __m128i s0 = _mm_alignr_epi8(tmp, s1, 8); // ABEF
    s1 = _mm_blend_epi16(s1, tmp, 0xF0);      // CDGH
    for (; blocks; --blocks, p += 64) {
        const __m128i abef = s0, cdgh = s1;
        __m128i m[4];
        for (int i = 0; i < 4; ++i)
            m[i] = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(p + 16 * i)), mask);
        for (int i = 0; i < 16; ++i) {
            __m128i t = _mm_add_epi32(m[i & 3], _mm_load_si128(reinterpret_cast<const __m128i*>(K + 4 * i)));
            s1 = _mm_sha256rnds2_epu32(s1, s0, t);
            t = _mm_shuffle_epi32(t, 0x0E);
            s0 = _mm_sha256rnds2_epu32(s0, s1, t);
            if (i < 12) {
                // W[4i+16 .. 4i+19] from W[4i ..], W[4i+4 ..], W[4i+9 .. 4i+12] and W[4i+12 ..]
                const __m128i w0 = m[i & 3], w1 = m[(i + 1) & 3], w2 = m[(i + 2) & 3], w3 = m[(i + 3) & 3];
                const __m128i x = _mm_add_epi32(_mm_sha256msg1_epu32(w0, w1), _mm_alignr_epi8(w3, w2, 4));
                m[i & 3] = _mm_sha256msg2_epu32(x, w3);
            }
        }
        s0 = _mm_add_epi32(s0, abef);
        s1 = _mm_add_epi32(s1, cdgh);
    }
    tmp = _mm_shuffle_epi32(s0, 0x1B);   // FEBA
    s1 = _mm_shuffle_epi32(s1, 0xB1);    // DCHG
    s0 = _mm_blend_epi16(tmp, s1, 0xF0); // DCBA
    s1 = _mm_alignr_epi8(s1, tmp, 8);    // HGFE
    _mm_storeu_si128(reinterpret_cast<__m128i*>(st), s0);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(st + 4), s1);
}
#endif

#if FK_SHA_ARM
void compressArm(uint32_t* st, const uint8_t* p, size_t blocks) {
    uint32x4_t s0 = vld1q_u32(st), s1 = vld1q_u32(st + 4);
    for (; blocks; --blocks, p += 64) {
        const uint32x4_t abcd = s0, efgh = s1;
        uint32x4_t m[4];
        for (int i = 0; i < 4; ++i)
            m[i] = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 16 * i)));
        for (int i = 0; i < 16; ++i) {
            const uint32x4_t t = vaddq_u32(m[i & 3], vld1q_u32(K + 4 * i));
            const uint32x4_t prev = s0;
            s0 = vsha256hq_u32(s0, s1, t);
            s1 = vsha256h2q_u32(s1, prev, t);
            if (i < 12)
                m[i & 3] = vsha256su1q_u32(vsha256su0q_u32(m[i & 3], m[(i + 1) & 3]), m[(i + 2) & 3],
                                           m[(i + 3) & 3]);
        }
        s0 = vaddq_u32(s0, abcd);
        s1 = vaddq_u32(s1, efgh);
    }
    vst1q_u32(st, s0);
    vst1q_u32(st + 4, s1);
}
#endif

std::vector<detail::Sha256Backend> detectBackends() {
    std::vector<detail::Sha256Backend> v{{"portable", &compressPortable}};
#if FK_SHA_X86
    if (cpuHasShaNi()) v.push_back({"x86-sha-ni", &compressShaNi});
#endif
#if FK_SHA_ARM
    v.push_back({"armv8-sha2", &compressArm}); // compiled only for targets whose baseline has SHA2
#endif
    return v;
}

const std::vector<detail::Sha256Backend>& backends() {
    static const std::vector<detail::Sha256Backend> b = detectBackends();
    return b;
}

std::atomic<int> g_active{-1}; // index into backends(); -1 = not chosen yet

const detail::Sha256Backend& active() {
    int i = g_active.load(std::memory_order_relaxed);
    if (i < 0) {
        i = static_cast<int>(backends().size()) - 1; // the fastest usable back end is listed last
        g_active.store(i, std::memory_order_relaxed);
    }
    return backends()[static_cast<size_t>(i)];
}
} // namespace

namespace detail {
std::vector<Sha256Backend> sha256Backends() {
    return backends();
}
Sha256Backend sha256ActiveBackend() {
    return active();
}
bool sha256ForceBackend(const char* name) {
    const auto& b = backends();
    if (!name || !*name) {
        g_active.store(static_cast<int>(b.size()) - 1);
        return true;
    }
    for (size_t i = 0; i < b.size(); ++i)
        if (std::string_view(b[i].name) == name) {
            g_active.store(static_cast<int>(i));
            return true;
        }
    return false;
}
} // namespace detail

Sha256::Sha256() {
    h_ = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
}

void Sha256::update(const void* data, size_t n) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    const auto compress = active().compress;
    len_ += n;
    if (used_) {
        const size_t take = std::min(n, 64 - used_);
        std::memcpy(buf_.data() + used_, p, take);
        used_ += take;
        p += take;
        n -= take;
        if (used_ == 64) {
            compress(h_.data(), buf_.data(), 1);
            used_ = 0;
        }
    }
    if (n >= 64) {
        compress(h_.data(), p, n / 64);
        p += n & ~size_t{63};
        n &= 63;
    }
    if (n) {
        std::memcpy(buf_.data(), p, n);
        used_ = n;
    }
}

std::array<uint8_t, 32> Sha256::finish() {
    const uint64_t bits = len_ * 8;
    uint8_t pad[72] = {0x80};
    const size_t padLen = (used_ < 56 ? 56 - used_ : 120 - used_);
    for (int i = 0; i < 8; ++i)
        pad[padLen + i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
    update(pad, padLen + 8);
    std::array<uint8_t, 32> out{};
    for (int i = 0; i < 8; ++i) {
        out[4 * i] = static_cast<uint8_t>(h_[i] >> 24);
        out[4 * i + 1] = static_cast<uint8_t>(h_[i] >> 16);
        out[4 * i + 2] = static_cast<uint8_t>(h_[i] >> 8);
        out[4 * i + 3] = static_cast<uint8_t>(h_[i]);
    }
    return out;
}

std::string Sha256::finishHex() {
    const auto d = finish();
    return toHex(d.data(), d.size());
}

std::string toHex(const uint8_t* p, size_t n) {
    static const char* hx = "0123456789abcdef";
    std::string s(n * 2, '0');
    for (size_t i = 0; i < n; ++i) {
        s[2 * i] = hx[p[i] >> 4];
        s[2 * i + 1] = hx[p[i] & 15];
    }
    return s;
}

Result<std::string> sha256File(const std::filesystem::path& p, const CancelToken* cancel) {
    std::FILE* f = openFile(p, "rb");
    if (!f) return makeError(Errc::io_open, "Cannot open file", pathToUtf8(p));
    Sha256 h;
    std::vector<uint8_t> buf(1 << 20);
    for (;;) {
        if (cancel && cancel->cancelled()) {
            std::fclose(f);
            return cancelledError();
        }
        const size_t n = std::fread(buf.data(), 1, buf.size(), f);
        if (n) h.update(buf.data(), n);
        if (n < buf.size()) {
            if (std::ferror(f)) {
                std::fclose(f);
                return makeError(Errc::io_read, "Read error while hashing file");
            }
            break;
        }
    }
    std::fclose(f);
    return h.finishHex();
}

} // namespace fk
