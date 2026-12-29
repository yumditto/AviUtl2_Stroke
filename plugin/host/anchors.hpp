#pragma once
// プレビューの上のアンカー。SDK のアンカーの関数は変わりやすい (11/28 と 12/12 に引数が変わった) ので、呼ぶのはこのファイルだけにする
#include "aviutl2_sdk.hpp"

#include "stroke/path_data.hpp"

namespace stroke::host {

// 画像の中心の、オブジェクトの原点から見た場所。本体はアンカーにも画像と同じずらし方をするので、その分を引いて渡す
struct ImageCenter {
    float x = 0, y = 0;
};

// 点をつかめるようにして、つないだ線を出す。path は今の描画に使った形。動かした結果は item の保存データに書く
void show_path_anchors(ANCHOR_HANDLE* anchor, const PathData& path, ImageCenter center, FILTER_ITEM_DATA<PathData>& item);

}  // namespace stroke::host
