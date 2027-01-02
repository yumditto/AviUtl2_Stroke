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
    std::vector<render::DrawParams> params;  // 重ねる時間ごと
    render::DrawReport report;
    std::wstring error;
};

// オブジェクトの画像に描く。(left, top) = 画像の左上の、drawing の座標での場所
void draw_picture(FILTER_PROC_VIDEO& video, RenderGate& gate, float left, float top, Shot& shot) {
    video.set_image_data(nullptr, shot.width, shot.height);
    ID3D11Texture2D* const target = video.get_image_texture2d();
    if (target) target->GetDesc(&shot.target);
    for (render::DrawParams& p : shot.params) {
        // 頼んだ大きさと違う画像が来ても、中心は合わせる
        p.origin_x = (static_cast<float>(shot.target.Width) - static_cast<float>(shot.width)) * 0.5f - left;
        p.origin_y = (static_cast<float>(shot.target.Height) - static_cast<float>(shot.height)) * 0.5f - top;
    }
    shot.ok = gate.renderer().draw(target, shot.params, shot.report, shot.error);
}

// 平らな画像として、本体に渡す
void draw_flat(FILTER_PROC_VIDEO& video, RenderGate& gate, const std::vector<Drawing>& drawings, Shot& shot) {
    const Bounds bounds = bounds_of(drawings, &Drawing::bounds);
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
void draw_placed(FILTER_PROC_VIDEO& video, RenderGate& gate, std::vector<Drawing>& drawings, Shot& shot) {
    const ScreenArea area = gate.placer().picture(bounds_of(drawings, &Drawing::bounds));
    shot.width = area.width;
    shot.height = area.height;
    shot.placed = true;
    for (render::DrawParams& p : shot.params) p.depth = true;
    // 重ねる絵の奥行きを、1 枚の絵で比べられるようにする
    bool any = false;
    float front = 0;
    for (const Drawing& d : drawings) {
        if (d.space.pieces.empty()) continue;
        front = any ? std::min(front, d.space.front_w) : d.space.front_w;
        any = true;
    }
    for (Drawing& d : drawings) d.space.front_w = front;
    draw_picture(video, gate, static_cast<float>(area.left), static_cast<float>(area.top), shot);
    if (!shot.ok) return;
    // 本体のアンカー枠は、オブジェクトの原点が真ん中になる
    const Bounds line = bounds_of(drawings, &Drawing::area);
    const auto side = [](float a, float b) { return static_cast<int>(std::clamp(std::ceil(std::max(std::abs(a), std::abs(b)) * 2.0f), 0.0f, 16384.0f)); };
    video.set_default_anchor(side(line.left, line.right), side(line.top, line.bottom));
    if (any) shot.ok = gate.placer().place(video, gate.renderer(), front, area, shot.error);
}

// 重ねる時間 1 つ分の線。モーションブラーを使わなければ、今の 1 つだけ
struct Moment {
    double time = 0;  // 今から何フレーム後か
    Look look;
    Gradient gradient;
    Path line;
    std::shared_ptr<const Path> trail;
};

// 今の線の、まわりの時間のもの。どの時間でも同じ絵になるなら空
std::vector<Moment> moments_around(const FILTER_PROC_VIDEO& video, SourceCache& sources, const LookItems& items, PastValues& past, bool best, std::wstring& warning) {
    const std::vector<double> times = items.blur_times(best);
    if (times.size() < 2) return {};
    if (!past.readable()) {
        warning += L"本体が古いので、「モーションブラー」を使えません。";
        return {};
    }
    const std::shared_ptr<const Path> now = sources.trail;
    const std::vector<std::shared_ptr<const Path>> trails = trails_around(video, times);
    const bool trail_moves = std::any_of(trails.begin(), trails.end(), [&](const auto& t) { return !same_path(*t, *trails.front()); });
    if (!trail_moves && !anything_moves(item_table(), items, past, times)) return {};
    std::vector<Moment> out;
    for (std::size_t i = 0; i < times.size(); ++i) {
        past.move_to(times[i]);
        if (!trails.empty()) sources.trail = trails[i];
        out.push_back({times[i], items.read(past.now()), items.gradient(past.now()), source_line(source_values(past.now(), sources)), sources.trail});
    }
    sources.trail = now;
    past.move_to(0.0);
    return out;
}

bool draw(FILTER_PROC_VIDEO* video, Instance& inst) {
    const auto t0 = std::chrono::steady_clock::now();
    std::wstring brush_warning;
    look_items().brush.load(*video, brush_warning);
    const LookItems& items = look_items();
    const LineSource source = read_line_source(*video, inst.sources);
    const bool best = items.best_quality();
    const double tolerance = best ? 0.05 : 0.1;
    PastValues past(*video);
    const Look look = items.read(past.now());
    const Gradient gradient = items.gradient(past.now());
    std::wstring warning = source.warning + brush_warning, space_error;
    std::vector<Moment> moments = moments_around(*video, inst.sources, items, past, best, warning);
    if (moments.empty()) moments.push_back({0.0, look, gradient, source.line, inst.sources.trail});

    RenderGate gate;
    inst.log = items.log_item.value;
    std::vector<Drawing>& drawings = gate.drawings(moments.size());
    const SvgLines* const mark = mark_svg(inst, items, warning);
    const auto placement = static_cast<Placement>(std::clamp(items.space.placement_item.value, 0, 2));
    const auto at = [&](const Moment& m) {
        past.move_to(m.time);
        return past.now();
    };
    const bool in_space = placement == Placement::On || std::any_of(moments.begin(), moments.end(), [&](const Moment& m) { return needs_space(m.line, items, m.look, at(m)); });
    bool placed = false;
    if (in_space && placement != Placement::Off) {
        placed = gate.placer().open(*video, inst.log, space_error);
        if (!placed) warning += L"「3D配置」ができないので、正面から見た平らな画像にします (" + space_error + L")。";
    }
    const Bounds screen = placed ? gate.placer().screen() : Bounds{};
    Shot shot;
    const std::shared_ptr<const Path> trail = inst.sources.trail;
    for (std::size_t i = 0; i < moments.size(); ++i) {
        const Moment& m = moments[i];
        past.move_to(m.time);
        inst.sources.trail = m.trail;
        const LineInput input{m.line, &inst.sources, 0.0, mark};
        if (!in_space && !m.look.style.brush) compose(drawings[i], inst.cache, input, items, m.look, past, tolerance);
        else compose_space(drawings[i], inst.cache, input, items, m.look, m.gradient, past, tolerance, placed ? gate.placer().view() : View{}, placed ? &screen : nullptr);
        shot.params.push_back(draw_params(drawings[i], items, past.now(), inst, m.gradient, best, i));
        if (moments.size() > 1) shot.params.back().opaque = false;  // 動いた所は透ける
    }
    inst.sources.trail = trail;
    if (placed) draw_placed(*video, gate, drawings, shot);
    else draw_flat(*video, gate, drawings, shot);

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

    if (past.failed()) warning += L"リピーターの「時間」か「モーションブラー」で、ほかの時間の値を読めないので、今の値で描きます。";
    if (shot.cropped) warning += format(L"線が大きすぎるので、中心のまわり %dx%d px だけを描きます。", shot.width, shot.height);
    if (!shot.report.note.empty()) warning += shot.report.note + L"。";
    if (!shot.ok) warning += format(L"描けません (画像 %dx%d): ", shot.width, shot.height) + shot.error;
    show_warning(inst, warning);
    if (inst.log) {
        log_colors(inst, items, gradient);
        const Drawing& drawing = drawings[drawings.size() / 2];  // モーションブラーでは、今に近いもの
        const std::uint32_t points = source.editable ? source.path.count : 0;
        const std::wstring now = L"描画 " + source.label + L" " + items.label(look) +
                                 format(L" 画像=%dx%d 中心=(%d, %d) 参照=%d アンカー=%d 印=%d 選んだ点=%u/%u", shot.width, shot.height, shot.center_x, shot.center_y,
                                        video->scene->is_reference_frame() ? 1 : 0, video->anchor ? 1 : 0, marks,
                                        std::min(source.path.selected + 1, points), points) +
                                 draw_label(drawing, shot.params.front(), shot.report, shot.target) + items.repeat.label();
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
