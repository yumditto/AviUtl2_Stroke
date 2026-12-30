#include "repeat_items.hpp"

#include <algorithm>
#include <cmath>

#include "log.hpp"

namespace stroke::host {

namespace {

// --- 項目。名前と選択肢の番号はプロジェクトに保存されるキーになる (docs/PROJECT.md 6.1) ---
constexpr wchar_t kDash[] = L"破線";
constexpr wchar_t kUnit[] = L"破線::単位";
enum class DashCap : int { Same = 0, Round = 1, Square = 2, Butt = 3 };

auto group_dash = FILTER_ITEM_GROUP(L"破線", false);
FILTER_ITEM_SELECT::ITEM dash_list[] = {
    {L"なし", static_cast<int>(DashMode::None)}, {L"破線", static_cast<int>(DashMode::Dash)}, {L"点線", static_cast<int>(DashMode::Dot)}, {nullptr, 0}};
auto dash_item = FILTER_ITEM_SELECT(kDash, static_cast<int>(DashMode::None), dash_list);
FILTER_ITEM_SELECT::ITEM unit_list[] = {{L"px", static_cast<int>(DashUnit::Px)}, {L"個数", static_cast<int>(DashUnit::Count)}, {nullptr, 0}};
auto unit_item = FILTER_ITEM_SELECT(kUnit, static_cast<int>(DashUnit::Px), unit_list);
auto dash_length_item = FILTER_ITEM_TRACK(L"破線::長さ", 40.0, 0.0, 4000.0, 0.1, nullptr, 0.1);
auto dash_gap_item = FILTER_ITEM_TRACK(L"破線::間隔", 20.0, 0.0, 4000.0, 0.1, nullptr, 0.1);
auto dash_count_item = FILTER_ITEM_TRACK(L"破線::個数", 10.0, 1.0, 2000.0, 1.0, nullptr, 0.1);
auto dash_share_item = FILTER_ITEM_TRACK(L"破線::割合", 60.0, 0.0, 100.0, 0.1);
auto dash_offset_item = FILTER_ITEM_TRACK(L"破線::オフセット", 0.0, -100000.0, 100000.0, 0.01, nullptr, 0.005);
FILTER_ITEM_SELECT::ITEM dash_cap_list[] = {{L"線と同じ", static_cast<int>(DashCap::Same)},
                                            {L"丸", static_cast<int>(DashCap::Round)},
                                            {L"四角", static_cast<int>(DashCap::Square)},
                                            {L"切り落とし", static_cast<int>(DashCap::Butt)},
                                            {nullptr, 0}};
auto dash_cap_item = FILTER_ITEM_SELECT(L"破線::端", static_cast<int>(DashCap::Same), dash_cap_list);

// どれも「1 本ごとに変わる量」
auto group_repeat = FILTER_ITEM_GROUP(L"リピーター", false);
auto count_item = FILTER_ITEM_TRACK(L"リピーター::数", 1.0, 1.0, kMaxRepeat, 1.0, nullptr, 0.1);
auto mirror_item = FILTER_ITEM_CHECK(L"リピーター::対称", false);
auto x_item = FILTER_ITEM_TRACK(L"リピーター::X", 0.0, -4000.0, 4000.0, 0.01, nullptr, 0.05);
auto y_item = FILTER_ITEM_TRACK(L"リピーター::Y", 0.0, -4000.0, 4000.0, 0.01, nullptr, 0.05);
auto rotation_item = FILTER_ITEM_TRACK(L"リピーター::回転", 0.0, -3600.0, 3600.0, 0.01, nullptr, 0.05);
auto scale_item = FILTER_ITEM_TRACK(L"リピーター::拡大率", 100.0, 0.0, 200.0, 0.01);
auto growth_item = FILTER_ITEM_TRACK(L"リピーター::倍率", 100.0, 0.0, 200.0, 0.01);
auto parallel_item = FILTER_ITEM_TRACK(L"リピーター::平行", 30.0, -1000.0, 1000.0, 0.01, nullptr, 0.1);
auto time_item = FILTER_ITEM_TRACK(L"リピーター::時間", 0.0, -10.0, 10.0, 0.001, nullptr, 0.2);
auto trim_item = FILTER_ITEM_TRACK(L"リピーター::トリム", 0.0, -100.0, 100.0, 0.01);
auto width_item = FILTER_ITEM_TRACK(L"リピーター::太さ", 100.0, 0.0, 200.0, 0.01);
auto hue_item = FILTER_ITEM_TRACK(L"リピーター::色相", 0.0, -360.0, 360.0, 0.01);
auto opacity_item = FILTER_ITEM_TRACK(L"リピーター::不透明度", 100.0, 0.0, 100.0, 0.01);
auto random_item = FILTER_ITEM_TRACK(L"リピーター::ランダム", 0.0, 0.0, 100.0, 0.1);
auto seed_item = FILTER_ITEM_TRACK(L"リピーター::シード", 0.0, 0.0, 9999.0, 1.0);

using Hide = FILTER_ITEM_HIDE_RULE;
constexpr auto kEqual = Hide::OPERATOR::EQUAL;
constexpr auto kOther = Hide::OPERATOR::NOT_EQUAL;
constexpr int kNone = static_cast<int>(DashMode::None);
Hide hides[] = {
    {kUnit, kDash, kEqual, kNone},
    {L"破線::長さ", kDash, kOther, static_cast<int>(DashMode::Dash)},
    {L"破線::長さ", kUnit, kEqual, static_cast<int>(DashUnit::Count)},
    {L"破線::間隔", kDash, kEqual, kNone},
    {L"破線::間隔", kUnit, kEqual, static_cast<int>(DashUnit::Count)},
    {L"破線::個数", kDash, kEqual, kNone},
    {L"破線::個数", kUnit, kEqual, static_cast<int>(DashUnit::Px)},
    {L"破線::割合", kDash, kOther, static_cast<int>(DashMode::Dash)},
    {L"破線::割合", kUnit, kEqual, static_cast<int>(DashUnit::Px)},
    {L"破線::オフセット", kDash, kEqual, kNone},
    {L"破線::端", kDash, kEqual, kNone},
};

DashMode dash_mode() { return static_cast<DashMode>(std::clamp(dash_item.value, 0, 2)); }

}  // namespace

Dash dash_params(const Values& v, StrokeStyle& style) {
    Dash d;
    d.mode = dash_mode();
    if (d.mode == DashMode::None) return d;
    d.unit = static_cast<DashUnit>(std::clamp(unit_item.value, 0, 1));
    d.length = v(dash_length_item);
    d.gap = v(dash_gap_item);
    d.count = static_cast<int>(std::lround(std::clamp(v(dash_count_item), 1.0, 1e6)));
    d.share = v(dash_share_item) / 100.0;
    d.offset = v(dash_offset_item) / 100.0;
    switch (static_cast<DashCap>(dash_cap_item.value)) {
        case DashCap::Round: style.start = style.end = Cap::Round; break;
        case DashCap::Square: style.start = style.end = Cap::Square; break;
        case DashCap::Butt: style.start = style.end = Cap::Butt; break;
        default: break;
    }
    if (d.mode == DashMode::Dot) {  // 切り落としの点は長さが無くて見えないので、四角にする
        if (style.start == Cap::Butt) style.start = Cap::Square;
        if (style.end == Cap::Butt) style.end = Cap::Square;
    }
    d.start_cap = style.start != Cap::Butt;
    d.end_cap = style.end != Cap::Butt;
    return d;
}

Repeater repeater_params() {
    Repeater r;
    r.count = static_cast<int>(std::lround(std::clamp(count_item.value, 1.0, static_cast<double>(kMaxRepeat))));
    r.mirror = mirror_item.value;
    r.x = x_item.value;
    r.y = y_item.value;
    r.rotation = rotation_item.value;
    r.scale = scale_item.value / 100.0;
    r.growth = growth_item.value / 100.0;
    r.parallel = parallel_item.value;
    r.time = time_item.value;
    r.trim = trim_item.value / 100.0;
    r.width = width_item.value / 100.0;
    r.hue = hue_item.value;
    r.opacity = opacity_item.value / 100.0;
    r.random = random_item.value / 100.0;
    r.seed = static_cast<std::uint32_t>(std::lround(std::clamp(seed_item.value, 0.0, 1e9)));
    return r;
}

std::wstring repeat_label() {
    std::wstring s = format(L" 破線=%ls", dash_list[static_cast<int>(dash_mode())].name);
    if (dash_mode() != DashMode::None) {
        s += unit_item.value == static_cast<int>(DashUnit::Count) ? format(L"(%.0f個 %.1f%%", dash_count_item.value, dash_share_item.value)
                                                                  : format(L"(%.1f/%.1fpx", dash_length_item.value, dash_gap_item.value);
        s += format(L" %+.1f%% 端%d)", dash_offset_item.value, dash_cap_item.value);
    }
    const Repeater r = repeater_params();
    if (r.count > 1) {
        s += format(L" 数=%d%ls X=%.1f Y=%.1f 回転=%.1f 拡大=%.1f 倍率=%.1f 平行=%.1f 時間=%.3f トリム=%.2f 太さ=%.1f 色相=%.1f 不透明度=%.1f 乱=%.0f/%u", r.count,
                    r.mirror ? L"(対称)" : L"", r.x, r.y, r.rotation, r.scale * 100, r.growth * 100, r.parallel, r.time, r.trim * 100, r.width * 100, r.hue,
                    r.opacity * 100, r.random * 100, r.seed);
    }
    return s;
}

void add_repeat_items(std::vector<void*>& items) {
    items.insert(items.end(), {&group_dash, &dash_item, &unit_item, &dash_length_item, &dash_gap_item, &dash_count_item, &dash_share_item, &dash_offset_item,
                               &dash_cap_item,  //
                               &group_repeat, &count_item, &mirror_item, &x_item, &y_item, &rotation_item, &scale_item, &growth_item, &parallel_item, &time_item,
                               &trim_item, &width_item, &hue_item, &opacity_item, &random_item, &seed_item});
}

void add_repeat_hides(std::vector<void*>& items) {
    for (Hide& h : hides) items.push_back(&h);
}

}  // namespace stroke::host
