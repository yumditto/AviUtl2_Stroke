#include "stroke/outline.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "stroke/path_edit.hpp"

namespace stroke {

namespace {

constexpr double kSamePlace = 1e-4;  // 線の大きさに対する割合ではなく、座標の差。float の丸めと同じくらい

// まっすぐな区間か。制御点が線の上にあり、行ったり来たりしない
bool is_straight(const Cubic& c) {
    const Vec3 d = c.p1 - c.p0;
    const double n = norm(d);
    if (n <= 0.0) return false;
    const auto near_line = [&](const Vec3& q) {
        const Vec3 v = q - c.p0;
        const double along = dot(v, d) / (n * n);
        return along >= -1e-6 && along <= 1.0 + 1e-6 && norm(v - d * along) <= n * 1e-4;
    };
    return near_line(c.c1) && near_line(c.c2);
}

template <typename Visit>
void each_segment(const Contour& c, Visit visit) {
    const std::size_t n = c.points.size(), count = c.closed && n > 1 ? n : n > 0 ? n - 1 : 0;
    for (std::size_t i = 0; i < count; ++i) visit(segment_between(c.points[i], c.points[(i + 1) % n]));
}

}  // namespace

void ContourBuilder::move_to(const Vec3& p) {
    line_ = {};
    line_.points.emplace_back();
    set_position(line_.points[0], p);
}

void ContourBuilder::line_to(const Vec3& p) {
    if (line_.points.empty()) return move_to(p);
    if (norm(p - position(line_.points.back())) <= kSamePlace) return;
    line_.points.emplace_back();
    set_position(line_.points.back(), p);
}

void ContourBuilder::cubic_to(const Vec3& c1, const Vec3& c2, const Vec3& p) {
    if (line_.points.empty()) return move_to(p);
    const Vec3 from = position(line_.points.back());
    if (norm(c1 - from) <= kSamePlace && norm(c2 - p) <= kSamePlace && norm(p - from) <= kSamePlace) return;
    if (is_straight({from, c1, c2, p})) return line_to(p);
    set_out_handle(line_.points.back(), c1 - from);
    line_.points.emplace_back();
    set_position(line_.points.back(), p);
    set_in_handle(line_.points.back(), c2 - p);
}

Contour ContourBuilder::finish(bool closed) {
    Contour c = std::exchange(line_, {});
    std::vector<PathPoint>& p = c.points;
    c.closed = closed && p.size() > 1;
    if (c.closed && p.size() > 2 && norm(position(p.back()) - position(p.front())) <= kSamePlace) {
        set_in_handle(p.front(), in_handle(p.back()));
        p.pop_back();
    }
    // 両側のハンドルが一直線の点は、編集するときに「なめらか」として扱う
    for (std::size_t i = 0; i < p.size(); ++i) {
        const Vec3 in = in_handle(p[i]), out = out_handle(p[i]);
        const double a = norm(in), b = norm(out);
        const bool inner = c.closed || (i > 0 && i + 1 < p.size());
        if (inner && a > 1e-3 && b > 1e-3 && dot(in, out) < -a * b * 0.9998) p[i].flags |= kPointSmooth;
    }
    return c;
}

double signed_area(const Contour& contour) {
    double twice = 0.0;
    const auto cross = [](const Vec3& a, const Vec3& b) { return a.x * b.y - a.y * b.x; };
    each_segment(contour, [&](const Cubic& c) {
        // 3 次ベジェと原点が囲む広さ (グリーンの定理で、ちょうどの値)
        twice += (cross(c.p0, c.c1) * 6.0 + cross(c.p0, c.c2) * 3.0 + cross(c.p0, c.p1) + cross(c.c1, c.c2) * 3.0 + cross(c.c1, c.p1) * 3.0 +
                  cross(c.c2, c.p1) * 6.0) / 10.0;
    });
    return twice * 0.5;
}

void reverse(Contour& contour) {
    std::vector<PathPoint>& p = contour.points;
    if (p.size() < 2) return;
    std::reverse(contour.closed ? p.begin() + 1 : p.begin(), p.end());
    for (PathPoint& q : p) {
        std::swap(q.ix, q.ox);
        std::swap(q.iy, q.oy);
        std::swap(q.iz, q.oz);
    }
}

void face_clockwise(Path& outline) {
    double largest = 0.0;
    for (const Contour& c : outline) {
        const double area = signed_area(c);
        if (std::abs(area) > std::abs(largest)) largest = area;
    }
    if (largest >= 0.0) return;
    for (Contour& c : outline) reverse(c);
}

Extent extent_of(const Path& path) {
    Extent e;
    bool any = false;
    const auto add = [&](const Vec3& p) {
        if (!any) e = {p.x, p.y, p.x, p.y};
        any = true;
        e = {std::min(e.left, p.x), std::min(e.top, p.y), std::max(e.right, p.x), std::max(e.bottom, p.y)};
    };
    for (const Contour& c : path) {
        if (!c.points.empty()) add(position(c.points[0]));
        each_segment(c, [&](const Cubic& s) {
            add(s.p1);
            // 向きが縦か横になる所 (速さの x か y が 0)
            const auto turn = [&](double p0, double p1, double p2, double p3) {
                const double a = p3 - p0 + 3.0 * (p1 - p2), b = 2.0 * (p0 - 2.0 * p1 + p2), k = p1 - p0;
                const auto at = [&](double t) {
                    if (t > 0.0 && t < 1.0) add(point_at(s, t));
                };
                if (std::abs(a) < 1e-12) {
                    if (std::abs(b) > 1e-12) at(-k / b);
                    return;
                }
                const double d = b * b - 4.0 * a * k;
                if (d < 0.0) return;
                at((-b + std::sqrt(d)) / (2.0 * a));
                at((-b - std::sqrt(d)) / (2.0 * a));
            };
            turn(s.p0.x, s.c1.x, s.c2.x, s.p1.x);
            turn(s.p0.y, s.c1.y, s.c2.y, s.p1.y);
        });
    }
    return e;
}

}  // namespace stroke
