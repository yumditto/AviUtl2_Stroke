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

// 場所をなめらかにつなぐ。動きの向きが急に変わる所 (中間点の折れ・跳ね返り) は、角のまま残す
Path trail_path(const std::vector<TrailSpot>& spots);

}  // namespace stroke
