#pragma once
// 折れ線から「見えている所」を切り出し、太さと色の位置を付ける (docs/s2-width-color-trim.md)。破線の粒にも分ける
#include <vector>

#include "stroke/canvas.hpp"
#include "stroke/dash.hpp"
#include "stroke/path.hpp"
#include "stroke/width.hpp"

namespace stroke {

// トリム。どれも線の長さに対する割合 (1 = 全部)
struct Trim {
    double start = 0, end = 1;  // 逆でもよい (間が見える)
    double offset = 0;          // 終点の方へずらす量
    bool loop = true;           // 端からはみ出した分が、反対の端から出てくる
};

// 位置 0〜1 の決め方。番号はプロジェクトに保存されるので、変えない
enum class Along : int { Whole = 0, Visible = 1, Dash = 2 };  // パス全体・見えている範囲・破線ごと (破線でなければ、パス全体と同じ)

struct Layout {
    Trim trim;
    WidthCurve width;
    Along width_along = Along::Whole;
    Along color_along = Along::Whole;
    Dash dash;
};

// 見えている線の並び。FlatPoint::width に太さの倍率が掛かり、at_in・at_out に色の位置が入る。
// half_width = 太さの半分 (px)、tolerance = 太さの変わり方を折れ線にするときのずれの上限 (px)
std::vector<FlatContour> lay_out(const std::vector<FlatContour>& lines, const Layout& layout, double half_width, double tolerance);

// 線の芯から reach 離れた所までの範囲。トリムを動かしても変わらない。線が無ければ大きさ 0
Bounds line_bounds(const std::vector<FlatContour>& lines, double reach);

}  // namespace stroke
