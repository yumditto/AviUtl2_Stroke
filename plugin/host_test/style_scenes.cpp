// S2 の場面: 太さ・色・トリム (docs/s2-width-color-trim.md)。正解は、表も GPU も使わない別の計算で出す
#include <functional>

#include "kit.hpp"

namespace stroke::host_test {

namespace {

struct Items {
    FILTER_ITEM_SELECT *source, *shape, *start_cap, *end_cap, *join, *pen, *mode, *profile, *width_along, *basis, *mix, *quality;
    FILTER_ITEM_TRACK *shape_width, *shape_height, *width, *opacity, *start, *middle, *middle_at, *end, *offset, *repeat, *blend, *hue, *glow, *morph, *trim_start,
        *trim_end, *trim_offset;
    FILTER_ITEM_CHECK *even, *second_use, *mirror, *loop, *trim_loop, *log;
    ColorList *color, *second;
    bool ok = true;

    explicit Items(FakeHost& host) {
        const auto get = [&](auto*& p, const wchar_t* name) {
            p = host.item<std::remove_pointer_t<std::remove_reference_t<decltype(p)>>>(name);
            ok = ok && p;
            if (!p) print_utf8("項目が無い", name);
        };
        get(source, L"種類");
        get(shape, L"図形");
        get(shape_width, L"幅");
        get(shape_height, L"高さ");
        get(width, L"太さ");
        get(pen, L"ペン");
        get(start_cap, L"始点の端");
        get(end_cap, L"終点の端");
        get(join, L"角");
        get(opacity, L"不透明度");
        get(mode, L"太さ::モード");
        get(start, L"太さ::始点");
        get(middle, L"太さ::中間");
        get(middle_at, L"太さ::中間の位置");
        get(end, L"太さ::終点");
        get(profile, L"太さ::プロファイル");
        get(width_along, L"太さ::範囲");
        get(color, L"色");
        get(even, L"色::等間隔");
        get(second_use, L"色::色2を使う");
        get(second, L"色::色2");
        get(morph, L"色::色2の割合");
        get(basis, L"色::基準");
        get(offset, L"色::オフセット");
        get(repeat, L"色::繰り返し");
        get(mirror, L"色::ミラー");
        get(loop, L"色::ループ");
        get(blend, L"色::ブレンド");
        get(mix, L"色::補間");
        get(hue, L"色::色相");
        get(glow, L"色::発光");
        get(trim_start, L"トリム::開始");
        get(trim_end, L"トリム::終了");
        get(trim_offset, L"トリム::オフセット");
        get(trim_loop, L"トリム::ループ");
        get(quality, L"品質");
        get(log, L"ログ出力");
    }

    void reset() {
        source->value = 0;
        shape->value = 1;
        shape_width->value = shape_height->value = 400;
        width->value = 20;
        pen->value = start_cap->value = end_cap->value = mode->value = profile->value = width_along->value = basis->value = mix->value = quality->value = 0;
        join->value = 1;
        opacity->value = start->value = middle->value = blend->value = trim_end->value = 100;
        middle_at->value = 50;
        end->value = morph->value = offset->value = hue->value = glow->value = trim_start->value = trim_offset->value = 0;
        repeat->value = 1;
        even->value = second_use->value = mirror->value = loop->value = log->value = false;
        trim_loop->value = true;
        set_colors(color, {{0xffffff}});
        set_colors(second, {{0xffffff}});
    }

    StrokeStyle style() const {
        StrokeStyle s;
        s.width = static_cast<float>(width->value);
        s.pen = static_cast<Pen>(pen->value);
        s.start = static_cast<Cap>(start_cap->value);
        s.end = static_cast<Cap>(end_cap->value);
        s.join = static_cast<Join>(join->value);
        return s;
    }
    Layout layout() const {
        Layout l;
        l.trim = {trim_start->value / 100, trim_end->value / 100, trim_offset->value / 100, trim_loop->value};
        l.width = {static_cast<WidthMode>(mode->value), start->value / 100, middle->value / 100, end->value / 100, middle_at->value / 100,
                   static_cast<WidthProfile>(profile->value)};
        l.width_along = static_cast<Along>(width_along->value);
        l.color_along = basis->value == 1 ? Along::Visible : Along::Whole;
        return l;
    }
    static ColorStops stops(const ColorList& list) {
        ColorStops s;
        s.count = list.num;
        for (int i = 0; i < list.num; ++i) {
            const ColorList::VALUE& v = list.value[i];
            s.stops[static_cast<std::size_t>(i)] = {v.get_position() / 100, v.color.r, v.color.g, v.color.b, v.color.a};
        }
        return s;
    }
    Gradient gradient() const {
        Gradient g;
        static_cast<ColorStops&>(g) = stops(*color);
        g.even = even->value;
        if (second_use->value) {
            g.second = stops(*second);
            g.morph = static_cast<float>(morph->value / 100);
        }
        g.mix = static_cast<ColorMix>(mix->value);
        g.blend = static_cast<float>(blend->value / 100);
        g.hue = static_cast<float>(hue->value);
        g.loop = loop->value;
        return g;
    }
};

// 線の中の画素の色を、位置 at(x, y) から計算した色と比べる。境目では、1 画素の幅で平均した色が正解。
// ends = 線の端 (その先は端の色のまま)。戻り値は一番大きい差 (本体の画像の値で)
float check_colors(const char* name, const Frame& f, const Items& it, const std::function<double(double, double)>& at, double per_pixel, float slack) {
    const Gradient g = it.gradient();
    float worst = 0;
    int bad_x = 0, bad_y = 0, count = 0;
    const double turns = it.mirror->value ? 2 : 1, repeat = it.repeat->value * turns, offset = it.offset->value / 100 * turns;
    for (int y = 1; y + 1 < f.picture.height; ++y) {
        for (int x = 1; x + 1 < f.picture.width; ++x) {
            const Pixel& c = f.picture.at(x, y);
            const double t = at(static_cast<double>(f.left()) + x + 0.5, static_cast<double>(f.top()) + y + 0.5);
            if (!(t >= -9.0)) continue;  // 比べない所
            float want[4] = {};
            constexpr int kTaps = 64;
            for (int i = 0; i < kTaps; ++i) {
                const double u = std::clamp(t + per_pixel * ((i + 0.5) / kTaps - 0.5), 0.0, 1.0 - 1e-9) * repeat - offset, turn = std::floor(u);
                double v = u - turn;
                if (it.mirror->value && std::fmod(std::abs(turn), 2.0) == 1.0) v = 1 - v;
                const Rgba k = color_at(g, v);
                want[0] += k.r / kTaps;
                want[1] += k.g / kTaps;
                want[2] += k.b / kTaps;
                want[3] += k.a / kTaps;
            }
            ++count;
            const float a = want[3] * static_cast<float>(it.opacity->value / 100), glow = 1 + static_cast<float>(it.glow->value);
            float d = std::abs(c.a - a);
            const float got[3] = {c.r, c.g, c.b};
            for (int i = 0; i < 3; ++i) {
                // 1.0 を超える所は、比で比べる
                const float w = a > 0 ? linear_to_srgb(want[i] / want[3] * glow) * a : 0.0f;
                d = std::max(d, std::abs(got[i] - w) / std::max(w, 1.0f));
            }
            if (d <= worst) continue;
            worst = d;
            bad_x = x;
            bad_y = y;
        }
    }
    check(count > 100 && worst < slack, "%s: 色が %.3f 違う画素がある (%.0f, %.0f)。比べた画素 %d 個", name, worst, f.left() + static_cast<float>(bad_x),
          f.top() + static_cast<float>(bad_y), count);
    return worst;
}

}  // namespace

void style_scenes(FakeHost& host) {
    Items it(host);
    if (!it.ok) {
        check(false, "S2 の項目が足りない");
        return;
    }
    PathData data;
    host.set_data(L"形1", &data, sizeof(data));
    it.reset();
    count_samples(host);
    const Path s_curve = to_path(PathData{});

    // --- 太さ ---
    it.width->value = 60;
    const wchar_t* const profile_files[] = {L"30_width_tear.png",    L"30_width_leaf.png",  L"30_width_brush.png",
                                            L"30_width_tapered.png", L"30_width_swell.png", L"30_width_pulse.png"};
    it.mode->value = 3;
    for (int i = 0; i < kWidthProfileCount; ++i) {
        it.profile->value = i;
        const Frame f = host.render();
        save(f, profile_files[i]);
        check_mesh("プロファイル", f, s_curve, it.style(), 0.25f, 1, false, it.layout());
    }
    for (int i = 0; i < 4; ++i) {
        it.mode->value = i < 2 ? 1 : 2;
        it.pen->value = i % 2;
        it.middle->value = i < 2 ? 100 : 30;
        it.end->value = i < 2 ? 0 : 100;
        const Frame f = host.render();
        save(f, i == 0 ? L"31_width_ends.png" : i == 1 ? L"31_width_ends_flat.png" : i == 2 ? L"31_width_three.png" : L"31_width_three_flat.png");
        check_mesh(i < 2 ? "始終" : "始中終", f, s_curve, it.style(), 0.25f, 1, false, it.layout());
    }

    // --- 色: まっすぐな線の上で、位置 = x ---
    it.reset();
    it.width->value = 40;
    it.start_cap->value = it.end_cap->value = static_cast<int>(Cap::Butt);
    set_points(data, {pt(-250, 0), pt(250, 0)});
    const auto along = [](double x, double y) { return std::abs(y) < 18 && std::abs(x) < 249 ? (x + 250) / 500 : -10; };
    const auto rainbow = [&] { set_colors(it.color, {{0xff3050, 0}, {0xffc020, 35}, {0x20c0ff, 70}, {0x6030ff, 100}}); };
    rainbow();
    const char* const mix_names[] = {"Oklab", "OkLCh", "リニアRGB", "sRGB", "HSL"};
    const wchar_t* const mix_files[] = {L"40_mix_oklab.png", L"40_mix_oklch.png", L"40_mix_linear.png", L"40_mix_srgb.png", L"40_mix_hsl.png"};
    for (int i = 0; i < kColorMixCount; ++i) {
        it.mix->value = i;
        const Frame f = host.render();
        save(f, mix_files[i]);
        check_colors(mix_names[i], f, it, along, 1 / 500.0, 0.006f);
    }
    it.mix->value = 0;
    for (const double blend : {0.0, 30.0}) {
        it.blend->value = blend;
        for (const double offset : {0.0, 12.34, -250.0}) {
            it.offset->value = offset;
            const Frame f = host.render();
            if (blend == 0 && offset == 0) save(f, L"41_stripes.png");
            check_colors("縞", f, it, along, 1 / 500.0, 0.05f);  // 境目の画素は、表の 1 段の分だけ違う
        }
    }
    it.blend->value = 100;
    for (int i = 0; i < 4; ++i) {
        it.mirror->value = (i & 1) != 0;
        it.loop->value = (i & 2) != 0;
        it.repeat->value = 3;
        it.offset->value = 20;
        const Frame f = host.render();
        save(f, i == 0 ? L"42_repeat.png" : i == 1 ? L"42_repeat_mirror.png" : i == 2 ? L"42_repeat_loop.png" : L"42_repeat_mirror_loop.png");
        check_colors("繰り返し", f, it, along, 1 / 500.0, 0.02f);
    }
    it.mirror->value = it.loop->value = false;
    it.repeat->value = 1;
    it.offset->value = 0;
    // 等間隔: リストの位置に関係なく、並びの順で割り当てる
    {
        set_colors(it.color, {{0xff3050, 0}, {0xffc020, 50}, {0x20c0ff, 100}});
        const Frame want = host.render();
        set_colors(it.color, {{0xff3050, 0}, {0xffc020, 33.33f}, {0x20c0ff, 66.67f}});  // 本体が色を足したときの位置 (実機のログ)
        const Frame before = host.render();
        it.even->value = true;
        const Frame got = host.render();
        check(same(want.picture, got.picture) && !same(want.picture, before.picture), "等間隔にした絵が、等間隔の位置を入れた絵と違う");
        it.even->value = false;
    }
    // 色2: 割合で、色と位置が動く
    {
        const auto first = [&](ColorList* list) { set_colors(list, {{0xff3050, 0}, {0xffc020, 15}, {0x20c0ff, 30}, {0x6030ff, 100}}); };
        const auto last = [&](ColorList* list) { set_colors(list, {{0xff3050, 0}, {0xffc020, 65}, {0x20c0ff, 90}, {0x6030ff, 100}}); };
        first(it.color);
        const Frame a = host.render();
        last(it.color);
        const Frame b = host.render();
        first(it.color);
        last(it.second);
        it.morph->value = 100;
        check(same(host.render().picture, a.picture), "「色2を使う」がオフなのに、色2 が出る");
        it.second_use->value = true;
        check(same(host.render().picture, b.picture), "割合 100 が、色2 だけの絵と違う");
        it.morph->value = 0;
        check(same(host.render().picture, a.picture), "割合 0 が、色だけの絵と違う");
        it.morph->value = 50;
        const Frame f = host.render();
        check_colors("色2 の途中", f, it, along, 1 / 500.0, 0.006f);
        set_colors(it.color, {{0xff3050, 0}, {0xffc020, 40}, {0x20c0ff, 60}, {0x6030ff, 100}});
        it.second_use->value = false;
        // 位置は計算で出すので、最後の桁は違ってよい (8 ビットの半段より小さい差まで)
        const float d = apart(host.render().picture, f.picture);
        check(d < 0.002f, "割合 50 の位置が、真ん中の位置でない (差 %.5f)", d);
        it.morph->value = 0;
    }
    // 透明を含む
    set_colors(it.color, {{0xff4000, 0, 0}, {0xff4000, 40, 255}, {0x0060ff, 100, 0}});
    it.opacity->value = 70;
    Frame f = host.render();
    save(f, L"43_transparent.png");
    check_colors("透明を含む", f, it, along, 1 / 500.0, 0.006f);
    it.opacity->value = 100;
    // 色相と発光
    rainbow();
    it.hue->value = 100;
    it.glow->value = 2;
    f = host.render();
    check_colors("発光 2", f, it, along, 1 / 500.0, 0.006f);
    check(std::any_of(f.picture.pixels.begin(), f.picture.pixels.end(), [](const Pixel& p) { return p.r > 1.3f; }), "発光で 1.0 を超えない");
    it.hue->value = it.glow->value = 0;

    // --- 色の基準 ---
    it.trim_start->value = 20;
    it.trim_end->value = 60;
    const auto cut = [](double x, double y) { return std::abs(y) < 18 && x > -148 && x < 48; };
    f = host.render();
    check_colors("トリム + パス全体", f, it, [&](double x, double y) { return cut(x, y) ? (x + 250) / 500 : -10; }, 1 / 500.0, 0.006f);
    it.basis->value = 1;
    f = host.render();
    save(f, L"44_visible.png");
    check_colors("トリム + 見えている範囲", f, it, [&](double x, double y) { return cut(x, y) ? (x + 150) / 200 : -10; }, 1 / 200.0, 0.006f);
    it.basis->value = 3;  // 線の見た目の左端から右端まで (太さの分を含む)。トリムで変わらない
    f = host.render();
    check_colors("画面のX", f, it, [&](double x, double y) { return cut(x, y) ? (x + 270) / 540 : -10; }, 1 / 540.0, 0.006f);
    it.basis->value = 4;
    f = host.render();
    check_colors("画面のY", f, it, [&](double x, double y) { return cut(x, y) ? (y + 20) / 40 : -10; }, 1 / 40.0, 0.03f);
    it.reset();

    // --- 色: 円の上で、位置 = 角度。閉じ目 (真上) の外でも中でも合う ---
    it.source->value = 1;
    it.shape_width->value = it.shape_height->value = 280;
    it.width->value = 50;
    set_colors(it.color, {{0xff3050, 0}, {0xffc020, 25}, {0x20c070, 50}, {0x3060ff, 75}});
    it.loop->value = true;
    const auto angle = [](double x, double y) {
        const double t = std::atan2(x, -y) / (2 * 3.14159265358979);
        const double r = std::hypot(x, y);
        return r > 118 && r < 162 && std::abs(x) > 1 ? t - std::floor(t) : -10;
    };
    f = host.render();
    save(f, L"45_ring_loop.png");
    check_colors("円のループ", f, it, angle, 1 / 880.0, 0.012f);
    it.loop->value = false;
    f = host.render();
    save(f, L"45_ring_seam.png");
    check_colors("円の閉じ目", f, it, angle, 1 / 880.0, 0.012f);
    it.trim_offset->value = 37;
    const Frame turned = host.render();
    check(same(f.picture, turned.picture), "全部が見えていて「パス全体」なのに、トリムのオフセットで絵が変わる");
    it.trim_offset->value = 0;

    // --- 交差: 後から描いた線が上。色が混ざらない ---
    it.reset();
    it.source->value = 1;
    it.shape->value = static_cast<int>(ShapeKind::Infinity);
    it.shape_width->value = 460;
    it.shape_height->value = 220;
    it.width->value = 50;
    set_colors(it.color, {{0xffe040, 0}, {0xff2060, 50}, {0x2040ff, 100}});
    f = host.render();
    save(f, L"46_crossing.png");
    {
        // 真ん中は、書き始め (黄) → 途中 (赤) → 書き終わり (青) の 3 回通る。書き終わる少し前の所を見る
        const FlatContour line = flatten({make_shape({ShapeKind::Infinity, 460, 220})}, 0.05, 25).at(0);
        const Vec3 near_end = line.points[line.points.size() - 2].p;
        const Pixel& c = f.picture.at(static_cast<int>(near_end.x - f.left()), static_cast<int>(near_end.y - f.top()));
        check(c.a == 1.0f && c.b > 0.95f && c.r < 0.3f, "交差の真ん中が、後から描いた色でない (%.3f, %.3f, %.3f, α %.5f)", c.r, c.g, c.b, c.a);
        // 途中だけを描いた絵と、全部を描いた絵で、赤い線の中の色が同じ (下の黄色い線の縁が混ざらない)
        it.trim_start->value = 30;
        it.trim_end->value = 70;
        const Frame middle = host.render();
        const auto inside = [&](int x, int y) { return middle.picture.at(x, y).a == 1.0f; };
        int mixed = 0, compared = 0;
        for (int y = 1; y + 1 < f.picture.height; ++y) {
            for (int x = 1; x + 1 < f.picture.width; ++x) {
                // 書き終わり (青) が上に乗る所は比べない (青い端の角は、上へ 16px まで出る)
                if (f.top() + static_cast<float>(y) > -17 || !inside(x, y) || !inside(x - 1, y) || !inside(x + 1, y) || !inside(x, y - 1) || !inside(x, y + 1)) continue;
                ++compared;
                if (std::abs(middle.picture.at(x, y).g - f.picture.at(x, y).g) > 0.01f) ++mixed;
            }
        }
        check(mixed == 0 && compared > 1000, "上の線の中に、下の線の色が %d / %d 画素混ざる", mixed, compared);
    }

    // --- トリム ---
    it.reset();
    it.width->value = 30;
    data = kPlaced;
    rainbow();
    int width = 0, height = 0;
    for (int i = 0; i <= 10; ++i) {
        it.trim_end->value = i * 10;
        f = host.render();
        if (i == 3) save(f, L"50_write_30.png");
        if (i == 6) save(f, L"50_write_60.png");
        if (i == 0) {
            check(f.ok && std::all_of(f.picture.pixels.begin(), f.picture.pixels.end(), [](const Pixel& p) { return p.a == 0.0f; }), "トリム 0-0 で何かが描かれる");
            width = f.picture.width;
            height = f.picture.height;
            continue;
        }
        check(f.picture.width == width && f.picture.height == height, "トリムで画像の大きさが変わる (%dx%d → %dx%d)", width, height, f.picture.width, f.picture.height);
        check_mesh("書き順", f, s_curve, it.style(), 0.25f, 1, false, it.layout());
    }
    it.trim_end->value = 40;
    it.mode->value = 1;
    it.start->value = 0;
    it.end->value = 100;
    it.width_along->value = 1;
    it.basis->value = 1;
    for (const bool loop : {true, false}) {
        it.trim_loop->value = loop;
        for (const double offset : {-20.0, 80.0, 1000.0}) {
            it.trim_offset->value = offset;
            f = host.render();
            if (offset == 80.0) save(f, loop ? L"51_comet_loop.png" : L"51_comet.png");
            check_mesh("トリムのオフセット", f, s_curve, it.style(), 0.25f, 1, false, it.layout());
        }
    }
    it.reset();
    it.source->value = 1;
    it.shape->value = static_cast<int>(ShapeKind::Rectangle);
    it.shape_width->value = it.shape_height->value = 240;
    it.join->value = static_cast<int>(Join::Miter);
    it.start_cap->value = it.end_cap->value = static_cast<int>(Cap::Butt);
    it.width->value = 40;
    it.trim_end->value = 50;
    it.trim_offset->value = 70;
    f = host.render();
    save(f, L"52_square_wrap.png");
    const Path square{make_shape({ShapeKind::Rectangle, 240, 240})};
    check_mesh("閉じ目をまたぐトリム", f, square, it.style(), 0.25f, 1, false, it.layout());

    // --- 品質: プレビューと最高で、色と形が同じ ---
    it.reset();
    data = kPlaced;
    it.width->value = 60;
    it.mode->value = 3;
    it.profile->value = 2;
    rainbow();
    it.blend->value = 40;
    it.quality->value = 1;
    const Frame preview = host.render();
    save(preview, L"53_preview.png");
    it.quality->value = 2;
    const Frame best = host.render();
    save(best, L"53_best.png");
    check(preview.picture.width == best.picture.width && preview.left() == best.left(), "品質で画像の範囲が変わる");
    {
        float solid = 0;
        for (std::size_t i = 0; i < std::min(preview.picture.pixels.size(), best.picture.pixels.size()); ++i) {
            const Pixel &p = preview.picture.pixels[i], &q = best.picture.pixels[i];
            if (p.a == 1.0f && q.a == 1.0f) solid = std::max({solid, std::abs(p.r - q.r), std::abs(p.g - q.g), std::abs(p.b - q.b)});
        }
        check(solid < 0.03f, "品質で色が変わる (%.4f)", solid);
    }

    // --- 発光: 1.0 を大きく超える線でも、画面 (1.0 で頭打ち) で縁がなめらか ---
    it.reset();
    it.width->value = 6;
    it.glow->value = 7;  // 明るさ 8 倍
    set_points(data, {pt(-250, -18), pt(250, 14)});
    for (const bool fine : {false, true}) {
        it.quality->value = fine ? 2 : 1;
        f = host.render();
        save(f, fine ? L"60_glow_best.png" : L"60_glow_preview.png");
        const Line line{-250, -18, 250, 14, 6};
        double sum = 0;
        int count = 0, early = 0;
        for (int y = 0; y < f.picture.height; ++y) {
            for (int x = 0; x < f.picture.width; ++x) {
                const float want = true_coverage(line, f.left() + static_cast<float>(x), f.top() + static_cast<float>(y), 3);
                if (want <= 0.0f || want >= 1.0f) continue;
                const float shown = std::min(f.picture.at(x, y).r, 1.0f);
                if (want < 0.4f && shown > 0.9f) ++early;  // 半分も覆っていないのに、もう真っ白
                sum += (shown - want) * (shown - want);
                ++count;
            }
        }
        const double rms = std::sqrt(sum / std::max(count, 1));
        check(count > 500 && early == 0 && rms < 0.2, "発光 7 の縁: 正解との差 %.3f、早く白くなる画素 %d 個", rms, early);
        std::printf("発光 7 の縁の、画面での正解との差 (二乗平均): %s %.3f\n", fine ? "最高" : "プレビュー", rms);
    }

    // 色のある線。1.0 を超えても、比は変わらない (画面では 1.0 で頭打ちになるので、明るいほど白に近づく)
    it.reset();
    it.width->value = 24;
    data = kPlaced;
    set_colors(it.color, {{0xff3050, 0}, {0xff9020, 33}, {0x30d080, 66}, {0x3060ff, 100}});
    for (const int glow : {0, 3, 10}) {
        it.glow->value = glow;
        save(host.render(), glow == 0 ? L"62_glow_00.png" : glow == 3 ? L"62_glow_03.png" : L"62_glow_10.png");
    }

    // --- 端の値 ---
    it.reset();
    data = kPlaced;
    const Frame plain = host.render();
    it.trim_start->value = 100;
    it.trim_end->value = 0;  // 開始 > 終了でも、間 (全部) が見える
    check(same(plain.picture, host.render().picture), "開始 100・終了 0 が、全部にならない");
    it.reset();
    it.trim_offset->value = 1000;
    check(same(plain.picture, host.render().picture), "オフセット 1000% で絵が変わる");
    it.trim_loop->value = false;
    f = host.render();
    check(f.ok && std::all_of(f.picture.pixels.begin(), f.picture.pixels.end(), [](const Pixel& p) { return p.a == 0.0f; }), "ループなしのオフセット 1000% で何かが描かれる");
    it.reset();
    it.color->num = 0;
    check(same(plain.picture, host.render().picture), "色が 0 個のとき、白にならない");
    it.reset();
    it.repeat->value = 0;
    rainbow();
    check(host.render().ok, "繰り返し 0 で描けない");
    // 0.5px の、色が変わる線
    it.reset();
    it.width->value = 0.5;
    rainbow();
    f = host.render();
    save(f, L"61_thin_color.png");
    check_mesh("0.5px の線", f, s_curve, it.style(), 0.25f);

    // --- 本体のモーションブラーは、ほかの時間の絵を作るために何度も描かせる。その印があっても、同じ値なら同じ絵 ---
    const Frame normal = host.render();
    const PathData before = data;
    host.reference_frame = true;
    check(same(normal.picture, host.render().picture), "参照フレームの描画で絵が変わる");
    check(std::memcmp(&before, &data, sizeof(data)) == 0, "参照フレームの描画で、保存データが書き換わる");
    host.reference_frame = false;

    // --- 重さの目安 (CPU で描くので、実機の重さではない)。ログの行も見る ---
    it.reset();
    it.mode->value = 3;
    it.profile->value = 5;
    it.width->value = 80;
    set_colors(it.color, {{0xff3050, 0}, {0xffc020, 35}, {0x20c0ff, 70, 128}, {0x6030ff, 100}});
    it.log->value = true;
    host.log.clear();
    host.render();
    it.hue->value = 5;
    host.render();
    check(contains(host.log, L"4個 [ff3050 α255 位置0.00] [ffc020 α255 位置35.00] [20c0ff α128 位置70.00]"), "ログに色の並びが出ない");
    for (const std::wstring& l : host.log) {
        check(l.size() < 1000, "ログの行が長すぎる (%zu 文字)", l.size());
        print_utf8("log", l);
    }
    it.reset();
    host.log.clear();
    data = kPlaced;
    set_colors(it.color, {{0xffffff}});
}

}  // namespace stroke::host_test
