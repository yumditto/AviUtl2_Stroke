// S4 の場面: 破線とリピーター (docs/s4-dash-repeater.md)
#include "panel.hpp"

namespace stroke::host_test {

namespace {

Layout dash_layout(DashMode mode, const StrokeStyle& style) {
    Layout l;
    l.dash.mode = mode;
    l.dash.start_cap = style.start != Cap::Butt;
    l.dash.end_cap = style.end != Cap::Butt;
    return l;
}

void dash_scenes(FakeHost& host, Panel& p) {
    const Path s_curve = to_path(PathData{});
    // 端 3 種 × 破線・点線
    const wchar_t* const files[] = {L"70_dash_round.png", L"70_dash_square.png", L"70_dash_butt.png"};
    for (int cap = 0; cap < 3; ++cap) {
        p.reset();
        p.track(L"太さ") = 24;
        p.select(L"破線") = 1;
        p.select(L"破線::端") = cap + 1;
        StrokeStyle style = p.style();
        style.start = style.end = static_cast<Cap>(cap);
        const Frame f = host.render();
        save(f, files[cap]);
        check_mesh("破線", f, s_curve, style, 0.25f, 1, false, dash_layout(DashMode::Dash, style));
    }
    p.reset();
    p.track(L"太さ") = 24;
    p.select(L"破線") = 2;
    p.track(L"破線::間隔") = 14;
    p.rainbow();
    Frame f = host.render();
    save(f, L"71_dots.png");
    Layout dots = dash_layout(DashMode::Dot, p.style());
    dots.dash.gap = 14;
    check_mesh("点線", f, s_curve, p.style(), 0.25f, 1, false, dots);

    // 半透明でも、粒の中は濃くならない
    p.track(L"不透明度") = 40;
    f = host.render();
    check(std::all_of(f.picture.pixels.begin(), f.picture.pixels.end(), [](const Pixel& c) { return c.a <= 0.401f; }), "半透明の点線の中が濃い");

    // 角をまたぐ破線 (四角・個数で割る)
    p.reset();
    p.select(L"種類") = 1;
    p.select(L"図形") = static_cast<int>(ShapeKind::Rectangle);
    p.track(L"幅") = p.track(L"高さ") = 240;
    p.select(L"角") = static_cast<int>(Join::Miter);
    p.select(L"始点の端") = p.select(L"終点の端") = static_cast<int>(Cap::Butt);
    p.select(L"破線") = 1;
    p.select(L"破線::単位") = 1;
    p.track(L"破線::個数") = 12;
    p.track(L"破線::割合") = 50;
    f = host.render();
    save(f, L"72_square.png");
    {
        Layout l = dash_layout(DashMode::Dash, p.style());
        l.dash.unit = DashUnit::Count;
        l.dash.count = 12;
        l.dash.share = 0.5;
        check_mesh("角をまたぐ破線", f, {make_shape({ShapeKind::Rectangle, 240, 240})}, p.style(), 0.25f, 1, false, l);
    }

    // 粒ごとの太さと色
    p.reset();
    p.track(L"太さ") = 30;
    p.rainbow();
    p.select(L"破線") = 1;
    p.track(L"破線::長さ") = 90;
    p.track(L"破線::間隔") = 12;
    p.select(L"色::基準") = 2;
    f = host.render();
    save(f, L"73_each_color.png");
    p.select(L"太さ::モード") = 3;
    p.select(L"太さ::プロファイル") = 1;
    p.select(L"太さ::範囲") = 2;
    save(host.render(), L"73_each_leaf.png");
    // 点線では、円の左端から右端まで
    p.reset();
    PathData& line = host.data(0);
    set_points(line, {pt(-200, 0), pt(200, 0)});
    p.track(L"太さ") = 60;
    p.select(L"破線") = 2;
    p.track(L"破線::間隔") = 40;
    p.select(L"色::基準") = 2;
    set_colors(p.color(), {{0x000000, 0}, {0xffffff, 100}});
    p.select(L"色::補間") = static_cast<int>(ColorMix::Linear);
    f = host.render();
    {
        float worst = 0;
        for (int x = -26; x < 26; ++x) {
            const Pixel& c = f.picture.at(static_cast<int>(static_cast<float>(x) - f.left()), static_cast<int>(-f.top()));
            worst = std::max(worst, std::abs(srgb_to_linear(c.r) - (static_cast<float>(x) + 230.5f - 200.0f) / 60.0f));
        }
        const int middle = static_cast<int>(-200.0f - f.left());
        worst = 0;
        for (int x = -26; x < 26; ++x) {
            const float want = (static_cast<float>(x) + 30.5f) / 60.0f;
            worst = std::max(worst, std::abs(srgb_to_linear(f.picture.at(middle + x, static_cast<int>(-f.top())).r) - want));
        }
        check(worst < 0.01f, "点の中の色が %.3f 違う", worst);
    }

    // 0.1px の点線: 消えたり、濃くなりすぎたりしない
    p.track(L"太さ") = 0.1;
    p.track(L"破線::間隔") = 3.9;
    p.select(L"色::基準") = 0;
    set_colors(p.color(), {{0xffffff}});
    f = host.render();
    {
        double sum = 0;
        for (const Pixel& c : f.picture.pixels) sum += c.a;
        const double want = 101 * 3.14159265 * 0.05 * 0.05;
        // 1px より小さい粒は、直径 1px の円を薄くして描く。縁の帯の分だけ広いので、少し濃い側になる
        check(f.ok && sum > want * 0.8 && sum < want * 1.6, "0.1px の点線の濃さの合計が %.3f (正解 %.3f)", sum, want);
    }
    // 細かすぎる破線は、薄い線
    p.track(L"太さ") = 20;
    p.select(L"破線") = 1;
    p.select(L"破線::端") = 3;
    p.track(L"破線::長さ") = p.track(L"破線::間隔") = 0.1;
    f = host.render();
    check(f.ok && std::abs(f.picture.at(f.picture.width / 2, f.picture.height / 2).a - 0.5f) < 0.01f, "0.1px ごとの破線が、半分の濃さにならない");

    // 書き順の途中でも、画像の大きさが変わらず、粒の場所が動かない
    p.reset();
    p.select(L"破線") = 1;
    const Frame whole = host.render();
    for (int i = 1; i < 10; ++i) {
        p.track(L"トリム::終了") = i * 10;
        const Frame part = host.render();
        if (i == 5) save(part, L"74_write_50.png");
        check(part.picture.width == whole.picture.width && part.left() == whole.left(), "破線のトリムで画像の範囲が変わる");
    }
    p.track(L"トリム::終了") = 100;
    p.track(L"破線::オフセット") = 700;
    check(same(whole.picture, host.render().picture), "オフセット 700% で絵が変わる");
}

void repeat_basics(FakeHost& host, Panel& p) {
    // 置いた直後の線で「数」を増やすだけで、並んで見える
    host.reset();
    set_colors(p.color(), {{0xffffff}});
    p.track(L"リピーター::数") = 5;
    save(host.render(), L"79_first_touch.png");
    // 1 本なら、何を動かしても元の線のまま
    p.reset();
    const Frame plain = host.render();
    p.track(L"リピーター::X") = 50;
    p.track(L"リピーター::不透明度") = 10;
    check(same(plain.picture, host.render().picture), "数が 1 なのに、リピーターの値で絵が変わる");

    // まとめて描く方と、別々の形で描く方が、同じ絵になる
    struct Case {
        const char* name;
        double width, scale, rotation, line;
        int cap, pen;
        bool taper;
    };
    const Case cases[] = {{"回転", 100, 100, 15, 14, 0, 0, false}, {"太さと拡大", 80, 92, 10, 24, 0, 0, true},   {"太くする", 130, 100, 20, 10, 1, 0, true},
                          {"細い線", 70, 90, 12, 3, 0, 0, false},  {"切り落とし", 125, 95, 25, 16, 2, 0, true}, {"平のペン", 115, 95, 18, 20, 0, 1, true}};
    for (const Case& c : cases) {
        p.reset();
        p.track(L"太さ") = c.line;
        p.select(L"始点の端") = p.select(L"終点の端") = c.cap;
        p.select(L"ペン") = c.pen;
        if (c.taper) p.select(L"太さ::モード") = 1;
        p.rainbow();
        p.track(L"リピーター::数") = 5;
        p.track(L"リピーター::回転") = c.rotation;
        p.track(L"リピーター::太さ") = c.width;
        p.track(L"リピーター::拡大率") = c.scale;
        const Frame together = host.render();
        p.track(L"リピーター::トリム") = 1e-9;  // 形が違うことにする (絵は変わらない)
        const Frame apart = host.render();
        const Difference d = differ(together, apart);
        check(d.count < 40 && d.worst < 0.35f, "%s: まとめて描いた絵と、別々に描いた絵が違う (%d 画素、最大 %.3f、(%.0f, %.0f))", c.name, d.count, d.worst, d.x, d.y);
        if (&c == &cases[1]) save(together, L"80_scale_width.png");
        if (d.count >= 40 || d.worst >= 0.35f) {
            save(together, (L"NG_" + std::to_wstring(&c - cases) + L"_together.png").c_str(), 900, 900);
            save(apart, (L"NG_" + std::to_wstring(&c - cases) + L"_apart.png").c_str(), 900, 900);
        }
    }

    // 置き方: 3 本のうち、元の線は同じ場所にある
    p.reset();
    p.circle(100);
    p.track(L"リピーター::数") = 3;
    p.track(L"リピーター::X") = 200;
    p.track(L"リピーター::色相") = 120;
    p.track(L"リピーター::不透明度") = 50;
    set_colors(p.color(), {{0xff4000}});
    const Frame three = host.render();
    save(three, L"81_row.png", 700, 360);
    {
        const Frame one = [&] {
            p.track(L"リピーター::数") = 1;
            return host.render();
        }();
        const Difference d = differ(one, three, -100, 100);
        check(d.count < 10, "元の線が変わっている (%d 画素)", d.count);
        const int y = static_cast<int>(-50.0f - three.top());
        const Pixel second = three.picture.at(static_cast<int>(200.0f - three.left()), y), third = three.picture.at(static_cast<int>(400.0f - three.left()), y);
        // 赤橙 (色相 15 度) を 120 度ずつ回した色
        check(std::abs(second.a - 0.5f) < 0.002f && std::abs(second.g / second.a - 1.0f) < 0.01f && std::abs(second.b / second.a - 0.25f) < 0.01f && second.r < 0.01f,
              "2 本目の色が違う (%.3f, %.3f, %.3f, %.3f)", second.r, second.g, second.b, second.a);
        check(std::abs(third.a - 0.25f) < 0.002f && std::abs(third.b / third.a - 1.0f) < 0.01f && std::abs(third.r / third.a - 0.25f) < 0.01f, "3 本目の色が違う (%.3f, %.3f, %.3f, %.3f)", third.r,
              third.g, third.b, third.a);
    }
}

void overlap_scenes(FakeHost& host, Panel& p) {
    // 半透明のコピー: 1 本の中では濃くならず、重なった所だけが、重なった枚数の分だけ濃くなる
    struct Case {
        const char* name;
        ShapeKind kind;
        double width;
        int dash;
    };
    const Case cases[] = {{"8 の字", ShapeKind::Infinity, 24, 0}, {"星", ShapeKind::Star, 20, 0}, {"円", ShapeKind::Circle, 20, 0}, {"星の破線", ShapeKind::Star, 16, 1}, {"波の点線", ShapeKind::Wave, 14, 2}};
    for (const Case& c : cases) {
        p.reset();
        p.select(L"種類") = 1;
        p.select(L"図形") = static_cast<int>(c.kind);
        p.track(L"幅") = 300;
        p.track(L"高さ") = 240;
        p.track(L"太さ") = c.width;
        p.track(L"不透明度") = 50;
        p.select(L"破線") = c.dash;
        const Frame one = host.render();
        // 離れた所にもう 1 本置く。元の線の絵は、1 本だけのときと同じはず
        p.track(L"リピーター::数") = 2;
        p.track(L"リピーター::X") = 600;
        const Frame two = host.render();
        const Difference d = differ(one, two, -1e9f, 300);
        std::printf("コピーがあるときの、1 本だけのときとの差 (不透明度 50%%): %s 最大 %.3f (%.0f, %.0f)、0.05 より大きい画素 %d 個\n", c.name, d.worst, d.x, d.y, d.count);
        check(d.worst < 0.13f && d.count <= 40, "%s: コピーがあると、1 本の中が濃くなる (最大 %.3f、%d 画素)", c.name, d.worst, d.count);
    }
}

bool empty(const Frame& f) {
    return std::all_of(f.picture.pixels.begin(), f.picture.pixels.end(), [](const Pixel& c) { return c.a == 0.0f; });
}

// 範囲が足りずに、画像の端で切れているか。縁の帯の、一番薄い所だけは端の画素に入る
bool touches_edge(const Frame& f) {
    constexpr float kFaint = 0.06f;
    const Picture& p = f.picture;
    for (int x = 0; x < p.width; ++x) {
        if (p.at(x, 0).a > kFaint || p.at(x, p.height - 1).a > kFaint) return true;
    }
    for (int y = 0; y < p.height; ++y) {
        if (p.at(0, y).a > kFaint || p.at(p.width - 1, y).a > kFaint) return true;
    }
    return false;
}

void repeat_pictures(FakeHost& host, Panel& p) {
    const auto star = [&] {
        p.reset();
        p.select(L"種類") = 1;
        p.select(L"図形") = static_cast<int>(ShapeKind::Star);
        p.track(L"幅") = p.track(L"高さ") = 90;
        p.track(L"太さ") = 5;
        p.rainbow();
    };
    const auto shot = [&](const wchar_t* file, const char* name) {
        const Frame f = host.render();
        check(f.ok && !empty(f), "%s: 描けない", name);
        check(!touches_edge(f), "%s: 画像の端で切れている", name);
        save(f, file);
        return f;
    };
    // 平行コピー (閉じた線は外へ・内へ、開いた線は両側へ)
    star();
    p.track(L"リピーター::数") = 9;
    p.track(L"リピーター::平行") = 11;
    shot(L"82_parallel_star.png", "平行 (星)");
    p.track(L"幅") = p.track(L"高さ") = 330;
    p.track(L"リピーター::平行") = -11;
    shot(L"82_parallel_star_in.png", "平行 (星の内側)");
    p.reset();
    p.track(L"太さ") = 5;
    p.rainbow();
    p.track(L"リピーター::数") = 9;
    p.track(L"リピーター::平行") = 12;
    p.tick(L"リピーター::対称") = true;
    shot(L"82_parallel_mirror.png", "平行と対称");
    p.select(L"破線") = 1;
    p.track(L"破線::長さ") = 30;
    p.track(L"破線::間隔") = 10;
    p.track(L"リピーター::トリム") = 0;
    shot(L"82_parallel_dash.png", "平行と破線");

    // 回転・拡大・倍率
    star();
    p.track(L"リピーター::数") = 24;
    p.track(L"リピーター::回転") = 6;
    p.track(L"リピーター::拡大率") = 106;
    p.track(L"リピーター::不透明度") = 93;
    shot(L"83_spiral.png", "回転と拡大率");
    star();
    p.track(L"太さ") = 4;
    p.track(L"幅") = p.track(L"高さ") = 60;
    p.track(L"リピーター::数") = 9;
    p.tick(L"リピーター::対称") = true;
    p.track(L"リピーター::X") = 70;
    p.track(L"リピーター::倍率") = 88;
    p.track(L"リピーター::拡大率") = 85;
    shot(L"83_mirror_growth.png", "対称と倍率");

    // トリムと色相
    p.reset();
    p.track(L"太さ") = 6;
    set_colors(p.color(), {{0xff4030}});
    p.track(L"トリム::終了") = 40;
    p.track(L"リピーター::数") = 14;
    p.track(L"リピーター::Y") = -9;
    p.track(L"リピーター::トリム") = 4;
    p.track(L"リピーター::色相") = 12;
    shot(L"84_trim_hue.png", "トリムと色相");

    // ランダム
    star();
    p.track(L"幅") = p.track(L"高さ") = 40;
    p.track(L"リピーター::数") = 60;
    p.tick(L"リピーター::対称") = true;
    p.track(L"リピーター::X") = 9;
    p.track(L"リピーター::Y") = 4;
    p.track(L"リピーター::回転") = 0;
    p.track(L"リピーター::ランダム") = 100;
    const Frame a = shot(L"85_random.png", "ランダム");
    p.track(L"リピーター::シード") = 1;
    const Frame b = host.render();
    check(!same(a.picture, b.picture), "シードを変えても、ランダムの絵が変わらない");
    p.track(L"リピーター::シード") = 0;
    check(same(a.picture, host.render().picture), "シードを戻しても、同じ絵に戻らない");
    host.reference_frame = true;
    check(same(a.picture, host.render().picture), "参照フレームの描画で、ランダムの絵が変わる");
    host.reference_frame = false;
}

void time_scenes(FakeHost& host, Panel& p) {
    // 時間: 2 本目は、0.5 秒前の値で描いた線と同じになる
    struct Case {
        const char* name;
        std::vector<const wchar_t*> tracks;
        std::vector<std::function<double(double)>> moves;
    };
    const auto line = [](double at0, double per_frame) { return [=](double f) { return at0 + per_frame * f; }; };
    const Case cases[] = {
        {"トリム", {L"トリム::終了"}, {line(0, 1)}},
        {"図形の大きさと太さ", {L"幅", L"太さ"}, {line(60, 2), line(4, 0.2)}},
        {"破線と色のずれ", {L"破線::オフセット", L"色::オフセット"}, {line(0, 1.5), line(0, 0.5)}},
        {"ねじれ", {L"終点のねじれ"}, {line(0, 5)}},
    };
    for (const Case& c : cases) {
        p.reset();
        p.circle(160);
        p.rainbow();
        p.select(L"破線") = c.tracks[0] == std::wstring(L"破線::オフセット") ? 1 : 0;
        p.select(L"ペン") = c.tracks[0] == std::wstring(L"終点のねじれ") ? 1 : 0;
        for (std::size_t i = 0; i < c.tracks.size(); ++i) {
            p.track(c.tracks[i]);  // 項目があるかを見る
            host.moves[c.tracks[i]] = c.moves[i];
        }
        host.frame = 60;
        p.track(L"リピーター::数") = 2;
        p.track(L"リピーター::時間") = 0.5;
        p.track(L"リピーター::X") = 600;
        host.asked = 0;
        const Frame both = host.render();
        check(host.asked > 0 && host.asked <= 8, "%s: 前の値を %d 回聞いた", c.name, host.asked);
        p.track(L"リピーター::数") = 1;
        host.frame = 30;
        const Frame past = host.render();
        host.frame = 60;
        const Frame now = host.render();
        check(!same(past.picture, now.picture), "%s: 動く設定になっていない", c.name);
        // 2 本目 (右) を左へ 600 動かして比べる
        Frame moved = past;
        moved.param.cx -= 600;
        const Difference d1 = differ(both, now, -400, 299), d2 = differ(both, moved, 301, 1200);
        check(d1.worst < 0.13f && d1.count < 20, "%s: 今の線が違う (最大 %.3f、%d 画素)", c.name, d1.worst, d1.count);
        check(d2.worst < 0.13f && d2.count < 20, "%s: 0.5 秒前の線が違う (最大 %.3f、%d 画素)", c.name, d2.worst, d2.count);
    }
    // 線が出てくる様子がずれて続く
    p.reset();
    p.track(L"太さ") = 6;
    p.rainbow();
    host.moves[L"トリム::終了"] = [](double f) { return std::min(f * 2.0, 100.0); };
    host.frame = 60;
    p.track(L"リピーター::数") = 20;
    p.track(L"リピーター::Y") = 9;
    p.track(L"リピーター::時間") = 0.05;
    save(host.render(), L"86_time.png");
    // 値を読めない本体でも、今の値で描いて、1 度だけ知らせる
    host.no_past = true;
    host.warnings.clear();
    check(host.render().ok, "前の時間の値を読めないと描けない");
    host.render();
    check(std::count_if(host.warnings.begin(), host.warnings.end(), [](const std::wstring& l) { return l.find(L"ほかの時間の値を読めない") != std::wstring::npos; }) == 1, "読めないことの知らせが 1 度でない");
    host.no_past = false;
}

void stack_scenes(FakeHost& host, Panel& p) {
    // 同じ場所に重ねた半透明の線は、枚数の分だけ濃くなる。まとめて描く方と、別々の形で描く方の両方
    for (const bool apart : {false, true}) {
        for (const int count : {2, 5, 130}) {  // 130 は、1 回で描く本数 (100) をまたぐ
            p.reset();
            p.circle(200);
            p.track(L"太さ") = 40;
            p.track(L"リピーター::数") = count;
            p.track(L"リピーター::不透明度") = 97;
            p.track(L"リピーター::X") = 1e-6;
            if (apart) p.track(L"リピーター::トリム") = 1e-9;
            p.select(L"始点の端") = 2;
            p.track(L"不透明度") = 20;
            const Frame f = host.render();
            double through = 1;
            for (int k = 0; k < count; ++k) through *= 1.0 - 0.2 * std::pow(0.97, k);
            const float a = f.picture.at(static_cast<int>(100.0f - f.left()), static_cast<int>(3.0f - f.top())).a;
            check(std::abs(a - (1.0 - through)) < 0.004, "%d 枚重ねた濃さが %.4f (正解 %.4f)%s", count, a, 1.0 - through, apart ? " 別々の形" : "");
        }
    }
}

}  // namespace

void repeat_scenes(FakeHost& host) {
    Panel p{host};
    p.reset();
    count_samples(host);
    dash_scenes(host, p);
    repeat_basics(host, p);
    overlap_scenes(host, p);
    repeat_pictures(host, p);
    time_scenes(host, p);
    stack_scenes(host, p);
    host.reset();
}

}  // namespace stroke::host_test
