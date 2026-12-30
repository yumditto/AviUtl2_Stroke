// 線の色を表から引く計算。C++ (core のテスト) と HLSL (画素シェーダ) の両方で、このファイルをそのまま使う
// (書き方の決まりは stroke_expand.hlsl と同じ)
//
// 表には「初めからの合計」が整数で入っている。画素の幅の中の平均を、2 か所の差だけで正しく出せるので、
// 縞の境目も細かい繰り返しもギザギザにならない (docs/s2-width-color-trim.md)

// 色の置き方の設定
struct ColorLook {
    uint basis;    // COLOR_…
    float from;    // 画面の X・Y が基準のとき、0 になる座標 (px)
    float scale;   // 同じく、1px あたりの増え方
    float repeat;  // 繰り返しの回数 (ミラーのときは、行きと帰りを 1 回ずつ数えるので 2 倍になっている)
    float offset;  // ずらす量 (終点の方へ。表 1 回分 = 1)
    uint mirror;   // 1 = 1 回おきに逆向き
    uint cells;    // 表の段の数
    float glow;    // 明るさに掛ける値 (1 を超えてよい)
};

#define COLOR_ALONG 0u  // 線に沿う
#define COLOR_X 1u
#define COLOR_Y 2u

// 表の中の 1 か所。初めからここまでの合計 = turns × 全体の合計 + side × (cell の前までの合計 + part × cell の値)
struct RampSpot {
    uint turns;
    uint cell;
    float part;
    bool back;  // side が -1
};

STROKE_FN RampSpot ramp_spot(float u, ColorLook look) {
    const float turn = floor(u);
    float f = u - turn;
    RampSpot r;
    r.turns = uint(int(turn));
    r.back = look.mirror != 0u && (r.turns & 1u) != 0u;
    if (r.back) {
        f = 1.0f - f;
        r.turns += 1u;
    }
    const float x = f * float(look.cells);
    r.cell = min(uint(x), look.cells - 1u);
    r.part = x - float(r.cell);
    return r;
}

// 線の位置 at (0〜1) を中心に、幅 width の間 → 表の上での始まりと終わり。
// 線の端の外は数えない。幅は、表の 1 段より細くしない (段の間がなめらかにつながる)
STROKE_FN float2 ramp_range(float at, float width, ColorLook look) {
    const float repeat = max(look.repeat, 1.0f / float(look.cells));  // 0 なら、全体が 1 段の中 (同じ色)
    const float least = min(1.0f / (repeat * float(look.cells)), 1.0f);
    float a = clamp(at - width * 0.5f, 0.0f, 1.0f), b = clamp(at + width * 0.5f, 0.0f, 1.0f);
    if (b - a < least) {
        a = clamp((a + b - least) * 0.5f, 0.0f, 1.0f - least);
        b = a + least;
    }
    return float2(a * repeat - look.offset, b * repeat - look.offset);
}

// リニアの色 (1.0 まで)
struct Tint {
    float r, g, b;
};

STROKE_FN float srgb_from(float v) { return v <= 0.0031308f ? max(v, 0.0f) * 12.92f : 1.055f * pow(max(v, 1e-8f), 1.0f / 2.4f) - 0.055f; }
STROKE_FN float linear_from(float v) { return v <= 0.04045f ? max(v, 0.0f) / 12.92f : pow((max(v, 0.0f) + 0.055f) / 1.055f, 2.4f); }

// 色相を回す。turn = 1 で 1 周。彩度と明るさは HSL (「色相」の項目と同じ決まり)
STROKE_FN Tint turned_hue(Tint c, float turn) {
    const float r = srgb_from(c.r), g = srgb_from(c.g), b = srgb_from(c.b);
    const float hi = max(r, max(g, b)), lo = min(r, min(g, b)), d = hi - lo;
    Tint t = c;
    if (d > 1e-5f) {
        float h = hi == r ? (g - b) / d : (hi == g ? (b - r) / d + 2.0f : (r - g) / d + 4.0f);
        h = h / 6.0f + turn;
        h = (h - floor(h)) * 6.0f;
        // 赤・緑・青の山は、0・2・4 の所にある
        const float x = abs(h - 3.0f) - 1.0f, y = 2.0f - abs(h - 2.0f), z = 2.0f - abs(h - 4.0f);
        t.r = linear_from(lo + d * clamp(x, 0.0f, 1.0f));
        t.g = linear_from(lo + d * clamp(y, 0.0f, 1.0f));
        t.b = linear_from(lo + d * clamp(z, 0.0f, 1.0f));
    }
    return t;
}
