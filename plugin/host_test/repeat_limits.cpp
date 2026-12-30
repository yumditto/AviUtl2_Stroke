// S4 の場面: 無茶な値・タイル・重さ (docs/s4-dash-repeater.md)
#include <chrono>

#include "panel.hpp"

namespace stroke::host_test {

namespace {

void quality(FakeHost& host, Panel& p) {
    // 品質: プレビューと最高で、場所・大きさ・濃さの合計が同じ
    p.reset();
    p.track(L"太さ") = 7;
    p.rainbow();
    p.select(L"破線") = 1;
    p.track(L"リピーター::数") = 12;
    p.track(L"リピーター::平行") = 9;
    p.track(L"リピーター::回転") = 3;
    p.track(L"リピーター::不透明度") = 92;
    p.select(L"品質") = 1;
    const Frame preview = host.render();
    p.select(L"品質") = 2;
    const Frame best = host.render();
    double sum_preview = 0, sum_best = 0;
    for (const Pixel& c : preview.picture.pixels) sum_preview += c.a;
    for (const Pixel& c : best.picture.pixels) sum_best += c.a;
    check(preview.picture.width == best.picture.width && std::abs(sum_preview / sum_best - 1.0) < 0.01, "品質で絵が変わる (濃さの合計 %.0f と %.0f)", sum_preview, sum_best);
}

void extremes(FakeHost& host, Panel& p) {
    // 大きすぎる値・小さすぎる値でも、落ちずに描く
    struct Case {
        const char* name;
        std::vector<std::pair<const wchar_t*, double>> values;
    };
    const Case cases[] = {
        {"1000 本", {{L"リピーター::数", 1000}, {L"リピーター::回転", 0.36}}},
        {"1000 本の平行", {{L"リピーター::数", 1000}, {L"リピーター::平行", 1}}},
        {"拡大率 200%", {{L"リピーター::数", 1000}, {L"リピーター::拡大率", 200}, {L"リピーター::X", 10}}},
        {"拡大率 0%", {{L"リピーター::数", 5}, {L"リピーター::拡大率", 0}, {L"リピーター::X", 40}}},
        {"倍率 200%", {{L"リピーター::数", 1000}, {L"リピーター::倍率", 200}, {L"リピーター::回転", 10}, {L"リピーター::X", 10}}},
        {"太さ 200%", {{L"リピーター::数", 1000}, {L"リピーター::太さ", 200}}},
        {"太さ 0%", {{L"リピーター::数", 5}, {L"リピーター::太さ", 0}, {L"リピーター::X", 40}}},
        {"不透明度 0%", {{L"リピーター::数", 5}, {L"リピーター::不透明度", 0}, {L"リピーター::X", 40}}},
        {"元の太さ 0", {{L"太さ", 0}, {L"リピーター::数", 5}, {L"リピーター::X", 40}}},
        {"数えられない値", {{L"リピーター::数", NAN}, {L"リピーター::X", INFINITY}, {L"破線::長さ", NAN}, {L"破線::間隔", INFINITY}}},
        {"項目の範囲の外", {{L"リピーター::数", 1e30}, {L"リピーター::X", 1e30}, {L"破線::長さ", -5}, {L"破線::間隔", -5}}},
    };
    for (const Case& c : cases) {
        for (int dash = 0; dash < 3; ++dash) {
            if (dash > 0 && c.values[0].second == 1000) continue;  // 時間がかかるだけで、確かめることは同じ
            p.reset();
            p.track(L"太さ") = 6;
            p.select(L"破線") = dash;
            for (const auto& [name, value] : c.values) p.track(name) = value;
            const auto t0 = std::chrono::steady_clock::now();
            const Frame f = host.render();
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (ms > 1000) std::printf("%s (破線 %d): %.0f ms\n", c.name, dash, ms);
            bool sane = true;
            for (const Pixel& x : f.picture.pixels) sane = sane && std::isfinite(x.a) && x.a >= 0.0f && x.a <= 1.0f;
            check(f.ok && sane, "%s (破線 %d): 描けない", c.name, dash);
        }
    }
}

void tiles(FakeHost& host) {
    // タイルに分けても同じ絵になる (コピーごとに形が違うとき・同じとき)
    render::Renderer renderer;
    render::DrawReport report;
    const Ramp ramp = make_ramp(Gradient{});
    StrokeStyle style;
    style.width = 18;
    const std::vector<FlatContour> wave = flatten({make_shape({ShapeKind::Wave, 700, 300})}, 0.1, 12);
    for (const bool separate : {false, true}) {
        render::DrawParams params;
        params.ramp = &ramp;
        params.style = style;
        params.separate = separate;
        std::vector<render::Copy> copies(7);
        StrokeMesh mesh = build_mesh(wave, style, 0.1);
        if (separate) {
            const std::vector<StrokeMesh> each(copies.size(), mesh);
            merge_meshes(mesh, each);
        }
        for (std::size_t i = 0; i < copies.size(); ++i) {
            const float a = static_cast<float>(i) * 0.4f;
            copies[i].turn[0] = copies[i].turn[3] = std::cos(a);
            copies[i].turn[1] = -std::sin(a);
            copies[i].turn[2] = std::sin(a);
            copies[i].opacity = 0.6f;
        }
        params.copies = copies;
        renderer.max_tile = 2048;
        const Frame whole = render_direct(host, renderer, mesh, params, report);
        renderer.reset();
        renderer.max_tile = 128;
        const Frame split = render_direct(host, renderer, mesh, params, report);
        const Difference d = differ(whole, split);
        check(whole.ok && split.ok && report.tiles > 20 && report.drawn_tiles < report.tiles && d.worst < 0.26f && d.count < 60, "タイルに分けると絵が変わる (%d 画素、最大 %.3f、タイル %d 枚)", d.count,
              d.worst, report.tiles);
        renderer.reset();
    }
}

void repeat_cost(FakeHost& host, Panel& p) {
    // 重さの目安 (GPU の代わりに CPU で描くので、実機の重さではない)。ログの行も見る
    struct Case {
        const char* name;
        std::vector<std::pair<const wchar_t*, double>> values;
        int dash;
    };
    const Case cases[] = {{"200 本 (回転)", {{L"リピーター::回転", 1.8}}, 0},
                          {"200 本 (平行)", {{L"リピーター::平行", 1.5}}, 0},
                          {"200 本 (星の平行。実機の D3)", {{L"リピーター::平行", 1}, {L"幅", 900}, {L"高さ", 900}}, 0},
                          {"200 本 (平行と破線)", {{L"リピーター::平行", 1.5}}, 1},
                          {"200 本 (全部)",
                           {{L"リピーター::平行", 1.5},
                            {L"リピーター::X", -1.5},
                            {L"リピーター::Y", -1.5},
                            {L"リピーター::回転", -1.5},
                            {L"リピーター::時間", -1.501},
                            {L"リピーター::トリム", -1.5},
                            {L"リピーター::色相", -1.5},
                            {L"リピーター::ランダム", 100},
                            {L"リピーター::シード", 9999}},
                           1}};
    for (const Case& c : cases) {
        p.reset();
        p.track(L"太さ") = 8;
        p.rainbow();
        p.select(L"破線") = c.dash;
        const bool star = c.values.size() == 3;
        p.select(L"種類") = star ? 1 : 0;
        p.select(L"図形") = static_cast<int>(ShapeKind::Star);
        p.tick(L"リピーター::対称") = !star;
        p.track(L"リピーター::数") = 200;
        p.track(L"リピーター::不透明度") = 98;
        for (const auto& [name, value] : c.values) p.track(name) = value;
        for (int i = 0; i < 3; ++i) {  // 動かしている間の重さ (初めの 1 回は、作り直しの分だけ重い)
            p.track(L"色::オフセット") = i * 10;
            host.render();
        }
        host.item<FILTER_ITEM_CHECK>(L"ログ出力")->value = true;
        host.log.clear();
        p.track(L"色::オフセット") = 1;
        host.render();
        for (const std::wstring& l : host.log) {
            check(l.size() < 1000, "ログの行が長すぎる (%zu 文字)", l.size());
            std::printf("%s: ", c.name);
            print_utf8("log", l);
        }
    }
}

}  // namespace

void repeat_limits(FakeHost& host) {
    Panel p{host};
    p.reset();
    count_samples(host);
    quality(host, p);
    tiles(host);
    repeat_cost(host, p);
    extremes(host, p);
    host.reset();
}

}  // namespace stroke::host_test
