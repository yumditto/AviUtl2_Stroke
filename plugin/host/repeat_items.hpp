#pragma once
// 「破線」と「リピーター」の項目 (docs/s4-dash-repeater.md)
#include <string>
#include <vector>

#include "stroke/dash.hpp"
#include "stroke/repeater.hpp"
#include "stroke/stroke_mesh.hpp"
#include "values.hpp"

namespace stroke::host {

enum class DashCap : int { Same = 0, Round = 1, Square = 2, Butt = 3 };

inline FILTER_ITEM_SELECT::ITEM dash_list[] = {
    {L"なし", static_cast<int>(DashMode::None)}, {L"破線", static_cast<int>(DashMode::Dash)}, {L"点線", static_cast<int>(DashMode::Dot)}, {nullptr, 0}};
inline FILTER_ITEM_SELECT::ITEM unit_list[] = {{L"px", static_cast<int>(DashUnit::Px)}, {L"個数", static_cast<int>(DashUnit::Count)}, {nullptr, 0}};
inline FILTER_ITEM_SELECT::ITEM dash_cap_list[] = {{L"線と同じ", static_cast<int>(DashCap::Same)},
                                            {L"丸", static_cast<int>(DashCap::Round)},
                                            {L"四角", static_cast<int>(DashCap::Square)},
                                            {L"切り落とし", static_cast<int>(DashCap::Butt)},
                                            {nullptr, 0}};

// 項目 1 組。効果の種類ごとに 1 組ずつ持つ (look_items.hpp)。名前と選択肢の番号はプロジェクトに保存されるキーになる (docs/PROJECT.md 6.1)
struct RepeatItems {
    FILTER_ITEM_GROUP group_dash{L"破線", false};
    FILTER_ITEM_SELECT dash_item{L"破線", static_cast<int>(DashMode::None), dash_list};
    FILTER_ITEM_SELECT unit_item{L"破線::単位", static_cast<int>(DashUnit::Px), unit_list};
    FILTER_ITEM_TRACK dash_length_item{L"破線::長さ", 40.0, 0.0, 4000.0, 0.1, nullptr, 0.1};
    FILTER_ITEM_TRACK dash_gap_item{L"破線::間隔", 20.0, 0.0, 4000.0, 0.1, nullptr, 0.1};
    FILTER_ITEM_TRACK dash_count_item{L"破線::個数", 10.0, 1.0, 2000.0, 1.0, nullptr, 0.1};
    FILTER_ITEM_TRACK dash_share_item{L"破線::割合", 60.0, 0.0, 100.0, 0.1};
    FILTER_ITEM_TRACK dash_offset_item{L"破線::オフセット", 0.0, -100000.0, 100000.0, 0.01, nullptr, 0.005};
    FILTER_ITEM_SELECT dash_cap_item{L"破線::端", static_cast<int>(DashCap::Same), dash_cap_list};
    // どれも「1 本ごとに変わる量」
    FILTER_ITEM_GROUP group_repeat{L"リピーター", false};
    FILTER_ITEM_TRACK count_item{L"リピーター::数", 1.0, 1.0, kMaxRepeat, 1.0, nullptr, 0.1};
    FILTER_ITEM_CHECK mirror_item{L"リピーター::対称", false};
    FILTER_ITEM_TRACK x_item{L"リピーター::X", 0.0, -4000.0, 4000.0, 0.01, nullptr, 0.05};
    FILTER_ITEM_TRACK y_item{L"リピーター::Y", 0.0, -4000.0, 4000.0, 0.01, nullptr, 0.05};
    FILTER_ITEM_TRACK z_item{L"リピーター::Z", 0.0, -4000.0, 4000.0, 0.01, nullptr, 0.05};
    FILTER_ITEM_TRACK rotation_item{L"リピーター::回転", 0.0, -3600.0, 3600.0, 0.01, nullptr, 0.05};
    FILTER_ITEM_TRACK rotation_x_item{L"リピーター::X軸回転", 0.0, -3600.0, 3600.0, 0.01, nullptr, 0.05};
    FILTER_ITEM_TRACK rotation_y_item{L"リピーター::Y軸回転", 0.0, -3600.0, 3600.0, 0.01, nullptr, 0.05};
    FILTER_ITEM_TRACK scale_item{L"リピーター::拡大率", 100.0, 0.0, 200.0, 0.01};
    FILTER_ITEM_TRACK growth_item{L"リピーター::倍率", 100.0, 0.0, 200.0, 0.01};
    FILTER_ITEM_TRACK parallel_item{L"リピーター::平行", 30.0, -1000.0, 1000.0, 0.01, nullptr, 0.1};
    FILTER_ITEM_TRACK time_item{L"リピーター::時間", 0.0, -10.0, 10.0, 0.001, nullptr, 0.2};
    FILTER_ITEM_TRACK trim_item{L"リピーター::トリム", 0.0, -100.0, 100.0, 0.01};
    FILTER_ITEM_TRACK width_item{L"リピーター::太さ", 100.0, 0.0, 200.0, 0.01};
    FILTER_ITEM_TRACK hue_item{L"リピーター::色相", 0.0, -360.0, 360.0, 0.01};
    FILTER_ITEM_TRACK opacity_item{L"リピーター::不透明度", 100.0, 0.0, 100.0, 0.01};
    // 「変形」を使っているときだけ効く (docs/s7-soft-deform.md)
    FILTER_ITEM_TRACK deform_item{L"リピーター::変形", 100.0, 0.0, 200.0, 0.01};
    FILTER_ITEM_TRACK wave_item{L"リピーター::波の移動", 0.0, -1000.0, 1000.0, 0.01, nullptr, 0.05};
    FILTER_ITEM_TRACK random_item{L"リピーター::ランダム", 0.0, 0.0, 100.0, 0.1};
    FILTER_ITEM_TRACK seed_item{L"リピーター::シード", 0.0, 0.0, 9999.0, 1.0};

    // 破線の決まり。粒の端の形を style に入れる
    Dash dash_params(const Values& v, StrokeStyle& style) const;
    Repeater repeater(const Values& v) const;
    std::wstring label() const;  // ログ用

    // space = 立体の項目 (Z、X軸回転、Y軸回転) も出す
    void add_to(std::vector<void*>& items, bool space);
    void add_hides(std::vector<void*>& items);

private:
    DashMode dash_mode() const;
};

}  // namespace stroke::host
