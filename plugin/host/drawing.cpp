#include "drawing.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

#include "log.hpp"
#include "shader_code.hpp"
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
const std::vector<FlatContour>& flat_lines(LineCache& cache, const Path& path, double tolerance, double reach, const Ribbon& ribbon) {
    const LineKey key{tolerance, std::exp2(std::ceil(std::log2(std::max(reach * widest_point(path), 1.0)))), ribbon};
    if (!cache.valid || !(cache.key == key) || !same_path(cache.path, path)) {
        cache.valid = cache.moved_valid = false;
        cache.shifted.clear();
        cache.lines = flatten(path, key.tolerance, key.radius, key.ribbon);
        cache.key = key;
        cache.path = path;
        cache.valid = true;
    }
    return cache.lines;
}

// 線全体を外側へ shift だけずらしたもの (フィルタ効果の「位置」)。lines は flat_lines() の返したもの
const std::vector<FlatContour>& moved_lines(LineCache& cache, const std::vector<FlatContour>& lines, const Look& look, double shift, double tolerance) {
    if (shift == 0.0) return lines;
    const MoveKey key{shift, look.style.join, look.style.miter_limit, tolerance, look.style.pen == Pen::Round ? look.half : 0.0};
    if (!cache.moved_valid || !(cache.move == key)) {
        cache.moved_valid = false;
        const ParallelLines parallel(lines, key.join, key.miter_limit, tolerance);
        // 平たいペンは、向きで太さが変わるので、すき間に合わせて細くすることができない
        cache.moved = key.half > 0.0 ? parallel.hug(shift, key.half) : parallel.at(shift);
        cache.move = key;
        cache.moved_valid = true;
    }
    return cache.moved;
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

}  // namespace

void compose(Drawing& d, LineCache& cache, const LineInput& line, const LookItems& items, const Look& look, PastValues& past, double tolerance) {
    const Repeater repeater = items.repeat.repeater();
    d.copies.clear();
    d.separate = false;
    d.bounds = {};
    d.style = look.style;
    const std::vector<CopyPlace> places = place_copies(repeater);
    if (places.size() == 1) {
        const std::vector<FlatContour>& lines =
            moved_lines(cache, flat_lines(cache, line.path, tolerance, look.half * look.wide + std::abs(line.shift), look.ribbon), look, line.shift, tolerance);
        d.mesh = build_mesh(lay_out(lines, look.layout, look.half, tolerance), look.style, tolerance);
        // 画像の範囲は、トリムする前の線の全体。トリムを動かしても、後ろに付けた効果の基準 (画像の中心と大きさ) が揺れない
        d.area = d.bounds = line_bounds(lines, std::max(look.half * look.wide * widest_point(lines), 0.5));
        if (!d.mesh.pieces.empty()) {  // とがった角と四角い端は、はみ出すことがある
            d.bounds = {std::min(d.bounds.left, d.mesh.bounds.left), std::min(d.bounds.top, d.mesh.bounds.top), std::max(d.bounds.right, d.mesh.bounds.right),
                        std::max(d.bounds.bottom, d.mesh.bounds.bottom)};
        }
        return;
    }

    double scale = 1, width = 1, shift = 0;
    for (const CopyPlace& p : places) {
        d.copies.push_back(gpu_copy(p));
        scale = std::max(scale, p.scale);
        width = std::max(width, p.width);
        shift = std::max(shift, std::abs(p.parallel));
        d.separate = d.separate || p.parallel != 0.0 || p.trim != 0.0 || p.time != 0.0;
    }
    // 粒の長さは端の丸みを入れて数えるので、太さが変わると芯の長さも変わる
    d.separate = d.separate || (look.layout.dash.mode != DashMode::None && repeater.width != 1.0);
    const double fine = tolerance / std::min(scale, 16.0);  // 大きくするコピーでも、曲線がカクカクしないように
    const std::vector<FlatContour>& flat = flat_lines(cache, line.path, fine, look.half * look.wide * width + shift + std::abs(line.shift), look.ribbon);
    const std::vector<FlatContour>& lines = moved_lines(cache, flat, look, line.shift, fine);
    d.area = line_bounds(lines, std::max(look.half * look.wide * widest_point(lines), 0.5));
    bool any = false;
    if (!d.separate) {
        d.style.spread = static_cast<float>(width);
        d.mesh = build_mesh(lay_out(lines, look.layout, look.half, fine), d.style, fine);
        const Hull hull(lines);
        const double reach = std::max(look.half * look.wide * widest_point(lines), 0.5) + (d.mesh.pieces.empty() ? 0.0 : overhang(d.area, d.mesh.bounds));
        for (const CopyPlace& p : places) hull.add_to(d.bounds, any, reach * std::max(p.width, 0.0), p);
        return;
    }

    // 項目の値は、本体に聞くことがあるので、ここで順番に読む
    struct Work {
        Look look;
        SourceValues source;
        bool same = true;  // 形が今と同じなので、今の折れ線を使える
        Bounds bounds;
        bool any = false;
    };
    const SourceValues now = line.sources ? source_values({}, *line.sources) : SourceValues{};
    const float offset = items.color_offset({});
    std::vector<Work> work(places.size());
    for (std::size_t i = 0; i < places.size(); ++i) {
        const CopyPlace& p = places[i];
        const Values v = past.at(p.time);
        Work& w = work[i];
        w.look = p.time != 0.0 ? items.read(v) : look;
        w.look.layout.trim.offset += p.trim;
        w.look.half *= p.width;
        w.look.style.width *= static_cast<float>(p.width);
        w.source = p.time != 0.0 && line.sources ? source_values(v, *line.sources) : now;
        w.same = w.source == now && w.look.ribbon == look.ribbon;
        d.copies[i].width = 1;
        d.copies[i].shift = p.time != 0.0 ? items.color_offset(v) - offset : 0.0f;
    }

    // 「平行」の線は、形とずらす量が前と同じなら作り直さない (トリムや色だけを動かすとき)
    cache.shifted.resize(places.size());
    std::optional<ParallelLines> parallel;
    for (std::size_t i = 0; i < places.size(); ++i) {
        const double by = places[i].parallel;
        ShiftedLines& s = cache.shifted[i];
        const MoveKey key{by + line.shift, look.style.join, look.style.miter_limit, fine};
        if (!work[i].same || by == 0.0) s = {};
        else if (!s.valid || !(s.key == key)) s = {false, key, {}};
        else continue;
        if (work[i].same && by != 0.0 && !parallel) parallel.emplace(flat, look.style.join, look.style.miter_limit, fine);
    }

    // 形を作る。コピーどうしは関係しないので、手分けする
    const Hull whole(lines);
    std::vector<StrokeMesh> meshes(places.size());
    const std::size_t workers = worker_count(places.size());
    share_work(places.size(), workers, [&](std::size_t i) {
        const CopyPlace& p = places[i];
        Work& w = work[i];
        const Look& own = w.look;
        std::vector<FlatContour> moved, shifted;
        const std::vector<FlatContour>* own_line = &lines;
        if (!w.same) {
            const Path path = w.source == now ? line.path : source_line(w.source);
            moved = flatten(path, fine, (own.half * own.wide + std::abs(p.parallel)) * widest_point(path), own.ribbon);
            own_line = &moved;
        }
        if (w.same && p.parallel != 0.0) {
            ShiftedLines& s = cache.shifted[i];
            if (!s.valid) s.lines = parallel->at(s.key.shift, true);
            s.valid = true;
            own_line = &s.lines;
        } else if (!w.same && (p.parallel != 0.0 || line.shift != 0.0)) {
            // 「位置」だけのときは、元の線と同じく、重なりをまとめない
            shifted = ParallelLines(moved, own.style.join, own.style.miter_limit, fine).at(p.parallel + line.shift, p.parallel != 0.0);
            own_line = &shifted;
        }
        meshes[i] = build_mesh(lay_out(*own_line, own.layout, own.half, fine), own.style, fine);
        const double reach = std::max(own.half * own.wide * widest_point(*own_line), 0.5);
        const double over = meshes[i].pieces.empty() ? 0.0 : overhang(line_bounds(*own_line, reach), meshes[i].bounds);
        if (own_line == &lines) whole.add_to(w.bounds, w.any, reach + over, p);
        else Hull(*own_line).add_to(w.bounds, w.any, reach + over, p);
    });
    merge_meshes(d.mesh, meshes, workers);
    for (const Work& w : work) {
        if (!w.any) continue;
        d.bounds = any ? Bounds{std::min(d.bounds.left, w.bounds.left), std::min(d.bounds.top, w.bounds.top), std::max(d.bounds.right, w.bounds.right),
                                std::max(d.bounds.bottom, w.bounds.bottom)}
                       : w.bounds;
        any = true;
    }
}

const Ramp& color_ramp(RampCache& cache, const Gradient& key) {
    if (!cache.valid || !(cache.key == key)) {
        cache.valid = false;
        cache.ramp = make_ramp(key);
        cache.key = key;
        cache.valid = true;
    }
    return cache.ramp;
}

render::DrawParams draw_params(const Drawing& d, const LookItems& items, const Ramp& ramp, bool best) {
    render::DrawParams p;
    p.mesh = &d.mesh;
    p.style = d.style;
    p.copies = d.copies;
    p.separate = d.separate;
    p.ramp = &ramp;
    p.color = items.color_look(d.area);
    p.opacity = static_cast<float>(items.opacity_item.value) / 100.0f;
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
    return format(L" 実際=%ux%u %ls(%d) 折れ線の点=%zu 部品=%zu MSAA=%d倍×%d タイル=%d/%d メモリ=%.0fMB シェーダ=ビルド時%d個・実行時%d個", target.Width,
                  target.Height, target.Format == DXGI_FORMAT_R16G16B16A16_FLOAT ? L"HF64" : L"HF64 以外", static_cast<int>(target.Format), d.mesh.nodes.size(),
                  d.mesh.pieces.size(), report.samples, params.scale * params.scale, report.drawn_tiles, report.tiles,
                  static_cast<double>(report.memory) / 1048576.0, shaders.loaded, shaders.compiled);
}

void log_drawing(Instance& inst, const std::wstring& line, const std::wstring& extra, std::chrono::steady_clock::time_point start, const render::DrawReport& report) {
    if (line == inst.last_line) return;
    inst.last_line = line;
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() - report.wait_ms;
    log_info(line + extra + format(L" CPU=%.2fms GPU=%.2fms", ms, report.gpu_ms));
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
}

std::mutex RenderGate::mutex_;
render::Renderer RenderGate::renderer_;
Drawing RenderGate::drawing_;
std::vector<std::uint8_t> RenderGate::alpha_;

}  // namespace stroke::host
