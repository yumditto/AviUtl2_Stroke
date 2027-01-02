#pragma once
// 線の色のグラデーション (docs/s2-width-color-trim.md)。色の並びから、GPU で引く表を作る
#include <array>
#include <cstdint>
#include <vector>

#include "stroke/stroke_expand.hpp"

namespace stroke {

namespace expand {
using std::pow;
#define STROKE_FN inline
#include "stroke/stroke_color.hlsl"
#undef STROKE_FN
static_assert(sizeof(ColorLook) == 32);
inline constexpr uint kColorAlong = COLOR_ALONG, kColorX = COLOR_X, kColorY = COLOR_Y;
#undef COLOR_ALONG
#undef COLOR_X
#undef COLOR_Y
}  // namespace expand

// 番号はプロジェクトに保存されるので、変えない
enum class ColorMix : int { Oklab = 0, Oklch = 1, Linear = 2, Srgb = 3, Hsl = 4 };
inline constexpr int kColorMixCount = 5;

inline constexpr int kMaxColors = 16;

struct ColorStop {
    float at = 0;                             // 位置 (0〜1)
    unsigned char r = 255, g = 255, b = 255;  // sRGB
    unsigned char a = 255;
    bool operator==(const ColorStop&) const = default;
};

struct Gradient {
    std::array<ColorStop, kMaxColors> stops{};
    int count = 1;
    ColorMix mix = ColorMix::Oklab;
    float blend = 1;  // 0 = 境目がくっきりした縞、1 = なめらか
    float hue = 0;    // 全部の色の色相をずらす (度)
    bool loop = false;  // 終わりの色から初めの色へつなぐ
    bool even = false;  // 位置を使わず、並びの順のまま等間隔にする
    bool operator==(const Gradient&) const = default;
};

// 乗算済みα・リニア
struct Rgba {
    float r = 0, g = 0, b = 0, a = 0;
};

// 表。1 段の値 (0〜1) を整数 (0〜kRampOne) にして、初めからの合計を入れる。差は 32 ビットであふれても正しい
inline constexpr int kRampCells = 4096;
inline constexpr std::uint32_t kRampOne = 1u << 19;  // 合計が 2^31 に収まる
struct Ramp {
    std::vector<std::array<std::uint32_t, 4>> sums;  // kRampCells + 1 個
    std::uint64_t id = 0;                            // 中身ごとに違う番号 (GPU へ送り直すかどうかを決める)
};

// 表の元になる色。位置 t (0〜1) での値 (乗算済みα・リニア)
Rgba color_at(const Gradient& gradient, double t);

// 全部の色が同じ (どこを引いても同じ色)
bool single_color(const Gradient& gradient);

Ramp make_ramp(const Gradient& gradient);

// 線の位置 at を中心に、幅 width (どちらも 0〜1) の間の平均。画素シェーダと同じ計算 (明るさは掛けない)
Rgba ramp_color(const Ramp& ramp, const expand::ColorLook& look, float at, float width);

// 色の位置が線の終わりから初めへ跳ぶ所 (閉じ目) と、表の終わりから初めへ跳ぶ所 (繰り返しや「位置」のずらし) の描き方。expand::kJump… (stroke_touch.hpp) の組み合わせ。
// look の offset には、コピーごとのずらしも足しておく
std::uint32_t color_jumps(const Ramp& ramp, const expand::ColorLook& look);

// 色相を degrees 度回した色 (乗算済みα・リニア)。画素シェーダと同じ計算
Rgba turned_hue(const Rgba& color, float degrees);

}  // namespace stroke
