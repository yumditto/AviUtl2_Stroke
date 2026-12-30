#pragma once
// 破線と点線 (docs/s4-dash-repeater.md)。線を「粒」に分ける決まり。長さと間隔は、端の丸みも入れた見た目の長さで数える
namespace stroke {

// 番号はプロジェクトに保存されるので、変えない
enum class DashMode : int { None = 0, Dash = 1, Dot = 2 };
enum class DashUnit : int { Px = 0, Count = 1 };

struct Dash {
    DashMode mode = DashMode::None;
    DashUnit unit = DashUnit::Px;
    double length = 40, gap = 20;  // 粒の長さと、粒と粒のすき間 (px)
    int count = 10;                // 線 1 本を割る数
    double share = 0.6;            // 1 区切りのうち、粒の長さの割合。DashUnit::Count で使う
    double offset = 0;             // 終点の方へずらす量 (1 = 1 区切り)
    bool start_cap = true, end_cap = true;  // 粒の始まり・終わりの端が、太さの半分だけ外へ出るか (丸・四角)
    int limit = 30000;             // 線 1 本の粒の数の上限。超えるときは、薄い 1 本の線にする
};

// 粒の並び。k 番目の粒の見た目の始まりは first + k * period (線の初めからの長さ、px)。k は負にもなる
struct DashSlots {
    double first = 0, period = 0, length = 0;
    bool solid = false;  // 粒に分けない (すき間が無い・細かすぎる)
    double cover = 1;    // solid のときの濃さ
};

// length = 線の長さ (px)、closed = 閉じた線、start・end = 線の始まりと終わりの端の、外へ出る量 (px)、width = 基準の太さ (px)
DashSlots dash_slots(const Dash& dash, double length, bool closed, double start, double end, double width);

}  // namespace stroke
