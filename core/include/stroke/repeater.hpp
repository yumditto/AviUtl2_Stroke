#pragma once
// リピーター: 同じ線を、少しずつ変えながら何本も並べる (docs/s4-dash-repeater.md)
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "stroke/canvas.hpp"
#include "stroke/path.hpp"
#include "stroke/space.hpp"
#include "stroke/stroke_mesh.hpp"

namespace stroke {

inline constexpr int kMaxRepeat = 1000;

// どの値も「1 本ごとに変わる量」。倍率は、手前の 1 本に対する割合 (1 = 同じ)
struct Repeater {
    int count = 1;                 // 全部の本数 (元の線も数える)
    bool mirror = false;           // 元の線を真ん中にして、両側へ並べる
    double x = 0, y = 0;           // px
    double rotation = 0;           // 度。オブジェクトの原点のまわり
    double z = 0, rotation_x = 0, rotation_y = 0;  // 立体の動き (docs/s6-3d.md)
    double scale = 1;
    double growth = 1;             // 動かす幅 (X・Y・Z・回転・平行) を、1 本ごとに何倍にするか
    double parallel = 0;           // 線に垂直な方へずらす量 (px)
    double width = 1, opacity = 1;
    double hue = 0;                // 度
    double trim = 0;               // トリムのオフセット (1 = 線 1 本分)
    double deform = 1;             // 「変形」の強さ (倍率)
    double wave = 0;               // 「変形」の波を進める量 (1 = 波 1 つ分)
    double time = 0;               // 秒。正なら、前の時間の値で描く (遅れて付いてくる)
    double random = 0;             // 1 なら、順番に増える代わりに、同じ範囲の中でばらばらになる
    std::uint32_t seed = 0;
};

// コピー 1 つ分の置き方
struct CopyPlace {
    double x = 0, y = 0;
    double angle = 0;  // ラジアン
    double z = 0, angle_x = 0, angle_y = 0;  // 奥行きの動きと、X 軸・Y 軸の回転 (ラジアン)
    double scale = 1, width = 1, opacity = 1;
    double hue = 0;    // 度
    double parallel = 0, trim = 0, time = 0;
    double deform = 1, wave = 0;
};

// 立体の動き (拡大 → 回転 → 移動)
Move3 copy_move(const CopyPlace& place);

// 描く順番 (後のものほど上)。元の線が一番上になる
std::vector<CopyPlace> place_copies(const Repeater& repeater);

// 線を、線に垂直な方へずらす。太い所や角の内側にできる折り返しは取り除くので、線が分かれたり、無くなったりする。
// 立体の線は、オブジェクトの面の上で動かす (奥行きは変えない)。
// distance は、閉じた線では外側が正、開いた線では進む向きの左が正。同じまとまり (FlatContour::letter) の別の輪に囲まれた輪 (「o」の内側など) では、
// 塗りから離れる方 (穴の中) が正になり、文字全体が同じだけ太ったり細ったりする
class ParallelLines {
public:
    ParallelLines(const ParallelLines&) = delete;  // 線を指しているので、写さない
    ParallelLines& operator=(const ParallelLines&) = delete;
    ParallelLines(const std::vector<FlatContour>& lines, Join join, double miter_limit, double tolerance);
    // merge = ずらした輪どうしが重なる所を、1 つの線につなぐ (隣の文字や、画数の多い字の中)。
    // ほかのまとまりの塗りの中に初めから入っている輪 (アイコンの中の丸など) は、消えないように別に扱う
    std::vector<FlatContour> at(double distance, bool merge = false) const;
    // 太さ half * 2 の線を、輪郭の片側へ distance (half まで) だけ寄せる。線より狭いすき間では、線を細くしてすき間の真ん中を通すので、
    // distance が half のとき、輪郭との間がちょうど埋まる。輪の数は変わらない (hug_outline.cpp)
    std::vector<FlatContour> hug(double distance, double half) const;

private:
    struct Source {
        const FlatContour* line;
        bool simple;     // 自分と交わらない閉じた線
        double outward;  // 左が外側なら 1、右が外側なら -1
        bool solid = false;  // 1 つの面を囲むので、ほかの輪とまとめられる
        bool hole = false;  // 同じまとまりの塗りにあいた穴
        int layer = 0;   // ほかのまとまりのいくつに、初めから中に入っているか
    };
    std::vector<FlatPoint> pushed(const Source& source, double left, bool centers) const;
    void move(const Source& source, double distance, std::vector<FlatContour>& out) const;

    std::vector<FlatContour> pressed_;  // 立体の線を、平面に倒したもの
    std::vector<Source> sources_;
    Join join_;
    double miter_limit_, tolerance_;
};

// 点の並びを囲む形。コピーを回したり動かしたりした後の範囲を、点の数が多くても速く出す
class Hull {
public:
    explicit Hull(const std::vector<FlatContour>& lines);
    // 芯から reach 離れた所までの範囲を、置き方に合わせて動かしたもの。area に足す
    void add_to(Bounds& area, bool& any, double reach, const CopyPlace& place) const;

private:
    std::vector<Vec3> points_;
};

// コピーごとの部品を 1 つの並びにまとめ、点にコピーの番号 (meshes の何番目か) を付ける。
// all の中身は捨てるが、場所は使い回す (大きな場所を毎回取り直すと遅い)。workers = 使うスレッドの数。
// last_first なら、後のコピーの部品を先に並べる (StrokeStyle::front_first())
void merge_meshes(StrokeMesh& all, std::span<const StrokeMesh> meshes, std::size_t workers = 1, bool last_first = false);

}  // namespace stroke
