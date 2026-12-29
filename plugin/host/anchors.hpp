#pragma once
// プレビューの上のアンカー。SDK のアンカーの関数は変わりやすい (11/28 と 12/12 に引数が変わった) ので、呼ぶのはこのファイルだけにする
#include "aviutl2_sdk.hpp"

#include "stroke/path_data.hpp"

namespace stroke::host {

// 点をつかめるようにして、つないだ線を出す。path は今の描画に使った形。動かした結果は item の保存データに書く
void show_path_anchors(ANCHOR_HANDLE* anchor, const PathData& path, FILTER_ITEM_DATA<PathData>& item);

}  // namespace stroke::host
