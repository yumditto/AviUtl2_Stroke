#include "stroke/trail.hpp"

#include <algorithm>
#include <cmath>

#include "stroke/bezier.hpp"
#include "stroke/path_edit.hpp"

namespace stroke {

namespace {

constexpr double kStill = 0.01;       // これより近い 2 つの場所は、止まっているとみなす (px)
constexpr double kCornerTurn = 0.15;  // 角とみなす、一番小さい曲がり (ラジアン)
constexpr double kCornerRatio = 2.5;  // 前後の曲がりの何倍なら、角とみなすか

double turn_between(const Vec3& a, const Vec3& b) { return std::atan2(a.x * b.y - a.y * b.x, dot(a, b)); }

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
        const double here = std::abs(turn[i]), near = std::max(std::abs(turn[i - 1]), std::abs(turn[i + 1]));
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

Vec3 GroupMove::apply(const Vec3& p) const {
    const double a = angle * 3.14159265358979323846 / 180.0, c = std::cos(a) * scale, s = std::sin(a) * scale;
    return {p.x * c - p.y * s + x, p.x * s + p.y * c + y, p.z};
}

Vec3 GroupMove::undo(const Vec3& p) const {
    const double a = angle * 3.14159265358979323846 / 180.0, by = scale != 0.0 ? 1.0 / scale : 1.0, c = std::cos(a) * by, s = std::sin(a) * by;
    const double px = p.x - x, py = p.y - y;
    return {px * c + py * s, py * c - px * s, p.z};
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
        if (!std::isfinite(s.x) || !std::isfinite(s.y) || std::abs(s.x) > 1.0e6 || std::abs(s.y) > 1.0e6) {
            finish();
            continue;
        }
        const Vec3 p{s.x, s.y, 0.0};
        if (line.empty() || norm(p - line.back()) > kStill) line.push_back(p);
    }
    finish();
    return out;
}

}  // namespace stroke
