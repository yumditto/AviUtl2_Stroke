#include "stroke/stroke_mesh.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace stroke {

namespace {

using expand::Node;
using expand::Piece;
using expand::uint;

constexpr double kPi = std::numbers::pi;
constexpr double kThinRadius = 0.5;  // これより細い線は、この太さのまま薄くする (1px より細い線がちらつかないように)

struct Dir {
    double x = 1, y = 0;
};
double cross(Dir a, Dir b) { return a.x * b.y - a.y * b.x; }
double dot(Dir a, Dir b) { return a.x * b.x + a.y * b.y; }

// 画面の上での向き。奥へ向かう線は、画面の上では長さが無いので、もう片方の向きを使う
Dir flat_direction(const Vec3& v, const Vec3& other) {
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
    double radius() const { return std::max(half, kThinRadius); }
};

Point between(const Point& a, const Point& b, double t) {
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

double tilt_angle(double slope) { return std::asin(std::clamp(slope, -1.0, 1.0)); }

class MeshBuilder {
public:
    MeshBuilder(const StrokeStyle& style, double tolerance)
        : style_(style), tolerance_(std::max(tolerance, 1e-3)), spread_(std::max(static_cast<double>(style.spread), 1.0)) {}

    // だいたいの数で、先に場所を取っておく
    void reserve(std::size_t points, std::size_t lines) {
        mesh.nodes.reserve(points + lines * 2);
        pieces_.reserve(points + lines * 12);
    }

    void add(const FlatContour& line) {
        std::vector<Point> pts = prepare(line);
        if (pts.empty()) return;
        if (pts.size() == 1 && style_.start == Cap::Butt && style_.end == Cap::Butt) return;  // 長さの無い線
        const uint base = static_cast<uint>(mesh.nodes.size());
        for (const Point& p : pts) {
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
            n.strength = static_cast<float>(std::min(p.half * 2.0, 1.0));
            n.slope_in = static_cast<float>(p.slope_in);
            n.slope_out = static_cast<float>(p.slope_out);
            n.at_beyond = static_cast<float>(p.at_beyond);
            n.fade = static_cast<float>(p.fade);
            mesh.nodes.push_back(n);
        }
        const std::size_t first_piece = pieces_.size();
        const uint last = static_cast<uint>(pts.size()) - 1;
        if (!line.closed) cap(base, pts.front(), true);
        for (uint i = 0; i < last; ++i) {
            Piece body{};
            body.kind = expand::kBody;
            body.node = base + i;
            body.next = base + i + 1;
            push(body);
            const Point& p = pts[i + 1];
            if (p.corner && (i + 1 < last || line.closed)) join(base + i + 1, p);
        }
        if (!line.closed) {
            cap(base + last, pts.back(), false);
            clip_ends(pts, base, first_piece);
        }
    }

    StrokeMesh finish(const StrokeStyle& style) {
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

private:
    std::vector<Point> prepare(const FlatContour& line) const {
        std::vector<Point> pts;
        pts.reserve(line.points.size() + 2);
        const double half_width = std::isfinite(style_.width) ? std::max(static_cast<double>(style_.width), 0.0) * 0.5 : 0.0;
        for (const FlatPoint& f : line.points) {
            Point p;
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
            // 太さが 1px を切る所に点を足す。そこから先は太さを変えず、薄くしていく
            if (!pts.empty() && (pts.back().half - kThinRadius) * (p.half - kThinRadius) < 0.0) {
                const Point a = pts.back();
                pts.push_back(between(a, p, (kThinRadius - a.half) / (p.half - a.half)));
            }
            pts.push_back(p);
        }
        if (std::all_of(pts.begin(), pts.end(), [](const Point& p) { return p.half <= 0.0; })) return {};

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
    void connect(Point& p) const {
        const double turn = std::atan2(cross(p.in, p.out), dot(p.in, p.out));
        const double tilt = style_.pen == Pen::Round ? tilt_angle(p.slope_in) - tilt_angle(p.slope_out) : 0.0;
        const double bend = std::abs(turn) + std::abs(tilt);
        if (!p.round && bend < 0.1 && p.radius() * spread_ * bend * bend / 8.0 <= tolerance_ * 0.5) {
            const Dir d{p.in.x + p.out.x, p.in.y + p.out.y};
            const double length = std::sqrt(d.x * d.x + d.y * d.y);
            p.in = p.out = {d.x / length, d.y / length};
            p.slope_in = p.slope_out = (p.slope_in + p.slope_out) * 0.5;
        } else {
            p.corner = true;
        }
    }

    void push(const Piece& p) { pieces_.push_back(p); }

    // from の向きから sweep だけ回って to の向きまでの扇形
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

    void join(uint node, const Point& p) {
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
                arc(node, p.radius(), from, to, side < 0.0 ? gap : -gap);
            }
        }
    }

    void cap(uint node, const Point& p, bool is_start) {
        // 線の外へ向かって見たときの、右の縁と左の縁
        const uint base = is_start ? expand::kOut : 0u;
        const uint right = base | (is_start ? expand::kMinus : 0u), left = base | (is_start ? 0u : expand::kMinus);
        const double tilt = style_.pen == Pen::Round ? tilt_angle(is_start ? -p.slope_out : p.slope_in) : 0.0;
        const Cap type = is_start ? style_.start : style_.end;
        if (type == Cap::Round) {
            arc(node, p.radius(), right, left, -(kPi + 2.0 * tilt));
            return;
        }
        if (tilt > 0.0) {  // 端へ向かって太くなるときは、最後の円の、端の面までの部分を足す
            arc(node, p.radius(), right, right | expand::kNormal, -tilt);
            arc(node, p.radius(), left | expand::kNormal, left, -tilt);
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
    void clip_ends(const std::vector<Point>& pts, uint base, std::size_t first_piece) {
        const bool round_pen = style_.pen == Pen::Round;
        const uint last = static_cast<uint>(pts.size()) - 1;
        const bool past_start = round_pen && style_.start != Cap::Round && pts.front().slope_out > 0.0;
        const bool past_end = round_pen && style_.end != Cap::Round && pts.back().slope_in < 0.0;
        for (std::size_t i = first_piece; i < pieces_.size(); ++i) {
            Piece& p = pieces_[i];
            const bool body = (p.kind & 255u) == expand::kBody, square = (p.kind & 255u) == expand::kSquare && p.sweep > 0.0f;
            if (square) continue;
            const Point &a = pts[p.node - base], &b = body ? pts[p.next - base] : a;
            const double reach = std::max(a.radius(), b.radius()) * spread_, from_start = a.s - pts.front().s, from_end = pts.back().s - b.s;
            if ((past_start && from_start <= reach) || (style_.start == Cap::Butt && from_start <= 0.5)) {
                p.clip_start = base + 1;
                if (style_.start == Cap::Square) p.kind |= expand::kHardClip;
            }
            if ((past_end && from_end <= reach) || (style_.end == Cap::Butt && from_end <= 0.5)) {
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
};

}  // namespace

StrokeMesh build_mesh(const std::vector<FlatContour>& lines, const StrokeStyle& style, double tolerance) {
    MeshBuilder builder(style, tolerance);
    std::size_t points = 0;
    for (const FlatContour& line : lines) points += line.points.size();
    builder.reserve(points, lines.size());
    for (const FlatContour& line : lines) builder.add(line);
    return builder.finish(style);
}

expand::Look look_of(const StrokeStyle& style, float soft) {
    return {static_cast<uint>(style.pen), style.clip_miter ? 1u : 0u, std::max(style.miter_limit, 1.0f), soft};
}

expand::Corner mesh_corner(const StrokeMesh& mesh, const StrokeStyle& style, std::size_t piece, unsigned corner) {
    const Piece& p = mesh.pieces[piece];
    return expand::expand_piece(p, mesh.nodes[p.node], mesh.nodes[(p.kind & 255u) == expand::kBody ? p.next : p.node], corner, look_of(style, 0.0f));
}

}  // namespace stroke
