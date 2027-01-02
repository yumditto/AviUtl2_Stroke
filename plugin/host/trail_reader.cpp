#include "trail_reader.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "group_reader.hpp"
#include "log.hpp"
#include "stroke/bezier.hpp"

namespace stroke::host {

namespace {

constexpr int kMostSpots = 600;  // 集める場所の数の上限。超えるときは、間を飛ばす

}  // namespace

TrailReader::TrailReader(const FILTER_PROC_VIDEO& video, const TrailRequest& request) : video_(video), request_(request) {
    rate_ = video.scene->rate > 0 && video.scene->scale > 0 ? static_cast<double>(video.scene->rate) / video.scene->scale : 60.0;
    begin_ = video.object->frame_s;
    now_ = begin_ + video.object->frame;
    end_ = begin_ + std::max(video.object->frame_total - 1, video.object->frame);
}

const TrailReader::Seen& TrailReader::seen(int frame) {
    const auto [found, fresh] = seen_.try_emplace(frame);
    Seen& s = found->second;
    if (!fresh) return s;
    const double offset = (frame - now_) / rate_;
    // 同じオブジェクトが続いている間は、レイヤーを聞き直さない
    if (!object_ || frame < span_.start || frame > span_.end) {
        object_ = video_.get_image_object(request_.layer - 1, offset);
        span_ = object_ && video_.edit && video_.edit->get_object_layer_frame ? video_.edit->get_object_layer_frame(object_) : OBJECT_LAYER_FRAME{-1, frame, frame};
    }
    OBJECT_IMAGE_PARAM param{};
    if (!object_ || !video_.get_output_image_param(object_, offset, &param, static_cast<int>(sizeof(param)))) return s;
    s = {object_, groups_->place(object_, frame, {param.x, param.y, param.z})};
    return s;
}

// フレームの間の場所。前後 2 フレームずつを通る、なめらかな曲線の上
TrailReader::Seen TrailReader::between(double frame) {
    const int i = static_cast<int>(std::floor(frame));
    const double t = frame - i;
    const Seen b = seen(i);
    if (!(t > 0.0) || !b.object) return b;
    const Seen c = seen(i + 1);
    if (c.object != b.object) return b;
    const auto beyond = [&](int at, const Vec3& otherwise) {
        const Seen& s = seen(at);
        return s.object == b.object ? s.at : otherwise;
    };
    const Vec3 a = beyond(i - 1, b.at * 2.0 - c.at), d = beyond(i + 2, c.at * 2.0 - b.at);
    const Vec3 at = (b.at * 2.0 + (c.at - a) * t + (a * 2.0 - b.at * 5.0 + c.at * 4.0 - d) * (t * t) + (b.at * 3.0 - a - c.at * 3.0 + d) * (t * t * t)) * 0.5;
    return {b.object, at};
}

TrailResult TrailReader::read(double after) {
    TrailResult out;
    if (!video_.get_image_object || !video_.get_output_image_param) {
        out.warning = L"本体が古いので、「軌跡」を使えません。";
        return out;
    }
    if (request_.layer == video_.object->layer + 1) {
        out.warning = L"「軌跡」のレイヤーが、このオブジェクト自身のレイヤーです。別のオブジェクトのレイヤーを選んでください。";
        return out;
    }
    const auto t0 = std::chrono::steady_clock::now();
    double from = begin_, to = std::max(now_ + after, static_cast<double>(begin_));
    if (request_.range == TrailRange::Whole) {
        to = end_;
    } else if (request_.length > 0.0) {
        from = std::max(now_ + after - static_cast<double>(std::lround(std::min(request_.length * rate_, 1.0e8))), 0.0);
        to = std::max(now_ + after, 0.0);
    }
    const int first = static_cast<int>(std::floor(from)), last = static_cast<int>(std::floor(to));
    // 飛ばすときも、読むフレームは今の時間に関係なく決める。今の時間が進んでも、線の形がちらつかない
    const int step = (last - first) / kMostSpots + 1;
    if (!groups_) groups_.emplace(video_, request_.layer - 1, now_);
    OBJECT_HANDLE before = nullptr;
    int asked = 0, objects = 0;
    bool cut = true;
    const auto add = [&](const Seen& s) {
        ++asked;
        if (!s.object) {
            cut = true;
            return;
        }
        if (s.object != before) {
            cut = true;
            ++objects;
        }
        before = s.object;
        out.spots.push_back({s.at.x, s.at.y, s.at.z, cut});
        cut = false;
    };
    if (from > first) add(between(from));
    for (int frame = from > first ? first + 1 : first; frame <= last; frame += frame % step == 0 ? step : step - frame % step) add(seen(frame));
    if (to > last) add(between(to));
    else if (last % step != 0) add(seen(last));  // 線の先は、いつも今の場所
    if (out.spots.empty()) out.warning = format(L"「軌跡」のレイヤー %d に、動きを読めるオブジェクトがありません。", request_.layer);
    out.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    out.label = format(L"軌跡 レイヤー%d(本体の答え %d) フレーム%d〜%d %d おき 読んだ所=%d 場所=%zu オブジェクト=%d グループ制御=%d(自分にも %d)", request_.layer, span_.layer, first, last,
                       step, asked, out.spots.size(), objects, groups_->count(), groups_->shared());
    if (!out.spots.empty()) {
        const TrailSpot &a = out.spots.front(), &z = out.spots.back();
        out.label += format(L" 初め=(%.1f, %.1f, %.1f) 終わり=(%.1f, %.1f, %.1f)", a.x, a.y, a.z, z.x, z.y, z.z);
    }
    out.label += groups_->note();
    return out;
}

}  // namespace stroke::host
