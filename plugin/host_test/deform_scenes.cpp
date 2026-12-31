// S7 の場面: 「変形」(docs/s7-soft-deform.md)
#include <algorithm>
#include <cmath>
#include <vector>

#include "space_kit.hpp"
#include "stroke/deform.hpp"

namespace stroke::host_test {

namespace {

Path shape_line(ShapeKind kind, double size) {
    ShapeParams s;
    s.kind = kind;
    s.width = s.height = static_cast<float>(size);
    return {make_shape(s)};
}

// 項目の値から作った絵が、core の計算 (単体テストで確かめてある) と合うか
void check_deformed(const char* name, const Frame& f, const Path& path, Deform d, const StrokeStyle& style) {
    d.tidy();
    const double half = style.width * 0.5;
    const std::vector<FlatContour> lines = deform_lines(flatten(path, 0.02, half), d, 0.02, half);
    check_mesh(name, f, build_mesh(lay_out(lines, {}, half, 0.02), style, 0.02), style, 0.25f);
}

void flat(FakeHost& host, Panel& p) {
    const Path s_curve = to_path(PathData{});
    struct Case {
        const char* name;
        const wchar_t* file;
        std::vector<std::pair<const wchar_t*, double>> tracks;
        Deform deform;
    };
    const Case cases[] = {
        {"曲げ 180", L"121_bend.png", {{L"変形::曲げ", 180}}, {false, 180}},
        {"波", L"121_wave.png", {{L"変形::波の高さ", 25}, {L"変形::波の周期", 90}, {L"変形::波の移動", 130}}, {false, 0, 0, 0, 25, 90, 1.3}},
        {"ノイズ", L"121_noise.png", {{L"変形::ノイズ", 60}, {L"変形::細かさ", 125}, {L"変形::シード", 7}}, {false, 0, 0, 0, 0, 0, 0, 60, 80, 0, 7}},
        {"全部", L"121_all.png", {{L"変形::曲げ", -90}, {L"変形::波の高さ", 10}, {L"変形::波の周期", 50}, {L"変形::ノイズ", 40}}, {false, -90, 0, 0, 10, 50, 0, 40, 100}},
    };
    for (const Case& c : cases) {
        p.reset();
        for (const auto& [track, value] : c.tracks) p.track(track) = value;
        const Frame f = host.render();
        save(f, c.file);
        check_deformed(c.name, f, s_curve, c.deform, p.style());
        check(host.space.polygons == 0, "%s: 平らな線を、3D 空間に置いた", c.name);
        p.select(L"種類") = 1;
        p.select(L"図形") = static_cast<int>(ShapeKind::Star);
        p.track(L"幅") = p.track(L"高さ") = 300;
        p.track(L"太さ") = 8;
        check_deformed(c.name, host.render(), shape_line(ShapeKind::Star, 300), c.deform, p.style());
    }
    p.reset();
    p.select(L"変形::軸") = 1;
    p.track(L"変形::曲げ") = 120;
    const Frame tall = host.render();
    check_deformed("縦の軸", tall, s_curve, {true, 120}, p.style());
    // 強さが 0 なら、ほかの項目を動かしても絵は同じ
    p.reset();
    const Frame plain = host.render();
    p.track(L"変形::波の周期") = 33;
    p.track(L"変形::細かさ") = 700;
    p.track(L"変形::変化速度") = 300;
    p.track(L"変形::シード") = 5;
    p.track(L"変形::曲げの向き") = 90;
    host.frame = 17;
    check(same(plain.picture, host.render().picture), "強さが 0 なのに、絵が変わった");
    host.frame = 0;
}

void in_time(FakeHost& host, Panel& p) {
    p.reset();
    p.track(L"変形::ノイズ") = 50;
    const Frame first = host.render();
    host.frame = 40;
    check(same(first.picture, host.render().picture), "「変化速度」が 0 なのに、時間で形が変わった");
    p.track(L"変形::変化速度") = 100;
    const Frame later = host.render();
    host.frame = 10;
    const Frame early = host.render();
    host.frame = 40;
    check(!same(first.picture, later.picture) && !same(early.picture, later.picture), "「変化速度」を上げても、形が動かない");
    check(same(later.picture, host.render().picture), "同じフレームなのに、形が違う");
    // リピーターの「時間」では、0.5 秒前の形になる
    host.frame = 40;
    p.track(L"リピーター::数") = 2;
    p.track(L"リピーター::時間") = 0.5;
    p.track(L"リピーター::X") = 900;
    const Frame both = host.render();
    p.track(L"リピーター::数") = 1;
    Frame moved = early;
    moved.param.cx -= 900;
    const Difference now = differ(both, later, -1000, 449), past = differ(both, moved, 451, 2000);
    check(now.worst < 0.13f && past.worst < 0.13f, "リピーターの「時間」で、ノイズの形が違う (%.3f、%.3f)", now.worst, past.worst);
    host.frame = 0;
}

void copies(FakeHost& host, Panel& p) {
    // 1 本ごとの強さと波の位置: 2 本目は、強さ 50%・波を 25% 進めた 1 本と同じ
    p.reset();
    p.rainbow();
    p.track(L"太さ") = 12;
    p.track(L"変形::波の高さ") = 40;
    p.track(L"変形::波の周期") = 120;
    p.track(L"変形::曲げ") = 60;
    const Frame one = host.render();
    p.track(L"変形::波の高さ") = 20;
    p.track(L"変形::曲げ") = 30;
    p.track(L"変形::波の移動") = 25;
    Frame two = host.render();
    two.param.cx -= 900;
    p.track(L"変形::波の高さ") = 40;
    p.track(L"変形::曲げ") = 60;
    p.track(L"変形::波の移動") = 0;
    p.track(L"リピーター::数") = 2;
    p.track(L"リピーター::X") = 900;
    p.track(L"リピーター::変形") = 50;
    p.track(L"リピーター::波の移動") = 25;
    const Frame both = host.render();
    const Difference d1 = differ(both, one, -1000, 449), d2 = differ(both, two, 451, 2000);
    check(d1.worst < 0.13f && d1.count < 20, "リピーターの「変形」: 元の線が違う (最大 %.3f、%d 画素)", d1.worst, d1.count);
    check(d2.worst < 0.13f && d2.count < 20, "リピーターの「変形」: 2 本目が違う (最大 %.3f、%d 画素)", d2.worst, d2.count);
    check(same(both.picture, host.render().picture), "作り置きを使うと、絵が変わる");
    // 変形を使っていなければ、効かない
    p.track(L"変形::波の高さ") = p.track(L"変形::曲げ") = 0;
    const Frame still = host.render();
    p.track(L"リピーター::変形") = 100;
    p.track(L"リピーター::波の移動") = 0;
    check(same(still.picture, host.render().picture), "変形していない線の、リピーターの「変形」が効いた");

    // 光の帯: 波をずらしながら重ねる
    p.reset();
    p.select(L"描き方") = 1;
    p.track(L"太さ") = 5;
    p.track(L"やわらか::濃い所の明るさ") = 40;
    set_colors(p.color(), {{0x2050ff}, {0x20e0ff}, {0xff40c0}});
    p.track(L"変形::波の高さ") = 60;
    p.track(L"変形::波の周期") = 400;
    p.track(L"リピーター::数") = 60;
    p.track(L"リピーター::Y") = 2;
    p.track(L"リピーター::変形") = 97;
    p.track(L"リピーター::波の移動") = 1;
    p.track(L"リピーター::不透明度") = 97;
    save(host.render(), L"122_ribbon.png", 1100, 700);
}

void deep(FakeHost& host, Panel& p) {
    Room room{host};
    FakeSpace& space = host.space;
    space.reset();
    p.reset();
    p.rainbow();
    p.track(L"変形::ねじれ") = 360;
    // ねじれと、奥への曲げは、立体の線になる
    Picture screen = room.shoot();
    check(!room.frame.ok && space.polygons > 0 && host.warnings.empty(), "「ねじれ」で、3D 空間に置いていない");
    p.select(L"3D::3D配置") = static_cast<int>(Placement::Off);
    space.polygons = 0;
    screen = room.shoot();
    check(room.frame.ok && space.polygons == 0, "「3D配置」がオフなのに、3D 空間に置いた");
    p.reset();
    p.track(L"変形::曲げ") = 180;
    p.track(L"変形::曲げの向き") = 90;
    screen = room.shoot();
    check(!room.frame.ok && space.polygons > 0, "奥への曲げで、3D 空間に置いていない");
    p.track(L"変形::曲げの向き") = 180;
    space.polygons = 0;
    screen = room.shoot();
    check(room.frame.ok && space.polygons == 0, "面の中の曲げなのに、3D 空間に置いた");

    // 正面から見た円筒: 横の長さ L の線を 180 度曲げると、幅は 2L/π になる
    p.reset();
    p.select(L"種類") = 1;
    p.select(L"図形") = static_cast<int>(ShapeKind::Line);
    p.track(L"幅") = 600;
    p.track(L"太さ") = 20;
    p.track(L"変形::曲げ") = 180;
    p.track(L"変形::曲げの向き") = -90;  // 両端が手前
    p.select(L"3D::3D配置") = static_cast<int>(Placement::Off);
    const Span s = span_of(host.render());
    const double reach = 600 / 3.14159265, big = 1024.0 / (1024.0 - reach);
    check(std::abs(s.right - reach * big) < 14 * big && std::abs(s.left + reach * big) < 14 * big, "手前へ曲げた線の幅が違う (%.1f〜%.1f、%.1f のはず)", static_cast<double>(s.left),
          static_cast<double>(s.right), reach * big);

    // 光の筋 (3D Stroke の使い方): ねじれた線を、少しずつ回して重ねる
    p.reset();
    p.select(L"描き方") = 1;
    p.track(L"太さ") = 6;
    p.track(L"やわらか::濃い所の明るさ") = 60;
    p.rainbow();
    p.track(L"変形::ねじれ") = 270;
    p.track(L"変形::波の高さ") = 40;
    p.track(L"変形::波の周期") = 300;
    p.track(L"リピーター::数") = 40;
    p.track(L"リピーター::X軸回転") = 4;
    p.track(L"リピーター::Z") = 3;
    p.track(L"リピーター::不透明度") = 96;
    p.track(L"リピーター::波の移動") = 1.5;
    p.select(L"3D::帯の向き") = 1;
    orbit(space, 30, 20);
    screen = room.shoot();
    check(!room.frame.ok && host.warnings.empty(), "光の筋を描けない");
    save_screen(screen, L"123_light.png");
    p.select(L"描き方") = 0;
    save_screen(room.shoot(), L"123_light_crisp.png");
    // 帯をねじる
    p.reset();
    deep_points(host);
    p.select(L"ペン") = 1;
    p.track(L"太さ") = 60;
    p.track(L"終点のねじれ") = 360;
    p.select(L"3D::帯の向き") = 2;
    p.track(L"変形::波の高さ") = 40;
    p.track(L"変形::曲げ") = 90;
    p.rainbow();
    save_screen(room.shoot(), L"123_ribbon.png");
    host.data(0) = kPlaced;
    space.reset();
}

void outline_effect(FakeHost& host) {
    host.use(Effect::Outline);
    Panel p{host};
    p.reset();
    check(!host.item<FILTER_ITEM_TRACK>(L"変形::ねじれ") && !host.item<FILTER_ITEM_TRACK>(L"変形::曲げの向き"), "「輪郭ストローク」に、立体になる項目がある");
    p.track(L"太さ") = 6;
    p.track(L"変形::ノイズ") = 25;
    p.track(L"変形::細かさ") = 200;
    p.track(L"リピーター::数") = 6;
    p.track(L"リピーター::変形") = 80;
    p.track(L"リピーター::色相") = 30;
    set_colors(p.color(), {{0x40a0ff}});
    Picture disc;
    disc.width = disc.height = 300;
    for (int y = 0; y < 300; ++y) {
        for (int x = 0; x < 300; ++x) {
            const float a = std::clamp(100.5f - std::hypot(static_cast<float>(x) - 149.5f, static_cast<float>(y) - 149.5f), 0.0f, 1.0f);
            disc.pixels.push_back({0.9f * a, 0.3f * a, 0.2f * a, a});
        }
    }
    const Frame f = host.render_on(disc);
    check(f.ok && host.warnings.empty(), "「輪郭ストローク」で変形できない");
    save(f, L"124_deform_effect.png", 400, 400);
    p.reset();
    host.use(Effect::Media);
}

}  // namespace

void deform_scenes(FakeHost& host) {
    count_samples(host);
    outline_effect(host);
    Panel p{host};
    flat(host, p);
    in_time(host, p);
    copies(host, p);
    deep(host, p);
    p.reset();
}

}  // namespace stroke::host_test
