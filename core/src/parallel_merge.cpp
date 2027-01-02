// 平行にずらした輪どうしの重なりを、1 つの線につなぐ。
// どこがつながるかは Clipper2 に折れ線で決めてもらい、残った点は元の点 (曲線の向き・太さ) に戻す
#include "parallel_merge.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <tuple>
#include <utility>

#include "clipper2/clipper.engine.h"
#include "stroke/bezier.hpp"

namespace stroke {

namespace {

constexpr double kGrid = 1024.0;  // 整数の座標にするときの倍率

using Clipper2Lib::Path64;
using Clipper2Lib::Paths64;
using Clipper2Lib::Point64;

Point64 on_grid(const Vec3& p) { return {static_cast<std::int64_t>(std::llround(p.x * kGrid)), static_cast<std::int64_t>(std::llround(p.y * kGrid))}; }

// 元の輪の点。ring = 何番目の線、at = 何番目の点
struct Origin {
    std::int64_t x = 0, y = 0;
    std::size_t ring = 0, at = 0;
};
// 場所で並べておき、二分探索で探す
bool before(const Origin& a, const Origin& b) { return std::tie(a.x, a.y, a.ring, a.at) < std::tie(b.x, b.y, b.ring, b.at); }

FlatContour reversed(const FlatContour& line) {
    FlatContour r = line;
    std::reverse(r.points.begin(), r.points.end());
    const double length = line.points.back().s;
    for (FlatPoint& p : r.points) {
        std::swap(p.in, p.out);
        p.in = p.in * -1.0;
        p.out = p.out * -1.0;
        p.s = length - p.s;
    }
    return r;
}

Paths64 filled(const Paths64& rings, Clipper2Lib::FillRule rule = Clipper2Lib::FillRule::Positive) {
    Clipper2Lib::Clipper64 clipper;
    clipper.PreserveCollinear(true);
    clipper.AddSubject(rings);
    Paths64 out;
    if (!clipper.Execute(Clipper2Lib::ClipType::Union, rule, out)) return rings;
    return out;
}

Vec3 heading(const Vec3& a, const Vec3& b) {
    const double n = std::hypot(b.x - a.x, b.y - a.y);
    return n > 0.0 ? Vec3{(b.x - a.x) / n, (b.y - a.y) / n, 0.0} : Vec3{1.0, 0.0, 0.0};
}
// 折れ線の区間の向きと大きくは違わなければ、元の曲線の向きを使う
Vec3 smooth(const Vec3& curve, const Vec3& chord) { return curve.x * chord.x + curve.y * chord.y > 0.9 ? curve : chord; }

struct Made {
    std::size_t ring = 0, at = 0;  // 並べる順番: 元の輪の番号と、始まりの点
    FlatContour line;
};

class Merger {
public:
    explicit Merger(std::vector<MovedLine>& lines) : lines_(lines), group_(lines.size()) {
        std::map<int, std::size_t> first;
        for (std::size_t r = 0; r < lines.size(); ++r) group_[r] = first.try_emplace(lines[r].line.letter, r).first->second;
    }

    void merge(const std::vector<std::size_t>& rings, bool shrinks) {
        std::map<int, Paths64> by_letter;
        std::vector<Origin> origins;
        for (const std::size_t r : rings) {
            if (lines_[r].turned) turned_[r] = reversed(lines_[r].line);
            const std::vector<FlatPoint>& pts = facing(r).points;
            Path64 ring;
            for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
                const Point64 p = on_grid(pts[i].p);
                if (!ring.empty() && ring.back() == p) continue;
                ring.push_back(p);
                origins.push_back({p.x, p.y, r, i});
            }
            while (ring.size() > 1 && ring.front() == ring.back()) ring.pop_back();
            // 1 本ずつ、折り返しの輪と裏返った輪を取り除く
            const bool hole = lines_[r].hole;
            for (Path64& part : filled({std::move(ring)}, hole ? Clipper2Lib::FillRule::Negative : Clipper2Lib::FillRule::Positive)) {
                if (misplaced(part, lines_[r])) continue;
                if (hole) std::reverse(part.begin(), part.end());
                by_letter[shrinks ? lines_[r].line.letter : 0].push_back(std::move(part));
            }
        }
        std::sort(origins.begin(), origins.end(), before);
        // 内側へずらすときは、先に文字ごとにまとめる。穴が外側の輪を越えたとき、隣の文字まで削らないように
        Paths64 all;
        for (const auto& [letter, own] : by_letter) {
            for (Path64& ring : filled(own)) all.push_back(std::move(ring));
        }
        if (by_letter.size() > 1) all = filled(all);
        for (const Path64& ring : all) add(ring, origins);
    }

    void keep(std::size_t r) { made_.push_back({r, 0, lines_[r].line}); }

    std::vector<FlatContour> take() {
        std::stable_sort(made_.begin(), made_.end(), [](const Made& a, const Made& b) { return a.ring < b.ring || (a.ring == b.ring && a.at < b.at); });
        // つながったまとまりの番号を、一番手前のものにそろえる
        std::map<int, int> joined;
        for (std::size_t r = 0; r < lines_.size(); ++r) joined[lines_[r].line.letter] = lines_[root(r)].line.letter;
        std::vector<FlatContour> out;
        out.reserve(made_.size());
        for (Made& m : made_) {
            m.line.letter = joined.at(m.line.letter);
            out.push_back(std::move(m.line));
        }
        return out;
    }

private:
    // 辺の途中ではなく、頂点で決める。角を斜めに落とした辺の途中は、正しい場所でも元の角に近い
    static bool misplaced(const Path64& ring, const MovedLine& own) {
        const std::size_t n = ring.size(), samples = std::min<std::size_t>(n, 7);
        std::size_t bad = 0;
        for (std::size_t k = 0; k < samples; ++k) {
            const Point64& p = ring[k * n / samples];
            if (own.misplaced({static_cast<double>(p.x) / kGrid, static_cast<double>(p.y) / kGrid, 0.0})) ++bad;
        }
        return bad * 2 > samples;
    }

    const FlatContour& facing(std::size_t r) const {
        const auto it = turned_.find(r);
        return it == turned_.end() ? lines_[r].line : it->second;
    }

    std::size_t root(std::size_t r) const {
        while (group_[r] != r) r = group_[r];
        return r;
    }
    void unite(std::size_t a, std::size_t b) {
        a = root(a);
        b = root(b);
        group_[std::max(a, b)] = std::min(a, b);
    }

    void add(const Path64& ring, const std::vector<Origin>& origins) {
        const std::size_t n = ring.size();
        if (n < 3) return;
        // 元の点を探す。同じ場所に 2 つあるときは、前の点から続くものを選ぶ
        std::vector<std::optional<Origin>> from(n);
        for (std::size_t j = 0; j < n + 1; ++j) {  // 初めの点は、最後の点が決まってからもう一度選ぶ
            const Point64& at = ring[j % n];
            auto it = std::lower_bound(origins.begin(), origins.end(), Origin{at.x, at.y, 0, 0}, before);
            const std::optional<Origin>& last = from[(j + n - 1) % n];
            std::optional<Origin> best;
            for (; it != origins.end() && it->x == at.x && it->y == at.y; ++it) {
                if (!best) best = *it;
                if (!last || it->ring != last->ring) continue;
                best = *it;
                break;
            }
            from[j % n] = best;
        }
        std::size_t first = n;
        for (std::size_t j = 0; j < n; ++j) {
            if (!from[j]) continue;
            if (first == n || from[j]->ring < from[first]->ring || (from[j]->ring == from[first]->ring && from[j]->at < from[first]->at)) first = j;
        }

        const auto place = [&](std::size_t j) {
            const std::optional<Origin>& o = from[j];
            return o ? facing(o->ring).points[o->at].p : Vec3{static_cast<double>(ring[j].x) / kGrid, static_cast<double>(ring[j].y) / kGrid, 0.0};
        };
        const auto width_near = [&](std::size_t j, std::size_t step) {
            for (std::size_t k = 0; k < n; ++k, j = (j + step) % n) {
                if (from[j]) return facing(from[j]->ring).points[from[j]->at].width;
            }
            return 1.0;
        };
        const std::size_t start = first < n ? first : 0;
        Made m;
        // 1 点も残っていない輪 (交わりだけでできた、すき間の輪) は、最後に描く
        m.ring = first < n ? from[first]->ring : lines_.size();
        m.at = first < n ? from[first]->at : 0;
        const FlatContour& owner = first < n ? lines_[from[first]->ring].line : lines_.back().line;
        m.line.closed = true;
        m.line.line = owner.line;
        m.line.letter = owner.letter;
        m.line.even_odd = owner.even_odd;
        m.line.points.reserve(n + 1);
        double s = 0.0;
        for (std::size_t k = 0; k <= n; ++k) {
            const std::size_t j = (start + k) % n;
            const Vec3 before = place((j + n - 1) % n), here = place(j), after = place((j + 1) % n);
            const Vec3 in = heading(before, here), to = heading(here, after);
            FlatPoint p;
            if (from[j]) {
                p = facing(from[j]->ring).points[from[j]->at];
                p.in = smooth(p.in, in);
                p.out = smooth(p.out, to);
                unite(from[start]->ring, from[j]->ring);
            } else {
                p.p = here;
                p.in = in;
                p.out = to;
                p.width = (width_near(j, n - 1) + width_near(j, 1)) * 0.5;
            }
            if (k > 0) s += std::hypot(here.x - before.x, here.y - before.y);
            p.s = s;
            m.line.points.push_back(p);
        }
        if (s > 1e-6) made_.push_back(std::move(m));
    }

    std::vector<MovedLine>& lines_;
    std::vector<std::size_t> group_;  // つながった輪の組 (組の中の、手前の輪の番号)。同じまとまりの輪は、初めから 1 つの組
    std::map<std::size_t, FlatContour> turned_;
    std::vector<Made> made_;
};

}  // namespace

bool encloses(const FlatContour& line) {
    if (line.points.size() < 4) return false;
    double area = 0.0;
    Path64 ring;
    for (std::size_t i = 0; i + 1 < line.points.size(); ++i) {
        const Vec3 &a = line.points[i].p, &b = line.points[i + 1].p;
        area += (a.x * b.y - b.x * a.y) * 0.5;
        ring.push_back(on_grid(a));
    }
    double covered = 0.0;
    for (const Path64& part : filled({std::move(ring)}, Clipper2Lib::FillRule::NonZero)) covered += Clipper2Lib::Area(part) / (kGrid * kGrid);
    return std::abs(std::abs(area) - covered) < covered * 0.02;
}

std::vector<FlatContour> merge_moved(std::vector<MovedLine> lines, bool shrinks) {
    std::map<int, std::vector<std::size_t>> layers;
    Merger merger(lines);
    for (std::size_t r = 0; r < lines.size(); ++r) {
        if (lines[r].layer >= 0 && lines[r].line.closed && lines[r].line.points.size() > 3) layers[lines[r].layer].push_back(r);
        else merger.keep(r);
    }
    for (const auto& [layer, rings] : layers) {
        merger.merge(rings, shrinks);
    }
    return merger.take();
}

}  // namespace stroke
