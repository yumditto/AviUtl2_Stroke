// 文字の輪郭の重なりをまとめる (docs/s5-sources.md)。
// つながり方は Clipper2 に折れ線で決めてもらい、残った所を元の曲線に戻す。折れ線のまま使うと、太い線の縁がカクカクする
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

#include "clipper2/clipper.engine.h"
#include "stroke/outline.hpp"

namespace stroke {

namespace {

constexpr double kGrid = 1024.0;  // 整数の座標にするときの倍率

struct Spot {
    double x = 0, y = 0;
};

// 折れ線の 1 区間。curve 番目の曲線の、t0〜t1
struct Edge {
    Spot a, b;
    std::size_t curve = 0;
    double t0 = 0, t1 = 1;
};

// 残った線の一部。curve 番目の曲線を from から to へたどる (from > to なら逆向き)
struct Run {
    std::size_t curve = 0;
    double from = 0, to = 0;
};

// 点が区間からどれだけ離れているか (2 乗) と、区間の中の場所
double away(const Edge& e, const Spot& q, double& part) {
    const double dx = e.b.x - e.a.x, dy = e.b.y - e.a.y, n = dx * dx + dy * dy;
    part = n > 0.0 ? std::clamp(((q.x - e.a.x) * dx + (q.y - e.a.y) * dy) / n, 0.0, 1.0) : 0.0;
    const double x = q.x - e.a.x - dx * part, y = q.y - e.a.y - dy * part;
    return x * x + y * y;
}

Cubic piece_of(const Cubic& c, double from, double to) {
    if (from > to) {
        const Cubic r = piece_of(c, to, from);
        return {r.p1, r.c2, r.c1, r.p0};
    }
    Cubic part = to < 1.0 ? split_at(c, to).first : c;
    return from > 0.0 ? split_at(part, from / to).second : part;
}

}  // namespace

Path merge_overlaps(const Path& outline, double tolerance) {
    std::vector<Cubic> curves;
    std::vector<Edge> edges;
    Clipper2Lib::Paths64 input;
    std::size_t corners = 0;
    for (const Contour& c : outline) {
        const std::size_t n = c.points.size();
        if (n < 2) continue;
        Clipper2Lib::Path64 ring;
        for (std::size_t i = 0; i < n; ++i) {
            const Cubic s = segment_between(c.points[i], c.points[(i + 1) % n]);
            // 曲線のずれは、2 階の差 × 3/4 ÷ 分ける数² より小さい (Wang の式)
            const double bend = std::max(norm(s.p0 - s.c1 * 2.0 + s.c2), norm(s.c1 - s.c2 * 2.0 + s.p1));
            const int count = std::clamp(static_cast<int>(std::ceil(std::sqrt(bend * 0.75 / std::max(tolerance, 1e-6)))), 1, 64);
            for (int k = 0; k < count; ++k) {
                const double t0 = static_cast<double>(k) / count, t1 = static_cast<double>(k + 1) / count;
                const Vec3 a = point_at(s, t0), b = point_at(s, t1);
                edges.push_back({{a.x, a.y}, {b.x, b.y}, curves.size(), t0, t1});
                ring.emplace_back(static_cast<std::int64_t>(std::llround(a.x * kGrid)), static_cast<std::int64_t>(std::llround(a.y * kGrid)));
            }
            curves.push_back(s);
        }
        // 続けて同じ点になった所を除いて数える (Clipper2 も除くので、後で数を比べられる)
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const auto &p = ring[i], &q = ring[(i + 1) % ring.size()];
            if (p.x != q.x || p.y != q.y) ++corners;
        }
        input.push_back(std::move(ring));
    }
    if (input.empty()) return outline;

    Clipper2Lib::Clipper64 clipper;
    clipper.PreserveCollinear(true);
    clipper.AddSubject(input);
    Clipper2Lib::Paths64 merged;
    if (!clipper.Execute(Clipper2Lib::ClipType::Union, Clipper2Lib::FillRule::NonZero, merged)) return outline;
    std::size_t kept = 0;
    for (const auto& ring : merged) kept += ring.size();
    if (merged.size() == input.size() && kept == corners) return outline;  // 重なっていない

    Path out;
    const double far = std::max(tolerance, 4.0 / kGrid);
    for (const auto& ring : merged) {
        const std::size_t n = ring.size();
        std::vector<Run> runs;
        std::size_t last = std::numeric_limits<std::size_t>::max();
        for (std::size_t i = 0; i < n; ++i) {
            const Spot a{static_cast<double>(ring[i].x) / kGrid, static_cast<double>(ring[i].y) / kGrid};
            const Spot b{static_cast<double>(ring[(i + 1) % n].x) / kGrid, static_cast<double>(ring[(i + 1) % n].y) / kGrid};
            // 両端がどちらも乗っている、元の区間。同じ場所に 2 本あるときは、前と同じ曲線を選ぶ
            double best = far * far;
            const Edge* found = nullptr;
            double from = 0, to = 0;
            for (const Edge& e : edges) {
                double pa = 0, pb = 0;
                const double d = std::max(away(e, a, pa), away(e, b, pb)) + (e.curve == last ? 0.0 : 1e-9);
                if (d >= best || pa == pb) continue;
                best = d;
                found = &e;
                from = e.t0 + (e.t1 - e.t0) * pa;
                to = e.t0 + (e.t1 - e.t0) * pb;
            }
            if (!found) continue;
            last = found->curve;
            if (!runs.empty() && runs.back().curve == last && std::abs(runs.back().to - from) < 1e-3 && (runs.back().to > runs.back().from) == (to > from)) {
                runs.back().to = to;
            } else {
                runs.push_back({last, from, to});
            }
        }
        // 輪の初めと終わりが、同じ曲線の途中のとき
        if (runs.size() > 1 && runs.front().curve == runs.back().curve && std::abs(runs.back().to - runs.front().from) < 1e-3 &&
            (runs.front().to > runs.front().from) == (runs.back().to > runs.back().from)) {
            runs.front().from = runs.back().from;
            runs.pop_back();
        }
        if (runs.empty()) continue;
        const auto snap = [](double t) { return t < 2e-3 ? 0.0 : t > 1.0 - 2e-3 ? 1.0 : t; };
        for (Run& r : runs) r = {r.curve, snap(r.from), snap(r.to)};
        std::erase_if(runs, [](const Run& r) { return r.from == r.to; });
        // 元の輪郭の初めの点に近い所から始める
        const auto first = std::min_element(runs.begin(), runs.end(), [](const Run& a, const Run& b) {
            return a.curve < b.curve || (a.curve == b.curve && std::min(a.from, a.to) < std::min(b.from, b.to));
        });
        std::rotate(runs.begin(), first, runs.end());

        ContourBuilder line;
        std::vector<Cubic> parts;
        for (const Run& r : runs) parts.push_back(piece_of(curves[r.curve], r.from, r.to));
        const std::size_t count = parts.size();
        for (std::size_t i = 0; i < count; ++i) {  // 交わる所は、2 本の曲線の真ん中に合わせる
            Cubic &a = parts[i], &b = parts[(i + 1) % count];
            const Vec3 m = (a.p1 + b.p0) * 0.5;
            a.p1 = b.p0 = m;
        }
        for (std::size_t i = 0; i < count; ++i) {
            if (i == 0) line.move_to(parts[0].p0);
            line.cubic_to(parts[i].c1, parts[i].c2, parts[i].p1);
        }
        Contour c = line.finish(true);
        if (c.points.size() < 2) continue;
        c.letter = outline.front().letter;
        out.push_back(std::move(c));
    }
    return out;
}

}  // namespace stroke
