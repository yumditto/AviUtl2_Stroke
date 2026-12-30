#include <doctest.h>

#include <cmath>
#include <limits>

#include "stroke/width.hpp"

using namespace stroke;

namespace {

WidthCurve three(double a, double m, double b, double at = 0.5) {
    WidthCurve c;
    c.mode = WidthMode::Three;
    c.start = a;
    c.middle = m;
    c.end = b;
    c.middle_at = at;
    return c;
}

std::vector<WidthCurve> all_curves() {
    std::vector<WidthCurve> out{{}, {WidthMode::Ends, 1, 1, 0}, three(0, 1, 0), three(1, 0.2, 1, 0.3), three(0.5, 0.75, 1), three(0, 3, 1, 0.01)};
    for (int i = 0; i < kWidthProfileCount; ++i) out.push_back({WidthMode::Profile, 1, 1, 1, 0.5, static_cast<WidthProfile>(i)});
    return out;
}

}  // namespace

TEST_CASE("太さ: 決めた値を通る") {
    CHECK(width_at({}, 0.3) == 1.0);
    const WidthCurve ends{WidthMode::Ends, 1.0, 1.0, 0.0};
    CHECK(width_at(ends, 0) == 1.0);
    CHECK(width_at(ends, 0.25) == doctest::Approx(0.75));
    CHECK(width_at(ends, 1) == 0.0);
    const WidthCurve t = three(0.2, 1.5, 0.1, 0.3);
    CHECK(width_at(t, 0) == doctest::Approx(0.2));
    CHECK(width_at(t, 0.3) == doctest::Approx(1.5));
    CHECK(width_at(t, 1) == doctest::Approx(0.1));
    // 3 つの値がまっすぐに並ぶときは、まっすぐ変わる
    for (double x = 0; x <= 1; x += 0.1) CHECK(width_at(three(0, 0.5, 1), x) == doctest::Approx(x));
}

TEST_CASE("太さ: 行き過ぎない・急に変わらない") {
    for (const WidthCurve& c : all_curves()) {
        double last = width_at(c, 0);
        for (int i = 0; i <= 2000; ++i) {
            const double v = width_at(c, i / 2000.0);
            CHECK(v >= 0.0);
            CHECK(v <= widest(c) + 1e-9);
            if (c.middle_at > 0.05) CHECK(std::abs(v - last) < 0.02);
            last = v;
        }
    }
}

TEST_CASE("太さ: 折れ線で近づけたずれが、上限に収まる") {
    for (const WidthCurve& c : all_curves()) {
        for (const double half : {5.0, 100.0}) {
            const std::vector<double> k = width_knots(c, half, 0.05);
            REQUIRE(k.front() == 0.0);
            REQUIRE(k.back() == 1.0);
            CHECK(k.size() < 700);
            double worst = 0;
            for (std::size_t i = 0; i + 1 < k.size(); ++i) {
                REQUIRE(k[i] < k[i + 1]);
                const double a = width_at(c, k[i]), b = width_at(c, k[i + 1]);
                for (int j = 0; j <= 10; ++j) {
                    const double x = j / 10.0;
                    worst = std::max(worst, std::abs(width_at(c, k[i] + (k[i + 1] - k[i]) * x) - (a + (b - a) * x)) * half);
                }
            }
            CHECK(worst < 0.06);
        }
    }
}

TEST_CASE("太さ: 壊れた値でも落ちない") {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    CHECK(std::isfinite(width_at(three(nan, nan, nan, 0.5), 0.4)));
    CHECK(std::isfinite(width_at(three(1, 1, 0, nan), 0.4)));
    CHECK(width_at(three(-1, -2, -3), 0.4) == 0.0);
}
