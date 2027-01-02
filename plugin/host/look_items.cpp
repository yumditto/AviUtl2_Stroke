#include "look_items.hpp"

#include <algorithm>
#include <cmath>

#include "log.hpp"

namespace stroke::host {

namespace {

EDIT_HANDLE* g_edit = nullptr;

// 使わない項目を隠す。1 つの項目に条件がいくつかあれば、どれかに合うと隠れる
using Hide = FILTER_ITEM_HIDE_RULE;
constexpr auto kEqual = Hide::OPERATOR::EQUAL;
constexpr auto kOther = Hide::OPERATOR::NOT_EQUAL;
Hide hides[] = {
    {L"始点のねじれ", L"ペン", kOther, static_cast<int>(Pen::Flat)},
    {L"終点のねじれ", L"ペン", kOther, static_cast<int>(Pen::Flat)},
    {L"角の限界", L"角", kOther, static_cast<int>(Join::Miter)},
    {L"太さ::始点", L"太さ::モード", kEqual, static_cast<int>(WidthMode::Constant)},
    {L"太さ::始点", L"太さ::モード", kEqual, static_cast<int>(WidthMode::Profile)},
    {L"太さ::中間", L"太さ::モード", kOther, static_cast<int>(WidthMode::Three)},
    {L"太さ::中間の位置", L"太さ::モード", kOther, static_cast<int>(WidthMode::Three)},
    {L"太さ::終点", L"太さ::モード", kEqual, static_cast<int>(WidthMode::Constant)},
    {L"太さ::終点", L"太さ::モード", kEqual, static_cast<int>(WidthMode::Profile)},
    {L"太さ::プロファイル", L"太さ::モード", kOther, static_cast<int>(WidthMode::Profile)},
    {L"太さ::範囲", L"太さ::モード", kEqual, static_cast<int>(WidthMode::Constant)},
    {L"トリム::単位", L"トリム::順番", kEqual, static_cast<int>(OrderMode::Together)},
    {L"トリム::ずらし", L"トリム::順番", kEqual, static_cast<int>(OrderMode::Together)},
    {L"トリム::シード", L"トリム::順番", kOther, static_cast<int>(OrderMode::Random)},
};
// 「やわらか」では、端と角はいつも丸い
constexpr wchar_t kDraw[] = L"描き方";
constexpr int kSoft = static_cast<int>(DrawStyle::Soft);
Hide soft_hides[] = {
    {L"始点の端", kDraw, kEqual, kSoft},           {L"終点の端", kDraw, kEqual, kSoft},           {L"角", kDraw, kEqual, kSoft},
    {L"角の限界", kDraw, kEqual, kSoft},           {L"破線::端", kDraw, kEqual, kSoft},           {L"やわらか", kDraw, kOther, kSoft},
    {L"やわらか::ぼかし", kDraw, kOther, kSoft},   {L"やわらか::内部", kDraw, kOther, kSoft},     {L"やわらか::薄い所の色相", kDraw, kOther, kSoft},
    {L"やわらか::薄い所の彩度", kDraw, kOther, kSoft}, {L"やわらか::濃い所の明るさ", kDraw, kOther, kSoft},
};
Hide blur_hides[] = {{L"シャッター", L"モーションブラー", kEqual, 0}, {L"回数", L"モーションブラー", kEqual, 0}};
Hide space_hide{L"3D::帯の向き", L"ペン", kEqual, static_cast<int>(PenChoice::Ball)};

StrokeStyle stroke_style(const LookItems& i, const Values& v) {
    StrokeStyle s;
    s.width = static_cast<float>(v(i.width_item));
    s.pen = i.pen_item.value == static_cast<int>(PenChoice::Flat) ? Pen::Flat : Pen::Round;  // 球は、カメラに向けた丸
    s.start = static_cast<Cap>(std::clamp(i.start_cap_item.value, 0, 2));
    s.end = static_cast<Cap>(std::clamp(i.end_cap_item.value, 0, 2));
    s.join = static_cast<Join>(std::clamp(i.join_item.value, 0, 2));
    s.miter_limit = static_cast<float>(v.shared(i.miter_limit_item));  // 頂点シェーダに 1 つだけ渡すので、「時間」でずらさない
    return s;
}

Layout layout_params(const LookItems& i, const Values& v) {
    Layout l;
    l.trim = {v(i.trim_start_item) / 100.0, v(i.trim_end_item) / 100.0, v(i.trim_offset_item) / 100.0, i.trim_loop_item.value};
    l.width.mode = static_cast<WidthMode>(std::clamp(i.width_mode_item.value, 0, kWidthModeCount - 1));
    l.width.start = v(i.width_start_item) / 100.0;
    l.width.middle = v(i.width_middle_item) / 100.0;
    l.width.end = v(i.width_end_item) / 100.0;
    l.width.middle_at = v(i.width_middle_at_item) / 100.0;
    l.width.profile = static_cast<WidthProfile>(std::clamp(i.width_profile_item.value, 0, kWidthProfileCount - 1));
    l.width_along = static_cast<Along>(std::clamp(i.width_along_item.value, 0, 2));
    const auto basis = static_cast<Basis>(i.color_basis_item.value);
    l.order.mode = static_cast<OrderMode>(std::clamp(i.order_item.value, 0, 2));
    l.order.unit = static_cast<OrderUnit>(std::clamp(i.order_unit_item.value, 0, 1));
    l.order.shift = v(i.order_shift_item) / 100.0;
    l.order.seed = static_cast<std::uint32_t>(std::lround(std::clamp(v(i.order_seed_item), 0.0, 1e9)));
    l.color_along = basis == Basis::Visible ? Along::Visible : basis == Basis::Dash ? Along::Dash : Along::Whole;
    return l;
}

}  // namespace

void look_items_set_edit(EDIT_HANDLE* edit) { g_edit = edit; }

LookItems::LookItems(bool with_space) : with_space_(with_space) {
    if (!with_space) return;
    pen_item.list = space_pen_list;
    color_basis_item.list = space_basis_list;
}

Look LookItems::read(const Values& v) const {
    Look l;
    l.style = stroke_style(*this, v);
    l.layout = layout_params(*this, v);
    l.layout.dash = repeat.dash_params(v, l.style);
    if (brush.on()) {
        l.style.brush = true;
        l.style.start = l.style.end = Cap::Butt;
        l.layout.dash.start_cap = l.layout.dash.end_cap = false;
        l.layout.brush = brush.look(v, std::max(static_cast<double>(l.style.width), 0.0));
    } else if (soft()) {
        l.style.soft = true;
        l.style.soft_blur = static_cast<float>(std::clamp(v(soft_blur_item) / 100.0, 0.0, 1.0));
        l.style.start = l.style.end = Cap::Round;
        l.style.join = Join::Round;
        l.style.miter_limit = 1.0f;
        l.layout.dash.start_cap = l.layout.dash.end_cap = true;
    }
    if (l.style.pen == Pen::Flat) l.ribbon = {true, v(twist_start_item), v(twist_end_item)};
    if (with_space_) {
        l.facing = pen_item.value == static_cast<int>(PenChoice::Ball) ? Facing::Camera : static_cast<Facing>(std::clamp(space.facing_item.value, 0, 2));
        l.fade_near = std::max(v(space.fade_near_item), 0.0);
        l.fade_far = std::max(v(space.fade_far_item), 0.0);
        l.ribbon.solid = l.facing == Facing::Ribbon;
    }
    l.style.trace = !l.style.brush && color_basis_item.value <= static_cast<int>(Basis::Visible) && !single_color(gradient(v));  // 「破線 1 つずつ」は、粒の端から端まで色を変える
    l.deform = deform.read(v, with_space_);
    l.half = std::max(static_cast<double>(l.style.width), 0.0) * 0.5;
    l.wide = widest(l.layout.width);
    l.mark = paint.marks(v);
    l.painted = paint.painted(v);
    l.sync = paint.sync();
    return l;
}

Gradient LookItems::gradient(const Values& v) const {
    Gradient g;
    read_colors(color_item, g);
    g.even = color_even_item.value;
    g.mix = color_mix();
    g.blend = static_cast<float>(v(color_blend_item)) / 100.0f;
    g.hue = static_cast<float>(std::remainder(v(color_hue_item), 360.0));
    g.loop = color_loop_item.value;
    return g;
}

float LookItems::color_offset(const Values& v) const {
    return static_cast<float>(std::remainder(v(color_offset_item) / 100.0, 1.0) * (color_mirror_item.value ? 2.0 : 1.0));
}

expand::ColorLook LookItems::color_look(const Values& v, const Bounds& area) const {
    expand::ColorLook c{expand::kColorAlong, 0, 0, 1, 0, 0, static_cast<expand::uint>(kRampCells), 1};
    const bool x = color_basis_item.value == static_cast<int>(Basis::ScreenX), y = color_basis_item.value == static_cast<int>(Basis::ScreenY);
    if (x || y) {
        c.basis = x ? expand::kColorX : expand::kColorY;
        c.from = x ? area.left : area.top;
        c.scale = 1.0f / std::max(x ? area.right - area.left : area.bottom - area.top, 1e-3f);
    }
    // 平らな線では、どこも同じ奥行きなので、始めの色になる。立体の線では、色の位置は点に入っている (drawing.cpp の compose_space())
    if (color_basis_item.value == static_cast<int>(Basis::Depth)) {
        c.basis = expand::kColorX;
        c.scale = 0.0f;
    }
    // ミラーは、1 回の中で行って戻る。オフセットは、1 回分 (ミラーなら行って戻るまで) が 100%
    const double turns = color_mirror_item.value ? 2.0 : 1.0;
    c.mirror = color_mirror_item.value ? 1 : 0;
    c.repeat = static_cast<float>(v(color_repeat_item) * turns);
    c.offset = color_offset(v);
    c.glow = static_cast<float>(1.0 + std::max(v(color_glow_item), 0.0));
    return c;
}

bool LookItems::best_quality() const {
    const auto q = static_cast<Quality>(quality_item.value);
    if (q != Quality::Auto) return q == Quality::Best;
    return g_edit && g_edit->get_edit_state && g_edit->get_edit_state() == EDIT_HANDLE::EDIT_STATE_SAVE;
}

std::vector<double> LookItems::blur_times(bool best) const {
    const double open = std::clamp(shutter_item.value, 0.0, 720.0) / 360.0;  // シャッターが開いている長さ (フレーム)
    if (!blur_item.value || !(open > 0.0)) return {0.0};
    const int most = static_cast<int>(std::lround(std::clamp(blur_count_item.value, 2.0, 128.0))), count = best ? most : std::min(most, kPreviewBlur);
    std::vector<double> times;
    for (int i = 0; i < count; ++i) times.push_back(open * ((i + 0.5) / count - 0.5));  // 今のフレームが真ん中
    return times;
}

std::wstring LookItems::label(const Look& look) const {
    const StrokeStyle& style = look.style;
    std::wstring s = format(L"太さ=%.1f(%ls) ペン=%ls(ねじれ %.1f→%.1f) 端=%ls/%ls 角=%ls(%.2f) トリム=%.2f-%.2f%+.2f", style.width,
                            width_mode_list[static_cast<int>(look.layout.width.mode)].name, space_pen_list[std::clamp(pen_item.value, 0, 2)].name, look.ribbon.start,
                            look.ribbon.end, cap_list[static_cast<int>(style.start)].name, cap_list[static_cast<int>(style.end)].name,
                            join_list[static_cast<int>(style.join)].name, style.miter_limit, trim_start_item.value, trim_end_item.value, trim_offset_item.value);
    if (style.soft) {
        s += format(L" 描き方=やわらか(ぼかし=%.1f 内部=%.1f 薄い所=%.1f/%.1f 濃い所=%.1f)", soft_blur_item.value, soft_inner_item.value, soft_hue_item.value,
                    soft_saturation_item.value, soft_light_item.value);
    }
    s += brush.label() + paint.label() + deform.label(look.deform);
    const Order& order = look.layout.order;
    if (order.mode != OrderMode::Together) {
        s += format(L"(%ls %ls %.0f%% %u)", order_list[static_cast<int>(order.mode)].name, order_unit_list[static_cast<int>(order.unit)].name, order.shift * 100, order.seed);
    }
    if (with_space_ && (look.facing != Facing::Plane || look.fade_near > 0.0 || look.fade_far > 0.0)) {
        s += format(L" 帯の向き=%ls フェード=%.1f/%.1f", facing_list[static_cast<int>(look.facing)].name, look.fade_near, look.fade_far);
    }
    return s + format(L" 不透明度=%.1f 品質=%ls%ls", opacity_item.value, quality_list[std::clamp(quality_item.value, 0, 2)].name,
                      best_quality() ? L"(最高)" : L"(プレビュー)");
}

std::wstring LookItems::color_label(const Gradient& g) const {
    std::wstring line = format(L"色 %d個", color_item.num);
    for (int i = 0; i < std::clamp(color_item.num, 0, kMaxColors); ++i) {
        const ColorList::VALUE& v = color_item.value[i];
        line += format(L" [%02x%02x%02x α%d 位置%.2f%ls]", v.color.r, v.color.g, v.color.b, v.color.a, v.get_position(), v.is_undefined ? L" 未指定" : L"");
    }
    line += format(L" 等間隔=%d", color_even_item.value ? 1 : 0);
    line += format(L" 基準=%d オフセット=%.2f 繰り返し=%.2f ミラー=%d ループ=%d ブレンド=%.1f 補間=%d 色相=%.1f 発光=%.2f", color_basis_item.value,
                   color_offset_item.value, color_repeat_item.value, color_mirror_item.value ? 1 : 0, color_loop_item.value ? 1 : 0,
                   color_blend_item.value, static_cast<int>(g.mix), color_hue_item.value, color_glow_item.value);
    return line;
}

void LookItems::add_to(std::vector<void*>& items) {
    items.insert(items.end(), {
        &group_line, &draw_style_item, &width_item, &pen_item, &twist_start_item, &twist_end_item, &start_cap_item, &end_cap_item, &join_item, &miter_limit_item, &opacity_item,  //
        &group_soft, &soft_blur_item, &soft_inner_item, &soft_hue_item, &soft_saturation_item, &soft_light_item,                                             //
        &group_width, &width_mode_item, &width_start_item, &width_middle_item, &width_middle_at_item, &width_end_item,                                         //
        &width_profile_item, &width_along_item,                                                                                                               //
        &group_color, &color_item, &color_even_item, &color_basis_item, &color_offset_item, &color_repeat_item, &color_mirror_item,                            //
        &color_loop_item, &color_blend_item, &color_mix_item, &color_hue_item, &color_glow_item,                                                              //
        &group_trim, &trim_start_item, &trim_end_item, &trim_offset_item, &trim_loop_item, &order_item, &order_unit_item, &order_shift_item, &order_seed_item,  //
    });
    brush.add_to(items);
    paint.add_to(items);
    repeat.add_to(items, with_space_);
    deform.add_to(items, with_space_);
    if (with_space_) space.add_to(items);
    items.insert(items.end(), {&group_draw, &quality_item, &blur_item, &shutter_item, &blur_count_item, &log_item});
}

void LookItems::add_hides(std::vector<void*>& items) {
    brush.add_hides(items);
    paint.add_hides(items);
    repeat.add_hides(items);
    for (Hide& h : hides) items.push_back(&h);
    for (Hide& h : soft_hides) items.push_back(&h);
    for (Hide& h : blur_hides) items.push_back(&h);
    if (with_space_) items.push_back(&space_hide);
}

}  // namespace stroke::host
