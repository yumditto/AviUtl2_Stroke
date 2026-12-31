#include "stroke/shapes.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace stroke {

namespace {

constexpr double kPi = std::numbers::pi;

struct Vec2 {
    double x = 0, y = 0;
};
Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
Vec2 operator*(Vec2 a, double k) { return {a.x * k, a.y * k}; }
double norm(Vec2 a) { return std::hypot(a.x, a.y); }

PathPoint point(Vec2 p, Vec2 in = {}, Vec2 out = {}, bool smooth = false) {
    PathPoint q;
    q.x = static_cast<float>(p.x);
    q.y = static_cast<float>(p.y);
    q.ix = static_cast<float>(in.x);
    q.iy = static_cast<float>(in.y);
    q.ox = static_cast<float>(out.x);
    q.oy = static_cast<float>(out.y);
    q.flags = smooth ? 1u : 0u;
    return q;
}

// 式で書いた曲線を、位置と速さの合うベジェにする。at(t) = 位置、velocity(t) = t で微分した向き
template <typename At, typename Velocity>
Contour fit(int segments, bool closed, At at, Velocity velocity) {
    Contour c;
    c.closed = closed;
    const int count = closed ? segments : segments + 1;
    const double h = 1.0 / segments;
    for (int i = 0; i < count; ++i) {
        const double t = i * h;
        const Vec2 v = velocity(t) * (h / 3.0);
        const bool first = !closed && i == 0, last = !closed && i == segments;
        c.points.push_back(point(at(t), first ? Vec2{} : v * -1.0, last ? Vec2{} : v, !first && !last));
    }
    return c;
}

// 楕円の一部。角度は真上から時計回り (ラジアン)
Contour ellipse(double rx, double ry, double from, double sweep, bool closed) {
    // 円弧のベジェは 45 度ずつ。ハンドルの長さは、真ん中がちょうど円に乗る値 (半径 1000px でもずれは 0.01px より小さい)
    const int n = closed ? 8 : std::max(1, static_cast<int>(std::ceil(std::abs(sweep) / (kPi / 4.0) - 1e-9)));
    const double step = sweep / n;
    const double handle = 4.0 / 3.0 * std::tan(step / 4.0) / (step != 0.0 ? step : 1.0);  // 速さに対する長さ
    const auto at = [=](double t) { return Vec2{rx * std::sin(from + sweep * t), -ry * std::cos(from + sweep * t)}; };
    const auto velocity = [=](double t) {
        const double k = handle * 3.0 * sweep;  // fit() が区間の数と 3 で割る
        return Vec2{rx * std::cos(from + sweep * t), ry * std::sin(from + sweep * t)} * k;
    };
    return fit(n, closed, at, velocity);
}

// 角のある閉じた形。角を半径 radius の円弧に置き換える (隣の角と重ならない大きさまで)
Contour rounded(const std::vector<Vec2>& corners, double radius) {
    Contour c;
    c.closed = true;
    const std::size_t n = corners.size();
    for (std::size_t i = 0; i < n; ++i) {
        const Vec2 p = corners[i], a = corners[(i + n - 1) % n] - p, b = corners[(i + 1) % n] - p;
        const double la = norm(a), lb = norm(b);
        const double cosine = la > 0.0 && lb > 0.0 ? std::clamp((a.x * b.x + a.y * b.y) / (la * lb), -1.0, 1.0) : 1.0;
        const double half = std::acos(cosine) * 0.5;  // 角の半分の角度
        const double cut = std::min(radius / std::max(std::tan(half), 1e-6), std::min(la, lb) * 0.5);  // 角から円弧の始まりまで
        if (radius <= 0.0 || cut < 1e-3 || half > kPi * 0.5 - 1e-3) {
            c.points.push_back(point(p));
            continue;
        }
        const double r = cut * std::tan(half);  // 辺が短いときは、半径を小さくする
        const double handle = 4.0 / 3.0 * std::tan((kPi - 2.0 * half) / 4.0) * r;
        const Vec2 ua = a * (1.0 / la), ub = b * (1.0 / lb);
        c.points.push_back(point(p + ua * cut, {}, ua * -handle, true));
        c.points.push_back(point(p + ub * cut, ub * -handle, {}, true));
    }
    return c;
}

Contour heart(double w, double h) {
    // (点, 出るハンドルの先, 次の点へ入るハンドルの先) の並び。上のくぼみ → 右 → 下の先 → 左
    // 元: yumditto/AviUtl2_Element3D core/src/scene3d/profile.cpp (024efc0) の heart()
    static constexpr Vec2 kPoints[] = {
        {0.0, -0.55},                                   //
        {0.12, -0.95},  {0.55, -1.05},  {0.82, -0.88},  //
        {1.12, -0.68},  {1.05, -0.15},  {0.72, 0.22},   //
        {0.45, 0.52},   {0.15, 0.72},   {0.0, 1.0},     //
        {-0.15, 0.72},  {-0.45, 0.52},  {-0.72, 0.22},  //
        {-1.05, -0.15}, {-1.12, -0.68}, {-0.82, -0.88}, //
        {-0.55, -1.05}, {-0.12, -0.95}, {0.0, -0.55},
    };
    // 上の表の形が収まる範囲 (曲線を細かく調べた値)
    static constexpr double kHalfWidth = 1.010517, kTop = -0.959365, kBottom = 1.0;
    const double sx = w * 0.5 / kHalfWidth, sy = h / (kBottom - kTop), mid = (kTop + kBottom) * 0.5;
    const auto place = [&](Vec2 p) { return Vec2{p.x * sx, (p.y - mid) * sy}; };
    Contour c;
    c.closed = true;
    for (std::size_t i = 0; i < 6; ++i) {
        const Vec2 p = place(kPoints[i * 3]), out = place(kPoints[i * 3 + 1]), in = place(kPoints[(i == 0 ? 6 : i) * 3 - 1]);
        c.points.push_back(point(p, in - p, out - p, i != 0 && i != 3));
    }
    return c;
}

double sane(float v, double lo, double hi, double fallback) {
    return std::isfinite(v) ? std::clamp(static_cast<double>(v), lo, hi) : fallback;
}

}  // namespace

Contour make_shape(const ShapeParams& params) {
    const double w = sane(params.width, 0.0, 1.0e5, 0.0), h = sane(params.height, 0.0, 1.0e5, 0.0);
    const double rx = w * 0.5, ry = h * 0.5;
    const double corner = sane(params.corner, 0.0, 1.0e5, 0.0);
    const int sides = std::clamp(params.sides, kMinSides, kMaxSides);
    switch (params.kind) {
        case ShapeKind::Line: return {{point({-rx, 0.0}), point({rx, 0.0})}, false};
        case ShapeKind::Circle: return ellipse(rx, ry, 0.0, 2.0 * kPi, true);
        case ShapeKind::Arc: {
            const double from = sane(params.start_angle, -1.0e6, 1.0e6, 0.0) * kPi / 180.0;
            const double sweep = sane(params.sweep_angle, -360.0, 360.0, 0.0) * kPi / 180.0;
            return ellipse(rx, ry, from, sweep, std::abs(sweep) >= 2.0 * kPi - 1e-9);
        }
        case ShapeKind::Rectangle: return rounded({{-rx, -ry}, {rx, -ry}, {rx, ry}, {-rx, ry}}, corner);
        case ShapeKind::Polygon:
        case ShapeKind::Star: {
            const bool star = params.kind == ShapeKind::Star;
            const double inner = sane(params.inner, 0.0, 100.0, 45.0) / 100.0;
            const int n = star ? sides * 2 : sides;
            std::vector<Vec2> corners;
            for (int i = 0; i < n; ++i) {
                const double a = 2.0 * kPi * i / n, k = star && i % 2 != 0 ? inner : 1.0;
                corners.push_back({rx * k * std::sin(a), -ry * k * std::cos(a)});
            }
            return rounded(corners, corner);
        }
        case ShapeKind::Heart: return heart(w, h);
        case ShapeKind::Wave: {
            const double turn = 2.0 * kPi * sane(params.waves, 0.0, kMaxWaves, 0.0);
            const int n = std::clamp(static_cast<int>(std::ceil(turn / (kPi / 4.0))), 1, static_cast<int>(kMaxPathPoints) - 1);
            return fit(n, false, [=](double t) { return Vec2{w * (t - 0.5), -ry * std::sin(turn * t)}; },
                       [=](double t) { return Vec2{w, -ry * turn * std::cos(turn * t)}; });
        }
        case ShapeKind::Infinity: {
            // ベルヌーイのレムニスケート。高さは式の形 (幅の 0.3536 倍) から、選んだ高さに伸ばす。真ん中から右上へ書き始める
            const double sy = std::numbers::sqrt2 * 2.0 * ry;
            const auto at = [=](double t) {
                const double a = 2.0 * kPi * t, d = 1.0 + std::cos(a) * std::cos(a);
                return Vec2{rx * std::sin(a) / d, -sy * std::sin(a) * std::cos(a) / d};
            };
            const auto velocity = [=](double t) {
                const double a = 2.0 * kPi * t, s = std::sin(a), c = std::cos(a), d = 1.0 + c * c, dd = -2.0 * c * s;
                return Vec2{rx * (c * d - s * dd) / (d * d), -sy * ((c * c - s * s) * d - s * c * dd) / (d * d)} * (2.0 * kPi);
            };
            return fit(24, true, at, velocity);
        }
        case ShapeKind::Helix: {
            // 手前 (z が小さい方) から始まる。円の分は円弧と同じベジェ、高さの分は同じ速さで上がる
            const double turn = 2.0 * kPi * sane(params.turns, 0.0, kMaxTurns, 0.0);
            const int n = std::clamp(static_cast<int>(std::ceil(turn / (kPi / 4.0) - 1e-9)), 1, static_cast<int>(kMaxPathPoints) - 1);
            Contour c = ellipse(rx, rx, 0.0, turn, false);
            const double rise = h / n;
            for (std::size_t i = 0; i < c.points.size(); ++i) {
                PathPoint& p = c.points[i];
                p.z = p.y;
                p.iz = p.iy;
                p.oz = p.oy;
                p.y = static_cast<float>(ry - rise * static_cast<double>(i));
                p.iy = static_cast<float>(i > 0 ? rise / 3.0 : 0.0);
                p.oy = static_cast<float>(i + 1 < c.points.size() ? -rise / 3.0 : 0.0);
            }
            return c;
        }
    }
    return {};
}

}  // namespace stroke
