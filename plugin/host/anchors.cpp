#include "anchors.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <vector>

#include "instance.hpp"
#include "log.hpp"
#include "source_items.hpp"
#include "stroke/bezier.hpp"
#include "stroke/path_edit.hpp"

namespace stroke::host {

namespace {

// 印を置く間隔 (px。EditView::unit を掛ける)
constexpr double kWidthGap = 36;    // 線の縁から太さの印まで
constexpr double kTwistGap = 80;    // 線の縁からねじれの印まで
constexpr double kDepthGap = 60;    // 点から、奥行き 0 の印まで
constexpr double kDepthReach = 400; // 奥行きの印の動かしやすさ。大きいほど、同じだけ引っ張ったときの変わり方が小さい
constexpr double kExtendGap = 60;   // 線の端から、伸ばす印まで
constexpr double kInsertRoom = 60;  // これより短い区間には、点を足す印を出さない
constexpr double kApart = 16;       // ほかの印にこれより近ければ、後から置く印を出さない
constexpr double kNudge = 2.5;      // 点をこれより小さく動かしたときは、選ぶだけで場所を変えない
constexpr std::uint32_t kShowAllMarks = 8;     // 点がこの数までなら、全部の点に、ハンドルと太さ・ねじれの印を出す
constexpr std::uint32_t kShowAllInserts = 16;  // 点がこの数までなら、全部の区間に、点を足す印を出す
constexpr std::size_t kMaxOutline = 1500;      // 形をなぞる線の数の上限

constexpr PIXEL_RGBA kHandleColor = PIXEL_RGBA::FROM_CODE(0x7fb8ff);
constexpr PIXEL_RGBA kWidthColor = PIXEL_RGBA::FROM_CODE(0xffa040);
constexpr PIXEL_RGBA kTwistColor = PIXEL_RGBA::FROM_CODE(0xd890ff);
constexpr PIXEL_RGBA kDepthColor = PIXEL_RGBA::FROM_CODE(0xff6090);
constexpr PIXEL_RGBA kInsertColor = PIXEL_RGBA::FROM_CODE(0x70e090);
constexpr PIXEL_RGBA kSelectedColor = PIXEL_RGBA::FROM_CODE(0xffd040);

// つかんだときの値。ドラッグの間、本体が同じものを渡してくる
struct DragStart {
    ImageCenter center;
    int slot = 0, origin = 0;
    std::uint32_t count = 0;  // 点の数。今の数が違えば、このドラッグでもう点を足した
    std::uint32_t closed = 0;
    Grab grab = Grab::Point;
    std::uint32_t point = 0;
    bool line_end = false;             // 伸ばす印: 線の終わりか (false なら初め)
    float normal_x = 0, normal_y = 0;  // 太さとねじれの、0 度の向き
    float half_width = 1, gap = 0;     // 太さの印: 点からの距離 = half_width × 倍率 + gap
    float twist = 0;                   // トラックバーの分のねじれ (度)
    float unit = 1;
    bool turned = false;               // カメラの場所が分かっているか
    float eye_x = 0, eye_y = 0, eye_z = 0;
    float nudge = 0;
};

bool down(int key) { return (GetKeyState(key) & 0x8000) != 0; }

// ハンドルを片側だけ動かすキー (docs/s3-path-edit.md)
bool single_side_key() { return down(VK_MENU); }

const wchar_t* grab_name(Grab g) {
    switch (g) {
        case Grab::Point: return L"点";
        case Grab::In: return L"入るハンドル";
        case Grab::Out: return L"出るハンドル";
        case Grab::Insert: return L"点を足す印";
        case Grab::Extend: return L"伸ばす印";
        case Grab::Width: return L"太さの印(右)";
        case Grab::WidthLeft: return L"太さの印(左)";
        case Grab::Twist: return L"ねじれの印";
        case Grab::Depth: return L"奥行きの印";
    }
    return L"";
}

// 奥行きの印は、奥なら点の右上、手前なら左下に出す。点からの長さと奥行きの関係。
// 印が遠くへ行きすぎないように、大きい奥行きほど、少し動かすだけで大きく変わる
constexpr double kDiagonal = std::numbers::sqrt2 / 2.0;
double depth_away(double z, double unit) { return (kDepthGap + kDepthReach * std::log1p(std::abs(z) / (kDepthReach * 2.0))) * unit * (z < 0.0 ? -1.0 : 1.0); }
double depth_from(double away, double unit) {
    const double over = std::abs(away) / unit - kDepthGap;
    return over <= 0.0 ? 0.0 : std::copysign(std::min(std::expm1(over / kDepthReach) * kDepthReach * 2.0, static_cast<double>(kMaxDepth)), away);
}

// ドラッグの始めと、キーの状態が変わったときだけ出す
void log_drag(const ANCHOR_SECTION& a, const DragStart& s, Instance& inst) {
    const std::wstring line = format(L"アンカー 形%d %ls%u つかんだ所=(%.1f, %.1f, %.1f) 中心=(%.0f, %.0f) Shift=%d Alt=%d", s.slot + 1, grab_name(s.grab), s.point + 1,
                                     a.origin_x + s.center.x, a.origin_y + s.center.y, a.origin_z, s.center.x, s.center.y, down(VK_SHIFT), down(VK_MENU));
    if (line == inst.last_drag) return;
    inst.last_drag = line;
    log_info(line + format(L" 今=(%.1f, %.1f, %.1f)", a.x + s.center.x, a.y + s.center.y, a.z));
}

// ドラッグ先を、つかんだ印と同じ奥行きの面の上にそろえる。カメラを回しているときも、点がマウスに付いてきて、奥行きは変わらない
Vec3 on_same_depth(const ANCHOR_SECTION& a, const DragStart& s) {
    const Vec3 to{a.x + s.center.x, a.y + s.center.y, a.z}, eye{s.eye_x, s.eye_y, s.eye_z};
    const double all = to.z - eye.z, part = static_cast<double>(a.origin_z) - eye.z;
    if (!s.turned || a.z == a.origin_z || all * part <= 0.0 || std::abs(all) < 1e-3) return to;
    return eye + (to - eye) * (part / all);
}

// from から見て、縦と横のうち大きく動いた方だけを残す
void straighten(float from_x, float from_y, float& x, float& y) { std::abs(x - from_x) >= std::abs(y - from_y) ? y = from_y : x = from_x; }

void drag_to(PathData& path, const DragStart& s, float from_x, float from_y, float x, float y) {
    const bool straight = down(VK_SHIFT);
    const bool added = path.count > s.count;  // このドラッグで、もう点を足した
    if (s.point >= path.count) return;
    const PathPoint p = path.points[s.point];
    switch (s.grab) {
        case Grab::Point:
            // 本体はクリックを知らせないので、ほんの少し動かすだけで選べるようにする。一度動き出した後は、どこへでも動かせる
            if (std::hypot(x - from_x, y - from_y) < s.nudge && std::hypot(p.x - from_x, p.y - from_y) < 0.01f) {
                path.selected = s.point;
                return;
            }
            if (straight) straighten(from_x, from_y, x, y);
            move_point(path, s.point, x, y);
            return;
        case Grab::In:
        case Grab::Out:
            if (straight) straighten(p.x, p.y, x, y);
            move_handle(path, s.point, s.grab == Grab::In ? Side::In : Side::Out, x, y, single_side_key());
            return;
        case Grab::Insert: {
            if (straight) straighten(from_x, from_y, x, y);
            const std::optional<std::uint32_t> at = added ? std::optional(s.point + 1) : insert_point(path, s.point, 0.5);
            if (at) move_point(path, *at, x, y);
            return;
        }
        case Grab::Extend: {
            // 線の初めを伸ばすと、新しい点が同じ番号になり、元の点は 1 つ後ろへずれる
            const std::uint32_t made = s.line_end ? s.point + 1 : s.point;
            const PathPoint& end = path.points[added && !s.line_end ? s.point + 1 : s.point];
            if (straight) straighten(end.x, end.y, x, y);
            if (added) move_new_end(path, made, x, y);
            else extend_line(path, s.point, x, y);
            return;
        }
        case Grab::Width:
        case Grab::WidthLeft: {
            const float side = s.grab == Grab::Width ? 1.0f : -1.0f;
            const float reach = ((x - p.x) * s.normal_x + (y - p.y) * s.normal_y) * side;
            float width = std::max(reach - s.gap, 0.0f) / s.half_width;
            if (straight) width = std::round(width * 10.0f) / 10.0f;  // 10% ずつ
            set_point_width(path, s.point, width);
            return;
        }
        case Grab::Twist: {
            const float dx = x - p.x, dy = y - p.y;
            if (std::hypot(dx, dy) < 1.0f) return;
            float angle = std::atan2(s.normal_x * dy - s.normal_y * dx, s.normal_x * dx + s.normal_y * dy) * 180.0f / std::numbers::pi_v<float>;
            if (straight) angle = std::round(angle / 15.0f) * 15.0f;
            turn_point_twist(path, s.point, angle - s.twist);
            return;
        }
        case Grab::Depth: {
            double z = depth_from(((x - p.x) - (y - p.y)) * kDiagonal, s.unit);
            if (straight) z = std::round(z / 10.0) * 10.0;
            set_point_depth(path, s.point, static_cast<float>(z));
            return;
        }
    }
}

// ドラッグの間、本体から何度も呼ばれる。書き換えてよいのは、このときの項目の値だけ
void on_drag(ANCHOR_SECTION* a) {
    try {
        if (!a || !a->param) return;
        // 動かすと画像の中心も変わるが、本体の座標は、つかんだときの中心のまま来る。param も、つかんだときの値が来る
        const DragStart s = *static_cast<const DragStart*>(a->param);
        PathData* path = editable_slot(s.slot, s.origin);
        if (!path) return;
        path->flags = s.closed;
        auto* inst = static_cast<Instance*>(a->userdata);
        if (inst) inst->straight = down(VK_SHIFT);
        const Vec3 to = on_same_depth(*a, s);
        drag_to(*path, s, a->origin_x + s.center.x, a->origin_y + s.center.y, static_cast<float>(to.x), static_cast<float>(to.y));
        if (inst && inst->log) log_drag(*a, s, *inst);
    } catch (...) {
        // 本体へ例外を漏らさない
    }
}

class Painter {
public:
    Painter(ANCHOR_HANDLE& anchor, const EditView& view) : anchor_(anchor), view_(view), path_(view.path) {
        start_.center = view.center;
        start_.slot = view.slot;
        start_.origin = view.origin;
        start_.count = path_.count;
        start_.closed = path_.flags;
        start_.gap = f(kWidthGap * view.unit);
        start_.nudge = f(kNudge * view.unit);
        start_.unit = f(view.unit);
        if (view.eye) {
            start_.turned = true;
            start_.eye_x = f(view.eye->x);
            start_.eye_y = f(view.eye->y);
            start_.eye_z = f(view.eye->z);
        }
        selected_ = std::min(path_.selected, path_.count - 1);
    }

    void draw() {
        outline();
        edge_marks(selected_);
        if (view_.depth) depth_mark(selected_);
        for (std::uint32_t i = 0; i < path_.count; ++i) handles(i);
        for (std::uint32_t i = 0; i < path_.count && path_.count <= kShowAllMarks; ++i) {
            if (i != selected_) edge_marks(i);
        }
        extend_marks();
        insert_marks();
        for (std::uint32_t i = 0; i < path_.count; ++i) grab(Grab::Point, i, position(path_.points[i]), ANCHOR_HANDLE::FLAG_SNAP);
        if (anchor_.set_anchor_point_color) {
            const Vec3 p = shifted(position(path_.points[selected_]));
            anchor_.set_anchor_point_color(f(p.x), f(p.y), f(p.z), 0, kSelectedColor);
        }
        if (view_.snap) targets();
    }
    int marks() const { return static_cast<int>(used_.size()); }

private:
    static float f(double v) { return static_cast<float>(v); }
    Vec3 shifted(const Vec3& p) const { return {p.x - view_.center.x, p.y - view_.center.y, p.z}; }

    void line(const Vec3& from, const Vec3& to, const PIXEL_RGBA* color) {
        const Vec3 a = shifted(from), b = shifted(to);
        if (color && anchor_.set_anchor_line_color) anchor_.set_anchor_line_color(f(a.x), f(a.y), f(a.z), f(b.x), f(b.y), f(b.z), 0, *color);
        else anchor_.set_anchor_line(f(a.x), f(a.y), f(a.z), f(b.x), f(b.y), f(b.z), 0);
    }
    void grab(Grab kind, std::uint32_t i, const Vec3& at, int flag) {
        DragStart s = start_;
        s.grab = kind;
        s.point = i;
        const Vec3 p = shifted(at);
        anchor_.set_anchor_move_point_param(static_cast<int>(kind) * kGrabStep + static_cast<int>(i), f(p.x), f(p.y), f(p.z), flag, &s, sizeof(s), on_drag);
        used_.push_back(at);
    }
    void small_grab(Grab kind, std::uint32_t i, const Vec3& at) { grab(kind, i, at, ANCHOR_HANDLE::FLAG_SMALL_POINT); }
    void ring(const Vec3& at, const PIXEL_RGBA& color) {
        if (!anchor_.set_anchor_point_color) return;
        const Vec3 p = shifted(at);
        anchor_.set_anchor_point_color(f(p.x), f(p.y), f(p.z), ANCHOR_HANDLE::FLAG_SMALL_POINT, color);
    }

    // 形をなぞる細い線。太い線の芯や、トリムで隠れている所も分かる
    void outline() {
        const std::vector<FlatContour> flat = flatten(to_path(path_), 0.5, 0.0);
        std::size_t count = 0;
        for (const FlatContour& c : flat) count += c.points.size();
        const std::size_t step = count / kMaxOutline + 1;  // 多すぎるときは、間を飛ばす
        for (const FlatContour& c : flat) {
            for (std::size_t i = 0; i + 1 < c.points.size(); i += step) line(c.points[i].p, c.points[std::min(i + step, c.points.size() - 1)].p, nullptr);
        }
    }

    // 触った点と、その前後か。点が少なければ全部
    bool near_selected(std::uint32_t i) const {
        return path_.count <= kShowAllMarks || i == selected_ || previous_point(path_, selected_) == i || next_point(path_, selected_) == i;
    }

    void handles(std::uint32_t i) {
        if (!near_selected(i)) return;
        const PathPoint& p = path_.points[i];
        for (const Side side : {Side::In, Side::Out}) {
            const Vec3 h = side == Side::In ? in_handle(p) : out_handle(p);
            if (!has_side(path_, i, side) || norm(h) < 0.5) continue;
            line(position(p), position(p) + h, &kHandleColor);
            small_grab(side == Side::In ? Grab::In : Grab::Out, i, position(p) + h);
        }
    }

    // 点の太さとねじれ。選んだ点のものは必ず出し、ほかの点のものは、ほかの印に近ければ出さない
    void edge_marks(std::uint32_t i) {
        const PathPoint& p = path_.points[i];
        const Vec3 along = direction_at(path_, i);
        const double flat = std::hypot(along.x, along.y), place = place_of(path_, i);
        const Vec3 normal = flat > 1e-6 ? Vec3{-along.y / flat, along.x / flat, 0} : Vec3{0, 1, 0};
        start_.normal_x = f(normal.x);
        start_.normal_y = f(normal.y);
        start_.half_width = f(std::max(view_.half_width * width_at(view_.width, place), 2.0));  // とても細い線でも、少し動かしただけで何十倍にならないように
        start_.twist = f(view_.ribbon.at(place));
        const double edge = static_cast<double>(start_.half_width) * p.width;
        const auto put = [&](Grab kind, const Vec3& way, double away, const PIXEL_RGBA& color) {
            const Vec3 at = position(p) + way * (edge + away * view_.unit);
            if (i != selected_ && crowded(at)) return;
            line(position(p), at, &color);
            small_grab(kind, i, at);
        };
        put(Grab::Width, normal, kWidthGap, kWidthColor);
        put(Grab::WidthLeft, normal * -1.0, kWidthGap, kWidthColor);
        if (!view_.ribbon.on) return;
        const double a = (p.twist + view_.ribbon.at(place)) * std::numbers::pi / 180.0, c = std::cos(a), sn = std::sin(a);
        put(Grab::Twist, {normal.x * c - normal.y * sn, normal.x * sn + normal.y * c, 0}, kTwistGap, kTwistColor);
    }

    // 点の奥行き。正面からは見えないので、面の上のななめの長さで表す
    void depth_mark(std::uint32_t i) {
        const PathPoint& p = path_.points[i];
        const double away = depth_away(p.z, view_.unit) * kDiagonal;
        const Vec3 at = position(p) + Vec3{away, -away, 0};
        line(position(p), at, &kDepthColor);
        small_grab(Grab::Depth, i, at);
        ring(at, kDepthColor);
    }

    bool crowded(const Vec3& at) const {
        const auto close = [&](const Vec3& q) { return std::hypot(q.x - at.x, q.y - at.y) < kApart * view_.unit; };
        return std::any_of(used_.begin(), used_.end(), close) ||
               std::any_of(path_.points, path_.points + path_.count, [&](const PathPoint& p) { return close(position(p)); });
    }

    void extend_marks() {
        if (path_.count >= kMaxPathPoints || (path_.flags & kPathClosed) != 0) return;
        for (std::uint32_t i = 0; i < path_.count; ++i) {
            const bool first = !previous_point(path_, i), last = !next_point(path_, i);
            if (!first && !last) continue;
            const Vec3 at = position(path_.points[i]) + direction_at(path_, i) * (kExtendGap * view_.unit * (last ? 1.0 : -1.0));
            if (crowded(at)) continue;
            line(position(path_.points[i]), at, &kInsertColor);
            start_.line_end = last;
            small_grab(Grab::Extend, i, at);
            ring(at, kInsertColor);
        }
    }

    void insert_marks() {
        if (path_.count >= kMaxPathPoints) return;
        for (std::uint32_t i = 0; i < path_.count; ++i) {
            const auto next = next_point(path_, i);
            if (!next || (path_.count > kShowAllInserts && !(near_selected(i) && near_selected(*next)))) continue;
            const Vec3 at = *segment_point(path_, i, 0.5);
            if (norm(position(path_.points[i]) - at) + norm(position(path_.points[*next]) - at) < kInsertRoom * view_.unit || crowded(at)) continue;
            small_grab(Grab::Insert, i, at);
            ring(at, kInsertColor);
        }
    }

    // 吸着する所: ほかの点・線の真ん中・原点。
    // 触っている点と、それに続く線は、一緒に動くので入れない (自分に吸い付いて動かなくなる)
    void targets() {
        if (!anchor_.set_anchor_target) return;
        std::vector<VECTOR_XYZ> list;
        const auto add = [&](const Vec3& at) {
            const Vec3 p = shifted(at);
            list.emplace_back(f(p.x), f(p.y), f(p.z));
        };
        add({});
        for (std::uint32_t i = 0; i < path_.count; ++i) {
            if (i != selected_) add(position(path_.points[i]));
            const auto next = next_point(path_, i);
            if (next && i != selected_ && *next != selected_) add(*segment_point(path_, i, 0.5));
        }
        anchor_.set_anchor_target(list.data(), static_cast<int>(list.size()), 0);
    }

    ANCHOR_HANDLE& anchor_;
    const EditView& view_;
    const PathData& path_;
    DragStart start_;
    std::uint32_t selected_ = 0;
    std::vector<Vec3> used_;  // もう印を置いた所
};

}  // namespace

int show_path_anchors(ANCHOR_HANDLE* anchor, const EditView& view) {
    if (!anchor || !anchor->set_anchor_move_point_param || !anchor->set_anchor_line || view.path.count == 0) return 0;
    Painter painter(*anchor, view);
    painter.draw();
    return painter.marks();
}

}  // namespace stroke::host
