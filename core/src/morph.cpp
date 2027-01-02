#include "stroke/morph.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "stroke/bezier.hpp"

namespace stroke {

namespace {

constexpr double kSame = 1e-5;  // 線の長さに対する割合。これより近い 2 つの場所は、同じ場所とみなす

PathPoint mix(const PathPoint& a, const PathPoint& b, double t) {
    const auto m = [t](float x, float y) { return static_cast<float>(x + (static_cast<double>(y) - x) * t); };
    PathPoint p;
    p.x = m(a.x, b.x);
    p.y = m(a.y, b.y);
    p.z = m(a.z, b.z);
    p.ix = m(a.ix, b.ix);
    p.iy = m(a.iy, b.iy);
    p.iz = m(a.iz, b.iz);
    p.ox = m(a.ox, b.ox);
    p.oy = m(a.oy, b.oy);
    p.oz = m(a.oz, b.oz);
    p.width = m(a.width, b.width);
    p.twist = m(a.twist, b.twist);
    p.flags = a.flags;
    return p;
}

// 1 本の線と、その点の場所
class Measured {
public:
    explicit Measured(const Contour& c) : line_(c) {
        const std::size_t n = c.points.size(), count = c.closed && n > 1 ? n : n - 1;
        starts_.push_back(0.0);
        for (std::size_t i = 0; i < count; ++i) {
            lengths_.emplace_back(segment_between(c.points[i], c.points[(i + 1) % n]));
            starts_.push_back(starts_.back() + lengths_.back().total());
        }
    }

    // 点の場所 (0〜1)。閉じた線は、最後に 1 (初めの点に戻った所) が付く
    std::vector<double> places() const {
        std::vector<double> out;
        for (const double s : starts_) out.push_back(total() > 0.0 ? s / total() : 0.0);
        return out;
    }

    // places の場所に点がある、同じ形の線。places は 0 で始まって 1 で終わり、自分の点の場所を (kSame の差で) 全部含む
    std::vector<PathPoint> cut(const std::vector<double>& places) const {
        const std::size_t n = line_.points.size();
        std::vector<PathPoint> out(places.size());
        if (!(total() > 0.0)) {  // 長さの無い線
            set_position(out[0], position(line_.points[0]));
            out[0].width = line_.points[0].width;
            out[0].twist = line_.points[0].twist;
            std::fill(out.begin() + 1, out.end(), out[0]);
            return out;
        }
        const PointWidths widths(line_, std::vector<double>(starts_.begin(), starts_.begin() + static_cast<std::ptrdiff_t>(n)), total());
        for (std::size_t k = 0; k < places.size(); ++k) {
            out[k].width = static_cast<float>(widths.width(places[k] * total()));
            out[k].twist = static_cast<float>(widths.twist(places[k] * total()));
        }
        std::size_t i = 0;
        for (std::size_t k = 0; k + 1 < places.size(); ++k) {
            const double from = places[k] * total(), to = places[k + 1] * total();
            while (i + 1 < lengths_.size() && starts_[i + 1] <= (from + to) * 0.5) ++i;
            // 自分の点とほぼ同じ場所なら、ちょうどその点で切る
            const auto t_of = [&](double s) {
                if (std::abs(s - starts_[i]) <= kSame * total()) return 0.0;
                if (std::abs(s - starts_[i + 1]) <= kSame * total()) return 1.0;
                return lengths_[i].t_at(s - starts_[i]);
            };
            const double t0 = t_of(from), t1 = t_of(to);
            Cubic part = segment_between(line_.points[i], line_.points[(i + 1) % n]);
            if (t1 < 1.0) part = split_at(part, t1).first;
            if (t0 > 0.0) part = split_at(part, t0 / t1).second;
            set_position(out[k], part.p0);
            set_out_handle(out[k], part.c1 - part.p0);
            set_position(out[k + 1], part.p1);
            set_in_handle(out[k + 1], part.c2 - part.p1);
        }
        return out;
    }

    double total() const { return starts_.back(); }

private:
    const Contour& line_;
    std::vector<ArcLength> lengths_;
    std::vector<double> starts_;
};

Contour morph_contour(const Contour& a, const Contour& b, double t) {
    Contour out;
    out.closed = a.closed;
    if (a.points.size() == b.points.size() && a.closed == b.closed) {
        for (std::size_t i = 0; i < a.points.size(); ++i) out.points.push_back(mix(a.points[i], b.points[i], t));
        return out;
    }
    const Measured ma(a), mb(b);
    std::vector<double> all = ma.places();
    const std::vector<double> other = mb.places();
    all.insert(all.end(), other.begin(), other.end());
    std::sort(all.begin(), all.end());
    std::vector<double> places;
    for (const double p : all) {
        if (places.empty() || p - places.back() > kSame) places.push_back(p);
    }
    if (places.size() < 2) places = {0.0, 1.0};
    places.back() = 1.0;
    const std::vector<PathPoint> pa = ma.cut(places), pb = mb.cut(places);
    for (std::size_t i = 0; i < places.size(); ++i) out.points.push_back(mix(pa[i], pb[i], t));
    if (a.closed && b.closed) {  // 閉じ目の点は、初めの点とまとめる
        set_in_handle(out.points.front(), in_handle(out.points.back()));
        out.points.pop_back();
    }
    out.closed = a.closed && b.closed;
    return out;
}

}  // namespace

Path morph_path(const Path& a, const Path& b, double t) {
    if (!(t > 0.0) || b.empty()) return a;
    if (t >= 1.0 || a.empty()) return b;
    Path out;
    for (std::size_t i = 0; i < std::max(a.size(), b.size()); ++i) {
        out.push_back(morph_contour(a[std::min(i, a.size() - 1)], b[std::min(i, b.size() - 1)], t));
        out.back().letter = (i < a.size() ? a : b)[i].letter;
        out.back().even_odd = (i < a.size() ? a : b)[i].even_odd;
    }
    return out;
}

}  // namespace stroke
