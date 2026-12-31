#pragma once
// ほかのオブジェクトの動きを線にする (docs/s5-sources.md)
#include <vector>

#include "stroke/path.hpp"

namespace stroke {

// 同じ間隔の時間で読んだ場所
struct TrailSpot {
    double x = 0, y = 0;
    bool cut = false;  // 手前の場所とはつながない (別のオブジェクトになった・間が空いた)
};

// グループ制御の、ある時間の値。平面の上だけ (拡大 → 回転 → 移動)。立体の回転と Z は S6
struct GroupMove {
    double x = 0, y = 0;
    double angle = 0;  // Z 軸回転 (度。正で時計回り)
    double scale = 1;

    Vec3 apply(const Vec3& p) const;
    Vec3 undo(const Vec3& p) const;  // apply() の逆。scale が 0 のときは、戻せないので拡大率を無視する
};

// 場所をなめらかにつなぐ。動きの向きが急に変わる所 (中間点の折れ・跳ね返り) は、角のまま残す
Path trail_path(const std::vector<TrailSpot>& spots);

}  // namespace stroke
