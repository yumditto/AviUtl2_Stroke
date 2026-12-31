#pragma once
// 文字の並び (docs/s5-sources.md)。輪郭はフォントから 1 回だけ作り、サイズや字間は並べるときに決める
#include <vector>

#include "stroke/path.hpp"

namespace stroke {

inline constexpr double kTextEm = 1000.0;  // 輪郭を作るときの、文字の大きさ (px)

struct TextLetter {
    Path outline;          // kTextEm の大きさの輪郭。重なりはまとめてある。原点は、行の左端のベースライン
    std::size_t line = 0;  // 何行目か
    int place = 0;         // その行の何文字目か (空白も数える)
};
struct TextLine {
    double width = 0;     // 終わりの空白を除いた幅
    int count = 0;        // 終わりの空白を除いた文字の数
    double baseline = 0;  // 全体の上端から、ベースラインまで
};
struct TextShape {
    std::vector<TextLetter> letters;
    std::vector<TextLine> lines;
    double height = 0;  // 全部の行の高さ
};

// 番号はプロジェクトに保存されるので、変えない
enum class TextAlign : int { Left = 0, Center = 1, Right = 2 };
struct TextPlace {
    double size = 200;    // 文字の大きさ (px)
    double spacing = 0;   // 字間に足す幅 (px)
    double leading = 0;   // 行間に足す幅 (px)
    TextAlign align = TextAlign::Center;
    bool operator==(const TextPlace&) const = default;
};
// 原点は、縦は全体の真ん中、横は「揃え」に合わせて左端・真ん中・右端。空白でない文字ごとに、まとまりの番号を付ける
Path place_text(const TextShape& shape, const TextPlace& place);

}  // namespace stroke
