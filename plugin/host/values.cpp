#include "values.hpp"

#include <algorithm>
#include <cmath>

namespace stroke::host {

double Values::operator()(const FILTER_ITEM_TRACK& item) const { return past_ ? past_->read(item, frame_) : item.value; }
double Values::shared(const FILTER_ITEM_TRACK& item) const { return past_ && past_->shift_ != 0.0 ? past_->read(item, base_) : item.value; }

PastValues::PastValues(const FILTER_PROC_VIDEO& video) {
    edit_ = video.edit;
    effect_ = video.object->effect_handle;
    if (video.scene->rate > 0 && video.scene->scale > 0) rate_ = static_cast<double>(video.scene->rate) / video.scene->scale;
    now_ = video.object->frame;
    last_ = std::max(video.object->frame_total - 1, 0);
}

Values PastValues::at(double delay) {
    Values v;
    v.seconds_ = now_ / rate_;
    if (!(std::abs(delay) > 1e-9) && shift_ == 0.0) return v;
    const auto inside = [&](double frame) { return std::clamp(frame, 0.0, std::max(last_, now_)); };
    v.past_ = this;
    v.base_ = inside(now_ + shift_);
    v.frame_ = inside(now_ + shift_ - delay * rate_);
    v.seconds_ = v.frame_ / rate_;
    return v;
}

bool PastValues::readable() const { return edit_ && effect_ && edit_->get_effect_track_value; }

bool PastValues::moves(const FILTER_ITEM_TRACK& item) {
    auto known = moving_.find(&item);
    if (known == moving_.end()) {
        TRACK_INFO info{};
        const bool still = edit_ && effect_ && edit_->get_effect_track_info &&
                           edit_->get_effect_track_info(effect_, item.name, &info, static_cast<int>(sizeof(info))) && !info.mode;
        known = moving_.emplace(&item, !still).first;
    }
    return known->second;
}

double PastValues::read(const FILTER_ITEM_TRACK& item, double frame) {
    if (!readable()) {
        failed_ = true;
        return item.value;
    }
    if (!moves(item)) return item.value;
    double value = 0;
    if (!edit_->get_effect_track_value(effect_, item.name, frame, &value) || !std::isfinite(value)) {
        failed_ = true;
        moving_[&item] = false;  // 何度も聞かない
        return item.value;
    }
    return value;
}

}  // namespace stroke::host
