#include "stroke/path_edit.hpp"

#include <algorithm>
#include <cmath>

#include "stroke/bezier.hpp"

namespace stroke {

namespace {

constexpr std::uint32_t kFirstPointFlags = kPointNewLine | kPointClosed | kPointSameShape;  // 線の初めの点に付ける印
constexpr double kNoHandle = 1e-3;  // これより短いハンドルは、無いものとみなす (px)

struct Line {
    std::uint32_t first = 0, last = 0;
};
Line line_of(const PathData& path, std::uint32_t index) {
    Line l{index, index};
    while (l.first > 0 && (path.points[l.first].flags & kPointNewLine) == 0) --l.first;
    while (l.last + 1 < path.count && (path.points[l.last + 1].flags & kPointNewLine) == 0) ++l.last;
    return l;
}

// l の線が閉じているか
bool closed(const PathData& path, const Line& l) { return (path.flags & kPathClosed) != 0 || (path.points[l.first].flags & kPointClosed) != 0; }

Vec3 handle(const PathPoint& p, Side side) { return side == Side::In ? in_handle(p) : out_handle(p); }
void set_handle(PathPoint& p, Side side, const Vec3& v) { side == Side::In ? set_in_handle(p, v) : set_out_handle(p, v); }
Side other(Side side) { return side == Side::In ? Side::Out : Side::In; }

std::optional<std::uint32_t> neighbor(const PathData& path, std::uint32_t index, Side side) {
    return side == Side::In ? previous_point(path, index) : next_point(path, index);
}

// 点の番号 at に、新しい点を入れる
bool make_room(PathData& path, std::uint32_t at, const PathPoint& p) {
    if (path.count >= kMaxPathPoints || at > path.count) return false;
    std::copy_backward(path.points + at, path.points + path.count, path.points + path.count + 1);
    path.points[at] = p;
    ++path.count;
    return true;
}

// 動かしても、保存できる値のままか
bool fits(const PathData& path) { return check_path_data(&path, sizeof(path)) == PathProblem::None; }

// change を試して、壊れた値になるなら元に戻す
template <typename Change>
bool attempt(PathData& path, Change change) {
    const PathData before = path;
    if (change() && fits(path)) return true;
    path = before;
    return false;
}

// 点の前と後ろの、線を平面で 1px 進む間の奥行きの変わり方。なめらかな点では同じ値にする。
// 行き過ぎて波打たないように、奥行きの山と谷では 0 にし、前後の区間の傾きの 2 倍までにする
struct DepthSlopes {
    double in = 0, out = 0;
};
DepthSlopes depth_slopes(const PathData& path, std::uint32_t index) {
    const PathPoint& p = path.points[index];
    // to へ向かう区間の、平面での長さと、奥行きの差
    const auto run = [&](std::optional<std::uint32_t> from, std::optional<std::uint32_t> to) {
        PathPoint a = path.points[*from], b = path.points[*to];
        const double rise = static_cast<double>(b.z) - a.z;
        a.z = b.z = 0;
        a.oz = b.iz = 0;
        return std::pair{std::max(ArcLength(segment_between(a, b)).total(), 1.0), rise};
    };
    const auto before = previous_point(path, index), after = next_point(path, index);
    DepthSlopes s;
    const auto [in_length, in_rise] = before ? run(before, index) : std::pair{0.0, 0.0};
    const auto [out_length, out_rise] = after ? run(index, after) : std::pair{0.0, 0.0};
    if (before) s.in = in_rise / in_length;
    if (after) s.out = out_rise / out_length;
    if (!before || !after || (p.flags & kPointSmooth) == 0) return s;
    if (s.in * s.out <= 0.0) return {};
    const double even = (in_rise + out_rise) / (in_length + out_length);
    const double most = 2.0 * std::min(std::abs(s.in), std::abs(s.out));
    return {std::clamp(even, -most, most), std::clamp(even, -most, most)};
}

}  // namespace

std::optional<std::uint32_t> previous_point(const PathData& path, std::uint32_t index) {
    if (index >= path.count) return std::nullopt;
    const Line l = line_of(path, index);
    if (index > l.first) return index - 1;
    return l.last > l.first && closed(path, l) ? std::optional(l.last) : std::nullopt;
}

std::optional<std::uint32_t> next_point(const PathData& path, std::uint32_t index) {
    if (index >= path.count) return std::nullopt;
    const Line l = line_of(path, index);
    if (index < l.last) return index + 1;
    return l.last > l.first && closed(path, l) ? std::optional(l.first) : std::nullopt;
}

bool has_side(const PathData& path, std::uint32_t index, Side side) { return neighbor(path, index, side).has_value(); }

bool is_smooth(const PathData& path, std::uint32_t index) {
    if (index >= path.count) return false;
    const PathPoint& p = path.points[index];
    const bool in = has_side(path, index, Side::In), out = has_side(path, index, Side::Out);
    if (in && out) return (p.flags & kPointSmooth) != 0;
    return norm(in ? in_handle(p) : out ? out_handle(p) : Vec3{}) > kNoHandle;
}

Vec3 direction_at(const PathData& path, std::uint32_t index) {
    if (index >= path.count) return {1.0, 0.0, 0.0};
    const auto before = previous_point(path, index), after = next_point(path, index);
    Vec3 in, out;
    if (before) in = end_direction(segment_between(path.points[*before], path.points[index]));
    if (after) out = start_direction(segment_between(path.points[index], path.points[*after]));
    const Vec3 sum = in + out;
    if (norm(sum) > 1e-3) return unit(sum);
    return after ? out : before ? in : Vec3{1.0, 0.0, 0.0};
}

double place_of(const PathData& path, std::uint32_t index) {
    if (index >= path.count) return 0.0;
    const Line l = line_of(path, index);
    double before = 0.0, all = 0.0;
    for (std::uint32_t i = l.first; i <= l.last; ++i) {
        if (i == index) before = all;
        const auto to = next_point(path, i);
        if (to) all += ArcLength(segment_between(path.points[i], path.points[*to])).total();
    }
    return all > 0.0 ? before / all : 0.0;
}

std::optional<Vec3> segment_point(const PathData& path, std::uint32_t index, double t) {
    const auto to = next_point(path, index);
    if (!to) return std::nullopt;
    return point_at(segment_between(path.points[index], path.points[*to]), t);
}

bool move_handle(PathData& path, std::uint32_t index, Side side, float x, float y, bool single) {
    if (index >= path.count) return false;
    return attempt(path, [&] {
        PathPoint& p = path.points[index];
        Vec3 v = handle(p, side);
        const double before = std::hypot(v.x, v.y);
        v.x = static_cast<double>(x) - p.x;
        v.y = static_cast<double>(y) - p.y;
        if (before > kNoHandle) v.z *= std::hypot(v.x, v.y) / before;
        set_handle(p, side, v);
        path.selected = index;
        if (single) {
            p.flags &= ~kPointSmooth;
        } else if ((p.flags & kPointSmooth) != 0 && norm(v) > kNoHandle) {
            set_handle(p, other(side), unit(v) * -norm(handle(p, other(side))));
        }
        return true;
    });
}

std::optional<std::uint32_t> insert_point(PathData& path, std::uint32_t index, double t) {
    const auto to = next_point(path, index);
    if (!to || path.count >= kMaxPathPoints) return std::nullopt;
    const bool done = attempt(path, [&] {
        const Line l = line_of(path, index);
        // 太さとねじれも、今の線の途中の値にする
        Contour line;
        line.closed = closed(path, l);
        std::vector<double> at{0.0};
        double here = 0.0;
        for (std::uint32_t i = l.first; i <= l.last; ++i) {
            line.points.push_back(path.points[i]);
            const auto q = next_point(path, i);
            if (!q) break;
            const ArcLength length(segment_between(path.points[i], path.points[*q]));
            if (i == index) here = at.back() + length.at(t);
            at.push_back(at.back() + length.total());
        }
        const PointWidths widths(line, at, at.back());
        const auto [first, second] = split_at(segment_between(path.points[index], path.points[*to]), t);
        PathPoint p;
        set_position(p, first.p1);
        set_in_handle(p, first.c2 - first.p1);
        set_out_handle(p, second.c1 - second.p0);
        p.flags = kPointSmooth;
        p.width = static_cast<float>(widths.width(here));
        p.twist = static_cast<float>(widths.twist(here));
        set_out_handle(path.points[index], first.c1 - first.p0);
        set_in_handle(path.points[*to], second.c2 - second.p1);
        if (!make_room(path, index + 1, p)) return false;
        path.selected = index + 1;
        return true;
    });
    return done ? std::optional(index + 1) : std::nullopt;
}

std::optional<std::uint32_t> extend_line(PathData& path, std::uint32_t index, float x, float y) {
    if (index >= path.count) return std::nullopt;
    const Line l = line_of(path, index);
    if (closed(path, l)) return std::nullopt;
    if (index != l.first && index != l.last) return std::nullopt;
    const std::uint32_t at = index == l.last ? index + 1 : index;
    const bool done = attempt(path, [&] {
        PathPoint p;
        p.z = path.points[index].z;
        p.width = path.points[index].width;
        p.twist = path.points[index].twist;
        if (at == index) {  // 線の初めに足すとき、「ここから新しい線」の印は新しい点へ移す
            p.flags |= path.points[index].flags & kFirstPointFlags;
            path.points[index].flags &= ~kFirstPointFlags;
        }
        return make_room(path, at, p) && move_new_end(path, at, x, y);
    });
    return done ? std::optional(at) : std::nullopt;
}

bool move_new_end(PathData& path, std::uint32_t index, float x, float y) {
    if (index >= path.count) return false;
    const auto before = previous_point(path, index), after = next_point(path, index);
    if (before.has_value() == after.has_value()) return move_point(path, index, x, y);
    return attempt(path, [&] {
        if (!move_point(path, index, x, y)) return false;
        const Side side = before ? Side::Out : Side::In;  // 手前の点の、新しい点へ向かう側
        PathPoint &p = path.points[index], &near = path.points[before ? *before : *after];
        const Vec3 arrive = handle(near, other(side)), gap = position(p) - position(near);
        Vec3 leave;
        if (norm(arrive) > kNoHandle) {
            leave = unit(arrive) * -(norm(gap) / 3.0);
            near.flags |= kPointSmooth;
        }
        set_handle(near, side, leave);
        set_handle(p, other(side), norm(leave) > kNoHandle ? (leave - gap) * 0.5 : Vec3{});
        return true;
    });
}

bool set_point_depth(PathData& path, std::uint32_t index, float z) {
    if (index >= path.count || !std::isfinite(z)) return false;
    return attempt(path, [&] {
        const std::optional<std::uint32_t> around[3] = {previous_point(path, index), index, next_point(path, index)};
        DepthSlopes before[3], after[3];
        for (std::size_t i = 0; i < 3; ++i) before[i] = around[i] ? depth_slopes(path, *around[i]) : DepthSlopes{};
        path.points[index].z = std::clamp(z, -kMaxDepth, kMaxDepth);
        path.selected = index;
        for (std::size_t i = 0; i < 3; ++i) after[i] = around[i] ? depth_slopes(path, *around[i]) : DepthSlopes{};
        for (std::size_t i = 0; i < 3; ++i) {
            if (!around[i] || (i == 2 && around[0] == around[2])) continue;  // 点が 2 個の閉じた線では、前と次が同じ点
            PathPoint& p = path.points[*around[i]];
            Vec3 in = in_handle(p), out = out_handle(p);
            in.z -= (after[i].in - before[i].in) * std::hypot(in.x, in.y);
            out.z += (after[i].out - before[i].out) * std::hypot(out.x, out.y);
            set_in_handle(p, in);
            set_out_handle(p, out);
        }
        return true;
    });
}

bool set_point_width(PathData& path, std::uint32_t index, float width) {
    if (index >= path.count || !std::isfinite(width)) return false;
    path.points[index].width = std::clamp(width, 0.0f, kMaxPointWidth);
    path.selected = index;
    return true;
}

bool turn_point_twist(PathData& path, std::uint32_t index, float degrees) {
    if (index >= path.count || !std::isfinite(degrees)) return false;
    float& twist = path.points[index].twist;
    twist = std::clamp(twist + std::remainder(degrees - twist, 360.0f), -kMaxTwist, kMaxTwist);
    path.selected = index;
    return true;
}

bool add_point(PathData& path) {
    if (path.count == 0) return false;
    path.selected = std::min(path.selected, path.count - 1);
    const std::uint32_t index = path.selected;
    if (next_point(path, index)) return insert_point(path, index, 0.5).has_value();
    const auto before = previous_point(path, index);
    const double last = before ? ArcLength(segment_between(path.points[*before], path.points[index])).total() : 200.0;
    const Vec3 q = position(path.points[index]) + direction_at(path, index) * std::clamp(last * 0.5, 60.0, 300.0);
    return extend_line(path, index, static_cast<float>(q.x), static_cast<float>(q.y)).has_value();
}

bool remove_point(PathData& path) {
    if (path.count == 0) return false;
    const std::uint32_t index = std::min(path.selected, path.count - 1);
    const Line l = line_of(path, index);
    if (l.last - l.first < 2) return false;
    if (index == l.first) path.points[index + 1].flags |= path.points[index].flags & kFirstPointFlags;
    std::copy(path.points + index + 1, path.points + path.count, path.points + index);
    --path.count;
    path.points[path.count] = PathPoint{};
    path.selected = index > l.first ? index - 1 : index;
    return true;
}

bool toggle_smooth(PathData& path) {
    if (path.count == 0) return false;
    path.selected = std::min(path.selected, path.count - 1);
    const std::uint32_t index = path.selected;
    const auto before = previous_point(path, index), after = next_point(path, index);
    if (!before && !after) return false;
    return attempt(path, [&] {
        PathPoint& p = path.points[index];
        if (is_smooth(path, index)) {
            p.flags &= ~kPointSmooth;
            set_in_handle(p, {});
            set_out_handle(p, {});
            return true;
        }
        const auto toward = [&](std::uint32_t q, Side side) {  // 隣の点の方 (隣のハンドルが出ていれば、その先) へ
            const PathPoint& n = path.points[q];
            return position(n) + handle(n, other(side)) - position(p);
        };
        if (!before || !after) {
            const Side side = before ? Side::In : Side::Out;
            const std::uint32_t q = before ? *before : *after;
            set_handle(p, side, unit(toward(q, side)) * (norm(position(path.points[q]) - position(p)) / 3.0));
            return norm(handle(p, side)) > kNoHandle;
        }
        const Vec3 in = in_handle(p), out = out_handle(p);
        const bool keep = norm(in) > kNoHandle && norm(out) > kNoHandle;  // 片側だけ動かした後なら、長さを残して向きだけそろえる
        Vec3 along = keep ? unit(out) - unit(in) : position(path.points[*after]) - position(path.points[*before]);
        if (norm(along) <= kNoHandle) along = position(path.points[*after]) - position(p);
        if (norm(along) <= kNoHandle) return false;
        set_in_handle(p, unit(along) * -(keep ? norm(in) : norm(position(path.points[*before]) - position(p)) / 3.0));
        set_out_handle(p, unit(along) * (keep ? norm(out) : norm(position(path.points[*after]) - position(p)) / 3.0));
        p.flags |= kPointSmooth;
        return true;
    });
}

bool path_from(const Path& path, PathData& out) {
    std::size_t count = 0, lines = 0, loops = 0;
    for (const Contour& c : path) {
        if (c.points.empty()) continue;
        count += c.points.size();
        ++lines;
        if (c.closed) ++loops;
    }
    if (count == 0 || count > kMaxPathPoints) return false;
    PathData made;
    std::fill(std::begin(made.points), std::end(made.points), PathPoint{});
    made.count = 0;
    made.flags = loops == lines ? kPathClosed : 0;
    const Contour* before = nullptr;
    for (const Contour& c : path) {
        const std::uint32_t first = made.count;
        for (const PathPoint& p : c.points) {
            made.points[made.count] = p;
            made.points[made.count++].flags &= ~kFirstPointFlags;
        }
        if (c.points.empty()) continue;
        if (before) made.points[first].flags |= kPointNewLine | (before->letter == c.letter ? kPointSameShape : 0u);
        before = &c;
        if (c.closed && loops < lines) made.points[first].flags |= kPointClosed;
    }
    if (!fits(made)) return false;
    out = made;
    return true;
}

}  // namespace stroke
