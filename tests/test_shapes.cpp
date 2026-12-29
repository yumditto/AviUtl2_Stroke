#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <limits>

#include "stroke/path.hpp"
#include "stroke/shapes.hpp"

using namespace stroke;

namespace {

struct Box {
    double left = 1e30, top = 1e30, right = -1e30, bottom = -1e30;
};
Box box_of(const std::vector<FlatContour>& lines) {
    Box b;
    for (const FlatContour& c : lines) {
        for (const FlatPoint& p : c.points) {
            b = {std::min(b.left, p.p.x), std::min(b.top, p.p.y), std::max(b.right, p.p.x), std::max(b.bottom, p.p.y)};
        }
    }
    return b;
}
int corners(const FlatContour& c) {
    int n = 0;
    for (std::size_t i = 0; i + 1 < c.points.size(); ++i) {  // 閉じた線の最後の点は、最初の点と同じ
        const FlatPoint& p = c.points[i];
        if (p.in.x * p.out.x + p.in.y * p.out.y < 0.999) ++n;
    }
    return n;
}

}  // namespace

TEST_CASE("図形は、選んだ幅と高さに収まる") {
    for (const ShapeKind kind : {ShapeKind::Circle, ShapeKind::Rectangle, ShapeKind::Heart, ShapeKind::Wave, ShapeKind::Infinity}) {
        CAPTURE(static_cast<int>(kind));
        ShapeParams s;
        s.kind = kind;
        s.width = 300;
        s.height = 180;
        const Contour c = make_shape(s);
        CHECK(c.points.size() <= kMaxPathPoints);
        const Box b = box_of(flatten({c}, 0.02, 0));
        CHECK(b.left == doctest::Approx(-150).epsilon(0.001));
        CHECK(b.right == doctest::Approx(150).epsilon(0.001));
        CHECK(b.top == doctest::Approx(-90).epsilon(0.001));
        CHECK(b.bottom == doctest::Approx(90).epsilon(0.001));
    }
}

TEST_CASE("円は、半径 1000px でもずれが 0.02px より小さい") {
    const auto circle = flatten({make_shape({ShapeKind::Circle, 2000, 2000})}, 0.05, 10);
    for (const FlatPoint& p : circle[0].points) {
        CHECK(std::hypot(p.p.x, p.p.y) == doctest::Approx(1000).epsilon(0.00002));
    }
}

TEST_CASE("円弧") {
    ShapeParams s;
    s.kind = ShapeKind::Arc;
    s.width = s.height = 200;
    s.start_angle = 0;
    s.sweep_angle = 90;
    const FlatContour quarter = flatten({make_shape(s)}, 0.05, 0)[0];
    CHECK_FALSE(quarter.closed);
    CHECK(quarter.points.front().p.y == doctest::Approx(-100));
    CHECK(quarter.points.back().p.x == doctest::Approx(100));
    CHECK(quarter.points.back().s == doctest::Approx(157.08).epsilon(0.001));
    s.sweep_angle = -90;
    CHECK(flatten({make_shape(s)}, 0.05, 0)[0].points.back().p.x == doctest::Approx(-100));
    s.sweep_angle = 360;
    CHECK(make_shape(s).closed);
    s.sweep_angle = 1000;
    CHECK(make_shape(s).closed);
    s.sweep_angle = 0;
    CHECK(flatten({make_shape(s)}, 0.05, 0)[0].points.size() == 1);
}

TEST_CASE("多角形・星・角丸四角の角の数と丸み") {
    ShapeParams s;
    s.kind = ShapeKind::Polygon;
    s.sides = 6;
    CHECK(corners(flatten({make_shape(s)}, 0.05, 0)[0]) == 6);
    s.kind = ShapeKind::Star;
    s.sides = 5;
    CHECK(corners(flatten({make_shape(s)}, 0.05, 0)[0]) == 10);
    s.corner = 12;
    CHECK(corners(flatten({make_shape(s)}, 0.05, 0)[0]) == 0);
    s.kind = ShapeKind::Rectangle;
    s.width = 200;
    s.height = 100;
    s.corner = 1000;  // 短い辺の半分までに収める (両端が半円)
    const auto pill = flatten({make_shape(s)}, 0.02, 0);
    CHECK(corners(pill[0]) == 0);
    CHECK(pill[0].points.back().s == doctest::Approx(200 + 100 * 3.14159265).epsilon(0.001));
    s.kind = ShapeKind::Star;
    s.sides = kMaxSides;
    CHECK(make_shape(s).points.size() <= kMaxPathPoints);
}

TEST_CASE("おかしな値でも落ちない") {
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
    for (int kind = 0; kind < kShapeKindCount; ++kind) {
        for (const float v : {0.0f, -1.0f, nan, inf, 1e30f}) {
            const Contour c = make_shape({static_cast<ShapeKind>(kind), v, v, static_cast<int>(kind == 4 ? -5 : 100000), v, v, v, v, v});
            CHECK_FALSE(c.points.empty());
            for (const PathPoint& p : c.points) {
                CHECK(std::isfinite(p.x + p.y + p.ix + p.iy + p.ox + p.oy));
            }
            CHECK_FALSE(flatten({c}, 0.1, 10).empty());
        }
    }
}

TEST_CASE("保存データを線に分ける") {
    PathData d;
    d.count = 5;
    d.points[3].flags = 2;
    const Path p = to_path(d);
    REQUIRE(p.size() == 2);
    CHECK(p[0].points.size() == 3);
    CHECK(p[1].points.size() == 2);
    CHECK_FALSE(p[0].closed);
    d.flags = 1;
    CHECK(to_path(d)[0].closed);
    d.count = 0;
    CHECK(to_path(d).empty());
}
