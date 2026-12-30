#include <doctest.h>

#include <initializer_list>
#include <limits>

#include "mesh_probe.hpp"
#include "stroke/shapes.hpp"

using namespace stroke;
using namespace stroke::test;

namespace {

constexpr double kTolerance = 0.05;

PathPoint pt(float x, float y, float ix = 0, float iy = 0, float ox = 0, float oy = 0, float width = 1) {
    PathPoint p;
    p.x = x;
    p.y = y;
    p.ix = ix;
    p.iy = iy;
    p.ox = ox;
    p.oy = oy;
    p.width = width;
    return p;
}

StrokeMesh mesh_of(const Path& path, const StrokeStyle& style, double tolerance = kTolerance) {
    return build_mesh(flatten(path, tolerance, style.width * 0.5), style, tolerance);
}

// ペン「丸」・丸い端・丸い角の線は、曲線の上に円を並べた形と同じになる
void check_round(const char* name, const Path& path, float width, float step) {
    CAPTURE(name);
    StrokeStyle style;
    style.width = width;
    const StrokeMesh mesh = mesh_of(path, style);
    REQUIRE_FALSE(mesh.pieces.empty());
    const Circles truth(path, width, 400);
    const Mismatch m = compare(cover(mesh, style, step), truth, kTolerance * 2.0);
    CAPTURE(m.x);
    CAPTURE(m.y);
    CHECK(m.missing == 0);
    CHECK(m.extra == 0);
}

const Path kSCurve{{{pt(-150, 80, 0, 0, 150, -300, 0), pt(150, -80, -150, 300, 0, 0, 1)}, false}};
const Path kEight{{make_shape({ShapeKind::Infinity, 300, 160})}};

}  // namespace

TEST_CASE("太さが 0 → 200px に変わる S 字") { check_round("S", kSCurve, 200, 1.7f); }

TEST_CASE("曲がりの半径より太い線") {
    check_round("U 字", {{{pt(-60, 60, 0, 0, 20, -160), pt(60, 60, -20, -160)}, false}}, 90, 1.3f);
    check_round("きついカーブ", {{{pt(-80, 0, 0, 0, 200, 0), pt(-80, 20, 200, 0)}, false}}, 60, 1.1f);
}

TEST_CASE("折り返し (カスプ) のある曲線") {
    check_round("カスプ", {{{pt(-50, 40, 0, 0, 100, -80), pt(50, 40, -100, -80)}, false}}, 30, 0.9f);
    // まっすぐ戻る線
    check_round("往復", {{{pt(-50, 0, 0, 0, 200, 0), pt(-40, 0, 200, 0)}, false}}, 24, 0.9f);
}

TEST_CASE("角のある線・交差・閉じた線") {
    check_round("折れ線", {{{pt(-80, 40), pt(0, -60), pt(20, 50), pt(80, -40)}, false}}, 26, 1.0f);
    check_round("8 の字", kEight, 24, 1.3f);
    check_round("円", {make_shape({ShapeKind::Circle, 200, 200})}, 30, 1.1f);
    check_round("星", {make_shape({ShapeKind::Star, 200, 200})}, 18, 1.1f);
    check_round("ハート", {make_shape({ShapeKind::Heart, 200, 180})}, 14, 1.1f);
}

TEST_CASE("点ごとに太さの違う折れ線") {
    check_round("ふくらみ", {{{pt(-100, 0, 0, 0, 0, 0, 0.1f), pt(0, 0, 0, 0, 0, 0, 1), pt(100, 0, 0, 0, 0, 0, 0.1f)}, false}}, 120, 1.0f);
    // 太さの変わり方が、長さより急 (大きい円が小さい円を飲み込む)
    check_round("急な変化", {{{pt(-60, 0, 0, 0, 0, 0, 0.1f), pt(-40, 0, 0, 0, 0, 0, 1), pt(60, 10, 0, 0, 0, 0, 0.2f)}, false}}, 100, 1.0f);
}

TEST_CASE("端の 3 種") {
    // 長さ 100、太さ 20 のまっすぐな線
    const Path line{{{pt(-50, 0), pt(50, 0)}, false}};
    for (const Pen pen : {Pen::Round, Pen::Flat}) {
        for (const Cap start : {Cap::Round, Cap::Square, Cap::Butt}) {
            for (const Cap end : {Cap::Round, Cap::Square, Cap::Butt}) {
                StrokeStyle style;
                style.width = 20;
                style.pen = pen;
                style.start = start;
                style.end = end;
                const auto truth = [&](double x, double y) {
                    const auto box = [&](double x0, double x1) {
                        return std::max({x0 - x, x - x1, std::abs(y) - 10});
                    };
                    double d = box(start == Cap::Square ? -60 : -50, end == Cap::Square ? 60 : 50);
                    if (start == Cap::Round) d = std::min(d, std::hypot(x + 50, y) - 10);
                    if (end == Cap::Round) d = std::min(d, std::hypot(x - 50, y) - 10);
                    return d;
                };
                const Mismatch m = compare(cover(mesh_of(line, style), style, 0.37f), truth, kTolerance * 1.5);
                CAPTURE(static_cast<int>(start));
                CAPTURE(static_cast<int>(end));
                CHECK(m.missing == 0);
                CHECK(m.extra == 0);
            }
        }
    }
}

TEST_CASE("ペン「丸」の切り落とし: 太さが変わっても、端の面でまっすぐ切れて、端の幅は太さどおり") {
    for (const bool grow : {true, false}) {
        CAPTURE(grow);
        Path line{{{pt(-60, 0, 0, 0, 0, 0, grow ? 0.2f : 1.0f), pt(60, 0, 0, 0, 0, 0, grow ? 1.0f : 0.2f)}, false}};
        StrokeStyle style;
        style.width = 100;
        style.start = style.end = Cap::Butt;
        const Circles circles(line, 100, 3000);
        const auto truth = [&](double x, double y) { return std::max({-60 - x, x - 60, circles(x, y)}); };
        const Mismatch m = compare(cover(mesh_of(line, style), style, 0.9f), truth, kTolerance * 2.0);
        CAPTURE(m.x);
        CAPTURE(m.y);
        // 端へ向かって細くなる側では、端の円より外の、面までの間も塗る (縁の線をまっすぐ伸ばす) ので、少しだけ広い
        CHECK(m.missing == 0);
        CHECK(m.extra < 60);
    }
}

TEST_CASE("鋭い角 (10 度) × 角 3 種") {
    // 右へ 100 進み、10 度の角で戻る
    const float a = 10.0f * 3.14159265f / 180.0f;
    const Path v{{{pt(-100, 0), pt(0, 0), pt(-100 * std::cos(a), 100 * std::sin(a))}, false}};
    const double r = 10, tip = r / std::sin(a * 0.5);  // 角の先までの距離 (太さの半分の 11.5 倍)
    StrokeStyle style;
    style.width = 20;
    style.start = style.end = Cap::Butt;
    const auto farthest = [&](const StrokeMesh& mesh) { return static_cast<double>(mesh.bounds.right); };

    style.join = Join::Round;
    CHECK(farthest(mesh_of(v, style)) == doctest::Approx(r).epsilon(0.01));
    const auto count = [&](const StrokeMesh& mesh, double x0) {
        const Grid g = cover(mesh, style, 0.5f);
        int n = 0;
        for (int j = 0; j < g.height; ++j) {
            for (int i = 0; i < g.width; ++i) n += g.at(i, j) && g.x(i) > x0 ? 1 : 0;
        }
        return n;
    };
    style.join = Join::Bevel;
    CHECK(count(mesh_of(v, style), r + 0.2) == 0);
    CHECK(count(mesh_of(v, style), r * std::sin(a * 0.5) + 0.5) == 0);  // 斜めに落とした面まで
    style.join = Join::Miter;
    style.miter_limit = 20;
    CHECK(farthest(mesh_of(v, style)) == doctest::Approx(tip * std::cos(a * 0.5)).epsilon(0.01));
    style.miter_limit = 4;  // 限界を超えたので、斜めに落とす
    CHECK(count(mesh_of(v, style), r * std::sin(a * 0.5) + 0.5) == 0);
    style.clip_miter = true;  // 先だけを切る
    const StrokeMesh clipped = mesh_of(v, style);
    CHECK(count(clipped, 4 * r + 0.5) == 0);
    CHECK(count(clipped, 4 * r - 1.5) > 0);
}

TEST_CASE("角のとがった形: 四角") {
    const Path square{make_shape({ShapeKind::Rectangle, 100, 60})};
    StrokeStyle style;
    style.width = 16;
    const auto box = [](double x, double y, double w, double h) { return std::max(std::abs(x) - w, std::abs(y) - h); };
    for (const Join join : {Join::Miter, Join::Round, Join::Bevel}) {
        style.join = join;
        const auto truth = [&](double x, double y) {
            double outer = box(x, y, 58, 38);
            const double dx = std::abs(x) - 50, dy = std::abs(y) - 30;
            if (join == Join::Round && dx > 0 && dy > 0) outer = std::hypot(dx, dy) - 8;
            if (join == Join::Bevel) outer = std::max(outer, (dx + dy - 8) / std::sqrt(2.0));
            return std::max(outer, -box(x, y, 42, 22));
        };
        const Mismatch m = compare(cover(mesh_of(square, style), style, 0.31f), truth, kTolerance * 1.5);
        CAPTURE(static_cast<int>(join));
        CHECK(m.missing == 0);
        CHECK(m.extra == 0);
    }
}

TEST_CASE("1px より細い線は、幅 1px のまま薄くなる") {
    StrokeStyle style;
    style.width = 0.4f;
    const StrokeMesh thin = mesh_of({{{pt(-50, 0), pt(50, 20)}, false}}, style);
    for (const expand::Node& n : thin.nodes) {
        CHECK(n.radius == 0.5f);
        CHECK(n.strength == doctest::Approx(0.4f));
    }
    // 0 から太くなる線は、1px になる所に点が足される。薄い所は後から描く (濃い所を隠さない)
    style.width = 10;
    const StrokeMesh taper = mesh_of({{{pt(0, 0, 0, 0, 0, 0, 0), pt(100, 0)}, false}}, style);
    REQUIRE(taper.nodes.size() == 3);
    CHECK(taper.nodes[1].x == doctest::Approx(10));
    CHECK(taper.nodes[1].strength == doctest::Approx(1));
    CHECK(taper.nodes[0].strength == 0.0f);
    float last = 1.0f;
    for (const expand::Piece& p : taper.pieces) {
        if ((p.kind & expand::kSoft) != 0) break;
        CHECK(taper.nodes[p.node].strength <= last + 1e-6f);
        last = std::min(last, taper.nodes[p.node].strength);
    }
}

TEST_CASE("円の閉じ目は、ほかの所と見分けがつかない") {
    StrokeStyle style;
    style.join = Join::Bevel;
    const StrokeMesh mesh = mesh_of({make_shape({ShapeKind::Circle, 300, 300})}, style);
    for (const expand::Piece& p : mesh.pieces) CHECK((p.kind & 255u) == expand::kBody);  // 端も角も無い
    const expand::Node &a = mesh.nodes.front(), &z = mesh.nodes.back();
    CHECK(a.x == z.x);
    CHECK(a.y == z.y);
    CHECK(a.out_x == z.in_x);
    CHECK(a.out_y == z.in_y);
    CHECK(z.s == doctest::Approx(300 * 3.14159265).epsilon(0.0002));
}

TEST_CASE("端の値") {
    StrokeStyle style;
    CHECK(mesh_of({}, style).pieces.empty());
    CHECK(mesh_of({{{}, false}}, style).pieces.empty());
    CHECK(mesh_of({{{}, true}}, style).pieces.empty());
    // 点が 1 個・同じ場所の点だけ: 丸い端なら丸い点、切り落としなら何も無い、四角なら四角
    for (const Path& dot : {Path{{{pt(5, 6)}, false}}, Path{{{pt(5, 6), pt(5, 6), pt(5, 6)}, false}}, Path{{{pt(5, 6), pt(5, 6)}, true}}}) {
        style = {};
        const Mismatch m = compare(cover(mesh_of(dot, style), style, 0.3f), [](double x, double y) { return std::hypot(x - 5, y - 6) - 10; }, 0.1);
        CHECK(m.missing == 0);
        CHECK(m.extra == 0);
        style.start = style.end = Cap::Butt;
        CHECK(mesh_of(dot, style).pieces.empty());
        style.start = style.end = Cap::Square;
        const Mismatch q = compare(cover(mesh_of(dot, style), style, 0.3f),
                                   [](double x, double y) { return std::max(std::abs(x - 5), std::abs(y - 6)) - 10; }, 0.1);
        CHECK(q.missing == 0);
        CHECK(q.extra == 0);
    }
    style = {};
    for (const float width : {0.0f, -5.0f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
        style.width = width;
        CHECK(build_mesh(flatten(kSCurve, 0.1, 1), style, 0.1).pieces.empty());
    }
    // 同じ位置の点が途中で続いても、間に入れても入れなくても同じ
    style.width = 20;
    style.join = Join::Miter;
    const StrokeMesh a = mesh_of({{{pt(-50, 0), pt(0, 40), pt(50, 0)}, false}}, style);
    const StrokeMesh b = mesh_of({{{pt(-50, 0), pt(0, 40), pt(0, 40), pt(0, 40), pt(50, 0)}, false}}, style);
    CHECK(a.pieces.size() == b.pieces.size());
    CHECK(a.nodes.size() == b.nodes.size());
}

TEST_CASE("大きい太さでも、部品の数がふくらまない") {
    StrokeStyle style;
    style.width = 2000;
    const StrokeMesh mesh = mesh_of({make_shape({ShapeKind::Circle, 3000, 3000})}, style, 0.1);
    CHECK(mesh.pieces.size() < 2000);
    const StrokeMesh small = mesh_of({make_shape({ShapeKind::Circle, 300, 300})}, StrokeStyle{}, 0.1);
    CHECK(small.pieces.size() < 300);
}
