#pragma once
// 効果 1 つごとに持つもの (FLAG_USERDATA)
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

#include "source_cache.hpp"
#include "stroke/deform.hpp"
#include "stroke/gradient.hpp"
#include "stroke/image_outline.hpp"
#include "stroke/layout.hpp"
#include "stroke/paint.hpp"
#include "stroke/path.hpp"
#include "stroke/stroke_mesh.hpp"

namespace stroke::host {

// 折れ線を作り直すかどうかを決める値。これと形が同じなら、同じ折れ線になる
struct LineKey {
    double tolerance = 0;
    double radius = 0;
    Ribbon ribbon;
    Deform deform;
    bool operator==(const LineKey&) const = default;
};

// 線全体をずらす量と、角の作り方
struct MoveKey {
    double shift = 0;
    Join join = Join::Round;
    float miter_limit = 0;
    double tolerance = 0;
    double half = 0;  // すき間に合わせて細くするときの、線の太さの半分 (0 = 細くしない)
    double radius = 0;  // LineKey と同じ。コピーごとに「変形」が違うときだけ使う
    Deform deform;
    bool operator==(const MoveKey&) const = default;
};

// リピーターの「平行」や「変形」で、lines と違う形になったもの。コピー 1 本ごと
struct ShiftedLines {
    bool valid = false;
    MoveKey key;
    std::vector<FlatContour> lines;
};

// 塗りの形。線と見えている所が同じなら作り直さない
struct FillCache {
    bool valid = false;
    std::uint64_t lines = 0;  // LineCache::version
    FillSync sync = FillSync::WithLine;
    Trim trim;
    Order order;
    std::vector<FillShape> shapes;
};

struct LineCache {
    std::uint64_t version = 0;  // lines か moved を作り直すたびに増える
    bool valid = false;
    LineKey key;
    Path path;
    std::vector<FlatContour> lines;
    bool moved_valid = false;  // lines をずらしたもの
    MoveKey move;
    std::vector<FlatContour> moved;
    std::vector<ShiftedLines> shifted;
    FillCache fills;
};

inline bool same_path(const Path& a, const Path& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const Contour& x, const Contour& y) {
        return x.closed == y.closed && x.letter == y.letter && x.even_odd == y.even_odd && x.points.size() == y.points.size() &&
               std::memcmp(x.points.data(), y.points.data(), x.points.size() * sizeof(PathPoint)) == 0;
    });
}

// 色の表。色の並びが同じなら作り直さない
struct RampCache {
    bool valid = false;
    Gradient key;
    Ramp ramp;
};

// 画像の輪郭。画像と設定が同じなら、同じ輪郭になる
struct OutlineCache {
    bool valid = false;
    std::uint64_t hash = 0;  // 不透明度の並び
    int width = 0, height = 0;
    OutlineLook look;
    ImageOutline outline;
};

struct Instance {
    bool log = false;         // 最後に描いたときの「ログ出力」
    std::atomic<bool> straight = false;  // 最後のドラッグで Shift を押していたか。押している間は、吸着先を出さない
    std::wstring last_line;   // 同じ行を何度も出さないため
    std::wstring last_warning;
    std::wstring last_drag;
    std::wstring last_color;
    std::wstring last_space;
    LineCache cache;
    std::deque<RampCache> ramps;  // 線の色。モーションブラーで色も変わるときは、重ねる時間ごと
    RampCache paint_ramp;
    SvgFile mark;           // 端の飾りの SVG
    SourceCache sources;    // メディアオブジェクト
    OutlineCache outline;   // フィルタ効果
};

inline void* create_instance(std::int64_t) {
    try {
        return new Instance();
    } catch (...) {
        return nullptr;
    }
}
inline void destroy_instance(std::int64_t, void* userdata) { delete static_cast<Instance*>(userdata); }

}  // namespace stroke::host
