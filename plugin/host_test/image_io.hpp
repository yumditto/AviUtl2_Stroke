#pragma once
// 元: yumditto/AviUtl2_Element3D plugin/render_test/image_io.hpp (024efc0)。PNG を書く方だけ
#include <cstdint>
#include <string>
#include <vector>

namespace stroke::host_test {

struct Image {
    int width = 0, height = 0;
    std::vector<std::uint8_t> rgb;  // 上の行から、R・G・B の順
};

bool write_png(const std::wstring& path, const Image& image, std::wstring& error);

}  // namespace stroke::host_test
