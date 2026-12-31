// S5 の場面: テキスト・SVG・軌跡・線の順番 (docs/s5-sources.md)
#include <fstream>
#include <utility>

#include "../host/source_cache.hpp"
#include "../host/trail_reader.hpp"
#include "../host/space_items.hpp"
#include "panel.hpp"
#include "stroke/svg.hpp"
#include "stroke/trail.hpp"

namespace stroke::host_test {

namespace {

using host::Source;
using host::TrailRange;

void set_text(FakeHost& host, const wchar_t* text, const wchar_t* font) {
    host.item<FILTER_ITEM_TEXT>(L"テキスト")->value = text;
    host.item<FILTER_ITEM_FONT>(L"フォント")->value = font;
}

// 文字の線を、文字列とフォントから DirectWrite で取り出した結果は、フォントの入り方で変わる。
// ここでは、どの環境のフォントでも成り立つことだけを確かめ、形は「パスに変換」で取り出した線と比べる
const wchar_t* g_font = L"";
void find_test_font(FakeHost& host, Panel& p) {
    p.reset();
    p.select(L"種類") = static_cast<int>(Source::Text);
    for (const wchar_t* name : {L"Yu Gothic UI", L"Noto Sans CJK JP", L"Meiryo UI", L"MS Gothic", L"Segoe UI", L"Tahoma"}) {
        host.warnings.clear();
        set_text(host, L"o", name);
        host.render();
        if (!host.warnings.empty()) continue;
        g_font = name;
        break;
    }
    check(*g_font != 0, "テストに使えるフォントが無い");
    print_utf8("フォント", g_font);
    host.warnings.clear();
}

void text_scenes(FakeHost& host, Panel& p) {
    p.reset();
    p.select(L"種類") = static_cast<int>(Source::Text);
    host.item<FILTER_ITEM_FONT>(L"フォント")->value = g_font;
    Frame f = host.render();
    save(f, L"80_text_placed.png", 1280, 400);
    check(f.ok && span_of(f).area > 5000, "置いた直後のテキストが描けない (面積 %.0f)", span_of(f).area);
    check(f.points() == 0, "テキストに点の印が出ている");
    check(host.warnings.empty(), "テキストで警告が %zu 回出た", host.warnings.size());

    // 日本語・2 行・揃え
    p.track(L"太さ") = 6;
    p.track(L"テキスト::サイズ") = 200;
    set_text(host, L"永遠のo\r\n光", g_font);
    for (const auto& [align, name] : {std::pair{0, L"81_text_left.png"}, std::pair{1, L"81_text_center.png"}, std::pair{2, L"81_text_right.png"}}) {
        p.select(L"テキスト::文字揃え") = align;
        f = host.render();
        save(f, name, 1280, 600);
        const Span s = span_of(f);
        if (align == 0) check(std::abs(s.left - 10) < 30, "左揃えの左端が %.0f", s.left);
        if (align == 1) check(std::abs(s.left + s.right) < 40, "中央揃えの真ん中が %.0f", (s.left + s.right) / 2);
        if (align == 2) check(std::abs(s.right + 10) < 30, "右揃えの右端が %.0f", s.right);
        check(std::abs(s.top + s.bottom) < 200, "縦の真ん中が %.0f", (s.top + s.bottom) / 2);
    }
    p.select(L"テキスト::文字揃え") = 1;

    // サイズを 2 倍にすると、輪郭も 2 倍になる。同じ設定なら同じ絵
    set_text(host, L"oo", g_font);
    p.track(L"太さ") = 4;
    p.track(L"テキスト::サイズ") = 150;
    const Span small_text = span_of(host.render());
    p.track(L"テキスト::サイズ") = 300;
    f = host.render();
    const Span large_text = span_of(f);
    const auto wide = [](const Span& s) { return s.right - s.left - 4; };
    check(std::abs(wide(large_text) / wide(small_text) - 2) < 0.03, "サイズを 2 倍にすると、幅が %.3f 倍", wide(large_text) / wide(small_text));
    check(same(f.picture, host.render().picture), "同じ設定なのに絵が変わる");
    p.track(L"テキスト::字間") = 50;
    check(std::abs(wide(span_of(host.render())) - wide(large_text) - 50) < 2, "字間 50 で、2 文字の幅が %.0f 増えた", wide(span_of(host.render())) - wide(large_text));

    // 空・空白だけ・無いフォント
    for (const wchar_t* text : {L"", L" \u3000\r\n "}) {
        set_text(host, text, g_font);
        f = host.render();
        check(f.ok && span_of(f).area == 0, "空のテキストで何か描いた");
    }
    host.warnings.clear();
    set_text(host, L"A", L"こんなフォントは無い");
    f = host.render();
    host.render();
    check(f.ok && span_of(f).area > 0 && host.warnings.size() == 1 && contains(host.warnings, L"こんなフォントは無い"), "無いフォントで、代わりに描けない (警告 %zu 回)", host.warnings.size());
    host.warnings.clear();
}

// 線の順番。書き順アニメ
void order_scenes(FakeHost& host, Panel& p) {
    const auto place = [&](float end) {
        p.track(L"トリム::終了") = end;
        return host.render();
    };
    p.reset();
    p.select(L"種類") = static_cast<int>(Source::Text);
    set_text(host, L"oooo", g_font);
    p.track(L"テキスト::サイズ") = 250;
    p.track(L"太さ") = 10;
    p.rainbow();
    const Frame all = host.render();
    const Span whole = span_of(all);
    save(place(50), L"82_order_together.png", 900, 300);
    p.select(L"トリム::順番") = 1;
    Frame f = place(50);
    save(f, L"82_order_letters.png", 900, 300);
    // 同じ字が 4 つなので、半分では左の 2 文字だけが全部見える
    check(std::abs(span_of(f).area / whole.area - 0.5) < 0.02, "順番 50%% で、全体の %.3f が見えている", span_of(f).area / whole.area);
    check(span_of(f).right < (whole.left + whole.right) / 2 + 10, "順番 50%% で、右の文字が見えている");
    const Difference left = differ(f, all, -1e9f, whole.left + (whole.right - whole.left) * 0.4f);
    check(left.worst < 0.01f, "描き終わった文字が、順番なしと違う (%.3f)", left.worst);
    save(place(62), L"82_order_letters_62.png", 900, 300);
    p.select(L"トリム::単位") = 1;
    save(place(62), L"82_order_lines_62.png", 900, 300);
    p.select(L"トリム::単位") = 0;
    p.track(L"トリム::ずらし") = 40;
    save(place(50), L"82_order_overlap.png", 900, 300);
    p.track(L"トリム::ずらし") = 100;
    check(same(place(100).picture, all.picture), "順番 100%% で、全部が見えない");
    p.select(L"トリム::順番") = 2;
    p.track(L"トリム::シード") = 3;
    f = place(50);
    save(f, L"82_order_random.png", 900, 300);
    check(std::abs(span_of(f).area / whole.area - 0.5) < 0.02, "ランダム 50%% で、全体の %.3f が見えている", span_of(f).area / whole.area);
    check(same(f.picture, host.render().picture), "ランダムが描くたびに変わる");
}

std::filesystem::path svg_file(const char* text) {
    const std::filesystem::path path = std::filesystem::temp_directory_path() / L"ストローク_テスト.svg";
    std::ofstream(path, std::ios::binary) << text;
    return path;
}

constexpr char kIcon[] = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="black" stroke-width="2">
<path stroke="none" d="M0 0h24v24H0z"/><path d="M12 21C5 16 2 12 2 8a5 5 0 0 1 10-1a5 5 0 0 1 10 1c0 4-3 8-10 13z"/>
<path d="M6 9h3l1.5-3l3 6l1.5-3h3"/><circle cx="12" cy="16" r="1.5"/></svg>)";

void svg_scenes(FakeHost& host, Panel& p) {
    p.reset();
    p.select(L"種類") = static_cast<int>(Source::Svg);
    host.warnings.clear();
    Frame f = host.render();
    check(f.ok && host.warnings.empty(), "ファイルを選ぶ前に警告が出た");
    const std::filesystem::path file = svg_file(kIcon);
    const std::wstring name = file.wstring();
    host.item<FILTER_ITEM_FILE>(L"SVG")->value = name.c_str();
    p.track(L"SVG::大きさ") = 300;
    p.track(L"太さ") = 12;
    p.rainbow();
    f = host.render();
    save(f, L"83_svg.png");
    const SvgLines lines = read_svg(kIcon);
    check(lines.path.size() == 3, "SVG の線が %zu 本", lines.path.size());
    check_mesh("SVG", f, scaled(lines.path, 300), p.style(), 0.25f);
    check(host.warnings.empty(), "読める SVG で警告が出た");
    for (const std::wstring& w : host.warnings) print_utf8("warn", w);

    // ファイルを直すと、描き直すだけで変わる
    svg_file(R"(<svg viewBox="0 0 10 10"><rect x="1" y="1" width="8" height="4"/></svg>)");
    f = host.render();
    const Span s = span_of(f);
    check(std::abs(s.right - s.left - 312) < 2 && std::abs(s.bottom - s.top - 162) < 2, "直した SVG の大きさが %.0f x %.0f", s.right - s.left, s.bottom - s.top);
    for (const auto& [text, message] : {std::pair{"<svg><text>A</text></svg>", L"SVG の中の文字"}, std::pair{"これは SVG ではない文書", L"SVG として読めない"},
                                        std::pair{"<svg xmlns='http://www.w3.org/2000/svg'><!-- 空 --></svg>", L"描ける線がありません"}}) {
        svg_file(text);
        host.warnings.clear();
        f = host.render();
        check(f.ok && host.warnings.size() == 1 && contains(host.warnings, message), "読めない SVG の警告が出ない");
    }
    std::error_code ec;
    std::filesystem::remove(file, ec);
    host.warnings.clear();
    f = host.render();
    check(f.ok && contains(host.warnings, L"見つかりません"), "無い SVG の警告が出ない");
    host.warnings.clear();
}

void trail_scenes(FakeHost& host, Panel& p) {
    p.reset();
    p.select(L"種類") = static_cast<int>(Source::Trail);
    p.track(L"軌跡::レイヤー") = 2;
    p.track(L"太さ") = 12;
    host.warnings.clear();
    host.frame = 90;
    Frame f = host.render();
    check(f.ok && contains(host.warnings, L"レイヤー 2") && span_of(f).area == 0, "動くオブジェクトが無いのに、警告が出ない");
    host.warnings.clear();
    // 半径 200 の円を、2 秒 (120 フレーム) で 1 周する
    const auto turning = [](double frame) {
        const double a = frame * 3.14159265358979 / 60.0;
        return Vec3{200 * std::cos(a), 200 * std::sin(a), 0};
    };
    host.movers = {{1, 50, 2000, turning}};
    set_colors(p.color(), {{0x000000, 0, 0}, {0x40c0ff, 100}});
    f = host.render();
    save(f, L"84_trail.png", 640, 480);
    check(host.warnings.empty(), "軌跡で警告が出た");
    p.reset();
    p.select(L"種類") = static_cast<int>(Source::Trail);
    p.track(L"軌跡::レイヤー") = 2;
    p.track(L"太さ") = 12;
    host.movers = {{1, 50, 2000, turning}};
    host.frame = 90;
    f = host.render();
    std::vector<TrailSpot> spots;
    for (int i = 130; i <= 190; ++i) {
        const Vec3 at = turning(i);
        spots.push_back({at.x, at.y, at.z, false});
    }
    check_mesh("軌跡 (1 秒)", f, trail_path(spots), p.style(), 0.25f);
    check(same(f.picture, host.render().picture), "軌跡が描くたびに変わる");

    // 始まりから・シーンの初めより前へは戻らない・全体
    p.track(L"軌跡::長さ") = 0;
    host.frame = 30;
    check(std::abs(span_of(host.render()).area / span_of(f).area - 0.5) < 0.06, "「始まりから」で、30 フレーム分の長さになっていない");
    p.track(L"軌跡::長さ") = 100;
    host.movers[0].start = 0;
    host.spots_read = 0;
    host.render();
    check(host.spots_read == 131, "シーンの初めから 130 フレーム分ではなく %d か所を読んだ", host.spots_read);
    p.select(L"軌跡::範囲") = static_cast<int>(TrailRange::Whole);
    const Frame whole = host.render();
    host.frame = 200;
    check(same(whole.picture, host.render().picture), "「全体」なのに、時間で形が変わる");

    // グループ制御で動くオブジェクト
    p.select(L"軌跡::範囲") = static_cast<int>(TrailRange::UpToNow);
    p.track(L"軌跡::長さ") = 1;
    p.track(L"軌跡::レイヤー") = 4;
    host.frame = 90;
    host.movers = {{3, 50, 2000, [](double) { return Vec3{60, 0, 0}; }}};
    const auto slide_items = [](double frame) { return GroupMove{(frame - 160) * 5, 40, 0, 1}; };
    const auto spin_items = [](double frame) { return GroupMove{0, 0, frame * 6, 1 + (frame - 130) / 60}; };
    const auto slide = [&](double frame) { return slide_items(frame).move(); };
    const auto spin = [&](double frame) { return spin_items(frame).move(); };
    const auto expect = [&](const char* name, const std::function<Vec3(double)>& place) {
        host.warnings.clear();
        std::vector<TrailSpot> want;
        for (int i = 130; i <= 190; ++i) {
            const Vec3 at = place(i);
            want.push_back({at.x, at.y, at.z, false});
        }
        const Frame got = host.render();
        check(host.warnings.empty(), "%s: 警告が出た", name);
        check_mesh(name, got, trail_path(want), p.style(), 0.25f);
        return got;
    };
    host.groups = {{2, 0, 5000, 1, slide_items}};
    expect("グループ制御で動く", [&](double t) { return slide(t).at({60, 0}); });
    host.groups = {{2, 0, 5000, 0, spin_items}, {0, 0, 5000, 0, slide_items}, {1, 0, 5000, 1, slide_items}};
    host.groups[2].place = [](double) { return GroupMove{1000, 1000, 0, 1}; };
    host.groups[2].start = 1000;  // まだ始まっていない
    save(expect("入れ子のグループ制御", [&](double t) { return slide(t).at(spin(t).at({60, 0})); }), L"84_trail_group.png", 960, 640);
    // 自分にも効いている分は、本体が後で掛けるので、今の分を戻す
    host.own_groups = {1};
    expect("同じグループ制御の中", [&](double t) { return slide(190).inverse().at(slide(t).at(spin(t).at({60, 0}))); });
    host.own_groups = {0, 1};
    expect("入れ子のグループ制御の中", [&](double t) { return spin(190).inverse().at(slide(190).inverse().at(slide(t).at(spin(t).at({60, 0})))); });
    host.own_groups.clear();
    // Z 軸の移動と、X 軸・Y 軸の回転
    host.own_groups.clear();
    p.select(L"3D::3D配置") = static_cast<int>(host::Placement::On);
    host.movers[0].place = [](double t) { return Vec3{60, (t - 160) * 2, 100 * std::sin(t * 0.1)}; };
    const auto tip_items = [](double frame) { return GroupMove{20, 0, 30, 1, frame - 150, (frame - 140) * 2, 40}; };
    host.groups[0].place = tip_items;
    const auto expect_deep = [&](const char* name, const std::function<Vec3(double)>& place) {
        host.warnings.clear();
        host.space.clear();
        host.render();
        check(host.warnings.empty(), "%s: 警告が出た", name);
        const Picture screen = host.space.screen();
        const View view = host.space.view().moved(host.space.object({0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1}));
        // 通った場所が、線の芯になっている
        int missed = 0;
        float deepest = 0;
        for (int i = 130; i <= 190; ++i) {
            const Vec3 at = place(i);
            deepest = std::max(deepest, static_cast<float>(std::abs(at.z)));
            const int x = static_cast<int>(view.x.at(at) / view.w.at(at)), y = static_cast<int>(view.y.at(at) / view.w.at(at));
            const bool lost = x < 0 || y < 0 || x >= screen.width || y >= screen.height || screen.at(x, y).a < 0.5f;
            missed += lost ? 1 : 0;
        }
        check(missed == 0 && deepest > 60, "%s: 通った 61 か所のうち %d か所に線が無い (奥行きは %.0f まで)", name, missed, static_cast<double>(deepest));
    };
    for (const TurnOrder order : {TurnOrder::ZYX, TurnOrder::YXZ}) {
        host.space.order = order;
        const auto tip = [&](double t) { return tip_items(t).move(order); };
        const auto far_mover = host.movers[0].place;
        host.own_groups = {0};  // 自分にも効いているときに、本体の行列から回転の順番が分かる
        host.space.group = slide(190) * tip(190);
        host.own_groups = {0, 1};
        expect_deep("奥行きと回転のあるグループ制御の中", [&](double t) { return tip(190).inverse().at(slide(190).inverse().at(slide(t).at(tip(t).at(far_mover(t))))); });
        host.space.group.reset();
        host.own_groups.clear();
        if (order != TurnOrder::YXZ) continue;  // 本体の順番は変わらないので、プラグインは 1 回だけ調べて覚えている
        expect_deep("奥行きと回転のあるグループ制御の外", [&](double t) { return slide(t).at(tip(t).at(far_mover(t))); });
    }
    p.select(L"3D::3D配置") = 0;
    host.space.reset();
    host.movers[0].place = [](double) { return Vec3{60, 0, 0}; };
    host.groups[0].place = spin_items;

    // 効かないもの: 届かないレイヤー・隠したレイヤー・上を受けない設定・対象にしない設定
    host.groups[1].layers = 1;
    expect("届かないグループ制御", [&](double t) { return spin(t).at({60, 0}); });
    host.groups[1].layers = 2;
    expect("内側のグループ制御に届く", [&](double t) { return slide(t).at(spin(t).at({60, 0})); });
    host.hidden_layers = {0};
    expect("隠したグループ制御", [&](double t) { return spin(t).at({60, 0}); });
    host.hidden_layers.clear();
    host.groups[0].follows = false;
    expect("上のグループ制御を受けない", [&](double t) { return spin(t).at({60, 0}); });
    host.movers_in_group = false;
    host.movers[0].place = turning;
    expect("グループ制御の対象にしない", [&](double t) { return turning(t); });
    host.movers_in_group = true;
    host.groups.clear();
    p.track(L"軌跡::レイヤー") = 2;

    // オブジェクトが替わる所では、線が切れる
    p.select(L"軌跡::範囲") = static_cast<int>(TrailRange::UpToNow);
    p.track(L"軌跡::長さ") = 1;
    host.frame = 60;
    host.movers = {{1, 100, 129, [](double frame) { return Vec3{-300 + (frame - 100) * 8, -80, 0}; }},
                   {1, 130, 400, [](double frame) { return Vec3{-100 + (frame - 130) * 8, 80, 0}; }}};
    f = host.render();
    save(f, L"84_trail_cut.png");
    double between = 0;
    for (int y = 0; y < f.picture.height; ++y) {
        const float at = f.top() + static_cast<float>(y);
        for (int x = 0; x < f.picture.width && std::abs(at) < 60; ++x) between += f.picture.at(x, y).a;
    }
    check(between == 0 && span_of(f).area > 1000, "別のオブジェクトの間がつながっている");

    host.warnings.clear();
    p.track(L"軌跡::レイヤー") = FakeHost::kOwnLayer + 1;
    f = host.render();
    check(f.ok && contains(host.warnings, L"自身のレイヤー"), "自分のレイヤーを選んだときの警告が出ない");
    host.warnings.clear();
    p.tick(L"ログ出力") = true;
    p.track(L"軌跡::レイヤー") = 2;
    host.log.clear();
    host.render();
    for (const std::wstring& l : host.log) print_utf8("log", l);
    check(contains(host.log, L"軌跡 レイヤー2(本体の答え 1)"), "軌跡のログが出ない");
}

// 「パスに変換」: 点にしても、絵が変わらない
void convert_scenes(FakeHost& host, Panel& p) {
    const auto message = [&](const wchar_t* text) {
        if (contains(host.log, text)) return true;
        for (const std::wstring& l : host.log) print_utf8("log", l);
        return false;
    };
    const auto convert = [&](const char* name, std::size_t lines, bool all_closed) {
        const Frame before = host.render();
        host.log.clear();
        host.press(L"パスに変換");
        check(p.select(L"種類") == 0, "%s: パスにならない", name);
        check(p.tick(L"閉じる") == all_closed, "%s: 「閉じる」が %d", name, p.tick(L"閉じる") ? 1 : 0);
        check(message(L"に入れました"), "%s: 結果のログが出ない", name);
        check(to_path(host.data(0)).size() == lines, "%s: 線が %zu 本になった", name, to_path(host.data(0)).size());
        const Frame after = host.render();
        save(after, (L"85_convert_" + std::to_wstring(lines) + L".png").c_str(), 1000, 700);
        const Difference d = differ(before, after);
        check(d.worst < 0.02f, "%s: 変換で絵が変わった (%.3f、(%.0f, %.0f))", name, d.worst, d.x, d.y);
        check(after.points() == static_cast<int>(host.data(0).count), "%s: 点の印が %d 個", name, after.points());
        // 線ごとに閉じているかで、伸ばす印の数が決まる
        check((after.count(host::Grab::Extend) == 0) == all_closed, "%s: 伸ばす印が %d 個", name, after.count(host::Grab::Extend));
    };
    p.reset();
    p.select(L"種類") = static_cast<int>(Source::Text);
    set_text(host, L"io", g_font);
    p.track(L"太さ") = 10;
    p.select(L"トリム::順番") = 1;
    p.track(L"トリム::終了") = 80;
    p.track(L"リピーター::数") = 2;
    p.track(L"リピーター::平行") = 12;
    convert("文字", 4, true);  // 「i」の点と縦の棒、「o」の外と内。まとまりも残るので、順番と平行の絵も同じ

    // 点が多すぎるときは断る
    p.reset();
    p.select(L"種類") = static_cast<int>(Source::Text);
    set_text(host, L"多すぎる文字の並びは、二百五十六個の点に入りません", g_font);
    host.log.clear();
    host.press(L"パスに変換");
    check(p.select(L"種類") == static_cast<int>(Source::Text) && host.writes == 0 && message(L"256 個まで"), "点が多すぎるのに変換した");

    // 閉じた線と開いた線が混ざった SVG
    p.reset();
    const std::filesystem::path file = svg_file(kIcon);
    const std::wstring name = file.wstring();
    p.select(L"種類") = static_cast<int>(Source::Svg);
    host.item<FILTER_ITEM_FILE>(L"SVG")->value = name.c_str();
    p.track(L"SVG::大きさ") = 600;  // 小さいと、伸ばす印がほかの点に近すぎて出ない
    p.track(L"太さ") = 6;
    convert("SVG", 3, false);
    std::error_code ec;
    std::filesystem::remove(file, ec);

    p.reset();
    p.select(L"種類") = static_cast<int>(Source::Trail);
    p.track(L"軌跡::レイヤー") = 2;
    p.track(L"軌跡::長さ") = 0.5;
    host.frame = 60;
    host.movers = {{1, 0, 400, [](double frame) { return Vec3{(frame - 145) * 12, 80 * std::sin(frame * 0.3), 0}; }}};
    convert("軌跡", 1, false);
    p.reset();
}

// リピーターと一緒に使う
void repeat_scenes_with_text(FakeHost& host, Panel& p) {
    p.reset();
    p.select(L"種類") = static_cast<int>(Source::Text);
    set_text(host, L"光o", g_font);
    p.track(L"太さ") = 5;
    p.track(L"リピーター::数") = 5;
    p.track(L"リピーター::平行") = 12;
    p.track(L"リピーター::色相") = 40;
    set_colors(p.color(), {{0xff5060}});
    Frame f = host.render();
    save(f, L"86_text_parallel.png", 1000, 500);
    check(f.ok && host.warnings.empty(), "文字の「平行」が描けない");
    // 隣の文字とつながる所・穴がふさがる所・細い線が消える所 (正しさは core のテストで見る。ここでは落ちないことと、見本の絵)
    for (const auto& [text, name] : {std::pair{L"ooo", L"87_text_merge_o.png"}, std::pair{L"永遠の光", L"87_text_merge.png"}, std::pair{L"Boo 回る", L"87_text_merge_mix.png"}}) {
        set_text(host, text, g_font);
        for (const double d : {4.0, 9.0, 14.0, -3.0}) {
            p.track(L"リピーター::平行") = d;
            f = host.render();
            check(f.ok && span_of(f).area > 0, "文字の「平行」 %.0f が描けない", d);
        }
        p.track(L"リピーター::平行") = 9;
        save(host.render(), name, 1280, 500);
    }
    check(host.warnings.empty(), "文字の「平行」で警告が出た");
    // ずらした線の作り置きが、前の値に引きずられない
    p.track(L"トリム::終了") = 60;
    p.track(L"リピーター::数") = 3;
    f = host.render();
    p.track(L"リピーター::平行") = 20;
    host.render();
    p.track(L"リピーター::数") = 5;
    host.render();
    p.track(L"テキスト::サイズ") = 180;
    host.render();
    p.track(L"テキスト::サイズ") = 300;
    p.track(L"リピーター::数") = 3;
    p.track(L"リピーター::平行") = 9;
    check(same(f.picture, host.render().picture), "「平行」の値を変えて戻すと、絵が変わる");

    // 「時間」: 前の時間のサイズで描いたコピーになる
    p.reset();
    p.select(L"種類") = static_cast<int>(Source::Text);
    set_text(host, L"o", g_font);
    p.track(L"太さ") = 4;
    host.moves[L"テキスト::サイズ"] = [](double frame) { return 100 + frame * 5; };
    host.frame = 60;
    p.track(L"リピーター::数") = 2;
    p.track(L"リピーター::時間") = 0.5;
    f = host.render();
    save(f, L"86_text_time.png");
    host.moves.clear();
    p.track(L"リピーター::数") = 1;
    p.track(L"テキスト::サイズ") = 400;
    const Frame large = host.render();
    p.track(L"テキスト::サイズ") = 250;
    const Frame early = host.render();
    check(std::abs(span_of(f).area - span_of(large).area - span_of(early).area) < 250, "「時間」のコピーの面積が違う (%.0f、%.0f + %.0f)", span_of(f).area, span_of(large).area,
          span_of(early).area);
}

}  // namespace

void source_scenes(FakeHost& host) {
    Panel p{host};
    count_samples(host);
    find_test_font(host, p);
    text_scenes(host, p);
    order_scenes(host, p);
    svg_scenes(host, p);
    trail_scenes(host, p);
    convert_scenes(host, p);
    repeat_scenes_with_text(host, p);
    p.reset();
}

}  // namespace stroke::host_test
