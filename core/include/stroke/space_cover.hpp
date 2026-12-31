#pragma once
// 描いた絵を、本体の 3D 空間に置く板 (docs/s6-3d.md)
//
// 絵は、本体の画面と画素が 1 対 1 になるように描く。それを小さな四角に切り、四角ごとに線と同じ奥行きに置いて本体に描かせると、
// 見た目は絵のままで、ほかのオブジェクトとの前後が合う。四角どうしは重ならないので、半透明の所が 2 回塗られることは無い。
// (yumditto/AviUtl2_Element3D core/src/scene3d/host_space.cpp (bf59fa9) の、形の外の絵を載せる板と同じ考え方。線は細いので、全部を板にした)
#include <cstddef>
#include <vector>

#include "stroke/space.hpp"
#include "stroke/space_mesh.hpp"

namespace stroke {

// 本体のポリゴンの頂点 (SDK の VERTEX_TEXTURE と同じ並び)
struct HostVertex {
    float x = 0, y = 0, z = 0;  // オブジェクトの座標
    float u = 0, v = 0;         // 絵の中の場所 (0〜1)
    float a = 1;
};

// 絵が、画面のどこにあるか (px)
struct ScreenArea {
    int left = 0, top = 0, width = 0, height = 0;
};

// 計算の途中で使う場所。何 MB にもなるので、使い回す
struct CoverRoom {
    // 画面の小さな四角。奥行きは、画面の上でまっすぐに変わる「1 / 奥行き」で持つ
    struct Cell {
        float nearness = 0;    // 四角の真ん中。0 = 何も無い
        float dx = 0, dy = 0;  // 1px あたりの変わり方
    };
    std::vector<std::vector<Cell>> cells;
};

// 線のある所の板 (3 頂点ずつ)。out の中身は捨てる。
// everywhere = 線の無い所にも、一番近い線と同じ奥行きの板を置く (後ろのフィルタ効果が、線の外へ絵を広げるとき)。
// workers = 使うスレッドの数の上限 (少なければ、分けない)。何本でも結果は同じ
void cover_picture(std::vector<HostVertex>& out, CoverRoom& room, const SpaceMesh& mesh, const StrokeStyle& style, const View& view, const ScreenArea& area,
                   bool everywhere, std::size_t workers = 1);

}  // namespace stroke
