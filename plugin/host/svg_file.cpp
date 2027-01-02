// SVG のファイルを読む (線の元と、端の飾り)
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

#include "source_cache.hpp"

namespace stroke::host {

constexpr std::uintmax_t kMostSvg = 32u << 20;  // これより大きいファイルは読まない

void load_svg(SvgFile& svg, const wchar_t* path) {
    const std::filesystem::path file = path ? path : L"";
    std::error_code no_time, no_size;
    const std::int64_t time = file.empty() ? 0 : static_cast<std::int64_t>(std::filesystem::last_write_time(file, no_time).time_since_epoch().count());
    const std::uintmax_t size = file.empty() ? 0 : std::filesystem::file_size(file, no_size);
    if (svg.lines && svg.file == file.native() && svg.time == time && svg.size == size) return;
    svg.lines = nullptr;
    SvgLines lines;
    svg.note.clear();
    if (!file.empty()) {
        if (no_time || no_size) {
            svg.note = L"SVG のファイルが見つかりません。";
        } else if (size > kMostSvg) {
            svg.note = L"SVG のファイルが大きすぎます。";
        } else {
            std::ifstream in(file, std::ios::binary);
            lines = read_svg({std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()});
            if (!lines.ok) svg.note = L"SVG として読めないファイルです。";
            else if (lines.has_text) svg.note = L"SVG の中の文字は描けません。作ったソフトで「パスに変換」してください。";
            else if (lines.path.empty()) svg.note = L"SVG の中に、描ける線がありません。";
        }
    }
    svg.lines = std::make_shared<const SvgLines>(std::move(lines));
    svg.file = file.native();
    svg.time = time;
    svg.size = size;
}

}  // namespace stroke::host
