#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <limits>

#include "stroke/layout.hpp"

using namespace stroke;

namespace {

Contour bar(float x, float y, float length, int letter) {
    Contour c;
    c.points.resize(2);
    c.points[0].x = x;
    c.points[1].x = x + length;
    c.points[0].y = c.points[1].y = y;
    c.letter = letter;
    return c;
}

// 長さ 100・300 (文字 0 の 2 本: 100 と 60)・200
std::vector<FlatContour> bars() { return flatten({bar(0, 0, 100, 0), bar(0, 10, 60, 0), bar(0, 20, 300, 1), bar(0, 30, 200, 2)}, 0.05, 1); }

// 見えている長さ。線ごと
std::vector<double> shown(double start, double end, const Order& order, double offset = 0, bool loop = true) {
    Layout l;
    l.trim = {start, end, offset, loop};
    l.order = order;
    std::vector<double> out(4, 0.0);
    for (const FlatContour& c : lay_out(bars(), l, 1, 0.05)) out[static_cast<std::size_t>(c.points[0].p.y / 10.0 + 0.5)] += c.points.back().s;
    return out;
}

void same(const std::vector<double>& a, const std::vector<double>& b) {
    REQUIRE(a.size() == b.size());
    for (std::size_t i = 0; i < a.size(); ++i) CHECK(a[i] == doctest::Approx(b[i]).epsilon(1e-6));
}

}  // namespace

TEST_CASE("順番: 同時は、今までのトリムと同じ") {
    for (const Trim& t : {Trim{}, Trim{0.2, 0.7, 0.1, true}, Trim{0.5, 0.1, -3.0, false}}) {
        for (const Trim& o : order_trims(bars(), t, {})) {
            CHECK(o.start == t.start);
            CHECK(o.end == t.end);
            CHECK(o.offset == t.offset);
            CHECK(o.loop == t.loop);
        }
    }
}

TEST_CASE("順番: 前の文字を描き終わってから、次の文字を描く。速さは同じ") {
    const Order turn{OrderMode::InTurn, OrderUnit::Letter, 1.0, 0};
    // 文字ごとの長さは 100・300・200 で、全部で 600
    same(shown(0, 1, turn), {100, 60, 300, 200});
    same(shown(0, 0.5 / 6, turn), {50, 30, 0, 0});  // 文字の中の線は、一緒に進む
    same(shown(0, 1.0 / 6, turn), {100, 60, 0, 0});
    same(shown(0, 2.5 / 6, turn), {100, 60, 150, 0});
    same(shown(0, 5.0 / 6, turn), {100, 60, 300, 100});
    same(shown(2.0 / 6, 5.0 / 6, turn), {0, 0, 200, 100});  // 初めの方が消える
    same(shown(5.0 / 6, 2.0 / 6, turn), {0, 0, 200, 100});  // 開始と終了が逆でも同じ
}

TEST_CASE("順番: 線ごと") {
    const Order turn{OrderMode::InTurn, OrderUnit::Line, 1.0, 0};
    same(shown(0, 130.0 / 660, turn), {100, 30, 0, 0});
    same(shown(0, 460.0 / 660, turn), {100, 60, 300, 0});
}

TEST_CASE("順番: ずらし 0 では一緒に始まり、間では重なる") {
    same(shown(0, 0.5, {OrderMode::InTurn, OrderUnit::Letter, 0.0, 0}), {100, 60, 150, 150});
    // 始まりは 0・50・200、終わりは 100・350・400
    same(shown(0, 0.25, {OrderMode::InTurn, OrderUnit::Letter, 0.5, 0}), {100, 60, 50, 0});
    same(shown(0, 0.75, {OrderMode::InTurn, OrderUnit::Letter, 0.5, 0}), {100, 60, 250, 100});
}

TEST_CASE("順番: オフセットは全体の中をずれ、ループでは初めの文字へ回り込む") {
    const Order turn{OrderMode::InTurn, OrderUnit::Letter, 1.0, 0};
    same(shown(0, 1.0 / 6, turn, 1.0 / 6), {0, 0, 100, 0});
    same(shown(0, 2.0 / 6, turn, 5.0 / 6), {100, 60, 0, 100});
    same(shown(0, 2.0 / 6, turn, 5.0 / 6, false), {0, 0, 0, 100});
    same(shown(0, 5.0 / 6, turn, 3.0 / 6), {100, 60, 200, 200});  // 1 つの文字の中で、終わりと初めが見える
    same(shown(0, 1, turn, 0.37), {100, 60, 300, 200});
}

TEST_CASE("順番: ランダムはシードだけで決まり、全部の文字を 1 回ずつ描く") {
    std::vector<int> first;
    for (std::uint32_t seed = 0; seed < 24; ++seed) {
        const Order random{OrderMode::Random, OrderUnit::Letter, 1.0, seed};
        const std::vector<double> a = shown(0, 0.1, random);
        same(a, shown(0, 0.1, random));
        same(shown(0, 1, random), {100, 60, 300, 200});
        const int letter = a[0] > 0 ? 0 : a[2] > 0 ? 1 : 2;
        CHECK((a[0] > 0) + (a[2] > 0) + (a[3] > 0) == 1);
        if (std::find(first.begin(), first.end(), letter) == first.end()) first.push_back(letter);
    }
    CHECK(first.size() == 3);  // どの文字も、初めになることがある
}

TEST_CASE("順番: 壊れた値でも、本体を落とさない") {
    const double nan = std::numeric_limits<double>::quiet_NaN(), inf = std::numeric_limits<double>::infinity();
    for (const double v : {nan, inf, -inf, 1e300}) {
        for (const Trim& t : order_trims(bars(), {v, v, v, true}, {OrderMode::InTurn, OrderUnit::Letter, v, 3})) CHECK((std::isnan(t.start) || t.start <= 1.0 || t.start == v));
        lay_out(bars(), {{0, 1, v, true}, {OrderMode::Random, OrderUnit::Line, v, 3}, {}, Along::Whole, Along::Whole, {}}, 1, 0.05);
    }
    CHECK(order_trims({}, {}, {OrderMode::InTurn, OrderUnit::Letter, 1, 0}).empty());
}
