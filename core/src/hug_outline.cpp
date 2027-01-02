// 輪郭に沿わせた線 (フィルタ効果の「位置」。docs/s5-sources.md)
//
// 線の芯は、輪郭の点 p から垂直に distance だけ離れた所。ただし、そこを中心に p に接する円が、輪郭のほかの所に当たるときは、
// 当たるまで円を小さくする (芯は、すき間の真ん中を通る)。線の太さも、円を縮めた分だけ細くするので、輪郭の側の縁は動かない。
// こうすると、線より狭いすき間も、へこんだ角の奥も、ちょうど埋まる。線が切れたり消えたりしないので、distance を動かしても急に変わらない
#include <algorithm>
#include <cmath>
#include <limits>

#include "stroke/repeater.hpp"

namespace stroke {

namespace {

constexpr double kNudge = 1e-4;  // 向きの違う点を同じ場所に並べるときに、ずらす量 (px)
constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();

double cross(const Vec3& a, const Vec3& b) { return a.x * b.y - a.y * b.x; }
double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y; }
double size(const Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y); }
Vec3 less(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, 0.0}; }
Vec3 along(const Vec3& a, const Vec3& b, double t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t}; }
Vec3 unit_or(const Vec3& v, const Vec3& otherwise) {
    const double n = size(v);
    return n > 1e-9 ? Vec3{v.x / n, v.y / n, 0.0} : otherwise;
}
Vec3 rotated(const Vec3& d, double angle) {
    const double c = std::cos(angle), s = std::sin(angle);
    return {d.x * c - d.y * s, d.x * s + d.y * c, 0.0};
}

struct Segment {
    Vec3 a, b;
};

// p に接し、中心が n の方にある円が、線分に当たるときの一番小さい半径。当たらなければ無限大
double touching(const Vec3& p, const Vec3& n, const Segment& s) {
    double best = std::numeric_limits<double>::infinity();
    for (const Vec3& end : {s.a, s.b}) {
        const Vec3 v = less(end, p);
        const double forward = dot(v, n);
        if (forward > 1e-9) best = std::min(best, dot(v, v) / (2.0 * forward));
    }
    const Vec3 way = less(s.b, s.a);
    const double length = size(way);
    if (length < 1e-9) return best;
    Vec3 m{way.y / length, -way.x / length, 0.0};
    double away = dot(m, less(p, s.a));
    if (away < 0.0) {
        away = -away;
        m = {-m.x, -m.y, 0.0};
    }
    const double facing = 1.0 - dot(m, n);
    if (facing < 1e-9) return best;
    const double r = away / facing;
    if (r >= best) return best;
    const double at = ((p.x + n.x * r - s.a.x) * way.x + (p.y + n.y * r - s.a.y) * way.y) / length;
    return at >= 0.0 && at <= length ? r : best;
}

// 線分を、近くだけ調べられるように升目に分けたもの
class Obstacles {
public:
    Obstacles(std::vector<Segment> segments, double reach) : segments_(std::move(segments)) {
        double right = -1e30, bottom = -1e30;
        for (const Segment& s : segments_) {
            left_ = std::min({left_, s.a.x, s.b.x});
            top_ = std::min({top_, s.a.y, s.b.y});
            right = std::max({right, s.a.x, s.b.x});
            bottom = std::max({bottom, s.a.y, s.b.y});
        }
        if (segments_.empty()) return;
        cell_ = std::max(std::clamp(reach * 2.0, 8.0, 32.0), std::max(right - left_, bottom - top_) / 1000.0);
        columns_ = static_cast<int>((right - left_) / cell_) + 1;
        rows_ = static_cast<int>((bottom - top_) / cell_) + 1;
        first_.assign(static_cast<std::size_t>(columns_) * static_cast<std::size_t>(rows_) + 1, 0);
        for (std::size_t i = 0; i < segments_.size(); ++i) visit(segments_[i], [&](std::size_t c) { ++first_[c + 1]; });
        for (std::size_t c = 1; c < first_.size(); ++c) first_[c] += first_[c - 1];
        list_.resize(first_.back());
        std::vector<std::size_t> next(first_.begin(), first_.end() - 1);
        for (std::size_t i = 0; i < segments_.size(); ++i) visit(segments_[i], [&](std::size_t c) { list_[next[c]++] = i; });
    }

    // skip = p が乗っている区間と、なめらかにつながった隣の区間
    double room(const Vec3& p, const Vec3& n, double most, const std::size_t (&skip)[3]) {
        double best = most;
        const auto look = [&](std::size_t i) {
            if (i == skip[0] || i == skip[1] || i == skip[2]) return;
            const double r = touching(p, n, segments_[i]);
            if (r >= best) return;
            best = std::max(r, 0.0);
            last_ = i;
        };
        if (last_ != kNone) look(last_);  // 1 つ前の点と同じ所に当たることが多い。先に見ると、探す範囲が狭くなる
        const double x = p.x + n.x * best, y = p.y + n.y * best;
        const int c0 = column(x - best), c1 = column(x + best), r0 = row(y - best), r1 = row(y + best);
        for (int r = r0; r <= r1; ++r) {
            for (int c = c0; c <= c1; ++c) {
                const std::size_t at = static_cast<std::size_t>(r) * static_cast<std::size_t>(columns_) + static_cast<std::size_t>(c);
                if (first_[at] == first_[at + 1]) continue;
                const double cx = p.x + n.x * best, cy = p.y + n.y * best, l = left_ + c * cell_, t = top_ + r * cell_;
                if (l > cx + best || l + cell_ < cx - best || t > cy + best || t + cell_ < cy - best) continue;
                for (std::size_t k = first_[at]; k < first_[at + 1]; ++k) look(list_[k]);
            }
        }
        return best;
    }

private:
    int column(double x) const { return std::clamp(static_cast<int>(std::floor((x - left_) / cell_)), 0, columns_ - 1); }
    int row(double y) const { return std::clamp(static_cast<int>(std::floor((y - top_) / cell_)), 0, rows_ - 1); }
    template <typename F>
    void visit(const Segment& s, const F& f) const {
        const int r0 = row(std::min(s.a.y, s.b.y)), r1 = row(std::max(s.a.y, s.b.y));
        const double dy = s.b.y - s.a.y;
        for (int r = r0; r <= r1; ++r) {
            double from = 0.0, to = 1.0;  // この行を通っている所
            if (std::abs(dy) > 1e-9 && r0 != r1) {
                const double t0 = (top_ + r * cell_ - s.a.y) / dy, t1 = (top_ + (r + 1) * cell_ - s.a.y) / dy;
                from = std::clamp(std::min(t0, t1), 0.0, 1.0);
                to = std::clamp(std::max(t0, t1), 0.0, 1.0);
            }
            const double x0 = s.a.x + (s.b.x - s.a.x) * from, x1 = s.a.x + (s.b.x - s.a.x) * to;
            for (int c = column(std::min(x0, x1) - 1e-6); c <= column(std::max(x0, x1) + 1e-6); ++c)
                f(static_cast<std::size_t>(r) * static_cast<std::size_t>(columns_) + static_cast<std::size_t>(c));
        }
    }

    std::vector<Segment> segments_;
    double left_ = 1e30, top_ = 1e30, cell_ = 1;
    int columns_ = 1, rows_ = 1;
    std::vector<std::size_t> first_, list_;
    std::size_t last_ = kNone;
};

struct Spot {
    FlatPoint point;       // 場所・向き・太さは、ずらした後のもの
    bool squeezed = false;  // 円を小さくした
    bool corner = false;    // 「角」の設定でつなぐ
};

double turn_of(const Vec3& in, const Vec3& to) { return std::atan2(cross(in, to), dot(in, to)); }

// 画像から作った輪郭には、角の先に、見えないほど小さい巻き (0.1px ほど) が付いていることがある。1 つの角に置き換える
std::vector<FlatPoint> tidy(const std::vector<FlatPoint>& pts) {
    constexpr double kTiny = 0.3;
    const std::size_t count = pts.size() - 1;
    std::vector<FlatPoint> out;
    out.reserve(pts.size());
    for (std::size_t i = 0; i < count;) {
        std::size_t end = i + 1, sharpest = i;  // [i, end) が、1 か所に集まっている
        double turning = std::abs(turn_of(pts[i].in, pts[i].out)), most = turning;
        for (; end < count && size(less(pts[end].p, pts[i].p)) < kTiny; ++end) {
            const double own = std::abs(turn_of(pts[end].in, pts[end].out));
            turning += own + std::abs(turn_of(pts[end - 1].out, pts[end].in));
            if (own > most) {
                most = own;
                sharpest = end;
            }
        }
        if (end - i > 1 && turning > 0.5) {
            FlatPoint p = pts[sharpest];
            p.in = pts[i].in;
            p.out = pts[end - 1].out;
            out.push_back(p);
            i = end;
        } else {
            out.push_back(pts[i++]);
        }
    }
    if (out.size() < 3) return pts;
    out.push_back(out.front());
    out.back().s = pts.back().s;
    return out;
}

// 点 i での曲がり。折り返しに近い鋭い角では、どちらへ曲がったのかが誤差で逆になるので、少し離れた所で見分ける
double turn_at(const std::vector<FlatPoint>& pts, std::size_t i) {
    const double turn = turn_of(pts[i].in, pts[i].out);
    if (std::abs(turn) < 2.6) return turn;
    const std::size_t count = pts.size() - 1;
    std::size_t a = i, b = i;
    for (std::size_t k = 0; k < count / 2 && size(less(pts[a].p, pts[i].p)) < 2.0; ++k) a = a == 0 ? count - 1 : a - 1;
    for (std::size_t k = 0; k < count / 2 && size(less(pts[b].p, pts[i].p)) < 2.0; ++k) b = (b + 1) % count;
    const double seen = cross(less(pts[i].p, pts[a].p), less(pts[b].p, pts[i].p));
    return seen * turn >= 0.0 ? turn : turn - std::copysign(2.0 * 3.14159265358979323846, turn);
}

// 区間の途中で測った所
struct Sample {
    double t, room;
};

}  // namespace

std::vector<FlatContour> ParallelLines::hug(double distance, double half) const {
    const double most = std::abs(distance);
    std::vector<FlatContour> out;
    if (most < 1e-6 || half <= 0.0) {
        for (const Source& source : sources_) out.push_back(*source.line);
        return out;
    }
    std::vector<Segment> segments;
    std::vector<std::size_t> starts;
    std::vector<std::vector<FlatPoint>> outlines;
    for (const Source& source : sources_) {
        starts.push_back(segments.size());
        const bool ring = source.line->closed && source.line->points.size() > 3;
        outlines.push_back(ring ? tidy(source.line->points) : std::vector<FlatPoint>());
        const std::vector<FlatPoint>& pts = outlines.back();
        for (std::size_t i = 0; i + 1 < pts.size(); ++i) segments.push_back({pts[i].p, pts[i + 1].p});
    }
    Obstacles obstacles(std::move(segments), most);

    std::vector<Spot> spots;
    std::vector<Sample> kept;
    for (std::size_t index = 0; index < sources_.size(); ++index) {
        const Source& source = sources_[index];
        const FlatContour& line = *source.line;
        const std::vector<FlatPoint>& pts = outlines[index];
        if (pts.empty()) {
            move(source, distance, out);
            continue;
        }
        const std::size_t count = pts.size() - 1, base = starts[index];
        const double left = distance * source.outward, sign = left < 0.0 ? -1.0 : 1.0;
        const auto normal = [&](const Vec3& d) { return Vec3{d.y * sign, -d.x * sign, 0.0}; };
        // 角の内側で、円を小さくしないと奥に届かない所
        const auto deep = [&](double turn) { return turn * left < 0.0 && most * (1.0 / std::max(std::cos(turn * 0.5), 1e-6) - 1.0) > tolerance_; };
        const auto pointed = [&](double turn, bool round) {
            return turn * left > 0.0 && std::abs(turn) >= 1e-3 && join_ == Join::Miter && !round && std::cos(turn * 0.5) * miter_limit_ >= 1.0;
        };
        const auto smooth = [&](double turn) { return std::abs(turn) < 1e-3 || (turn * left < 0.0 && !deep(turn)); };

        spots.clear();
        const auto put = [&](const FlatPoint& from, const Vec3& n, double reach, double room, const Vec3& in, const Vec3& to) {
            Spot s{from, room < most};
            s.point.p = {from.p.x + n.x * reach, from.p.y + n.y * reach, from.p.z};
            s.point.in = in;
            s.point.out = to;
            if (s.squeezed) {
                s.point.width = from.width * std::clamp(1.0 - (most - room) / half, 0.0, 1.0);
                s.point.round = true;
            }
            spots.push_back(s);
        };
        double turn = turn_at(pts, 0);
        for (std::size_t i = 0; i < count; ++i) {
            const FlatPoint& f = pts[i];
            const std::size_t before = base + (i == 0 ? count - 1 : i - 1), here = base + i, next = (i + 1) % count;
            const double next_turn = turn_at(pts, next);
            // 1. 点
            const std::size_t beside[3] = {before, here, kNone};
            const double cosine = std::cos(turn * 0.5);
            const Vec3 middle = normal(rotated(f.in, turn * 0.5));
            double reached = 0.0;  // この点を離れるときの、円の大きさ
            if (deep(turn)) {
                // 芯は、角の奥まで行って戻る。奥では元の角と同じ向きに曲がるので、「角」の設定がそのまま効く
                FlatPoint arriving = f, leaving = f;
                arriving.p = along(f.p, {f.p.x - f.in.x, f.p.y - f.in.y, f.p.z}, kNudge);
                leaving.p = along(f.p, {f.p.x + f.out.x, f.p.y + f.out.y, f.p.z}, kNudge);
                put(arriving, middle, 0.0, 0.0, f.in, f.in);
                put(f, middle, 0.0, 0.0, f.in, f.out);
                spots.back().corner = true;
                spots.back().point.round = f.round;
                put(leaving, middle, 0.0, 0.0, f.out, f.out);
            } else if (smooth(turn)) {
                const double room = obstacles.room(f.p, middle, most, beside);
                put(f, middle, room < most ? room : most / cosine, room, f.in, f.out);
                reached = room;
            } else if (pointed(turn, f.round)) {
                const double room = obstacles.room(f.p, middle, most, beside), share = room / most;
                put(f, middle, room * (1.0 + (1.0 / cosine - 1.0) * share * share), room, f.in, f.out);
            } else {
                double step = 2.0 * std::acos(std::clamp(1.0 - tolerance_ / most, 0.0, 1.0));
                if (step < 0.2) step = std::min(step, 0.099);
                const bool chamfer = join_ != Join::Round && !f.round;
                const int steps = chamfer ? 1 : static_cast<int>(std::clamp(std::ceil(std::abs(turn) / std::max(step, 1e-3)), 1.0, 1024.0));
                const auto chord = [&](double k) { return rotated(f.in, turn * k / steps); };
                for (int k = 0; k <= steps; ++k) {
                    const Vec3 n = normal(chord(k));
                    const double room = obstacles.room(f.p, n, most, beside);
                    put(f, n, room, room, k == 0 ? f.in : chord(k - 0.5), k == steps ? f.out : chord(k + 0.5));
                    reached = room;
                }
            }
            // 2. 点と点の間。円の大きさが変わる所にだけ、点を足す
            const FlatPoint& g = pts[i + 1];
            const double length = size(less(g.p, f.p)), spacing = std::clamp(most * 0.35, 0.75, 6.0);
            const bool corner_a = deep(turn), corner_b = deep(next_turn);
            if (length > (corner_a || corner_b ? 1e-6 : spacing)) {
                const std::size_t around[3] = {here, smooth(turn) ? before : kNone, smooth(next_turn) ? base + next : kNone};
                const auto side = [&](double t) { return normal(unit_or(along(f.out, g.in, t), f.out)); };
                const auto measure = [&](double t) { return Sample{t, obstacles.room(along(f.p, g.p, t), side(t), most, around)}; };
                const int parts = static_cast<int>(std::clamp(std::ceil(length / spacing), 2.0, 4096.0));
                kept.clear();
                Sample last = measure(1e-4), pending{-1, 0};
                const Sample start{0.0, corner_a ? 0.0 : last.room};
                // 区間の端は、点の所で置いてある。円の大きさが点の所と違うとき (とがらせた角・狭いすき間) だけ、端にも置く
                const auto apart = [&](double a, double b) { return std::abs(a - b) > tolerance_ * 0.25; };
                if (last.room < most && !corner_a && (pointed(turn, f.round) || apart(last.room, reached))) kept.push_back(last);
                for (int k = 1; k <= parts; ++k) {
                    const Sample now = measure(k == parts ? 1.0 - 1e-4 : static_cast<double>(k) / parts);
                    if ((last.room < most) != (now.room < most)) {
                        if (pending.t >= 0.0) kept.push_back(pending);
                        Sample a = last, b = now;
                        for (int turn_count = 0; turn_count < 9; ++turn_count) {
                            const Sample m = measure((a.t + b.t) * 0.5);
                            ((m.room < most) == (a.room < most) ? a : b) = m;
                        }
                        kept.push_back(a.room < most ? b : a);
                        pending = now.room < most ? now : Sample{-1, 0};
                    } else if (now.room < most) {
                        // まっすぐに変わっている間は、点を足さない
                        const Sample from = kept.empty() ? start : kept.back();
                        if (pending.t >= 0.0) {
                            const double guess = from.room + (now.room - from.room) * (pending.t - from.t) / (now.t - from.t);
                            if (std::abs(guess - pending.room) > tolerance_ * 0.1) kept.push_back(pending);
                        }
                        pending = now;
                    }
                    last = now;
                }
                if (pending.t >= 0.0 && !corner_b) {
                    const std::size_t ahead[3] = {here, base + next, kNone};
                    const Vec3 n = smooth(next_turn) ? normal(rotated(g.in, next_turn * 0.5)) : normal(g.in);
                    if (pointed(next_turn, g.round) || apart(pending.room, obstacles.room(g.p, n, most, ahead))) kept.push_back(pending);
                }
                for (const Sample& s : kept) {
                    FlatPoint m = f;
                    m.p = along(f.p, g.p, s.t);
                    m.s = f.s + (g.s - f.s) * s.t;
                    m.width = f.width + (g.width - f.width) * s.t;
                    m.round = false;
                    const Vec3 way = unit_or(along(f.out, g.in, s.t), f.out);
                    put(m, side(s.t), s.room, s.room, way, way);
                }
            }
            turn = next_turn;
        }

        // 3. 円を小さくした所は、芯の向きが輪郭の向きと違う。前後の点から決める
        const std::size_t n = spots.size();
        for (std::size_t k = 0; k < n; ++k) {
            Spot &a = spots[k], &b = spots[(k + 1) % n];
            if (!a.squeezed && !b.squeezed) continue;
            a.point.out = b.point.in = unit_or(less(b.point.p, a.point.p), a.point.out);
            a.point.round = a.point.round || !a.corner;
            b.point.round = b.point.round || !b.corner;
        }
        FlatContour c;
        c.closed = true;
        c.line = line.line;
        c.letter = line.letter;
        c.even_odd = line.even_odd;
        c.points.reserve(n + 1);
        double s = 0.0;
        for (std::size_t k = 0; k <= n; ++k) {
            FlatPoint p = spots[k % n].point;
            if (!c.points.empty()) {
                FlatPoint& last = c.points.back();
                const double step = size(less(p.p, last.p));
                if (step < 1e-6 && k < n) {
                    last.out = p.out;
                    last.width = std::max(last.width, p.width);
                    last.round = last.round || p.round;
                    continue;
                }
                s += step;
            }
            p.s = s;
            c.points.push_back(p);
        }
        c.points.back().p = c.points.front().p;
        if (c.points.size() > 2 && s > 1e-6) out.push_back(std::move(c));
    }
    return out;
}

}  // namespace stroke
