#include "stroke/width.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <numbers>
#include <span>

namespace stroke {

namespace {

constexpr double kPi = std::numbers::pi;

// 形は自前で決めたもの。t = 0 が書き始め
double profile_at(WidthProfile profile, double t) {
    switch (profile) {
        case WidthProfile::Tear: return t * t * (3.0 - 2.0 * t);  // 細い尾から、丸い頭へ
        case WidthProfile::Leaf:  // 根元は丸く、始点から 3/8 の所が一番太く、先はとがる
            return std::pow(t, 0.75) * std::pow(1.0 - t, 1.25) / (std::pow(0.375, 0.75) * std::pow(0.625, 1.25));
        case WidthProfile::Brush: {                               // 押さえて入り、少し細くなり、払って終わる
            static constexpr CurveKnot k[] = {{0.0, 0.62}, {0.14, 1.0}, {0.45, 0.66}, {0.75, 0.58}, {1.0, 0.0}};
            return smooth_curve(k, t);
        }
        case WidthProfile::Tapered: {  // 両端の 1/4 だけが細くなる
            const double x = std::clamp(std::min(t, 1.0 - t) / 0.25, 0.0, 1.0);
            return std::sin(kPi * 0.5 * x);
        }
        case WidthProfile::Swell: return 0.2 + 0.8 * std::pow(t, 1.5);                      // 終点へ向かって太くなる
        case WidthProfile::Pulse: return 0.3 + 0.7 * (0.5 - 0.5 * std::cos(2.0 * kPi * 5.0 * t));  // 5 回ふくらむ
    }
    return 1.0;
}

double sane(double v, double fallback) { return std::isfinite(v) ? std::clamp(v, 0.0, 1.0e4) : fallback; }

}  // namespace

double smooth_curve(std::span<const CurveKnot> k, double t) {
    const std::size_t n = k.size();
    if (n == 0) return 1.0;
    if (n == 1 || t <= k.front().t) return k.front().v;
    if (t >= k.back().t) return k.back().v;
    const std::size_t i = static_cast<std::size_t>(std::upper_bound(k.begin(), k.end(), t, [](double x, const CurveKnot& q) { return x < q.t; }) - k.begin()) - 1;
    const auto length = [&](std::size_t j) { return k[j + 1].t - k[j].t; };
    const auto rise = [&](std::size_t j) { return (k[j + 1].v - k[j].v) / length(j); };
    const auto end_slope = [](double h0, double h1, double d0, double d1) {
        const double m = ((2.0 * h0 + h1) * d0 - h0 * d1) / (h0 + h1);
        if (m * d0 <= 0.0) return 0.0;
        return d0 * d1 < 0.0 && std::abs(m) > 3.0 * std::abs(d0) ? 3.0 * d0 : m;
    };
    const auto slope = [&](std::size_t j) {
        if (n == 2) return rise(0);
        if (j == 0) return end_slope(length(0), length(1), rise(0), rise(1));
        if (j == n - 1) return end_slope(length(n - 2), length(n - 3), rise(n - 2), rise(n - 3));
        const double a = rise(j - 1), b = rise(j), ha = length(j - 1), hb = length(j);
        if (a * b <= 0.0) return 0.0;
        const double wa = 2.0 * hb + ha, wb = hb + 2.0 * ha;
        return (wa + wb) / (wa / a + wb / b);
    };
    const double h = length(i), x = (t - k[i].t) / h, x2 = x * x, x3 = x2 * x;
    return (2 * x3 - 3 * x2 + 1) * k[i].v + (x3 - 2 * x2 + x) * h * slope(i) + (3 * x2 - 2 * x3) * k[i + 1].v + (x3 - x2) * h * slope(i + 1);
}

double width_at(const WidthCurve& curve, double t) {
    t = std::clamp(t, 0.0, 1.0);
    const double start = sane(curve.start, 1.0), middle = sane(curve.middle, 1.0), end = sane(curve.end, 1.0);
    switch (curve.mode) {
        case WidthMode::Constant: return 1.0;
        case WidthMode::Ends: return start + (end - start) * t;
        case WidthMode::Three: {
            const CurveKnot k[] = {{0.0, start}, {std::clamp(std::isfinite(curve.middle_at) ? curve.middle_at : 0.5, 0.01, 0.99), middle}, {1.0, end}};
            return std::max(smooth_curve(k, t), 0.0);
        }
        case WidthMode::Profile: return std::max(profile_at(curve.profile, t), 0.0);
    }
    return 1.0;
}

double widest(const WidthCurve& curve) {
    switch (curve.mode) {
        case WidthMode::Constant:
        case WidthMode::Profile: return 1.0;
        case WidthMode::Ends: return std::max(sane(curve.start, 1.0), sane(curve.end, 1.0));
        // 行き過ぎない曲線なので、3 つの値の一番大きいものを超えない
        case WidthMode::Three: return std::max({sane(curve.start, 1.0), sane(curve.middle, 1.0), sane(curve.end, 1.0)});
    }
    return 1.0;
}

std::vector<double> width_knots(const WidthCurve& curve, double half_width, double tolerance) {
    std::vector<double> out{0.0};
    if (curve.mode == WidthMode::Constant || curve.mode == WidthMode::Ends) {
        out.push_back(1.0);
        return out;
    }
    const double limit = std::max(tolerance, 1e-3) / std::max(half_width, 1e-3);
    const auto split = [&](auto&& self, double a, double va, double b, double vb, int depth) -> void {
        double worst = 0.0;
        for (const double x : {0.25, 0.5, 0.75}) worst = std::max(worst, std::abs(width_at(curve, a + (b - a) * x) - (va + (vb - va) * x)));
        if (depth < 9 && worst > limit) {
            const double m = (a + b) * 0.5, vm = width_at(curve, m);
            self(self, a, va, m, vm, depth + 1);
            self(self, m, vm, b, vb, depth + 1);
        } else {
            out.push_back(b);
        }
    };
    // 形の折れ目と山を飛ばさないように、初めから区切っておく
    std::vector<double> first;
    for (int i = 0; i <= 20; ++i) first.push_back(i / 20.0);
    if (curve.mode == WidthMode::Three) first.push_back(std::clamp(curve.middle_at, 0.01, 0.99));
    if (curve.mode == WidthMode::Profile && curve.profile == WidthProfile::Brush) first.insert(first.end(), {0.14, 0.45, 0.75});
    std::sort(first.begin(), first.end());
    for (std::size_t i = 0; i + 1 < first.size(); ++i) {
        if (!(first[i + 1] - first[i] > 1e-9)) continue;
        split(split, first[i], width_at(curve, first[i]), first[i + 1], width_at(curve, first[i + 1]), 0);
    }
    return out;
}

}  // namespace stroke
