// S8 の場面: 画像ブラシ (docs/s8-paint-marks-brush.md)
//
// 場所が色で分かる絵 (赤 = 左から右、緑 = 上から下) を貼り、描いた画素の色から、画像のどこが出たかを読み戻して確かめる
#include <algorithm>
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
        if (closed) host.data(0).flags |= 1u;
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

}  // namespace

void brush_scenes(FakeHost& host) {
    Brush p{{host}};
    straight(host, p);
    curved(host, p);
    corners(host, p);
    trims(host, p);
    samples(host, p);
}

}  // namespace stroke::host_test
