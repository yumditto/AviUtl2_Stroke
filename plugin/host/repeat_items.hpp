#pragma once
// 「破線」と「リピーター」の項目 (docs/s4-dash-repeater.md)
#include <string>
#include <vector>

#include "stroke/dash.hpp"
#include "stroke/repeater.hpp"
#include "stroke/stroke_mesh.hpp"
#include "values.hpp"

namespace stroke::host {

// 破線の決まり。粒の端の形を style に入れる
Dash dash_params(const Values& v, StrokeStyle& style);
Repeater repeater_params();

std::wstring repeat_label();  // ログ用

void add_repeat_items(std::vector<void*>& items);
void add_repeat_hides(std::vector<void*>& items);

}  // namespace stroke::host
