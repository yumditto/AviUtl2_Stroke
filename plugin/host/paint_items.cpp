#include "paint_items.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "log.hpp"

namespace stroke::host {

namespace {

using Hide = FILTER_ITEM_HIDE_RULE;
constexpr wchar_t kPaint[] = L"塗り::塗る";
constexpr auto kEqual = Hide::OPERATOR::EQUAL;
// 始点と終点の両方が「なし」のときだけ隠す、という条件は書けないので、飾りの項目はいつも出しておく
Hide hides[] = {
    {L"塗り::色", kPaint, kEqual, 0},   {L"塗り::等間隔", kPaint, kEqual, 0},   {L"塗り::グラデーション", kPaint, kEqual, 0},
    {L"塗り::角度", kPaint, kEqual, 0}, {L"塗り::不透明度", kPaint, kEqual, 0}, {L"塗り::トリム", kPaint, kEqual, 0},
    {L"塗り::角度", L"塗り::グラデーション", kEqual, static_cast<int>(PaintShape::Round)},
};

double radians(double degrees) { return std::remainder(degrees, 360.0) * std::numbers::pi / 180.0; }

}  // namespace

void read_colors(const ColorList& list, Gradient& g) {
    g.count = std::clamp(list.num, 0, kMaxColors);
    for (int i = 0; i < g.count; ++i) {
        const ColorList::VALUE& v = list.value[i];
        g.stops[static_cast<std::size_t>(i)] = {v.get_position() / 100.0f, v.color.r, v.color.g, v.color.b, v.color.a};
    }
    g.count = std::max(g.count, 1);  // 色が無ければ白
}

MarkLook PaintItems::marks(const Values& v) const {
    MarkLook m;
    m.start = static_cast<MarkKind>(std::clamp(start_item.value, 0, kMarkKindCount - 1));
    m.end = static_cast<MarkKind>(std::clamp(end_item.value, 0, kMarkKindCount - 1));
    if (!m.any()) return m;
    m.size = std::max(v(size_item), 0.0) / 100.0;
    m.along = along_item.value;
    m.angle = radians(v(angle_item));
    return m;
}

Gradient PaintItems::gradient(ColorMix mix) const {
    Gradient g;
    read_colors(color_item, g);
    g.even = even_item.value;
    g.mix = mix;
    return g;
}

render::PaintLook PaintItems::look(const Values& v, const Bounds& area, const Ramp& ramp) const {
    render::PaintLook p;
    p.ramp = &ramp;
    p.opacity = static_cast<float>(std::clamp(v(opacity_item) / 100.0, 0.0, 1.0));
    const double x = (static_cast<double>(area.left) + area.right) * 0.5, y = (static_cast<double>(area.top) + area.bottom) * 0.5;
    const double w = std::max(static_cast<double>(area.right) - area.left, 1e-3), h = std::max(static_cast<double>(area.bottom) - area.top, 1e-3);
    if (shape_item.value == static_cast<int>(PaintShape::Round)) {
        p.axis[0] = static_cast<float>(x);
        p.axis[1] = static_cast<float>(y);
        p.axis[2] = static_cast<float>(2.0 / std::max(w, h));
        p.axis[3] = 1;
        return p;
    }
    // 向きを変えても、範囲の端から端までに、初めの色から終わりの色までが入る
    const double a = radians(v(turn_item)), dx = -std::sin(a), dy = std::cos(a), by = 1.0 / (std::abs(dx) * w + std::abs(dy) * h);
    p.axis[0] = static_cast<float>(dx * by);
    p.axis[1] = static_cast<float>(dy * by);
    p.axis[2] = static_cast<float>(0.5 - (dx * x + dy * y) * by);
    p.axis[3] = 0;
    return p;
}

std::wstring PaintItems::label() const {
    std::wstring s;
    if (start_item.value != 0 || end_item.value != 0) {
        s += format(L" 飾り=%ls/%ls(%.1f%% %ls %.1f°)", mark_list[std::clamp(start_item.value, 0, kMarkKindCount - 1)].name, mark_list[std::clamp(end_item.value, 0, kMarkKindCount - 1)].name,
                    size_item.value, along_item.value ? L"線に沿う" : L"向き固定", angle_item.value);
    }
    if (paint_item.value) {
        s += format(L" 塗り=%d色(%ls %.1f° 不透明度%.1f %ls)", color_item.num, paint_shape_list[std::clamp(shape_item.value, 0, 1)].name, turn_item.value, opacity_item.value,
                    fill_sync_list[static_cast<int>(sync())].name);
    }
    return s;
}

void PaintItems::add_to(std::vector<void*>& items) {
    items.insert(items.end(), {&group_mark, &start_item, &end_item, &size_item, &along_item, &angle_item, &svg_item,  //
                               &group_paint, &paint_item, &color_item, &even_item, &shape_item, &turn_item, &opacity_item, &sync_item});
}

void PaintItems::add_hides(std::vector<void*>& items) {
    for (Hide& h : hides) items.push_back(&h);
}

}  // namespace stroke::host
