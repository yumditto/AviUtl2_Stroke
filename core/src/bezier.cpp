#include "stroke/bezier.hpp"

#include <algorithm>
#include <cmath>

namespace stroke {

double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
double norm(const Vec3& a) { return std::sqrt(dot(a, a)); }
Vec3 unit(const Vec3& v) {
    const double n = norm(v);
    return n > 0.0 ? v * (1.0 / n) : Vec3{};
}

void set_position(PathPoint& p, const Vec3& v) {
    p.x = static_cast<float>(v.x);
    p.y = static_cast<float>(v.y);
    p.z = static_cast<float>(v.z);
}
void set_in_handle(PathPoint& p, const Vec3& v) {
    p.ix = static_cast<float>(v.x);
    p.iy = static_cast<float>(v.y);
    p.iz = static_cast<float>(v.z);
}
void set_out_handle(PathPoint& p, const Vec3& v) {
    p.ox = static_cast<float>(v.x);
    p.oy = static_cast<float>(v.y);
    p.oz = static_cast<float>(v.z);
}

Cubic segment_between(const PathPoint& from, const PathPoint& to) {
    const Vec3 p0 = position(from), p1 = position(to);
    return {p0, p0 + out_handle(from), p1 + in_handle(to), p1};
}

Vec3 point_at(const Cubic& c, double t) {
    const double u = 1.0 - t;
    return c.p0 * (u * u * u) + c.c1 * (3.0 * u * u * t) + c.c2 * (3.0 * u * t * t) + c.p1 * (t * t * t);
}

std::pair<Cubic, Cubic> split_at(const Cubic& c, double t) {
    const auto mix = [t](const Vec3& a, const Vec3& b) { return a + (b - a) * t; };
    const Vec3 a = mix(c.p0, c.c1), m = mix(c.c1, c.c2), b = mix(c.c2, c.p1);
    const Vec3 am = mix(a, m), mb = mix(m, b), q = mix(am, mb);
    return {{c.p0, a, am, q}, {q, mb, b, c.p1}};
}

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

ArcLength::ArcLength(const Cubic& c)
    : a_((c.p1 - c.p0 + (c.c1 - c.c2) * 3.0) * 3.0), b_((c.p0 - c.c1 * 2.0 + c.c2) * 6.0), c_((c.c1 - c.p0) * 3.0) {
    for (std::size_t i = 0; i < kSteps; ++i) {
        sums_[i + 1] = sums_[i] + piece(static_cast<double>(i) / kSteps, static_cast<double>(i + 1) / kSteps);
    }
}

// 5 点のガウス求積
double ArcLength::piece(double t0, double t1) const {
    static constexpr double kAt[] = {0.0, 0.5384693101056831, -0.5384693101056831, 0.9061798459386640, -0.9061798459386640};
    static constexpr double kWeight[] = {0.5688888888888889, 0.4786286704993665, 0.4786286704993665, 0.2369268850561891, 0.2369268850561891};
    const double middle = (t0 + t1) * 0.5, half = (t1 - t0) * 0.5;
    double sum = 0.0;
    for (std::size_t i = 0; i < 5; ++i) {
        const double t = middle + half * kAt[i];
        sum += kWeight[i] * norm(a_ * (t * t) + b_ * t + c_);
    }
    return sum * half;
}

double ArcLength::at(double t) const {
    t = std::clamp(t, 0.0, 1.0);
    const std::size_t i = std::min(static_cast<std::size_t>(t * kSteps), kSteps - 1);
    return sums_[i] + piece(static_cast<double>(i) / kSteps, t);
}

double ArcLength::t_at(double length) const {
    if (!(length > 0.0)) return 0.0;
    if (length >= total()) return 1.0;
    const std::size_t i = static_cast<std::size_t>(std::upper_bound(sums_.begin(), sums_.end(), length) - sums_.begin()) - 1;
    double lo = static_cast<double>(i) / kSteps, hi = static_cast<double>(i + 1) / kSteps;
    const double start = lo;
    for (int k = 0; k < 30; ++k) {
        const double m = (lo + hi) * 0.5;
        (sums_[i] + piece(start, m) < length ? lo : hi) = m;
    }
    return (lo + hi) * 0.5;
}

}  // namespace stroke
