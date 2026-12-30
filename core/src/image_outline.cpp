// 画像の輪郭 (docs/s5-sources.md)。
// 1. マーチングスクエアで、画素より細かい精度の輪を取り出す
// 2. 角を見つける。画素の段や縁のにじみで丸まった分は、両側の線を伸ばして元のとがった形に戻す
// 3. 角と角の間を、ずれが上限に収まるベジェにする (最小二乗)
#include "stroke/image_outline.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <utility>

#include "stroke/outline.hpp"
#include "stroke/share_work.hpp"

namespace stroke {

namespace {

constexpr std::size_t kMostPoints = 300000;  // 輪郭の点の数の上限
constexpr double kSpeck = 3.0;               // これより小さい輪は、ごみとみなす (px²)

struct V2 {
    double x = 0, y = 0;
};
V2 operator+(V2 a, V2 b) { return {a.x + b.x, a.y + b.y}; }
V2 operator-(V2 a, V2 b) { return {a.x - b.x, a.y - b.y}; }
V2 operator*(V2 a, double k) { return {a.x * k, a.y * k}; }
double dot(V2 a, V2 b) { return a.x * b.x + a.y * b.y; }
double cross(V2 a, V2 b) { return a.x * b.y - a.y * b.x; }
double norm(V2 a) { return std::sqrt(dot(a, a)); }
V2 unit(V2 a) {
    const double n = norm(a);
    return n > 0.0 ? a * (1.0 / n) : V2{};
}
double angle(V2 a, V2 b) { return std::atan2(cross(a, b), dot(a, b)); }

struct Loop {
    std::vector<V2> points;  // 閉じている。初めの点は繰り返さない
    double area = 0;         // 時計回り (塗りの外側) が正
    double left = 0, top = 0, right = 0, bottom = 0;
};

// --- 1. 輪を取り出す ---

class Tracer {
public:
    Tracer(const AlphaImage& image, double threshold)
        : width_(image.width), height_(image.height), row_(static_cast<std::size_t>(image.width) + 2), level_(threshold) {
        // まわりに透明な画素を 1 つずつ足して、端の画素を特別扱いしない
        cells_.assign(row_ * (static_cast<std::size_t>(height_) + 2), 0);
        for (int y = 0; y < height_; ++y) {
            std::memcpy(cells_.data() + index(0, y), image.data + static_cast<std::size_t>(y) * image.stride, static_cast<std::size_t>(width_));
        }
        least_ = static_cast<std::uint8_t>(std::clamp(std::floor(level_) + 1.0, 1.0, 255.0));
        seen_.assign(cells_.size() / 64 + 1, 0);
    }

    std::vector<Loop> run(bool& limited, int& specks) {
        std::vector<Loop> out;
        std::size_t total = 0;
        for (int y = 0; y < height_; ++y) {
            const std::size_t first = index(-1, y);
            const std::uint8_t* const p = cells_.data() + first;
            const std::size_t count = static_cast<std::size_t>(width_) + 1;
            bool inside = false;
            for (std::size_t x = 1; x <= count;) {
                // 8 画素ずつ、全部が今と同じ側なら飛ばす
                if (x + 8 <= count) {
                    std::uint64_t word;
                    std::memcpy(&word, p + x, sizeof(word));
                    if (word == (inside ? ~std::uint64_t{0} : std::uint64_t{0})) {
                        x += 8;
                        continue;
                    }
                }
                const bool now = p[x] >= least_;
                if (now && !inside && !visited(first + x - 1)) {
                    Loop l = follow(first + x - 1);
                    total += l.points.size();
                    if (std::abs(l.area) < kSpeck || l.points.size() < 4) ++specks;
                    else out.push_back(std::move(l));
                    if (total > kMostPoints) {
                        limited = true;
                        return out;
                    }
                }
                inside = now;
                ++x;
            }
        }
        return out;
    }

private:
    std::size_t index(int x, int y) const { return static_cast<std::size_t>(y + 1) * row_ + static_cast<std::size_t>(x + 1); }
    bool in(std::size_t i) const { return cells_[i] >= least_; }
    bool visited(std::size_t i) const { return (seen_[i / 64] >> (i % 64) & 1u) != 0; }

    // out (外の画素) と、その右隣の中の画素の間から、上へ向かって一周する。進む向きの右側が、いつも中になる
    Loop follow(std::size_t start) {
        const auto row = static_cast<std::ptrdiff_t>(row_);
        const std::ptrdiff_t steps[4] = {-row, 1, row, -1};  // 上・右・下・左
        Loop l;
        std::size_t out = start, inner = start + 1;
        int way = 0;
        const auto at = [&](std::size_t i, int d) { return static_cast<std::size_t>(static_cast<std::ptrdiff_t>(i) + steps[d]); };
        V2 last;
        do {
            if (way == 0) seen_[out / 64] |= std::uint64_t{1} << (out % 64);
            const double a = cells_[out], b = cells_[inner], t = std::clamp((level_ - a) / (b - a), 0.0, 1.0);
            const V2 from{static_cast<double>(out % row_) - 0.5, static_cast<double>(out / row_) - 0.5};
            const V2 to{static_cast<double>(inner % row_) - 0.5, static_cast<double>(inner / row_) - 0.5};
            const V2 p = from + (to - from) * t;
            if (l.points.empty() || std::abs(p.x - last.x) + std::abs(p.y - last.y) > 1e-9) l.points.push_back(last = p);
            const std::size_t far_out = at(out, way), far_in = at(inner, way);
            const bool left = in(far_out), right = in(far_in);
            const bool turn_left = left && (right || (cells_[out] + cells_[inner] + cells_[far_out] + cells_[far_in]) > level_ * 4.0);
            if (turn_left) {
                inner = far_out;
                way = (way + 3) % 4;
            } else if (!right) {
                out = far_in;
                way = (way + 1) % 4;
            } else {
                out = far_out;
                inner = far_in;
            }
        } while (out != start || inner != start + 1);
        l.left = l.right = l.points[0].x;
        l.top = l.bottom = l.points[0].y;
        for (std::size_t i = 0; i < l.points.size(); ++i) {
            const V2 p = l.points[i], q = l.points[(i + 1) % l.points.size()];
            l.area += cross(p, q) * 0.5;
            l.left = std::min(l.left, p.x);
            l.right = std::max(l.right, p.x);
            l.top = std::min(l.top, p.y);
            l.bottom = std::max(l.bottom, p.y);
        }
        return l;
    }

    int width_, height_;
    std::size_t row_;
    double level_;
    std::uint8_t least_ = 1;  // 中とみなす、一番小さい値
    std::vector<std::uint8_t> cells_;
    std::vector<std::uint64_t> seen_;  // 上向きに通った所
};

// --- 2, 3. 角を見つけて、曲線にする ---

class Fitter {
public:
    Fitter(const Loop& loop, double smooth) : p_(loop.points), n_(loop.points.size()), size_(std::max(smooth, 1.0)), tolerance_(0.3 * smooth) {
        s_.resize(n_ + 1);
        for (std::size_t i = 0; i < n_; ++i) s_[i + 1] = s_[i] + norm(p_[(i + 1) % n_] - p_[i]);
        total_ = s_[n_];
        // 点のまわりの平均と広がりを、足し算の表から出す (3 周分)
        sums_.resize(n_ * 3 + 1);
        for (std::size_t i = 0; i < n_ * 3; ++i) {
            const std::size_t k = i % n_;
            const double w = (s_[k + 1] - s_[k] + (k > 0 ? s_[k] - s_[k - 1] : s_[n_] - s_[n_ - 1])) * 0.5;
            const V2 q = p_[k] - p_[0];
            Sum next = sums_[i];
            next.w += w;
            next.x += w * q.x;
            next.y += w * q.y;
            next.xx += w * q.x * q.x;
            next.xy += w * q.x * q.y;
            next.yy += w * q.y * q.y;
            sums_[i + 1] = next;
        }
    }

    Contour run() {
        find_corners();
        ContourBuilder out;
        if (corners_.empty()) {
            // 一番上の点から始める (図形の円と同じ)
            std::size_t first = 0;
            for (std::size_t i = 1; i < n_; ++i) {
                if (p_[i].y < p_[first].y - 1e-9) first = i;
            }
            const V2 way = direction(first, -4.0 * size_, 4.0 * size_);
            out.move_to(at(p_[first]));
            fit(out, {first, p_[first], way, 0.0}, {first + n_, p_[first], way, 0.0}, 0);
            return out.finish(true);
        }
        // 左上に一番近い角から始める
        const auto first = std::min_element(corners_.begin(), corners_.end(), [](const End& a, const End& b) { return a.p.x + a.p.y < b.p.x + b.p.y; });
        std::rotate(corners_.begin(), first, corners_.end());
        out.move_to(at(corners_[0].p));
        for (std::size_t i = 0; i < corners_.size(); ++i) {
            End from = corners_[i], to = corners_[(i + 1) % corners_.size()];
            if (to.i <= from.i) to.i += n_;
            if (from.i >= n_) {
                from.i -= n_;
                to.i -= n_;
            }
            fit(out, from, to, 0);
        }
        return out.finish(true);
    }

private:
    struct Sum {
        double w = 0, x = 0, y = 0, xx = 0, xy = 0, yy = 0;
    };
    // 曲線の端
    struct End {
        std::size_t i = 0;       // 点の番号 (2 周目は n_ を足したもの)
        V2 p;                    // 場所。角では、両側の線を伸ばして交わった所
        std::optional<V2> way;   // 進む向き。角では決めない
        double blurred = 0;      // ここから、この長さの中の点は、角が丸まっているので使わない
    };
    static Vec3 at(V2 p) { return {p.x, p.y, 0.0}; }

    double place(std::size_t i) const { return s_[i % n_] + total_ * static_cast<double>(i / n_); }
    V2 point(std::size_t i) const { return p_[i % n_]; }

    // 点 i から長さ s だけ離れた所の、すぐ手前の点の番号 (n_ 〜 2 n_ の周を真ん中にした番号)
    std::size_t near(std::size_t i, double s) const {
        double want = s_[i % n_] + s;
        std::size_t turn = n_;
        while (want < 0.0) {
            want += total_;
            turn -= n_;
        }
        while (want >= total_) {
            want -= total_;
            turn += n_;
        }
        return static_cast<std::size_t>(std::upper_bound(s_.begin(), s_.end(), want) - s_.begin()) - 1 + turn;
    }

    struct Line {
        V2 middle, way;
    };
    // 点 i から見て、長さ from〜to の間の点に合う直線
    Line line(std::size_t i, double from, double to) const {
        std::size_t a = near(i, from), b = near(i, to) + 1;
        if (b < a + 2) b = a + 2;
        b = std::min(b, n_ * 3);
        const Sum &u = sums_[a], &v = sums_[b];
        const double w = std::max(v.w - u.w, 1e-12), x = (v.x - u.x) / w, y = (v.y - u.y) / w;
        const double xx = (v.xx - u.xx) / w - x * x, xy = (v.xy - u.xy) / w - x * y, yy = (v.yy - u.yy) / w - y * y;
        const double half = (xx - yy) * 0.5, long_side = std::sqrt(half * half + xy * xy);
        V2 way = half >= 0.0 ? V2{half + long_side, xy} : V2{xy, long_side - half};
        const V2 chord = point(b - 1) - point(a);
        way = norm(way) > 1e-12 ? unit(way) : unit(chord);
        if (dot(way, chord) < 0.0) way = way * -1.0;
        return {V2{x, y} + p_[0], way};
    }
    V2 direction(std::size_t i, double from, double to) const {
        const double most = total_ * 0.2;
        return line(i, std::max(from, -most), std::min(to, most)).way;
    }

    void find_corners() {
        const double reach = std::min(3.0 * size_, total_ / 10.0), gap = reach * 0.25;
        std::vector<double> sharp(n_, 0.0);
        for (std::size_t i = 0; i < n_; ++i) {
            const V2 a1 = line(i, -gap - reach, -gap).way, b1 = line(i, gap, gap + reach).way;
            const double turn = angle(a1, b1);
            if (std::abs(turn) < kCorner) continue;
            // まわりの曲がり方から見込まれる分を引く。丸い線の途中を角と間違えないように
            const V2 a2 = line(i, -gap - reach * 2.0, -gap - reach).way, b2 = line(i, gap + reach, gap + reach * 2.0).way;
            const double side = turn > 0.0 ? 1.0 : -1.0, bend = std::max({angle(a2, a1) * side, angle(b1, b2) * side, 0.0});
            sharp[i] = std::max(std::abs(turn) - bend * (reach + gap * 2.0) / reach, 0.0);
        }
        for (std::size_t i = 0; i < n_; ++i) {
            if (sharp[i] < kCorner) continue;
            // まわりで一番とがった所だけ
            bool best = true;
            const double apart = reach * 0.8;
            double d = 0.0;
            for (std::size_t k = 1; k < n_ && best; ++k) {
                const std::size_t j = (i + k) % n_;
                d += s_[(j == 0 ? n_ : j)] - s_[(j == 0 ? n_ : j) - 1];
                if (d > apart) break;
                best = sharp[j] <= sharp[i];
            }
            d = 0.0;
            for (std::size_t k = 1; k < n_ && best; ++k) {
                const std::size_t j = (i + n_ - k) % n_;
                d += s_[j + 1] - s_[j];
                if (d > apart) break;
                best = sharp[j] < sharp[i];
            }
            if (!best) continue;
            const Line a = line(i, -gap - reach, -gap), b = line(i, gap, gap + reach);
            const double turn = angle(a.way, b.way), det = cross(a.way, b.way);
            if (std::abs(det) < 0.1) continue;
            const V2 q = a.middle + a.way * (cross(b.middle - a.middle, b.way) / det);
            // 画素のにじみで丸まったにしては遠すぎるときは、もともと丸い角
            double off = norm(q - p_[i]), beside = 0.0;
            for (const bool ahead : {true, false}) {
                for (std::size_t k = 0, j = i; k < 4; ++k) {
                    const std::size_t m = ahead ? (j + 1) % n_ : (j + n_ - 1) % n_;
                    const V2 e = p_[m] - p_[j], close = p_[j] + e * std::clamp(dot(q - p_[j], e) / std::max(dot(e, e), 1e-12), 0.0, 1.0);
                    if (norm(q - close) < off) {
                        off = norm(q - close);
                        beside = norm(close - p_[i]);
                    }
                    j = m;
                }
            }
            const double half = std::max(std::cos(turn * 0.5), 0.05);
            if (off > size_ * std::min(0.45 / half + 0.15, 4.0)) continue;
            corners_.push_back({i, q, std::nullopt, std::max(size_ * 0.8, off * 1.2) + beside});
        }
    }

    // from から to までを、曲線にして足す
    void fit(ContourBuilder& out, const End& from, const End& to, int depth) const {
        const double start = place(from.i), length = place(to.i) - start;
        const double low = start + std::min(from.blurred, length * 0.3), high = start + length - std::min(to.blurred, length * 0.3);
        std::vector<std::size_t> use;  // 合わせる点
        for (std::size_t i = from.i; i <= to.i; ++i) {
            const double s = place(i);
            if (s >= low && s <= high) use.push_back(i);
        }
        // まっすぐならまっすぐに
        const V2 chord = to.p - from.p, along = unit(chord);
        const double straight = std::max(tolerance_ * 0.4, 0.02);
        if (!from.way && !to.way && norm(chord) > 1e-6 &&
            std::all_of(use.begin(), use.end(), [&](std::size_t i) { return std::abs(cross(along, point(i) - from.p)) <= straight; })) {
            out.line_to(at(to.p));
            return;
        }
        if (use.size() < 3 || depth > 14) {
            out.line_to(at(to.p));
            return;
        }
        std::vector<double> t;
        for (const std::size_t i : use) t.push_back(std::clamp((place(i) - start) / length, 0.0, 1.0));
        Curve c;
        double worst = 0.0;
        std::size_t split = 0;
        for (int round = 0; round < 5; ++round) {
            c = solve(from, to, use, t, length);
            worst = 0.0;
            for (std::size_t k = 0; k < use.size(); ++k) {
                const double d = norm(c.at(t[k]) - point(use[k]));
                if (d > worst) {
                    worst = d;
                    split = k;
                }
            }
            if (worst <= tolerance_ * 0.5) break;
            if (worst > tolerance_ * 20.0 + 4.0 && round > 0) break;  // 合わせ直しても届かない
            for (std::size_t k = 0; k < use.size(); ++k) t[k] = c.nearer(point(use[k]), t[k]);
        }
        if (worst <= tolerance_) {
            out.cubic_to(at(c.a), at(c.b), at(to.p));
            return;
        }
        // 一番ずれた所で分ける。端に近すぎるときは、内側へ寄せる
        const double room = std::min(2.0 * size_, length * 0.25);
        double s = std::clamp(place(use[split]), start + room, start + length - room);
        std::size_t m = from.i;
        while (m < to.i && place(m) < s) ++m;
        if (m <= from.i || m >= to.i) {
            out.line_to(at(to.p));
            return;
        }
        // 向きは、分けた所のまわりから。角をまたがない
        const double before = std::max(place(m) - low, 0.5), after = std::max(high - place(m), 0.5), wide = std::min({4.0 * size_, before, after});
        End middle{m, point(m), direction(m % n_, -wide, wide), 0.0};
        fit(out, from, middle, depth + 1);
        fit(out, middle, to, depth + 1);
    }

    struct Curve {
        V2 p, a, b, q;
        V2 at(double t) const {
            const double u = 1.0 - t;
            return p * (u * u * u) + a * (3.0 * u * u * t) + b * (3.0 * u * t * t) + q * (t * t * t);
        }
        // 点に一番近い所へ、1 回だけ近づける (ニュートン法)
        double nearer(V2 v, double t) const {
            const double u = 1.0 - t;
            const V2 d = at(t) - v;
            const V2 d1 = (a - p) * (3.0 * u * u) + (b - a) * (6.0 * u * t) + (q - b) * (3.0 * t * t);
            const V2 d2 = (b - a * 2.0 + p) * (6.0 * u) + (q - b * 2.0 + a) * (6.0 * t);
            const double low = dot(d1, d1) + dot(d, d2);
            return low > 1e-12 ? std::clamp(t - dot(d, d1) / low, 0.0, 1.0) : t;
        }
    };

    // 両端を決めた 3 次ベジェのうち、点に一番よく合うもの。端の向きが決まっていれば、その向きの上で長さだけを決める
    Curve solve(const End& from, const End& to, const std::vector<std::size_t>& use, const std::vector<double>& t, double length) const {
        double aa = 1e-9, ab = 0.0, bb = 1e-9;
        V2 ra, rb;
        for (std::size_t k = 0; k < use.size(); ++k) {
            const double v = t[k], u = 1.0 - v, a = 3.0 * u * u * v, b = 3.0 * u * v * v;
            const V2 rest = point(use[k]) - from.p * (u * u * u) - to.p * (v * v * v);
            aa += a * a;
            ab += a * b;
            bb += b * b;
            ra = ra + rest * a;
            rb = rb + rest * b;
        }
        const double third = length / 3.0;
        Curve c{from.p, {}, {}, to.p};
        const double det = aa * bb - ab * ab;
        if (!from.way && !to.way) {
            if (det > 1e-9 * aa * bb) {
                c.a = (ra * bb - rb * ab) * (1.0 / det);
                c.b = (rb * aa - ra * ab) * (1.0 / det);
            } else {
                c.a = from.p + (to.p - from.p) * (1.0 / 3.0);
                c.b = from.p + (to.p - from.p) * (2.0 / 3.0);
            }
            return c;
        }
        if (from.way && to.way) {
            const V2 e = *from.way, f = *to.way * -1.0;
            // a = p + e α、b = q + f β
            const double m = dot(e, f) * ab, x = dot(ra - from.p * aa - to.p * ab, e), y = dot(rb - from.p * ab - to.p * bb, f), d = aa * bb - m * m;
            double alpha = d > 1e-9 * aa * bb ? (x * bb - y * m) / d : third, beta = d > 1e-9 * aa * bb ? (y * aa - x * m) / d : third;
            if (!(alpha > length * 1e-3) || !(beta > length * 1e-3) || alpha > length * 2.0 || beta > length * 2.0) alpha = beta = third;
            c.a = from.p + e * alpha;
            c.b = to.p + f * beta;
            return c;
        }
        // 片側だけ向きが決まっている。b (決まっていない側) を消して、α を解く
        const bool first = from.way.has_value();
        const V2 e = first ? *from.way : *to.way * -1.0, base = first ? from.p : to.p;
        const double kk = first ? aa : bb, oo = first ? bb : aa;
        const V2 rk = first ? ra : rb, ro = first ? rb : ra;
        const double d = kk - ab * ab / oo;
        double alpha = d > 1e-9 * kk ? dot(rk - base * kk - (ro - base * ab) * (ab / oo), e) / d : third;
        if (!(alpha > length * 1e-3) || alpha > length * 2.0) alpha = third;
        const V2 known = base + e * alpha, other = (ro - known * ab) * (1.0 / oo);
        (first ? c.a : c.b) = known;
        (first ? c.b : c.a) = other;
        return c;
    }

    static constexpr double kCorner = 0.4;  // これより急に向きが変わる所を、角とみなす (ラジアン)

    const std::vector<V2>& p_;
    std::size_t n_;
    double size_, tolerance_, total_ = 0;
    std::vector<double> s_;  // 初めの点からの長さ
    std::vector<Sum> sums_;
    std::vector<End> corners_;
};

Contour raw_contour(const Loop& l) {
    ContourBuilder b;
    for (const V2& p : l.points) b.line_to({p.x, p.y, 0.0});
    return b.finish(true);
}

bool surrounds(const Loop& outer, V2 q) {
    if (q.x < outer.left || q.x > outer.right || q.y < outer.top || q.y > outer.bottom) return false;
    bool inside = false;
    for (std::size_t i = 0, k = outer.points.size() - 1; i < outer.points.size(); k = i++) {
        const V2 a = outer.points[k], b = outer.points[i];
        if ((a.y > q.y) != (b.y > q.y) && q.x < a.x + (b.x - a.x) * (q.y - a.y) / (b.y - a.y)) inside = !inside;
    }
    return inside;
}

// 塗りの外側の輪を、文字を読む順に並べる: 同じ高さにあるものを 1 行とみなし、上の行から、行の中では左から
std::vector<std::size_t> reading_order(const std::vector<Loop>& loops, const std::vector<std::size_t>& outer) {
    struct Row {
        double top, bottom;
        std::vector<std::size_t> members;
    };
    std::vector<std::size_t> tall = outer;
    std::stable_sort(tall.begin(), tall.end(), [&](std::size_t a, std::size_t b) { return loops[a].bottom - loops[a].top > loops[b].bottom - loops[b].top; });
    std::vector<Row> rows;
    for (const std::size_t i : tall) {
        const Loop& l = loops[i];
        const auto same = std::find_if(rows.begin(), rows.end(), [&](const Row& r) {
            return std::min(l.bottom, r.bottom) - std::max(l.top, r.top) >= (l.bottom - l.top) * 0.5;
        });
        if (same != rows.end()) same->members.push_back(i);
        else if (rows.size() < 256) rows.push_back({l.top, l.bottom, {i}});
        else rows.back().members.push_back(i);
    }
    std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.top < b.top; });
    std::vector<std::size_t> out;
    for (Row& r : rows) {
        std::stable_sort(r.members.begin(), r.members.end(), [&](std::size_t a, std::size_t b) { return loops[a].left < loops[b].left; });
        out.insert(out.end(), r.members.begin(), r.members.end());
    }
    return out;
}

}  // namespace

ImageOutline trace_image(const AlphaImage& image, const OutlineLook& look) {
    ImageOutline out;
    if (!image.data || image.width <= 0 || image.height <= 0) return out;
    const double level = std::clamp(std::isfinite(look.threshold) ? look.threshold : 0.5, 0.0, 1.0) * 255.0;
    const double smooth = std::isfinite(look.smooth) ? std::clamp(look.smooth, 0.0, 100.0) : 1.0;
    std::vector<Loop> loops = Tracer(image, std::clamp(level, 0.5, 254.5)).run(out.limited, out.specks);

    std::vector<Contour> lines(loops.size());
    share_work(loops.size(), worker_count(loops.size()), [&](std::size_t i) { lines[i] = smooth > 0.0 ? Fitter(loops[i], smooth).run() : raw_contour(loops[i]); });

    // 穴を、それを囲む一番小さい輪とまとめる
    std::vector<std::size_t> outer;
    for (std::size_t i = 0; i < loops.size(); ++i) {
        if (loops[i].area > 0.0) outer.push_back(i);
    }
    const std::vector<std::size_t> order = reading_order(loops, outer);
    std::vector<std::vector<std::size_t>> holes(loops.size());
    for (std::size_t i = 0; i < loops.size(); ++i) {
        if (loops[i].area > 0.0) continue;
        std::size_t parent = loops.size();
        for (const std::size_t k : outer) {
            if ((parent == loops.size() || loops[k].area < loops[parent].area) && loops[k].area > -loops[i].area && surrounds(loops[k], loops[i].points[0])) parent = k;
        }
        if (parent < loops.size()) holes[parent].push_back(i);
    }
    const double half_x = image.width * 0.5, half_y = image.height * 0.5;
    int letter = 0;
    const auto add = [&](std::size_t i) {
        Contour& c = lines[i];
        if (c.points.size() < 2) return;
        for (PathPoint& p : c.points) {
            p.x = static_cast<float>(p.x - half_x);
            p.y = static_cast<float>(p.y - half_y);
        }
        c.letter = letter;
        out.path.push_back(std::move(c));
    };
    for (const std::size_t i : order) {
        add(i);
        for (const std::size_t h : holes[i]) add(h);
        ++letter;
    }
    return out;
}

}  // namespace stroke
