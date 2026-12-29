#include "media_object.hpp"

#include <algorithm>
#include <chrono>
#include <mutex>

#include "anchors.hpp"
#include "instance.hpp"
#include "log.hpp"
#include "product.hpp"
#include "shader_code.hpp"
#include "stroke/canvas.hpp"
#include "stroke/color.hpp"
#include "stroke/path_data.hpp"
#include "stroke_renderer.hpp"

namespace stroke::host {

namespace {

// 縁のにじみの分の余白
constexpr float kMargin = 1.0f;
// 画像の 1 辺の上限 (仮。確かめることの 3 の結果で決める)
constexpr int kMaxCanvas = 8192;

// 画像の置き方 (確かめることの 2)
enum class Placement : int { Center = 0, Position = 1, Symmetric = 2 };

// --- 項目。名前はプロジェクトに保存されるキーになる (docs/PROJECT.md 6.1) ---
auto group_line = FILTER_ITEM_GROUP(L"線");
auto width_item = FILTER_ITEM_TRACK(L"太さ", 20.0, 0.0, 2000.0, 0.1, nullptr, 0.25);
auto group_color = FILTER_ITEM_GROUP(L"色");
auto color_item = FILTER_ITEM_COLOR(L"色", 0xffffff);
auto group_draw = FILTER_ITEM_GROUP(L"描画", false);
auto log_item = FILTER_ITEM_CHECK(L"ログ出力", false);
// 「検証」は S0 の確認のためだけの項目。確認が済んだら消す
auto group_check = FILTER_ITEM_GROUP(L"検証", false);
FILTER_ITEM_SELECT::ITEM placement_list[] = {
    {L"中心で合わせる", static_cast<int>(Placement::Center)},
    {L"座標で合わせる", static_cast<int>(Placement::Position)},
    {L"左右対称の画像", static_cast<int>(Placement::Symmetric)},
    {nullptr, 0},
};
auto placement_item = FILTER_ITEM_SELECT(L"検証::合わせ方", static_cast<int>(Placement::Center), placement_list);
auto image_width_item = FILTER_ITEM_TRACK(L"検証::画像の幅", 0.0, 0.0, 20000.0, 1.0, L"自動");
auto brightness_item = FILTER_ITEM_TRACK(L"検証::明るさ", 1.0, 0.0, 16.0, 0.01);
FILTER_ITEM_DATA<PathData> path_item = {L"形1"};

void* items[] = {
    &group_line,  &width_item,                                           //
    &group_color, &color_item,                                           //
    &group_draw,  &log_item,                                             //
    &group_check, &placement_item, &image_width_item, &brightness_item,  //
    &path_item,   nullptr,
};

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

bool draw(FILTER_PROC_VIDEO* video, Instance& inst) {
    const auto t0 = std::chrono::steady_clock::now();
    inst.log = log_item.value;

    PathData path;
    const PathProblem problem = load_path_data(path_item.value, static_cast<std::size_t>(std::max(path_item.size, 0)), path);

    // 線の両端。点が 1 個なら丸い点、0 個なら何も描かない
    const PathPoint p0 = path.count > 0 ? path.points[0] : PathPoint{};
    const PathPoint p1 = path.count > 1 ? path.points[1] : p0;
    const float width = path.count > 0 ? static_cast<float>(width_item.value) : 0.0f;

    const auto placement = static_cast<Placement>(placement_item.value);
    const Bounds bounds = segment_bounds(p0.x, p0.y, p1.x, p1.y, std::max(width, 1.0f) * 0.5f);
    const Canvas canvas = placement == Placement::Symmetric ? fit_canvas_centered(bounds, kMargin, kMaxCanvas)
                                                            : fit_canvas(bounds, kMargin, kMaxCanvas);
    const int center_x = canvas.center_x(), center_y = canvas.center_y();
    const int forced = static_cast<int>(image_width_item.value);
    const int want_width = forced > 0 ? forced : canvas.width;

    video->set_image_data(nullptr, want_width, canvas.height);
    ID3D11Texture2D* target = video->get_image_texture2d();
    D3D11_TEXTURE2D_DESC desc{};
    if (target) target->GetDesc(&desc);

    // 画像の中心が線の範囲の中心に来るように置く。cx・cy は「画像の中心から見た、オブジェクトの原点の場所」なので符号が逆になる
    // 自分が最初に画像を作る (メディアオブジェクト) ので、前の値 (0 のはず) には足さない
    const OBJECT_IMAGE_PARAM before = *video->param;
    if (placement == Placement::Position) {
        video->param->x = static_cast<float>(center_x);
        video->param->y = static_cast<float>(center_y);
    } else {
        video->param->cx = -static_cast<float>(center_x);
        video->param->cy = -static_cast<float>(center_y);
    }

    render::LineParams line;
    // 頼んだ大きさと違う画像が来ても、中心は合わせる
    const float origin_x = static_cast<float>(desc.Width) * 0.5f - static_cast<float>(center_x);
    const float origin_y = static_cast<float>(desc.Height) * 0.5f - static_cast<float>(center_y);
    line.x0 = p0.x + origin_x;
    line.y0 = p0.y + origin_y;
    line.x1 = p1.x + origin_x;
    line.y1 = p1.y + origin_y;
    line.width = width;
    const auto c = color_item.value;
    line.color = display_color(c.r, c.g, c.b, static_cast<float>(brightness_item.value));

    std::wstring error;
    bool ok = false;
    render::ShaderCodeStatus shaders;
    {
        const std::lock_guard lock(g_render_mutex);
        ok = g_renderer.draw_line(target, line, error);
        if (inst.log) shaders = render::shader_code_status();
    }

    // 壊れたデータ・新しい版のデータは書き換えない (つかめるようにしない)
    if (problem == PathProblem::None) {
        show_path_anchors(video->anchor, path, {static_cast<float>(center_x), static_cast<float>(center_y)}, path_item);
    }

    std::wstring warning;
    if (problem != PathProblem::None) warning += format(L"「形1」を読めないので、初めの形で描きます: %ls。", problem_text(problem));
    if (canvas.cropped) warning += format(L"線が長すぎるので、中心のまわり %d px だけを描きます。", kMaxCanvas);
    if (!ok) warning += format(L"描けません (画像 %dx%d): ", want_width, canvas.height) + error;
    if (warning.empty()) {
        inst.last_warning.clear();
    } else {
        warn_once(inst, warning);
    }
    if (inst.log) {
        const std::wstring now =
            format(L"描画 点1=(%.1f, %.1f) 点2=(%.1f, %.1f) 太さ=%.1f 明るさ=%.2f 合わせ方=%d 画像=%dx%d 実際=%ux%u %ls(%d) "
                   L"中心=(%d, %d) 前の値 x=%.1f y=%.1f cx=%.1f cy=%.1f 参照=%d アンカー=%d シェーダ=ビルド時%d個・実行時%d個",
                   p0.x, p0.y, p1.x, p1.y, width, brightness_item.value, placement_item.value, want_width,
                   canvas.height, desc.Width, desc.Height, format_name(desc.Format), static_cast<int>(desc.Format), center_x, center_y,
                   before.x, before.y, before.cx, before.cy, video->scene->is_reference_frame() ? 1 : 0, video->anchor ? 1 : 0,
                   shaders.loaded, shaders.compiled);
        if (now != inst.last_line) {  // 何も変わっていなければ出さない
            inst.last_line = now;
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            log_info(now + format(L" フレーム=%d CPU=%.2fms", video->object->frame, ms));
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

void media_object_shutdown() {
    const std::lock_guard lock(g_render_mutex);
    g_renderer.reset();
}

}  // namespace stroke::host
