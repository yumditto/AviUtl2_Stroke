#include "media_object.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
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
    static LookItems items;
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

bool draw(FILTER_PROC_VIDEO* video, Instance& inst) {
    const auto t0 = std::chrono::steady_clock::now();
    const LookItems& items = look_items();
    const LineSource source = read_line_source(*video, inst.sources);
    const bool best = items.best_quality();
    const double tolerance = best ? 0.05 : 0.1;
    const Look look = items.read({});
    const Gradient gradient = items.gradient();

    RenderGate gate;
    inst.log = items.log_item.value;
    PastValues past(*video);
    Drawing& drawing = gate.drawing();
    compose(drawing, inst.cache, {source.line, &inst.sources}, items, look, past, tolerance);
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

    render::DrawParams params = draw_params(drawing, items, color_ramp(inst.ramp, gradient), best);
    // 頼んだ大きさと違う画像が来ても、中心は合わせる
    params.origin_x = static_cast<float>(desc.Width) * 0.5f - static_cast<float>(center_x);
    params.origin_y = static_cast<float>(desc.Height) * 0.5f - static_cast<float>(center_y);
    render::DrawReport report;
    std::wstring error;
    const bool ok = gate.renderer().draw(target, params, report, error);

    // 壊れたデータ・新しい版のデータは書き換えない (つかめるようにしない)
    int marks = 0;
    if (source.editable && video->anchor && source.path.count > 0) {
        const EditView view{source.path,
                            source.slot,
                            source.origin,
                            {static_cast<float>(center_x), static_cast<float>(center_y)},
                            look.half,
                            look.layout.width,
                            look.ribbon,
                            std::clamp(video->scene->height / 1080.0, 0.25, 8.0),
                            !inst.straight};
        marks = show_path_anchors(video->anchor, view);
    }

    std::wstring warning = source.warning;
    if (past.failed()) warning += L"リピーターの「時間」で、前の時間の値を読めないので、今の値で描きます。";
    if (canvas.cropped) warning += format(L"線が大きすぎるので、中心のまわり %dx%d px だけを描きます。", canvas.width, canvas.height);
    if (!report.note.empty()) warning += report.note + L"。";
    if (!ok) warning += format(L"描けません (画像 %dx%d): ", canvas.width, canvas.height) + error;
    show_warning(inst, warning);
    if (inst.log) {
        log_colors(inst, items, gradient);
        const std::uint32_t points = source.editable ? source.path.count : 0;
        const std::wstring now = L"描画 " + source.label + L" " + items.label(look) +
                                 format(L" 画像=%dx%d 中心=(%d, %d) 参照=%d アンカー=%d 印=%d 選んだ点=%u/%u", canvas.width, canvas.height, center_x, center_y,
                                        video->scene->is_reference_frame() ? 1 : 0, video->anchor ? 1 : 0, marks,
                                        std::min(source.path.selected + 1, points), points) +
                                 draw_label(drawing, params, report, desc) + items.repeat.label();
        std::wstring extra = format(L" フレーム=%d", video->object->frame);
        if (source.read_ms > 0.0) extra += format(L" 軌跡を読む時間=%.2fms", source.read_ms);
        log_drawing(inst, now, extra, t0, report);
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
