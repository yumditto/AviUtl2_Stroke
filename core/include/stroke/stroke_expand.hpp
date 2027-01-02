#pragma once
// stroke_expand.hlsl を C++ として読むためのもの。HLSL の型と関数のうち、使っているものだけを用意する
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace stroke::expand {

using uint = std::uint32_t;

struct float2 {
    float x = 0, y = 0;
    constexpr float2() = default;
    constexpr float2(float x_, float y_) : x(x_), y(y_) {}
};
inline float2 operator+(float2 a, float2 b) { return {a.x + b.x, a.y + b.y}; }
inline float2 operator-(float2 a, float2 b) { return {a.x - b.x, a.y - b.y}; }
inline float2 operator*(float2 a, float k) { return {a.x * k, a.y * k}; }

using std::abs;
using std::atan2;
using std::clamp;
using std::cos;
using std::max;
using std::min;
using std::sin;
using std::floor;
using std::sqrt;

#define STROKE_FN inline
#define STROKE_PRECISE
#include "stroke/stroke_expand.hlsl"
#undef STROKE_FN
#undef STROKE_PRECISE

static_assert(sizeof(Node) == 64);
static_assert(sizeof(Piece) == 32);
static_assert(sizeof(Place) == 48);
static_assert(sizeof(DepthLook) == 16);

// HLSL の #define を、C++ の中で使いやすい名前にする
inline constexpr uint kBody = PIECE_BODY, kArc = PIECE_ARC, kMiter = PIECE_MITER, kBevel = PIECE_BEVEL, kSquare = PIECE_SQUARE;
inline constexpr uint kFill = PIECE_FILL, kRim = PIECE_RIM, kBlot = PIECE_BLOT, kPaint = PIECE_PAINT;
inline constexpr uint kBrush = PIECE_BRUSH, kBrushRight = BRUSH_RIGHT, kBrushLeft = BRUSH_LEFT, kBrushHardStart = BRUSH_HARD_START, kBrushHardEnd = BRUSH_HARD_END;
inline constexpr uint kOut = REF_OUT, kMinus = REF_MINUS, kNormal = REF_NORMAL;
inline constexpr uint kSoft = PIECE_SOFT, kSecond = PIECE_SECOND, kHardClip = PIECE_HARD_CLIP;
inline constexpr uint kNearest = DEPTH_NEAREST, kDensest = DEPTH_DENSEST, kRanked = DEPTH_RANKED;
inline constexpr float kCoverShare = COVER_SHARE;
#undef COVER_SHARE
inline constexpr float kCoverBand = 1.25f;  // 奥行きの絵で、線の縁の外まで覆う幅 (px)。縁のにじみと、画素の真ん中から角までの長さより大きくする
#undef DEPTH_NEAREST
#undef DEPTH_DENSEST
#undef DEPTH_RANKED
#undef PIECE_BODY
#undef PIECE_ARC
#undef PIECE_MITER
#undef PIECE_BEVEL
#undef PIECE_SQUARE
#undef PIECE_FILL
#undef PIECE_RIM
#undef PIECE_BLOT
#undef PIECE_PAINT
#undef PIECE_BRUSH
#undef BRUSH_RIGHT
#undef BRUSH_LEFT
#undef BRUSH_HARD_START
#undef BRUSH_HARD_END
#undef PIECE_SOFT
#undef PIECE_SECOND
#undef PIECE_HARD_CLIP
#undef REF_OUT
#undef REF_MINUS
#undef REF_NORMAL
#undef PEN_ROUND
#undef PEN_FLAT

inline constexpr uint kVerticesPerPiece = 12;
inline bool is_brush(const Piece& p) { return (p.kind & 255u) == kBrush; }

// 面の部品 (塗り・飾り・画像ブラシ) か。線の部品とは、点の番号の使い方が違う
inline bool is_sheet(const Piece& p) { return (p.kind & 255u) >= kFill; }
// 点の番号を、全部 by だけ進める
inline void shift_nodes(Piece& p, uint by) {
    p.node += by;
    p.next += by;
    if ((p.kind & 255u) == kFill || (p.kind & 255u) == kBlot) p.first += by;
    if (p.clip_start) p.clip_start += by;
    if (p.clip_end) p.clip_end += by;
}
// 場所を決めている点の番号を、順に渡す
template <typename F>
void each_node(const Piece& p, const F& visit) {
    visit(p.node);
    if ((p.kind & 255u) == kBody || is_sheet(p)) visit(p.next);
    if ((p.kind & 255u) == kFill) visit(p.first);
}

}  // namespace stroke::expand
