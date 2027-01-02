#include "stroke/dash.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "line_slice.hpp"

namespace stroke {

namespace {

constexpr double kFinest = 0.5;  // 1 区切りがこれより短ければ、粒は見えない (px)

double sane(double v, double low, double high) { return std::isfinite(v) ? std::clamp(v, low, high) : low; }

}  // namespace

DashSlots dash_slots(const Dash& dash, double length, bool closed, double start, double end, double width) {
    const bool dots = dash.mode == DashMode::Dot;
    // 粒は、開いた線では見た目の端から端まで (丸い端のふくらみも入れて) に並べる
    const double span = closed ? length : length + start + end;
    const double size = sane(dash.length, 0.0, 1e6), gap = sane(dash.gap, 0.0, 1e6), share = sane(dash.share, 0.0, 1.0);
    double period = 0.0, piece = 0.0;
    if (dash.unit == DashUnit::Count) {
        const double count = std::clamp(dash.count, 1, 1000000);
        if (closed) {
            period = length / count;
        } else if (count == 1) {
            period = span;
        } else {  // 始まりにも終わりにも粒がある。太さより短い粒は、線の端の点に乗せる
            period = span / (count - 1.0 + share);
            if (dots || period * share < start + end) period = length / (count - 1.0);
        }
        piece = !closed && !dots && count == 1 ? span : period * share;
    } else {
        piece = dots ? width : size;
        period = piece + gap;
        if (closed && period >= kFinest) {  // つなぎ目に半端が出ないように、少しだけ伸び縮みさせる
            const double fit = length / std::max(std::round(length / period), 1.0);
            piece *= fit / period;
            period = fit;
        }
    }
    DashSlots s;
    s.period = period;
    s.length = dots ? 0.0 : piece;
    const double seen = std::max(dots ? width : piece, (dash.start_cap ? width * 0.5 : 0.0) + (dash.end_cap ? width * 0.5 : 0.0));
    if (!(period >= kFinest) || !(length / period <= dash.limit) || (!dots && piece >= period - 1e-6)) {
        s.solid = true;
        s.cover = period > 0.0 ? std::min(seen / period, 1.0) : 1.0;
        return s;
    }
    const double offset = std::isfinite(dash.offset) ? dash.offset - std::floor(dash.offset) : 0.0;
    // 閉じた線では、粒の真ん中を線の初めの点に置く (四角の角や円の真上に、粒がそろう)。
    // 開いた線では、破線でない線と同じ所から始める。太さより短い粒は、真ん中が線の初めの点に来る
    const double inset = piece < start + end ? piece * start / (start + end) : start;
    s.first = (dots ? 0.0 : closed ? -piece * 0.5 : -inset) + offset * period;
    return s;
}

namespace slicing {

namespace {

class Dasher {
public:
    Dasher(std::vector<FlatContour>& out, const FlatContour& line, const Layout& layout, const DashSlots& slots, bool joined, const std::vector<double>& knots,
           double half_width)
        : out_(out), pts_(line.points), length_(line.points.back().s), layout_(layout), slots_(slots), joined_(joined), knots_(knots), half_(half_width) {
        for (const FlatPoint& p : pts_) widest_ = std::max(widest_, p.width);
        widest_ *= half_ * stroke::widest(layout.width);
        for (const double t : knots_) whole_marks_.push_back(t * length_);
    }

    void add(const Part& window, bool ring) {
        window_ = window;
        ring_ = ring;
        const double from = ring ? 0.0 : window.from - cap(true) * radius(window.from), to = ring ? 0.0 : window.to + cap(false) * radius(window.to);
        long long first = 0, last = std::llround(length_ / slots_.period) - 1;
        if (!ring) {
            first = static_cast<long long>(std::ceil((from - widest_ * 2.0 - slots_.length - slots_.first) / slots_.period));
            last = static_cast<long long>(std::floor((to + widest_ * 2.0 - slots_.first) / slots_.period));
        }
        for (long long k = first; k <= last; ++k) one(slots_.first + static_cast<double>(k) * slots_.period);
    }

private:
    double cap(bool start) const { return (start ? layout_.dash.start_cap : layout_.dash.end_cap) ? 1.0 : 0.0; }

    // 元の線の上の場所に直す
    double wrap(double u) const { return joined_ ? u - std::floor(u / length_) * length_ : std::clamp(u, 0.0, length_); }

    FlatPoint point(double s) const {
        const auto next = std::partition_point(pts_.begin() + 1, pts_.end() - 1, [&](const FlatPoint& p) { return p.s <= s; });
        const FlatPoint &a = *(next - 1), &b = *next;
        if (s - a.s <= kSnap) return a;
        if (b.s - s <= kSnap) return b;
        return between(a, b, s);
    }

    // 見えている範囲の中での位置。u は窓の中か、閉じた線を 1 周した先
    double seen(double u) const {
        if (ring_) u -= std::floor((u - window_.from) / length_) * length_;
        return std::clamp(window_.seen(u), 0.0, 1.0);
    }

    // 太さの半分 (px)。「破線ごと」の変化は入れない
    double radius(double u) const {
        const double s = wrap(u);
        double k = 1.0;
        if (layout_.width_along == Along::Whole) k = width_at(layout_.width, s / length_);
        if (layout_.width_along == Along::Visible) k = width_at(layout_.width, seen(u));
        return point(s).width * k * half_;
    }

    // 粒 1 つ。a = 見た目の始まり
    void one(double a) {
        const bool own_width = layout_.width_along == Along::Dash;
        double b = a + slots_.length;
        // 端のふくらみの分だけ内側に、線の芯を置く
        const double start_share = own_width ? width_at(layout_.width, 0.0) : 1.0, end_share = own_width ? width_at(layout_.width, 1.0) : 1.0;
        double ra = 0.0, rb = 0.0;
        for (int i = 0; i < 2; ++i) {
            ra = cap(true) * radius(a + ra) * start_share;
            rb = cap(false) * radius(b - rb) * end_share;
        }
        double c0 = a + ra, c1 = b - rb;
        if (c1 <= c0) {  // 太さより短い粒は、端と端がくっついた形 (丸なら円)
            const double middle = ra + rb > 0.0 ? a + slots_.length * ra / (ra + rb) : (a + b) * 0.5;
            const double r = radius(middle) * (own_width ? width_at(layout_.width, 0.5) : 1.0);
            ra = cap(true) * r;
            rb = cap(false) * r;
            c0 = c1 = middle;
            a = c0 - ra;
            b = c1 + rb;
        }
        double d0 = c0, d1 = c1, scale = 1.0;
        if (!ring_) {  // 見えている範囲で切る
            d0 = std::max(c0, window_.from + window_.open);
            d1 = std::min(c1, window_.to - window_.shut);
            if (d0 > d1) {
                if ((window_.open > 0.0 && c1 < d0) || (window_.shut > 0.0 && c0 > d1)) return;  // 端の飾りの下
                // 芯はまだ見えていないが、端のふくらみは見え始めている。その場で少しずつ大きくする (急に現れないように)
                const bool entering = c0 > window_.to;
                const double edge = entering ? cap(false) * radius(window_.to) + ra : cap(true) * radius(window_.from) + rb;
                const double inside = edge - (entering ? c0 - window_.to : window_.from - c1);
                scale = edge > 0.0 ? inside / edge : 0.0;
                if (!(scale > 1e-3)) return;
                d0 = d1 = entering ? c0 : c1;
            }
            if (!joined_) {
                d0 = std::clamp(d0, 0.0, length_);
                d1 = std::clamp(d1, 0.0, length_);
            }
        }
        // 1px より小さい粒は、1px の大きさのまま薄くする
        double fade = 1.0;
        const double caps = cap(true) + cap(false), core = d1 - d0;
        if (caps > 0.0) {
            const double r = (c0 == c1 ? std::max(ra, rb) : radius((d0 + d1) * 0.5)) * scale;
            if (r < 0.5) fade = (core + caps * r) / (core + caps * 0.5);
        } else if (core < kFinest) {
            fade = core / kFinest;
            if (!(fade > 1e-6)) return;
            d0 = (d0 + d1 - kFinest) * 0.5;
            d1 = d0 + kFinest;
            if (!joined_) {
                d0 = std::clamp(d0, 0.0, std::max(length_ - kFinest, 0.0));
                d1 = std::min(d0 + kFinest, length_);
            }
        }

        const auto place = [&](FlatPoint& p, double u, double path_at) {
            double t = path_at;
            if (own_width) t = c1 > c0 ? std::clamp((u - c0) / (c1 - c0), 0.0, 1.0) : 0.5;
            else if (layout_.width_along == Along::Visible) t = seen(u);
            p.width *= width_at(layout_.width, t) * scale;
            p.fade = fade;
            p.at_in = p.at_out = layout_.color_along == Along::Dash      ? std::clamp((u - a) / std::max(b - a, 1e-9), 0.0, 1.0)
                                 : layout_.color_along == Along::Visible ? seen(u)
                                                                         : path_at;
            if (const BrushLook& brush = layout_.brush; brush.on) {
                const double window = (window_.to - window_.from) / std::max(window_.seen_to - window_.seen_from, 1e-9);
                p.reel_in = p.reel_out = brush.along == Along::Dash      ? reel_at(brush, std::clamp(u - a, 0.0, b - a), b - a, false)
                                         : brush.along == Along::Visible ? reel_at(brush, seen(u) * window, window, false)
                                                                         : reel_at(brush, path_at * length_, length_, joined_);
            }
        };
        std::vector<FlatPoint> pts;
        if (d1 - d0 <= kSnap * 2.0) {
            const double s = wrap(d0);
            FlatPoint p = point(s);
            const Vec3 d{p.in.x + p.out.x, p.in.y + p.out.y, p.in.z + p.out.z};  // 角の上の粒は、前後の向きの真ん中を向く
            const double n = std::hypot(d.x, d.y, d.z);
            p.in = p.out = n > 1e-6 ? Vec3{d.x / n, d.y / n, d.z / n} : p.out;
            place(p, d0, s / length_);
            pts.push_back(p);
        } else {
            for (double from = d0; from < d1 - kSnap;) {
                // 元の線の閉じ目と、見えている範囲の始まりで区切る。色と太さの位置が、そこで終わりから初めへ飛ぶ
                double to = d1;
                if (joined_) to = std::min(to, (std::floor((from + kSnap) / length_) + 1.0) * length_);
                if (ring_) to = std::min(to, window_.from + (std::floor((from + kSnap - window_.from) / length_) + 1.0) * length_);
                const double middle = (from + to) * 0.5, turn = joined_ ? std::floor(middle / length_) * length_ : 0.0;
                const double shift = ring_ ? std::floor((middle - window_.from) / length_) * length_ : 0.0;
                std::vector<double> marks;
                if (layout_.width_along != Along::Whole) {
                    for (const double t : knots_) marks.push_back((own_width ? c0 + (c1 - c0) * t : window_.place(t) + shift) - turn);
                }
                std::vector<FlatPoint> part = slice(pts_, std::clamp(from - turn, 0.0, length_), std::clamp(to - turn, 0.0, length_),
                                                    layout_.width_along == Along::Whole ? whole_marks_ : marks);
                for (FlatPoint& p : part) {
                    double u = p.s + turn;
                    if (ring_) u = std::clamp(u, window_.from + shift + 1e-9 * length_, window_.from + shift + length_ * (1.0 - 1e-9));
                    place(p, u, p.s / length_);
                }
                if (pts.empty()) pts = std::move(part);
                else join_onto(pts, part);
                from = to;
            }
            pts.front().in = pts.front().out;
            pts.back().out = pts.back().in;
        }
        if (layout_.color_along == Along::Dash) pts.front().at_beyond = pts.back().at_beyond = 1.0 / std::max(b - a, 1e-9);
        FlatContour made = finish(std::move(pts), false);
        made.plain_start = !ring_ && window_.open > 0.0 && c0 < d0;
        made.plain_end = !ring_ && window_.shut > 0.0 && c1 > d1;
        add_line(out_, std::move(made), layout_.brush);
    }

    std::vector<FlatContour>& out_;
    const std::vector<FlatPoint>& pts_;
    double length_;
    const Layout& layout_;
    const DashSlots& slots_;
    bool joined_, ring_ = false;
    Part window_;
    const std::vector<double>& knots_;
    std::vector<double> whole_marks_;
    double half_, widest_ = 0;
};

}  // namespace

void add_dashes(std::vector<FlatContour>& out, const FlatContour& line, const Layout& layout, const DashSlots& slots, const std::vector<Part>& parts, bool ring,
                bool joined, const std::vector<double>& knots, double half_width) {
    Dasher d(out, line, layout, slots, joined, knots, half_width);
    for (const Part& p : parts) d.add(p, ring);
}

}  // namespace slicing

}  // namespace stroke
