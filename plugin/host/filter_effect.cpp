#include "filter_effect.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>

#include "drawing.hpp"
#include "instance.hpp"
#include "log.hpp"
#include "look_items.hpp"
#include "product.hpp"
#include "stroke/image_outline.hpp"
#include "values.hpp"

namespace stroke::host {

namespace {

// --- 項目。名前と選択肢の番号はプロジェクトに保存されるキーになる (docs/PROJECT.md 6.1)。線の見た目の項目は look_items.hpp ---
enum class Compose : int { Alone = 0, Over = 1, Under = 2, Inside = 3 };
auto group_compose = FILTER_ITEM_GROUP(L"合成");
FILTER_ITEM_SELECT::ITEM compose_list[] = {{L"線だけ", static_cast<int>(Compose::Alone)},
                                           {L"線を上に", static_cast<int>(Compose::Over)},
                                           {L"線を下に", static_cast<int>(Compose::Under)},
                                           {L"内側だけ", static_cast<int>(Compose::Inside)},
                                           {nullptr, 0}};
auto compose_item = FILTER_ITEM_SELECT(L"合成", static_cast<int>(Compose::Alone), compose_list);
auto position_item = FILTER_ITEM_TRACK(L"位置", 0.0, -100.0, 100.0, 0.1);  // 100 = 線の全部が輪郭の外側
auto threshold_item = FILTER_ITEM_TRACK(L"しきい値", 50.0, 0.0, 100.0, 0.1);
auto smooth_item = FILTER_ITEM_TRACK(L"なめらかさ", 1.0, 0.0, 50.0, 0.1, nullptr, 0.2);

LookItems& look_items() {
    static LookItems items = [] {
        LookItems i(false);
        i.width_item.value = 6.0;
        return i;
    }();
    return items;
}

void** item_table() {
    static std::vector<void*> items = [] {
        std::vector<void*> v{&group_compose, &compose_item, &position_item, &threshold_item, &smooth_item};
        look_items().add_to(v);
        look_items().add_hides(v);
        v.push_back(nullptr);
        return v;
    }();
    return items.data();
}

render::Blend blend_of(Compose c) {
    switch (c) {
        case Compose::Over: return render::Blend::Over;
        case Compose::Under: return render::Blend::Under;
        case Compose::Inside: return render::Blend::Inside;
        case Compose::Alone: break;
    }
    return render::Blend::Alone;
}

// 画像の中身が前と同じかを見分ける値
std::uint64_t hash_of(const std::vector<std::uint8_t>& data) {
    std::uint64_t h = 0x9E3779B97F4A7C15ull;
    const auto mix = [&](std::uint64_t v) {
        h = (h ^ v) * 0xD6E8FEB86659FD93ull;
        h ^= h >> 32;
    };
    std::size_t i = 0;
    for (; i + 8 <= data.size(); i += 8) {
        std::uint64_t v;
        std::memcpy(&v, data.data() + i, 8);
        mix(v);
    }
    for (; i < data.size(); ++i) mix(data[i]);
    return h;
}

const ImageOutline& outline_of(OutlineCache& c, const std::vector<std::uint8_t>& alpha, int width, int height, const OutlineLook& look) {
    const std::uint64_t hash = hash_of(alpha);
    if (!c.valid || c.hash != hash || c.width != width || c.height != height || !(c.look == look)) {
        c.valid = false;
        c.outline = trace_image({width, height, static_cast<std::size_t>(width), alpha.data()}, look);
        c.hash = hash;
        c.width = width;
        c.height = height;
        c.look = look;
        c.valid = true;
    }
    return c.outline;
}

double ms_since(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(); }

bool draw(FILTER_PROC_VIDEO* video, Instance& inst) {
    const auto t0 = std::chrono::steady_clock::now();
    ID3D11Texture2D* const image = video->get_image_texture2d();
    if (!image) return true;  // 画像の無いオブジェクト
    D3D11_TEXTURE2D_DESC desc{};
    image->GetDesc(&desc);
    const int width = std::clamp(video->object->width, 1, static_cast<int>(desc.Width)), height = std::clamp(video->object->height, 1, static_cast<int>(desc.Height));

    std::wstring warning;
    look_items().brush.load(*video, warning);
    const LookItems& items = look_items();
    const bool best = items.best_quality();
    const double tolerance = best ? 0.05 : 0.1;
    PastValues past(*video);
    const Look look = items.read(past.now());
    std::vector<double> times = items.blur_times(best);
    if (times.size() > 1 && !past.readable()) warning += L"本体が古いので、「モーションブラー」を使えません。";
    if (!past.readable() || !anything_moves(item_table(), items, past, times)) times = {0.0};
    const auto compose_mode = static_cast<Compose>(std::clamp(compose_item.value, 0, 3));

    RenderGate gate;
    inst.log = items.log_item.value;
    std::wstring error;
    if (!gate.renderer().capture(image, width, height, gate.alpha(), error)) {
        show_warning(inst, error + L"。元の画像のまま出します。");
        return true;
    }
    const double read_ms = ms_since(t0);
    const auto outline_at = [&](const Values& v) -> const ImageOutline& {
        return outline_of(inst.outline, gate.alpha(), width, height, {v(threshold_item) / 100.0, v(smooth_item)});
    };
    std::vector<Drawing>& drawings = gate.drawings(times.size());
    std::vector<render::DrawParams> params;
    const SvgLines* const mark = mark_svg(inst, items, warning);
    double trace_ms = 0;
    for (std::size_t i = 0; i < times.size(); ++i) {
        past.move_to(times[i]);
        const Values v = past.now();
        const Look by = items.read(v);
        const auto t1 = std::chrono::steady_clock::now();
        const ImageOutline& outline = outline_at(v);
        trace_ms += ms_since(t1);
        const LineInput input{outline.path, nullptr, by.half * std::clamp(v(position_item) / 100.0, -1.0, 1.0), mark};
        const Gradient gradient = items.gradient(v);
        if (!by.style.brush) compose(drawings[i], inst.cache, input, items, by, past, tolerance);
        else compose_space(drawings[i], inst.cache, input, items, by, gradient, past, tolerance, View{}, nullptr);
        params.push_back(draw_params(drawings[i], items, past.now(), inst, gradient, best, i));
    }
    past.move_to(0.0);
    const Bounds bounds = bounds_of(drawings, &Drawing::bounds);

    // 線が入るように、画像のまわりを整数の px だけ広げる。元の画像の画素はずれない
    const auto room = [&](double over, int size) {
        const int most = std::max((kMaxCanvas - size) / 2, 0);
        return compose_mode == Compose::Inside ? 0 : static_cast<int>(std::clamp(std::ceil(over + kMargin), 0.0, static_cast<double>(most)));
    };
    const double half_x = width * 0.5, half_y = height * 0.5;
    int left = room(-bounds.left - half_x, width), right = room(bounds.right - half_x, width);
    int top = room(-bounds.top - half_y, height), bottom = room(bounds.bottom - half_y, height);
    bool cropped = bounds.right - bounds.left > static_cast<float>(kMaxCanvas) || bounds.bottom - bounds.top > static_cast<float>(kMaxCanvas);
    if (static_cast<std::int64_t>(left + width + right) * (top + height + bottom) > static_cast<std::int64_t>(kMaxCanvasBoth) * kMaxCanvasBoth) {
        const int most_x = std::max((kMaxCanvasBoth - width) / 2, 0), most_y = std::max((kMaxCanvasBoth - height) / 2, 0);
        left = std::min(left, most_x);
        right = std::min(right, most_x);
        top = std::min(top, most_y);
        bottom = std::min(bottom, most_y);
        cropped = true;
    }
    const int new_width = left + width + right, new_height = top + height + bottom;
    video->set_image_data(nullptr, new_width, new_height);
    ID3D11Texture2D* const target = video->get_image_texture2d();
    if (target) target->GetDesc(&desc);
    // 画像の中心が動いた分だけ、中心座標を戻す (cx・cy は、画像の中心から見た、オブジェクトの原点の場所)
    video->param->cx -= static_cast<float>(right - left) * 0.5f;
    video->param->cy -= static_cast<float>(bottom - top) * 0.5f;

    for (render::DrawParams& p : params) {
        p.origin_x = static_cast<float>(left + half_x);
        p.origin_y = static_cast<float>(top + half_y);
        p.blend = blend_of(compose_mode);
        p.image_x = left;
        p.image_y = top;
    }
    render::DrawReport report;
    const bool ok = gate.renderer().draw(target, params, report, error);

    const ImageOutline& outline = outline_at(past.now());
    if (outline.limited) warning += L"輪郭が長すぎるので、途中までを描きます。画像のざらつきが多いときは、先に「ぼかし」を付けてください。";
    if (past.failed()) warning += L"リピーターの「時間」か「モーションブラー」で、ほかの時間の値を読めないので、今の値で描きます。";
    if (cropped) warning += format(L"線が大きすぎるので、%dx%d px の範囲だけを描きます。", new_width, new_height);
    if (!report.note.empty()) warning += report.note + L"。";
    if (!ok) warning += format(L"描けません (画像 %dx%d): ", new_width, new_height) + error;
    show_warning(inst, warning);
    if (inst.log) {
        log_colors(inst, items, items.gradient(past.now()));
        std::size_t points = 0;
        for (const Contour& c : outline.path) points += c.points.size();
        const std::wstring now = format(L"輪郭 元の画像=%dx%d 線=%zu本(点 %zu) 捨てた点=%d 合成=%ls 位置=%.1f しきい値=%.1f なめらかさ=%.1f ", width, height, outline.path.size(),
                                        points, outline.specks, compose_list[static_cast<int>(compose_mode)].name, position_item.value, threshold_item.value, smooth_item.value) +
                                 items.label(look) + format(L" 画像=%dx%d(左+%d 上+%d) 中心=(%.1f, %.1f) %d/%d個目", new_width, new_height, left, top, video->param->cx,
                                                            video->param->cy, video->object->index + 1, video->object->num) +
                                 draw_label(drawings[drawings.size() / 2], params.front(), report, desc) + items.repeat.label();
        log_drawing(inst, now, format(L" フレーム=%d 画像を読む=%.2fms 輪郭を探す=%.2fms", video->object->frame, read_ms, trace_ms), t0, report);
    }
    return ok;
}

bool func_proc_video(FILTER_PROC_VIDEO* video) {
    try {
        Instance fallback;
        return draw(video, video->userdata ? *static_cast<Instance*>(video->userdata) : fallback);
    } catch (...) {
        log_warn(L"輪郭を描く途中で例外が発生しました");
        return false;
    }
}

FILTER_PLUGIN_TABLE table = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_USERDATA,
    kFilterEffectName,
    nullptr,  // ラベルは本体の既定
    kVersionText,
    nullptr,  // 項目の並びは filter_effect_table() が入れる
    func_proc_video,
    nullptr,
    create_instance,
    destroy_instance,
};

}  // namespace

FILTER_PLUGIN_TABLE* filter_effect_table() {
    table.items = item_table();
    return &table;
}

}  // namespace stroke::host
