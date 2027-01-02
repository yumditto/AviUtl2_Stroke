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

// 端の飾り (paint.hpp) の、線の端への置き方 (px)
struct MarkFit {
    bool on = false;
    double extent = 0;  // 見えている線がこれより短いとき、飾りを小さくする
    double cut = 0;     // 線を短くする長さ (extent より短い)
    double under = 0;   // 線を、飾りの下へ伸ばす長さ。線の先に付く矢印で、つなぎ目を隠す
    double aim = 0;     // 飾りの向きを決める、線の端からの長さ。0 なら extent
    bool along = true;  // 飾りが、線の向きに合わせて回る
    double angle = 0;   // 飾りの回転 (ラジアン)
};

// 画像ブラシの貼り方 (docs/s8-paint-marks-brush.md)。番号はプロジェクトに保存されるので、変えない
enum class BrushFit : int {
    Repeat = 0,   // くり返す: 線に沿って曲げ、続けて貼る
    Stretch = 1,  // 伸ばす: 1 枚を、線の初めから終わりまで伸ばす
    Place = 2,    // 並べる: 曲げずに、間を空けて置く
};
inline constexpr int kBrushFitCount = 3;

// 線の代わりに貼る画像の置き方。画像の幅 (線に垂直な向き) は、線の太さになる
struct BrushLook {
    bool on = false;
    BrushFit fit = BrushFit::Repeat;
    Along along = Along::Whole;  // どこから数えるか
    double width = 20;   // 線の太さ (px)
    double length = 20;  // 画像 1 枚の、線に沿った長さ (px)
    double pitch = 20;   // 「並べる」の、隣の画像までの長さ (px)
    double shift = 0;    // 終点の方へずらす量 (画像 1 枚が 1)
    bool follow = true;  // 「並べる」で、線に沿って向きを変える
    double angle = 0;    // 「並べる」の回転 (ラジアン)
    double most = 20000;  // 1 本の線に「並べる」数の上限。超えるときは、間隔を広げる
};

struct Layout {
    Trim trim;
    Order order;
    WidthCurve width;
    Along width_along = Along::Whole;
    Along color_along = Along::Whole;
    Dash dash;
    MarkFit start_mark{}, end_mark{};  // 見えている所の始まりと終わりに付ける飾り
    BrushLook brush{};  // あれば、FlatPoint::reel_in・reel_out も入る。「並べる」では、画像 1 枚が 1 本の線になる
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
