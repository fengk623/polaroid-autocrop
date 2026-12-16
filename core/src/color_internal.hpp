// Internal colour hooks for tests and benchmarks.
#pragma once

namespace fk::detail {

/// Tests and benchmarks: when false, Transform::create builds every transform with the full-precision
/// (unoptimised) LittleCMS pipeline, the reference that optimised 8-bit-output transforms are checked
/// against. Default true. Not for concurrent use with Transform::create.
void setTransformOptimisation(bool allowed);

// bool usesFastPath(const Transform&) — declared in fk/color.hpp (a friend of Transform): true when the
// transform runs the checked matrix-shaper → 8-bit fast path instead of LittleCMS.

} // namespace fk::detail
