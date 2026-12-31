#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <string>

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

namespace {

double area(const FlatContour& c) {
    double sum = 0;
    for (std::size_t i = 0; i + 1 < c.points.size(); ++i) sum += (c.points[i].p.x * c.points[i + 1].p.y - c.points[i + 1].p.x * c.points[i].p.y) * 0.5;
    return sum;
}
double area(const std::vector<FlatContour>& lines) {
    double sum = 0;
    for (const FlatContour& c : lines) sum += area(c);
    return sum;
}
// 閉じた線として、つじつまが合っているか
void check_ring(const FlatContour& c) {
    REQUIRE(c.closed);
    REQUIRE(c.points.size() > 3);
    CHECK(norm(c.points.front().p - c.points.back().p) < 1e-9);
    CHECK(norm(c.points.front().in - c.points.back().in) < 1e-9);
    CHECK(norm(c.points.front().out - c.points.back().out) < 1e-9);
    CHECK(c.points.front().s == 0.0);
    for (std::size_t i = 0; i + 1 < c.points.size(); ++i) {
        const FlatPoint &a = c.points[i], &b = c.points[i + 1];
        const Vec3 d = b.p - a.p;
        CHECK(b.s - a.s == doctest::Approx(norm(d)).epsilon(1e-6));
        // 曲線の向きが、進む向きと合っている
        CHECK(a.out.x * d.x + a.out.y * d.y > 0.85 * norm(d));
        CHECK(b.in.x * d.x + b.in.y * d.y > 0.85 * norm(d));
    }
}
bool same_lines(const std::vector<FlatContour>& a, const std::vector<FlatContour>& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].points.size() != b[i].points.size() || a[i].letter != b[i].letter || a[i].line != b[i].line || a[i].closed != b[i].closed) return false;
        for (std::size_t k = 0; k < a[i].points.size(); ++k) {
            if (norm(a[i].points[k].p - b[i].points[k].p) != 0.0 || a[i].points[k].s != b[i].points[k].s) return false;
        }
    }
    return true;
}
// 点の数は違ってもよいが、線の数・書き始め・広さが同じ
bool alike(const std::vector<FlatContour>& a, const std::vector<FlatContour>& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].letter != b[i].letter || a[i].line != b[i].line || norm(a[i].points.front().p - b[i].points.front().p) > 2e-3) return false;
        if (std::abs(std::abs(area(a[i])) - std::abs(area(b[i]))) > 1e-4 * std::abs(area(b[i]))) return false;
    }
    return true;
}
Path with_letters(Path path, std::initializer_list<int> letters) {
    std::size_t i = 0;
    for (const int l : letters) path[i++].letter = l;
    return path;
}

}  // namespace

TEST_CASE("平行をまとめる: 隣の文字と重なったら、1 つの線になる") {
    for (const bool clockwise : {true, false}) {
        CAPTURE(clockwise);
        const std::vector<FlatContour> lines = flatten(with_letters({circle(0, 0, 50, clockwise), circle(120, 0, 50, clockwise)}, {3, 7}), 0.02, 80);
        const ParallelLines parallel(lines, Join::Round, 4, 0.02);
        // まだ重ならない間は、まとめないときと同じ
        CHECK(alike(parallel.at(5, true), parallel.at(5)));
        CHECK(alike(parallel.at(-30, true), parallel.at(-30)));
        CHECK(same_lines(parallel.at(0, true), parallel.at(0)));

        const std::vector<FlatContour> made = parallel.at(20, true);
        REQUIRE(made.size() == 1);
        check_ring(made[0]);
        CHECK(made[0].letter == 3);
        CHECK(made[0].line == 0);
        const double r = 70, lens = 2 * r * r * std::acos(60 / r) - 60 * std::sqrt(4 * r * r - 120.0 * 120);
        CHECK(std::abs(area(made[0])) == doctest::Approx(2 * 3.14159265 * r * r - lens).epsilon(1e-3));
        int corners = 0;
        for (const FlatPoint& p : made[0].points) {
            const double a = std::hypot(p.p.x, p.p.y), b = std::hypot(p.p.x - 120, p.p.y);
            CHECK(std::min(a, b) == doctest::Approx(r).epsilon(1e-3));
            if (p.in.x * p.out.x + p.in.y * p.out.y < 0.9) ++corners;
        }
        CHECK(corners == 2);
        // 書き始めは、手前の輪の始まり。離しても変わらない
        CHECK(norm(made[0].points.front().p - parallel.at(20)[0].points.front().p) < 2e-3);
    }
}

TEST_CASE("平行をまとめる: 穴は残り、つながった文字は 1 つのまとまりになる") {
    // 「oo」。外側は 100、穴は 50。間は 10 空いている。3 つめは離れた所
    const Path oo = with_letters({circle(0, 0, 100), circle(0, 0, 50, false), circle(210, 0, 100), circle(210, 0, 50, false), circle(900, 0, 100)}, {0, 0, 1, 1, 2});
    const std::vector<FlatContour> lines = flatten(oo, 0.02, 150);
    const ParallelLines parallel(lines, Join::Round, 4, 0.02);
    const std::vector<FlatContour> made = parallel.at(20, true);
    REQUIRE(made.size() == 4);
    CHECK(made[0].line == 0);
    CHECK(made[1].line == 1);
    CHECK(made[2].line == 3);
    CHECK(made[3].line == 4);
    CHECK(made[0].letter == 0);
    CHECK(made[1].letter == 0);
    CHECK(made[2].letter == 0);
    CHECK(made[3].letter == 2);
    for (const FlatContour& c : made) check_ring(c);
    CHECK(area(made[1]) == doctest::Approx(-3.14159265 * 900).epsilon(1e-3));
    // 穴がふさがるまで太らせる
    const std::vector<FlatContour> solid = parallel.at(60, true);
    REQUIRE(solid.size() == 2);
    CHECK(solid[0].letter == 0);

    // 細らせる: 外側と穴が近づき、線の幅が無くなったら消える。隣の文字は削られない
    CHECK(area(parallel.at(-20, true)) == doctest::Approx(3.14159265 * (2 * (80.0 * 80 - 70 * 70) + 80 * 80)).epsilon(1e-3));
    const std::vector<FlatContour> thin = parallel.at(-30, true);
    REQUIRE(thin.size() == 1);
    CHECK(thin[0].line == 4);
}

TEST_CASE("平行をまとめる: 隣の線で穴の形が変わるとき") {
    // 輪の外側を太らせると、離れた棒が穴の中まで届く
    Path path{square(0, 0, 100), square(35, 35, 30, false), square(-60, 40, 20)};
    path = with_letters(path, {0, 0, 1});
    const std::vector<FlatContour> lines = flatten(path, 0.02, 60);
    const ParallelLines parallel(lines, Join::Miter, 4, 0.02);
    for (const double d : {5.0, 12.0, 14.9, 15.1, 19.9, 20.1, 30.0, 60.0}) {
        CAPTURE(d);
        const std::vector<FlatContour> made = parallel.at(d, true);
        // 正解は、点の格子で数えた面積
        double want = 0;
        for (double y = -80.25; y < 200; y += 0.5) {
            for (double x = -160.25; x < 200; x += 0.5) {
                const auto in = [&](double left, double top, double size) { return x > left && x < left + size && y > top && y < top + size; };
                const bool hole = 30 - 2 * d > 0 && in(35 + d, 35 + d, 30 - 2 * d);
                if ((in(-d, -d, 100 + 2 * d) && !hole) || in(-60 - d, 40 - d, 20 + 2 * d)) want += 0.25;
            }
        }
        CHECK(area(made) == doctest::Approx(want).epsilon(0.01));
        for (const FlatContour& c : made) check_ring(c);
    }
}

TEST_CASE("平行をまとめる: 中に入った別の形と、開いた線・自分と交わる線は消えない") {
    Contour open = square(300, 0, 100);
    open.closed = false;
    const Path path = with_letters({square(0, 0, 200), circle(100, 100, 30), open, make_shape({ShapeKind::Infinity, 300, 200})}, {0, 1, 2, 3});
    const std::vector<FlatContour> lines = flatten(path, 0.02, 60);
    const ParallelLines parallel(lines, Join::Round, 4, 0.02);
    CHECK(same_lines(parallel.at(15, true), parallel.at(15)));
}

TEST_CASE("平行をまとめる: つながった文字は、順番でも 1 つに数える") {
    const std::vector<FlatContour> lines = flatten(with_letters({circle(0, 0, 50), circle(120, 0, 50), circle(500, 0, 50)}, {0, 1, 2}), 0.02, 80);
    const std::vector<FlatContour> made = ParallelLines(lines, Join::Round, 4, 0.02).at(20, true);
    REQUIRE(made.size() == 2);
    Order order;
    order.mode = OrderMode::InTurn;
    const std::vector<Trim> trims = order_trims(made, {0, 0.3, 0, true}, order);
    CHECK(trims[0].end > 0.3);
    CHECK(trims[1].end == 0.0);
}

TEST_CASE("平行をまとめる: ざらついた輪と穴でも、どの点も元の線からちょうど同じだけ離れる") {
    // 乱数は使わず、決まった式で凸凹にする。画像の輪郭に多い形
    const auto rough = [](double x, double y, double radius, bool clockwise, int seed) {
        Contour c;
        c.closed = true;
        for (int i = 0; i < 90; ++i) {
            const double a = i * 2 * 3.14159265358979 / 90, r = radius * (1 + 0.10 * std::sin(i * 2.4 + seed) + 0.06 * std::sin(i * 4.1 + seed * 2));
            PathPoint p;
            p.x = static_cast<float>(x + r * std::cos(a));
            p.y = static_cast<float>(y + r * std::sin(a));
            c.points.push_back(p);
        }
        if (!clockwise) reverse(c);
        return c;
    };
    for (int seed = 0; seed < 12; ++seed) {
        CAPTURE(seed);
        const Path path = with_letters({rough(0, 0, 80, true, seed), rough(0, 0, 40, false, seed + 1), rough(190, 10, 80, seed % 2 == 0, seed + 2), rough(90, 120, 15, true, seed + 3)}, {0, 0, 1, 2});
        const std::vector<FlatContour> lines = flatten(path, 0.05, 60);
        const ParallelLines parallel(lines, Join::Round, 4, 0.05);
        for (const double d : {-20.0, -8.0, -2.0, 2.0, 7.0, 16.0, 30.0, 70.0}) {
            CAPTURE(d);
            for (const FlatContour& c : parallel.at(d, true)) {
                REQUIRE(c.closed);
                double worst = 0;
                for (const FlatPoint& p : c.points) {
                    double best = 1e9;
                    for (const FlatContour& line : lines) {
                        for (std::size_t i = 0; i + 1 < line.points.size(); ++i) {
                            const Vec3 a = line.points[i].p, e = line.points[i + 1].p - a, q = p.p - a;
                            const double t = std::clamp((q.x * e.x + q.y * e.y) / (e.x * e.x + e.y * e.y), 0.0, 1.0);
                            best = std::min(best, norm(q - e * t));
                        }
                    }
                    worst = std::max(worst, std::abs(best - std::abs(d)));
                }
                CHECK(worst < 0.15);
            }
        }
    }
}

TEST_CASE("平行をまとめる: 縁がわずかに交わった輪もまとめる") {
    // 細い切れ込みの左右の縁が、入れ替わっている (画像の輪郭にできることがある)
    Contour notch;
    notch.closed = true;
    for (const auto& [x, y] : {std::pair{0, 0}, std::pair{100, 0}, std::pair{100, 100}, std::pair{50, 100}, std::pair{49, 60}, std::pair{48, 60}, std::pair{52, 100}, std::pair{0, 100}}) {
        PathPoint p;
        p.x = static_cast<float>(x);
        p.y = static_cast<float>(y);
        notch.points.push_back(p);
    }
    const std::vector<FlatContour> lines = flatten(with_letters({notch, square(110, 0, 100)}, {0, 1}), 0.02, 60);
    const std::vector<FlatContour> made = ParallelLines(lines, Join::Miter, 4, 0.02).at(10, true);
    REQUIRE(made.size() == 1);
    CHECK(area(made[0]) == doctest::Approx(230 * 120).epsilon(1e-3));
}

// --- 輪郭に沿わせた線 ---

namespace {

// 点 q が、線の中にどれだけ入っているか (負なら外)
double depth_in(const std::vector<FlatContour>& lines, const Vec3& q, double half) {
    double best = -1e9;
    for (const FlatContour& c : lines) {
        for (std::size_t i = 0; i + 1 < c.points.size(); ++i) {
            const FlatPoint &a = c.points[i], &b = c.points[i + 1];
            const Vec3 e = b.p - a.p, v = q - a.p;
            const double length = norm(e), r0 = a.width * half, slope = (b.width * half - r0) / length;
            double x = (v.x * e.x + v.y * e.y) / length;
            const double y = std::abs(v.x * e.y - v.y * e.x) / length;
            if (std::abs(slope) < 1.0) x += y * slope / std::sqrt(1.0 - slope * slope);  // 太さの変わる円の並びを包む形
            else x = slope > 0 ? length : 0.0;
            x = std::clamp(x, 0.0, length);
            const Vec3 w = v - e * (x / length);
            best = std::max(best, r0 + slope * x - norm(w));
        }
    }
    return best;
}

double distance_from(const std::vector<FlatContour>& lines, const Vec3& q) {
    double best = 1e9;
    for (const FlatContour& c : lines) {
        for (std::size_t i = 0; i + 1 < c.points.size(); ++i) {
            const Vec3 a = c.points[i].p, e = c.points[i + 1].p - a, v = q - a;
            const double t = std::clamp((v.x * e.x + v.y * e.y) / (e.x * e.x + e.y * e.y), 0.0, 1.0);
            best = std::min(best, norm(v - e * t));
        }
    }
    return best;
}

bool filled_at(const std::vector<FlatContour>& lines, const Vec3& q) {
    bool in = false;
    for (const FlatContour& c : lines) {
        for (std::size_t i = 0; i + 1 < c.points.size(); ++i) {
            const Vec3 &a = c.points[i].p, &b = c.points[i + 1].p;
            if ((a.y > q.y) != (b.y > q.y) && q.x < a.x + (b.x - a.x) * (q.y - a.y) / (b.y - a.y)) in = !in;
        }
    }
    return in;
}

Contour polygon(std::initializer_list<std::pair<double, double>> spots) {
    Contour c;
    c.closed = true;
    for (const auto& [x, y] : spots) {
        PathPoint p;
        p.x = static_cast<float>(x);
        p.y = static_cast<float>(y);
        c.points.push_back(p);
    }
    return c;
}

}  // namespace

TEST_CASE("輪郭に沿わせる: 線の片側が輪郭にぴったり付き、狭いすき間もへこんだ角も埋まる") {
    struct Case {
        std::string name;
        Path path;
    };
    const Contour comb = polygon({{0, 0}, {100, 0}, {100, 80}, {90, 80}, {90, 20}, {82, 20}, {82, 80}, {60, 80}, {60, 14}, {57, 14}, {40, 80}, {0, 80}});
    const Case cases[] = {{"十字", {polygon({{40, 0}, {60, 0}, {60, 40}, {100, 40}, {100, 60}, {60, 60}, {60, 100}, {40, 100}, {40, 60}, {0, 60}, {0, 40}, {40, 40}})}},
                          {"くし", {comb}},
                          {"星と近くの円", {make_shape({ShapeKind::Star, 160, 160}), circle(95, 0, 20)}},
                          {"穴", with_letters({circle(0, 0, 60), circle(0, 0, 12, false), circle(75, 0, 12)}, {0, 0, 1})},
                          {"ハート", {make_shape({ShapeKind::Heart, 120, 120})}},
                          {"長い辺のすき間が途中で終わる", with_letters({polygon({{-90, -40}, {80, -40}, {80, 0}, {-90, 0}}), polygon({{-70, 5}, {76, 5}, {76, 50}, {-70, 50}})}, {0, 1})},
                          // 画像の輪郭にある、先がわずかに交わった細い切れ込み。向きが逆に見える
                          {"切れ込み", {polygon({{0, 0}, {49.9, 0}, {49.98, 39.8}, {50.03, 39.9}, {50, 40}, {49.97, 39.9}, {50.02, 39.8}, {50.1, 0}, {100, 0}, {100, 80}, {0, 80}})}}};
    for (const Case& c : cases) {
        CAPTURE(c.name);
        const std::vector<FlatContour> lines = flatten(c.path, 0.05, 60);
        for (const double half : {2.0, 5.0, 14.0}) {
            for (const double share : {1.0, -1.0, 0.5}) {
                CAPTURE(half);
                CAPTURE(share);
                const std::vector<FlatContour> made = ParallelLines(lines, Join::Round, 4, 0.05).hug(half * share, half);
                CHECK(made.size() == lines.size());
                int missing = 0, extra = 0, seen = 0;
                Vec3 where;
                for (double y = -120.3; y < 130; y += 2.3) {
                    for (double x = -120.2; x < 130; x += 2.3) {
                        const Vec3 q{x, y};
                        const bool in = filled_at(lines, q);
                        const double from = distance_from(lines, q), depth = depth_in(made, q, half);
                        const double reach = half * (1.0 + (in ? -share : share));  // こちら側に出ている太さ
                        ++seen;
                        if (from < reach - 0.15 && depth < 0.0) {
                            ++missing;
                            where = q;
                        }
                        if (from > reach + 0.15 && depth > 0.0) {
                            ++extra;
                            where = q;
                        }
                    }
                }
                CAPTURE(where.x);
                CAPTURE(where.y);
                CHECK(missing == 0);
                CHECK(extra == 0);
            }
        }
    }
}

TEST_CASE("輪郭に沿わせる: 寄せる量を少しずつ変えても、線が急に変わらない") {
    const Path path = with_letters({polygon({{0, 0}, {100, 0}, {100, 80}, {90, 80}, {90, 20}, {82, 20}, {82, 80}, {0, 80}}), circle(50, 40, 10, false), make_shape({ShapeKind::Star, 60, 60})}, {0, 0, 1});
    const std::vector<FlatContour> lines = flatten(path, 0.1, 60);
    for (const Join join : {Join::Round, Join::Miter, Join::Bevel}) {
        const ParallelLines parallel(lines, join, 4, 0.1);
        double before = 0;
        for (double d = -8; d <= 8; d += 0.05) {
            CAPTURE(d);
            // 線の面積の目安
            double area = 0;
            for (const FlatContour& c : parallel.hug(d, 8)) {
                for (std::size_t i = 0; i + 1 < c.points.size(); ++i) area += norm(c.points[i + 1].p - c.points[i].p) * (c.points[i].width + c.points[i + 1].width) * 8;
            }
            if (before > 0) CHECK(std::abs(area - before) < before * 0.02);
            before = area;
        }
    }
}
