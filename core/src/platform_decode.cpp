// U067: HEIC/HEIF scans through the system's decoder. No HEVC decoder is shipped with FrameKeeper (patents,
// licences): macOS reads HEIC natively; Windows needs Microsoft's "HEIF Image Extensions" (and "HEVC Video
// Extensions") from the Microsoft Store.
#include "platform_decode.hpp"

#include "fk/util.hpp"

#include <cstring>
#include <vector>

#if defined(__APPLE__)
#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <ImageIO/ImageIO.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <wincodec.h>
#include <windows.h>
#endif

namespace fk::detail {

#if defined(__APPLE__)

namespace {
template <class T> struct CfRef {
    T ref = nullptr;
    ~CfRef() {
        if (ref) CFRelease(ref);
    }
};
} // namespace

Result<ImageBuffer> decodeWithSystem(const std::filesystem::path& path, ImageInfo& info, int& orientation) {
    orientation = 1;
    const std::string u8 = pathToUtf8(path);
    CfRef<CFURLRef> url{CFURLCreateFromFileSystemRepresentation(
        nullptr, reinterpret_cast<const UInt8*>(u8.data()), static_cast<CFIndex>(u8.size()), false)};
    if (!url.ref) return makeError(Errc::io_open, "Cannot open file", u8);
    CfRef<CGImageSourceRef> src{CGImageSourceCreateWithURL(url.ref, nullptr)};
    if (!src.ref || CGImageSourceGetCount(src.ref) < 1)
        return makeError(Errc::damaged_file, "HEIC cannot be decoded", u8);
    if (CfRef<CFDictionaryRef> props{CGImageSourceCopyPropertiesAtIndex(src.ref, 0, nullptr)}; props.ref) {
        int o = 1;
        const void* v = CFDictionaryGetValue(props.ref, kCGImagePropertyOrientation);
        if (v && CFGetTypeID(v) == CFNumberGetTypeID() &&
            CFNumberGetValue(static_cast<CFNumberRef>(v), kCFNumberIntType, &o) && o >= 1 && o <= 8)
            orientation = o;
    }
    CfRef<CGImageRef> img{CGImageSourceCreateImageAtIndex(src.ref, 0, nullptr)};
    if (!img.ref) return makeError(Errc::damaged_file, "HEIC cannot be decoded", u8);
    const size_t w = CGImageGetWidth(img.ref), h = CGImageGetHeight(img.ref);
    const bool deep = CGImageGetBitsPerComponent(img.ref) > 8;
    CGColorSpaceRef cs = CGImageGetColorSpace(img.ref);
    CfRef<CGColorSpaceRef> own;
    if (!cs || CGColorSpaceGetModel(cs) != kCGColorSpaceModelRGB) {
        own.ref = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        cs = own.ref;
    }
    if (CfRef<CFDataRef> icc{CGColorSpaceCopyICCData(cs)}; icc.ref)
        info.icc.assign(CFDataGetBytePtr(icc.ref), CFDataGetBytePtr(icc.ref) + CFDataGetLength(icc.ref));
    const size_t bpc = deep ? 16 : 8;
    const size_t stride = w * 4 * (bpc / 8);
    std::vector<uint8_t> rgbx(stride * h);
    const CGBitmapInfo bi = static_cast<CGBitmapInfo>(kCGImageAlphaNoneSkipLast) |
                            (deep ? static_cast<CGBitmapInfo>(kCGBitmapByteOrder16Host) : 0);
    CfRef<CGContextRef> ctx{CGBitmapContextCreate(rgbx.data(), w, h, bpc, stride, cs, bi)};
    if (!ctx.ref) return makeError(Errc::damaged_file, "HEIC cannot be decoded", u8 + ": no bitmap context");
    CGContextSetBlendMode(ctx.ref, kCGBlendModeCopy);
    CGContextDrawImage(ctx.ref, CGRectMake(0, 0, static_cast<CGFloat>(w), static_cast<CGFloat>(h)), img.ref);
    auto b = ImageBuffer::create(static_cast<int64_t>(w), static_cast<int64_t>(h), 3, deep ? 16 : 8);
    if (!b) return b.error();
    const size_t bps = bpc / 8;
    for (size_t y = 0; y < h; ++y) {
        const uint8_t* s = rgbx.data() + y * stride;
        uint8_t* d = b->row(static_cast<int64_t>(y));
        for (size_t x = 0; x < w; ++x)
            std::memcpy(d + x * 3 * bps, s + x * 4 * bps, 3 * bps);
    }
    return std::move(b.value());
}

#elif defined(_WIN32)

namespace {
template <class T> struct ComPtr {
    T* p = nullptr;
    ~ComPtr() {
        if (p) p->Release();
    }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
};
struct ComInit {
    HRESULT hr;
    ComInit() : hr(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
    ~ComInit() {
        if (SUCCEEDED(hr)) CoUninitialize();
    }
};
Error heifMissing() {
    return makeError(
        Errc::capability,
        "Windows cannot read HEIC photos yet. Install \"HEIF Image Extensions\" and \"HEVC Video "
        "Extensions\" from the Microsoft Store, then try again.",
        "WIC has no HEIF decoder");
}
} // namespace

Result<ImageBuffer> decodeWithSystem(const std::filesystem::path& path, ImageInfo& info, int& orientation) {
    orientation = 1;
    ComInit com;
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(
            CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
        return makeError(Errc::capability, "Windows Imaging Component is not available");
    ComPtr<IWICBitmapDecoder> dec;
    HRESULT hr = factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                    WICDecodeMetadataCacheOnDemand, &dec);
    if (hr == WINCODEC_ERR_COMPONENTNOTFOUND) return heifMissing();
    if (FAILED(hr)) return makeError(Errc::damaged_file, "HEIC cannot be decoded", pathToUtf8(path));
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(dec->GetFrame(0, &frame))) return heifMissing(); // the HEVC codec is missing
    UINT w = 0, h = 0;
    frame->GetSize(&w, &h);
    WICPixelFormatGUID fmt{};
    frame->GetPixelFormat(&fmt);
    ComPtr<IWICComponentInfo> ci;
    UINT bpp = 24;
    if (SUCCEEDED(factory->CreateComponentInfo(fmt, &ci))) {
        ComPtr<IWICPixelFormatInfo> pfi;
        if (SUCCEEDED(ci->QueryInterface(IID_PPV_ARGS(&pfi)))) pfi->GetBitsPerPixel(&bpp);
    }
    const bool deep = bpp > 32;
    ComPtr<IWICColorContext> ctx;
    if (SUCCEEDED(factory->CreateColorContext(&ctx))) {
        IWICColorContext* list[1] = {ctx.p};
        UINT n = 0;
        if (SUCCEEDED(frame->GetColorContexts(1, list, &n)) && n == 1) {
            WICColorContextType type{};
            UINT size = 0;
            if (SUCCEEDED(ctx->GetType(&type)) && type == WICColorContextProfile &&
                SUCCEEDED(ctx->GetProfileBytes(0, nullptr, &size)) && size > 0) {
                info.icc.resize(size);
                if (FAILED(ctx->GetProfileBytes(size, info.icc.data(), &size))) info.icc.clear();
            }
        }
    }
    ComPtr<IWICBitmapSource> conv;
    if (FAILED(WICConvertBitmapSource(deep ? GUID_WICPixelFormat48bppRGB : GUID_WICPixelFormat24bppRGB,
                                      frame.p, &conv)))
        return makeError(Errc::damaged_file, "HEIC cannot be decoded", pathToUtf8(path));
    auto b = ImageBuffer::create(w, h, 3, deep ? 16 : 8);
    if (!b) return b.error();
    if (FAILED(conv->CopyPixels(nullptr, static_cast<UINT>(b->rowBytes()),
                                static_cast<UINT>(b->rowBytes() * static_cast<size_t>(h)), b->data())))
        return heifMissing();
    return std::move(b.value());
}

#else

Result<ImageBuffer> decodeWithSystem(const std::filesystem::path& path, ImageInfo&, int& orientation) {
    orientation = 1;
    return makeError(Errc::unsupported_format, "HEIC photos can be opened on macOS and Windows only",
                     pathToUtf8(path));
}

#endif

} // namespace fk::detail
