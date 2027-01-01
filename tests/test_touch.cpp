// 線に沿ったグラデーションの色の位置 (stroke_touch.hlsl、docs/s7-overlap.md)
#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>

#include "mesh_probe.hpp"
#include "soft_probe.hpp"
#include "stroke/gradient.hpp"
#include "stroke/layout.hpp"
#include "stroke/repeater.hpp"
#include "stroke/shapes.hpp"
#include "stroke/stroke_touch.hpp"

using namespace stroke;
using namespace stroke::test;

namespace {

PathPoint pt(float x, float y, float hx = 0, float hy = 0) {
    PathPoint p;
    p.x = x;
    p.y = y;
    p.ix = -hx;
    p.iy = -hy;
    p.ox = hx;
    p.oy = hy;
    return p;
}

// 太い線が、曲がりの内側で自分と重なる波
Path wave() {
    Contour c;
    for (int i = 0; i < 5; ++i) c.points.push_back(pt(static_cast<float>(i - 2) * 118, i % 2 == 0 ? -60.0f : 60.0f, 54, 0));
    return {{c}};
}
Path zigzag() { return {{{pt(-120, 50), pt(-40, -50), pt(40, 50), pt(120, -50)}, false}}; }
Path loop() { return {{{pt(-130, 60, 100, 0), pt(45, -10, 0, -55), pt(0, -60, -55, 0), pt(-45, -10, 0, 55), pt(130, 60, 100, 0)}, false}}; }
Path shape(ShapeKind kind, float width, float height) { return {{make_shape({kind, width, height})}}; }

StrokeStyle traced(float width, bool soft = false, float blur = 1) {
    StrokeStyle s;
    s.width = width;
    s.trace = true;
    s.soft = soft;
    s.soft_blur = blur;
    return s;
}

// 線の上の、細かく並べた丸。s = 初めからの長さ
struct Disc {
    double x = 0, y = 0, r = 0, s = 0, at = 0;
};
std::vector<Disc> discs(const FlatContour& line, double half, double step) {
    std::vector<Disc> out;
    for (std::size_t i = 0; i + 1 < line.points.size(); ++i) {
        const FlatPoint &a = line.points[i], &b = line.points[i + 1];
        const int n = std::max(1, static_cast<int>(std::ceil((b.s - a.s) / step)));
        for (int k = i == 0 ? 0 : 1; k <= n; ++k) {
            const double t = static_cast<double>(k) / n;
            out.push_back({a.p.x + (b.p.x - a.p.x) * t, a.p.y + (b.p.y - a.p.y) * t, half * (a.width + (b.width - a.width) * t), a.s + (b.s - a.s) * t, a.at_out + (b.at_in - a.at_out) * t});
        }
    }
    return out;
}

// 画素に見えている (一番手前の) 部品の中の場所
struct Spot {
    const expand::Piece* piece = nullptr;
    float forward = 0;
};
std::optional<Spot> seen(const StrokeMesh& mesh, const StrokeStyle& style, expand::float2 p) {
    for (std::size_t i = 0; i < mesh.pieces.size(); ++i) {
        if (mesh.pieces[i].kind & expand::kSoft) continue;
        for (unsigned k = 0; k < expand::kVerticesPerPiece; k += 3) {
            expand::Corner c[3];
            for (unsigned j = 0; j < 3; ++j) c[j] = mesh_corner(mesh, style, i, k + j);
            const auto side = [&](const expand::Corner& u, const expand::Corner& v) { return (v.p.x - u.p.x) * (p.y - u.p.y) - (v.p.y - u.p.y) * (p.x - u.p.x); };
            const float a = side(c[1], c[2]), b = side(c[2], c[0]), d = side(c[0], c[1]), all = a + b + d;
            if (std::abs(all) < 1e-6f || std::min({a / all, b / all, d / all}) < 0.0f) continue;
            return Spot{&mesh.pieces[i], std::clamp((c[0].forward * a + c[1].forward * b + c[2].forward * d) / all, 0.0f, 1.0f)};
        }
    }
    return {};
}

expand::Touch crisp_touch(const StrokeMesh& mesh, const Spot& at, expand::float2 p, expand::uint jumps) {
    const expand::uint first = at.piece->node, count = expand::trail_count(*at.piece);
    return expand::last_touch(mesh.nodes.data(), {first, expand::touch_count(mesh.nodes[first + count], count, jumps), 1}, at.forward, p, {0, 0}, 1);
}

}  // namespace

TEST_CASE("くっきり: 色の位置は、線の太さの丸を並べたときに、最後に触れた丸の位置") {
    struct Case {
        std::string name;
        Path path;
        float width;
        WidthCurve curve;
        bool closed;
    };
    const Case cases[] = {{"太い波", wave(), 200, {}, false},
                          {"細い波", wave(), 40, {}, false},
                          {"輪", loop(), 50, {}, false},
                          {"ギザギザ", zigzag(), 60, {}, false},
                          {"星", shape(ShapeKind::Star, 300, 300), 50, {}, true},
                          {"無限大", shape(ShapeKind::Infinity, 300, 150), 40, {}, true}};
    for (const Case& c : cases) {
        CAPTURE(c.name);
        const double half = c.width * 0.5;
        const std::vector<FlatContour> lines = lay_out(flatten(c.path, 0.02, half), {}, half, 0.02);
        const StrokeStyle style = traced(c.width);
        const StrokeMesh mesh = build_mesh(lines, style, 0.02);
        const std::vector<Disc> row = discs(lines.at(0), half, 0.25);
        const double length = row.back().s;
        int count = 0, bad = 0;
        double sum = 0;
        for (float y = mesh.bounds.top + 1.5f; y < mesh.bounds.bottom; y += 5) {
            for (float x = mesh.bounds.left + 1.5f; x < mesh.bounds.right; x += 5) {
                const std::optional<Spot> at = seen(mesh, style, {x, y});
                if (!at) continue;
                double want = -1;
                for (const Disc& d : row) {
                    if (std::hypot(x - d.x, y - d.y) <= d.r) want = d.s;
                }
                if (want < 0) continue;  // とがった角の先など
                const double got = static_cast<double>(crisp_touch(mesh, *at, {x, y}, c.closed ? expand::kJumpEnds | expand::kJumpStops : 0).at) * length, off = std::abs(got - want);
                ++count;
                sum += std::min(off, 5.0);
                if (off > 2.0) ++bad;  // 丸の縁がかすめる画素では、少しの差で大きく変わる
            }
        }
        MESSAGE(c.name, ": ", count, " 点、違う点 ", bad, "、ずれの平均 ", sum / count, " px");
        CHECK(count > 300);
        CHECK(bad <= count / 100);
        CHECK(sum / count < 0.3);
    }
}

TEST_CASE("やわらか: 色の位置は、いろいろな半径の丸で求めた位置の平均") {
    for (const float blur : {1.0f, 0.5f, 0.2f}) {
        CAPTURE(blur);
        const float width = 120;
        const double half = width * 0.5;
        const std::vector<FlatContour> lines = lay_out(flatten(wave(), 0.05, half), {}, half, 0.05);
        const StrokeMesh mesh = build_mesh(lines, traced(width, true, blur), 0.05);
        const std::vector<Disc> row = discs(lines.at(0), half, 0.5);
        const double length = row.back().s;
        int count = 0;
        double worst = 0;
        for (std::size_t i = 0; i < mesh.pieces.size(); i += 2) {
            const expand::Piece& piece = mesh.pieces[i];
            const expand::Node &a = mesh.nodes[piece.node], &b = mesh.nodes[piece.next];
            for (const float off : {-0.7f, -0.3f, 0.05f, 0.4f, 0.8f}) {
                const float nx = -(b.y - a.y), ny = b.x - a.x, n = std::hypot(nx, ny);
                const expand::float2 p{(a.x + b.x) * 0.5f + nx / n * off * a.radius, (a.y + b.y) * 0.5f + ny / n * off * a.radius};
                // 線は逆に並んでいる
                const double foot = length - (static_cast<double>(a.z) + static_cast<double>(b.z)) * 0.5;
                const std::size_t start = static_cast<std::size_t>(std::lower_bound(row.begin(), row.end(), foot, [](const Disc& d, double s) { return d.s < s; }) - row.begin());
                double want = 0, far_by = 0, before = foot;
                for (std::size_t k = start; k < row.size(); ++k) {
                    const double far_here = std::max(far_by, std::hypot(p.x - row[k].x, p.y - row[k].y) / row[k].r);
                    want += (row[k].s - before) * static_cast<double>(expand::touch_share(static_cast<float>((far_here + (k == start ? far_here : far_by)) * 0.5), blur));
                    far_by = far_here;
                    before = row[k].s;
                }
                want += foot;
                const expand::Touch got = expand::soft_touch(mesh.nodes.data(), {piece.next, static_cast<expand::uint>(piece.sweep), 0xffffffffu}, 0.5f, p, {0, 0}, blur);
                worst = std::max(worst, std::abs(static_cast<double>(got.at) * length - want));
                ++count;
            }
        }
        MESSAGE("ぼかし ", blur, ": ", count, " 点、一番大きいずれ ", worst, " px / ", length, " px");
        CHECK(count > 50);
        CHECK(worst < 3.0);
    }
}

TEST_CASE("色の変わる速さ (境目をなめらかにする幅) は、画素を少し動かしたときの差と合う") {
    for (const float blur : {0.0f, 1.0f, 0.3f}) {  // 0 = くっきり
        CAPTURE(blur);
        const bool soft = blur > 0.0f;
        const std::vector<FlatContour> lines = lay_out(flatten(wave(), 0.05, 100), {}, 100, 0.05);
        const StrokeMesh mesh = build_mesh(lines, traced(200, soft, blur), 0.05);
        const double length = lines.at(0).points.back().s;
        int count = 0;
        double most = 0, sum = 0;
        for (const expand::Piece& piece : mesh.pieces) {
            if ((piece.kind & 255u) != expand::kBody || (!soft && (piece.kind & expand::kSoft))) continue;
            const expand::Node &a = mesh.nodes[piece.node], &b = mesh.nodes[piece.next];
            const float wx = b.x - a.x, wy = b.y - a.y, size = std::hypot(wx, wy);
            if (size < 1e-3f) continue;
            const auto touch = [&](float x, float y) {
                const float forward = ((x - a.x) * wx + (y - a.y) * wy) / (size * size);
                return soft ? expand::soft_touch(mesh.nodes.data(), {piece.next, static_cast<expand::uint>(piece.sweep), 0xffffffffu}, 1 - forward, {x, y}, {0, 0}, blur)
                            : expand::last_touch(mesh.nodes.data(), {piece.node, piece.count, 1}, std::clamp(forward, 0.0f, 1.0f), {x, y}, {0, 0}, 1);
            };
            for (const float off : {-0.8f, -0.4f, 0.02f, 0.4f, 0.8f}) {
                const float x = (a.x + b.x) * 0.5f - wy / size * off * a.radius, y = (a.y + b.y) * 0.5f + wx / size * off * a.radius, step = 0.25f;
                const expand::Touch t = touch(x, y);
                const double real = std::hypot(touch(x + step, y).at - touch(x - step, y).at, touch(x, y + step).at - touch(x, y - step).at) / (2 * static_cast<double>(step)) * length;
                if (real < 0.05) continue;
                const double ratio = std::hypot(t.speed.x, t.speed.y) * std::abs(t.slope) * length / real;
                ++count;
                sum += ratio;
                most = std::max(most, ratio);
            }
        }
        MESSAGE("ぼかし ", blur, ": ", count, " 点、比の平均 ", sum / count, "、一番大きい比 ", most);
        CHECK(count > 200);
        CHECK(sum / count > 0.85);
        CHECK(sum / count < 1.05);
        CHECK(most < 1.8);
    }
}

TEST_CASE("色をたどるための点や部品を足しても、形は変わらない") {
    const Path paths[] = {wave(), zigzag(), loop(), shape(ShapeKind::Star, 300, 300), shape(ShapeKind::Circle, 200, 200), shape(ShapeKind::Infinity, 300, 150), shape(ShapeKind::Heart, 200, 140)};
    for (std::size_t i = 0; i < std::size(paths); ++i) {
        CAPTURE(i);
        const double half = 30;
        const std::vector<FlatContour> lines = lay_out(flatten(paths[i], 0.05, half), {}, half, 0.05);
        StrokeStyle style = traced(60);
        const StrokeMesh with = build_mesh(lines, style, 0.05);
        style.trace = false;
        const StrokeMesh plain = build_mesh(lines, style, 0.05);
        Grid a;
        a.left = plain.bounds.left - 2;
        a.top = plain.bounds.top - 2;
        a.step = 0.5f;
        a.width = static_cast<int>((plain.bounds.right - plain.bounds.left + 4) * 2);
        a.height = static_cast<int>((plain.bounds.bottom - plain.bounds.top + 4) * 2);
        Grid b = a;
        cover_into(a, with, style);
        cover_into(b, plain, style);
        std::size_t apart = 0;
        for (std::size_t k = 0; k < a.hit.size(); ++k) apart += a.hit[k] != b.hit[k];
        CHECK(apart == 0);
        // 「やわらか」は、逆に並べて手前から描いても、濃さが同じ
        for (const float blur : {1.0f, 0.4f}) {
            style.soft = true;
            style.soft_blur = blur;
            style.trace = true;
            const SoftPicture front = draw_soft(build_mesh(lines, style, 0.05), 400, 300, 1, blur);
            style.trace = false;
            const SoftPicture back = draw_soft(build_mesh(lines, style, 0.05), 400, 300, 1, blur);
            double worst = 0;
            for (std::size_t k = 0; k < front.alpha.size(); ++k) worst = std::max(worst, std::abs(front.alpha[k] - back.alpha[k]));
            MESSAGE("ぼかし ", blur, ": 濃さの違い ", worst);
            CHECK(worst < 0.03);
            style.soft = false;
        }
    }
}

TEST_CASE("やわらか: 細かすぎる点は減らす。形も色の位置も変わらない") {
    // 「平行」のコピーでは、一番外の線に合わせて、点がとても細かい
    const double half = 60;
    const std::vector<FlatContour> fine = lay_out(flatten(wave(), 0.1, 2000), {}, half, 0.1);
    const std::size_t points = fine.at(0).points.size();
    StrokeStyle style = traced(static_cast<float>(half * 2), true);
    const StrokeMesh less = build_mesh(fine, style, 0.1);
    style.trace = false;
    const StrokeMesh all = build_mesh(fine, style, 0.1);
    MESSAGE(points, " 点の線の部品: ", all.pieces.size(), " → ", less.pieces.size());
    CHECK(less.pieces.size() * 2 < all.pieces.size());
    style.trace = true;
    style.loose = StrokeStyle::kMostLoose;  // コピーが多いとき
    const StrokeMesh least = build_mesh(fine, style, 0.1);
    MESSAGE("コピーが多いとき: ", least.pieces.size());
    CHECK(least.pieces.size() * 4 < all.pieces.size());
    const SoftPicture exact = draw_soft(all, 700, 400, 1, 1);
    for (const StrokeMesh* const mesh : {&less, &least}) {
        const SoftPicture some = draw_soft(*mesh, 700, 400, 1, 1);
        double worst = 0;
        for (std::size_t k = 0; k < some.alpha.size(); ++k) worst = std::max(worst, std::abs(some.alpha[k] - exact.alpha[k]));
        MESSAGE("濃さの違い ", worst);
        CHECK(worst < 0.03);
    }
}

TEST_CASE("閉じた線: 閉じ目の先へ続く点と、そこで止めるかどうか") {
    const auto trail_end = [](const Path& path, bool soft) {
        const StrokeMesh mesh = build_mesh(lay_out(flatten(path, 0.05, 20), {}, 20, 0.05), traced(40, soft), 0.05);
        const expand::Piece* body = nullptr;
        for (const expand::Piece& p : mesh.pieces) {
            if ((p.kind & 255u) == expand::kBody) body = &p;
        }
        REQUIRE(body);
        return soft ? mesh.nodes[body->next - static_cast<expand::uint>(body->sweep)] : mesh.nodes[body->node + body->count];
    };
    for (const bool soft : {false, true}) {
        CAPTURE(soft);
        using namespace expand;
        const Node circle = trail_end(shape(ShapeKind::Circle, 200, 200), soft), star = trail_end(shape(ShapeKind::Star, 300, 300), soft);
        const Node infinity = trail_end(shape(ShapeKind::Infinity, 300, 150), soft), open = trail_end(zigzag(), soft);
        CHECK(touch_count(circle, 100, kJumpEnds | kJumpStops) == 100);  // なめらかな閉じ目では、いつも先へ続ける
        CHECK(touch_count(open, 100, kJumpEnds | kJumpStops) == 100);
        CHECK(touch_count(star, 100, kJumpEnds) < 100);  // 角では、終わりの方が透けるときだけ、先へ続ける
        CHECK(touch_count(star, 100, 0) == 100);
        CHECK(touch_count(infinity, 100, kJumpEnds | kJumpStops) < 100);  // 交わる所では、閉じ目で色が変わるときだけ止める
        CHECK(touch_count(infinity, 100, kJumpEnds) == 100);
    }
}

TEST_CASE("手前から描くコピーの並び") {
    std::vector<StrokeMesh> each;
    for (const float width : {10.0f, 20.0f, 30.0f}) each.push_back(build_mesh(lay_out(flatten(zigzag(), 0.1, 15), {}, width * 0.5, 0.1), traced(width, true), 0.1));
    StrokeMesh all;
    merge_meshes(all, each, 1, true);
    std::size_t piece = 0, node = all.nodes.size();
    for (std::size_t i = each.size(); i-- > 0;) {
        node -= each[i].nodes.size();
        for (const expand::Piece& p : each[i].pieces) {
            CHECK(all.pieces[piece].node == p.node + node);
            CHECK(all.pieces[piece].next == p.next + node);
            CHECK(all.nodes[all.pieces[piece].node].copy == static_cast<float>(i));
            ++piece;
        }
    }
    CHECK(piece == all.pieces.size());
}

TEST_CASE("色が跳ぶ所の描き方") {
    const auto jumps = [](std::initializer_list<ColorStop> stops, bool loop = false, float offset = 0, bool mirror = false) {
        Gradient g;
        g.count = 0;
        for (const ColorStop& s : stops) g.stops[static_cast<std::size_t>(g.count++)] = s;
        g.loop = loop;
        const expand::ColorLook look{expand::kColorAlong, 0, 0, mirror ? 2.0f : 1.0f, offset, mirror ? 1u : 0u, static_cast<expand::uint>(kRampCells), 1};
        return color_jumps(make_ramp(g), look);
    };
    using namespace expand;
    const ColorStop white{0, 255, 255, 255, 255}, black{1, 0, 0, 0, 255}, clear{0, 255, 255, 255, 0}, full{1, 255, 255, 255, 255}, gone{1, 255, 255, 255, 0};
    CHECK(jumps({white, black}) == (kJumpEnds | kJumpStops));
    CHECK(jumps({white, black}, true) == kJumpEnds);  // ループ: 終わりと初めが同じ色
    CHECK(jumps({white, black}, false, 0, true) == kJumpEnds);  // ミラー
    CHECK(jumps({white, black}, false, 0.3f) == kJumpEnds);     // ずらすと、跳ぶ所は線の途中へ移る
    CHECK(jumps({clear, full}) == (kJumpEnds | kJumpStops | kJumpFallsAtSeam | kJumpFallsAtTurn));
    CHECK(jumps({clear, full}, false, 0.3f) == (kJumpEnds | kJumpFallsAtTurn));
    CHECK(jumps({white, gone}) == 0);  // 終わりの方が透ける
    Gradient g;
    g.count = 2;
    g.stops[0] = white;
    g.stops[1] = full;
    CHECK(single_color(g));
    g.stops[1] = gone;
    CHECK(!single_color(g));
    g.count = 1;
    CHECK(single_color(g));
}
