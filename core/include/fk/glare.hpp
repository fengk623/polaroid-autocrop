// FrameKeeper core — reducing reflected light in photographs of prints (RFC-0019).
#pragma once

#include "fk/common.hpp"
#include "fk/geometry.hpp"
#include "fk/image.hpp"
#include "fk/image_io.hpp"

#include <optional>
#include <vector>

namespace fk {

/// The light that the glossy surface of a photographed print reflects into the camera, estimated for one
/// picture area: it adds to the picture, changes slowly from place to place and has no colour of its own.
/// Where the picture has no dark detail that could show it (a clear sky, a white wall), it is taken from the
/// surroundings; what is burnt out stays burnt out. One picture alone cannot tell a light sky from a weak
/// reflection, so the user can mark where the reflections are: then only the marked places change.
class GlareMap {
  public:
    /// Where the picture has to be sampled for an estimate (scan coordinates, always the same number).
    static std::vector<Vec2> samplePoints(const Shape& picture);
    /// From the darkest channel at each of samplePoints(picture), linear light [0,1]. nullopt when no
    /// reflected light shows, or for a shape that is not valid. `marks` (scan coordinates): the places the
    /// user marked as reflections; empty = look for them.
    static std::optional<GlareMap> fromSamples(const Shape& picture, const std::vector<float>& darkest,
                                               const std::vector<Ellipse>& marks = {});

    /// The reflected light at a point of the scan (linear [0,1]); 0 outside the picture area.
    float at(Vec2 scan) const;
    float strongest() const;

  private:
    Shape picture_{};
    RectD box_{};
    Mat3 toGrid_{};
    std::vector<float> light_;
};

/// Reads the scan at the sample points. `gamma`: see glareGamma.
Result<std::optional<GlareMap>> estimateGlare(ImageSource& src, const Shape& picture,
                                              const std::vector<Ellipse>& marks, const CancelToken& cancel);
/// The exponent that turns the image's values into linear light, near enough for a slowly changing haze.
double glareGamma(const ImageInfo& info);
/// Takes the light out of `n` pixels of one row (8 or 16 bits, interleaved; alpha stays as it is). `toScan`
/// maps the row's pixel centres (0.5, y + 0.5), (1.5, y + 0.5), … to the scan.
void reduceGlare(const GlareMap& map, double gamma, const Mat3& toScan, int64_t y, uint8_t* row, int64_t n,
                 int channels, int bits);

} // namespace fk
