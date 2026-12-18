// Camera raw scans through LibRaw (Sony, Panasonic, Canon, Nikon, Fujifilm, Sigma, Leica, Olympus / OM,
// Phase One IIQ, mosaic DNG). The file is developed once: the camera's white balance and colour matrix,
// brightened so that 0.1 % of the pixels clip (as LibRaw/dcraw's default rendering), highlights clipped, AHD
// demosaicing, 16 bits in ProPhoto RGB (gamma 1.8, the profile is embedded), so the scan is colour managed
// like any tagged scan and nothing of the camera's gamut is lost.
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif
#include "fk/color.hpp"
#include "fk/image_io.hpp"
#include "fk/metadata.hpp"
#include "fk/util.hpp"

#include <libraw/libraw.h>

#include <memory>
#include <string>

namespace fk {

namespace {
std::string trimmed(const char* s) {
    std::string out(s ? s : "");
    while (!out.empty() && (out.back() == ' ' || out.back() == '\0'))
        out.pop_back();
    return out;
}

Error rawError(int rc, const std::filesystem::path& path) {
    if (rc == LIBRAW_FILE_UNSUPPORTED)
        return makeError(Errc::unsupported_format, "This camera raw file is not supported", pathToUtf8(path));
    if (rc == LIBRAW_UNSUFFICIENT_MEMORY)
        return makeError(Errc::io_read, "Not enough memory to develop the camera raw file", pathToUtf8(path));
    if (rc == LIBRAW_IO_ERROR)
        return makeError(Errc::io_read, "The camera raw file could not be read", pathToUtf8(path));
    if (rc == LIBRAW_DATA_ERROR || rc == LIBRAW_TOO_BIG || rc == LIBRAW_MEMPOOL_OVERFLOW)
        return makeError(Errc::damaged_file, "The camera raw file is damaged", pathToUtf8(path));
    return makeError(Errc::unsupported_format, "The camera raw file could not be developed",
                     pathToUtf8(path) + ": " + libraw_strerror(rc));
}
} // namespace

bool isCameraRawExtension(const std::filesystem::path& path) {
    std::string e = pathToUtf8(path.extension());
    for (auto& c : e)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    static const char* const exts[] = {".arw", ".srf", ".sr2", ".rw2", ".raw", ".cr2", ".cr3", ".crw",
                                       ".nef", ".nrw", ".raf", ".x3f", ".rwl", ".orf", ".iiq", ".dng"};
    for (const char* x : exts)
        if (e == x) return true;
    return false;
}

Result<ImageBuffer> readCameraRaw(const std::filesystem::path& path, ImageInfo* infoOut,
                                  MetadataSet* metaOut) {
    auto lr = std::make_unique<LibRaw>(); // ~ hundreds of kB of state: not on the stack
    // LibRaw reports corrupt data through this callback (by default it prints to stderr and carries on,
    // producing a garbled picture): a damaged file is refused instead
    bool corrupt = false;
    lr->set_dataerror_handler([](void* flag, const char*, INT64) { *static_cast<bool*>(flag) = true; },
                              &corrupt);
    auto& prm = lr->imgdata.params;
    prm.output_bps = 16;
    prm.output_color = 4; // ProPhoto (ROMM, D50)
    prm.gamm[0] = 1.0 / 1.8;
    prm.gamm[1] = 0.0; // pure power 1.8, as Profile::proPhoto()
    prm.use_camera_wb = 1;
    prm.use_camera_matrix = 1;
    prm.no_auto_bright = 0;
    prm.auto_bright_thr = 0.001f; // brightened as a camera's own rendering, 0.1 % of pixels may clip
    prm.highlight = 0;
    prm.user_qual = 3; // AHD
#ifdef _WIN32
    int rc = lr->open_file(path.wstring().c_str());
#else
    int rc = lr->open_file(path.c_str());
#endif
    if (rc != LIBRAW_SUCCESS) return rawError(rc, path);
    if ((rc = lr->unpack()) != LIBRAW_SUCCESS) return rawError(rc, path);
    if (corrupt) return rawError(LIBRAW_DATA_ERROR, path);
    if ((rc = lr->dcraw_process()) != LIBRAW_SUCCESS) return rawError(rc, path);
    if (corrupt) return rawError(LIBRAW_DATA_ERROR, path);
    int w = 0, h = 0, colors = 0, bps = 0;
    lr->get_mem_image_format(&w, &h, &colors, &bps);
    if (w <= 0 || h <= 0 || colors != 3 || bps != 16)
        return makeError(Errc::unsupported_format, "The camera raw file could not be developed",
                         pathToUtf8(path) + ": " + std::to_string(colors) + " colours");
    auto b = ImageBuffer::create(w, h, 3, 16);
    if (!b) return b.error();
    if ((rc = lr->copy_mem_image(b->row(0), static_cast<int>(b->rowBytes()), 0)) != LIBRAW_SUCCESS)
        return rawError(rc, path);

    ImageInfo ii;
    ii.width = w;
    ii.height = h;
    ii.channels = 3;
    ii.bitsPerSample = 16;
    ii.photometric = Photometric::rgb;
    ii.format = FileFormat::raw;
    ii.compression = Compression::other;
    ii.icc = Profile::proPhoto().icc();
    ii.iccDescription = iccDescription(ii.icc);
    std::error_code ec;
    ii.fileSize = std::filesystem::file_size(path, ec);
    if (infoOut) *infoOut = ii;
    if (metaOut) {
        MetadataSet m;
        m.make = trimmed(lr->imgdata.idata.make);
        m.model = trimmed(lr->imgdata.idata.model);
        m.artist = trimmed(lr->imgdata.other.artist);
        *metaOut = m;
    }
    return b;
}

} // namespace fk
