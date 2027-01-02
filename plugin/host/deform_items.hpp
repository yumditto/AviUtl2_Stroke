#pragma once
// 「変形」の項目 (docs/s7-soft-deform.md)
#include "aviutl2_sdk.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "log.hpp"
#include "stroke/deform.hpp"
#include "values.hpp"

namespace stroke::host {

// 番号はプロジェクトに保存されるので、変えない
enum class DeformAxis : int { Horizontal = 0, Vertical = 1 };
inline FILTER_ITEM_SELECT::ITEM deform_axis_list[] = {
    {L"横", static_cast<int>(DeformAxis::Horizontal)}, {L"縦", static_cast<int>(DeformAxis::Vertical)}, {nullptr, 0}};

struct DeformItems {
    FILTER_ITEM_GROUP group{L"変形", false};
    FILTER_ITEM_SELECT axis_item{L"変形::軸", static_cast<int>(DeformAxis::Horizontal), deform_axis_list};
    FILTER_ITEM_TRACK bend_item{L"変形::曲げ", 0.0, -3600.0, 3600.0, 0.1, nullptr, 0.1};
    FILTER_ITEM_TRACK bend_to_item{L"変形::曲げの向き", 0.0, -3600.0, 3600.0, 0.1, nullptr, 0.1};
    FILTER_ITEM_TRACK twist_item{L"変形::ねじれ", 0.0, -3600.0, 3600.0, 0.1, nullptr, 0.1};
    FILTER_ITEM_TRACK wave_item{L"変形::波の高さ", 0.0, -2000.0, 2000.0, 0.1, nullptr, 0.1};
    FILTER_ITEM_TRACK period_item{L"変形::波の周期", 200.0, 4.0, 4000.0, 0.1, nullptr, 0.2};
    FILTER_ITEM_TRACK shift_item{L"変形::波の移動", 0.0, -10000.0, 10000.0, 0.01, nullptr, 0.02};
    FILTER_ITEM_TRACK noise_item{L"変形::ノイズ", 0.0, 0.0, 2000.0, 0.1, nullptr, 0.1};
    FILTER_ITEM_TRACK detail_item{L"変形::細かさ", 100.0, 1.0, 1000.0, 0.1, nullptr, 0.2};
    FILTER_ITEM_TRACK speed_item{L"変形::変化速度", 0.0, 0.0, 1000.0, 0.1, nullptr, 0.2};
    FILTER_ITEM_TRACK seed_item{L"変形::シード", 0.0, 0.0, 9999.0, 1.0};

    Deform read(const Values& v, bool space) const {
        Deform d;
        d.vertical = axis_item.value == static_cast<int>(DeformAxis::Vertical);
        d.bend = v(bend_item);
        if (space) {
            d.bend_to = v(bend_to_item);
            d.twist = v(twist_item);
        }
        d.wave = v(wave_item);
        d.period = v(period_item);
        d.shift = v(shift_item) / 100.0;
        d.noise = v(noise_item);
        d.size = 10000.0 / std::max(v(detail_item), 0.01);
        d.moment = v.seconds() * v(speed_item) / 100.0;
        d.seed = static_cast<std::uint32_t>(std::lround(std::clamp(v(seed_item), 0.0, 1e9)));
        d.tidy();
        return d;
    }

    // ログ用。変形していなければ空
    std::wstring label(const Deform& d) const {
        if (!d.any()) return {};
        return format(L" 変形=(軸=%ls 曲げ=%.1f/%.1f ねじれ=%.1f 波=%.1f/%.1fpx %+.1f%% ノイズ=%.1f/%.1fpx 時=%.3f シード=%u)", deform_axis_list[d.vertical ? 1 : 0].name, d.bend,
                      d.bend_to, d.twist, d.wave, d.period, d.shift * 100, d.noise, d.size, d.moment, d.seed);
    }

    // space = 立体になる項目 (曲げの向き、ねじれ) も出す
    void add_to(std::vector<void*>& items, bool space) {
        items.insert(items.end(), {&group, &axis_item, &bend_item});
        if (space) items.insert(items.end(), {&bend_to_item, &twist_item});
        items.insert(items.end(), {&wave_item, &period_item, &shift_item, &noise_item, &detail_item, &speed_item, &seed_item});
    }
};

}  // namespace stroke::host
