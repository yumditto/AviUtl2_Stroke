#pragma once
// 仮の本体の設定画面を、項目の名前で動かす道具と、絵を比べる道具 (S4・S5 の場面で使う)
#include <cmath>
#include <cwchar>

#include "kit.hpp"

namespace stroke::host_test {

// 項目を名前で読み書きする
struct Panel {
    FakeHost& host;

    double& track(const wchar_t* name) {
        auto* i = host.item<FILTER_ITEM_TRACK>(name);
        if (!i || std::wcscmp(i->type, L"track2") != 0) missing(name);
        return i ? i->value : nothing;
    }
    int& select(const wchar_t* name) {
        auto* i = host.item<FILTER_ITEM_SELECT>(name);
        if (!i || std::wcscmp(i->type, L"select") != 0) missing(name);
        return i ? i->value : no_choice;
    }
    bool& tick(const wchar_t* name) {
        auto* i = host.item<FILTER_ITEM_CHECK>(name);
        if (!i || std::wcscmp(i->type, L"check") != 0) missing(name);
        return i ? i->value : no_tick;
    }
    ColorList* color() { return host.item<ColorList>(L"色"); }
    void missing(const wchar_t* name) {
        check(false, "項目が無い");
        print_utf8("項目", name);
    }
    void reset() {
        host.reset();
        set_colors(color(), {{0xffffff}});
        tick(L"色::等間隔") = true;
        track(L"リピーター::平行") = 0;
    }
    // 元の線と、破線・リピーターの前の決まり
    StrokeStyle style() {
        StrokeStyle s;
        s.width = static_cast<float>(track(L"太さ"));
        s.pen = static_cast<Pen>(select(L"ペン"));
        s.start = static_cast<Cap>(select(L"始点の端"));
        s.end = static_cast<Cap>(select(L"終点の端"));
        s.join = static_cast<Join>(select(L"角"));
        return s;
    }
    void rainbow() { set_colors(color(), {{0xff3050, 0}, {0xffc020, 35}, {0x20c0ff, 70}, {0x6030ff, 100}}); }
    void circle(double size) {
        select(L"種類") = 1;
        select(L"図形") = static_cast<int>(ShapeKind::Circle);
        track(L"幅") = track(L"高さ") = size;
    }

    double nothing = 0;
    int no_choice = 0;
    bool no_tick = false;
};

struct Difference {
    float worst = 0;
    double sum = 0;       // 差の合計
    int count = 0;        // 0.05 より大きく違う画素の数
    float x = 0, y = 0;
};

// 場所を合わせて比べる。area の外は見ない
inline Difference differ(const Frame& a, const Frame& b, float left = -1e9f, float right = 1e9f) {
    Difference d;
    const int dx = static_cast<int>(std::lround(b.left() - a.left())), dy = static_cast<int>(std::lround(b.top() - a.top()));
    const int x0 = std::min(0, dx), y0 = std::min(0, dy);
    const int x1 = std::max(a.picture.width, dx + b.picture.width), y1 = std::max(a.picture.height, dy + b.picture.height);
    const auto get = [](const Picture& p, int x, int y) { return x < 0 || y < 0 || x >= p.width || y >= p.height ? Pixel{} : p.at(x, y); };
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            const float at = a.left() + static_cast<float>(x);
            if (at < left || at > right) continue;
            const Pixel p = get(a.picture, x, y), q = get(b.picture, x - dx, y - dy);
            const float e = std::max({std::abs(p.a - q.a), std::abs(p.r - q.r), std::abs(p.g - q.g), std::abs(p.b - q.b)});
            d.sum += e;
            if (e > 0.05f) ++d.count;
            if (e <= d.worst) continue;
            d.worst = e;
            d.x = at;
            d.y = a.top() + static_cast<float>(y);
        }
    }
    return d;
}

// 見えている所の範囲 (オブジェクトの座標) と、濃さの合計
struct Span {
    float left = 1e9f, top = 1e9f, right = -1e9f, bottom = -1e9f;
    double area = 0;
};
inline Span span_of(const Frame& f) {
    Span s;
    for (int y = 0; y < f.picture.height; ++y) {
        for (int x = 0; x < f.picture.width; ++x) {
            const float a = f.picture.at(x, y).a;
            s.area += a;
            if (a < 0.5f) continue;
            s.left = std::min(s.left, f.left() + static_cast<float>(x));
            s.right = std::max(s.right, f.left() + static_cast<float>(x) + 1);
            s.top = std::min(s.top, f.top() + static_cast<float>(y));
            s.bottom = std::max(s.bottom, f.top() + static_cast<float>(y) + 1);
        }
    }
    return s;
}

}  // namespace stroke::host_test
