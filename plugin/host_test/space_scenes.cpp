// 3D (S6) の場面: 仮の本体の 3D 空間に置いて、位置・前後・見た目を確かめる
#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>

#include "../host/space_items.hpp"
#include "panel.hpp"
#include "stroke/outline.hpp"
#include "stroke/shapes.hpp"
#include "stroke/space.hpp"
#include "stroke/trail.hpp"

namespace stroke::host_test {

namespace {

using host::Grab;
using host::Placement;

constexpr Pixel kWhite{1, 1, 1, 1};

// 空間に置いた平らなもの。plane の z = 0 の面の上で、inside が真の所にある
struct Sheet {
    Move3 plane;
    std::function<bool(double, double)> inside;
    Pixel color;
};

// 平らな線の、中か外か
std::function<bool(double, double)> line_shape(const Path& path, double half) {
    std::vector<std::array<double, 4>> segments;
    for (const FlatContour& c : flatten(path, 0.02, half)) {
        const std::size_t n = c.points.size();
        for (std::size_t i = 0; i + 1 < n + (c.closed ? 1 : 0); ++i) segments.push_back({c.points[i].p.x, c.points[i].p.y, c.points[(i + 1) % n].p.x, c.points[(i + 1) % n].p.y});
    }
    return [segments, half](double x, double y) {
        for (const auto& [x0, y0, x1, y1] : segments) {
            const double dx = x1 - x0, dy = y1 - y0, t = std::clamp(((x - x0) * dx + (y - y0) * dy) / std::max(dx * dx + dy * dy, 1e-12), 0.0, 1.0);
            const double ex = x - x0 - dx * t, ey = y - y0 - dy * t;
            if (ex * ex + ey * ey < half * half) return true;
        }
        return false;
    };
}

Sheet card(const Move3& plane, double wide, double high, const Pixel& color) {
    return {plane, [wide, high](double x, double y) { return std::abs(x) < wide * 0.5 && std::abs(y) < high * 0.5; }, color};
}
void put_card(FakeSpace& space, const Move3& plane, double wide, double high, const Pixel& c) {
    const double w = wide * 0.5, h = high * 0.5;
    space.card({plane.at({-w, -h, 0}), plane.at({w, -h, 0}), plane.at({w, h, 0}), plane.at({-w, h, 0})}, {c.r, c.g, c.b, c.a});
}

// 画面の場所 (px) から見える、一番手前のもの。無ければ -1
int nearest(const View& view, const std::vector<Sheet>& sheets, double px, double py) {
    const Vec3 a = view.place(px, py, 1.0), b = view.place(px, py, 2.0);
    int best = -1;
    double best_w = 1e30;
    for (std::size_t i = 0; i < sheets.size(); ++i) {
        const Move3 back = sheets[i].plane.inverse();
        const Vec3 p = back.at(a), q = back.at(b), step = q - p;
        if (std::abs(step.z) < 1e-12) continue;
        const double t = -p.z / step.z, w = 1.0 + t;
        if (w < view.near_w || w >= best_w || !sheets[i].inside(p.x + step.x * t, p.y + step.y * t)) continue;
        best = static_cast<int>(i);
        best_w = w;
    }
    return best;
}

float gap(const Pixel& a, const Pixel& b) { return std::max({std::abs(a.a - b.a), std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)}); }

// 画面の絵が、光線をたどって求めた正解と合うか。境い目 (1.5px 以内) は見ない
void check_sheets(const char* name, const Picture& screen, const View& view, const std::vector<Sheet>& sheets, int allowed = 0) {
    int wrong = 0, seen = 0, bad_x = 0, bad_y = 0;
    std::vector<int> shown(sheets.size());
    for (int y = 1; y + 1 < screen.height; y += 3) {
        for (int x = 1; x + 1 < screen.width; x += 3) {
            const int want = nearest(view, sheets, x + 0.5, y + 0.5);
            bool edge = false;
            for (const auto& [dx, dy] : {std::pair{-1.5, 0.0}, std::pair{1.5, 0.0}, std::pair{0.0, -1.5}, std::pair{0.0, 1.5}}) edge = edge || nearest(view, sheets, x + 0.5 + dx, y + 0.5 + dy) != want;
            if (edge) continue;
            ++seen;
            if (want >= 0) ++shown[static_cast<std::size_t>(want)];
            if (gap(screen.at(x, y), want < 0 ? Pixel{} : sheets[static_cast<std::size_t>(want)].color) < 0.02f) continue;
            if (wrong++ == 0) bad_x = x, bad_y = y;
        }
    }
    const Pixel& bad = screen.at(bad_x, bad_y);
    check(wrong <= allowed, "%s: %d 点のうち %d 点が正解と違う。はじめは (%d, %d) で、(%.2f %.2f %.2f %.2f)", name, seen, wrong, bad_x, bad_y, static_cast<double>(bad.r), static_cast<double>(bad.g),
          static_cast<double>(bad.b), static_cast<double>(bad.a));
    for (std::size_t i = 0; i < shown.size(); ++i) check(shown[i] > 50, "%s: %zu 番目のものが見えていない (%d 点)。テストの場面を直す", name, i + 1, shown[i]);
}

// 画面の絵を、暗い背景に重ねて書く。area = 縮めずに切り出す範囲
void save_screen(const Picture& p, const wchar_t* name, int left = 480, int top = 270, int width = 960, int height = 540) {
    if (g_out.empty()) return;
    Image image{width, height, {}};
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const Pixel& c = p.at(left + x, top + y);
            const float ground = 0.09f;
            for (const float v : {c.r, c.g, c.b}) image.rgb.push_back(static_cast<std::uint8_t>(std::lround(std::clamp(v + ground * (1.0f - c.a), 0.0f, 1.0f) * 255.0f)));
        }
    }
    std::wstring error;
    if (!write_png((g_out / name).wstring(), image, error)) print_utf8("PNG を書けません", error);
}

// プレビューに出る印を、絵に重ねる (本体の見た目のまね)
Picture with_marks(FakeHost& host, const Frame& f, Picture p) {
    const View view = host.space.view().moved(host.space.object(f.param));
    const auto seen = [&](double x, double y, double z) {
        const double w = view.w.at({x, y, z});
        return std::pair{view.x.at({x, y, z}) / w, view.y.at({x, y, z}) / w};
    };
    const auto disc = [&](double x, double y, double inner, double outer, const Pixel& c) {
        for (int j = static_cast<int>(y - outer) - 1; j <= static_cast<int>(y + outer) + 1; ++j) {
            for (int i = static_cast<int>(x - outer) - 1; i <= static_cast<int>(x + outer) + 1; ++i) {
                const double d = std::hypot(i + 0.5 - x, j + 0.5 - y);
                if (d < inner || d > outer || i < 0 || j < 0 || i >= p.width || j >= p.height) continue;
                p.pixels[static_cast<std::size_t>(j) * static_cast<std::size_t>(p.width) + static_cast<std::size_t>(i)] = c;
            }
        }
    };
    const auto ink = [](const PIXEL_RGBA& c) { return Pixel{static_cast<float>(c.r) / 255.0f, static_cast<float>(c.g) / 255.0f, static_cast<float>(c.b) / 255.0f, 1}; };
    const Pixel plain{0.55f, 0.75f, 0.6f, 1};
    for (const AnchorLine& l : f.lines) {
        const auto [x0, y0] = seen(l.x0, l.y0, l.z0);
        const auto [x1, y1] = seen(l.x1, l.y1, l.z1);
        const int n = static_cast<int>(std::hypot(x1 - x0, y1 - y0)) + 1;
        for (int i = 0; i <= n; ++i) {
            if (l.colored && i / 4 % 2 == 1) continue;
            disc(x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n, 0, 0.9, l.colored ? ink(l.color) : plain);
        }
    }
    for (const Anchor& a : f.anchors) {
        const auto [x, y] = seen(a.x, a.y, a.z);
        disc(x, y, 0, (a.flag & ANCHOR_HANDLE::FLAG_SMALL_POINT) != 0 ? 3.5 : 6.0, plain);
    }
    for (const AnchorDot& d : f.dots) {
        const auto [x, y] = seen(d.x, d.y, d.z);
        const bool little = (d.flag & ANCHOR_HANDLE::FLAG_SMALL_POINT) != 0;
        disc(x, y, little ? 3.5 : 6.5, little ? 5.5 : 9.0, ink(d.color));
    }
    return p;
}

// 部屋の中の場面: 描画先を消し、before を置き、線を描き、after を置く
struct Room {
    FakeHost& host;
    Frame frame{};
    Picture shoot(const std::function<void()>& before = {}, const std::function<void()>& after = {}) {
        host.space.clear();
        host.warnings.clear();
        if (before) before();
        frame = host.render();
        if (after) after();
        for (const std::wstring& w : host.warnings) print_utf8("警告", w);
        return host.space.screen();
    }
};

double area_of(const Picture& p) {
    double sum = 0;
    for (const Pixel& c : p.pixels) sum += c.a;
    return sum;
}

void orbit(FakeSpace& space, double yaw, double pitch, double distance = kHostDistance) {
    const double y = yaw * std::numbers::pi / 180.0, p = pitch * std::numbers::pi / 180.0;
    space.camera_on = true;
    space.eye = space.target + Vec3{std::sin(y) * std::cos(p), -std::sin(p), -std::cos(y) * std::cos(p)} * distance;
}

Path circle_path(double size) {
    ShapeParams s;
    s.width = s.height = static_cast<float>(size);
    return {make_shape(s)};
}

// 立体の S 字
void deep_points(FakeHost& host) {
    PathPoint a = pt(-260, 120, 0, 0, 0, -260), b = pt(0, 0, -120, -180, 120, 180), c = pt(260, -120, 0, 260);
    a.z = -300;
    b.z = 100;
    b.iz = -160;
    b.oz = 160;
    c.z = 380;
    set_points(host.data(0), {a, b, c});
}

}  // namespace

void space_scenes(FakeHost& host) {
    std::printf("--- 3D ---\n");
    Panel p{host};
    Room room{host};
    FakeSpace& space = host.space;
    p.reset();

    // --- 平らな線は、今までどおり画像を返す。「オン」なら空間に置くが、正面からは同じ絵 ---
    p.circle(400);
    p.track(L"太さ") = 40;
    Picture screen = room.shoot();
    const Frame flat = room.frame;
    check(flat.ok && !flat.picture.pixels.empty() && space.polygons == 0, "平らな線なのに、3D 空間に置いた");
    p.select(L"3D::3D配置") = static_cast<int>(Placement::On);
    screen = room.shoot();
    check(!room.frame.ok && space.polygons > 0 && host.warnings.empty(), "「オン」で 3D 空間に置けていない");
    {
        double worst = 0, sum = 0;
        for (int y = 0; y < flat.picture.height; ++y) {
            for (int x = 0; x < flat.picture.width; ++x) {
                const int sx = x + static_cast<int>(std::lround(flat.left())) + 960, sy = y + static_cast<int>(std::lround(flat.top())) + 540;
                const double d = gap(flat.picture.at(x, y), screen.at(sx, sy));
                worst = std::max(worst, d);
                sum += d;
            }
        }
        std::printf("正面の円: 平らな画像との差は最大 %.4f、合計 %.1f\n", worst, sum);
        check(worst < 0.3 && sum < area_of(flat.picture) * 0.003, "正面から見た円が、平らな画像と違う (最大 %.3f、合計 %.1f)", worst, sum);
    }

    // --- カメラを回し、オブジェクトを動かしても、ほかの物との位置と前後が合う ---
    set_colors(p.color(), {{0xffffff}});
    const Pixel red{0.8f, 0.1f, 0.1f, 1}, blue{0.1f, 0.2f, 0.8f, 1};
    const auto ring = line_shape(circle_path(400), 20);
    struct Pose {
        const char* name;
        double yaw, pitch, distance;
        OBJECT_IMAGE_PARAM own;
        bool grouped;
    };
    for (const Pose& pose : {Pose{"カメラだけ回す", 40, 25, 1024, {0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1}, false},
                             Pose{"オブジェクトも動かす", -55, 10, 900, {60, -30, 80, 30, 20, 45, 1.2f, 1.2f, 1.2f, 0, 0, 0, 1}, false},
                             Pose{"グループ制御の中", 20, -35, 1200, {40, 0, 0, 10, -25, 0, 0.9f, 0.9f, 0.9f, 0, 0, 0, 1}, true}}) {
        space.reset();
        orbit(space, pose.yaw, pose.pitch, pose.distance);
        space.own = pose.own;
        if (pose.grouped) space.group = Move3::make({-50, 40, -60}, 0, 50, 15, 1.1, space.order);
        const Move3 object = space.object({0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1});
        const Move3 behind = Move3::make({0, 0, 60}, 0, 0, 0, 1), across = Move3::make({30, 20, 0}, 0, 70, 0, 1);
        screen = room.shoot([&] { put_card(space, behind, 520, 300, red); }, [&] { put_card(space, across, 500, 260, blue); });
        check(host.warnings.empty(), "%s: 警告が出た", pose.name);
        check_sheets(pose.name, screen, space.view(), {{object, ring, kWhite}, card(behind, 520, 300, red), card(across, 500, 260, blue)});
        save_screen(screen, pose.grouped ? L"90_space_group.png" : pose.distance > 1000 ? L"90_space_camera.png" : L"90_space_object.png");
    }

    // --- 突き抜けて交わるコピー ---
    space.reset();
    orbit(space, 25, 20);
    p.select(L"3D::3D配置") = static_cast<int>(Placement::Auto);
    p.track(L"リピーター::数") = 3;
    p.track(L"リピーター::Y軸回転") = 60;
    screen = room.shoot();
    check(!room.frame.ok && space.polygons > 0, "コピーを Y 軸で回したのに、3D 空間に置いていない");
    {
        std::vector<Sheet> sheets;
        for (int i = 0; i < 3; ++i) sheets.push_back({Move3::make({}, 0, 60 * i, 0, 1), ring, kWhite});
        check_sheets("交わる 3 つの輪", screen, space.view(), sheets);
    }
    p.track(L"リピーター::数") = 6;
    p.track(L"リピーター::Y軸回転") = 30;
    p.rainbow();
    screen = room.shoot();
    save_screen(screen, L"91_rings.png");
    p.track(L"不透明度") = 45;
    screen = room.shoot();
    save_screen(screen, L"91_rings_clear.png");
    p.track(L"不透明度") = 100;
    p.track(L"リピーター::数") = 1;
    p.track(L"リピーター::Y軸回転") = 0;

    // --- 立体の線と、帯の向き ---
    p.reset();
    space.reset();
    deep_points(host);
    p.track(L"太さ") = 36;
    p.rainbow();
    for (const auto& [facing, name] : {std::pair{0, L"92_facing_plane.png"}, std::pair{1, L"92_facing_camera.png"}, std::pair{2, L"92_facing_ribbon.png"}}) {
        p.select(L"3D::帯の向き") = facing;
        orbit(space, 35, 25);
        screen = room.shoot([&] { put_card(space, Move3::make({0, 0, 60}, 0, 0, 0, 1), 600, 40, red); });
        check(!room.frame.ok && host.warnings.empty(), "立体の線を、3D 空間に置けていない");
        save_screen(screen, name);
    }
    p.select(L"3D::帯の向き") = 0;
    p.select(L"ペン") = 2;
    screen = room.shoot();
    save_screen(screen, L"92_ball.png");

    // --- らせん・奥行き Z・フェード ---
    p.reset();
    space.reset();
    p.select(L"種類") = 1;
    p.select(L"図形") = static_cast<int>(ShapeKind::Helix);
    p.track(L"幅") = 300;
    p.track(L"高さ") = 400;
    p.track(L"太さ") = 26;
    p.rainbow();
    screen = room.shoot();
    save_screen(screen, L"93_helix_front.png");
    orbit(space, 20, 25);
    screen = room.shoot();
    save_screen(screen, L"93_helix.png");
    space.own.rx = 90;
    screen = room.shoot();
    save_screen(screen, L"93_helix_deep.png");
    space.camera_on = false;
    space.eye = {0, 0, -kHostDistance};
    screen = room.shoot();
    save_screen(screen, L"93_helix_deep_front.png");
    space.own.rx = 0;
    orbit(space, 20, 25);
    // 初めの値のまま置いた見た目
    p.reset();
    p.select(L"種類") = 1;
    p.select(L"図形") = static_cast<int>(ShapeKind::Helix);
    for (const int lean : {0, 20, 90}) {
        space.reset();
        space.own.rx = static_cast<float>(lean);
        p.select(L"3D::帯の向き") = lean == 90 ? 1 : 0;
        save_screen(room.shoot(), (L"97_first_" + std::to_wstring(lean) + L"_front.png").c_str());
        orbit(space, 35, 15);
        save_screen(room.shoot(), (L"97_first_" + std::to_wstring(lean) + L"_turned.png").c_str());
    }
    space.reset();
    orbit(space, 20, 25);
    p.track(L"幅") = 300;
    p.track(L"太さ") = 26;
    p.rainbow();
    p.select(L"3D::帯の向き") = 1;
    p.select(L"色::基準") = 5;
    screen = room.shoot();
    save_screen(screen, L"93_helix_depth.png");
    p.track(L"3D::奥のフェード") = 100;
    screen = room.shoot();
    save_screen(screen, L"93_helix_fade.png");

    // --- らせんの中に、ほかの物がある: 手前の線と奥の線が画面で重なっている所でも、画素ごとに前後が合う ---
    set_colors(p.color(), {{0x000000}, {0xffffff}});  // 色を奥行きにして、線だけの絵から正解を作る
    p.select(L"色::補間") = static_cast<int>(ColorMix::Srgb);
    p.track(L"3D::奥のフェード") = 0;
    p.track(L"高さ") = 260;
    const Move3 middle = Move3::make({0, 0, 0}, 0, 0, 0, 1);
    for (const int facing : {0, 1, 2}) {
        for (const auto& [yaw, pitch] : {std::pair{0.0, 8.0}, std::pair{25.0, -20.0}, std::pair{-35.0, 32.0}}) {
            p.select(L"3D::帯の向き") = facing;
            orbit(space, yaw, pitch);
            const Picture alone = room.shoot();
            screen = room.shoot([&] { put_card(space, middle, 260, 220, blue); });
            const std::vector<Sheet> sheet{card(middle, 260, 220, blue)};
            const View view = space.view();
            std::vector<char> on_card(screen.pixels.size());  // 板が見える画素 (線が無ければ)
            const auto width = static_cast<std::size_t>(screen.width);
            constexpr int x0 = 700, x1 = 1220, y0 = 350, y1 = 740;  // 板が入る範囲
            for (int y = y0; y < y1; ++y) {
                for (int x = x0; x < x1; ++x) on_card[static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)] = nearest(view, sheet, x + 0.5, y + 0.5) == 0;
            }
            const auto carded = [&](int x, int y) { return on_card[static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)] != 0; };
            int seen = 0, crossed = 0, wrong = 0, bad_x = 0, bad_y = 0;
            for (int y = y0; y < y1; ++y) {
                for (int x = x0; x < x1; ++x) {
                    const Pixel& own = alone.at(x, y);
                    if (own.a < 0.99f || std::abs(own.r - 0.5f) < 0.03f || !carded(x, y)) continue;
                    bool edge = false, close = false;
                    for (int j = -5; j <= 5; ++j) {
                        for (int i = -5; i <= 5; ++i) {
                            const Pixel& other = alone.at(x + i, y + j);
                            const bool apart = std::abs(other.r - own.r) > 0.15f || other.a < 0.99f || !carded(x + i, y + j);
                            edge = edge || (apart && std::max(std::abs(i), std::abs(j)) < 2);
                            close = close || (std::abs(other.r - own.r) > 0.15f && other.a > 0.99f);
                        }
                    }
                    if (edge) continue;
                    ++seen;
                    crossed += close ? 1 : 0;
                    if (gap(screen.at(x, y), own.r < 0.5f ? own : blue) < 0.02f) continue;
                    if (wrong++ == 0) bad_x = x, bad_y = y;
                }
            }
            // 縁の画素でも、板の後ろにある奥の線 (明るい) の色が、手前に出てこない (2 つの縁が重なる所の数十画素を除く。前の作りでは 1 場面に 900 画素ほど)
            int bleeding = 0;
            for (int y = y0; y < y1; ++y) {
                for (int x = x0; x < x1; ++x) {
                    if (!carded(x, y)) continue;
                    float most = blue.g;  // 手前の線の、まわりで一番明るい所
                    bool other = false;
                    for (int j = -2; j <= 2; ++j) {
                        for (int i = -2; i <= 2; ++i) {
                            const Pixel& c = alone.at(x + i, y + j);
                            if (c.a > 0.99f && c.r < 0.45f) most = std::max(most, c.r);
                            other = other || !carded(x + i, y + j) || (c.r > 0.45f && c.r < 0.55f);
                        }
                    }
                    if (!other && screen.at(x, y).g > most + 0.02f) ++bleeding;
                }
            }
            check(bleeding < 40, "らせんの中の板 (帯の向き %d、横 %.0f 縦 %.0f 度): 奥の線の色がにじんだ画素が %d 個", facing, yaw, pitch, bleeding);
            std::printf("らせんの中の板 (帯の向き %d、横 %.0f 縦 %.0f 度): %d 画素、線どうしが重なる縁のそば %d 画素、違う画素 %d\n", facing, yaw, pitch, seen, crossed, wrong);
            check(wrong == 0 && seen > 5000 && crossed > 200, "らせんの中の板 (帯の向き %d、横 %.0f 縦 %.0f 度): 前後が違う画素が %d 個。はじめは (%d, %d)", facing, yaw, pitch, wrong, bad_x, bad_y);
            const std::wstring name = L"98_inside_" + std::to_wstring(facing) + (yaw > 0 ? L"_right" : yaw < 0 ? L"_left" : L"_front");
            save_screen(screen, (name + L".png").c_str(), 720, 370, 480, 340);
            save_screen(alone, (name + L"_alone.png").c_str(), 720, 370, 480, 340);
        }
    }

    // --- 閉じた線の色のつなぎ目: 「ミラー」「ループ」では色がつながるので、線の一部が隠れていても、つなぎ目に別の色が出ない ---
    p.reset();
    p.select(L"種類") = 1;
    p.select(L"図形") = static_cast<int>(ShapeKind::Circle);
    p.track(L"太さ") = 40;
    set_colors(p.color(), {{0xffff00}, {0xff0000}});
    p.select(L"色::補間") = static_cast<int>(ColorMix::Srgb);
    p.track(L"リピーター::数") = 5;
    p.track(L"リピーター::平行") = 0;
    p.track(L"リピーター::Z") = 80;
    for (const int join : {0, 1}) {  // ミラー・ループ
        p.tick(L"色::ミラー") = join == 0;
        p.tick(L"色::ループ") = join == 1;
        for (const int facing : {0, 1, 2}) {
            p.select(L"3D::帯の向き") = facing;
            for (const int size : {500, 1800}) {  // 全部が画面に入る円と、下がはみ出す円
                p.track(L"幅") = p.track(L"高さ") = size;
                space.reset();
                orbit(space, 0, 20);
                space.own.y = size > 1000 ? 700.0f : 0.0f;
                screen = room.shoot();
                int seen = 0, wrong = 0;
                for (int y = 0; y < 540; ++y) {
                    for (int x = 930; x < 990; ++x) {
                        const Pixel& c = screen.at(x, y);
                        if (c.a < 0.99f) continue;
                        ++seen;
                        wrong += c.g < 0.8f ? 1 : 0;
                    }
                }
                std::printf("色のつなぎ目 (%s、帯の向き %d、円 %d): %d 画素、違う色 %d\n", join == 0 ? "ミラー" : "ループ", facing, size, seen, wrong);
                check(seen > 2000 && wrong == 0, "閉じた線のつなぎ目に、違う色が %d 画素出る (%s、帯の向き %d、円 %d)", wrong, join == 0 ? "ミラー" : "ループ", facing, size);
                if (facing == 0) save_screen(screen, (std::wstring(L"99_seam_") + (join == 0 ? L"mirror_" : L"loop_") + std::to_wstring(size) + L".png").c_str(), 0, 0, 1920, 1080);
            }
        }
    }

    // --- 後ろに付けたフィルタ効果: 画像が広がっても・切れても、線の場所は変わらない ---
    p.reset();
    space.reset();
    p.circle(400);
    p.track(L"太さ") = 40;
    p.select(L"3D::3D配置") = static_cast<int>(Placement::On);
    set_colors(p.color(), {{0xffffff}});
    orbit(space, 30, 15);
    const Picture plain = room.shoot();
    space.effect = FakeSpace::Effect{7, 20, 41, 3, {0.0f, 0.2f, 0.1f, 0.25f}, 0};
    screen = room.shoot();
    check(space.effects_run == 1 && host.warnings.empty(), "後ろのフィルタ効果を %d 回掛けた", space.effects_run);
    save_screen(screen, L"94_effect.png");
    {
        int wrong = 0, under = 0;
        for (int y = 0; y < screen.height; ++y) {
            for (int x = 0; x < screen.width; ++x) {
                const Pixel &a = plain.at(x, y), &b = screen.at(x, y);
                if (a.a > 0.99f && gap(a, b) > 0.01f) ++wrong;
                if (a.a < 0.01f && std::abs(b.a - 0.25f) < 0.01f) ++under;
                if (a.a < 0.01f && b.a > 0.26f) ++wrong;
            }
        }
        check(wrong == 0 && under > 20000, "フィルタ効果を付けると、線が動く (違う画素 %d、敷いた色 %d)", wrong, under);
    }
    space.effect = FakeSpace::Effect{-30, -10, 0, -20, {}, 0};
    screen = room.shoot();
    {
        int wrong = 0;
        for (std::size_t i = 0; i < screen.pixels.size(); ++i) wrong += screen.pixels[i].a > 0.0f && gap(screen.pixels[i], plain.pixels[i]) > 0.01f ? 1 : 0;
        check(wrong == 0 && area_of(screen) > area_of(plain) * 0.8, "フィルタ効果が画像を切ると、線が動く (違う画素 %d)", wrong);
    }
    space.effect.reset();

    // --- 同じ値なら同じ絵。本体の描画の設定を壊さない ---
    check(same(plain, room.shoot()), "同じ値なのに、3D の絵が変わる");
    p.tick(L"ログ出力") = true;
    host.log.clear();
    room.shoot();
    for (const std::wstring& line : host.log) print_utf8("log", line);
    p.tick(L"ログ出力") = false;

    // --- 「オフ」と、3D 空間に置けない本体では、正面から見た平らな画像 ---
    p.reset();
    space.reset();
    deep_points(host);
    p.track(L"太さ") = 36;
    screen = room.shoot();
    orbit(space, 50, 0);
    p.select(L"3D::3D配置") = static_cast<int>(Placement::Off);
    space.polygons = 0;
    room.shoot();
    const Frame off = room.frame;
    check(off.ok && space.polygons == 0 && host.warnings.empty(), "「オフ」なのに、平らな画像になっていない");
    {
        int wrong = 0;
        for (int y = 0; y < off.picture.height; ++y) {
            for (int x = 0; x < off.picture.width; ++x) {
                wrong += gap(off.picture.at(x, y), screen.at(x + static_cast<int>(std::lround(off.left())) + 960, y + static_cast<int>(std::lround(off.top())) + 540)) > 0.02f ? 1 : 0;
            }
        }
        check(wrong <= 5, "「オフ」の絵が、正面から見た 3D の絵と %d 画素違う", wrong);
    }
    p.select(L"3D::3D配置") = static_cast<int>(Placement::Auto);
    space.supported = false;
    room.shoot();
    check(room.frame.ok && host.warnings.size() == 1 && contains(host.warnings, L"3D配置") && same(room.frame.picture, off.picture), "3D 空間に置けない本体で、平らな画像になっていない");
    space.reset();

    // --- 線が画面の外・カメラの後ろ ---
    space.own.z = -3000;
    space.polygons = 0;
    screen = room.shoot();
    check(!room.frame.ok && space.polygons == 0 && area_of(screen) == 0 && host.warnings.empty(), "カメラの後ろの線が見える");
    space.own.z = -900;
    screen = room.shoot();
    check(host.warnings.empty() && area_of(screen) > 100000, "カメラのすぐ近くの線が描けない");
    save_screen(screen, L"95_near.png");

    // --- 点の奥行き ---
    p.reset();
    space.reset();
    room.shoot();
    check(!room.frame.find(Grab::Depth, 0) && !room.frame.find(Grab::Depth, 1), "平らな線で「自動」なのに、奥行きの印が出る");
    p.select(L"3D::3D配置") = static_cast<int>(Placement::On);
    room.shoot();
    Frame before = room.frame;
    check(before.find(Grab::Depth, 0) && before.count(Grab::Depth) == 1, "「オン」で、選んだ点の奥行きの印が出ていない");
    check(space.frame_width >= 400 && space.frame_width <= 700 && space.frame_height > 100, "本体のアンカー枠の大きさが %dx%d", space.frame_width, space.frame_height);
    const PathData& path = host.data(0);
    // 右上へ引くと奥、左下へ引くと手前。真ん中のあたりは 0
    float last = 0;
    for (const float pull : {40.0f, 120.0f, 250.0f}) {
        check(host.drag(before, Grab::Depth, 0, -200 + 43 + pull, 60 - 43 - pull), "奥行きの印をつかめない");
        check(path.points[0].z > last + 50 && path.points[0].x == -200 && path.points[0].y == 60, "奥へ引いた奥行きが %.1f", static_cast<double>(path.points[0].z));
        last = path.points[0].z;
    }
    screen = room.shoot();
    const Anchor* mark = room.frame.find(Grab::Depth, 0);
    check(mark && std::abs(mark->x - (-200 + 43 + 250)) < 2 && std::abs(mark->y - (60 - 43 - 250)) < 2 && mark->z == path.points[0].z, "奥行きの印が、引いた所に出ていない");
    save_screen(with_marks(host, room.frame, screen), L"96_depth_far.png");
    orbit(space, 35, 25);
    screen = room.shoot();
    save_screen(with_marks(host, room.frame, screen), L"96_depth_far_turned.png");
    space.reset();
    host.drag(before, Grab::Depth, 0, -200 - 20, 60 + 20);
    check(path.points[0].z == 0, "真ん中で奥行きが 0 にならない (%.2f)", static_cast<double>(path.points[0].z));
    host.hold(true, false);
    host.drag(before, Grab::Depth, 0, -200 - 143, 60 + 139);
    host.hold(false, false);
    check(path.points[0].z < -100 && std::fmod(path.points[0].z, 10.0f) == 0, "Shift を押しながら手前へ引いた奥行きが %.2f", static_cast<double>(path.points[0].z));

    // カメラを回していても、点はマウスに付いてきて、奥行きは変わらない
    orbit(space, 40, 25);
    for (const bool on_plane : {false, true}) {
        room.shoot();
        before = room.frame;
        const float z = path.points[0].z;
        const View view = space.view();
        const auto seen = [&] {
            const Vec3 at{path.points[0].x, path.points[0].y, path.points[0].z};
            return Vec3{view.x.at(at) / view.w.at(at), view.y.at(at) / view.w.at(at), 0};
        };
        const Vec3 from = seen();
        check(host.drag_on_screen(before, Grab::Point, 0, 90, -50, on_plane), "カメラを回していると、点をつかめない");
        const Vec3 to = seen();
        check(std::hypot(to.x - from.x - 90, to.y - from.y + 50) < 0.05 && path.points[0].z == z, "カメラを回して点を動かすと、マウスから (%.1f, %.1f) px ずれる。奥行き %.1f → %.1f",
              to.x - from.x - 90, to.y - from.y + 50, static_cast<double>(z), static_cast<double>(path.points[0].z));
    }
    space.supported = false;
    room.shoot();
    check(room.frame.points() == 2, "3D 空間に置けない本体で、点が出ない");

    // --- 「輪郭ストローク」には、3D の項目が無い ---
    host.use(Effect::Outline);
    for (const wchar_t* const name : {L"3D::3D配置", L"3D::帯の向き", L"リピーター::Z", L"リピーター::Y軸回転"}) check(!host.item<FILTER_ITEM_SELECT>(name), "「輪郭ストローク」に 3D の項目がある");
    host.use(Effect::Media);

    p.reset();
}

}  // namespace stroke::host_test
