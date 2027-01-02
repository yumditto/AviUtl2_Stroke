#pragma once
// 線の変形: 波・ノイズ・ねじれ・曲げ (docs/s7-soft-deform.md)
#include <cstdint>
#include <vector>

#include "stroke/path.hpp"

namespace stroke {

// かける順は、波 → ノイズ → ねじれ → 曲げ。ねじれと曲げは、線の全体が入る箱の真ん中を通る軸のまわりで、軸の向きの箱の長さに合わせる
struct Deform {
    bool vertical = false;     // 軸。false = 横、true = 縦
    double bend = 0;           // 端から端までで曲がる角度 (度)。360 で 1 周の円。横の軸では、正で両端が下がる
    double bend_to = 0;        // 曲げる向き (度)。0 = 面の中、90 = 両端が奥へ
    double twist = 0;          // 端から端までの、軸のまわりのねじれ (度)。真ん中は動かない
    double wave = 0;           // 波の、真ん中から山までの高さ (px)。線に垂直な向きに動かす
    double period = 0;         // 波 1 つの長さ (px)。閉じた線では、つなぎ目が合うように、線の長さの整数分の 1 にする
    double shift = 0;          // 波を線の先の方へ動かす量 (1 = 波 1 つ分)
    double noise = 0;          // ノイズの大きさ (px)。面の中で動かす。近くの点は同じように動くので、線どうしのつながりは切れない
    double size = 0;           // ノイズの模様の大きさ (px)
    double moment = 0;         // ノイズの模様の、時間の方向の場所
    std::uint32_t seed = 0;

    // 使わない値を 0 にそろえる (同じ形になるものを、同じ値にする)
    void tidy();
    bool any() const { return bend != 0 || twist != 0 || wave != 0 || noise != 0; }
    bool leaves_plane() const;  // 平らな線が、面の外へ出る
    // 強さを amount 倍にして、波を by だけ進めたもの
    Deform scaled(double amount, double by) const;
    bool operator==(const Deform&) const = default;
};

// 折れ線を変形する。tolerance = ずれの上限 (px)、radius = 太さの半分 (flatten() と同じ)。線の長さ (FlatPoint::s) は、変形した後の長さになる
std::vector<FlatContour> deform_lines(const std::vector<FlatContour>& lines, const Deform& deform, double tolerance, double radius);

}  // namespace stroke
