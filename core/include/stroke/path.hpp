#pragma once
// 線の元になるパス (3 次ベジェ) と、それを折れ線にする所 (docs/s1-renderer.md)。座標は px、x 右・y 下
#include <vector>

#include "stroke/path_data.hpp"
#include "stroke/width.hpp"

namespace stroke {

// 1 本の線。点とハンドルは保存データ (PathPoint) と同じ形
struct Contour {
    std::vector<PathPoint> points;
    bool closed = false;
    int letter = 0;  // まとまりの番号 (文字 1 つ・SVG の形 1 つ・画像の島 1 つ)。同じまとまりの閉じた線は、塗りの外側と穴とみなす。「順番」と「平行」で使う
    bool even_odd = false;  // 塗るとき、重なった所を 1 つおきに抜く (SVG の evenodd)
};
using Path = std::vector<Contour>;

// 保存データを線に分ける (PathPoint::flags の 2 = ここから新しい線、4 = その線は閉じる、8 = 手前の線と同じまとまり)
Path to_path(const PathData& data);

struct Vec3 {
    double x = 0, y = 0, z = 0;
};

// 折れ線の点。向きは長さ 1。角では、入る向きと出る向きが違う
struct FlatPoint {
    Vec3 p;
    Vec3 in, out;
    double s = 0;        // 線の初めからの長さ (px)
    double width = 1;    // 点ごとの太さの倍率
    double at_in = 0, at_out = 0;  // 色の位置 (0〜1)。閉じ目では、入る側と出る側で違う。lay_out() が入れる
    double at_beyond = 0;  // 線の端の、丸や四角の中での、色の位置の増え方 (1px あたり)。破線の粒の中を、端から端まで色が変わるように使う
    double fade = 1;     // 濃さに掛ける値 (1px より小さい粒を薄くする)
    double reel_in = 0, reel_out = 0;  // 画像ブラシの、初めから何枚目か。閉じ目では、入る側と出る側で違う。lay_out() が入れる
    bool round = false;  // 曲線の中の折り返し (カスプ)。「角」の設定に関係なく丸くつなぐ
    // 立体の帯 (docs/s6-3d.md)
    double twist = 0;    // ねじれ (度)。Ribbon::solid のときだけ入る
    Vec3 side;           // 帯の横の向き (ねじる前)。add_sides() が入れる
};

// 端の飾り (paint.hpp) を置く、短い線。2 つの点を結ぶ向きが飾りの向きで、最後の点が線の端
enum class MarkEnd : int { None = 0, Start = 1, End = 2 };

struct FlatContour {
    std::vector<FlatPoint> points;  // 閉じた線は、最初の点を最後にもう一度入れる (s は全体の長さ)
    bool closed = false;
    int line = 0;        // 元の線の番号 (パスの中で何本目か)
    int letter = 0;      // Contour と同じ
    bool even_odd = false;  // Contour と同じ
    MarkEnd mark = MarkEnd::None;  // None でなければ、線ではなく飾り。points の width が、飾りの大きさに掛かる
    bool image = false;  // 画像ブラシで「並べる」画像 1 枚。初めの点から終わりの点までが、画像の左から右まで
    bool plain_start = false, plain_end = false;  // 飾りの下へ入る端。「端」の設定に関係なく、切り落とす
};

// 曲線を折れ線にする。tolerance = ずれの上限 (px)、radius = 太さの半分 (線の外側の縁でも、ずれを上限に収める)。
// 同じ場所に重なった点は 1 つにまとめる。長さの無い線は、点が 1 つになる。
// 平らなペンのねじれ。点ごとのねじれに、線の初めから終わりへまっすぐ変わる角度を足す。
// ねじれた分だけ、正面から見た幅が細くなる (90 度で 0)
struct Ribbon {
    bool on = false;            // 平らなペンか。false なら、ねじれは使わない
    double start = 0, end = 0;  // 度
    bool solid = false;         // 立体の帯。幅はそのままで、ねじれの角度を FlatPoint::twist に入れる
    double at(double place) const { return start + (end - start) * place; }  // place = 線の長さに対する割合
    bool operator==(const Ribbon&) const = default;
};
std::vector<FlatContour> flatten(const Path& path, double tolerance, double radius, const Ribbon& ribbon = {});

// 折れ線の a と b の間の、長さ s の所の点
FlatPoint between(const FlatPoint& a, const FlatPoint& b, double s);

// 点ごとの太さとねじれを、線の長さに沿って、行き過ぎない曲線でつないだもの
class PointWidths {
public:
    // at = 点の場所 (線の初めからの長さ)、length = 線全体の長さ
    PointWidths(const Contour& contour, const std::vector<double>& at, double length);
    bool constant() const { return constant_; }  // どの点も同じ値
    double width(double s) const;
    double twist(double s) const;  // 度

private:
    std::vector<CurveKnot> width_, twist_;
    bool constant_ = true;
};

}  // namespace stroke
