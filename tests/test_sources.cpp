// SVG・文字の並び・軌跡
#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <limits>

#include "stroke/bezier.hpp"
#include "stroke/outline.hpp"
#include "stroke/path_edit.hpp"
#include "stroke/svg.hpp"
#include "stroke/text_shape.hpp"
#include "stroke/trail.hpp"

using namespace stroke;

namespace {

void near(const Vec3& a, double x, double y, double slack = 1e-3) {
    CHECK(std::abs(a.x - x) < slack);
    CHECK(std::abs(a.y - y) < slack);
}

Path box(double left, double top, double width, double height) {
    ContourBuilder b;
    for (const Vec3& p : {Vec3{left, top}, Vec3{left + width, top}, Vec3{left + width, top + height}, Vec3{left, top + height}}) b.line_to(p);
    return {b.finish(true)};
}

// 2 行。「AB C」と「D」
TextShape two_lines() {
    TextShape s;
    s.lines = {{2000, 4, 800}, {500, 1, 1800}};
    s.height = 2000;
    s.letters = {{box(0, -700, 400, 700), 0, 0}, {box(500, -700, 400, 700), 0, 1}, {{}, 0, 2}, {box(1500, -700, 500, 700), 0, 3}, {box(0, -700, 500, 700), 1, 0}};
    return s;
}

std::vector<FlatPoint> flat_points(const Path& p) { return flatten(p, 0.01, 0).at(0).points; }

}  // namespace

TEST_CASE("SVG: 真ん中を原点に、長い辺を 1 にする。形ごとにまとまりになる") {
    const SvgLines s = read_svg(R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">
        <path fill="none" d="M0 0h24v24H0z"/>
        <path d="M2 2h20v10h-20z M4 4v6h6v-6z"/>
        <circle cx="12" cy="12" r="3" fill="none" stroke="black"/>
        <path d="M2 2 L22 12" stroke="red" fill="none"/></svg>)");
    CHECK(s.ok);
    CHECK_FALSE(s.has_text);
    CHECK(s.skipped == 1);  // アイコンの、大きさだけを決める透明な四角
    REQUIRE(s.path.size() == 4);
    const Extent e = extent_of(s.path);
    CHECK(e.width() == doctest::Approx(1).epsilon(1e-5));
    CHECK(e.left == doctest::Approx(-0.5).epsilon(1e-5));
    CHECK(e.top + e.bottom == doctest::Approx(0).epsilon(1e-5));
    CHECK(s.path[0].letter == 0);
    CHECK(s.path[1].letter == 0);
    CHECK(s.path[2].letter == 1);
    CHECK(s.path[3].letter == 2);
    CHECK(s.path[0].closed);
    CHECK(s.path[0].points.size() == 4);  // 書いた順。まっすぐな所にハンドルは付かない
    near(position(s.path[0].points[0]), -0.5, s.path[0].points[0].y);
    CHECK(norm(out_handle(s.path[0].points[0])) == 0);
    CHECK_FALSE(s.path[3].closed);
    const Path big = scaled(s.path, 400);
    CHECK(extent_of(big).width() == doctest::Approx(400).epsilon(1e-5));
}

TEST_CASE("SVG: 壊れたものと、線の無いもの") {
    CHECK_FALSE(read_svg("").ok);
    CHECK_FALSE(read_svg("hello").ok);
    CHECK(read_svg("<svg").path.empty());
    CHECK(read_svg("<svg></svg>").path.empty());
    CHECK(read_svg("<svg><path d=\"M nan nan L 1e30 1e30 L z\"/></svg>").path.empty());
    CHECK(read_svg("<svg><path d=\"M 5 5\"/><rect width=\"0\" height=\"0\"/></svg>").path.empty());
    const SvgLines t = read_svg("<svg><text x=\"0\" y=\"10\">A</text></svg>");
    CHECK(t.has_text);
    CHECK(t.path.empty());
}

TEST_CASE("文字の並び: 揃え・字間・行間") {
    const TextShape s = two_lines();
    const auto left_of = [](const Path& p, std::size_t i) { return extent_of({p[i]}).left; };
    const Path center = place_text(s, {100, 0, 0, TextAlign::Center});
    REQUIRE(center.size() == 4);  // 空白は入らない
    CHECK(left_of(center, 0) == doctest::Approx(-100));
    CHECK(left_of(center, 3) == doctest::Approx(-25));
    CHECK(center[2].letter == 2);
    CHECK(center[3].letter == 3);
    CHECK(extent_of({center[0]}).bottom == doctest::Approx(-20));  // ベースライン 80、全体の高さ 200
    CHECK(extent_of({center[3]}).bottom == doctest::Approx(80));

    const Path left = place_text(s, {100, 10, 0, TextAlign::Left});
    CHECK(left_of(left, 0) == doctest::Approx(0));
    CHECK(left_of(left, 1) == doctest::Approx(60));
    CHECK(left_of(left, 2) == doctest::Approx(180));  // 空白の分も、字間が広がる
    CHECK(left_of(left, 3) == doctest::Approx(0));
    const Path right = place_text(s, {100, 10, 0, TextAlign::Right});
    CHECK(extent_of({right[2]}).right == doctest::Approx(0));
    CHECK(extent_of({right[3]}).right == doctest::Approx(0));

    const Path apart = place_text(s, {100, 0, 40, TextAlign::Center});
    CHECK(extent_of({apart[3]}).bottom - extent_of({apart[0]}).bottom == doctest::Approx(140));
    CHECK(extent_of({apart[0]}).bottom == doctest::Approx(-40));
}

TEST_CASE("文字の並び: 空と壊れた値") {
    CHECK(place_text({}, {}).empty());
    CHECK(place_text(two_lines(), {0, 0, 0, TextAlign::Left}).empty());
    const double nan = std::numeric_limits<double>::quiet_NaN();
    CHECK(place_text(two_lines(), {nan, 0, 0, TextAlign::Left}).empty());
    CHECK(place_text(two_lines(), {100, nan, nan, TextAlign::Left}).size() == 4);
}

TEST_CASE("グループ制御: 拡大・回転・移動の順に掛け、元に戻せる") {
    const Vec3 moved = GroupMove{100, -20, 90, 2, 7}.move().at({10, 0, 3});  // 90 度で、右のものが下へ来る
    CHECK(moved.x == doctest::Approx(100));
    CHECK(moved.y == doctest::Approx(0));
    CHECK(moved.z == doctest::Approx(13));
    const Move3 g = GroupMove{3, 5, 33, 0.7, 50, 20, -40}.move();
    const Vec3 back = g.inverse().at(g.at({-40, 12, 8}));
    CHECK(back.x == doctest::Approx(-40));
    CHECK(back.y == doctest::Approx(12));
    CHECK(back.z == doctest::Approx(8));
    CHECK(std::isfinite(GroupMove{3, 5, 33, 0}.move().inverse().at({1, 2}).x));
}

TEST_CASE("グループ制御: 本体の行列と比べて、回転の順番が分かる") {
    const std::vector<GroupMove> groups{{50, 20, 30, 1.2, -80, 25, 40}, {-10, 5, -15, 1, 30, -35, 10}};
    for (int i = 0; i < kTurnOrderCount; ++i) {
        const auto order = static_cast<TurnOrder>(i);
        const Move3 all = groups[0].move(order) * groups[1].move(order);
        float rows[4][4] = {}, columns[4][4] = {};
        const Row* const r[3] = {&all.x, &all.y, &all.z};
        for (int a = 0; a < 3; ++a) {
            const double v[4] = {r[a]->x, r[a]->y, r[a]->z, r[a]->k};
            for (int b = 0; b < 4; ++b) columns[a][b] = rows[b][a] = static_cast<float>(v[b]);
        }
        columns[3][3] = rows[3][3] = 1;
        for (const auto* m : {&rows, &columns}) {
            const TurnMatch found = match_turn_order(*m, groups);
            CHECK(found.order == order);
            CHECK(found.error < 0.01);
            CHECK(found.only);
        }
    }
    // 1 つの軸だけなら、どの順番でも同じ
    const GroupMove flat{100, 0, 45, 1};
    const Move3 m = flat.move(TurnOrder::XZY);
    const float one[4][4] = {{static_cast<float>(m.x.x), static_cast<float>(m.x.y), 0, 100}, {static_cast<float>(m.y.x), static_cast<float>(m.y.y), 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    const TurnMatch any = match_turn_order(one, std::span(&flat, 1));
    CHECK(any.order == TurnOrder::ZYX);
    CHECK_FALSE(any.only);
}

TEST_CASE("軌跡: 円を回る動きは、ほぼ円になる") {
    std::vector<TrailSpot> spots;
    for (int i = 0; i <= 30; ++i) spots.push_back({200 * std::cos(i * 0.2), 200 * std::sin(i * 0.2), 0, false});
    const Path p = trail_path(spots);
    REQUIRE(p.size() == 1);
    CHECK_FALSE(p[0].closed);
    CHECK(p[0].points.size() == 31);
    for (const FlatPoint& f : flat_points(p)) CHECK(std::abs(std::hypot(f.p.x, f.p.y) - 200) < 0.05);
}

TEST_CASE("軌跡: 折れた所は角のまま、止まっている間は 1 つの点") {
    std::vector<TrailSpot> spots;
    for (int i = 0; i <= 10; ++i) spots.push_back({i * 10.0, 0, 0, false});
    for (int i = 0; i < 5; ++i) spots.push_back({100, 0, 0, false});
    for (int i = 1; i <= 10; ++i) spots.push_back({100, i * 10.0, 0, false});
    const Path p = trail_path(spots);
    REQUIRE(p.size() == 1);
    CHECK(p[0].points.size() == 21);
    for (const FlatPoint& f : flat_points(p)) CHECK(std::min(std::abs(f.p.y), std::abs(f.p.x - 100)) < 1e-3);  // はみ出さない
    CHECK((p[0].points[10].flags & kPointSmooth) == 0);
    CHECK((p[0].points[5].flags & kPointSmooth) != 0);
}

TEST_CASE("軌跡: 来た道を戻っても、はみ出さない") {
    std::vector<TrailSpot> spots;
    for (int i = 0; i <= 10; ++i) spots.push_back({i * 10.0, 0, 0, false});
    for (int i = 9; i >= 0; --i) spots.push_back({i * 10.0, 0, 0, false});
    for (const FlatPoint& f : flat_points(trail_path(spots))) {
        CHECK(std::abs(f.p.y) < 1e-6);
        CHECK(f.p.x < 100.001);
    }
}

TEST_CASE("軌跡: 切れ目と壊れた値で、線を分ける") {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const Path p = trail_path({{0, 0, 0, false}, {10, 0, 0, false}, {50, 0, 0, true}, {60, 0, 0, false}, {nan, 0, 0, false}, {70, 0, 0, false}, {80, 5, 0, false}});
    REQUIRE(p.size() == 3);
    CHECK(p[0].points.size() == 2);
    CHECK(p[1].letter == 1);
    CHECK(p[2].points[0].x == 70);
    CHECK(trail_path({}).empty());
    CHECK(trail_path({{5, 5, 0, false}}).size() == 1);
}

TEST_CASE("軌跡: 奥行きの動きにも付いていき、奥への折り返しは角になる") {
    std::vector<TrailSpot> spots;
    for (int i = 0; i <= 20; ++i) spots.push_back({200 * std::cos(i * 0.2), 50, 200 * std::sin(i * 0.2), false});
    Path p = trail_path(spots);
    REQUIRE(p.size() == 1);
    for (std::size_t i = 0; i + 1 < p[0].points.size(); ++i) {
        const Vec3 mid = point_at(segment_between(p[0].points[i], p[0].points[i + 1]), 0.5);
        CHECK(std::hypot(mid.x, mid.z) == doctest::Approx(200).epsilon(0.001));
        CHECK(mid.y == doctest::Approx(50));
    }
    spots.clear();
    for (int i = 0; i <= 10; ++i) spots.push_back({i * 10.0, 0, 0, false});
    for (int i = 1; i <= 10; ++i) spots.push_back({100, 0, i * 10.0, false});
    p = trail_path(spots);
    REQUIRE(p[0].points.size() == 21);
    CHECK((p[0].points[10].flags & kPointSmooth) == 0);
    CHECK((p[0].points[9].flags & kPointSmooth) != 0);
}
