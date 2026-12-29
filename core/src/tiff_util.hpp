// Internal libtiff helpers shared by the TIFF reader and writers.
#pragma once

#include "fk/common.hpp"
#include "fk/image.hpp"

#include <tiffio.h>

#include <filesystem>
#include <string>

namespace fk::detail {

/// Opens a TIFF with a UTF-8/wide path (TIFFOpenW on Windows).
TIFF* tiffOpenPath(const std::filesystem::path& p, const char* mode);
void clearTiffError();
std::string lastTiffError();

/// Reader limits (U046): real TIFF tiles are at most a few thousand pixels across.
inline constexpr uint32_t kMaxTiffTileSide = 1u << 15;
inline constexpr uint64_t kMaxTiffTileBytes = 256ull << 20;

struct RawTiffLayout {
    int spp = 0; ///< samples per pixel in the file (ImageInfo::channels is one less with dropExtra)
    bool dropExtra = false;     ///< the last sample is no transparency (ExtraSamples 0 or missing): left out
    bool premultiplied = false; ///< ExtraSamples 1: the colour is stored multiplied by the alpha
    bool minIsWhite = false;
    bool ycbcrJpeg = false;
    bool linearRaw = false; ///< Linear DNG (PhotometricInterpretation 34892), read as camera RGB (U067)
};

/// Validates the current directory and fills ImageInfo. Errc::unsupported_format with a reason.
/// `allowLinearRaw`: a Linear DNG is read (scans, U067); otherwise it is refused with an explanation.
Status readTiffInfo(TIFF* t, const std::filesystem::path& path, ImageInfo& info, RawTiffLayout& raw,
                    bool allowLinearRaw = false);

} // namespace fk::detail
