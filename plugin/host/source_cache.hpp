#pragma once
// 線の元のうち、作るのに時間がかかるものの作り置き。効果 1 つごとに持つ (docs/s5-sources.md)
#include <cstdint>
#include <memory>
#include <string>

#include "stroke/path.hpp"
#include "stroke/shapes.hpp"
#include "stroke/svg.hpp"
#include "stroke/text_shape.hpp"

namespace stroke::host {

// 番号はプロジェクトに保存されるので、変えない
enum class Source : int { Path = 0, Shape = 1, Text = 2, Svg = 3, Trail = 4 };

// SVG のファイル 1 つ。場所・大きさ・更新した時刻が同じなら、読み直さない
struct SvgFile {
    std::wstring file, note;  // note = 読めなかった理由
    std::int64_t time = 0;
    std::uintmax_t size = 0;
    std::shared_ptr<const SvgLines> lines;
};
void load_svg(SvgFile& svg, const wchar_t* file);

struct SourceCache {
    // テキスト: 文字列とフォントの名前が同じなら、同じ輪郭。サイズや字間は、並べるときに決める
    std::wstring text, font, text_note;
    std::shared_ptr<const TextShape> letters;
    SvgFile svg;
    // 軌跡: 描くたびに読み直す
    std::shared_ptr<const Path> trail;
};

// 線の形を決める値。リピーターの「時間」で、コピーごとに読む。同じなら、同じ線になる
struct SourceValues {
    Source kind = Source::Path;
    ShapeParams shape;
    double morph = 0;  // 0〜7
    TextPlace place;
    double size = 0;   // SVG の長い方の辺 (px)
    std::shared_ptr<const TextShape> letters;
    std::shared_ptr<const SvgLines> svg;
    std::shared_ptr<const Path> trail;
    bool operator==(const SourceValues&) const = default;
};

}  // namespace stroke::host
