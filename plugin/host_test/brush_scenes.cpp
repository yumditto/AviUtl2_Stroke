// S8 の場面: 画像ブラシ (docs/s8-paint-marks-brush.md)
//
// 場所が色で分かる絵 (赤 = 左から右、緑 = 上から下) を貼り、描いた画素の色から、画像のどこが出たかを読み戻して確かめる
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <numbers>
#include <string>
#include <vector>

#include "space_kit.hpp"

namespace stroke::host_test {

namespace {

constexpr double kPi = std::numbers::pi;
constexpr wchar_t kCard[] = L"C:\\絵\\card.png";

enum Fit { Repeat = 0, Stretch = 1, Place = 2 };
enum From { NoBrush = 0, File = 1, Layer = 2 };

Picture paint(int width, int height, const std::function<Pixel(double, double)>& color) {
    Picture p{width, height, {}};
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            Pixel c = color((x + 0.5) / width, (y + 0.5) / height);
            c.r *= c.a;
            c.g *= c.a;
            c.b *= c.a;
            p.pixels.push_back(c);
        }
    }
    return p;
}
// 場所が色で分かる絵
Picture card(int width = 128, int height = 64) {
    return paint(width, height, [](double u, double v) { return Pixel{static_cast<float>(u), static_cast<float>(v), 0.25f, 1}; });
}
// 見本: 右を向いた葉、透けた所がある
Picture leaf() {
    return paint(192, 96, [](double u, double v) {
        const double y = (v - 0.5) * 2, wide = 0.92 * std::pow(std::sin(kPi * std::pow(u, 0.75)), 0.9), inside = (wide - std::abs(y)) * 24;
        const double vein = std::min(std::abs(y) * 14, std::abs(std::fmod(u * 9 + std::abs(y) * 1.6, 1.0) - 0.5) * 5 + 0.25);
        const float a = static_cast<float>(std::clamp(inside, 0.0, 1.0)), light = static_cast<float>(std::clamp(0.62 + 0.38 * std::min(vein, 1.0), 0.0, 1.0));
        return Pixel{0.30f * light, 0.78f * light, 0.36f * light, a};
    });
}
// 見本: ロープ
Picture rope() {
    return paint(96, 96, [](double u, double v) {
        const double y = (v - 0.5) * 2, edge = std::sqrt(std::max(1 - y * y, 0.0)), at = u * 2 + v * 0.9 + 0.12 * y * y;
        const double strand = std::fmod(at, 1.0), light = (0.35 + 0.65 * std::sin(kPi * strand)) * (0.45 + 0.55 * edge);
        return Pixel{static_cast<float>(0.93 * light), static_cast<float>(0.74 * light), static_cast<float>(0.46 * light), static_cast<float>(std::clamp(edge * 8, 0.0, 1.0))};
    });
}

struct Brush : Panel {
    void start(Fit fit, const Picture& picture = card()) {
        reset();
        host.files[kCard] = picture;
        select(L"画像ブラシ::種類") = File;
        host.item<FILTER_ITEM_FILE>(L"画像ブラシ::ファイル")->value = kCard;
        select(L"画像ブラシ::貼り方") = fit;
        track(L"太さ") = 40;
    }
    void points(std::initializer_list<PathPoint> p, bool closed = false) {
        set_points(host.data(0), p);
        tick(L"閉じる") = closed;
    }
};

// 画素に出ている、画像の場所
struct Seen {
    double u = -1, v = -1;
    float a = 0;
};
Seen seen_at(const Frame& f, double x, double y) {
    const int px = static_cast<int>(std::floor(x - static_cast<double>(f.left()))), py = static_cast<int>(std::floor(y - static_cast<double>(f.top())));
    if (px < 0 || py < 0 || px >= f.picture.width || py >= f.picture.height) return {};
    const Pixel c = f.picture.at(px, py);
    return c.a > 0 ? Seen{c.r / c.a, c.g / c.a, c.a} : Seen{};
}

// (x, y) の画素の真ん中に、画像の (u, v) が出ているか。境い目の近くでは呼ばない
void check_spot(const char* name, const Frame& f, double x, double y, double u, double v, double slack = 0.02) {
    const Seen s = seen_at(f, x, y);
    check(s.a > 0.99f && std::abs(s.u - u) < slack && std::abs(s.v - v) < slack, "%s: (%.0f, %.0f) に画像の (%.3f, %.3f) が出ている (正解 %.3f, %.3f)。濃さ %.3f", name, x, y, s.u, s.v, u, v, s.a);
}

// まっすぐな線: くり返す・伸ばす・並べる
void straight(FakeHost& host, Brush& p) {
    const std::initializer_list<PathPoint> line{pt(-200, 0), pt(200, 0)};
    p.start(Repeat);
    p.points(line);
    Frame f = host.render();
    save(f, L"160_brush_repeat.png");
    check(f.ok && host.warnings.empty(), "画像ブラシで描けない、または警告が出た");
    check(host.copied.size() == 1 && host.copied[0] == std::wstring(L"image:") + kCard, "画像ファイルを読んでいない");
    // 太さ 40 なので、縦横比 2 の画像 1 枚は 80px
    for (const double x : {-190.5, -140.5, -90.5, 0.5, 110.5, 170.5}) {
        for (const double y : {-15.5, 0.5, 12.5}) {
            const double at = (x + 200) / 80;
            check_spot("くり返す", f, x, y, at - std::floor(at), (y + 20) / 40);
        }
    }
    const Span size = span_of(f);
    check(std::abs(size.area - 400 * 40) < 40, "画像ブラシの線の面積 %.1f (正解 16000)", size.area);
    p.track(L"画像ブラシ::ずらし") = 25;
    check_spot("ずらし", host.render(), -140.5, 0.5, 0.49375, 0.5125);
    p.track(L"画像ブラシ::ずらし") = 0;
    p.track(L"画像ブラシ::長さ") = 200;
    check_spot("長さ", host.render(), -140.5, 0.5, 59.5 / 160, 0.5125);

    p.start(Stretch);
    p.points(line);
    f = host.render();
    save(f, L"160_brush_stretch.png");
    for (const double x : {-195.5, -100.5, 0.5, 150.5}) check_spot("伸ばす", f, x, 5.5, (x + 200) / 400, 25.5 / 40);

    p.start(Place);
    p.points(line);
    p.track(L"画像ブラシ::間隔") = 125;
    f = host.render();
    save(f, L"160_brush_place.png");
    // 100px ごとのます目の真ん中に、80px の画像
    check_spot("並べる", f, -150.5, 0.5, 0.49375, 0.5125);
    check_spot("並べる", f, 120.5, -10.5, 10.5 / 80, 9.5 / 40);
    check(seen_at(f, -100, 0).a < 0.01f && seen_at(f, 195, 0).a < 0.01f, "並べた画像の間があいていない");
    p.track(L"画像ブラシ::回転") = 90;
    f = host.render();
    check_spot("並べる (回転)", f, -149.5, 20.5, 60.5 / 80, 19.5 / 40);
}

// 円: 曲げても、画像の場所が正しい。閉じ目で絵が続く
void curved(FakeHost& host, Brush& p) {
    for (const int fit : {static_cast<int>(Repeat), static_cast<int>(Stretch), static_cast<int>(Place)}) {
        p.start(static_cast<Fit>(fit));
        p.circle(300);
        const Frame f = host.render();
        const std::wstring names[3] = {L"repeat", L"stretch", L"place"};
        save(f, (L"161_circle_" + names[fit] + L".png").c_str());
        const double around = kPi * 300;
        const int count = fit == Stretch ? 1 : static_cast<int>(std::lround(around / 80));
        // 円の初めの点を、絵から探す: 画像の左の端が来る所
        int good = 0, tested = 0;
        double start = 0, worst = 0;
        // 初めの点は真上。右回り
        start = -kPi / 2;
        for (int i = 0; i < 360; ++i) {
            const double angle = start + (i + 0.37) * kPi / 180;
            for (const double r : {137.0, 150.0, 163.0}) {
                const double x = std::floor(r * std::cos(angle)) + 0.5, y = std::floor(r * std::sin(angle)) + 0.5;
                const double turn = std::atan2(y, x) - start, at = (turn - std::floor(turn / (2 * kPi)) * 2 * kPi) / (2 * kPi) * count, u = at - std::floor(at);
                if (fit == Place) continue;
                if (u < 0.03 || u > 0.97) continue;
                const Seen s = seen_at(f, x, y);
                const double v = (std::hypot(x, y) - 130) / 40;
                const double away = std::max(std::abs(s.u - u), std::abs(s.v - (1 - v)));
                worst = std::max(worst, away);
                ++tested;
                if (s.a > 0.99f && away < 0.02) ++good;
            }
        }
        std::printf("円 %d: 確かめた %d 点のうち %d 点が合う (一番大きい違い %.4f)\n", fit, tested, good, worst);
        check(good == tested, "円に貼った画像の場所が違う (貼り方 %d: %d / %d 点、一番大きい違い %.3f)", fit, good, tested, worst);
        if (fit != Place) {
            const Span size = span_of(f);
            check(std::abs(size.area - kPi * (170.0 * 170 - 130 * 130)) < 60, "円に貼った画像の面積 %.1f (正解 %.1f)", size.area, kPi * (170.0 * 170 - 130 * 130));
        }
    }
}

// 見本の絵
void samples(FakeHost& host, Brush& p) {
    const auto wave = [&] { p.points({pt(-300, 60, 0, 0, 120, -220), pt(0, 0, -120, 160, 120, -160), pt(300, -60, -120, 220, 0, 0)}); };
    p.start(Repeat, rope());
    wave();
    p.track(L"太さ") = 48;
    save(host.render(false), L"162_rope.png");
    const wchar_t* const names[3] = {L"162_leaf_repeat.png", L"162_leaf_stretch.png", L"162_leaf_place.png"};
    for (int fit = 0; fit < 3; ++fit) {
        p.start(static_cast<Fit>(fit), leaf());
        wave();
        p.track(L"太さ") = 60;
        save(host.render(false), names[fit]);
    }
}

// 角: 外側は「角」の設定で埋まり、内側は 2 つの区間の真ん中で切れる。どこも 2 度は塗らない
void corners(FakeHost& host, Brush& p) {
    const wchar_t* const names[3] = {L"163_corner_miter.png", L"163_corner_round.png", L"163_corner_bevel.png"};
    const wchar_t* const half[3] = {L"163_half_miter.png", L"163_half_round.png", L"163_half_bevel.png"};
    for (int join = 0; join < 3; ++join) {
        const auto shape = [&] { p.points({pt(-200, 100), pt(-60, -100), pt(0, 100), pt(160, 100), pt(160, -60)}); };
        p.start(Repeat);
        shape();
        p.select(L"角") = join;
        save(host.render(), names[join]);
        // 半分透けた 1 色の絵なら、どこも同じ濃さになる。ふつうの線と同じ形で、同じ面積
        p.start(Repeat, paint(64, 64, [](double, double) { return Pixel{1, 1, 1, 0.5f}; }));
        shape();
        p.select(L"角") = join;
        const Frame f = host.render(false);
        save(f, half[join]);
        float most = 0;
        for (const Pixel& c : f.picture.pixels) most = std::max(most, c.a);
        check(most < 0.505f, "角 %d: 半分透けた画像が重なって、濃さが %.3f になった", join, most);
        const double area = span_of(f).area;
        p.reset();
        shape();
        p.track(L"太さ") = 40;
        p.select(L"角") = join;
        p.select(L"始点の端") = p.select(L"終点の端") = static_cast<int>(Cap::Butt);
        const double plain = span_of(host.render(false)).area;
        std::printf("角 %d: 画像ブラシの面積 %.1f、ふつうの線 %.1f\n", join, area * 2, plain);
        check(std::abs(area * 2 - plain) < plain * 0.004, "角 %d: 画像ブラシの面積 %.1f が、ふつうの線 %.1f と違う", join, area * 2, plain);
    }
}

// トリムを動かしても、貼った画像は動かない。「見えている範囲」なら、一緒に動く
void trims(FakeHost& host, Brush& p) {
    const auto wave = [&] { p.points({pt(-300, 60, 0, 0, 120, -220), pt(0, 0, -120, 160, 120, -160), pt(300, -60, -120, 220, 0, 0)}); };
    for (const Fit fit : {Repeat, Stretch}) {
        p.start(fit);
        wave();
        const Frame full = host.render(false);
        p.track(L"トリム::開始") = 20;
        p.track(L"トリム::終了") = 70;
        const Frame part = host.render(false);
        // 見えている所の画素は、全部が見えている絵と同じ
        int shown = 0, wrong = 0;
        for (int y = 0; y < part.picture.height; ++y) {
            for (int x = 0; x < part.picture.width; ++x) {
                const Pixel& c = part.picture.at(x, y);
                if (c.a < 0.999f) continue;
                ++shown;
                const int px = x + static_cast<int>(std::lround(part.left() - full.left())), py = y + static_cast<int>(std::lround(part.top() - full.top()));
                if (px < 0 || py < 0 || px >= full.picture.width || py >= full.picture.height || gap(c, full.picture.at(px, py)) > 0.02f) ++wrong;
            }
        }
        check(shown > 8000 && wrong < shown / 200, "トリムで、貼った画像が動いた (貼り方 %d: %d / %d 画素)", static_cast<int>(fit), wrong, shown);
    }
    // 見えている範囲が基準なら、トリムした線の端から端まで 1 枚
    p.start(Stretch);
    p.points({pt(-200, 0), pt(200, 0)});
    p.select(L"画像ブラシ::範囲") = static_cast<int>(Along::Visible);
    p.track(L"トリム::開始") = 25;
    p.track(L"トリム::終了") = 75;
    check_spot("見えている範囲", host.render(), 50.5, 0.5, 150.5 / 200, 20.5 / 40);
    // 破線では、粒ごとに貼れる
    p.start(Stretch);
    p.points({pt(-200, 0), pt(200, 0)});
    p.select(L"破線") = 1;
    p.track(L"破線::長さ") = 60;
    p.track(L"破線::間隔") = 40;
    p.select(L"画像ブラシ::範囲") = static_cast<int>(Along::Dash);
    const Frame dashed = host.render();
    save(dashed, L"164_brush_dash.png");
    check_spot("破線ごと", dashed, -169.5, 0.5, 30.5 / 60, 20.5 / 40);
    check_spot("破線ごと", dashed, 40.5, 0.5, 40.5 / 60, 20.5 / 40);

    // 並べた画像は、トリムの先で少しずつ大きくなる。急に現れない
    p.start(Place);
    p.points({pt(-200, 0), pt(200, 0)});
    double last = 0, jump = 0;
    std::vector<double> areas;
    for (int i = 0; i <= 200; ++i) {
        p.track(L"トリム::終了") = i * 0.5;
        const double area = span_of(host.render(false)).area;
        jump = std::max(jump, std::abs(area - last));
        last = area;
    }
    check(std::abs(last - 400 * 40) < 40, "並べた画像の面積 %.1f (正解 16000)", last);
    check(jump < 330, "トリムを 0.5%% 進めたとき、並べた画像の面積が %.0f も変わった", jump);
}

// 太さが変わっても、画像は線の幅いっぱい。コピーの太さを変えると、画像の長さも変わる
void widths(FakeHost& host, Brush& p) {
    p.start(Repeat);
    p.points({pt(-200, 0), pt(200, 0)});
    p.select(L"太さ::モード") = 1;  // 始点から終点へ
    p.track(L"太さ::始点") = 200;
    p.track(L"太さ::終点") = 50;
    Frame f = host.render();
    save(f, L"164_brush_width.png");
    for (const double x : {-170.5, -60.5, 50.5, 170.5}) {
        const double t = (x + 200) / 400, half = 40 + (10 - 40) * t, at = (x + 200) / 80;
        for (const double part : {-0.7, 0.0, 0.6}) {
            const double y = std::floor(half * part) + 0.5;
            check_spot("太さの変化", f, x, y, at - std::floor(at), (y / half + 1) / 2, 0.03);
        }
    }
    p.start(Repeat);
    p.points({pt(-200, -60), pt(200, -60)});
    p.track(L"リピーター::数") = 3;
    p.track(L"リピーター::平行") = 0;
    p.track(L"リピーター::Y") = 60;
    p.track(L"リピーター::太さ") = 50;
    f = host.render();
    save(f, L"164_brush_copies.png");
    for (int i = 0; i < 3; ++i) {
        const double high = 40 * std::pow(0.5, i), at = 130.5 / (high * 2);
        check_spot("コピーの太さ", f, -69.5, -60 + 60 * i + 0.5, at - std::floor(at), (high * 0.5 + 0.5) / high, 0.04);
    }
    // 急な曲がり: 線の幅より小さく曲がっても、画像は折れて裏返らない。はみ出さない
    p.start(Repeat, rope());
    p.points({pt(-160, 60, 0, 0, 260, -260), pt(160, 60, -260, -260, 0, 0)});
    p.track(L"太さ") = 110;
    f = host.render(false);
    save(f, L"164_brush_tight.png");
    check(f.ok, "急な曲がりを描けない");
}

// 線の色・不透明度・発光は、画像に掛かる。半分透けた画像が自分と交わる所は、後の線が上に重なる
void tints(FakeHost& host, Brush& p) {
    const auto white = [] { return paint(64, 64, [](double, double) { return Pixel{1, 1, 1, 0.5f}; }); };
    p.start(Repeat, white());
    p.points({pt(-200, 0), pt(200, 0)});
    set_colors(p.color(), {{0xff8000}});
    p.track(L"不透明度") = 50;
    Frame f = host.render();
    const Pixel c = f.picture.at(f.picture.width / 2, f.picture.height / 2);
    check(std::abs(c.a - 0.25f) < 0.004f && std::abs(c.r / c.a - 1) < 0.02f && std::abs(c.g / c.a - 0.502f) < 0.02f && c.b < 0.004f, "画像に掛けた線の色が (%.3f %.3f %.3f %.3f)",
          static_cast<double>(c.r), static_cast<double>(c.g), static_cast<double>(c.b), static_cast<double>(c.a));
    p.track(L"色::発光") = 2;
    f = host.render();
    check(f.picture.at(f.picture.width / 2, f.picture.height / 2).r > c.r * 1.5f, "画像ブラシで、発光が効いていない");

    p.start(Repeat, white());
    p.points({pt(-150, -80), pt(150, 80), pt(150, -80), pt(-150, 80)});
    f = host.render();
    save(f, L"165_brush_cross.png");
    const auto at = [&](double x, double y) { return static_cast<double>(f.picture.at(static_cast<int>(x - static_cast<double>(f.left())), static_cast<int>(y - static_cast<double>(f.top()))).a); };
    check(std::abs(at(0.5, 0.5) - 0.75) < 0.01 && std::abs(at(100.5, 53.5) - 0.5) < 0.01, "半分透けた画像の交わる所の濃さが %.3f (正解 0.75)、ほかは %.3f", at(0.5, 0.5), at(100.5, 53.5));
}

// 画像の入り口: レイヤー・読めない画像・自分のレイヤー
void sources(FakeHost& host, Brush& p) {
    p.start(Repeat);
    p.circle(240);
    const Frame file = host.render();
    p.reset();
    p.circle(240);
    p.track(L"太さ") = 40;
    const Frame plain = host.render();
    const auto use = [&](From from, double layer) {
        p.reset();
        p.circle(240);
        p.track(L"太さ") = 40;
        p.select(L"画像ブラシ::種類") = from;
        p.track(L"画像ブラシ::レイヤー") = layer;
    };
    use(Layer, 7);
    host.layers[7] = card();
    Frame f = host.render();
    check(host.copied.size() == 1 && host.copied[0] == L"layer:7+" && host.warnings.empty(), "レイヤーの絵を読んでいない");
    check(same(f.picture, file.picture), "レイヤーの絵を貼ると、画像ファイルと違う絵になった");
    // ここから下は、ふつうの線と同じ絵になって、理由の警告が出る
    const auto falls_back = [&](const char* name) {
        host.warnings.clear();
        const Frame g = host.render();
        check(same(g.picture, plain.picture) && host.warnings.size() == 1, "%s: ふつうの線にならない、または警告が %zu 個", name, host.warnings.size());
        for (const std::wstring& w : host.warnings) print_utf8(name, w);
    };
    use(File, 1);
    falls_back("ファイルを選んでいない");
    host.item<FILTER_ITEM_FILE>(L"画像ブラシ::ファイル")->value = L"C:\\無い.png";
    falls_back("ファイルが無い");
    use(Layer, 9);
    falls_back("レイヤーに何も無い");
    host.warnings.clear();
    use(NoBrush, 1);
    check(same(host.render().picture, plain.picture) && host.warnings.empty() && host.copied.empty(), "「なし」なのに、画像を読んだ");
}

// 大きな画像を細い線に貼る: 細かい模様がちらつかず、平均の色になる。縦に長い画像・1 画素の画像も描ける
void sizes(FakeHost& host, Brush& p) {
    p.start(Repeat, paint(1024, 1024, [](double u, double v) {
                const bool on = (static_cast<int>(u * 512) + static_cast<int>(v * 512)) % 2 == 0;
                return on ? Pixel{1, 1, 1, 1} : Pixel{0, 0, 0, 1};
            }));
    p.points({pt(-200, -37), pt(200, 41)});
    p.track(L"太さ") = 30;
    Frame f = host.render();
    float low = 2, high = -1;
    for (const double t : {0.1, 0.2, 0.33, 0.45, 0.58, 0.7, 0.86}) {
        const Seen s = seen_at(f, -200 + 400 * t, -37 + 78 * t);
        low = std::min(low, static_cast<float>(s.u));
        high = std::max(high, static_cast<float>(s.u));
    }
    std::printf("細かい市松: 明るさ %.3f〜%.3f\n", static_cast<double>(low), static_cast<double>(high));
    check(low > 0.72f && high < 0.75f, "細かい模様を縮めた色が %.3f〜%.3f (正解 0.735)", static_cast<double>(low), static_cast<double>(high));
    for (const auto& [w, h] : {std::pair{1, 1}, std::pair{3, 700}, std::pair{5000, 20}}) {
        p.start(Repeat, card(w, h));
        p.points({pt(-200, 0), pt(200, 0)});
        f = host.render();
        check(f.ok && std::abs(span_of(f).area - 16000) < 40 && host.warnings.empty(), "%d×%d の画像を貼れない (面積 %.1f)", w, h, span_of(f).area);
    }
    // 1 枚のタイルに入らない長さ。どこも画像の場所が合う
    p.start(Stretch);
    p.points({pt(-1700, 0), pt(1700, 0)});
    p.track(L"太さ") = 100;
    f = host.render(false);
    int wrong = 0;
    for (int x = -1690; x < 1690; x += 3) {
        const Seen s = seen_at(f, x + 0.5, 20.5);
        if (!(s.a > 0.99f) || std::abs(s.u - (x + 1700.5) / 3400) > 0.01 || std::abs(s.v - 0.705) > 0.01) ++wrong;
    }
    check(wrong == 0, "長い線で、画像の場所が %d か所違う", wrong);
}

// 3D: 画面の場所から光線をたどって、面の上の場所を求め、そこに出るはずの画像の場所と比べる
void in_space(FakeHost& host, Brush& p) {
    Room room{host};
    for (const Fit fit : {Repeat, Stretch}) {
        p.start(fit);
        p.circle(400);
        p.track(L"太さ") = 60;
        p.select(L"3D::3D配置") = static_cast<int>(Placement::On);
        host.space.reset();
        orbit(host.space, 50, 25, 900);
        const Picture screen = room.shoot();
        save_screen(screen, fit == Repeat ? L"166_space_repeat.png" : L"166_space_stretch.png");
        check(!room.frame.ok && host.space.polygons > 0 && host.warnings.empty(), "画像ブラシの線を、3D 空間に置けない");
        const View view = host.space.view();
        const int count = fit == Stretch ? 1 : static_cast<int>(std::lround(kPi * 400 / 120));
        int tested = 0, good = 0;
        double worst = 0;
        for (int y = 1; y < screen.height; y += 3) {
            for (int x = 1; x < screen.width; x += 3) {
                const Vec3 a = view.place(x + 0.5, y + 0.5, 1), step = view.place(x + 0.5, y + 0.5, 2) - a;
                const double t = -a.z / step.z, px = a.x + step.x * t, py = a.y + step.y * t, r = std::hypot(px, py);
                if (1 + t < view.near_w || std::abs(r - 200) > 26) continue;
                const double turn = std::atan2(py, px) + kPi / 2, at = (turn < 0 ? turn + 2 * kPi : turn) / (2 * kPi) * count, u = at - std::floor(at);
                if (u < 0.05 || u > 0.95) continue;
                const Pixel& c = screen.at(x, y);
                ++tested;
                if (!(c.a > 0.99f)) continue;
                const double away = std::max(std::abs(static_cast<double>(c.r / c.a) - u), std::abs(static_cast<double>(c.g / c.a) - (230 - r) / 60));
                worst = std::max(worst, away);
                if (away < 0.03) ++good;
            }
        }
        std::printf("立体の円 %d: 確かめた %d 点のうち %d 点が合う (一番大きい違い %.4f)\n", static_cast<int>(fit), tested, good, worst);
        check(tested > 2000 && good == tested, "立体で、貼った画像の場所が違う (%d / %d 点、一番大きい違い %.3f)", good, tested, worst);
    }
    // 帯の向き 3 種類
    for (int facing = 0; facing < 3; ++facing) {
        p.start(Repeat, rope());
        host.space.reset();
        orbit(host.space, 30, 15);
        deep_points(host);
        p.track(L"太さ") = 60;
        p.select(L"3D::帯の向き") = facing;
        const Picture screen = room.shoot();
        check(area_of(screen) > 5000 && host.warnings.empty(), "帯の向き %d: 画像ブラシを描けない", facing);
        save_screen(screen, (L"166_facing_" + std::to_wstring(facing) + L".png").c_str());
    }
    for (const Fit fit : {Repeat, Place}) {
        p.start(fit, leaf());
        host.space.reset();
        orbit(host.space, 20, 15);
        p.select(L"種類") = 1;
        p.select(L"図形") = static_cast<int>(ShapeKind::Helix);
        p.select(L"3D::帯の向き") = 1;
        p.track(L"太さ") = 40;
        p.track(L"トリム::終了") = 85;
        const Picture screen = room.shoot();
        check(area_of(screen) > 5000 && host.warnings.empty(), "らせんに画像ブラシを描けない");
        save_screen(screen, fit == Repeat ? L"166_helix_repeat.png" : L"166_helix_place.png");
    }
    host.space.reset();
}

// 塗り・飾り・画像ブラシを 1 つのオブジェクトで使い、トリムで描いていく。どのコマも破綻しない
void together(FakeHost& host, Brush& p) {
    const Fit fits[3] = {Repeat, Stretch, Place};
    for (int k = 0; k < 3; ++k) {
        p.start(fits[k], k == 0 ? rope() : leaf());
        p.points({pt(-240, 100, 0, 160, 40, -260), pt(0, -60, -120, 60, 120, -60), pt(240, 100, -40, -260, 0, 160)}, true);
        p.track(L"太さ") = 36;
        p.tick(L"塗り::塗る") = true;
        p.select(L"端の飾り::終点") = 1;
        double last = 0, jump = 0, total = 0;
        for (int i = 0; i <= 80; ++i) {
            p.track(L"トリム::終了") = i * 1.25;
            const Frame f = host.render(false);
            const double area = span_of(f).area;
            if (i > 1) jump = std::max(jump, std::abs(area - last));
            last = total = area;
            if (i % 20 == 0 && i > 0) save(f, (L"167_together_" + std::to_wstring(k) + L"_" + std::to_wstring(i / 20) + L".png").c_str());
        }
        std::printf("まとめて %d: 面積 %.0f、1 コマで変わる面積は最大 %.0f\n", k, total, jump);
        check(jump < total * 0.06 && host.warnings.empty(), "トリムで描いていく途中で、絵が急に変わる (1 コマで %.0f、全体 %.0f)", jump, total);
    }
}

// 輪郭ストローク: 輪郭に沿って貼る
void on_outline(FakeHost& host) {
    host.use(Effect::Outline);
    Panel p{host};
    Picture image{260, 200, {}};
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const float a = std::clamp(80.5f - std::hypot(static_cast<float>(x) - 129.5f, static_cast<float>(y) - 99.5f), 0.0f, 1.0f);
            image.pixels.push_back({0.2f * a, 0.4f * a, 0.8f * a, a});
        }
    }
    for (const int mode : {1, 0}) {
        host.reset();
        host.files[kCard] = card();
        p.select(L"画像ブラシ::種類") = File;
        host.item<FILTER_ITEM_FILE>(L"画像ブラシ::ファイル")->value = kCard;
        p.select(L"合成") = mode;
        p.track(L"太さ") = 24;
        const Frame f = host.render_on(image);
        save(f, mode == 1 ? L"168_outline_over.png" : L"168_outline_alone.png");
        check(f.ok && host.warnings.empty(), "輪郭に画像ブラシを貼れない");
        const double want = 2 * kPi * 80.5 * 24;
        if (mode == 0) check(std::abs(span_of(f).area - want) < want * 0.01, "輪郭に貼った画像の面積 %.1f (正解 %.1f)", span_of(f).area, want);
    }
    host.reset();
    host.use(Effect::Media);
}

// 無茶な値でも、落ちずに描く。重いものは時間も出す (GPU の代わりに CPU で描くので、実機の重さではない)
void extremes(FakeHost& host, Brush& p) {
    Room room{host};
    struct Case {
        const char* name;
        Fit fit;
        std::vector<std::pair<const wchar_t*, double>> values;
    };
    const Case cases[] = {
        {"短い画像を並べる", Place, {{L"太さ", 6}, {L"画像ブラシ::長さ", 1}, {L"画像ブラシ::間隔", 1}}},
        {"短い画像をくり返す", Repeat, {{L"太さ", 6}, {L"画像ブラシ::長さ", 1}}},
        {"長い画像", Repeat, {{L"太さ", 2000}, {L"画像ブラシ::長さ", 5000}}},
        {"長い画像を並べる", Place, {{L"太さ", 2000}, {L"画像ブラシ::長さ", 5000}, {L"画像ブラシ::間隔", 1}}},
        {"1000 本", Repeat, {{L"太さ", 6}, {L"リピーター::数", 1000}, {L"リピーター::回転", 0.36}}},
        {"1000 本に並べる", Place, {{L"太さ", 6}, {L"リピーター::数", 1000}, {L"リピーター::回転", 0.36}}},
        {"1000 本に、短い画像を並べる", Place, {{L"太さ", 6}, {L"画像ブラシ::長さ", 1}, {L"画像ブラシ::間隔", 1}, {L"リピーター::数", 1000}, {L"リピーター::回転", 0.36}}},
        {"太さ 0", Repeat, {{L"太さ", 0}}},
        {"太さ 0 で並べる", Place, {{L"太さ", 0}}},
        {"数えられない値", Repeat, {{L"画像ブラシ::長さ", NAN}, {L"画像ブラシ::ずらし", INFINITY}}},
        {"数えられない値で並べる", Place, {{L"画像ブラシ::間隔", NAN}, {L"画像ブラシ::ずらし", INFINITY}, {L"画像ブラシ::回転", NAN}}},
        {"項目の範囲の外", Place, {{L"画像ブラシ::長さ", 1e30}, {L"画像ブラシ::間隔", -5}, {L"画像ブラシ::ずらし", 1e30}}},
        {"大きいずらし", Repeat, {{L"画像ブラシ::ずらし", 100000}}},
        {"大きいずらしで並べる", Place, {{L"画像ブラシ::ずらし", 100000}}},
    };
    for (const Case& c : cases) {
        for (const bool space : {false, true}) {
            if (space && c.values.size() > 3) continue;
            p.start(c.fit);
            host.space.reset();
            if (space) orbit(host.space, 40, 20);
            p.select(L"3D::3D配置") = static_cast<int>(space ? Placement::On : Placement::Auto);
            for (const auto& [name, value] : c.values) p.track(name) = value;
            const auto t0 = std::chrono::steady_clock::now();
            Frame f;
            if (space) room.shoot();
            else f = host.render(false);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (ms > 500) std::printf("%s (立体 %d): %.0f ms\n", c.name, space ? 1 : 0, ms);
            bool sane = true;
            for (const Pixel& x : f.picture.pixels) sane = sane && std::isfinite(x.a) && x.a >= 0.0f && x.a <= 1.001f;
            check(space || (f.ok && sane), "%s: 描けない", c.name);
        }
    }
    host.space.reset();
}

}  // namespace

void brush_scenes(FakeHost& host) {
    Brush p{{host}};
    straight(host, p);
    curved(host, p);
    corners(host, p);
    trims(host, p);
    widths(host, p);
    tints(host, p);
    sources(host, p);
    sizes(host, p);
    in_space(host, p);
    together(host, p);
    on_outline(host);
    extremes(host, p);
    samples(host, p);
}

}  // namespace stroke::host_test
