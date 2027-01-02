// 平行にずらした線。ずらした点をそのままつなぐと、曲がりの内側で折り返しの輪ができる。
// 線が自分と交わる所で切り分け、元の線に近すぎる所を捨ててから、残りをつなぎ直す
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <utility>

#include "parallel_merge.hpp"
#include "stroke/repeater.hpp"

namespace stroke {

namespace {

constexpr double kPi = 3.14159265358979323846;

double cross(const Vec3& a, const Vec3& b) { return a.x * b.y - a.y * b.x; }
double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y; }
double size(double x, double y) { return std::sqrt(x * x + y * y); }  // std::hypot は、けた外れの値にも備える分だけ遅い
Vec3 toward(const Vec3& a, const Vec3& b) {
    const double n = size(b.x - a.x, b.y - a.y);
    return n > 0.0 ? Vec3{(b.x - a.x) / n, (b.y - a.y) / n, 0.0} : Vec3{1.0, 0.0, 0.0};
}
Vec3 rotated(const Vec3& d, double angle) {
    const double c = std::cos(angle), s = std::sin(angle);
    return {d.x * c - d.y * s, d.x * s + d.y * c, d.z};
}

// 自分と交わる所。seg・t = 何番目の区間の、どこか。先に通る方と、後で通る方
struct Crossing {
    std::size_t a = 0, b = 0;
    double ta = 0, tb = 0;
};

std::vector<Crossing> crossings(const std::vector<FlatPoint>& pts, bool closed) {
    struct Box {
        double left, right, top, bottom;
        std::size_t seg;
    };
    const std::size_t count = pts.size() - 1;
    std::vector<Box> boxes;
    boxes.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const Vec3 &p = pts[i].p, &q = pts[i + 1].p;
        boxes.push_back({std::min(p.x, q.x), std::max(p.x, q.x), std::min(p.y, q.y), std::max(p.y, q.y), i});
    }
    std::sort(boxes.begin(), boxes.end(), [](const Box& a, const Box& b) { return a.left < b.left || (a.left == b.left && a.seg < b.seg); });
    std::vector<Crossing> out;
    for (std::size_t m = 0; m < count; ++m) {
        for (std::size_t n = m + 1; n < count && boxes[n].left <= boxes[m].right; ++n) {
            if (boxes[n].top > boxes[m].bottom || boxes[n].bottom < boxes[m].top) continue;
            const std::size_t i = std::min(boxes[m].seg, boxes[n].seg), k = std::max(boxes[m].seg, boxes[n].seg);
            if (k - i < 2 || (closed && i == 0 && k == count - 1)) continue;  // 隣どうしは、端の点を共有している
            const Vec3 &p = pts[i].p, &r = pts[k].p;
            const Vec3 d{pts[i + 1].p.x - p.x, pts[i + 1].p.y - p.y}, e{pts[k + 1].p.x - r.x, pts[k + 1].p.y - r.y}, w{r.x - p.x, r.y - p.y};
            const double det = cross(d, e);
            if (std::abs(det) < 1e-12) continue;
            const double t = cross(w, e) / det, u = cross(w, d) / det;
            // 折れ線の点の上での交わりを、2 つの区間で二重に数えない
            if (t < 0.0 || t >= 1.0 || u < 0.0 || u >= 1.0) continue;
            out.push_back({i, k, t, u});
        }
    }
    return out;
}

// ずらした線が、元の線からこれより近ければ、折り返しの輪や、裏返った輪とみなす。
// ずらす量が計算の誤差より小さいときは、見分けられないので 0 (何も捨てない)。折り返しの輪も、見えないほど小さい
double nearest(double left, double tolerance) { return std::max(std::abs(left) - (tolerance * 2.0 + std::abs(left) * 1e-3), 0.0); }

// 点 i の前と後の区間の、短い方の長さ
double shorter_side(const FlatContour& line, std::size_t i) {
    const std::size_t count = line.points.size() - (line.closed ? 1 : 0);
    const auto length = [&](std::size_t a, std::size_t b) { return size(line.points[b].p.x - line.points[a].p.x, line.points[b].p.y - line.points[a].p.y); };
    if (!line.closed && (i == 0 || i + 1 == count)) return 0.0;
    return std::min(length(i == 0 ? count - 1 : i - 1, i), length(i, i + 1));
}

// 閉じた線が、ちょうど 1 周だけ向きを変えるか。交わりがちょうど点の上にあると、crossings() は計算の誤差で見落とすことがある (8 の字など)
bool turns_once(const std::vector<FlatPoint>& pts) {
    const std::size_t count = pts.size() - 1;
    double sum = 0.0;
    for (std::size_t i = 0; i < count; ++i) {
        const Vec3 a = toward(pts[i].p, pts[i + 1].p), b = toward(pts[(i + 1) % count].p, pts[(i + 1) % count + 1].p);
        sum += std::atan2(cross(a, b), dot(a, b));
    }
    return std::abs(std::abs(sum) - 2.0 * kPi) < 1e-3;
}

double distance_to(const Vec3& q, const Vec3& a, const Vec3& b) {
    const double dx = b.x - a.x, dy = b.y - a.y, n = dx * dx + dy * dy;
    const double t = n > 0.0 ? std::clamp(((q.x - a.x) * dx + (q.y - a.y) * dy) / n, 0.0, 1.0) : 0.0;
    const double x = q.x - a.x - dx * t, y = q.y - a.y - dy * t;
    return x * x + y * y;
}

// 線の上の場所 s から window の中に、q から near より近い所があるか
bool too_close(const FlatContour& line, const Vec3& q, double s, double window, double near) {
    const std::vector<FlatPoint>& pts = line.points;
    const double length = pts.back().s, limit = near * near;
    const auto scan = [&](double from, double to) {
        auto it = std::upper_bound(pts.begin(), pts.end(), from, [](double v, const FlatPoint& p) { return v < p.s; });
        if (it != pts.begin()) --it;
        for (; it + 1 != pts.end() && it->s <= to; ++it) {
            if (distance_to(q, it->p, (it + 1)->p) < limit) return true;
        }
        return false;
    };
    if (window * 2.0 >= length) return scan(0.0, length);
    if (scan(std::max(s - window, 0.0), std::min(s + window, length))) return true;
    if (!line.closed) return false;
    return (s < window && scan(length + s - window, length)) || (s + window > length && scan(0.0, s + window - length));
}

bool inside(const Vec3& q, const FlatContour& ring) {
    bool in = false;
    for (std::size_t i = 0; i + 1 < ring.points.size(); ++i) {
        const Vec3 &a = ring.points[i].p, &b = ring.points[i + 1].p;
        if ((a.y > q.y) != (b.y > q.y) && q.x < a.x + (b.x - a.x) * (q.y - a.y) / (b.y - a.y)) in = !in;
    }
    return in;
}

// 同じまとまりの、ほかの輪のいくつに囲まれているか。奇数なら穴
int inside_count(const FlatContour& line, const std::vector<FlatContour>& lines) {
    const Vec3 q = line.points.front().p;
    int count = 0;
    for (const FlatContour& other : lines) {
        if (&other == &line || other.letter != line.letter || !other.closed) continue;
        if (inside(q, other)) ++count;
    }
    return count;
}

// まとまりごとに、ほかのまとまりのいくつの塗りの中に、丸ごと入っているか
std::map<int, int> depths(const std::vector<FlatContour>& lines) {
    struct Group {
        std::vector<const FlatContour*> rings;
        double left = std::numeric_limits<double>::infinity(), top = left, right = -left, bottom = -left;
    };
    std::map<int, Group> groups;
    for (const FlatContour& line : lines) {
        if (!line.closed) continue;
        Group& g = groups[line.letter];
        g.rings.push_back(&line);
        for (const FlatPoint& p : line.points) {
            g.left = std::min(g.left, p.p.x);
            g.right = std::max(g.right, p.p.x);
            g.top = std::min(g.top, p.p.y);
            g.bottom = std::max(g.bottom, p.p.y);
        }
    }
    const auto holds = [](const Group& big, const Group& small_one) {
        if (small_one.left <= big.left || small_one.right >= big.right || small_one.top <= big.top || small_one.bottom >= big.bottom) return false;
        for (const FlatContour* ring : small_one.rings) {
            for (const FlatPoint& p : ring->points) {
                bool in = false;
                for (const FlatContour* outer : big.rings) in = in != inside(p.p, *outer);
                if (!in) return false;
            }
        }
        return true;
    };
    std::map<int, int> out;
    for (const auto& [letter, own] : groups) {
        for (const auto& [other, big] : groups) {
            if (other != letter && holds(big, own)) ++out[letter];
        }
    }
    return out;
}

}  // namespace

ParallelLines::ParallelLines(const std::vector<FlatContour>& original, Join join, double miter_limit, double tolerance)
    : join_(join), miter_limit_(std::max(miter_limit, 1.0)), tolerance_(std::max(tolerance, 1e-3)) {
    const bool sloped = std::any_of(original.begin(), original.end(), [](const FlatContour& c) {
        return std::any_of(c.points.begin(), c.points.end(), [](const FlatPoint& p) { return p.in.z != 0.0 || p.out.z != 0.0; });
    });
    if (sloped) {
        pressed_ = original;
        press_flat(pressed_);
    }
    const std::vector<FlatContour>& lines = sloped ? pressed_ : original;
    const std::map<int, int> layers = depths(lines);
    for (const FlatContour& line : lines) {
        Source s{&line, false, 1.0};
        if (const auto it = layers.find(line.letter); it != layers.end()) s.layer = it->second;
        if (line.closed) {
            double area = 0.0;
            for (std::size_t i = 0; i + 1 < line.points.size(); ++i) area += cross(line.points[i].p, line.points[i + 1].p);
            s.outward = area < 0.0 ? -1.0 : 1.0;
            s.hole = inside_count(line, lines) % 2 != 0;
            if (s.hole) s.outward = -s.outward;
            s.simple = turns_once(line.points) && crossings(line.points, true).empty();
            s.solid = s.simple || encloses(line);
        }
        sources_.push_back(s);
    }
}

std::vector<FlatContour> ParallelLines::at(double distance, bool merge) const {
    std::vector<FlatContour> out;
    if (!merge || std::abs(distance) < 1e-6) {
        for (const Source& source : sources_) move(source, distance, out);
        if (!pressed_.empty()) restore_slope(out);
        return out;
    }
    std::map<int, int> rings;  // 組ごとの、輪の数
    for (const Source& source : sources_) {
        if (source.solid) ++rings[source.layer];
    }
    std::vector<MovedLine> moved;
    for (const Source& source : sources_) {
        if (!source.solid || rings[source.layer] == 1) {
            out.clear();
            move(source, distance, out);
            // ほかに輪が無ければ、まとめる相手もいない。ただし、細かくざらついた輪は切れてしまうことがあるので、そのときは下の方法でやり直す
            if (!source.solid || std::all_of(out.begin(), out.end(), [](const FlatContour& c) { return c.closed; })) {
                for (FlatContour& line : out) moved.push_back({std::move(line), -1, false, false, {}});
                continue;
            }
        }
        MovedLine m{*source.line, source.layer, source.outward < 0.0, source.hole, {}};
        m.line.points = pushed(source, distance * source.outward, true);
        m.misplaced = [&line = *source.line, near = nearest(distance, tolerance_)](const Vec3& q) {
            return too_close(line, q, 0.0, std::numeric_limits<double>::infinity(), near);
        };
        moved.push_back(std::move(m));
    }
    out = merge_moved(std::move(moved), distance < 0.0);
    if (!pressed_.empty()) restore_slope(out);
    return out;
}

// 点を、線に垂直な方へずらしただけの並び。曲がりの内側には、折り返しの輪ができる。
// centers = 角の内側で、元の角にも寄る。折り返しの輪が、塗りの数え方で消える向きになる
std::vector<FlatPoint> ParallelLines::pushed(const Source& source, double left, bool centers) const {
    const FlatContour& line = *source.line;
    std::vector<FlatPoint> raw;
    raw.reserve(line.points.size() + 32);
    const auto put = [&](const FlatPoint& from, const Vec3& side, const Vec3& in, const Vec3& to) {
        FlatPoint p = from;
        p.p = {from.p.x + side.y * left, from.p.y - side.x * left, from.p.z};
        p.in = in;
        p.out = to;
        raw.push_back(p);
    };
    const std::size_t count = line.points.size() - (line.closed ? 1 : 0);
    for (std::size_t i = 0; i < count; ++i) {
        const FlatPoint& f = line.points[i];
        const bool end = !line.closed && (i == 0 || i + 1 == count);
        const Vec3 in = i == 0 && end ? f.out : f.in, to = i > 0 && end ? f.in : f.out;
        const double turn = std::atan2(cross(in, to), dot(in, to));
        const double half = std::cos(turn * 0.5);
        const auto bisector = [&] {
            const Vec3 d = rotated(in, turn * 0.5);
            return Vec3{d.x / half, d.y / half, 0.0};
        };
        if (std::abs(turn) < 1e-3) {
            put(f, in, in, to);
        } else if (turn * left < 0.0 && std::abs(left * std::sin(turn * 0.5)) < half * 0.5 * shorter_side(line, i)) {
            put(f, bisector(), in, to);  // 角の内側。前後の区間が十分に長いので、交わる所がそのまま分かる
        } else if (turn * left < 0.0) {  // 角の内側。前後の線が交わる所で、後で切る
            put(f, in, in, in);
            if (centers) raw.push_back(f);
            put(f, to, to, to);
        } else if (join_ == Join::Miter && !f.round && half * miter_limit_ >= 1.0) {
            put(f, bisector(), in, to);
        } else if (join_ != Join::Round && !f.round) {
            const Vec3 middle = rotated(in, turn * 0.5);
            put(f, in, in, middle);
            put(f, to, middle, to);
        } else {
            double step = 2.0 * std::acos(std::clamp(1.0 - tolerance_ / std::abs(left), 0.0, 1.0));
            if (step < 0.2) step = std::min(step, 0.099);  // 曲がりが 0.1 より小さければ、つなぎ目の部品が要らない (stroke_mesh.cpp の connect())
            const int steps = static_cast<int>(std::clamp(std::ceil(std::abs(turn) / std::max(step, 1e-3)), 1.0, 1024.0));
            // 点と点の間は、弧をまっすぐにつないだ向き。分け方が粗くても、線を描くときに丸くつながる
            for (int k = 0; k <= steps; ++k) {
                put(f, rotated(in, turn * k / steps), k == 0 ? in : rotated(in, turn * (k - 0.5) / steps), k == steps ? to : rotated(in, turn * (k + 0.5) / steps));
            }
        }
    }
    if (line.closed) {
        raw.push_back(raw.front());
        raw.back().s = line.points.back().s;
    }
    return raw;
}

// 1 本をずらして、out に足す。分かれたり、無くなったりすることがある
void ParallelLines::move(const Source& source, double distance, std::vector<FlatContour>& out) const {
    const FlatContour& line = *source.line;
    const double left = distance * source.outward;
    if (std::abs(left) < 1e-6 || line.points.size() < 2) {
        out.push_back(line);
        return;
    }
    std::vector<FlatPoint> raw = pushed(source, left, false);

    // 1. 自分と交わる所で切り分ける
    std::vector<Crossing> found = crossings(raw, line.closed);
    struct Cut {
        std::size_t seg;
        double t;
        int id;  // 同じ番号の 2 つは、同じ場所
    };
    std::vector<Cut> cuts;
    for (std::size_t i = 0; i < found.size(); ++i) {
        cuts.push_back({found[i].a, found[i].ta, static_cast<int>(i)});
        cuts.push_back({found[i].b, found[i].tb, static_cast<int>(i)});
    }
    std::sort(cuts.begin(), cuts.end(), [](const Cut& a, const Cut& b) { return a.seg < b.seg || (a.seg == b.seg && a.t < b.t); });
    const auto middle = [&](std::size_t seg, double t) {
        const FlatPoint &a = raw[seg], &b = raw[seg + 1];
        FlatPoint m = a;
        m.p = {a.p.x + (b.p.x - a.p.x) * t, a.p.y + (b.p.y - a.p.y) * t, a.p.z + (b.p.z - a.p.z) * t};
        m.s = a.s + (b.s - a.s) * t;
        m.width = a.width + (b.width - a.width) * t;
        m.in = m.out = toward(a.p, b.p);
        m.round = false;
        return m;
    };
    struct Piece {
        std::vector<FlatPoint> pts;
        int from = -1, to = -1;  // 始まりと終わりの、交わりの番号 (-1 = 線の端)
        bool used = false;
    };
    std::vector<Piece> pieces(1);
    pieces.reserve(cuts.size() + 1);
    pieces[0].pts.reserve(raw.size() + 1);
    std::size_t next = 0;
    for (std::size_t i = 0; i < raw.size(); ++i) {
        pieces.back().pts.push_back(raw[i]);
        for (; next < cuts.size() && cuts[next].seg == i; ++next) {
            const FlatPoint m = middle(i, cuts[next].t);
            pieces.back().pts.push_back(m);
            pieces.back().to = cuts[next].id;
            pieces.push_back({{m}, cuts[next].id, -1, false});
        }
    }
    if (line.closed && pieces.size() > 1) {  // 閉じた線では、最後の切れ端は最初の切れ端の手前につながる
        Piece last = std::move(pieces.back());
        pieces.pop_back();
        last.pts.insert(last.pts.end(), pieces.front().pts.begin() + 1, pieces.front().pts.end());
        last.to = pieces.front().to;
        pieces.front() = std::move(last);
    }

    // 2. 元の線に近すぎる所と、逆向きになった所を捨てる。
    // 自分と交わる線 (8 の字など) と開いた線では、すぐ近くの曲がりだけを見る。離れた所を通る線とは、ふつうに交わってよい
    const double near = nearest(left, tolerance_);
    const double window = source.simple ? std::numeric_limits<double>::infinity() : std::abs(left) * kPi;
    // 角の外側を斜めに落とした所は、正しい場所でも元の角に近いので、そこでは決めない。
    // 前後の点が元の線の同じ場所から来ていて、線の向きに進む所 (角の内側をつなぐ所は、向きが戻る)
    const auto step_of = [&](const FlatPoint& a, const FlatPoint& b) { return b.s >= a.s ? b.s - a.s : b.s + line.points.back().s - a.s; };
    const auto span_of = [&](const Piece& p, std::size_t i, bool corners) {
        const FlatPoint &a = p.pts[i], &b = p.pts[i + 1];
        const Vec3 d{b.p.x - a.p.x, b.p.y - a.p.y};
        return !corners && step_of(a, b) <= 0.0 && dot(d, a.out) > 0.0 ? 0.0 : size(d.x, d.y);
    };
    const auto good = [&](const Piece& p) {
        double length = 0.0;
        bool corners = join_ == Join::Round;
        for (std::size_t i = 0; i + 1 < p.pts.size(); ++i) length += span_of(p, i, corners);
        if (length < 1e-6 && !corners) {
            corners = true;
            for (std::size_t i = 0; i + 1 < p.pts.size(); ++i) length += span_of(p, i, corners);
        }
        if (length < 1e-6) return false;
        // 長さの真ん中の点で決める (交わりが無いときは、3 か所)
        int bad = 0, seen = 0;
        for (const double want : {0.5, 0.21, 0.83}) {
            double left_over = length * want;
            for (std::size_t i = 0; i + 1 < p.pts.size(); ++i) {
                const FlatPoint &a = p.pts[i], &b = p.pts[i + 1];
                const double n = span_of(p, i, corners);
                if ((left_over > n || n <= 0.0) && i + 2 < p.pts.size()) {
                    left_over -= n;
                    continue;
                }
                const double t = n > 0.0 ? std::min(left_over / n, 1.0) : 0.0;
                const Vec3 q{a.p.x + (b.p.x - a.p.x) * t, a.p.y + (b.p.y - a.p.y) * t};
                const double step = step_of(a, b);
                const bool backward = dot(toward(a.p, b.p), a.out) < 0.0 && step > 0.0;
                ++seen;
                if (backward || too_close(line, q, std::fmod(a.s + step * t, line.points.back().s), window, near)) ++bad;
                break;
            }
            if (pieces.size() > 1) break;
        }
        return bad * 2 < seen;
    };
    for (Piece& p : pieces) p.used = !good(p);

    // 3. 残りをつなぎ直す
    for (std::size_t first = 0; first < pieces.size(); ++first) {
        if (pieces[first].used) continue;
        std::vector<FlatPoint> pts = std::move(pieces[first].pts);
        pieces[first].used = true;
        int to = pieces[first].to;
        const auto join_at = [&](FlatPoint& seam, const FlatPoint& after) {
            seam.out = after.out;
            seam.width = std::max(seam.width, after.width);
        };
        for (bool more = to >= 0; more;) {
            more = false;
            for (Piece& p : pieces) {
                if (p.used || p.from != to) continue;
                join_at(pts.back(), p.pts.front());
                pts.insert(pts.end(), p.pts.begin() + 1, p.pts.end());
                p.used = true;
                to = p.to;
                more = to >= 0;
                break;
            }
        }
        const bool closed = pieces[first].from >= 0 ? pieces[first].from == to : line.closed && to < 0;
        if (closed && pts.size() > 2) {
            join_at(pts.back(), pts.front());
            pts.front().in = pts.back().in;
            pts.front().width = pts.back().width;
            pts.back().p = pts.front().p;
        }
        // 長さを数え直す。同じ場所の点はまとめる
        FlatContour c;
        c.points.reserve(pts.size());
        c.closed = closed && pts.size() > 2;
        c.line = line.line;
        c.letter = line.letter;
        c.even_odd = line.even_odd;
        double s = 0.0;
        for (FlatPoint& p : pts) {
            if (!c.points.empty()) {
                FlatPoint& before = c.points.back();
                const double n = size(p.p.x - before.p.x, p.p.y - before.p.y);
                if (n < 1e-6) {
                    before.out = p.out;
                    continue;
                }
                s += n;
            }
            p.s = s;
            c.points.push_back(p);
        }
        if (c.points.size() < 2) continue;
        if (c.closed) c.points.back().out = c.points.front().out;
        out.push_back(std::move(c));
    }
}

}  // namespace stroke
