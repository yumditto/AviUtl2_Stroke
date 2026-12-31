#pragma once
// 「軌跡」: ほかのオブジェクトの、前後の時間の座標を集める (docs/s5-sources.md)
#include "aviutl2_sdk.hpp"

#include <string>
#include <vector>

#include "stroke/trail.hpp"

namespace stroke::host {

// 番号はプロジェクトに保存されるので、変えない
enum class TrailRange : int { UpToNow = 0, Whole = 1 };

struct TrailRequest {
    int layer = 1;                          // 画面のレイヤーの番号 (1 から)
    TrailRange range = TrailRange::UpToNow;
    double length = 1;                      // 「今まで」の長さ (秒)。0 = このオブジェクトの始まりから
};

struct TrailResult {
    std::vector<TrailSpot> spots;
    std::wstring warning;
    std::wstring label;  // ログ用
    double ms = 0;       // 読むのにかかった時間
};
TrailResult read_trail(const FILTER_PROC_VIDEO& video, const TrailRequest& request);

}  // namespace stroke::host
