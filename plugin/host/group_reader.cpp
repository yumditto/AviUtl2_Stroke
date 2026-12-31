#include "group_reader.hpp"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <limits>

#include "log.hpp"
#include "space_placer.hpp"

namespace stroke::host {

namespace {

constexpr wchar_t kGroupEffect[] = L"グループ制御";  // エイリアスファイルの effect.name。音声だけのものは、名前が違う

}  // namespace

GroupReader::GroupReader(const FILTER_PROC_VIDEO& video, int layer, int now) : video_(video), layer_(layer) {
    EDIT_SECTION* const e = video.edit;
    if (!e || !e->find_object || !e->count_object_effect || !e->get_object_layer_frame || !e->get_object_item_value || !e->get_object_track_value) return;
    edit_ = e;
    slots_.resize(static_cast<std::size_t>(std::max(layer, 0)));
    if (!video.get_group_control_object) return;
    find(now, found_);
    std::vector<GroupMove> own, both;
    for (int i = 0; i < 1000; ++i) {
        const OBJECT_HANDLE group = video.get_group_control_object(i);
        if (!group) break;
        own.push_back(read(group, now));
        if (std::find(found_.begin(), found_.end(), group) != found_.end()) both.push_back(own.back());
    }
    std::reverse(own.begin(), own.end());
    std::reverse(both.begin(), both.end());
    shared_ = static_cast<int>(both.size());
    alignas(16) float matrix[4][4] = {};
    if (!own.empty() && video.get_group_matrix && video.get_group_matrix(reinterpret_cast<DirectX::XMMATRIX*>(matrix))) {
        const TurnMatch match = match_turn_order(matrix, own);
        if (match.error < 0.5) order_ = match.order;
        sure_ = match.error < 0.5 && match.only;
        note_ = format(L" グループの回転の順=%d(ずれ %.3f%ls)", static_cast<int>(match.order), std::min(match.error, 1e9), match.only ? L"、ほかの順では合わない" : L"");
    }
    for (const GroupMove& g : both) back_ = g.move(order_).inverse() * back_;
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
    return {value(L"X", 0), value(L"Y", 0), value(L"Z軸回転", 0), value(L"拡大率", 100) / 100.0, value(L"Z", 0), value(L"X軸回転", 0), value(L"Y軸回転", 0)};
}

void GroupReader::ask_order() {
    // 答えは本体の作りで決まるので、1 回だけ調べて覚えておく。-1 = まだ、-2 = 調べられない
    static std::atomic<int> known{-1};
    sure_ = true;
    if (known == -1) {
        const std::optional<TurnMatch> match = read_turn_order(video_);
        known = match && match->only && match->error < 0.5 ? static_cast<int>(match->order) : -2;
    }
    // 自分に効いている分を戻す動き (back_) は、どの順番でも同じだったか、何も効いていないので、作り直さなくてよい
    if (known >= 0) order_ = static_cast<TurnOrder>(known.load());
    note_ += format(L" 回転の順=%d(%ls)", static_cast<int>(order_), known >= 0 ? L"本体に描かせて調べた" : L"調べられないので仮のもの");
}

Vec3 GroupReader::place(OBJECT_HANDLE object, int frame, const Vec3& at) {
    if (!edit_) return at;
    Vec3 p = at;
    if (!edit_->get_object_flag || edit_->get_object_flag(object, OBJECT_FLAG_TYPE::ENABLE_GROUP)) {
        find(frame, found_);
        most_ = std::max(most_, static_cast<int>(found_.size()));
        for (const OBJECT_HANDLE group : found_) {
            const GroupMove move = read(group, frame);
            if (!sure_ && (move.angle_x != 0.0 || move.angle_y != 0.0)) ask_order();
            p = move.move(order_).at(p);
        }
    }
    return back_.at(p);
}

}  // namespace stroke::host
