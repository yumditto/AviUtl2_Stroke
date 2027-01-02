// S8 の場面: 内蔵モーションブラー (docs/s8-paint-marks-brush.md)
//
// 正解は、値を少しずつずらした絵を 1 枚ずつ描き (モーションブラーなし)、リニアで平均したもの
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "space_kit.hpp"

namespace stroke::host_test {

namespace {

constexpr int kSoft = 1;
using Moves = std::map<std::wstring, std::function<double(double)>>;

// i 番目に重ねる時間 (今から何フレーム後か)
double time_of(int i, int count, double shutter = 180) { return shutter / 360.0 * ((i + 0.5) / count - 0.5); }

// リニア・乗算済みα の絵を、場所を合わせて足す
struct Sum {
    int left = 0, top = 0, width = 0, height = 0;
    std::vector<Pixel> pixels;

    Sum(int l, int t, int w, int h) : left(l), top(t), width(w), height(h), pixels(static_cast<std::size_t>(w) * static_cast<std::size_t>(h)) {}
    void add(const Picture& p, int x0, int y0, float share) {
        for (int y = 0; y < p.height; ++y) {
            for (int x = 0; x < p.width; ++x) {
                const int px = x + x0 - left, py = y + y0 - top;
                const Pixel& c = p.at(x, y);
                if (px < 0 || py < 0 || px >= width || py >= height || !(c.a > 0)) continue;
                Pixel& s = pixels[static_cast<std::size_t>(py) * static_cast<std::size_t>(width) + static_cast<std::size_t>(px)];
                const auto part = [&](float v) { return srgb_to_linear(v / c.a) * c.a * share; };
                s.r += part(c.r);
                s.g += part(c.g);
                s.b += part(c.b);
                s.a += c.a * share;
            }
        }
    }
    // 描いた絵との、一番大きい違い。count = 0.02 より大きく違う画素の数
    float worst(const Picture& p, int x0, int y0, int* count = nullptr) const {
        Sum own(left, top, width, height);
        own.add(p, x0, y0, 1);
        float most = 0;
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            const float d = gap(own.pixels[i], pixels[i]);
            most = std::max(most, d);
            if (count && d > 0.02f) ++*count;
        }
        return most;
    }
};
int left_of(const Frame& f) { return static_cast<int>(std::lround(f.left())); }
int top_of(const Frame& f) { return static_cast<int>(std::lround(f.top())); }

Moves shifted(const Moves& moves, double by) {
    Moves out;
    for (const auto& [name, move] : moves) out[name] = [move, by](double f) { return move(f + by); };
    return out;
}

// 項目を moves で動かし、モーションブラーで描いた絵が、1 枚ずつ描いて平均したものと同じか
Frame check_average(const char* name, FakeHost& host, Panel& p, const Moves& moves, float slack = 0.004f, double shutter = 180) {
    host.frame = 30;
    p.tick(L"モーションブラー") = false;
    std::vector<Frame> frames;
    for (int i = 0; i < 8; ++i) {
        host.moves = shifted(moves, time_of(i, 8, shutter));
        frames.push_back(host.render(false));
    }
    host.moves = moves;
    const Frame sharp = host.render(false);
    p.tick(L"モーションブラー") = true;
    p.track(L"シャッター") = shutter;
    const Frame blurred = host.render(false);
    int x0 = 1 << 20, y0 = 1 << 20, x1 = -x0, y1 = -y0;
    for (const Frame& f : frames) {
        x0 = std::min(x0, left_of(f));
        y0 = std::min(y0, top_of(f));
        x1 = std::max(x1, left_of(f) + f.picture.width);
        y1 = std::max(y1, top_of(f) + f.picture.height);
    }
    Sum mean(x0, y0, x1 - x0, y1 - y0);
    for (const Frame& f : frames) mean.add(f.picture, left_of(f), top_of(f), 1.0f / 8);
    const float worst = mean.worst(blurred.picture, left_of(blurred), top_of(blurred));
    const Difference moved = differ(blurred, sharp);
    std::printf("%s: 平均との違い %.4f、ぶれで変わった量 %.1f\n", name, static_cast<double>(worst), moved.sum);
    check(blurred.ok && worst < slack, "%s: 1 枚ずつ描いて平均した絵と %.4f 違う", name, static_cast<double>(worst));
    check(moved.sum > 1, "%s: ぶれていない", name);
    host.moves.clear();
    return blurred;
}

void flat(FakeHost& host, Panel& p) {
    // 伸びていく線
    p.reset();
    p.rainbow();
    p.track(L"太さ") = 30;
    save(check_average("トリム", host, p, {{L"トリム::終了", [](double f) { return f * 1.5; }}}), L"150_trim.png");
    // 太さと色相。色の表も、時間ごとに違う
    p.reset();
    p.rainbow();
    save(check_average("太さと色相", host, p, {{L"太さ", [](double f) { return f * 2.0; }}, {L"色::色相", [](double f) { return f * 40; }}}), L"150_width_hue.png");
    // 回る図形。シャッターを長く
    p.reset();
    p.circle(260);
    p.select(L"図形") = static_cast<int>(ShapeKind::Star);
    p.track(L"太さ") = 8;
    save(check_average("星の大きさ", host, p, {{L"幅", [](double f) { return f * 12; }}, {L"高さ", [](double f) { return 500 - f * 8; }}}, 0.004f, 360), L"150_star.png");
    // コピー。「時間」で、前の値で描くコピーも一緒にぶれる
    p.reset();
    p.rainbow();
    p.track(L"太さ") = 12;
    p.track(L"リピーター::数") = 5;
    p.track(L"リピーター::Y") = 24;
    p.track(L"リピーター::時間") = 0.1;
    save(check_average("コピーの時間", host, p, {{L"トリム::終了", [](double f) { return f * 2.0; }}, {L"リピーター::回転", [](double f) { return f * 0.5; }}}), L"151_copies.png");
    // やわらか
    p.reset();
    p.rainbow();
    p.select(L"描き方") = kSoft;
    p.track(L"太さ") = 50;
    p.track(L"やわらか::濃い所の明るさ") = 60;
    save(check_average("やわらか", host, p, {{L"トリム::終了", [](double f) { return f * 1.7; }}, {L"不透明度", [](double f) { return f * 3; }}}), L"152_soft.png");
    // 塗りと飾り
    p.reset();
    p.circle(260);
    p.track(L"太さ") = 10;
    p.select(L"端の飾り::終点") = 1;
    p.tick(L"塗り::塗る") = true;
    save(check_average("塗りと飾り", host, p, {{L"トリム::終了", [](double f) { return f * 2; }}}), L"153_paint.png");
    // 発光: 明るい線が動いた跡も、光の量のまま平均する
    p.reset();
    p.track(L"太さ") = 30;
    p.track(L"色::発光") = 4;
    save(check_average("発光", host, p, {{L"トリム::終了", [](double f) { return f * 1.5; }}}, 0.03f), L"150_glow.png");
    // 画像ブラシ: 「並べる」の回転と、「くり返す」のずらし
    for (const int fit : {0, 2}) {
        p.reset();
        Picture picture{64, 32, {}};
        for (int i = 0; i < 64 * 32; ++i) picture.pixels.push_back({static_cast<float>(i % 64) / 64, static_cast<float>(i / 64) / 32, 0.3f, 1});
        host.files[L"card"] = picture;
        p.select(L"画像ブラシ::種類") = 1;
        host.item<FILTER_ITEM_FILE>(L"画像ブラシ::ファイル")->value = L"card";
        p.select(L"画像ブラシ::貼り方") = fit;
        p.track(L"太さ") = 40;
        save(check_average(fit == 0 ? "画像ブラシ (くり返す)" : "画像ブラシ (並べる)", host, p,
                           {{L"画像ブラシ::ずらし", [](double f) { return f * 10; }}, {L"画像ブラシ::回転", [](double f) { return f * 15; }}, {L"トリム::終了", [](double f) { return f * 2; }}}, fit == 0 ? 0.004f : 0.012f),
             fit == 0 ? L"157_brush_repeat.png" : L"157_brush_place.png");
    }
}

void rules(FakeHost& host, Panel& p) {
    // 動かない物は、ぶれなしと全く同じ絵
    p.reset();
    p.rainbow();
    p.track(L"シャッター") = 360;
    host.frame = 30;
    const Frame plain = host.render();
    p.tick(L"モーションブラー") = true;
    p.tick(L"ログ出力") = true;
    host.log.clear();
    check(same(plain.picture, host.render().picture) && !contains(host.log, L"モーションブラー="), "動かないのに、絵が変わった");
    // 動く設定でも、値が同じなら 1 回だけ描く
    host.moves = {{L"太さ", [](double f) { return f < 20 ? f : 20.0; }}};
    host.log.clear();
    p.track(L"太さ") = 20;
    check(same(plain.picture, host.render().picture) && !contains(host.log, L"モーションブラー="), "値が止まっている間も重ねている");
    // 回数: プレビューは 8 まで、最高は項目の数
    host.moves = {{L"太さ", [](double f) { return f; }}};
    const auto times = [&](int quality, double count) {
        p.select(L"品質") = quality;
        p.track(L"回数") = count;
        host.log.clear();
        host.render();
        for (const int n : {4, 8, 12, 32}) {
            if (contains(host.log, (L"モーションブラー=" + std::to_wstring(n) + L"回").c_str())) return n;
        }
        return 0;
    };
    check(times(1, 32) == 8 && times(1, 4) == 4 && times(2, 32) == 32 && times(2, 12) == 12, "重ねる回数が違う");
    host.edit_state = EDIT_HANDLE::EDIT_STATE_SAVE;
    check(times(0, 32) == 32, "書き出しで、最高の回数にならない");
    host.edit_state = EDIT_HANDLE::EDIT_STATE_EDIT;
    check(times(0, 32) == 8, "編集中に、プレビューの回数にならない");
    // 2 つの品質で、場所が変わらない
    p.track(L"回数") = 32;
    host.moves = {{L"トリム::終了", [](double f) { return f * 1.5; }}};
    p.select(L"品質") = 1;
    const Frame preview = host.render();
    p.select(L"品質") = 2;
    const Frame best = host.render();
    const double a = span_of(preview).area, b = span_of(best).area;
    check(std::abs(a - b) < b * 0.01, "品質でぶれの量が違う (%.1f / %.1f)", a, b);
    save(best, L"150_trim_best.png");
    // 「変化速度」だけで動く
    p.reset();
    host.moves.clear();
    p.tick(L"モーションブラー") = true;
    p.track(L"変形::ノイズ") = 60;
    p.track(L"変形::変化速度") = 400;
    host.frame = 30;
    const Frame shaking = host.render();
    p.tick(L"モーションブラー") = false;
    check(differ(shaking, host.render()).count > 50, "「変化速度」で動く線がぶれない");
    save(shaking, L"150_noise.png");
    // 始まりと終わりを越えて読まない
    p.reset();
    double lowest = 1e9, highest = -1e9;
    host.moves = {{L"太さ", [&](double f) {
                       lowest = std::min(lowest, f);
                       highest = std::max(highest, f);
                       return 10 + f;
                   }}};
    p.tick(L"モーションブラー") = true;
    p.track(L"シャッター") = 720;
    host.frame = 0;
    check(host.render().ok && lowest >= 0, "オブジェクトの始まりより前 (%.2f) を読んだ", lowest);
    host.frame = 299;
    check(host.render().ok && highest <= 299, "オブジェクトの終わりより後 (%.2f) を読んだ", highest);
    // 読めない本体
    host.no_past = true;
    host.warnings.clear();
    host.frame = 30;
    check(host.render().ok && host.warnings.size() == 1, "ほかの時間を読めない本体で、知らせが 1 度でない");
    host.no_past = false;
    host.moves.clear();
}

// 軌跡: 線の先が、オブジェクトの動きに沿ってぶれる
void trails(FakeHost& host, Panel& p) {
    p.reset();
    host.frame = 40;
    const auto round = [](double f) { return Vec3{160 * std::cos(f * 0.2), 120 * std::sin(f * 0.2), 0}; };
    host.movers = {{1, 50, 2000, round}};
    p.select(L"種類") = 4;
    p.track(L"軌跡::レイヤー") = 2;
    p.track(L"軌跡::長さ") = 0.25;
    p.track(L"太さ") = 16;
    p.rainbow();
    std::vector<Frame> frames;
    for (int i = 0; i < 8; ++i) {
        const double by = time_of(i, 8, 360);
        host.movers[0].place = [=](double f) { return round(f + by); };
        frames.push_back(host.render(false));
    }
    host.movers[0].place = round;
    p.tick(L"モーションブラー") = true;
    p.track(L"シャッター") = 360;
    host.spots_read = 0;
    const Frame blurred = host.render(false);
    save(blurred, L"154_trail.png");
    Sum mean(left_of(blurred) - 8, top_of(blurred) - 8, blurred.picture.width + 16, blurred.picture.height + 16);
    for (const Frame& f : frames) mean.add(f.picture, left_of(f), top_of(f), 1.0f / 8);
    const float worst = mean.worst(blurred.picture, left_of(blurred), top_of(blurred));
    std::printf("軌跡: 平均との違い %.3f、座標を聞いた数 %d\n", static_cast<double>(worst), host.spots_read);
    // フレームの間の場所は、前後のフレームから決めるので、わずかに違う
    check(blurred.ok && worst < 0.2f, "軌跡: ずらして描いた絵の平均と %.3f 違う", static_cast<double>(worst));
    check(host.spots_read < 60, "軌跡: 同じフレームを何度も聞いている (%d 回)", host.spots_read);
    // 止まっているものは、ぶれなしと同じ
    host.movers[0].place = [](double) { return Vec3{60, 20, 0}; };
    const Frame still = host.render(false);
    p.tick(L"モーションブラー") = false;
    check(same(still.picture, host.render(false).picture), "止まっている軌跡の絵が変わった");
    host.movers.clear();
}

// 本体の 3D 空間に置いた絵
void in_space(FakeHost& host, Panel& p) {
    Room room{host};
    for (const int style : {0, kSoft}) {
        for (const bool painted : {false, true}) {
            p.reset();
            host.space.reset();
            orbit(host.space, 30, 15);
            p.rainbow();
            p.select(L"描き方") = style;
            p.select(L"種類") = 1;
            p.select(L"図形") = static_cast<int>(ShapeKind::Helix);
            p.track(L"太さ") = style == kSoft ? 40 : 16;
            p.select(L"3D::3D配置") = 1;
            p.select(L"端の飾り::終点") = 1;
            p.tick(L"塗り::塗る") = painted;
            const Moves moves{{L"巻き数", [](double f) { return f * 0.1; }}, {L"トリム::終了", [](double f) { return f * 3; }}};
            host.frame = 30;
            Sum mean(0, 0, 1920, 1080);
            for (int i = 0; i < 8; ++i) {
                host.moves = shifted(moves, time_of(i, 8));
                mean.add(room.shoot(), 0, 0, 1.0f / 8);
            }
            p.tick(L"モーションブラー") = true;
            host.moves = moves;
            const Picture screen = room.shoot();
            host.moves.clear();
            int wrong = 0;
            const float worst = mean.worst(screen, 0, 0, &wrong);
            save_screen(screen, (L"155_space_" + std::to_wstring(style) + (painted ? L"_fill.png" : L".png")).c_str());
            std::printf("立体 描き方 %d 塗り %d: 平均との違い %.3f (%d 画素)\n", style, painted ? 1 : 0, static_cast<double>(worst), wrong);
            check(room.frame.ok || host.warnings.empty(), "立体のモーションブラーを描けない");
            // 「くっきり」の 1 枚は、線どうしの境い目の画素を 2 枚の板に分けて描くので、そこだけ少し違う
            check(worst < (style == kSoft ? 0.02f : 0.15f) && wrong < 1000, "立体 描き方 %d 塗り %d: 1 枚ずつ描いて平均した絵と %.3f 違う", style, painted ? 1 : 0, static_cast<double>(worst));
        }
    }
    host.space.reset();
}

// 輪郭ストローク: どの重ね方でも、元の画像はぶれない
void on_image(FakeHost& host) {
    host.use(Effect::Outline);
    Panel p{host};
    Picture image;
    image.width = 260;
    image.height = 200;
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const float a = std::clamp(80.5f - std::hypot(static_cast<float>(x) - 129.5f, static_cast<float>(y) - 99.5f), 0.0f, 1.0f);
            image.pixels.push_back({0.2f * a, 0.4f * a, 0.8f * a, a});
        }
    }
    const wchar_t* const names[4] = {L"156_alone.png", L"156_over.png", L"156_under.png", L"156_inside.png"};
    for (int mode = 0; mode < 4; ++mode) {
        host.reset();
        set_colors(p.color(), {{0xffe060}});
        p.select(L"合成") = mode;
        p.track(L"太さ") = 14;
        host.frame = 30;
        const Frame still = host.render_on(image);
        p.tick(L"モーションブラー") = true;
        check(same(still.picture, host.render_on(image).picture), "輪郭 合成 %d: 動かないのに、絵が変わった", mode);
        const Moves moves{{L"位置", [](double f) { return f * 10 - 300; }}, {L"トリム::終了", [](double f) { return f * 2; }}};
        host.moves = moves;
        const Frame f = host.render_on(image);
        save(f, names[mode]);
        check(f.ok, "輪郭 合成 %d: 描けない", mode);
        const auto at = [&](double x, double y) { return f.picture.at(static_cast<int>(std::floor(x - static_cast<double>(f.left()))), static_cast<int>(std::floor(y - static_cast<double>(f.top())))); };
        const Pixel middle = at(0, 0);
        check(mode == 0 ? middle.a == 0 : std::abs(middle.a - 1) < 0.001f && std::abs(middle.b - 0.8f) < 0.002f, "輪郭 合成 %d: 元の画像が変わった", mode);
        if (mode == 0) {
            Sum mean(left_of(f) - 20, top_of(f) - 20, f.picture.width + 40, f.picture.height + 40);
            p.tick(L"モーションブラー") = false;
            for (int i = 0; i < 8; ++i) {
                host.moves = shifted(moves, time_of(i, 8));
                const Frame one = host.render_on(image);
                mean.add(one.picture, left_of(one), top_of(one), 1.0f / 8);
            }
            const float worst = mean.worst(f.picture, left_of(f), top_of(f));
            std::printf("輪郭: 平均との違い %.4f\n", static_cast<double>(worst));
            check(worst < 0.004f, "輪郭: 1 枚ずつ描いて平均した絵と %.4f 違う", static_cast<double>(worst));
        }
        host.moves.clear();
    }
    host.reset();
    host.use(Effect::Media);
}

// 絵を分けて描いても、同じになる
void tiles(FakeHost& host) {
    render::Renderer whole, parts;
    parts.max_tile = 128;
    StrokeStyle style;
    style.width = 20;
    std::vector<StrokeMesh> meshes;
    for (int i = 0; i < 5; ++i) {
        meshes.push_back(build_mesh(lay_out(flatten({make_shape({ShapeKind::Star, 300.0f + static_cast<float>(i) * 12, 300})}, 0.05, 10), Layout(), 10, 0.05), style, 0.05));
    }
    const Ramp white = make_ramp(Gradient());
    const auto draw = [&](render::Renderer& renderer, int scale, render::DrawReport& report) {
        std::vector<render::DrawParams> params(meshes.size());
        for (std::size_t i = 0; i < meshes.size(); ++i) {
            params[i].mesh = &meshes[i];
            params[i].style = style;
            params[i].ramp = &white;
            params[i].scale = scale;
            params[i].origin_x = params[i].origin_y = 200;
        }
        D3D11_TEXTURE2D_DESC d{};
        d.Width = d.Height = 400;
        d.MipLevels = d.ArraySize = 1;
        d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        d.SampleDesc.Count = 1;
        d.BindFlags = D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> image;
        std::wstring error;
        if (FAILED(host.device()->CreateTexture2D(&d, nullptr, &image)) || !renderer.draw(image.Get(), params, report, error)) {
            print_utf8("描けない:", error);
            return Picture{};
        }
        return read_back(host.device(), host.context(), image.Get());
    };
    for (const int scale : {1, 2}) {
        render::DrawReport a, b;
        const Picture one = draw(whole, scale, a), many = draw(parts, scale, b);
        float worst = one.pixels.empty() || one.pixels.size() != many.pixels.size() ? 1.0f : 0.0f;
        for (std::size_t i = 0; worst < 1.0f && i < one.pixels.size(); ++i) worst = std::max(worst, gap(one.pixels[i], many.pixels[i]));
        std::printf("タイル ×%d: %d 枚と %d 枚の違い %.5f\n", scale, a.tiles, b.tiles, static_cast<double>(worst));
        // 場所の足し引きの丸めの分だけ違う
        check(worst < 0.03f && a.tiles == 1 && b.tiles > 4 && a.times == 5, "分けて描くと、絵が %.3f 違う (×%d、%d / %d 枚)", static_cast<double>(worst), scale, a.tiles, b.tiles);
    }
}

}  // namespace

void blur_scenes(FakeHost& host) {
    host.use(Effect::Media);
    Panel p{host};
    host.data(0) = kPlaced;
    flat(host, p);
    rules(host, p);
    trails(host, p);
    in_space(host, p);
    tiles(host);
    on_image(host);
    p.reset();
}

}  // namespace stroke::host_test
