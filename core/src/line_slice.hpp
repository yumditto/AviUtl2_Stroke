#pragma once
// layout.cpp と dash.cpp で共用する、折れ線を切る・つなぐ部品
#include <vector>

#include "stroke/layout.hpp"

namespace stroke::slicing {

inline constexpr double kSnap = 1e-4;  // 切る所が折れ線の点にこれより近ければ、その点で切る (px)

// 線の一部。[from, to] は線の上の場所 (px)、[seen_from, seen_to] は見えている範囲の中での位置 (0〜1)
struct Part {
    double from = 0, to = 0;
    double seen_from = 0, seen_to = 1;
    double open = 0, shut = 0;  // 端の飾りのために、初めと終わりで線を描かない長さ (px)。位置の数え方は変えない
    double seen(double s) const { return seen_from + (seen_to - seen_from) * (s - from) / (to - from); }
    double place(double t) const { return from + (t - seen_from) / (seen_to - seen_from) * (to - from); }  // seen() の逆
};

// [from, to] の間の点。marks (小さい順、px) の場所にも点を足す
std::vector<FlatPoint> slice(const std::vector<FlatPoint>& pts, double from, double to, const std::vector<double>& marks);

// a の終わりと b の始まりが同じ場所のとき、1 本につなぐ
void join_onto(std::vector<FlatPoint>& a, const std::vector<FlatPoint>& b);

// 画像ブラシで、画像が何枚目か。at = 数え始めからの長さ、total = 数える長さの全部 (px)、ring = 全部がつながった輪
double reel_at(const BrushLook& brush, double at, double total, bool ring);
// できた線を out に足す。画像を「並べる」ときは、画像 1 枚ずつに分ける
void add_line(std::vector<FlatContour>& out, FlatContour line, const BrushLook& brush);

// 長さを、初めの点から数え直す
FlatContour finish(std::vector<FlatPoint> pts, bool closed);

// line を粒に分けて out に足す。parts = 見えている所 (場所は、閉じた線では length を超えてもよい)。
// ring = 全部が見えている閉じた線で、切れ目が無い。joined = 閉じた線で、閉じ目の太さが合う
void add_dashes(std::vector<FlatContour>& out, const FlatContour& line, const Layout& layout, const DashSlots& slots, const std::vector<Part>& parts, bool ring,
                bool joined, const std::vector<double>& knots, double half_width);

}  // namespace stroke::slicing
