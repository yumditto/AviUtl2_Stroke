#pragma once
// プレビューの上のアンカー (docs/s3-path-edit.md)。SDK のアンカーの関数は変わりやすい (11/28 と 12/12 に引数が変わった) ので、呼ぶのはこのファイルだけにする
#include "aviutl2_sdk.hpp"

#include <optional>

#include "stroke/path.hpp"
#include "stroke/path_data.hpp"
#include "stroke/width.hpp"

namespace stroke::host {

// 画像の中心の、オブジェクトの原点から見た場所。本体はアンカーにも画像と同じずらし方をするので、その分を引いて渡す
struct ImageCenter {
    float x = 0, y = 0;
};

// つかめる印の種類。アンカーの番号 = 種類 × 1000 + 点の番号 (形が変わっても、同じ印は同じ番号になる)
enum class Grab : int {
    Point = 0,      // 点
    In = 1,         // 入るハンドル
    Out = 2,        // 出るハンドル
    Insert = 3,     // 点と点の間。引っ張ると点が増える
    Extend = 4,     // 線の端の先。引っ張ると線が伸びる
    Width = 5,      // 点の太さ (右の縁)
    WidthLeft = 6,  // 点の太さ (左の縁)
    Twist = 7,      // 点のねじれ
    Depth = 8,      // 点の奥行き (Z)
};
inline constexpr int kGrabStep = 1000;

struct EditView {
    const PathData& path;    // 直す形。flags に「閉じる」が入っている
    int slot = 0;            // 形の番号 (0〜7)
    int origin = 0;          // その形の中身がある所 (editable_slot())
    ImageCenter center;
    double half_width = 0;   // 「太さ」の半分 (px)
    const WidthCurve& width; // 太さのモード
    Ribbon ribbon;           // 平らなペンなら、ねじれの印も出す
    double unit = 1;         // 印どうしの間隔の倍率。大きいシーンほど、プレビューでは小さく見える
    bool snap = true;        // 吸着先を出す
    bool depth = false;      // 奥行きの印を出す
    std::optional<Vec3> eye; // オブジェクトの座標での、カメラの場所。無ければ、正面から見ているとみなす
};

// 点・ハンドルなどをつかめるようにする。動かした結果は、その形の保存データに書く。つかめる印の数を返す
int show_path_anchors(ANCHOR_HANDLE* anchor, const EditView& view);

}  // namespace stroke::host
