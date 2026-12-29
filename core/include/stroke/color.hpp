#pragma once
// 色の計算 (docs/PROJECT.md 5.5)。計算はリニア、本体へ渡すときに sRGB の曲線を掛ける
#include <cmath>

namespace stroke {

struct Rgb {
    float r = 0, g = 0, b = 0;
};

inline float srgb_to_linear(float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }

// 1.0 を超える明るさも、同じ曲線のまま伸ばす (発光。1.0 で止めない)
inline float linear_to_srgb(float v) {
    if (!(v > 0.0f)) return 0.0f;
    return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
}

// 選んだ色 (0〜255) を、明るさを掛けて本体の画像の値 (sRGB) にする
inline Rgb display_color(unsigned char r, unsigned char g, unsigned char b, float brightness) {
    const auto one = [brightness](unsigned char v) {
        return linear_to_srgb(srgb_to_linear(static_cast<float>(v) / 255.0f) * brightness);
    };
    return {one(r), one(g), one(b)};
}

}  // namespace stroke
