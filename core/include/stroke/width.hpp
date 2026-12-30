#pragma once
// 線の上の位置で変わる太さ (docs/s2-width-color-trim.md)。位置 t は 0 = 始点、1 = 終点。値は基準の太さに対する倍率
#include <span>
#include <vector>

namespace stroke {

// 番号はプロジェクトに保存されるので、変えない。4 は「グラフ」(S9) のために空けておく
enum class WidthMode : int { Constant = 0, Ends = 1, Three = 2, Profile = 3 };
enum class WidthProfile : int { Tear = 0, Leaf = 1, Brush = 2, Tapered = 3, Swell = 4, Pulse = 5 };
inline constexpr int kWidthModeCount = 4;
inline constexpr int kWidthProfileCount = 6;

struct WidthCurve {
    WidthMode mode = WidthMode::Constant;
    double start = 1, middle = 1, end = 1;  // 始終・始中終
    double middle_at = 0.5;                 // 中間の位置 (0〜1)
    WidthProfile profile = WidthProfile::Tear;
};

struct CurveKnot {
    double t = 0, v = 0;
};
// 点を通る、なめらかな曲線 (行き過ぎない 3 次補間。Fritsch–Carlson の方法)。点は t の小さい順で、同じ t の点は無いこと
double smooth_curve(std::span<const CurveKnot> knots, double t);

// 位置 t での倍率 (0 以上)
double width_at(const WidthCurve& curve, double t);

// 倍率の一番大きい値 (ちょうどか、少し大きい値)
double widest(const WidthCurve& curve);

// 折れ線で近づけるときの、t の並び (0 と 1 を含む)。half_width を掛けた値のずれが tolerance に収まる
std::vector<double> width_knots(const WidthCurve& curve, double half_width, double tolerance);

}  // namespace stroke
