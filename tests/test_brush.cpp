// 画像ブラシ: 線のどこに、画像の何枚目が来るか (docs/s8-paint-marks-brush.md)
#include <doctest.h>

#include <cmath>

#include "stroke/bezier.hpp"
#include "stroke/layout.hpp"
#include "stroke/shapes.hpp"
#include "stroke/space.hpp"
#include "stroke/space_mesh.hpp"

using namespace stroke;

namespace {

PathPoint spot(float x, float y) {
    PathPoint p;
    p.x = x;
    p.y = y;
    return p;
}
std::vector<FlatContour> straight(float length) { return flatten({Contour{{spot(0, 0), spot(length, 0)}}}, 0.05, 10); }
std::vector<FlatContour> circle(float size) { return flatten({make_shape({ShapeKind::Circle, size, size})}, 0.02, 10); }

Layout with(BrushFit fit, double length, double pitch = 0) {
    Layout l;
    l.brush.on = true;
    l.brush.fit = fit;
    l.brush.width = 20;
    l.brush.length = length;
    l.brush.pitch = pitch > 0 ? pitch : length;
    return l;
}
std::vector<FlatContour> laid(const std::vector<FlatContour>& lines, const Layout& l) { return lay_out(lines, l, 10, 0.05); }
std::vector<FlatPoint> points(const std::vector<FlatContour>& lines, const Layout& l) { return laid(lines, l).at(0).points; }
double middle(const FlatContour& image) { return (image.points.front().p.x + image.points.back().p.x) * 0.5; }
double size_of(const FlatContour& image) { return norm(image.points.back().p - image.points.front().p); }

}  // namespace

TEST_CASE("画像ブラシ: くり返す・伸ばす") {
    const auto line = straight(400);
    for (const FlatPoint& p : points(line, with(BrushFit::Repeat, 80))) CHECK(p.reel_in == doctest::Approx(p.p.x / 80));
    for (const FlatPoint& p : points(line, with(BrushFit::Stretch, 80))) CHECK(p.reel_out == doctest::Approx(p.p.x / 400));
    Layout l = with(BrushFit::Repeat, 80);
    l.brush.shift = 0.25;
    CHECK(laid(line, l)[0].points.front().reel_in == doctest::Approx(-0.25));
    // 閉じた線では、閉じ目で画像がつながるように、枚数が整数になる
    const auto ring = laid(circle(300), with(BrushFit::Repeat, 80))[0];
    CHECK(ring.closed);
    CHECK(ring.points.back().reel_in - ring.points.front().reel_out == doctest::Approx(std::round(300 * 3.14159265 / 80)));
}

TEST_CASE("画像ブラシ: トリムを動かしても、画像は動かない。「見えている範囲」なら一緒に動く") {
    const auto line = straight(400);
    Layout l = with(BrushFit::Stretch, 80);
    l.trim.start = 0.25;
    l.trim.end = 0.75;
    for (const FlatPoint& p : points(line, l)) CHECK(p.reel_in == doctest::Approx(p.p.x / 400));
    l.brush.along = Along::Visible;
    for (const FlatPoint& p : points(line, l)) CHECK(p.reel_in == doctest::Approx((p.p.x - 100) / 200));
    // 破線の粒ごと
    l = with(BrushFit::Stretch, 80);
    l.brush.along = Along::Dash;
    l.dash.mode = DashMode::Dash;
    l.dash.length = 60;
    l.dash.gap = 40;
    l.dash.start_cap = l.dash.end_cap = false;
    const auto dashes = laid(line, l);
    REQUIRE(dashes.size() == 4);
    for (const FlatContour& d : dashes) {
        CHECK(d.points.front().reel_out == doctest::Approx(0));
        CHECK(d.points.back().reel_in == doctest::Approx(1));
    }
}

TEST_CASE("画像ブラシ: 並べる") {
    const auto line = straight(400);
    Layout l = with(BrushFit::Place, 80, 100);
    auto images = laid(line, l);
    REQUIRE(images.size() == 4);
    for (std::size_t i = 0; i < images.size(); ++i) {
        CHECK(images[i].image);
        CHECK(middle(images[i]) == doctest::Approx(50 + 100.0 * static_cast<double>(i)));
        CHECK(size_of(images[i]) == doctest::Approx(80));
        CHECK(images[i].points.front().reel_out == 0);
        CHECK(images[i].points.back().reel_in == 1);
    }
    // 間隔は、線の長さに合うように少し変わる
    l = with(BrushFit::Place, 80, 90);
    CHECK(laid(line, l).size() == 4);
    // トリムの先で、だんだん大きくなる
    l = with(BrushFit::Place, 80, 100);
    l.trim.end = 0.5 + 0.0625;  // 3 枚目の真ん中 (250px) の手前 25px
    CHECK(laid(line, l).size() == 2);
    l.trim.end = 260.0 / 400;
    images = laid(line, l);
    REQUIRE(images.size() == 3);
    CHECK(size_of(images[2]) == doctest::Approx(80 * 0.2).epsilon(0.01));
    CHECK(middle(images[2]) == doctest::Approx(250));
    // 線に沿わないときは、向きが変わらない
    l = with(BrushFit::Place, 40);
    l.brush.follow = false;
    const auto turned = laid(circle(300), l);
    CHECK(turned.size() == 24);
    for (const FlatContour& image : turned) CHECK(std::abs(image.points.back().p.y - image.points.front().p.y) < 1e-6);
    // 数の上限。超えるときは、間隔を広げる
    l = with(BrushFit::Place, 1, 1);
    l.brush.most = 50;
    CHECK(laid(line, l).size() == 50);
    // 無茶な値
    for (const double bad : {0.0, -5.0, 1e30}) {
        l = with(BrushFit::Place, 20);
        l.brush.length = l.brush.pitch = bad;
        CHECK(laid(line, l).size() <= 20000);
        l.brush.shift = bad;
        CHECK(laid(line, l).size() <= 20000);
    }
}

TEST_CASE("画像ブラシ: 点が角にしか無い線でも、まとまりに切れる") {
    // 砂時計の形。初めと終わりの線が交わる
    const auto line = flatten({Contour{{spot(-150, -80), spot(150, 80), spot(150, -80), spot(-150, 80)}}}, 0.05, 10);
    const auto made = laid(line, with(BrushFit::Repeat, 40));
    StrokeStyle style;
    style.width = 20;
    style.brush = true;
    std::vector<FlatContour> lines = made;
    add_sides(lines);
    const View view{};
    SpaceLook look;
    look.half = 10;
    const SpaceFrame frame{view.w.k, view.zoom, 24};
    const SpacePart part = build_space_part(project(lines, view, look), style, 0.05, frame);
    CHECK(part.sections.size() >= 4);
    std::size_t next = 0;
    for (const SpaceSection& s : part.sections) {
        CHECK(s.first == next);
        next = s.first + s.count;
    }
    CHECK(next == part.pieces.size());
    for (const expand::Piece& p : part.pieces) CHECK(expand::is_brush(p));
}
