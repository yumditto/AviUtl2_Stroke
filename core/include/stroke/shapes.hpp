#pragma once
// 図形 (docs/s1-renderer.md)。どれも 3 次ベジェの点で作るので、後でそのまま「パスに変換」できる (S3)
#include "stroke/path.hpp"

namespace stroke {

// 番号はプロジェクトに保存されるので、変えない
enum class ShapeKind : int { Line = 0, Circle = 1, Arc = 2, Rectangle = 3, Polygon = 4, Star = 5, Heart = 6, Wave = 7, Infinity = 8, Helix = 9 };
inline constexpr int kShapeKindCount = 10;

inline constexpr int kMinSides = 3;
inline constexpr int kMaxSides = 64;
inline constexpr int kMaxWaves = 30;  // 点の数の上限 (256) に収まる
inline constexpr int kMaxTurns = 30;  // 同じ

struct ShapeParams {
    ShapeKind kind = ShapeKind::Circle;
    float width = 400, height = 400;  // 原点を真ん中にした大きさ (px)。多角形と星は、頂点が乗る楕円の大きさ
    int sides = 5;                    // 多角形の角の数・星の先の数
    float corner = 0;                 // 角の丸み (px)。角丸四角・多角形・星
    float inner = 45;                 // 星の内側の大きさ (外側に対する %)
    float start_angle = 0;            // 円弧の始まり (度)。0 = 真上、時計回り
    float sweep_angle = 270;          // 円弧の角度 (度)。360 以上で円、0 より小さければ反時計回り
    float waves = 3;                  // 波の山の数
    float turns = 3;                  // らせんの巻き数。縦の軸のまわりを、下から上へ時計回りに巻く (上から見て)。幅は輪の直径 (奥行きも同じ)
    bool operator==(const ShapeParams&) const = default;
};

// 大きさが無い・値が壊れているときも落ちない (点が 1 つの線になることがある)
Contour make_shape(const ShapeParams& params);

}  // namespace stroke
