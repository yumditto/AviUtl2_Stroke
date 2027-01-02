#pragma once
// 立体の線を、カメラから見た画面へ写す計算 (docs/s6-3d.md)。座標は本体と同じで、x 右・y 下・z 奥
#include <optional>
#include <vector>

#include "stroke/canvas.hpp"
#include "stroke/paint.hpp"
#include "stroke/path.hpp"

namespace stroke {

// 本体が描く、カメラからの一番近い所 (奥行きの px)。本体の行列を読めないときに使う (12/23 に実機で読んだ値)
inline constexpr double kHostNear = 51.2;
// カメラ制御が無いときの、カメラから画面 (z = 0) までの奥行き
inline constexpr double kHostDistance = 1024.0;

// 1 次式。x・y・z に掛ける数と、足す数
struct Row {
    double x = 0, y = 0, z = 0, k = 0;
    double at(const Vec3& p) const { return x * p.x + y * p.y + z * p.z + k; }
    double along(const Vec3& d) const { return x * d.x + y * d.y + z * d.z; }  // 向き (足す数は入れない)
};

// 回転の順番。名前の左の軸から先に回す
enum class TurnOrder : int { ZYX = 0, ZXY = 1, YZX = 2, YXZ = 3, XYZ = 4, XZY = 5 };
inline constexpr int kTurnOrderCount = 6;

// 物を動かす: 拡大 → 回転 → 移動
struct Move3 {
    Row x{1, 0, 0, 0}, y{0, 1, 0, 0}, z{0, 0, 1, 0};
    double scale = 1;
    Vec3 at(const Vec3& p) const { return {x.at(p), y.at(p), z.at(p)}; }
    // 回転は度。Z 軸の回転は、正で時計回り
    static Move3 make(const Vec3& move, double rx, double ry, double rz, double scale, TurnOrder order = TurnOrder::ZYX);
    Move3 inverse() const;  // 拡大率が 0 なら、拡大率を無視する
};
Move3 operator*(const Move3& outer, const Move3& inner);  // inner を先に掛ける

// オブジェクトの座標から画面へ。画面の場所は (x / w, y / w) px、w はカメラからの奥行き
struct View {
    Row x{kHostDistance, 0, 0, 0}, y{0, kHostDistance, 0, 0}, w{0, 0, 1, kHostDistance};
    double near_w = kHostNear;  // これより手前は、本体が描かない
    double zoom = kHostDistance;  // 長さ 1 は、画面で zoom / w px になる
    Vec3 right{1.0 / kHostDistance, 0, 0}, down{0, 1.0 / kHostDistance, 0};  // 画面で右・下へ 1px 動くための、奥行き 1 あたりの動き

    // 場所の逆。画面の (px, py) で奥行き depth の所
    Vec3 place(double px, double py, double depth) const;
    // 物を動かしてから写す
    View moved(const Move3& move) const;
    // 画面の原点を動かす
    View shifted(double px, double py) const;
};
// 本体の行列 (行 × (x, y, z, 1) がクリップ座標。16 個) から。width・height = 本体の描画先の大きさ。画面の原点は左上。
// 物の大きさが 0 のときや、壊れた値なら、番号なし
std::optional<View> view_from_matrix(const float (&matrix)[4][4], double width, double height);

// 帯の向き。番号はプロジェクトに保存されるので、変えない
enum class Facing : int {
    Plane = 0,   // 面に固定: オブジェクトの面と平行な円を、線に沿って動かした跡
    Camera = 1,  // カメラに向ける: どこから見ても、同じ太さに見える
    Ribbon = 2,  // 線に沿ってねじる: 線と一緒に立体の中で向きが変わる帯
};

enum class ColorAxis : int { None = 0, X = 1, Y = 2, Depth = 3 };

// 奥行きで薄くする範囲。clear の奥行きで見えなくなり、full の奥行きから先は元の濃さ。同じ値なら、しない
struct DepthFade {
    double clear = 0, full = 0;
    bool on() const { return clear != full; }
};

struct SpaceLook {
    Facing facing = Facing::Plane;
    double half = 0;             // 太さの半分 (px)
    DepthFade fade_near, fade_far;  // 手前 (clear < full) と奥 (clear > full)
    ColorAxis axis = ColorAxis::None;  // 色の位置を決める向き。None = 線に沿って (FlatPoint::at_in)
    Row color;                   // axis があるとき、オブジェクトの座標 → 色の位置
    Bounds screen{};             // 線がこの範囲 (画面の px) に出ない所は、作らない。reach = 0 なら、全部作る
    double reach = 0;            // 線の芯から縁までの、一番遠い所 (太さの半分に対する倍率)
};

// 点の写し方 (stroke_expand.hlsl の Place と同じ意味。奥行きは引いていない)
struct SpaceSpot {
    double x = 0, y = 0, w = 1;
    double ux = 0, uy = 0, uw = 0;
    double vx = 0, vy = 0, vw = 0;
    double color_x = 0, color_y = 0;
    double line_x = 0, line_y = 0;  // 画面での線の向き。0 なら、平らな座標の向き (in) を写したもの
};

// 1 本の線。line は「平らな座標」での形で、点ごとの spots で画面へ写す
struct SpaceLine {
    FlatContour line;
    std::vector<SpaceSpot> spots;
    std::vector<double> places;  // 点が、写す前の線のどこか (長さに対する割合)。コピーどうしで、同じ所を見分けるため
    double length = 0;           // 写す前の線の長さ (オブジェクトの px)
    bool on_screen = false;  // 平らな座標が画面の px そのもの (カメラに向ける)
    bool cut_start = false, cut_end = false;  // カメラの近くや、見えない所で切った端。端の形を付けない
};

// lay_out() の返した線を写す。カメラの手前や、フェードで見えない所は切り取る
std::vector<SpaceLine> project(const std::vector<FlatContour>& lines, const View& view, const SpaceLook& look);

// 塗りの面を写したもの。カメラの手前へ出る所は切り取る
struct SpaceFill {
    Sheet sheet;
    std::vector<SpaceSpot> spots;  // sheet.points ごと
    std::vector<double> fade;
};
SpaceFill project(const FillShape& fill, const View& view, const SpaceLook& look);

// 平面の上で線を動かすとき (リピーターの「平行」) に使う。点の奥行きはそのまま残る。
// press_flat() = 線の向きを平面に倒す。平らな線だけなら、何もしないで false
bool press_flat(std::vector<FlatContour>& lines);
// 線の向きを、点の並びの奥行きに合わせ直す。平らな線は変えない
void restore_slope(std::vector<FlatContour>& lines);

// 帯の横の向き (FlatPoint::side) を、線に沿ってなるべくねじれないように決める。閉じた線では、閉じ目でつながるようにする
void add_sides(std::vector<FlatContour>& lines);

}  // namespace stroke
