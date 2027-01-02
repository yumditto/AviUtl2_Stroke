#include "media_object.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <vector>

#include "anchors.hpp"
#include "drawing.hpp"
#include "instance.hpp"
#include "log.hpp"
#include "look_items.hpp"
#include "product.hpp"
#include "shader_code.hpp"
#include "source_items.hpp"
#include "stroke/canvas.hpp"
#include "values.hpp"

namespace stroke::host {

namespace {

LookItems& look_items() {
    static LookItems items(true);
    return items;
}

// 項目の並び。初めて使うときに作る
void** item_table() {
    static std::vector<void*> items = [] {
        std::vector<void*> v;
        add_source_items(v);
        look_items().add_to(v);
        add_source_data(v);
        // 隠す条件は最後に置く (昔の本体に、これより後ろの項目の値が渡らない不具合があった)
        add_source_hides(v);
        look_items().add_hides(v);
        v.push_back(nullptr);
        return v;
    }();
    return items.data();
}

// 1 回の描画の結果
struct Shot {
    bool ok = false;
    bool placed = false;  // 本体の 3D 空間に置いた (画像は、もう本体に描かせてある)
    int width = 0, height = 0;
    int center_x = 0, center_y = 0;  // 画像の中心の、オブジェクトの原点から見た場所
    bool cropped = false;
    D3D11_TEXTURE2D_DESC target{};
    render::DrawParams params;
    render::DrawReport report;
    std::wstring error;
};

// オブジェクトの画像に描く。(left, top) = 画像の左上の、drawing の座標での場所
void draw_picture(FILTER_PROC_VIDEO& video, RenderGate& gate, float left, float top, Shot& shot) {
    video.set_image_data(nullptr, shot.width, shot.height);
    ID3D11Texture2D* const target = video.get_image_texture2d();
    if (target) target->GetDesc(&shot.target);
    // 頼んだ大きさと違う画像が来ても、中心は合わせる
    shot.params.origin_x = (static_cast<float>(shot.target.Width) - static_cast<float>(shot.width)) * 0.5f - left;
    shot.params.origin_y = (static_cast<float>(shot.target.Height) - static_cast<float>(shot.height)) * 0.5f - top;
    shot.ok = gate.renderer().draw(target, shot.params, shot.report, shot.error);
}

// 平らな画像として、本体に渡す
void draw_flat(FILTER_PROC_VIDEO& video, RenderGate& gate, Shot& shot) {
    const Bounds& bounds = gate.drawing().bounds;
    Canvas canvas = fit_canvas(bounds, kMargin, kMaxCanvas);
    if (static_cast<std::int64_t>(canvas.width) * canvas.height > static_cast<std::int64_t>(kMaxCanvasBoth) * kMaxCanvasBoth) {
        canvas = fit_canvas(bounds, kMargin, kMaxCanvasBoth);
    }
    shot.width = canvas.width;
    shot.height = canvas.height;
    shot.center_x = canvas.center_x();
    shot.center_y = canvas.center_y();
    shot.cropped = canvas.cropped;
    draw_picture(video, gate, static_cast<float>(canvas.left), static_cast<float>(canvas.top), shot);
    // 画像の中心が線の範囲の中心に来るように置く。cx・cy は「画像の中心から見た、オブジェクトの原点の場所」なので符号が逆になる
    // 自分が最初に画像を作る (メディアオブジェクト) ので、前の値 (0 のはず) には足さない
    video.param->cx = -static_cast<float>(shot.center_x);
    video.param->cy = -static_cast<float>(shot.center_y);
}

// 本体の 3D 空間に置く (docs/s6-3d.md)
void draw_placed(FILTER_PROC_VIDEO& video, RenderGate& gate, Shot& shot) {
    const Drawing& drawing = gate.drawing();
    const ScreenArea area = gate.placer().picture(drawing.bounds);
    shot.width = area.width;
    shot.height = area.height;
    shot.placed = shot.params.depth = true;
    draw_picture(video, gate, static_cast<float>(area.left), static_cast<float>(area.top), shot);
    if (!shot.ok) return;
    // 本体のアンカー枠は、オブジェクトの原点が真ん中になる
    const Bounds& line = drawing.area;
    const auto side = [](float a, float b) { return static_cast<int>(std::clamp(std::ceil(std::max(std::abs(a), std::abs(b)) * 2.0f), 0.0f, 16384.0f)); };
    video.set_default_anchor(side(line.left, line.right), side(line.top, line.bottom));
    shot.ok = gate.placer().place(video, gate.renderer(), drawing.space, area, shot.error);
}

bool draw(FILTER_PROC_VIDEO* video, Instance& inst) {
    const auto t0 = std::chrono::steady_clock::now();
    const LookItems& items = look_items();
    const LineSource source = read_line_source(*video, inst.sources);
    const bool best = items.best_quality();
    const double tolerance = best ? 0.05 : 0.1;
    PastValues past(*video);
    const Look look = items.read(past.now());
    const Gradient gradient = items.gradient(past.now());

    RenderGate gate;
    inst.log = items.log_item.value;
    Drawing& drawing = gate.drawing();
    std::wstring warning = source.warning, space_error;
    const LineInput input{source.line, &inst.sources, 0.0, mark_svg(inst, items, warning)};
    const auto placement = static_cast<Placement>(std::clamp(items.space.placement_item.value, 0, 2));
    const bool in_space = placement == Placement::On || needs_space(source.line, items, look, past.now());
    bool placed = false;
    if (!in_space) {
        compose(drawing, inst.cache, input, items, look, past, tolerance);
    } else {
        if (placement != Placement::Off) {
            placed = gate.placer().open(*video, inst.log, space_error);
            if (!placed) warning += L"「3D配置」ができないので、正面から見た平らな画像にします (" + space_error + L")。";
        }
        const Bounds screen = placed ? gate.placer().screen() : Bounds{};
        compose_space(drawing, inst.cache, input, items, look, gradient, past, tolerance, placed ? gate.placer().view() : View{}, placed ? &screen : nullptr);
    }
    Shot shot;
    shot.params = draw_params(drawing, items, past.now(), inst, gradient, best);
    if (placed) draw_placed(*video, gate, shot);
    else draw_flat(*video, gate, shot);

    // 壊れたデータ・新しい版のデータは書き換えない (つかめるようにしない)
    int marks = 0;
    if (source.editable && video->anchor && source.path.count > 0) {
        const EditView view{source.path,
                            source.slot,
                            source.origin,
                            {static_cast<float>(shot.center_x), static_cast<float>(shot.center_y)},
                            look.half,
                            look.layout.width,
                            look.ribbon,
                            std::clamp(video->scene->height / 1080.0, 0.25, 8.0),
                            !inst.straight,
                            in_space && placement != Placement::Off,
                            placed ? std::optional(gate.placer().view().place(0, 0, 0)) : std::nullopt};
        marks = show_path_anchors(video->anchor, view);
    }

    if (past.failed()) warning += L"リピーターの「時間」で、前の時間の値を読めないので、今の値で描きます。";
    if (shot.cropped) warning += format(L"線が大きすぎるので、中心のまわり %dx%d px だけを描きます。", shot.width, shot.height);
    if (!shot.report.note.empty()) warning += shot.report.note + L"。";
    if (!shot.ok) warning += format(L"描けません (画像 %dx%d): ", shot.width, shot.height) + shot.error;
    show_warning(inst, warning);
    if (inst.log) {
        log_colors(inst, items, gradient);
        const std::uint32_t points = source.editable ? source.path.count : 0;
        const std::wstring now = L"描画 " + source.label + L" " + items.label(look) +
                                 format(L" 画像=%dx%d 中心=(%d, %d) 参照=%d アンカー=%d 印=%d 選んだ点=%u/%u", shot.width, shot.height, shot.center_x, shot.center_y,
                                        video->scene->is_reference_frame() ? 1 : 0, video->anchor ? 1 : 0, marks,
                                        std::min(source.path.selected + 1, points), points) +
                                 draw_label(drawing, shot.params, shot.report, shot.target) + items.repeat.label();
        std::wstring extra = format(L" フレーム=%d", video->object->frame);
        if (source.read_ms > 0.0) extra += format(L" 軌跡を読む時間=%.2fms", source.read_ms);
        if (in_space) extra += format(L" 形=%.2fms 並べ=%.2fms", drawing.shape_ms, drawing.sort_ms);
        if (placed) extra += gate.placer().times();
        if (placed) log_space(inst, gate.placer().label());
        log_drawing(inst, now, extra, t0, shot.report);
    }
    // 3D 空間に置いたときは、もう本体に描かせてあるので、本体には描かせない
    return shot.ok && !shot.placed;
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

FILTER_PLUGIN_TABLE table = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT | FILTER_PLUGIN_TABLE::FLAG_USERDATA,
    kMediaObjectName,
    nullptr,  // ラベルは本体の既定
    kVersionText,
    nullptr,  // 項目の並びは media_object_table() が入れる
    func_proc_video,
    nullptr,
    create_instance,
    destroy_instance,
};

}  // namespace

FILTER_PLUGIN_TABLE* media_object_table() {
    table.items = item_table();
    return &table;
}

}  // namespace stroke::host
