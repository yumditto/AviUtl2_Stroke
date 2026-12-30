#include "media_object.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <mutex>
#include <vector>

#include "anchors.hpp"
#include "instance.hpp"
#include "log.hpp"
#include "product.hpp"
#include "repeat_items.hpp"
#include "shader_code.hpp"
#include "source_items.hpp"
#include "stroke/canvas.hpp"
#include "stroke/gradient.hpp"
#include "stroke/layout.hpp"
#include "stroke/path_edit.hpp"
#include "stroke/repeater.hpp"
#include "stroke/share_work.hpp"
#include "stroke/stroke_mesh.hpp"
#include "stroke_renderer.hpp"
#include "values.hpp"

namespace stroke::host {

namespace {

// 縁のにじみの分の余白
constexpr float kMargin = 1.0f;
// 画像の 1 辺の上限 (本体の上限と同じ) と、縦横がどちらも大きいときの上限 (1 枚 512MB まで)
constexpr int kMaxCanvas = 16384;
constexpr int kMaxCanvasBoth = 8192;

enum class Quality : int { Auto = 0, Preview = 1, Best = 2 };

// --- 項目。名前と選択肢の番号はプロジェクトに保存されるキーになる (docs/PROJECT.md 6.1)。「線の元」は source_items.cpp ---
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
auto twist_start_item = FILTER_ITEM_TRACK(L"始点のねじれ", 0.0, -3600.0, 3600.0, 0.1, nullptr, 0.1);
auto twist_end_item = FILTER_ITEM_TRACK(L"終点のねじれ", 0.0, -3600.0, 3600.0, 0.1, nullptr, 0.1);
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
FILTER_ITEM_SELECT::ITEM along_list[] = {{L"パス全体", static_cast<int>(Along::Whole)}, {L"見えている範囲", static_cast<int>(Along::Visible)}, {L"破線ごと", static_cast<int>(Along::Dash)}, {nullptr, 0}};
auto width_along_item = FILTER_ITEM_SELECT(L"太さ::範囲", static_cast<int>(Along::Whole), along_list);

auto group_color = FILTER_ITEM_GROUP(L"色");
using ColorList = FILTER_ITEM_COLOR_LIST<kMaxColors>;
auto color_item = ColorList(L"色", FILTER_ITEM_COLOR_LIST_FLAG::USE_POSITION | FILTER_ITEM_COLOR_LIST_FLAG::USE_ALPHA_CHANNEL,
                            PIXEL_RGBA::FROM_CODE(0xffffff));
// オンなら、リストの位置を使わず、色の数で等間隔に並べる。色を足すたびに位置を直さなくてよい
auto color_even_item = FILTER_ITEM_CHECK(L"色::等間隔", true);
// 番号 5 は「奥行き Z」(S6) のために空けておく
enum class Basis : int { Whole = 0, Visible = 1, Dash = 2, ScreenX = 3, ScreenY = 4 };
FILTER_ITEM_SELECT::ITEM basis_list[] = {{L"パス全体", static_cast<int>(Basis::Whole)},
                                         {L"見えている範囲", static_cast<int>(Basis::Visible)},
                                         {L"破線ごと", static_cast<int>(Basis::Dash)},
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
};

// 項目の並び。初めて使うときに作る
void** item_table() {
    static std::vector<void*> items = [] {
        std::vector<void*> v;
        add_source_items(v);
        v.insert(v.end(), {
            &group_line, &width_item, &pen_item, &twist_start_item, &twist_end_item, &start_cap_item, &end_cap_item, &join_item, &miter_limit_item, &opacity_item,          //
            &group_width, &width_mode_item, &width_start_item, &width_middle_item, &width_middle_at_item, &width_end_item,              //
            &width_profile_item, &width_along_item,                                                                                     //
            &group_color, &color_item, &color_even_item, &color_basis_item, &color_offset_item, &color_repeat_item, &color_mirror_item, //
            &color_loop_item, &color_blend_item, &color_mix_item, &color_hue_item, &color_glow_item,                                    //
            &group_trim, &trim_start_item, &trim_end_item, &trim_offset_item, &trim_loop_item,                                          //
        });
        add_repeat_items(v);
        v.insert(v.end(), {&group_draw, &quality_item, &log_item});
        add_source_data(v);
        // 隠す条件は最後に置く (昔の本体に、これより後ろの項目の値が渡らない不具合があった)
        add_source_hides(v);
        add_repeat_hides(v);
        for (Hide& h : hides) v.push_back(&h);
        v.push_back(nullptr);
        return v;
    }();
    return items.data();
}

EDIT_HANDLE* g_edit = nullptr;

std::mutex g_render_mutex;
render::Renderer g_renderer;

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

StrokeStyle stroke_style(const Values& v) {
    StrokeStyle s;
    s.width = static_cast<float>(v(width_item));
    s.pen = static_cast<Pen>(std::clamp(pen_item.value, 0, 1));
    s.start = static_cast<Cap>(std::clamp(start_cap_item.value, 0, 2));
    s.end = static_cast<Cap>(std::clamp(end_cap_item.value, 0, 2));
    s.join = static_cast<Join>(std::clamp(join_item.value, 0, 2));
    s.miter_limit = static_cast<float>(miter_limit_item.value);  // 頂点シェーダに 1 つだけ渡すので、「時間」でずらさない
    return s;
}

Layout layout_params(const Values& v) {
    Layout l;
    l.trim = {v(trim_start_item) / 100.0, v(trim_end_item) / 100.0, v(trim_offset_item) / 100.0, trim_loop_item.value};
    l.width.mode = static_cast<WidthMode>(std::clamp(width_mode_item.value, 0, kWidthModeCount - 1));
    l.width.start = v(width_start_item) / 100.0;
    l.width.middle = v(width_middle_item) / 100.0;
    l.width.end = v(width_end_item) / 100.0;
    l.width.middle_at = v(width_middle_at_item) / 100.0;
    l.width.profile = static_cast<WidthProfile>(std::clamp(width_profile_item.value, 0, kWidthProfileCount - 1));
    l.width_along = static_cast<Along>(std::clamp(width_along_item.value, 0, 2));
    const auto basis = static_cast<Basis>(color_basis_item.value);
    l.color_along = basis == Basis::Visible ? Along::Visible : basis == Basis::Dash ? Along::Dash : Along::Whole;
    return l;
}

Ribbon ribbon_params(const Values& v, Pen pen) { return pen == Pen::Flat ? Ribbon{true, v(twist_start_item), v(twist_end_item)} : Ribbon{}; }

Gradient gradient_params() {
    Gradient g;
    g.count = std::clamp(color_item.num, 0, kMaxColors);
    for (int i = 0; i < g.count; ++i) {
        const ColorList::VALUE& v = color_item.value[i];
        g.stops[static_cast<std::size_t>(i)] = {v.get_position() / 100.0f, v.color.r, v.color.g, v.color.b, v.color.a};
    }
    g.count = std::max(g.count, 1);  // 色が無ければ白
    g.even = color_even_item.value;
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

float color_offset(const Values& v) { return static_cast<float>(std::remainder(v(color_offset_item) / 100.0, 1.0) * (color_mirror_item.value ? 2.0 : 1.0)); }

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
    c.offset = color_offset({});
    c.glow = static_cast<float>(1.0 + std::max(color_glow_item.value, 0.0));
    return c;
}

// 色の並びの値を全部出す (本体が色を足したときの位置も分かる)
void log_colors(Instance& inst, const Gradient& g) {
    std::wstring line = format(L"色 %d個", color_item.num);
    for (int i = 0; i < std::clamp(color_item.num, 0, kMaxColors); ++i) {
        const ColorList::VALUE& v = color_item.value[i];
        line += format(L" [%02x%02x%02x α%d 位置%.2f%ls]", v.color.r, v.color.g, v.color.b, v.color.a, v.get_position(), v.is_undefined ? L" 未指定" : L"");
    }
    line += format(L" 等間隔=%d", color_even_item.value ? 1 : 0);
    line += format(L" 基準=%d オフセット=%.2f 繰り返し=%.2f ミラー=%d ループ=%d ブレンド=%.1f 補間=%d 色相=%.1f 発光=%.2f", color_basis_item.value,
                   color_offset_item.value, color_repeat_item.value, color_mirror_item.value ? 1 : 0, color_loop_item.value ? 1 : 0,
                   color_blend_item.value, static_cast<int>(g.mix), color_hue_item.value, color_glow_item.value);
    if (line == inst.last_color) return;
    inst.last_color = line;
    log_info(line);
}

double widest_point(const Path& path) {
    float widest = 1.0f;
    for (const Contour& c : path) {
        for (const PathPoint& p : c.points) widest = std::max(widest, p.width);
    }
    return widest;
}
double widest_point(const std::vector<FlatContour>& lines) {
    double widest = 0;
    for (const FlatContour& line : lines) {
        for (const FlatPoint& p : line.points) widest = std::max(widest, p.width);
    }
    return widest;
}

// 折れ線は、形か細かさが変わったときだけ作り直す。太さを動かしても、2 倍か半分になるまでは同じものを使う。
// reach = 線の芯から、描く所までの距離 (px。点ごとの太さは入れない)
const std::vector<FlatContour>& flat_lines(LineCache& cache, const Path& path, double tolerance, double reach, const Ribbon& ribbon) {
    const LineKey key{tolerance, std::exp2(std::ceil(std::log2(std::max(reach * widest_point(path), 1.0)))), ribbon};
    if (!cache.valid || !(cache.key == key) || !same_path(cache.path, path)) {
        cache.valid = false;
        cache.lines = flatten(path, key.tolerance, key.radius, key.ribbon);
        cache.key = key;
        cache.path = path;
        cache.valid = true;
    }
    return cache.lines;
}

// 今の値で描く線。リピーターの「時間」では、これがコピーごとに変わる
struct Look {
    StrokeStyle style;
    Layout layout;
    Ribbon ribbon;
    double half = 0;  // 太さの半分 (px)
    double wide = 1;  // 太さのモードの、一番太い所の倍率
};
Look read_look(const Values& v) {
    Look l;
    l.style = stroke_style(v);
    l.layout = layout_params(v);
    l.layout.dash = dash_params(v, l.style);
    l.ribbon = ribbon_params(v, l.style.pen);
    l.half = std::max(static_cast<double>(l.style.width), 0.0) * 0.5;
    l.wide = widest(l.layout.width);
    return l;
}

// 部品が、線のまわり reach より外へどれだけはみ出すか (とがった角と四角い端)
double overhang(const Bounds& area, const Bounds& mesh) {
    return std::max({area.left - mesh.left, area.top - mesh.top, mesh.right - area.right, mesh.bottom - area.bottom, 0.0f});
}

// 描くもの全部
struct Drawing {
    StrokeMesh mesh;
    StrokeStyle style;
    std::vector<render::Copy> copies;  // 1 本だけなら空
    bool separate = false;             // コピーごとに形が違う
    Bounds area;                       // 元の線が入る範囲 (トリムする前。画面の X・Y が基準の色で使う)
    Bounds bounds;                     // 全部のコピーが入る範囲
};

Drawing g_drawing;  // 描く間だけ使う (g_render_mutex で守る)

render::Copy gpu_copy(const CopyPlace& p) {
    render::Copy c;
    const double cosine = std::cos(p.angle) * p.scale, sine = std::sin(p.angle) * p.scale;
    c.turn[0] = c.turn[3] = static_cast<float>(cosine);
    c.turn[1] = static_cast<float>(-sine);
    c.turn[2] = static_cast<float>(sine);
    c.move[0] = static_cast<float>(p.x);
    c.move[1] = static_cast<float>(p.y);
    c.opacity = static_cast<float>(p.opacity);
    c.width = static_cast<float>(p.width);
    c.scale = static_cast<float>(p.scale);
    c.hue = static_cast<float>(p.hue / 360.0);
    return c;
}

// d は前に描いたときの物。中身は捨てるが、大きな場所は使い回す
void compose(Drawing& d, LineCache& cache, const LineSource& source, const Look& look, const Repeater& repeater, PastValues& past, double tolerance) {
    d.copies.clear();
    d.separate = false;
    d.bounds = {};
    d.style = look.style;
    const std::vector<CopyPlace> places = place_copies(repeater);
    if (places.size() == 1) {
        const std::vector<FlatContour>& lines = flat_lines(cache, source.line, tolerance, look.half * look.wide, look.ribbon);
        d.mesh = build_mesh(lay_out(lines, look.layout, look.half, tolerance), look.style, tolerance);
        // 画像の範囲は、トリムする前の線の全体。トリムを動かしても、後ろに付けた効果の基準 (画像の中心と大きさ) が揺れない
        d.area = d.bounds = line_bounds(lines, std::max(look.half * look.wide * widest_point(lines), 0.5));
        if (!d.mesh.pieces.empty()) {  // とがった角と四角い端は、はみ出すことがある
            d.bounds = {std::min(d.bounds.left, d.mesh.bounds.left), std::min(d.bounds.top, d.mesh.bounds.top), std::max(d.bounds.right, d.mesh.bounds.right),
                        std::max(d.bounds.bottom, d.mesh.bounds.bottom)};
        }
        return;
    }

    double scale = 1, width = 1, shift = 0;
    for (const CopyPlace& p : places) {
        d.copies.push_back(gpu_copy(p));
        scale = std::max(scale, p.scale);
        width = std::max(width, p.width);
        shift = std::max(shift, std::abs(p.parallel));
        d.separate = d.separate || p.parallel != 0.0 || p.trim != 0.0 || p.time != 0.0;
    }
    // 粒の長さは端の丸みを入れて数えるので、太さが変わると芯の長さも変わる
    d.separate = d.separate || (look.layout.dash.mode != DashMode::None && repeater.width != 1.0);
    const double fine = tolerance / std::min(scale, 16.0);  // 大きくするコピーでも、曲線がカクカクしないように
    const std::vector<FlatContour>& lines = flat_lines(cache, source.line, fine, look.half * look.wide * width + shift, look.ribbon);
    d.area = line_bounds(lines, std::max(look.half * look.wide * widest_point(lines), 0.5));
    bool any = false;
    if (!d.separate) {
        d.style.spread = static_cast<float>(width);
        d.mesh = build_mesh(lay_out(lines, look.layout, look.half, fine), d.style, fine);
        const Hull hull(lines);
        const double reach = std::max(look.half * look.wide * widest_point(lines), 0.5) + (d.mesh.pieces.empty() ? 0.0 : overhang(d.area, d.mesh.bounds));
        for (const CopyPlace& p : places) hull.add_to(d.bounds, any, reach * std::max(p.width, 0.0), p);
        return;
    }

    // 項目の値は、本体に聞くことがあるので、ここで順番に読む
    struct Work {
        Look look;
        SourceValues source;
        bool same = true;  // 形が今と同じなので、今の折れ線を使える
        Bounds bounds;
        bool any = false;
    };
    const SourceValues now = source_values({});
    const float offset = color_offset({});
    std::vector<Work> work(places.size());
    for (std::size_t i = 0; i < places.size(); ++i) {
        const CopyPlace& p = places[i];
        const Values v = past.at(p.time);
        Work& w = work[i];
        w.look = p.time != 0.0 ? read_look(v) : look;
        w.look.layout.trim.offset += p.trim;
        w.look.half *= p.width;
        w.look.style.width *= static_cast<float>(p.width);
        w.source = p.time != 0.0 ? source_values(v) : now;
        w.same = w.source == now && w.look.ribbon == look.ribbon;
        d.copies[i].width = 1;
        d.copies[i].shift = p.time != 0.0 ? color_offset(v) - offset : 0.0f;
    }

    // 形を作る。コピーどうしは関係しないので、手分けする
    const ParallelLines parallel(lines, look.style.join, look.style.miter_limit, fine);
    const Hull whole(lines);
    std::vector<StrokeMesh> meshes(places.size());
    const std::size_t workers = worker_count(places.size());
    share_work(places.size(), workers, [&](std::size_t i) {
        const CopyPlace& p = places[i];
        Work& w = work[i];
        const Look& own = w.look;
        std::vector<FlatContour> moved, shifted;
        const std::vector<FlatContour>* line = &lines;
        if (!w.same) {
            const Path path = source_line(w.source);
            moved = flatten(path, fine, (own.half * own.wide + std::abs(p.parallel)) * widest_point(path), own.ribbon);
            line = &moved;
        }
        if (p.parallel != 0.0) {
            shifted = w.same ? parallel.at(p.parallel) : ParallelLines(moved, own.style.join, own.style.miter_limit, fine).at(p.parallel);
            line = &shifted;
        }
        meshes[i] = build_mesh(lay_out(*line, own.layout, own.half, fine), own.style, fine);
        const double reach = std::max(own.half * own.wide * widest_point(*line), 0.5);
        const double over = meshes[i].pieces.empty() ? 0.0 : overhang(line_bounds(*line, reach), meshes[i].bounds);
        if (line == &lines) whole.add_to(w.bounds, w.any, reach + over, p);
        else Hull(*line).add_to(w.bounds, w.any, reach + over, p);
    });
    merge_meshes(d.mesh, meshes, workers);
    for (const Work& w : work) {
        if (!w.any) continue;
        d.bounds = any ? Bounds{std::min(d.bounds.left, w.bounds.left), std::min(d.bounds.top, w.bounds.top), std::max(d.bounds.right, w.bounds.right),
                                std::max(d.bounds.bottom, w.bounds.bottom)}
                       : w.bounds;
        any = true;
    }
}

bool draw(FILTER_PROC_VIDEO* video, Instance& inst) {
    const auto t0 = std::chrono::steady_clock::now();
    const LineSource source = read_line_source();
    const bool best = use_best_quality();
    const double tolerance = best ? 0.05 : 0.1;
    const Look look = read_look({});
    const StrokeStyle& style = look.style;
    const Layout& layout = look.layout;
    const Ribbon& ribbon = look.ribbon;
    const double half = look.half;
    const Gradient gradient = gradient_params();

    const std::lock_guard lock(g_render_mutex);
    inst.log = log_item.value;
    PastValues past(*video);
    Drawing& drawing = g_drawing;
    compose(drawing, inst.cache, source, look, repeater_params(), past, tolerance);
    const StrokeMesh& mesh = drawing.mesh;
    const Bounds& bounds = drawing.bounds;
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
    params.style = drawing.style;
    params.copies = drawing.copies;
    params.separate = drawing.separate;
    params.ramp = &color_ramp(inst.ramp, gradient);
    params.color = color_look(drawing.area);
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
    int marks = 0;
    if (source.editable && video->anchor && source.path.count > 0) {
        const EditView view{source.path,
                            source.slot,
                            source.origin,
                            {static_cast<float>(center_x), static_cast<float>(center_y)},
                            half,
                            layout.width,
                            ribbon,
                            std::clamp(video->scene->height / 1080.0, 0.25, 8.0),
                            !inst.straight};
        marks = show_path_anchors(video->anchor, view);
    }

    std::wstring warning = source.warning;
    if (past.failed()) warning += L"リピーターの「時間」で、前の時間の値を読めないので、今の値で描きます。";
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
            L"描画 %ls 太さ=%.1f(%ls) ペン=%ls(ねじれ %.1f→%.1f) 端=%ls/%ls 角=%ls(%.2f) トリム=%.2f-%.2f%+.2f 不透明度=%.1f 品質=%ls%ls 画像=%dx%d 実際=%ux%u %ls(%d) 中心=(%d, %d) "
            L"参照=%d アンカー=%d 印=%d 選んだ点=%u/%u 折れ線の点=%zu 部品=%zu MSAA=%d倍×%d タイル=%d/%d メモリ=%.0fMB シェーダ=ビルド時%d個・実行時%d個",
            source.label.c_str(), style.width,
            width_mode_list[static_cast<int>(layout.width.mode)].name, pen_list[static_cast<int>(style.pen)].name, ribbon.start, ribbon.end,
            cap_list[static_cast<int>(style.start)].name, cap_list[static_cast<int>(style.end)].name, join_list[static_cast<int>(style.join)].name,
            style.miter_limit, trim_start_item.value, trim_end_item.value, trim_offset_item.value, opacity_item.value,
            quality_list[std::clamp(quality_item.value, 0, 2)].name, best ? L"(最高)" : L"(プレビュー)", canvas.width, canvas.height, desc.Width, desc.Height,
            format_name(desc.Format), static_cast<int>(desc.Format), center_x, center_y, video->scene->is_reference_frame() ? 1 : 0,
            video->anchor ? 1 : 0, marks, source.is_shape ? 0 : std::min(source.path.selected + 1, source.path.count),
            source.is_shape ? 0 : source.path.count, mesh.nodes.size(), mesh.pieces.size(), report.samples, params.scale * params.scale, report.drawn_tiles,
            report.tiles, static_cast<double>(report.memory) / 1048576.0, shaders.loaded, shaders.compiled) + repeat_label();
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
    nullptr,  // 項目の並びは media_object_table() が入れる
    func_proc_video,
    nullptr,
    func_create,
    func_destroy,
};

}  // namespace

FILTER_PLUGIN_TABLE* media_object_table() {
    table.items = item_table();
    return &table;
}

void media_object_set_edit(EDIT_HANDLE* edit) { g_edit = edit; }

void media_object_shutdown() {
    const std::lock_guard lock(g_render_mutex);
    g_renderer.reset();
}

}  // namespace stroke::host
