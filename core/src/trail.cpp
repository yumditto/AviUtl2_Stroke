#include "stroke/trail.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "stroke/bezier.hpp"
#include "stroke/path_edit.hpp"

namespace stroke {

namespace {

constexpr double kStill = 0.01;       // これより近い 2 つの場所は、止まっているとみなす (px)
constexpr double kCornerTurn = 0.15;  // 角とみなす、一番小さい曲がり (ラジアン)
constexpr double kCornerRatio = 2.5;  // 前後の曲がりの何倍なら、角とみなすか

double turn_between(const Vec3& a, const Vec3& b) {
    return std::atan2(norm({a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}), dot(a, b));
}

Contour connect(const std::vector<Vec3>& spots) {
    Contour c;
    const std::size_t n = spots.size();
    c.points.resize(n);
    for (std::size_t i = 0; i < n; ++i) set_position(c.points[i], spots[i]);
    if (n < 3) return c;
    std::vector<Vec3> way(n - 1);
    std::vector<double> length(n - 1), turn(n, 0.0);
    for (std::size_t i = 0; i + 1 < n; ++i) {
        length[i] = norm(spots[i + 1] - spots[i]);
        way[i] = unit(spots[i + 1] - spots[i]);
    }
    for (std::size_t i = 1; i + 1 < n; ++i) turn[i] = turn_between(way[i - 1], way[i]);
    const auto corner = [&](std::size_t i) {
        const double here = turn[i], near = std::max(turn[i - 1], turn[i + 1]);
        return here > kCornerTurn && (here > near * kCornerRatio || here > 2.6);
    };
    // 3 つの場所を通る円の、真ん中の場所での向き。handle の長さは、区間の 1/3
    std::vector<Vec3> along(n);
    std::vector<bool> smooth(n, false);
    for (std::size_t i = 1; i + 1 < n; ++i) {
        smooth[i] = !corner(i);
        if (smooth[i]) along[i] = unit(way[i - 1] * length[i] + way[i] * length[i - 1]);
        smooth[i] = smooth[i] && norm(along[i]) > 0.5;
    }
    // 区間の端の向き。角と線の端では、反対の端の向きを区間に対して折り返す (円の続きになる)
    const auto mirrored = [](const Vec3& d, const Vec3& chord) { return chord * (2.0 * dot(d, chord)) - d; };
    for (std::size_t i = 0; i + 1 < n; ++i) {
        const Vec3 from = smooth[i] ? along[i] : smooth[i + 1] ? mirrored(along[i + 1], way[i]) : way[i];
        const Vec3 to = smooth[i + 1] ? along[i + 1] : smooth[i] ? mirrored(along[i], way[i]) : way[i];
        set_out_handle(c.points[i], from * (length[i] / 3.0));
        set_in_handle(c.points[i + 1], to * (-length[i] / 3.0));
    }
    for (std::size_t i = 1; i + 1 < n; ++i) {
        if (smooth[i]) c.points[i].flags |= kPointSmooth;
    }
    return c;
}

}  // namespace

TurnMatch match_turn_order(const float (&m)[4][4], std::span<const GroupMove> outer_first) {
    constexpr Vec3 kProbes[] = {{0, 0, 0}, {100, 0, 0}, {0, 100, 0}, {0, 0, 100}};
    // 行列は、列に点を掛ける並びと、行に点を掛ける並び (DirectXMath) のどちらか。合う方を使う
    const auto placed = [&](const Vec3& p, bool rows) {
        const auto at = [&](int r) {
            const auto v = [&](int c) { return static_cast<double>(rows ? m[c][r] : m[r][c]); };
            return v(0) * p.x + v(1) * p.y + v(2) * p.z + v(3);
        };
        return Vec3{at(0), at(1), at(2)};
    };
    TurnMatch best;
    double second = std::numeric_limits<double>::infinity();
    best.error = second;
    for (int i = 0; i < kTurnOrderCount; ++i) {
        const auto order = static_cast<TurnOrder>(i);
        Move3 all;
        for (const GroupMove& g : outer_first) all = all * g.move(order);
        double error = std::numeric_limits<double>::infinity();
        for (const bool rows : {false, true}) {
            double most = 0.0;
            for (const Vec3& p : kProbes) most = std::max(most, norm(placed(p, rows) - all.at(p)));
            if (std::isfinite(most)) error = std::min(error, most);
        }
        if (error < best.error - 0.01) {
            second = best.error;
            best = {order, error, false};
        } else {
            second = std::min(second, error);
        }
    }
    best.only = second > best.error + 0.5;
    return best;
}

Path trail_path(const std::vector<TrailSpot>& spots) {
    Path out;
    std::vector<Vec3> line;
    const auto finish = [&] {
        if (line.empty()) return;
        Contour c = connect(line);
        c.letter = static_cast<int>(out.size());
        out.push_back(std::move(c));
        line.clear();
    };
    for (const TrailSpot& s : spots) {
        if (s.cut) finish();
        if (!(std::abs(s.x) <= 1.0e6 && std::abs(s.y) <= 1.0e6 && std::abs(s.z) <= 1.0e6)) {
            finish();
            continue;
        }
        const Vec3 p{s.x, s.y, s.z};
        if (line.empty() || norm(p - line.back()) > kStill) line.push_back(p);
    }
    finish();
    return out;
}

}  // namespace stroke
