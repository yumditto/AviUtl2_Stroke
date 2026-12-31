// S7 の場面: 描き方「やわらか」(docs/s7-soft-deform.md)
#include <algorithm>
#include <cmath>
#include <vector>

#include "panel.hpp"
#include "soft_probe.hpp"

namespace stroke::host_test {

namespace {

constexpr int kSoft = 1;

StrokeStyle soft_style(float width) {
    StrokeStyle s;
    s.width = width;
    s.soft = true;
    return s;
}

// GPU の絵が、同じ計算を CPU でしたものと合うか
void check_soft(const char* name, const Frame& f, const Path& path, float width, float center, float blur) {
    constexpr int kWide = 900, kHigh = 700;
    const StrokeMesh mesh = build_mesh(flatten(path, 0.1, width * 0.5), soft_style(width), 0.1);
    const test::SoftPicture truth = test::draw_soft(mesh, kWide, kHigh, center, blur);
    const int dx = static_cast<int>(std::lround(f.left())) + kWide / 2, dy = static_cast<int>(std::lround(f.top())) + kHigh / 2;
    double worst = 0, sum = 0;
    int bad_x = 0, bad_y = 0;
    for (int y = 0; y < f.picture.height; ++y) {
        for (int x = 0; x < f.picture.width; ++x) {
            if (x + dx < 0 || y + dy < 0 || x + dx >= kWide || y + dy >= kHigh) continue;
            const double a = static_cast<double>(f.picture.at(x, y).a), off = std::abs(a - truth.at(x + dx, y + dy));
            sum += a;
            if (off <= worst) continue;
            worst = off;
            bad_x = x;
            bad_y = y;
        }
    }
    check(f.ok && sum > 100 && worst < 0.02, "%s: 濃さが、計算と %.3f 違う (画素 %d, %d。濃さの合計 %.0f)", name, worst, bad_x, bad_y, sum);
}

// 画素の色 (乗算を戻したもの)
Pixel color_at(const Frame& f, double x, double y) {
    const int px = static_cast<int>(std::floor(x - static_cast<double>(f.left()))), py = static_cast<int>(std::floor(y - static_cast<double>(f.top())));
    if (px < 0 || py < 0 || px >= f.picture.width || py >= f.picture.height) return {};
    Pixel c = f.picture.at(px, py);
    if (c.a > 0) c.r /= c.a, c.g /= c.a, c.b /= c.a;
    return c;
}

void shapes(FakeHost& host, Panel& p) {
    const Path s_curve = to_path(PathData{});
    struct Case {
        const char* name;
        const wchar_t* file;
        double width, blur, inner;
    };
    for (const Case& c : {Case{"ぼかし 100", L"110_soft.png", 40, 100, 100}, Case{"ぼかし 30", L"110_soft_30.png", 40, 30, 100}, Case{"ぼかし 0・内部 50", L"110_soft_half.png", 40, 0, 50},
                          Case{"太さ 1", L"110_soft_thin.png", 1, 100, 100}, Case{"太さ 200", L"110_soft_wide.png", 200, 100, 80}}) {
        p.reset();
        p.select(L"描き方") = kSoft;
        p.track(L"太さ") = c.width;
        p.track(L"やわらか::ぼかし") = c.blur;
        p.track(L"やわらか::内部") = c.inner;
        const Frame f = host.render();
        save(f, c.file);
        check_soft(c.name, f, s_curve, static_cast<float>(c.width), static_cast<float>(c.inner / 100), static_cast<float>(c.blur / 100));
    }
    for (const auto& [kind, name] : {std::pair{ShapeKind::Star, "星"}, std::pair{ShapeKind::Rectangle, "四角"}, std::pair{ShapeKind::Circle, "円"}, std::pair{ShapeKind::Infinity, "無限大"}}) {
        p.reset();
        p.select(L"描き方") = kSoft;
        p.select(L"種類") = 1;
        p.select(L"図形") = static_cast<int>(kind);
        p.track(L"幅") = p.track(L"高さ") = 300;
        p.track(L"太さ") = 30;
        p.track(L"やわらか::内部") = 60;
        check_soft(name, host.render(), {make_shape({kind, 300, 300})}, 30, 0.6f, 1.0f);
    }
    // 不透明度は、線の全体にまとめて効く。交わる所だけが濃くなることはない
    p.track(L"やわらか::内部") = 100;
    p.track(L"やわらか::ぼかし") = 0;
    p.track(L"不透明度") = 40;
    Frame f = host.render();
    float most = 0;
    for (const Pixel& c : f.picture.pixels) most = std::max(most, c.a);
    check(std::abs(most - 0.4f) < 0.001f, "不透明度 40 の、一番濃い所が %.3f", static_cast<double>(most));
    // 品質「最高」でも、濃さの合計は同じ
    p.track(L"不透明度") = 100;
    p.track(L"やわらか::ぼかし") = 60;
    const double plain = span_of(host.render()).area;
    p.select(L"品質") = 2;
    const double best = span_of(host.render()).area;
    check(std::abs(plain / best - 1.0) < 0.01, "品質で絵が変わる (濃さの合計 %.0f と %.0f)", plain, best);
}

void colors(FakeHost& host, Panel& p) {
    // 線に沿った色は、「くっきり」の芯の色と同じ
    p.reset();
    p.track(L"太さ") = 40;
    p.rainbow();
    const Frame crisp = host.render();
    p.select(L"描き方") = kSoft;
    Frame soft = host.render();
    save(soft, L"111_soft_rainbow.png");
    double worst = 0;
    for (const FlatContour& line : flatten(to_path(PathData{}), 0.1, 20)) {
        for (const FlatPoint& q : line.points) {
            const Pixel a = color_at(crisp, q.p.x, q.p.y), b = color_at(soft, q.p.x, q.p.y);
            worst = std::max(worst, static_cast<double>(std::max({std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)})));
        }
    }
    check(worst < 0.03, "芯の色が「くっきり」と %.3f 違う", worst);

    // 薄い所と濃い所の色。横にまっすぐな線を、芯から縁へ向かって見る
    PathData& line = host.data(0);
    const auto straight = [&] {
        p.reset();
        set_points(line, {pt(-150, 0), pt(150, 0)});
        p.select(L"描き方") = kSoft;
        p.track(L"太さ") = 80;
        set_colors(p.color(), {{0x4080ff}});
    };
    straight();
    soft = host.render();
    const Pixel base = color_at(soft, 0, 0), base_edge = color_at(soft, 0, 30);
    check(std::abs(base.a - 1.0f) < 0.001f, "芯の濃さが %.4f", static_cast<double>(base.a));
    check(base_edge.a > 0.05f && base_edge.a < 0.3f && std::abs(base.r - base_edge.r) < 0.01f && std::abs(base.g - base_edge.g) < 0.01f, "初めの値で、薄い所の色が変わる");
    p.track(L"やわらか::薄い所の色相") = 120;
    soft = host.render();
    save(soft, L"112_thin_hue.png");
    const Pixel hue = color_at(soft, 0, 0), hue_edge = color_at(soft, 0, 30);
    check(std::abs(hue.r - base.r) < 0.01f && std::abs(hue.b - base.b) < 0.01f, "薄い所の色相で、芯の色が変わる");
    check(hue_edge.r > hue_edge.b && hue_edge.r > hue_edge.g, "薄い所の色相 120 で、青い線の縁が赤へ寄らない (%.2f %.2f %.2f)", static_cast<double>(hue_edge.r), static_cast<double>(hue_edge.g),
          static_cast<double>(hue_edge.b));
    p.track(L"やわらか::薄い所の色相") = 0;
    p.track(L"やわらか::薄い所の彩度") = 100;
    soft = host.render();
    save(soft, L"112_thin_saturation.png");
    const Pixel vivid = color_at(soft, 0, 0), vivid_edge = color_at(soft, 0, 30);
    check(std::abs(vivid.r - base.r) < 0.01f && vivid_edge.r < base_edge.r - 0.05f && std::abs(vivid_edge.b - base_edge.b) < 0.01f, "薄い所の彩度 100 で、縁があざやかにならない");
    p.track(L"やわらか::薄い所の彩度") = 0;
    p.track(L"やわらか::濃い所の明るさ") = 100;
    soft = host.render();
    save(soft, L"112_dense_light.png");
    const Pixel light = color_at(soft, 0, 0), light_edge = color_at(soft, 0, 30);
    check(light.r > 0.99f && light.g > 0.99f && light.b > 0.99f && std::abs(light_edge.r - base_edge.r) < 0.02f, "濃い所の明るさ 100 で、芯が白くならないか、縁まで変わる");
    line = PathData{};
}

void layers(FakeHost& host, Panel& p) {
    // 破線: 粒の端が丸くぼける。リピーター: 後のコピーが上に重なる
    p.reset();
    p.select(L"描き方") = kSoft;
    p.track(L"太さ") = 24;
    p.select(L"破線") = 1;
    p.rainbow();
    save(host.render(), L"113_soft_dash.png");
    p.select(L"破線") = 2;
    p.track(L"破線::間隔") = 14;
    save(host.render(), L"113_soft_dots.png");
    p.reset();
    p.select(L"描き方") = kSoft;
    p.rainbow();
    p.track(L"太さ") = 6;
    p.track(L"リピーター::数") = 40;
    p.track(L"リピーター::回転") = 4;
    p.track(L"リピーター::不透明度") = 97;
    save(host.render(), L"114_soft_turn.png");
    p.track(L"リピーター::回転") = 0;
    p.track(L"リピーター::平行") = 6;
    p.track(L"リピーター::色相") = 5;
    save(host.render(), L"114_soft_parallel.png");

    // 太さのモードと、点ごとの細さ
    p.reset();
    p.select(L"描き方") = kSoft;
    p.track(L"太さ") = 60;
    p.select(L"太さ::モード") = 3;
    p.select(L"太さ::プロファイル") = 1;
    p.track(L"やわらか::濃い所の明るさ") = 80;
    set_colors(p.color(), {{0x2080ff, 0}, {0xc040ff, 100}});
    save(host.render(), L"115_soft_leaf.png");

    // タイルに分けても同じ絵
    render::Renderer renderer;
    render::DrawReport report;
    const Ramp ramp = make_ramp(Gradient{});
    const StrokeStyle style = soft_style(30);
    const StrokeMesh mesh = build_mesh(flatten({make_shape({ShapeKind::Star, 700, 500})}, 0.1, 15), style, 0.1);
    for (const int scale : {1, 2}) {
        render::DrawParams params;
        params.ramp = &ramp;
        params.style = style;
        params.soft.inner = 0.7f;
        params.scale = scale;
        renderer.max_tile = 2048;
        const Frame whole = render_direct(host, renderer, mesh, params, report);
        renderer.reset();
        renderer.max_tile = 128;
        const Frame split = render_direct(host, renderer, mesh, params, report);
        const Difference d = differ(whole, split);
        check(whole.ok && split.ok && report.tiles > 20 && d.worst < 0.004f, "タイルに分けると絵が変わる (最大 %.4f、タイル %d 枚)", static_cast<double>(d.worst), report.tiles);
        renderer.reset();
    }
}

}  // namespace

void soft_scenes(FakeHost& host) {
    count_samples(host);
    Panel p{host};
    shapes(host, p);
    colors(host, p);
    layers(host, p);
    p.reset();
}

}  // namespace stroke::host_test
