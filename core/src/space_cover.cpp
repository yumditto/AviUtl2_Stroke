#include "stroke/space_cover.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>

#include "stroke/share_work.hpp"
#include "stroke/stroke_expand.hpp"

namespace stroke {

namespace {

constexpr int kCell = 4;  // 四角の 1 辺 (px)
constexpr std::size_t kPixels = static_cast<std::size_t>(kCell * kCell);
constexpr int kBand = 24;               // 板を作るときに、1 つのスレッドが受け持つ四角の行の数。スレッドの数が違っても、同じ板になるように決めておく
constexpr float kFlat = 1e-3f;          // 1 つの面とみなしてよい、奥行きのずれ (割合)
constexpr double kMostSlide = 0.3;      // 絵のずれの上限 (px)。0.5 未満なら、補間なしで同じ画素を読む
constexpr float kSameDepth = 2e-4f;     // となりの四角と 1 枚にまとめてよい、奥行きの違い (割合)
constexpr float kSameAway = 0.01f;      // 線の無い所で、まとめてよい違い
constexpr float kSameStep = 5e-3f;      // となりの画素と、同じ面とみなす違い
constexpr int kLongest = 64;            // 画素ごとに分ける所で、1 枚にまとめる長さ (px)
// 画素ごとに分ける四角の数の上限。超えると板が増えて重いので、まず境い目の画素を 2 枚に分けるのをやめ、次は四角ごとに手前の線に合わせる
constexpr std::size_t kMostSplit = 2500, kMostBroken = 8000;
constexpr float kApart = 0.01f;         // 近くの画素が、奥の別の線だとみなす違い
// cover_share() の値 (0〜255)。絵では、手前の線の中身が縁より 1/4 px 細いので、縁から 0.75px 内側までは、奥の線の色が混ざる
constexpr int kPure = 213;              // これ以上なら、ほかの線の色が混ざっていない
constexpr int kInside = 170;            // これ以上なら、画素の全部を覆っている (0.5px 内側)
constexpr float kSameShare = 0.02f;     // 1 枚の板で、濃さがまっすぐ変わっているとみなす違い

// 四角の種類 (CoverRoom::kinds)
constexpr std::uint8_t kPlane = 0;   // 1 つの面 (何も無い四角も)
constexpr std::uint8_t kBroken = 1;  // 1 つの面とみなせない
constexpr std::uint8_t kSeam = 2;    // 1 つの面だが、奥の線との境い目の画素がある

using Cell = CoverRoom::Cell;

// 四角の中の画素の、1 / 奥行き。0 = 線が無い
using Block = std::array<float, kPixels>;

// 画素 1 つ分の板。色は、(x, y) だけ離れた画素から取る
struct Dot {
    float nearness = 0;
    float share = 1;  // 濃さ
    int x = 0, y = 0;
};

// 2 つの線の境い目の画素の、手前の線と奥の線
struct Seam {
    Dot front, back;
    bool found = false;   // 奥の線がある
    bool inside = false;  // 手前の線だけの画素と、奥の線だけの画素が、近くにある
};

// 画素の横の並び。縦にも、同じ幅で続く間はまとめる
struct Strip {
    int x0 = 0, x1 = 0, y0 = 0, y1 = 0;
    Dot from;                               // 左上の画素
    float slope = 0, down = 0;              // 1 / 奥行き の、右・下へ 1px の変わり方
    float share_slope = 0, share_down = 0;  // 濃さの変わり方
};

// 画素の横 1 行の、板を置く所
struct Row {
    std::vector<int> at;  // 左から順に
    std::vector<Dot> dots;
    void clear() {
        at.clear();
        dots.clear();
    }
    void add(int x, const Dot& d) {
        at.push_back(x);
        dots.push_back(d);
    }
};

// 横に並んだ 4 画素の、どれに線があるか (4 ビット) ごとの、数と、x・x² の合計
struct RowSum {
    int count = 0, x = 0, xx = 0;
};
constexpr std::array<RowSum, 16> kRowSums = [] {
    std::array<RowSum, 16> sums{};
    for (unsigned m = 0; m < 16u; ++m) {
        for (int x = 0; x < kCell; ++x) {
            if (((m >> x) & 1u) == 0u) continue;
            ++sums[m].count;
            sums[m].x += x;
            sums[m].xx += x * x;
        }
    }
    return sums;
}();

// 本体は、絵の中の場所を奥行きに合わせて補間するので、奥行きの違う四角の真ん中では絵がずれる。ずれすぎるか。
// change = 端から端までの 1 / 奥行き の変わり方、sum = 両端の和
bool slides(int width, int height, float change, float sum) {
    const double wide = width, high = height, c = static_cast<double>(change), most = 2.0 * kMostSlide * std::max(static_cast<double>(sum), 1e-12);
    return (wide * wide + high * high) * c * c > most * most;
}

// 線のある画素に、面を 1 つ当てはめる。どの画素もほとんどずれなければ true
bool fit(const Block& block, Cell& to) {
    unsigned mask = 0;
    for (std::size_t i = 0; i < kPixels; ++i) mask |= (block[i] > 0.0f ? 1u : 0u) << i;
    if (mask == 0u) return false;
    int count = 0, x = 0, y = 0, xx = 0, xy = 0, yy = 0;
    for (int j = 0; j < kCell; ++j) {
        const RowSum& r = kRowSums[(mask >> (j * kCell)) & 15u];
        count += r.count;
        x += r.x;
        xx += r.xx;
        y += j * r.count;
        xy += j * r.x;
        yy += j * j * r.count;
    }
    std::array<float, kCell> row{}, column{};
    for (std::size_t j = 0; j < kCell; ++j) {
        for (std::size_t i = 0; i < kCell; ++i) {
            row[j] += block[j * kCell + i];
            column[i] += block[j * kCell + i];
        }
    }
    const float sum = row[0] + row[1] + row[2] + row[3], sum_x = column[1] + 2.0f * column[2] + 3.0f * column[3], sum_y = row[1] + 2.0f * row[2] + 3.0f * row[3];
    const float one = 1.0f / static_cast<float>(count), mx = static_cast<float>(x) * one, my = static_cast<float>(y) * one, mean = sum * one;
    const float vx = static_cast<float>(xx) - static_cast<float>(x) * mx, vy = static_cast<float>(yy) - static_cast<float>(y) * my, vxy = static_cast<float>(xy) - static_cast<float>(x) * my;
    const float nx = sum_x - mx * sum, ny = sum_y - my * sum, all = vx * vy - vxy * vxy;
    float dx = 0.0f, dy = 0.0f;
    if (all > 0.1f) {
        dx = (nx * vy - ny * vxy) / all;
        dy = (ny * vx - nx * vxy) / all;
    } else if (vx + vy > 0.1f) {  // 画素が 1 列に並んでいるときは、その向きの変わり方だけ
        dx = nx / (vx + vy);
        dy = ny / (vx + vy);
    }
    const float corner = mean - mx * dx - my * dy;
    float worst = 0.0f, high = 0.0f;
    for (std::size_t j = 0; j < kCell; ++j) {
        const float left = corner + static_cast<float>(j) * dy;
        for (std::size_t i = 0; i < kCell; ++i) {
            const float n = block[j * kCell + i], off = std::abs(left + static_cast<float>(i) * dx - n);
            worst = std::max(worst, n > 0.0f ? off : 0.0f);
            high = std::max(high, n);
        }
    }
    constexpr float middle = static_cast<float>(kCell - 1) * 0.5f;
    to = {std::clamp(corner + middle * (dx + dy), mean * 0.5f, mean * 2.0f), dx, dy};
    return worst <= kFlat * high && !slides(kCell, kCell, (std::abs(dx) + std::abs(dy)) * static_cast<float>(kCell), to.nearness * 2.0f);
}

// 手前の線だけの面
Cell front_plane(Block block) {
    const float most = *std::max_element(block.begin(), block.end());
    for (float& n : block) n = n > most * 0.98f ? n : 0.0f;
    Cell c;
    return fit(block, c) ? c : Cell{most, 0.0f, 0.0f};
}

// 線の無い画素に、四角の中の一番近い線の奥行きを入れる
void fill(Block& block) {
    const Block from = block;
    for (int i = 0; i < kCell * kCell; ++i) {
        if (from[static_cast<std::size_t>(i)] > 0.0f) continue;
        int best = 1 << 20;
        for (int k = 0; k < kCell * kCell; ++k) {
            if (!(from[static_cast<std::size_t>(k)] > 0.0f)) continue;
            const int x = i % kCell - k % kCell, y = i / kCell - k / kCell, d = x * x + y * y;
            if (d >= best) continue;
            best = d;
            block[static_cast<std::size_t>(i)] = from[static_cast<std::size_t>(k)];
        }
    }
}

// b を、a から (x, y) 個離れた、a の続きの面とみなせるか。slide_only = 奥行きは確かめ終わっている
bool same(const Cell& a, const Cell& b, int x, int y, bool loose, bool slide_only = false) {
    if (!(b.nearness > 0.0f)) return false;
    const float across = a.dx * static_cast<float>(x * kCell), down = a.dy * static_cast<float>(y * kCell), end = a.nearness + across + down;
    const float room = loose ? kSameAway : kSameDepth;
    if (!slide_only && std::abs(end - b.nearness) > room * a.nearness) return false;
    if (!slide_only && std::abs(a.dx - b.dx) + std::abs(a.dy - b.dy) > room * a.nearness / kCell) return false;
    return !slides((x + 1) * kCell, (y + 1) * kCell, std::abs(across) + std::abs(down), a.nearness + end);
}

// 下の並び here を、上の板 above に続ける。続かなければ false
bool join(const Strip& above, Strip& here) {
    if (here.x1 != above.x1 || here.y0 != above.y1 || here.y1 - above.y0 > kLongest || here.from.x != above.from.x || here.from.y != above.from.y) return false;
    const auto length = static_cast<float>(here.x1 - here.x0), rows = static_cast<float>(here.y0 - above.y0);
    const bool second = above.y1 - above.y0 == 1;
    const float near_by = above.from.nearness, down = second ? here.from.nearness - near_by : above.down;
    const float share_down = second ? here.from.share - above.from.share : above.share_down;
    if (std::abs(here.from.nearness - (near_by + down * rows)) > kSameDepth * near_by) return false;
    if (second && std::abs(down) > kSameStep * near_by) return false;
    if (std::abs(here.slope - above.slope) * length > kSameDepth * near_by) return false;
    if (std::abs(here.from.share - (above.from.share + share_down * rows)) > kSameShare || std::abs(here.share_slope - above.share_slope) * length > kSameShare) return false;
    const float change = std::abs(down) * (rows + 1.0f) + std::abs(above.slope) * length;
    if (slides(here.x1 - here.x0, here.y1 - above.y0, change, near_by * 2.0f)) return false;
    const int bottom = here.y1;
    here = above;
    here.down = down;
    here.share_down = share_down;
    here.y1 = bottom;
    return true;
}

class Grid {
public:
    Grid(CoverRoom& room, const DepthPicture& depth, const ScreenArea& area)
        : depth_(depth), area_(area), nx_((area.width + kCell - 1) / kCell), ny_((area.height + kCell - 1) / kCell),
          unit_(static_cast<float>(1.0 / (static_cast<double>(expand::kCoverShare) * std::max(depth.front, 1e-6)))), room_(room), cells_(room.cells), kinds_(room.kinds) {
        const std::size_t size = static_cast<std::size_t>(nx_) * static_cast<std::size_t>(ny_);
        cells_.resize(size);
        kinds_.resize(size);
        room_.high.resize(depth.share ? size : 0);
        room_.low.resize(depth.share ? size : 0);
        split_ = depth.share != nullptr;
    }

    int rows() const { return ny_; }
    int bands() const { return (ny_ + kBand - 1) / kBand; }

    // 四角の横 1 行を読んで、面を当てはめる。戻り値は、1 つの面とみなせない四角の数
    std::size_t read(int y) {
        std::size_t count = 0;
        Block block;
        for (int x = 0; x < nx_; ++x) {
            const std::size_t at = index(x, y);
            cells_[at] = {};
            kinds_[at] = kPlane;
            if (!load(x, y, block, at)) continue;
            if (fit(block, cells_[at])) continue;
            kinds_[at] = kBroken;
            ++count;
        }
        return count;
    }

    // 1 つの面とみなした四角のうち、奥の線との境い目の画素があるもの。全部の行を読んだ後に呼ぶ
    std::size_t find_seams(int y) {
        std::size_t count = 0;
        for (int x = 0; x < nx_; ++x) {
            const std::size_t at = index(x, y);
            if (!(cells_[at].nearness > 0.0f) || kinds_[at] != kPlane || !deeper_around(x, y) || !has_seam(x, y)) continue;
            kinds_[at] = kSeam;
            ++count;
        }
        return count;
    }

    // 画素ごとに分ける四角が多すぎるとき。all = 1 つの面とみなせない四角も、手前の線の面にする
    void simplify(int y, bool all) {
        Block block;
        for (int x = 0; x < nx_; ++x) {
            const std::size_t at = index(x, y);
            if (all && kinds_[at] == kBroken && load(x, y, block)) cells_[at] = front_plane(block);
            if (all || kinds_[at] == kSeam) kinds_[at] = kPlane;
        }
    }
    void join_seams() { split_ = false; }  // 境い目の画素を 2 枚に分けない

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

    // 四角の行 kBand 本分の板。last = 手前の線の縁の板 (ほかの板の後に描く)
    void write(int band, std::vector<HostVertex>& out, std::vector<HostVertex>& last, const View& view) const {
        out.clear();
        last.clear();
        const int from = band * kBand, to = std::min(from + kBand, ny_);
        write_planes(from, to, out, view);
        write_broken(from, to, out, last, view);
    }

private:
    // 1 つの面とみなせる四角
    void write_planes(int from, int to, std::vector<HostVertex>& out, const View& view) const {
        // 縦に重ねてまとめている途中の四角。左から順に並ぶ
        struct Quad {
            int x0 = 0, x1 = 0, y0 = 0;
            Cell c;  // 左上の四角
            bool alone = false;
        };
        std::vector<Quad> open, now;
        for (int y = from; y <= to; ++y) {
            now.clear();
            const Cell* const row = y < to ? &cells_[index(0, y)] : nullptr;
            const std::uint8_t* const kinds = y < to ? &kinds_[index(0, y)] : nullptr;
            for (int x = 0; row && x < nx_;) {
                const Cell& c = row[x];
                if (!(c.nearness > 0.0f) || kinds[x] != kPlane) {
                    ++x;
                    continue;
                }
                const bool alone = away(x, y);
                int end = x + 1;
                while (end < nx_ && kinds[end] == kPlane && alone == away(end, y) && same(c, row[end], end - x, 0, alone)) ++end;
                now.push_back({x, end, y, c, alone});
                x = end;
            }
            auto here = now.begin();
            for (const Quad& above : open) {
                while (here != now.end() && here->x0 < above.x0) ++here;
                const bool joins = here != now.end() && here->x0 == above.x0 && here->x1 == above.x1 && here->alone == above.alone &&
                                   same(above.c, here->c, 0, y - above.y0, above.alone) && same(above.c, here->c, here->x1 - here->x0, y - above.y0, above.alone, true);
                if (joins) *here = above;
                else quad(out, view, above.x0 * kCell, above.y0 * kCell, above.x1 * kCell, y * kCell, (above.x0 + 0.5) * kCell, (above.y0 + 0.5) * kCell, above.c);
            }
            open.swap(now);
        }
    }

    // 画素ごとに分ける四角。画素の横の並びごとに、続いた面をまとめる
    void write_broken(int from, int to, std::vector<HostVertex>& out, std::vector<HostVertex>& last, const View& view) const {
        std::array<Row, kCell> under, over;  // 境い目の画素では、under = 奥の線、over = 手前の線
        std::vector<Strip> open_under, open_over, now;
        for (int y = from; y < to; ++y) {
            for (int j = 0; j < kCell; ++j) {
                under[static_cast<std::size_t>(j)].clear();
                over[static_cast<std::size_t>(j)].clear();
            }
            const std::uint8_t* const kinds = &kinds_[index(0, y)];
            for (int x = 0; x < nx_; ++x) {
                if (kinds[x] == kPlane) continue;
                Block block;
                load(x, y, block);
                if (!away_.empty()) fill(block);
                const bool seams = split_ && deeper_around(x, y);
                for (int j = 0; j < kCell; ++j) {
                    for (int i = 0; i < kCell && x * kCell + i < area_.width; ++i) {
                        const float n = block[static_cast<std::size_t>(j * kCell + i)];
                        if (!(n > 0.0f)) continue;
                        const int px = x * kCell + i;
                        const Seam seam = seams ? seam_at(px, y * kCell + j) : Seam{};
                        Row& row = under[static_cast<std::size_t>(j)];
                        if (seam.found && seam.inside && seam.front.share >= 1.0f) {
                            row.add(px, seam.front);
                        } else if (seam.found && seam.inside) {
                            row.add(px, seam.back);
                            over[static_cast<std::size_t>(j)].add(px, seam.front);
                        } else {
                            row.add(px, Dot{seam.found && seam.front.share < 0.5f ? seam.back.nearness : n});
                        }
                    }
                }
            }
            for (int j = 0; j < kCell && y * kCell + j < area_.height; ++j) {
                strips(out, view, under[static_cast<std::size_t>(j)], y * kCell + j, open_under, now);
                strips(last, view, over[static_cast<std::size_t>(j)], y * kCell + j, open_over, now);
            }
        }
        for (const Strip& s : open_under) finish(out, view, s);
        for (const Strip& s : open_over) finish(last, view, s);
    }

    // 横 1 行の画素をまとめ、上の行までの板 open に続ける
    void strips(std::vector<HostVertex>& out, const View& view, const Row& row, int y, std::vector<Strip>& open, std::vector<Strip>& now) const {
        now.clear();
        for (std::size_t i = 0; i < row.at.size();) {
            const Dot& first = row.dots[i];
            Strip s{row.at[i], row.at[i] + 1, y, y + 1, first};
            for (++i; i < row.at.size() && row.at[i] == s.x1 && s.x1 - s.x0 < kLongest; ++i, ++s.x1) {
                const Dot& next = row.dots[i];
                if (next.x != first.x || next.y != first.y) break;
                const auto length = static_cast<float>(s.x1 - s.x0);
                const float rise = next.nearness - first.nearness, thick = next.share - first.share;
                if (std::abs(rise - s.slope * length) > (s.x1 - s.x0 == 1 ? kSameStep : kSameDepth) * first.nearness) break;
                if (s.x1 - s.x0 > 1 && std::abs(thick - s.share_slope * length) > kSameShare) break;
                if (slides(s.x1 - s.x0 + 1, 1, rise, first.nearness + next.nearness)) break;
                s.slope = rise / length;
                s.share_slope = thick / length;
            }
            now.push_back(s);
        }
        auto here = now.begin();
        for (const Strip& above : open) {
            while (here != now.end() && here->x0 < above.x0) ++here;
            if (here == now.end() || here->x0 != above.x0 || !join(above, *here)) finish(out, view, above);
        }
        open.swap(now);
    }

    void finish(std::vector<HostVertex>& out, const View& view, const Strip& s) const {
        quad(out, view, s.x0, s.y0, s.x1, s.y1, s.x0 + 0.5, s.y0 + 0.5, {s.from.nearness, s.slope, s.down});
        if (s.from.x == 0 && s.from.y == 0 && s.from.share == 1.0f && s.share_slope == 0.0f && s.share_down == 0.0f) return;
        const float u = static_cast<float>(s.from.x) / static_cast<float>(area_.width), v = static_cast<float>(s.from.y) / static_cast<float>(area_.height);
        const auto share = [&](int x, int y) { return std::clamp(s.from.share + (static_cast<float>(x - s.x0) - 0.5f) * s.share_slope + (static_cast<float>(y - s.y0) - 0.5f) * s.share_down, 0.0f, 1.0f); };
        const float a[4] = {share(s.x0, s.y0), share(s.x1, s.y0), share(s.x1, s.y1), share(s.x0, s.y1)};
        HostVertex* const to = out.data() + out.size() - 6;
        for (std::size_t i = 0; i < 6; ++i) {
            to[i].u += u;
            to[i].v += v;
            to[i].a = a[kCorners[i]];
        }
    }

    std::size_t index(int x, int y) const { return static_cast<std::size_t>(y) * static_cast<std::size_t>(nx_) + static_cast<std::size_t>(x); }
    bool away(int x, int y) const {
        if (away_.empty()) return false;
        const auto& d = away_[index(x, y)];
        return d.first + d.second > 1;
    }

    // 四角の中の画素を読む。線が無ければ false。at があれば、線の画素の一番手前と一番奥も、その番号に入れる
    static constexpr std::size_t kNowhere = std::numeric_limits<std::size_t>::max();
    bool load(int x, int y, Block& to, std::size_t at = kNowhere) const {
        const int left = x * kCell + area_.left - depth_.area.left, top = y * kCell + area_.top - depth_.area.top;
        if (left >= 0 && top >= 0 && left + kCell <= depth_.area.width && top + kCell <= depth_.area.height) {
            const float* from = depth_.data + static_cast<std::size_t>(top) * depth_.pitch + left;
            for (std::size_t j = 0; j < kCell; ++j, from += depth_.pitch) std::copy_n(from, kCell, to.begin() + static_cast<std::ptrdiff_t>(j * kCell));
        } else {
            for (int i = 0; i < kCell * kCell; ++i) to[static_cast<std::size_t>(i)] = value_at(x * kCell + i % kCell, y * kCell + i / kCell);
        }
        float high = 0.0f, low = 2.0f;
        for (const float v : to) {
            high = std::max(high, v);
            low = std::min(low, v >= 0.5f ? v : 2.0f);
        }
        if (at != kNowhere && split_) {
            room_.high[at] = high - 0.5f;
            room_.low[at] = low - 0.5f;
        }
        if (!(high > 0.0f)) return false;
        for (float& v : to) v = (v >= 0.5f ? v - 0.5f : v) * unit_;
        return true;
    }

    // 奥行きの絵の値。(x, y) は板を置く絵の画素
    float value_at(int x, int y) const {
        x += area_.left - depth_.area.left;
        y += area_.top - depth_.area.top;
        if (x < 0 || y < 0 || x >= depth_.area.width || y >= depth_.area.height) return 0.0f;
        return depth_.data[static_cast<std::size_t>(y) * depth_.pitch + static_cast<std::size_t>(x)];
    }

    // まわりの四角に、この四角の一番手前より奥の線があるか
    bool deeper_around(int x, int y) const {
        const float beyond = room_.high[index(x, y)] * (1.0f - kApart);
        for (int j = std::max(y - 1, 0); j <= std::min(y + 1, ny_ - 1); ++j) {
            for (int i = std::max(x - 1, 0); i <= std::min(x + 1, nx_ - 1); ++i) {
                if (room_.low[index(i, j)] < beyond) return true;
            }
        }
        return false;
    }

    bool has_seam(int x, int y) const {
        for (int j = y * kCell; j < (y + 1) * kCell; ++j) {
            for (int i = x * kCell; i < (x + 1) * kCell; ++i) {
                if (seam_at(i, j).inside) return true;
            }
        }
        return false;
    }

    // 画素 (x, y) が、手前の線の縁で、近くに奥の線があるか
    Seam seam_at(int x, int y) const {
        Seam seam;
        x += area_.left - depth_.area.left;
        y += area_.top - depth_.area.top;
        const int width = depth_.area.width, height = depth_.area.height;
        if (x < 0 || y < 0 || x >= width || y >= height) return seam;
        const auto pitch = static_cast<std::ptrdiff_t>(depth_.pitch), share_pitch = static_cast<std::ptrdiff_t>(depth_.share_pitch);
        const float* const value = depth_.data + y * pitch + x;
        const std::uint8_t* const shares = depth_.share + y * share_pitch + x;
        const float own = *value - 0.5f;
        if (!(own > 0.0f) || *shares >= kPure) return seam;
        const auto inside = [&](int dx, int dy) { return x + dx >= 0 && y + dy >= 0 && x + dx < width && y + dy < height; };
        // 同じ線の画素の、縁からの距離が増えていく向き = 線の内側
        int gx = 0, gy = 0;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                if (!inside(dx, dy) || std::abs(value[dy * pitch + dx] - 0.5f - own) > own * kApart) continue;
                const int s = shares[dy * share_pitch + dx];
                gx += dx * s;
                gy += dy * s;
            }
        }
        if (gx == 0 && gy == 0) return seam;
        const float steep = 0.38f * std::sqrt(static_cast<float>(gx * gx + gy * gy));  // 8 つの向きのどれか
        const auto step = [&](int g) { return std::abs(static_cast<float>(g)) < steep ? 0 : g > 0 ? 1 : -1; };
        const int sx = step(gx), sy = step(gy);
        // 線の内側へ n 画素進んだ所の、low〜high の奥行きの画素
        const auto look = [&](Dot& to, int n, float low, float high) {
            const int dx = sx * n, dy = sy * n;
            if (!inside(dx, dy)) return false;
            const float near_by = value[dy * pitch + dx] - 0.5f;
            if (!(near_by > low && near_by < high)) return false;
            to = {near_by, static_cast<float>(shares[dy * share_pitch + dx]), dx, dy};
            return true;
        };
        const float beyond = own * (1.0f - kApart);
        // すぐ外の画素。それも手前の線の縁なら、もう 1 つ外。何も無ければ、線と線の間のすき間
        if (!look(seam.back, -1, 0.0f, beyond) && !(look(seam.back, -1, 0.0f, 1.0f) && look(seam.back, -2, 0.0f, beyond))) return seam;
        seam.found = true;
        const bool whole = seam.back.share >= static_cast<float>(kInside);  // 奥の線の縁も重なる所では、分けると、すき間が埋まってしまう
        const float middle = (own + seam.back.nearness) * 0.5f;
        seam.inside = look(seam.front, 1, middle, 1.0f);
        if (seam.inside && seam.front.share < static_cast<float>(kPure)) {
            Dot more;
            if (look(more, 2, middle, 1.0f) && more.share > seam.front.share) seam.front = more;
        }
        seam.inside = seam.inside && whole && seam.front.share >= static_cast<float>(kInside);
        seam.front.nearness = own * unit_;
        seam.front.share = std::min(static_cast<float>(*shares) / static_cast<float>(kInside), 1.0f);
        seam.back.nearness *= unit_;
        seam.back.share = 1.0f;
        return seam;
    }

    // 画素 (x0, y0)〜(x1, y1) の板。c = (cx, cy) での面
    static constexpr std::array<std::size_t, 6> kCorners{0, 1, 2, 0, 2, 3};
    void quad(std::vector<HostVertex>& out, const View& view, int x0, int y0, int x1, int y1, double cx, double cy, const Cell& c) const {
        const auto corner = [&](int x, int y) {
            const int px = std::min(x, area_.width), py = std::min(y, area_.height);
            const double middle = static_cast<double>(c.nearness);
            const double nearness = std::max(middle + (px - cx) * static_cast<double>(c.dx) + (py - cy) * static_cast<double>(c.dy), middle * 0.25);
            const Vec3 p = view.place(area_.left + px, area_.top + py, 1.0 / nearness);
            return HostVertex{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z), static_cast<float>(px) / static_cast<float>(area_.width),
                              static_cast<float>(py) / static_cast<float>(area_.height), 1.0f};
        };
        const HostVertex q[4] = {corner(x0, y0), corner(x1, y0), corner(x1, y1), corner(x0, y1)};
        const std::size_t at = out.size();
        out.resize(at + 6);
        for (std::size_t i = 0; i < 6; ++i) out[at + i] = q[kCorners[i]];
    }

    DepthPicture depth_;
    ScreenArea area_;
    int nx_, ny_;
    float unit_;
    CoverRoom& room_;
    std::vector<Cell>& cells_;
    std::vector<std::uint8_t>& kinds_;
    std::vector<std::pair<int, int>> away_;
    bool split_ = false;  // 境い目の画素を、手前の線と奥の線の 2 枚に分ける
};

}  // namespace

void cover_picture(std::vector<HostVertex>& out, CoverRoom& room, const DepthPicture& depth, const View& view, const ScreenArea& area, bool everywhere, std::size_t workers) {
    out.clear();
    if (area.width <= 0 || area.height <= 0 || !depth.data) return;
    Grid grid(room, depth, area);
    const auto rows = static_cast<std::size_t>(grid.rows()), bands = static_cast<std::size_t>(grid.bands());
    std::atomic<std::size_t> broken{0}, seams{0};
    share_work(rows, workers, [&](std::size_t y) { broken += grid.read(static_cast<int>(y)); }, 8);
    const bool heavy = broken > kMostBroken;
    const bool split = depth.share && broken <= kMostSplit;
    if (split) share_work(rows, workers, [&](std::size_t y) { seams += grid.find_seams(static_cast<int>(y)); }, 8);
    if (heavy || broken + seams > kMostSplit) {
        share_work(rows, workers, [&](std::size_t y) { grid.simplify(static_cast<int>(y), heavy); }, 8);
        grid.join_seams();
    }
    if (everywhere) grid.spread();
    room.boards.resize(std::max(room.boards.size(), bands * 2));
    share_work(bands, workers, [&](std::size_t i) { grid.write(static_cast<int>(i), room.boards[i], room.boards[bands + i], view); }, 1);
    std::size_t size = 0;
    for (std::size_t i = 0; i < bands * 2; ++i) size += room.boards[i].size();
    out.reserve(size);
    for (std::size_t i = 0; i < bands * 2; ++i) out.insert(out.end(), room.boards[i].begin(), room.boards[i].end());
}

}  // namespace stroke
