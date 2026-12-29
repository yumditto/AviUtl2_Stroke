#include "stroke/path.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace stroke {

namespace {

constexpr double kTiny = 1e-3;    // これより短い区間は、点とみなす (px)
constexpr int kMaxDepth = 18;     // 1 つの曲線を分ける回数の上限 (その前に kTiny で止まる)
constexpr double kMaxTurn = 0.6;  // 折れ線の 1 区間で曲がってよい角度 (細い線でも形が分かるように)

Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(const Vec3& a, double k) { return {a.x * k, a.y * k, a.z * k}; }
double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
double norm(const Vec3& a) { return std::sqrt(dot(a, a)); }
Vec3 middle(const Vec3& a, const Vec3& b) { return (a + b) * 0.5; }

double angle_between(const Vec3& a, const Vec3& b) {
    const Vec3 c{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    return std::atan2(norm(c), dot(a, b));
}

Vec3 unit(const Vec3& v) { return v * (1.0 / norm(v)); }

struct Cubic {
    Vec3 p0, c1, c2, p1;
};

// 端での向き。ハンドルが点と重なっていれば、その次の点の向き
Vec3 start_direction(const Cubic& c) {
    for (const Vec3& q : {c.c1, c.c2, c.p1}) {
        if (norm(q - c.p0) > 1e-9) return unit(q - c.p0);
    }
    return {1.0, 0.0, 0.0};
}
Vec3 end_direction(const Cubic& c) {
    for (const Vec3& q : {c.c2, c.c1, c.p0}) {
        if (norm(c.p1 - q) > 1e-9) return unit(c.p1 - q);
    }
    return {1.0, 0.0, 0.0};
}

// 制御点を結んだ線の長さと、曲がる角度の合計。曲線そのものの長さと曲がりは、これより大きくならない
struct Hull {
    double length = 0, turn = 0;
};
Hull hull(const Cubic& c) {
    Hull h;
    Vec3 last;
    bool any = false;
    for (const Vec3& leg : {c.c1 - c.p0, c.c2 - c.c1, c.p1 - c.c2}) {
        const double n = norm(leg);
        if (n <= 1e-9) continue;
        h.length += n;
        if (any) h.turn += angle_between(last, leg);
        last = leg;
        any = true;
    }
    return h;
}

class Builder {
public:
    Builder(const Vec3& start, double width, double tolerance, double radius)
        : tolerance_(std::max(tolerance, 1e-3)), radius_(std::max(radius, 0.0)) {
        points.emplace_back();
        points[0].p = start;
        points[0].width = width;
    }

    // 今の点から曲線を足す
    void add(const Cubic& c, int depth = 0) {
        const Hull h = hull(c);
        if (h.length <= kTiny || depth >= kMaxDepth) {
            // とても小さいのに向きだけが変わる所 (カスプ)。長さは無いものとして、向きの変わりだけを残す
            if (depth > 0 && h.turn > 0.05) turn(start_direction(c), end_direction(c));
            return;
        }
        // 円弧とみなしたときの、線の外側の縁でのずれ: (長さ × 角度 + 太さの半分 × 角度²) ÷ 8
        if (h.turn <= kMaxTurn && (h.length * h.turn + radius_ * h.turn * h.turn) / 8.0 <= tolerance_) {
            line(c.p1, start_direction(c), end_direction(c));
            return;
        }
        const Vec3 a = middle(c.p0, c.c1), m = middle(c.c1, c.c2), b = middle(c.c2, c.p1);
        const Vec3 am = middle(a, m), mb = middle(m, b), q = middle(am, mb);
        add({c.p0, a, am, q}, depth + 1);
        add({q, mb, b, c.p1}, depth + 1);
    }

    std::vector<FlatPoint> points;
    bool has_direction = false;

private:
    void line(const Vec3& p, const Vec3& from, const Vec3& to) {
        FlatPoint& last = points.back();
        if (!has_direction) last.in = from;
        last.out = from;
        FlatPoint f;
        f.p = p;
        f.in = f.out = to;
        f.s = last.s + norm(p - last.p);
        points.push_back(f);
        has_direction = true;
    }

    void turn(const Vec3& from, const Vec3& to) {
        FlatPoint& last = points.back();
        if (!has_direction) last.in = from;
        last.out = to;
        last.round = true;
        has_direction = true;
    }

    double tolerance_, radius_;
};

Vec3 position(const PathPoint& p) { return {p.x, p.y, p.z}; }

}  // namespace

Path to_path(const PathData& data) {
    Path path;
    for (std::uint32_t i = 0; i < std::min(data.count, kMaxPathPoints); ++i) {
        const PathPoint& p = data.points[i];
        if (path.empty() || (p.flags & 2u) != 0) path.push_back({{}, (data.flags & 1u) != 0});
        path.back().points.push_back(p);
    }
    return path;
}

std::vector<FlatContour> flatten(const Path& path, double tolerance, double radius) {
    std::vector<FlatContour> out;
    for (const Contour& contour : path) {
        const std::size_t n = contour.points.size();
        if (n == 0) continue;
        Builder b(position(contour.points[0]), contour.points[0].width, tolerance, radius);
        std::vector<FlatPoint>& pts = b.points;
        const std::size_t segments = contour.closed && n > 1 ? n : n - 1;
        for (std::size_t i = 0; i < segments; ++i) {
            const PathPoint &from = contour.points[i], &to = contour.points[(i + 1) % n];
            const Vec3 p0 = position(from), p1 = position(to);
            const std::size_t first = pts.size() - 1;
            b.add({p0, p0 + Vec3{from.ox, from.oy, from.oz}, p1 + Vec3{to.ix, to.iy, to.iz}, p1});
            // 点の間の太さは、長さに比例して変える
            const double s0 = pts[first].s, s1 = pts.back().s;
            for (std::size_t k = first + 1; k < pts.size(); ++k) {
                pts[k].width = from.width + (static_cast<double>(to.width) - from.width) * (pts[k].s - s0) / (s1 - s0);
            }
        }
        FlatContour f;
        f.closed = contour.closed && pts.size() > 1;
        FlatPoint &a = pts.front(), &z = pts.back();
        if (!b.has_direction) a.in = a.out = {1.0, 0.0, 0.0};
        if (f.closed) {  // 閉じ目も、ふつうの点と同じ形でつなぐ
            z.p = a.p;
            a.in = z.in;
            z.out = a.out;
            a.round = z.round = a.round || z.round;
        }
        f.points = std::move(pts);
        out.push_back(std::move(f));
    }
    return out;
}

}  // namespace stroke
