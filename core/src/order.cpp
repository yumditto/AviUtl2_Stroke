// 何本もの線を、順番に・ばらばらの順番で描く (docs/s5-sources.md)
#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>

#include "stroke/layout.hpp"
#include "stroke/noise.hpp"

namespace stroke {

std::vector<Trim> order_trims(const std::vector<FlatContour>& lines, const Trim& trim, const Order& order) {
    std::vector<Trim> out(lines.size(), trim);
    if (order.mode == OrderMode::Together || lines.empty()) return out;

    // まとまりに分ける。まとまりを描く時間は、中で一番長い線の長さ
    struct Unit {
        int key = 0;
        double length = 0, start = 0;
    };
    std::vector<Unit> units;
    std::vector<std::size_t> unit_of(lines.size());
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const int key = order.unit == OrderUnit::Letter ? lines[i].letter : lines[i].line;
        std::size_t u = units.empty() || units.back().key != key ? 0 : units.size() - 1;
        while (u < units.size() && units[u].key != key) ++u;
        if (u == units.size()) units.push_back({key, 0, 0});
        unit_of[i] = u;
        if (!lines[i].points.empty()) units[u].length = std::max(units[u].length, lines[i].points.back().s);
    }
    if (units.size() < 2) return out;

    std::vector<std::size_t> turn(units.size());
    std::iota(turn.begin(), turn.end(), std::size_t{0});
    if (order.mode == OrderMode::Random) {
        const auto place = [&](std::size_t u) { return noise(order.seed, static_cast<std::uint32_t>(u), 0); };
        std::stable_sort(turn.begin(), turn.end(), [&](std::size_t a, std::size_t b) { return place(a) < place(b); });
    }
    const double shift = std::isfinite(order.shift) ? std::clamp(order.shift, 0.0, 1.0) : 1.0;
    double start = 0.0, all = 0.0;
    for (const std::size_t u : turn) {
        units[u].start = start;
        all = std::max(all, start + units[u].length);
        start += units[u].length * shift;
    }
    if (!(all > 0.0)) return out;

    const auto sane = [](double v, double fallback) { return std::isfinite(v) ? v : fallback; };
    double a = std::clamp(sane(trim.start, 0.0), 0.0, 1.0), b = std::clamp(sane(trim.end, 1.0), 0.0, 1.0);
    if (a > b) std::swap(a, b);
    const double size = b - a;
    const double offset = std::clamp(sane(trim.offset, 0.0), -1.0e6, 1.0e6);
    if (!(size > 0.0)) return out;
    a += offset;
    if (trim.loop) a -= std::floor(a);
    b = a + size;

    // 全体の中の位置 t を、まとまり u の中の位置 (0〜1) にする
    const auto place = [&](double t, const Unit& u) {
        const double at = t * all - u.start;
        const double p = u.length > 0.0 ? at / u.length : (at > 0.0 ? 1.0 : 0.0);
        return p < 1e-9 ? 0.0 : p > 1.0 - 1e-9 ? 1.0 : p;
    };
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const Unit& u = units[unit_of[i]];
        Trim t{0.0, 1.0, 0.0, trim.loop};
        if (trim.loop && size >= 1.0) {
            // 全部見えている
        } else if (trim.loop && b > 1.0) {  // 全体の終わりから初めへ回り込む
            const double from = place(a, u), to = place(b - 1.0, u);
            if (from > to) t = {0.0, 1.0 - from + to, from, true};
        } else {
            t = {place(a, u), place(b, u), 0.0, trim.loop};
        }
        out[i] = t;
    }
    return out;
}

}  // namespace stroke
