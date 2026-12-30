#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include "mesh_probe.hpp"
#include "stroke/layout.hpp"
#include "stroke/shapes.hpp"

using namespace stroke;
using namespace stroke::test;

namespace {

PathPoint pt(float x, float y, float ix = 0, float iy = 0, float ox = 0, float oy = 0, float w = 1) {
    PathPoint p;
    p.x = x;
    p.y = y;
    p.ix = ix;
    p.iy = iy;
    p.ox = ox;
    p.oy = oy;
    p.width = w;
    return p;
}

const Path kLine{{{pt(0, 0), pt(300, 0)}, false}};
const Path kSquare{{{pt(0, 0), pt(100, 0), pt(100, 100), pt(0, 100)}, true}};

StrokeStyle style_of(float width, Cap cap) {
    StrokeStyle s;
    s.width = width;
    s.start = s.end = cap;
    return s;
}

Layout dashed(DashMode mode, const StrokeStyle& style) {
    Layout l;
    l.dash.mode = mode;
    l.dash.start_cap = style.start != Cap::Butt;
    l.dash.end_cap = style.end != Cap::Butt;
    return l;
}

std::vector<FlatContour> cut(const Path& path, const Layout& layout, const StrokeStyle& style) {
    return lay_out(flatten(path, 0.02, style.width * 0.5), layout, style.width * 0.5, 0.02);
}

// まっすぐな線の、y = 0 の上で塗られている所 (始まり, 終わり)
std::vector<std::pair<double, double>> spans(const Path& path, const Layout& layout, const StrokeStyle& style) {
    std::vector<std::pair<double, double>> out;
    const StrokeMesh mesh = build_mesh(cut(path, layout, style), style, 0.02);
    if (mesh.pieces.empty()) return out;
    Grid g;
    g.step = 0.05f;
    g.left = -50;
    g.top = -0.025f;
    g.width = 8000;
    g.height = 1;
    cover_into(g, mesh, style);
    for (int i = 0; i < g.width; ++i) {
        if (!g.at(i, 0)) continue;
        if (i == 0 || !g.at(i - 1, 0)) out.push_back({g.x(i), 0});
        out.back().second = g.x(i);
    }
    return out;
}

void near_to(const std::vector<std::pair<double, double>>& got, const std::vector<std::pair<double, double>>& want) {
    REQUIRE(got.size() == want.size());
    for (std::size_t i = 0; i < got.size(); ++i) {
        CHECK(got[i].first == doctest::Approx(want[i].first).epsilon(0.0002).scale(400));
        CHECK(got[i].second == doctest::Approx(want[i].second).epsilon(0.0002).scale(400));
    }
}

}  // namespace

TEST_CASE("破線: 長さと間隔は、端の形に関係なく見た目の長さ") {
    for (const Cap cap : {Cap::Round, Cap::Square, Cap::Butt}) {
        const StrokeStyle style = style_of(20, cap);
        Layout l = dashed(DashMode::Dash, style);
        l.dash.length = 60;
        l.dash.gap = 40;
        const double a = cap == Cap::Butt ? 0 : -10;  // 丸と四角は、破線でない線と同じ所から始まる
        std::vector<std::pair<double, double>> want{{a, a + 60}, {a + 100, a + 160}, {a + 200, a + 260}};
        if (cap != Cap::Butt) want.push_back({290, 310});
        CAPTURE(static_cast<int>(cap));
        near_to(spans(kLine, l, style), want);
        // 終点の方へずらす。100% (1 区切り) で元に戻る
        l.dash.offset = 0.25;
        const auto moved = spans(kLine, l, style);
        REQUIRE(moved.size() >= 3);
        CHECK(moved[0].first == doctest::Approx(a + 25).epsilon(0.001).scale(100));
        l.dash.offset = -3;
        near_to(spans(kLine, l, style), want);
    }
}

TEST_CASE("破線: 個数で割ると、両端がちょうど粒で終わる") {
    for (const Cap cap : {Cap::Round, Cap::Butt}) {
        const StrokeStyle style = style_of(20, cap);
        const double r = cap == Cap::Butt ? 0 : 10, total = 300 + 2 * r;
        for (const int count : {1, 2, 5}) {
            Layout l = dashed(DashMode::Dash, style);
            l.dash.unit = DashUnit::Count;
            l.dash.count = count;
            l.dash.share = 0.6;
            const double period = total / (count - 0.4);
            std::vector<std::pair<double, double>> want;
            for (int i = 0; i < count; ++i) want.push_back({-r + i * period, -r + i * period + period * 0.6});
            CAPTURE(count);
            near_to(spans(kLine, l, style), want);
        }
    }
    // 点線: 初めと終わりの点は、線の端の点に乗る
    const StrokeStyle style = style_of(20, Cap::Round);
    Layout l = dashed(DashMode::Dot, style);
    l.dash.unit = DashUnit::Count;
    l.dash.count = 4;
    near_to(spans(kLine, l, style), {{-10, 10}, {90, 110}, {190, 210}, {290, 310}});
    l.dash.count = 1;
    near_to(spans(kLine, l, style), {{-10, 10}});
    l.dash.unit = DashUnit::Px;
    l.dash.gap = 130;  // すき間
    near_to(spans(kLine, l, style), {{-10, 10}, {140, 160}, {290, 310}});
}

TEST_CASE("破線: 短い粒は、太さの大きさの円になる") {
    const StrokeStyle style = style_of(20, Cap::Round);
    Layout l = dashed(DashMode::Dash, style);
    l.dash.length = 4;
    l.dash.gap = 146;
    near_to(spans(kLine, l, style), {{-10, 10}, {140, 160}, {290, 310}});
    CHECK(cut(kLine, l, style).at(1).points.size() == 1);
}

TEST_CASE("破線: トリムしても粒の場所は動かず、切れ目の粒は少しずつ現れる") {
    const StrokeStyle style = style_of(20, Cap::Round);
    Layout l = dashed(DashMode::Dash, style);
    l.dash.length = 60;
    l.dash.gap = 40;
    const auto full = spans(kLine, l, style);
    double before = 0;
    for (int i = 0; i <= 600; ++i) {
        l.trim.end = i / 600.0;
        const auto now = spans(kLine, l, style);
        double sum = 0;
        REQUIRE(now.size() <= full.size());
        for (std::size_t k = 0; k < now.size(); ++k) {
            sum += now[k].second - now[k].first;
            if (k + 1 < now.size()) CHECK(now[k].first == doctest::Approx(full[k].first).epsilon(0.001).scale(100));
        }
        if (i > 1) CHECK(sum - before < 1.2);  // 1 回に 0.5px。粒が急に現れない (初めの粒だけは、線と同じく丸で始まる)
        CHECK(sum >= before - 0.11);
        before = sum;
    }
    l.trim = {0.5, 1.0, 0, true};
    const auto half = spans(kLine, l, style);
    CHECK(half.back().second == doctest::Approx(full.back().second));
    CHECK(half.front().first >= 130);
    CHECK(half.front().second < 150);
}

TEST_CASE("点線: 曲線と角の上でも、円がそのままの形で並ぶ") {
    StrokeStyle style = style_of(16, Cap::Round);
    for (const Path& path : {kSquare, Path{make_shape({ShapeKind::Star, 300, 300})}, Path{make_shape({ShapeKind::Circle, 200, 200})}}) {
        Layout l = dashed(DashMode::Dot, style);
        l.dash.unit = DashUnit::Count;
        l.dash.count = 12;
        l.dash.offset = 0.0;
        const auto dots = cut(path, l, style);
        REQUIRE(dots.size() == 12);
        // 正解: 元の線の上に、等しい間隔で置いた円
        const std::vector<FlatContour> flat = flatten(path, 0.02, 8);
        const std::vector<FlatPoint>& pts = flat[0].points;
        std::vector<Vec3> centers;
        for (int k = 0; k < 12; ++k) {
            const double s = pts.back().s * k / 12;
            std::size_t i = 0;
            while (i + 2 < pts.size() && pts[i + 1].s <= s) ++i;
            centers.push_back(between(pts[i], pts[i + 1], s).p);
        }
        const Mismatch m = compare(cover(build_mesh(dots, style, 0.02), style, 0.25f), [&](double x, double y) {
            double best = 1e9;
            for (const Vec3& c : centers) best = std::min(best, std::hypot(x - c.x, y - c.y) - 8);
            return best;
        }, 0.06);
        CHECK(m.missing == 0);
        CHECK(m.extra == 0);
    }
}

TEST_CASE("破線: 閉じた線では、つなぎ目に半端が出ない") {
    const StrokeStyle style = style_of(10, Cap::Round);
    Layout l = dashed(DashMode::Dash, style);
    l.dash.length = 25;
    l.dash.gap = 12;  // 400 / 37 = 10.8 → 11 個
    for (const double offset : {0.0, 0.3, 0.5, 0.99}) {
        l.dash.offset = offset;
        const auto dashes = cut(kSquare, l, style);
        REQUIRE(dashes.size() == 11);
        for (const FlatContour& c : dashes) {
            CHECK_FALSE(c.closed);
            CHECK(c.points.back().s == doctest::Approx(400.0 / 11 * 25 / 37 - 10));
        }
    }
    // 角の上の粒は、角で曲がる
    l.dash.offset = 0;
    l.dash.unit = DashUnit::Count;
    l.dash.count = 4;
    l.dash.share = 0.5;
    const auto corners = cut(kSquare, l, style);
    REQUIRE(corners.size() == 4);
    for (const FlatContour& c : corners) {
        REQUIRE(c.points.size() == 3);
        CHECK(c.points[1].s == doctest::Approx(20));
        CHECK(std::abs(c.points[1].in.x * c.points[1].out.x + c.points[1].in.y * c.points[1].out.y) < 1e-6);
    }
}

TEST_CASE("破線: 太さと色を、粒ごとに変える") {
    const StrokeStyle style = style_of(20, Cap::Round);
    Layout l = dashed(DashMode::Dash, style);
    l.dash.length = 60;
    l.dash.gap = 40;
    l.width.mode = WidthMode::Ends;
    l.width.start = 1;
    l.width.end = 0;
    l.width_along = l.color_along = Along::Dash;
    const auto dashes = cut(kLine, l, style);
    REQUIRE(dashes.size() == 4);
    for (std::size_t i = 0; i < 3; ++i) {
        const FlatContour& c = dashes[i];
        CHECK(c.points.front().width == doctest::Approx(1));
        CHECK(c.points.back().width == doctest::Approx(0));
        // 色は、見た目の端から端まで。丸い端の中でも変わる
        CHECK(c.points.front().at_in == doctest::Approx(10.0 / 60));
        CHECK(c.points.back().at_in == doctest::Approx(1));
        CHECK(c.points.front().at_beyond == doctest::Approx(1.0 / 60));
    }
    // 粒が無いときは、線全体で 1 粒
    l.dash.mode = DashMode::None;
    const auto plain = cut(kLine, l, style);
    REQUIRE(plain.size() == 1);
    CHECK(plain[0].points.back().at_in == doctest::Approx(1));
    CHECK(plain[0].points.back().at_beyond == 0);
}

TEST_CASE("破線: 粒の端の丸の中でも、色の位置がまっすぐ変わる") {
    const StrokeStyle style = style_of(20, Cap::Round);
    Layout l = dashed(DashMode::Dot, style);
    l.dash.gap = 80;
    l.color_along = Along::Dash;
    const StrokeMesh mesh = build_mesh(cut(kLine, l, style), style, 0.05);
    int compared = 0;
    for (std::size_t i = 0; i < mesh.pieces.size(); ++i) {
        const expand::Piece& p = mesh.pieces[i];
        const expand::Node& n = mesh.nodes[p.node];
        for (unsigned k = 0; k < expand::kVerticesPerPiece; ++k) {
            const expand::Corner c = mesh_corner(mesh, style, i, k);
            CHECK(expand::color_place(p, n, n, c) == doctest::Approx((c.p.x - n.x + 10) / 20).epsilon(0.001));
            ++compared;
        }
    }
    CHECK(compared > 100);
}

TEST_CASE("破線: 細かすぎる・すき間が無い・数がおかしい") {
    const StrokeStyle style = style_of(20, Cap::Butt);
    Layout l = dashed(DashMode::Dash, style);
    l.dash.length = 0.1;
    l.dash.gap = 0.3;
    const auto fine = cut(kLine, l, style);  // 0.4px ごとの粒は見えないので、25% の濃さの線
    REQUIRE(fine.size() == 1);
    CHECK(fine[0].points[0].fade == doctest::Approx(0.25));
    l.dash.gap = 0;
    l.dash.length = 30;
    REQUIRE(cut(kLine, l, style).size() == 1);
    CHECK(cut(kLine, l, style)[0].points[0].fade == 1);
    l.dash.gap = 1;
    l.dash.length = 0;
    CHECK(cut(kLine, l, style).empty());  // 長さ 0 で切り落とし
    // 0.1px の点は、薄くなる
    const StrokeStyle hair = style_of(0.1f, Cap::Round);
    l = dashed(DashMode::Dot, hair);
    l.dash.gap = 5;
    const StrokeMesh dots = build_mesh(cut(kLine, l, hair), hair, 0.05);
    REQUIRE(!dots.nodes.empty());
    CHECK(dots.nodes[0].strength * dots.nodes[0].fade == doctest::Approx(0.01));
    // 多すぎる粒
    l.dash.gap = 0.9;
    l.dash.limit = 100;
    CHECK(cut(kLine, l, hair).size() == 1);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (const DashMode mode : {DashMode::Dash, DashMode::Dot}) {
        for (const DashUnit unit : {DashUnit::Px, DashUnit::Count}) {
            for (const double v : {nan, -5.0, 0.0, 1e30}) {
                Layout odd = dashed(mode, style_of(20, Cap::Round));
                odd.dash.unit = unit;
                odd.dash.length = odd.dash.gap = odd.dash.share = odd.dash.offset = v;
                odd.dash.count = -3;
                for (const Path& path : {kLine, kSquare}) {
                    for (const FlatContour& c : cut(path, odd, style_of(20, Cap::Round))) {
                        for (const FlatPoint& p : c.points) CHECK((std::isfinite(p.p.x) && std::isfinite(p.width) && std::isfinite(p.at_in) && std::isfinite(p.fade)));
                    }
                }
            }
        }
    }
}

TEST_CASE("破線: 閉じた線のトリム・見えている範囲") {
    const StrokeStyle style = style_of(10, Cap::Round);
    for (const Along along : {Along::Whole, Along::Visible, Along::Dash}) {
        for (const bool taper : {false, true}) {
            Layout l = dashed(DashMode::Dash, style);
            l.dash.length = 30;
            l.dash.gap = 10;
            l.width_along = l.color_along = along;
            if (taper) {
                l.width.mode = WidthMode::Ends;
                l.width.end = 0;
            }
            for (const double end : {0.4, 1.0}) {
                l.trim = {0, end, 0.83, true};
                double area = 0;
                for (const FlatContour& c : cut(kSquare, l, style)) {
                    for (std::size_t i = 0; i < c.points.size(); ++i) {
                        const FlatPoint& p = c.points[i];
                        CHECK((p.at_in >= 0 && p.at_in <= 1 && p.width >= 0 && p.width <= 1.0001));
                        if (i > 0) CHECK(p.s > c.points[i - 1].s);
                    }
                    area += c.points.back().s;
                }
                CHECK(area > 400 * end * 0.35);
                CHECK(area < 400 * end * 0.8);
            }
        }
    }
}
