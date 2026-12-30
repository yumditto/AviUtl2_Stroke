#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>

#include "mesh_probe.hpp"
#include "stroke/layout.hpp"
#include "stroke/shapes.hpp"

using namespace stroke;
using namespace stroke::test;

namespace {

PathPoint pt(float x, float y, float ix = 0, float iy = 0, float ox = 0, float oy = 0) {
    PathPoint p;
    p.x = x;
    p.y = y;
    p.ix = ix;
    p.iy = iy;
    p.ox = ox;
    p.oy = oy;
    return p;
}

const Path kLine{{{pt(0, 0), pt(100, 0)}, false}};
const Path kSquare{{{pt(0, 0), pt(100, 0), pt(100, 100), pt(0, 100)}, true}};

Layout trimmed(double start, double end, double offset = 0, bool loop = true) {
    Layout l;
    l.trim = {start, end, offset, loop};
    return l;
}

std::vector<FlatContour> cut(const Path& path, const Layout& layout, double half = 10) { return lay_out(flatten(path, 0.05, half), layout, half, 0.05); }

void ends(const FlatContour& c, double x0, double y0, double x1, double y1) {
    CHECK(c.points.front().p.x == doctest::Approx(x0).epsilon(1e-6));
    CHECK(c.points.front().p.y == doctest::Approx(y0).epsilon(1e-6));
    CHECK(c.points.back().p.x == doctest::Approx(x1).epsilon(1e-6));
    CHECK(c.points.back().p.y == doctest::Approx(y1).epsilon(1e-6));
}

double length(const std::vector<FlatContour>& lines) {
    double sum = 0;
    for (const FlatContour& c : lines) {
        double own = 0;
        for (std::size_t i = 0; i + 1 < c.points.size(); ++i) {
            const Vec3 &a = c.points[i].p, &b = c.points[i + 1].p;
            CHECK(c.points[i + 1].s >= c.points[i].s);
            own += std::hypot(b.x - a.x, b.y - a.y);
        }
        CHECK(c.points.back().s == doctest::Approx(own).epsilon(1e-6));
        sum += own;
    }
    return sum;
}

}  // namespace

TEST_CASE("トリム: 何もしないときは、元の線と同じ") {
    for (const Path& path : {kLine, kSquare, Path{make_shape({ShapeKind::Heart, 200, 180})}}) {
        const std::vector<FlatContour> before = flatten(path, 0.05, 10), after = lay_out(before, {}, 10, 0.05);
        REQUIRE(after.size() == before.size());
        REQUIRE(after[0].points.size() == before[0].points.size());
        CHECK(after[0].closed == before[0].closed);
        for (std::size_t i = 0; i < before[0].points.size(); ++i) {
            const FlatPoint &a = before[0].points[i], &b = after[0].points[i];
            CHECK(a.p.x == b.p.x);
            CHECK(a.p.y == b.p.y);
            CHECK(a.in.x == b.in.x);
            CHECK(a.out.y == b.out.y);
            CHECK(a.width == b.width);
            CHECK(b.at_in == doctest::Approx(a.s / before[0].points.back().s));
        }
    }
}

TEST_CASE("トリム: 開いた線") {
    ends(cut(kLine, trimmed(0.2, 0.7)).at(0), 20, 0, 70, 0);
    ends(cut(kLine, trimmed(0.7, 0.2)).at(0), 20, 0, 70, 0);  // 開始 > 終了でも、間が見える
    CHECK(cut(kLine, trimmed(0.4, 0.4)).empty());
    ends(cut(kLine, trimmed(0, 0.5, 0.25)).at(0), 25, 0, 75, 0);
    ends(cut(kLine, trimmed(0, 0.5, -10)).at(0), 0, 0, 50, 0);  // オフセット -1000%
    ends(cut(kLine, trimmed(0, 0.5, 10.25)).at(0), 25, 0, 75, 0);
    // ループあり: はみ出した分が、始点から出てくる
    const auto wrapped = cut(kLine, trimmed(0, 0.5, 0.75));
    REQUIRE(wrapped.size() == 2);
    ends(wrapped[0], 75, 0, 100, 0);
    ends(wrapped[1], 0, 0, 25, 0);
    // ループなし: はみ出した分は消える
    const auto gone = cut(kLine, trimmed(0, 0.5, 0.75, false));
    REQUIRE(gone.size() == 1);
    ends(gone[0], 75, 0, 100, 0);
    CHECK(cut(kLine, trimmed(0, 0.5, 1.0, false)).empty());
    CHECK(cut(kLine, trimmed(0, 1, 10, false)).empty());
    ends(cut(kLine, trimmed(0, 0.5, -0.25, false)).at(0), 0, 0, 25, 0);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    ends(cut(kLine, trimmed(nan, nan, nan)).at(0), 0, 0, 100, 0);
}

TEST_CASE("トリム: 閉じた線は、閉じ目をまたいで 1 本につながる") {
    const auto c = cut(kSquare, trimmed(0, 0.5, 0.75));  // 左下の角 → 左上 → 右上の角
    REQUIRE(c.size() == 1);
    CHECK_FALSE(c[0].closed);
    ends(c[0], 0, 100, 100, 0);
    REQUIRE(c[0].points.size() == 3);
    const FlatPoint& corner = c[0].points[1];  // 閉じ目の角の向きが残る (マイターが付く)
    CHECK(corner.in.y == doctest::Approx(-1));
    CHECK(corner.out.x == doctest::Approx(1));
    CHECK(corner.at_in == doctest::Approx(1));
    CHECK(corner.at_out == doctest::Approx(0));
    CHECK(length(c) == doctest::Approx(200));
    // 全部が見えているときは、ずらしても閉じたまま
    for (const double offset : {0.0, 0.3, -4.7}) {
        for (const Along along : {Along::Whole, Along::Visible}) {
            Layout l = trimmed(0, 1, offset);
            l.color_along = along;
            const auto whole = cut(kSquare, l);
            REQUIRE(whole.size() == 1);
            CHECK(whole[0].closed);
            CHECK(length(whole) == doctest::Approx(400));
        }
    }
    CHECK_FALSE(cut(kSquare, trimmed(0, 0.999)).at(0).closed);
    CHECK_FALSE(cut(kSquare, trimmed(0, 1, 0.1, false)).at(0).closed);
}

TEST_CASE("トリム: 見えている長さは、いつも (終了 - 開始) × 全体") {
    const Path eight{make_shape({ShapeKind::Infinity, 300, 160})};
    const double all = length(cut(eight, {}));
    for (int i = 0; i < 40; ++i) {
        const double start = i * 0.013, end = start + 0.4;
        for (const Along along : {Along::Whole, Along::Visible}) {
            Layout l = trimmed(start, end, i * 0.37);
            l.color_along = l.width_along = along;
            l.width.mode = WidthMode::Three;
            l.width.middle = 0.5;
            CHECK(length(cut(eight, l)) == doctest::Approx(all * 0.4).epsilon(1e-5));
        }
    }
}

TEST_CASE("色の位置: パス全体と、見えている範囲") {
    Layout l = trimmed(0, 0.5, 0.75);
    l.color_along = Along::Visible;
    const auto open = cut(kLine, l);  // 2 つに分かれても、位置は続いている
    REQUIRE(open.size() == 2);
    CHECK(open[0].points.front().at_in == doctest::Approx(0));
    CHECK(open[0].points.back().at_in == doctest::Approx(0.5));
    CHECK(open[1].points.front().at_in == doctest::Approx(0.5));
    CHECK(open[1].points.back().at_in == doctest::Approx(1));
    l.color_along = Along::Whole;
    const auto whole = cut(kLine, l);
    CHECK(whole[0].points.front().at_in == doctest::Approx(0.75));
    CHECK(whole[1].points.back().at_in == doctest::Approx(0.25));
    // 見えている範囲が全部で、閉じた線: 書き始めの場所が動く
    l.trim = {0, 1, 0.125, true};
    l.color_along = Along::Visible;
    const auto ring = cut(kSquare, l);
    REQUIRE(ring.size() == 1);
    ends(ring[0], 50, 0, 50, 0);
    CHECK(ring[0].points.front().at_out == doctest::Approx(0));
    CHECK(ring[0].points.back().at_in == doctest::Approx(1));
}

TEST_CASE("太さの範囲") {
    Layout l = trimmed(0.5, 1);
    l.width = {WidthMode::Ends, 1, 1, 0};
    CHECK(cut(kLine, l).at(0).points.front().width == doctest::Approx(0.5));
    l.width_along = Along::Visible;
    CHECK(cut(kLine, l).at(0).points.front().width == doctest::Approx(1));
    CHECK(cut(kLine, l).at(0).points.back().width == doctest::Approx(0));
}

TEST_CASE("閉じた線で、閉じ目の太さが違うとき: 両方に端が付く。同じなら閉じたまま") {
    Layout l;
    l.width = {WidthMode::Ends, 1, 1, 0.2};
    const auto open = cut(kSquare, l);
    REQUIRE(open.size() == 1);
    CHECK_FALSE(open[0].closed);
    l.trim.offset = 0.25;  // 見えている範囲が基準なら、その始まりで切れる
    l.width_along = Along::Visible;
    const auto moved = cut(kSquare, l);
    REQUIRE(moved.size() == 1);
    CHECK_FALSE(moved[0].closed);
    ends(moved[0], 100, 0, 100, 0);
    // 太さは「パス全体」、色は「見えている範囲」: 切れるのは元の閉じ目
    l.width_along = Along::Whole;
    l.color_along = Along::Visible;
    const auto mixed = cut(kSquare, l);
    REQUIRE(mixed.size() == 1);
    CHECK_FALSE(mixed[0].closed);
    ends(mixed[0], 0, 0, 0, 0);
    CHECK(length(mixed) == doctest::Approx(400));
    l = {};
    l.width = {WidthMode::Three, 0.5, 1, 0.5};
    CHECK(cut(kSquare, l).at(0).closed);
}

TEST_CASE("太さが変わる線の形: 曲線の上に、その場所の太さの円を並べた形と同じ") {
    const Path curve{{{pt(-150, 80, 0, 0, 150, -300), pt(150, -80, -150, 300)}, false}};
    const std::vector<FlatContour> fine = flatten(curve, 0.002, 60);
    const double all = fine[0].points.back().s;
    for (int i = 0; i < kWidthProfileCount + 2; ++i) {
        CAPTURE(i);
        Layout l = trimmed(0.1, 0.95);
        l.width.mode = i < kWidthProfileCount ? WidthMode::Profile : i == kWidthProfileCount ? WidthMode::Ends : WidthMode::Three;
        l.width.profile = static_cast<WidthProfile>(std::min(i, kWidthProfileCount - 1));
        l.width.start = 0.1;
        l.width.end = 0.4;
        l.width_along = i % 2 == 0 ? Along::Whole : Along::Visible;
        StrokeStyle style;
        style.width = 60;
        const StrokeMesh mesh = build_mesh(lay_out(flatten(curve, 0.05, 30), l, 30, 0.05), style, 0.05);
        // 正解: 細かい折れ線の上に、円を並べる
        std::vector<Circles::C> list;
        std::size_t k = 0;
        for (int j = 0; j <= 3000; ++j) {
            const double t = 0.1 + 0.85 * j / 3000.0, s = t * all;
            while (k + 2 < fine[0].points.size() && fine[0].points[k + 1].s < s) ++k;
            const FlatPoint &a = fine[0].points[k], &b = fine[0].points[k + 1];
            const double x = (s - a.s) / (b.s - a.s);
            list.push_back({a.p.x + (b.p.x - a.p.x) * x, a.p.y + (b.p.y - a.p.y) * x,
                            std::max(30 * width_at(l.width, l.width_along == Along::Whole ? t : (t - 0.1) / 0.85), 0.5)});
        }
        const auto truth = [&](double x, double y) {
            double best = 1e30;
            for (const Circles::C& c : list) best = std::min(best, std::hypot(x - c.x, y - c.y) - c.r);
            return best;
        };
        const Mismatch m = compare(cover(mesh, style, 1.9f), truth, 0.15);
        CAPTURE(m.x);
        CAPTURE(m.y);
        CHECK(m.missing == 0);
        CHECK(m.extra == 0);
    }
}

TEST_CASE("ペン「平」: 線に垂直な幅になる") {
    // まっすぐな線の上で太さが 0 → 100% → 0 (葉) に変わる。縁の高さが、その場所の太さの半分と同じ
    Layout l;
    l.width = {WidthMode::Profile, 1, 1, 1, 0.5, WidthProfile::Leaf};
    StrokeStyle style;
    style.width = 80;
    style.pen = Pen::Flat;
    const StrokeMesh mesh = build_mesh(lay_out(flatten(kLine, 0.05, 40), l, 40, 0.05), style, 0.05);
    const auto truth = [&](double x, double y) {
        if (x < 0 || x > 100) return std::hypot(x < 0 ? -x : x - 100, y) - 0.5;  // 端は、一番細い 1px の丸
        const auto half = [&](double at) { return std::max(40 * width_at(l.width, std::clamp(at / 100, 0.0, 1.0)), 0.5); };
        const double slope = (half(x + 0.01) - half(x - 0.01)) / 0.02;
        return (std::abs(y) - half(x)) / std::sqrt(1 + slope * slope);
    };
    const Mismatch m = compare(cover(mesh, style, 0.43f), truth, 0.15);
    CAPTURE(m.x);
    CAPTURE(m.y);
    CHECK(m.missing == 0);
    CHECK(m.extra == 0);
}

TEST_CASE("点だけの線・とても短い見え方でも落ちない") {
    const Path dot{{{pt(5, 6)}, false}};
    CHECK(cut(dot, {}).size() == 1);
    CHECK(cut(dot, trimmed(0, 0.5, 3)).size() == 1);
    CHECK(cut(dot, trimmed(0, 0)).empty());
    CHECK(cut(dot, trimmed(0, 1, 2, false)).empty());
    CHECK(cut({}, {}).empty());
    for (const double size : {1e-12, 1e-9, 1e-7, 1e-5, 1e-3}) {
        for (const double start : {0.0, 0.25, 0.5, 0.999999, 1.0}) {
            Layout l = trimmed(start - size, start);
            l.width = {WidthMode::Profile, 1, 1, 1, 0.5, WidthProfile::Pulse};
            for (const Along along : {Along::Whole, Along::Visible}) {
                l.width_along = along;
                for (const FlatContour& c : cut(kSquare, l)) {
                    for (const FlatPoint& p : c.points) CHECK(std::isfinite(p.p.x + p.p.y + p.width + p.s + p.at_in + p.in.x + p.out.y));
                }
                StrokeStyle style;
                const StrokeMesh mesh = build_mesh(cut(kSquare, l), style, 0.05);
                for (const expand::Node& n : mesh.nodes) CHECK(std::isfinite(n.x + n.y + n.radius + n.slope_in + n.slope_out));
            }
        }
    }
}

TEST_CASE("線の範囲は、トリムと関係なく決まる") {
    const Bounds b = line_bounds(flatten(kSquare, 0.05, 10), 10);
    CHECK(b.left == -10);
    CHECK(b.bottom == 110);
    CHECK(line_bounds({}, 10).right == 0);
}
