#include <doctest.h>

#include <chrono>
#include <cmath>
#include <numbers>
#include <random>

#include "stroke/bezier.hpp"
#include "stroke/outline.hpp"
#include "stroke/paint.hpp"
#include "stroke/shapes.hpp"
#include "stroke/space.hpp"

using namespace stroke;

namespace {

Ring circle(double x, double y, double r, int n, bool back = false) {
    Ring out;
    for (int i = 0; i < n; ++i) {
        const double a = 2.0 * std::numbers::pi * i / n * (back ? -1.0 : 1.0);
        out.push_back({x + std::cos(a) * r, y + std::sin(a) * r});
    }
    return out;
}

double area(const Sheet& s) {
    double sum = 0.0;
    for (const auto& t : s.triangles) {
        const Spot2 &a = s.points[t[0]], &b = s.points[t[1]], &c = s.points[t[2]];
        sum += std::abs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)) * 0.5;
    }
    return sum;
}
double ring_area(const Sheet& s) {
    double sum = 0.0;
    for (std::size_t r = 0; r + 1 < s.rings.size(); ++r) {
        for (std::uint32_t i = s.rings[r]; i < s.rings[r + 1]; ++i) {
            const Spot2 &a = s.points[i], &b = s.points[i + 1 < s.rings[r + 1] ? i + 1 : s.rings[r]];
            sum += (a.x * b.y - b.x * a.y) * 0.5;
        }
    }
    return sum;
}

std::vector<FlatContour> lines_of(const Path& path) { return flatten(path, 0.05, 10.0); }
FlatContour box(double left, double top, double size, int letter, bool clockwise = true) {
    Contour c;
    for (const Spot2& at : {Spot2{0, 0}, Spot2{1, 0}, Spot2{1, 1}, Spot2{0, 1}}) {
        const double x = at.x, y = at.y;
        PathPoint p;
        p.x = static_cast<float>(left + x * size);
        p.y = static_cast<float>(top + y * size);
        c.points.push_back(p);
    }
    c.closed = true;
    c.letter = letter;
    if (!clockwise) reverse(c);
    return lines_of({c})[0];
}

Layout trimmed(double start, double end, double offset = 0.0) {
    Layout l;
    l.trim = {start, end, offset, true};
    return l;
}

}  // namespace

TEST_CASE("塗りの面: 穴・重なり・交わり") {
    const Sheet ring = make_sheet({circle(0, 0, 100, 200), circle(0, 0, 50, 200, true)}, false);
    CHECK(area(ring) == doctest::Approx(std::numbers::pi * 7500.0).epsilon(0.001));
    CHECK(ring_area(ring) == doctest::Approx(area(ring)).epsilon(1e-6));  // 輪の向き
    CHECK(area(make_sheet({circle(0, 0, 100, 200), circle(0, 0, 50, 200)}, false)) == doctest::Approx(std::numbers::pi * 10000.0).epsilon(0.001));
    CHECK(area(make_sheet({circle(0, 0, 100, 200), circle(0, 0, 50, 200)}, true)) == doctest::Approx(std::numbers::pi * 7500.0).epsilon(0.001));
    CHECK(area(make_sheet({{{0, 0}, {100, 100}, {100, 0}, {0, 100}}}, false)) == doctest::Approx(5000.0));  // 砂時計
    CHECK(make_sheet({}, false).empty());
    CHECK(make_sheet({{{0, 0}, {10, 10}}}, false).empty());
    CHECK(make_sheet({{{0, 0}, {10, 10}, {20, 20}}}, false).empty());
    const double bad = std::nan("");
    make_sheet({{{bad, 0}, {1e300, 10}, {20, -1e300}}}, false);  // 落ちない
}

TEST_CASE("塗りの面: でたらめな輪でも、三角形の広さが輪の広さと合う") {
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> at(-200, 200);
    for (int round = 0; round < 400; ++round) {
        std::vector<Ring> rings;
        for (int r = 0; r <= round % 4; ++r) {
            Ring ring;
            const int n = 3 + round % 40;
            for (int i = 0; i < n; ++i) ring.push_back(round % 2 ? Spot2{at(rng), at(rng)} : Spot2{std::round(at(rng) / 20) * 20, std::round(at(rng) / 20) * 20});
            rings.push_back(ring);
        }
        const Sheet s = make_sheet(rings, round % 3 == 0);
        const double want = ring_area(s);
        CAPTURE(round);
        CHECK(std::abs(area(s) - want) <= want * 0.001 + 0.05);
    }
}

TEST_CASE("塗り: トリムとの同期") {
    const std::vector<FlatContour> one{box(0, 0, 100, 0)};
    for (const FillSync sync : {FillSync::WithLine, FillSync::Fade, FillSync::Always}) {
        const auto all = fill_shapes(one, trimmed(0, 1), sync);
        REQUIRE(all.size() == 1);
        CHECK(area(all[0].sheet) == doctest::Approx(10000.0));
        CHECK(all[0].fade == 1.0);
        CHECK(all[0].places.empty());
    }
    // 2 辺が見えたところでは、両端を結んだ三角
    CHECK(area(fill_shapes(one, trimmed(0, 0.5), FillSync::WithLine)[0].sheet) == doctest::Approx(5000.0));
    CHECK(area(fill_shapes(one, trimmed(0, 0.75), FillSync::WithLine)[0].sheet) == doctest::Approx(10000.0));
    CHECK(area(fill_shapes(one, trimmed(0, 0.5, 0.875), FillSync::WithLine)[0].sheet) == doctest::Approx(5000.0));  // 閉じ目をまたぐ
    CHECK(fill_shapes(one, trimmed(0.3, 0.3), FillSync::WithLine).empty());
    CHECK(fill_shapes(one, trimmed(0.3, 0.3), FillSync::Fade).empty());
    CHECK(fill_shapes(one, trimmed(0.3, 0.3), FillSync::Always).size() == 1);
    const auto half = fill_shapes(one, trimmed(0, 0.5), FillSync::Fade);
    CHECK(half[0].fade == doctest::Approx(0.5));
    CHECK(area(half[0].sheet) == doctest::Approx(10000.0));
    // 少し動かしても、広さが跳ばない
    double before = 0.0;
    for (int i = 1; i <= 200; ++i) {
        const auto now = fill_shapes(one, trimmed(0, i / 200.0), FillSync::WithLine);
        const double a = now.empty() ? 0.0 : area(now[0].sheet);
        CHECK(a >= before - 0.1);
        CHECK(a - before < 210.0);
        before = a;
    }
}

TEST_CASE("塗り: 穴・別のまとまり・開いた線") {
    std::vector<FlatContour> lines{box(0, 0, 100, 0), box(25, 25, 50, 0, false), box(200, 0, 100, 1)};
    auto all = fill_shapes(lines, trimmed(0, 1), FillSync::WithLine);
    REQUIRE(all.size() == 2);
    CHECK(area(all[0].sheet) == doctest::Approx(7500.0));
    CHECK(area(all[1].sheet) == doctest::Approx(10000.0));
    // 途中でも、穴は抜けたまま
    CHECK(area(fill_shapes(lines, trimmed(0, 0.75), FillSync::WithLine)[0].sheet) == doctest::Approx(7500.0));
    lines = lines_of({make_shape({ShapeKind::Arc, 200, 200})});
    CHECK(fill_shapes(lines, trimmed(0, 1), FillSync::Always).empty());
    // 同じ向きの輪は、evenodd のときだけ抜ける
    lines = {box(0, 0, 100, 0), box(25, 25, 50, 0)};
    CHECK(area(fill_shapes(lines, trimmed(0, 1), FillSync::Always)[0].sheet) == doctest::Approx(10000.0));
    for (FlatContour& l : lines) l.even_odd = true;
    CHECK(area(fill_shapes(lines, trimmed(0, 1), FillSync::Always)[0].sheet) == doctest::Approx(7500.0));
}

TEST_CASE("塗り: 濃さだけを変えても、作り直したものと同じ") {
    const std::vector<FlatContour> lines{box(0, 0, 100, 0), box(200, 0, 50, 1)};
    std::vector<FillShape> fills = fill_shapes(lines, trimmed(0, 1), FillSync::Always);
    for (const double end : {0.0, 0.3, 0.8, 1.0}) {
        fade_fills(fills, lines, trimmed(0, end));
        const auto fresh = fill_shapes(lines, trimmed(0, end), FillSync::Fade);
        for (const FillShape& f : fills) {
            CAPTURE(end);
            CHECK(f.fade == doctest::Approx(end));
            for (const FillShape& g : fresh) {
                if (g.letter == f.letter) CHECK(g.fade == doctest::Approx(f.fade));
            }
        }
    }
}

TEST_CASE("塗り: 奥行きのある線") {
    std::vector<FlatContour> lines{box(0, 0, 100, 0)};
    for (FlatPoint& p : lines[0].points) p.p = {p.p.x, 0.0, p.p.y};  // まっすぐ奥へ向かう面
    auto all = fill_shapes(lines, trimmed(0, 1), FillSync::Always);
    REQUIRE(all.size() == 1);
    CHECK(area(all[0].sheet) == doctest::Approx(10000.0));
    CHECK(all[0].flat);
    for (std::size_t i = 0; i < all[0].sheet.points.size(); ++i) CHECK(std::abs(all[0].place(i).y) < 1e-6);
    lines = {box(0, 0, 100, 0)};
    lines[0].points[2].p.z = 50.0;
    all = fill_shapes(lines, trimmed(0, 0.6), FillSync::WithLine);
    REQUIRE(all.size() == 1);
    CHECK_FALSE(all[0].flat);
    lines = {box(0, 0, 100, 0)};
    for (FlatPoint& p : lines[0].points) p.p.z = 30.0;
    all = fill_shapes(lines, trimmed(0, 1), FillSync::Always);
    CHECK(all[0].place(0).z == 30.0);
}

TEST_CASE("端の飾り: 形と大きさ") {
    for (int k = 1; k < static_cast<int>(MarkKind::Svg); ++k) {
        CAPTURE(k);
        MarkLook look;
        look.end = static_cast<MarkKind>(k);
        const Marks m = make_marks(look, 10.0, 0.05);
        CHECK_FALSE(m.start.fit.on);
        REQUIRE(m.end.fit.on);
        CHECK(area(m.end.sheet) > 100.0);
        CHECK(m.end.fit.cut < m.end.fit.extent);
        CHECK((m.end.fit.under > 0.0) == (k <= 2));
        CHECK(m.end.core > 5.0);
        double tip = -1e9, back = 1e9;
        for (const Spot2& p : m.end.sheet.points) {
            tip = std::max(tip, p.x);
            back = std::min(back, p.x);
        }
        if (k <= 2) CHECK(back == doctest::Approx(0.0));  // 矢印は、線の端から先へ伸びる
        else CHECK(tip == doctest::Approx(-back).epsilon(0.01));
    }
    CHECK(area(make_marks({MarkKind::Arrow, MarkKind::None}, 10.0, 0.05).start.sheet) == doctest::Approx(1800.0));
    // 「→」は、軸と「く」の字を合わせた 1 つの形。重なる所が抜けない (輪は 1 つ)
    CHECK(make_marks({MarkKind::OpenArrow, MarkKind::None}, 10.0, 0.05).start.sheet.rings.size() == 2);
    CHECK_FALSE(make_marks({MarkKind::Arrow, MarkKind::None}, 0.0, 0.05).start.fit.on);
    const SvgLines svg = read_svg(R"(<svg xmlns="http://www.w3.org/2000/svg"><path d="M0 0H10V10H0Z" fill="none" stroke="#000" stroke-width="2"/></svg>)");
    MarkLook look{MarkKind::Svg, MarkKind::None};
    look.svg = &svg;
    CHECK(area(make_marks(look, 10.0, 0.05).start.sheet) == doctest::Approx(72 * 72 - 48 * 48).epsilon(0.02));  // 線だけの SVG は、線の太さの分
}

TEST_CASE("端の飾り: 線の端に付く") {
    Contour c;
    for (const float x : {0.0f, 400.0f}) {
        PathPoint p;
        p.x = x;
        c.points.push_back(p);
    }
    const std::vector<FlatContour> lines = lines_of({c});
    Layout l = trimmed(0.25, 0.75);
    l.start_mark = {true, 30, 10};
    l.end_mark = {true, 60, 45};
    auto out = lay_out(lines, l, 10, 0.05);
    REQUIRE(out.size() == 3);
    CHECK(out[0].mark == MarkEnd::Start);
    CHECK(out[2].mark == MarkEnd::End);
    CHECK(out[0].points.back().p.x == doctest::Approx(100.0));
    CHECK(out[0].points.back().in.x == doctest::Approx(-1.0));
    CHECK(out[2].points.back().p.x == doctest::Approx(300.0));
    CHECK(out[2].points.back().in.x == doctest::Approx(1.0));
    CHECK(out[1].points.front().p.x == doctest::Approx(110.0));
    CHECK(out[1].points.back().p.x == doctest::Approx(255.0));
    CHECK(out[1].plain_start);
    CHECK(out[1].plain_end);
    CHECK(out[1].points.back().at_in == doctest::Approx(255.0 / 400.0));  // 色の位置は、短くする前と同じ
    // 線が短いときは、飾りも小さくなる
    l.trim = {0, 45.0 / 400.0, 0, true};
    out = lay_out(lines, l, 10, 0.05);
    REQUIRE(out.size() == 3);
    CHECK(out[0].points.back().width == doctest::Approx(0.5));
    l.trim = {0.2, 0.2, 0, true};
    CHECK(lay_out(lines, l, 10, 0.05).empty());
    // ループで 2 つに分かれた継ぎ目には付かない
    l.trim = {0, 0.5, 0.75, true};
    out = lay_out(lines, l, 10, 0.05);
    REQUIRE(out.size() == 4);
    CHECK(out[0].points.back().p.x == doctest::Approx(300.0));
    CHECK(out[3].points.back().p.x == doctest::Approx(100.0));
    CHECK_FALSE(out[1].plain_end);
    // 破線
    l.trim = {0, 1, 0, true};
    l.dash.mode = DashMode::Dash;
    l.dash.length = 30;
    l.dash.gap = 20;
    out = lay_out(lines, l, 10, 0.05);
    CHECK(out.front().mark == MarkEnd::Start);
    CHECK(out.back().mark == MarkEnd::End);
    for (const FlatContour& line : out) {
        if (line.mark != MarkEnd::None) continue;
        CHECK(line.points.front().p.x >= 10.0 - 1e-6);
        CHECK(line.points.back().p.x <= 355.0 + 1e-6);
    }
}

TEST_CASE("端の飾り: 矢印の下へ、線を少し伸ばす") {
    Contour c;
    for (const float x : {0.0f, 400.0f}) {
        PathPoint p;
        p.x = x;
        c.points.push_back(p);
    }
    const std::vector<FlatContour> lines = lines_of({c});
    Layout l = trimmed(0.25, 0.75);
    const Marks m = make_marks({MarkKind::Arrow, MarkKind::OpenArrow}, 10.0, 0.05);
    l.start_mark = m.start.fit;
    l.end_mark = m.end.fit;
    l.brush.on = true;
    l.brush.length = 40;
    auto out = lay_out(lines, l, 10, 0.05);
    REQUIRE(out.size() == 3);
    CHECK(out[0].points.back().p.x == doctest::Approx(100.0));
    CHECK(out[2].points.back().p.x == doctest::Approx(300.0));
    // 線の長さの数え方・画像の場所は変わらず、両端に 10px ずつ足される
    const std::vector<FlatPoint>& pts = out[1].points;
    CHECK(pts.front().p.x == doctest::Approx(90.0));
    CHECK(pts.back().p.x == doctest::Approx(310.0));
    CHECK(pts.front().s == doctest::Approx(0.0));
    CHECK(pts.back().s == doctest::Approx(220.0));
    for (const FlatPoint& p : pts) CHECK(p.reel_in == doctest::Approx(p.p.x / 40.0));
    CHECK(pts.back().at_in == doctest::Approx(0.75));
    CHECK(out[1].plain_start);
    CHECK(out[1].plain_end);
    // 破線: 端に粒があるときだけ伸ばす
    l.brush.on = false;
    l.trim = {0, 1, 0, true};
    l.dash.mode = DashMode::Dash;
    l.dash.start_cap = l.dash.end_cap = false;
    l.dash.length = 30;
    l.dash.gap = 20;
    out = lay_out(lines, l, 10, 0.05);
    CHECK(out[1].points.front().p.x == doctest::Approx(-10.0));
    CHECK(out[out.size() - 2].points.back().p.x == doctest::Approx(380.0));
}

TEST_CASE("塗りの重さ") {
    std::vector<FlatContour> lines;
    for (int i = 0; i < 20; ++i) {
        Path p{make_shape({ShapeKind::Star, 300, 300, 12, 40})};
        p[0].letter = i;
        for (FlatContour& l : lines_of(p)) {
            l.letter = i;
            lines.push_back(l);
        }
    }
    std::size_t points = 0;
    for (const auto& l : lines) points += l.points.size();
    const auto t = std::chrono::steady_clock::now();
    fill_shapes(lines, trimmed(0, 0.7), FillSync::WithLine);
    MESSAGE("20 個・点 " << points << " の塗り " << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count() << " ms");
}
