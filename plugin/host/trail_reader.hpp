#pragma once
// 「軌跡」: ほかのオブジェクトの、前後の時間の座標を集める (docs/s5-sources.md)
#include "aviutl2_sdk.hpp"

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "group_reader.hpp"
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

// 読んだフレームは覚えておくので、少しだけ違う時間を続けて読んでも、本体に聞き直さない
class TrailReader {
public:
    TrailReader(const FILTER_PROC_VIDEO& video, const TrailRequest& request);
    // 今から after フレーム後 (小数も、負もよい) の線。フレームの間の場所は、前後のフレームから決める
    TrailResult read(double after = 0.0);

private:
    struct Seen {
        OBJECT_HANDLE object = nullptr;  // 無ければ、場所を読めなかった
        Vec3 at;
    };
    const Seen& seen(int frame);
    Seen between(double frame);

    const FILTER_PROC_VIDEO& video_;
    TrailRequest request_;
    int begin_ = 0, now_ = 0, end_ = 0;
    double rate_ = 60;
    std::optional<GroupReader> groups_;
    std::map<int, Seen> seen_;
    OBJECT_HANDLE object_ = nullptr;  // 最後に聞いたオブジェクトと、その範囲
    OBJECT_LAYER_FRAME span_{-1, 0, -1};
};

}  // namespace stroke::host
