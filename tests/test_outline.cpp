#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>

#include "stroke/bezier.hpp"
#include "stroke/layout.hpp"
#include "stroke/outline.hpp"
#include "stroke/path_edit.hpp"
#include "stroke/repeater.hpp"
#include "stroke/shapes.hpp"

using namespace stroke;

namespace {

Contour square(double left, double top, double size, bool clockwise = true) {
    ContourBuilder b;
    b.move_to({left, top});
    b.line_to({left + size, top});
    b.line_to({left + size, top + size});
    b.line_to({left, top + size});
    Contour c = b.finish(true);
    if (!clockwise) reverse(c);
    return c;
}

Contour circle(double x, double y, double radius, bool clockwise = true) {
    Contour c = make_shape({ShapeKind::Circle, static_cast<float>(radius * 2), static_cast<float>(radius * 2)});
    for (PathPoint& p : c.points) {
        p.x += static_cast<float>(x);
        p.y += static_cast<float>(y);
    }
    if (!clockwise) reverse(c);
    return c;
}

double area(const Path& path) {
    double sum = 0;
    for (const Contour& c : path) sum += signed_area(c);
    return sum;
}

}  // namespace

TEST_CASE("輪郭: 広さは時計回りが正で、曲線の分も入る") {
    CHECK(signed_area(square(10, 20, 30)) == doctest::Approx(900));
    CHECK(signed_area(square(10, 20, 30, false)) == doctest::Approx(-900));
    CHECK(signed_area(circle(300, -50, 100)) == doctest::Approx(3.14159265 * 1e4).epsilon(1e-3));
    Contour c = circle(0, 0, 100);
    const Contour before = c;
    reverse(c);
    CHECK(position(c.points[0]).x == position(before.points[0]).x);
    reverse(c);
    for (std::size_t i = 0; i < c.points.size(); ++i) CHECK(norm(position(c.points[i]) - position(before.points[i])) + norm(out_handle(c.points[i]) - out_handle(before.points[i])) == 0.0);
}

TEST_CASE("輪郭: 一番大きい輪が時計回りになるようにそろえる") {
    Path o{circle(0, 0, 100, false), circle(0, 0, 50, true)};
    face_clockwise(o);
    CHECK(signed_area(o[0]) > 0);
    CHECK(signed_area(o[1]) < 0);
    const double was = area(o);
    face_clockwise(o);
    CHECK(area(o) == was);
}

TEST_CASE("輪郭: 範囲は、点の外へふくらむ曲線も入れる") {
    ContourBuilder b;
    b.move_to({0, 0});
    b.cubic_to({0, 100}, {100, 100}, {100, 0});
    const Extent e = extent_of({b.finish(false)});
    CHECK(e.left == doctest::Approx(0));
    CHECK(e.right == doctest::Approx(100));
    CHECK(e.top == doctest::Approx(0));
    CHECK(e.bottom == doctest::Approx(75));
}

TEST_CASE("輪郭: 作るときに、直線・閉じ目・なめらかな点をそろえる") {
    ContourBuilder b;
    b.move_to({0, 0});
    b.cubic_to({10, 0}, {20, 0}, {30, 0});  // まっすぐ
    b.line_to({30, 0});                     // 動いていない
    b.cubic_to({40, 0}, {50, 10}, {50, 20});
    b.cubic_to({50, 30}, {0, 30}, {0, 0});
    const Contour c = b.finish(true);
    REQUIRE(c.points.size() == 3);
    CHECK(norm(out_handle(c.points[0])) == 0);
    CHECK((c.points[2].flags & kPointSmooth) != 0);
    CHECK((c.points[0].flags & kPointSmooth) == 0);
    CHECK(norm(in_handle(c.points[0])) == doctest::Approx(30));
    CHECK(b.empty());
}

TEST_CASE("重なり: 重なっていなければ、そのまま") {
    const Path o{circle(0, 0, 100), circle(0, 0, 50, false), circle(300, 0, 40)};
    const Path m = merge_overlaps(o, 0.2);
    REQUIRE(m.size() == 3);
    for (std::size_t i = 0; i < 3; ++i) CHECK(m[i].points.size() == o[i].points.size());
    CHECK(area(m) == area(o));
}

TEST_CASE("重なり: 2 つの四角を 1 つにする") {
    const Path m = merge_overlaps({square(0, 0, 100), square(50, 50, 100)}, 0.2);
    REQUIRE(m.size() == 1);
    CHECK(m[0].closed);
    CHECK(m[0].points.size() == 8);
    CHECK(area(m) == doctest::Approx(17500).epsilon(1e-4));
    CHECK(position(m[0].points[0]).x == doctest::Approx(0));
    CHECK(position(m[0].points[0]).y == doctest::Approx(0));
}

TEST_CASE("重なり: 残った所は曲線のまま。十字のような文字でも同じ") {
    const Path m = merge_overlaps({circle(0, 0, 100), circle(120, 0, 100)}, 0.2);
    REQUIRE(m.size() == 1);
    CHECK(m[0].points.size() == 12);  // 折れ線になっていない (円は点が 8 個。3 個ずつ消えて、交わる所が 2 つ増える)
    // 円 2 つの和: 2πr² − 重なり
    const double r = 100, d = 120, lens = 2 * r * r * std::acos(d / (2 * r)) - d / 2 * std::sqrt(4 * r * r - d * d);
    CHECK(area(m) == doctest::Approx(2 * 3.14159265 * r * r - lens).epsilon(1e-3));
    for (const FlatContour& c : flatten(m, 0.01, 0)) {
        for (const FlatPoint& p : c.points) CHECK(std::min(std::hypot(p.p.x, p.p.y), std::hypot(p.p.x - 120, p.p.y)) == doctest::Approx(100).epsilon(2e-3));
    }
    // 自分と交わる線 (8 の字ではなく、同じ向きに 2 回まわる輪)
    ContourBuilder b;
    for (const Vec3& p : {Vec3{0, 0}, Vec3{100, 0}, Vec3{100, 100}, Vec3{30, 100}, Vec3{30, -40}, Vec3{60, -40}, Vec3{60, 60}, Vec3{0, 60}}) b.line_to(p);
    const Path self = merge_overlaps({b.finish(true)}, 0.2);
    double all = 0;
    for (const Contour& c : self) all += std::abs(signed_area(c));
    CHECK(self.size() >= 1);
    CHECK(all > 0);
}

TEST_CASE("重なり: 縁を共有する四角と、完全に中に入った四角") {
    const Path side = merge_overlaps({square(0, 0, 100), square(100, 0, 100)}, 0.2);
    REQUIRE(side.size() == 1);
    CHECK(area(side) == doctest::Approx(20000).epsilon(1e-4));
    const Path inside = merge_overlaps({square(0, 0, 100), square(20, 20, 30)}, 0.2);
    REQUIRE(inside.size() == 1);
    CHECK(area(inside) == doctest::Approx(10000).epsilon(1e-4));
    CHECK(merge_overlaps({}, 0.2).empty());
}

TEST_CASE("平行: 文字の穴の輪は、正の値で穴の内側へ動く (塗りから離れる)") {
    Path o{circle(0, 0, 100), circle(0, 0, 50, false), circle(0, 0, 60)};
    o[2].letter = 1;  // 別の文字は、囲まれていても外側として扱う
    const std::vector<FlatContour> lines = flatten(o, 0.02, 20);
    const std::vector<FlatContour> moved = ParallelLines(lines, Join::Round, 4, 0.02).at(10);
    REQUIRE(moved.size() == 3);
    const auto radius = [](const FlatContour& c) { return std::hypot(c.points[3].p.x, c.points[3].p.y); };
    CHECK(radius(moved[0]) == doctest::Approx(110).epsilon(1e-3));
    CHECK(radius(moved[1]) == doctest::Approx(40).epsilon(1e-3));
    CHECK(radius(moved[2]) == doctest::Approx(70).epsilon(1e-3));
    CHECK(moved[2].letter == 1);
    CHECK(moved[1].line == 1);
}
