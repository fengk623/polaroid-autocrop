// Internal: the shared "write side" of export and compositing — layout, colour policy (one conversion),
// depth, metadata/XMP, streaming sink, verification and report (RFC-0005, RFC-0007).
#pragma once

#include "fk/export.hpp"
#include "fk/hash.hpp"
#include "pixel_ops.hpp"

#include <memory>
#include <optional>
#include <utility>

namespace fk::detail {

/// For an output named `<base>_vNNN.<ext>` and written as version NNN: the next free version path and its
/// number (nextFreeVersionPath). Otherwise (another naming, a version that does not match) nullopt.
std::optional<std::pair<std::filesystem::path, int>>
nextVersionAfterCollision(const std::filesystem::path& out, int version);

/// Runs `once(req)`; when it fails with Errc::exists because a versioned output name was taken meanwhile,
/// runs it again for the next free version (a few times at most). Fills ExportReport::version.
template <class Request, class Once> Result<ExportReport> withNextVersionOnCollision(Request req, Once once) {
    constexpr int kAttempts = 8;
    for (int attempt = 1;; ++attempt) {
        auto r = once(req);
        if (r) {
            r->version = req.ids.version;
            return r;
        }
        if (r.error().code != Errc::exists || attempt >= kAttempts) return r;
        auto next = nextVersionAfterCollision(req.output, req.ids.version);
        if (!next) return r;
        req.output = next->first;
        req.ids.version = next->second;
    }
}

struct OutputLayout {
    int srcCh = 0, srcBits = 0, outCh = 0, outBits = 0;
    bool srcAlpha = false;
    std::vector<std::string> notes;
};

/// Validates format/depth constraints. Errc::needs_confirmation for an unconsented 16→8 reduction. A grey
/// scan converted to an RGB profile is written with three colour channels.
Result<OutputLayout> computeOutputLayout(const ImageInfo& in, const WriteOptions& write,
                                         const ColorPolicy& color, bool allowDepthReduction);

/// The note on a round image area in this format (empty clip: call only when there is one).
const char* roundAreaNote(FileFormat f);

class OutputStage {
  public:
    struct Params {
        const ImageInfo* srcInfo = nullptr;
        const MetadataSet* srcMeta = nullptr;
        WriteOptions write;
        ColorPolicy color;
        PrivacyPreset privacy = PrivacyPreset::keep_all_safe;
        XmpIds ids;
        std::filesystem::path output;
        SizeI outSize{};
        double dpiScale = 1.0;
        int quarterTurns = 0; ///< the output is turned: an odd number swaps the horizontal and vertical dpi
        bool allowDepthReduction = false;
        /// UX-02 (U010): a round image area — outside it PNG/TIFF become transparent, JPEG is filled white,
        /// Linear DNG keeps the frame (no transparency); `outToScan` maps output pixels to the scan.
        std::optional<Ellipse> clip;
        Mat3 outToScan{};
        double outPerScanPx = 1.0;
    };
    ~OutputStage();
    Status open(const Params& p, ExportReport& rep);
    /// Rows in the source layout (source channels and depth).
    Status writeRows(const uint8_t* rows, int64_t n, size_t stride);
    Status finish(bool verify, const CancelToken& cancel, ExportReport& rep);
    void abort();
    const OutputLayout& layout() const { return lay_; }

  private:
    OutputLayout lay_;
    WriteOptions w_;
    RowConverter conv_;
    std::unique_ptr<ImageSink> sink_;
    Sha256 hash_;
    std::unique_ptr<SignatureAccumulator> sig_;
    AccountedBuffer outRow_;
    AccountedBuffer colorRow_; ///< converted channels before the clip is applied
    enum class Clip { none, alpha, white } clip_ = Clip::none;
    std::optional<Ellipse> ellipse_;
    Mat3 outToScan_{};
    double outPerScanPx_ = 1.0;
    int convCh_ = 0;  ///< channels the converter writes: the colour, and the scan's own transparency
    int colorCh_ = 0; ///< colour channels of these
    SizeI size_{};
    int64_t y_ = 0;
    bool open_ = false;
};

} // namespace fk::detail
