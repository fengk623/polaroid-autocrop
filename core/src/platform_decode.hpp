// U067: decoding through the operating system (HEIC/HEIF): macOS ImageIO, Windows WIC. Elsewhere the call
// reports that the format is not available on this system.
#pragma once

#include "fk/common.hpp"
#include "fk/image.hpp"

#include <filesystem>

namespace fk::detail {

/// Decodes the first image of `path` to 8- or 16-bit RGB(A), without color conversion; fills `info.icc`
/// with the image's own profile when it has one. `orientation` is the EXIF number (1 to 8) by which the
/// pixels still have to be turned: ImageIO gives them as the sensor did, WIC's HEIF decoder turns them
/// itself.
Result<ImageBuffer> decodeWithSystem(const std::filesystem::path& path, ImageInfo& info, int& orientation);

} // namespace fk::detail
