#pragma once
// 画像の不透明な部分の輪郭を、なめらかなパスにする (docs/s5-sources.md)
#include <cstddef>
#include <cstdint>

#include "stroke/path.hpp"

namespace stroke {

// 不透明度 (0〜255) の並び
struct AlphaImage {
    int width = 0, height = 0;
    std::size_t stride = 0;  // 1 行の長さ
    const std::uint8_t* data = nullptr;
};

struct OutlineLook {
    double threshold = 0.5;  // これより不透明な所を中とみなす (0〜1)
    double smooth = 1.0;     // なめらかさ。0 = 画素の形のまま、1 = 画素の段だけを消す、大きいほど細かい形を丸める
    bool operator==(const OutlineLook&) const = default;
};

struct ImageOutline {
    // 原点は画像の真ん中。輪は、塗りの外側が時計回り。まとまり = つながった塗り 1 つ (穴も入れる)。
    // まとまりは、上の行から、行の中では左から並ぶ
    Path path;
    int specks = 0;        // 小さすぎるので捨てた輪の数
    bool limited = false;  // 輪郭が長すぎるので、途中でやめた (ノイズだらけの画像など)
};
ImageOutline trace_image(const AlphaImage& image, const OutlineLook& look);

}  // namespace stroke
