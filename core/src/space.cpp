#include "stroke/space.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

#include "stroke/bezier.hpp"

namespace stroke {

namespace {

constexpr double kDegree = std::numbers::pi / 180.0;
constexpr double kClipRoom = 1.001;  // 本体が切る面より、少しだけ奥で切る

Vec3 cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 way(const Row& r) { return {r.x, r.y, r.z}; }

// r の中の座標を、m の動いた後の座標にする
Row through(const Row& r, const Move3& m) {
    return {r.x * m.x.x + r.y * m.y.x + r.z * m.z.x, r.x * m.x.y + r.y * m.y.y + r.z * m.z.y, r.x * m.x.z + r.y * m.y.z + r.z * m.z.z,
            r.x * m.x.k + r.y * m.y.k + r.z * m.z.k + r.k};
}

// 画面で 1px 動くための動きと、大きさの倍率を入れる
bool finish(View& v) {
    const Vec3 x = way(v.x), y = way(v.y), w = way(v.w);
    const double size = dot(w, w);
    if (!(size > 1e-18)) return false;
    // 視線の向きの分を除いた、画面の右と下
    const Vec3 across = x - w * (dot(x, w) / size), down = y - w * (dot(y, w) / size);
    const double ax = dot(across, across), dy = dot(down, down), lean = dot(across, down);
    const double area = ax * dy - lean * lean;
    if (!(area > 1e-18) || !std::isfinite(area)) return false;
    v.right = (across * dy - down * lean) * (1.0 / area);
    v.down = (down * ax - across * lean) * (1.0 / area);
    v.zoom = std::sqrt(std::sqrt(area));
    return true;
}

}  // namespace

Move3 Move3::make(const Vec3& move, double rx, double ry, double rz, double scale, TurnOrder order) {
    const double cx = std::cos(rx * kDegree), sx = std::sin(rx * kDegree), cy = std::cos(ry * kDegree), sy = std::sin(ry * kDegree);
    const double cz = std::cos(rz * kDegree), sz = std::sin(rz * kDegree);
    const Move3 z{{cz, -sz, 0, 0}, {sz, cz, 0, 0}, {0, 0, 1, 0}, 1}, y{{cy, 0, sy, 0}, {0, 1, 0, 0}, {-sy, 0, cy, 0}, 1};
    const Move3 x{{1, 0, 0, 0}, {0, cx, -sx, 0}, {0, sx, cx, 0}, 1};
    const auto turned = [&] {
        switch (order) {
            case TurnOrder::ZYX: break;
            case TurnOrder::ZXY: return y * x * z;
            case TurnOrder::YZX: return x * z * y;
            case TurnOrder::YXZ: return z * x * y;
            case TurnOrder::XYZ: return z * y * x;
            case TurnOrder::XZY: return y * z * x;
        }
        return x * y * z;
    };
    return Move3{{1, 0, 0, move.x}, {0, 1, 0, move.y}, {0, 0, 1, move.z}, 1} * turned() * Move3{{scale, 0, 0, 0}, {0, scale, 0, 0}, {0, 0, scale, 0}, scale};
}

Move3 operator*(const Move3& a, const Move3& b) { return {through(a.x, b), through(a.y, b), through(a.z, b), a.scale * b.scale}; }

Move3 Move3::inverse() const {
    // 回転と拡大だけなので、向きの逆は、行と列を入れ替えて拡大率の 2 乗で割ったもの
    const double by = scale != 0.0 ? 1.0 / (scale * scale) : 0.0;
    Move3 m{{x.x * by, y.x * by, z.x * by, 0}, {x.y * by, y.y * by, z.y * by, 0}, {x.z * by, y.z * by, z.z * by, 0}, scale != 0.0 ? 1.0 / scale : 1.0};
    if (scale == 0.0) m = Move3{};
    const Vec3 back{x.k, y.k, z.k};
    m.x.k = -m.x.along(back);
    m.y.k = -m.y.along(back);
    m.z.k = -m.z.along(back);
    return m;
}

Vec3 View::place(double px, double py, double depth) const {
    // w = depth の面の上の 1 点から、画面の右と下へ動かす
    const Vec3 ahead = way(w);
    const Vec3 on = ahead * ((depth - w.k) / dot(ahead, ahead));
    return on + right * (px * depth - x.at(on)) + down * (py * depth - y.at(on));
}

View View::moved(const Move3& move) const {
    View v = *this;
    v.x = through(x, move);
    v.y = through(y, move);
    v.w = through(w, move);
    if (!finish(v)) v.zoom = 0.0;
    return v;
}

View View::shifted(double px, double py) const {
    View v = *this;
    const auto add = [](Row& to, const Row& from, double k) {
        to.x += from.x * k;
        to.y += from.y * k;
        to.z += from.z * k;
        to.k += from.k * k;
    };
    add(v.x, w, px);
    add(v.y, w, py);
    return v;
}

std::optional<View> view_from_matrix(const float (&m)[4][4], double width, double height) {
    for (const auto& row : m) {
        for (const float v : row) {
            if (!std::isfinite(v)) return std::nullopt;
        }
    }
    if (!(width > 0.0) || !(height > 0.0)) return std::nullopt;
    const auto row = [&](int r) { return Row{m[r][0], m[r][1], m[r][2], m[r][3]}; };
    const auto mix = [](const Row& a, double p, const Row& b, double q) { return Row{a.x * p + b.x * q, a.y * p + b.y * q, a.z * p + b.z * q, a.k * p + b.k * q}; };
    const Row w = row(3), z = row(2);
    View v;
    // クリップ座標は、左下が (-w, -w)、右上が (w, w)
    v.x = mix(row(0), width * 0.5, w, width * 0.5);
    v.y = mix(row(1), height * -0.5, w, height * 0.5);
    v.w = w;
    // 本体の深度は、手前ほど大きい (z が一定で、z ÷ w が 1 になる所が一番手前)。違う作りなら、ほとんど切らない
    const bool constant = std::abs(z.x) + std::abs(z.y) + std::abs(z.z) < 1e-6;
    v.near_w = constant && z.k > 0.0 ? z.k : 1.0;
    if (!finish(v)) return std::nullopt;
    return v;
}

namespace {

// 折れ線の点と、奥行き。t = 折れ線の点の間のどこか (奥行きは、3D の線の上でまっすぐに変わる)
struct Deep {
    FlatPoint p;
    double w = 1;
    double place = 0;  // 写す前の線のどこか (0〜1)
    bool on = true;  // 画面に出る区間の端
};

double fade_at(double w, const View& view, const SpaceLook& look) {
    double f = 1.0;
    const double front = view.near_w * kClipRoom;
    if (look.fade_near.on() && look.fade_near.full > front) {
        const double clear = std::max(look.fade_near.clear, front);
        f = std::clamp((w - clear) / (look.fade_near.full - clear), 0.0, 1.0);
    }
    if (look.fade_far.on()) f *= std::clamp((look.fade_far.clear - w) / (look.fade_far.clear - look.fade_far.full), 0.0, 1.0);
    return f;
}

// 画面に出ない区間だけにつながる点を、on = false にする。区間の両端が、画面の同じ辺の外にあれば出ない
void mark_off_screen(std::vector<Deep>& points, bool closed, const View& view, const SpaceLook& look) {
    double width = 0.0;
    for (const Deep& d : points) width = std::max(width, d.p.width);
    const double reach = look.half * width * look.reach;
    const auto length = [](const Row& r) { return norm(Vec3{r.x, r.y, r.z}); };
    // 辺の外側へ何 px 出ているか × 奥行き
    const auto side = [&](const Row& r, double at, double sign) {
        const Row out{(r.x - view.w.x * at) * sign, (r.y - view.w.y * at) * sign, (r.z - view.w.z * at) * sign, (r.k - view.w.k * at) * sign};
        return std::pair{out, reach * std::max(length(r) + std::abs(at) * length(view.w), view.zoom)};
    };
    const std::array sides{side(view.x, static_cast<double>(look.screen.left), -1.0), side(view.x, static_cast<double>(look.screen.right), 1.0),
                           side(view.y, static_cast<double>(look.screen.top), -1.0), side(view.y, static_cast<double>(look.screen.bottom), 1.0)};
    const auto outside = [&](const Deep& d) {
        unsigned bits = 0;
        for (std::size_t i = 0; i < sides.size(); ++i) bits |= (sides[i].first.at(d.p.p) > sides[i].second ? 1u : 0u) << i;
        return bits;
    };
    unsigned before = outside(points.front());
    points.front().on = points.size() == 1 && before == 0u;
    for (std::size_t i = 1; i < points.size(); ++i) {
        const unsigned here = outside(points[i]);
        const bool shown = (before & here) == 0u;
        points[i].on = shown;
        points[i - 1].on = points[i - 1].on || shown;
        before = here;
    }
    if (closed) points.front().on = points.back().on = points.front().on || points.back().on;
}

// 1 本の線を、見える所だけの折れ線に分ける。フェードの変わり目には点を足す
struct Run {
    std::vector<Deep> points;
    bool closed = false, cut_start = false, cut_end = false;
};
std::vector<Run> visible_runs(const FlatContour& line, const View& view, const SpaceLook& look) {
    double front = view.near_w * kClipRoom, back = 1e30;
    // 「面に固定」では、面がちょうど真横に見える所でも切る (そこで、面の表と裏が入れ替わる)
    const double edge_on = look.facing == Facing::Plane ? view.place(0, 0, 0).z : std::numeric_limits<double>::quiet_NaN();
    std::vector<double> marks;
    if (look.fade_near.on() && look.fade_near.full > front) {
        front = std::max(front, look.fade_near.clear);
        marks.push_back(look.fade_near.full);
    }
    marks.push_back(front);
    if (look.fade_far.on()) {
        back = look.fade_far.clear;
        marks.push_back(look.fade_far.full);
        marks.push_back(back);
    }
    std::vector<Deep> all;
    all.reserve(line.points.size() + 4);
    std::vector<double> at;
    const double length = std::max(line.points.back().s, 1e-9);
    for (const FlatPoint& p : line.points) {
        const Deep d{p, view.w.at(p.p), p.s / length};
        if (!all.empty()) {
            const Deep a = all.back();
            at.clear();
            for (const double m : marks) {
                if ((a.w - m) * (d.w - m) < 0.0) at.push_back((m - a.w) / (d.w - a.w));
            }
            if ((a.p.p.z - edge_on) * (d.p.p.z - edge_on) < 0.0) at.push_back((edge_on - a.p.p.z) / (d.p.p.z - a.p.p.z));
            std::sort(at.begin(), at.end());
            for (const double t : at) {
                Deep m{between(a.p, d.p, a.p.s + (d.p.s - a.p.s) * t), a.w + (d.w - a.w) * t, a.place + (d.place - a.place) * t};
                m.p.at_in = m.p.at_out = a.p.at_out + (d.p.at_in - a.p.at_out) * t;
                m.p.reel_in = m.p.reel_out = a.p.reel_out + (d.p.reel_in - a.p.reel_out) * t;
                m.p.at_beyond = a.p.at_beyond;
                m.p.fade = a.p.fade;
                for (const double level : marks) {  // 切る所を、誤差で内と外に取り違えないようにそろえる
                    if (std::abs(m.w - level) < 1e-6 * level) m.w = level;
                }
                if (std::abs(m.p.p.z - edge_on) < 1e-9 * (1.0 + std::abs(edge_on))) m.p.p.z = edge_on;
                all.push_back(std::move(m));
            }
        }
        all.push_back(d);
    }
    if (look.reach > 0.0) mark_off_screen(all, line.closed, view, look);
    const auto seen = [&](const Deep& d) { return d.on && d.w >= front && d.w <= back; };
    if (std::all_of(all.begin(), all.end(), seen)) return {{std::move(all), line.closed}};
    if (line.closed) {  // 隠れている点から始まるように回す (初めと終わりの同じ点は 1 つにする)
        const auto first = std::find_if_not(all.begin(), all.end(), seen);
        all.front().p.reel_in = all.back().p.reel_in;
        all.front().p.at_in = all.back().p.at_in;  // 閉じ目では、入る側の色の位置だけが違う
        all.pop_back();
        if (first != all.end()) std::rotate(all.begin(), first, all.end());
        all.push_back(all.front());
        double s = 0.0;  // 長さは、つなぎ直した後で使わないが、並びだけは増えるようにしておく
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (i > 0) s += norm(all[i].p.p - all[i - 1].p.p);
            all[i].p.s = s;
        }
    }
    // 見える区間 (両端が見える範囲の中) をつなげる
    std::vector<Run> out;
    const auto open_start = [&](std::size_t i) { return !line.closed && i == 0; };
    const auto open_end = [&](std::size_t i) { return !line.closed && i + 1 == all.size(); };
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (!seen(all[i])) continue;
        std::size_t end = i;
        while (end + 1 < all.size() && seen(all[end + 1])) ++end;
        if (end > i || (open_start(i) && open_end(end))) {
            Run r;
            r.points.assign(all.begin() + static_cast<std::ptrdiff_t>(i), all.begin() + static_cast<std::ptrdiff_t>(end) + 1);
            r.cut_start = !open_start(i);
            r.cut_end = !open_end(end);
            out.push_back(std::move(r));
        }
        i = end;
    }
    return out;
}

Vec3 flat_unit(double x, double y) {
    const double n = std::sqrt(x * x + y * y);
    return n > 0.0 ? Vec3{x / n, y / n, 0.0} : Vec3{};
}

// a が短すぎて向きが分からなければ b を使う
Vec3 clear_direction(const Vec3& a, const Vec3& b, double least) {
    for (const Vec3& d : {a, b}) {
        if (d.x * d.x + d.y * d.y > least * least) return flat_unit(d.x, d.y);
    }
    return {1.0, 0.0, 0.0};
}

class Projector {
public:
    Projector(const View& view, const SpaceLook& look) : view_(view), look_(look) {}

    SpaceLine line(Run run) const {
        SpaceLine out;
        out.line.closed = run.closed;
        out.cut_start = run.cut_start;
        out.cut_end = run.cut_end;
        out.on_screen = look_.facing == Facing::Camera;
        out.line.points.reserve(run.points.size());
        out.spots.reserve(run.points.size());
        for (const Deep& d : run.points) out.places.push_back(d.place);
        if (look_.facing == Facing::Camera) on_screen(run, out);
        else if (look_.facing == Facing::Ribbon) unrolled(run, out);
        else on_plane(run, out);
        double s = 0.0;
        for (std::size_t i = 0; i < out.line.points.size(); ++i) {
            FlatPoint& p = out.line.points[i];
            if (i > 0) s += std::hypot(p.p.x - out.line.points[i - 1].p.x, p.p.y - out.line.points[i - 1].p.y);
            p.s = s;
            p.fade *= fade_at(run.points[i].w, view_, look_);
            if (look_.axis != ColorAxis::None) p.at_in = p.at_out = look_.color.at(run.points[i].p.p);
        }
        return out;
    }

private:
    SpaceSpot spot(const Deep& d, const Vec3& u, const Vec3& v) const {
        SpaceSpot s;
        s.x = view_.x.at(d.p.p);
        s.y = view_.y.at(d.p.p);
        s.w = d.w;
        s.ux = view_.x.along(u);
        s.uy = view_.y.along(u);
        s.uw = view_.w.along(u);
        s.vx = view_.x.along(v);
        s.vy = view_.y.along(v);
        s.vw = view_.w.along(v);
        if (look_.axis != ColorAxis::None) {
            s.color_x = look_.color.along(u);
            s.color_y = look_.color.along(v);
        }
        return s;
    }

    // 平らな座標 = 線を、視線に沿ってオブジェクトの面の上へすべらせたもの。
    // 帯は、面と平行な円を、線に沿って動かした跡になる。奥行きの変わらない線では、面の上の帯と同じ
    void on_plane(const Run& run, SpaceLine& out) const {
        const Vec3 eye = view_.place(0, 0, 0);
        const std::size_t n = run.points.size();
        const auto face = [&](std::size_t i) { return run.points[i].p.p.z - eye.z; };  // 正なら表、負なら裏が見える。0 なら真横
        const auto slid = [](const Vec3& d, const Vec3& ray, double side) { return Vec3{(d.x * ray.z - d.z * ray.x) * side, (d.y * ray.z - d.z * ray.y) * side, 0.0}; };
        Vec3 place;
        for (std::size_t i = 0; i < n; ++i) {
            const Deep& d = run.points[i];
            const Vec3 ray = d.p.p - eye;
            FlatPoint p = d.p;
            if (i == 0) {
                place = {d.p.p.x, d.p.p.y, 0.0};
            } else {
                const Vec3 from = run.points[i - 1].p.p, step = d.p.p - from, mid = (d.p.p + from) * 0.5 - eye;
                Vec3 go{step.x, step.y, 0.0};
                if (step.z != 0.0) {
                    go = slid(step, mid, 1.0) * (1.0 / (mid.z != 0.0 ? mid.z : 1e-9));
                    const double most = norm(step) * 100.0, length = norm(go);  // 真横に近いと、とても長くなる
                    if (length > most) go = go * (most / length);
                }
                place = place + go;
            }
            p.p = place;
            // 真横に見える点では、前の区間と次の区間で、面の表と裏が違う
            const std::size_t before = i > 0 ? i - 1 : run.closed && n > 1 ? n - 2 : i, after = i + 1 < n ? i + 1 : run.closed && n > 1 ? 1 : i;
            const double here = face(i), into = here != 0.0 ? here : face(before), onward = here != 0.0 ? here : face(after);
            const auto way_on = [&](const Vec3& v, double side) { return v.z == 0.0 ? Vec3{v.x, v.y, 0.0} : slid(v, ray, side < 0.0 ? -1.0 : 1.0); };
            const auto clear = [&](const Vec3& v, const Vec3& other, double side) {
                return clear_direction(way_on(v, side), way_on(other, side), 1e-6 * (v.z == 0.0 ? 1.0 : norm(ray)));
            };
            p.in = clear(d.p.in, d.p.out, into);
            p.out = clear(d.p.out, d.p.in, onward);
            out.line.points.push_back(p);
            out.spots.push_back(spot(d, {1, 0, 0}, {0, 1, 0}));
            const Vec3& along = norm(d.p.in) > 0.5 ? d.p.in : d.p.out;
            if (along.z != 0.0) {
                SpaceSpot& s = out.spots.back();
                s.line_x = (view_.x.along(along) - s.x / d.w * view_.w.along(along)) / d.w;
                s.line_y = (view_.y.along(along) - s.y / d.w * view_.w.along(along)) / d.w;
            }
        }
        settle(run, out.line);
    }

    // 平らな座標 = 画面の px
    void on_screen(const Run& run, SpaceLine& out) const {
        for (const Deep& d : run.points) {
            FlatPoint p = d.p;
            const double px = view_.x.at(d.p.p) / d.w, py = view_.y.at(d.p.p) / d.w, size = view_.zoom / d.w;
            const auto seen = [&](const Vec3& a) { return Vec3{view_.x.along(a) - px * view_.w.along(a), view_.y.along(a) - py * view_.w.along(a), 0.0}; };
            const double least = view_.zoom * 1e-5;
            p.p = {px, py, 0.0};
            p.in = clear_direction(seen(d.p.in), seen(d.p.out), least);
            p.out = clear_direction(seen(d.p.out), seen(d.p.in), least);
            p.width *= size;
            p.at_beyond = size > 0.0 ? p.at_beyond / size : 0.0;
            out.line.points.push_back(p);
            SpaceSpot s;
            s.x = px * d.w;
            s.y = py * d.w;
            s.w = d.w;
            s.ux = s.vy = d.w;
            if (look_.axis != ColorAxis::None) {
                s.color_x = look_.color.along(view_.right) * d.w;
                s.color_y = look_.color.along(view_.down) * d.w;
            }
            out.spots.push_back(s);
        }
        settle(run, out.line);
    }

    // 視線の方へ向かう所では、画面での向きが急に回る。区間の初めと終わりの向きが大きく違えば、区間のまっすぐな向きにそろえ、間は丸くつなぐ
    static void settle(const Run& run, FlatContour& line) {
        std::vector<FlatPoint>& pts = line.points;
        const std::size_t n = pts.size();
        const auto across = [](const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y; };
        for (std::size_t i = 0; i + 1 < n; ++i) {
            if (across(pts[i].out, pts[i + 1].in) > 0.8) continue;
            pts[i].out = pts[i + 1].in = clear_direction(pts[i + 1].p - pts[i].p, pts[i].out, 1e-9);
        }
        if (run.closed && n > 1) {
            pts.front().in = pts.back().in;
            pts.back().out = pts.front().out;
        }
        for (std::size_t i = 0; i < n; ++i) {
            if (dot(run.points[i].p.in, run.points[i].p.out) > 0.999 && across(pts[i].in, pts[i].out) < 0.999) pts[i].round = true;
        }
    }

    // 平らな座標 = 帯を平らに広げたもの。点ごとに、帯の上の線の向き e1 と横の向き e2 を決め、向きの続きがつながるように並べる
    void unrolled(const Run& run, SpaceLine& out) const {
        Vec3 before, before1, before2, place;
        double heading = 0.0;  // 平らな座標での、e1 の向き
        for (std::size_t i = 0; i < run.points.size(); ++i) {
            const Deep& d = run.points[i];
            Vec3 along = unit(d.p.in + d.p.out);
            if (norm(d.p.in + d.p.out) < 1e-3) along = d.p.out;
            Vec3 side = d.p.side - along * dot(d.p.side, along);
            if (norm(side) < 1e-6) side = cross(std::abs(along.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{0, 1, 0}, along);
            side = unit(side);
            const Vec3 face = cross(along, side);
            const double a = d.p.twist * kDegree;
            const Vec3 e1 = along, e2 = side * std::cos(a) + face * std::sin(a);
            const auto angle = [](const Vec3& v, const Vec3& x, const Vec3& y) { return std::atan2(dot(v, y), dot(v, x)); };
            if (i > 0) {
                const Vec3 step = d.p.p - before;
                const double left = heading + angle(step, before1, before2);
                place = place + Vec3{std::cos(left), std::sin(left), 0.0} * norm(step);
                heading = left - angle(step, e1, e2);
            }
            const double c = std::cos(heading), s = std::sin(heading);
            const auto turned = [&](const Vec3& v) {
                const double x = dot(v, e1), y = dot(v, e2);
                return flat_unit(x * c - y * s, x * s + y * c);
            };
            FlatPoint p = d.p;
            p.p = place;
            p.in = turned(d.p.in);
            p.out = turned(d.p.out);
            out.line.points.push_back(p);
            out.spots.push_back(spot(d, e1 * c - e2 * s, e1 * s + e2 * c));
            before = d.p.p;
            before1 = e1;
            before2 = e2;
        }
    }

    const View& view_;
    const SpaceLook& look_;
};

}  // namespace

std::vector<SpaceLine> project(const std::vector<FlatContour>& lines, const View& view, const SpaceLook& look) {
    std::vector<SpaceLine> out;
    out.reserve(lines.size());
    if (!(view.zoom > 0.0)) return out;
    const Projector projector(view, look);
    for (const FlatContour& line : lines) {
        if (line.points.empty()) continue;
        for (Run& run : visible_runs(line, view, look)) {
            out.push_back(projector.line(std::move(run)));
            SpaceLine& made = out.back();
            made.length = line.points.back().s;
            made.line.line = line.line;
            made.line.mark = line.mark;
            made.line.image = line.image;
            made.line.plain_start = line.plain_start;
            made.line.plain_end = line.plain_end;
        }
    }
    return out;
}

SpaceFill project(const FillShape& fill, const View& view, const SpaceLook& look) {
    SpaceFill out;
    if (!(view.zoom > 0.0) || !(fill.fade > 0.0)) return out;
    const double front = view.near_w * kClipRoom;
    const auto spot = [&](const Vec3& p) {
        SpaceSpot s;
        s.x = view.x.at(p);
        s.y = view.y.at(p);
        s.w = view.w.at(p);
        s.ux = view.x.along(fill.u);
        s.uy = view.y.along(fill.u);
        s.uw = view.w.along(fill.u);
        s.vx = view.x.along(fill.v);
        s.vy = view.y.along(fill.v);
        s.vw = view.w.along(fill.v);
        return s;
    };
    std::vector<Vec3> places;
    bool behind = false, seen = false;
    for (std::size_t i = 0; i < fill.sheet.points.size(); ++i) {
        places.push_back(fill.place(i));
        out.spots.push_back(spot(places.back()));
        behind = behind || out.spots.back().w < front;
        seen = seen || out.spots.back().w > front;
    }
    if (!seen) return {};
    out.sheet = fill.sheet;
    if (behind) {
        // カメラの手前へ出る三角形を切る。切り口には帯を付けない
        const auto hidden = [&](std::uint32_t i) { return out.spots[i].w < front; };
        const auto cut = [&](std::uint32_t a, std::uint32_t b) {
            const double t = (front - out.spots[a].w) / (out.spots[b].w - out.spots[a].w);
            const Spot2 p = out.sheet.points[a], q = out.sheet.points[b];
            out.sheet.points.push_back({p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t});
            places.push_back(places[a] + (places[b] - places[a]) * t);
            out.spots.push_back(spot(places.back()));
            return static_cast<std::uint32_t>(out.spots.size() - 1);
        };
        std::vector<std::array<std::uint32_t, 3>> triangles;
        for (const auto& t : fill.sheet.triangles) {
            std::vector<std::uint32_t> kept;
            for (std::size_t i = 0; i < 3; ++i) {
                const std::uint32_t a = t[i], b = t[(i + 1) % 3];
                if (!hidden(a)) kept.push_back(a);
                if (hidden(a) != hidden(b)) kept.push_back(cut(a, b));
            }
            for (std::size_t i = 2; i < kept.size(); ++i) triangles.push_back({kept[0], kept[i - 1], kept[i]});
        }
        out.sheet.triangles = std::move(triangles);
        out.sheet.rings.clear();
    }
    for (const SpaceSpot& s : out.spots) out.fade.push_back(fade_at(s.w, view, look));
    return out;
}

bool press_flat(std::vector<FlatContour>& lines) {
    bool any = false;
    for (FlatContour& line : lines) {
        std::vector<FlatPoint>& pts = line.points;
        if (std::all_of(pts.begin(), pts.end(), [](const FlatPoint& p) { return p.in.z == 0.0 && p.out.z == 0.0; })) continue;
        any = true;
        Vec3 last;  // まっすぐ奥へ向かう所は、手前の向きを使う
        for (FlatPoint& p : pts) {
            for (Vec3* const d : {&p.in, &p.out}) {
                if (std::hypot(d->x, d->y) > 1e-4) last = flat_unit(d->x, d->y);
                *d = norm(last) > 0.5 ? last : Vec3{1.0, 0.0, 0.0};
            }
        }
        double s = 0.0;
        for (std::size_t i = 0; i < pts.size(); ++i) {
            if (i > 0) s += std::hypot(pts[i].p.x - pts[i - 1].p.x, pts[i].p.y - pts[i - 1].p.y);
            pts[i].s = s;
        }
    }
    return any;
}

void restore_slope(std::vector<FlatContour>& lines) {
    for (FlatContour& line : lines) {
        std::vector<FlatPoint>& pts = line.points;
        const std::size_t n = pts.size();
        if (n < 2 || std::all_of(pts.begin(), pts.end(), [&](const FlatPoint& p) { return p.p.z == pts[0].p.z; })) continue;
        // 区間ごとの、平面で 1px 進む間の奥行きの変わり方
        std::vector<double> slope(n - 1), length(n - 1);
        for (std::size_t i = 0; i + 1 < n; ++i) {
            length[i] = std::hypot(pts[i + 1].p.x - pts[i].p.x, pts[i + 1].p.y - pts[i].p.y);
            slope[i] = (pts[i + 1].p.z - pts[i].p.z) / std::max(length[i], 1e-6);
        }
        double s = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            FlatPoint& p = pts[i];
            const std::size_t before = i > 0 ? i - 1 : line.closed ? n - 2 : 0, after = i + 1 < n ? i : line.closed ? 0 : n - 2;
            double in = slope[before], out = slope[after];
            if (p.in.x * p.out.x + p.in.y * p.out.y > 0.9999) {  // なめらかな所は、前と後ろを続ける
                const double sum = length[before] + length[after];
                in = out = sum > 1e-9 ? (in * length[after] + out * length[before]) / sum : in;
            }
            p.in = unit({p.in.x, p.in.y, in});
            p.out = unit({p.out.x, p.out.y, out});
            if (i > 0) s += norm(p.p - pts[i - 1].p);
            p.s = s;
        }
    }
}

void add_sides(std::vector<FlatContour>& lines) {
    // v を、a から b への一番近い回し方で回す
    const auto carried = [](const Vec3& v, const Vec3& a, const Vec3& b) {
        const Vec3 axis = cross(a, b);
        const double c = dot(a, b);
        if (c < -0.999999) return v;  // 折り返し。横の向きはそのまま
        return v * c + cross(axis, v) + axis * (dot(axis, v) / (1.0 + c));
    };
    for (FlatContour& line : lines) {
        std::vector<FlatPoint>& pts = line.points;
        if (pts.empty()) continue;
        const auto middle = [](const FlatPoint& p) { return norm(p.in + p.out) > 1e-3 ? unit(p.in + p.out) : p.out; };
        // 線の初めの横の向き。平らな線では、いつも面の中になる
        Vec3 at = middle(pts[0]);
        Vec3 side = unit(cross(std::hypot(at.x, at.y) > 1e-4 ? Vec3{0, 0, 1} : Vec3{0, 1, 0}, at));
        pts[0].side = side;
        for (std::size_t i = 1; i < pts.size(); ++i) {
            const Vec3 next = middle(pts[i]);
            side = carried(carried(carried(side, at, pts[i - 1].out), pts[i - 1].out, pts[i].in), pts[i].in, next);
            side = unit(side - next * dot(side, next));
            pts[i].side = side;
            at = next;
        }
        if (!line.closed || pts.size() < 3 || !(pts.back().s > 0.0)) continue;
        // 1 周して戻ったときのずれを、線の全体に少しずつ振り分ける
        const Vec3 first = pts.front().side, face = cross(at, side);
        const double gap = std::atan2(dot(first, face), dot(first, side));
        for (FlatPoint& p : pts) {
            const Vec3 t = middle(p);
            const double a = gap * p.s / pts.back().s;
            p.side = p.side * std::cos(a) + cross(t, p.side) * std::sin(a);
        }
    }
}

}  // namespace stroke
