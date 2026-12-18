// Internal: one decoded copy of a whole-file format (camera raw, PNG, JPEG, WebP, HEIC) for every source
// that has the file open at the same time (U076).
//
// TIFF scans are read in bands; the other formats are decoded whole by openScan, each time: a camera raw
// file was developed again (4 s for 26 MP) for every snap to an edge, every export and every new detection
// of the scan on the screen, and each of these held its own copy of the pixels. Now a source that is opened
// while another source of the same file is alive shares that source's pixels, and sources opened at the
// same time decode once. Nothing is kept beyond the last source: the pixels are freed with it, as before.
#pragma once

#include "fk/common.hpp"
#include "fk/image.hpp"
#include "fk/image_io.hpp"
#include "fk/metadata.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>

namespace fk::detail {

struct DecodedScan {
    ImageBuffer pixels;
    ImageInfo info;
    MetadataSet meta;
};

/// The decoded file at `path`: the pixels of a source that is still alive, when the file is still the one
/// that source decoded (same size, same modification time, same first 64 KiB as just before its decode),
/// otherwise `decode()`. Not told apart: a file rewritten with the same size, the same time and other bytes
/// only beyond the first 64 KiB.
/// Callers that arrive while another caller decodes the same file wait for it and share its result; when
/// that decode fails, each decodes for itself and gets its own error. `decode` runs without any lock held.
Result<std::shared_ptr<const DecodedScan>>
sharedDecodedScan(const std::filesystem::path& path, const std::function<Result<DecodedScan>()>& decode);

/// Counters since the start of the process, for tests and benchmarks: decodes run, opens that took the
/// pixels of a live source, opens that waited for a decode in progress.
struct DecodedShareStats {
    uint64_t decodes = 0, shared = 0, waited = 0;
};
DecodedShareStats decodedShareStats();

} // namespace fk::detail
