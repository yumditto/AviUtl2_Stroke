#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include "stroke/color.hpp"
#include "stroke/gradient.hpp"

using namespace stroke;

namespace {

Gradient gradient(std::initializer_list<ColorStop> stops) {
    Gradient g;
    g.count = 0;
    for (const ColorStop& s : stops) g.stops[static_cast<std::size_t>(g.count++)] = s;
    return g;
}

const ColorStop kRed{0, 255, 0, 0}, kBlue{1, 0, 0, 255};

expand::ColorLook look(float repeat = 1, float offset = 0, bool mirror = false) {
    return {expand::kColorAlong, 0, 0, repeat, offset, mirror ? 1u : 0u, static_cast<expand::uint>(kRampCells), 1};
}

void near(const Rgba& c, double r, double g, double b, double a, double slack = 1e-4) {
    CHECK(std::abs(c.r - r) <= slack);
    CHECK(std::abs(c.g - g) <= slack);
    CHECK(std::abs(c.b - b) <= slack);
    CHECK(std::abs(c.a - a) <= slack);
}

// 正解: 色を細かく調べて平均する (表も、合計の差も使わない)
Rgba slow_average(const Gradient& g, double from, double to, double repeat, double offset, bool mirror, int n = 4000) {
    double sum[4] = {};
    for (int i = 0; i < n; ++i) {
        const double u = (from + (to - from) * (i + 0.5) / n) * repeat - offset, turn = std::floor(u);
        double f = u - turn;
        if (mirror && std::fmod(std::abs(turn), 2.0) == 1.0) f = 1 - f;
        const Rgba c = color_at(g, f);
        sum[0] += c.r;
        sum[1] += c.g;
        sum[2] += c.b;
        sum[3] += c.a;
    }
    return {static_cast<float>(sum[0] / n), static_cast<float>(sum[1] / n), static_cast<float>(sum[2] / n), static_cast<float>(sum[3] / n)};
}

}  // namespace

TEST_CASE("色: 決めた位置で、決めた色になる") {
    const Gradient base = gradient({{0.0f, 255, 0, 0}, {0.3f, 40, 200, 90}, {1.0f, 20, 30, 250, 128}});
    for (int m = 0; m < kColorMixCount; ++m) {
        Gradient g = base;
        g.mix = static_cast<ColorMix>(m);
        CAPTURE(m);
        near(color_at(g, 0), 1, 0, 0, 1);
        const Rgb c = linear_color(40, 200, 90), d = linear_color(20, 30, 250);
        near(color_at(g, 0.3f), c.r, c.g, c.b, 1);
        const double a = 128 / 255.0;
        near(color_at(g, 1), d.r * a, d.g * a, d.b * a, a);
    }
}

TEST_CASE("色: 混ぜ方ごとの、真ん中の色") {
    Gradient g = gradient({kRed, kBlue});
    g.mix = ColorMix::Linear;
    near(color_at(g, 0.5), 0.5, 0, 0.5, 1);
    g.mix = ColorMix::Srgb;
    const double half = srgb_to_linear(0.5f);
    near(color_at(g, 0.5), half, 0, half, 1);
    g.mix = ColorMix::Hsl;  // 赤 (0 度) と青 (240 度) の近い方の真ん中 = 300 度
    near(color_at(g, 0.5), 1, 0, 1, 1);
    // Oklab の赤 (0.6280, 0.2249, 0.1258) と青 (0.4520, -0.0325, -0.3115) の真ん中
    g.mix = ColorMix::Oklab;
    near(color_at(g, 0.5), 0.2627, 0.0866, 0.3614, 1, 2e-3);
    // OkLCh は彩度が落ちない: 灰色に近づかない
    g.mix = ColorMix::Oklch;
    const Rgba c = color_at(g, 0.5);
    CHECK(c.g < 0.02);
    CHECK(c.r > 0.3);
    // 白・灰色には色相が無いので、もう片方の色相のまま薄くなる
    for (const ColorMix m : {ColorMix::Oklch, ColorMix::Hsl}) {
        Gradient w = gradient({{0, 255, 255, 255}, {1, 0, 0, 255}});
        w.mix = m;
        const Rgba k = color_at(w, 0.5);
        CHECK(k.b > k.r);
        CHECK(std::abs(k.r - k.g) < 0.2);
    }
}

TEST_CASE("色: 透明へ向かうとき、透明な側の色が混ざらない") {
    for (int m = 0; m < kColorMixCount; ++m) {
        Gradient g = gradient({{0, 255, 128, 0}, {1, 0, 0, 0, 0}});
        g.mix = static_cast<ColorMix>(m);
        CAPTURE(m);
        for (const double t : {0.25, 0.5, 0.9}) {
            const Rgba c = color_at(g, t);
            const Rgb want = linear_color(255, 128, 0);
            CHECK(c.a == doctest::Approx(1 - t));
            CHECK(c.r / c.a == doctest::Approx(want.r).epsilon(0.001));
            CHECK(c.g / c.a == doctest::Approx(want.g).epsilon(0.001));
        }
    }
}

TEST_CASE("色: ブレンド 0% は縞、50% は境目の近くだけが混ざる") {
    Gradient g = gradient({kRed, {0.5f, 0, 255, 0}, kBlue});
    g.blend = 0;
    near(color_at(g, 0.24), 1, 0, 0, 1);
    near(color_at(g, 0.26), 0, 1, 0, 1);
    near(color_at(g, 0.74), 0, 1, 0, 1);
    near(color_at(g, 0.76), 0, 0, 1, 1);
    g.blend = 0.5f;
    near(color_at(g, 0.12), 1, 0, 0, 1);
    CHECK(color_at(g, 0.2).g > 0);
    near(color_at(g, 0.38), 0, 1, 0, 1);
}

TEST_CASE("色: ループは、終わりから初めへなめらかにつながる") {
    for (const bool wide : {false, true}) {  // 位置が 0〜100 いっぱいのときと、空きがあるとき
        Gradient g = gradient({{wide ? 0.0f : 0.2f, 255, 0, 0}, {0.5f, 0, 255, 0}, {wide ? 1.0f : 0.7f, 0, 0, 255}});
        g.loop = true;
        double worst = 0;
        for (int i = 0; i < 1000; ++i) {
            const Rgba a = color_at(g, i / 1000.0), b = color_at(g, i == 999 ? 0.0 : (i + 1) / 1000.0);
            worst = std::max({worst, std::abs(static_cast<double>(a.r) - b.r), std::abs(static_cast<double>(a.g) - b.g), std::abs(static_cast<double>(a.b) - b.b)});
        }
        CHECK(worst < 0.02);
        if (!wide) near(color_at(g, 0.5), 0, 1, 0, 1);  // 空きがあれば、位置は動かさない
    }
}

TEST_CASE("色: 色相・並びの順・位置が全部同じとき") {
    Gradient g = gradient({kRed});
    g.hue = 120;
    near(color_at(g, 0.5), 0, 1, 0, 1);
    g.hue = -120;
    near(color_at(g, 0.5), 0, 0, 1, 1);
    g.hue = 0;
    g.stops[0] = {0, 200, 200, 200};
    const Rgba gray = color_at(g, 0);
    g.hue = 77;
    near(color_at(g, 0), gray.r, gray.g, gray.b, 1);  // 灰色は変わらない
    Gradient swapped = gradient({{1, 0, 0, 255}, {0, 255, 0, 0}});
    near(color_at(swapped, 0), 1, 0, 0, 1);
    const Gradient same = gradient({{0, 255, 0, 0}, {0, 0, 255, 0}, {0, 0, 0, 255}});
    near(color_at(same, 0), 1, 0, 0, 1);
    near(color_at(same, 0.5), 0, 1, 0, 1);
    near(color_at(same, 1), 0, 0, 1, 1);
}

TEST_CASE("色: 等間隔にすると、位置を使わずに並びの順で割り当てる") {
    // 本体が 3 色目を足したときの位置 (実機のログ)
    Gradient g = gradient({{0.0f, 255, 0, 0}, {0.3333f, 0, 255, 0}, {0.6667f, 0, 0, 255}});
    g.even = true;
    near(color_at(g, 0), 1, 0, 0, 1);
    near(color_at(g, 0.5), 0, 1, 0, 1);
    near(color_at(g, 1), 0, 0, 1, 1);
    // ループでは、終わりから初めへの間隔も同じ
    g.loop = true;
    for (int i = 0; i < 3; ++i) near(color_at(g, i / 3.0), i == 0, i == 1, i == 2, 1);
    g.mix = ColorMix::Linear;
    near(color_at(g, 5 / 6.0), 0.5, 0, 0.5, 1);
    // 1 色・壊れた位置
    Gradient one = gradient({kBlue});
    one.even = true;
    near(color_at(one, 0.3), 0, 0, 1, 1);
}

TEST_CASE("色2: 数が同じなら、位置と色が割合の分だけ動く") {
    Gradient g = gradient({{0.1f, 255, 0, 0}, {0.3f, 0, 255, 0}, {0.9f, 0, 0, 255}});
    g.second = gradient({{0.1f, 255, 0, 0}, {0.7f, 0, 255, 0}, {1.0f, 0, 0, 255}});
    for (const float t : {0.0f, 0.25f, 0.5f, 1.0f}) {
        CAPTURE(t);
        g.morph = t;
        for (const bool loop : {false, true}) {
            g.loop = loop;
            near(color_at(g, 0.1), 1, 0, 0, 1);
            if (!loop) near(color_at(g, 0.3 + 0.4 * static_cast<double>(t)), 0, 1, 0, 1, 1e-3);
        }
    }
    // 色も混ざる
    Gradient c = gradient({kRed});
    c.mix = ColorMix::Linear;
    c.second = gradient({kBlue});
    c.morph = 0.25f;
    near(color_at(c, 0.5), 0.75, 0, 0.25, 1);
}

TEST_CASE("色2: 数が違っても、0% は色、100% は色2 と同じで、途中で急に変わらない") {
    const Gradient a = gradient({{0.0f, 255, 0, 0}, {0.4f, 250, 240, 30}, {1.0f, 0, 60, 255}});
    const Gradient b = gradient({{0.1f, 20, 220, 90}, {0.2f, 255, 255, 255, 0}, {0.5f, 90, 0, 255}, {0.8f, 0, 0, 0}, {0.9f, 250, 100, 0}});
    const Gradient one = gradient({{0.5f, 10, 200, 250}});
    const auto apart = [](const Rgba& x, const Rgba& y) {
        return std::max({std::abs(x.r - y.r), std::abs(x.g - y.g), std::abs(x.b - y.b), std::abs(x.a - y.a)});
    };
    const std::pair<Gradient, Gradient> pairs[] = {{a, b}, {b, a}, {a, one}, {one, b}};
    for (const auto& [from, to] : pairs) {
        for (int k = 0; k < kColorMixCount * 4; ++k) {
            CAPTURE(k);
            Gradient g = from, first = from, last = to;
            g.second = to;
            for (Gradient* x : {&g, &first, &last}) {
                x->mix = static_cast<ColorMix>(k / 4);
                x->loop = (k & 1) != 0;
                x->even = (k & 2) != 0;
            }
            float ends = 0, jump = 0;
            for (int i = 0; i <= 50; ++i) {
                const double t = i / 50.0 + 0.003;
                g.morph = 1e-6f;
                ends = std::max(ends, apart(color_at(g, t), color_at(first, t)));
                g.morph = 1.0f - 1e-6f;
                ends = std::max(ends, apart(color_at(g, t), color_at(last, t)));
                g.morph = 0.0f;
                Rgba before = color_at(g, t);
                for (int m = 1; m <= 400; ++m) {
                    g.morph = static_cast<float>(m) / 400.0f;
                    const Rgba now = color_at(g, t);
                    jump = std::max(jump, apart(before, now));
                    before = now;
                }
            }
            CHECK(ends < 1e-3f);
            CHECK(jump < 0.06f);
        }
    }
}

TEST_CASE("表: 画素の幅の中の平均が、細かく調べた平均と同じ") {
    Gradient stripes = gradient({kRed, {0.31f, 0, 255, 0, 90}, {0.77f, 255, 255, 0}, kBlue});
    stripes.blend = 0;
    const Gradient smooth = gradient({kRed, {0.4f, 255, 255, 255}, kBlue});
    for (const Gradient& g : {stripes, smooth}) {
        const Ramp ramp = make_ramp(g);
        for (const bool mirror : {false, true}) {
            for (const float repeat : {1.0f, 2.5f, 40.0f}) {
                for (const float offset : {0.0f, 0.3f, -0.9f}) {
                    for (int i = 0; i < 60; ++i) {
                        const float at = 0.02f + 0.96f * static_cast<float>(i) / 59.0f, width = (i % 3 == 0 ? 0.0011f : i % 3 == 1 ? 0.004f : 0.013f);
                        const Rgba got = ramp_color(ramp, look(repeat, offset, mirror), at, width);
                        const Rgba want = slow_average(g, at - width * 0.5, at + width * 0.5, repeat, offset, mirror, 1500);
                        const double slack = 0.004;
                        const bool ok = std::abs(got.r - want.r) < slack && std::abs(got.g - want.g) < slack && std::abs(got.b - want.b) < slack && std::abs(got.a - want.a) < slack;
                        if (!ok) {
                            CAPTURE(mirror);
                            CAPTURE(repeat);
                            CAPTURE(offset);
                            CAPTURE(at);
                            CAPTURE(got.r);
                            CAPTURE(want.r);
                            CHECK(ok);
                        }
                    }
                }
            }
        }
    }
}

TEST_CASE("表: 線の端で、反対の端の色が混ざらない") {
    const Ramp ramp = make_ramp(gradient({kRed, kBlue}));
    for (const float width : {0.0f, 1e-5f, 0.01f}) {
        const Rgba a = ramp_color(ramp, look(), 0, width), b = ramp_color(ramp, look(), 1, width);
        near(a, 1, 0, 0, 1, 0.03);
        near(b, 0, 0, 1, 1, 0.03);
        CHECK(a.b < 0.003);
        CHECK(b.r < 0.003);
    }
}

TEST_CASE("表: 1 色なら、どこでも・どんな幅でも同じ値") {
    const Rgb want = linear_color(255, 128, 32);
    const Ramp ramp = make_ramp(gradient({{0, 255, 128, 32}}));
    for (const float at : {0.0f, 0.123f, 0.5f, 1.0f}) {
        for (const float width : {0.0f, 0.0003f, 0.02f, 3.0f}) {
            for (const float repeat : {0.0f, 1.0f, 100.0f}) near(ramp_color(ramp, look(repeat, 0.2f, true), at, width), want.r, want.g, want.b, 1, 1e-4);
        }
    }
}

TEST_CASE("表: 暗い色のなめらかさ (段が 8 ビットの 1 段より細かい)") {
    const Ramp ramp = make_ramp(gradient({{0, 0, 0, 0}, {1, 60, 60, 60}}));
    float last = linear_to_srgb(ramp_color(ramp, look(), 0, 0).r);
    for (int i = 1; i <= 4000; ++i) {
        const float now = linear_to_srgb(ramp_color(ramp, look(), static_cast<float>(i) / 4000.0f, 1.0f / 4000.0f).r);
        CHECK(now >= last - 1e-4f);
        CHECK(now - last < 0.5f / 255.0f);
        last = now;
    }
}

TEST_CASE("色: 壊れた値でも落ちない") {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    Gradient g = gradient({{nan, 1, 2, 3}, {5, 200, 1, 1}});
    g.blend = nan;
    g.hue = nan;
    for (const int count : {-1, 0, 2, 99}) {
        g.count = count;
        const Ramp ramp = make_ramp(g);
        CHECK(ramp.sums.size() == static_cast<std::size_t>(kRampCells) + 1);
    }
}
