// Internal: parallel decoding of row ranges of one TIFF with independent libtiff handles (perf audit #4).
//
// libtiff handles are never shared between threads: each worker gets its own reader of the same file. The
// readers are only opened when the file still has the very layout of the original reader (size, strip/tile
// offsets and byte counts), so a file replaced under the same path is never mixed in. Workers write
// disjoint outputs, so results are identical to the serial pass whatever the split.
#pragma once

#include "fk/common.hpp"
#include "fk/image_io.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace fk::detail {

/// Decode workers for a pass that decodes `bytes` (≥ 1): 1 below 32 MB (opening readers would cost more than
/// it saves), else min(4, hardware threads − 1); or the count forced by setDecodeThreads, for any size.
int decodeThreadsFor(uint64_t bytes);
/// Benchmarks and tests: forces the decode worker count (0 = automatic).
void setDecodeThreads(int n);

/// Up to `extra` additional readers of the TIFF behind `src`. Empty when `src` is not a TIFF read through
/// strips or tiles (the scanline cursor of huge strips cannot be split, T10), when it is uncompressed (I/O
/// bound: parallel reads would only seek), or when the file at its path no longer matches `src`.
std::vector<std::unique_ptr<ImageSource>> openSiblingReaders(ImageSource& src, int extra);

/// Runs `fn(reader, part, parts, stopped)` for every part on its own thread (part 0 on the calling thread
/// with `src`). `parts` is 1 + the readers that could be opened, at most `wanted`. `stopped()` turns true
/// once an earlier part has failed, so later parts can give up early; the error of the earliest failing
/// part is returned (as the serial pass would have reported it). Exceptions are rethrown on the caller.
using PartFn =
    std::function<Status(ImageSource& reader, int part, int parts, const std::function<bool()>& stopped)>;
Status runPartsInParallel(ImageSource& src, int wanted, const PartFn& fn);

/// Splits [0, n) into `parts` contiguous ranges whose inner boundaries are multiples of `align`.
std::vector<int64_t> splitRange(int64_t n, int parts, int64_t align);

} // namespace fk::detail
