// Internal: common temp-file + atomic-rename behaviour for all image sinks (RFC-0003).
#pragma once

#include "fk/image_io.hpp"
#include "fk/util.hpp"

#include <filesystem>

namespace fk::detail {

class SinkBase : public ImageSink {
  public:
    SinkBase(std::filesystem::path finalPath, WriteOptions opt)
        : final_(std::move(finalPath)), opt_(std::move(opt)) {
        temp_ = final_;
        temp_ += ".fk-tmp-" + randomToken(8);
    }
    ~SinkBase() override = default; // derived classes call abort() in their destructors if needed
    const std::filesystem::path& finalPath() const override { return final_; }

  protected:
    /// fsync the temp file, then move it to the final path with renameNoReplace (Errc::exists when the
    /// final path appeared meanwhile; the temp file is removed then).
    Status commit();
    void removeTemp();
    Status checkRows(int64_t n) const;

    std::filesystem::path final_, temp_;
    WriteOptions opt_;
    SizeI size_{};
    int channels_ = 0, bits_ = 0;
    int64_t rowsWritten_ = 0;
    bool begun_ = false, done_ = false;
};

/// #156: the profile as libpng takes it. It refuses one that is not as long as its header says (phone photos
/// have a few bytes behind Apple's Display P3) or, from version 4 on, not a multiple of 4: what follows the
/// profile is left out and the length made up with zeros. Empty for one that
/// libpng does not give back from a file with `channels` samples per pixel: damaged, or made for other pixels
/// (#160).
std::vector<uint8_t> profileForPng(std::vector<uint8_t> icc, int channels);

/// U077: true when 16-bit rows (native byte order, `channels` samples per pixel) hold data of at most
/// about 8 bits per sample: every channel shows at most 256 different values, and at least nine in ten of
/// the steps between neighbouring values are 128 or more (8-bit data times 257, or 8-bit data through a
/// tone curve). False for real 16-bit data, for 10 to 14 bits padded to 16, and when every channel is flat
/// (one value: nothing can be told). The PNG writer chooses its Deflate settings by it.
bool sixteenBitRowsHoldEightBitData(const uint8_t* rows, int64_t n, size_t stride, int64_t width,
                                    int channels);

} // namespace fk::detail
