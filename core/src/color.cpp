#include "fk/color.hpp"
#include "color_internal.hpp"
#include "fk/hash.hpp"
#include "fk/util.hpp"

#include <lcms2.h>

#include <atomic>
#include <cmath>
#include <iterator>
#include <limits>
#include <mutex>
#include <vector>

namespace fk {

namespace {
std::vector<uint8_t> saveProfile(cmsHPROFILE h) {
    cmsUInt32Number len = 0;
    if (!cmsSaveProfileToMem(h, nullptr, &len) || len == 0) return {};
    std::vector<uint8_t> b(len);
    if (!cmsSaveProfileToMem(h, b.data(), &len)) return {};
    b.resize(len);
    return b;
}

std::string describe(cmsHPROFILE h) {
    // not the ASCII variant: it returns letters such as ® and ö as single Latin-1 bytes, which are no UTF-8
    wchar_t buf[512] = {0};
    const cmsUInt32Number n = cmsGetProfileInfo(h, cmsInfoDescription, "en", "US", buf, sizeof(buf));
    if (n == 0) return {};
    buf[std::size(buf) - 1] = 0;
    return wideToUtf8(buf);
}

cmsHPROFILE makeRgb(double wx, double wy, const double prim[6], double gamma, const char* desc) {
    cmsCIExyY white{wx, wy, 1.0};
    cmsCIExyYTRIPLE p{{prim[0], prim[1], 1.0}, {prim[2], prim[3], 1.0}, {prim[4], prim[5], 1.0}};
    cmsToneCurve* g = cmsBuildGamma(nullptr, gamma);
    cmsToneCurve* curves[3] = {g, g, g};
    cmsHPROFILE h = cmsCreateRGBProfile(&white, &p, curves);
    cmsFreeToneCurve(g);
    if (h) {
        cmsMLU* mlu = cmsMLUalloc(nullptr, 1);
        cmsMLUsetASCII(mlu, "en", "US", desc);
        cmsWriteTag(h, cmsSigProfileDescriptionTag, mlu);
        cmsMLUfree(mlu);
        cmsMLU* cpr = cmsMLUalloc(nullptr, 1);
        cmsMLUsetASCII(cpr, "en", "US", "No copyright, use freely");
        cmsWriteTag(h, cmsSigCopyrightTag, cpr);
        cmsMLUfree(cpr);
    }
    return h;
}

cmsUInt32Number formatOf(const PixelLayout& l) {
    const bool gray = l.channels == 1;
    cmsUInt32Number f = COLORSPACE_SH(gray ? PT_GRAY : PT_RGB) | CHANNELS_SH(gray ? 1 : 3);
    if (l.bits == 32)
        f |= FLOAT_SH(1) | BYTES_SH(4);
    else
        f |= BYTES_SH(l.bits / 8);
    if (l.alpha) f |= EXTRA_SH(1);
    return f;
}

struct LcmsInit {
    LcmsInit() {
        cmsSetLogErrorHandler([](cmsContext, cmsUInt32Number, const char*) {});
    }
};
void ensureInit() {
    static LcmsInit init;
}

/// Whether colors can be read with an RGB or gray profile; other color spaces are not judged here.
bool readsColors(cmsHPROFILE h) {
    const auto cs = cmsGetColorSpace(h);
    if (cs != cmsSigRgbData && cs != cmsSigGrayData) return true;
    static const cmsHPROFILE srgb = cmsCreate_sRGBProfile();
    const cmsUInt32Number in = cs == cmsSigGrayData ? TYPE_GRAY_16 : TYPE_RGB_16;
    cmsHTRANSFORM t = cmsCreateTransform(h, in, srgb, TYPE_RGB_16, INTENT_RELATIVE_COLORIMETRIC,
                                         cmsFLAGS_NOOPTIMIZE | cmsFLAGS_NOCACHE);
    if (t) cmsDeleteTransform(t);
    return t != nullptr;
}
} // namespace

Profile::Impl::~Impl() {
    if (handle) cmsCloseProfile(static_cast<cmsHPROFILE>(handle));
}

Profile Profile::wrap(void* handle) {
    Profile p;
    p.impl_ = std::make_shared<Impl>();
    p.impl_->handle = handle;
    auto h = static_cast<cmsHPROFILE>(handle);
    p.impl_->bytes = saveProfile(h);
    p.impl_->description = describe(h);
    p.impl_->sha256 = sha256Hex(p.impl_->bytes.data(), p.impl_->bytes.size());
    const auto cs = cmsGetColorSpace(h);
    p.impl_->gray = cs == cmsSigGrayData;
    p.impl_->rgb = cs == cmsSigRgbData;
    return p;
}

Result<Profile> Profile::fromIcc(const std::vector<uint8_t>& bytes) {
    ensureInit();
    if (bytes.empty()) return makeError(Errc::color_profile, "Empty ICC profile");
    cmsHPROFILE h = cmsOpenProfileFromMem(bytes.data(), static_cast<cmsUInt32Number>(bytes.size()));
    if (!h) return makeError(Errc::color_profile, "The embedded ICC profile cannot be read");
    if (!readsColors(h)) { // #182: a header that opens, but damaged tables
        cmsCloseProfile(h);
        return makeError(Errc::color_profile, "The embedded ICC profile cannot be read");
    }
    Profile p;
    p.impl_ = std::make_shared<Impl>();
    p.impl_->handle = h;
    p.impl_->bytes = bytes; // keep the original bytes exactly (never re-serialise an input profile)
    p.impl_->description = describe(h);
    p.impl_->sha256 = sha256Hex(bytes.data(), bytes.size());
    const auto cs = cmsGetColorSpace(h);
    p.impl_->gray = cs == cmsSigGrayData;
    p.impl_->rgb = cs == cmsSigRgbData;
    return p;
}

Profile Profile::sRGB() {
    ensureInit();
    static Profile p = wrap(cmsCreate_sRGBProfile());
    return p;
}

Profile Profile::adobeRGB1998() {
    ensureInit();
    static Profile p = [] {
        const double prim[6] = {0.6400, 0.3300, 0.2100, 0.7100, 0.1500, 0.0600};
        return wrap(
            makeRgb(0.3127, 0.3290, prim, 563.0 / 256.0, "Adobe RGB (1998) compatible (FrameKeeper)"));
    }();
    return p;
}

Profile Profile::proPhoto() {
    ensureInit();
    static Profile p = [] {
        const double prim[6] = {0.7347, 0.2653, 0.1596, 0.8404, 0.0366, 0.0001};
        return wrap(makeRgb(0.3457, 0.3585, prim, 1.8, "ProPhoto RGB compatible (FrameKeeper)"));
    }();
    return p;
}

Profile Profile::displayP3() {
    ensureInit();
    static Profile p = [] {
        cmsCIExyY white{0.3127, 0.3290, 1.0};
        cmsCIExyYTRIPLE prim{{0.680, 0.320, 1.0}, {0.265, 0.690, 1.0}, {0.150, 0.060, 1.0}};
        // the sRGB tone curve (IEC 61966-2-1), as Display P3 uses
        const cmsFloat64Number par[5] = {2.4, 1.0 / 1.055, 0.055 / 1.055, 1.0 / 12.92, 0.04045};
        cmsToneCurve* c = cmsBuildParametricToneCurve(nullptr, 4, par);
        cmsToneCurve* curves[3] = {c, c, c};
        cmsHPROFILE h = cmsCreateRGBProfile(&white, &prim, curves);
        cmsFreeToneCurve(c);
        if (h) {
            cmsMLU* mlu = cmsMLUalloc(nullptr, 1);
            cmsMLUsetASCII(mlu, "en", "US", "Display P3 compatible (FrameKeeper)");
            cmsWriteTag(h, cmsSigProfileDescriptionTag, mlu);
            cmsMLUfree(mlu);
            cmsMLU* cpr = cmsMLUalloc(nullptr, 1);
            cmsMLUsetASCII(cpr, "en", "US", "No copyright, use freely");
            cmsWriteTag(h, cmsSigCopyrightTag, cpr);
            cmsMLUfree(cpr);
        }
        return wrap(h);
    }();
    return p;
}

std::optional<Profile> standardProfile(std::string_view id) {
    if (id == "srgb") return Profile::sRGB();
    if (id == "display_p3") return Profile::displayP3();
    if (id == "adobe_rgb") return Profile::adobeRGB1998();
    if (id == "prophoto") return Profile::proPhoto();
    return std::nullopt;
}

Profile Profile::gray22() {
    ensureInit();
    static Profile p = [] {
        cmsToneCurve* g = cmsBuildGamma(nullptr, 2.2);
        cmsHPROFILE h = cmsCreateGrayProfile(cmsD50_xyY(), g);
        cmsFreeToneCurve(g);
        cmsMLU* mlu = cmsMLUalloc(nullptr, 1);
        cmsMLUsetASCII(mlu, "en", "US", "Gray Gamma 2.2 (FrameKeeper)");
        cmsWriteTag(h, cmsSigProfileDescriptionTag, mlu);
        cmsMLUfree(mlu);
        return wrap(h);
    }();
    return p;
}

bool Profile::colorants(std::array<double, 9>& xyzColumns) const {
    auto h = static_cast<cmsHPROFILE>(impl_->handle);
    auto* r = static_cast<cmsCIEXYZ*>(cmsReadTag(h, cmsSigRedColorantTag));
    auto* g = static_cast<cmsCIEXYZ*>(cmsReadTag(h, cmsSigGreenColorantTag));
    auto* b = static_cast<cmsCIEXYZ*>(cmsReadTag(h, cmsSigBlueColorantTag));
    if (!r || !g || !b) return false;
    xyzColumns = {r->X, g->X, b->X, r->Y, g->Y, b->Y, r->Z, g->Z, b->Z};
    return true;
}

Result<Profile> Profile::linearized(const Profile& p) {
    if (!p.isRgb()) return makeError(Errc::color_profile, "Linearization needs an RGB profile");
    std::array<double, 9> m{};
    if (!p.colorants(m)) return makeError(Errc::color_profile, "Profile is not a matrix-shaper RGB profile");
    return linearFromColorants(m, "Linear " + p.description());
}

Result<Profile> Profile::linearFromColorants(const std::array<double, 9>& m, const std::string& description) {
    for (double v : m)
        if (!std::isfinite(v)) return makeError(Errc::color_profile, "Profile colorants are not finite");
    cmsHPROFILE h = cmsCreateProfilePlaceholder(nullptr);
    cmsSetProfileVersion(h, 4.3);
    cmsSetDeviceClass(h, cmsSigDisplayClass);
    cmsSetColorSpace(h, cmsSigRgbData);
    cmsSetPCS(h, cmsSigXYZData);
    cmsCIEXYZ r{m[0], m[3], m[6]}, g{m[1], m[4], m[7]}, b{m[2], m[5], m[8]};
    cmsWriteTag(h, cmsSigRedColorantTag, &r);
    cmsWriteTag(h, cmsSigGreenColorantTag, &g);
    cmsWriteTag(h, cmsSigBlueColorantTag, &b);
    cmsWriteTag(h, cmsSigMediaWhitePointTag, cmsD50_XYZ());
    cmsToneCurve* lin = cmsBuildGamma(nullptr, 1.0);
    cmsWriteTag(h, cmsSigRedTRCTag, lin);
    cmsWriteTag(h, cmsSigGreenTRCTag, lin);
    cmsWriteTag(h, cmsSigBlueTRCTag, lin);
    cmsFreeToneCurve(lin);
    cmsMLU* mlu = cmsMLUalloc(nullptr, 1);
    cmsMLUsetASCII(mlu, "en", "US", description.c_str());
    cmsWriteTag(h, cmsSigProfileDescriptionTag, mlu);
    cmsMLUfree(mlu);
    return wrap(h);
}

namespace {
std::atomic<bool> g_allowOptimisation{true};
}

namespace detail {
void setTransformOptimisation(bool allowed) {
    g_allowOptimisation.store(allowed, std::memory_order_relaxed);
}
bool usesFastPath(const Transform& t) {
    return t.impl_ && t.impl_->fast != nullptr;
}
} // namespace detail

// ---- matrix-shaper RGB → 8-bit RGB fast path (perf audit #7) ----
//
// LittleCMS's own optimisation of 16-bit and float inputs (pre-linearisation curves + CLUT) is up to tens of
// 8-bit codes off near black (test_perf_paths), so these transforms run the full-precision pipeline, at
// ≈ 100 ns per pixel. Between two matrix-shaper profiles the pipeline is: per-channel TRC → 3×3 matrix (plus
// the black-point offset) → inverse TRC per channel. The fast path evaluates exactly that from tables that
// LittleCMS itself computes with the full-precision pipeline:
//   1. input TRC: one linear value per input code (16-bit: 65 536 per channel; float input is quantised to
//      16 bits first);
//   2. the affine map between the two linear spaces (intent and black-point compensation included);
//   3. output: the 255 linear thresholds at which each 8-bit output code steps up, found by bisection.
// Every transform is checked against the full-precision pipeline on ≈ 50 000 colours (greys, every near-black
// code, random and out-of-gamut colours) when it is created and is used only if no output differs by more
// than 1 code; otherwise the full pipeline stays.
struct detail::MatrixShaperRgb8 {
    int inBits = 16;  ///< 16 or 32 (float)
    int inStride = 3; ///< samples per input pixel (3, or 4 with an alpha that the output drops)
    std::vector<float> lin[3];
    float m[9] = {}, o[3] = {};
    float thr[3][256] = {}; ///< thr[c][k]: smallest linear value with output code ≥ k + 1 (k < 255)

    static uint8_t encode(const float* t, float x) {
        int k = 0;
        for (int step = 128; step; step >>= 1)
            if (x >= t[k + step - 1]) k += step;
        return static_cast<uint8_t>(k);
    }

    void apply(const void* in, uint8_t* out, size_t n) const {
        const float* l0 = lin[0].data();
        const float* l1 = lin[1].data();
        const float* l2 = lin[2].data();
        for (size_t i = 0; i < n; ++i) {
            uint32_t q[3];
            if (inBits == 16) {
                const uint16_t* p = static_cast<const uint16_t*>(in) + i * inStride;
                q[0] = p[0];
                q[1] = p[1];
                q[2] = p[2];
            } else {
                const float* p = static_cast<const float*>(in) + i * inStride;
                for (int c = 0; c < 3; ++c) {
                    const float v = p[c] * 65535.0f + 0.5f;
                    q[c] = v <= 0.0f ? 0u : v >= 65535.0f ? 65535u : static_cast<uint32_t>(v);
                }
            }
            const float r = l0[q[0]], g = l1[q[1]], b = l2[q[2]];
            for (int c = 0; c < 3; ++c)
                out[i * 3 + c] = encode(thr[c], m[c * 3] * r + m[c * 3 + 1] * g + m[c * 3 + 2] * b + o[c]);
        }
    }
};

namespace {

using FastPtr = std::shared_ptr<detail::MatrixShaperRgb8>;

bool isMatrixShaperRgb(const Profile& p, Intent intent, cmsUInt32Number direction) {
    if (!p.isRgb()) return false;
    const auto h = static_cast<cmsHPROFILE>(p.handle());
    std::array<double, 9> m{};
    return cmsIsMatrixShaper(h) && !cmsIsCLUT(h, static_cast<cmsUInt32Number>(intent), direction) &&
           p.colorants(m);
}

cmsHTRANSFORM exactTransform(const Profile& a, cmsUInt32Number fa, const Profile& b, cmsUInt32Number fb,
                             Intent intent, cmsUInt32Number extra) {
    return cmsCreateTransform(static_cast<cmsHPROFILE>(a.handle()), fa, static_cast<cmsHPROFILE>(b.handle()),
                              fb, static_cast<cmsUInt32Number>(intent),
                              cmsFLAGS_NOCACHE | cmsFLAGS_NOOPTIMIZE | extra);
}

struct XfGuard {
    cmsHTRANSFORM t = nullptr;
    ~XfGuard() {
        if (t) cmsDeleteTransform(t);
    }
};

/// Test colours for the creation-time check: greys, every near-black code per channel, random and dark
/// colours.
std::vector<uint16_t> checkColours() {
    std::vector<uint16_t> v;
    auto push = [&](uint32_t r, uint32_t g, uint32_t b) {
        v.push_back(static_cast<uint16_t>(r));
        v.push_back(static_cast<uint16_t>(g));
        v.push_back(static_cast<uint16_t>(b));
    };
    for (uint32_t x = 0; x < 65536; x += 5)
        push(x, x, x);
    for (uint32_t x = 0; x < 3072; ++x) {
        push(x, 0, 0);
        push(0, x, 0);
        push(0, 0, x);
        push(x, x / 2, x / 4);
    }
    uint32_t s = 12345;
    auto rnd = [&] {
        s = s * 1664525u + 1013904223u;
        return s >> 16;
    };
    for (int i = 0; i < 16000; ++i)
        push(rnd(), rnd(), rnd());
    for (int i = 0; i < 4000; ++i)
        push(rnd() & 0x0FFF, rnd() & 0x0FFF, rnd() & 0x0FFF);
    return v;
}

FastPtr buildFast(const Profile& src, const PixelLayout& in, const Profile& dst, const PixelLayout& out,
                  Intent intent, bool bpc, cmsHTRANSFORM reference) {
    if ((in.bits != 16 && in.bits != 32) || in.channels != 3 || out.bits != 8 || out.channels != 3 ||
        out.alpha)
        return nullptr;
    if (!isMatrixShaperRgb(src, intent, LCMS_USED_AS_INPUT) ||
        !isMatrixShaperRgb(dst, intent, LCMS_USED_AS_OUTPUT))
        return nullptr;
    auto ls = Profile::linearized(src);
    auto ld = Profile::linearized(dst);
    if (!ls || !ld) return nullptr;
    auto f = std::make_shared<detail::MatrixShaperRgb8>();
    f->inBits = in.bits;
    f->inStride = in.alpha ? 4 : 3;
    const cmsUInt32Number rgbF = TYPE_RGB_FLT, rgb16 = TYPE_RGB_16, rgb8 = TYPE_RGB_8;
    // 1. input codes → linear (same primaries, so the matrices cancel: each channel is its own TRC)
    {
        XfGuard t{
            exactTransform(src, in.bits == 32 ? rgbF : rgb16, *ls, rgbF, Intent::relative_colorimetric, 0)};
        if (!t.t) return nullptr;
        std::vector<float> lin(65536 * 3);
        if (in.bits == 32) {
            std::vector<float> codes(65536 * 3);
            for (size_t i = 0; i < 65536; ++i)
                codes[i * 3] = codes[i * 3 + 1] = codes[i * 3 + 2] = static_cast<float>(i / 65535.0);
            cmsDoTransform(t.t, codes.data(), lin.data(), 65536);
        } else {
            std::vector<uint16_t> codes(65536 * 3);
            for (size_t i = 0; i < 65536; ++i)
                codes[i * 3] = codes[i * 3 + 1] = codes[i * 3 + 2] = static_cast<uint16_t>(i);
            cmsDoTransform(t.t, codes.data(), lin.data(), 65536);
        }
        for (int c = 0; c < 3; ++c) {
            f->lin[c].resize(65536);
            for (size_t i = 0; i < 65536; ++i)
                f->lin[c][i] = lin[i * 3 + c];
        }
    }
    // 2. linear source → linear destination: affine (intent and black-point compensation included)
    {
        XfGuard t{exactTransform(*ls, rgbF, *ld, rgbF, intent, bpc ? cmsFLAGS_BLACKPOINTCOMPENSATION : 0)};
        if (!t.t) return nullptr;
        const float basis[15] = {0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0.3f, 0.6f, 0.1f};
        float img[15];
        cmsDoTransform(t.t, basis, img, 5);
        for (int c = 0; c < 3; ++c) {
            f->o[c] = img[c];
            for (int k = 0; k < 3; ++k)
                f->m[c * 3 + k] = img[(k + 1) * 3 + c] - img[c];
            const float pred = f->m[c * 3] * 0.3f + f->m[c * 3 + 1] * 0.6f + f->m[c * 3 + 2] * 0.1f + f->o[c];
            if (std::abs(pred - img[12 + c]) > 1e-5f) return nullptr; // not affine
        }
    }
    // 3. linear destination → 8-bit codes: bisection for the 255 code steps of every channel at once
    {
        XfGuard t{exactTransform(*ld, rgbF, dst, rgb8, Intent::relative_colorimetric, 0)};
        if (!t.t) return nullptr;
        std::vector<double> lo(255 * 3, -1.0), hi(255 * 3, 2.0);
        std::vector<float> px(255 * 3);
        std::vector<uint8_t> code(255 * 3);
        for (int it = 0; it < 48; ++it) {
            for (size_t i = 0; i < px.size(); ++i)
                px[i] = static_cast<float>(0.5 * (lo[i] + hi[i]));
            cmsDoTransform(t.t, px.data(), code.data(), 255);
            for (size_t i = 0; i < px.size(); ++i) {
                const int k = static_cast<int>(i / 3); // pixel k: is the code above k?
                (code[i] >= k + 1 ? hi[i] : lo[i]) = px[i];
            }
        }
        for (int k = 0; k < 255; ++k)
            for (int c = 0; c < 3; ++c)
                f->thr[c][k] = static_cast<float>(hi[static_cast<size_t>(k) * 3 + c]);
        for (int c = 0; c < 3; ++c)
            f->thr[c][255] = std::numeric_limits<float>::infinity();
    }
    // 4. creation-time check against the full-precision pipeline
    const std::vector<uint16_t> cols = checkColours();
    const size_t n = cols.size() / 3;
    const size_t stride = static_cast<size_t>(f->inStride);
    std::vector<uint8_t> a(n * 3), b(n * 3);
    if (in.bits == 16) {
        std::vector<uint16_t> buf(n * stride, 65535);
        for (size_t i = 0; i < n; ++i)
            for (int c = 0; c < 3; ++c)
                buf[i * stride + c] = cols[i * 3 + c];
        cmsDoTransform(reference, buf.data(), a.data(), static_cast<cmsUInt32Number>(n));
        f->apply(buf.data(), b.data(), n);
    } else {
        std::vector<float> buf(n * stride, 1.0f);
        uint32_t s = 777;
        for (size_t i = 0; i < n; ++i)
            for (int c = 0; c < 3; ++c) {
                s = s * 1664525u +
                    1013904223u; // float inputs between the 16-bit codes, slightly out of range too
                buf[i * stride + c] = (cols[i * 3 + c] + ((s >> 8) & 0xFFFF) / 65536.0f - 0.5f) / 65535.0f;
            }
        cmsDoTransform(reference, buf.data(), a.data(), static_cast<cmsUInt32Number>(n));
        f->apply(buf.data(), b.data(), n);
    }
    for (size_t i = 0; i < a.size(); ++i)
        if (std::abs(int(a[i]) - int(b[i])) > 1) return nullptr;
    return f;
}

} // namespace

Transform::Impl::~Impl() {
    if (handle) cmsDeleteTransform(static_cast<cmsHTRANSFORM>(handle));
}

Result<Transform> Transform::create(const Profile& src, const PixelLayout& in, const Profile& dst,
                                    const PixelLayout& out, Intent intent, bool bpc) {
    ensureInit();
    cmsUInt32Number flags = cmsFLAGS_NOCACHE;
    if (bpc) flags |= cmsFLAGS_BLACKPOINTCOMPENSATION;
    if (in.alpha && out.alpha) flags |= cmsFLAGS_COPY_ALPHA;
    // LittleCMS's optimised 16-bit pipelines (pre-linearisation + CLUT) lose thousands of 16-bit codes
    // near black between matrix-shaper profiles of different gamma (measured: test_color, T11), and up to
    // tens of 8-bit codes when the output is 8-bit (test_perf_paths). Inputs or outputs of 16 bits or more
    // therefore evaluate the full-precision pipeline; 8-bit → 8-bit stays optimised. 16-bit/float → 8-bit RGB
    // between matrix-shaper profiles (the display) uses the checked fast path above.
    if (in.bits >= 16 || out.bits >= 16) flags |= cmsFLAGS_NOOPTIMIZE;
    cmsHTRANSFORM t = cmsCreateTransform(static_cast<cmsHPROFILE>(src.handle()), formatOf(in),
                                         static_cast<cmsHPROFILE>(dst.handle()), formatOf(out),
                                         static_cast<cmsUInt32Number>(intent), flags);
    if (!t) return makeError(Errc::color_profile, "Cannot build a color transform between these profiles");
    Transform tr;
    tr.impl_ = std::make_shared<Impl>();
    tr.impl_->handle = t;
    if (g_allowOptimisation.load(std::memory_order_relaxed))
        tr.impl_->fast = buildFast(src, in, dst, out, intent, bpc, t);
    return tr;
}

void Transform::apply(const void* in, void* out, size_t pixels) const {
    if (impl_->fast) {
        impl_->fast->apply(in, static_cast<uint8_t*>(out), pixels);
        return;
    }
    cmsDoTransform(static_cast<cmsHTRANSFORM>(impl_->handle), in, out, static_cast<cmsUInt32Number>(pixels));
}

std::string iccDescription(const std::vector<uint8_t>& icc) {
    if (icc.empty()) return {};
    ensureInit();
    cmsHPROFILE h = cmsOpenProfileFromMem(icc.data(), static_cast<cmsUInt32Number>(icc.size()));
    if (!h) return {};
    std::string d = describe(h);
    cmsCloseProfile(h);
    return d;
}

std::string sha256Hex(const void* data, size_t n) {
    Sha256 s;
    s.update(data, n);
    return s.finishHex();
}

double deltaE2000(const float* x, const float* y) {
    constexpr double kPi = 3.14159265358979323846;
    const double L1 = x[0], A1 = x[1], B1 = x[2], L2 = y[0], A2 = y[1], B2 = y[2];
    const double C1 = std::hypot(A1, B1), C2 = std::hypot(A2, B2), Cm = (C1 + C2) / 2;
    const double Cm7 = std::pow(Cm, 7), k25 = 6103515625.0; // 25^7
    const double G = 0.5 * (1 - std::sqrt(Cm7 / (Cm7 + k25)));
    const double a1 = (1 + G) * A1, a2 = (1 + G) * A2;
    const double C1p = std::hypot(a1, B1), C2p = std::hypot(a2, B2);
    auto hue = [&](double bb, double aa) {
        if (bb == 0 && aa == 0) return 0.0;
        const double h = std::atan2(bb, aa) * 180 / kPi;
        return h < 0 ? h + 360 : h;
    };
    const double h1 = hue(B1, a1), h2 = hue(B2, a2);
    const double dL = L2 - L1, dC = C2p - C1p;
    double dh = 0;
    if (C1p * C2p != 0) {
        dh = h2 - h1;
        if (dh > 180) dh -= 360;
        if (dh < -180) dh += 360;
    }
    const double dH = 2 * std::sqrt(C1p * C2p) * std::sin(dh / 2 * kPi / 180);
    const double Lm = (L1 + L2) / 2, Cpm = (C1p + C2p) / 2;
    double hm = h1 + h2;
    if (C1p * C2p != 0) {
        if (std::abs(h1 - h2) > 180) hm += hm < 360 ? 360 : -360;
        hm /= 2;
    }
    const double T = 1 - 0.17 * std::cos((hm - 30) * kPi / 180) + 0.24 * std::cos(2 * hm * kPi / 180) +
                     0.32 * std::cos((3 * hm + 6) * kPi / 180) - 0.20 * std::cos((4 * hm - 63) * kPi / 180);
    const double dTheta = 30 * std::exp(-std::pow((hm - 275) / 25, 2));
    const double Cpm7 = std::pow(Cpm, 7);
    const double Rc = 2 * std::sqrt(Cpm7 / (Cpm7 + k25));
    const double Sl = 1 + 0.015 * std::pow(Lm - 50, 2) / std::sqrt(20 + std::pow(Lm - 50, 2));
    const double Sc = 1 + 0.045 * Cpm, Sh = 1 + 0.015 * Cpm * T;
    const double Rt = -std::sin(2 * dTheta * kPi / 180) * Rc;
    return std::sqrt(std::pow(dL / Sl, 2) + std::pow(dC / Sc, 2) + std::pow(dH / Sh, 2) +
                     Rt * (dC / Sc) * (dH / Sh));
}

void linearSrgbToLab(const float* linear, float* lab) {
    const float r = linear[0], g = linear[1], b = linear[2];
    const float X = (0.4124f * r + 0.3576f * g + 0.1805f * b) / 0.95047f;
    const float Y = 0.2126f * r + 0.7152f * g + 0.0722f * b;
    const float Z = (0.0193f * r + 0.1192f * g + 0.9505f * b) / 1.08883f;
    auto f = [](float t) { return t > 0.008856f ? std::cbrt(t) : 7.787f * t + 16.0f / 116.0f; };
    const float fx = f(X), fy = f(Y), fz = f(Z);
    lab[0] = 116.0f * fy - 16.0f;
    lab[1] = 500.0f * (fx - fy);
    lab[2] = 200.0f * (fy - fz);
}

void srgbToLab(const float* rgb, float* lab) {
    const float linear[3] = {srgbToLinear(rgb[0]), srgbToLinear(rgb[1]), srgbToLinear(rgb[2])};
    linearSrgbToLab(linear, lab);
}

} // namespace fk
