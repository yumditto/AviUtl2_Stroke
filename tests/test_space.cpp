#include <doctest.h>

#include <array>
#include <cmath>
#include <map>
#include <numbers>

#include "mesh_probe.hpp"
#include "stroke/bezier.hpp"
#include "stroke/layout.hpp"
#include "stroke/repeater.hpp"
#include "stroke/shapes.hpp"
#include "stroke/space.hpp"
#include "stroke/space_cover.hpp"
#include "stroke/space_mesh.hpp"

using namespace stroke;
using namespace stroke::test;

namespace {

PathPoint pt(float x, float y, float z, float width = 1, float twist = 0) {
    PathPoint p;
    p.x = x;
    p.y = y;
    p.z = z;
    p.width = width;
    p.twist = twist;
    return p;
}

// カメラを、原点を見たまま回り込ませる (度)
View orbit(double yaw, double pitch, double distance = kHostDistance) {
    View v;
    v.w.k = distance;
    return v.moved(Move3::make({0, 0, 0}, pitch, yaw, 0, 1));
}

// 立体の部品を、点の並びに塗ったもの。点ごとに、一番深度の大きい部品のコピーの番号と、奥行きが残る
struct SpaceGrid {
    float left = 0, top = 0, step = 1;
    int width = 0, height = 0;
    std::vector<int> copy;  // 無ければ -1
    std::vector<double> depth, w;
    std::vector<int> times;  // 中身の部品が重なった数
    double x(int i) const { return left + (i + 0.5) * step; }
    double y(int j) const { return top + (j + 0.5) * step; }
    std::size_t index(int i, int j) const { return static_cast<std::size_t>(j) * static_cast<std::size_t>(width) + static_cast<std::size_t>(i); }
};

SpaceGrid paint(const SpaceMesh& mesh, const StrokeStyle& style, float step) {
    SpaceGrid g;
    g.step = step;
    g.left = mesh.bounds.left;
    g.top = mesh.bounds.top;
    g.width = static_cast<int>((mesh.bounds.right - mesh.bounds.left) / step) + 1;
    g.height = static_cast<int>((mesh.bounds.bottom - mesh.bounds.top) / step) + 1;
    const std::size_t size = static_cast<std::size_t>(g.width) * static_cast<std::size_t>(g.height);
    g.copy.assign(size, -1);
    g.depth.assign(size, 0.0);
    g.w.assign(size, 0.0);
    g.times.assign(size, 0);
    for (std::size_t i = 0; i < mesh.pieces.size(); ++i) {
        const expand::Piece& p = mesh.pieces[i];
        if ((p.kind & expand::kSoft) != 0u) continue;
        const expand::DepthLook& look = i < mesh.solid ? mesh.solid_depth : mesh.soft_depth;
        for (unsigned k = 0; k < expand::kVerticesPerPiece; k += 3) {
            std::array<double, 3> px{}, py{}, z{}, inv{};
            for (unsigned c = 0; c < 3; ++c) {
                const expand::SpaceCorner v = space_corner(mesh, style, i, k + c);
                const double w = static_cast<double>(v.w) + mesh.base_w;
                px[c] = v.x / w;
                py[c] = v.y / w;
                z[c] = expand::space_depth(look, mesh.base_w, v.w, static_cast<float>(mesh.ranks[i]), 254.0f) / w;
                inv[c] = 1.0 / w;
                CHECK(z[c] > 0.0);
                CHECK(z[c] < 1.0);
            }
            const double area = (px[1] - px[0]) * (py[2] - py[0]) - (py[1] - py[0]) * (px[2] - px[0]);
            if (std::abs(area) < 1e-9) continue;
            const auto [x0, x1] = std::minmax({px[0], px[1], px[2]});
            const auto [y0, y1] = std::minmax({py[0], py[1], py[2]});
            for (int j = std::max(0, static_cast<int>((y0 - g.top) / step) - 1); j < std::min(g.height, static_cast<int>((y1 - g.top) / step) + 2); ++j) {
                for (int n = std::max(0, static_cast<int>((x0 - g.left) / step) - 1); n < std::min(g.width, static_cast<int>((x1 - g.left) / step) + 2); ++n) {
                    const double x = g.x(n), y = g.y(j);
                    const double a = ((px[1] - x) * (py[2] - y) - (py[1] - y) * (px[2] - x)) / area, b = ((px[2] - x) * (py[0] - y) - (py[2] - y) * (px[0] - x)) / area;
                    const double c = 1.0 - a - b;
                    if (a < 0.0 || b < 0.0 || c < 0.0) continue;
                    const std::size_t at = g.index(n, j);
                    ++g.times[at];
                    const double d = a * z[0] + b * z[1] + c * z[2];
                    if (d <= g.depth[at]) continue;
                    g.depth[at] = d;
                    g.copy[at] = static_cast<int>(mesh.nodes[p.node].copy);
                    g.w[at] = 1.0 / (a * inv[0] + b * inv[1] + c * inv[2]);
                }
            }
        }
    }
    return g;
}

SpaceMesh mesh_of(const std::vector<FlatContour>& lines, const std::vector<Move3>& copies, const View& view, const StrokeStyle& style, SpaceLook look, Overlap overlap,
                  double section = 1e30) {
    look.half = style.width * 0.5;
    std::vector<SpacePart> parts;
    const SpaceFrame frame{view.w.k, view.zoom, section};
    for (const Move3& m : copies) parts.push_back(build_space_part(project(lines, view.moved(m), look), style, 0.05, frame));
    SpaceMesh mesh;
    arrange(mesh, parts, style, overlap, frame);
    return mesh;
}

// GPU が描く、画素ごとの奥行きの絵 (stroke_mesh.hlsl の vscover と pscover) と同じもの
struct NearPicture {
    std::vector<float> value;
    std::vector<std::uint8_t> share;
    ScreenArea area;
    double front = 1;
    DepthPicture get(bool opaque) const {
        const auto pitch = static_cast<std::size_t>(area.width);
        return {value.data(), pitch, opaque ? share.data() : nullptr, pitch, area, front};
    }
};
NearPicture near_picture(const SpaceMesh& mesh, const StrokeStyle& style, const ScreenArea& area, bool opaque) {
    const std::size_t size = static_cast<std::size_t>(area.width) * static_cast<std::size_t>(area.height);
    NearPicture out{std::vector<float>(size, 0.0f), std::vector<std::uint8_t>(size, std::uint8_t{0}), area, static_cast<double>(mesh.front_w)};
    std::vector<float> order(size, 0.0f);
    for (std::size_t i = 0; i < mesh.pieces.size(); ++i) {
        const bool band = (mesh.pieces[i].kind & expand::kSoft) != 0u;
        for (unsigned k = 0; k < expand::kVerticesPerPiece; k += 3) {
            std::array<double, 3> px{}, py{}, z{}, in{};
            for (unsigned c = 0; c < 3; ++c) {
                const expand::SpaceCorner v = space_corner(mesh, style, i, k + c, band ? expand::kCoverBand : 0.0f);
                const double w = static_cast<double>(v.w) + mesh.base_w;
                px[c] = v.x / w - area.left;
                py[c] = v.y / w - area.top;
                z[c] = expand::kCoverShare * mesh.front_w / w;
                in[c] = band ? (v.edge * 2.0 - 1.0) * expand::kCoverBand : expand::kCoverBand;
                CHECK(z[c] > 0.0);
                CHECK(z[c] < 0.4999);
            }
            const double all = (px[1] - px[0]) * (py[2] - py[0]) - (py[1] - py[0]) * (px[2] - px[0]);
            if (std::abs(all) < 1e-9) continue;
            const auto [x0, x1] = std::minmax({px[0], px[1], px[2]});
            const auto [y0, y1] = std::minmax({py[0], py[1], py[2]});
            for (int j = std::max(0, static_cast<int>(y0) - 1); j < std::min(area.height, static_cast<int>(y1) + 2); ++j) {
                for (int n = std::max(0, static_cast<int>(x0) - 1); n < std::min(area.width, static_cast<int>(x1) + 2); ++n) {
                    const double x = n + 0.5, y = j + 0.5;
                    const double a = ((px[1] - x) * (py[2] - y) - (py[1] - y) * (px[2] - x)) / all, b = ((px[2] - x) * (py[0] - y) - (py[2] - y) * (px[0] - x)) / all, c = 1.0 - a - b;
                    if (a < 0.0 || b < 0.0 || c < 0.0) continue;
                    const std::size_t at = static_cast<std::size_t>(j) * static_cast<std::size_t>(area.width) + static_cast<std::size_t>(n);
                    const auto near_by = static_cast<float>(a * z[0] + b * z[1] + c * z[2]);
                    const float share = expand::cover_share(static_cast<float>(a * in[0] + b * in[1] + c * in[2]));
                    const float value = expand::cover_value(near_by, share, expand::cover_share(opaque ? -0.48f : 0.0f)), rank = expand::cover_order(value, near_by, share);
                    if (rank <= order[at]) continue;
                    order[at] = rank;
                    out.value[at] = value;
                    out.share[at] = static_cast<std::uint8_t>(std::lround(share * 255.0f));
                }
            }
        }
    }
    return out;
}

int covered(const SpaceGrid& g) { return static_cast<int>(std::count_if(g.copy.begin(), g.copy.end(), [](int c) { return c >= 0; })); }

}  // namespace

TEST_CASE("本体の行列から、画面の場所と、その逆が分かる") {
    // 12/23 に実機で読んだ行列 (1920x1080。カメラ X301.83 Y-490.5 Z-846.69、目標は原点)
    const float m[4][4] = {{1.00473f, 0, 0.35817f, 0}, {-0.305004f, -1.66459f, 0.855595f, 5.787e-05f}, {0, 0, 0, 51.2f}, {-0.294756f, 0.479004f, 0.826846f, 1024}};
    const auto view = view_from_matrix(m, 1920, 1080);
    REQUIRE(view);
    CHECK(view->near_w == doctest::Approx(51.2));
    CHECK(view->zoom == doctest::Approx(1024).epsilon(1e-3));
    CHECK(view->x.at({0, 0, 0}) / view->w.at({0, 0, 0}) == doctest::Approx(960));
    CHECK(view->y.at({0, 0, 0}) / view->w.at({0, 0, 0}) == doctest::Approx(540));
    for (const Vec3 p : {Vec3{100, -50, 30}, Vec3{-300, 200, -400}, Vec3{0, 0, 900}}) {
        const double w = view->w.at(p);
        const Vec3 q = view->place(view->x.at(p) / w, view->y.at(p) / w, w);
        CHECK(norm(q - p) < 1e-3);
    }
    float broken[4][4] = {};
    CHECK_FALSE(view_from_matrix(broken, 1920, 1080));
    broken[0][0] = NAN;
    CHECK_FALSE(view_from_matrix(broken, 1920, 1080));
}

TEST_CASE("動かす計算と、その逆") {
    const Move3 m = Move3::make({30, -40, 50}, 20, 35, -70, 1.5), back = m.inverse();
    for (const Vec3 p : {Vec3{1, 2, 3}, Vec3{-100, 40, 7}}) {
        CHECK(norm(back.at(m.at(p)) - p) < 1e-9);
        CHECK(norm((back * m).at(p) - p) < 1e-9);
    }
    // Z 軸の回転は、正で時計回り (y が下)
    const Vec3 q = Move3::make({}, 0, 0, 90, 1).at({1, 0, 0});
    CHECK(q.x == doctest::Approx(0));
    CHECK(q.y == doctest::Approx(1));
}

TEST_CASE("正面から見た平らな線は、今までの線と同じ形になる") {
    const Path star{{make_shape({ShapeKind::Star, 300, 260})}};
    for (const Pen pen : {Pen::Round, Pen::Flat}) {
        for (const Join join : {Join::Round, Join::Miter, Join::Bevel}) {
            StrokeStyle style;
            style.width = 24;
            style.pen = pen;
            style.join = join;
            std::vector<FlatContour> lines = flatten(star, 0.05, 12);
            add_sides(lines);
            const StrokeMesh flat = build_mesh(lines, style, 0.05);
            const Grid truth = cover(flat, style, 1.3f);
            for (const Facing facing : {Facing::Plane, Facing::Camera, Facing::Ribbon}) {
                SpaceLook look;
                look.facing = facing;
                const SpaceMesh mesh = mesh_of(lines, {Move3{}}, View{}, style, look, Overlap::Line);
                const SpaceGrid g = paint(mesh, style, 1.0f);
                int wrong = 0;
                for (int j = 0; j < truth.height; ++j) {
                    for (int i = 0; i < truth.width; ++i) {
                        const int n = static_cast<int>((truth.x(i) - g.left) / g.step), k = static_cast<int>((truth.y(j) - g.top) / g.step);
                        const bool hit = n >= 0 && k >= 0 && n < g.width && k < g.height && g.copy[g.index(n, k)] >= 0;
                        if (hit == truth.at(i, j)) continue;
                        // 縁の近く (点の並びのずれの分) は比べない
                        int same = 0;
                        for (int b = -1; b <= 1; ++b) {
                            for (int a = -1; a <= 1; ++a) {
                                const int ii = i + a, jj = j + b;
                                if (ii >= 0 && jj >= 0 && ii < truth.width && jj < truth.height && truth.at(ii, jj) == hit) ++same;
                            }
                        }
                        wrong += same == 0 ? 1 : 0;
                    }
                }
                CAPTURE(static_cast<int>(facing));
                CAPTURE(static_cast<int>(join));
                CHECK(wrong == 0);
                CHECK(covered(g) > 1000);
            }
        }
    }
}

TEST_CASE("傾けた面の線は、面の上の線を遠近をつけて見た形になる") {
    const Path eight{{make_shape({ShapeKind::Infinity, 500, 260})}};
    StrokeStyle style;
    style.width = 30;
    const std::vector<FlatContour> lines = flatten(eight, 0.02, 15);
    const Circles truth(eight, 30, 150);
    for (const double yaw : {0.0, 50.0, -75.0, 87.0}) {
        const View view = orbit(yaw, 20);
        const SpaceMesh mesh = mesh_of(lines, {Move3{}}, view, style, {}, Overlap::Line);
        const SpaceGrid g = paint(mesh, style, yaw > 80 ? 1.0f : 2.0f);
        int wrong = 0, inside = 0;
        for (int j = 0; j < g.height; ++j) {
            for (int i = 0; i < g.width; ++i) {
                // 画素から見える、z = 0 の面の上の点
                const double x = g.x(i), y = g.y(j);
                const auto side = [&](const Row& r, double k, double Row::*v) { return r.*v - k * (view.w.*v); };
                const double a = side(view.x, x, &Row::x), b = side(view.x, x, &Row::y), c = -side(view.x, x, &Row::k);
                const double d = side(view.y, y, &Row::x), e = side(view.y, y, &Row::y), f = -side(view.y, y, &Row::k);
                const double det = a * e - b * d;
                const Vec3 on{(c * e - b * f) / det, (a * f - c * d) / det, 0};
                const double w = view.w.at(on);
                const bool hit = g.copy[g.index(i, j)] >= 0;
                const double away = w > 0 ? truth(on.x, on.y) : 1e9;
                inside += away < 0 ? 1 : 0;
                // 面の上で 1px ずれたときの、画面のずれの一番大きい値
                const double slack = 0.12 * w / kHostDistance / std::max(std::abs(det) / (std::hypot(a, d) * std::hypot(b, e)), 0.02);
                if (hit && std::abs(away) > slack) CHECK(g.w[g.index(i, j)] == doctest::Approx(w).epsilon(0.002));
                if (std::abs(away) > slack && hit != (away < 0)) ++wrong;
            }
        }
        CAPTURE(yaw);
        CHECK(inside > 300);
        CHECK(wrong <= (yaw > 80 ? 12 : 0));
    }
}

TEST_CASE("面に固定した立体の線は、面と平行な円を動かした跡になる") {
    ShapeParams coil;
    coil.kind = ShapeKind::Helix;
    coil.width = 300;
    coil.height = 260;
    coil.turns = 1.5f;
    const std::vector<FlatContour> lines = flatten({make_shape(coil)}, 0.02, 15), dots = flatten({make_shape(coil)}, 0.0002, 15);
    StrokeStyle style;
    style.width = 30;
    for (const auto& [yaw, pitch] : {std::pair{0.0, 0.0}, std::pair{35.0, 25.0}, std::pair{84.0, 10.0}, std::pair{150.0, -30.0}, std::pair{0.0, 90.0}}) {
        const View view = orbit(yaw, pitch);
        const SpaceMesh mesh = mesh_of(lines, {Move3{}}, view, style, {}, Overlap::Line);
        const float step = 2.0f;
        const SpaceGrid g = paint(mesh, style, step);
        // 正解 = 円の縁からの、一番内側の距離 (負なら中)。画面の px に直すための倍率も残す。面が真横に見える所は、少しゆるくする
        std::vector<double> best(g.copy.size(), 1e9), slack(g.copy.size(), 0.0);
        for (std::size_t i = 0; i < dots[0].points.size(); ++i) {
            const Vec3 p = dots[0].points[i].p;
            const double w = view.w.at(p), px = view.x.at(p) / w, py = view.y.at(p) / w, reach = 15 * view.zoom / w * 1.1 + 3;
            const double a = (view.x.x - px * view.w.x) / w, b = (view.x.y - px * view.w.y) / w, c = (view.y.x - py * view.w.x) / w, d = (view.y.y - py * view.w.y) / w, det = a * d - b * c;
            if (std::abs(det) < 1e-9) continue;
            for (int y = std::max(0, static_cast<int>((py - reach - g.top) / step)); y < std::min(g.height, static_cast<int>((py + reach - g.top) / step) + 1); ++y) {
                for (int x = std::max(0, static_cast<int>((px - reach - g.left) / step)); x < std::min(g.width, static_cast<int>((px + reach - g.left) / step) + 1); ++x) {
                    // 視線が、円のある面に当たる所
                    const Vec3 from = view.place(g.x(x), g.y(y), 1.0), to = view.place(g.x(x), g.y(y), 2.0);
                    const double t = (p.z - from.z) / (to.z - from.z), away = std::hypot(from.x + (to.x - from.x) * t - p.x, from.y + (to.y - from.y) * t - p.y) - 15.0;
                    const std::size_t at = g.index(x, y);
                    if (away >= best[at]) continue;
                    best[at] = away;
                    slack[at] = (yaw == 84.0 ? 0.4 : 0.2) * std::max(std::hypot(a, c), std::hypot(b, d)) / std::abs(det);
                }
            }
        }
        int wrong = 0, inside = 0;
        for (std::size_t i = 0; i < best.size(); ++i) {
            inside += best[i] < 0.0 ? 1 : 0;
            if (std::abs(best[i]) > slack[i] && (best[i] < 0.0) != (g.copy[i] >= 0)) ++wrong;
        }
        CAPTURE(yaw);
        CHECK(inside > 1000);
        // 真上から見ると、原点の高さの円は線分にしか見えないので、正解が粗すぎる。通った所が切れていないことだけを見る
        if (pitch < 90.0) {
            CHECK(wrong <= (yaw == 84.0 ? 10 : 0));
            continue;
        }
        int gaps = 0;
        for (const FlatPoint& p : dots[0].points) {
            const double w = view.w.at(p.p);
            const int x = static_cast<int>((view.x.at(p.p) / w - g.left) / step), y = static_cast<int>((view.y.at(p.p) / w - g.top) / step);
            gaps += g.copy[g.index(x, y)] < 0 ? 1 : 0;
        }
        CHECK(gaps == 0);
        // 真横に見える所でも、薄くならない
        for (const expand::Node& n : mesh.nodes) CHECK(n.strength > 0.99f);
    }
}

TEST_CASE("カメラに向ける線は、球を並べた形になる") {
    // 奥から手前へ来る線
    const Path path{{{{pt(-200, 60, 500), pt(-40, -80, 100), pt(120, 40, -500)}, false}}};
    StrokeStyle style;
    style.width = 40;
    const std::vector<FlatContour> lines = flatten(path, 0.02, 20);
    SpaceLook look;
    look.facing = Facing::Camera;
    for (const double yaw : {0.0, 60.0, 150.0}) {
        const View view = orbit(yaw, -25);
        const SpaceMesh mesh = mesh_of(lines, {Move3{}}, view, style, look, Overlap::Line);
        Circles truth(Path{}, 0);
        const auto& pts = path[0].points;
        for (std::size_t s = 0; s + 1 < pts.size(); ++s) {
            for (int k = 0; k <= 300; ++k) {
                const Vec3 p = position(pts[s]) + (position(pts[s + 1]) - position(pts[s])) * (k / 300.0);
                const double w = view.w.at(p);
                truth.list.push_back({view.x.at(p) / w, view.y.at(p) / w, 20.0 * view.zoom / w});
            }
        }
        const SpaceGrid g = paint(mesh, style, 2.0f);
        int wrong = 0;
        for (int j = 0; j < g.height; ++j) {
            for (int i = 0; i < g.width; ++i) {
                const double away = truth(g.x(i), g.y(j));
                if (std::abs(away) > 0.15 && (g.copy[g.index(i, j)] >= 0) != (away < 0)) ++wrong;
            }
        }
        CAPTURE(yaw);
        CHECK(wrong == 0);
    }
}

TEST_CASE("突き抜けて交わるコピーは、画素ごとに手前のものが出る") {
    // 輪を縦の軸で 7 つに回した、球の形
    const std::vector<FlatContour> ring = flatten({make_shape({ShapeKind::Circle, 360, 360})}, 0.02, 12);
    StrokeStyle style;
    style.width = 24;
    style.pen = Pen::Flat;
    std::vector<Move3> copies;
    for (int i = 0; i < 7; ++i) copies.push_back(Move3::make({}, 0, i * 180.0 / 7, 0, 1));
    const View view = orbit(13, -30);
    for (const Overlap overlap : {Overlap::Solid, Overlap::Layers}) {
        const SpaceMesh mesh = mesh_of(ring, copies, view, style, {}, overlap, 24);
        const SpaceGrid g = paint(mesh, style, 1.0f);
        int wrong = 0, all = 0;
        for (int j = 0; j < g.height; ++j) {
            for (int i = 0; i < g.width; ++i) {
                double best = 1e30, second = 1e30;
                int which = -1;
                bool edge = false;
                for (int c = 0; c < 7; ++c) {
                    const View v = view.moved(copies[static_cast<std::size_t>(c)]);
                    const double x = g.x(i), y = g.y(j);
                    const double a = v.x.x - x * v.w.x, b = v.x.y - x * v.w.y, p = -(v.x.k - x * v.w.k), d = v.y.x - y * v.w.x, e = v.y.y - y * v.w.y, q = -(v.y.k - y * v.w.k);
                    const double det = a * e - b * d;
                    const Vec3 on{(p * e - b * q) / det, (a * q - p * d) / det, 0};
                    const double r = std::hypot(on.x, on.y) - 180, w = v.w.at(on), slack = 0.5 * std::max(1.0, 700.0 * 700.0 / std::max(std::abs(det), 1.0));
                    edge = edge || std::abs(std::abs(r) - 12) < slack;
                    if (std::abs(r) > 12) continue;
                    if (w < best) {
                        second = best;
                        best = w;
                        which = c;
                    } else {
                        second = std::min(second, w);
                    }
                }
                if (edge) continue;
                ++all;
                if (g.copy[g.index(i, j)] == which) continue;
                // 並べ替えるまとまりの長さより近い所は、半透明のコピーでは順番が入れ替わってよい
                if (overlap == Overlap::Layers && second - best < 30) continue;
                if (second - best < 0.5) continue;
                ++wrong;
            }
        }
        CAPTURE(static_cast<int>(overlap));
        CHECK(all > 50000);
        CHECK(wrong == 0);
    }
}

TEST_CASE("1 本の線の中でも、手前の部分が手前に出る") {
    // 縦の軸のらせん
    Path helix(1);
    for (int i = 0; i <= 240; ++i) {
        const double a = i * std::numbers::pi / 40.0;
        helix[0].points.push_back(pt(static_cast<float>(150 * std::sin(a)), static_cast<float>(i - 120), static_cast<float>(-150 * std::cos(a))));
    }
    const std::vector<FlatContour> lines = flatten(helix, 0.05, 20);
    StrokeStyle style;
    style.width = 40;
    SpaceLook look;
    look.facing = Facing::Camera;
    const View view;
    const SpaceMesh mesh = mesh_of(lines, {Move3{}}, view, style, look, Overlap::Line);
    const SpaceGrid g = paint(mesh, style, 2.0f);
    // 真ん中の列では、手前の側 (z = -150) だけが見える
    int checked = 0;
    for (int j = 0; j < g.height; ++j) {
        const int i = static_cast<int>((0.0f - g.left) / g.step);
        if (g.copy[g.index(i, j)] < 0 || g.times[g.index(i, j)] < 2) continue;
        ++checked;
        CHECK(g.w[g.index(i, j)] < 1024.0);
    }
    CHECK(checked > 10);
}

TEST_CASE("同じ面の上のコピーは、後のコピーが上に重なる") {
    const std::vector<FlatContour> ring = flatten({make_shape({ShapeKind::Circle, 200, 200})}, 0.05, 20);
    StrokeStyle style;
    style.width = 40;
    std::vector<Move3> copies;
    for (int i = 0; i < 5; ++i) copies.push_back(Move3::make({i * 25.0, i * 10.0, 0}, 0, 0, 0, 1));
    for (const Overlap overlap : {Overlap::Solid, Overlap::Layers}) {
        const View view = orbit(55, 30);
        const SpaceMesh mesh = mesh_of(ring, copies, view, style, {}, overlap, 24);
        const SpaceGrid g = paint(mesh, style, 1.0f);
        int wrong = 0, seen = 0;
        for (int j = 0; j < g.height; ++j) {
            for (int i = 0; i < g.width; ++i) {
                const double x = g.x(i), y = g.y(j);
                const double a = view.x.x - x * view.w.x, b = view.x.y - x * view.w.y, p = -(view.x.k - x * view.w.k);
                const double d = view.y.x - y * view.w.x, e = view.y.y - y * view.w.y, q = -(view.y.k - y * view.w.k), det = a * e - b * d;
                const double u = (p * e - b * q) / det, v = (a * q - p * d) / det;
                int top = -1;
                bool edge = false;
                for (int c = 0; c < 5; ++c) {
                    const double r = std::hypot(u - c * 25.0, v - c * 10.0) - 100;
                    edge = edge || std::abs(std::abs(r) - 20) < 1.5;
                    if (std::abs(r) < 20) top = c;
                }
                if (edge) continue;
                seen += top >= 0 ? 1 : 0;
                wrong += g.copy[g.index(i, j)] != top ? 1 : 0;
            }
        }
        CAPTURE(static_cast<int>(overlap));
        CHECK(seen > 5000);
        CHECK(wrong == 0);
    }
}

TEST_CASE("カメラの手前と、フェードで見えない所は切り取る") {
    const std::vector<FlatContour> line = flatten({{{pt(0, 50, -2000), pt(0, 50, 3000)}, false}}, 0.05, 10);
    SpaceLook look;
    look.half = 10;
    std::vector<SpaceLine> seen = project(line, View{}, look);
    REQUIRE(seen.size() == 1);
    CHECK(seen[0].cut_start);
    CHECK_FALSE(seen[0].cut_end);
    CHECK(seen[0].spots.front().w == doctest::Approx(kHostNear).epsilon(0.01));
    CHECK(seen[0].spots.back().w == doctest::Approx(4024));

    look.fade_near = {0, 500};
    look.fade_far = {2000, 1000};
    seen = project(line, View{}, look);
    REQUIRE(seen.size() == 1);
    CHECK(seen[0].cut_end);
    REQUIRE(seen[0].spots.size() == 4);
    const std::array<double, 4> w{kHostNear, 500, 1000, 2000}, fade{0, 1, 1, 0};
    for (std::size_t i = 0; i < 4; ++i) {
        CHECK(seen[0].spots[i].w == doctest::Approx(w[i]).epsilon(0.01));
        CHECK(seen[0].line.points[i].fade == doctest::Approx(fade[i]).epsilon(0.001));
    }

    // 閉じた線の手前だけが隠れると、開いた線になる
    Path ring{make_shape({ShapeKind::Circle, 3000, 3000})};
    const View side = orbit(90, 0);
    look.fade_near = look.fade_far = {};
    seen = project(flatten(ring, 0.05, 10), side, look);
    REQUIRE(seen.size() == 1);
    CHECK_FALSE(seen[0].line.closed);
    CHECK(seen[0].cut_start);
    CHECK(seen[0].cut_end);
    // 全部がカメラの後ろ
    CHECK(project(flatten({{{pt(0, 0, -3000), pt(9, 0, -2000)}, false}}, 0.05, 10), View{}, look).empty());
}

TEST_CASE("ねじれる帯は、線に沿って回る") {
    // まっすぐな線を、始めから終わりまでに 180 度ねじる。真ん中で真横を向いて、細く見える
    Ribbon ribbon{true, 0, 180};
    ribbon.solid = true;
    std::vector<FlatContour> lines = flatten({{{pt(-300, 0, 0), pt(300, 0, 0)}, false}}, 0.05, 40, ribbon);
    add_sides(lines);
    StrokeStyle style;
    style.width = 80;
    style.pen = Pen::Flat;
    style.start = style.end = Cap::Butt;
    SpaceLook look;
    look.facing = Facing::Ribbon;
    const SpaceMesh mesh = mesh_of(lines, {Move3{}}, View{}, style, look, Overlap::Line);
    const SpaceGrid g = paint(mesh, style, 1.0f);
    const auto height_at = [&](double x) {
        int n = 0;
        const int i = static_cast<int>((x - g.left) / g.step);
        for (int j = 0; j < g.height; ++j) n += g.copy[g.index(i, j)] >= 0 ? 1 : 0;
        return n;
    };
    for (const double x : {-290.0, -150.0, -60.0, 60.0, 150.0, 290.0}) {
        const double expected = 80 * std::abs(std::cos((x + 300) / 600 * std::numbers::pi));
        CAPTURE(x);
        CHECK(std::abs(height_at(x) - expected) <= 3.0);
    }
    CHECK(height_at(0) <= 3);
    // 閉じた輪の横の向きは、閉じ目でつながる
    Path knot(1);
    for (int i = 0; i < 60; ++i) {
        const double a = i * std::numbers::pi / 30.0;
        knot[0].points.push_back(pt(static_cast<float>((200 + 60 * std::cos(3 * a)) * std::cos(2 * a)), static_cast<float>((200 + 60 * std::cos(3 * a)) * std::sin(2 * a)),
                                    static_cast<float>(60 * std::sin(3 * a))));
    }
    knot[0].closed = true;
    lines = flatten(knot, 0.05, 20);
    add_sides(lines);
    CHECK(norm(lines[0].points.front().side - lines[0].points.back().side) < 1e-6);
    for (const FlatPoint& p : lines[0].points) CHECK(norm(p.side) == doctest::Approx(1));
}

TEST_CASE("真横から見た面の線は、薄くなって消える") {
    const std::vector<FlatContour> line = flatten({{{pt(0, -200, 0), pt(0, 200, 0)}, false}}, 0.05, 10);
    StrokeStyle style;
    style.width = 20;
    float before = 2;
    for (const double yaw : {80.0, 88.0, 89.5, 89.95}) {
        const SpaceMesh mesh = mesh_of(line, {Move3{}}, orbit(yaw, 0), style, {}, Overlap::Line);
        REQUIRE_FALSE(mesh.nodes.empty());
        const float strength = mesh.nodes.front().strength;
        CAPTURE(yaw);
        CHECK(strength == doctest::Approx(std::min(20.0 * std::cos(yaw * std::numbers::pi / 180.0), 1.0)).epsilon(0.02));
        CHECK(strength <= before);
        before = strength;
        CHECK(mesh.bounds.right - mesh.bounds.left < 12);
    }
}

TEST_CASE("画面の基準の色は、線の幅の中でも変わる") {
    const std::vector<FlatContour> line = flatten({{{pt(0, -200, 100), pt(0, 200, 100)}, false}}, 0.05, 50);
    SpaceLook look;
    look.half = 50;
    look.axis = ColorAxis::X;
    look.color = {1.0 / 200, 0, 0, 0.5};
    for (const Facing facing : {Facing::Plane, Facing::Camera}) {
        look.facing = facing;
        const std::vector<SpaceLine> seen = project(line, View{}, look);
        REQUIRE(seen.size() == 1);
        const SpaceSpot& s = seen[0].spots[0];
        const double unit = facing == Facing::Camera ? s.w / kHostDistance : 1.0;  // 平らな座標の 1px の、オブジェクトでの長さ
        CHECK(seen[0].line.points[0].at_in == doctest::Approx(0.5));
        CHECK(s.color_x == doctest::Approx(unit / 200));
        CHECK(s.color_y == doctest::Approx(0).epsilon(1e-9));
    }
}

TEST_CASE("画面の外の線を作らなくても、画面の中は変わらない") {
    ShapeParams helix{ShapeKind::Helix, 900, 1200};
    helix.turns = 5;
    const std::vector<std::vector<FlatContour>> shapes{flatten({make_shape({ShapeKind::Star, 1500, 1500, 5, 0, 45})}, 0.02, 12), flatten({make_shape(helix)}, 0.02, 12)};
    StrokeStyle style;
    style.width = 24;
    style.join = Join::Miter;
    const Bounds screen{100, 60, 700, 500};
    const View view = orbit(35, -20).shifted(480, 270);
    for (const std::vector<FlatContour>& lines : shapes) {
        for (const Facing facing : {Facing::Plane, Facing::Camera, Facing::Ribbon}) {
            SpaceLook look;
            look.facing = facing;
            SpaceMesh all = mesh_of(lines, {Move3{}}, view, style, look, Overlap::Line);
            look.screen = screen;
            look.reach = 6;
            SpaceMesh cut = mesh_of(lines, {Move3{}}, view, style, look, Overlap::Line);
            CAPTURE(static_cast<int>(facing));
            CHECK(cut.pieces.size() < all.pieces.size() * 3 / 4);
            all.bounds = cut.bounds = screen;
            const SpaceGrid a = paint(all, style, 1.0f), b = paint(cut, style, 1.0f);
            int seen = 0, wrong = 0;
            for (std::size_t i = 0; i < a.copy.size(); ++i) {
                seen += a.copy[i] >= 0 ? 1 : 0;
                wrong += a.copy[i] != b.copy[i] || std::abs(a.w[i] - b.w[i]) > 0.05 ? 1 : 0;
            }
            CHECK(seen > 2000);
            CHECK(wrong == 0);
        }
    }
}

TEST_CASE("閉じた線の一部が隠れても、つなぎ目の色の位置は変わらない") {
    const std::vector<FlatContour> ring = lay_out(flatten({make_shape({ShapeKind::Circle, 1000, 1000})}, 0.05, 12), Layout{}, 12, 0.05);
    REQUIRE(ring.size() == 1);
    REQUIRE(ring[0].closed);
    const View view = orbit(35, -20).shifted(480, 270);
    SpaceLook all, off_screen, faded;
    off_screen.half = 12;
    off_screen.screen = {0, -500, 960, 500};  // 下が画面の外
    off_screen.reach = 3;
    faded.fade_near = {view.w.k - 50, view.w.k};
    for (const Facing facing : {Facing::Plane, Facing::Camera, Facing::Ribbon}) {
        for (SpaceLook* look : {&all, &off_screen, &faded}) {
            look->facing = facing;
            const std::vector<SpaceLine> lines = project(ring, view, *look);
            CAPTURE(static_cast<int>(facing));
            REQUIRE(!lines.empty());
            CHECK(lines[0].line.closed == (look == &all));
            for (const SpaceLine& line : lines) {
                const std::vector<FlatPoint>& p = line.line.points;
                for (std::size_t i = 1; i < p.size(); ++i) {
                    CHECK(p[i].at_in > p[i - 1].at_out);  // 線に沿って増えるだけ
                    CHECK(p[i].at_in - p[i - 1].at_out < 0.05);
                }
            }
        }
    }
}

TEST_CASE("本体に渡す板は、線の全部を 1 回ずつ覆い、奥行きが線と合う") {
    const std::vector<FlatContour> ring = flatten({make_shape({ShapeKind::Star, 420, 420, 5, 0, 45})}, 0.02, 12);
    StrokeStyle style;
    style.width = 24;
    style.join = Join::Miter;
    std::vector<Move3> copies;
    for (int i = 0; i < 4; ++i) copies.push_back(Move3::make({i * 40.0, 0, i * 150.0}, 0, i * 25.0, 0, 1));
    const View view = orbit(35, -20).shifted(480, 270);
    for (const auto& [everywhere, opaque] : {std::pair{false, false}, std::pair{true, false}, std::pair{false, true}, std::pair{true, true}}) {
        for (const Facing facing : {Facing::Plane, Facing::Camera}) {
            SpaceLook look;
            look.facing = facing;
            const SpaceMesh mesh = mesh_of(ring, copies, view, style, look, Overlap::Solid);
            const ScreenArea area{static_cast<int>(std::floor(mesh.bounds.left)) - 3, static_cast<int>(std::floor(mesh.bounds.top)) - 3,
                                  static_cast<int>(mesh.bounds.right - mesh.bounds.left) + 8, static_cast<int>(mesh.bounds.bottom - mesh.bounds.top) + 8};
            std::vector<HostVertex> board;
            CoverRoom room;
            const NearPicture near_by = near_picture(mesh, style, area, opaque);
            const DepthPicture depth_of = near_by.get(opaque);
            cover_picture(board, room, depth_of, view, area, everywhere);
            REQUIRE(board.size() % 3 == 0);
            // スレッドで分けても、同じ板になる (静止画がちらつかないように)
            std::vector<HostVertex> shared;
            cover_picture(shared, room, depth_of, view, area, everywhere, 4);
            CHECK(std::equal(board.begin(), board.end(), shared.begin(), shared.end(), [](const HostVertex& a, const HostVertex& b) {
                return a.x == b.x && a.y == b.y && a.z == b.z && a.u == b.u && a.v == b.v && a.a == b.a;
            }));
            CHECK(board.size() < 60000);
            const std::size_t size = static_cast<std::size_t>(area.width) * static_cast<std::size_t>(area.height);
            std::vector<int> times(size, 0);
            std::vector<double> depth(size, 0.0), left(size, 1.0);  // left = 板を通して見える、後ろの物の割合
            double slide = 0.0;
            int split = 0, mixed = 0;
            for (std::size_t t = 0; t < board.size(); t += 3) {
                std::array<double, 3> px{}, py{}, w{};
                for (std::size_t k = 0; k < 3; ++k) {
                    const Vec3 p{board[t + k].x, board[t + k].y, board[t + k].z};
                    w[k] = view.w.at(p);
                    px[k] = view.x.at(p) / w[k] - area.left;
                    py[k] = view.y.at(p) / w[k] - area.top;
                }
                const double all = (px[1] - px[0]) * (py[2] - py[0]) - (py[1] - py[0]) * (px[2] - px[0]);
                REQUIRE(std::abs(all) > 0.5);
                for (int j = static_cast<int>(std::floor(std::min({py[0], py[1], py[2]}))); j <= std::max({py[0], py[1], py[2]}); ++j) {
                    for (int i = static_cast<int>(std::floor(std::min({px[0], px[1], px[2]}))); i <= std::max({px[0], px[1], px[2]}); ++i) {
                        if (i < 0 || j < 0 || i >= area.width || j >= area.height) continue;
                        const double x = i + 0.5, y = j + 0.5 + 1e-7;  // 対角線の上の点を、片方だけに入れる
                        const double a = ((px[1] - x) * (py[2] - y) - (py[1] - y) * (px[2] - x)) / all, b = ((px[2] - x) * (py[0] - y) - (py[2] - y) * (px[0] - x)) / all;
                        const double c = 1.0 - a - b;
                        if (a <= 0.0 || b <= 0.0 || c <= 0.0) continue;
                        const std::size_t at = static_cast<std::size_t>(j) * static_cast<std::size_t>(area.width) + static_cast<std::size_t>(i);
                        ++times[at];
                        const double inv = a / w[0] + b / w[1] + c / w[2];
                        const double share = a * board[t].a + b * board[t + 1].a + c * board[t + 2].a;
                        left[at] *= 1.0 - share;
                        if (share >= 0.5) depth[at] = 1.0 / inv;  // 手前の線の板は後に描くので、半分より多く覆う画素では、手前の線になる
                        const double u = (a / w[0] * board[t].u + b / w[1] * board[t + 1].u + c / w[2] * board[t + 2].u) / inv * area.width;
                        const double v = (a / w[0] * board[t].v + b / w[1] * board[t + 1].v + c / w[2] * board[t + 2].v) / inv * area.height;
                        slide = std::max({slide, std::abs(u - x - std::round(u - x)), std::abs(v - y - std::round(v - y))});
                        const int from_x = static_cast<int>(std::floor(u)), from_y = static_cast<int>(std::floor(v));
                        if (from_x == i && from_y == j) continue;
                        // となりの画素の色を使うのは、境い目の画素だけ。その画素は、板と同じ線のもの
                        ++split;
                        const std::size_t from = static_cast<std::size_t>(from_y) * static_cast<std::size_t>(area.width) + static_cast<std::size_t>(from_x);
                        const double there = (near_by.value[from] - 0.5) / (expand::kCoverShare * mesh.front_w);
                        mixed += std::abs(from_x - i) > 2 || std::abs(from_y - j) > 2 || (share < 0.999 && near_by.share[from] < 170) || std::abs(there / inv - 1.0) > 0.03 ? 1 : 0;
                    }
                }
            }
            CHECK(slide < 0.45);
            CHECK(*std::max_element(times.begin(), times.end()) == (opaque ? 2 : 1));
            CHECK(mixed <= split / 500);
            CHECK((split > 500) == opaque);
            if (everywhere) CHECK(*std::max_element(left.begin(), left.end()) < 1e-4);
            // 画素の真ん中で比べる
            SpaceMesh snapped = mesh;
            snapped.bounds.left = std::floor(mesh.bounds.left);
            snapped.bounds.top = std::floor(mesh.bounds.top);
            const SpaceGrid g = paint(snapped, style, 1.0f);
            int bare = 0, off = 0, seen = 0;
            for (int j = 0; j < g.height; ++j) {
                for (int i = 0; i < g.width; ++i) {
                    if (g.copy[g.index(i, j)] < 0) continue;
                    const int x = static_cast<int>(std::floor(g.x(i) - area.left)), y = static_cast<int>(std::floor(g.y(j) - area.top));
                    const std::size_t at = static_cast<std::size_t>(y) * static_cast<std::size_t>(area.width) + static_cast<std::size_t>(x);
                    ++seen;
                    bare += left[at] > 1e-4 ? 1 : 0;
                    off += std::abs(depth[at] - g.w[g.index(i, j)]) > (opaque ? 25.0 : 3.0) ? 1 : 0;  // 突き抜けて交わる所のすぐそばでは、境い目とみなさない
                }
            }
            CAPTURE(everywhere);
            CAPTURE(static_cast<int>(facing));
            CHECK(seen > 10000);
            CHECK(bare == 0);
            // 手前の線と奥の線がくっついている所でも、画素ごとに合う
            CHECK(off <= seen / (opaque ? 1000 : 2000));
            MESSAGE("板 ", board.size() / 6, " 枚、境い目 ", split, " (混ざった色 ", mixed, ")、ずれた画素 ", off, " / ", seen);
        }
    }
}

TEST_CASE("らせん: 手前から始まり、同じ太さの筒に巻き付いて上がる") {
    ShapeParams params{ShapeKind::Helix, 300, 400};
    params.turns = 3.25f;
    const Contour c = make_shape(params);
    CHECK_FALSE(c.closed);
    CHECK(c.points.size() == 27);
    CHECK(c.points.front().x == doctest::Approx(0));
    CHECK(c.points.front().z == doctest::Approx(-150));
    CHECK(c.points.front().y == doctest::Approx(200));
    CHECK(c.points.back().y == doctest::Approx(-200));
    const std::vector<FlatContour> flat = flatten({c}, 0.02, 10);
    double before = 1e9;
    for (const FlatPoint& p : flat[0].points) {
        CHECK(std::hypot(p.p.x, p.p.z) == doctest::Approx(150).epsilon(0.001));
        CHECK(p.p.y < before);
        before = p.p.y;
    }
    CHECK(flat[0].points.back().s == doctest::Approx(std::hypot(2 * std::numbers::pi * 150 * 3.25, 400)).epsilon(0.001));
    params.turns = 1000;
    CHECK(make_shape(params).points.size() <= kMaxPathPoints);
    params.turns = NAN;
    CHECK(make_shape(params).points.size() == 2);
}

TEST_CASE("リピーター: 奥行きと、X 軸・Y 軸の回転も 1 本ごとに増える") {
    Repeater r;
    r.count = 4;
    r.z = 100;
    r.rotation_y = 30;
    r.growth = 2;
    const std::vector<CopyPlace> places = place_copies(r);  // 元の線が最後
    REQUIRE(places.size() == 4);
    CHECK(places[3].z == 0);
    CHECK(places[2].z == doctest::Approx(100));
    CHECK(places[1].z == doctest::Approx(300));
    CHECK(places[2].angle_y == doctest::Approx(30 * std::numbers::pi / 180));
    const Vec3 p = copy_move(places[2]).at({100, 0, 0});  // Y 軸の回転は、右のものが手前へ来る
    CHECK(p.x == doctest::Approx(100 * std::cos(std::numbers::pi / 6)));
    CHECK(p.z == doctest::Approx(100 - 50));
}

TEST_CASE("平行にずらした立体の線の向きは、奥行きの傾きに合う") {
    const Path path{{{pt(0, 0, 0), pt(100, 0, 100), pt(200, 0, 100)}, false}};
    const std::vector<FlatContour> lines = flatten(path, 0.05, 10);
    const std::vector<FlatContour> moved = ParallelLines(lines, Join::Miter, 4, 0.05).at(20);
    REQUIRE(moved.size() == 1);
    const std::vector<FlatPoint>& pts = moved[0].points;
    REQUIRE(pts.size() == 3);
    CHECK(pts[0].out.z == doctest::Approx(std::sqrt(0.5)));
    CHECK(pts[2].in.z == doctest::Approx(0));
    CHECK(pts[2].s == doctest::Approx(std::sqrt(2.0) * 100 + 100));
}
