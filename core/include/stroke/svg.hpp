#pragma once
// SVG を線にする (docs/s5-sources.md)
#include <string>

#include "stroke/path.hpp"

namespace stroke {

struct SvgLines {
    Path path;           // 真ん中を原点にして、長い方の辺を 1 にしたもの。まとまり = SVG の形 1 つ
    int skipped = 0;     // 塗りも線も無くて、入れなかった形の数
    bool has_text = false;  // 文字 (text) がある。読めないので、入っていない
    bool ok = false;     // SVG として読めたか
};
SvgLines read_svg(const std::string& text);

// 大きさを変える (点・ハンドルとも)
Path scaled(const Path& path, double scale);

}  // namespace stroke
