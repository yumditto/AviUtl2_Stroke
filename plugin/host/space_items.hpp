#pragma once
// 「3D」の項目 (docs/s6-3d.md)。メディアオブジェクトだけが持つ
#include "aviutl2_sdk.hpp"

#include <vector>

#include "stroke/space.hpp"

namespace stroke::host {

// 3D配置。番号はプロジェクトに保存されるので、変えない
enum class Placement : int {
    Auto = 0,  // 線が立体のときだけ、本体の 3D 空間に置く
    On = 1,    // いつも置く
    Off = 2,   // 正面から見た絵を、平らな画像として渡す
};

inline FILTER_ITEM_SELECT::ITEM placement_list[] = {
    {L"自動", static_cast<int>(Placement::Auto)}, {L"オン", static_cast<int>(Placement::On)}, {L"オフ", static_cast<int>(Placement::Off)}, {nullptr, 0}};
inline FILTER_ITEM_SELECT::ITEM facing_list[] = {{L"面に固定", static_cast<int>(Facing::Plane)},
                                                 {L"カメラに向ける", static_cast<int>(Facing::Camera)},
                                                 {L"線に沿ってねじる", static_cast<int>(Facing::Ribbon)},
                                                 {nullptr, 0}};

struct SpaceItems {
    FILTER_ITEM_GROUP group{L"3D", false};
    FILTER_ITEM_SELECT placement_item{L"3D::3D配置", static_cast<int>(Placement::Auto), placement_list};
    FILTER_ITEM_SELECT facing_item{L"3D::帯の向き", static_cast<int>(Facing::Plane), facing_list};
    // 強さ。線の真ん中の奥行きから、手前・奥へ向かって薄くなる。100 で、線の一番遠い所まで離れると見えなくなる
    FILTER_ITEM_TRACK fade_near_item{L"3D::手前のフェード", 0.0, 0.0, 500.0, 0.1, nullptr, 0.5};
    FILTER_ITEM_TRACK fade_far_item{L"3D::奥のフェード", 0.0, 0.0, 500.0, 0.1, nullptr, 0.5};

    void add_to(std::vector<void*>& items) { items.insert(items.end(), {&group, &placement_item, &facing_item, &fade_near_item, &fade_far_item}); }
};

}  // namespace stroke::host
