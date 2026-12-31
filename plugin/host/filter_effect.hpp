#pragma once
// フィルタ効果「輪郭ストローク」: 付けたオブジェクトの、不透明な部分の輪郭に線を描く (docs/s5-sources.md)
#include "aviutl2_sdk.hpp"

namespace stroke::host {

FILTER_PLUGIN_TABLE* filter_effect_table();

}  // namespace stroke::host
