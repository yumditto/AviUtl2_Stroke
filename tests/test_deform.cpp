// 線の変形 (docs/s7-soft-deform.md)
#include <algorithm>
#include <chrono>
#include <cmath>
#include <numbers>

#include "doctest.h"
#include "stroke/bezier.hpp"
#include "stroke/deform.hpp"
#include "stroke/noise.hpp"
#include "stroke/shapes.hpp"
#include "stroke/stroke_mesh.hpp"

using namespace stroke;

namespace {

constexpr double kPi = std::numbers::pi;

PathPoint spot(double x, double y) {
    PathPoint p;
    p.x = static_cast<float>(x);
    p.y = static_cast<float>(y);
    return p;
}
Path line(std::initializer_list<PathPoint> points, bool closed = false) { return {{points, closed, 0}}; }
const Path kStraight = line({spot(-200, 0), spot(200, 0)});

FlatContour bent(const Path& path, const Deform& d, double tolerance = 0.1, double radius = 10) {
    return deform_lines(flatten(path, tolerance, radius), d, tolerance, radius).front();
}

// 点での向きが、となりの点への向きと合っているか。一番大きいずれ (ラジアン)
double worst_direction(const FlatContour& c) {
    double worst = 0;
    for (std::size_t i = 1; i < c.points.size(); ++i) {
        const Vec3 d = unit(c.points[i].p - c.points[i - 1].p);
        worst = std::max({worst, std::acos(std::clamp(dot(d, c.points[i - 1].out), -1.0, 1.0)), std::acos(std::clamp(dot(d, c.points[i].in), -1.0, 1.0))});
    }
    return worst;
}
double worst_corner(const FlatContour& c) {
    double worst = 0;
    for (std::size_t i = 1; i + 1 < c.points.size(); ++i) worst = std::max(worst, std::acos(std::clamp(dot(c.points[i].in, c.points[i].out), -1.0, 1.0)));
    return worst;
}
// 折れ線の上の、x が一番近い所の y
double height_at(const FlatContour& c, double x) {
    for (std::size_t i = 1; i < c.points.size(); ++i) {
        const Vec3 &a = c.points[i - 1].p, &b = c.points[i].p;
        if (a.x <= x && x <= b.x && b.x > a.x) return a.y + (b.y - a.y) * (x - a.x) / (b.x - a.x);
    }
    return 1e9;
}

}  // namespace

TEST_CASE("変形: 強さがどれも 0 なら、何も変えない") {
    Deform d;
    d.vertical = true;
    d.bend_to = 40;
    d.period = 100;
    d.shift = 0.3;
    d.size = 50;
    d.seed = 5;
    d.tidy();
    CHECK(d == Deform{});
    CHECK(!d.any());
    const std::vector<FlatContour> lines = flatten(kStraight, 0.1, 10);
    CHECK(deform_lines(lines, d, 0.1, 10).front().points.size() == lines.front().points.size());
}

TEST_CASE("変形: 曲げは、360 度で円になり、長さは変わらない") {
    Deform d;
    d.bend = 360;
    const FlatContour c = bent(kStraight, d);
    const double r = 400 / (2 * kPi);
    for (const FlatPoint& p : c.points) CHECK(std::abs(std::hypot(p.p.x, p.p.y - r) - r) < 1e-6);  // 真ん中は動かず、円はその下
    CHECK(norm(c.points.front().p - c.points.back().p) < 1e-6);
    CHECK(c.points.back().s == doctest::Approx(400).epsilon(0.005));
    CHECK(worst_direction(c) < 0.35);
    CHECK(worst_corner(c) < 1e-6);
    CHECK(c.points.size() > 20);
    CHECK(c.points.size() < 200);

    d.bend = 180;  // 半円のアーチ。両端が下
    const FlatContour arch = bent(kStraight, d);
    CHECK(arch.points.front().p.y == doctest::Approx(400 / kPi));
    CHECK(arch.points.back().p.x == doctest::Approx(400 / kPi));
    CHECK(arch.points.back().in.y == doctest::Approx(1));  // 端は真下を向く
    d.bend_to = 90;  // 奥へ
    const FlatContour deep = bent(kStraight, d);
    CHECK(d.leaves_plane());
    CHECK(deep.points.front().p.z == doctest::Approx(400 / kPi));
    CHECK(std::abs(deep.points.front().p.y) < 1e-6);
    d.bend_to = 180;
    CHECK(!d.leaves_plane());
}

TEST_CASE("変形: 縦の軸では、縦の長さに合わせて曲がる") {
    Deform d;
    d.vertical = true;
    d.bend = 180;
    const FlatContour c = bent(line({spot(30, -100), spot(30, 100)}), d);
    CHECK(c.points.front().p.x == doctest::Approx(30 + 200 / kPi));
    CHECK(c.points.back().p.x == doctest::Approx(30 + 200 / kPi));
    CHECK(c.points.back().p.y == doctest::Approx(200 / kPi));
    // 軸の向きに長さの無い線は、曲がらない
    CHECK(bent(kStraight, d).points.back().p.x == doctest::Approx(200));
}

TEST_CASE("変形: ねじれは、真ん中が動かず、両端が逆に回る") {
    Path two = kStraight;
    two.push_back({{spot(-200, 100), spot(200, 100)}, false, 1});  // 箱の真ん中は y = 50
    Deform d;
    d.twist = 180;
    const std::vector<FlatContour> out = deform_lines(flatten(two, 0.1, 10), d, 0.1, 10);
    CHECK(d.leaves_plane());
    CHECK(out[1].points.front().p.z == doctest::Approx(-50));
    CHECK(out[1].points.back().p.z == doctest::Approx(50));
    CHECK(out[0].points.back().p.z == doctest::Approx(-50));
    CHECK(out[1].points.back().p.y == doctest::Approx(50));
    CHECK(height_at(out[1], 0) == doctest::Approx(100).epsilon(0.002));
    CHECK(worst_direction(out[1]) < 0.35);
}

TEST_CASE("変形: 波は、線に垂直に、決めた高さと長さで動く") {
    Deform d;
    d.wave = 30;
    d.period = 100;
    const FlatContour c = bent(kStraight, d);
    double worst = 0;
    for (double x = -199; x < 199; x += 0.5) worst = std::max(worst, std::abs(height_at(c, x) + 30 * std::sin(2 * kPi * (x + 200) / 100)));
    CHECK(worst < 0.15);
    CHECK(worst_direction(c) < 0.35);
    CHECK(worst_corner(c) < 1e-6);
    CHECK(c.points.size() < 400);
    d.shift = 0.25;  // 線の先の方へ動く
    CHECK(height_at(bent(kStraight, d), -200 + 50) == doctest::Approx(-30).epsilon(0.003));
    // まわりが細かくても、太い線でも、縁が決めたずれに収まるように点を足す
    CHECK(bent(kStraight, d, 0.1, 200).points.size() > c.points.size());
}

TEST_CASE("変形: 閉じた線の波は、つなぎ目で切れない") {
    ShapeParams shape;
    shape.kind = ShapeKind::Circle;
    shape.width = shape.height = 300;
    Deform d;
    d.wave = 20;
    d.period = 137;  // 円周 942 → 7 つ
    d.shift = 0.1;
    const FlatContour c = bent(Path{make_shape(shape)}, d);
    CHECK(c.closed);
    CHECK(norm(c.points.front().p - c.points.back().p) == 0.0);
    CHECK(dot(c.points.front().in, c.points.front().out) > 0.999999);
    CHECK(worst_direction(c) < 0.35);
    int tops = 0;
    double most = 0, least = 1e9;
    for (std::size_t i = 1; i < c.points.size(); ++i) {
        const double before = std::hypot(c.points[i - 1].p.x, c.points[i - 1].p.y) - 150, now = std::hypot(c.points[i].p.x, c.points[i].p.y) - 150;
        tops += before <= 0 && now > 0;
        most = std::max(most, now);
        least = std::min(least, now);
    }
    CHECK(tops == 7);
    CHECK(most == doctest::Approx(20).epsilon(0.02));
    CHECK(least == doctest::Approx(-20).epsilon(0.02));
}

TEST_CASE("変形: 角のある線に波をかけても、線は切れない") {
    const Path box = line({spot(-100, -100), spot(100, -100), spot(100, 100), spot(-100, 100)}, true);
    for (const double period : {23.0, 90.0, 300.0}) {
        Deform d;
        d.wave = 15;
        d.period = period;
        d.shift = 0.4;
        const FlatContour c = bent(box, d);
        CAPTURE(period);
        if (period > 50) CHECK(worst_direction(c) < 0.45);  // 角より細かい波では、角の所で小さな輪ができる
        double longest = 0, corners = 0;
        for (std::size_t i = 1; i < c.points.size(); ++i) {
            longest = std::max(longest, norm(c.points[i].p - c.points[i - 1].p));
            corners += dot(c.points[i].in, c.points[i].out) < 0.99;
        }
        CHECK(longest < 60);
        CHECK(corners <= 4);  // 元の角のほかは、なめらかなまま
        for (const FlatPoint& p : c.points) CHECK(std::max(std::abs(p.p.x), std::abs(p.p.y)) < 100 + 15.01);
    }
}

TEST_CASE("変形: ノイズは、同じ場所の点を同じように動かし、同じシードなら同じ形になる") {
    Path cross = kStraight;
    cross.push_back({{spot(50, -200), spot(50, 200)}, false, 1});
    Deform d;
    d.noise = 40;
    d.size = 80;
    d.seed = 3;
    const std::vector<FlatContour> a = deform_lines(flatten(cross, 0.1, 10), d, 0.1, 10);
    // 交わる所 (50, 0) は、どちらの線でも同じ場所へ動く
    const auto closest = [](const FlatContour& c, const Vec3& q) {
        double best = 1e9;
        for (std::size_t i = 1; i < c.points.size(); ++i) {
            const Vec3 &p = c.points[i - 1].p, v = c.points[i].p - p;
            best = std::min(best, norm(p + v * std::clamp(dot(q - p, v) / dot(v, v), 0.0, 1.0) - q));
        }
        return best;
    };
    const NoiseField::Value by = NoiseField(3).at(50 / 80.0, 0, 0);
    const Vec3 moved{50 + 40 * by.x, 40 * by.y, 0};
    CHECK(closest(a[0], moved) < 0.1);
    CHECK(closest(a[1], moved) < 0.1);
    CHECK(worst_direction(a[0]) < 0.35);
    double most = 0;
    for (const FlatPoint& p : a[0].points) most = std::max(most, std::abs(p.p.y));
    CHECK(most > 8);
    CHECK(most < 60);
    CHECK(norm(deform_lines(flatten(cross, 0.1, 10), d, 0.1, 10)[1].points[7].p - a[1].points[7].p) == 0.0);
    d.seed = 4;
    CHECK(norm(deform_lines(flatten(cross, 0.1, 10), d, 0.1, 10)[1].points[7].p - a[1].points[7].p) > 0.5);
}

TEST_CASE("変形: なめらかな乱数は、つながっていて、かたよらない") {
    double sum = 0, square = 0, most = 0, jump = 0, both = 0;
    const NoiseField field(9);
    int count = 0;
    for (double x = -40; x < 40; x += 0.137) {
        for (double y = -5; y < 5; y += 0.31) {
            const auto [v, other] = field.at(x, y, 0.4);
            sum += v;
            square += v * v;
            most = std::max(most, std::abs(v));
            both += v * other;
            jump = std::max(jump, std::abs(field.at(x + 1e-4, y, 0.4).x - v));
            ++count;
        }
    }
    CHECK(std::abs(sum / count) < 0.03);
    CHECK(std::sqrt(square / count) > 0.3);
    CHECK(std::abs(both / count) < 0.03);  // 2 つの値は関係がない
    CHECK(most < 1.65);
    CHECK(jump < 1e-3);
}

TEST_CASE("変形: 太さとねじれ、線の番号は、そのまま残る") {
    Path path = kStraight;
    path[0].points[1].width = 3;
    path[0].letter = 4;
    Deform d;
    d.wave = 20;
    d.period = 80;
    d.bend = 90;
    const FlatContour c = deform_lines(flatten(path, 0.1, 10, {true, 0, 90, true}), d, 0.1, 10).front();
    CHECK(c.letter == 4);
    CHECK(c.points.front().width == doctest::Approx(1));
    CHECK(c.points.back().width == doctest::Approx(3));
    CHECK(c.points.back().twist == doctest::Approx(90));
    for (std::size_t i = 1; i < c.points.size(); ++i) {
        CHECK(c.points[i].width >= c.points[i - 1].width);
        CHECK(c.points[i].s > c.points[i - 1].s);
    }
    CHECK(!build_mesh({c}, {}, 0.1).pieces.empty());
}

TEST_CASE("変形: 極端な値でも、止まらず、おかしな値を出さない") {
    ShapeParams shape;
    shape.kind = ShapeKind::Star;
    shape.width = shape.height = 3000;
    const std::vector<FlatContour> star = flatten(Path{make_shape(shape)}, 0.05, 5);
    const auto start = std::chrono::steady_clock::now();
    for (const Deform& d : {Deform{false, 1e6, 30, 1e6, 2000, 4, 0, 2000, 10, 5, 1}, Deform{true, -3600, 0, 0, -2000, 0.001, 7, 0, 0, 0, 0},
                            Deform{false, std::nan(""), 0, 0, 5, std::nan(""), 0, std::nan(""), 1, 0, 0}}) {
        for (const FlatContour& c : deform_lines(star, d, 0.05, 5)) {
            CHECK(c.points.size() < 100000);
            for (const FlatPoint& p : c.points) {
                if (!std::isfinite(p.p.x + p.p.y + p.p.z + p.in.x + p.out.y + p.s)) FAIL("数でない値");
            }
        }
    }
    MESSAGE("極端な値の時間 (ms): ", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    const Path dot = line({spot(3, 4)});
    Deform d;
    d.wave = d.noise = d.size = d.period = 10;
    d.bend = 90;
    CHECK(bent(dot, d).points.size() == 1);
}
