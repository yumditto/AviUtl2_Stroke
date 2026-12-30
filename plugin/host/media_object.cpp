#include "media_object.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iterator>
#include <mutex>

#include "anchors.hpp"
#include "instance.hpp"
#include "log.hpp"
#include "product.hpp"
#include "shader_code.hpp"
#include "stroke/canvas.hpp"
#include "stroke/gradient.hpp"
#include "stroke/layout.hpp"
#include "stroke/path_data.hpp"
#include "stroke/shapes.hpp"
#include "stroke/stroke_mesh.hpp"
#include "stroke_renderer.hpp"

namespace stroke::host {

namespace {

// 縁のにじみの分の余白
constexpr float kMargin = 1.0f;
// 画像の 1 辺の上限 (本体の上限と同じ) と、縦横がどちらも大きいときの上限 (1 枚 512MB まで)
constexpr int kMaxCanvas = 16384;
constexpr int kMaxCanvasBoth = 8192;

enum class Source : int { Path = 0, Shape = 1 };
enum class Quality : int { Auto = 0, Preview = 1, Best = 2 };

// --- 項目。名前と選択肢の番号はプロジェクトに保存されるキーになる (docs/PROJECT.md 6.1) ---
auto group_source = FILTER_ITEM_GROUP(L"線の元");
FILTER_ITEM_SELECT::ITEM source_list[] = {{L"パス", static_cast<int>(Source::Path)}, {L"図形", static_cast<int>(Source::Shape)}, {nullptr, 0}};
auto source_item = FILTER_ITEM_SELECT(L"種類", static_cast<int>(Source::Path), source_list);
FILTER_ITEM_SELECT::ITEM shape_list[] = {
    {L"直線", static_cast<int>(ShapeKind::Line)},          //
    {L"円", static_cast<int>(ShapeKind::Circle)},          //
    {L"円弧", static_cast<int>(ShapeKind::Arc)},           //
    {L"角丸四角", static_cast<int>(ShapeKind::Rectangle)}, //
    {L"多角形", static_cast<int>(ShapeKind::Polygon)},     //
    {L"星", static_cast<int>(ShapeKind::Star)},            //
    {L"ハート", static_cast<int>(ShapeKind::Heart)},       //
    {L"波", static_cast<int>(ShapeKind::Wave)},            //
    {L"無限大", static_cast<int>(ShapeKind::Infinity)},    //
    {nullptr, 0},
};
auto shape_item = FILTER_ITEM_SELECT(L"図形", static_cast<int>(ShapeKind::Circle), shape_list);
auto shape_width_item = FILTER_ITEM_TRACK(L"幅", 400.0, 0.0, 8000.0, 0.1, nullptr, 0.25);
auto shape_height_item = FILTER_ITEM_TRACK(L"高さ", 400.0, 0.0, 8000.0, 0.1, nullptr, 0.25);
auto sides_item = FILTER_ITEM_TRACK(L"角の数", 5.0, kMinSides, kMaxSides, 1.0);
auto corner_item = FILTER_ITEM_TRACK(L"丸み", 0.0, 0.0, 2000.0, 0.1, nullptr, 0.25);
auto inner_item = FILTER_ITEM_TRACK(L"内側", 45.0, 0.0, 100.0, 0.1);
auto start_angle_item = FILTER_ITEM_TRACK(L"開始角", 0.0, -3600.0, 3600.0, 0.1, nullptr, 0.1);
auto sweep_angle_item = FILTER_ITEM_TRACK(L"角度", 270.0, -360.0, 360.0, 0.1);
auto waves_item = FILTER_ITEM_TRACK(L"山の数", 3.0, 0.0, kMaxWaves, 0.01);

auto group_line = FILTER_ITEM_GROUP(L"線");
auto width_item = FILTER_ITEM_TRACK(L"太さ", 20.0, 0.0, 2000.0, 0.1, nullptr, 0.25);
FILTER_ITEM_SELECT::ITEM cap_list[] = {
    {L"丸", static_cast<int>(Cap::Round)}, {L"四角", static_cast<int>(Cap::Square)}, {L"切り落とし", static_cast<int>(Cap::Butt)}, {nullptr, 0}};
auto start_cap_item = FILTER_ITEM_SELECT(L"始点の端", static_cast<int>(Cap::Round), cap_list);
auto end_cap_item = FILTER_ITEM_SELECT(L"終点の端", static_cast<int>(Cap::Round), cap_list);
FILTER_ITEM_SELECT::ITEM join_list[] = {
    {L"マイター", static_cast<int>(Join::Miter)}, {L"丸", static_cast<int>(Join::Round)}, {L"ベベル", static_cast<int>(Join::Bevel)}, {nullptr, 0}};
auto join_item = FILTER_ITEM_SELECT(L"角", static_cast<int>(Join::Round), join_list);
auto miter_limit_item = FILTER_ITEM_TRACK(L"角の限界", 4.0, 1.0, 20.0, 0.01);
FILTER_ITEM_SELECT::ITEM pen_list[] = {{L"丸", static_cast<int>(Pen::Round)}, {L"平", static_cast<int>(Pen::Flat)}, {nullptr, 0}};
auto pen_item = FILTER_ITEM_SELECT(L"ペン", static_cast<int>(Pen::Round), pen_list);
auto opacity_item = FILTER_ITEM_TRACK(L"不透明度", 100.0, 0.0, 100.0, 0.1);

// ここから下は「グループ::名前」。画面には :: の後ろだけが出る
auto group_width = FILTER_ITEM_GROUP(L"太さ");
FILTER_ITEM_SELECT::ITEM width_mode_list[] = {{L"一定", static_cast<int>(WidthMode::Constant)},
                                              {L"始終", static_cast<int>(WidthMode::Ends)},
                                              {L"始中終", static_cast<int>(WidthMode::Three)},
                                              {L"プロファイル", static_cast<int>(WidthMode::Profile)},
                                              {nullptr, 0}};
auto width_mode_item = FILTER_ITEM_SELECT(L"太さ::モード", static_cast<int>(WidthMode::Constant), width_mode_list);
auto width_start_item = FILTER_ITEM_TRACK(L"太さ::始点", 100.0, 0.0, 1000.0, 0.1, nullptr, 0.2);
auto width_middle_item = FILTER_ITEM_TRACK(L"太さ::中間", 100.0, 0.0, 1000.0, 0.1, nullptr, 0.2);
auto width_middle_at_item = FILTER_ITEM_TRACK(L"太さ::中間の位置", 50.0, 1.0, 99.0, 0.1);
auto width_end_item = FILTER_ITEM_TRACK(L"太さ::終点", 0.0, 0.0, 1000.0, 0.1, nullptr, 0.2);
FILTER_ITEM_SELECT::ITEM width_profile_list[] = {{L"涙", static_cast<int>(WidthProfile::Tear)},      {L"葉", static_cast<int>(WidthProfile::Leaf)},
                                                 {L"筆", static_cast<int>(WidthProfile::Brush)},     {L"両端細", static_cast<int>(WidthProfile::Tapered)},
                                                 {L"先太", static_cast<int>(WidthProfile::Swell)},   {L"脈", static_cast<int>(WidthProfile::Pulse)},
                                                 {nullptr, 0}};
auto width_profile_item = FILTER_ITEM_SELECT(L"太さ::プロファイル", static_cast<int>(WidthProfile::Tear), width_profile_list);
FILTER_ITEM_SELECT::ITEM along_list[] = {{L"パス全体", static_cast<int>(Along::Whole)}, {L"見えている範囲", static_cast<int>(Along::Visible)}, {nullptr, 0}};
auto width_along_item = FILTER_ITEM_SELECT(L"太さ::範囲", static_cast<int>(Along::Whole), along_list);

auto group_color = FILTER_ITEM_GROUP(L"色");
using ColorList = FILTER_ITEM_COLOR_LIST<kMaxColors>;
auto color_item = ColorList(L"色", FILTER_ITEM_COLOR_LIST_FLAG::USE_POSITION | FILTER_ITEM_COLOR_LIST_FLAG::USE_ALPHA_CHANNEL,
                            PIXEL_RGBA::FROM_CODE(0xffffff));
// オンなら、リストの位置を使わず、色の数で等間隔に並べる。色を足すたびに位置を直さなくてよい
auto color_even_item = FILTER_ITEM_CHECK(L"色::等間隔", true);
// 色リストは中間点で動かせないので、2 つの並びの間を割合 (トラックバー) で動かす (docs/PROJECT.md 9.2 の 6)
auto color_second_use_item = FILTER_ITEM_CHECK(L"色::色2を使う", false);
auto color_second_item = ColorList(L"色::色2", FILTER_ITEM_COLOR_LIST_FLAG::USE_POSITION | FILTER_ITEM_COLOR_LIST_FLAG::USE_ALPHA_CHANNEL,
                                   PIXEL_RGBA::FROM_CODE(0xffffff));
auto color_morph_item = FILTER_ITEM_TRACK(L"色::色2の割合", 0.0, 0.0, 100.0, 0.01);
// 番号 2 は「破線ごと」(S4)、5 は「奥行き Z」(S6) のために空けておく
enum class Basis : int { Whole = 0, Visible = 1, ScreenX = 3, ScreenY = 4 };
FILTER_ITEM_SELECT::ITEM basis_list[] = {{L"パス全体", static_cast<int>(Basis::Whole)},
                                         {L"見えている範囲", static_cast<int>(Basis::Visible)},
                                         {L"画面のX", static_cast<int>(Basis::ScreenX)},
                                         {L"画面のY", static_cast<int>(Basis::ScreenY)},
                                         {nullptr, 0}};
auto color_basis_item = FILTER_ITEM_SELECT(L"色::基準", static_cast<int>(Basis::Whole), basis_list);
auto color_offset_item = FILTER_ITEM_TRACK(L"色::オフセット", 0.0, -10000.0, 10000.0, 0.01, nullptr, 0.02);
auto color_repeat_item = FILTER_ITEM_TRACK(L"色::繰り返し", 1.0, 0.0, 100.0, 0.01, nullptr, 0.1);
auto color_mirror_item = FILTER_ITEM_CHECK(L"色::ミラー", false);
auto color_loop_item = FILTER_ITEM_CHECK(L"色::ループ", false);
auto color_blend_item = FILTER_ITEM_TRACK(L"色::ブレンド", 100.0, 0.0, 100.0, 0.1);
FILTER_ITEM_SELECT::ITEM mix_list[] = {{L"Oklab", static_cast<int>(ColorMix::Oklab)}, {L"OkLCh", static_cast<int>(ColorMix::Oklch)},
                                       {L"リニアRGB", static_cast<int>(ColorMix::Linear)}, {L"sRGB", static_cast<int>(ColorMix::Srgb)},
                                       {L"HSL", static_cast<int>(ColorMix::Hsl)}, {nullptr, 0}};
auto color_mix_item = FILTER_ITEM_SELECT(L"色::補間", static_cast<int>(ColorMix::Oklab), mix_list);
auto color_hue_item = FILTER_ITEM_TRACK(L"色::色相", 0.0, -3600.0, 3600.0, 0.1, nullptr, 0.1);
auto color_glow_item = FILTER_ITEM_TRACK(L"色::発光", 0.0, 0.0, 20.0, 0.01, L"なし", 0.5);

auto group_trim = FILTER_ITEM_GROUP(L"トリム");
auto trim_start_item = FILTER_ITEM_TRACK(L"トリム::開始", 0.0, 0.0, 100.0, 0.01);
auto trim_end_item = FILTER_ITEM_TRACK(L"トリム::終了", 100.0, 0.0, 100.0, 0.01);
auto trim_offset_item = FILTER_ITEM_TRACK(L"トリム::オフセット", 0.0, -10000.0, 10000.0, 0.01, nullptr, 0.02);
auto trim_loop_item = FILTER_ITEM_CHECK(L"トリム::ループ", true);

auto group_draw = FILTER_ITEM_GROUP(L"描画", false);
FILTER_ITEM_SELECT::ITEM quality_list[] = {{L"自動", static_cast<int>(Quality::Auto)},
                                           {L"プレビュー", static_cast<int>(Quality::Preview)},
                                           {L"最高", static_cast<int>(Quality::Best)},
                                           {nullptr, 0}};
auto quality_item = FILTER_ITEM_SELECT(L"品質", static_cast<int>(Quality::Auto), quality_list);
auto log_item = FILTER_ITEM_CHECK(L"ログ出力", false);
FILTER_ITEM_DATA<PathData> path_item = {L"形1"};

// 使わない項目を隠す。1 つの項目に条件がいくつかあれば、どれかに合うと隠れる
using Hide = FILTER_ITEM_HIDE_RULE;
constexpr auto kEqual = Hide::OPERATOR::EQUAL;
constexpr auto kOther = Hide::OPERATOR::NOT_EQUAL;
constexpr auto kLess = Hide::OPERATOR::LESS;
constexpr auto kGreater = Hide::OPERATOR::GREATER;
Hide hides[] = {
    {L"図形", L"種類", kEqual, static_cast<int>(Source::Path)},
    {L"幅", L"種類", kEqual, static_cast<int>(Source::Path)},
    {L"高さ", L"種類", kEqual, static_cast<int>(Source::Path)},
    {L"高さ", L"図形", kEqual, static_cast<int>(ShapeKind::Line)},
    {L"角の数", L"種類", kEqual, static_cast<int>(Source::Path)},
    {L"角の数", L"図形", kLess, static_cast<int>(ShapeKind::Polygon)},
    {L"角の数", L"図形", kGreater, static_cast<int>(ShapeKind::Star)},
    {L"丸み", L"種類", kEqual, static_cast<int>(Source::Path)},
    {L"丸み", L"図形", kLess, static_cast<int>(ShapeKind::Rectangle)},
    {L"丸み", L"図形", kGreater, static_cast<int>(ShapeKind::Star)},
    {L"内側", L"種類", kEqual, static_cast<int>(Source::Path)},
    {L"内側", L"図形", kOther, static_cast<int>(ShapeKind::Star)},
    {L"開始角", L"種類", kEqual, static_cast<int>(Source::Path)},
    {L"開始角", L"図形", kOther, static_cast<int>(ShapeKind::Arc)},
    {L"角度", L"種類", kEqual, static_cast<int>(Source::Path)},
    {L"角度", L"図形", kOther, static_cast<int>(ShapeKind::Arc)},
    {L"山の数", L"種類", kEqual, static_cast<int>(Source::Path)},
    {L"山の数", L"図形", kOther, static_cast<int>(ShapeKind::Wave)},
    {L"角の限界", L"角", kOther, static_cast<int>(Join::Miter)},
    {L"太さ::始点", L"太さ::モード", kEqual, static_cast<int>(WidthMode::Constant)},
    {L"太さ::始点", L"太さ::モード", kEqual, static_cast<int>(WidthMode::Profile)},
    {L"太さ::中間", L"太さ::モード", kOther, static_cast<int>(WidthMode::Three)},
    {L"太さ::中間の位置", L"太さ::モード", kOther, static_cast<int>(WidthMode::Three)},
    {L"太さ::終点", L"太さ::モード", kEqual, static_cast<int>(WidthMode::Constant)},
    {L"太さ::終点", L"太さ::モード", kEqual, static_cast<int>(WidthMode::Profile)},
    {L"太さ::プロファイル", L"太さ::モード", kOther, static_cast<int>(WidthMode::Profile)},
    {L"太さ::範囲", L"太さ::モード", kEqual, static_cast<int>(WidthMode::Constant)},
    {L"色::色2", L"色::色2を使う", kEqual, 0},
    {L"色::色2の割合", L"色::色2を使う", kEqual, 0},
};

void* items[] = {
    &group_source, &source_item, &shape_item, &shape_width_item, &shape_height_item, &sides_item, &corner_item, &inner_item,
    &start_angle_item, &sweep_angle_item, &waves_item,                                                                         //
    &group_line, &width_item, &pen_item, &start_cap_item, &end_cap_item, &join_item, &miter_limit_item, &opacity_item,         //
    &group_width, &width_mode_item, &width_start_item, &width_middle_item, &width_middle_at_item, &width_end_item,             //
    &width_profile_item, &width_along_item,                                                                                    //
    &group_color, &color_item, &color_even_item, &color_second_use_item, &color_second_item, &color_morph_item,                 //
    &color_basis_item, &color_offset_item, &color_repeat_item, &color_mirror_item, &color_loop_item, //
    &color_blend_item, &color_mix_item, &color_hue_item, &color_glow_item,                                                     //
    &group_trim, &trim_start_item, &trim_end_item, &trim_offset_item, &trim_loop_item,                                         //
    &group_draw, &quality_item, &log_item,                                                                                     //
    &path_item,                                                                                                                //
    // 隠す条件は最後に置く (昔の本体に、これより後ろの項目の値が渡らない不具合があった)
    &hides[0], &hides[1], &hides[2], &hides[3], &hides[4], &hides[5], &hides[6], &hides[7], &hides[8], &hides[9], &hides[10],
    &hides[11], &hides[12], &hides[13], &hides[14], &hides[15], &hides[16], &hides[17], &hides[18], &hides[19], &hides[20],
    &hides[21], &hides[22], &hides[23], &hides[24], &hides[25], &hides[26], &hides[27], &hides[28], nullptr,
};
static_assert(std::size(hides) == 29);

EDIT_HANDLE* g_edit = nullptr;

std::mutex g_render_mutex;
render::Renderer g_renderer;

const wchar_t* problem_text(PathProblem p) {
    switch (p) {
        case PathProblem::None: return L"";
        case PathProblem::Missing: return L"データがありません";
        case PathProblem::Size: return L"データの大きさが違います";
        case PathProblem::Version: return L"知らない版のデータです (新しいプラグインで作ったもの)";
        case PathProblem::Count: return L"点の数が多すぎます";
        case PathProblem::NotFinite: return L"数ではない値か、大きすぎる値があります";
    }
    return L"";
}

void warn_once(Instance& inst, const std::wstring& line) {
    if (line == inst.last_warning) return;
    inst.last_warning = line;
    log_warn(line);
}

const wchar_t* format_name(DXGI_FORMAT f) { return f == DXGI_FORMAT_R16G16B16A16_FLOAT ? L"HF64" : L"HF64 以外"; }

bool use_best_quality() {
    const auto q = static_cast<Quality>(quality_item.value);
    if (q != Quality::Auto) return q == Quality::Best;
    return g_edit && g_edit->get_edit_state && g_edit->get_edit_state() == EDIT_HANDLE::EDIT_STATE_SAVE;
}

ShapeParams shape_params() {
    ShapeParams s;
    s.kind = static_cast<ShapeKind>(std::clamp(shape_item.value, 0, kShapeKindCount - 1));
    s.width = static_cast<float>(shape_width_item.value);
    s.height = static_cast<float>(shape_height_item.value);
    s.sides = static_cast<int>(std::lround(sides_item.value));
    s.corner = static_cast<float>(corner_item.value);
    s.inner = static_cast<float>(inner_item.value);
    s.start_angle = static_cast<float>(start_angle_item.value);
    s.sweep_angle = static_cast<float>(sweep_angle_item.value);
    s.waves = static_cast<float>(waves_item.value);
    return s;
}

StrokeStyle stroke_style() {
    StrokeStyle s;
    s.width = static_cast<float>(width_item.value);
    s.pen = static_cast<Pen>(std::clamp(pen_item.value, 0, 1));
    s.start = static_cast<Cap>(std::clamp(start_cap_item.value, 0, 2));
    s.end = static_cast<Cap>(std::clamp(end_cap_item.value, 0, 2));
    s.join = static_cast<Join>(std::clamp(join_item.value, 0, 2));
    s.miter_limit = static_cast<float>(miter_limit_item.value);
    return s;
}

Layout layout_params() {
    Layout l;
    l.trim = {trim_start_item.value / 100.0, trim_end_item.value / 100.0, trim_offset_item.value / 100.0, trim_loop_item.value};
    l.width.mode = static_cast<WidthMode>(std::clamp(width_mode_item.value, 0, kWidthModeCount - 1));
    l.width.start = width_start_item.value / 100.0;
    l.width.middle = width_middle_item.value / 100.0;
    l.width.end = width_end_item.value / 100.0;
    l.width.middle_at = width_middle_at_item.value / 100.0;
    l.width.profile = static_cast<WidthProfile>(std::clamp(width_profile_item.value, 0, kWidthProfileCount - 1));
    l.width_along = static_cast<Along>(std::clamp(width_along_item.value, 0, 1));
    l.color_along = color_basis_item.value == static_cast<int>(Basis::Visible) ? Along::Visible : Along::Whole;
    return l;
}

ColorStops color_stops(const ColorList& item) {
    ColorStops s;
    s.count = std::clamp(item.num, 0, kMaxColors);
    for (int i = 0; i < s.count; ++i) {
        const ColorList::VALUE& v = item.value[i];
        s.stops[static_cast<std::size_t>(i)] = {v.get_position() / 100.0f, v.color.r, v.color.g, v.color.b, v.color.a};
    }
    s.count = std::max(s.count, 1);  // 色が無ければ白
    return s;
}

Gradient gradient_params() {
    Gradient g;
    static_cast<ColorStops&>(g) = color_stops(color_item);
    g.even = color_even_item.value;
    g.morph = color_second_use_item.value ? static_cast<float>(color_morph_item.value) / 100.0f : 0.0f;
    if (g.morph > 0.0f) g.second = color_stops(color_second_item);
    g.mix = static_cast<ColorMix>(std::clamp(color_mix_item.value, 0, kColorMixCount - 1));
    g.blend = static_cast<float>(color_blend_item.value) / 100.0f;
    g.hue = static_cast<float>(std::remainder(color_hue_item.value, 360.0));
    g.loop = color_loop_item.value;
    return g;
}

const Ramp& color_ramp(RampCache& cache, const Gradient& key) {
    if (!cache.valid || !(cache.key == key)) {
        cache.valid = false;
        cache.ramp = make_ramp(key);
        cache.key = key;
        cache.valid = true;
    }
    return cache.ramp;
}

// 色の置き方。area = 線の全体が入る範囲 (画面の X・Y が基準のとき、その端から端まで)
expand::ColorLook color_look(const Bounds& area) {
    expand::ColorLook c{expand::kColorAlong, 0, 0, 1, 0, 0, static_cast<expand::uint>(kRampCells), 1};
    const bool x = color_basis_item.value == static_cast<int>(Basis::ScreenX), y = color_basis_item.value == static_cast<int>(Basis::ScreenY);
    if (x || y) {
        c.basis = x ? expand::kColorX : expand::kColorY;
        c.from = x ? area.left : area.top;
        c.scale = 1.0f / std::max(x ? area.right - area.left : area.bottom - area.top, 1e-3f);
    }
    // ミラーは、1 回の中で行って戻る。オフセットは、1 回分 (ミラーなら行って戻るまで) が 100%
    const double turns = color_mirror_item.value ? 2.0 : 1.0;
    c.mirror = color_mirror_item.value ? 1 : 0;
    c.repeat = static_cast<float>(color_repeat_item.value * turns);
    c.offset = static_cast<float>(std::remainder(color_offset_item.value / 100.0, 1.0) * turns);
    c.glow = static_cast<float>(1.0 + std::max(color_glow_item.value, 0.0));
    return c;
}

// 色の並びの値を全部出す (本体が色を足したときの位置も分かる)
void log_colors(Instance& inst, const Gradient& g) {
    std::wstring line;
    const auto add = [&](const wchar_t* name, const ColorList& item) {
        line += format(L"%ls %d個", name, item.num);
        for (int i = 0; i < std::clamp(item.num, 0, kMaxColors); ++i) {
            const ColorList::VALUE& v = item.value[i];
            line += format(L" [%02x%02x%02x α%d 位置%.2f%ls]", v.color.r, v.color.g, v.color.b, v.color.a, v.get_position(), v.is_undefined ? L" 未指定" : L"");
        }
    };
    add(L"色", color_item);
    line += format(L" 等間隔=%d", color_even_item.value ? 1 : 0);
    if (color_second_use_item.value) {
        add(L" 色2", color_second_item);
        line += format(L" 割合=%.2f", color_morph_item.value);
    }
    line += format(L" 基準=%d オフセット=%.2f 繰り返し=%.2f ミラー=%d ループ=%d ブレンド=%.1f 補間=%d 色相=%.1f 発光=%.2f", color_basis_item.value,
                   color_offset_item.value, color_repeat_item.value, color_mirror_item.value ? 1 : 0, color_loop_item.value ? 1 : 0,
                   color_blend_item.value, static_cast<int>(g.mix), color_hue_item.value, color_glow_item.value);
    if (line == inst.last_color) return;
    inst.last_color = line;
    log_info(line);
}

// 折れ線は、形か細かさが変わったときだけ作り直す。太さを動かしても、2 倍か半分になるまでは同じものを使う
const std::vector<FlatContour>& flat_lines(LineCache& cache, LineKey key, const PathData& data, float width) {
    float widest = 1.0f;
    if (!key.is_shape) {
        for (std::uint32_t i = 0; i < data.count; ++i) widest = std::max(widest, data.points[i].width);
    }
    key.radius = std::exp2(std::ceil(std::log2(std::max(width * widest * 0.5f, 1.0f))));
    if (!cache.valid || !(cache.key == key) || (!key.is_shape && std::memcmp(&cache.data, &data, sizeof(data)) != 0)) {
        cache.valid = false;
        cache.lines = flatten(key.is_shape ? Path{make_shape(key.shape)} : to_path(data), key.tolerance, key.radius);
        cache.key = key;
        cache.data = data;
        cache.valid = true;
    }
    return cache.lines;
}

bool draw(FILTER_PROC_VIDEO* video, Instance& inst) {
    const auto t0 = std::chrono::steady_clock::now();
    const bool is_shape = source_item.value == static_cast<int>(Source::Shape);
    PathData path;
    const PathProblem problem = load_path_data(path_item.value, static_cast<std::size_t>(std::max(path_item.size, 0)), path);
    const bool best = use_best_quality();
    const float tolerance = best ? 0.05f : 0.1f;
    const StrokeStyle style = stroke_style();
    const Layout layout = layout_params();
    const Gradient gradient = gradient_params();

    const std::lock_guard lock(g_render_mutex);
    inst.log = log_item.value;
    LineKey key;
    key.is_shape = is_shape;
    if (is_shape) key.shape = shape_params();
    key.tolerance = tolerance;
    const double half = std::max(static_cast<double>(style.width), 0.0) * 0.5, wide = widest(layout.width);
    const std::vector<FlatContour>& lines = flat_lines(inst.cache, key, path, static_cast<float>(style.width * wide));
    const StrokeMesh mesh = build_mesh(lay_out(lines, layout, half, tolerance), style, tolerance);

    // 画像の範囲は、トリムする前の線の全体。トリムを動かしても、後ろに付けた効果の基準 (画像の中心と大きさ) が揺れない
    double thickest = 0;
    for (const FlatContour& line : lines) {
        for (const FlatPoint& p : line.points) thickest = std::max(thickest, p.width);
    }
    const Bounds area = line_bounds(lines, std::max(half * wide * thickest, 0.5));
    Bounds bounds = area;
    if (!mesh.pieces.empty()) {  // とがった角と四角い端は、はみ出すことがある
        bounds = {std::min(bounds.left, mesh.bounds.left), std::min(bounds.top, mesh.bounds.top), std::max(bounds.right, mesh.bounds.right),
                  std::max(bounds.bottom, mesh.bounds.bottom)};
    }
    Canvas canvas = fit_canvas(bounds, kMargin, kMaxCanvas);
    if (static_cast<std::int64_t>(canvas.width) * canvas.height > static_cast<std::int64_t>(kMaxCanvasBoth) * kMaxCanvasBoth) {
        canvas = fit_canvas(bounds, kMargin, kMaxCanvasBoth);
    }
    const int center_x = canvas.center_x(), center_y = canvas.center_y();
    video->set_image_data(nullptr, canvas.width, canvas.height);
    ID3D11Texture2D* target = video->get_image_texture2d();
    D3D11_TEXTURE2D_DESC desc{};
    if (target) target->GetDesc(&desc);

    // 画像の中心が線の範囲の中心に来るように置く。cx・cy は「画像の中心から見た、オブジェクトの原点の場所」なので符号が逆になる
    // 自分が最初に画像を作る (メディアオブジェクト) ので、前の値 (0 のはず) には足さない
    video->param->cx = -static_cast<float>(center_x);
    video->param->cy = -static_cast<float>(center_y);

    render::DrawParams params;
    params.mesh = &mesh;
    params.style = style;
    params.ramp = &color_ramp(inst.ramp, gradient);
    params.color = color_look(area);
    params.opacity = static_cast<float>(opacity_item.value) / 100.0f;
    // 頼んだ大きさと違う画像が来ても、中心は合わせる
    params.origin_x = static_cast<float>(desc.Width) * 0.5f - static_cast<float>(center_x);
    params.origin_y = static_cast<float>(desc.Height) * 0.5f - static_cast<float>(center_y);
    params.scale = best ? 2 : 1;
    params.measure = inst.log;
    render::DrawReport report;
    std::wstring error;
    const bool ok = g_renderer.draw(target, params, report, error);

    // 壊れたデータ・新しい版のデータは書き換えない (つかめるようにしない)
    if (!is_shape && problem == PathProblem::None) {
        show_path_anchors(video->anchor, path, {static_cast<float>(center_x), static_cast<float>(center_y)}, path_item);
    }

    std::wstring warning;
    if (!is_shape && problem != PathProblem::None) warning += format(L"「形1」を読めないので、初めの形で描きます: %ls。", problem_text(problem));
    if (canvas.cropped) warning += format(L"線が大きすぎるので、中心のまわり %dx%d px だけを描きます。", canvas.width, canvas.height);
    if (!report.note.empty()) warning += report.note + L"。";
    if (!ok) warning += format(L"描けません (画像 %dx%d): ", canvas.width, canvas.height) + error;
    if (warning.empty()) {
        inst.last_warning.clear();
    } else {
        warn_once(inst, warning);
    }
    if (inst.log) {
        const render::ShaderCodeStatus shaders = render::shader_code_status();
        const std::wstring now = format(
            L"描画 %ls 太さ=%.1f(%ls) ペン=%ls 端=%ls/%ls 角=%ls(%.2f) トリム=%.2f-%.2f%+.2f 不透明度=%.1f 品質=%ls%ls 画像=%dx%d 実際=%ux%u %ls(%d) 中心=(%d, %d) "
            L"参照=%d アンカー=%d 折れ線の点=%zu 部品=%zu MSAA=%d倍×%d タイル=%d/%d メモリ=%.0fMB シェーダ=ビルド時%d個・実行時%d個",
            is_shape ? shape_list[static_cast<int>(key.shape.kind)].name : L"パス", style.width,
            width_mode_list[static_cast<int>(layout.width.mode)].name, pen_list[static_cast<int>(style.pen)].name,
            cap_list[static_cast<int>(style.start)].name, cap_list[static_cast<int>(style.end)].name, join_list[static_cast<int>(style.join)].name,
            style.miter_limit, trim_start_item.value, trim_end_item.value, trim_offset_item.value, opacity_item.value,
            quality_list[std::clamp(quality_item.value, 0, 2)].name, best ? L"(最高)" : L"(プレビュー)", canvas.width, canvas.height, desc.Width, desc.Height,
            format_name(desc.Format), static_cast<int>(desc.Format), center_x, center_y, video->scene->is_reference_frame() ? 1 : 0,
            video->anchor ? 1 : 0, mesh.nodes.size(), mesh.pieces.size(), report.samples, params.scale * params.scale, report.drawn_tiles,
            report.tiles, static_cast<double>(report.memory) / 1048576.0, shaders.loaded, shaders.compiled);
        log_colors(inst, gradient);
        if (now != inst.last_line) {  // 何も変わっていなければ出さない
            inst.last_line = now;
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() - report.wait_ms;
            log_info(now + format(L" フレーム=%d CPU=%.2fms GPU=%.2fms", video->object->frame, ms, report.gpu_ms));
        }
    }
    return ok;
}

bool func_proc_video(FILTER_PROC_VIDEO* video) {
    try {
        Instance fallback;
        return draw(video, video->userdata ? *static_cast<Instance*>(video->userdata) : fallback);
    } catch (...) {
        log_warn(L"描画の途中で例外が発生しました");
        return false;
    }
}

void* func_create(int64_t) {
    try {
        return new Instance();
    } catch (...) {
        return nullptr;
    }
}

void func_destroy(int64_t, void* userdata) { delete static_cast<Instance*>(userdata); }

FILTER_PLUGIN_TABLE table = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT | FILTER_PLUGIN_TABLE::FLAG_USERDATA,
    kMediaObjectName,
    nullptr,  // ラベルは本体の既定
    kVersionText,
    items,
    func_proc_video,
    nullptr,
    func_create,
    func_destroy,
};

}  // namespace

FILTER_PLUGIN_TABLE* media_object_table() { return &table; }

void media_object_set_edit(EDIT_HANDLE* edit) { g_edit = edit; }

void media_object_shutdown() {
    const std::lock_guard lock(g_render_mutex);
    g_renderer.reset();
}

}  // namespace stroke::host
