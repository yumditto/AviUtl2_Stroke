#include "stroke/layout.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

#include "line_slice.hpp"
#include "stroke/bezier.hpp"

namespace stroke {

using namespace slicing;

namespace {

constexpr double kCloseEnough = 0.25;  // 閉じ目の太さの差がこれ以下なら、つながった線とみなす (px)

std::vector<Part> visible_parts(const Trim& trim, double length, bool& whole) {
    const auto sane = [](double v, double fallback) { return std::isfinite(v) ? v : fallback; };
    double a = std::clamp(sane(trim.start, 0.0), 0.0, 1.0), b = std::clamp(sane(trim.end, 1.0), 0.0, 1.0);
    if (a > b) std::swap(a, b);
    const double size = b - a, offset = std::clamp(sane(trim.offset, 0.0), -1.0e6, 1.0e6);
    whole = false;
    if (!(size > 0.0)) return {};
    a += offset;
    if (!trim.loop) {
        const double from = std::max(a, 0.0), to = std::min(a + size, 1.0);
        if (!(to > from)) return {};
        whole = from <= 0.0 && to >= 1.0;
        return {{from * length, to * length, 0.0, 1.0}};
    }
    a -= std::floor(a);
    if (a * length < 1e-3 || (1.0 - a) * length < 1e-3) a = 0.0;  // 1 周ちょうどのずらしで、とても短い切れ端を作らない
    whole = size >= 1.0;
    if (a + size <= 1.0 + 1e-9) return {{a * length, std::min(a + size, 1.0) * length, 0.0, 1.0}};
    const double first = (1.0 - a) / size;
    return {{a * length, length, 0.0, first}, {0.0, (a + size - 1.0) * length, first, 1.0}};
}

// 線の上の場所 s の点
FlatPoint spot_at(const std::vector<FlatPoint>& pts, double s) {
    const auto next = std::partition_point(pts.begin() + 1, pts.end() - 1, [&](const FlatPoint& p) { return p.s <= s; });
    const FlatPoint &a = *(next - 1), &b = *next;
    return s <= a.s ? a : s >= b.s ? b : between(a, b, s);
}

// 見えている所の初めから at 進んだ所
double along_parts(const std::vector<Part>& parts, double at) {
    for (const Part& p : parts) {
        if (at <= p.to - p.from || &p == &parts.back()) return std::clamp(p.from + at, p.from, p.to);
        at -= p.to - p.from;
    }
    return 0.0;
}

// 端の飾りの分だけ線を短くして、飾りを置く短い線を作る。線が足りないときは飾りを小さくするので、トリムで線が伸び始めるときに、急に現れない
struct EndMarks {
    FlatContour start, end;
    bool any = false;
};
EndMarks place_marks(const FlatContour& line, const Layout& layout, std::vector<Part>& parts) {
    EndMarks out;
    const MarkFit &a = layout.start_mark, &b = layout.end_mark;
    if (!a.on && !b.on) return out;
    double seen = 0.0;
    for (const Part& p : parts) seen += p.to - p.from;
    const double need = (a.on ? a.extent : 0.0) + (b.on ? b.extent : 0.0), size = need > seen ? seen / need : 1.0;
    if (!(size > 0.0)) return out;
    const double open = a.on ? a.cut * size : 0.0, shut = b.on ? b.cut * size : 0.0, length = line.points.back().s;
    const auto make = [&](const MarkFit& fit, MarkEnd which) {
        const bool start = which == MarkEnd::Start;
        const double tip_at = start ? 0.0 : seen, back_at = std::clamp(tip_at + (start ? 1.0 : -1.0) * std::max((fit.aim > 0.0 ? fit.aim : fit.extent) * size, 1e-3), 0.0, seen);
        const double at = along_parts(parts, tip_at);
        FlatPoint tip = spot_at(line.points, start ? parts.front().from : parts.back().to), back = spot_at(line.points, along_parts(parts, back_at));
        const Vec3 way = tip.p - back.p;
        Vec3 d = norm(way) > 1e-6 ? unit(way) : start ? tip.out * -1.0 : tip.in;
        for (FlatPoint* const p : {&tip, &back}) {
            p->in = p->out = d;
            p->width = size;
            p->round = false;
            p->at_beyond = 0.0;
            p->at_in = p->at_out = layout.color_along == Along::Whole ? std::clamp(at / length, 0.0, 1.0) : start ? 0.0 : 1.0;
        }
        back.s = 0.0;
        tip.s = std::max(norm(way), 1e-6);
        FlatContour c;
        c.points = {back, tip};
        c.line = line.line;
        c.letter = line.letter;
        c.mark = which;
        return c;
    };
    if (a.on) out.start = make(a, MarkEnd::Start);
    if (b.on) out.end = make(b, MarkEnd::End);
    out.any = true;
    // 線を描く所を狭める。飾りの下にすっかり隠れる部分は、無くす
    double at = 0.0;
    std::vector<Part> kept;
    for (Part p : parts) {
        const double size_of = p.to - p.from;
        p.open = std::max(open - at, 0.0);
        p.shut = std::max(at + size_of - (seen - shut), 0.0);
        at += size_of;
        if (p.open + p.shut < size_of - kSnap) kept.push_back(p);
    }
    parts = std::move(kept);
    return out;
}

// 線を、飾り mark の下へ伸ばす。line = 飾りの付く線 (start = その初めの端)
void tuck_under(FlatContour& line, const FlatContour& mark, const MarkFit& fit, bool start) {
    std::vector<FlatPoint>& pts = line.points;
    if (line.closed || line.image || pts.size() < 2) return;
    const FlatPoint tip = mark.points.back();
    const double by = fit.under * tip.width;
    FlatPoint& end = start ? pts.front() : pts.back();
    if (!(by > 1e-3) || norm(end.p - tip.p) > 1e-3) return;  // 破線のすき間が端に来ていれば、つなぐものが無い
    const Vec3 way = fit.along ? tip.in : Vec3{1, 0, 0};
    const double c = std::cos(fit.angle), s = std::sin(fit.angle);
    const Vec3 out{way.x * c - way.y * s, way.x * s + way.y * c, way.z};
    const FlatPoint& next = start ? pts[1] : pts[pts.size() - 2];
    const double run = std::abs(end.s - next.s), rate = run > 1e-9 ? (end.reel_in - (start ? next.reel_in : next.reel_out)) / run : 0.0;
    end.round = true;
    FlatPoint far = end;
    far.p = end.p + out * by;
    far.round = false;
    far.reel_in = far.reel_out = end.reel_in + rate * by;
    if (start) {
        end.in = far.in = far.out = out * -1.0;
        for (FlatPoint& p : pts) p.s += by;
        far.s = 0.0;
        pts.insert(pts.begin(), far);
        line.plain_start = true;
    } else {
        end.out = far.in = far.out = out;
        far.s = end.s + by;
        pts.push_back(far);
        line.plain_end = true;
    }
}

}  // namespace

namespace slicing {

std::vector<FlatPoint> slice(const std::vector<FlatPoint>& pts, double from, double to, const std::vector<double>& marks) {
    std::vector<FlatPoint> out;
    const auto last = [&] { return out.back().s; };
    // from のすぐ手前の点 (最後の 1 つ手前まで)
    const auto past = std::partition_point(pts.begin() + 1, pts.end() - 1, [&](const FlatPoint& p) { return p.s <= from + kSnap; });
    std::size_t i = static_cast<std::size_t>(past - pts.begin()) - 1;
    const auto after = std::partition_point(past, pts.end(), [&](const FlatPoint& p) { return p.s < to; });
    out.reserve(static_cast<std::size_t>(after - past) + 3 + marks.size());
    // 始まり。折れ線の点の上なら、その点をそのまま使う (角の向きが残る)
    if (from - pts[i].s <= kSnap) out.push_back(pts[i]);
    else if (pts[i + 1].s - from <= kSnap) out.push_back(pts[++i]);
    else out.push_back(between(pts[i], pts[i + 1], from));
    auto mark = std::upper_bound(marks.begin(), marks.end(), last() + kSnap);
    const auto add_marks = [&](const FlatPoint& a, const FlatPoint& b, double until) {
        for (; mark != marks.end() && *mark < until - kSnap; ++mark) {
            // とても短い線では、間を空ける
            if (*mark - last() > 0.02) out.push_back(between(a, b, *mark));
        }
    };
    for (; i + 1 < pts.size(); ++i) {
        const FlatPoint &a = pts[i], &b = pts[i + 1];
        const bool finish = b.s >= to - kSnap;
        add_marks(a, b, finish ? to : b.s);
        if (!finish) {
            if (b.s > last()) out.push_back(b);
            continue;
        }
        if (std::abs(b.s - to) <= kSnap) out.push_back(b);
        else if (to - last() > 0.0) out.push_back(between(a, b, to));
        break;
    }
    return out;
}

void join_onto(std::vector<FlatPoint>& a, const std::vector<FlatPoint>& b) {
    FlatPoint& seam = a.back();
    const FlatPoint& next = b.front();
    seam.out = next.out;
    seam.at_out = next.at_out;
    seam.reel_out = next.reel_out;
    seam.width = std::max(seam.width, next.width);
    seam.round = seam.round || next.round;
    a.insert(a.end(), b.begin() + 1, b.end());
}

FlatContour finish(std::vector<FlatPoint> pts, bool closed) {
    double s = 0.0, before = pts.front().s;
    for (FlatPoint& p : pts) {
        s += p.s >= before ? p.s - before : p.s;  // 線の終わりから初めへつないだ所では、元の長さが 0 から始まる
        before = p.s;
        p.s = s;
    }
    return {std::move(pts), closed};
}

}  // namespace slicing

std::vector<FlatContour> lay_out(const std::vector<FlatContour>& lines, const Layout& wanted, double half_width, double tolerance) {
    Layout layout = wanted;
    if (layout.dash.mode == DashMode::None) {  // 粒が無ければ、「破線ごと」は線全体が 1 粒
        if (layout.width_along == Along::Dash) layout.width_along = Along::Whole;
        if (layout.color_along == Along::Dash) layout.color_along = Along::Whole;
    }
    std::vector<FlatContour> out;
    const std::vector<double> knots = width_knots(layout.width, half_width, tolerance);
    const double first_width = width_at(layout.width, 0.0), last_width = width_at(layout.width, 1.0);
    const std::vector<Trim> trims = order_trims(lines, layout.trim, layout.order);
    // 1 本の線の、始まりの飾り・線 (add が足す)・終わりの飾りを、この順に足す
    const auto with_marks = [&](EndMarks& marks, const auto& add) {
        const bool starts = layout.start_mark.on && marks.any, ends = layout.end_mark.on && marks.any;
        if (starts) out.push_back(std::move(marks.start));
        const std::size_t first = out.size();
        add();
        if (starts && out.size() > first) tuck_under(out[first], out[first - 1], layout.start_mark, true);
        if (ends && out.size() > first) tuck_under(out.back(), marks.end, layout.end_mark, false);
        if (ends) out.push_back(std::move(marks.end));
    };
    for (const FlatContour& line : lines) {
        if (line.points.empty()) continue;
        const double length = line.points.back().s;
        bool whole = false;
        std::vector<Part> parts = visible_parts(trims[static_cast<std::size_t>(&line - lines.data())], length, whole);
        if (parts.empty()) continue;
        if (line.points.size() < 2 || !(length > 0.0)) {  // 点だけの線。位置の真ん中の太さで描く
            FlatContour dot{{line.points.front()}, false};
            dot.points[0].width *= width_at(layout.width, 0.5);
            out.push_back(std::move(dot));
            continue;
        }
        // 全部が見えていて、どちらも「見えている範囲」が基準でないなら、ずらしても絵は変わらない (端の飾りが無ければ)
        const bool marked = layout.start_mark.on || layout.end_mark.on;
        const bool from_seen = layout.width_along == Along::Visible || layout.color_along == Along::Visible || (layout.brush.on && layout.brush.along == Along::Visible);
        if (!marked && whole && line.closed && !from_seen) parts = {{0.0, length, 0.0, 1.0}};

        double fade = 1.0;
        if (layout.dash.mode != DashMode::None) {
            const double head = line.points.front().width * half_width, tail = line.points.back().width * half_width;
            const DashSlots slots = dash_slots(layout.dash, length, line.closed, layout.dash.start_cap ? head * first_width : 0.0,
                                               layout.dash.end_cap ? tail * last_width : 0.0, half_width * 2.0);
            if (!slots.solid) {
                // 閉じた線は、太さが合えば、閉じ目をまたいで粒をつなぐ
                const bool level = std::abs(first_width - last_width) * head <= kCloseEnough;
                const bool joined = line.closed && (layout.width_along != Along::Whole || level);
                EndMarks marks = place_marks(line, layout, parts);
                if (joined && parts.size() == 2) parts = {{parts[0].from, parts[0].to + parts[1].to, 0.0, 1.0, parts[0].open, parts[1].shut}};
                with_marks(marks, [&] {
                    add_dashes(out, line, layout, slots, parts, !marked && joined && whole && (layout.width_along != Along::Visible || level), joined, knots, half_width);
                });
                continue;
            }
            fade = slots.cover;
        }

        double seen_length = 0.0;
        for (const Part& p : parts) seen_length += p.to - p.from;
        EndMarks marks = place_marks(line, layout, parts);
        if (marked) whole = false;  // 端があるので、つながった輪にはしない
        std::vector<std::vector<FlatPoint>> pieces;
        for (const Part& part : parts) {
            std::vector<double> knot_marks;
            for (const double t : knots) knot_marks.push_back(layout.width_along == Along::Visible ? part.place(t) : t * length);
            std::vector<FlatPoint> pts = slice(line.points, part.from + part.open, part.to - part.shut, knot_marks);
            for (FlatPoint& p : pts) {
                const double path_at = std::clamp(p.s / length, 0.0, 1.0), seen_at = std::clamp(part.seen(p.s), 0.0, 1.0);
                p.width *= width_at(layout.width, layout.width_along == Along::Visible ? seen_at : path_at);
                p.at_in = p.at_out = layout.color_along == Along::Visible ? seen_at : path_at;
                p.fade = fade;
                if (!layout.brush.on) continue;
                const bool seen_reel = layout.brush.along == Along::Visible;
                p.reel_in = p.reel_out = reel_at(layout.brush, seen_reel ? seen_at * seen_length : p.s, seen_reel ? seen_length : length, line.closed && !seen_reel);
            }
            pieces.push_back(std::move(pts));
        }
        // 閉じた線は、元の閉じ目でつなぐ。太さが急に変わる閉じ目はつながず、両方に端を付ける
        const auto meets = [&](const std::vector<FlatPoint>& a, const std::vector<FlatPoint>& b) {
            return line.closed && std::abs(a.back().width - b.front().width) * half_width <= kCloseEnough;
        };
        if (pieces.size() == 2 && meets(pieces[0], pieces[1])) {
            join_onto(pieces[0], pieces[1]);
            pieces.pop_back();
        } else if (pieces.size() == 2 && whole && meets(pieces[1], pieces[0])) {  // 元の閉じ目では切れ、見えている範囲の始まりではつながる
            join_onto(pieces[1], pieces[0]);
            pieces.erase(pieces.begin());
            whole = false;
        }
        const bool closed = whole && pieces.size() == 1 && meets(pieces[0], pieces[0]);
        if (closed) {
            FlatPoint &a = pieces[0].front(), &z = pieces[0].back();
            a.in = z.in;
            z.out = a.out;
            a.width = z.width = std::max(a.width, z.width);
            a.round = z.round = a.round || z.round;
        }
        with_marks(marks, [&] {
            for (std::vector<FlatPoint>& p : pieces) {
                FlatContour made = finish(std::move(p), closed);
                made.plain_start = &p == &pieces.front() && !parts.empty() && parts.front().open > 0.0;
                made.plain_end = &p == &pieces.back() && !parts.empty() && parts.back().shut > 0.0;
                add_line(out, std::move(made), layout.brush);
            }
        });
    }
    return out;
}

std::vector<std::vector<Stretch>> visible_stretches(const std::vector<FlatContour>& lines, const Layout& layout) {
    std::vector<std::vector<Stretch>> out(lines.size());
    const std::vector<Trim> trims = order_trims(lines, layout.trim, layout.order);
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].points.empty()) continue;
        bool whole = false;
        for (const Part& p : visible_parts(trims[i], lines[i].points.back().s, whole)) out[i].push_back({p.from, p.to});
    }
    return out;
}

Bounds line_bounds(const std::vector<FlatContour>& lines, double reach) {
    double left = 0, top = 0, right = 0, bottom = 0;
    bool any = false;
    for (const FlatContour& line : lines) {
        for (const FlatPoint& f : line.points) {
            if (!any) {
                left = right = f.p.x;
                top = bottom = f.p.y;
            }
            any = true;
            left = std::min(left, f.p.x);
            right = std::max(right, f.p.x);
            top = std::min(top, f.p.y);
            bottom = std::max(bottom, f.p.y);
        }
    }
    if (!any) return {};
    return {static_cast<float>(left - reach), static_cast<float>(top - reach), static_cast<float>(right + reach), static_cast<float>(bottom + reach)};
}

}  // namespace stroke
