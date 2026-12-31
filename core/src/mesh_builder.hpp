#pragma once
// 折れ線から部品を作る所。平らな線 (stroke_mesh.cpp) と立体の線 (space_mesh.cpp) で共用する。このファイルは core の中だけで使う
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <type_traits>
#include <utility>
#include <vector>

#include "stroke/soft_shape.hpp"
#include "stroke/space.hpp"
#include "stroke/stroke_mesh.hpp"

namespace stroke::building {

using expand::Node;
using expand::Piece;
using expand::uint;

inline constexpr double kPi = std::numbers::pi;
inline constexpr double kLeastSeam = 0.25;  // 「やわらか」の継ぎ目で分け合う幅の半分の、一番小さい値 (px)
inline constexpr double kThinRadius = 0.5;  // これより細い線は、この太さのまま薄くする (1px より細い線がちらつかないように)

struct Dir {
    double x = 1, y = 0;
};
inline double cross(Dir a, Dir b) { return a.x * b.y - a.y * b.x; }
inline double dot(Dir a, Dir b) { return a.x * b.x + a.y * b.y; }

// 画面の上での向き。奥へ向かう線は、画面の上では長さが無いので、もう片方の向きを使う
inline Dir flat_direction(const Vec3& v, const Vec3& other) {
    for (const Vec3& d : {v, other}) {
        const double n = std::sqrt(d.x * d.x + d.y * d.y);
        if (n > 1e-6) return {d.x / n, d.y / n};
    }
    return {};
}

// 折れ線の点に、太さを合わせたもの
struct Point {
    Vec3 p;
    Dir in, out;
    double s = 0;
    double half = 0;  // 太さの半分 (0 もある)
    double at_in = 0, at_out = 0;  // 色の位置
    double at_beyond = 0, fade = 1;
    double slope_in = 0, slope_out = 0;
    bool round = false;
    bool corner = false;  // 角として、すき間を埋める
    static constexpr double thin = kThinRadius, zoom = 1, strength = -1;
    double radius() const { return std::max(half, kThinRadius); }
};

// 立体の線の点。大きさは、点ごとに違う拡大率で画面に写る
struct SpacePoint : Point {
    SpaceSpot spot;
    double place = 0;      // SpaceLine::places
    double zoom = 1;       // 平らな座標の 1px が、画面で一番長く写る向きの長さ (px)
    double thin = kThinRadius;  // 画面で 0.5px になる半分の太さ
    double strength = 1;
    double radius() const { return std::max(half, thin); }
};

inline Point between(const Point& a, const Point& b, double t, bool) {
    Point m;
    m.p = {a.p.x + (b.p.x - a.p.x) * t, a.p.y + (b.p.y - a.p.y) * t, a.p.z + (b.p.z - a.p.z) * t};
    const Dir d{a.out.x + (b.in.x - a.out.x) * t, a.out.y + (b.in.y - a.out.y) * t};
    const double n = std::hypot(d.x, d.y);
    m.in = m.out = n > 1e-6 ? Dir{d.x / n, d.y / n} : a.out;
    m.s = a.s + (b.s - a.s) * t;
    m.half = a.half + (b.half - a.half) * t;
    m.at_in = m.at_out = a.at_out + (b.at_in - a.at_out) * t;
    m.fade = a.fade;
    return m;
}

// 点を画面へ写す拡大率と、細すぎて見えなくなる向きを 0.5px まで太らせた写し方を決める
inline void measure_spot(SpacePoint& p) {
    SpaceSpot& s = p.spot;
    const double x = s.x / s.w, y = s.y / s.w;
    const double a = (s.ux - x * s.uw) / s.w, b = (s.vx - x * s.vw) / s.w, c = (s.uy - y * s.uw) / s.w, d = (s.vy - y * s.vw) / s.w;
    // 一番長く写る向きの拡大率 (2×2 の行列の、大きい方の特異値)
    p.zoom = std::max(std::hypot((a + d) * 0.5, (c - b) * 0.5) + std::hypot((a - d) * 0.5, (c + b) * 0.5), 1e-6);
    p.thin = kThinRadius / p.zoom;
    p.strength = -1;  // 太さが決まってから finish_spot() で入れる
}

inline void finish_spot(SpacePoint& p) {
    SpaceSpot& s = p.spot;
    const double x = s.x / s.w, y = s.y / s.w, radius = p.radius();
    double a = (s.ux - x * s.uw) / s.w, b = (s.vx - x * s.vw) / s.w, c = (s.uy - y * s.uw) / s.w, d = (s.vy - y * s.vw) / s.w;
    // 線に垂直な向きの、画面での太さの半分 (太さ 1 あたり)
    const bool sloped = std::hypot(s.line_x, s.line_y) > 1e-6;
    const auto across = [&] {
        const double lx = sloped ? s.line_x : a * p.in.x + b * p.in.y, ly = sloped ? s.line_y : c * p.in.x + d * p.in.y, length = std::hypot(lx, ly);
        const double edge_x = b * p.in.x - a * p.in.y, edge_y = d * p.in.x - c * p.in.y;  // 縁へ向かう長さ 1
        return length > 1e-12 ? std::abs(lx * edge_y - ly * edge_x) / length : 0.0;
    };
    const double seen = p.half * across();
    // 特異値分解。q + r と q - r が、長い向きと短い向きの拡大率
    const double e = (a + d) * 0.5, f = (a - d) * 0.5, g = (c + b) * 0.5, h = (c - b) * 0.5, q = std::hypot(e, h), r = std::hypot(f, g);
    const double least = kThinRadius / radius, short_way = q - r;  // 裏返しなら負
    if (std::abs(short_way) < least) {
        // 左右の特異ベクトル (短い向き) に、足りない分だけ伸ばす
        const double a1 = std::atan2(g, f), a2 = std::atan2(h, e), right = (a2 - a1) * 0.5, left = (a2 + a1) * 0.5;
        const double add = (short_way >= 0.0 ? least : -least) - short_way;
        const double lx = -std::sin(left), ly = std::cos(left), rx = std::sin(right), ry = std::cos(right);
        a += add * lx * rx;
        b += add * lx * ry;
        c += add * ly * rx;
        d += add * ly * ry;
        s.ux = a * s.w + x * s.uw;
        s.uy = c * s.w + y * s.uw;
        s.vx = b * s.w + x * s.vw;
        s.vy = d * s.w + y * s.vw;
    }
    const double drawn = radius * across();
    p.strength = drawn > 0.0 ? std::min(seen / drawn, 1.0) : 0.0;
}

inline SpaceSpot between(const SpaceSpot& a, const SpaceSpot& b, double t) {
    const auto mix = [t](double p, double q) { return p + (q - p) * t; };
    return {mix(a.x, b.x),   mix(a.y, b.y),   mix(a.w, b.w),   mix(a.ux, b.ux),           mix(a.uy, b.uy),          mix(a.uw, b.uw),
            mix(a.vx, b.vx), mix(a.vy, b.vy), mix(a.vw, b.vw), mix(a.color_x, b.color_x), mix(a.color_y, b.color_y),
            mix(a.line_x, b.line_x), mix(a.line_y, b.line_y)};
}

// on_screen = t が、画面の上での割合 (奥行きの違う 2 点の間では、立体の線の上での割合と違う)
inline SpacePoint between(const SpacePoint& a, const SpacePoint& b, double t, bool on_screen) {
    SpacePoint m;
    static_cast<Point&>(m) = between(static_cast<const Point&>(a), static_cast<const Point&>(b), t, on_screen);
    const double u = on_screen ? t * a.spot.w / (t * a.spot.w + (1.0 - t) * b.spot.w) : t;
    m.at_in = m.at_out = a.at_out + (b.at_in - a.at_out) * u;
    m.fade = a.fade + (b.fade - a.fade) * u;
    m.spot = between(a.spot, b.spot, u);
    m.place = a.place + (b.place - a.place) * u;
    measure_spot(m);
    return m;
}

inline double tilt_angle(double slope) { return std::asin(std::clamp(slope, -1.0, 1.0)); }

// P = Point (平らな線) か SpacePoint (立体の線)
template <typename P>
class MeshBuilder {
public:
    static constexpr bool kSpace = std::is_same_v<P, SpacePoint>;

    MeshBuilder(const StrokeStyle& style, double tolerance)
        : style_(style), tolerance_(std::max(tolerance, 1e-3)), spread_(std::max(static_cast<double>(style.spread), 1.0)) {}

    // だいたいの数で、先に場所を取っておく
    void reserve(std::size_t points, std::size_t lines) {
        mesh.nodes.reserve(points + lines * 2);
        pieces_.reserve(points + lines * 12);
    }

    void add(const FlatContour& line) { add(line, nullptr); }
    void add(const SpaceLine& line) { add(line.line, &line); }

    void add(const FlatContour& line, const SpaceLine* space) {
        std::vector<P> pts = prepare(line, space);
        if (pts.empty()) return;
        if (pts.size() == 1 && !style_.soft && style_.start == Cap::Butt && style_.end == Cap::Butt) return;  // 長さの無い線
        const uint base = static_cast<uint>(mesh.nodes.size());
        for (const P& p : pts) {
            Node n{};
            n.x = static_cast<float>(p.p.x);
            n.y = static_cast<float>(p.p.y);
            n.z = static_cast<float>(p.p.z);
            n.at_in = static_cast<float>(p.at_in);
            n.at_out = static_cast<float>(p.at_out);
            n.in_x = static_cast<float>(p.in.x);
            n.in_y = static_cast<float>(p.in.y);
            n.out_x = static_cast<float>(p.out.x);
            n.out_y = static_cast<float>(p.out.y);
            n.radius = static_cast<float>(p.radius());
            n.strength = static_cast<float>(kSpace ? p.strength : std::min(p.half * 2.0, 1.0));
            n.slope_in = static_cast<float>(p.slope_in);
            n.slope_out = static_cast<float>(p.slope_out);
            n.at_beyond = static_cast<float>(p.at_beyond);
            n.fade = static_cast<float>(p.fade);
            mesh.nodes.push_back(n);
            if constexpr (kSpace) places.push_back(gpu_place(p.spot));
        }
        const std::size_t first_piece = pieces_.size();
        const uint last = static_cast<uint>(pts.size()) - 1;
        const bool cut_start = space && space->cut_start, cut_end = space && space->cut_end;
        if constexpr (kSpace) {
            open_section(pts.front());
            if (!style_.soft) sum_turns(pts);
        }
        if (style_.soft) {
            // 元の線の同じ所で切ると、すぐ隣のコピーとの前後が、線の途中で入れ替わらない。長さの違うコピーとも切れ目が合うように、2 の累乗に分ける
            if constexpr (kSpace) {
                const double count = space->length * depth_zoom / std::max(base_w, 1e-6) / section_length;
                section_steps_ = std::exp2(std::ceil(std::log2(std::clamp(count, 1.0, 65536.0))));
            }
            measure_folds(pts, base, line.closed, cut_start, cut_end);
            add_soft(pts, base, line.closed, cut_start, cut_end);
            if constexpr (kSpace) close_section();
            return;
        }
        if (!line.closed && !cut_start) cap(base, pts.front(), true);
        for (uint i = 0; i < last; ++i) {
            Piece body{};
            body.kind = expand::kBody;
            body.node = base + i;
            body.next = base + i + 1;
            push(body);
            const P& p = pts[i + 1];
            if (p.corner && (i + 1 < last || line.closed)) join(base + i + 1, p);
            if constexpr (kSpace) {
                run_section(pts[i], p);
                if (!p.corner && i + 1 < last) next_section(pts, i + 1);
            }
        }
        if (!line.closed) {
            if (!cut_end) cap(base + last, pts.back(), false);
            clip_ends(pts, base, first_piece, cut_start, cut_end);
        }
        if constexpr (kSpace) close_section();
    }

    StrokeMesh finish(const StrokeStyle& style) {
        if (style_.soft) {
            mesh.pieces = std::move(pieces_);
            measure(style);
            return std::move(mesh);
        }
        // 線の終わりの方を先に描く (先に描いたものが手前に残る)。1px より細くて薄い所は、濃い所を隠さないように後へ回す
        std::reverse(pieces_.begin(), pieces_.end());
        const auto strength = [&](const Piece& p) {
            const float a = mesh.nodes[p.node].strength, fade = mesh.nodes[p.node].fade;
            return ((p.kind & 255u) == expand::kBody ? std::min(a, mesh.nodes[p.next].strength) : a) * fade;
        };
        std::stable_sort(pieces_.begin(), pieces_.end(), [&](const Piece& a, const Piece& b) { return strength(a) > strength(b); });
        mesh.pieces = std::move(pieces_);
        measure(style);
        add_soft_edges();
        return std::move(mesh);
    }

    StrokeMesh mesh;

    // --- 立体の線だけ ---
    // 前後を並べ替えるときのまとまり。なめらかな所でだけ切るので、角の重なりは 1 つのまとまりの中に収まる
    struct Section {
        double near_sum = 0, length = 0;  // 1 / 奥行き に長さを掛けて足したものと、長さ
        std::size_t first = 0, count = 0; // 部品
        double nearness() const { return length > 0.0 ? near_sum / length : near_sum; }
    };
    std::vector<expand::Place> places;  // 点ごと
    std::vector<Section> sections;
    double section_length = 1e30;  // 1 つのまとまりの長さ (画面の px。奥行きの分も入れる)
    double depth_zoom = 0;         // 奥行きを画面の px にそろえる倍率 (View::zoom)
    double base_w = 0;             // Place::w から引いておく奥行き
    std::vector<Piece> take_pieces() { return std::move(pieces_); }

private:
    expand::Place gpu_place(const SpaceSpot& s) const {
        const auto f = [](double v) { return static_cast<float>(v); };
        return {f(s.x), f(s.y), f(s.w - base_w), f(s.ux), f(s.uy), f(s.uw), f(s.vx), f(s.vy), f(s.vw), f(s.color_x), f(s.color_y), 0.0f};
    }
    void open_section(const P& p) {
        sections.emplace_back();
        sections.back().first = pieces_.size();
        sections.back().near_sum = 1.0 / p.spot.w;
        sections.back().length = 0.0;
    }
    void run_section(const P& a, const P& b) {
        Section& s = sections.back();
        // 奥へ向かう線は、画面では短くても、奥行きの違いが大きい
        const double deep = (a.spot.w - b.spot.w) * depth_zoom * 2.0 / (a.spot.w + b.spot.w);
        const double length = std::hypot(a.spot.x / a.spot.w - b.spot.x / b.spot.w, a.spot.y / a.spot.w - b.spot.y / b.spot.w, deep) + 1e-3;
        if (s.length == 0.0) s.near_sum = 0.0;
        s.near_sum += (1.0 / a.spot.w + 1.0 / b.spot.w) * 0.5 * length;
        s.length += length;
    }
    void close_section() { sections.back().count = pieces_.size() - sections.back().first; }
    // 線の初めからの、曲がった角度の合計 (向きは問わない)
    void sum_turns(const std::vector<P>& pts) {
        turns_.assign(pts.size(), 0.0);
        if (section_length >= 1e30) return;
        const auto angle = [](const Dir& a, const Dir& b) { return std::abs(std::atan2(cross(a, b), dot(a, b))); };
        for (std::size_t i = 1; i < pts.size(); ++i) turns_[i] = turns_[i - 1] + angle(pts[i - 1].in, pts[i - 1].out) + angle(pts[i - 1].out, pts[i].in);
    }
    // 太さに比べて急に曲がる所の近くか。ここで切ると、曲がりの内側で前後のまとまりが重なって、濃くなる
    bool bends_near(const std::vector<P>& pts, std::size_t i) const {
        const double reach = pts[i].radius() * 1.5;
        std::size_t from = i, to = i;
        while (from > 0 && pts[i].s - pts[from - 1].s < reach) --from;
        while (to + 1 < pts.size() && pts[to + 1].s - pts[i].s < reach) ++to;
        return turns_[to] - turns_[from] > kPi / 3.0;
    }
    // 「やわらか」の立体の線を、点 i でまとまりに切るか。切れ目に一番近い点で切るので、線を逆にたどるコピーとも、同じ点で切れる
    bool cuts_at([[maybe_unused]] const std::vector<P>& pts, [[maybe_unused]] std::size_t i) const {
        if constexpr (kSpace) {
            if (i == 0 || i + 1 >= pts.size()) return false;
            const double mark = std::round(pts[i].place * section_steps_), here = std::abs(pts[i].place * section_steps_ - mark);
            return here <= std::abs(pts[i - 1].place * section_steps_ - mark) && here < std::abs(pts[i + 1].place * section_steps_ - mark);
        } else {
            return false;
        }
    }
    void next_section(const std::vector<P>& pts, std::size_t i) {
        const double length = sections.back().length;
        if (style_.soft) {
            if (!cuts_at(pts, i)) return;
        } else if (length < section_length || (length < section_length * 8.0 && bends_near(pts, i))) {
            return;
        }
        close_section();
        open_section(pts[i]);
    }

    std::vector<P> prepare(const FlatContour& line, const SpaceLine* space) const {
        std::vector<P> pts;
        pts.reserve(line.points.size() + 2);
        const double half_width = std::isfinite(style_.width) ? std::max(static_cast<double>(style_.width), 0.0) * 0.5 : 0.0;
        for (const FlatPoint& f : line.points) {
            P p;
            p.p = f.p;
            p.in = flat_direction(f.in, f.out);
            p.out = flat_direction(f.out, f.in);
            p.s = f.s;
            p.at_in = f.at_in;
            p.at_out = f.at_out;
            p.at_beyond = f.at_beyond;
            p.fade = f.fade;
            p.half = half_width * std::max(f.width, 0.0);
            p.round = f.round;
            if constexpr (kSpace) {
                const auto index = static_cast<std::size_t>(&f - line.points.data());
                p.spot = space->spots[index];
                p.place = space->places[index];
                measure_spot(p);
            }
            // 太さが 1px を切る所に点を足す。そこから先は太さを変えず、薄くしていく
            if (!pts.empty() && (pts.back().half - pts.back().thin) * (p.half - p.thin) < 0.0) {
                const P a = pts.back();
                pts.push_back(between(a, p, (a.thin - a.half) / ((p.half - a.half) - (p.thin - a.thin)), space && space->on_screen));
            }
            pts.push_back(p);
        }
        if (std::all_of(pts.begin(), pts.end(), [](const P& p) { return p.half <= 0.0; })) return {};
        if constexpr (kSpace) {
            for (P& p : pts) finish_spot(p);
        }

        const std::size_t n = pts.size();
        for (std::size_t i = 0; i + 1 < n; ++i) {
            const double length = pts[i + 1].s - pts[i].s;
            pts[i].slope_out = pts[i + 1].slope_in = length > 0.0 ? (pts[i + 1].radius() - pts[i].radius()) / length : 0.0;
        }
        if (n > 1 && line.closed) {
            pts[0].slope_in = pts[n - 1].slope_in;
            pts[n - 1].slope_out = pts[0].slope_out;
        }
        for (std::size_t i = line.closed ? 0 : 1; i < (line.closed ? n : n - 1); ++i) connect(pts[i]);
        return pts;
    }

    // 前後の区間を、縁の 1 点でつなぐ (なめらかな所) か、角として間を埋めるかを決める
    void connect(P& p) const {
        const double turn = std::atan2(cross(p.in, p.out), dot(p.in, p.out));
        // 「やわらか」の縁は、太さの変わり方で傾けない
        const double tilt = style_.pen == Pen::Round && !style_.soft ? tilt_angle(p.slope_in) - tilt_angle(p.slope_out) : 0.0;
        const double bend = std::abs(turn) + std::abs(tilt);
        if (!p.round && bend < 0.1 && p.radius() * p.zoom * spread_ * bend * bend / 8.0 <= tolerance_ * 0.5) {
            const Dir d{p.in.x + p.out.x, p.in.y + p.out.y};
            const double length = std::sqrt(d.x * d.x + d.y * d.y);
            p.in = p.out = {d.x / length, d.y / length};
            p.slope_in = p.slope_out = (p.slope_in + p.slope_out) * 0.5;
        } else {
            p.corner = true;
        }
    }

    void push(const Piece& p) { pieces_.push_back(p); }

    // 角から、線がほぼまっすぐに続く長さ (前と後の短い方)。鋭い角の内側では、2 つの区間がこの長さまで重なる
    void measure_folds(const std::vector<P>& pts, uint base, bool closed, bool cut_start, bool cut_end) {
        const std::size_t n = pts.size();
        const auto straight = [&](std::size_t i, bool forward) {
            const double most = pts[i].radius() * 40.0;  // これより先では、鋭い角でも重ならない
            const Dir way = forward ? pts[i].out : pts[i].in;
            double length = 0.0;
            for (std::size_t k = 0; k + 1 < n && length < most; ++k) {
                if (forward ? i + 1 >= n : i == 0) {
                    if (!closed) break;
                    i = forward ? 0 : n - 1;
                }
                const std::size_t next = forward ? i + 1 : i - 1;
                if (dot(way, forward ? pts[next].in : pts[next].out) < 0.94) break;
                length += std::abs(pts[next].s - pts[i].s);
                if (dot(way, forward ? pts[next].out : pts[next].in) < 0.94) break;
                i = next;
            }
            return length;
        };
        // なめらかな継ぎ目の幅。となりの継ぎ目と、区間の長さより大きく違うと、分け前の合計が 1 からずれるので、少しずつ変える
        std::vector<double> seam(n);
        const auto length = [&](std::size_t i) { return pts[i + 1].s - pts[i].s; };
        for (std::size_t i = 0; i < n; ++i) {
            const double before = i > 0 ? length(i - 1) : closed && n > 1 ? length(n - 2) : 0.0, after = i + 1 < n ? length(i) : closed && n > 1 ? length(0) : 0.0;
            const bool sharp = pts[i].corner || (i == 0 && cut_start) || (i + 1 == n && cut_end) || cuts_at(pts, i);
            seam[i] = sharp ? kLeastSeam : std::max(std::max(before, after) * 2.0, kLeastSeam);
        }
        const auto relax = [&](double& to, double from, double by) { to = std::min(to, from + by * 0.4); };
        for (int round = 0; round < (closed ? 2 : 1); ++round) {
            for (std::size_t i = 1; i < n; ++i) relax(seam[i], seam[i - 1], length(i - 1));
            for (std::size_t i = n - 1; i > 0; --i) relax(seam[i - 1], seam[i], length(i - 1));
            if (closed && n > 1) seam[0] = seam[n - 1] = std::min(seam[0], seam[n - 1]);
        }
        for (std::size_t i = 0; i < n; ++i) mesh.nodes[base + i].slope_in = static_cast<float>(pts[i].corner ? std::min(straight(i, false), straight(i, true)) : seam[i]);
    }

    // 「やわらか」の部品。1 区間に 1 つ
    void add_soft(const std::vector<P>& pts, uint base, bool closed, bool cut_start, bool cut_end) {
        const std::size_t count = std::max<std::size_t>(pts.size() - 1, 1);
        const auto end = [&](const P& p, bool at_end, bool cut, uint round, uint hard) { return at_end ? (cut ? hard : round) : p.corner ? round | hard : 0u; };
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t next = std::min(i + 1, pts.size() - 1);  // 点だけの線では、同じ点
            Piece body{};
            body.kind = expand::kBody | end(pts[i], !closed && i == 0, cut_start, expand::kSoftRoundA, expand::kSoftHardA) |
                        end(pts[next], !closed && i + 1 == count, cut_end, expand::kSoftRoundB, expand::kSoftHardB);
            body.node = base + static_cast<uint>(i);
            body.next = base + static_cast<uint>(next);
            push(body);
            if constexpr (kSpace) {
                run_section(pts[i], pts[next]);
                if (i + 1 < count) next_section(pts, i + 1);
            }
        }
    }

    // from の向きから sweep だけ回って to の向きまでの扇形。radius = 画面での半径
    void arc(uint node, double radius, uint from, uint to, double sweep) {
        if (std::abs(sweep) < 1e-6) return;
        // 端の円は小さくて形が目に付くので、線の曲がりより細かくする
        const double step = 2.0 * std::acos(std::clamp(1.0 - tolerance_ * 0.25 / (radius * spread_), 0.0, 1.0));
        const uint count = static_cast<uint>(std::clamp(std::ceil(std::abs(sweep) / step), 1.0, 4096.0));
        for (uint first = 0; first < count; first += 4) {
            Piece p{};
            p.kind = expand::kArc | from << 8 | to << 16;
            p.node = node;
            p.sweep = static_cast<float>(sweep);
            p.first = first;
            p.count = count;
            push(p);
        }
    }

    void join(uint node, const P& p) {
        const double turn = std::atan2(cross(p.in, p.out), dot(p.in, p.out));
        const double tilt = style_.pen == Pen::Round ? tilt_angle(p.slope_in) - tilt_angle(p.slope_out) : 0.0;
        for (const double side : {1.0, -1.0}) {
            const double gap = tilt - side * turn;  // この側の縁が、前の区間と次の区間の間で開いている角度
            if (gap <= 0.0) continue;
            const uint from = side < 0.0 ? expand::kMinus : 0u, to = from | expand::kOut;
            const bool outer = side * turn < 0.0;
            if (!p.round && outer && style_.join != Join::Round) {
                Piece q{};
                q.kind = (style_.join == Join::Miter ? expand::kMiter : expand::kBevel) | from << 8 | to << 16;
                q.node = node;
                push(q);
            } else {
                arc(node, p.radius() * p.zoom, from, to, side < 0.0 ? gap : -gap);
            }
        }
    }

    void cap(uint node, const P& p, bool is_start) {
        // 線の外へ向かって見たときの、右の縁と左の縁
        const uint base = is_start ? expand::kOut : 0u;
        const uint right = base | (is_start ? expand::kMinus : 0u), left = base | (is_start ? 0u : expand::kMinus);
        const double tilt = style_.pen == Pen::Round ? tilt_angle(is_start ? -p.slope_out : p.slope_in) : 0.0;
        const Cap type = is_start ? style_.start : style_.end;
        if (type == Cap::Round) {
            arc(node, p.radius() * p.zoom, right, left, -(kPi + 2.0 * tilt));
            return;
        }
        if (tilt > 0.0) {  // 端へ向かって太くなるときは、最後の円の、端の面までの部分を足す
            arc(node, p.radius() * p.zoom, right, right | expand::kNormal, -tilt);
            arc(node, p.radius() * p.zoom, left | expand::kNormal, left, -tilt);
        }
        Piece q{};
        q.kind = expand::kSquare | (right | expand::kNormal) << 8 | (left | expand::kNormal) << 16;
        q.node = node;
        q.sweep = type == Cap::Square ? 1.0f : 0.0f;
        push(q);
    }

    // 端の面で切る部品に印を付ける。
    // 切り落とし: 端に近い部品の全部 (面をまたぐ帯で、縁をなめらかにする)。
    // ペン「丸」で端へ向かって細くなるときは、縁が端の面より先へ (長くて太さの半分まで) 出るので、その部品も切る
    void clip_ends(const std::vector<P>& pts, uint base, std::size_t first_piece, bool cut_start, bool cut_end) {
        const bool round_pen = style_.pen == Pen::Round;
        const uint last = static_cast<uint>(pts.size()) - 1;
        const bool past_start = round_pen && style_.start != Cap::Round && pts.front().slope_out > 0.0 && !cut_start;
        const bool past_end = round_pen && style_.end != Cap::Round && pts.back().slope_in < 0.0 && !cut_end;
        const bool butt_start = style_.start == Cap::Butt && !cut_start, butt_end = style_.end == Cap::Butt && !cut_end;
        for (std::size_t i = first_piece; i < pieces_.size(); ++i) {
            Piece& p = pieces_[i];
            const bool body = (p.kind & 255u) == expand::kBody, square = (p.kind & 255u) == expand::kSquare && p.sweep > 0.0f;
            if (square) continue;
            const P &a = pts[p.node - base], &b = body ? pts[p.next - base] : a;
            const double reach = std::max(a.radius(), b.radius()) * spread_, from_start = a.s - pts.front().s, from_end = pts.back().s - b.s;
            if ((past_start && from_start <= reach) || (butt_start && from_start * a.zoom <= 0.5)) {
                p.clip_start = base + 1;
                if (style_.start == Cap::Square) p.kind |= expand::kHardClip;
            }
            if ((past_end && from_end <= reach) || (butt_end && from_end * b.zoom <= 0.5)) {
                p.clip_end = base + last + 1;
                if (style_.end == Cap::Square) p.kind |= expand::kHardClip;
            }
        }
    }

    // 縁の帯。中身を全部描いた後に描くので、線の内側に入った帯は隠れる
    void add_soft_edges() {
        const std::size_t count = mesh.pieces.size();
        mesh.pieces.reserve(count * 2);
        for (std::size_t i = 0; i < count; ++i) {
            Piece p = mesh.pieces[i];
            const uint kind = p.kind & 255u;
            p.kind |= expand::kSoft;
            mesh.pieces.push_back(p);
            const bool two = kind == expand::kMiter || kind == expand::kSquare || (kind == expand::kArc && p.first + 2 < p.count);
            if (!two) continue;
            p.kind |= expand::kSecond;
            mesh.pieces.push_back(p);
        }
    }

    void measure(const StrokeStyle& style) {
        bool any = false;
        const auto grow = [&](float x, float y, float r) {
            Bounds& b = mesh.bounds;
            if (!any) b = {x - r, y - r, x + r, y + r};
            any = true;
            b = {std::min(b.left, x - r), std::min(b.top, y - r), std::max(b.right, x + r), std::max(b.bottom, y + r)};
        };
        for (std::size_t i = 0; i < mesh.pieces.size(); ++i) {
            const Piece& p = mesh.pieces[i];
            const Node& a = mesh.nodes[p.node];
            const uint kind = p.kind & 255u;
            grow(a.x, a.y, a.radius);
            if (kind == expand::kBody) grow(mesh.nodes[p.next].x, mesh.nodes[p.next].y, mesh.nodes[p.next].radius);
            if (kind != expand::kMiter && kind != expand::kSquare) continue;
            for (unsigned corner = 0; corner < expand::kVerticesPerPiece; ++corner) {
                const expand::float2 v = mesh_corner(mesh, style, i, corner).p;
                grow(v.x, v.y, 0.0f);
            }
        }
    }

    StrokeStyle style_;
    double tolerance_, spread_;
    std::vector<Piece> pieces_;
    std::vector<double> turns_;  // sum_turns() の結果
    double section_steps_ = 1;   // 「やわらか」の線を、いくつのまとまりに分けるか
};

}  // namespace stroke::building
