#include "anchors.hpp"

#include "instance.hpp"
#include "log.hpp"

namespace stroke::host {

namespace {

FILTER_ITEM_DATA<PathData>* g_item = nullptr;

bool down(SHORT state) { return (state & 0x8000) != 0; }

// 確かめることの 1・5 (docs/s0-check.md): どの点が動いたかと、Shift・Alt を読めるか。
// ドラッグの始めと、キーの状態が変わったときだけ出す
void log_drag(const ANCHOR_SECTION& a, const ImageCenter& center, Instance& inst) {
    const std::wstring line =
        format(L"アンカー 点%d つかんだ所=(%.1f, %.1f) 中心=(%.0f, %.0f) Shift=%d/%d Alt=%d/%d (GetAsyncKeyState/GetKeyState)", a.index + 1,
               a.origin_x + center.x, a.origin_y + center.y, center.x, center.y, down(GetAsyncKeyState(VK_SHIFT)), down(GetKeyState(VK_SHIFT)), down(GetAsyncKeyState(VK_MENU)),
               down(GetKeyState(VK_MENU)));
    if (line == inst.last_drag) return;
    inst.last_drag = line;
    log_info(line + format(L" 今=(%.1f, %.1f)", a.x + center.x, a.y + center.y));
}

// ドラッグの間、本体から何度も呼ばれる。書き換えてよいのは、このときの item の値だけ
void on_drag(ANCHOR_SECTION* a) {
    try {
        if (!a || a->index < 0 || !a->param || !g_item || !g_item->value) return;
        if (check_path_data(g_item->value, static_cast<std::size_t>(g_item->size)) != PathProblem::None) return;
        // 動かすと画像の中心も変わるが、本体の座標は、つかんだときの中心のまま来る。param も、つかんだときの値が来る
        const ImageCenter center = *static_cast<const ImageCenter*>(a->param);
        move_point(*g_item->value, static_cast<std::uint32_t>(a->index), a->x + center.x, a->y + center.y);
        auto* inst = static_cast<Instance*>(a->userdata);
        if (inst && inst->log) log_drag(*a, center, *inst);
    } catch (...) {
        // 本体へ例外を漏らさない
    }
}

}  // namespace

void show_path_anchors(ANCHOR_HANDLE* anchor, const PathData& path, ImageCenter center, FILTER_ITEM_DATA<PathData>& item) {
    if (!anchor || !anchor->set_anchor_move_point_param || !anchor->set_anchor_line) return;
    g_item = &item;
    for (std::uint32_t i = 0; i + 1 < path.count; ++i) {
        const PathPoint &p = path.points[i], &q = path.points[i + 1];
        anchor->set_anchor_line(p.x - center.x, p.y - center.y, p.z, q.x - center.x, q.y - center.y, q.z, 0);
    }
    for (std::uint32_t i = 0; i < path.count; ++i) {
        const PathPoint& p = path.points[i];
        anchor->set_anchor_move_point_param(static_cast<int>(i), p.x - center.x, p.y - center.y, p.z, 0, &center, sizeof(center), on_drag);
    }
}

}  // namespace stroke::host
