// 仮の本体で stroke.aux2 を動かすテスト
//
//   stroke_host_test.exe [--part shape|style|path|repeat|limits|source|effect|space|space_limits|soft|deform|overlap|overlap_cost|paint|blur|brush] [--out DIR] [--plugin FILE] [--built-in]
//     --part     shape = 線の形 (S1) まで、style = 太さ・色・トリム (S2)、path = パスの編集 (S3)、
//                repeat = 破線・リピーター (S4)、limits = その無茶な値と重さ、source = テキスト・SVG・軌跡・線の順番 (S5)、
//                effect = フィルタ効果 (S5)、space = 3D (S6)、space_limits = その無茶な値と重さ、
//                soft = 描き方「やわらか」(S7)、deform = 変形 (S7)、overlap = 線が重なる所の色 (S7)、overlap_cost = その重さ。無ければ全部
//     --out      描いた絵 (PNG) を書く所
//     --plugin   読み込む .aux2 (既定: この exe の隣の stroke.aux2)
//     --built-in シェーダがビルド時に作ったものでなければ失敗にする (CI の Windows 用)
//
// 終了コード: 0 = 全部 OK、1 = どれかが違う、2 = 動かせない
#include <windows.h>
#include <shellapi.h>

#include <chrono>
#include <limits>
#include <set>

#include "kit.hpp"

using namespace stroke;
using namespace stroke::host_test;

int main() {
    SetConsoleOutputCP(CP_UTF8);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::filesystem::path plugin;
    std::wstring part;
    bool built_in = false;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--out" && i + 1 < argc) g_out = argv[++i];
        else if (a == L"--part" && i + 1 < argc) part = argv[++i];
        else if (a == L"--plugin" && i + 1 < argc) plugin = argv[++i];
        else if (a == L"--built-in") built_in = true;
    }
    if (plugin.empty()) {
        wchar_t exe[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        plugin = std::filesystem::path(exe).parent_path() / L"stroke.aux2";
    }
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 2;

    FakeHost host;
    std::string error;
    if (!host.load(plugin.wstring(), error)) {
        std::printf("動かせません: %s\n", error.c_str());
        return 2;
    }
    if (part == L"style" || part == L"path" || part == L"repeat" || part == L"limits" || part == L"source" || part == L"effect" || part == L"space" || part == L"space_limits" ||
        part == L"soft" || part == L"deform" || part == L"overlap" || part == L"overlap_cost" || part == L"paint" || part == L"blur" || part == L"brush") {
        if (part == L"style") style_scenes(host);
        else if (part == L"path") path_scenes(host);
        else if (part == L"repeat") repeat_scenes(host);
        else if (part == L"source") source_scenes(host);
        else if (part == L"effect") effect_scenes(host);
        else if (part == L"space") space_scenes(host);
        else if (part == L"space_limits") space_limits(host);
        else if (part == L"soft") soft_scenes(host);
        else if (part == L"deform") deform_scenes(host);
        else if (part == L"overlap") overlap_scenes(host);
        else if (part == L"paint") paint_scenes(host);
        else if (part == L"blur") blur_scenes(host);
        else if (part == L"brush") brush_scenes(host);
        else if (part == L"overlap_cost") overlap_cost(host);
        else repeat_limits(host);
        host.unload();
        std::printf("%d 個の確認のうち %d 個が NG\n", g_checks, g_failures);
        return g_failures ? 1 : 0;
    }

    // --- 登録 ---
    FILTER_PLUGIN_TABLE* table = host.table();
    check(host.required_version() == 2012200, "必要な本体の版が %lu", host.required_version());
    check(std::wcscmp(table->name, L"ストローク") == 0, "名前が違う");
    check((table->flag & (FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT | FILTER_PLUGIN_TABLE::FLAG_USERDATA)) == table->flag &&
              (table->flag & FILTER_PLUGIN_TABLE::FLAG_INPUT) != 0,
          "フラグが違う");
    std::set<std::wstring> names, groups;
    for (void** p = table->items; *p; ++p) {
        const auto* head = static_cast<const LPCWSTR*>(*p);
        if (std::wcscmp(head[0], L"group") == 0) {
            check(groups.insert(head[1]).second, "同じ名前のグループがある");
            continue;
        }
        if (std::wcscmp(head[0], L"hiderule") == 0) {  // 隠す項目 (かグループ) と条件の項目の名前が、どちらもあるか
            check(names.count(head[1]) + groups.count(head[1]) >= 1 && names.count(head[2]) == 1, "隠す条件の項目の名前が違う");
            check(!host.item<LPCWSTR>(head[1]) || std::wcscmp(host.item<LPCWSTR>(head[1])[0], L"button") != 0, "ボタンに隠す条件が付いている");
            continue;
        }
        check(names.insert(head[1]).second, "同じ名前の項目がある");
    }
    auto* source = host.item<FILTER_ITEM_SELECT>(L"種類");
    auto* shape = host.item<FILTER_ITEM_SELECT>(L"図形");
    auto* shape_width = host.item<FILTER_ITEM_TRACK>(L"幅");
    auto* shape_height = host.item<FILTER_ITEM_TRACK>(L"高さ");
    auto* sides = host.item<FILTER_ITEM_TRACK>(L"角の数");
    auto* corner = host.item<FILTER_ITEM_TRACK>(L"丸み");
    auto* sweep = host.item<FILTER_ITEM_TRACK>(L"角度");
    auto* width = host.item<FILTER_ITEM_TRACK>(L"太さ");
    auto* start_cap = host.item<FILTER_ITEM_SELECT>(L"始点の端");
    auto* end_cap = host.item<FILTER_ITEM_SELECT>(L"終点の端");
    auto* join = host.item<FILTER_ITEM_SELECT>(L"角");
    auto* miter_limit = host.item<FILTER_ITEM_TRACK>(L"角の限界");
    auto* opacity = host.item<FILTER_ITEM_TRACK>(L"不透明度");
    auto* color = host.item<ColorList>(L"色");
    auto* quality = host.item<FILTER_ITEM_SELECT>(L"品質");
    auto* log = host.item<FILTER_ITEM_CHECK>(L"ログ出力");
    auto* saved = host.item<FILTER_ITEM_DATA<PathData>>(L"形1");
    if (!source || !shape || !shape_width || !shape_height || !sides || !corner || !sweep || !width || !start_cap || !end_cap || !join ||
        !miter_limit || !opacity || !color || !quality || !log || !saved) {
        std::printf("動かせません: 項目が足りません\n");
        return 2;
    }
    check(saved->size == static_cast<int>(sizeof(PathData)) && saved->size <= 16 * 1024, "形1 の大きさが %d", saved->size);

    // 今の設定で描くはずの形
    const auto style_now = [&] {
        StrokeStyle s;
        s.width = static_cast<float>(width->value);
        s.start = static_cast<Cap>(start_cap->value);
        s.end = static_cast<Cap>(end_cap->value);
        s.join = static_cast<Join>(join->value);
        s.miter_limit = static_cast<float>(miter_limit->value);
        return s;
    };
    const auto shape_now = [&] {
        ShapeParams s;
        s.kind = static_cast<ShapeKind>(shape->value);
        s.width = static_cast<float>(shape_width->value);
        s.height = static_cast<float>(shape_height->value);
        s.sides = static_cast<int>(sides->value);
        s.corner = static_cast<float>(corner->value);
        s.sweep_angle = static_cast<float>(sweep->value);
        return Path{make_shape(s)};
    };

    // --- 置いた直後 ---
    PathData data = *saved->value;  // 本体がオブジェクトごとに持つ保存データの代わり
    host.set_data(L"形1", &data, sizeof(data));
    count_samples(host);
    for (const std::wstring& w : host.warnings) print_utf8("warn", w);
    Frame f = host.render();
    if (!f.ok) {
        std::printf("動かせません: 線を描けません\n");
        return 2;
    }
    check_mesh("置いた直後", f, to_path(PathData{}), StrokeStyle{}, 0.25f);
    check_anchors("置いた直後", f, {-200, 60, 200, -60, 20});
    check(f.picture.width % 2 == 0 && f.picture.height % 2 == 0, "画像の大きさが奇数");
    save(f, L"01_placed.png");
    check(same(f.picture, host.render().picture), "同じ値で 2 回描くと違う絵になる");

    // --- アンカーで動かす。点と線の端はマウスの場所にあり、もう片方の点は動かない ---
    set_points(data, {pt(-200, 0), pt(200, 0)});
    f = host.render();
    check_line("動かす前", f, {-200, 0, 200, 0, 20});
    check_anchors("動かす前", f, {-200, 0, 200, 0, 20});
    for (int step = 1; step <= 10 && f.points() == 2; ++step) {  // 1 回のドラッグの途中。毎回、画像の大きさと中心が変わる
        const float t = static_cast<float>(step) / 10.0f;
        const Line now{-200, 0, 200.0f - 80.0f * t, -110.0f * t, 20};
        host.drag(f, 1, now.x1, now.y1);
        const Frame dragged = host.render();
        check_line("ドラッグの途中", dragged, now);
        check_anchors("ドラッグの途中", dragged, now);
    }
    f = host.render();  // 離して、もう片方をつかみ直す
    if (f.points() == 2) host.drag(f, 0, -231.5f, 73.25f);
    check(data.points[1].x == 120.0f && data.points[1].y == -110.0f, "点 2 が保存データに書かれていない");
    check(data.points[0].x == -231.5f && data.points[0].y == 73.25f && data.selected == 0, "点 1 が保存データに書かれていない");
    const Line moved{-231.5f, 73.25f, 120, -110, 20};
    f = host.render();
    check_line("動かした後", f, moved);
    check_anchors("動かした後", f, moved);
    check(f.param.x == 0.0f && f.param.y == 0.0f && f.param.cx != 0.0f, "座標が動いている");

    // --- 保存して開き直す ---
    {
        PathData reopened;
        std::memcpy(&reopened, &data, sizeof(data));
        host.set_data(L"形1", &reopened, sizeof(reopened));
        check(same(f.picture, host.render().picture), "開き直すと違う絵になる");
        host.set_data(L"形1", &data, sizeof(data));
    }
    check(!host.render(false).picture.pixels.empty(), "アンカーが使えないとき (出力中など) に描けない");

    // --- 太さ・色・不透明度 ---
    width->value = 0.0;
    f = host.render();
    check(f.ok && std::all_of(f.picture.pixels.begin(), f.picture.pixels.end(), [](const Pixel& p) { return p.a == 0.0f && p.r == 0.0f; }),
          "太さ 0 で何かが描かれる");
    width->value = 120.0;
    set_colors(color, {{0xff8020}});
    check_line("太い橙の線", host.render(), {moved.x0, moved.y0, moved.x1, moved.y1, 120, {1.0f, 128 / 255.0f, 32 / 255.0f}});
    set_colors(color, {{0xffffff}});
    width->value = 20.0;

    // --- 細い線: 0.5px の斜め線。少しずつ動かしても、濃さの合計が変わらない (ちらつかない) ---
    width->value = 0.5;
    const auto thin = [&](bool best, float& slack) {
        quality->value = best ? 2 : 1;
        double lo = 1e9, hi = 0, total = 0;
        int columns = 0;
        for (int step = 0; step < 16; ++step) {
            const float t = static_cast<float>(step) / 16.0f;
            set_points(data, {pt(-150 + t, -40 + t * 0.7f), pt(150 + t, 40 + t * 0.7f)});
            const Frame g = host.render();
            // 線の途中の、縦の列の濃さの合計
            for (int x = g.picture.width / 2 - 30; x < g.picture.width / 2 + 30; ++x) {
                double sum = 0;
                for (int y = 0; y < g.picture.height; ++y) sum += g.picture.at(x, y).a;
                lo = std::min(lo, sum);
                hi = std::max(hi, sum);
                total += sum;
                ++columns;
            }
            if (step == 0) save(g, best ? L"02_thin_best.png" : L"02_thin_preview.png");
        }
        const double mean = total / columns;
        slack = static_cast<float>(std::max(hi - mean, mean - lo) / mean);
        const double want = 0.5 * std::hypot(300.0, 80.0) / 300.0;
        check(std::abs(mean - want) < 0.005, "0.5px の線の濃さが %.3f (正解 %.3f)", mean, want);
    };
    float ripple_preview = 0, ripple_best = 0;
    thin(false, ripple_preview);
    thin(true, ripple_best);
    check(ripple_preview < (g_samples >= 8 ? 0.13f : 0.3f), "0.5px の線の濃さが %.0f%% 揺れる (プレビュー)", ripple_preview * 100);
    check(ripple_best < (g_samples >= 8 ? 0.05f : 0.13f), "0.5px の線の濃さが %.0f%% 揺れる (最高)", ripple_best * 100);
    std::printf("0.5px の斜めの線の濃さの揺れ: プレビュー %.1f%%、最高 %.1f%% (1 画素 %d 点)\n", ripple_preview * 100, ripple_best * 100, g_samples);
    quality->value = 0;

    // --- 見た目の場面 (docs/PROJECT.md 7.1 の「形」) ---
    // 太さが 0 → 200px に変わる S 字
    width->value = 200;
    set_points(data, {pt(-190, 50, 0, 0, 160, -330, 0), pt(190, -10, -160, 330, 0, 0, 1)});
    f = host.render();
    save(f, L"03_s_curve.png");
    check_mesh("S 字", f, to_path(data), style_now(), 0.5f);

    // 10 度の鋭い角 × 角 3 種
    width->value = 24;
    const float a10 = 10.0f * 3.14159265f / 180.0f;
    set_points(data, {pt(-200, -20), pt(100, -20), pt(100 - 300 * std::cos(a10), -20 + 300 * std::sin(a10))});
    start_cap->value = end_cap->value = static_cast<int>(Cap::Butt);
    const wchar_t* const corner_files[] = {L"04_corner_miter.png", L"04_corner_round.png", L"04_corner_bevel.png"};
    miter_limit->value = 20;
    for (int i = 0; i < 3; ++i) {
        join->value = i;
        f = host.render();
        save(f, corner_files[i]);
        check_mesh("鋭い角", f, to_path(data), style_now(), 0.25f);
    }
    miter_limit->value = 4;
    join->value = static_cast<int>(Join::Miter);
    f = host.render();
    save(f, L"04_corner_limit.png");
    check_mesh("角の限界", f, to_path(data), style_now(), 0.25f);
    join->value = static_cast<int>(Join::Round);
    start_cap->value = end_cap->value = static_cast<int>(Cap::Round);

    // 半透明の 8 の字: 交差しても濃くならない
    source->value = 1;
    shape->value = static_cast<int>(ShapeKind::Infinity);
    shape_width->value = 460;
    shape_height->value = 220;
    width->value = 50;
    opacity->value = 50;
    f = host.render();
    save(f, L"05_eight.png");
    check_mesh("半透明の 8 の字", f, shape_now(), style_now(), 0.25f, 0.5f);
    check(std::all_of(f.picture.pixels.begin(), f.picture.pixels.end(), [](const Pixel& p) { return p.a <= 0.501f; }), "交差した所が濃い");
    check(f.anchors.empty() && f.lines.empty() && f.dots.empty(), "図形なのにアンカーが出る");
    opacity->value = 100;

    // 円のつなぎ目: 切り落としの端・ベベルの角でも、切れ目が出ない
    shape->value = static_cast<int>(ShapeKind::Circle);
    shape_width->value = shape_height->value = 260;
    width->value = 40;
    start_cap->value = end_cap->value = static_cast<int>(Cap::Butt);
    join->value = static_cast<int>(Join::Bevel);
    f = host.render();
    save(f, L"06_circle.png");
    check_mesh("円", f, shape_now(), style_now(), 0.25f);

    // 曲がりの半径より太い線
    source->value = 0;
    start_cap->value = end_cap->value = static_cast<int>(Cap::Round);
    join->value = static_cast<int>(Join::Round);
    width->value = 110;
    set_points(data, {pt(-120, 90, 0, 0, 60, -300), pt(120, 90, -60, -300)});
    f = host.render();
    save(f, L"07_tight.png");
    check_mesh("曲がりの半径より太い線", f, to_path(data), style_now(), 0.5f);

    // 端の 3 種
    width->value = 60;
    set_points(data, {pt(-150, 30, 0, 0, 80, -90), pt(150, -20, -80, 90)});
    for (int i = 0; i < 3; ++i) {
        start_cap->value = i;
        end_cap->value = (i + 1) % 3;
        f = host.render();
        if (i == 1) save(f, L"08_caps.png");
        check_mesh("端", f, to_path(data), style_now(), 0.25f);
    }
    start_cap->value = end_cap->value = 0;

    // 図形の全部
    source->value = 1;
    width->value = 22;
    shape_width->value = 300;
    shape_height->value = 220;
    const wchar_t* const shape_files[] = {L"10_line.png",    L"11_circle.png", L"12_arc.png",   L"13_rect.png",    L"14_polygon.png",
                                          L"15_star.png",    L"16_heart.png",  L"17_wave.png",  L"18_infinity.png"};
    static_assert(std::size(shape_files) == kShapeKindCount - 1);  // らせんは立体なので、space の場面で見る
    for (int i = 0; i < static_cast<int>(std::size(shape_files)); ++i) {
        shape->value = i;
        corner->value = i == static_cast<int>(ShapeKind::Rectangle) ? 40 : 0;
        f = host.render();
        save(f, shape_files[i]);
        check_mesh("図形", f, shape_now(), style_now(), 0.25f);
    }
    corner->value = 0;

    // --- 品質: プレビューと最高で、形・位置・色が同じ。自動は、ファイル出力中だけ最高になる ---
    shape->value = static_cast<int>(ShapeKind::Star);
    join->value = static_cast<int>(Join::Miter);
    set_colors(color, {{0x3080ff}});
    quality->value = 1;
    const Frame preview = host.render();
    save(preview, L"20_star_preview.png");
    quality->value = 2;
    const Frame best = host.render();
    save(best, L"20_star_best.png");
    check_mesh("最高", best, shape_now(), style_now(), 0.125f, 1.0f, true);
    check(preview.picture.width == best.picture.width && preview.picture.height == best.picture.height && preview.left() == best.left() &&
              preview.top() == best.top(),
          "品質で画像の大きさか場所が変わる");
    {
        float worst = 0, solid = 0;
        double sum_preview = 0, sum_best = 0;
        for (std::size_t i = 0; i < std::min(preview.picture.pixels.size(), best.picture.pixels.size()); ++i) {
            const Pixel &p = preview.picture.pixels[i], &q = best.picture.pixels[i];
            worst = std::max(worst, std::abs(p.a - q.a));
            sum_preview += p.a;
            sum_best += q.a;
            if (p.a == 1.0f && q.a == 1.0f) solid = std::max({solid, std::abs(p.r - q.r), std::abs(p.g - q.g), std::abs(p.b - q.b)});
        }
        check(worst < edge_slack() * 1.5f && std::abs(sum_preview - sum_best) < sum_best * 0.005, "品質で形が変わる (%.3f、面積 %.0f と %.0f)", worst,
              sum_preview, sum_best);
        check(solid < 0.002f, "品質で色が変わる (%.4f)", solid);
    }
    quality->value = 0;
    check(same(host.render().picture, preview.picture), "編集中の「自動」がプレビューと違う");
    host.edit_state = EDIT_HANDLE::EDIT_STATE_SAVE;
    check(same(host.render().picture, best.picture), "出力中の「自動」が最高と違う");
    host.edit_state = EDIT_HANDLE::EDIT_STATE_PLAY;
    check(same(host.render().picture, preview.picture), "再生中の「自動」がプレビューと違う");
    host.edit_state = EDIT_HANDLE::EDIT_STATE_EDIT;
    set_colors(color, {{0xffffff}});
    join->value = static_cast<int>(Join::Round);

    // --- どの順番で描いても、同じ値なら同じ絵 (折れ線の作り置きが、前の値に引きずられない) ---
    shape->value = static_cast<int>(ShapeKind::Heart);
    width->value = 30;
    const Frame before = host.render();
    width->value = 700;
    host.render();
    shape->value = static_cast<int>(ShapeKind::Wave);
    host.render();
    source->value = 0;
    host.render();
    source->value = 1;
    shape->value = static_cast<int>(ShapeKind::Heart);
    width->value = 30;
    check(same(before.picture, host.render().picture), "途中でほかの値を描くと、絵が変わる");
    source->value = 0;
    width->value = 20;

    // --- 描画の部品だけのテスト: タイルのつなぎ目・コピー ---
    {
        render::Renderer renderer;
        render::DrawReport report;
        const Ramp white = make_ramp(Gradient{});
        StrokeStyle style;
        style.width = 37;
        const Path eight{make_shape({ShapeKind::Infinity, 700, 420})};
        for (const int scale : {1, 2}) {
            const StrokeMesh mesh = build_mesh(flatten(eight, 0.05, 32), style, 0.05);
            render::DrawParams params;
            params.ramp = &white;
            params.style = style;
            params.scale = scale;
            renderer.max_tile = 2048;
            const Frame whole = render_direct(host, renderer, mesh, params, report);
            check(whole.ok && report.tiles == 1, "タイル 1 枚で描けない (%d 枚)", report.tiles);
            renderer.reset();
            renderer.max_tile = 128;
            const Frame split = render_direct(host, renderer, mesh, params, report);
            check(report.tiles > 20 && report.drawn_tiles < report.tiles, "タイルが %d 枚 (描いたのは %d 枚)", report.tiles, report.drawn_tiles);
            int differ = 0;
            for (std::size_t i = 0; i < std::min(whole.picture.pixels.size(), split.picture.pixels.size()); ++i) {
                if (std::abs(whole.picture.pixels[i].a - split.picture.pixels[i].a) > 0.26f / static_cast<float>(scale * scale)) ++differ;
            }
            check(differ == 0 && !whole.picture.pixels.empty(), "タイルに分けると %d 画素が違う (%d 倍)", differ, scale);
            renderer.reset();
        }
        renderer.max_tile = 2048;
        // 半透明のコピーを少しずつずらして重ねる。重なった枚数だけ濃くなり、1 つのコピーの中では濃くならない
        const StrokeMesh ring = build_mesh(flatten({make_shape({ShapeKind::Infinity, 300, 200})}, 0.1, 32), style, 0.1);
        std::vector<render::Copy> copies(3);
        copies[1].move[0] = 40;
        copies[2].move[0] = 80;
        for (render::Copy& c : copies) c.opacity = 0.5f;
        render::DrawParams params;
        params.ramp = &white;
        params.style = style;
        params.copies = copies;
        const Frame stacked = render_direct(host, renderer, ring, params, report);
        save(stacked, L"21_copies.png");
        std::set<int> levels;
        for (int y = 1; y + 1 < stacked.picture.height; ++y) {
            for (int x = 1; x + 1 < stacked.picture.width; ++x) {
                const float a = stacked.picture.at(x, y).a;
                if (a > 0 && a == stacked.picture.at(x - 1, y).a && a == stacked.picture.at(x + 1, y).a && a == stacked.picture.at(x, y - 1).a &&
                    a == stacked.picture.at(x, y + 1).a) {
                    levels.insert(static_cast<int>(std::lround(a * 1000)));
                }
            }
        }
        check(levels == std::set<int>({500, 750, 875}), "コピーの重なりの濃さが %zu 種類", levels.size());

        // 重さの目安。WARP なので、実機の重さではない
        std::vector<render::Copy> many(200);
        for (std::size_t i = 0; i < many.size(); ++i) {
            const float a = static_cast<float>(i) * 0.0314159f;
            many[i].turn[0] = many[i].turn[3] = std::cos(a);
            many[i].turn[1] = -std::sin(a);
            many[i].turn[2] = std::sin(a);
            many[i].opacity = 0.1f;
        }
        StrokeStyle fine = style;
        fine.width = 8;
        const StrokeMesh thin_ring = build_mesh(flatten({make_shape({ShapeKind::Infinity, 900, 400})}, 0.1, 4), fine, 0.1);
        params.style = fine;
        params.copies = many;
        params.measure = true;
        const Frame fan = render_direct(host, renderer, thin_ring, params, report);
        save(fan, L"22_200_copies.png");
        check(fan.ok, "200 コピーを描けない");
        std::printf("200 コピー (部品 %zu 個ずつ、1920x1080): GPU %.1f ms\n", thin_ring.pieces.size(), report.gpu_ms);
    }

    // --- 点が少ない・長さ 0 ---
    set_points(data, {pt(moved.x0, moved.y0), pt(moved.x1, moved.y1)});
    const PathData good = data;
    data.points[1] = data.points[0];
    check_line("長さ 0", host.render(), {moved.x0, moved.y0, moved.x0, moved.y0, 20});
    data.count = 1;
    f = host.render();
    check_line("点が 1 個", f, {moved.x0, moved.y0, moved.x0, moved.y0, 20});
    check(f.points() == 1, "点が 1 個のときのアンカーが %d 個", f.points());
    data.count = 0;
    f = host.render();
    check(f.ok && f.anchors.empty(), "点が 0 個のとき");

    // --- 壊れたデータ・新しい版: 初めの形で描き、警告を 1 回だけ出し、データを書き換えない ---
    const auto broken = [&](const char* name, int size, const wchar_t* reason) {
        const PathData keep = data;
        host.set_data(L"形1", &data, size);
        host.warnings.clear();
        const Frame b = host.render();
        host.render();
        check_mesh(name, b, to_path(PathData{}), StrokeStyle{}, 0.25f);
        check(b.anchors.empty(), "%s: 壊れたデータをつかめる", name);
        check(host.warnings.size() == 1 && contains(host.warnings, reason), "%s: 警告が %zu 回", name, host.warnings.size());
        check(std::memcmp(&keep, &data, sizeof(data)) == 0, "%s: データが書き換わった", name);
        data = good;
        host.set_data(L"形1", &data, sizeof(data));
        host.render();
    };
    data = good;
    data.version = 2;
    broken("新しい版", sizeof(data), L"知らない版");
    data.count = 5000;
    broken("点が多すぎる", sizeof(data), L"点の数");
    data.points[1].x = std::numeric_limits<float>::quiet_NaN();
    broken("NaN", sizeof(data), L"数ではない");
    broken("短いデータ", 100, L"大きさ");
    broken("空のデータ", 0, L"大きさ");

    // --- 大きな画像 ---
    data.points[0].x = -5000;
    data.points[1].x = 5000;
    data.points[0].y = data.points[1].y = 0;
    host.warnings.clear();
    f = host.render();
    check(f.ok && f.picture.width == 10022 && host.warnings.empty(), "長さ 10000 の線の幅が %d", f.picture.width);
    check_line("長さ 10000", f, {-5000, 0, 5000, 0, 20});
    data.points[0].x = -20000;
    data.points[1].x = 20000;
    f = host.render();
    check(f.ok && f.picture.width == 16384 && contains(host.warnings, L"線が大きすぎる"), "長すぎる線を切れていない (幅 %d)", f.picture.width);
    host.fail_image = true;
    host.warnings.clear();
    f = host.render();
    check(!f.ok && host.warnings.size() == 1, "本体が画像を作れないとき、失敗と警告にならない (結果 %d、警告 %zu 回)", f.ok, host.warnings.size());
    host.fail_image = false;
    data = good;
    check(host.render().ok, "元に戻しても描けない");

    // --- ログ ---
    check(host.log.empty(), "ログ出力がオフなのに %zu 行出た", host.log.size());
    log->value = true;
    host.log.clear();
    f = host.render();
    host.render();
    check(host.log.size() == 1, "同じ描画のログが %zu 行出た", host.log.size());
    if (!f.anchors.empty()) {
        host.drag(f, 0, 1, 2);
        host.drag(f, 0, 3, 4);
        check(host.log.size() == 2, "1 回のドラッグでログが %zu 行になった", host.log.size());
    }
    if (built_in) {
        check(contains(host.log, L"実行時0個"), "シェーダが実行時にコンパイルされている (shaders.cmake への足し忘れ)");
        check_shaders();
    }

    // --- 本体の D3D11 の状態 ---
    HostState state;
    if (state.create(host.device())) {
        state.apply(host.context());
        host.render(false);
        check(state.still_there(host.context()), "描いた後に、本体の D3D11 の状態が変わっている");
        host.context()->ClearState();
        check(!state.still_there(host.context()), "状態の比べ方がおかしい");
    } else {
        check(false, "状態の見本を作れない");
    }

    // --- 時間 (CPU で描く WARP なので、実機の重さではない) ---
    log->value = false;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 50; ++i) host.render();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 50.0;

    for (const std::wstring& l : host.log) print_utf8("log", l);
    host.log.clear();
    if (part.empty()) {
        host.set_data(L"形1", &(data = kPlaced), sizeof(data));
        style_scenes(host);
        path_scenes(host);
        repeat_scenes(host);
        repeat_limits(host);
        source_scenes(host);
        effect_scenes(host);
        space_scenes(host);
        space_limits(host);
        soft_scenes(host);
        deform_scenes(host);
        paint_scenes(host);
    }
    host.unload();
    std::printf("%d 個の確認のうち %d 個が NG (1 回の描画と読み戻し %.2f ms、WARP)\n", g_checks, g_failures, ms);
    return g_failures ? 1 : 0;
}
