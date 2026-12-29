#include <doctest.h>

#include "stroke/color.hpp"

using namespace stroke;

TEST_CASE("リニアにして戻すと、選んだ色の値のまま") {
    for (int i = 0; i <= 255; ++i) {
        const Rgb c = linear_color(static_cast<unsigned char>(i), 0, 255);
        CHECK(linear_to_srgb(c.r) == doctest::Approx(i / 255.0).epsilon(0.0001));
        CHECK(c.g == 0.0f);
        CHECK(c.b == doctest::Approx(1.0).epsilon(0.0001));
    }
}

TEST_CASE("1.0 を超える明るさは止まらない") {
    CHECK(linear_to_srgb(4.0f) == doctest::Approx(1.055 * std::pow(4.0, 1.0 / 2.4) - 0.055));
    CHECK(linear_to_srgb(-1.0f) == 0.0f);
}
