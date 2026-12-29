#include <doctest.h>

#include <initializer_list>
#include <limits>

#include "stroke/canvas.hpp"

using namespace stroke;

namespace {
bool covers(const Canvas& c, const Bounds& b) {
    return static_cast<float>(c.left) <= b.left && static_cast<float>(c.top) <= b.top &&
           static_cast<float>(c.left + c.width) >= b.right && static_cast<float>(c.top + c.height) >= b.bottom;
}
}  // namespace

TEST_CASE("線がはみ出さず、大きさは偶数") {
    for (int i = 0; i < 200; ++i) {
        const float t = static_cast<float>(i);
        const Bounds b = segment_bounds(-200.3f + t * 0.37f, 13.1f - t, 200.7f + t * 1.13f, 55.5f + t * 0.9f, 0.3f * t);
        const Canvas c = fit_canvas(b, 1.0f, 8192);
        CAPTURE(i);
        CHECK(covers(c, b));
        CHECK(c.width % 2 == 0);
        CHECK(c.height % 2 == 0);
        CHECK(static_cast<float>(c.width) <= b.right - b.left + 5.0f);  // 広げすぎない
        CHECK_FALSE(c.cropped);
    }
}

TEST_CASE("初めの線のキャンバス") {
    const Canvas c = fit_canvas(segment_bounds(-200, 0, 200, 0, 10), 1.0f, 8192);
    CHECK(c.left == -211);
    CHECK(c.width == 422);
    CHECK(c.height == 22);
    CHECK(c.center_x() == 0);
    CHECK(c.center_y() == 0);
}

TEST_CASE("左右対称のキャンバスは、原点が真ん中") {
    const Bounds b = segment_bounds(100, -30, 400.5f, 20, 10);
    const Canvas c = fit_canvas_centered(b, 1.0f, 8192);
    CHECK(covers(c, b));
    CHECK(c.center_x() == 0);
    CHECK(c.center_y() == 0);
}

TEST_CASE("上限を超えたら原点のまわりで切る") {
    const Canvas c = fit_canvas({-9000, -10, 9000, 10}, 1.0f, 8192);
    CHECK(c.cropped);
    CHECK(c.left == -4096);
    CHECK(c.width == 8192);
    CHECK(c.height == 22);
    // 遠くにあっても、上限に入る大きさなら切らない
    const Canvas far = fit_canvas({9000, 0, 9100, 10}, 1.0f, 8192);
    CHECK_FALSE(far.cropped);
    CHECK(far.width == 102);
    // 全部が範囲の外なら、小さな空の画像になる
    const Canvas none = fit_canvas({5000, 0, 20000, 10}, 1.0f, 8192);
    CHECK(none.cropped);
    CHECK(none.width == 2);
}

TEST_CASE("おかしな値でも落ちない") {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    for (const Bounds& b : {Bounds{nan, 0, 1, 1}, Bounds{0, nan, nan, 1}, Bounds{-inf, -inf, inf, inf}, Bounds{1e30f, 0, 2e30f, 1}, Bounds{5, 5, -5, -5}}) {
        const Canvas c = fit_canvas(b, 1.0f, 8192);
        CHECK(c.width >= 2);
        CHECK(c.width <= 8192);
        CHECK(c.height >= 2);
        CHECK(c.height <= 8192);
    }
    CHECK(fit_canvas({0, 0, 100, 100}, 0.0f, 0).width == 2);
}
