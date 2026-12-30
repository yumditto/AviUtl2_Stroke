#pragma once
// 効果 1 つごとに持つもの (FLAG_USERDATA)
#include <algorithm>
#include <atomic>
#include <cstring>
#include <string>
#include <vector>

#include "stroke/gradient.hpp"
#include "stroke/path.hpp"

namespace stroke::host {

// 折れ線を作り直すかどうかを決める値。これと形が同じなら、同じ折れ線になる
struct LineKey {
    double tolerance = 0;
    double radius = 0;
    Ribbon ribbon;
    bool operator==(const LineKey&) const = default;
};

struct LineCache {
    bool valid = false;
    LineKey key;
    Path path;
    std::vector<FlatContour> lines;
};

inline bool same_path(const Path& a, const Path& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const Contour& x, const Contour& y) {
        return x.closed == y.closed && x.points.size() == y.points.size() &&
               std::memcmp(x.points.data(), y.points.data(), x.points.size() * sizeof(PathPoint)) == 0;
    });
}

// 色の表。色の並びが同じなら作り直さない
struct RampCache {
    bool valid = false;
    Gradient key;
    Ramp ramp;
};

struct Instance {
    bool log = false;         // 最後に描いたときの「ログ出力」
    std::atomic<bool> straight = false;  // 最後のドラッグで Shift を押していたか。押している間は、吸着先を出さない
    std::wstring last_line;   // 同じ行を何度も出さないため
    std::wstring last_warning;
    std::wstring last_drag;
    std::wstring last_color;
    LineCache cache;
    RampCache ramp;
};

}  // namespace stroke::host
