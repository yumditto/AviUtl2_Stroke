#include <doctest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <set>
#include <stdexcept>
#include <thread>

#include "stroke/layout.hpp"
#include "stroke/repeater.hpp"
#include "stroke/shapes.hpp"
#include "stroke/share_work.hpp"

using namespace stroke;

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

double length(const FlatContour& c) {
    double sum = 0;
    for (std::size_t i = 0; i + 1 < c.points.size(); ++i) {
        const double n = std::hypot(c.points[i + 1].p.x - c.points[i].p.x, c.points[i + 1].p.y - c.points[i].p.y);
        CHECK(c.points[i + 1].s - c.points[i].s == doctest::Approx(n).epsilon(1e-6));
        sum += n;
    }
    return sum;
}

double distance(const std::vector<FlatContour>& lines, double x, double y) {
    double best = 1e30;
    for (const FlatContour& c : lines) {
        for (std::size_t i = 0; i + 1 < c.points.size(); ++i) {
            const Vec3 &a = c.points[i].p, &b = c.points[i + 1].p;
            const double dx = b.x - a.x, dy = b.y - a.y, t = std::clamp(((x - a.x) * dx + (y - a.y) * dy) / std::max(dx * dx + dy * dy, 1e-30), 0.0, 1.0);
            best = std::min(best, std::hypot(x - a.x - dx * t, y - a.y - dy * t));
        }
    }
    return best;
}

}  // namespace

TEST_CASE("リピーター: 1 本ごとに同じだけ変わり、元の線が一番上に来る") {
    Repeater r;
    CHECK(place_copies(r).size() == 1);
    r.count = 4;
    r.x = 10;
    r.rotation = 90;
    r.scale = 0.5;
    r.opacity = 0.8;
    r.width = 2;
    r.hue = 100;
    r.trim = 0.1;
    r.time = 0.5;
    const auto c = place_copies(r);
    REQUIRE(c.size() == 4);
    for (std::size_t i = 0; i < 4; ++i) {
        const double k = 3.0 - static_cast<double>(i);
        CHECK(c[i].x == doctest::Approx(10 * k));
        CHECK(c[i].angle == doctest::Approx(1.5707963267949 * k));
        CHECK(c[i].scale == doctest::Approx(std::pow(0.5, k)));
        CHECK(c[i].opacity == doctest::Approx(std::pow(0.8, k)));
        CHECK(c[i].width == doctest::Approx(std::pow(2.0, k)));
        CHECK(c[i].hue == doctest::Approx(std::remainder(100 * k, 360)));
        CHECK(c[i].trim == doctest::Approx(0.1 * k));
        CHECK(c[i].time == doctest::Approx(0.5 * k));
    }
}

TEST_CASE("リピーター: 倍率は、ずらす幅を 1 本ごとに変える") {
    Repeater r;
    r.count = 4;
    r.x = 10;
    r.growth = 2;
    const auto c = place_copies(r);  // 幅が 10・20・40
    CHECK(c[2].x == doctest::Approx(10));
    CHECK(c[1].x == doctest::Approx(30));
    CHECK(c[0].x == doctest::Approx(70));
    r.growth = 0;
    CHECK(place_copies(r)[0].x == doctest::Approx(10));
}

TEST_CASE("リピーター: 対称は、元の線を真ん中にして両側へ並べる") {
    Repeater r;
    r.mirror = true;
    r.x = 10;
    r.scale = 0.5;
    for (const int count : {4, 5}) {
        r.count = count;
        const auto c = place_copies(r);
        std::multiset<double> x;
        for (const CopyPlace& p : c) {
            x.insert(std::round(p.x * 100) / 100);
            CHECK(p.scale == doctest::Approx(std::pow(0.5, std::abs(p.x) / 10)));  // 大きさは、両側で同じ
        }
        CHECK(x == (count == 5 ? std::multiset<double>{-20, -10, 0, 10, 20} : std::multiset<double>{-15, -5, 5, 15}));
        CHECK(std::abs(c.back().x) <= 5);
    }
}

TEST_CASE("リピーター: ランダムは、シードと番号だけで決まり、元の線を動かさない") {
    Repeater r;
    r.count = 200;
    r.x = 1;
    r.y = 1;
    r.random = 1;
    r.seed = 7;
    const auto a = place_copies(r), b = place_copies(r);
    CHECK(a.back().x == 0);
    CHECK(a.back().y == 0);
    double sum = 0, same = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        CHECK(a[i].x == b[i].x);
        CHECK((a[i].x >= 0 && a[i].x <= 199));
        sum += a[i].x;
        if (std::abs(a[i].x - a[i].y) < 1e-9) ++same;
    }
    CHECK(sum / 200 == doctest::Approx(99.5).epsilon(0.1));
    CHECK(same == 1);  // X と Y は別の乱数
    r.seed = 8;
    CHECK(place_copies(r)[0].x != a[0].x);
    // 少しだけのランダムは、少しだけ動く
    r.random = 0.01;
    for (std::size_t i = 0; i < 200; ++i) CHECK(std::abs(place_copies(r)[i].x - (199.0 - static_cast<double>(i))) <= 2.0);
}

TEST_CASE("リピーター: おかしな値でも、数が壊れない") {
    for (const double v : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(), -1e300, 1e300}) {
        Repeater r;
        r.count = 5000;
        r.x = r.y = r.rotation = r.scale = r.growth = r.parallel = r.width = r.opacity = r.hue = r.trim = r.time = r.random = v;
        const auto c = place_copies(r);
        CHECK((!c.empty() && c.size() <= kMaxRepeat));
        for (const CopyPlace& p : c) {
            for (const double x : {p.x, p.y, p.angle, p.scale, p.width, p.opacity, p.hue, p.parallel}) CHECK(std::isfinite(x));
        }
    }
}

TEST_CASE("リピーター: 100 倍を超えて大きくなるコピーは描かない") {
    Repeater r;
    r.count = 200;
    r.scale = 2;
    CHECK(place_copies(r).size() == 7);  // 1・2・4 … 64 倍
    CHECK(place_copies(r).back().scale == 1);
    r.scale = 1;
    r.width = 1.5;
    CHECK(place_copies(r).size() == 12);
    r.width = 0.5;  // 小さくなる方は、全部残る
    CHECK(place_copies(r).size() == 200);
}

TEST_CASE("平行: 円と四角は、同じ形のまま大きさが変わる") {
    const auto circle = flatten({make_shape({ShapeKind::Circle, 200, 200})}, 0.02, 10);
    const ParallelLines lines(circle, Join::Round, 4, 0.02);
    for (const double d : {-60.0, 25.0, 80.0}) {  // 外側が正
        const auto moved = lines.at(d);
        REQUIRE(moved.size() == 1);
        CHECK(moved[0].closed);
        CHECK(length(moved[0]) == doctest::Approx(2 * 3.14159265 * (100 + d)).epsilon(0.001));
    }
    CHECK(lines.at(-101).empty());  // 円の半径より内側には、線が無い
    const auto square = flatten({make_shape({ShapeKind::Rectangle, 200, 200})}, 0.02, 10);
    for (const Join join : {Join::Miter, Join::Round, Join::Bevel}) {
        const ParallelLines s(square, join, 4, 0.02);
        const auto inside = s.at(-30);
        REQUIRE(inside.size() == 1);
        CHECK(length(inside[0]) == doctest::Approx(4 * 140));
        const auto outside = s.at(30);
        REQUIRE(outside.size() == 1);
        const double corner = join == Join::Miter ? 60 : join == Join::Round ? 3.14159265 * 15 : 30 * std::sqrt(2.0);
        CHECK(length(outside[0]) == doctest::Approx(4 * (200 + corner)).epsilon(0.001));
        CHECK(s.at(-101).empty());
    }
}

TEST_CASE("平行: どの点も、元の線からちょうど同じだけ離れる") {
    // S 字・ハート・星・波。曲がりがきつい所の折り返しが残らない
    const Path s_curve = to_path(PathData{});
    struct Case {
        Path path;
        bool closed;
    };
    const Case cases[] = {{s_curve, false},
                          {{make_shape({ShapeKind::Heart, 300, 280})}, true},
                          {{make_shape({ShapeKind::Star, 300, 300})}, true},
                          {{make_shape({ShapeKind::Polygon, 300, 300})}, true},
                          {{{{pt(-120, 90, 0, 0, 60, -300), pt(120, 90, -60, -300)}, false}}, false}};
    for (const Case& c : cases) {
        const auto flat = flatten(c.path, 0.02, 60);
        const ParallelLines lines(flat, Join::Round, 4, 0.02);
        for (const double d : {-55.0, -30.0, -8.0, 8.0, 30.0, 55.0}) {
            CAPTURE(d);
            CAPTURE(&c - cases);
            const auto moved = lines.at(d);
            REQUIRE(!moved.empty());
            double near = 1e30, far = 0;
            for (const FlatContour& m : moved) {
                CHECK(m.closed == c.closed);
                length(m);
                for (std::size_t i = 0; i < m.points.size(); ++i) {
                    const FlatPoint& p = m.points[i];
                    const double n = distance(flat, p.p.x, p.p.y);
                    near = std::min(near, n);
                    far = std::max(far, n);
                    CHECK(std::hypot(p.in.x, p.in.y) == doctest::Approx(1).epsilon(1e-6));
                    CHECK(std::hypot(p.out.x, p.out.y) == doctest::Approx(1).epsilon(1e-6));
                }
            }
            CHECK(near > std::abs(d) - 0.15);
            CHECK(far < std::abs(d) + 0.05);
        }
    }
}

TEST_CASE("平行: ごくわずかにずらしても、線が消えない") {
    // S5 の実機で見つかった不具合。ずらす量が計算の誤差より小さいと、全部の線を捨てていた
    const std::vector<FlatContour> lines = flatten({make_shape({ShapeKind::Star, 200, 200}), make_shape({ShapeKind::Circle, 90, 60}), make_shape({ShapeKind::Wave, 300, 40})}, 0.1, 60);
    const auto length = [](const std::vector<FlatContour>& made) {
        double sum = 0;
        for (const FlatContour& c : made) sum += c.points.back().s;
        return sum;
    };
    for (const Join join : {Join::Miter, Join::Round, Join::Bevel}) {
        const ParallelLines parallel(lines, join, 4, 0.1);
        for (const double size : {1e-5, 1e-3, 0.01, 0.05, 0.1, 0.19, 0.2, 0.21, 0.3, 0.5, 1.0}) {
            for (const double d : {size, -size}) {
                for (const bool merge : {false, true}) {
                    CAPTURE(d);
                    CAPTURE(merge);
                    const std::vector<FlatContour> made = parallel.at(d, merge);
                    CHECK(made.size() == lines.size());
                    CHECK(std::abs(length(made) - length(lines)) < 30 * size + 1e-3);
                }
            }
        }
    }
}

TEST_CASE("平行: 交差する線は、交差したままずれる") {
    const auto eight = flatten({make_shape({ShapeKind::Infinity, 400, 200})}, 0.02, 20);
    const ParallelLines lines(eight, Join::Round, 4, 0.02);
    for (const double d : {-15.0, 15.0}) {
        const auto moved = lines.at(d);
        REQUIRE(moved.size() == 1);
        CHECK(moved[0].closed);
        CHECK(length(moved[0]) == doctest::Approx(length(eight[0])).epsilon(0.02));  // 右回りと左回りで打ち消し合う
    }
}

TEST_CASE("平行: くびれた形を細くすると、2 つに分かれる") {
    const Path glass{{{pt(-100, -100), pt(100, -100), pt(10, 0), pt(100, 100), pt(-100, 100), pt(-10, 0)}, true}};
    const auto flat = flatten(glass, 0.02, 10);
    const ParallelLines lines(flat, Join::Miter, 4, 0.02);
    CHECK(lines.at(-5).size() == 1);
    const auto two = lines.at(-20);
    REQUIRE(two.size() == 2);
    CHECK(two[0].closed);
    CHECK(two[1].closed);
    CHECK(length(two[0]) == doctest::Approx(length(two[1])).epsilon(0.001));
}

TEST_CASE("コピーの範囲") {
    const auto line = flatten({{{pt(-100, 0), pt(100, 0)}, false}}, 0.05, 10);
    const Hull hull(line);
    Bounds b;
    bool any = false;
    CopyPlace p;
    hull.add_to(b, any, 10, p);
    p.angle = 1.5707963267948966;
    p.scale = 2;
    p.x = 5;
    hull.add_to(b, any, 10, p);
    CHECK(b.left == doctest::Approx(-110));
    CHECK(b.right == doctest::Approx(110));
    CHECK(b.top == doctest::Approx(-220));
    CHECK(b.bottom == doctest::Approx(220));
}

TEST_CASE("コピーの範囲は、回しても線の全部を囲む") {
    // 上にだけとがった形・下にだけとがった形。片側だけを見ていると外れる
    for (const float tip : {-90.0f, 90.0f}) {
        const std::vector<FlatContour> lines = flatten({make_shape({ShapeKind::Star, 200, 200}), Contour{{pt(20, 0), pt(30, 1.5f * tip), pt(40, 0)}, true}}, 0.1, 5);
        const Hull hull(lines);
        for (int i = 0; i < 24; ++i) {
            CopyPlace c;
            c.angle = i * 0.27;
            c.scale = 0.5 + i * 0.1;
            c.x = i * 3;
            Bounds area;
            bool any = false;
            hull.add_to(area, any, 5, c);
            Bounds real{1e9f, 1e9f, -1e9f, -1e9f};
            for (const FlatContour& line : lines) {
                for (const FlatPoint& f : line.points) {
                    const double x = (f.p.x * std::cos(c.angle) - f.p.y * std::sin(c.angle)) * c.scale + c.x, y = (f.p.x * std::sin(c.angle) + f.p.y * std::cos(c.angle)) * c.scale;
                    real.left = std::min(real.left, static_cast<float>(x));
                    real.right = std::max(real.right, static_cast<float>(x));
                    real.top = std::min(real.top, static_cast<float>(y));
                    real.bottom = std::max(real.bottom, static_cast<float>(y));
                }
            }
            const float r = static_cast<float>(5 * c.scale);
            CHECK(area.left == doctest::Approx(real.left - r).epsilon(0.001));
            CHECK(area.top == doctest::Approx(real.top - r).epsilon(0.001));
            CHECK(area.right == doctest::Approx(real.right + r).epsilon(0.001));
            CHECK(area.bottom == doctest::Approx(real.bottom + r).epsilon(0.001));
        }
    }
}

TEST_CASE("コピーの部品を、番号を付けて 1 つにまとめる") {
    StrokeStyle style;
    style.width = 10;
    style.start = Cap::Butt;
    std::vector<StrokeMesh> each;
    for (const double x : {0.0, 40.0, 90.0}) each.push_back(build_mesh(flatten({{{pt(static_cast<float>(x), 0), pt(static_cast<float>(x) + 20, 5)}, false}}, 0.1, 5), style, 0.1));
    each.insert(each.begin() + 1, StrokeMesh{});  // 何も見えないコピー
    StrokeMesh all;
    all.nodes.resize(500);  // 前の中身は残らない
    all.bounds = {-999, -999, 999, 999};
    merge_meshes(all, each);
    std::size_t node = 0, piece = 0;
    for (std::size_t i = 0; i < each.size(); ++i) {
        for (std::size_t k = 0; k < each[i].pieces.size(); ++k) {
            const expand::Piece &from = each[i].pieces[k], &to = all.pieces[piece + k];
            CHECK(to.kind == from.kind);
            CHECK(to.node == from.node + node);
            CHECK(to.clip_start == (from.clip_start ? from.clip_start + node : 0));
            CHECK(all.nodes[to.node].x == each[i].nodes[from.node].x);
            CHECK(all.nodes[to.node].copy == static_cast<float>(i));
        }
        node += each[i].nodes.size();
        piece += each[i].pieces.size();
    }
    CHECK(all.nodes.size() == node);
    CHECK(all.pieces.size() == piece);
    CHECK(all.bounds.left == each[0].bounds.left);
    CHECK(all.bounds.right == each[3].bounds.right);
    // 手分けしても同じ
    StrokeMesh shared;
    merge_meshes(shared, each, 3);
    CHECK(std::memcmp(all.nodes.data(), shared.nodes.data(), node * sizeof(expand::Node)) == 0);
    CHECK(std::memcmp(all.pieces.data(), shared.pieces.data(), piece * sizeof(expand::Piece)) == 0);
}

TEST_CASE("手分け: 全部を 1 回ずつ行い、例外は外へ出る") {
    for (const std::size_t workers : {1u, 2u, 4u}) {
        std::vector<int> done(103);
        share_work(done.size(), workers, [&](std::size_t i) { ++done[i]; });
        CHECK(std::all_of(done.begin(), done.end(), [](int n) { return n == 1; }));
        CHECK_THROWS_AS(share_work(50, workers, [](std::size_t i) { if (i == 33) throw std::runtime_error("33"); }), std::runtime_error);
    }
    CHECK(worker_count(5) == 1);
    CHECK((worker_count(1000) >= 1 && worker_count(1000) <= 4));
}

TEST_CASE("重さの目安: 200 本の平行 (この計算機での時間)") {
    // 実機の確認 D3 と同じ場面 (docs/s4-check.md)
    const Path star{make_shape({ShapeKind::Star, 900, 900})};
    StrokeStyle style;
    style.width = 8;
    using Clock = std::chrono::steady_clock;
    const auto ms = [](Clock::time_point a) { return std::chrono::duration<double, std::milli>(Clock::now() - a).count(); };
    StrokeMesh all;
    for (const DashMode mode : {DashMode::None, DashMode::Dash}) {
        Layout layout;
        layout.dash.mode = mode;
        for (const std::size_t workers : {1u, 2u, 4u}) {
            double best = 1e9, best_merge = 1e9;
            for (int turn = 0; turn < 8; ++turn) {
                const auto t0 = Clock::now();
                const auto flat = flatten(star, 0.1, 204);
                const ParallelLines lines(flat, Join::Round, 4, 0.1);
                std::vector<StrokeMesh> each(200);
                share_work(each.size(), workers, [&](std::size_t i) { each[i] = build_mesh(lay_out(lines.at(199.0 - static_cast<double>(i)), layout, 4, 0.1), style, 0.1); });
                const double shapes = ms(t0);
                const auto t1 = Clock::now();
                merge_meshes(all, each, workers);
                best = std::min(best, shapes);
                best_merge = std::min(best_merge, ms(t1));
            }
            std::printf("200 本の平行 (破線 %d、部品 %zu 個、スレッド %zu / CPU %u): 形 %.2f ms、まとめ %.2f ms\n", static_cast<int>(mode), all.pieces.size(), workers,
                        std::thread::hardware_concurrency(), best, best_merge);
        }
        CHECK(all.nodes.back().copy == 199);
    }
}
