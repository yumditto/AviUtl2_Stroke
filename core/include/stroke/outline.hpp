#pragma once
// 文字・SVG・画像の輪郭を、パスにするときの共用の部品 (docs/s5-sources.md)
#include "stroke/bezier.hpp"
#include "stroke/path.hpp"

namespace stroke {

// 線と曲線を順に足して、1 本の線にする
class ContourBuilder {
public:
    void move_to(const Vec3& p);
    void line_to(const Vec3& p);
    void cubic_to(const Vec3& c1, const Vec3& c2, const Vec3& p);
    bool empty() const { return line_.points.empty(); }
    // できた線を返して、空に戻る。閉じるとき、終わりの点が初めの点と同じ場所なら 1 つにまとめる
    Contour finish(bool closed);

private:
    Contour line_;
};

// 線が囲む広さ。画面で時計回りなら正 (曲線の分も入れる)
double signed_area(const Contour& contour);
// 逆向きにする。閉じた線の初めの点は変わらない
void reverse(Contour& contour);
// 一番大きい輪が時計回りになるように、全部の向きをそろえる (フォントの作りの違いで、描く向きが変わらないように)
void face_clockwise(Path& outline);

// 塗りの輪郭が重なっている所をまとめて、塗りの外側の線だけにする (塗りの規則は、文字と同じ「0 でない所」)。
// 残った所は、元の曲線のまま。重なりが無ければ、そのまま返す。tolerance = 交わる所を探すときの、曲線のずれの上限
Path merge_overlaps(const Path& outline, double tolerance);

// 全部の線が入る範囲
struct Extent {
    double left = 0, top = 0, right = 0, bottom = 0;
    double width() const { return right - left; }
    double height() const { return bottom - top; }
};
Extent extent_of(const Path& path);

}  // namespace stroke
