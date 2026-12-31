#include "group_reader.hpp"

#include <algorithm>
#include <cstdlib>
#include <limits>

namespace stroke::host {

namespace {

constexpr wchar_t kGroupEffect[] = L"グループ制御";  // エイリアスファイルの effect.name。音声だけのものは、名前が違う

}  // namespace

GroupReader::GroupReader(const FILTER_PROC_VIDEO& video, int layer, int now) : layer_(layer) {
    EDIT_SECTION* const e = video.edit;
    if (!e || !e->find_object || !e->count_object_effect || !e->get_object_layer_frame || !e->get_object_item_value || !e->get_object_track_value) return;
    edit_ = e;
    slots_.resize(static_cast<std::size_t>(std::max(layer, 0)));
    if (!video.get_group_control_object) return;
    find(now, found_);
    for (int i = 0; i < 1000; ++i) {
        const OBJECT_HANDLE own = video.get_group_control_object(i);
        if (!own) break;
        if (std::find(found_.begin(), found_.end(), own) != found_.end()) shared_.push_back(read(own, now));
    }
    std::reverse(shared_.begin(), shared_.end());
}

const GroupReader::Slot& GroupReader::slot(int layer, int frame) {
    Slot& s = slots_[static_cast<std::size_t>(layer)];
    if (frame >= s.from && frame <= s.to) return s;
    s = {frame, std::numeric_limits<int>::max()};
    const OBJECT_HANDLE object = edit_->find_object(layer, frame);  // frame か、それより後ろにあるもの
    if (!object) return s;
    const OBJECT_LAYER_FRAME span = edit_->get_object_layer_frame(object);
    if (span.start > frame) {
        s.to = span.start - 1;
        return s;
    }
    s.to = std::max(span.end, frame);
    if (edit_->count_object_effect(object, kGroupEffect) <= 0) return s;
    if (edit_->get_layer_enable && !edit_->get_layer_enable(layer)) return s;  // 隠したレイヤーのグループ制御は効かない
    s.group = object;
    const LPCSTR layers = edit_->get_object_item_value(object, kGroupEffect, L"対象レイヤー数");
    s.layers = layers ? std::max(std::atoi(layers), 0) : 0;
    s.follows = !edit_->get_object_flag || edit_->get_object_flag(object, OBJECT_FLAG_TYPE::ENABLE_GROUP);
    return s;
}

void GroupReader::find(int frame, std::vector<OBJECT_HANDLE>& out) {
    out.clear();
    int from = layer_;  // ここに効くものを、上へ探す
    for (int layer = layer_ - 1; layer >= 0; --layer) {
        const Slot& s = slot(layer, frame);
        if (!s.group || (s.layers > 0 && from - layer > s.layers)) continue;
        out.push_back(s.group);
        if (!s.follows) break;
        from = layer;
    }
}

GroupMove GroupReader::read(OBJECT_HANDLE group, int frame) const {
    const auto value = [&](LPCWSTR item, double otherwise) {
        double v = otherwise;
        return edit_->get_object_track_value(group, kGroupEffect, item, frame, &v) ? v : otherwise;
    };
    return {value(L"X", 0), value(L"Y", 0), value(L"Z軸回転", 0), value(L"拡大率", 100) / 100.0};
}

Vec3 GroupReader::place(OBJECT_HANDLE object, int frame, const Vec3& at) {
    if (!edit_) return at;
    Vec3 p = at;
    if (!edit_->get_object_flag || edit_->get_object_flag(object, OBJECT_FLAG_TYPE::ENABLE_GROUP)) {
        find(frame, found_);
        most_ = std::max(most_, static_cast<int>(found_.size()));
        for (const OBJECT_HANDLE group : found_) p = read(group, frame).apply(p);
    }
    for (const GroupMove& g : shared_) p = g.undo(p);
    return p;
}

}  // namespace stroke::host
