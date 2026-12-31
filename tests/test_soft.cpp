// 描き方「やわらか」(docs/s7-soft-deform.md)
#include <doctest.h>

#include <cstdio>
#include <cstdlib>
#include <string>

#include "soft_probe.hpp"
#include "stroke/layout.hpp"
#include "stroke/path.hpp"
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

StrokeMesh soft_mesh(const Path& path, float width) {
    StrokeStyle style;
    style.width = width;
    style.soft = true;
    return build_mesh(flatten(path, kTolerance, width * 0.5), style, kTolerance);
}

// 目で見るため。環境変数 STROKE_PICTURES のフォルダへ書き出す
void save(const char* name, const SoftPicture& p) {
    const char* const folder = std::getenv("STROKE_PICTURES");
    if (!folder) return;
    std::FILE* const f = std::fopen((std::string(folder) + "/" + name + ".pgm").c_str(), "wb");
    if (!f) return;
    std::fprintf(f, "P5 %d %d 255\n", p.width, p.height);
    for (const double a : p.alpha) std::fputc(static_cast<int>(std::clamp(a, 0.0, 1.0) * 255.0 + 0.5), f);
    std::fclose(f);
}

// 曲線の上の点から、画素の真ん中までの距離に、太さの半分を合わせたもの (太さが変わらない線)
double distance_to(const std::vector<FlatContour>& lines, double x, double y) {
    double best = 1e30;
    for (const FlatContour& line : lines) {
        for (std::size_t i = 0; i + 1 < std::max<std::size_t>(line.points.size(), 2); ++i) {
            const Vec3 a = line.points[i].p, b = line.points[std::min(i + 1, line.points.size() - 1)].p;
            const double dx = b.x - a.x, dy = b.y - a.y, n = dx * dx + dy * dy, t = n > 0 ? std::clamp(((x - a.x) * dx + (y - a.y) * dy) / n, 0.0, 1.0) : 0.0;
            best = std::min(best, std::hypot(x - a.x - dx * t, y - a.y - dy * t));
        }
    }
    return best;
}

// 自分と交わらない線は、芯からの距離だけで決まる濃さになる。継ぎ目も、すき間も、濃い所も出ない
void check_even(const char* name, const Path& path, float width, float blur, float center, double slack = 0.02) {
    CAPTURE(name);
    CAPTURE(blur);
    const SoftPicture seen = draw_soft(soft_mesh(path, width), kWide, kHigh, center, blur);
    save(name, seen);
    const std::vector<FlatContour> truth = flatten(path, 0.005, width * 0.5);
    const double r = std::max(width * 0.5, 0.5), edge = 0.6, strength = std::min(static_cast<double>(width), 1.0);
    double worst = 0.0;
    int at_x = 0, at_y = 0;
    for (int y = 0; y < kHigh; ++y) {
        for (int x = 0; x < kWide; ++x) {
            const double d = distance_to(truth, x + 0.5 - kWide * 0.5, y + 0.5 - kHigh * 0.5);
            const double t = std::clamp((r + edge - d) / std::min(r * static_cast<double>(blur) + 2 * edge, r + edge), 0.0, 1.0), want = static_cast<double>(center) * strength * t * t * (3 - 2 * t);
            const double off = std::abs(seen.at(x, y) - want);
            if (off <= worst) continue;
            worst = off;
            at_x = x;
            at_y = y;
        }
    }
    CAPTURE(at_x);
    CAPTURE(at_y);
    CHECK(worst < slack);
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

TEST_CASE("やわらか: 細い線は、薄くなるだけで切れない") {
    check_even("soft_thin", kWave, 1.0f, 0.0f, 1.0f, 0.03);
    check_even("soft_hair", kWave, 0.3f, 1.0f, 1.0f, 0.03);
}

TEST_CASE("やわらか: 折り返す線では、先の丸い端は濃くならず、短い方が終わった先も残る") {
    const Path back{{{pt(-120, 0), pt(120, 0), pt(-60, 0)}, false}};
    const SoftPicture seen = draw_soft(soft_mesh(back, 40), kWide, kHigh, 0.5f, 0.0f);
    save("soft_back", seen);
    CHECK(seen.at(kWide / 2 + 118, kHigh / 2 + 3) == doctest::Approx(0.5).epsilon(0.02));   // 折り返す所の丸い端
    CHECK(seen.at(kWide / 2 + 119, kHigh / 2 - 10) == doctest::Approx(0.5).epsilon(0.02));
    CHECK(seen.at(kWide / 2 - 100, kHigh / 2 + 3) == doctest::Approx(0.5).epsilon(0.02));
}

TEST_CASE("やわらか: 太さが変わる線も、つなぎ目が見えない") {
    const Path taper{{{pt(-160, 60, 0, 0, 60, -160, 0), pt(0, 0, -60, -20, 60, 20, 1), pt(160, -80, -60, 120, 0, 0, 0.1f)}, false}};
    for (const float blur : {0.0f, 1.0f}) {
        const SoftPicture seen = draw_soft(soft_mesh(taper, 70), kWide, kHigh, 0.5f, blur);
        save(blur > 0 ? "soft_taper_blur" : "soft_taper", seen);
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
    const SoftPicture seen = draw_soft(soft_mesh(cross, 30), kWide, kHigh, 0.5f, 0.0f);
    save("soft_cross", seen);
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
