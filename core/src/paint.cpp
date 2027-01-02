// 塗りと飾りの面 (docs/s8-paint-marks-brush.md)。重なりをまとめる所と、三角形に分ける所は Clipper2 を使う
#include "stroke/paint.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <unordered_map>

#include "clipper2/clipper.engine.h"
#include "clipper2/clipper.offset.h"
#include "clipper2/clipper.triangulation.h"
#include "stroke/bezier.hpp"

namespace stroke {

namespace {

using Clipper2Lib::ClipType;
using Clipper2Lib::FillRule;
using Clipper2Lib::Path64;
using Clipper2Lib::Paths64;
using Clipper2Lib::Point64;

constexpr double kGrid = 1024.0;  // 整数の座標にするときの倍率
constexpr double kFar = 1.0e6;    // これより遠い点は、ここまで寄せる (px)

std::int64_t to_grid(double v) { return std::isfinite(v) ? std::llround(std::clamp(v, -kFar, kFar) * kGrid) : 0; }
Spot2 from_grid(const Point64& p) { return {static_cast<double>(p.x) / kGrid, static_cast<double>(p.y) / kGrid}; }
std::uint64_t key_of(const Point64& p) { return static_cast<std::uint64_t>(p.x) << 32 ^ static_cast<std::uint64_t>(p.y & 0xffffffff); }

Path64 grid_ring(const Ring& ring) {
    Path64 out;
    out.reserve(ring.size());
    for (const Spot2& p : ring) {
        const Point64 q(to_grid(p.x), to_grid(p.y));
        if (out.empty() || out.back() != q) out.push_back(q);
    }
    while (out.size() > 1 && out.front() == out.back()) out.pop_back();
    return out;
}

Paths64 combined(const Paths64& a, const Paths64* b, ClipType type, FillRule rule) {
    Clipper2Lib::Clipper64 clipper;
    clipper.PreserveCollinear(false);
    clipper.AddSubject(a);
    if (b) clipper.AddClip(*b);
    Paths64 out;
    clipper.Execute(type, rule, out);
    std::erase_if(out, [](const Path64& p) { return p.size() < 3; });
    return out;
}

// 三角形に分けられなかったときの代わり。点の高さごとに横に切って、台形にする。遅いが、重なりの無い輪なら必ず分けられる
void slice_up(const Paths64& rings, std::vector<std::array<Spot2, 3>>& out) {
    struct Edge {
        Spot2 top, bottom;
        double at(double y) const { return top.x + (bottom.x - top.x) * (y - top.y) / (bottom.y - top.y); }
    };
    std::vector<Edge> edges;
    std::vector<double> levels;
    for (const Path64& ring : rings) {
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const Spot2 a = from_grid(ring[i]), b = from_grid(ring[(i + 1) % ring.size()]);
            levels.push_back(a.y);
            if (a.y != b.y) edges.push_back(a.y < b.y ? Edge{a, b} : Edge{b, a});
        }
    }
    std::sort(levels.begin(), levels.end());
    levels.erase(std::unique(levels.begin(), levels.end()), levels.end());
    std::sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) { return a.top.y < b.top.y; });
    std::vector<const Edge*> live;
    std::size_t next = 0;
    for (std::size_t i = 0; i + 1 < levels.size(); ++i) {
        const double y0 = levels[i], y1 = levels[i + 1], middle = (y0 + y1) * 0.5;
        std::erase_if(live, [&](const Edge* e) { return e->bottom.y <= y0; });
        while (next < edges.size() && edges[next].top.y <= y0) live.push_back(&edges[next++]);
        std::sort(live.begin(), live.end(), [&](const Edge* a, const Edge* b) { return a->at(middle) < b->at(middle); });
        for (std::size_t k = 0; k + 1 < live.size(); k += 2) {
            const Spot2 a{live[k]->at(y0), y0}, b{live[k + 1]->at(y0), y0}, c{live[k + 1]->at(y1), y1}, d{live[k]->at(y1), y1};
            if (b.x > a.x) out.push_back({a, b, c});
            if (c.x > d.x) out.push_back({a, c, d});
        }
    }
}

// 重なりの無い輪から、輪の点と三角形を作る
Sheet sheet_of(const Paths64& rings) {
    Sheet out;
    if (rings.empty()) return out;
    std::unordered_map<std::uint64_t, std::uint32_t> numbers;
    for (const Path64& ring : rings) {
        out.rings.push_back(static_cast<std::uint32_t>(out.points.size()));
        for (const Point64& p : ring) {
            numbers.try_emplace(key_of(p), static_cast<std::uint32_t>(out.points.size()));
            out.points.push_back(from_grid(p));
        }
    }
    out.rings.push_back(static_cast<std::uint32_t>(out.points.size()));
    double wanted = 0.0, made = 0.0;
    for (const Path64& ring : rings) wanted += Clipper2Lib::Area(ring);
    Paths64 triangles;
    bool ok = Clipper2Lib::Triangulate(rings, triangles) == Clipper2Lib::TriangulateResult::success;
    if (ok) {
        out.triangles.reserve(triangles.size());
        for (const Path64& t : triangles) {
            if (t.size() != 3) continue;
            std::array<std::uint32_t, 3> corners{};
            for (std::size_t i = 0; i < 3 && ok; ++i) {
                const auto found = numbers.find(key_of(t[i]));
                ok = found != numbers.end();
                if (ok) corners[i] = found->second;
            }
            made += std::abs(Clipper2Lib::Area(t));
            out.triangles.push_back(corners);
        }
        ok = ok && std::abs(made - wanted) <= wanted * 1e-6 + 2.0 * kGrid;
    }
    if (!ok) {
        out.triangles.clear();
        std::vector<std::array<Spot2, 3>> parts;
        slice_up(rings, parts);
        for (const auto& t : parts) {
            const auto first = static_cast<std::uint32_t>(out.points.size());
            out.points.insert(out.points.end(), t.begin(), t.end());  // 輪に入っていない点。rings の最後の数より後ろに並ぶ
            out.triangles.push_back({first, first + 1, first + 2});
        }
    }
    return out;
}

Paths64 grid_rings(const std::vector<Ring>& rings) {
    Paths64 out;
    for (const Ring& r : rings) {
        Path64 p = grid_ring(r);
        if (p.size() >= 3) out.push_back(std::move(p));
    }
    return out;
}

bool inside(const Ring& ring, const Spot2& p) {
    bool in = false;
    for (std::size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
        const Spot2 &a = ring[i], &b = ring[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

struct Range {
    double low = 1e300, high = -1e300;
    void add(double v) {
        low = std::min(low, v);
        high = std::max(high, v);
    }
};

Vec3 crossed(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

// 線の from から to までの点
void add_stretch(const std::vector<FlatPoint>& pts, double from, double to, std::vector<Vec3>& out) {
    for (std::size_t i = 0; i < pts.size(); ++i) {
        if (i > 0 && pts[i - 1].s < from && pts[i].s > from) out.push_back(between(pts[i - 1], pts[i], from).p);
        if (pts[i].s >= from && pts[i].s <= to) out.push_back(pts[i].p);
        if (i > 0 && pts[i - 1].s < to && pts[i].s > to) {
            out.push_back(between(pts[i - 1], pts[i], to).p);
            break;
        }
    }
}

// 塗れる線か
bool fillable(const FlatContour& line) { return line.closed && line.points.size() >= 4 && line.points.back().s > 0.0; }

// 1 つのまとまりの塗り
void fill_letter(const std::vector<FlatContour>& lines, const std::vector<std::size_t>& ring_lines, const std::vector<std::vector<Stretch>>& seen, FillSync sync, std::vector<FillShape>& out) {
    FillShape shape;
    shape.letter = lines[ring_lines.front()].letter;
    // 面の向き。奥行きの無い線では、オブジェクトの x・y をそのまま使う
    double low = 1e30, high = -1e30;
    Vec3 normal;
    for (const std::size_t i : ring_lines) {
        const auto& pts = lines[i].points;
        for (std::size_t k = 0; k + 1 < pts.size(); ++k) {
            low = std::min(low, pts[k].p.z);
            high = std::max(high, pts[k].p.z);
            normal = normal + crossed(pts[k].p - pts[0].p, pts[k + 1].p - pts[0].p);
        }
    }
    const bool deep = high - low > 1e-4;
    shape.level = low;
    if (deep && norm(normal) > 1e-6) {
        normal = unit(normal);
        if (normal.z < 0.0) normal = normal * -1.0;
        const Vec3 x = std::abs(normal.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 0, -1};
        shape.u = unit(x - normal * dot(x, normal));
        shape.v = crossed(normal, shape.u);
    }
    const auto flat = [&](const Vec3& p) { return deep ? Spot2{dot(p, shape.u), dot(p, shape.v)} : Spot2{p.x, p.y}; };

    std::vector<Ring> whole, part;
    double length = 0.0, shown = 0.0;
    bool full = true;
    for (const std::size_t i : ring_lines) {
        const auto& pts = lines[i].points;
        Ring ring;
        for (std::size_t k = 0; k + 1 < pts.size(); ++k) ring.push_back(flat(pts[k].p));
        whole.push_back(std::move(ring));
        double own = 0.0;
        for (const Stretch& s : seen[i]) own += s.to - s.from;
        length += pts.back().s;
        shown += own;
        full = full && own >= pts.back().s * (1.0 - 1e-6);
    }
    if (sync != FillSync::Always && !(shown > 0.0)) return;
    if (sync == FillSync::Fade) shape.fade = std::clamp(shown / length, 0.0, 1.0);
    const bool even_odd = lines[ring_lines.front()].even_odd;
    std::vector<std::vector<Vec3>> traces;
    if (sync == FillSync::WithLine && !full) {
        for (std::size_t r = 0; r < ring_lines.size(); ++r) {
            int depth = 0;  // ほかの輪のいくつに囲まれているか。奇数なら穴で、穴は線が見えていなくても、いつも抜く
            for (std::size_t o = 0; o < whole.size(); ++o) depth += o != r && inside(whole[o], whole[r].front()) ? 1 : 0;
            if (depth % 2 != 0) continue;
            std::vector<Vec3> trace;
            for (const Stretch& s : seen[ring_lines[r]]) add_stretch(lines[ring_lines[r]].points, s.from, s.to, trace);
            Ring ring;
            for (const Vec3& p : trace) ring.push_back(flat(p));
            part.push_back(std::move(ring));
            traces.push_back(std::move(trace));
        }
        shape.sheet = make_sheet(whole, even_odd, &part);
    } else {
        shape.sheet = make_sheet(whole, even_odd);
    }
    if (shape.sheet.empty()) return;
    if (deep) {
        // 立体の場所へ戻す。元の点はそのまま、交わってできた点は、一番近い区間から
        struct Edge {
            Spot2 a, b;
            Vec3 pa, pb;
        };
        std::unordered_map<std::uint64_t, Vec3> known;
        std::vector<Edge> edges;
        const auto add = [&](const Vec3& a, const Vec3& b) {
            const Spot2 p = flat(a);
            known.try_emplace(key_of(Point64(to_grid(p.x), to_grid(p.y))), a);
            edges.push_back({p, flat(b), a, b});
        };
        for (const std::size_t i : ring_lines) {
            for (std::size_t k = 0; k + 1 < lines[i].points.size(); ++k) add(lines[i].points[k].p, lines[i].points[k + 1].p);
        }
        for (const auto& t : traces) {
            for (std::size_t k = 0; k < t.size(); ++k) add(t[k], t[(k + 1) % t.size()]);
        }
        Range away;
        const Vec3 origin = lines[ring_lines.front()].points.front().p;
        for (const Spot2& p : shape.sheet.points) {
            Vec3 place;
            if (const auto it = known.find(key_of(Point64(to_grid(p.x), to_grid(p.y)))); it != known.end()) {
                place = it->second;
            } else {
                double best = 1e300;
                for (const Edge& e : edges) {
                    const double dx = e.b.x - e.a.x, dy = e.b.y - e.a.y, n = dx * dx + dy * dy;
                    const double t = n > 0.0 ? std::clamp(((p.x - e.a.x) * dx + (p.y - e.a.y) * dy) / n, 0.0, 1.0) : 0.0;
                    const double d = std::hypot(p.x - e.a.x - dx * t, p.y - e.a.y - dy * t);
                    if (d >= best) continue;
                    best = d;
                    place = e.pa + (e.pb - e.pa) * t;
                }
            }
            shape.places.push_back(place);
            away.add(dot(place - origin, normal));
        }
        shape.flat = away.high - away.low < 0.05;
    }
    out.push_back(std::move(shape));
}

Ring polygon(int sides, double radius, double turn) {
    Ring out;
    for (int i = 0; i < sides; ++i) {
        const double a = turn + 2.0 * std::numbers::pi * i / sides;
        out.push_back({std::cos(a) * radius, std::sin(a) * radius});
    }
    return out;
}

// 点から輪までの、一番近い長さ
double away_from(const Sheet& s, const Spot2& p) {
    double best = 1e300;
    for (std::size_t r = 0; r + 1 < s.rings.size(); ++r) {
        for (std::uint32_t i = s.rings[r]; i < s.rings[r + 1]; ++i) {
            const Spot2 &a = s.points[i], &b = s.points[i + 1 < s.rings[r + 1] ? i + 1 : s.rings[r]];
            const double dx = b.x - a.x, dy = b.y - a.y, n = dx * dx + dy * dy, t = n > 0.0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / n, 0.0, 1.0) : 0.0;
            best = std::min(best, std::hypot(p.x - a.x - dx * t, p.y - a.y - dy * t));
        }
    }
    return best;
}

// 面の一番奥が、縁からどれだけ離れているか (だいたい)
double deepest(const Sheet& s) {
    double most = 0.0;
    for (const auto& t : s.triangles) {
        const Spot2 &a = s.points[t[0]], &b = s.points[t[1]], &c = s.points[t[2]];
        for (const Spot2 p : {Spot2{(a.x + b.x + c.x) / 3.0, (a.y + b.y + c.y) / 3.0}, Spot2{(a.x + b.x) * 0.5, (a.y + b.y) * 0.5}, Spot2{(b.x + c.x) * 0.5, (b.y + c.y) * 0.5},
                              Spot2{(c.x + a.x) * 0.5, (c.y + a.y) * 0.5}}) {
            most = std::max(most, away_from(s, p));
        }
    }
    return most;
}

Sheet svg_sheet(const SvgLines& svg, double size, double tolerance) {
    std::map<int, std::vector<FlatContour>> letters;
    for (FlatContour& c : flatten(scaled(svg.path, size), tolerance, 0.0)) letters[c.letter].push_back(std::move(c));
    Paths64 all;
    for (const auto& [letter, lines] : letters) {
        const SvgPaint paint = static_cast<std::size_t>(letter) < svg.paints.size() ? svg.paints[static_cast<std::size_t>(letter)] : SvgPaint{true, 0.0};
        Paths64 filled;
        Clipper2Lib::ClipperOffset edges(2.0, tolerance * kGrid);
        for (const FlatContour& c : lines) {
            Ring ring;
            for (const FlatPoint& p : c.points) ring.push_back({p.p.x, p.p.y});
            const Path64 path = grid_ring(ring);
            if (paint.filled && path.size() >= 3) filled.push_back(path);
            if (paint.line > 0.0) edges.AddPath(path, Clipper2Lib::JoinType::Round, c.closed ? Clipper2Lib::EndType::Joined : Clipper2Lib::EndType::Round);
        }
        filled = combined(filled, nullptr, ClipType::Union, lines.front().even_odd ? FillRule::EvenOdd : FillRule::NonZero);
        if (paint.line > 0.0) {
            Paths64 wide;
            edges.Execute(paint.line * size * 0.5 * kGrid, wide);
            filled.insert(filled.end(), wide.begin(), wide.end());
        }
        all.insert(all.end(), filled.begin(), filled.end());
    }
    return sheet_of(combined(all, nullptr, ClipType::Union, FillRule::NonZero));
}

Mark make_mark(MarkKind kind, const MarkLook& look, double half, double tolerance) {
    Mark m;
    const double size = half * 2.0 * std::max(look.size, 0.0), h = size * 0.5, w = half * 2.0;
    if (kind == MarkKind::None || !(size > 1e-3) || !std::isfinite(size)) return m;
    std::vector<Ring> rings;
    double extent = h, cut = h * 0.8, under = 0.0;
    switch (kind) {
        // 矢印は、線の終わりから先へ伸びる。つなぎ目は、線を少し伸ばして矢印の下に隠す
        case MarkKind::Arrow:
            rings = {{{size, 0}, {0, h}, {0, -h}}};
            under = std::clamp((size - w) * 0.5, std::min(1.0, h), w * 0.5);
            break;
        case MarkKind::OpenArrow: {
            // 線と同じ太さの「→」。「く」の字の先の角から縁に沿って、太さ / sin(角の半分) だけ戻った所が内側の角
            const double slant = std::hypot(size, h), sine = h / slant, cosine = size / slant, t = std::min(w, h * cosine * 0.9), inner = t / sine;
            const double stem = std::max(size + inner - w, size * 0.9), thick = std::min(w * 0.5, h);  // 軸の先は、「く」の字の中で終わる
            rings = {{{size, 0}, {0, h}, {t * sine, h + t * cosine}, {size + inner, 0}, {t * sine, -h - t * cosine}, {0, -h}},
                     {{0, -thick}, {0, thick}, {stem, thick}, {stem, -thick}}};  // 輪の向きを「く」の字とそろえる (逆だと、重なりが抜ける)
            under = std::clamp((size - w) * 0.5, std::min(1.0, h), w * 0.5);
            break;
        }
        case MarkKind::Circle: {
            const int sides = std::clamp(static_cast<int>(std::ceil(std::numbers::pi / std::acos(std::clamp(1.0 - tolerance * 0.25 / h, 0.0, 0.999999)))), 12, 720);
            rings = {polygon(sides, h, 0.0)};
            break;
        }
        case MarkKind::Square: rings = {{{h, h}, {-h, h}, {-h, -h}, {h, -h}}}; break;
        case MarkKind::Diamond: {
            const double d = h * std::numbers::sqrt2;
            rings = {polygon(4, d, 0.0)};
            extent = d;
            cut = d * 0.55;
            break;
        }
        case MarkKind::Bar: {
            const double t = std::min(w, size) * 0.5;
            rings = {{{t, h}, {-t, h}, {-t, -h}, {t, -h}}};
            extent = t;
            cut = 0.0;
            break;
        }
        case MarkKind::Svg:
            if (!look.svg || look.svg->path.empty()) return m;
            cut = 0.0;
            break;
        case MarkKind::None: return m;
    }
    if (under > 0.0) cut = 0.0;
    if (!look.along || look.angle != 0.0) cut = 0.0;  // 向きを変えた飾りでは、線がどこまで隠れるか分からない
    m.sheet = kind == MarkKind::Svg ? svg_sheet(*look.svg, size, tolerance) : make_sheet(rings, false);
    const double c = std::cos(look.angle), s = std::sin(look.angle);
    for (Spot2& p : m.sheet.points) {
        p = {p.x * c - p.y * s, p.x * s + p.y * c};
        m.reach = std::max(m.reach, std::hypot(p.x, p.y));
    }
    if (m.sheet.empty()) return m;
    m.turns = look.along;
    m.fit = {true, extent, cut, under, under > 0.0 ? w * 0.5 : 0.0, look.along, look.angle};
    m.core = deepest(m.sheet);
    return m;
}

}  // namespace

Sheet make_sheet(const std::vector<Ring>& rings, bool even_odd, const std::vector<Ring>* within) {
    Paths64 merged = combined(grid_rings(rings), nullptr, ClipType::Union, even_odd ? FillRule::EvenOdd : FillRule::NonZero);
    if (within) {
        // 一筆書きの途中では、輪の向きがどちらもありえるので、囲んだ所を全部とる
        const Paths64 area = combined(grid_rings(*within), nullptr, ClipType::Union, FillRule::NonZero);
        merged = combined(merged, &area, ClipType::Intersection, FillRule::NonZero);
    }
    return sheet_of(merged);
}

Vec3 FillShape::place(std::size_t i) const { return places.empty() ? Vec3{sheet.points[i].x, sheet.points[i].y, level} : places[i]; }

std::vector<FillShape> fill_shapes(const std::vector<FlatContour>& lines, const Layout& layout, FillSync sync) {
    std::vector<FillShape> out;
    std::vector<int> order;
    std::map<int, std::vector<std::size_t>> letters;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const FlatContour& line = lines[i];
        if (!fillable(line)) continue;
        auto& own = letters[line.letter];
        if (own.empty()) order.push_back(line.letter);
        own.push_back(i);
    }
    if (order.empty()) return out;
    const auto seen = sync == FillSync::Always ? std::vector<std::vector<Stretch>>(lines.size()) : visible_stretches(lines, layout);
    for (const int letter : order) fill_letter(lines, letters[letter], seen, sync, out);
    return out;
}

void fade_fills(std::vector<FillShape>& fills, const std::vector<FlatContour>& lines, const Layout& layout) {
    const auto seen = visible_stretches(lines, layout);
    std::map<int, std::pair<double, double>> shares;  // 見えている長さと、全部の長さ
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (!fillable(lines[i])) continue;
        auto& [shown, length] = shares[lines[i].letter];
        for (const Stretch& s : seen[i]) shown += s.to - s.from;
        length += lines[i].points.back().s;
    }
    for (FillShape& f : fills) {
        const auto& [shown, length] = shares[f.letter];
        f.fade = length > 0.0 ? std::clamp(shown / length, 0.0, 1.0) : 0.0;
    }
}

Marks make_marks(const MarkLook& look, double half, double tolerance) {
    return {make_mark(look.start, look, half, tolerance), make_mark(look.end, look, half, tolerance)};
}

}  // namespace stroke
