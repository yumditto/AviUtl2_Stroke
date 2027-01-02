#include "stroke/path.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

#include "stroke/bezier.hpp"

namespace stroke {

namespace {

constexpr double kTiny = 1e-3;    // これより短い区間は、点とみなす (px)
constexpr int kMaxDepth = 18;     // 1 つの曲線を分ける回数の上限 (その前に kTiny で止まる)
constexpr double kTwistStep = 6.0;  // 立体の帯の 1 区間で、ねじれてよい角度 (度)
constexpr double kMaxTurn = 0.6;  // 折れ線の 1 区間で曲がってよい角度 (細い線でも形が分かるように)

double angle_between(const Vec3& a, const Vec3& b) {
    const Vec3 c{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    return std::atan2(norm(c), dot(a, b));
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
    Builder(const Vec3& start, double tolerance, double radius)
        : tolerance_(std::max(tolerance, 1e-3)), radius_(std::max(radius, 0.0)) {
        points.emplace_back();
        points[0].p = start;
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
        const auto [first, second] = split_at(c, 0.5);
        add(first, depth + 1);
        add(second, depth + 1);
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

// 点ごとの太さとねじれを、曲線の点に入れる。太さやねじれが変わる所では、縁のずれが上限に収まるように点を足す
void apply_point_widths(std::vector<FlatPoint>& pts, const PointWidths& widths, const Ribbon& ribbon, double tolerance, double half_width) {
    const double length = pts.back().s;
    const auto twist = [&](double s) { return widths.twist(s) + ribbon.at(length > 0.0 ? s / length : 0.0); };
    const auto at = [&](double s) {
        const double w = std::max(widths.width(s), 0.0);
        return ribbon.on && !ribbon.solid ? w * std::abs(std::cos(twist(s) * std::numbers::pi / 180.0)) : w;
    };
    const auto turned = [&](double s) { return ribbon.solid ? twist(s) : 0.0; };
    std::vector<FlatPoint> out;
    out.reserve(pts.size());
    for (std::size_t i = 0; i < pts.size(); ++i) {
        pts[i].width = at(pts[i].s);
        pts[i].twist = turned(pts[i].s);
        if (i == 0) {
            out.push_back(pts[0]);
            continue;
        }
        const FlatPoint &a = pts[i - 1], &b = pts[i];
        const auto split = [&](auto&& self, double s0, double w0, double s1, double w1, int depth) -> void {
            double worst = 0.0;
            for (const double x : {0.25, 0.5, 0.75}) worst = std::max(worst, std::abs(at(s0 + (s1 - s0) * x) - (w0 + (w1 - w0) * x)));
            if (depth >= 8 || s1 - s0 < 0.1 || worst * half_width <= tolerance) return;
            const double m = (s0 + s1) * 0.5, wm = at(m);
            self(self, s0, w0, m, wm, depth + 1);
            out.push_back(between(a, b, m));
            out.back().width = wm;
            out.back().twist = turned(m);
            self(self, m, wm, s1, w1, depth + 1);
        };
        // 何度も回るねじれを飛ばさないように、初めから区切っておく
        const double turn = ribbon.on ? std::abs(twist(b.s) - twist(a.s)) : 0.0;
        const int count = std::clamp(static_cast<int>(std::ceil(turn / (ribbon.solid ? kTwistStep : 45.0))), 1, ribbon.solid ? 1024 : 256);
        double s0 = a.s, w0 = a.width;
        for (int k = 1; k <= count; ++k) {
            const double s1 = k == count ? b.s : a.s + (b.s - a.s) * k / count, w1 = k == count ? b.width : at(s1);
            split(split, s0, w0, s1, w1, 0);
            if (k < count) {
                out.push_back(between(a, b, s1));
                out.back().width = w1;
                out.back().twist = turned(s1);
            }
            s0 = s1;
            w0 = w1;
        }
        out.push_back(b);
    }
    pts = std::move(out);
}

}  // namespace

PointWidths::PointWidths(const Contour& contour, const std::vector<double>& at, double length) {
    const std::vector<PathPoint>& points = contour.points;
    const auto same = [&](const PathPoint& p) { return p.width == points[0].width && p.twist == points[0].twist; };
    constant_ = std::all_of(points.begin(), points.end(), same);
    const auto add = [&](double s, const PathPoint& p) {
        if (!width_.empty() && s - width_.back().t < 1e-6) return;  // 同じ場所に重なった点は、先の方を使う
        width_.push_back({s, p.width});
        twist_.push_back({s, p.twist});
    };
    if (points.empty()) return;
    const std::size_t n = points.size();
    const bool loop = contour.closed && n > 1 && length > 0.0;
    if (loop) add(at[n - 1] - length, points[n - 1]);  // 閉じ目でもなめらかにつながるように、前後の点も入れる
    for (std::size_t i = 0; i < n; ++i) add(at[i], points[i]);
    if (loop) {
        add(length, points[0]);
        add(length + at[1], points[1]);
    }
}

double PointWidths::width(double s) const { return smooth_curve(width_, s); }
double PointWidths::twist(double s) const { return smooth_curve(twist_, s); }

FlatPoint between(const FlatPoint& a, const FlatPoint& b, double s) {
    const double t = b.s > a.s ? (s - a.s) / (b.s - a.s) : 0.0;
    FlatPoint m;
    m.p = a.p + (b.p - a.p) * t;
    const Vec3 d = a.out + (b.in - a.out) * t;
    m.in = m.out = norm(d) > 1e-6 ? unit(d) : a.out;
    m.s = s;
    m.width = a.width + (b.width - a.width) * t;
    m.twist = a.twist + (b.twist - a.twist) * t;
    const Vec3 side = a.side + (b.side - a.side) * t;
    m.side = norm(side) > 1e-6 ? unit(side) : a.side;
    return m;
}

Path to_path(const PathData& data) {
    Path path;
    for (std::uint32_t i = 0; i < std::min(data.count, kMaxPathPoints); ++i) {
        const PathPoint& p = data.points[i];
        if (path.empty() || (p.flags & 2u) != 0) {
            Contour line;
            line.closed = (data.flags & 1u) != 0 || (p.flags & 4u) != 0;
            line.letter = path.empty() ? 0 : path.back().letter + ((p.flags & 8u) != 0 ? 0 : 1);
            path.push_back(std::move(line));
        }
        path.back().points.push_back(p);
    }
    return path;
}

std::vector<FlatContour> flatten(const Path& path, double tolerance, double radius, const Ribbon& ribbon) {
    std::vector<FlatContour> out;
    out.reserve(path.size());
    for (const Contour& contour : path) {
        const std::size_t n = contour.points.size();
        if (n == 0) continue;
        Builder b(position(contour.points[0]), tolerance, radius);
        std::vector<FlatPoint>& pts = b.points;
        const std::size_t segments = contour.closed && n > 1 ? n : n - 1;
        std::vector<double> at(1, 0.0);  // 点の場所 (線の初めからの長さ)
        for (std::size_t i = 0; i < segments; ++i) {
            b.add(segment_between(contour.points[i], contour.points[(i + 1) % n]));
            at.push_back(pts.back().s);
        }
        const PointWidths widths(contour, at, pts.back().s);
        double widest = 1.0;
        for (const PathPoint& p : contour.points) widest = std::max(widest, static_cast<double>(p.width));
        if (widths.constant() && (!ribbon.on || (contour.points[0].twist == 0.0f && ribbon.start == 0.0 && ribbon.end == 0.0))) {
            for (FlatPoint& p : pts) p.width = contour.points[0].width;
        } else {
            apply_point_widths(pts, widths, ribbon, std::max(tolerance, 1e-3), std::max(radius, 0.0) / widest);
        }
        FlatContour f;
        f.closed = contour.closed && pts.size() > 1;
        f.line = static_cast<int>(&contour - path.data());
        f.letter = contour.letter;
        f.even_odd = contour.even_odd;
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
