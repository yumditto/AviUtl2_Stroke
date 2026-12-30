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
#include "stroke/color.hpp"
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
auto opacity_item = FILTER_ITEM_TRACK(L"不透明度", 100.0, 0.0, 100.0, 0.1);

auto group_color = FILTER_ITEM_GROUP(L"色");
auto color_item = FILTER_ITEM_COLOR(L"色", 0xffffff);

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
};

void* items[] = {
    &group_source, &source_item, &shape_item, &shape_width_item, &shape_height_item, &sides_item, &corner_item, &inner_item,
    &start_angle_item, &sweep_angle_item, &waves_item,                                                                 //
    &group_line, &width_item, &start_cap_item, &end_cap_item, &join_item, &miter_limit_item, &opacity_item,            //
    &group_color, &color_item,                                                                                         //
    &group_draw, &quality_item, &log_item,                                                                             //
    &path_item,                                                                                                        //
    // 隠す条件は最後に置く (昔の本体に、これより後ろの項目の値が渡らない不具合があった)
    &hides[0], &hides[1], &hides[2], &hides[3], &hides[4], &hides[5], &hides[6], &hides[7], &hides[8], &hides[9], &hides[10],
    &hides[11], &hides[12], &hides[13], &hides[14], &hides[15], &hides[16], &hides[17], &hides[18], nullptr,
};
static_assert(std::size(hides) == 19);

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
    s.start = static_cast<Cap>(std::clamp(start_cap_item.value, 0, 2));
    s.end = static_cast<Cap>(std::clamp(end_cap_item.value, 0, 2));
    s.join = static_cast<Join>(std::clamp(join_item.value, 0, 2));
    s.miter_limit = static_cast<float>(miter_limit_item.value);
    return s;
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
    const auto c = color_item.value;

    const std::lock_guard lock(g_render_mutex);
    inst.log = log_item.value;
    LineKey key;
    key.is_shape = is_shape;
    if (is_shape) key.shape = shape_params();
    key.tolerance = tolerance;
    const StrokeMesh mesh = build_mesh(flat_lines(inst.cache, key, path, style.width), style, tolerance);

    Canvas canvas = fit_canvas(mesh.bounds, kMargin, kMaxCanvas);
    if (static_cast<std::int64_t>(canvas.width) * canvas.height > static_cast<std::int64_t>(kMaxCanvasBoth) * kMaxCanvasBoth) {
        canvas = fit_canvas(mesh.bounds, kMargin, kMaxCanvasBoth);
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
    params.color = linear_color(c.r, c.g, c.b);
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
            L"描画 %ls 太さ=%.1f 端=%ls/%ls 角=%ls(%.2f) 不透明度=%.1f 品質=%ls%ls 画像=%dx%d 実際=%ux%u %ls(%d) 中心=(%d, %d) "
            L"参照=%d アンカー=%d 折れ線の点=%zu 部品=%zu MSAA=%d倍×%d タイル=%d/%d メモリ=%.0fMB シェーダ=ビルド時%d個・実行時%d個",
            is_shape ? shape_list[static_cast<int>(key.shape.kind)].name : L"パス", style.width, cap_list[static_cast<int>(style.start)].name,
            cap_list[static_cast<int>(style.end)].name, join_list[static_cast<int>(style.join)].name, style.miter_limit, opacity_item.value,
            quality_list[std::clamp(quality_item.value, 0, 2)].name, best ? L"(最高)" : L"(プレビュー)", canvas.width, canvas.height, desc.Width,
            desc.Height, format_name(desc.Format), static_cast<int>(desc.Format), center_x, center_y, video->scene->is_reference_frame() ? 1 : 0,
            video->anchor ? 1 : 0, mesh.nodes.size(), mesh.pieces.size(), report.samples, params.scale * params.scale, report.drawn_tiles,
            report.tiles, static_cast<double>(report.memory) / 1048576.0, shaders.loaded, shaders.compiled);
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
