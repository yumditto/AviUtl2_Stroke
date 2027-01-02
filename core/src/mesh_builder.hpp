#pragma once
// 折れ線から部品を作る所。平らな線 (stroke_mesh.cpp) と立体の線 (space_mesh.cpp) で共用する。このファイルは core の中だけで使う
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <type_traits>
#include <utility>
#include <vector>

#include "stroke/paint.hpp"
#include "stroke/soft_shape.hpp"
#include "stroke/stroke_touch.hpp"
#include "stroke/space.hpp"
#include "stroke/stroke_mesh.hpp"

namespace stroke::building {

using expand::Node;
using expand::Piece;
using expand::uint;

inline constexpr double kPi = std::numbers::pi;
inline constexpr double kLeastSeam = 0.25;  // 「やわらか」の継ぎ目で分け合う幅の半分の、一番小さい値 (px)
inline constexpr double kFadeFrom = 2.0;  // 「やわらか」の角から、まっすぐな所を過ぎて、太さの半分のこの倍までは、2 つの区間の濃い方を取る
inline constexpr std::size_t kMostGuards = 96;  // 角の手前の線の、調べる区間の数の上限
inline constexpr double kSmoothTurn = 0.2;  // 画像ブラシで、これより小さく曲がる所 (ラジアン) は、角とみなさずに滑らかにつなぐ
inline constexpr double kMostSlant = 3.0;    // 画像ブラシで、これより鋭く折り返す角は、内側を切らずに重ねる (角度の半分の tan)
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

// 線を、終わりから初めへ並べ直したもの (StrokeStyle::front_first())
inline FlatContour turned(const FlatContour& line) {
    FlatContour out = line;
    std::reverse(out.points.begin(), out.points.end());
    const double length = line.points.empty() ? 0.0 : line.points.back().s;
    for (FlatPoint& p : out.points) {
        p.s = length - p.s;
        std::swap(p.in, p.out);
        std::swap(p.at_in, p.at_out);
        for (Vec3* const d : {&p.in, &p.out}) *d = {-d->x, -d->y, -d->z};
    }
    return out;
}
inline bool is_mark(const FlatContour& line) { return line.mark != MarkEnd::None; }
inline bool is_mark(const SpaceLine& line) { return is_mark(line.line); }
inline SpaceLine turned(const SpaceLine& line) {
    SpaceLine out = line;
    out.line = turned(line.line);
    std::reverse(out.spots.begin(), out.spots.end());
    std::reverse(out.places.begin(), out.places.end());
    std::swap(out.cut_start, out.cut_end);
    return out;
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

    template <typename Line>
    void add_all(const std::vector<Line>& lines) {
        if (style_.front_first()) {
            for (auto line = lines.rbegin(); line != lines.rend(); ++line) add(is_mark(*line) ? *line : turned(*line));  // 飾りは、最後の点がいつも線の端
        } else {
            for (const Line& line : lines) add(line);
        }
    }
    void add(const FlatContour& line) { add(line, nullptr); }
    void add(const SpaceLine& line) { add(line.line, &line); }

    // 塗りの面 1 つ。fade(i) = 点 i の濃さに掛ける値、placed(i) = 点 i を足した後に呼ぶ
    template <typename Fade, typename Placed>
    void add_fill(const Sheet& sheet, double fade, const Fade& fade_at, const Placed& placed) {
        if (!(fade > 0.0)) return;
        add_sheet(sheet, expand::kPaint, [&](const Spot2& p, std::size_t i, Node& n) {
            n.x = static_cast<float>(p.x);
            n.y = static_cast<float>(p.y);
            n.fade = static_cast<float>(fade * fade_at(i));
        }, placed);
    }

    void add(const FlatContour& line, const SpaceLine* space) {
        if (is_mark(line)) return add_mark(line, space);
        const std::size_t from = pieces_.size();
        if constexpr (kSpace) {
            if (style_.brush) add_strip(line, *space);
            else add_line(line, space);
        } else {
            add_line(line, space);
        }
        if (start_mark_.count > 0) cover_start(from, true);
        start_mark_ = {};
        last_line_ = from;
    }

    void add_line(const FlatContour& line, const SpaceLine* space) {
        std::vector<P> pts = prepare(line, space);
        if (pts.empty()) return;
        if (pts.size() == 1 && !style_.soft && style_.start == Cap::Butt && style_.end == Cap::Butt) return;  // 長さの無い線
        // 閉じた線の、色のためにたどれるように足す点。「やわらか」では線が逆に並んでいるので、番号の小さい方へたどる
        const uint extra = style_.trace && line.closed && pts.size() > 1 ? around(pts) : 0u;
        if (style_.soft && extra > 0) {
            mesh.nodes.resize(mesh.nodes.size() + extra);
            if constexpr (kSpace) places.resize(places.size() + extra);
        }
        const uint base = static_cast<uint>(mesh.nodes.size());
        for (const P& p : pts) {
            Node n{};
            n.x = static_cast<float>(p.p.x);
            n.y = static_cast<float>(p.p.y);
            n.z = static_cast<float>(style_.soft || style_.trace ? p.s : p.p.z);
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
        trace_end_ = style_.soft ? base - extra : base + last + extra;
        if (extra > 0) go_around(pts, base, extra);
        const bool cut_start = space && space->cut_start, cut_end = space && space->cut_end;
        if constexpr (kSpace) {
            if (!leading_ || line.line != section_line_) open_section(pts.front());  // 始まりの飾りと、同じまとまりにする
            leading_ = false;
            section_line_ = line.line;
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
            join_corners(pts, base, line.closed, first_piece);
            if constexpr (kSpace) close_section();
            return;
        }
        const Cap start_cap = line.plain_start ? Cap::Butt : style_.start, end_cap = line.plain_end ? Cap::Butt : style_.end;
        if (!line.closed && !cut_start) cap(base, pts.front(), true, start_cap);
        for (uint i = 0; i < last; ++i) {
            Piece body{};
            body.kind = expand::kBody;
            body.node = base + i;
            body.next = base + i + 1;
            push(body);
            const P& p = pts[i + 1];
            if (p.corner && (i + 1 < last || line.closed)) join(base + i + 1, p);
            if (i + 1 == last && mesh.nodes[trace_end_].fade < 0.0f) finish_disc(base + last, p);
            if constexpr (kSpace) {
                run_section(pts[i], p);
                if (!p.corner && i + 1 < last) next_section(pts, i + 1);
            }
        }
        if (!line.closed) {
            if (!cut_end) cap(base + last, pts.back(), false, end_cap);
            clip_ends(pts, base, first_piece, cut_start, cut_end, start_cap, end_cap);
        }
        for (std::size_t i = first_piece; style_.trace && i < pieces_.size(); ++i) {
            Piece& p = pieces_[i];
            if ((p.kind & 255u) == expand::kBody) p.count = trace_end_ - p.node;
            else p.next = trace_end_;
        }
        if constexpr (kSpace) close_section();
    }

    // 画像ブラシ (docs/s8-paint-marks-brush.md)。1 つの区間を 1 つの部品にして、角の外側は「角」の設定で埋め、内側は 2 つの区間の真ん中の面で切る
    void add_strip(const FlatContour& line, const SpaceLine& space) {
        const std::size_t n = line.points.size();
        if (n < 2) return;
        std::vector<P> pts(n);
        const double half_width = std::isfinite(style_.width) ? std::max(static_cast<double>(style_.width), 0.0) * 0.5 : 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const FlatPoint& f = line.points[i];
            P& p = pts[i];
            p.p = f.p;
            p.in = flat_direction(f.in, f.out);
            p.out = flat_direction(f.out, f.in);
            p.s = f.s;
            p.at_in = f.at_in;
            p.at_out = f.at_out;
            p.fade = f.fade;
            p.half = half_width * std::max(f.width, 0.0);
            p.round = f.round;
            p.spot = space.spots[i];
            p.place = space.places[i];
            measure_spot(p);
        }
        if (std::all_of(pts.begin(), pts.end(), [](const P& p) { return p.half <= 0.0; })) return;
        for (P& p : pts) finish_spot(p);
        face_forward(pts, line.closed);

        const double whole = std::floor(line.points.front().reel_out);  // 大きい数だと、画像の中の位置が粗くなる
        const auto reel_in = [&](std::size_t i) { return line.points[i].reel_in - whole; };
        const auto reel_out = [&](std::size_t i) { return line.points[i].reel_out - whole; };
        const auto rise = [&](std::size_t i) { return pts[i + 1].s > pts[i].s ? (reel_in(i + 1) - reel_out(i)) / (pts[i + 1].s - pts[i].s) : 0.0; };  // 区間 i で、1px あたり何枚進むか
        const auto add_node = [&](const P& p, const Dir& in, const Dir& out, double reel_in_, double reel_out_, double stretch = 1.0, double ahead = 0.0) {
            Node node{};
            node.x = static_cast<float>(p.p.x + in.x * ahead);
            node.y = static_cast<float>(p.p.y + in.y * ahead);
            node.z = static_cast<float>(stretch);
            node.at_in = static_cast<float>(p.at_in);
            node.at_out = static_cast<float>(p.at_out);
            node.in_x = static_cast<float>(in.x);
            node.in_y = static_cast<float>(in.y);
            node.out_x = static_cast<float>(out.x);
            node.out_y = static_cast<float>(out.y);
            node.radius = static_cast<float>(p.radius());
            node.strength = static_cast<float>(p.strength);
            node.slope_in = static_cast<float>(reel_in_);
            node.slope_out = static_cast<float>(reel_out_);
            node.fade = static_cast<float>(p.fade);
            mesh.nodes.push_back(node);
            SpaceSpot s = p.spot;
            s.x += (s.ux * in.x + s.vx * in.y) * ahead;
            s.y += (s.uy * in.x + s.vy * in.y) * ahead;
            s.w += (s.uw * in.x + s.vw * in.y) * ahead;
            places.push_back(gpu_place(s));
            return static_cast<uint>(mesh.nodes.size()) - 1;
        };
        const auto strip = [](uint a, uint b, uint flags) {
            Piece p{};
            p.kind = expand::kBrush | flags;
            p.node = a;
            p.next = b;
            return p;
        };

        // 点ごとの、手前の区間の終わりの点と、先の区間の初めの点
        struct Joint {
            uint in = 0, out = 0;
            bool sharp = false;
            double reach = 0;  // 角の内側で、2 つの区間が重なる長さ
            uint plane = 0;
            std::vector<Piece> gap;  // 外側のすき間
        };
        const auto join_at = [&](std::size_t i, std::size_t k) {  // i・k = 同じ場所の点。閉じ目では、終わりと初め
            const P &a = pts[i], &b = pts[k];
            const double turn = std::atan2(cross(a.in, b.out), dot(a.in, b.out));
            const Dir sum{a.in.x + b.out.x, a.in.y + b.out.y};
            const double n_sum = std::hypot(sum.x, sum.y);
            const Dir middle = n_sum > 1e-6 ? Dir{sum.x / n_sum, sum.y / n_sum} : Dir{-a.in.y, a.in.x};
            Joint j;
            if (std::abs(turn) < kSmoothTurn) {
                j.in = j.out = add_node(a, middle, middle, reel_in(i), reel_out(k));
                mesh.nodes.back().at_out = static_cast<float>(b.at_out);
                return j;
            }
            j.sharp = true;
            j.in = add_node(a, a.in, a.in, reel_in(i), reel_in(i));
            j.out = add_node(b, b.out, b.out, reel_out(k), reel_out(k));
            const uint outer = turn > 0.0 ? expand::kBrushLeft : expand::kBrushRight;
            const double radius = a.radius(), slant = std::tan(std::abs(turn) * 0.5), stretch = 1.0 / std::max(std::cos(turn * 0.5), 1e-6);
            if (a.round || style_.join == Join::Round) {
                const double step = std::clamp(2.0 * std::acos(std::clamp(1.0 - tolerance_ / (radius * a.zoom), 0.0, 1.0)), 0.02, 0.4);
                const int count = std::max(static_cast<int>(std::ceil(std::abs(turn) / step)), 1);
                uint last = j.in;
                for (int s = 1; s <= count; ++s) {
                    const double by = turn * s / count, c = std::cos(by), d = std::sin(by);
                    const Dir way{a.in.x * c - a.in.y * d, a.in.x * d + a.in.y * c};
                    const uint next = s == count ? j.out : add_node(a, way, way, reel_in(i), reel_in(i));
                    j.gap.push_back(strip(last, next, outer));
                    last = next;
                }
            } else if (style_.join == Join::Miter && stretch <= static_cast<double>(style_.miter_limit)) {  // 額縁のように、そのまま延ばして突き合わせる
                const double before = reel_in(i) + rise(i - 1) * radius * slant, after = reel_out(k) - rise(k) * radius * slant;
                const uint tip = add_node(a, middle, middle, before, before, stretch);
                j.gap.push_back(strip(j.in, tip, outer));
                j.gap.push_back(strip(add_node(b, middle, middle, after, after, stretch), j.out, outer));
            } else {
                j.gap.push_back(strip(j.in, j.out, outer));
            }
            if (slant < kMostSlant) {
                j.plane = add_node(a, middle, middle, 0.0, 0.0) + 1;
                j.reach = radius * slant * 1.02;
            }
            return j;
        };

        // 線の端は、縁の帯の分だけ延ばして、端の面で切る
        uint end_plane = 0;
        const auto end_at = [&](std::size_t i, bool is_start) {
            const P& p = pts[i];
            const Dir way = is_start ? p.out : p.in;
            const double reel = is_start ? reel_out(i) : reel_in(i);
            if (is_start ? space.cut_start : space.cut_end) return add_node(p, way, way, reel, reel);
            const double ahead = std::min(static_cast<double>(expand::edge_step(gpu_place(p.spot), static_cast<float>(base_w), {static_cast<float>(way.x), static_cast<float>(way.y)})),
                                          50.0 / p.zoom) * (is_start ? -1.0 : 1.0);
            end_plane = add_node(p, way, way, reel, reel) + 1;
            const double beyond = reel + rise(is_start ? i : i - 1) * ahead;
            return add_node(p, way, way, beyond, beyond, 1.0, ahead);
        };

        if (line.image || !leading_ || line.line != section_line_) open_section(pts.front());
        leading_ = false;
        section_line_ = line.line;
        sum_turns(pts);
        std::vector<Joint> joints(n);
        std::vector<std::size_t> bodies(n - 1);
        uint start_plane = 0;
        if (line.closed) {
            joints[0] = join_at(n - 1, 0);
        } else {
            joints[0].out = end_at(0, true);
            start_plane = end_plane;
            end_plane = 0;
        }
        for (std::size_t i = 0; i + 1 < n; ++i) {
            const bool finish = i + 2 == n;
            if (!finish) joints[i + 1] = join_at(i + 1, i + 1);
            else if (line.closed) joints[i + 1] = joints[0];
            else joints[i + 1].in = end_at(i + 1, false);
            bodies[i] = pieces_.size();
            pieces_.push_back(strip(joints[i].out, joints[i + 1].in, 0u));
            run_section(pts[i], pts[i + 1]);
            for (const Piece& p : joints[i + 1].gap) pieces_.push_back(p);
            if (!finish && !joints[i + 1].sharp) next_section(pts, i + 1);
        }
        pieces_[bodies.front()].clip_start = start_plane;
        pieces_[bodies.back()].clip_end = end_plane;
        // 角の内側。角から近い順に、重なる長さの分だけ切る。いくつかの角に近い区間は、一番近い角で切る
        std::vector<double> near_start(n - 1, 1e30), near_end(n - 1, 1e30);
        const std::size_t count = n - 1;
        for (std::size_t k = line.closed ? 0 : 1; k < count; ++k) {
            const Joint& j = joints[k];
            if (!j.sharp || j.plane == 0) continue;
            double away = 0.0;
            for (std::size_t step = 0; step < count && away < j.reach; ++step) {
                if (!line.closed && k + step >= count) break;
                const std::size_t i = (k + step) % count;
                if (away < near_start[i]) {
                    near_start[i] = away;
                    pieces_[bodies[i]].clip_start = j.plane;
                    pieces_[bodies[i]].kind |= expand::kBrushHardStart;
                }
                away += pts[i + 1].s - pts[i].s;
            }
            away = 0.0;
            for (std::size_t step = 1; step <= count && away < j.reach; ++step) {
                if (!line.closed && step > k) break;
                const std::size_t i = (k + count - step) % count;
                if (away < near_end[i]) {
                    near_end[i] = away;
                    pieces_[bodies[i]].clip_end = j.plane;
                    pieces_[bodies[i]].kind |= expand::kBrushHardEnd;
                }
                away += pts[i + 1].s - pts[i].s;
            }
        }
        close_section();
    }

    StrokeMesh finish(const StrokeStyle& style) {
        if (style_.soft) {
            mesh.pieces = std::move(pieces_);
            measure(style);
            return std::move(mesh);
        }
        // 塗りは一番初めに、飾りの縁の帯は最後に描く
        std::vector<Piece> under, rims;
        if (sheets_) {
            std::erase_if(pieces_, [&](const Piece& p) {
                const bool paint = expand::is_sheet(p) && (p.kind & expand::kPaint) != 0u, rim = !paint && (p.kind & 255u) == expand::kRim;
                if (paint) under.push_back(p);
                if (rim) rims.push_back(p);
                return paint || rim;
            });
        }
        // 線の終わりの方を先に描く (先に描いたものが手前に残る)。1px より細くて薄い所は、濃い所を隠さないように後へ回す
        std::reverse(pieces_.begin(), pieces_.end());
        const auto strength = [&](const Piece& p) {
            const float a = mesh.nodes[p.node].strength, fade = mesh.nodes[p.node].fade;
            return ((p.kind & 255u) == expand::kBody ? std::min(a, mesh.nodes[p.next].strength) : a) * fade;
        };
        std::stable_sort(pieces_.begin(), pieces_.end(), [&](const Piece& a, const Piece& b) { return strength(a) > strength(b); });
        const std::size_t below = under.size();
        pieces_.insert(pieces_.begin(), under.begin(), under.end());
        mesh.pieces = std::move(pieces_);
        add_soft_edges(below);
        mesh.pieces.insert(mesh.pieces.end(), rims.begin(), rims.end());
        measure(style);
        return std::move(mesh);
    }

    StrokeMesh mesh;
    const Marks* end_marks = nullptr;  // 端の飾りの形

    // --- 立体の線だけ ---
    // 前後を並べ替えるときのまとまり。なめらかな所でだけ切るので、角の重なりは 1 つのまとまりの中に収まる
    struct Section {
        double near_sum = 0, length = 0;  // 1 / 奥行き に長さを掛けて足したものと、長さ
        std::size_t first = 0, count = 0; // 部品
        bool under = false;  // 塗り。同じコピーの線の下に描く
        double nearness() const { return length > 0.0 ? near_sum / length : near_sum; }
    };
    std::vector<expand::Place> places;  // 点ごと
    std::vector<Section> sections;
    double section_length = 1e30;  // 1 つのまとまりの長さ (画面の px。奥行きの分も入れる)
    double depth_zoom = 0;         // 奥行きを画面の px にそろえる倍率 (View::zoom)
    double base_w = 0;             // Place::w から引いておく奥行き
    std::vector<Piece> take_pieces() { return std::move(pieces_); }
    // 塗りだけのまとまりを作る
    template <typename F>
    void fill_section(const F& add_fills) {
        Section s;
        s.first = pieces_.size();
        s.under = true;
        add_fills();
        s.count = pieces_.size() - s.first;
        if (s.count > 0) sections.push_back(s);
    }

    expand::Place gpu_place(const SpaceSpot& s) const {
        const auto f = [](double v) { return static_cast<float>(v); };
        return {f(s.x), f(s.y), f(s.w - base_w), f(s.ux), f(s.uy), f(s.uw), f(s.vx), f(s.vy), f(s.vw), f(s.color_x), f(s.color_y), 0.0f};
    }

private:
    // 面の点と、三角形と、縁の帯を足す。place(点, 番号, Node) で、場所と濃さを入れる
    template <typename Put, typename Placed>
    void add_sheet(const Sheet& sheet, uint flag, const Put& put, const Placed& placed) {
        sheets_ = true;
        const uint base = static_cast<uint>(mesh.nodes.size());
        std::vector<Dir> ways(sheet.points.size()), turns(sheet.points.size());
        const auto each_edge = [&](const auto& visit) {
            for (std::size_t r = 0; r + 1 < sheet.rings.size(); ++r) {
                const uint first = sheet.rings[r], end = sheet.rings[r + 1];
                for (uint i = first; i < end; ++i) visit(i, i + 1 < end ? i + 1 : first);
            }
        };
        each_edge([&](uint a, uint b) {
            const double x = sheet.points[b].x - sheet.points[a].x, y = sheet.points[b].y - sheet.points[a].y, n = std::hypot(x, y);
            ways[a] = turns[b] = n > 0.0 ? Dir{x / n, y / n} : Dir{};
        });
        const uint ringed = sheet.rings.empty() ? 0u : sheet.rings.back();
        for (std::size_t i = 0; i < sheet.points.size(); ++i) {
            Node n{};
            n.strength = n.fade = 1.0f;
            if (i < ringed) {
                n.in_x = static_cast<float>(turns[i].x);
                n.in_y = static_cast<float>(turns[i].y);
                n.out_x = static_cast<float>(ways[i].x);
                n.out_y = static_cast<float>(ways[i].y);
            }
            put(sheet.points[i], i, n);
            mesh.nodes.push_back(n);
            placed(i);
        }
        for (const auto& t : sheet.triangles) {
            Piece p{};
            p.kind = expand::kFill | flag;
            p.node = base + t[0];
            p.next = base + t[1];
            p.first = base + t[2];
            push(p);
        }
        each_edge([&](uint a, uint b) {
            Piece p{};
            p.kind = expand::kRim | expand::kSoft | flag;
            p.node = base + a;
            p.next = base + b;
            push(p);
        });
    }

    // 端の飾り。line は、向きと場所を表す短い線
    void add_mark(const FlatContour& line, const SpaceLine* space) {
        if (!end_marks || line.points.size() < 2 || (space && space->cut_end)) return;  // カメラの手前などで、端が見えない
        const Mark& mark = line.mark == MarkEnd::Start ? end_marks->start : end_marks->end;
        const FlatPoint& tip = line.points.back();
        const double size = tip.width;
        if (!mark.fit.on || !(size > 1e-4)) return;
        const Dir way = mark.turns ? flat_direction(tip.in, tip.out) : Dir{1, 0};
        const auto offset = [size, way](const Spot2& p) { return Dir{(p.x * way.x - p.y * way.y) * size, (p.x * way.y + p.y * way.x) * size}; };
        const auto here = [&](const Dir& d, Node& n) {
            n.x = static_cast<float>(tip.p.x + d.x);
            n.y = static_cast<float>(tip.p.y + d.y);
            n.strength = 1.0f;
            n.fade = static_cast<float>(tip.fade);
            n.at_in = n.at_out = static_cast<float>(tip.at_in);
        };
        const auto place = [&](const Dir& d) {
            if constexpr (kSpace) {
                SpaceSpot s = space->spots.back();
                s.x += s.ux * d.x + s.vx * d.y;
                s.y += s.uy * d.x + s.vy * d.y;
                s.w += s.uw * d.x + s.vw * d.y;
                places.push_back(gpu_place(s));
                mesh.nodes.back().at_in += static_cast<float>(s.color_x * d.x + s.color_y * d.y);  // 画面の X・Y・奥行きが基準のとき
            }
        };
        const bool leads = (line.mark == MarkEnd::Start) != style_.front_first();
        const std::size_t before = pieces_.size();
        if constexpr (kSpace) {
            if (sections.empty() || sections.back().under || leads || line.line != section_line_) {
                P p;
                p.spot = space->spots.back();
                open_section(p);
            }
            leading_ = leads;
            section_line_ = line.line;
        }
        const Sheet& sheet = mark.sheet;
        if (!style_.soft) {
            add_sheet(sheet, 0u, [&](const Spot2& p, std::size_t, Node& n) { here(offset(p), n); turn(n, way); },
                      [&](std::size_t i) { place(offset(sheet.points[i])); });
        } else {
            add_blot(mark, size, offset, here, place);
        }
        if constexpr (kSpace) close_section();
        if (line.mark == MarkEnd::End) return;
        start_mark_ = {before, pieces_.size() - before, tip.p, mark.reach * size};
        if (!leads) cover_start(last_line_, false);
        if (!leads) start_mark_ = {};
    }
    // 始まりの飾りを、すぐ隣の線だけの上に出す。線の先の方が飾りを横切るときは、線が上のまま。
    // from = その線の初めの部品、after = 線が、飾りの後に並んでいる (偽なら前)
    void cover_start(std::size_t from, bool after) {
        const auto under = [&](const Piece& p) {
            const auto away = [&](uint i) { return std::hypot(mesh.nodes[i].x - start_mark_.tip.x, mesh.nodes[i].y - start_mark_.tip.y); };
            const double d = (p.kind & 255u) == expand::kBody ? std::min(away(p.node), away(p.next)) : away(p.node);
            return d < start_mark_.reach;
        };
        std::size_t low = from, high = pieces_.size();
        if constexpr (kSpace) {  // まとまりをまたがない
            low = std::max(low, sections.back().first);
            for (const Section& s : sections) {
                if (after && s.first <= start_mark_.first && start_mark_.first < s.first + s.count) high = s.first + s.count;
            }
        }
        const auto at = [&](std::size_t i) { return pieces_.begin() + static_cast<std::ptrdiff_t>(i); };
        const std::size_t first = start_mark_.first, end = first + start_mark_.count;
        if (after) {
            std::size_t to = end;
            while (to < high && under(pieces_[to])) ++to;
            std::rotate(at(first), at(end), at(to));
        } else {
            std::size_t to = first;
            while (to > low && under(pieces_[to - 1])) --to;
            std::rotate(at(to), at(first), at(end));
        }
    }
    static void turn(Node& n, const Dir& way) {
        const auto by = [&](float& x, float& y) {
            const double a = x, b = y;
            x = static_cast<float>(a * way.x - b * way.y);
            y = static_cast<float>(a * way.y + b * way.x);
        };
        by(n.in_x, n.in_y);
        by(n.out_x, n.out_y);
    }
    // 「やわらか」の飾り。覆う四角形 1 枚と、縁の線の並び
    template <typename Offset, typename Here, typename Spot_>
    void add_blot(const Mark& mark, double size, const Offset& offset, const Here& here, const Spot_& place) {
        sheets_ = true;
        const Sheet& sheet = mark.sheet;
        Dir low{1e30, 1e30}, high{-1e30, -1e30};
        for (const Spot2& p : sheet.points) {
            const Dir d = offset(p);
            low = {std::min(low.x, d.x), std::min(low.y, d.y)};
            high = {std::max(high.x, d.x), std::max(high.y, d.y)};
        }
        Piece piece{};
        piece.kind = expand::kBlot;
        piece.node = static_cast<uint>(mesh.nodes.size());
        piece.next = piece.node + 1;
        piece.first = piece.node + 2;
        const auto add_node = [&](const Dir& d, const Dir& end) {
            Node n{};
            here(d, n);
            n.radius = static_cast<float>(std::min(mark.core * size, std::max(static_cast<double>(style_.width) * 0.5 * size, kThinRadius)));
            n.in_x = n.x + static_cast<float>(end.x - d.x);
            n.in_y = n.y + static_cast<float>(end.y - d.y);
            mesh.nodes.push_back(n);
            place(d);
        };
        add_node(low, low);
        add_node(high, high);
        for (std::size_t r = 0; r + 1 < sheet.rings.size(); ++r) {
            for (uint i = sheet.rings[r]; i < sheet.rings[r + 1]; ++i) {
                add_node(offset(sheet.points[i]), offset(sheet.points[i + 1 < sheet.rings[r + 1] ? i + 1 : sheet.rings[r]]));
                ++piece.count;
            }
        }
        push(piece);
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
        if (style_.soft) face_forward(pts, line.closed);
        // 閉じ目で線が自分と重なるときは、終わりの色が丸い形で上に乗るように、角と同じ扱いにする
        if (style_.front_first() && line.closed && n > 1 && std::abs(pts[0].at_out - pts[n - 1].at_in) > 1e-6 && crowded(pts)) pts[0].corner = pts[n - 1].corner = true;
        for (std::size_t i = line.closed ? 0 : 1; i < (line.closed ? n : n - 1); ++i) connect(pts[i]);
        if (style_.soft) tighten(pts, line.closed);
        return pts;
    }

    // 「平行」で内側へずらした線には、元の線の向きと逆に進む所がある。点の向きを、線の進む向きにそろえる
    static void face_forward(std::vector<P>& pts, bool closed) {
        const std::size_t n = pts.size();
        const auto face = [](Dir& way, const P& a, const P& b) {
            if (way.x * (b.p.x - a.p.x) + way.y * (b.p.y - a.p.y) < 0.0) way = {-way.x, -way.y};
        };
        for (std::size_t i = 0; i + 1 < n; ++i) {
            face(pts[i].out, pts[i], pts[i + 1]);
            face(pts[i + 1].in, pts[i], pts[i + 1]);
        }
        if (n < 2) return;
        pts[0].in = closed ? pts[n - 1].in : pts[0].out;
        pts[n - 1].out = closed ? pts[0].out : pts[n - 1].in;
    }

    // 「やわらか」で、太さの半分より急に曲がる所は、全部の点をとがった角にする。なめらかな継ぎ目の面は、曲がりの中心の先で順番が入れ替わり、
    // 曲がりの内側を 2 度塗ってしまうため。とがった角は丸くつながるので、形が変わらない範囲で点を減らせる
    void tighten(std::vector<P>& pts, bool closed) const {
        const std::size_t n = pts.size();
        if (n < 3) return;
        const auto turn = [](const Dir& u, const Dir& v) {
            const double c = std::abs(cross(u, v)), d = dot(u, v);
            return c < d * 0.1 ? c / d : std::atan2(c, d);  // 小さな角度は、割り算だけで足りる
        };
        const auto tight = [&](const P& a, const P& p, const P& b) {
            const Dir u{p.p.x - a.p.x, p.p.y - a.p.y}, v{b.p.x - p.p.x, b.p.y - p.p.y};
            return (std::sqrt(dot(u, u)) + std::sqrt(dot(v, v))) * 0.5 < turn(u, v) * (p.radius() * 1.1 + 1.0);
        };
        std::vector<char> marks(n);
        for (std::size_t i = 1; i + 1 < n; ++i) marks[i] = !pts[i].corner && tight(pts[i - 1], pts[i], pts[i + 1]);
        if (closed && !pts[0].corner) marks[0] = marks[n - 1] = tight(pts[n - 2], pts[0], pts[1]);
        // 曲がる向きがすぐ変わる所では、点の並びより、点での向きの方が急に変わる。継ぎ目の面はこの向きに立つ
        for (std::size_t i = 0; i + 1 < n; ++i) {
            const P &a = pts[i], &b = pts[i + 1];
            if (b.s - a.s >= turn(a.out, b.in) * (std::max(a.radius(), b.radius()) * 1.1 + 1.0)) continue;
            for (const std::size_t k : {i, i + 1}) {
                if (pts[k].corner || (!closed && (k == 0 || k + 1 == n))) continue;
                marks[k] = 1;
                if (closed && (k == 0 || k + 1 == n)) marks[0] = marks[n - 1] = 1;
            }
        }
        // 色が線に沿って変わるときは、重いので、なめらかな所の点も減らす。「平行」のコピーでは、一番外の線に合わせて、必要な数の何倍もの点がある。
        // 立体の線では、コピーどうしが同じ所で切れるように、減らさない (cuts_at())
        const bool thin = !kSpace && style_.front_first();
        if (!thin && std::find(marks.begin(), marks.end(), 1) == marks.end()) return;
        for (std::size_t i = 0; i < n; ++i) pts[i].corner = pts[i].corner || marks[i];
        std::vector<P> out{pts[0]};
        for (std::size_t a = 0; a + 1 < n;) {
            std::size_t b = a + 1;
            double most = turn(pts[a].out, pts[b].in);
            const double radius = pts[a].radius(), slack = soft_slack(radius), least = thin_slack(radius);
            const auto smooth = [&] {  // path.cpp の Builder と同じ決め方
                most = std::max(most, turn(pts[a].out, pts[b + 1].in));
                return thin && !pts[b].corner && most < 0.35 && ((pts[b + 1].s - pts[a].s) * most + radius * most * most) / 8.0 <= least && fits(pts, a, b + 1, std::min(least, slack));
            };
            while (b + 1 < n && b - a < 64 && (marks[b] ? fits(pts, a, b + 1, slack) : smooth())) ++b;
            out.push_back(pts[b]);
            a = b;
        }
        pts = std::move(out);
    }

    // 「やわらか」で、形のずれが見えない範囲 (px)。ぼけの幅の 1%
    double soft_slack(double radius) const {
        const double blur = std::isfinite(style_.soft_blur) ? std::clamp(static_cast<double>(style_.soft_blur), 0.0, 1.0) : 1.0;
        return std::max(tolerance_ * 0.5, radius * blur * 0.01);
    }
    // なめらかな所の点を減らすときの、ずれの上限 (px)。1 本なら、点の細かさはふつうの線と同じ。コピーが多いときは、プレビュー (tolerance_ = 0.1) で、ぼけの幅の 0.5% まで
    double thin_slack(double radius) const { return tolerance_ * std::max(1.0, soft_slack(radius) * static_cast<double>(style_.loose)); }
    // a と b の間の点が、まっすぐな区間で置きかえられるか。slack = ずれの上限 (px)
    bool fits(const std::vector<P>& pts, std::size_t a, std::size_t b, double slack) const {
        const P &from = pts[a], &to = pts[b];
        const double wx = to.p.x - from.p.x, wy = to.p.y - from.p.y, size = wx * wx + wy * wy, whole = to.s - from.s;
        if (!(whole > 0.0)) return false;
        for (std::size_t k = a + 1; k < b; ++k) {
            const P& p = pts[k];
            const double qx = p.p.x - from.p.x, qy = p.p.y - from.p.y, t = size > 0.0 ? std::clamp((qx * wx + qy * wy) / size, 0.0, 1.0) : 0.0, run = (p.s - from.s) / whole;
            const auto off = [&](double x, double y, double z) { return std::abs(x + (y - x) * run - z); };
            if (const double x = qx - wx * t, y = qy - wy * t; x * x + y * y > slack * slack) return false;
            if (off(from.radius(), to.radius(), p.radius()) > slack) return false;
            if (off(from.fade, to.fade, p.fade) > 0.002 || off(from.at_out, to.at_in, p.at_in) > 0.002 || p.at_in != p.at_out) return false;
            if constexpr (kSpace) {
                const auto seen = [&](auto get) { return off(get(from), get(to), get(p)); };
                if (seen([](const P& q) { return q.spot.x / q.spot.w; }) > slack || seen([](const P& q) { return q.spot.y / q.spot.w; }) > slack) return false;
                if (seen([](const P& q) { return q.spot.w; }) > p.spot.w * 1e-3 || seen([](const P& q) { return q.spot.color_x; }) > 1e-4) return false;
            }
        }
        return true;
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

    // なめらかな継ぎ目の幅。となりの継ぎ目と、区間の長さより大きく違うと、分け前の合計が 1 からずれるので、少しずつ変える
    void measure_folds(const std::vector<P>& pts, uint base, bool closed, bool cut_start, bool cut_end) {
        const std::size_t n = pts.size();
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
        for (std::size_t i = 0; i < n; ++i) mesh.nodes[base + i].slope_in = static_cast<float>(seam[i]);
    }

    // --- 「やわらか」のとがった角 ---
    // 角の先の区間は、手前の線の濃さに足りない分だけを塗る (soft_shape.hlsl の soft_prior())。そのために、角の先の区間に、手前の線の点の番号を入れる。
    // 閉じた線では、閉じ目の角の手前の区間にも、線の初めの方を入れる。2 つの線が互いに相手の分を引くと薄くなるので、いつも後の方だけが引く

    // 線の点の、番号で数えた場所。閉じた線では、番号が一周より先や、初めより前にも続く
    struct Spot {
        double x = 0, y = 0, s = 0;
        std::size_t raw = 0;
    };
    struct Loop {
        const std::vector<P>& pts;
        bool closed;
        int lap;  // 一周の点の数
        // 立体の線を平らに広げた座標では、閉じた線の初めと終わりの場所と向きが合わない。初めの座標 → 終わりの座標
        double turn_x = 1, turn_y = 0, x = 0, y = 0, length = 0;
        Loop(const std::vector<P>& p, bool c) : pts(p), closed(c), lap(static_cast<int>(p.size()) - 1) {
            if (!closed) return;
            const P &a = pts.front(), &b = pts.back();
            turn_x = dot(a.out, b.out);
            turn_y = cross(a.out, b.out);
            x = b.p.x - (a.p.x * turn_x - a.p.y * turn_y);
            y = b.p.y - (a.p.x * turn_y + a.p.y * turn_x);
            length = b.s - a.s;
        }
        Spot at(int i) const {
            int laps = 0;
            while (closed && i < 0) i += lap, --laps;
            while (closed && i > lap) i -= lap, ++laps;
            const P& p = pts[static_cast<std::size_t>(i)];
            Spot t{p.p.x, p.p.y, p.s + length * laps, static_cast<std::size_t>(i)};
            for (; laps > 0; --laps) t = {t.x * turn_x - t.y * turn_y + x, t.x * turn_y + t.y * turn_x + y, t.s, t.raw};
            for (; laps < 0; ++laps) t = {(t.x - x) * turn_x + (t.y - y) * turn_y, (t.y - y) * turn_x - (t.x - x) * turn_y, t.s, t.raw};
            return t;
        }
        const P& point(int i) const { return pts[static_cast<std::size_t>(i > lap ? i - lap : i)]; }  // i は 0〜lap * 2
        double s(int i) const { return i > lap ? pts[static_cast<std::size_t>(i - lap)].s + length : pts[static_cast<std::size_t>(i)].s; }
    };

    // 角 i から end まで、線がほぼまっすぐに続く長さ。鋭い角の内側では、2 つの区間がこの長さまで重なる
    static double straight(const Loop& line, int i, int end) {
        const int step = end < i ? -1 : 1;
        const double most = line.point(i).radius() * 40.0, from = line.s(i);  // most より先では、鋭い角でも重ならない
        const Dir way = step > 0 ? line.point(i).out : line.point(i).in;
        double length = 0.0;
        while (i != end && length < most) {
            const P& next = line.point(i + step);
            if (dot(way, step > 0 ? next.in : next.out) < 0.94) break;
            i += step;
            length = std::abs(line.s(i) - from);
            if (dot(way, step > 0 ? next.out : next.in) < 0.94) break;
        }
        return length;
    }

    // 角から角までの曲線の点を、形のずれが見えない範囲で減らした番号の並び。角は全部残す
    std::vector<int> thinned(const Loop& line, const std::vector<int>& marks) const {
        std::vector<int> out{marks.front()};
        for (std::size_t r = 0; r + 1 < marks.size(); ++r) {
            int a = marks[r];
            for (int b = a + 1; b <= marks[r + 1]; ++b) {
                if (b < marks[r + 1] && nearly_straight(line.at(a), line, a, b + 1)) continue;
                out.push_back(b);
                a = b;
            }
        }
        return out;
    }
    // a と b の間の 3 点を見る。間はなめらかな曲線
    bool nearly_straight(const Spot& from, const Loop& line, int a, int b) const {
        const P &pa = line.point(a), &pb = line.point(b);
        const Spot to = line.at(b);
        const double slack = soft_slack(pa.radius()), wx = to.x - from.x, wy = to.y - from.y, size = wx * wx + wy * wy, whole = to.s - from.s;
        if (!(whole > 0.0) || !(size > 0.0)) return false;
        for (int k = 1; k <= 3; ++k) {
            const int i = a + (b - a) * k / 4;
            if (i == a) continue;
            const Spot t = line.at(i);
            const P& p = line.point(i);
            const double qx = t.x - from.x, qy = t.y - from.y, run = (t.s - from.s) / whole;
            const auto off = [&](double x, double y, double z) { return std::abs(x + (y - x) * run - z); };
            if (std::abs(qx * wy - qy * wx) > slack * std::sqrt(size) || off(pa.radius(), pb.radius(), p.radius()) > slack || off(pa.fade, pb.fade, p.fade) > 0.01) return false;
        }
        return true;
    }

    static Node moved(Node n, const Spot& t) {
        n.x = static_cast<float>(t.x);
        n.y = static_cast<float>(t.y);
        n.z = static_cast<float>(t.s);
        return n;
    }
    // 角のためだけの点を足す。番号 i の点を、座標の番号を shift だけ戻して置く
    uint copy_point(const Loop& line, uint base, int i, int shift) {
        const Spot t = line.at(i - shift);
        mesh.nodes.push_back(moved(mesh.nodes[base + t.raw], t));
        if constexpr (kSpace) places.push_back(places[base + t.raw]);
        return static_cast<uint>(mesh.nodes.size()) - 1;
    }

    // 閉じた線の終わりから、線をそのまま先へたどれるように、初めの方の点をもう一度並べる。その数。閉じ目の丸と重ならなくなる所まで
    // 閉じ目の近くで線が自分と重なるときは、その最後の点に印を付ける (stroke_touch.hlsl の touch_count())
    uint around(const std::vector<P>& pts) const {
        const Loop line(pts, true);
        const int way = style_.soft ? -1 : 1, seam = style_.soft ? 0 : line.lap;
        const Spot from = line.at(seam);
        for (int i = 1; i < line.lap; ++i) {
            const Spot t = line.at(seam + way * i);
            if (std::hypot(t.x - from.x, t.y - from.y) > (pts[0].radius() + pts[t.raw].radius()) * spread_ + 1.0) return static_cast<uint>(i);
        }
        return static_cast<uint>(line.lap);
    }
    static bool is_corner(const P& p) { return dot(p.in, p.out) < 0.94; }  // 約 20 度より曲がっている
    // 閉じ目が角か、閉じ目の丸に、線のほかの所が重なっている (「無限大」の交わる所など)
    bool crowded(const std::vector<P>& pts) const {
        if (is_corner(style_.soft ? pts.front() : pts.back())) return true;
        const auto place = [](const P& p) {
            if constexpr (kSpace) return Spot{p.spot.x / p.spot.w, p.spot.y / p.spot.w, p.radius() * p.zoom};
            else return Spot{p.p.x, p.p.y, p.radius()};  // s = 丸の大きさ
        };
        const Spot seam = place(pts.front());
        const auto touches = [&](const P& from, const P& to) {
            const Spot a = place(from), b = place(to);
            const double wx = b.x - a.x, wy = b.y - a.y, size = wx * wx + wy * wy;
            const double t = size > 0.0 ? std::clamp(((seam.x - a.x) * wx + (seam.y - a.y) * wy) / size, 0.0, 1.0) : 0.0;
            return std::hypot(a.x + wx * t - seam.x, a.y + wy * t - seam.y) < ((a.s + b.s) * 0.5 + seam.s) * spread_;
        };
        // 閉じ目から続いている所は除く
        std::size_t from = 0, to = pts.size() - 1;
        while (from < to && touches(pts[from], pts[from + 1])) ++from;
        while (to > from && touches(pts[to - 1], pts[to])) --to;
        for (std::size_t i = from; i < to; ++i) {
            if (touches(pts[i], pts[i + 1])) return true;
        }
        return false;
    }
    void go_around(const std::vector<P>& pts, uint base, uint extra) {
        const Loop line(pts, true);
        Node &first = mesh.nodes[base], &last = mesh.nodes[base + static_cast<uint>(line.lap)];
        if (style_.soft) first.at_in = last.at_in;
        else last.at_out = first.at_out;
        const Node& seam = style_.soft ? first : last;
        const P& end = style_.soft ? pts.front() : pts.back();
        const bool parted = std::abs(seam.at_in - seam.at_out) > 1e-6f && crowded(pts);
        for (int i = 1; i <= static_cast<int>(extra); ++i) {
            if (!style_.soft) {
                copy_point(line, base, line.lap + i, 0);
                continue;
            }
            const uint to = base - static_cast<uint>(i), from = base + static_cast<uint>(line.at(-i).raw);
            mesh.nodes[to] = moved(mesh.nodes[from], line.at(-i));
            if constexpr (kSpace) places[to] = places[from];
        }
        if (parted) mesh.nodes[trace_end_].fade = -static_cast<float>(extra) - (is_corner(end) ? 0.5f : 0.0f);
    }

    struct Corner {
        double ahead = 0, own = 0, fade = 0;  // 角の向こうとこちらの、まっすぐな所の長さと、その先でふつうに重ねるまでの長さ
    };
    void set_corner(uint node, const Corner& c) {
        Node& n = mesh.nodes[node];
        n.slope_in = static_cast<float>(c.ahead);
        n.slope_out = static_cast<float>(c.own);
        n.at_beyond = static_cast<float>(c.fade);
    }

    void join_corners(const std::vector<P>& pts, uint base, bool closed, std::size_t first_piece) {
        const int last = static_cast<int>(pts.size()) - 1;
        if (last < 1) return;
        // 角と角の間に分ける。閉じた線は、初めの角から一周する
        std::vector<int> marks;
        if (!closed) marks.push_back(0);
        for (int i = closed ? 0 : 1; i < last; ++i) {
            if (pts[static_cast<std::size_t>(i)].corner) marks.push_back(i);
        }
        if (marks.size() < (closed ? 1u : 2u)) return;
        marks.push_back(closed ? marks.front() + last : last);
        const Loop line(pts, closed);
        const int start = marks.front(), finish = marks.back();
        const std::size_t runs = marks.size() - 1;
        // 調べる点を減らす。1 つも減らず、閉じ目もまたがないときは、元の点をそのまま使う
        const std::vector<int> chain = thinned(line, marks);
        const bool same = start == 0 && static_cast<int>(chain.size()) == last + 1;
        const int frames = start > 0 ? 2 : 1;  // 閉じ目の前と後では、座標が違う
        std::array<uint, 2> first{base, 0};    // chain の初めの点の番号
        for (int k = 0; k < frames && !same && runs > 1; ++k) {
            first[static_cast<std::size_t>(k)] = static_cast<uint>(mesh.nodes.size());
            for (const int i : chain) copy_point(line, base, i, k * last);
        }
        const auto piece = [&](int i) -> Piece& { return pieces_[first_piece + static_cast<std::size_t>(i >= last && closed ? i - last : i)]; };

        std::size_t spot = 0;  // chain の中での、今の角の場所
        for (std::size_t r = 1; r < runs; ++r) {
            const int corner = marks[r];
            while (chain[spot] != corner) ++spot;
            const double from = line.s(corner);
            Corner c{straight(line, corner, start), straight(line, corner, finish), line.point(corner).radius() * kFadeFrom / static_cast<double>(expand::kSoftKeep)};
            std::size_t count = 0;
            while (count < spot && count < kMostGuards && from - line.s(chain[spot - count]) < c.ahead + c.fade) ++count;
            if (const double seen = from - line.s(chain[spot - count]); count < spot && seen < c.ahead + c.fade) {
                c.ahead = std::min(c.ahead, seen * 0.5);
                c.fade = std::min(c.fade, seen - c.ahead);
            }
            for (std::uint32_t node = 0, i = static_cast<uint>(corner), frame = 2; i < static_cast<uint>(marks[r + 1]); ++i) {
                if (line.s(static_cast<int>(i)) - from > c.own + c.fade) break;
                if (const uint f = closed && static_cast<int>(i) >= last ? 1 : 0; f != frame) {
                    frame = f;
                    node = first[f] + static_cast<uint>(spot);
                    set_corner(node, c);
                }
                Piece& p = piece(static_cast<int>(i));
                p.clip_start = node + 1;
                p.first = static_cast<uint>(count);
            }
        }
        if (closed) join_ends(line, base, marks, chain, piece);
    }

    // 閉じ目の角。線の終わりの方の区間に、線の初めの方を入れる
    template <typename F>
    void join_ends(const Loop& line, uint base, const std::vector<int>& marks, const std::vector<int>& chain, const F& piece) {
        const int start = marks.front(), finish = marks.back();
        const std::size_t runs = marks.size() - 1;
        const double radius = line.point(finish).radius(), from = line.s(start), end = line.s(finish);
        Corner c{straight(line, start, finish), straight(line, finish, start), radius * kFadeFrom / static_cast<double>(expand::kSoftKeep)};
        if (runs == 1) {  // 同じ 1 本の初めと終わりなので、自分を引かない長さまでにする
            const double most = (end - from) / 3.0;
            c = {std::min(c.ahead, most), std::min(c.own, most), std::min(c.fade, most)};
        }
        std::size_t count = 0;
        while (count + 1 < chain.size() && count < kMostGuards && line.s(chain[count]) - from < c.ahead + c.fade) ++count;
        if (const double seen = line.s(chain[count]) - from; count + 1 < chain.size() && seen < c.ahead + c.fade) {
            c.ahead = std::min(c.ahead, seen * 0.5);
            c.fade = std::min(c.fade, seen - c.ahead);
        }
        uint node = 0;
        int frame = -1;
        for (std::size_t r = runs; r-- > (runs > 1 ? 1u : 0u);) {
            // 区間 r の前までの線を使う
            std::size_t own = count;
            while (runs > 1 && own > 0 && chain[own] > marks[r]) --own;
            for (int i = marks[r + 1] - 1; i >= marks[r]; --i) {
                if (end - line.s(i + 1) > c.own + c.fade) return;
                if (const int f = i >= line.lap ? 1 : 0; f != frame) {
                    frame = f;
                    for (std::size_t k = count + 1; k-- > 0;) node = copy_point(line, base, chain[k] - start + finish, f * line.lap);
                    set_corner(node, c);
                }
                Piece& p = piece(i);
                p.clip_end = node + 1;
                p.count = static_cast<uint>(own);
            }
        }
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
            if (style_.trace) body.sweep = static_cast<float>(body.next - trace_end_);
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

    // 印を付けた閉じ目で、線の終わりの丸のうち、join() が埋めない残り。初めの区間と重なる所なので、形は変わらない
    void finish_disc(uint node, const P& p) {
        const double turn = std::atan2(cross(p.in, p.out), dot(p.in, p.out)), side = turn < 0.0 ? 1.0 : -1.0;  // 角の外側
        const bool round_pen = style_.pen == Pen::Round;
        const double gap = std::abs(turn) + (round_pen ? tilt_angle(p.slope_in) - tilt_angle(p.slope_out) : 0.0);
        const double rest = kPi + (round_pen ? 2.0 * tilt_angle(p.slope_in) : 0.0) - std::max(gap, 0.0);
        const uint outer = side < 0.0 ? expand::kMinus : 0u, inner = side < 0.0 ? 0u : expand::kMinus;
        if (rest > 0.0) arc(node, p.radius() * p.zoom, gap > 0.0 ? outer | expand::kOut : outer, inner, side < 0.0 ? rest : -rest);
    }

    void cap(uint node, const P& p, bool is_start, Cap type) {
        // 線の外へ向かって見たときの、右の縁と左の縁
        const uint base = is_start ? expand::kOut : 0u;
        const uint right = base | (is_start ? expand::kMinus : 0u), left = base | (is_start ? 0u : expand::kMinus);
        const double tilt = style_.pen == Pen::Round ? tilt_angle(is_start ? -p.slope_out : p.slope_in) : 0.0;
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
    void clip_ends(const std::vector<P>& pts, uint base, std::size_t first_piece, bool cut_start, bool cut_end, Cap start, Cap end) {
        const bool round_pen = style_.pen == Pen::Round;
        const uint last = static_cast<uint>(pts.size()) - 1;
        const bool past_start = round_pen && start != Cap::Round && pts.front().slope_out > 0.0 && !cut_start;
        const bool past_end = round_pen && end != Cap::Round && pts.back().slope_in < 0.0 && !cut_end;
        const bool butt_start = start == Cap::Butt && !cut_start, butt_end = end == Cap::Butt && !cut_end;
        for (std::size_t i = first_piece; i < pieces_.size(); ++i) {
            Piece& p = pieces_[i];
            const bool body = (p.kind & 255u) == expand::kBody, square = (p.kind & 255u) == expand::kSquare && p.sweep > 0.0f;
            if (square) continue;
            const P &a = pts[p.node - base], &b = body ? pts[p.next - base] : a;
            const double reach = std::max(a.radius(), b.radius()) * spread_, from_start = a.s - pts.front().s, from_end = pts.back().s - b.s;
            if ((past_start && from_start <= reach) || (butt_start && from_start * a.zoom <= 0.5)) {
                p.clip_start = base + 1;
                if (start == Cap::Square) p.kind |= expand::kHardClip;
            }
            if ((past_end && from_end <= reach) || (butt_end && from_end * b.zoom <= 0.5)) {
                p.clip_end = base + last + 1;
                if (end == Cap::Square) p.kind |= expand::kHardClip;
            }
        }
    }

    // 縁の帯。中身を全部描いた後に描くので、線の内側に入った帯は隠れる
    void add_soft_edges(std::size_t from) {
        const std::size_t count = mesh.pieces.size();
        mesh.pieces.reserve(count * 2);
        for (std::size_t i = from; i < count; ++i) {
            Piece p = mesh.pieces[i];
            const uint kind = p.kind & 255u;
            if (expand::is_sheet(p)) continue;  // 面の帯は、初めから別の部品になっている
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
            if (expand::is_sheet(p)) {
                expand::each_node(p, [&](uint n) { grow(mesh.nodes[n].x, mesh.nodes[n].y, 0.0f); });
                continue;
            }
            if ((p.kind & expand::kSoft) != 0u) continue;  // 中身と同じ範囲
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
    bool sheets_ = false;        // 塗りか飾りがある
    bool leading_ = false;       // 今のまとまりは、まだ始まりの飾りだけ
    int section_line_ = -1;      // 今のまとまりの、元の線の番号
    struct StartMark {
        std::size_t first = 0, count = 0;  // 部品
        Vec3 tip;                          // 線の端
        double reach = 0;
    };
    StartMark start_mark_;       // 足したばかりの、始まりの飾り
    std::size_t last_line_ = 0;  // 最後に足した線の、初めの部品
    uint trace_end_ = 0;         // 今の線の、色のためにたどってよい最後の点
    double section_steps_ = 1;   // 「やわらか」の線を、いくつのまとまりに分けるか
};

}  // namespace stroke::building
