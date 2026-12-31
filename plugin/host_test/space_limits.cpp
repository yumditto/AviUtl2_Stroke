// 3D (S6) の場面: 無茶な値と、重さの目安 (docs/s6-3d.md)
#include <chrono>
#include <cmath>
#include <numbers>

#include "../host/space_items.hpp"
#include "panel.hpp"
#include "stroke/bezier.hpp"

namespace stroke::host_test {

namespace {

using Values = std::vector<std::pair<const wchar_t*, double>>;

void turn_camera(FakeSpace& space, double yaw, double pitch, double distance) {
    const double y = yaw * std::numbers::pi / 180.0, p = pitch * std::numbers::pi / 180.0;
    space.camera_on = true;
    space.eye = space.target + Vec3{std::sin(y) * std::cos(p), -std::sin(p), -std::cos(y) * std::cos(p)} * distance;
}

bool sane(const Picture& p) {
    for (const Pixel& c : p.pixels) {
        for (const float v : {c.r, c.g, c.b, c.a}) {
            if (std::isfinite(v) && v >= -0.001f && v <= 1.001f) continue;
            std::printf("  値 %g %g %g %g\n", static_cast<double>(c.r), static_cast<double>(c.g), static_cast<double>(c.b), static_cast<double>(c.a));
            return false;
        }
    }
    return true;
}

void helix(Panel& p) {
    p.reset();
    p.select(L"種類") = 1;
    p.select(L"図形") = static_cast<int>(ShapeKind::Helix);
    p.track(L"太さ") = 12;
}

void extremes(FakeHost& host, Panel& p) {
    struct Case {
        const char* name;
        Values values;
        double distance = 1024;
    };
    const Case cases[] = {
        {"巻き数 30", {{L"巻き数", 30}, {L"太さ", 3}}},
        {"巻き数が 0 より小さい・数えられない", {{L"巻き数", -5}}},
        {"巻き数が NaN", {{L"巻き数", NAN}}},
        {"太さ 0", {{L"太さ", 0}}},
        {"太さ 2000", {{L"太さ", 2000}}},
        {"1000 本", {{L"リピーター::数", 1000}, {L"リピーター::Y軸回転", 0.36}, {L"リピーター::Z", 1}, {L"巻き数", 1}}},
        {"拡大率 200%", {{L"リピーター::数", 60}, {L"リピーター::拡大率", 200}, {L"リピーター::Z", 10}}},
        {"拡大率 0%", {{L"リピーター::数", 5}, {L"リピーター::拡大率", 0}, {L"リピーター::X軸回転", 30}}},
        {"数えられない値", {{L"リピーター::数", 3}, {L"リピーター::Z", NAN}, {L"リピーター::X軸回転", INFINITY}, {L"3D::手前のフェード", NAN}, {L"3D::奥のフェード", INFINITY}}},
        {"項目の範囲の外", {{L"リピーター::数", 4}, {L"リピーター::Z", 1e30}, {L"リピーター::Y軸回転", 1e30}, {L"3D::奥のフェード", 1e30}}},
        {"両方のフェード", {{L"3D::手前のフェード", 500}, {L"3D::奥のフェード", 100}}},
        {"カメラが線の中", {{L"幅", 900}, {L"太さ", 60}}, 5},
        {"カメラがとても遠い", {}, 100000},
    };
    for (const Case& c : cases) {
        for (int facing = 0; facing < 4; ++facing) {
            if (facing > 0 && c.values.size() == 4 && c.values[0].second == 1000) continue;  // 時間がかかるだけで、確かめることは同じ
            helix(p);
            host.space.reset();
            if (facing == 3) p.select(L"ペン") = 2;
            else p.select(L"3D::帯の向き") = facing;
            for (const auto& [name, value] : c.values) p.track(name) = value;
            turn_camera(host.space, 30, 20, c.distance);
            host.space.clear();
            const auto t0 = std::chrono::steady_clock::now();
            host.render();
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (ms > 1000) std::printf("%s (帯の向き %d): %.0f ms\n", c.name, facing, ms);
            check(sane(host.space.screen()), "%s (帯の向き %d): 絵の値がおかしい", c.name, facing);
        }
    }
    // 壊れた座標
    for (const float bad : {NAN, INFINITY, 1e30f}) {
        helix(p);
        host.space.reset();
        host.space.own.z = bad;
        host.space.clear();
        host.render();
        check(sane(host.space.screen()), "オブジェクトの座標が壊れているとき、絵の値がおかしい");
    }
    host.space.reset();
}

void cost(FakeHost& host, Panel& p) {
    // 重さの目安 (GPU の代わりに CPU で描くので、実機の重さではない)。CPU・行列・板 の時間はログの行で見る
    struct Case {
        const char* name;
        int facing;
        Values values;
        ShapeKind shape = ShapeKind::Helix;
    };
    const Case cases[] = {{"らせん 1 本", 1, {}},
                          {"らせん 1 本 (フェード)", 1, {{L"3D::奥のフェード", 60}}},
                          {"200 本 (回転)", 0, {{L"リピーター::数", 200}, {L"リピーター::Y軸回転", 1.8}}},
                          {"200 本 (回転・半透明)", 0, {{L"リピーター::数", 200}, {L"リピーター::Y軸回転", 1.8}, {L"リピーター::不透明度", 98}}},
                          {"200 本 (ねじれる帯・動きながら)", 2, {{L"リピーター::数", 200}, {L"リピーター::Z", 4}, {L"リピーター::回転", 1.8}, {L"リピーター::不透明度", 98}, {L"リピーター::トリム", 0.2}}},
                          {"星 200 本 (回転)", 0, {{L"幅", 900}, {L"高さ", 900}, {L"リピーター::数", 200}, {L"リピーター::Y軸回転", 1.8}, {L"リピーター::不透明度", 98}}, ShapeKind::Star},
                          // 「平行」の初めの値 (30) のままだと、1 本ごとに形が違い、ほとんどは画面の外へ出る
                          {"星 200 本 (回転・平行 30)", 0, {{L"幅", 900}, {L"高さ", 900}, {L"リピーター::数", 200}, {L"リピーター::Y軸回転", 1.8}, {L"リピーター::平行", 30}}, ShapeKind::Star},
                          {"らせん 200 本 (回転・平行 30)", 0, {{L"幅", 400}, {L"高さ", 400}, {L"リピーター::数", 200}, {L"リピーター::Y軸回転", 1.8}, {L"リピーター::平行", 30}}}};
    for (const Case& c : cases) {
        helix(p);
        host.space.reset();
        p.select(L"図形") = static_cast<int>(c.shape);
        p.track(L"太さ") = 6;
        p.rainbow();
        p.tick(L"ログ出力") = true;
        p.select(L"3D::帯の向き") = c.facing;
        for (const auto& [name, value] : c.values) p.track(name) = value;
        for (int i = 0; i < 3; ++i) {  // カメラが動いている間の重さ (初めの 1 回は、作り直しの分だけ重い)
            turn_camera(host.space, 30 + i, 20, 1024 + 5 * i);
            host.space.clear();
            host.log.clear();
            host.render();
        }
        check(host.warnings.empty() && sane(host.space.screen()), "%s: 描けない", c.name);
        for (const std::wstring& line : host.log) {
            const std::size_t at = line.find(L"部品=");
            if (at != std::wstring::npos) print_utf8(c.name, line.substr(at));
        }
    }
    p.reset();
}

}  // namespace

void space_limits(FakeHost& host) {
    std::printf("--- 3D の無茶な値と重さ ---\n");
    Panel p{host};
    extremes(host, p);
    cost(host, p);
}

}  // namespace stroke::host_test
