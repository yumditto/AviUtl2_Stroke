#include "stroke/layout.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace stroke {

namespace {

constexpr double kSnap = 1e-4;       // 切る所が折れ線の点にこれより近ければ、その点で切る (px)
constexpr double kCloseEnough = 0.25;  // 閉じ目の太さの差がこれ以下なら、つながった線とみなす (px)

// 線の一部。[from, to] は線の上の場所 (px)、[seen_from, seen_to] は見えている範囲の中での位置 (0〜1)
struct Part {
    double from = 0, to = 0;
    double seen_from = 0, seen_to = 1;
};

FlatPoint between(const FlatPoint& a, const FlatPoint& b, double s) {
    const double t = b.s > a.s ? (s - a.s) / (b.s - a.s) : 0.0;
    const auto mix = [t](double x, double y) { return x + (y - x) * t; };
    FlatPoint m;
    m.p = {mix(a.p.x, b.p.x), mix(a.p.y, b.p.y), mix(a.p.z, b.p.z)};
    const Vec3 d{mix(a.out.x, b.in.x), mix(a.out.y, b.in.y), mix(a.out.z, b.in.z)};
    const double n = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    m.in = m.out = n > 1e-6 ? Vec3{d.x / n, d.y / n, d.z / n} : a.out;
    m.s = s;
    m.width = mix(a.width, b.width);
    return m;
}

// part の点。marks (小さい順、px) の場所にも点を足す
std::vector<FlatPoint> slice(const std::vector<FlatPoint>& pts, const Part& part, const std::vector<double>& marks) {
    std::vector<FlatPoint> out;
    const auto last = [&] { return out.back().s; };
    std::size_t i = 0;
    while (i + 2 < pts.size() && pts[i + 1].s <= part.from + kSnap) ++i;
    // 始まり。折れ線の点の上なら、その点をそのまま使う (角の向きが残る)
    if (part.from - pts[i].s <= kSnap) out.push_back(pts[i]);
    else if (pts[i + 1].s - part.from <= kSnap) out.push_back(pts[++i]);
    else out.push_back(between(pts[i], pts[i + 1], part.from));
    auto mark = std::upper_bound(marks.begin(), marks.end(), last() + kSnap);
    const auto add_marks = [&](const FlatPoint& a, const FlatPoint& b, double until) {
        for (; mark != marks.end() && *mark < until - kSnap; ++mark) {
            // とても短い線では、間を空ける
            if (*mark - last() > 0.02) out.push_back(between(a, b, *mark));
        }
    };
    for (; i + 1 < pts.size(); ++i) {
        const FlatPoint &a = pts[i], &b = pts[i + 1];
        const bool finish = b.s >= part.to - kSnap;
        add_marks(a, b, finish ? part.to : b.s);
        if (!finish) {
            if (b.s > last()) out.push_back(b);
            continue;
        }
        if (std::abs(b.s - part.to) <= kSnap) out.push_back(b);
        else if (part.to - last() > 0.0) out.push_back(between(a, b, part.to));
        break;
    }
    return out;
}

std::vector<Part> visible_parts(const Trim& trim, double length, bool& whole) {
    const auto sane = [](double v, double fallback) { return std::isfinite(v) ? v : fallback; };
    double a = std::clamp(sane(trim.start, 0.0), 0.0, 1.0), b = std::clamp(sane(trim.end, 1.0), 0.0, 1.0);
    if (a > b) std::swap(a, b);
    const double size = b - a, offset = std::clamp(sane(trim.offset, 0.0), -1.0e6, 1.0e6);
    whole = false;
    if (!(size > 0.0)) return {};
    a += offset;
    if (!trim.loop) {
        const double from = std::max(a, 0.0), to = std::min(a + size, 1.0);
        if (!(to > from)) return {};
        whole = from <= 0.0 && to >= 1.0;
        return {{from * length, to * length, 0.0, 1.0}};
    }
    a -= std::floor(a);
    if (a < 1e-9 || a > 1.0 - 1e-9) a = 0.0;  // 1 周ちょうどのずらしで、とても短い切れ端を作らない
    whole = size >= 1.0;
    if (a + size <= 1.0 + 1e-9) return {{a * length, std::min(a + size, 1.0) * length, 0.0, 1.0}};
    const double first = (1.0 - a) / size;
    return {{a * length, length, 0.0, first}, {0.0, (a + size - 1.0) * length, first, 1.0}};
}

// a の終わりと b の始まりが同じ場所のとき、1 本につなぐ
void join_onto(std::vector<FlatPoint>& a, const std::vector<FlatPoint>& b) {
    FlatPoint& seam = a.back();
    const FlatPoint& next = b.front();
    seam.out = next.out;
    seam.at_out = next.at_out;
    seam.width = std::max(seam.width, next.width);
    seam.round = seam.round || next.round;
    a.insert(a.end(), b.begin() + 1, b.end());
}

// 長さを、初めの点から数え直す
FlatContour finish(std::vector<FlatPoint> pts, bool closed) {
    double s = 0.0, before = pts.front().s;
    for (FlatPoint& p : pts) {
        s += p.s >= before ? p.s - before : p.s;  // 線の終わりから初めへつないだ所では、元の長さが 0 から始まる
        before = p.s;
        p.s = s;
    }
    return {std::move(pts), closed};
}

}  // namespace

std::vector<FlatContour> lay_out(const std::vector<FlatContour>& lines, const Layout& layout, double half_width, double tolerance) {
    std::vector<FlatContour> out;
    const std::vector<double> knots = width_knots(layout.width, half_width, tolerance);
    for (const FlatContour& line : lines) {
        if (line.points.empty()) continue;
        const double length = line.points.back().s;
        bool whole = false;
        std::vector<Part> parts = visible_parts(layout.trim, length, whole);
        if (parts.empty()) continue;
        if (line.points.size() < 2 || !(length > 0.0)) {  // 点だけの線。位置の真ん中の太さで描く
            FlatContour dot{{line.points.front()}, false};
            dot.points[0].width *= width_at(layout.width, 0.5);
            out.push_back(std::move(dot));
            continue;
        }
        // 全部が見えていて、どちらも「パス全体」が基準なら、ずらしても絵は変わらない
        if (whole && line.closed && layout.width_along == Along::Whole && layout.color_along == Along::Whole) parts = {{0.0, length, 0.0, 1.0}};

        std::vector<std::vector<FlatPoint>> pieces;
        for (const Part& part : parts) {
            const auto seen = [&](double s) { return part.seen_from + (part.seen_to - part.seen_from) * (s - part.from) / (part.to - part.from); };
            std::vector<double> marks;
            for (const double t : knots) {
                if (layout.width_along == Along::Whole) marks.push_back(t * length);
                else marks.push_back(part.from + (t - part.seen_from) / (part.seen_to - part.seen_from) * (part.to - part.from));
            }
            std::vector<FlatPoint> pts = slice(line.points, part, marks);
            for (FlatPoint& p : pts) {
                const double path_at = std::clamp(p.s / length, 0.0, 1.0), seen_at = std::clamp(seen(p.s), 0.0, 1.0);
                p.width *= width_at(layout.width, layout.width_along == Along::Whole ? path_at : seen_at);
                p.at_in = p.at_out = layout.color_along == Along::Whole ? path_at : seen_at;
            }
            pieces.push_back(std::move(pts));
        }
        // 閉じた線は、元の閉じ目でつなぐ。太さが急に変わる閉じ目はつながず、両方に端を付ける
        const auto meets = [&](const std::vector<FlatPoint>& a, const std::vector<FlatPoint>& b) {
            return line.closed && std::abs(a.back().width - b.front().width) * half_width <= kCloseEnough;
        };
        if (pieces.size() == 2 && meets(pieces[0], pieces[1])) {
            join_onto(pieces[0], pieces[1]);
            pieces.pop_back();
        } else if (pieces.size() == 2 && whole && meets(pieces[1], pieces[0])) {  // 元の閉じ目では切れ、見えている範囲の始まりではつながる
            join_onto(pieces[1], pieces[0]);
            pieces.erase(pieces.begin());
            whole = false;
        }
        const bool closed = whole && pieces.size() == 1 && meets(pieces[0], pieces[0]);
        if (closed) {
            FlatPoint &a = pieces[0].front(), &z = pieces[0].back();
            a.in = z.in;
            z.out = a.out;
            a.width = z.width = std::max(a.width, z.width);
            a.round = z.round = a.round || z.round;
        }
        for (std::vector<FlatPoint>& p : pieces) out.push_back(finish(std::move(p), closed));
    }
    return out;
}

Bounds line_bounds(const std::vector<FlatContour>& lines, double reach) {
    double left = 0, top = 0, right = 0, bottom = 0;
    bool any = false;
    for (const FlatContour& line : lines) {
        for (const FlatPoint& f : line.points) {
            if (!any) {
                left = right = f.p.x;
                top = bottom = f.p.y;
            }
            any = true;
            left = std::min(left, f.p.x);
            right = std::max(right, f.p.x);
            top = std::min(top, f.p.y);
            bottom = std::max(bottom, f.p.y);
        }
    }
    if (!any) return {};
    return {static_cast<float>(left - reach), static_cast<float>(top - reach), static_cast<float>(right + reach), static_cast<float>(bottom + reach)};
}

}  // namespace stroke
