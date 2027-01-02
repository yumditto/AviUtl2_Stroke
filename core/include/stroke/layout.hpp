#pragma once
// 折れ線から「見えている所」を切り出し、太さと色の位置を付ける (docs/s2-width-color-trim.md)。破線の粒にも分ける
#include <cstdint>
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
    bool operator==(const Trim&) const = default;
};

// 何本もの線を描く順番 (docs/s5-sources.md)。番号はプロジェクトに保存されるので、変えない
enum class OrderMode : int { Together = 0, InTurn = 1, Random = 2 };
enum class OrderUnit : int { Letter = 0, Line = 1 };  // 文字 (形) ごと・線ごと
struct Order {
    OrderMode mode = OrderMode::Together;
    OrderUnit unit = OrderUnit::Letter;
    double shift = 1;  // 次を始めるまでの間。1 = 前を描き終わってから、0 = 全部同時に始める
    std::uint32_t seed = 0;
    bool operator==(const Order&) const = default;
};
// 線ごとのトリム。トリムの 0〜1 を、全部の線を順番に描く時間とみなして、線ごとに割り振る。
// かける時間は、線の長さに比例する (ペンの速さが同じ)。まとまりの中の線は、一緒に進む
std::vector<Trim> order_trims(const std::vector<FlatContour>& lines, const Trim& trim, const Order& order);

// 位置 0〜1 の決め方。番号はプロジェクトに保存されるので、変えない
enum class Along : int { Whole = 0, Visible = 1, Dash = 2 };  // パス全体・見えている範囲・破線ごと (破線でなければ、パス全体と同じ)

// 端の飾り (paint.hpp) を置くために、線の端に空ける長さ (px)。extent = 飾りが線の上で占める長さ、cut = 線を短くする長さ (extent より短い)
struct MarkFit {
    bool on = false;
    double extent = 0, cut = 0;
};

struct Layout {
    Trim trim;
    Order order;
    WidthCurve width;
    Along width_along = Along::Whole;
    Along color_along = Along::Whole;
    Dash dash;
    MarkFit start_mark{}, end_mark{};  // 見えている所の始まりと終わりに付ける飾り
};

// 線の、見えている所 (線の初めからの長さ、px)。「ループ」では 2 つに分かれることがある
struct Stretch {
    double from = 0, to = 0;
};
std::vector<std::vector<Stretch>> visible_stretches(const std::vector<FlatContour>& lines, const Layout& layout);

// 見えている線の並び。FlatPoint::width に太さの倍率が掛かり、at_in・at_out に色の位置が入る。
// half_width = 太さの半分 (px)、tolerance = 太さの変わり方を折れ線にするときのずれの上限 (px)
std::vector<FlatContour> lay_out(const std::vector<FlatContour>& lines, const Layout& layout, double half_width, double tolerance);

// 線の芯から reach 離れた所までの範囲。トリムを動かしても変わらない。線が無ければ大きさ 0
Bounds line_bounds(const std::vector<FlatContour>& lines, double reach);

}  // namespace stroke
