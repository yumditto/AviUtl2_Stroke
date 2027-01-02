#include "drawing.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <optional>
#include <span>

#include "log.hpp"
#include "shader_code.hpp"
#include "stroke/bezier.hpp"
#include "stroke/deform.hpp"
#include "stroke/share_work.hpp"

namespace stroke::host {

namespace {

double widest_point(const Path& path) {
    float widest = 1.0f;
    for (const Contour& c : path) {
        for (const PathPoint& p : c.points) widest = std::max(widest, p.width);
    }
    return widest;
}
double widest_point(const std::vector<FlatContour>& lines) {
    double widest = 0;
    for (const FlatContour& line : lines) {
        for (const FlatPoint& p : line.points) widest = std::max(widest, p.width);
    }
    return widest;
}

// 折れ線は、形か細かさが変わったときだけ作り直す。太さを動かしても、2 倍か半分になるまでは同じものを使う。
// reach = 線の芯から、描く所までの距離 (px。点ごとの太さは入れない)
double rounded_reach(const Path& path, double reach) { return std::exp2(std::ceil(std::log2(std::max(reach * widest_point(path), 1.0)))); }
const std::vector<FlatContour>& flat_lines(LineCache& cache, const Path& path, double tolerance, double reach, const Look& look) {
    const LineKey key{tolerance, rounded_reach(path, reach), look.ribbon, look.deform};
    if (!cache.valid || !(cache.key == key) || !same_path(cache.path, path)) {
        cache.valid = cache.moved_valid = false;
        cache.shifted.clear();
        cache.lines = flatten(path, key.tolerance, key.radius, key.ribbon);
        if (key.deform.any()) cache.lines = deform_lines(cache.lines, key.deform, key.tolerance, key.radius);
        if (key.ribbon.solid) add_sides(cache.lines);
        cache.key = key;
        cache.path = path;
        cache.valid = true;
        ++cache.version;
    }
    return cache.lines;
}

// 線全体を外側へ shift だけずらしたもの (フィルタ効果の「位置」)。lines は flat_lines() の返したもの
const std::vector<FlatContour>& moved_lines(LineCache& cache, const std::vector<FlatContour>& lines, const Look& look, double shift, double tolerance) {
    if (shift == 0.0) return lines;
    const MoveKey key{shift, look.style.join, look.style.miter_limit, tolerance, look.style.pen == Pen::Round ? look.half : 0.0, 0.0, {}};
    if (!cache.moved_valid || !(cache.move == key)) {
        cache.moved_valid = false;
        const ParallelLines parallel(lines, key.join, key.miter_limit, tolerance);
        // 平たいペンは、向きで太さが変わるので、すき間に合わせて細くすることができない
        cache.moved = key.half > 0.0 ? parallel.hug(shift, key.half) : parallel.at(shift);
        cache.move = key;
        cache.moved_valid = true;
        ++cache.version;
    }
    return cache.moved;
}

// 線の端に付けるもの。layout = 飾りの分だけ線を短くしたもの
struct Ends {
    Marks marks;
    Layout layout;
    const Marks* get() const { return marks.start.fit.on || marks.end.fit.on ? &marks : nullptr; }
    double reach() const { return std::max(marks.start.reach, marks.end.reach); }
};
Ends ends_of(const Look& look, const SvgLines* svg, double half, double tolerance) {
    Ends e{{}, look.layout};
    if (!look.mark.any()) return e;
    MarkLook mark = look.mark;
    mark.svg = svg;
    e.marks = make_marks(mark, half, tolerance);
    e.layout.start_mark = e.marks.start.fit;
    e.layout.end_mark = e.marks.end.fit;
    return e;
}

// 塗りの形。lines は moved_lines() の返したもの
std::span<const FillShape> fills_of(LineCache& cache, const std::vector<FlatContour>& lines, const Look& look) {
    if (!look.painted) return {};
    FillCache& f = cache.fills;
    const FillSync shape = look.sync == FillSync::WithLine ? FillSync::WithLine : FillSync::Always;  // 「だんだん濃くなる」は、濃さだけを変える
    const bool moves = shape == FillSync::WithLine;
    if (!f.valid || f.lines != cache.version || f.sync != shape || (moves && !(f.trim == look.layout.trim && f.order == look.layout.order))) {
        f.valid = false;
        f.shapes = fill_shapes(lines, look.layout, shape);
        f.lines = cache.version;
        f.sync = shape;
        f.trim = look.layout.trim;
        f.order = look.layout.order;
        f.valid = true;
    }
    if (look.sync == FillSync::Fade) fade_fills(f.shapes, lines, look.layout);
    else if (!moves) for (FillShape& s : f.shapes) s.fade = 1.0;
    return f.shapes;
}

// 部品が、線のまわり reach より外へどれだけはみ出すか (とがった角と四角い端)
double overhang(const Bounds& area, const Bounds& mesh) {
    return std::max({area.left - mesh.left, area.top - mesh.top, mesh.right - area.right, mesh.bottom - area.bottom, 0.0f});
}

render::Copy gpu_copy(const CopyPlace& p) {
    render::Copy c;
    const double cosine = std::cos(p.angle) * p.scale, sine = std::sin(p.angle) * p.scale;
    c.turn[0] = c.turn[3] = static_cast<float>(cosine);
    c.turn[1] = static_cast<float>(-sine);
    c.turn[2] = static_cast<float>(sine);
    c.move[0] = static_cast<float>(p.x);
    c.move[1] = static_cast<float>(p.y);
    c.opacity = static_cast<float>(p.opacity);
    c.width = static_cast<float>(p.width);
    c.scale = static_cast<float>(p.scale);
    c.hue = static_cast<float>(p.hue / 360.0);
    return c;
}

// コピーごとに違う線。「時間」「平行」「トリム」「変形」があるときに使う
class CopyLines {
public:
    // 項目の値は、本体に聞くことがあるので、ここで順番に読む
    CopyLines(LineCache& cache, const LineInput& line, const LookItems& items, const Look& look, PastValues& past, const std::vector<CopyPlace>& places,
              const std::vector<FlatContour>& flat, const std::vector<FlatContour>& lines, double fine)
        : cache_(cache), line_(line), places_(places), lines_(lines), fine_(fine), now_(line.sources ? source_values(past.now(), *line.sources) : SourceValues{}), work_(places.size()) {
        const float offset = items.color_offset(past.now());
        reach_ = 0.0;
        for (const CopyPlace& p : places) reach_ = std::max(reach_, look.half * look.wide * p.width + std::abs(p.parallel));
        reach_ = rounded_reach(line.path, reach_ + std::abs(line.shift));
        for (std::size_t i = 0; i < places.size(); ++i) {
            const CopyPlace& p = places[i];
            const Values v = past.at(p.time);
            Work& w = work_[i];
            w.look = p.time != 0.0 ? items.read(v) : look;
            w.look.layout.trim.offset += p.trim;
            if (p.deform != 1.0 || p.wave != 0.0) w.look.deform = w.look.deform.scaled(p.deform, p.wave);
            w.look.half *= p.width;
            w.look.style.width *= static_cast<float>(p.width);
            w.look.layout.brush.width *= p.width;
            w.look.layout.brush.length *= p.width;
            w.look.layout.brush.pitch *= p.width;
            w.source = p.time != 0.0 && line.sources ? source_values(v, *line.sources) : now_;
            w.same = w.source == now_ && w.look.ribbon == look.ribbon;
            w.bent = !(w.look.deform == look.deform);
            w.shift = p.time != 0.0 ? items.color_offset(v) - offset : 0.0f;
        }
        // 「平行」や「変形」の線は、形とずらす量が前と同じなら作り直さない (トリムや色だけを動かすとき)
        cache.shifted.resize(places.size());
        for (std::size_t i = 0; i < places.size(); ++i) {
            const double by = places[i].parallel;
            ShiftedLines& s = cache.shifted[i];
            const bool bent = work_[i].bent;
            const MoveKey key{by + line.shift, look.style.join, look.style.miter_limit, fine, 0.0, bent ? reach_ : 0.0, bent ? work_[i].look.deform : Deform{}};
            if (!work_[i].same || (by == 0.0 && !bent)) s = {};
            else if (!s.valid || !(s.key == key)) s = {false, key, {}};
            else continue;
            if (work_[i].same && !bent && by != 0.0 && !parallel_) parallel_.emplace(flat, look.style.join, look.style.miter_limit, fine);
        }
    }

    const Look& look(std::size_t i) const { return work_[i].look; }
    float color_shift(std::size_t i) const { return work_[i].shift; }

    // i 番目のコピーの線。作ったものは room に入れる。i が違えば、いくつかのスレッドから同時に呼べる
    const std::vector<FlatContour>& at(std::size_t i, std::vector<FlatContour>& room) {
        const CopyPlace& p = places_[i];
        const Work& w = work_[i];
        const Look& own = w.look;
        if (!w.same) {
            const Path path = w.source == now_ ? line_.path : source_line(w.source);
            make(room, path, (own.half * own.wide + std::abs(p.parallel)) * widest_point(path), own, p.parallel);
            return room;
        }
        if (p.parallel == 0.0 && !w.bent) return lines_;
        ShiftedLines& s = cache_.shifted[i];
        if (!s.valid && w.bent) {
            make(s.lines, line_.path, reach_, own, p.parallel);
        } else if (!s.valid) {
            s.lines = parallel_->at(s.key.shift, true);
            if (own.ribbon.solid) add_sides(s.lines);
        }
        s.valid = true;
        return s.lines;
    }

private:
    void make(std::vector<FlatContour>& out, const Path& path, double radius, const Look& own, double parallel) const {
        out = flatten(path, fine_, radius, own.ribbon);
        if (own.deform.any()) out = deform_lines(out, own.deform, fine_, radius);
        if (parallel != 0.0 || line_.shift != 0.0) {
            // 「位置」だけのときは、元の線と同じく、重なりをまとめない
            out = ParallelLines(out, own.style.join, own.style.miter_limit, fine_).at(parallel + line_.shift, parallel != 0.0);
        }
        if (own.ribbon.solid) add_sides(out);
    }

    struct Work {
        Look look;
        SourceValues source;
        bool same = true;   // 線の元が今と同じ
        bool bent = false;  // 変形が今と違う
        float shift = 0;   // 色の位置のずれ
    };
    LineCache& cache_;
    const LineInput& line_;
    const std::vector<CopyPlace>& places_;
    const std::vector<FlatContour>& lines_;
    double fine_, reach_ = 0;
    SourceValues now_;
    std::vector<Work> work_;
    std::optional<ParallelLines> parallel_;
};

bool differs_by_copy(const CopyPlace& p, const Look& look) {
    return p.parallel != 0.0 || p.trim != 0.0 || p.time != 0.0 || (look.deform.any() && p.deform != 1.0) || (look.deform.wave != 0.0 && p.wave != 0.0);
}

Bounds joined(const Bounds& a, const Bounds& b) {
    return {std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom)};
}

}  // namespace

void compose(Drawing& d, LineCache& cache, const LineInput& line, const LookItems& items, const Look& look, PastValues& past, double tolerance) {
    const Repeater repeater = items.repeat.repeater(past.now());
    d.copies.clear();
    d.separate = d.in_space = false;
    d.painted = look.painted;
    d.bounds = {};
    d.style = look.style;
    const std::vector<CopyPlace> places = place_copies(repeater);
    if (places.size() == 1) {
        const std::vector<FlatContour>& lines =
            moved_lines(cache, flat_lines(cache, line.path, tolerance, look.half * look.wide + std::abs(line.shift), look), look, line.shift, tolerance);
        const Ends ends = ends_of(look, line.mark, look.half, tolerance);
        d.mesh = build_mesh(lay_out(lines, ends.layout, look.half, tolerance), look.style, tolerance, {fills_of(cache, lines, look), ends.get()});
        // 画像の範囲は、トリムする前の線の全体。トリムを動かしても、後ろに付けた効果の基準 (画像の中心と大きさ) が揺れない
        d.area = d.bounds = line_bounds(lines, std::max(look.half * look.wide * widest_point(lines), 0.5));
        if (ends.get()) d.bounds = joined(d.area, line_bounds(lines, ends.reach()));
        if (!d.mesh.pieces.empty()) {  // とがった角と四角い端は、はみ出すことがある
            d.bounds = joined(d.bounds, d.mesh.bounds);
        }
        return;
    }

    d.style.loose = std::clamp(static_cast<float>(places.size()) / 8.0f, 1.0f, StrokeStyle::kMostLoose);
    double scale = 1, width = 1, shift = 0;
    for (const CopyPlace& p : places) {
        d.copies.push_back(gpu_copy(p));
        scale = std::max(scale, p.scale);
        width = std::max(width, p.width);
        shift = std::max(shift, std::abs(p.parallel));
        d.separate = d.separate || differs_by_copy(p, look);
    }
    // 粒の長さは端の丸みを入れて数えるので、太さが変わると芯の長さも変わる
    d.separate = d.separate || ((look.layout.dash.mode != DashMode::None || look.mark.any()) && repeater.width != 1.0);
    const double fine = tolerance / std::min(scale, 16.0);  // 大きくするコピーでも、曲線がカクカクしないように
    const std::vector<FlatContour>& flat = flat_lines(cache, line.path, fine, look.half * look.wide * width + shift + std::abs(line.shift), look);
    const std::vector<FlatContour>& lines = moved_lines(cache, flat, look, line.shift, fine);
    d.area = line_bounds(lines, std::max(look.half * look.wide * widest_point(lines), 0.5));
    bool any = false;
    if (!d.separate) {
        d.style.spread = static_cast<float>(width);
        const Ends ends = ends_of(look, line.mark, look.half, fine);
        d.mesh = build_mesh(lay_out(lines, ends.layout, look.half, fine), d.style, fine, {fills_of(cache, lines, look), ends.get()});
        const Hull hull(lines);
        double reach = std::max({look.half * look.wide * widest_point(lines), 0.5, ends.reach()});
        if (!d.mesh.pieces.empty()) reach += overhang(line_bounds(lines, reach), d.mesh.bounds);
        for (const CopyPlace& p : places) hull.add_to(d.bounds, any, reach * std::max(p.width, 0.0), p);
        return;
    }

    CopyLines own(cache, line, items, look, past, places, flat, lines, fine);
    for (std::size_t i = 0; i < places.size(); ++i) {
        d.copies[i].width = 1;
        d.copies[i].shift = own.color_shift(i);
    }
    // 形を作る。コピーどうしは関係しないので、手分けする
    const Hull whole(lines);
    struct Area {
        Bounds bounds;
        bool any = false;
    };
    std::vector<Area> areas(places.size());
    std::vector<StrokeMesh> meshes(places.size());
    const std::size_t workers = worker_count(places.size());
    share_work(places.size(), workers, [&](std::size_t i) {
        const CopyPlace& p = places[i];
        const Look& by = own.look(i);
        std::vector<FlatContour> room;
        const std::vector<FlatContour>& own_line = own.at(i, room);
        StrokeStyle style = by.style;
        style.loose = d.style.loose;
        const Ends ends = ends_of(by, line.mark, by.half, fine);
        std::vector<FillShape> fills;
        if (by.painted) fills = fill_shapes(own_line, by.layout, by.sync);
        meshes[i] = build_mesh(lay_out(own_line, ends.layout, by.half, fine), style, fine, {fills, ends.get()});
        const double reach = std::max({by.half * by.wide * widest_point(own_line), 0.5, ends.reach()});
        const double over = meshes[i].pieces.empty() ? 0.0 : overhang(line_bounds(own_line, reach), meshes[i].bounds);
        if (&own_line == &lines) whole.add_to(areas[i].bounds, areas[i].any, reach + over, p);
        else Hull(own_line).add_to(areas[i].bounds, areas[i].any, reach + over, p);
    });
    merge_meshes(d.mesh, meshes, workers, look.style.front_first());
    for (const Area& a : areas) {
        if (!a.any) continue;
        d.bounds = any ? joined(d.bounds, a.bounds) : a.bounds;
        any = true;
    }
}

namespace {

// 線が、画面でどれだけ大きく写るか (いちばんカメラに近い所。1 = 1px が 1px)
double magnification(const Path& path, const Deform& deform, const std::vector<Move3>& moves, const View& view) {
    std::vector<Vec3> points;  // 曲線は、点とハンドルを囲む形の外へ出ない
    if (deform.any()) {  // 変形した線は、粗い折れ線で見積もる
        for (const FlatContour& c : deform_lines(flatten(path, 2.0, 0.0), deform, 2.0, 0.0)) {
            for (const FlatPoint& p : c.points) points.push_back(p.p);
        }
    } else for (const Contour& c : path) {
        for (const PathPoint& p : c.points) {
            for (const Vec3& q : {position(p), position(p) + in_handle(p), position(p) + out_handle(p)}) points.push_back(q);
        }
    }
    if (points.empty()) return 1.0;
    if (points.size() * moves.size() > 40000) {  // 多いときは、全部が入る箱の角だけで、大きめに見積もる
        Vec3 low = points[0], high = low;
        for (const Vec3& q : points) {
            low = {std::min(low.x, q.x), std::min(low.y, q.y), std::min(low.z, q.z)};
            high = {std::max(high.x, q.x), std::max(high.y, q.y), std::max(high.z, q.z)};
        }
        points.clear();
        for (int i = 0; i < 8; ++i) points.push_back({i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z});
    }
    double most = 0.0;
    for (const Move3& m : moves) {
        const View v = view.moved(m);
        double closest = 1e30;
        for (const Vec3& q : points) closest = std::min(closest, v.w.at(q));
        most = std::max(most, v.zoom / std::max(closest, view.near_w));
    }
    return most;
}

// 線の全部が入る、画面での範囲 (トリムする前)
void add_space_bounds(Bounds& area, bool& any, const std::vector<FlatContour>& lines, const View& view, double reach) {
    for (const FlatContour& line : lines) {
        for (const FlatPoint& p : line.points) {
            const double w = std::max(view.w.at(p.p), view.near_w), x = view.x.at(p.p) / w, y = view.y.at(p.p) / w, r = std::max(reach * p.width * view.zoom / w, 0.5);
            const Bounds b{static_cast<float>(x - r), static_cast<float>(y - r), static_cast<float>(x + r), static_cast<float>(y + r)};
            area = any ? joined(area, b) : b;
            any = true;
        }
    }
}

// コピーも入れた線の全部が入る球
struct Ball {
    Vec3 center;
    double radius = 0;
};
Ball ball_around(const std::vector<FlatContour>& lines, const std::vector<Move3>& moves, double beyond) {
    Vec3 low{1e30, 1e30, 1e30}, high{-1e30, -1e30, -1e30};
    const auto each = [&](const auto& visit) {
        for (const Move3& m : moves) {
            for (const FlatContour& line : lines) {
                for (const FlatPoint& p : line.points) visit(m.at(p.p));
            }
        }
    };
    each([&](const Vec3& p) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    });
    if (low.x > high.x) return {};
    Ball b{(low + high) * 0.5};
    each([&](const Vec3& p) { b.radius = std::max(b.radius, norm(p - b.center)); });
    b.radius += beyond;
    return b;
}

double total_length(const std::vector<FlatContour>& lines) {
    double sum = 0.0;
    for (const FlatContour& line : lines) sum += line.points.empty() ? 0.0 : line.points.back().s;
    return sum;
}

constexpr double kMostSections = 12000;  // 半透明のコピーを並べ替える、まとまりの数の目安
constexpr double kMostPlaced = 200000;   // 画像ブラシで「並べる」画像の、全部のコピーを合わせた数の上限
constexpr double kLeastSection = 24;     // まとまりの、一番短い長さ (画面の px)

}  // namespace

bool needs_space(const Path& line, const LookItems& items, const Look& look, const Values& v) {
    if (look.deform.leaves_plane()) return true;
    if (look.facing != Facing::Plane || look.fade_near > 0.0 || look.fade_far > 0.0) return true;
    const Repeater r = items.repeat.repeater(v);
    if (r.count > 1 && (r.z != 0.0 || r.rotation_x != 0.0 || r.rotation_y != 0.0)) return true;
    return std::any_of(line.begin(), line.end(), [](const Contour& c) {
        return std::any_of(c.points.begin(), c.points.end(), [](const PathPoint& p) { return p.z != 0.0f || p.iz != 0.0f || p.oz != 0.0f; });
    });
}

void compose_space(Drawing& d, LineCache& cache, const LineInput& line, const LookItems& items, const Look& look, const Gradient& gradient, PastValues& past, double tolerance,
                   const View& view, const Bounds* screen) {
    const auto start = std::chrono::steady_clock::now();
    const Values now = past.now();
    const std::vector<CopyPlace> places = place_copies(items.repeat.repeater(now));
    d.mesh.nodes.clear();
    d.mesh.pieces.clear();
    d.copies.clear();
    d.separate = true;
    d.in_space = true;
    d.painted = look.painted;
    d.bounds = {};
    d.style = look.style;
    std::vector<Move3> moves;
    double width = 1, shift = 0;
    bool varied = false, clear = now(items.opacity_item) >= 100.0;
    for (const CopyPlace& p : places) {
        moves.push_back(copy_move(p));
        d.copies.push_back(gpu_copy(p));
        width = std::max(width, p.width);
        shift = std::max(shift, std::abs(p.parallel));
        varied = varied || differs_by_copy(p, look);
        clear = clear && p.opacity >= 1.0;
    }
    const auto solid = [](const Gradient& g) { return std::all_of(g.stops.begin(), g.stops.begin() + g.count, [](const ColorStop& s) { return s.a == 255; }); };
    clear = clear && solid(gradient) && !look.style.brush;  // 画像のどこが透けているかは分からない
    if (look.painted) clear = clear && solid(items.paint_gradient()) && now(items.paint.opacity_item) >= 100.0 && look.sync != FillSync::Fade;
    const bool fades = look.fade_near > 0.0 || look.fade_far > 0.0;
    // 近づいて大きく写る所でも、曲線がカクカクしないように。少し動いただけで作り直さないように、約 1.2 倍ごとにする
    const double fine = tolerance / std::exp2(std::clamp(std::ceil(std::log2(std::max(magnification(line.path, look.deform, moves, view), 1e-6)) * 4.0) / 4.0, 0.0, 4.0));
    const std::vector<FlatContour>& flat = flat_lines(cache, line.path, fine, look.half * look.wide * width + shift + std::abs(line.shift), look);
    const std::vector<FlatContour>& lines = moved_lines(cache, flat, look, line.shift, fine);
    d.area = line_bounds(lines, std::max(look.half * look.wide * widest_point(lines), 0.5));

    // 色の位置を決める向き。奥行きは、コピーを動かした後の場所の、手前の端から奥の端まで
    const auto basis = static_cast<Basis>(items.color_basis_item.value);
    const ColorAxis axis = basis == Basis::ScreenX ? ColorAxis::X : basis == Basis::ScreenY ? ColorAxis::Y : basis == Basis::Depth ? ColorAxis::Depth : ColorAxis::None;
    double front = 1e30, back = -1e30;
    if (axis == ColorAxis::Depth) {
        for (const Move3& m : moves) {
            for (const FlatContour& c : lines) {
                for (const FlatPoint& p : c.points) {
                    const double z = m.z.at(p.p);
                    front = std::min(front, z);
                    back = std::max(back, z);
                }
            }
        }
    }
    DepthFade fade_near, fade_far;
    if (fades) {
        // 線の真ん中の奥行きから、手前と奥へ向かって薄くする。100% で、線の一番遠い所まで離れると見えなくなる
        const Ball ball = ball_around(lines, moves, shift);
        const double middle = view.w.at(ball.center), reach = std::max(ball.radius * norm(Vec3{view.w.x, view.w.y, view.w.z}), 1e-3) * 100.0;
        if (look.fade_near > 0.0) fade_near = {middle - reach / look.fade_near, middle};
        if (look.fade_far > 0.0) fade_far = {middle + reach / look.fade_far, middle};
    }
    const auto color_row = [&](const Move3& m) -> Row {
        const double wide = 1.0 / std::max(static_cast<double>(d.area.right) - d.area.left, 1e-3), high = 1.0 / std::max(static_cast<double>(d.area.bottom) - d.area.top, 1e-3);
        if (axis == ColorAxis::X) return {wide, 0, 0, -d.area.left * wide};
        if (axis == ColorAxis::Y) return {0, high, 0, -d.area.top * high};
        if (axis != ColorAxis::Depth || back - front < 1e-3) return {};
        const double by = 1.0 / (back - front);
        return {m.z.x * by, m.z.y * by, m.z.z * by, (m.z.k - front) * by};
    };

    d.opaque = clear && !fades && !look.style.soft;
    varied = varied || ((look.layout.dash.mode != DashMode::None || look.mark.any() || look.style.brush) && now(items.repeat.width_item) != 100.0);
    const std::span<const FillShape> fills = varied ? std::span<const FillShape>{} : fills_of(cache, lines, look);
    // 塗りと線が 1 つの平面に乗っていれば、同じ奥行きでは順位の大きい線が上に残る。乗っていなければ、線が塗りに半分埋まるので、重ねる順で決める
    const bool level = look.facing == Facing::Plane && std::all_of(lines.begin(), lines.end(), [](const FlatContour& c) {
        return std::all_of(c.points.begin(), c.points.end(), [&](const FlatPoint& p) { return std::abs(p.p.z - c.points.front().p.z) < 1e-4; });
    });
    const bool many = places.size() > 1 || look.painted;
    const Overlap overlap = look.style.brush || fades || (many && !clear) || (look.painted && !level) ? Overlap::Layers : many ? Overlap::Solid : Overlap::Line;
    SpaceFrame frame{std::max(view.w.k, view.near_w), view.zoom};
    if (overlap == Overlap::Layers || look.style.soft) {
        const double seen = view.zoom / frame.base_w, all = total_length(lines) * static_cast<double>(places.size()) * seen;
        frame.section = std::max({kLeastSection, look.style.soft ? 0.0 : look.half * 2.0 * seen, all / kMostSections});
    }
    std::optional<CopyLines> own;
    std::vector<FlatContour> laid;  // どのコピーも同じ形のとき
    const double most = std::clamp(kMostPlaced / static_cast<double>(std::max<std::size_t>(places.size() * lines.size(), 1)), 20.0, look.layout.brush.most);
    Ends ends = ends_of(look, line.mark, look.half, fine);
    ends.layout.brush.most = most;
    if (varied) own.emplace(cache, line, items, look, past, places, flat, lines, fine);
    else laid = lay_out(lines, ends.layout, look.half, fine);
    std::vector<SpacePart> parts(places.size());
    const std::size_t workers = worker_count(places.size(), kSpaceWorkers);
    share_work(places.size(), workers, [&](std::size_t i) {
        const Look& by = own ? own->look(i) : look;
        const double half = own ? by.half : look.half * places[i].width;
        StrokeStyle style = by.style;
        style.width = static_cast<float>(half * 2.0);
        SpaceLook seen{by.facing, half, fade_near, fade_far, axis, color_row(moves[i])};
        if (screen) {
            seen.screen = *screen;
            seen.reach = by.wide * std::max(static_cast<double>(style.miter_limit), 1.5) * 1.5;
        }
        const View from = view.moved(moves[i]);
        const auto make = [&](const std::vector<FlatContour>& shown, std::span<const FillShape> shapes, const Ends& tips) {
            if (screen && tips.get()) seen.reach = std::max(seen.reach, tips.reach() / std::max(half, 1e-3) * 1.5);
            std::vector<SpaceFill> sheets;
            for (const FillShape& f : shapes) sheets.push_back(project(f, from, seen));
            parts[i] = build_space_part(project(shown, from, seen), style, tolerance, frame, sheets, tips.get());
        };
        if (own) {
            std::vector<FlatContour> room;
            const std::vector<FlatContour>& own_line = own->at(i, room);
            Ends tips = ends_of(by, line.mark, by.half, fine);
            tips.layout.brush.most = most;
            make(lay_out(own_line, tips.layout, by.half, fine), by.painted ? fill_shapes(own_line, by.layout, by.sync) : std::vector<FillShape>{}, tips);
        } else make(laid, fills, ends);
    });
    for (std::size_t i = 0; i < places.size(); ++i) {
        d.copies[i].width = 1;
        d.copies[i].shift = own ? own->color_shift(i) : 0.0f;
    }
    const auto made = std::chrono::steady_clock::now();
    arrange(d.space, parts, d.style, overlap, frame, workers);
    const auto ms = [](auto from, auto to) { return std::chrono::duration<double, std::milli>(to - from).count(); };
    d.shape_ms = ms(start, made);
    d.sort_ms = ms(made, std::chrono::steady_clock::now());
    bool any = !d.space.pieces.empty();
    if (any) d.bounds = d.space.bounds;
    if (screen) return;
    // トリムを動かしても、後ろに付けた効果の基準 (画像の中心と大きさ) が揺れないように、線の全体の範囲にする
    for (std::size_t i = 0; i < places.size(); ++i) add_space_bounds(d.bounds, any, lines, view.moved(moves[i]), std::max(look.half * look.wide, ends.reach()) * places[i].width);
}

namespace {

const Ramp& color_ramp(RampCache& cache, const Gradient& key) {
    if (!cache.valid || !(cache.key == key)) {
        cache.valid = false;
        cache.ramp = make_ramp(key);
        cache.key = key;
        cache.valid = true;
    }
    return cache.ramp;
}
// 重ねる時間ごとの色の表。同じ色なら、初めのものを使う
const Ramp& color_ramp(std::deque<RampCache>& caches, const Gradient& key, std::size_t turn) {
    while (caches.size() <= turn) caches.emplace_back();
    const bool same = turn > 0 && caches[0].valid && caches[0].key == key;
    return color_ramp(caches[same ? 0 : turn], key);
}

}  // namespace

bool anything_moves(void* const* items, const LookItems& look, PastValues& past, const std::vector<double>& times) {
    if (times.size() < 2) return false;
    const auto changes = [&](const auto& read) {
        past.move_to(times.front());
        const auto first = read(past.now());
        return std::any_of(times.begin() + 1, times.end(), [&](double t) {
            past.move_to(t);
            return !(read(past.now()) == first);
        });
    };
    bool found = changes([&](const Values& v) { return look.deform.read(v, true); });  // 「変化速度」は、値が同じでも動く
    for (; *items && !found; ++items) {
        const LPCWSTR type = *static_cast<const LPCWSTR*>(*items);
        if (std::wcscmp(type, L"track2") != 0) continue;
        const auto& track = *static_cast<const FILTER_ITEM_TRACK*>(*items);
        found = past.moves(track) && changes([&](const Values& v) { return v(track); });
    }
    past.move_to(0.0);
    return found;
}

Bounds bounds_of(const std::vector<Drawing>& drawings, Bounds Drawing::*area) {
    Bounds all;
    bool any = false;
    for (const Drawing& d : drawings) {
        const Bounds& b = d.*area;
        if (drawings.size() > 1 && !(b.right > b.left) && !(b.bottom > b.top)) continue;
        all = any ? joined(all, b) : b;
        any = true;
    }
    return all;
}

const SvgLines* mark_svg(Instance& inst, const LookItems& items, std::wstring& warning) {
    if (!items.paint.uses_svg()) return nullptr;
    load_svg(inst.mark, items.paint.svg_item.value);
    if (inst.mark.file.empty()) warning += L"「端の飾り」の SVG のファイルを選んでください。";
    else if (!inst.mark.note.empty()) warning += L"「端の飾り」の " + inst.mark.note;
    return inst.mark.lines.get();
}

render::DrawParams draw_params(const Drawing& d, const LookItems& items, const Values& v, Instance& inst, const Gradient& gradient, bool best, std::size_t turn) {
    render::DrawParams p;
    p.mesh = &d.mesh;
    p.space = d.in_space ? &d.space : nullptr;
    p.opaque = d.in_space && d.opaque;
    p.style = d.style;
    if (d.style.soft) {
        const auto share = [&](const FILTER_ITEM_TRACK& item) { return static_cast<float>(std::clamp(v(item) / 100.0, 0.0, 1.0)); };
        p.soft = {share(items.soft_blur_item), share(items.soft_inner_item), static_cast<float>(v(items.soft_hue_item) / 360.0), share(items.soft_saturation_item),
                  share(items.soft_light_item)};
    }
    p.copies = d.copies;
    p.separate = d.separate;
    p.ramp = &color_ramp(inst.ramps, gradient, turn);
    p.color = items.color_look(v, d.area);
    if (d.painted) p.paint = items.paint.look(v, d.area, color_ramp(inst.paint_ramp, items.paint_gradient()));
    if (d.style.brush) {
        p.brush = items.brush.picture;
        const auto fit = static_cast<BrushFit>(items.brush.fit_item.value);
        p.brush.wrap = fit == BrushFit::Repeat || (fit == BrushFit::Stretch && v(items.brush.shift_item) != 0.0);
    }
    p.opacity = static_cast<float>(v(items.opacity_item)) / 100.0f;
    p.scale = best ? 2 : 1;
    p.measure = items.log_item.value;
    return p;
}

void log_colors(Instance& inst, const LookItems& items, const Gradient& gradient) {
    const std::wstring line = items.color_label(gradient);
    if (line == inst.last_color) return;
    inst.last_color = line;
    log_info(line);
}

std::wstring draw_label(const Drawing& d, const render::DrawParams& params, const render::DrawReport& report, const D3D11_TEXTURE2D_DESC& target) {
    const render::ShaderCodeStatus shaders = render::shader_code_status();
    const std::wstring blur = report.times > 1 ? format(L" モーションブラー=%d回", report.times) : L"";
    return blur + format(L" 実際=%ux%u %ls(%d) 折れ線の点=%zu 部品=%zu MSAA=%d倍×%d タイル=%d/%d メモリ=%.0fMB シェーダ=ビルド時%d個・実行時%d個", target.Width,
                  target.Height, target.Format == DXGI_FORMAT_R16G16B16A16_FLOAT ? L"HF64" : L"HF64 以外", static_cast<int>(target.Format), d.in_space ? d.space.nodes.size() : d.mesh.nodes.size(),
                  d.in_space ? d.space.pieces.size() : d.mesh.pieces.size(), report.samples, params.scale * params.scale, report.drawn_tiles, report.tiles,
                  static_cast<double>(report.memory) / 1048576.0, shaders.loaded, shaders.compiled);
}

void log_drawing(Instance& inst, const std::wstring& line, const std::wstring& extra, std::chrono::steady_clock::time_point start, const render::DrawReport& report) {
    if (line == inst.last_line) return;
    inst.last_line = line;
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() - report.wait_ms;
    log_info(line + extra + format(L" CPU=%.2fms GPU=%.2fms", ms, report.gpu_ms));
}

void log_space(Instance& inst, const std::wstring& line) {
    if (line == inst.last_space) return;
    inst.last_space = line;
    log_info(L"配置" + line);
}

void show_warning(Instance& inst, const std::wstring& text) {
    if (text == inst.last_warning) return;
    inst.last_warning = text;
    if (!text.empty()) log_warn(text);
}

RenderGate::RenderGate() : lock_(mutex_) {}
void RenderGate::shutdown() {
    const std::lock_guard lock(mutex_);
    renderer_.reset();
    placer_.reset();
}

std::mutex RenderGate::mutex_;
render::Renderer RenderGate::renderer_;
std::vector<Drawing> RenderGate::drawings_;
SpacePlacer RenderGate::placer_;
std::vector<std::uint8_t> RenderGate::alpha_;

}  // namespace stroke::host
