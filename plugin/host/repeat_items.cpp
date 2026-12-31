#include "repeat_items.hpp"

#include <algorithm>
#include <cmath>

#include "log.hpp"

namespace stroke::host {

namespace {

constexpr wchar_t kDash[] = L"破線";
constexpr wchar_t kUnit[] = L"破線::単位";
constexpr int kNone = static_cast<int>(DashMode::None);

// 使わない項目を隠す。1 つの項目に条件がいくつかあれば、どれかに合うと隠れる
using Hide = FILTER_ITEM_HIDE_RULE;
constexpr auto kEqual = Hide::OPERATOR::EQUAL;
constexpr auto kOther = Hide::OPERATOR::NOT_EQUAL;
Hide hides[] = {
    {L"破線::単位", kDash, kEqual, kNone},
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

}  // namespace

DashMode RepeatItems::dash_mode() const { return static_cast<DashMode>(std::clamp(dash_item.value, 0, 2)); }

Dash RepeatItems::dash_params(const Values& v, StrokeStyle& style) const {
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

Repeater RepeatItems::repeater() const {
    Repeater r;
    r.count = static_cast<int>(std::lround(std::clamp(count_item.value, 1.0, static_cast<double>(kMaxRepeat))));
    r.mirror = mirror_item.value;
    r.x = x_item.value;
    r.y = y_item.value;
    r.rotation = rotation_item.value;
    r.z = z_item.value;
    r.rotation_x = rotation_x_item.value;
    r.rotation_y = rotation_y_item.value;
    r.scale = scale_item.value / 100.0;
    r.growth = growth_item.value / 100.0;
    r.parallel = parallel_item.value;
    r.time = time_item.value;
    r.trim = trim_item.value / 100.0;
    r.deform = deform_item.value / 100.0;
    r.wave = wave_item.value / 100.0;
    r.width = width_item.value / 100.0;
    r.hue = hue_item.value;
    r.opacity = opacity_item.value / 100.0;
    r.random = random_item.value / 100.0;
    r.seed = static_cast<std::uint32_t>(std::lround(std::clamp(seed_item.value, 0.0, 1e9)));
    return r;
}

std::wstring RepeatItems::label() const {
    std::wstring s = format(L" 破線=%ls", dash_list[static_cast<int>(dash_mode())].name);
    if (dash_mode() != DashMode::None) {
        s += unit_item.value == static_cast<int>(DashUnit::Count) ? format(L"(%.0f個 %.1f%%", dash_count_item.value, dash_share_item.value)
                                                                  : format(L"(%.1f/%.1fpx", dash_length_item.value, dash_gap_item.value);
        s += format(L" %+.1f%% 端%d)", dash_offset_item.value, dash_cap_item.value);
    }
    const Repeater r = repeater();
    if (r.count > 1) {
        s += format(L" 数=%d%ls X=%.1f Y=%.1f 回転=%.1f 拡大=%.1f 倍率=%.1f 平行=%.1f 時間=%.3f トリム=%.2f 太さ=%.1f 色相=%.1f 不透明度=%.1f 乱=%.0f/%u", r.count,
                    r.mirror ? L"(対称)" : L"", r.x, r.y, r.rotation, r.scale * 100, r.growth * 100, r.parallel, r.time, r.trim * 100, r.width * 100, r.hue,
                    r.opacity * 100, r.random * 100, r.seed);
        if (r.deform != 1.0 || r.wave != 0.0) s += format(L" 変形=%.1f 波の移動=%.1f", r.deform * 100, r.wave * 100);
        if (r.z != 0.0 || r.rotation_x != 0.0 || r.rotation_y != 0.0) s += format(L" Z=%.1f X軸回転=%.1f Y軸回転=%.1f", r.z, r.rotation_x, r.rotation_y);
    }
    return s;
}

void RepeatItems::add_to(std::vector<void*>& items, bool space) {
    items.insert(items.end(), {&group_dash, &dash_item, &unit_item, &dash_length_item, &dash_gap_item, &dash_count_item, &dash_share_item, &dash_offset_item,
                               &dash_cap_item,  //
                               &group_repeat, &count_item, &mirror_item, &x_item, &y_item});
    if (space) items.push_back(&z_item);
    items.push_back(&rotation_item);
    if (space) items.insert(items.end(), {&rotation_x_item, &rotation_y_item});
    items.insert(items.end(), {&scale_item, &growth_item, &parallel_item, &time_item, &trim_item, &width_item, &hue_item, &opacity_item, &deform_item, &wave_item, &random_item, &seed_item});
}

void RepeatItems::add_hides(std::vector<void*>& items) {
    for (Hide& h : hides) items.push_back(&h);
}

}  // namespace stroke::host
