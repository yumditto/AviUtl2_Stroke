#pragma once
// 閉じた線の塗りと、端の飾り (docs/s8-paint-marks-brush.md)。どちらも、面を三角形に分けて、線と同じ「部品」の並びに入れる
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "stroke/layout.hpp"
#include "stroke/path.hpp"
#include "stroke/svg.hpp"

namespace stroke {

struct Spot2 {
    double x = 0, y = 0;
};
using Ring = std::vector<Spot2>;

// 三角形に分けた面。輪は、進む向きに対して面がいつも同じ側 (数式の左。画面では右) に来るように並んでいる
struct Sheet {
    std::vector<Spot2> points;            // 輪の点を、輪ごとに続けて並べたもの
    std::vector<std::uint32_t> rings;     // 輪の初めの番号と、最後に points の数
    std::vector<std::array<std::uint32_t, 3>> triangles;
    bool empty() const { return triangles.empty(); }
};

// 輪の中を 1 つの面にする。重なりや交わりはまとめる。even_odd = 重なった所を、1 つおきに抜く (SVG の evenodd)。
// within があれば、その面の中だけを残す
Sheet make_sheet(const std::vector<Ring>& rings, bool even_odd, const std::vector<Ring>* within = nullptr);

// --- 塗り ---
// 塗りの出し方。番号はプロジェクトに保存されるので、変えない
enum class FillSync : int {
    WithLine = 0,  // 線と一緒に広がる: 見えている線の両端をまっすぐ結んだ中だけ
    Fade = 1,      // だんだん濃く: 形は全部で、見えている割合だけ濃い
    Always = 2,    // いつも全部
};

// 塗る面 1 つ。同じまとまり (FlatContour::letter) の閉じた線が、外側と穴になる
struct FillShape {
    Sheet sheet;               // 面の上の座標。平らな線では、オブジェクトの x・y と同じ
    std::vector<Vec3> places;  // sheet.points の、オブジェクトの座標での場所。平らなら空
    Vec3 u{1, 0, 0}, v{0, 1, 0};  // 面の x・y の向き
    double level = 0;             // 平らな面の奥行き
    bool flat = true;             // 1 つの面に乗っている
    double fade = 1;              // 濃さに掛ける値。0 なら描かない
    int letter = 0;               // FlatContour::letter
    Vec3 place(std::size_t i) const;
};
// 見えている所に合わせた塗り。開いた線は塗らない
std::vector<FillShape> fill_shapes(const std::vector<FlatContour>& lines, const Layout& layout, FillSync sync);
// FillSync::Always で作った塗りを、FillSync::Fade の濃さにする。形を作り直さなくてよい
void fade_fills(std::vector<FillShape>& fills, const std::vector<FlatContour>& lines, const Layout& layout);

// --- 端の飾り ---
// 番号はプロジェクトに保存されるので、変えない
enum class MarkKind : int { None = 0, Arrow = 1, OpenArrow = 2, Circle = 3, Square = 4, Diamond = 5, Bar = 6, Svg = 7 };
inline constexpr int kMarkKindCount = 8;

// 飾りの決め方
struct MarkLook {
    MarkKind start = MarkKind::None, end = MarkKind::None;
    double size = 3;      // 線の太さに対する倍率
    bool along = true;    // 線に沿って向きを変える。偽なら、いつも同じ向き
    double angle = 0;     // 回転 (ラジアン)
    const SvgLines* svg = nullptr;  // MarkKind::Svg の形
    bool any() const { return start != MarkKind::None || end != MarkKind::None; }
    bool operator==(const MarkLook&) const = default;
};

// 飾り 1 つの形。x = 線の外へ向かう向き、y = その右。(0, 0) が線の端
struct Mark {
    Sheet sheet;
    MarkFit fit;
    double reach = 0;  // 端から一番遠い所まで (px)
    bool turns = true;  // 線の向きに合わせて回る
    double core = 0;   // 縁から一番奥まで (px)。「やわらか」で、ぼかす幅を決める
};
struct Marks {
    Mark start, end;
};
// half = 線の太さの半分 (px)。tolerance = 丸い形のずれの上限 (px)
Marks make_marks(const MarkLook& look, double half, double tolerance);

// build_mesh() に渡す、線のほかに描くもの
struct Extras {
    std::span<const FillShape> fills;
    const Marks* marks = nullptr;
};

}  // namespace stroke
