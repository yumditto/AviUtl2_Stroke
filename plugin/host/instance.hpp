#pragma once
// 効果 1 つごとに持つもの (FLAG_USERDATA)
#include <string>
#include <vector>

#include "stroke/gradient.hpp"
#include "stroke/path.hpp"
#include "stroke/path_data.hpp"
#include "stroke/shapes.hpp"

namespace stroke::host {

// 折れ線を作り直すかどうかを決める値。同じなら同じ折れ線になる
struct LineKey {
    bool is_shape = false;
    ShapeParams shape;     // 図形のとき
    float tolerance = 0;
    float radius = 0;
    bool operator==(const LineKey&) const = default;
};

struct LineCache {
    bool valid = false;
    LineKey key;
    PathData data;  // パスのとき
    std::vector<FlatContour> lines;
};

// 色の表。色の並びが同じなら作り直さない
struct RampCache {
    bool valid = false;
    Gradient key;
    Ramp ramp;
};

struct Instance {
    bool log = false;         // 最後に描いたときの「ログ出力」
    std::wstring last_line;   // 同じ行を何度も出さないため
    std::wstring last_warning;
    std::wstring last_drag;
    std::wstring last_color;
    LineCache cache;
    RampCache ramp;
};

}  // namespace stroke::host
