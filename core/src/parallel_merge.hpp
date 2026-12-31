#pragma once
// 平行にずらした輪どうしの重なりを、1 つの線につなぐ (docs/s5-sources.md)。parallel.cpp だけが使う
#include <functional>
#include <vector>

#include "stroke/path.hpp"

namespace stroke {

struct MovedLine {
    FlatContour line;    // まとめる線は、折り返しの輪が残ったままでよい
    int layer = -1;      // まとめる組。-1 は、そのまま返す線
    bool turned = false;  // 進む向きの左が塗りの側 (塗りが右に来るようにするには、逆向きにする)
    bool hole = false;    // 塗りにあいた穴
    std::function<bool(const Vec3&)> misplaced;  // ずらす前の線に近すぎる場所か (小さい輪を大きくずらすと、裏返って残る)
};

// 同じ組の輪が囲む所を合わせて、外側と穴の線だけにする。書き始めは、残った点のうち、一番手前の番号の輪の、一番初めの点。
// つながったまとまり (letter) は 1 つになる
// shrinks = 内側へずらした
std::vector<FlatContour> merge_moved(std::vector<MovedLine> lines, bool shrinks);

// 1 つの面を囲む輪か。縁のわずかな交わり (画像の輪郭にできることがある) は許し、8 の字や星形の一筆書きは断る
bool encloses(const FlatContour& line);

}  // namespace stroke
