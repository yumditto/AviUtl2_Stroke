#pragma once
// 描く範囲 (キャンバス): オブジェクトの原点を基準に、どこからどこまでを画像にするか (docs/s0-foundation.md)
namespace stroke {

struct Bounds {
    float left = 0, top = 0, right = 0, bottom = 0;
};

// 左上の座標と大きさ。どれも整数で、大きさは偶数。中心も整数になるので、拡大・回転が無ければ画素がずれない
struct Canvas {
    int left = 0, top = 0;
    int width = 2, height = 2;
    bool cropped = false;  // 上限を超えたので切った

    int center_x() const { return left + width / 2; }
    int center_y() const { return top + height / 2; }
};

// 太さ radius の丸いペンで (x0, y0)〜(x1, y1) を引いたときの範囲
Bounds segment_bounds(float x0, float y0, float x1, float y1, float radius);

// 範囲が入るキャンバス。margin は縁のにじみの分。1 辺が max_size を超えるときは、原点を中心にした max_size の範囲で切る
Canvas fit_canvas(const Bounds& bounds, float margin, int max_size);

// 原点が必ず真ん中に来るキャンバス (線の無い側にも同じだけ広がる)
Canvas fit_canvas_centered(const Bounds& bounds, float margin, int max_size);

}  // namespace stroke
