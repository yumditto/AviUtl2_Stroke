#pragma once
// 描いた絵を、本体の 3D 空間に置く板 (docs/s6-3d.md)
//
// 絵は、本体の画面と画素が 1 対 1 になるように描く。それを小さな四角に切り、四角ごとに線と同じ奥行きに置いて本体に描かせると、
// 見た目は絵のままで、ほかのオブジェクトとの前後が合う。四角どうしは重ならないので、半透明の所が 2 回塗られることは無い。
// (yumditto/AviUtl2_Element3D core/src/scene3d/host_space.cpp (bf59fa9) の、形の外の絵を載せる板と同じ考え方。線は細いので、全部を板にした)
//
// 奥行きは、GPU で画素ごとに描いて読み戻す (stroke_mesh.hlsl の vscover)。手前の線と奥の線がくっついている所は、画素ごとに分ける。
// 2 つの線の境い目の画素には、両方の色が混ざっている。手前と奥の間にほかの物があると、混ざった奥の色が手前に出てしまうので、
// となりの画素の、混ざっていない色を使って、奥の線の板の上に、手前の線の板を「画素を覆う割合」の濃さで重ねる
#include <cstddef>
#include <cstdint>
#include <vector>

#include "stroke/space.hpp"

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

// 画素ごとの、一番手前の線の奥行き。値の決め方は stroke_expand.hlsl の cover_value()
struct DepthPicture {
    const float* data = nullptr;
    std::size_t pitch = 0;                // 次の行までの、値の数
    const std::uint8_t* share = nullptr;  // 線の縁からの距離 (cover_share())。無ければ、境い目の画素を 2 枚に分けない (半透明の線)
    std::size_t share_pitch = 0;
    ScreenArea area;                      // 画面のどこか
    double front = 1;                     // SpaceMesh::front_w
};

// 計算の途中で使う場所。何 MB にもなるので、使い回す
struct CoverRoom {
    // 画面の小さな四角。奥行きは、画面の上でまっすぐに変わる「1 / 奥行き」で持つ
    struct Cell {
        float nearness = 0;    // 四角の真ん中。0 = 何も無い
        float dx = 0, dy = 0;  // 1px あたりの変わり方
    };
    std::vector<Cell> cells;
    std::vector<std::uint8_t> kinds;               // 四角の種類
    std::vector<float> high, low;                  // 四角の中の、一番手前と一番奥
    std::vector<std::vector<HostVertex>> boards;  // 四角の行をいくつかに分けて作った板
};

// 線のある所の板 (3 頂点ずつ)。out の中身は捨てる。area = 絵の場所 (後ろのフィルタ効果で、奥行きの絵とずれることがある)。
// everywhere = 線の無い所にも、一番近い線と同じ奥行きの板を置く (後ろのフィルタ効果が、線の外へ絵を広げるとき)。
// workers = 使うスレッドの数。何本でも結果は同じ
void cover_picture(std::vector<HostVertex>& out, CoverRoom& room, const DepthPicture& depth, const View& view, const ScreenArea& area, bool everywhere,
                   std::size_t workers = 1);

}  // namespace stroke
