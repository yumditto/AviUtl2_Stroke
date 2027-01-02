#pragma once
// 仮の本体の 3D 空間に置く場面の道具 (S6・S7 の場面で使う)
#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>

#include "../host/space_items.hpp"
#include "panel.hpp"
#include "stroke/outline.hpp"
#include "stroke/shapes.hpp"
#include "stroke/space.hpp"

namespace stroke::host_test {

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
inline std::function<bool(double, double)> line_shape(const Path& path, double half) {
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

inline Sheet card(const Move3& plane, double wide, double high, const Pixel& color) {
    return {plane, [wide, high](double x, double y) { return std::abs(x) < wide * 0.5 && std::abs(y) < high * 0.5; }, color};
}
inline void put_card(FakeSpace& space, const Move3& plane, double wide, double high, const Pixel& c) {
    const double w = wide * 0.5, h = high * 0.5;
    space.card({plane.at({-w, -h, 0}), plane.at({w, -h, 0}), plane.at({w, h, 0}), plane.at({-w, h, 0})}, {c.r, c.g, c.b, c.a});
}

// 画面の場所 (px) から見える、一番手前のもの。無ければ -1
inline int nearest(const View& view, const std::vector<Sheet>& sheets, double px, double py) {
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

inline float gap(const Pixel& a, const Pixel& b) { return std::max({std::abs(a.a - b.a), std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)}); }

// 画面の絵が、光線をたどって求めた正解と合うか。境い目 (1.5px 以内) は見ない
inline void check_sheets(const char* name, const Picture& screen, const View& view, const std::vector<Sheet>& sheets, int allowed = 0) {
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
inline void save_screen(const Picture& p, const wchar_t* name, int left = 480, int top = 270, int width = 960, int height = 540) {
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
inline Picture with_marks(FakeHost& host, const Frame& f, Picture p) {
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

inline double area_of(const Picture& p) {
    double sum = 0;
    for (const Pixel& c : p.pixels) sum += c.a;
    return sum;
}

inline void orbit(FakeSpace& space, double yaw, double pitch, double distance = kHostDistance) {
    const double y = yaw * std::numbers::pi / 180.0, p = pitch * std::numbers::pi / 180.0;
    space.camera_on = true;
    space.eye = space.target + Vec3{std::sin(y) * std::cos(p), -std::sin(p), -std::cos(y) * std::cos(p)} * distance;
}

inline Path circle_path(double size) {
    ShapeParams s;
    s.width = s.height = static_cast<float>(size);
    return {make_shape(s)};
}

// 立体の S 字
inline void deep_points(FakeHost& host) {
    PathPoint a = pt(-260, 120, 0, 0, 0, -260), b = pt(0, 0, -120, -180, 120, 180), c = pt(260, -120, 0, 260);
    a.z = -300;
    b.z = 100;
    b.iz = -160;
    b.oz = 160;
    c.z = 380;
    set_points(host.data(0), {a, b, c});
}

}  // namespace stroke::host_test
