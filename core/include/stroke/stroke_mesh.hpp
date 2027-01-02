#pragma once
// 折れ線と太さ・端・角の設定から、GPU に渡す「部品」の並びを作る (docs/s1-renderer.md)
#include <vector>

#include "stroke/canvas.hpp"
#include "stroke/path.hpp"
#include "stroke/stroke_expand.hpp"

namespace stroke {

// 番号はプロジェクトに保存されるので、変えない
enum class Cap : int { Round = 0, Square = 1, Butt = 2 };
enum class Join : int { Miter = 0, Round = 1, Bevel = 2 };
enum class Pen : int { Round = 0, Flat = 1 };

struct StrokeStyle {
    float width = 20;  // 太さ (px)
    Pen pen = Pen::Round;
    Cap start = Cap::Round, end = Cap::Round;
    Join join = Join::Round;
    float miter_limit = 4;    // 角の先までの距離の上限 (太さの半分に対する倍率。1 以上)
    bool clip_miter = false;  // 限界を超えた角の先だけを切る (偽なら、斜めに落とした角にする)
    float spread = 1;         // この形を太くして描くコピーがあるとき、その倍率の一番大きい値 (1 以上)
    // 描き方「やわらか」(docs/s7-soft-deform.md)。部品は 1 区間に 1 つで、線の初めから順に並ぶ。端と角は、いつも丸い
    bool soft = false;
    float soft_blur = 1;  // ぼかし (0〜1)。ぼけているほど、見えない細かさを省ける
    // 色が線に沿って変わる (stroke_touch.hlsl)。画素から線をたどれるように、点と部品に番号と長さを入れる。
    // 「やわらか」では、線を終わりから初めへ逆に並べ、後の線が上に来るように、手前から順に描く (docs/s7-overlap.md)
    bool trace = false;
    bool front_first() const { return soft && trace; }
    float loose = 1;  // front_first() の線で、点を減らしてよい度合い (1〜kMostLoose)。コピーが多くて重いときに上げる (docs/s7-overlap.md)
    static constexpr float kMostLoose = 5;
    bool brush = false;  // 画像ブラシ (docs/s8-paint-marks-brush.md)。いつも立体の線として作る (build_space_part())
};

struct StrokeMesh {
    std::vector<expand::Node> nodes;
    // 描く順番に並んでいる (先に描いたものが手前)。線の終わりの方が先で、「後から描いた線が上」になる。
    // 前半が中身、後半が縁の帯。「やわらか」では、後のものが手前 (StrokeStyle::front_first() なら、先のものが手前)
    std::vector<expand::Piece> pieces;
    Bounds bounds;  // 全部の部品が入る範囲。部品が無ければ大きさ 0
};

// tolerance = 円弧を折れ線にするときのずれの上限 (px)
StrokeMesh build_mesh(const std::vector<FlatContour>& lines, const StrokeStyle& style, double tolerance);
struct Extras;  // 塗りと端の飾り (paint.hpp)
StrokeMesh build_mesh(const std::vector<FlatContour>& lines, const StrokeStyle& style, double tolerance, const Extras& extras);

// 頂点シェーダに渡す設定。soft = 縁の帯の幅の半分 (px)
expand::Look look_of(const StrokeStyle& style, float soft);

// 部品の頂点 (頂点シェーダと同じ計算)。帯は無いものとする
expand::Corner mesh_corner(const StrokeMesh& mesh, const StrokeStyle& style, std::size_t piece, unsigned corner);

}  // namespace stroke
