// S8 の場面: 塗りと端の飾り (docs/s8-paint-marks-brush.md)
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <numbers>
#include <string>
#include <vector>

#include "space_kit.hpp"
#include "stroke/paint.hpp"

namespace stroke::host_test {

namespace {

constexpr int kBlue = 0x3c8cff;  // 塗りの初めの色
constexpr int kSoft = 1;

// 画素の色 (乗算を戻したもの)
Pixel color_at(const Frame& f, double x, double y) {
    const int px = static_cast<int>(std::floor(x - static_cast<double>(f.left()))), py = static_cast<int>(std::floor(y - static_cast<double>(f.top())));
    if (px < 0 || py < 0 || px >= f.picture.width || py >= f.picture.height) return {};
    Pixel c = f.picture.at(px, py);
    if (c.a > 0) c.r /= c.a, c.g /= c.a, c.b /= c.a;
    return c;
}
bool near_color(const Pixel& c, int code, float slack = 0.02f) {
    const auto part = [&](int shift) { return static_cast<float>((code >> shift) & 255) / 255.0f; };
    return std::abs(c.r - part(16)) < slack && std::abs(c.g - part(8)) < slack && std::abs(c.b - part(0)) < slack;
}

void reset(Panel& p) {
    p.reset();
    set_colors(p.host.item<ColorList>(L"塗り::色"), {{kBlue}});
}
void paint_on(Panel& p, std::initializer_list<Swatch> colors = {{kBlue}}) {
    p.tick(L"塗り::塗る") = true;
    set_colors(p.host.item<ColorList>(L"塗り::色"), colors);
}

// 円の塗り: 色・広さ・トリム・グラデーション
void fills(FakeHost& host, Panel& p) {
    reset(p);
    p.circle(300);
    p.track(L"太さ") = 20;
    const Frame bare = host.render();
    paint_on(p);
    const Frame full = host.render();
    save(full, L"140_fill.png");
    check(full.ok && near_color(color_at(full, 0, 0), kBlue) && color_at(full, 0, 0).a > 0.999f, "円の真ん中が塗られていない");
    check(near_color(color_at(full, 150, 0), 0xffffff), "線が塗りの上に出ていない");
    // 塗りが線からはみ出さない。線の縁は、塗らないときと同じ
    const Span a = span_of(bare), b = span_of(full);
    check(a.left == b.left && a.right == b.right && a.top == b.top && a.bottom == b.bottom, "塗りで大きさが変わった");
    check(std::abs(b.area - std::numbers::pi * 160 * 160) < 60, "塗った円の面積 %.0f (正解 %.0f)", b.area, std::numbers::pi * 160 * 160);
    // トリム。初めの同期は「線と一緒に広がる」
    const wchar_t* const names[3] = {L"with_line", L"fade", L"always"};
    for (int sync = 0; sync < 3; ++sync) {
        p.select(L"塗り::トリム") = sync;
        double before = -1;
        for (const double end : {0.0, 25.0, 50.0, 75.0, 99.9, 100.0}) {
            p.track(L"トリム::終了") = end;
            const Frame f = host.render();
            if (end == 25 || end == 50 || end == 75) save(f, (std::wstring(L"140_fill_") + names[sync] + L"_" + std::to_wstring(static_cast<int>(end)) + L".png").c_str());
            const double area = span_of(f).area;
            check(f.ok && area > before - 0.5, "同期 %d: トリム %.1f%% で塗りが減った (%.0f → %.0f)", sync, end, before, area);
            before = area;
            // 線の内側だけの、塗りの濃さの合計 (半径 140 の中)
            double inner = 0;
            for (int y = -140; y < 140; ++y) {
                for (int x = -140; x < 140; ++x) inner += std::hypot(x + 0.5, y + 0.5) < 139 ? color_at(f, x + 0.5, y + 0.5).a : 0.0f;
            }
            const double whole = std::numbers::pi * 139 * 139, t = end / 100, turn = 2 * std::numbers::pi * t;
            // 両端を結ぶ弦と、線の円の間 (線の太さの分は別に描かれるので、大まかに比べる)
            const double want = sync == 2 ? whole : sync == 1 ? whole * t : whole * (turn - std::sin(turn)) / (2 * std::numbers::pi);
            check(std::abs(inner - want) < (sync == 0 ? 2600.0 : 60.0), "同期 %d トリム %.1f%%: 塗り %.0f (正解 %.0f)", sync, end, inner, want);
        }
        check(before > 0 && std::abs(before - b.area) < 1, "同期 %d: 描き終わりが、トリムなしと違う", sync);
        p.track(L"トリム::終了") = 100;
    }
    // グラデーション
    p.select(L"塗り::トリム") = 0;
    paint_on(p, {{0xff2040}, {0x2040ff}});
    struct Turn {
        double angle, x, y;
    };
    for (const Turn& t : {Turn{0, 0, 1}, Turn{90, -1, 0}, Turn{180, 0, -1}, Turn{270, 1, 0}}) {
        p.track(L"塗り::角度") = t.angle;
        const Frame f = host.render();
        if (t.angle == 0) save(f, L"141_gradient.png");
        const Pixel from = color_at(f, -t.x * 130, -t.y * 130), to = color_at(f, t.x * 130, t.y * 130);
        check(from.r > 0.85f && from.b < 0.5f && to.b > 0.85f && to.r < 0.5f, "グラデーション %.0f 度の向きが違う (初め %.2f %.2f、終わり %.2f %.2f)", t.angle, static_cast<double>(from.r),
              static_cast<double>(from.b), static_cast<double>(to.r), static_cast<double>(to.b));
    }
    p.track(L"塗り::角度") = 0;
    p.select(L"塗り::グラデーション") = 1;
    const Frame round = host.render();
    save(round, L"141_gradient_round.png");
    check(near_color(color_at(round, 0, 0), 0xff2040, 0.05f) && near_color(color_at(round, 100, 0), 0, 2) && std::abs(color_at(round, 100, 0).b - color_at(round, 0, -100).b) < 0.02f, "円形のグラデーションが違う");
    // 線と塗りの不透明度は別
    p.select(L"塗り::グラデーション") = 0;
    paint_on(p);
    p.track(L"塗り::不透明度") = 50;
    Frame f = host.render();
    check(std::abs(color_at(f, 0, 0).a - 0.5f) < 0.01f && color_at(f, 150, 0).a > 0.999f, "塗りの不透明度が違う");
    p.track(L"塗り::不透明度") = 100;
    p.track(L"不透明度") = 0;
    f = host.render();
    check(color_at(f, 0, 0).a > 0.999f && near_color(color_at(f, 145, 0), kBlue) && color_at(f, 155, 0).a < 0.01f, "線だけを見えなくできない");
    p.track(L"不透明度") = 50;
    f = host.render();
    save(f, L"141_half_line.png");
    check(color_at(f, 145, 0).a > 0.999f && std::abs(color_at(f, 155, 0).a - 0.5f) < 0.01f, "半透明の線の下に、塗りが見えない (%.3f %.3f)", static_cast<double>(color_at(f, 145, 0).a),
          static_cast<double>(color_at(f, 155, 0).a));
    // 開いた線は塗らない
    reset(p);
    const Frame open = host.render();
    paint_on(p);
    check(same(open.picture, host.render().picture), "開いた線で絵が変わった");
}

// 文字の塗り: 穴が抜けるか
void letters(FakeHost& host, Panel& p) {
    reset(p);
    p.select(L"種類") = 2;
    host.item<FILTER_ITEM_TEXT>(L"テキスト")->value = L"BOLD 8";
    p.track(L"テキスト::サイズ") = 160;
    p.track(L"太さ") = 3;
    paint_on(p, {{0xffd040}, {0xff4060}});
    save(host.render(), L"142_text.png");
    p.track(L"トリム::終了") = 55;
    save(host.render(), L"142_text_trim.png");
    p.select(L"トリム::順番") = 1;
    save(host.render(), L"142_text_order.png");
    p.select(L"塗り::トリム") = 1;
    save(host.render(), L"142_text_fade.png");
}

// 端の飾り
void marks(FakeHost& host, Panel& p) {
    reset(p);
    set_points(host.data(0), {pt(-200, 0), pt(200, 0)});
    p.track(L"太さ") = 16;
    for (int kind = 1; kind <= 6; ++kind) {
        p.select(L"端の飾り::始点") = kind;
        p.select(L"端の飾り::終点") = kind;
        const Frame f = host.render();
        save(f, (L"143_mark_" + std::to_wstring(kind) + L".png").c_str(), 560, 120);
        const Span s = span_of(f);
        check(f.ok && std::abs(s.left + s.right) <= 1 && std::abs(s.top + s.bottom) <= 1, "飾り %d: 左右か上下がそろっていない (%.0f %.0f %.0f %.0f)", kind, static_cast<double>(s.left),
              static_cast<double>(s.top), static_cast<double>(s.right), static_cast<double>(s.bottom));
        // 「く」の字は線の太さの分、ひし形は角の分だけ広い
        const double wide = kind == 2 ? 76 : kind == 5 ? 48 * std::numbers::sqrt2 : 48;
        check(std::abs(s.bottom - s.top - wide) <= 2, "飾り %d: 幅が %.0f (正解 %.0f)", kind, static_cast<double>(s.bottom - s.top), wide);
        // 矢印は、線の端から先へ伸びる (「く」の字は、太さ ÷ sin(角の半分) だけ長い)。ほかは真ん中が線の端
        if (kind <= 2) check(std::abs(s.right - (kind == 1 ? 248 : 284)) <= 2, "矢印 %d の先が %.0f にある", kind, static_cast<double>(s.right));
        // 線と飾りのつなぎ目に、すき間も濃さの違いも無い
        float least = 1;
        for (int x = kind == 1 ? -240 : kind == 2 ? -275 : -170; x < (kind == 1 ? 240 : kind == 2 ? 275 : 170); ++x) least = std::min(least, color_at(f, x + 0.5, 0.5).a);
        check(least > 0.99f, "飾り %d: 線とのつなぎ目が %.3f に薄い", kind, static_cast<double>(least));
        p.track(L"不透明度") = 50;
        const Frame half = host.render();
        float most = 0;
        for (const Pixel& c : half.picture.pixels) most = std::max(most, c.a);
        check(most < 0.53f, "飾り %d: 半透明で、重なった所が %.3f に濃い", kind, static_cast<double>(most));
        p.track(L"不透明度") = 100;
    }
    // トリムの先に付いて動く
    reset(p);
    host.data(0) = kPlaced;
    p.track(L"太さ") = 14;
    p.select(L"端の飾り::始点") = 3;
    p.select(L"端の飾り::終点") = 1;
    for (const int end : {2, 10, 30, 60, 100}) {
        p.track(L"トリム::終了") = end;
        const Frame f = host.render();
        save(f, (L"144_trim_" + std::to_wstring(end) + L".png").c_str());
        check(f.ok && span_of(f).area > 50, "トリム %d%% で飾りが消えた", end);
    }
    p.track(L"トリム::終了") = 0;
    check(span_of(host.render()).area == 0, "トリム 0%% で飾りが残った");
    p.track(L"トリム::終了") = 100;
    p.tick(L"端の飾り::線に沿う") = false;
    p.track(L"端の飾り::回転") = -90;
    save(host.render(), L"144_fixed.png");
}

// 完了条件: 線・飾り・塗りを 1 つのオブジェクトで作り、トリムで描いていく
void together(FakeHost& host, Panel& p) {
    for (const int style : {0, kSoft}) {
        reset(p);
        p.select(L"描き方") = style;
        p.select(L"種類") = 1;
        p.select(L"図形") = static_cast<int>(ShapeKind::Heart);
        p.track(L"幅") = p.track(L"高さ") = 280;
        p.track(L"太さ") = style == kSoft ? 24 : 12;
        p.rainbow();
        p.select(L"端の飾り::終点") = 1;
        p.select(L"端の飾り::始点") = 3;
        paint_on(p, {{0xff80a0}, {0x803090}});
        for (const int end : {15, 50, 85, 100}) {
            p.track(L"トリム::終了") = end;
            const Frame f = host.render();
            save(f, ((style == kSoft ? L"145_soft_" : L"145_all_") + std::to_wstring(end) + L".png").c_str());
            check(f.ok, "描き方 %d トリム %d%% を描けない", style, end);
        }
    }
}

// リピーター・立体
void many(FakeHost& host, Panel& p) {
    reset(p);
    p.select(L"種類") = 1;
    p.select(L"図形") = static_cast<int>(ShapeKind::Star);
    p.track(L"幅") = p.track(L"高さ") = 120;
    p.track(L"太さ") = 6;
    paint_on(p, {{0xffe060}, {0xff6030}});
    p.track(L"リピーター::数") = 5;
    p.track(L"リピーター::X") = 70;
    p.track(L"リピーター::色相") = 40;
    save(host.render(), L"146_copies.png");
    p.track(L"トリム::終了") = 90;
    p.track(L"リピーター::トリム") = -15;
    save(host.render(), L"146_copies_trim.png");
}

void in_space(FakeHost& host, Panel& p) {
    Room room{host};
    for (const int style : {0, kSoft}) {
        reset(p);
        host.space.reset();
        orbit(host.space, 35, 20);
        p.select(L"描き方") = style;
        p.select(L"種類") = 1;
        p.select(L"図形") = static_cast<int>(ShapeKind::Star);
        p.track(L"幅") = p.track(L"高さ") = 420;
        p.track(L"太さ") = style == kSoft ? 40 : 20;
        p.select(L"3D::3D配置") = 1;
        p.select(L"端の飾り::終点") = 1;
        p.rainbow();
        paint_on(p, {{0x40c0ff}, {0x3040c0}});
        p.track(L"トリム::終了") = 70;
        for (int facing = 0; facing < 3; ++facing) {
            p.select(L"3D::帯の向き") = facing;
            save_screen(room.shoot(), ((style == kSoft ? L"147_soft_" : L"147_space_") + std::to_wstring(facing) + L".png").c_str());
            check(room.frame.ok || host.warnings.empty(), "立体で描けない");
        }
    }
    // 正面から見た立体の絵は、平らな絵と同じ。角・飾り・塗りの縁が欠けないか
    for (const int style : {0, kSoft}) {
        for (const bool painted : {false, true}) {
            reset(p);
            host.space.reset();
            p.select(L"描き方") = style;
            p.select(L"種類") = 1;
            p.select(L"図形") = static_cast<int>(ShapeKind::Star);
            p.track(L"幅") = p.track(L"高さ") = 420;
            p.track(L"太さ") = 24;
            p.select(L"端の飾り::始点") = 3;
            p.select(L"端の飾り::終点") = 1;
            p.rainbow();
            p.track(L"トリム::終了") = 70;
            if (painted) paint_on(p, {{0x40c0ff}, {0x3040c0}});
            const Frame flat = host.render();
            p.select(L"3D::3D配置") = 1;
            const Picture screen = room.shoot();
            float worst = 0;
            int bad_x = 0, bad_y = 0;
            for (int y = 0; y < flat.picture.height; ++y) {
                for (int x = 0; x < flat.picture.width; ++x) {
                    const int px = x + static_cast<int>(std::lround(flat.left())) + 960, py = y + static_cast<int>(std::lround(flat.top())) + 540;
                    const float d = gap(flat.picture.at(x, y), screen.at(px, py));
                    if (d <= worst) continue;
                    worst = d;
                    bad_x = px;
                    bad_y = py;
                }
            }
            save_screen(screen, (L"147_front_" + std::to_wstring(style) + (painted ? L"_fill.png" : L".png")).c_str());
            std::printf("正面 描き方 %d 塗り %d: 平らな絵との違い %.3f (%d, %d)\n", style, painted ? 1 : 0, static_cast<double>(worst), bad_x, bad_y);
            check(worst < 0.2f, "正面 描き方 %d 塗り %d: 平らな絵と %.3f 違う (%d, %d)", style, painted ? 1 : 0, static_cast<double>(worst), bad_x, bad_y);
        }
    }
    reset(p);
    host.space.reset();
    orbit(host.space, 35, 20);
    p.circle(300);
    p.track(L"太さ") = 10;
    paint_on(p, {{0x40c0ff}, {0x3040c0}});
    p.track(L"リピーター::数") = 6;
    p.track(L"リピーター::Y軸回転") = 30;
    save_screen(room.shoot(), L"148_space_copies.png");
    p.track(L"塗り::不透明度") = 50;
    save_screen(room.shoot(), L"148_space_copies_half.png");
}

// SVG の飾り: 大きさは、長い方の辺で決まる。右向きが線の先。読めないときは警告
void svg_marks(FakeHost& host, Panel& p) {
    const std::filesystem::path file = std::filesystem::temp_directory_path() / L"ストローク_飾り.svg";
    const auto write = [&](const char* text) { std::ofstream(file, std::ios::binary | std::ios::trunc) << text; };
    reset(p);
    set_points(host.data(0), {pt(-200, 0), pt(200, 0)});
    p.track(L"太さ") = 16;
    p.select(L"端の飾り::終点") = 7;
    host.warnings.clear();
    check(host.render().ok && host.warnings.size() == 1, "SVG を選んでいないのに、警告が %zu 個", host.warnings.size());
    write(R"(<svg viewBox="0 0 20 10"><path d="M0 0L20 5L0 10L5 5Z" fill="black"/></svg>)");
    const std::wstring path = file.wstring();
    host.item<FILTER_ITEM_FILE>(L"端の飾り::SVG")->value = path.c_str();
    host.warnings.clear();
    const Frame f = host.render();
    save(f, L"143_mark_svg.png", 560, 120);
    const Span s = span_of(f);
    check(f.ok && host.warnings.empty() && std::abs(s.bottom - s.top - 24) <= 2, "SVG の飾りの幅が %.0f (正解 24)", static_cast<double>(s.bottom - s.top));
    check(s.right > 205 && color_at(f, static_cast<double>(s.right) - 4.5, 0.5).a > 0.9f, "SVG の飾りの先が、線の先を向いていない (右端 %.0f)", static_cast<double>(s.right));
    write("SVG ではない");
    std::filesystem::last_write_time(file, std::filesystem::last_write_time(file) + std::chrono::seconds(5));
    host.warnings.clear();
    check(host.render().ok && host.warnings.size() == 1, "読めない SVG で、警告が %zu 個", host.warnings.size());
    std::error_code failed;
    std::filesystem::remove(file, failed);
    reset(p);
}

// 輪郭ストローク: 塗りは画像の形の中、飾りは輪郭の線の端
void on_outline(FakeHost& host) {
    host.use(Effect::Outline);
    Panel p{host};
    Picture image{300, 240, {}};
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const float d = std::hypot(static_cast<float>(x) - 149.5f, static_cast<float>(y) - 119.5f), a = std::clamp(std::min(90.5f - d, d - 39.5f), 0.0f, 1.0f);  // 穴のある円
            image.pixels.push_back({0.2f * a, 0.7f * a, 0.3f * a, a});
        }
    }
    for (int mode = 0; mode < 4; ++mode) {
        host.reset();
        p.select(L"合成") = mode;
        p.track(L"太さ") = 8;
        set_colors(p.color(), {{0xffffff}});
        paint_on(p);
        const Frame f = host.render_on(image);
        save(f, (L"149_outline_" + std::to_wstring(mode) + L".png").c_str());
        check(f.ok && host.warnings.empty(), "輪郭 合成 %d: 塗りを描けない", mode);
        if (mode <= 1) {
            check(near_color(color_at(f, 65, 0), kBlue), "輪郭 合成 %d: 画像の形の中が塗られていない", mode);
            check(color_at(f, 0, 0).a < 0.01f, "輪郭 合成 %d: 穴が塗られた", mode);
        }
        p.select(L"端の飾り::終点") = 1;
        p.track(L"トリム::終了") = 60;
        const Frame trimmed = host.render_on(image);
        save(trimmed, (L"149_outline_trim_" + std::to_wstring(mode) + L".png").c_str());
        check(trimmed.ok && host.warnings.empty(), "輪郭 合成 %d: 飾りを描けない", mode);
    }
    host.reset();
    host.use(Effect::Media);
}

// 無茶な値でも、落ちずに描く
void extremes(FakeHost& host, Panel& p) {
    Room room{host};
    struct Case {
        const char* name;
        std::vector<std::pair<const wchar_t*, double>> values;
    };
    const Case cases[] = {
        {"太さ 0", {{L"太さ", 0}}},
        {"飾り 0", {{L"端の飾り::大きさ", 0}}},
        {"飾り 5000%", {{L"太さ", 100}, {L"端の飾り::大きさ", 5000}}},
        {"1000 本", {{L"太さ", 4}, {L"リピーター::数", 1000}, {L"リピーター::回転", 0.36}}},
        {"1000 本とトリム", {{L"太さ", 4}, {L"トリム::終了", 70}, {L"リピーター::数", 1000}, {L"リピーター::回転", 0.36}, {L"リピーター::トリム", 0.1}}},
        {"短いトリム", {{L"トリム::開始", 50}, {L"トリム::終了", 50.01}}},
        {"数えられない値", {{L"端の飾り::大きさ", NAN}, {L"端の飾り::回転", INFINITY}, {L"塗り::角度", NAN}, {L"塗り::不透明度", NAN}}},
        {"項目の範囲の外", {{L"端の飾り::大きさ", 1e30}, {L"端の飾り::回転", 1e30}, {L"塗り::角度", 1e30}, {L"塗り::不透明度", 1e30}}},
    };
    for (const Case& c : cases) {
        for (const int style : {0, kSoft}) {
            for (const bool space : {false, true}) {
                if (style == kSoft && c.values.size() > 2 && c.values[1].second == 1000) continue;  // 「やわらか」の数の限界は soft_scenes.cpp
                reset(p);
                host.space.reset();
                if (space) orbit(host.space, 40, 20);
                p.circle(300);
                p.select(L"描き方") = style;
                p.select(L"3D::3D配置") = static_cast<int>(space ? Placement::On : Placement::Auto);
                p.select(L"端の飾り::始点") = 2;
                p.select(L"端の飾り::終点") = 1;
                paint_on(p, {{0x40c0ff}, {0x3040c0}});
                for (const auto& [name, value] : c.values) p.track(name) = value;
                const auto t0 = std::chrono::steady_clock::now();
                Frame f;
                if (space) room.shoot();
                else f = host.render(false);
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                if (ms > 500) std::printf("%s (描き方 %d 立体 %d): %.0f ms\n", c.name, style, space ? 1 : 0, ms);
                bool sane = true;
                for (const Pixel& x : f.picture.pixels) sane = sane && std::isfinite(x.a) && std::isfinite(x.r) && x.a >= 0.0f && x.a <= 1.001f;
                check(space || (f.ok && sane), "%s (描き方 %d): 描けない", c.name, style);
            }
        }
    }
    host.space.reset();
}

}  // namespace

void paint_scenes(FakeHost& host) {
    host.use(Effect::Media);
    Panel p{host};
    host.data(0) = kPlaced;
    fills(host, p);
    letters(host, p);
    marks(host, p);
    together(host, p);
    many(host, p);
    in_space(host, p);
    svg_marks(host, p);
    on_outline(host);
    extremes(host, p);
    reset(p);
    host.space.reset();
}

}  // namespace stroke::host_test
