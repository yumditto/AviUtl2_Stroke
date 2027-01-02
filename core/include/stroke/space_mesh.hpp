#pragma once
// 立体の線の部品 (docs/s6-3d.md)。コピーごとに部品を作り (build_space_part)、前後の順に並べて 1 つにする (arrange)
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "stroke/space.hpp"
#include "stroke/stroke_expand.hpp"
#include "stroke/stroke_mesh.hpp"

namespace stroke {

// 線どうしが画面で重なる所の描き方
enum class Overlap : int {
    Line,    // 1 本だけ。自分と重なる所は、手前の 1 枚だけを出す (半透明でも濃くならない)
    Solid,   // 不透明なコピー。画素の中の点ごとに、手前のものだけが残る。突き抜けて交わる所も正しい
    Layers,  // 半透明のコピー。線を短いまとまりに切って、奥から順に重ねる
};

// 前後を並べ替えるときのまとまり
struct SpaceSection {
    double nearness = 0;               // 1 / 奥行き の平均。大きいほど手前
    std::uint32_t first = 0, count = 0;  // 部品
    bool under = false;                // 塗り。同じコピーの線の、一番奥のまとまりより先に描く
};

// コピー 1 つ分
struct SpacePart {
    std::vector<expand::Node> nodes;
    std::vector<expand::Place> places;
    std::vector<expand::Piece> pieces;  // 線の初めから順に。縁の帯は入っていない
    std::vector<SpaceSection> sections;
    bool on_screen = false;             // カメラに向ける線
};

// コピーに関係なく同じにする値
struct SpaceFrame {
    double base_w = kHostDistance;  // Place::w から引いておく奥行き。線の近くの奥行きにすると、誤差が小さい
    double zoom = kHostDistance;    // View::zoom (コピーの拡大率を入れない)
    double section = 1e30;          // 1 つのまとまりの長さ (画面の px。奥行きの分も入れる)
};
SpacePart build_space_part(const std::vector<SpaceLine>& lines, const StrokeStyle& style, double tolerance, const SpaceFrame& frame, std::span<const SpaceFill> fills = {}, const Marks* marks = nullptr);

struct SpaceMesh {
    std::vector<expand::Node> nodes;    // Node::copy = コピーの番号
    std::vector<expand::Place> places;  // 点ごと
    std::vector<expand::Piece> pieces;  // 描く順
    std::vector<std::uint32_t> ranks;   // 部品ごとの順位 (「やわらか」では空。奥から順に並んでいる)
    Overlap overlap = Overlap::Line;
    std::size_t solid = 0;              // 初めからこの数の部品は、濃さ 1 の中身。手前のもので上書きする (Overlap::Layers では 0)
    expand::DepthLook solid_depth{}, soft_depth{};  // 初めの solid 個と、残りの、深度の決め方
    float base_w = 0;
    float front_w = 1;                  // 一番手前の奥行き (base_w を引いていない)
    Bounds bounds;                      // 画面で、全部の部品が入る範囲 (px)

    void clear();
};

// workers = 使うスレッドの数
void arrange(SpaceMesh& all, std::span<SpacePart> parts, const StrokeStyle& style, Overlap overlap, const SpaceFrame& frame, std::size_t workers = 1);

// 部品の頂点 (頂点シェーダと同じ計算)。帯は無いものとする
expand::SpaceCorner space_corner(const SpaceMesh& mesh, const StrokeStyle& style, std::size_t piece, unsigned corner, float soft = 0);

}  // namespace stroke
