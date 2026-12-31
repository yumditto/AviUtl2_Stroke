#include "stroke/space_cover.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

#include "stroke/share_work.hpp"

namespace stroke {

namespace {

constexpr int kCell = 4;                // 四角の 1 辺 (px)
constexpr double kEdge = 1.0;           // 縁のにじみの分 (px)
constexpr double kMostSlide = 0.3;      // 絵のずれの上限 (px)。0.5 未満なら、補間なしで同じ画素を読む
constexpr float kSameDepth = 2e-4f;     // となりの四角と 1 枚にまとめてよい、奥行きの違い (割合)
constexpr float kSameAway = 0.01f;      // 線の無い所で、まとめてよい違い

// 四角 1 つ。奥行きは、画面の上でまっすぐに変わる「1 / 奥行き」で持つ
struct Cell {
    float nearness = 0;    // 四角の真ん中。0 = 何も無い
    float dx = 0, dy = 0;  // 1px あたりの変わり方
};

struct Corner {
    double x = 0, y = 0, nearness = 0;
};

class Grid {
public:
    Grid(const ScreenArea& area) : area_(area), nx_((area.width + kCell - 1) / kCell), ny_((area.height + kCell - 1) / kCell) {
        cells_.resize(static_cast<std::size_t>(nx_) * static_cast<std::size_t>(ny_));
    }

    // 点を順につないだ形に掛かる四角へ、手前のものだけを書く。at = 1 点での 1 / 奥行き、dx・dy = その変わり方
    void add(const std::array<Corner, 6>& points, const Corner& at, double dx, double dy) {
        double top = points[0].y, bottom = top, low = points[0].nearness, high = low;
        for (const Corner& p : points) {
            top = std::min(top, p.y);
            bottom = std::max(bottom, p.y);
            low = std::min(low, p.nearness);
            high = std::max(high, p.nearness);
        }
        constexpr double cell = kCell;
        const int first = static_cast<int>(std::clamp((top - kEdge - area_.top) / cell, 0.0, static_cast<double>(ny_)));
        const int last = static_cast<int>(std::floor(std::min((bottom + kEdge - area_.top) / cell, ny_ - 1.0)));
        for (int row = first; row <= last; ++row) {
            // この行に入る、左右の端
            const double y0 = area_.top + row * cell - kEdge, y1 = y0 + cell + kEdge * 2.0;
            double left = 1e30, right = -1e30;
            const Corner* p = &points.back();
            for (const Corner& q : points) {
                const auto touch = [&](double x) {
                    left = std::min(left, x);
                    right = std::max(right, x);
                };
                if (q.y >= y0 && q.y <= y1) touch(q.x);
                for (const double y : {y0, y1}) {
                    if ((p->y < y) != (q.y < y)) touch(p->x + (q.x - p->x) * (y - p->y) / (q.y - p->y));
                }
                p = &q;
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
        // 縦に重ねてまとめている途中の四角 (左の端の列ごと)
        struct Quad {
            int x0 = 0, x1 = 0, y0 = 0;
            Cell c;  // 左上の四角
        };
        std::vector<Quad> open(static_cast<std::size_t>(nx_)), now(open.size());
        const auto finish = [&](const Quad& q, int y1) { quad(out, view, q.x0, q.y0, q.x1, y1, q.c); };
        for (int y = 0; y <= ny_; ++y) {
            std::fill(now.begin(), now.end(), Quad{});
            for (int x = 0; y < ny_ && x < nx_;) {
                const Cell c = cells_[index(x, y)];
                if (!(c.nearness > 0.0f)) {
                    ++x;
                    continue;
                }
                const bool alone = away(x, y);
                int end = x + 1;
                while (end < nx_ && alone == away(end, y) && same(c, cells_[index(end, y)], end - x, 0, alone)) ++end;
                now[static_cast<std::size_t>(x)] = {x, end, y, c};
                x = end;
            }
            for (std::size_t x = 0; x < open.size(); ++x) {
                Quad &above = open[x], &here = now[x];
                if (above.x1 == 0) continue;
                const bool joins = here.x1 == above.x1 && away(here.x0, y) == away(above.x0, y - 1) &&
                                   same(above.c, here.c, 0, y - above.y0, away(here.x0, y)) && same(above.c, here.c, here.x1 - here.x0, y - above.y0, away(here.x0, y), true);
                if (joins) here = above;
                else finish(above, y);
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
        const double length = std::hypot((x + 1) * kCell, (y + 1) * kCell);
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
    std::vector<Cell> cells_;
    std::vector<std::pair<int, int>> away_;
};

}  // namespace

void cover_picture(std::vector<HostVertex>& out, const SpaceMesh& mesh, const StrokeStyle& style, const View& view, const ScreenArea& area, bool everywhere,
                   std::size_t workers) {
    out.clear();
    if (area.width <= 0 || area.height <= 0) return;
    const double front = view.near_w * 0.5;
    const auto place = [&](double x, double y, double w) {
        const double deep = std::max(w + mesh.base_w, front);
        return Corner{x / deep, y / deep, 1.0 / deep};
    };
    const auto add = [&](Grid& grid, std::uint32_t i) {
        const expand::Piece& p = mesh.pieces[i];
        const expand::Place& at = mesh.places[p.node];
        const Corner a = place(at.x, at.y, at.w);
        std::array<Corner, 6> ring{};
        const auto corner = [&](unsigned k) {
            const expand::SpaceCorner c = space_corner(mesh, style, i, k);
            return place(c.x, c.y, c.w);
        };
        if ((p.kind & 255u) == expand::kBody) {
            const expand::Place& next = mesh.places[p.next];
            const Corner b = place(next.x, next.y, next.w);
            ring = {corner(1), corner(2), b, corner(8), corner(11), a};  // 右の縁 → 次の点 → 左の縁 → この点
            // 線に沿った変わり方と、幅の向きの変わり方
            const double dx = b.x - a.x, dy = b.y - a.y, length = std::sqrt(dx * dx + dy * dy);
            const double tx = length > 1e-6 ? dx / length : 1.0, ty = length > 1e-6 ? dy / length : 0.0;
            const double along = length > 0.05 ? (b.nearness - a.nearness) / length : 0.0;
            const double wx = ring[0].x - ring[4].x, wy = ring[0].y - ring[4].y, wide = wx * -ty + wy * tx;
            const double across = std::abs(wide) > 0.5 ? (ring[0].nearness - ring[4].nearness - along * (wx * tx + wy * ty)) / wide : 0.0;
            grid.add(ring, a, along * tx - across * ty, along * ty + across * tx);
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
    std::vector<Grid> grids(shares, Grid(area));
    share_work(
        shares, shares,
        [&](std::size_t k) {
            for (std::size_t i = all * k / shares; i < all * (k + 1) / shares; ++i) add(grids[k], mesh.bodies[i]);
        },
        1);
    for (std::size_t k = 1; k < shares; ++k) grids[0].join(grids[k]);
    if (everywhere) grids[0].spread();
    grids[0].write(out, view);
}

}  // namespace stroke
