#pragma once
// stroke_touch.hlsl を C++ として読むためのもの
#include "stroke/stroke_expand.hpp"

namespace stroke::expand {

#define STROKE_FN inline
#define STROKE_NODES const Node*
#include "stroke/stroke_touch.hlsl"
#undef STROKE_FN
#undef STROKE_NODES
inline constexpr uint kJumpStops = JUMP_STOPS, kJumpEnds = JUMP_ENDS, kJumpFallsAtSeam = JUMP_FALLS_AT_SEAM, kJumpFallsAtTurn = JUMP_FALLS_AT_TURN;
#undef TOUCH_STEPS
#undef JUMP_STOPS
#undef JUMP_ENDS
#undef JUMP_FALLS_AT_SEAM
#undef JUMP_FALLS_AT_TURN

}  // namespace stroke::expand
