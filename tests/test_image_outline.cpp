#include <doctest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <vector>

#include "stroke/bezier.hpp"
#include "stroke/image_outline.hpp"
#include "stroke/noise.hpp"
#include "stroke/outline.hpp"

using namespace stroke;

namespace {

// 塗りの形を、本体の図形と同じように、縁をなめらかにして画素にする (1 画素を 16×16 に分けて数える)
struct Picture {
    int width, height;
    std::vector<std::uint8_t> data;
    Picture(int w, int h, const std::function<bool(double, double)>& inside) : width(w), height(h), data(static_cast<std::size_t>(w) * static_cast<std::size_t>(h)) {
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                int count = 0;
                for (int k = 0; k < 256; ++k) count += inside(x + (k % 16 + 0.5) / 16 - w * 0.5, y + (k / 16 + 0.5) / 16 - h * 0.5);
                at(x, y) = static_cast<std::uint8_t>(std::lround(count * 255.0 / 256));
            }
        }
    }
    std::uint8_t& at(int x, int y) { return data[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)]; }
    ImageOutline trace(const OutlineLook& look = {}) const { return trace_image({width, height, static_cast<std::size_t>(width), data.data()}, look); }
};

// 輪郭の上の点の、away (正しい縁からの距離) の一番大きい値
double worst(const Path& path, const std::function<double(double, double)>& away) {
    double out = 0;
    for (const FlatContour& c : flatten(path, 0.01, 0)) {
        for (std::size_t i = 0; i + 1 < c.points.size(); ++i) {
            for (int k = 0; k < 4; ++k) {
                const Vec3 p = c.points[i].p + (c.points[i + 1].p - c.points[i].p) * (k / 4.0);
                out = std::max(out, std::abs(away(p.x, p.y)));
            }
        }
    }
    return out;
}
std::size_t points(const Path& path) {
    std::size_t n = 0;
    for (const Contour& c : path) n += c.points.size();
    return n;
}

// 多角形の、縁までの距離と中かどうか
struct Polygon {
    std::vector<Vec3> p;
    bool inside(double x, double y) const {
        bool in = false;
        for (std::size_t i = 0, k = p.size() - 1; i < p.size(); k = i++) {
            if ((p[k].y > y) != (p[i].y > y) && x < p[k].x + (p[i].x - p[k].x) * (y - p[k].y) / (p[i].y - p[k].y)) in = !in;
        }
        return in;
    }
    double away(double x, double y) const {
        double best = 1e9;
        for (std::size_t i = 0, k = p.size() - 1; i < p.size(); k = i++) {
            const Vec3 d = p[i] - p[k], q = Vec3{x, y} - p[k];
            best = std::min(best, norm(q - d * std::clamp(dot(q, d) / dot(d, d), 0.0, 1.0)));
        }
        return best;
    }
    double corner(const Path& path, std::size_t i) const {  // 一番近い、輪郭の点
        double best = 1e9;
        for (const Contour& c : path) {
            for (const PathPoint& q : c.points) best = std::min(best, norm(position(q) - p[i]));
        }
        return best;
    }
};

Polygon star(double outer, double inner, double turn) {
    Polygon s;
    for (int i = 0; i < 10; ++i) {
        const double a = turn + i * 3.14159265358979 / 5, r = i % 2 ? inner : outer;
        s.p.push_back({std::sin(a) * r, -std::cos(a) * r});
    }
    return s;
}

}  // namespace

TEST_CASE("画像の輪郭: 円は、少ない点のなめらかな円になる") {
    for (const double r : {6.0, 25.3, 90.7, 240.0}) {
        const int size = static_cast<int>(r * 2 + 8);
        const ImageOutline o = Picture(size, size + 1, [&](double x, double y) { return x * x + y * y < r * r; }).trace();
        CAPTURE(r);
        REQUIRE(o.path.size() == 1);
        CHECK(o.path[0].closed);
        CHECK(signed_area(o.path[0]) > 0);  // 時計回り
        const double off = worst(o.path, [&](double x, double y) { return std::hypot(x, y) - r; });
        MESSAGE("円 半径 " << r << ": 点 " << points(o.path) << " 個、ずれ " << off << " px");
        CHECK(off < 0.3);
        CHECK(points(o.path) <= 16);
        for (const PathPoint& p : o.path[0].points) CHECK((p.flags & 1u) != 0);  // 角が無い
        CHECK(o.path[0].points[0].y == doctest::Approx(-r).epsilon(0.02));  // 一番上から
        CHECK(std::abs(o.path[0].points[0].x) < r * 0.2 + 1);
    }
}

TEST_CASE("画像の輪郭: 四角と星の角は、とがったまま") {
    const Polygon box{{{-100.5, -60}, {100.5, -60}, {100.5, 60}, {-100.5, 60}}};
    const ImageOutline b = Picture(300, 200, [&](double x, double y) { return box.inside(x, y); }).trace();
    REQUIRE(b.path.size() == 1);
    CHECK(b.path[0].points.size() == 4);
    CHECK(b.path[0].points[0].x < 0);  // 左上から
    CHECK(b.path[0].points[0].y < 0);
    for (std::size_t i = 0; i < 4; ++i) CHECK(box.corner(b.path, i) < 0.15);
    CHECK(worst(b.path, [&](double x, double y) { return box.away(x, y); }) < 0.15);

    for (const double turn : {0.0, 0.3, 1.234}) {
        CAPTURE(turn);
        const Polygon s = star(120, 55, turn);
        const ImageOutline o = Picture(256, 256, [&](double x, double y) { return s.inside(x, y); }).trace();
        REQUIRE(o.path.size() == 1);
        CHECK(o.path[0].points.size() == 10);
        for (std::size_t i = 0; i < 10; ++i) CHECK(s.corner(o.path, i) < 0.5);
        CHECK(worst(o.path, [&](double x, double y) { return s.away(x, y); }) < 0.35);
    }
}

TEST_CASE("画像の輪郭: 角丸四角は、角とみなさない。まっすぐな所はまっすぐ") {
    const double w = 100, h = 60, r = 20;
    const auto away = [&](double x, double y) {
        const double u = std::abs(x) - w + r, v = std::abs(y) - h + r;
        return std::hypot(std::max(u, 0.0), std::max(v, 0.0)) + std::min(std::max(u, v), 0.0) - r;
    };
    const ImageOutline o = Picture(240, 160, [&](double x, double y) { return away(x, y) < 0; }).trace();
    REQUIRE(o.path.size() == 1);
    const double off = worst(o.path, away);
    MESSAGE("角丸四角: 点 " << points(o.path) << " 個、ずれ " << off << " px");
    CHECK(off < 0.35);
    CHECK(points(o.path) <= 24);
}

TEST_CASE("画像の輪郭: 穴は同じまとまり。読む順に並ぶ") {
    // 2 行。上に輪と丸 (輪の中に小さな丸)、下に横棒
    const auto inside = [](double x, double y) {
        const double ring = std::hypot(x + 60, y + 40), dot = std::hypot(x - 50, y + 35);
        return (ring < 40 && ring > 25) || ring < 10 || dot < 30 || (std::abs(x + 20) < 60 && std::abs(y - 50) < 10);
    };
    const ImageOutline o = Picture(220, 160, inside).trace();
    REQUIRE(o.path.size() == 5);
    CHECK(o.path[0].letter == 0);  // 輪
    CHECK(o.path[1].letter == 0);  // その穴
    CHECK(signed_area(o.path[0]) > 0);
    CHECK(signed_area(o.path[1]) < 0);
    CHECK(o.path[2].letter == 1);  // 輪の中の丸
    CHECK(extent_of({o.path[3]}).left == doctest::Approx(20).epsilon(0.02));
    CHECK(extent_of({o.path[4]}).top == doctest::Approx(40).epsilon(0.02));
    CHECK(o.path[4].letter == 3);
}

TEST_CASE("画像の輪郭: しきい値で、にじんだ縁のどこを通るかが変わる") {
    Picture p(200, 40, [](double, double) { return false; });
    for (int y = 0; y < 40; ++y) {
        for (int x = 0; x < 200; ++x) p.at(x, y) = static_cast<std::uint8_t>(std::clamp(x - 20, 0, 100) * 255 / 100);
    }
    for (const double t : {0.1, 0.5, 0.9}) {
        const Extent e = extent_of(p.trace({t, 1.0}).path);
        CHECK(std::abs(e.left - (100 * t - 79.5)) < 0.3);  // 不透明度は 255 段階
        CHECK(std::abs(e.right - 100) < 0.6);  // 画像の端
    }
    CHECK(p.trace({1.0, 1.0}).path.size() == 1);
    CHECK(p.trace({0.0, 1.0}).path.size() == 1);
}

TEST_CASE("画像の輪郭: なめらかさ 0 は画素の形のまま、大きくすると点が減る") {
    const Picture p(200, 200, [](double x, double y) { return std::hypot(x, y) < 70 + 6 * std::sin(std::atan2(y, x) * 24); });
    const std::size_t raw = points(p.trace({0.5, 0.0}).path), fine = points(p.trace({0.5, 1.0}).path), smooth = points(p.trace({0.5, 30.0}).path);
    MESSAGE("ぎざぎざの円: 点 " << raw << " → " << fine << " → " << smooth);
    CHECK(raw > 400);
    CHECK(fine < 150);
    CHECK(smooth < fine / 2);
    CHECK(worst(p.trace({0.5, 30.0}).path, [](double x, double y) { return std::hypot(x, y) - 70; }) < 10);
}

TEST_CASE("画像の輪郭: 空・真っ白・ごみ・ノイズ") {
    CHECK(trace_image({}, {}).path.empty());
    CHECK(Picture(10, 10, [](double, double) { return false; }).trace().path.empty());
    const ImageOutline full = Picture(33, 21, [](double, double) { return true; }).trace();
    REQUIRE(full.path.size() == 1);
    const Extent e = extent_of(full.path);
    CHECK(e.width() == doctest::Approx(33).epsilon(0.01));
    CHECK(e.height() == doctest::Approx(21).epsilon(0.01));

    Picture dust(64, 64, [](double x, double y) { return std::hypot(x, y) < 20; });
    dust.at(3, 3) = dust.at(60, 5) = 255;
    dust.at(10, 60) = 200;
    CHECK(dust.trace().path.size() == 1);
    CHECK(dust.trace().specks == 3);

    Picture thin(64, 64, [](double, double) { return false; });
    for (int i = 5; i < 60; ++i) thin.at(i, i) = thin.at(i, 30) = 255;  // 1 画素の線
    for (const Contour& c : thin.trace().path) CHECK(c.points.size() >= 2);

    Picture noisy(1200, 1200, [](double, double) { return false; });
    for (std::size_t i = 0; i < noisy.data.size(); ++i) noisy.data[i] = static_cast<std::uint8_t>(noise(1, static_cast<std::uint32_t>(i), 0) * 256);
    const auto t0 = std::chrono::steady_clock::now();
    const ImageOutline n = noisy.trace();
    MESSAGE("ノイズ 1200x1200: 線 " << n.path.size() << " 本、" << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() << " ms");
    for (const Contour& c : n.path) {
        for (const PathPoint& q : c.points) {
            const bool sane = std::abs(q.x) < 700 && std::abs(q.y) < 700 && std::isfinite(q.ix + q.iy + q.ox + q.oy) && std::abs(q.ix) + std::abs(q.iy) + std::abs(q.ox) + std::abs(q.oy) < 5000;
            if (!sane) FAIL_CHECK("おかしな点");
        }
    }
}

TEST_CASE("画像の輪郭: 1920x1080 の文字くらいの形にかかる時間") {
    Picture p(1920, 1080, [](double, double) { return false; });
    for (int y = 0; y < 1080; ++y) {
        for (int x = 0; x < 1920; ++x) {
            const double u = std::fmod(x, 160.0) - 80, v = std::fmod(y, 180.0) - 90, r = std::hypot(u, v);
            p.at(x, y) = static_cast<std::uint8_t>(std::clamp(std::min(60.5 - r, r - 40.5), 0.0, 1.0) * 255);
        }
    }
    const auto t0 = std::chrono::steady_clock::now();
    const ImageOutline o = p.trace();
    MESSAGE("輪 72 個: 線 " << o.path.size() << " 本、点 " << points(o.path) << " 個、" << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() << " ms");
    CHECK(o.path.size() == 144);
}
