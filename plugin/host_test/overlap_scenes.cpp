// 場面: 線が自分と重なる所の色 (docs/s7-overlap.md)
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <string>
#include <vector>

#include "panel.hpp"

namespace stroke::host_test {

namespace {

PathPoint smooth_point(float x, float y, float hx, float hy) {
    PathPoint p;
    p.x = x;
    p.y = y;
    p.ix = -hx;
    p.iy = -hy;
    p.ox = hx;
    p.oy = hy;
    p.flags = 1;
    return p;
}

PathData data_of(const std::vector<PathPoint>& points, bool closed = false) {
    PathData d;
    d.count = static_cast<std::uint32_t>(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) d.points[i] = points[i];
    d.flags = closed ? 1 : 0;
    return d;
}

// 太い波。曲がりの内側で、線が自分と重なる (ゆむさんが「ThiccStroke」と比べた絵と同じ形)
PathData wave(float scale) {
    std::vector<PathPoint> points;
    for (int i = 0; i < 5; ++i) points.push_back(smooth_point(static_cast<float>(i - 2) * 470 * scale, (i % 2 == 0 ? -240.0f : 240.0f) * scale, 215 * scale, 0));
    return data_of(points);
}

// 輪を 1 つ作って、自分と交わる線
PathData loop(float scale) {
    return data_of({smooth_point(-260 * scale, 120 * scale, 200 * scale, 0), smooth_point(90 * scale, -20 * scale, 0, -110 * scale), smooth_point(0, -120 * scale, -110 * scale, 0),
                    smooth_point(-90 * scale, -20 * scale, 0, 110 * scale), smooth_point(260 * scale, 120 * scale, 200 * scale, 0)});
}

PathData zigzag(float scale) {
    std::vector<PathPoint> points;
    for (int i = 0; i < 5; ++i) points.push_back(smooth_point(static_cast<float>(i - 2) * 120 * scale, (i % 2 == 0 ? 90.0f : -90.0f) * scale, 0, 0));
    for (PathPoint& p : points) p.flags = 0;
    return data_of(points);
}

// 白から黒へ、リニアで変わる色の絵で、画素の色 (= 線の上の位置) が、線に沿って並べた丸のうち、最後に触れた丸の位置と合うか
void check_touch(const char* name, const Frame& f, const FlatContour& line, double half) {
    struct Disc {
        double x, y, s;
    };
    std::vector<Disc> discs;
    for (std::size_t i = 0; i + 1 < line.points.size(); ++i) {
        const FlatPoint &a = line.points[i], &b = line.points[i + 1];
        const int n = std::max(1, static_cast<int>(std::ceil((b.s - a.s) * 2)));
        for (int k = 0; k <= n; ++k) discs.push_back({a.p.x + (b.p.x - a.p.x) * k / n, a.p.y + (b.p.y - a.p.y) * k / n, a.s + (b.s - a.s) * k / n});
    }
    const double length = line.points.back().s;
    int count = 0, bad = 0;
    double sum = 0;
    for (int y = 2; y + 2 < f.picture.height; y += 3) {
        for (int x = 2; x + 2 < f.picture.width; x += 3) {
            if (std::min({f.picture.at(x - 2, y).a, f.picture.at(x + 2, y).a, f.picture.at(x, y - 2).a, f.picture.at(x, y + 2).a}) < 1.0f) continue;
            const double px = static_cast<double>(f.left()) + x + 0.5, py = static_cast<double>(f.top()) + y + 0.5;
            const auto last = std::find_if(discs.rbegin(), discs.rend(), [&](const Disc& d) { return std::hypot(px - d.x, py - d.y) <= half; });
            if (last == discs.rend()) continue;
            const double off = std::abs((1.0 - static_cast<double>(srgb_to_linear(f.picture.at(x, y).r))) * length - last->s);
            ++count;
            sum += std::min(off, 10.0);
            if (off > 4.0) ++bad;  // 重なる所の縁の画素では、2 つの色が混ざる
        }
    }
    std::printf("%s: %d 画素、違う画素 %d、ずれの平均 %.3f px\n", name, count, bad, sum / std::max(count, 1));
    check(count > 500 && bad * 50 < count && sum / count < 1.2, "%s: 最後に触れた丸の色と違う画素が %d / %d (ずれの平均 %.3f px)", name, bad, count, sum / std::max(count, 1));
}

}  // namespace

void overlap_scenes(FakeHost& host) {
    Panel p{host};
    struct Scene {
        const wchar_t* name;
        PathData data;
        double width;
        int kind;
    };
    const Scene scenes[] = {
        {L"wave", wave(0.5f), 400, -1},
        {L"wave_thin", wave(0.25f), 90, -1},
        {L"loop", loop(1), 90, -1},
        {L"zigzag", zigzag(1), 110, -1},
        {L"star", {}, 110, static_cast<int>(ShapeKind::Star)},
        {L"star_thin", {}, 36, static_cast<int>(ShapeKind::Star)},
        {L"circle", {}, 180, static_cast<int>(ShapeKind::Circle)},
        {L"infinity", {}, 60, static_cast<int>(ShapeKind::Infinity)},
    };
    const auto start = [&](const Scene& s, int soft) {
        p.reset();
        if (s.kind < 0) host.data(0) = s.data;
        if (s.kind >= 0) {
            p.select(L"種類") = 1;
            p.select(L"図形") = s.kind;
            p.track(L"幅") = p.track(L"高さ") = 300;
            if (s.kind == static_cast<int>(ShapeKind::Infinity)) p.track(L"幅") = 460, p.track(L"高さ") = 220;
        }
        p.track(L"太さ") = s.width;
        p.select(L"描き方") = soft > 0 ? 1 : 0;
        if (soft > 0) p.track(L"やわらか::ぼかし") = soft;
        if (s.kind >= 0 || std::wstring(s.name) == L"wave") set_colors(p.color(), {{0xffffff, 0}, {0x000000, 100}});
        else p.rainbow();
    };
    const auto shoot = [&](const std::wstring& name, int soft) {
        const Frame f = host.render();
        save(f, (L"130_overlap_" + name + (soft ? L"_soft" + std::to_wstring(soft) : std::wstring()) + L".png").c_str(), 960, 540);
        return f;
    };
    for (const Scene& s : scenes) {
        for (const int soft : {0, 100, 60, 25, 5}) {
            start(s, soft);
            shoot(s.name, soft);
        }
    }
    // 画素の色を、丸を並べた計算と比べる
    struct Exact {
        const char* name;
        Path path;
        int scene;
    };
    const Exact exact[] = {{"太い波", to_path(scenes[0].data), 0}, {"輪", to_path(scenes[2].data), 2}, {"ギザギザ", to_path(scenes[3].data), 3}, {"星", {{make_shape({ShapeKind::Star, 300, 300})}}, 4}};
    for (const Exact& e : exact) {
        start(scenes[e.scene], 0);
        set_colors(p.color(), {{0xffffff, 0}, {0x000000, 100}});
        p.select(L"色::補間") = static_cast<int>(ColorMix::Linear);
        const double half = scenes[e.scene].width * 0.5;
        check_touch(e.name, host.render(), lay_out(flatten(e.path, 0.05, half), {}, half, 0.05).at(0), half);
    }
    // 組み合わせ
    for (const int soft : {0, 60}) {
        // 透明へ変わる色を、円の上で回す。先の方が、えぐれたり段になったりしない
        for (const int offset : {0, 30}) {
            start(scenes[6], soft);
            p.track(L"太さ") = 60;
            set_colors(p.color(), {{0xffffff, 0, 0}, {0xffffff, 100}});
            p.track(L"色::オフセット") = offset;
            shoot(L"comet" + std::to_wstring(offset), soft);
        }
        start(scenes[4], soft);  // つなぎ目の無い色の星
        p.rainbow();
        p.tick(L"色::ループ") = true;
        shoot(L"star_loop", soft);
        start(scenes[0], soft);  // 縞
        p.rainbow();
        p.track(L"色::ブレンド") = 0;
        p.track(L"色::繰り返し") = 2;
        shoot(L"wave_stripes", soft);
        start(scenes[0], soft);  // 太さの変わる線
        p.select(L"太さ::モード") = 3;
        p.select(L"太さ::プロファイル") = 1;
        shoot(L"wave_leaf", soft);
        start(scenes[1], soft);  // 太さと大きさの変わるコピー
        p.track(L"リピーター::数") = 4;
        p.track(L"リピーター::Y") = 60;
        p.track(L"リピーター::拡大率") = 85;
        p.track(L"リピーター::太さ") = 120;
        shoot(L"wave_copies", soft);
        start(scenes[3], soft);  // 角と端の形
        p.select(L"角") = 1;
        p.select(L"始点の端") = p.select(L"終点の端") = 2;
        shoot(L"zigzag_miter", soft);
        start(scenes[0], soft);  // ペン「平」
        p.select(L"ペン") = 1;
        shoot(L"wave_flat", soft);
    }
}

// たくさん重ねた「やわらか」の重さの目安 (CPU で描くので、実機の重さではない)。実機の I5 (docs/s7-check.md) の、縦横半分の場面
void overlap_cost(FakeHost& host) {
    Panel p{host};
    // もう透けていない画素を省いても、同じ絵になる (同じ形のコピー・形の違うコピー・立体ではない 1 本)
    {
        render::Renderer renderer;
        render::DrawReport report;
        Gradient colors;
        colors.stops[0] = {0.0f, 255, 60, 40};
        colors.stops[1] = {0.5f, 60, 255, 90};
        colors.stops[2] = {1.0f, 80, 80, 255};
        colors.count = 3;
        const Ramp ramp = make_ramp(colors);
        StrokeStyle style;
        style.width = 120;
        style.soft = style.trace = true;
        style.soft_blur = 0.5f;
        const StrokeMesh one = build_mesh(lay_out(flatten(to_path(wave(0.3f)), 0.1, 60), {}, 60, 0.1), style, 0.1);
        std::vector<render::Copy> copies(30);
        for (std::size_t i = 0; i < copies.size(); ++i) copies[i].move[1] = static_cast<float>(i) * 6;
        StrokeMesh each;
        merge_meshes(each, std::vector<StrokeMesh>(copies.size(), one), 1, true);
        for (const bool separate : {false, true}) {
            render::DrawParams params;
            params.ramp = &ramp;
            params.style = style;
            params.soft.blur = 0.5f;
            params.copies = copies;
            params.separate = separate;
            renderer.mark_every = 1e9;
            const Frame all = render_direct(host, renderer, separate ? each : one, params, report);
            const int none = report.marks;
            renderer.mark_every = 0.2;
            const Frame some = render_direct(host, renderer, separate ? each : one, params, report);
            const Difference d = differ(all, some);
            std::printf("見えない画素を省く (%s): %d 回、違い 最大 %.4f\n", separate ? "形の違うコピー" : "同じ形のコピー", report.marks, static_cast<double>(d.worst));
            check(all.ok && some.ok && none == 0 && report.marks > 3 && d.worst < 0.03f, "見えない画素を省くと、絵が変わる (%d 回、最大 %.4f)", report.marks, static_cast<double>(d.worst));
        }
    }
    for (const int soft : {100, 30}) {
        p.reset();
        host.data(0) = wave(0.35f);
        p.rainbow();
        p.track(L"太さ") = 100;
        p.select(L"描き方") = 1;
        p.track(L"やわらか::ぼかし") = soft;
        host.render();  // シェーダを作る時間を除く
        p.track(L"リピーター::数") = 100;
        p.track(L"リピーター::平行") = 2.5;
        const auto from = std::chrono::steady_clock::now();
        const Frame f = host.render();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
        save(f, (L"131_overlap_copies_soft" + std::to_wstring(soft) + L".png").c_str(), 960, 540);
        std::printf("太さ 100 を 100 本 (ぼかし %d): %.0f ms\n", soft, ms);
    }
}

}  // namespace stroke::host_test
