#pragma once
// soft_shape.hlsl を C++ として読むためのもの
#include "stroke/stroke_expand.hpp"

namespace stroke::expand {

using std::pow;

#define STROKE_FN inline
#include "stroke/soft_shape.hlsl"
#undef STROKE_FN

inline constexpr uint kSoftRoundA = SOFT_ROUND_A, kSoftRoundB = SOFT_ROUND_B, kSoftHardA = SOFT_HARD_A, kSoftHardB = SOFT_HARD_B;
inline constexpr uint kSoftVertices = SOFT_VERTICES;
inline constexpr float kSoftEdge = SOFT_EDGE;
#undef SOFT_ROUND_A
#undef SOFT_ROUND_B
#undef SOFT_HARD_A
#undef SOFT_HARD_B
#undef SOFT_VERTICES
#undef SOFT_EDGE
#undef SOFT_SEAM
#undef SOFT_CREASE
#undef SOFT_DENSEST

}  // namespace stroke::expand
