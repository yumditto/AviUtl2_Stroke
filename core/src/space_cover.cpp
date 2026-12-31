#include "stroke/space_cover.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>

#include "stroke/share_work.hpp"

namespace stroke {

namespace {

constexpr int kCell = 4;                // 四角の 1 辺 (px)
constexpr double kEdge = 1.0;           // 縁のにじみの分 (px)
constexpr double kMostSlide = 0.3;      // 絵のずれの上限 (px)。0.5 未満なら、補間なしで同じ画素を読む
constexpr float kSameDepth = 2e-4f;     // となりの四角と 1 枚にまとめてよい、奥行きの違い (割合)
constexpr float kSameAway = 0.01f;      // 線の無い所で、まとめてよい違い

using Cell = CoverRoom::Cell;

struct Corner {
    double x = 0, y = 0, nearness = 0;
};

class Grid {
public:
    Grid(const ScreenArea& area, std::vector<Cell>& cells) : area_(area), nx_((area.width + kCell - 1) / kCell), ny_((area.height + kCell - 1) / kCell), cells_(cells) {}

    void clear() { cells_.assign(static_cast<std::size_t>(nx_) * static_cast<std::size_t>(ny_), {}); }

    // 点を順につないだ形に掛かる四角へ、手前のものだけを書く。at = 1 点での 1 / 奥行き、dx・dy = その変わり方
    void add(std::span<const Corner> points, const Corner& at, double dx, double dy) {
        double top = points[0].y, bottom = top, low = points[0].nearness, high = low;
        for (const Corner& p : points) {
            top = std::min(top, p.y);
            bottom = std::max(bottom, p.y);
            low = std::min(low, p.nearness);
            high = std::max(high, p.nearness);
        }
        // 辺。y の小さい方の端から、大きい方の端まで
        struct Edge {
            double top = 0, bottom = 0, x0 = 0, x1 = 0, slope = 0;
        };
        std::array<Edge, 6> edges;
        for (std::size_t i = 0; i < points.size(); ++i) {
            const Corner &p = points[i], &q = points[i + 1 < points.size() ? i + 1 : 0];
            const Corner &up = p.y <= q.y ? p : q, &low_end = p.y <= q.y ? q : p;
            const double height = low_end.y - up.y;
            edges[i] = {up.y, low_end.y, up.x, low_end.x, height > 0.0 ? (low_end.x - up.x) / height : 0.0};
        }
        constexpr double cell = kCell;
        const int first = static_cast<int>(std::clamp((top - kEdge - area_.top) / cell, 0.0, static_cast<double>(ny_)));
        const int last = static_cast<int>(std::floor(std::min((bottom + kEdge - area_.top) / cell, ny_ - 1.0)));
        for (int row = first; row <= last; ++row) {
            // この行に入る、左右の端
            const double y0 = area_.top + row * cell - kEdge, y1 = y0 + cell + kEdge * 2.0;
            double left = 1e30, right = -1e30;
            for (std::size_t k = 0; k < points.size(); ++k) {
                const Edge& e = edges[k];
                if (e.bottom < y0 || e.top > y1) continue;
                const double a = e.top >= y0 ? e.x0 : e.x0 + (y0 - e.top) * e.slope, b = e.bottom <= y1 ? e.x1 : e.x0 + (y1 - e.top) * e.slope;
                left = std::min({left, a, b});
                right = std::max({right, a, b});
            }
            if (left > right) continue;
            const int from = static_cast<int>(std::clamp((left - kEdge - area_.left) / cell, 0.0, static_cast<double>(nx_)));
            const int to = static_cast<int>(std::floor(std::min((right + kEdge - area_.left) / cell, nx_ - 1.0)));
            if (from > to) continue;
            const double start = at.nearness + (area_.top + (row + 0.5) * cell - at.y) * dy + (area_.left + 0.5 * cell - at.x) * dx;
            Cell* const cells = &cells_[index(0, row)];
            for (int i = from; i <= to; ++i) {
                const auto nearness = static_cast<float>(std::clamp(start + i * cell * dx, low, high));
                if (nearness > cells[i].nearness) cells[i] = {nearness, static_cast<float>(dx), static_cast<float>(dy)};
            }
        }
    }

    // 後の部品を書いた表と合わせる
    void join(const Grid& later) {
        for (std::size_t i = 0; i < cells_.size(); ++i) {
            if (later.cells_[i].nearness > cells_[i].nearness) cells_[i] = later.cells_[i];
        }
    }

    // 何も無い所に、近い所の奥行きを広げる
    void spread() {
        std::vector<std::pair<int, int>> from(cells_.size(), {1 << 14, 1 << 14});  // 一番近い、線のある四角までの距離
        for (std::size_t i = 0; i < cells_.size(); ++i) {
            if (cells_[i].nearness > 0.0f) from[i] = {0, 0};
        }
        const auto far = [](const std::pair<int, int>& d) { return d.first * d.first + d.second * d.second; };
        const auto take = [&](int x, int y, int dx, int dy) {
            if (x + dx < 0 || y + dy < 0 || x + dx >= nx_ || y + dy >= ny_) return;
            const std::size_t to = index(x, y), source = index(x + dx, y + dy);
            const std::pair<int, int> d{from[source].first + std::abs(dx), from[source].second + std::abs(dy)};
            if (far(d) >= far(from[to])) return;
            from[to] = d;
            cells_[to] = {cells_[source].nearness, 0.0f, 0.0f};
        };
        for (int y = 0; y < ny_; ++y) {
            for (int x = 0; x < nx_; ++x) {
                for (const auto& d : {std::array{-1, 0}, {0, -1}, {-1, -1}, {1, -1}}) take(x, y, d[0], d[1]);
            }
            for (int x = nx_ - 1; x >= 0; --x) take(x, y, 1, 0);
        }
        for (int y = ny_ - 1; y >= 0; --y) {
            for (int x = nx_ - 1; x >= 0; --x) {
                for (const auto& d : {std::array{1, 0}, {0, 1}, {1, 1}, {-1, 1}}) take(x, y, d[0], d[1]);
            }
            for (int x = 0; x < nx_; ++x) take(x, y, -1, 0);
        }
        away_ = std::move(from);
    }

    void write(std::vector<HostVertex>& out, const View& view) const {
        // 縦に重ねてまとめている途中の四角。左から順に並ぶ
        struct Quad {
            int x0 = 0, x1 = 0, y0 = 0;
            Cell c;  // 左上の四角
            bool alone = false;
        };
        std::vector<Quad> open, now;
        for (int y = 0; y <= ny_; ++y) {
            now.clear();
            const Cell* const row = y < ny_ ? &cells_[index(0, y)] : nullptr;
            for (int x = 0; row && x < nx_;) {
                const Cell& c = row[x];
                if (!(c.nearness > 0.0f)) {
                    ++x;
                    continue;
                }
                const bool alone = away(x, y);
                int end = x + 1;
                while (end < nx_ && alone == away(end, y) && same(c, row[end], end - x, 0, alone)) ++end;
                now.push_back({x, end, y, c, alone});
                x = end;
            }
            auto here = now.begin();
            for (const Quad& above : open) {
                while (here != now.end() && here->x0 < above.x0) ++here;
                const bool joins = here != now.end() && here->x0 == above.x0 && here->x1 == above.x1 && here->alone == above.alone &&
                                   same(above.c, here->c, 0, y - above.y0, above.alone) && same(above.c, here->c, here->x1 - here->x0, y - above.y0, above.alone, true);
                if (joins) *here = above;
                else quad(out, view, above.x0, above.y0, above.x1, y, above.c);
            }
            open.swap(now);
        }
    }

private:
    std::size_t index(int x, int y) const { return static_cast<std::size_t>(y) * static_cast<std::size_t>(nx_) + static_cast<std::size_t>(x); }
    bool away(int x, int y) const {
        if (away_.empty()) return false;
        const auto& d = away_[index(x, y)];
        return d.first + d.second > 1;
    }

    // b を、a から (x, y) 個離れた、a の続きの面とみなせるか。slope_only = 奥行きは確かめ終わっている
    static bool same(const Cell& a, const Cell& b, int x, int y, bool loose, bool only_slide = false) {
        if (!(b.nearness > 0.0f)) return false;
        const float across = a.dx * static_cast<float>(x * kCell), down = a.dy * static_cast<float>(y * kCell), end = a.nearness + across + down;
        const float room = loose ? kSameAway : kSameDepth;
        if (!only_slide && std::abs(end - b.nearness) > room * a.nearness) return false;
        if (!only_slide && std::abs(a.dx - b.dx) + std::abs(a.dy - b.dy) > room * a.nearness / kCell) return false;
        // 本体は、絵の中の場所を奥行きに合わせて補間するので、奥行きの違う四角の真ん中では絵がずれる
        const double wide = (x + 1) * kCell, high = (y + 1) * kCell, length = std::sqrt(wide * wide + high * high);
        return length * (std::abs(across) + std::abs(down)) / (2.0 * std::max(a.nearness + end, 1e-12f)) <= kMostSlide;
    }

    void quad(std::vector<HostVertex>& out, const View& view, int x0, int y0, int x1, int y1, const Cell& c) const {
        const double cx = (x0 + 0.5) * kCell, cy = (y0 + 0.5) * kCell;
        const auto corner = [&](int x, int y) {
            const int px = std::min(x * kCell, area_.width), py = std::min(y * kCell, area_.height);
            const double nearness = std::max(c.nearness + (px - cx) * static_cast<double>(c.dx) + (py - cy) * static_cast<double>(c.dy), c.nearness * 0.25);
            const Vec3 p = view.place(area_.left + px, area_.top + py, 1.0 / nearness);
            return HostVertex{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z), static_cast<float>(px) / static_cast<float>(area_.width),
                              static_cast<float>(py) / static_cast<float>(area_.height), 1.0f};
        };
        const HostVertex q[4] = {corner(x0, y0), corner(x1, y0), corner(x1, y1), corner(x0, y1)};
        for (const int i : {0, 1, 2, 0, 2, 3}) out.push_back(q[i]);
    }

    ScreenArea area_;
    int nx_, ny_;
    std::vector<Cell>& cells_;
    std::vector<std::pair<int, int>> away_;
};

}  // namespace

void cover_picture(std::vector<HostVertex>& out, CoverRoom& room, const SpaceMesh& mesh, const StrokeStyle& style, const View& view, const ScreenArea& area, bool everywhere,
                   std::size_t workers) {
    out.clear();
    if (area.width <= 0 || area.height <= 0) return;
    const double front = view.near_w * 0.5;
    const auto place = [&](double x, double y, double w) {
        const double deep = std::max(w + mesh.base_w, front);
        return Corner{x / deep, y / deep, 1.0 / deep};
    };
    const expand::Look look = look_of(style, 0.0f);
    const auto add = [&](Grid& grid, std::uint32_t i) {
        const expand::Piece& p = mesh.pieces[i];
        const bool body = (p.kind & 255u) == expand::kBody;
        const expand::Node &from = mesh.nodes[p.node], &to = mesh.nodes[body ? p.next : p.node];
        const expand::Place &at = mesh.places[p.node], &next = mesh.places[body ? p.next : p.node];
        const Corner a = place(at.x, at.y, at.w);
        std::array<Corner, 6> ring{};
        const auto corner = [&](unsigned k) {
            const expand::SpaceCorner c = expand::expand_in_space(p, from, to, at, next, mesh.base_w, k, look);
            return place(c.x, c.y, c.w);
        };
        if (body) {
            const Corner b = place(next.x, next.y, next.w);
            const bool even = from.radius == to.radius;
            ring = {corner(1), corner(2), corner(8), corner(11), a, b};  // 右の縁 → 左の縁
            if (!even) ring = {ring[0], ring[1], b, ring[2], ring[3], a};  // 太さが変わる所では、縁が点の真横に来ない
            // 線に沿った変わり方と、幅の向きの変わり方
            const double dx = b.x - a.x, dy = b.y - a.y, length = std::sqrt(dx * dx + dy * dy);
            const double tx = length > 1e-6 ? dx / length : 1.0, ty = length > 1e-6 ? dy / length : 0.0;
            const double along = length > 0.05 ? (b.nearness - a.nearness) / length : 0.0;
            const Corner &right = ring[0], &left = ring[even ? 3 : 4];
            const double wx = right.x - left.x, wy = right.y - left.y, wide = wx * -ty + wy * tx;
            const double across = std::abs(wide) > 0.5 ? (right.nearness - left.nearness - along * (wx * tx + wy * ty)) / wide : 0.0;
            grid.add(std::span(ring).first(even ? 4 : 6), a, along * tx - across * ty, along * ty + across * tx);
            return;
        }
        ring = {a, corner(1), corner(2), corner(5), corner(8), corner(11)};
        // 端と角。点のまわりの面の傾き
        const double w = static_cast<double>(at.w) + mesh.base_w;
        const double ux = (at.ux - a.x * at.uw) / w, uy = (at.uy - a.y * at.uw) / w, vx = (at.vx - a.x * at.vw) / w, vy = (at.vy - a.y * at.vw) / w;
        const double area_of = ux * vy - uy * vx, du = -at.uw / (w * w), dv = -at.vw / (w * w);
        const bool clear = std::abs(area_of) > 1e-9;
        grid.add(ring, a, clear ? (du * vy - dv * uy) / area_of : 0.0, clear ? (dv * ux - du * vx) / area_of : 0.0);
    };
    // 部品を続いた組に分けて別々の表に書き、後で手前のものだけを残す (1 つの表に順に書いたときと同じ結果になる)
    const std::size_t all = mesh.bodies.size(), shares = std::clamp<std::size_t>(all / 2000, 1, std::max<std::size_t>(workers, 1));
    if (room.cells.size() < shares) room.cells.resize(shares);
    std::vector<Grid> grids;
    for (std::size_t k = 0; k < shares; ++k) grids.emplace_back(area, room.cells[k]);
    share_work(
        shares, shares,
        [&](std::size_t k) {
            grids[k].clear();
            for (std::size_t i = all * k / shares; i < all * (k + 1) / shares; ++i) add(grids[k], mesh.bodies[i]);
        },
        1);
    for (std::size_t k = 1; k < shares; ++k) grids[0].join(grids[k]);
    if (everywhere) grids[0].spread();
    grids[0].write(out, view);
}

}  // namespace stroke
