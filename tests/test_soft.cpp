// 描き方「やわらか」(docs/s7-soft-deform.md)
#include <doctest.h>

#include <random>

#include "mesh_probe.hpp"
#include "soft_probe.hpp"
#include "stroke/layout.hpp"
#include "stroke/path.hpp"
#include "stroke/repeater.hpp"
#include "stroke/shapes.hpp"

using namespace stroke;
using namespace stroke::test;

namespace {

constexpr double kTolerance = 0.02;
constexpr int kWide = 420, kHigh = 320;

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

StrokeMesh soft_mesh(const Path& path, float width, float blur = 1) {
    StrokeStyle style;
    style.width = width;
    style.soft = true;
    style.soft_blur = blur;
    return build_mesh(flatten(path, kTolerance, width * 0.5), style, kTolerance);
}

// 1 本の線の、正しい濃さ。線の上の 2 か所の組 (soft_both()) のうち、一番濃いもの。line は、とても細かく分けた線
double density_at(const FlatContour& line, double x, double y, double r, double blur) {
    const double edge = 0.6;
    std::vector<expand::SoftStrand> near_by;
    for (std::size_t i = 0; i + 1 < std::max<std::size_t>(line.points.size(), 2); ++i) {
        const Vec3 a = line.points[i].p, b = line.points[std::min(i + 1, line.points.size() - 1)].p;
        const double dx = b.x - a.x, dy = b.y - a.y, n = dx * dx + dy * dy, t = n > 0 ? std::clamp(((x - a.x) * dx + (y - a.y) * dy) / n, 0.0, 1.0) : 0.0;
        const double to_x = a.x + dx * t - x, to_y = a.y + dy * t - y, away = std::hypot(to_x, to_y);
        const double k = std::clamp((r + edge - away) / std::min(r * blur + 2 * edge, r + edge), 0.0, 1.0), one = 1.0 / std::max(away, 1e-6);
        if (k > 0) near_by.push_back({static_cast<float>(k * k * (3 - 2 * k)), 1.0f, 1.0f, {static_cast<float>(to_x * one), static_cast<float>(to_y * one)}});
    }
    if (near_by.empty()) return 0.0;
    expand::SoftStrand base = *std::max_element(near_by.begin(), near_by.end(), [](const auto& c, const auto& d) { return c.density < d.density; });
    float most = base.density;
    for (int round = 0; round < 3 && most < 0.999f; ++round) {
        expand::SoftStrand next = base;
        for (const expand::SoftStrand& other : near_by) {
            if (const float both = expand::soft_both(base, other); both > most) most = both, next = other;
        }
        base = next;
    }
    return static_cast<double>(most);
}

// 何本かの線 (破線の粒など) を、1 本ずつ正しい濃さで塗って、初めから順に重ねた絵と比べる。truth は、lines を細かく分けたもの
void check_picture(const SoftPicture& seen, const std::vector<FlatContour>& truth, float width, float blur, float center, double slack) {
    const double r = std::max(width * 0.5, 0.5), strength = std::min(static_cast<double>(width), 1.0);
    double worst = 0.0;
    int at_x = 0, at_y = 0;
    for (int y = 0; y < kHigh; ++y) {
        for (int x = y % 3; x < kWide; x += 3) {
            double want = 0.0;
            for (const FlatContour& line : truth) want += (1.0 - want) * static_cast<double>(center) * strength * density_at(line, x + 0.5 - kWide * 0.5, y + 0.5 - kHigh * 0.5, r, static_cast<double>(blur));
            const double off = std::abs(seen.at(x, y) - want);
            if (off <= worst) continue;
            worst = off;
            at_x = x;
            at_y = y;
        }
    }
    CAPTURE(at_x);
    CAPTURE(at_y);
    CAPTURE(blur);
    CAPTURE(width);
    CHECK(worst < slack);
}

// 継ぎ目も、すき間も、濃い所も、角の折れ目の筋も出ない
void check_even(const char* name, const Path& path, float width, float blur, float center, double slack = 0.02) {
    INFO(name);
    check_picture(draw_soft(soft_mesh(path, width, blur), kWide, kHigh, center, blur), flatten(path, 0.01, width * 0.5), width, blur, center, slack);
}

void check_layers(const char* name, const std::vector<FlatContour>& lines, float width, float blur, float center, double slack = 0.02) {
    INFO(name);
    StrokeStyle style;
    style.width = width;
    style.soft = true;
    style.soft_blur = blur;
    check_picture(draw_soft(build_mesh(lines, style, kTolerance), kWide, kHigh, center, blur), lines, width, blur, center, slack);
}

const Path kWave{{{pt(-160, 60, 0, 0, 120, -260), pt(160, -40, -120, 260)}, false}};
const Path kCorner{{{pt(-120, 100), pt(0, -100), pt(120, 100)}, false}};

}  // namespace

TEST_CASE("やわらか: 曲線・角・点・閉じた線が、むらなく描ける") {
    for (const float blur : {0.0f, 0.5f, 1.0f}) {
        check_even("soft_wave", kWave, 40, blur, 0.6f);
        check_even("soft_corner", kCorner, 40, blur, 0.6f);
        check_even("soft_corner_dense", kCorner, 30, blur, 1.0f);
        check_even("soft_circle", {make_shape({ShapeKind::Circle, 200, 200})}, 50, blur, 0.5f);
        check_even("soft_star", {make_shape({ShapeKind::Star, 260, 260})}, 12, blur, 0.5f);
        check_even("soft_dot", {{{pt(10, 5)}, false}}, 60, blur, 0.7f);
        check_even("soft_square", {make_shape({ShapeKind::Rectangle, 200, 160})}, 24, blur, 1.0f);
    }
}

TEST_CASE("やわらか: とがった角のすぐ先で線が終わっても、切れ目が見えない") {
    Layout layout;
    Dash& dash = layout.dash;
    dash.mode = DashMode::Dash;
    dash.length = 40;
    dash.gap = 30;
    for (const float blur : {0.0f, 0.5f, 1.0f}) {
        for (const float width : {16.0f, 30.0f, 48.0f}) {
            for (const double offset : {0.0, 0.25, 0.5, 0.75}) {
                CAPTURE(offset);
                dash.offset = offset;
                check_layers("dashed_star", lay_out(flatten({make_shape({ShapeKind::Star, 250, 250})}, kTolerance, width * 0.5), layout, width * 0.5, kTolerance), width, blur, 1.0f);
            }
            for (const float leg : {2.0f, 8.0f, 20.0f, 40.0f}) {
                CAPTURE(leg);
                check_layers("short_leg", flatten({{{pt(-120, 0), pt(40, 0), pt(40 - leg * 0.8f, leg * 0.6f)}, false}}, kTolerance, width * 0.5), width, blur, 1.0f);
                check_layers("short_middle", flatten({{{pt(-120, 30), pt(0, 30), pt(leg * 0.3f, 30 - leg), pt(120, 20 - leg)}, false}}, kTolerance, width * 0.5), width, blur, 1.0f);
            }
        }
    }
}

TEST_CASE("やわらか: 太さの半分より急に曲がる線も、むらなく描ける") {
    for (const float blur : {0.0f, 1.0f}) {
        check_even("small_circle", {make_shape({ShapeKind::Circle, 50, 50})}, 80, blur, 0.5f);
        check_even("small_star", {make_shape({ShapeKind::Star, 60, 60})}, 70, blur, 0.5f);
        check_even("small_triangle", {{{pt(-20, 15), pt(20, 15), pt(0, -20)}, true}}, 90, blur, 0.5f);
        check_even("hook", {{{pt(-140, 0, 0, 0, 140, 0), pt(0, 0, 30, 0, 0, 0)}, false}}, 60, blur, 0.5f);
        // 閉じ目がなめらかで、角が途中に 1 つだけある線
        check_even("drop", {{{pt(0, 50, 40, 0, -40, 0), pt(0, -60)}, true}}, 50, blur, 0.5f);
    }
}

TEST_CASE("やわらか: 角の内側で、2 本のぼかしが折れ目なく溶け合う") {
    const Path bend{{{pt(-170, 60), pt(0, -20), pt(170, 60)}, false}}, hook{{{pt(-50, 120), pt(-50, -40, 0, 0, 0, -60), pt(50, -40, 0, -60), pt(50, 120)}, false}};
    for (const auto& [name, path] : {std::pair{"star", Path{make_shape({ShapeKind::Star, 300, 300})}}, std::pair{"square", Path{make_shape({ShapeKind::Rectangle, 200, 180})}}, std::pair{"bend", bend}, std::pair{"hook", hook}}) {
        for (const float width : {50.0f, 80.0f}) {
            INFO(name);
            CAPTURE(width);
            const SoftPicture seen = draw_soft(soft_mesh(path, width), kWide, kHigh, 1.0f, 1.0f);
            // 濃さの坂が折れる大きさ。2 本の濃い方をそのまま使うと、四角の角では 1 を超える
            double worst = 0.0;
            for (int y = 1; y + 1 < kHigh; ++y) {
                for (int x = 1; x + 1 < kWide; ++x) {
                    worst = std::max({worst, std::abs(seen.at(x + 1, y) + seen.at(x - 1, y) - 2 * seen.at(x, y)), std::abs(seen.at(x, y + 1) + seen.at(x, y - 1) - 2 * seen.at(x, y))});
                }
            }
            CHECK(worst * static_cast<double>(width) * 0.5 < 0.5);
        }
    }
}

TEST_CASE("やわらか: 「平行」で内側へずらして折り返す線も、「くっきり」と同じ形になる") {
    const std::vector<FlatContour> base = flatten(to_path(PathData{}), 0.05, 6);
    const ParallelLines parallel(base, Join::Round, 4, 0.05);
    for (const double by : {150.0, 200.0, -200.0}) {
        CAPTURE(by);
        StrokeStyle style;
        style.width = 12;
        const std::vector<FlatContour> lines = lay_out(parallel.at(by), {}, 6, 0.05);
        constexpr int kSide = 760;
        Grid crisp;
        crisp.left = crisp.top = -kSide * 0.5f;
        crisp.width = crisp.height = kSide;
        cover_into(crisp, build_mesh(lines, style, 0.05), style);
        style.soft = true;
        style.soft_blur = 0;
        const SoftPicture seen = draw_soft(build_mesh(lines, style, 0.05), kSide, kSide, 1.0f, 0.0f);
        int lost = 0, extra = 0;
        for (int y = 2; y + 2 < kSide; ++y) {
            for (int x = 2; x + 2 < kSide; ++x) {
                const bool here = crisp.at(x, y);
                if (here != crisp.at(x + 2, y) || here != crisp.at(x - 2, y) || here != crisp.at(x, y + 2) || here != crisp.at(x, y - 2)) continue;  // 縁
                if (here && seen.at(x, y) < 0.95) ++lost;
                if (!here && seen.at(x, y) > 0.05) ++extra;
            }
        }
        CHECK(lost < 10);
        CHECK(extra < 120);  // 折り返す先は、「やわらか」では丸い
    }
}

TEST_CASE("やわらか: でたらめな形の線でも、濃さが急に変わる筋が出ない") {
    constexpr int kSize = 360;
    std::mt19937 random(3);
    const auto pick = [&](double from, double to) { return static_cast<float>(from + (to - from) * static_cast<double>(random() % 10000) / 10000.0); };
    for (int k = 0; k < 120; ++k) {
        CAPTURE(k);
        const int count = 2 + static_cast<int>(random() % 5);
        const float spread = pick(20, 130), width = pick(40, 90);
        Contour line;
        line.closed = random() % 2 == 1;
        for (int i = 0; i < count; ++i) {
            PathPoint p = pt(pick(-spread, spread), pick(-spread, spread));
            const auto kind = random() % 3;
            if (kind > 0) p.ix = pick(-60, 60), p.iy = pick(-60, 60), p.ox = pick(-60, 60), p.oy = pick(-60, 60);
            if (kind > 1) p.ox = -p.ix, p.oy = -p.iy;
            line.points.push_back(p);
        }
        Layout layout;
        if (random() % 2 == 1) {
            layout.dash.mode = DashMode::Dash;
            layout.dash.length = static_cast<double>(pick(40, 120));
            layout.dash.gap = static_cast<double>(pick(20, 80));
        }
        StrokeStyle style;
        style.width = width;
        style.soft = true;
        const double half = static_cast<double>(width) * 0.5;
        std::vector<FlatContour> lines = lay_out(flatten({line}, 0.05, half), layout, half, 0.05);
        // 線の端で出始めたばかりの、小さな点のような粒は除く
        std::erase_if(lines, [](const FlatContour& c) { return std::all_of(c.points.begin(), c.points.end(), [](const FlatPoint& p) { return p.width < 0.3; }); });
        const SoftPicture seen = draw_soft(build_mesh(lines, style, 0.05), kSize, kSize, 1.0f, 1.0f);
        // となりの画素との差が、両どなりの差の平均と違う量。なめらかな濃さなら、とても小さい
        double worst = 0.0;
        int at_x = 0, at_y = 0;
        for (int y = 1; y + 2 < kSize; ++y) {
            for (int x = 1; x + 2 < kSize; ++x) {
                const double over = seen.at(x + 1, y) - seen.at(x, y) - (seen.at(x, y) - seen.at(x - 1, y) + seen.at(x + 2, y) - seen.at(x + 1, y)) * 0.5;
                const double down = seen.at(x, y + 1) - seen.at(x, y) - (seen.at(x, y) - seen.at(x, y - 1) + seen.at(x, y + 2) - seen.at(x, y + 1)) * 0.5;
                const double off = std::max(std::abs(over), std::abs(down));
                if (off <= worst) continue;
                worst = off;
                at_x = x;
                at_y = y;
            }
        }
        CAPTURE(at_x);
        CAPTURE(at_y);
        CHECK(worst * half < 4.0);
    }
}

TEST_CASE("やわらか: 細い線は、薄くなるだけで切れない") {
    check_even("soft_thin", kWave, 1.0f, 0.0f, 1.0f, 0.03);
    check_even("soft_hair", kWave, 0.3f, 1.0f, 1.0f, 0.03);
}

TEST_CASE("やわらか: 折り返す線では、先の丸い端は濃くならず、短い方が終わった先も残る") {
    const Path back{{{pt(-120, 0), pt(120, 0), pt(-60, 0)}, false}};
    const SoftPicture seen = draw_soft(soft_mesh(back, 40, 0), kWide, kHigh, 0.5f, 0.0f);
    CHECK(seen.at(kWide / 2 + 118, kHigh / 2 + 3) == doctest::Approx(0.5).epsilon(0.02));   // 折り返す所の丸い端
    CHECK(seen.at(kWide / 2 + 119, kHigh / 2 - 10) == doctest::Approx(0.5).epsilon(0.02));
    CHECK(seen.at(kWide / 2 - 100, kHigh / 2 + 3) == doctest::Approx(0.5).epsilon(0.02));
}

TEST_CASE("やわらか: 太さが変わる線も、つなぎ目が見えない") {
    const Path taper{{{pt(-160, 60, 0, 0, 60, -160, 0), pt(0, 0, -60, -20, 60, 20, 1), pt(160, -80, -60, 120, 0, 0, 0.1f)}, false}};
    for (const float blur : {0.0f, 1.0f}) {
        const SoftPicture seen = draw_soft(soft_mesh(taper, 70, blur), kWide, kHigh, 0.5f, blur);
        double most = 0;
        for (const double a : seen.alpha) most = std::max(most, a);
        CHECK(most <= 0.505);
        CHECK(most >= 0.495);
        // 芯の上は、どこも同じ濃さ
        for (const FlatContour& line : flatten(taper, kTolerance, 35)) {
            for (const FlatPoint& p : line.points) {
                if (p.width * 35 < 4) continue;
                CAPTURE(p.p.x);
                CHECK(seen.at(static_cast<int>(p.p.x + kWide * 0.5), static_cast<int>(p.p.y + kHigh * 0.5)) == doctest::Approx(0.5).epsilon(blur > 0 ? 0.08 : 0.01));
            }
        }
    }
}

TEST_CASE("やわらか: 交わる所は、後の線が上に重なる") {
    const Path cross{{{pt(-140, -90), pt(140, 90), pt(140, -90), pt(-140, 90)}, false}};
    const SoftPicture seen = draw_soft(soft_mesh(cross, 30, 0), kWide, kHigh, 0.5f, 0.0f);
    CHECK(seen.at(kWide / 2, kHigh / 2) == doctest::Approx(0.75).epsilon(0.01));
    CHECK(seen.sum(kWide / 2, kHigh / 2) == doctest::Approx(2.0).epsilon(0.01));
    CHECK(seen.at(kWide / 2 + 70, kHigh / 2 + 45) == doctest::Approx(0.5).epsilon(0.01));
}

TEST_CASE("やわらか: 部品は 1 区間に 1 つで、線の初めから順に並ぶ") {
    const StrokeMesh mesh = soft_mesh(kWave, 20);
    REQUIRE(mesh.pieces.size() + 1 == mesh.nodes.size());
    for (std::size_t i = 0; i < mesh.pieces.size(); ++i) {
        CHECK(mesh.pieces[i].node == i);
        CHECK(mesh.pieces[i].next == i + 1);
    }
    CHECK((mesh.pieces.front().kind & expand::kSoftRoundA) != 0);
    CHECK((mesh.pieces.back().kind & expand::kSoftRoundB) != 0);
}
