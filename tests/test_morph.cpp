#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <numbers>

#include "stroke/bezier.hpp"
#include "stroke/morph.hpp"
#include "stroke/shapes.hpp"

using namespace stroke;

namespace {

PathPoint pt(float x, float y, float w = 1, float twist = 0) {
    PathPoint p;
    p.x = x;
    p.y = y;
    p.width = w;
    p.twist = twist;
    return p;
}

// a の折れ線の点から b の折れ線までの、一番遠い距離
double farthest(const Path& a, const Path& b) {
    const auto fa = flatten(a, 0.01, 0), fb = flatten(b, 0.01, 0);
    double worst = 0;
    for (const FlatContour& c : fa) {
        for (const FlatPoint& p : c.points) {
            double best = 1e9;
            for (const FlatContour& o : fb) {
                for (std::size_t i = 0; i + 1 < o.points.size(); ++i) {
                    const Vec3 u = o.points[i].p, d = o.points[i + 1].p - u;
                    const double t = std::clamp(dot(p.p - u, d) / std::max(dot(d, d), 1e-12), 0.0, 1.0);
                    best = std::min(best, norm(p.p - (u + d * t)));
                }
            }
            worst = std::max(worst, best);
        }
    }
    return worst;
}
double apart(const Path& a, const Path& b) { return std::max(farthest(a, b), farthest(b, a)); }

Path shape(ShapeKind kind, float size = 400) {
    ShapeParams s;
    s.kind = kind;
    s.width = s.height = size;
    return {make_shape(s)};
}

}  // namespace

TEST_CASE("モーフ: 点の数が同じなら、点どうしをまっすぐ動かす") {
    const Path a{{{pt(0, 0, 1), pt(100, 0, 1), pt(200, 0, 1)}, false}}, b{{{pt(0, 80, 1), pt(100, 40, 3, 90), pt(200, 80, 1)}, false}};
    const Path m = morph_path(a, b, 0.25);
    REQUIRE(m.size() == 1);
    REQUIRE(m[0].points.size() == 3);
    CHECK(m[0].points[0].y == 20);
    CHECK(m[0].points[1].y == 10);
    CHECK(m[0].points[1].width == 1.5f);
    CHECK(m[0].points[1].twist == 22.5f);
}

TEST_CASE("モーフ: 点の数が違っても、両端で元の形とぴったり同じになり、途中で飛ばない") {
    const Path star = shape(ShapeKind::Star), circle = shape(ShapeKind::Circle), heart = shape(ShapeKind::Heart);
    const Path wave = shape(ShapeKind::Wave), line = shape(ShapeKind::Line);
    const auto run = [](const Path& a, const Path& b) {
        CHECK(apart(morph_path(a, b, 0), a) < 1e-9);
        CHECK(apart(morph_path(a, b, 1), b) < 1e-9);
        CHECK(apart(morph_path(a, b, 1e-7), a) < 0.03);  // 動き始めた瞬間も、同じ形から始まる
        CHECK(apart(morph_path(a, b, 1 - 1e-7), b) < 0.03);
        Path last = a;
        for (int i = 1; i <= 20; ++i) {
            const Path now = morph_path(a, b, i / 20.0);
            CHECK(now.size() == 1);
            CHECK(now[0].closed == a[0].closed);
            CHECK(apart(now, last) < 45);  // 1/20 で動く距離 (一番遠い点でも、動きの合計の 1/20 より少し大きいくらい)
            last = now;
        }
    };
    run(star, circle);
    run(circle, heart);
    run(wave, line);
    run(line, wave);
}

TEST_CASE("モーフ: 線の数・点だけの線・空の線") {
    const Path one{{{pt(0, 0), pt(100, 0)}, false}};
    const Path two{{{pt(0, 0), pt(100, 0)}, false}, {{pt(0, 50), pt(50, 50), pt(100, 50)}, false}};
    CHECK(morph_path(one, two, 0.5).size() == 2);
    CHECK(morph_path(two, one, 0.5).size() == 2);
    CHECK(morph_path(one, {}, 0.5).size() == 1);
    CHECK(morph_path({}, one, 0.5).size() == 1);
    const Path dot{{{pt(10, 20)}, false}}, same{{{pt(10, 20), pt(10, 20), pt(10, 20)}, false}};
    for (const Path& d : {dot, same}) {
        const Path m = morph_path(d, one, 0.5);
        REQUIRE(m.size() == 1);
        CHECK(m[0].points.front().x == doctest::Approx(5));
        CHECK(m[0].points.back().x == doctest::Approx(55));
        CHECK(m[0].points.back().y == doctest::Approx(10));
    }
    // 同じ場所に重なった点があっても落ちない
    const Path doubled{{{pt(0, 0), pt(50, 0), pt(50, 0), pt(100, 0)}, false}}, bent{{{pt(0, 0), pt(30, 60), pt(100, 0)}, false}};
    CHECK(apart(morph_path(doubled, bent, 1e-7), doubled) < 0.01);
    CHECK(apart(morph_path(bent, doubled, 1e-7), bent) < 0.01);
}

TEST_CASE("点ごとの太さは、行き過ぎない曲線でつながる") {
    const Path line{{{pt(0, 0, 1), pt(100, 0, 3), pt(200, 0, 3), pt(300, 0, 0)}, false}};
    const std::vector<FlatContour> flat = flatten(line, 0.05, 60);
    REQUIRE(flat.size() == 1);
    const std::vector<FlatPoint>& p = flat[0].points;
    CHECK(p.size() > 8);
    const auto width_at_x = [&](double x) {
        for (std::size_t i = 0; i + 1 < p.size(); ++i) {
            if (p[i + 1].p.x >= x) return p[i].width + (p[i + 1].width - p[i].width) * (x - p[i].p.x) / (p[i + 1].p.x - p[i].p.x);
        }
        return p.back().width;
    };
    CHECK(width_at_x(0) == doctest::Approx(1));
    CHECK(width_at_x(100) == doctest::Approx(3).epsilon(1e-4));
    CHECK(width_at_x(150) == doctest::Approx(3).epsilon(1e-4));  // 平らな所はふくらまない
    CHECK(width_at_x(300) == doctest::Approx(0));
    for (std::size_t i = 0; i < p.size(); ++i) {
        CHECK(p[i].width >= 0);
        CHECK(p[i].width <= 3 + 1e-9);
        if (i > 0) CHECK(p[i].s > p[i - 1].s);
        // 折れ線にしたときの縁のずれが、上限に収まる
        if (i > 0) {
            const double m = (p[i].s + p[i - 1].s) / 2;
            const PointWidths exact(line[0], {0, 100, 200, 300}, 300);
            CHECK(std::abs(exact.width(m) - (p[i].width + p[i - 1].width) / 2) * 20 < 0.06);
        }
    }
}

TEST_CASE("閉じた線の太さは、閉じ目でもなめらか") {
    const Contour square{{pt(0, 0, 1), pt(100, 0, 2), pt(100, 100, 3), pt(0, 100, 2)}, true};
    const PointWidths w(square, {0, 100, 200, 300}, 400);
    CHECK(w.width(0) == doctest::Approx(1));
    CHECK(w.width(400) == doctest::Approx(1));
    CHECK(w.width(1) == doctest::Approx(w.width(399)));  // 左右で同じ形
    CHECK((w.width(0.01) - w.width(0)) / 0.01 == doctest::Approx(0).epsilon(0.01));
}

TEST_CASE("平らなペンのねじれ: 正面から見た幅が cos になる") {
    const Path line{{{pt(0, 0, 1, 0), pt(400, 0, 1, 180)}, false}};
    const std::vector<FlatContour> round = flatten(line, 0.05, 40), flat = flatten(line, 0.05, 40, {true});
    for (const FlatPoint& p : round[0].points) CHECK(p.width == 1);  // 丸いペンでは変わらない
    double thinnest = 1;
    for (const FlatPoint& p : flat[0].points) {
        CHECK(p.width == doctest::Approx(std::abs(std::cos(std::numbers::pi * p.s / 400))).epsilon(1e-6));
        thinnest = std::min(thinnest, p.width);
    }
    CHECK(thinnest < 0.01);
    CHECK(flat[0].points.size() > 20);
    // 何周も回っても、飛ばさない
    const std::vector<FlatContour> many = flatten({{{pt(0, 0, 1, 0), pt(400, 0, 1, 3600)}, false}}, 0.05, 40, {true});
    CHECK(many[0].points.size() > 200);
    // 全部の点が同じだけねじれている
    const std::vector<FlatContour> same = flatten({{{pt(0, 0, 1, 60), pt(400, 0, 1, 60)}, false}}, 0.05, 40, {true});
    for (const FlatPoint& p : same[0].points) CHECK(p.width == doctest::Approx(0.5));
    // 線全体のねじれは、点ごとのねじれに足される
    const Path still{{{pt(0, 0, 1, 0), pt(150, 0, 1, 0), pt(400, 0, 1, 0)}, false}};
    const std::vector<FlatContour> ramp = flatten(still, 0.05, 40, {true, 0, 180});
    CHECK(ramp[0].points.size() > 20);
    for (const FlatPoint& p : ramp[0].points) CHECK(p.width == doctest::Approx(std::abs(std::cos(std::numbers::pi * p.s / 400))).epsilon(1e-6));
    const std::vector<FlatContour> level = flatten({{{pt(0, 0, 1, 20), pt(400, 0, 1, 20)}, false}}, 0.05, 40, {true, 40, 40});
    for (const FlatPoint& p : level[0].points) CHECK(p.width == doctest::Approx(0.5));
}
