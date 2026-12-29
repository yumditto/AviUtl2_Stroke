#include "stroke/canvas.hpp"

#include <algorithm>
#include <cmath>

namespace stroke {

namespace {

struct Span {
    int start = 0, size = 2;
    bool cropped = false;
};

// lo〜hi が入る、整数で始まる偶数の長さ
Span fit(float lo, float hi, int max_size) {
    const int limit = std::max(2, max_size / 2 * 2);
    const float half = static_cast<float>(limit / 2);
    Span s;
    if (!(lo <= hi)) return s;  // NaN もここ
    // 長すぎるときだけ、原点のまわりの範囲で切る。int に直す前に float で切るので、大きすぎる値でもあふれない
    const float a = std::floor(lo), b = std::ceil(hi);
    if (b - a > static_cast<float>(limit) || std::abs(a) > 1.0e7f || std::abs(b) > 1.0e7f) {
        s.cropped = true;
        const float from = std::clamp(a, -half, half), to = std::clamp(b, -half, half);
        s.start = static_cast<int>(from);
        s.size = std::max(2, static_cast<int>(to) - static_cast<int>(from));
    } else {
        s.start = static_cast<int>(a);
        s.size = std::max(2, static_cast<int>(b) - static_cast<int>(a));
    }
    if (s.size % 2 != 0) ++s.size;
    if (s.size > limit) s.size = limit;
    return s;
}

Canvas make(const Span& x, const Span& y) {
    Canvas c;
    c.left = x.start;
    c.top = y.start;
    c.width = x.size;
    c.height = y.size;
    c.cropped = x.cropped || y.cropped;
    return c;
}

}  // namespace

Bounds segment_bounds(float x0, float y0, float x1, float y1, float radius) {
    const float r = std::max(radius, 0.0f);
    return {std::min(x0, x1) - r, std::min(y0, y1) - r, std::max(x0, x1) + r, std::max(y0, y1) + r};
}

Canvas fit_canvas(const Bounds& b, float margin, int max_size) {
    return make(fit(b.left - margin, b.right + margin, max_size), fit(b.top - margin, b.bottom + margin, max_size));
}

Canvas fit_canvas_centered(const Bounds& b, float margin, int max_size) {
    const float x = std::max(std::abs(b.left), std::abs(b.right)) + margin;
    const float y = std::max(std::abs(b.top), std::abs(b.bottom)) + margin;
    return make(fit(-x, x, max_size), fit(-y, y, max_size));
}

}  // namespace stroke
