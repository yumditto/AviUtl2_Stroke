// S7 の場面: 描き方「やわらか」(docs/s7-soft-deform.md)
#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>

#include "soft_probe.hpp"
#include "space_kit.hpp"

namespace stroke::host_test {

namespace {

constexpr int kSoft = 1;

StrokeStyle soft_style(float width, float blur = 1) {
    StrokeStyle s;
    s.width = width;
    s.soft = true;
    s.soft_blur = blur;
    return s;
}

// GPU の絵が、同じ計算を CPU でしたものと合うか
void check_soft(const char* name, const Frame& f, const Path& path, float width, float center, float blur, const Layout& layout = {}) {
    constexpr int kWide = 900, kHigh = 700;
    const StrokeMesh mesh = build_mesh(lay_out(flatten(path, 0.1, width * 0.5), layout, width * 0.5, 0.1), soft_style(width, blur), 0.1);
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

// 濃さが、となりの画素との間で急に変わる筋が無いか (ぼかし 100 の線)
void check_smooth(const char* name, const Frame& f, double width) {
    double worst = 0;
    int bad_x = 0, bad_y = 0;
    const auto at = [&](int x, int y) { return static_cast<double>(f.picture.at(x, y).a); };
    for (int y = 1; y + 2 < f.picture.height; ++y) {
        for (int x = 1; x + 2 < f.picture.width; ++x) {
            const double over = std::abs((at(x + 1, y) - at(x, y)) * 1.5 - (at(x + 2, y) - at(x - 1, y)) * 0.5);
            const double down = std::abs((at(x, y + 1) - at(x, y)) * 1.5 - (at(x, y + 2) - at(x, y - 1)) * 0.5);
            if (std::max(over, down) <= worst) continue;
            worst = std::max(over, down);
            bad_x = x;
            bad_y = y;
        }
    }
    std::printf("%s: となりの画素との差の乱れ %.3f\n", name, worst);
    check(f.ok && worst * width < 8.0, "%s: 濃さが急に変わる筋がある (%.3f、画素 %d, %d)", name, worst, bad_x, bad_y);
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
    // 角のすぐ先で終わる破線 (実機で、角に細い切れ目が見えた場面)
    p.reset();
    p.select(L"描き方") = kSoft;
    p.select(L"種類") = 1;
    p.select(L"図形") = static_cast<int>(ShapeKind::Star);
    p.track(L"幅") = p.track(L"高さ") = 520;
    p.track(L"太さ") = 44;
    p.select(L"破線") = 1;
    p.track(L"破線::長さ") = 70;
    p.track(L"破線::間隔") = 30;
    for (int i = 0; i < 4; ++i) {
        p.track(L"破線::オフセット") = i * 25;
        Layout layout;
        layout.dash.mode = DashMode::Dash;
        layout.dash.length = 70;
        layout.dash.gap = 30;
        layout.dash.offset = i * 0.25;
        const Frame f = host.render();
        save(f, (L"111_soft_corner_" + std::to_wstring(i) + L".png").c_str(), 640, 600);
        check_soft("角の破線", f, {make_shape({ShapeKind::Star, 520, 520})}, 44, 1.0f, 1.0f, layout);
        check_smooth("角の破線", f, 44);
    }
    // 太さを変えたコピーの角も、その太さで描いたものと同じ
    p.select(L"破線") = 0;
    p.track(L"幅") = p.track(L"高さ") = 260;
    p.track(L"太さ") = 22;
    Frame thin = host.render();
    thin.param.cx -= 800;
    p.track(L"太さ") = 44;
    p.track(L"リピーター::数") = 2;
    p.track(L"リピーター::X") = 800;
    p.track(L"リピーター::太さ") = 50;
    const Difference sized = differ(host.render(), thin, 401, 2000);
    check(sized.worst < 0.02f, "太さを変えたコピーの角が違う (%.3f)", static_cast<double>(sized.worst));
    p.track(L"リピーター::数") = 1;
    // 不透明度は、線の全体にまとめて効く。交わる所だけが濃くなることはない
    p.reset();
    p.select(L"描き方") = kSoft;
    p.select(L"種類") = 1;
    p.select(L"図形") = static_cast<int>(ShapeKind::Infinity);
    p.track(L"幅") = p.track(L"高さ") = 300;
    p.track(L"太さ") = 30;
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
    // 線に沿った色は、ぼかしが 0 に近ければ、「くっきり」の芯の色と同じ
    p.reset();
    p.track(L"太さ") = 40;
    p.rainbow();
    const Frame crisp = host.render();
    p.select(L"描き方") = kSoft;
    Frame soft = host.render();
    save(soft, L"111_soft_rainbow.png");
    p.track(L"やわらか::ぼかし") = 1;
    soft = host.render();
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
    line = kPlaced;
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

    // タイルや命令に分けても同じ絵 (1 本・同じ形のコピー・形の違うコピー)
    render::Renderer renderer;
    render::DrawReport report;
    const Ramp ramp = make_ramp(Gradient{});
    const StrokeStyle style = soft_style(30);
    const StrokeMesh one = build_mesh(flatten({make_shape({ShapeKind::Star, 700, 500})}, 0.1, 15), style, 0.1);
    std::vector<render::Copy> copies(5);
    for (std::size_t i = 0; i < copies.size(); ++i) {
        const float a = static_cast<float>(i) * 0.3f;
        copies[i].turn[0] = copies[i].turn[3] = std::cos(a);
        copies[i].turn[1] = -std::sin(a);
        copies[i].turn[2] = std::sin(a);
        copies[i].opacity = 0.7f;
    }
    StrokeMesh each;
    merge_meshes(each, std::vector<StrokeMesh>(copies.size(), one));
    for (int kind = 0; kind < 3; ++kind) {
        render::DrawParams params;
        params.ramp = &ramp;
        params.style = style;
        params.soft.inner = 0.7f;
        params.scale = kind == 0 ? 2 : 1;
        params.separate = kind == 2;
        if (kind > 0) params.copies = copies;
        const StrokeMesh& mesh = kind == 2 ? each : one;
        renderer.max_tile = 2048;
        renderer.pixels_per_draw = 5e8;
        const Frame whole = render_direct(host, renderer, mesh, params, report);
        const int draws = report.draws;
        renderer.reset();
        renderer.max_tile = 128;
        const Frame split = render_direct(host, renderer, mesh, params, report);
        const Difference d = differ(whole, split);
        check(whole.ok && draws == 1 && split.ok && report.tiles > 20 && d.worst < 0.004f, "タイルに分けると絵が変わる (%d: 最大 %.4f、タイル %d 枚)", kind, static_cast<double>(d.worst), report.tiles);
        renderer.reset();
        renderer.max_tile = 2048;
        renderer.pixels_per_draw = 20000;
        const Frame bits = render_direct(host, renderer, mesh, params, report);
        check(bits.ok && report.draws >= 5 && differ(whole, bits).worst == 0.0f, "命令に分けると絵が変わる (%d: 最大 %.4f、命令 %d 回)", kind, static_cast<double>(differ(whole, bits).worst),
              report.draws);
        renderer.reset();
    }
}

void extremes(FakeHost& host, Panel& p) {
    // 大きすぎる値・小さすぎる値でも、落ちずに描く
    struct Case {
        const char* name;
        std::vector<std::pair<const wchar_t*, double>> values;
    };
    const Case cases[] = {
        {"太さ 2000", {{L"太さ", 2000}}},
        {"太さ 0", {{L"太さ", 0}}},
        {"1000 本", {{L"リピーター::数", 1000}, {L"リピーター::回転", 0.36}}},
        {"数えられない値", {{L"やわらか::ぼかし", NAN}, {L"やわらか::内部", NAN}, {L"やわらか::薄い所の色相", INFINITY}, {L"やわらか::濃い所の明るさ", NAN}}},
        {"項目の範囲の外", {{L"やわらか::ぼかし", -50}, {L"やわらか::内部", 900}, {L"やわらか::薄い所の彩度", 900}, {L"やわらか::濃い所の明るさ", 900}}},
        {"細かい波", {{L"変形::波の高さ", 2000}, {L"変形::波の周期", 4}, {L"太さ", 200}}},
        {"強い変形", {{L"変形::曲げ", 3600}, {L"変形::ノイズ", 2000}, {L"変形::細かさ", 1000}, {L"変形::ねじれ", 3600}}},
        {"変形の数えられない値", {{L"変形::曲げ", NAN}, {L"変形::ノイズ", INFINITY}, {L"変形::細かさ", 0}, {L"変形::波の高さ", 5}, {L"変形::波の周期", NAN}, {L"変形::波の移動", INFINITY}}},
        {"強くなっていくコピー", {{L"変形::波の高さ", 50}, {L"リピーター::数", 200}, {L"リピーター::変形", 200}, {L"リピーター::波の移動", NAN}}},
    };
    for (const Case& c : cases) {
        p.reset();
        p.select(L"描き方") = kSoft;
        p.select(L"3D::3D配置") = static_cast<int>(Placement::Off);
        for (const auto& [name, value] : c.values) p.track(name) = value;
        const auto t0 = std::chrono::steady_clock::now();
        const Frame f = host.render();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        bool sane = true;
        for (const Pixel& x : f.picture.pixels) sane = sane && std::isfinite(x.a + x.r + x.g + x.b) && x.a >= 0.0f && x.a <= 1.0f;
        std::printf("%s: %dx%d %.0f ms\n", c.name, f.picture.width, f.picture.height, ms);
        check(f.ok && sane, "%s: 描けない", c.name);
    }
    p.reset();
}

void in_space(FakeHost& host, Panel& p) {
    // 立体として描いても、正面からは平らな絵と同じ
    Room room{host};
    FakeSpace& space = host.space;
    space.reset();
    p.reset();
    p.select(L"描き方") = kSoft;
    p.track(L"太さ") = 40;
    p.rainbow();
    Picture screen = room.shoot();
    const Frame flat = room.frame;
    check(flat.ok && space.polygons == 0, "平らな「やわらか」の線を、3D 空間に置いた");
    for (int facing = 0; facing < 3; ++facing) {
        p.select(L"3D::帯の向き") = facing;
        p.select(L"3D::3D配置") = static_cast<int>(Placement::On);
        screen = room.shoot();
        check(!room.frame.ok && space.polygons > 0 && host.warnings.empty(), "「やわらか」を 3D 空間に置けていない (帯の向き %d)", facing);
        double worst = 0;
        int bad_x = 0, bad_y = 0;
        Pixel bad, seen;
        for (int y = 0; y < flat.picture.height; ++y) {
            for (int x = 0; x < flat.picture.width; ++x) {
                const int sx = x + static_cast<int>(std::lround(flat.left())) + 960, sy = y + static_cast<int>(std::lround(flat.top())) + 540;
                const double off = static_cast<double>(gap(flat.picture.at(x, y), screen.at(sx, sy)));
                if (off <= worst) continue;
                worst = off;
                bad = flat.picture.at(x, y);
                seen = screen.at(sx, sy);
                bad_x = sx - 960, bad_y = sy - 540;
            }
        }
        std::printf("正面の「やわらか」(帯の向き %d): 平らな画像との差は最大 %.4f。(%d, %d) で (%.3f %.3f %.3f %.3f) と (%.3f %.3f %.3f %.3f)\n", facing, worst, bad_x, bad_y, static_cast<double>(bad.r), static_cast<double>(bad.g),
                    static_cast<double>(bad.b), static_cast<double>(bad.a), static_cast<double>(seen.r), static_cast<double>(seen.g), static_cast<double>(seen.b), static_cast<double>(seen.a));
        check(worst < 0.02, "正面から見た「やわらか」が、平らな画像と %.3f 違う (帯の向き %d)", worst, facing);
    }

    // 立体の線・らせん・交わる輪
    p.reset();
    p.select(L"描き方") = kSoft;
    deep_points(host);
    p.track(L"太さ") = 50;
    p.track(L"やわらか::濃い所の明るさ") = 50;
    p.rainbow();
    const Pixel red{0.8f, 0.1f, 0.1f, 1};
    for (const auto& [facing, name] : {std::pair{0, L"116_soft_plane.png"}, std::pair{1, L"116_soft_camera.png"}, std::pair{2, L"116_soft_ribbon.png"}}) {
        p.select(L"3D::帯の向き") = facing;
        orbit(space, 35, 25);
        screen = room.shoot([&] { put_card(space, Move3::make({0, 0, 60}, 0, 0, 0, 1), 600, 40, red); });
        check(!room.frame.ok && host.warnings.empty(), "立体の「やわらか」を、3D 空間に置けていない");
        save_screen(screen, name);
    }
    host.data(0) = kPlaced;
    p.reset();
    p.select(L"描き方") = kSoft;
    p.select(L"種類") = 1;
    p.select(L"図形") = static_cast<int>(ShapeKind::Helix);
    p.track(L"幅") = 300;
    p.track(L"高さ") = 400;
    p.track(L"太さ") = 40;
    p.select(L"3D::帯の向き") = 1;
    p.rainbow();
    orbit(space, 20, 25);
    save_screen(room.shoot(), L"117_soft_helix.png");
    p.track(L"3D::奥のフェード") = 80;
    save_screen(room.shoot(), L"117_soft_helix_fade.png");
    p.reset();
    p.select(L"描き方") = kSoft;
    p.circle(360);
    p.track(L"太さ") = 30;
    p.track(L"リピーター::数") = 40;
    p.track(L"リピーター::Y軸回転") = 9;
    p.track(L"リピーター::色相") = 9;
    p.track(L"やわらか::内部") = 70;
    set_colors(p.color(), {{0x3080ff}});
    screen = room.shoot();
    save_screen(screen, L"118_soft_ball.png");
    p.track(L"やわらか::内部") = 100;
    save_screen(room.shoot(), L"118_soft_ball_dense.png");
    p.track(L"リピーター::数") = 60;
    p.track(L"リピーター::Y軸回転") = 2;
    p.track(L"リピーター::X") = 3;
    p.track(L"リピーター::色相") = 4;
    p.track(L"太さ") = 8;
    save_screen(room.shoot(), L"118_soft_fan.png");

    // ほかの物との前後: 芯の濃い所は、線の奥行きで隠れたり、隠したりする
    p.reset();
    space.reset();
    p.select(L"描き方") = kSoft;
    p.select(L"種類") = 1;
    p.select(L"図形") = static_cast<int>(ShapeKind::Helix);
    p.track(L"幅") = 300;
    p.track(L"高さ") = 260;
    p.track(L"太さ") = 26;
    p.track(L"やわらか::ぼかし") = 40;
    set_colors(p.color(), {{0x000000}, {0xffffff}});
    p.select(L"色::補間") = static_cast<int>(ColorMix::Srgb);
    p.select(L"色::基準") = 5;
    const Pixel blue{0.1f, 0.2f, 0.8f, 1};
    const Move3 middle = Move3::make({0, 0, 0}, 0, 0, 0, 1);
    for (const int facing : {0, 1, 2}) {
        p.select(L"3D::帯の向き") = facing;
        orbit(space, 25, -20);
        const Picture alone = room.shoot();
        screen = room.shoot([&] { put_card(space, middle, 260, 220, blue); });
        const std::vector<Sheet> sheet{card(middle, 260, 220, blue)};
        int seen = 0, wrong = 0, bad_x = 0, bad_y = 0;
        for (int y = 350; y < 740; ++y) {
            for (int x = 700; x < 1220; ++x) {
                const Pixel& own = alone.at(x, y);
                if (own.a < 0.97f || std::abs(own.r - 0.5f) < 0.05f) continue;
                bool inner = true;
                for (const auto& [i, j] : {std::pair{0, 0}, std::pair{2, 0}, std::pair{-2, 0}, std::pair{0, 2}, std::pair{0, -2}}) {
                    inner = inner && nearest(space.view(), sheet, x + i + 0.5, y + j + 0.5) == 0 && std::abs(alone.at(x + i, y + j).r - own.r) < 0.1f;
                }
                if (!inner) continue;
                ++seen;
                const Pixel over{own.r + blue.r * (1 - own.a), own.g + blue.g * (1 - own.a), own.b + blue.b * (1 - own.a), 1};
                if (gap(screen.at(x, y), own.r < 0.5f ? over : blue) < 0.03f) continue;
                if (wrong++ == 0) bad_x = x, bad_y = y;
            }
        }
        std::printf("「やわらか」のらせんの中の板 (帯の向き %d): %d 画素、違う画素 %d\n", facing, seen, wrong);
        check(wrong == 0 && seen > 2000, "「やわらか」のらせんの中の板 (帯の向き %d): 前後が違う画素が %d 個 (%d 個のうち)。はじめは (%d, %d)", facing, wrong, seen, bad_x, bad_y);
        save_screen(screen, (L"119_soft_inside_" + std::to_wstring(facing) + L".png").c_str(), 720, 370, 480, 340);
    }
    space.reset();
}

void outline_effect(FakeHost& host) {
    host.use(Effect::Outline);
    Panel p{host};
    p.reset();
    p.select(L"描き方") = kSoft;
    p.track(L"太さ") = 40;
    set_colors(p.color(), {{0x40a0ff}});
    p.track(L"やわらか::濃い所の明るさ") = 60;
    // 文字の代わりの、丸い画像
    Picture disc;
    disc.width = disc.height = 300;
    for (int y = 0; y < 300; ++y) {
        for (int x = 0; x < 300; ++x) {
            const float d = std::hypot(static_cast<float>(x) - 149.5f, static_cast<float>(y) - 149.5f), a = std::clamp(100.5f - d, 0.0f, 1.0f);
            disc.pixels.push_back({0.9f * a, 0.3f * a, 0.2f * a, a});
        }
    }
    for (int mode = 0; mode < 4; ++mode) {
        p.select(L"合成") = mode;
        const Frame f = host.render_on(disc);
        save(f, (L"120_soft_effect_" + std::to_wstring(mode) + L".png").c_str(), 400, 400);
        // 輪郭の上 (芯) と、輪郭から離れた所
        const Pixel edge = color_at(f, 100, 0), far_out = color_at(f, 135, 0);
        const float shown = f.ok ? edge.a : 0;
        check(f.ok && (far_out.a == 0.0f) && (mode == 3 || shown > 0.9f), "「輪郭ストローク」の「やわらか」が描けていない (合成 %d、輪郭の濃さ %.2f)", mode, static_cast<double>(shown));
    }
    // 星の画像の輪郭を、破線で縁取る
    p.reset();
    p.select(L"描き方") = kSoft;
    p.track(L"太さ") = 44;
    p.select(L"破線") = 1;
    p.track(L"破線::長さ") = 70;
    p.track(L"破線::間隔") = 30;
    Picture star;
    star.width = star.height = 600;
    const Contour shape = make_shape({ShapeKind::Star, 520, 520});
    for (int y = 0; y < 600; ++y) {
        for (int x = 0; x < 600; ++x) {
            int hits = 0;
            for (int k = 0; k < 16; ++k) {
                const double px = x - 300 + (k % 4 + 0.5) / 4, py = y - 300 + (k / 4 + 0.5) / 4;
                bool in = false;
                for (std::size_t i = 0; i < shape.points.size(); ++i) {
                    const PathPoint &a = shape.points[i], &b = shape.points[(i + 1) % shape.points.size()];
                    if ((a.y > py) != (b.y > py) && px < a.x + (py - a.y) / (b.y - a.y) * (b.x - a.x)) in = !in;
                }
                hits += in;
            }
            const float a = static_cast<float>(hits) / 16.0f;
            star.pixels.push_back({a, a, a, a});
        }
    }
    for (int i = 0; i < 4; ++i) {
        p.track(L"破線::オフセット") = i * 25;
        const Frame f = host.render_on(star);
        save(f, (L"120_soft_effect_star_" + std::to_wstring(i) + L".png").c_str(), 640, 600);
        check_smooth("星の画像の縁取り", f, 44);
    }
    p.reset();
    host.use(Effect::Media);
}

}  // namespace

void soft_scenes(FakeHost& host) {
    count_samples(host);
    outline_effect(host);
    Panel p{host};
    in_space(host, p);
    shapes(host, p);
    colors(host, p);
    layers(host, p);
    extremes(host, p);
    p.reset();
}

}  // namespace stroke::host_test
