#pragma once
// メディアオブジェクト「ストローク」
#include "aviutl2_sdk.hpp"

namespace stroke::host {

FILTER_PLUGIN_TABLE* media_object_table();
// ファイルの出力中かどうかを知るために使う
void media_object_set_edit(EDIT_HANDLE* edit);
void media_object_shutdown();

}  // namespace stroke::host
