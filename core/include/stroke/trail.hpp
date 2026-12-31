#pragma once
// ほかのオブジェクトの動きを線にする (docs/s5-sources.md)
#include <span>
#include <vector>

#include "stroke/path.hpp"
#include "stroke/space.hpp"

namespace stroke {

// 同じ間隔の時間で読んだ場所
struct TrailSpot {
    double x = 0, y = 0, z = 0;
    bool cut = false;  // 手前の場所とはつながない (別のオブジェクトになった・間が空いた)
};

// グループ制御の、ある時間の値 (拡大 → 回転 → 移動)
struct GroupMove {
    double x = 0, y = 0;
    double angle = 0;  // Z 軸回転 (度。正で時計回り)
    double scale = 1;
    double z = 0, angle_x = 0, angle_y = 0;  // Z、X 軸回転・Y 軸回転 (度)

    Move3 move(TurnOrder order = TurnOrder::ZYX) const { return Move3::make({x, y, z}, angle_x, angle_y, angle, scale, order); }
};

// 本体の行列 (グループ制御を全部まとめたもの) と、値から作った動きを比べて、回転の順番を決める。
// outer_first = 効いているグループ制御。error = 100px 離れた点での、一番大きいずれ (px)。どの順番でも同じなら ZYX
struct TurnMatch {
    TurnOrder order = TurnOrder::ZYX;
    double error = 0;
    bool only = false;  // ほかの順番では合わない
};
TurnMatch match_turn_order(const float (&matrix)[4][4], std::span<const GroupMove> outer_first);

// 場所をなめらかにつなぐ。動きの向きが急に変わる所 (中間点の折れ・跳ね返り) は、角のまま残す
Path trail_path(const std::vector<TrailSpot>& spots);

}  // namespace stroke
