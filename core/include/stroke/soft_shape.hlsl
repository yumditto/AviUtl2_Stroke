// 描き方「やわらか」の計算 (docs/s7-soft-deform.md)。C++ (core のテスト) と HLSL の両方で、このファイルをそのまま使う
// (書き方の決まりは stroke_expand.hlsl と同じ。先に stroke_expand.hlsl を読んでおく)
//
// 折れ線の 1 区間が 1 つの部品 (PIECE_BODY)。まわりの画素で、芯からの距離から濃さを決め、線の初めから順に、ふつうに重ねていく。
// となりの区間と重なる所は「分け前」(share) で分け合う。分け前は、継ぎ目の点だけで決まる関数の差なので、全部の区間で足すとちょうど 1 になる。
// 濃さ d の 1 枚を分け前 w で描くときは 1 - (1 - d)^w にするので、分けて重ねても、1 枚で描いたのと同じ濃さになる
//
// とがった角では分け合わない。どちらの区間も丸い端として描き、角の先の区間は、手前の線 (soft_strand) だけの濃さから、
// 自分も入れた濃さ (soft_both) になるまで、足りない分だけを塗る。どの値も場所に対して切れ目なく変わるので、角のすぐ先で線が終わっても、曲がっても、筋が出ない

// PIECE_BODY の kind に付ける、点 a・点 b の側の形
#define SOFT_ROUND_A 0x0100u  // 点の先へ、丸く伸ばす (線の端と、とがった角)
#define SOFT_ROUND_B 0x0200u
#define SOFT_HARD_A 0x0400u   // SOFT_ROUND と一緒なら、とがった角。1 つだけなら、切った所 (となりの区間と、点の所の面できっぱり分ける)
#define SOFT_HARD_B 0x0800u   // どちらも無ければ、なめらかな継ぎ目
#define SOFT_CUT_A 0x1000u    // 立体の線で、となりの区間との間に、ほかの線が挟まる所。分け合う幅をもっと狭くする
#define SOFT_CUT_B 0x2000u
#define SOFT_VERTICES 6u

#define SOFT_EDGE 0.6f         // 縁をなめらかにする幅の半分 (描く画素で)
#define SOFT_SEAM 0.333f       // なめらかな継ぎ目で分け合う幅の半分 (太さの半分に対する割合)。区間が短い所では、SoftLine::fold まで
#define SOFT_CREASE 0.5f       // きっぱり分ける所で分け合う幅の半分 (SOFT_EDGE に対する割合)。0 だと、面のちょうど上の画素が、計算の誤差で抜けたり 2 度塗られたりする
#define SOFT_NARROW 0.03f      // SOFT_CUT_A・B の所で、SOFT_CREASE の代わり。分け合う所では、挟まったほかの線が透けて見えるので狭くする
#define SOFT_KEEP 0.4f         // とがった角から離れた所で、ふつうに重ね始める場所 (Node::at_beyond に対する割合)
#define SOFT_DENSEST 0.9998f   // 1 だと、分けて重ねられない。後で 1 に伸ばす

struct SoftLine {
    float2 a, b;            // 点の場所
    float2 along;           // a から b への向き (長さ 1)
    float2 turn_a, turn_b;  // 継ぎ目の面に垂直な向き
    float radius_a, radius_b;
    float edge_a, edge_b;   // 縁をなめらかにする幅の半分
    float fold_a, fold_b;   // なめらかな継ぎ目で、分け合う幅の半分の上限 (太い線の細かい曲線で、同じ画素を何十回も塗らないように)
    float from, to;         // 点 a と点 b の、線の初めからの長さ
    uint kind;
};

STROKE_FN float2 soft_unit(float2 v, float2 other) {
    const float n = sqrt(v.x * v.x + v.y * v.y);
    float2 r = other;
    if (n > 1e-5f) r = float2(v.x / n, v.y / n);
    return r;
}

// edge_a・edge_b は後で入れる
STROKE_FN SoftLine soft_line(Piece p, Node a, Node b) {
    SoftLine l;
    l.a = float2(a.x, a.y);
    l.b = float2(b.x, b.y);
    l.along = soft_unit(l.b - l.a, float2(a.out_x, a.out_y));
    l.turn_a = float2(a.out_x, a.out_y);
    l.turn_b = float2(b.in_x, b.in_y);
    l.radius_a = a.radius;
    l.radius_b = b.radius;
    l.edge_a = l.edge_b = 0.0f;
    l.fold_a = a.slope_in;  // 「やわらか」では、縁の傾きの代わりに入っている (mesh_builder.hpp の measure_folds())
    l.fold_b = b.slope_in;
    l.from = a.z;
    l.to = b.z;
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
    float2 way;     // 画素から、線の一番近い所への向き (長さ 1)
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
    const float side = qa.y * l.along.x - qa.x * l.along.y;
    float away = abs(side);
    s.way = float2(l.along.y * side, l.along.x * -side);
    if (round_a && ua < 0.0f) {
        away = sqrt(qa.x * qa.x + qa.y * qa.y);
        radius = l.radius_a;
        s.way = qa * -1.0f;
    } else if (round_b && ub > 0.0f) {
        away = sqrt(qb.x * qb.x + qb.y * qb.y);
        radius = l.radius_b;
        s.way = qb * -1.0f;
    }
    s.way = s.way * (1.0f / max(away, 1e-6f));
    const float edge = l.edge_a + (l.edge_b - l.edge_a) * s.forward, inside = radius + edge - away;
    s.density = soft_step(inside / min(radius * blur + 2.0f * edge, radius + edge));
    s.cover = clamp(inside / (2.0f * edge), 0.0f, 1.0f);
    s.past_a = round_a && !hard_a ? min(ua, 0.0f) : 0.0f;
    s.past_b = round_b && !hard_b ? max(ub, 0.0f) : 0.0f;
    const float from = round_a ? 1.0f : soft_past(qa, l.turn_a, l.radius_a + l.edge_a, l.edge_a, soft_crease(l.kind, SOFT_HARD_A, SOFT_CUT_A), l.fold_a);
    const float to = round_b ? 0.0f : soft_past(qb, l.turn_b, l.radius_b + l.edge_b, l.edge_b, soft_crease(l.kind, SOFT_HARD_B, SOFT_CUT_B), l.fold_b);
    s.share = clamp(from - to, 0.0f, 1.0f);
    return s;
}

// とがった角から、この画素に一番近い所までの長さのうち、まっすぐな所を過ぎた分
STROKE_FN float soft_gone(SoftLine l, SoftSpot s, Node corner) { return max(abs(l.from + (l.to - l.from) * s.forward - corner.z) - corner.slope_out, 0.0f); }

// とがった角の近くで、画素に届いている線の 1 本。塗っている区間か、手前の線の 1 区間
struct SoftStrand {
    float density;   // 芯の濃さを 1 としたときの濃さ
    float strength;  // その場所の、芯の濃さ
    float keep;      // 1 = ひと続きの線として溶け合う、0 = 別の線として、ふつうに重ねる
    float2 way;      // SoftSpot::way
};

// 手前の線の 1 区間 (a〜b)。gone = 塗っている区間の soft_gone()、edge = 縁をなめらかにする幅の半分。角から線に沿って遠く離れるほど、keep を 0 に近づける
STROKE_FN SoftStrand soft_strand(Node corner, Node a, Node b, float2 p, float gone, float edge, float blur) {
    const float qx = p.x - a.x, qy = p.y - a.y, wx = b.x - a.x, wy = b.y - a.y, size = wx * wx + wy * wy;
    const float t = size > 1e-10f ? clamp((qx * wx + qy * wy) / size, 0.0f, 1.0f) : 0.0f;
    const float dx = wx * t - qx, dy = wy * t - qy, away = sqrt(dx * dx + dy * dy), radius = a.radius + (b.radius - a.radius) * t, inside = radius + edge - away;
    const float apart = (gone + max(abs(a.z + (b.z - a.z) * t - corner.z) - corner.slope_in, 0.0f)) / max(corner.at_beyond, 1e-3f);
    SoftStrand o;
    o.density = soft_step(inside / min(radius * blur + 2.0f * edge, radius + edge));
    o.strength = a.strength * a.fade + (b.strength * b.fade - a.strength * a.fade) * t;
    o.keep = 1.0f - soft_step((apart - SOFT_KEEP) / (1.0f - SOFT_KEEP));
    o.way = float2(dx, dy) * (1.0f / max(away, 1e-6f));
    return o;
}

STROKE_FN float soft_alone(SoftStrand x) { return x.keep * x.density * x.strength; }

// 2 本が届いている所の濃さ。x と y を入れ替えても同じ。
// 画素から見て 2 本が同じ側にあるとき (角の外側・線の端・重なって戻る線) は、濃い方。両側から挟むとき (角の内側) は、ふつうに重ねた濃さ。
// その間は、向きの違いでなめらかに移る。濃い方だけを使うと、角の内側で 2 本が入れ替わる所に、折れ目の筋が見える
STROKE_FN float soft_both(SoftStrand x, SoftStrand y) {
    const float u = -log(1.0f - min(x.density, SOFT_DENSEST)), v = -log(1.0f - min(y.density, SOFT_DENSEST)), high = max(u, v), low = min(u, v);
    const float open = 0.5f - 0.5f * (x.way.x * y.way.x + x.way.y * y.way.y);  // 0 = 同じ側、1 = 両側
    float deep = high;
    if (open > 1e-3f && low > high * 1e-4f) deep = high * pow(1.0f + pow(low / high, 1.0f / open), open);
    const float both = (1.0f - exp(-deep)) * (x.strength * u + y.strength * v) / max(u + v, 1e-6f);
    return x.keep * y.keep * both + x.keep * (1.0f - y.keep) * x.density * x.strength + y.keep * (1.0f - x.keep) * y.density * y.strength;
}

// 芯の濃さ center (0〜1) のときの、この画素の濃さ。before = 手前の線だけの濃さ、after = この区間も入れた濃さ (どちらも、芯を 1 とする)
STROKE_FN float soft_alpha(float share, float center, float before, float after) {
    return 1.0f - pow(min((1.0f - min(center * after, SOFT_DENSEST)) / (1.0f - min(center * before, SOFT_DENSEST)), 1.0f), share);
}
