// 描き方「やわらか」の計算 (docs/s7-soft-deform.md)。C++ (core のテスト) と HLSL の両方で、このファイルをそのまま使う
// (書き方の決まりは stroke_expand.hlsl と同じ。先に stroke_expand.hlsl を読んでおく)
//
// 折れ線の 1 区間が 1 つの部品 (PIECE_BODY)。まわりの画素で、芯からの距離から濃さを決め、線の初めから順に、ふつうに重ねていく。
// となりの区間と重なる所は「分け前」(share) で分け合う。分け前は、継ぎ目の点だけで決まる関数の差なので、全部の区間で足すとちょうど 1 になる。
// 濃さ d の 1 枚を分け前 w で描くときは 1 - (1 - d)^w にするので、分けて重ねても、1 枚で描いたのと同じ濃さになる

// PIECE_BODY の kind に付ける、点 a・点 b の側の形
#define SOFT_ROUND_A 0x0100u  // 点の先へ、丸く伸ばす (線の端と、とがった角)
#define SOFT_ROUND_B 0x0200u
#define SOFT_HARD_A 0x0400u   // となりの区間と、点の所の面できっぱり分ける (とがった角と、切った所)
#define SOFT_HARD_B 0x0800u   // どちらも無ければ、なめらかな継ぎ目
#define SOFT_CUT_A 0x1000u    // 立体の線で、となりの区間との間に、ほかの線が挟まる所。分け合う幅をもっと狭くする
#define SOFT_CUT_B 0x2000u
#define SOFT_VERTICES 6u

#define SOFT_EDGE 0.6f         // 縁をなめらかにする幅の半分 (描く画素で)
#define SOFT_SEAM 0.333f       // なめらかな継ぎ目で分け合う幅の半分 (太さの半分に対する割合)。区間が短い所では、SoftLine::fold まで
#define SOFT_CREASE 0.5f       // きっぱり分ける所で分け合う幅の半分 (SOFT_EDGE に対する割合)。0 だと、面のちょうど上の画素が、計算の誤差で抜けたり 2 度塗られたりする
#define SOFT_NARROW 0.03f      // SOFT_CUT_A・B の所で、SOFT_CREASE の代わり。分け合う所では、挟まったほかの線が透けて見えるので狭くする
#define SOFT_DENSEST 0.9998f   // 1 だと、分けて重ねられない。後で 1 に伸ばす

struct SoftLine {
    float2 a, b;            // 点の場所
    float2 along;           // a から b への向き (長さ 1)
    float2 turn_a, turn_b;  // 継ぎ目の面に垂直な向き
    float radius_a, radius_b;
    float edge_a, edge_b;   // 縁をなめらかにする幅の半分
    float fold_a, fold_b;   // とがった角で、2 つの区間が重なる所を分け合う範囲 (点からの距離)。その先は、ふつうに重ねる。
                            // なめらかな継ぎ目では、分け合う幅の半分の上限 (太い線の細かい曲線で、同じ画素を何十回も塗らないように)
    uint kind;
};

STROKE_FN float2 soft_unit(float2 v, float2 other) {
    const float n = sqrt(v.x * v.x + v.y * v.y);
    float2 r = other;
    if (n > 1e-5f) r = float2(v.x / n, v.y / n);
    return r;
}

// 点での向き。折り返す所では、2 つの区間が重なるので、線の右と左に分ける
STROKE_FN float2 soft_turn(Node n, bool leaving, uint kind, uint rounded, uint hard) {
    float2 t = leaving ? float2(n.out_x, n.out_y) : float2(n.in_x, n.in_y);
    if ((kind & rounded) != 0u && (kind & hard) != 0u) t = soft_unit(float2(n.in_x + n.out_x, n.in_y + n.out_y), float2(-n.in_y, n.in_x));
    return t;
}

// edge_a・edge_b は後で入れる
STROKE_FN SoftLine soft_line(Piece p, Node a, Node b) {
    SoftLine l;
    l.a = float2(a.x, a.y);
    l.b = float2(b.x, b.y);
    l.along = soft_unit(l.b - l.a, float2(a.out_x, a.out_y));
    l.turn_a = soft_turn(a, true, p.kind, SOFT_ROUND_A, SOFT_HARD_A);
    l.turn_b = soft_turn(b, false, p.kind, SOFT_ROUND_B, SOFT_HARD_B);
    l.radius_a = a.radius;
    l.radius_b = b.radius;
    l.edge_a = l.edge_b = 0.0f;
    l.fold_a = a.slope_in;  // 「やわらか」では、縁の傾きの代わりに入っている (mesh_builder.hpp の measure_folds())
    l.fold_b = b.slope_in;
    l.kind = p.kind;
    return l;
}

// 継ぎ目で分け合う幅の半分 (edge に対する割合)。0 = なめらかな継ぎ目
STROKE_FN float soft_crease(uint kind, uint hard, uint cut) {
    float crease = 0.0f;
    if ((kind & hard) != 0u) crease = SOFT_CREASE;
    if ((kind & cut) != 0u) crease = SOFT_NARROW;
    return crease;
}

// 区間の外へ、どこまで描くか。wide = その側の、縁までの幅
STROKE_FN float soft_reach(SoftLine l, float2 turn, float wide, float edge, bool rounded, float crease, float fold) {
    const float cosine = max(l.along.x * turn.x + l.along.y * turn.y, 0.3f), sine = sqrt(max(1.0f - cosine * cosine, 0.0f));
    float reach = wide;
    if (!rounded) reach = ((crease > 0.0f ? edge * crease : min(wide * SOFT_SEAM, fold)) + wide * sine) / cosine;
    return reach;
}

struct SoftCorner {
    float2 p;
    bool ahead;  // 点 b の側
};

// 区間を覆う台形の頂点 (三角形 2 枚)。corner = 0〜5
STROKE_FN SoftCorner soft_corner(SoftLine l, uint corner) {
    const bool ahead = corner == 1u || corner == 2u || corner == 4u, left = corner == 2u || corner == 4u || corner == 5u;
    const bool round_a = (l.kind & SOFT_ROUND_A) != 0u, round_b = (l.kind & SOFT_ROUND_B) != 0u;
    const float dx = l.b.x - l.a.x, dy = l.b.y - l.a.y, size = sqrt(dx * dx + dy * dy);
    const float most = max(l.radius_a, l.radius_b) * 1.5f, slope = size > 1e-4f ? (l.radius_b - l.radius_a) / size : 0.0f;
    const float grow = min(1.0f + abs(slope), 1.5f);
    const float back = soft_reach(l, l.turn_a, min(l.radius_a * grow, most) + l.edge_a, l.edge_a, round_a, soft_crease(l.kind, SOFT_HARD_A, SOFT_CUT_A), l.fold_a);
    const float front = soft_reach(l, l.turn_b, min(l.radius_b * grow, most) + l.edge_b, l.edge_b, round_b, soft_crease(l.kind, SOFT_HARD_B, SOFT_CUT_B), l.fold_b);
    // 太さがまっすぐ変わっていくものとして延ばす。soft_spot() の太さより細くならないようにする
    const float least = min(l.radius_a, l.radius_b) * 0.5f;
    float wide_a = max(l.radius_a - slope * back, round_a ? l.radius_a : least), wide_b = max(l.radius_b + slope * front, round_b ? l.radius_b : least);
    if (max(wide_a, wide_b) > most) wide_a = wide_b = most;
    const float wide = ((ahead ? wide_b + l.edge_b : wide_a + l.edge_a) * 1.001f + 1e-3f) * (left ? -1.0f : 1.0f), out_by = ahead ? front : -back;
    SoftCorner c;
    c.ahead = ahead;
    c.p = float2((ahead ? l.b.x : l.a.x) + l.along.x * out_by - l.along.y * wide, (ahead ? l.b.y : l.a.y) + l.along.y * out_by + l.along.x * wide);
    return c;
}

STROKE_FN float soft_step(float x) {
    const float t = clamp(x, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// 継ぎ目の点を通り過ぎた割合 (0〜1)。前の区間と次の区間で、同じ値になる。q = 点から見た場所、wide = 点での、縁までの幅
STROKE_FN float soft_past(float2 q, float2 turn, float wide, float edge, float crease, float fold) {
    const float u = q.x * turn.x + q.y * turn.y, v = (q.y * turn.x - q.x * turn.y) / wide;
    const float seam = crease > 0.0f ? edge * crease : min(wide * SOFT_SEAM, fold) * sqrt(clamp(1.0f - v * v, 1e-4f, 1.0f));
    const float w = clamp(u / seam, -1.0f, 1.0f), w2 = w * w;
    return 0.5f + w * (15.0f - w2 * (10.0f - 3.0f * w2)) / 16.0f;
}

struct SoftSpot {
    float density;  // 芯の濃さを 1 としたときの濃さ
    float share;    // 分け前
    float cover;    // 線の幅が、画素を覆う割合
    float forward;  // 0 = 点 a、1 = 点 b
    float beyond;   // forward と同じ。ただし、なめらかな継ぎ目では、0〜1 の外へ延ばす (色が、となりの区間と同じ変わり方になるように)
    float past_a, past_b;  // 線の端の先へ出た長さ (点 a の側は負)
};

STROKE_FN SoftSpot soft_spot(SoftLine l, float2 p, float blur) {
    const float2 qa = p - l.a, qb = p - l.b;
    const float ua = qa.x * l.along.x + qa.y * l.along.y, ub = qb.x * l.along.x + qb.y * l.along.y;
    const bool round_a = (l.kind & SOFT_ROUND_A) != 0u, hard_a = (l.kind & SOFT_HARD_A) != 0u;
    const bool round_b = (l.kind & SOFT_ROUND_B) != 0u, hard_b = (l.kind & SOFT_HARD_B) != 0u;
    const float at = ua / max(ua - ub, 1e-6f);
    SoftSpot s;
    s.forward = clamp(at, 0.0f, 1.0f);
    s.beyond = clamp(at, round_a || hard_a ? 0.0f : -2.0f, round_b || hard_b ? 1.0f : 3.0f);
    float radius = clamp(l.radius_a + (l.radius_b - l.radius_a) * at, min(l.radius_a, l.radius_b) * 0.5f, max(l.radius_a, l.radius_b) * 1.5f);
    float away = abs(qa.y * l.along.x - qa.x * l.along.y);
    if (round_a && ua < 0.0f) {
        away = sqrt(qa.x * qa.x + qa.y * qa.y);
        radius = l.radius_a;
    } else if (round_b && ub > 0.0f) {
        away = sqrt(qb.x * qb.x + qb.y * qb.y);
        radius = l.radius_b;
    }
    const float edge = l.edge_a + (l.edge_b - l.edge_a) * s.forward, inside = radius + edge - away;
    s.density = soft_step(inside / min(radius * blur + 2.0f * edge, radius + edge));
    s.cover = clamp(inside / (2.0f * edge), 0.0f, 1.0f);
    s.past_a = round_a && !hard_a ? min(ua, 0.0f) : 0.0f;
    s.past_b = round_b && !hard_b ? max(ub, 0.0f) : 0.0f;
    float from = round_a && !hard_a ? 1.0f : soft_past(qa, l.turn_a, l.radius_a + l.edge_a, l.edge_a, soft_crease(l.kind, SOFT_HARD_A, SOFT_CUT_A), l.fold_a);
    float to = round_b && !hard_b ? 0.0f : soft_past(qb, l.turn_b, l.radius_b + l.edge_b, l.edge_b, soft_crease(l.kind, SOFT_HARD_B, SOFT_CUT_B), l.fold_b);
    if (round_a && hard_a && ua > 0.0f && qa.x * qa.x + qa.y * qa.y > l.fold_a * l.fold_a) from = 1.0f;
    if (round_b && hard_b && ub < 0.0f && qb.x * qb.x + qb.y * qb.y > l.fold_b * l.fold_b) to = 0.0f;
    s.share = clamp(from - to, 0.0f, 1.0f);
    return s;
}

// 芯の濃さ center (0〜1) のときの、この画素の濃さ
STROKE_FN float soft_alpha(SoftSpot s, float center) { return 1.0f - pow(1.0f - min(center * s.density, SOFT_DENSEST), s.share); }
