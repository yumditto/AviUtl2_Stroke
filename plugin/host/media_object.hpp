#pragma once
// メディアオブジェクト「ストローク」
#include "aviutl2_sdk.hpp"

namespace stroke::host {

FILTER_PLUGIN_TABLE* media_object_table();
void media_object_shutdown();

}  // namespace stroke::host
