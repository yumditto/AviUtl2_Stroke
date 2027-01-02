#include "stroke/deform.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "stroke/bezier.hpp"
#include "stroke/noise.hpp"

namespace stroke {

namespace {

constexpr double kPi = std::numbers::pi;
constexpr double kTiny = 1e-3;      // これより近い点は、1 つにまとめる (px)
constexpr double kMaxTurn = 0.6;    // 1 区間で曲がってよい角度 (path.cpp と同じ)
constexpr int kMaxDepth = 14;
// 点の数の上限 (元の点に足す分)。とても細かい波を長い線にかけたときに、止まらなくなるのを防ぐ
constexpr double kMostSteps = 20000;       // 初めに区切る数。全部の線の合計
constexpr std::size_t kMostSplits = 60000;  // 途中の点を足す数。線 1 本ごと

double angle_between(const Vec3& a, const Vec3& b) {
    const Vec3 c{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    return std::atan2(norm(c), dot(a, b));
}

// 変形する前の線。長さ s で場所を引く。点の間は、点での向きに合わせた曲線でつなぐ
class Curve {
public:
    explicit Curve(const FlatContour& line) : pts_(line.points), closed_(line.closed) {}
    double length() const { return pts_.back().s; }
    bool closed() const { return closed_; }
    Vec3 at(double s) const {
        const double all = length();
        if (all <= 0.0) return pts_.front().p;
        if (closed_) s -= std::floor(s / all) * all;
        s = std::clamp(s, 0.0, all);
        const auto next = std::upper_bound(pts_.begin() + 1, pts_.end() - 1, s, [](double v, const FlatPoint& p) { return v < p.s; });
        return within(*(next - 1), *next, s);
    }
    static Vec3 within(const FlatPoint& a, const FlatPoint& b, double s) {
        const double size = b.s - a.s;
        if (size <= 0.0) return a.p;
        const double t = (s - a.s) / size, t2 = t * t, t3 = t2 * t, bend_a = (t3 - 2.0 * t2 + t) * size, bend_b = (t3 - t2) * size;
        return a.p + (b.p - a.p) * (3.0 * t2 - 2.0 * t3) + a.out * bend_a + b.in * bend_b;
    }

private:
    const std::vector<FlatPoint>& pts_;
    bool closed_;
};

struct Frame {
    Vec3 center;
    double length = 0;  // 箱の、軸の向きの長さ
};

Frame frame_of(const std::vector<FlatContour>& lines, bool vertical) {
    Vec3 low{1e30, 1e30, 1e30}, high{-1e30, -1e30, -1e30};
    for (const FlatContour& c : lines) {
        for (const FlatPoint& p : c.points) {
            low = {std::min(low.x, p.p.x), std::min(low.y, p.p.y), std::min(low.z, p.p.z)};
            high = {std::max(high.x, p.p.x), std::max(high.y, p.p.y), std::max(high.z, p.p.z)};
        }
    }
    if (low.x > high.x) return {};
    // 奥行きは、オブジェクトの面を軸にする
    return {{(low.x + high.x) * 0.5, (low.y + high.y) * 0.5, 0.0}, vertical ? high.y - low.y : high.x - low.x};
}

class Bender {
public:
    Bender(const Deform& d, const Frame& frame) : d_(d), frame_(frame), field_(d.seed) {
        if (frame.length <= kTiny) return;
        bend_ = d.bend * kPi / 180.0 / frame.length;
        twist_ = d.twist * kPi / 180.0 / frame.length;
        const double to = d.bend_to * kPi / 180.0;
        cos_ = std::cos(to);
        sin_ = std::sin(to);
    }
    // ねじれと曲げで、1px あたりに向きが変わる大きさ
    double rate() const { return std::abs(bend_) + std::abs(twist_); }

    Vec3 at(const Curve& line, double s, const Vec3& p, double period) const {
        Vec3 q = p;
        if (d_.wave != 0.0 && period > 0.0) {
            // 角でも線が切れないように、少し前から少し先への向きに垂直に動かす
            const double all = line.length(), reach = std::min(period / 4.0, all / 4.0);
            const double from = line.closed() ? s - reach : std::max(s - reach, 0.0), to = line.closed() ? s + reach : std::min(s + reach, all);
            const Vec3 d = line.at(to) - line.at(from);
            const double by = d_.wave * std::sin(2.0 * kPi * (s / period - d_.shift)) / std::max({std::hypot(d.x, d.y), (to - from) * 0.5, 1e-9});
            q.x += d.y * by;
            q.y -= d.x * by;
        }
        if (d_.noise != 0.0) {
            const NoiseField::Value by = field_.at(p.x / d_.size, p.y / d_.size, d_.moment);
            q.x += d_.noise * by.x;
            q.y += d_.noise * by.y;
        }
        if (bend_ == 0.0 && twist_ == 0.0) return q;
        double along = d_.vertical ? q.y - frame_.center.y : q.x - frame_.center.x, across = d_.vertical ? q.x - frame_.center.x : q.y - frame_.center.y, deep = q.z;
        if (twist_ != 0.0) {
            const double c = std::cos(twist_ * along), n = std::sin(twist_ * along), v = across;
            across = v * c - deep * n;
            deep = v * n + deep * c;
        }
        if (bend_ != 0.0) {
            // 曲げる向き (out) と、それに垂直な向き (stay) に分ける
            const double out = across * cos_ + deep * sin_, stay = deep * cos_ - across * sin_;
            const double a = bend_ * along, c = std::cos(a), n = std::sin(a);
            along = n / bend_ - out * n;
            const double moved = 2.0 * std::sin(a * 0.5) * std::sin(a * 0.5) / bend_ + out * c;
            across = moved * cos_ - stay * sin_;
            deep = moved * sin_ + stay * cos_;
        }
        return d_.vertical ? Vec3{frame_.center.x + across, frame_.center.y + along, deep} : Vec3{frame_.center.x + along, frame_.center.y + across, deep};
    }

private:
    const Deform& d_;
    Frame frame_;
    NoiseField field_;
    double bend_ = 0, twist_ = 0, cos_ = 1, sin_ = 0;
};

class Walker {
public:
    // step = これより長い区間は、初めから分けておく長さ
    Walker(const FlatContour& line, const Bender& bender, double period, double step, double tolerance, double radius)
        : curve_(line), bender_(bender), period_(period), step_(step), tolerance_(std::max(tolerance, 1e-3)), radius_(std::max(radius, 0.0)) {}

    std::vector<FlatPoint> run(const std::vector<FlatPoint>& pts, bool closed) {
        const std::size_t last = pts.size() - 1;
        if (last == 0) {
            FlatPoint p = pts[0];
            p.p = place(pts[0].s, pts[0].p);
            return {p};
        }
        out_.reserve(pts.size() * 2);
        Sample from;
        for (std::size_t i = 0; i < last; ++i) {
            const FlatPoint &a = pts[i], &b = pts[i + 1];
            a_ = &a;
            b_ = &b;
            nudge_ = std::min(0.01, (b.s - a.s) * 0.25);
            // 角と線の端では、それぞれの側の向きにする。なめらかな所は、両側から同じ向きになる
            if (i == 0) {
                from = ending(pts[last], a, closed, true, pts[last - 1], b);
                from.s = a.s;  // 閉じ目では、線の初めと終わりで s が違う
                emit(from, a.width, a.twist, a.round);
            }
            Sample to = ending(b, i + 1 == last ? pts[0] : b, true, i + 1 < last || closed, a, i + 1 == last ? pts[1] : pts[i + 2]);
            to.s = b.s;
            const int count = std::max(static_cast<int>(std::ceil((b.s - a.s) / step_)), 1);
            Sample before = from;
            for (int k = 1; k <= count; ++k) {
                const double s = a.s + (b.s - a.s) * k / count;
                Sample now = k == count ? to : middle(s);
                walk(before, now, 0);
                const double t = (s - a.s) / (b.s - a.s);
                emit(now, a.width + (b.width - a.width) * t, a.twist + (b.twist - a.twist) * t, k == count && b.round);
                before = now;
            }
            from = to;
        }
        if (closed && out_.size() > 1) {
            FlatPoint &a = out_.front(), &z = out_.back();
            z.p = a.p;
            a.in = z.in;
            z.out = a.out;
            a.round = z.round = a.round || z.round;
        }
        double s = 0.0;
        for (std::size_t i = 0; i < out_.size(); ++i) {
            if (i > 0) s += norm(out_[i].p - out_[i - 1].p);
            out_[i].s = s;
        }
        return std::move(out_);
    }

private:
    struct Sample {
        double s = 0;
        Vec3 p, in, out;
    };

    Vec3 place(double s, const Vec3& p) const { return bender_.at(curve_, s, p, period_); }
    Vec3 along(const FlatPoint& a, const FlatPoint& b, double s) const { return place(s, Curve::within(a, b, s)); }

    // 今の区間の途中
    Sample middle(double s) const {
        Sample m;
        m.s = s;
        m.p = along(*a_, *b_, s);
        m.in = m.out = direction(along(*a_, *b_, s + nudge_) - along(*a_, *b_, s - nudge_), a_->out);
        return m;
    }

    // 元の線の点。before・after = 前後の区間の、向こう側の点。閉じ目では、同じ場所が線の終わり (in の側) と初め (out の側) の 2 つになる
    Sample ending(const FlatPoint& arrive, const FlatPoint& leave, bool has_in, bool has_out, const FlatPoint& before, const FlatPoint& after) const {
        Sample m;
        const FlatPoint& own = has_out ? leave : arrive;
        m.s = own.s;
        m.p = place(own.s, own.p);
        const double back = has_in ? std::min(0.01, (arrive.s - before.s) * 0.25) : 0.0, on = has_out ? std::min(0.01, (after.s - leave.s) * 0.25) : 0.0;
        if (back > 0.0) m.in = along(before, arrive, arrive.s - back);
        if (on > 0.0) m.out = along(leave, after, leave.s + on);
        if (back > 0.0 && on > 0.0 && dot(arrive.in, leave.out) > 1.0 - 1e-6) {
            // 前後で同じだけ離れた所を使わないと、曲がりの分だけ向きがずれる
            const double by = std::min(back, on);
            m.in = m.out = direction(along(leave, after, leave.s + by) - along(before, arrive, arrive.s - by), leave.out);
            return m;
        }
        m.in = back > 0.0 ? direction(m.p - m.in, arrive.in) : Vec3{};
        m.out = on > 0.0 ? direction(m.out - m.p, leave.out) : m.in;
        if (back <= 0.0) m.in = m.out;
        return m;
    }

    static Vec3 direction(const Vec3& d, const Vec3& other) { return norm(d) > 1e-9 ? unit(d) : other; }

    // a から b までの途中の点を足す (a と b は足さない)
    void walk(const Sample& a, const Sample& b, int depth) {
        if (depth >= kMaxDepth || splits_ >= kMostSplits) return;
        const auto flat = [&](double length, double turn) {
            return length <= kTiny || (turn <= kMaxTurn && (length * turn + radius_ * turn * turn) / 8.0 <= tolerance_);
        };
        // 短い区間では、途中で行って戻ることが無いので、両端だけで決める
        const bool brief = b.s - a.s <= step_ * 0.5;
        if (brief && flat(norm(b.p - a.p), angle_between(a.out, b.in))) return;
        const Sample m = middle((a.s + b.s) * 0.5);
        if (!brief && flat(norm(m.p - a.p) + norm(b.p - m.p), angle_between(a.out, m.in) + angle_between(m.out, b.in))) return;
        ++splits_;
        walk(a, m, depth + 1);
        const double t = (m.s - a_->s) / (b_->s - a_->s);
        emit(m, a_->width + (b_->width - a_->width) * t, a_->twist + (b_->twist - a_->twist) * t, false);
        walk(m, b, depth + 1);
    }

    void emit(const Sample& m, double width, double twist, bool round) {
        if (!out_.empty() && norm(m.p - out_.back().p) <= kTiny) {
            // 折り返しで点が重なった所。長さは無いものとして、向きの変わりだけを残す
            FlatPoint& last = out_.back();
            if (out_.size() > 1 && angle_between(last.in, m.out) > 0.05) last.round = true;
            last.out = m.out;
            last.round = last.round || round;
            return;
        }
        FlatPoint f;
        f.p = m.p;
        f.in = m.in;
        f.out = m.out;
        f.width = width;
        f.twist = twist;
        f.round = round;
        out_.push_back(f);
    }

    Curve curve_;
    const Bender& bender_;
    double period_, step_, tolerance_, radius_;
    const FlatPoint *a_ = nullptr, *b_ = nullptr;  // 今の区間
    double nudge_ = 0.01;
    std::size_t splits_ = 0;
    std::vector<FlatPoint> out_;
};

}  // namespace

void Deform::tidy() {
    const auto clean = [](double& v, double most) { v = std::isfinite(v) ? std::clamp(v, -most, most) : 0.0; };
    for (double* v : {&bend, &bend_to, &twist, &wave, &period, &shift, &noise, &size, &moment}) clean(*v, 1e6);
    if (!(period > 0.0)) wave = 0.0;
    if (!(size > 0.0)) noise = 0.0;
    if (wave == 0.0) period = shift = 0.0;
    shift -= std::floor(shift);
    if (noise == 0.0) {
        size = moment = 0.0;
        seed = 0;
    }
    if (bend == 0.0) bend_to = 0.0;
    if (bend == 0.0 && twist == 0.0) vertical = false;
}

bool Deform::leaves_plane() const { return twist != 0.0 || (bend != 0.0 && std::abs(std::sin(bend_to * kPi / 180.0)) > 1e-9); }

Deform Deform::scaled(double amount, double by) const {
    Deform d = *this;
    d.bend *= amount;
    d.twist *= amount;
    d.wave *= amount;
    d.noise *= amount;
    d.shift += by;
    d.tidy();
    return d;
}

std::vector<FlatContour> deform_lines(const std::vector<FlatContour>& lines, const Deform& deform, double tolerance, double radius) {
    Deform d = deform;
    d.tidy();
    if (!d.any()) return lines;
    const Bender bender(d, frame_of(lines, d.vertical));
    double all = 0.0;
    for (const FlatContour& c : lines) all += c.points.empty() ? 0.0 : c.points.back().s;
    // 波の山を飛ばさないように、初めから区切っておく
    double step = 1e30;
    if (bender.rate() > 0.0) step = std::min(step, 0.25 / bender.rate());
    if (d.noise != 0.0) step = std::min(step, d.size / 8.0);
    std::vector<FlatContour> out;
    out.reserve(lines.size());
    for (const FlatContour& c : lines) {
        if (c.points.empty()) continue;
        const double length = c.points.back().s;
        double period = d.period;
        if (period > 0.0 && c.closed) period = length / std::max(std::round(length / period), 1.0);
        const double own = std::max(period > 0.0 ? std::min(step, period / 16.0) : step, all / kMostSteps);
        FlatContour f;
        f.points = Walker(c, bender, period, std::max(own, 1e-3), tolerance, radius).run(c.points, c.closed);
        f.closed = c.closed && f.points.size() > 1;
        f.line = c.line;
        f.letter = c.letter;
        f.even_odd = c.even_odd;
        out.push_back(std::move(f));
    }
    return out;
}

}  // namespace stroke
