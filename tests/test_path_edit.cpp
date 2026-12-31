#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <limits>

#include "stroke/bezier.hpp"
#include "stroke/path_edit.hpp"
#include "stroke/shapes.hpp"

using namespace stroke;

namespace {

PathPoint pt(float x, float y, float ix = 0, float iy = 0, float ox = 0, float oy = 0, std::uint32_t flags = 0) {
    PathPoint p;
    p.x = x;
    p.y = y;
    p.ix = ix;
    p.iy = iy;
    p.ox = ox;
    p.oy = oy;
    p.flags = flags;
    return p;
}

PathData path_of(std::initializer_list<PathPoint> points, bool closed = false) {
    PathData d;
    d.count = 0;
    d.flags = closed ? kPathClosed : 0;
    for (const PathPoint& p : points) d.points[d.count++] = p;
    return d;
}

void near(const Vec3& a, double x, double y, double slack = 1e-3) {
    CHECK(std::abs(a.x - x) < slack);
    CHECK(std::abs(a.y - y) < slack);
}

// 折れ線 a の上の点が、全部 b の曲線の近くにあるか (一番遠い距離)
double farthest(const PathData& a, const PathData& b) {
    double worst = 0;
    const auto fa = flatten(to_path(a), 0.01, 0), fb = flatten(to_path(b), 0.01, 0);
    REQUIRE(fa.size() == fb.size());
    for (std::size_t k = 0; k < fa.size(); ++k) {
        for (const FlatPoint& p : fa[k].points) {
            double best = 1e9;
            for (std::size_t i = 0; i + 1 < fb[k].points.size(); ++i) {
                const Vec3 u = fb[k].points[i].p, d = fb[k].points[i + 1].p - u;
                const double t = std::clamp(dot(p.p - u, d) / std::max(dot(d, d), 1e-12), 0.0, 1.0);
                best = std::min(best, norm(p.p - (u + d * t)));
            }
            worst = std::max(worst, best);
        }
    }
    return worst;
}

}  // namespace

TEST_CASE("曲線の長さと、長さから引いた t") {
    const Cubic line{{0, 0}, {0, 0}, {300, 400}, {300, 400}};
    const ArcLength a(line);
    CHECK(a.total() == doctest::Approx(500));
    CHECK(a.at(0.5) == doctest::Approx(250));
    CHECK(a.t_at(250) == doctest::Approx(0.5));
    CHECK(a.t_at(-1) == 0);
    CHECK(a.t_at(501) == 1);
    // 半径 100 の 4 分の 1 の円
    const double k = 100 * 0.5522847498;
    const ArcLength arc(Cubic{{100, 0}, {100, k}, {k, 100}, {0, 100}});
    CHECK(arc.total() == doctest::Approx(157.0796).epsilon(0.001));
    for (const double t : {0.1, 0.37, 0.8}) CHECK(arc.t_at(arc.at(t)) == doctest::Approx(t).epsilon(1e-6));
    const ArcLength dot(Cubic{{5, 5}, {5, 5}, {5, 5}, {5, 5}});
    CHECK(dot.total() == 0);
    CHECK(dot.t_at(1) == 1);
}

TEST_CASE("隣の点: 開いた線の端・閉じた線・いくつかの線") {
    PathData d = path_of({pt(0, 0), pt(1, 0), pt(2, 0), pt(5, 0, 0, 0, 0, 0, kPointNewLine), pt(6, 0)});
    CHECK_FALSE(previous_point(d, 0));
    CHECK(next_point(d, 0) == 1u);
    CHECK_FALSE(next_point(d, 2));
    CHECK_FALSE(previous_point(d, 3));
    CHECK_FALSE(next_point(d, 4));
    CHECK_FALSE(next_point(d, 5));
    d.flags = kPathClosed;
    CHECK(previous_point(d, 0) == 2u);
    CHECK(next_point(d, 4) == 3u);
    CHECK(has_side(d, 0, Side::In));
    d.count = 1;
    CHECK_FALSE(next_point(d, 0));
}

TEST_CASE("点を足しても、形・太さ・ねじれが変わらない") {
    PathData d = path_of({pt(-200, 60, 0, 0, 150, -260), pt(0, 0, -80, 20, 40, -10, kPointSmooth), pt(200, -60, -150, 260, 30, 30)});
    SUBCASE("開いた線") {}
    SUBCASE("閉じた線") { d.flags = kPathClosed; }
    d.points[0].width = 0.5f;
    d.points[1].width = 2.0f;
    d.points[1].twist = 90;
    const PathData before = d;
    for (const double t : {0.5, 0.2}) {
        d = before;
        const std::uint32_t segment = d.flags == kPathClosed ? 2u : 1u;
        const Vec3 want = *segment_point(before, segment, t);
        const auto at = insert_point(d, segment, t);
        REQUIRE(at == segment + 1);
        CHECK(d.count == 4);
        CHECK(d.selected == *at);
        CHECK(is_smooth(d, *at));
        near(position(d.points[*at]), want.x, want.y);
        CHECK(farthest(before, d) < 0.03);
        CHECK(farthest(d, before) < 0.03);
        CHECK(d.points[*at].width > 0.5f);
        CHECK(d.points[*at].width < 2.0f);
    }
}

TEST_CASE("まっすぐな線の途中に足した点は、引っ張ると曲がる") {
    PathData d = path_of({pt(0, 0), pt(200, 0)});
    REQUIRE(insert_point(d, 0, 0.5) == 1u);
    near(position(d.points[1]), 100, 0);
    near(in_handle(d.points[1]), -50, 0);
    near(out_handle(d.points[1]), 50, 0);
    near(out_handle(d.points[0]), 0, 0);
    CHECK_FALSE(insert_point(d, 2, 0.5));  // 開いた線の終わりの先
    CHECK_FALSE(insert_point(d, 9, 0.5));
}

TEST_CASE("点は 256 個まで") {
    PathData d;
    d.count = kMaxPathPoints;
    for (std::uint32_t i = 0; i < d.count; ++i) d.points[i] = pt(static_cast<float>(i), 0);
    const PathData before = d;
    CHECK_FALSE(insert_point(d, 3, 0.5));
    CHECK_FALSE(extend_line(d, 255, 300, 0));
    CHECK_FALSE(add_point(d));
    CHECK(std::memcmp(&before, &d, sizeof(d)) == 0);
    d.selected = 255;
    CHECK(remove_point(d));
    CHECK(d.count == 255);
    CHECK(d.selected == 254);
    CHECK(add_point(d));
    CHECK(d.count == 256);
}

TEST_CASE("ハンドル: なめらかな点では反対側も動き、片側だけにもできる") {
    PathData d = path_of({pt(-100, 0), pt(0, 0, -30, 0, 60, 0, kPointSmooth), pt(100, 0)});
    REQUIRE(move_handle(d, 1, Side::Out, 0, 40, false));
    near(out_handle(d.points[1]), 0, 40);
    near(in_handle(d.points[1]), 0, -30);  // 長さはそのまま
    CHECK(d.selected == 1);
    REQUIRE(move_handle(d, 1, Side::In, -20, 10, true));  // 片側だけ
    near(in_handle(d.points[1]), -20, 10);
    near(out_handle(d.points[1]), 0, 40);
    CHECK_FALSE(is_smooth(d, 1));
    REQUIRE(move_handle(d, 1, Side::In, -50, 0, false));  // その後も別々に動く
    near(out_handle(d.points[1]), 0, 40);
    CHECK_FALSE(move_handle(d, 1, Side::In, std::numeric_limits<float>::quiet_NaN(), 0, false));
    near(in_handle(d.points[1]), -50, 0);
    CHECK_FALSE(move_handle(d, 7, Side::In, 0, 0, false));
}

TEST_CASE("なめらか → 角 → なめらか") {
    PathData d = path_of({pt(-90, 0), pt(0, 0, 0, 0, 0, 0), pt(90, 120)});
    d.selected = 1;
    CHECK_FALSE(is_smooth(d, 1));
    REQUIRE(toggle_smooth(d));
    CHECK(is_smooth(d, 1));
    const Vec3 along = unit(Vec3{180, 120});  // 前の点から次の点への向き
    near(out_handle(d.points[1]), along.x * 50, along.y * 50);
    near(in_handle(d.points[1]), along.x * -30, along.y * -30);
    REQUIRE(toggle_smooth(d));
    near(out_handle(d.points[1]), 0, 0);
    near(in_handle(d.points[1]), 0, 0);
    // 片側だけ動かした点は、長さを残して一直線にする
    d.points[1] = pt(0, 0, -30, 0, 0, 40);
    REQUIRE(toggle_smooth(d));
    const double r = std::sqrt(0.5);
    near(in_handle(d.points[1]), -30 * r, -30 * r);
    near(out_handle(d.points[1]), 40 * r, 40 * r);
    // 端の点は、線の側だけ
    d.selected = 0;
    REQUIRE(toggle_smooth(d));
    CHECK(is_smooth(d, 0));
    CHECK(norm(out_handle(d.points[0])) > 1);
    near(in_handle(d.points[0]), 0, 0);
    REQUIRE(toggle_smooth(d));
    near(out_handle(d.points[0]), 0, 0);
}

TEST_CASE("線を先へ伸ばす") {
    SUBCASE("終わりの先。流れに合わせて曲がる") {
        PathData d = path_of({pt(0, 0), pt(100, 0, -30, 0)});
        REQUIRE(extend_line(d, 1, 190, 90) == 2u);
        CHECK(d.count == 3);
        CHECK(d.selected == 2);
        near(position(d.points[2]), 190, 90);
        CHECK(is_smooth(d, 1));
        const double third = std::hypot(90, 90) / 3;
        near(out_handle(d.points[1]), third, 0);
        REQUIRE(move_new_end(d, 2, 100, 60));
        near(out_handle(d.points[1]), 20, 0);
        near(in_handle(d.points[2]), 10, -30);
    }
    SUBCASE("まっすぐな線の先は、まっすぐ") {
        PathData d = path_of({pt(0, 0), pt(100, 0)});
        REQUIRE(extend_line(d, 1, 150, 80) == 2u);
        near(out_handle(d.points[1]), 0, 0);
        near(in_handle(d.points[2]), 0, 0);
        CHECK_FALSE(is_smooth(d, 1));
    }
    SUBCASE("初めの先。「ここから新しい線」の印も移る") {
        PathData d = path_of({pt(0, 0), pt(10, 0), pt(50, 0, 0, 0, 30, 0, kPointNewLine), pt(100, 0)});
        REQUIRE(extend_line(d, 2, 20, 40) == 2u);
        CHECK(d.count == 5);
        CHECK(d.points[2].flags == kPointNewLine);
        CHECK((d.points[3].flags & kPointNewLine) == 0);
        near(position(d.points[2]), 20, 40);
        CHECK(in_handle(d.points[3]).x < -10);
        CHECK(next_point(d, 2) == 3u);
        CHECK_FALSE(next_point(d, 1));
    }
    SUBCASE("途中の点・閉じた線は伸ばせない") {
        PathData d = path_of({pt(0, 0), pt(10, 0), pt(20, 0)});
        CHECK_FALSE(extend_line(d, 1, 0, 0));
        d.flags = kPathClosed;
        CHECK_FALSE(extend_line(d, 2, 0, 0));
        CHECK(d.count == 3);
    }
}

TEST_CASE("「点を追加」「点を削除」ボタン") {
    PathData d;  // 置いた直後の S 字
    const PathData start = d;
    REQUIRE(add_point(d));  // 始点と次の点の真ん中
    CHECK(d.count == 3);
    CHECK(d.selected == 1);
    CHECK(farthest(d, start) < 0.03);
    REQUIRE(remove_point(d));
    CHECK(d.count == 2);
    CHECK_FALSE(remove_point(d));  // 2 個は残す
    d.selected = 1;
    REQUIRE(add_point(d));  // 終わりの点なら、先へ伸びる
    CHECK(d.count == 3);
    CHECK(d.selected == 2);
    const Vec3 along = unit(position(start.points[1]) - (position(start.points[1]) + in_handle(start.points[1])));
    CHECK(dot(unit(position(d.points[2]) - position(d.points[1])), along) == doctest::Approx(1).epsilon(1e-4));
    d.selected = 99;  // 壊れた番号でも落ちない
    CHECK(remove_point(d));
    CHECK(d.count == 2);
    PathData many = path_of({pt(0, 0), pt(1, 0), pt(2, 0), pt(9, 0, 0, 0, 0, 0, kPointNewLine), pt(9, 5), pt(9, 9)});
    many.selected = 3;
    CHECK(remove_point(many));
    CHECK(many.points[3].flags == kPointNewLine);  // 次の点が、新しい線の始まりになる
    CHECK(many.points[3].y == 5);
    PathData none = path_of({});
    CHECK_FALSE(add_point(none));
    CHECK_FALSE(remove_point(none));
    CHECK_FALSE(toggle_smooth(none));
}

TEST_CASE("点ごとの太さとねじれ") {
    PathData d;
    CHECK(set_point_width(d, 1, 2.5f));
    CHECK(d.points[1].width == 2.5f);
    CHECK(d.selected == 1);
    CHECK(set_point_width(d, 1, -3));
    CHECK(d.points[1].width == 0);
    CHECK(set_point_width(d, 1, 1e9f));
    CHECK(d.points[1].width == kMaxPointWidth);
    CHECK_FALSE(set_point_width(d, 1, std::numeric_limits<float>::quiet_NaN()));
    CHECK_FALSE(set_point_width(d, 2, 1));
    // 170 度から先へ回すと、-170 度に戻らず 190 度になる
    CHECK(turn_point_twist(d, 0, 100));
    CHECK(turn_point_twist(d, 0, 170));
    CHECK(turn_point_twist(d, 0, -170));
    CHECK(d.points[0].twist == doctest::Approx(190));
    CHECK(turn_point_twist(d, 0, 160));
    CHECK(d.points[0].twist == doctest::Approx(160));
}

TEST_CASE("点の奥行き: 前後がなめらかにつながり、元に戻せばハンドルも戻る") {
    PathData d;
    CHECK(set_point_depth(d, 0, 300));
    CHECK(d.points[0].z == 300);
    CHECK(d.selected == 0);
    CHECK(d.points[1].z == 0);
    // 奥行きは、端から端まで一方向に変わる
    const auto depths = [](const PathData& path) {
        std::vector<double> z;
        const std::vector<FlatContour> flat = flatten(to_path(path), 0.01, 0);
        for (const FlatPoint& p : flat[0].points) z.push_back(p.p.z);
        return z;
    };
    const std::vector<double> z = depths(d);
    CHECK(z.front() == doctest::Approx(300));
    CHECK(std::is_sorted(z.rbegin(), z.rend()));
    CHECK(set_point_depth(d, 0, 0));
    const PathData fresh;
    for (int i = 0; i < 2; ++i) {
        CHECK(std::abs(d.points[i].iz) < 1e-3);
        CHECK(std::abs(d.points[i].oz) < 1e-3);
        CHECK(d.points[i].oy == fresh.points[i].oy);
    }

    // なめらかな点では、線の向きが奥行きも含めて続く。奥行きの山では、前後が山を越えない
    d = path_of({pt(0, 0, 0, 0, 40, -30), pt(200, 0, -60, 20, 90, -30, kPointSmooth), pt(300, 100, -20, -60, 30, 90, kPointSmooth), pt(100, 300)});
    CHECK(set_point_depth(d, 1, -100));
    CHECK(set_point_depth(d, 2, -260));
    CHECK(set_point_depth(d, 3, -400));
    for (int i = 1; i < 3; ++i) CHECK(norm(unit(in_handle(d.points[i])) + unit(out_handle(d.points[i]))) < 0.02);
    CHECK(d.points[1].oz < -10);
    const std::vector<double> down = depths(d);
    CHECK(std::is_sorted(down.rbegin(), down.rend()));
    CHECK(set_point_depth(d, 2, 500));
    const std::vector<double> hill = depths(d);
    CHECK(*std::max_element(hill.begin(), hill.end()) == doctest::Approx(500).epsilon(1e-6));

    // 角と、ハンドルの無い点では、まっすぐ
    d = path_of({pt(0, 0), pt(100, 0), pt(100, 100)}, true);
    CHECK(set_point_depth(d, 1, 80));
    CHECK(d.points[1].iz == 0);
    CHECK(d.points[0].oz == 0);
    CHECK_FALSE(set_point_depth(d, 3, 1));
    CHECK_FALSE(set_point_depth(d, 0, std::numeric_limits<float>::infinity()));
    CHECK(set_point_depth(d, 0, 1e9f));
    CHECK(d.points[0].z == kMaxDepth);

    // ハンドルを縮めても、奥行きの傾きは変わらない。伸ばした先の点は、端と同じ奥行き
    d = path_of({pt(0, 0, 0, 0, 100, 0), pt(300, 0)});
    CHECK(set_point_depth(d, 0, 90));
    const float oz = d.points[0].oz;
    CHECK(oz < 0);
    CHECK(move_handle(d, 0, Side::Out, 0, 50, false));
    CHECK(d.points[0].oz == doctest::Approx(oz * 0.5));
    const auto made = extend_line(d, 0, -200, 0);
    REQUIRE(made);
    CHECK(d.points[*made].z == 90);
}

TEST_CASE("点での向きと、線の上の場所") {
    const PathData d = path_of({pt(0, 0), pt(100, 0), pt(100, 300)});
    const double r = std::sqrt(0.5);
    near(direction_at(d, 0), 1, 0);
    near(direction_at(d, 1), r, r);
    near(direction_at(d, 2), 0, 1);
    CHECK(place_of(d, 0) == 0);
    CHECK(place_of(d, 1) == doctest::Approx(0.25));
    CHECK(place_of(d, 2) == doctest::Approx(1));
    const PathData hairpin = path_of({pt(0, 0), pt(100, 0), pt(0, 0)});
    near(direction_at(hairpin, 1), -1, 0);
    const PathData dots = path_of({pt(5, 5), pt(5, 5)});
    CHECK(place_of(dots, 1) == 0);
    CHECK(norm(direction_at(dots, 0)) == doctest::Approx(1));
}

TEST_CASE("図形をパスにする。形は同じ") {
    for (int k = 0; k < kShapeKindCount; ++k) {
        ShapeParams s;
        s.kind = static_cast<ShapeKind>(k);
        s.sides = kMaxSides;
        s.corner = 3;
        s.waves = kMaxWaves;
        const Contour c = make_shape(s);
        PathData d;
        REQUIRE(path_from({c}, d));  // 一番点の多い設定でも入る
        CHECK(d.count == c.points.size());
        CHECK((d.flags == kPathClosed) == c.closed);
        const Path back = to_path(d);
        REQUIRE(back.size() == 1);
        CHECK(back[0].closed == c.closed);
        CHECK(std::memcmp(back[0].points.data(), c.points.data(), c.points.size() * sizeof(PathPoint)) == 0);
    }
    PathData d;
    CHECK_FALSE(path_from({{std::vector<PathPoint>(257), false}}, d));
    CHECK_FALSE(path_from(Path{}, d));
    CHECK(d.count == 2);
}
