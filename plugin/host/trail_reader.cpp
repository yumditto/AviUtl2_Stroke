#include "trail_reader.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "group_reader.hpp"
#include "log.hpp"

namespace stroke::host {

namespace {

constexpr int kMostSpots = 600;  // 集める場所の数の上限。超えるときは、間を飛ばす

}  // namespace

TrailResult read_trail(const FILTER_PROC_VIDEO& video, const TrailRequest& request) {
    TrailResult out;
    if (!video.get_image_object || !video.get_output_image_param) {
        out.warning = L"本体が古いので、「軌跡」を使えません。";
        return out;
    }
    if (request.layer == video.object->layer + 1) {
        out.warning = L"「軌跡」のレイヤーが、このオブジェクト自身のレイヤーです。別のオブジェクトのレイヤーを選んでください。";
        return out;
    }
    const auto t0 = std::chrono::steady_clock::now();
    const double rate = video.scene->rate > 0 && video.scene->scale > 0 ? static_cast<double>(video.scene->rate) / video.scene->scale : 60.0;
    const int begin = video.object->frame_s, now = begin + video.object->frame, end = begin + std::max(video.object->frame_total - 1, video.object->frame);
    int from = begin, to = now;
    if (request.range == TrailRange::Whole) {
        to = end;
    } else if (request.length > 0.0) {
        from = std::max(now - static_cast<int>(std::lround(std::min(request.length * rate, 1.0e8))), 0);
    }
    // 飛ばすときも、読むフレームは今の時間に関係なく決める。今の時間が進んでも、線の形がちらつかない
    const int step = (to - from) / kMostSpots + 1;
    OBJECT_HANDLE object = nullptr, before = nullptr;
    OBJECT_LAYER_FRAME span{-1, 0, -1};
    GroupReader groups(video, request.layer - 1, now);
    int asked = 0, objects = 0;
    bool cut = true;
    const auto read = [&](int frame) {
        const double offset = (frame - now) / rate;
        // 同じオブジェクトが続いている間は、レイヤーを聞き直さない
        if (!object || frame < span.start || frame > span.end) {
            object = video.get_image_object(request.layer - 1, offset);
            span = object && video.edit && video.edit->get_object_layer_frame ? video.edit->get_object_layer_frame(object) : OBJECT_LAYER_FRAME{-1, frame, frame};
        }
        OBJECT_IMAGE_PARAM param{};
        ++asked;
        if (!object || !video.get_output_image_param(object, offset, &param, static_cast<int>(sizeof(param)))) {
            cut = true;
            return;
        }
        if (object != before) {
            cut = true;
            ++objects;
        }
        before = object;
        const Vec3 at = groups.place(object, frame, {param.x, param.y, param.z});
        out.spots.push_back({at.x, at.y, at.z, cut});
        cut = false;
    };
    for (int frame = from; frame <= to; frame += frame % step == 0 ? step : step - frame % step) read(frame);
    if (to % step != 0) read(to);  // 線の先は、いつも今の場所
    if (out.spots.empty()) out.warning = format(L"「軌跡」のレイヤー %d に、動きを読めるオブジェクトがありません。", request.layer);
    out.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    out.label = format(L"軌跡 レイヤー%d(本体の答え %d) フレーム%d〜%d %d おき 読んだ所=%d 場所=%zu オブジェクト=%d グループ制御=%d(自分にも %d)", request.layer, span.layer, from, to,
                       step, asked, out.spots.size(), objects, groups.count(), groups.shared());
    if (!out.spots.empty()) {
        const TrailSpot &a = out.spots.front(), &z = out.spots.back();
        out.label += format(L" 初め=(%.1f, %.1f, %.1f) 終わり=(%.1f, %.1f, %.1f)", a.x, a.y, a.z, z.x, z.y, z.z);
    }
    out.label += groups.note();
    return out;
}

}  // namespace stroke::host
