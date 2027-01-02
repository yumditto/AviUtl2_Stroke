// 「部品」を三角形に広げる計算。C++ (core のテストと、描く範囲の計算) と HLSL (頂点シェーダ) の両方で、このファイルをそのまま使う。
// 形を直すときはここだけを直せばよく、GPU の無い Linux のテストで、GPU と同じ形を確かめられる (docs/s1-renderer.md)
//
// 両方で通る書き方だけを使う: float2・uint・ふつうの関数。.xy などの並べ替え・テンプレート・標準ライブラリは使わない。
// 関数の頭には STROKE_FN、少しの違いも困る値には STROKE_PRECISE を付ける (隣どうしの頂点が 1 ビットも違わないように)

// 折れ線の点 (64 バイト)。太さの半分は 0.5px 以上にしてあり、細い線は strength で薄くする
struct Node {
    float x, y, z;
    float at_in;                // 色の位置 (0〜1)。入る側
    float in_x, in_y;           // 入る向き (長さ 1)
    float out_x, out_y;         // 出る向き
    float radius;               // 太さの半分 (px)
    float strength;             // 濃さ (0〜1)
    float slope_in, slope_out;  // 長さ 1px あたりの radius の増え方。ペン「丸」の縁の向きに使う
    float at_out;               // 色の位置。出る側 (閉じ目でだけ、入る側と違う)
    float at_beyond;            // 線の端の、丸や四角の中での、色の位置の増え方 (1px あたり)
    float fade;                 // 濃さに掛ける値
    float copy;                 // コピーの番号 (コピーごとに形が違うとき。同じ形を並べるときは 0)
    // 色が線に沿って変わるとき (stroke_touch.hlsl) は、z = 線の初めからの長さ
    // 「やわらか」(soft_shape.hlsl) では、いつも z = 線の初めからの長さ、slope_in = 継ぎ目で分け合う幅の上限 (fold)。
    // とがった角では、slope_in・slope_out = 角の手前と先の、まっすぐな所の長さ、at_beyond = その先で重なりを許し始める長さ
};

// 部品 (32 バイト)。1 つが三角形 4 枚まで。形は kind と、どの点の何番目かだけで決まる
struct Piece {
    uint kind;                  // 下から 8 ビットずつ、PIECE_…・始まりの向き・終わりの向き (REF_…)・PIECE_SOFT など
    uint node;                  // 点の番号
    uint next;                  // PIECE_BODY: 次の点の番号。ほかは、色のために線をたどってよい、最後の点の番号 (stroke_touch.hlsl)
    float sweep;                // PIECE_ARC: 回る角度 (ラジアン。符号つき)。PIECE_SQUARE: 0 なら切り落とし
    uint first, count;          // PIECE_ARC: 何番目の刻みから・全部でいくつか。PIECE_BODY: count = 線をたどってよい点の数
    uint clip_start, clip_end;  // 線の始まり・終わりの面で切るとき、その点の番号 + 1 (0 = 切らない)
    // 「やわらか」では、clip_start・clip_end = 近くのとがった角 (手前の角・閉じ目の角) の点の番号 + 1。0 = 無い。
    // その角の向こうの線は、そこから番号の小さい方へ first 個・count 個の区間。sweep = 点 next から番号の小さい方へ、線をたどってよい点の数
};

#define PIECE_BODY 0u    // 点から次の点まで
#define PIECE_ARC 1u     // 点を中心にした扇形 (丸い角・丸い端)
#define PIECE_MITER 2u   // とがった角。限界を超えたら、斜めに落とすか、先だけを切る
#define PIECE_BEVEL 3u   // 斜めに落とした角
#define PIECE_SQUARE 4u  // 四角い端。切り落としの端 (縁の帯の分だけ伸ばし、端の面で消す) にも使う
// 面 (docs/s8-paint-marks-brush.md)。点の向き in・out は、面の縁に沿う向き (面は、その左)
#define PIECE_FILL 5u    // 面の三角形 1 枚。角は、点 node・next・first
#define PIECE_RIM 6u     // 面の縁の帯。点 node から next まで。いつも PIECE_SOFT が付いている
#define PIECE_BLOT 7u    // 「やわらか」の飾り。点 node と next が、覆う四角形の、向かい合う角。縁は、点 first から count 個の線分 (x・y から in_x・in_y まで)
// 画像ブラシ。点 node から next までの、線に垂直な 2 つの面に挟まれた所。点の slope_in・slope_out = 画像の何枚目か (入る側と出る側)、
// z = 縁までの長さの倍率 (とがった角の先でだけ 1 より大きい)
#define PIECE_BRUSH 8u
#define BRUSH_RIGHT 0x0200u       // 進む向きの右半分だけ (角のすき間を埋める)
#define BRUSH_LEFT 0x0400u        // 左半分だけ
#define BRUSH_HARD_START 0x0800u  // clip_start の面で、帯なしで切る (角の内側)
#define BRUSH_HARD_END 0x1000u    // clip_end の面で
#define PIECE_PAINT 0x0100u  // PIECE_FILL・PIECE_RIM に付ける。塗りの色を使い、同じコピーの線の下に描く

// 縁の帯。部品の縁に沿って、濃さが 1 → 0 に変わる細い帯を足す (docs/s1-renderer.md)。中身と帯は別の部品にする
#define PIECE_SOFT 0x01000000u    // 帯 (無ければ中身)
#define PIECE_SECOND 0x02000000u  // 帯の後ろ半分 (扇の外側の 2〜4 番目)
#define PIECE_HARD_CLIP 0x04000000u  // 端の面で、帯なしで切る (四角い端で、はみ出した所を除く)

// 「くっきり」の部品の点 node から、線の先へたどってよい点の数 (stroke_touch.hlsl)。閉じた線では、閉じ目の先へ少し続いている
STROKE_FN uint trail_count(Piece p) { return (p.kind & 255u) == PIECE_BODY ? p.count : (p.kind & 255u) >= PIECE_FILL ? 0u : p.next - p.node; }

// 部品の corner 番目 (0〜11) の頂点を作る点。x = 点 a、y = 点 b
struct CornerNodes {
    uint a, b;
};
STROKE_FN CornerNodes corner_nodes(Piece p, uint corner) {
    const uint kind = p.kind & 255u;
    CornerNodes n;
    n.a = p.node;
    if (kind == PIECE_FILL && corner == 1u) n.a = p.next;
    if (kind == PIECE_FILL && corner == 2u) n.a = p.first;
    if (kind == PIECE_RIM && (corner == 2u || corner == 4u || corner == 5u)) n.a = p.next;
    n.b = kind == PIECE_BODY || kind == PIECE_BRUSH ? p.next : n.a;
    return n;
}

// 点から縁へ向かう向きの選び方
#define REF_OUT 1u      // 出る向きを使う (無ければ入る向き)
#define REF_MINUS 2u    // 進む向きに対して左の縁 (無ければ右)
#define REF_NORMAL 4u   // ペンに関係なく、線に垂直な向き

#define PEN_ROUND 0u  // 円を動かした形
#define PEN_FLAT 1u   // 線に垂直な幅

// 進む向き t の線の、縁へ向かう向き (長さ 1)。side = 1 (右) か -1 (左)
STROKE_FN float2 edge_direction(float2 t, float slope, float side, uint pen) {
    // ペン「丸」は、太さが変わる所で円に接する点が前後へずれる。変わり方が急 (1 以上) なら、大きい円が小さい円を飲み込む
    STROKE_PRECISE float tilt = pen == PEN_ROUND ? clamp(slope, -1.0f, 1.0f) : 0.0f;
    STROKE_PRECISE float across = sqrt(max(1.0f - tilt * tilt, 0.0f)) * side;
    STROKE_PRECISE float2 d = float2(-t.y * across - t.x * tilt, t.x * across - t.y * tilt);
    return d;
}

STROKE_FN float2 node_direction(Node n, uint ref, uint pen) {
    const bool leaving = (ref & REF_OUT) != 0u;
    const float2 t = leaving ? float2(n.out_x, n.out_y) : float2(n.in_x, n.in_y);
    const float slope = (ref & REF_NORMAL) != 0u ? 0.0f : (leaving ? n.slope_out : n.slope_in);
    return edge_direction(t, slope, (ref & REF_MINUS) != 0u ? -1.0f : 1.0f, pen);
}

// コピーの太さの倍率と拡大率に合わせた点。1px より細くなる所は、画面で 1px の太さのまま薄くする
STROKE_FN Node copied_node(Node n, float width, float scale) {
    const float before = n.radius, shown = n.radius * n.strength * width * scale;
    n.radius = max(shown, 0.5f) / max(scale, 1e-6f);
    n.strength = min(shown * 2.0f, 1.0f);
    const float k = n.radius / before;
    n.slope_in = n.slope_in * k;
    n.slope_out = n.slope_out * k;
    return n;
}

// 太さを変えたコピーの扇形。縁へ向かう向きが変わった分だけ、回る角度を直す
STROKE_FN Piece copied_piece(Piece p, Node a, uint pen) {
    if ((p.kind & 255u) == PIECE_ARC) {
        const float2 d = node_direction(a, (p.kind >> 8u) & 255u, pen), e = node_direction(a, (p.kind >> 16u) & 255u, pen);
        const float turn = atan2(d.x * e.y - d.y * e.x, d.x * e.x + d.y * e.y) - p.sweep;
        p.sweep = p.sweep + turn - 6.28318530718f * floor(turn / 6.28318530718f + 0.5f);
    }
    return p;
}

// 点から direction へ radius 離れた所
STROKE_FN float2 along_edge(Node n, float2 direction, float radius) {
    STROKE_PRECISE float2 p = float2(n.x + direction.x * radius, n.y + direction.y * radius);
    return p;
}

STROKE_FN float2 rotated(float2 v, float angle) {
    const float c = cos(angle), s = sin(angle);
    return float2(v.x * c - v.y * s, v.x * s + v.y * c);
}

// 縁の線に垂直な向き。ペン「丸」では縁へ向かう向きと同じ。「平」では、太さが変わる分だけ傾く
STROKE_FN float2 edge_normal(Node n, uint ref, uint pen) {
    const bool leaving = (ref & REF_OUT) != 0u;
    const float slope = leaving ? n.slope_out : n.slope_in;
    const float tilt = pen == PEN_ROUND ? slope : slope / sqrt(1.0f + slope * slope);
    return edge_direction(leaving ? float2(n.out_x, n.out_y) : float2(n.in_x, n.in_y), tilt, (ref & REF_MINUS) != 0u ? -1.0f : 1.0f, PEN_ROUND);
}

// とがった角の先の、点から見た場所。2 つの縁の線が交わる所
STROKE_FN float2 miter_tip(Node n, uint from, uint to, uint pen, float radius) {
    const float2 a = edge_normal(n, from, pen), b = edge_normal(n, to, pen);
    const float2 da = node_direction(n, from, pen), db = node_direction(n, to, pen);
    // 点から縁の線までの距離
    const float ha = (a.x * da.x + a.y * da.y) * radius, hb = (b.x * db.x + b.y * db.y) * radius;
    const float cosine = a.x * b.x + a.y * b.y, sine = a.x * b.y - a.y * b.x;
    const float t = abs(sine) > 1e-6f ? (hb - ha * cosine) / sine : 0.0f;
    return float2(a.x * ha - a.y * t, a.y * ha + a.x * t);
}

// 線の見た目の設定
struct Look {
    uint pen;           // PEN_…
    uint clip_miter;    // 1 = 限界を超えた角の先だけを切る。0 = 斜めに落とした角にする
    float miter_limit;  // 太さの半分に対する、角の先までの距離の上限
    float soft;         // 縁の帯の幅の半分 (px)
};

// とがった角の、縁から先へ向かう線の上の点。限界を超えたら、点から limit だけ離れた所まで
STROKE_FN float2 miter_corner(Node n, uint from, uint to, uint near_edge, Look look, float radius) {
    // 限界を超えるかどうかは、帯の内と外で同じになるように、線の縁で決める
    const float2 line_tip = miter_tip(n, from, to, look.pen, n.radius);
    const bool over = sqrt(line_tip.x * line_tip.x + line_tip.y * line_tip.y) > look.miter_limit * n.radius;
    const float2 tip = miter_tip(n, from, to, look.pen, radius);
    const float2 d = node_direction(n, near_edge, look.pen);
    const float2 edge = float2(d.x * radius, d.y * radius);
    const float reach = sqrt(tip.x * tip.x + tip.y * tip.y), limit = look.miter_limit * n.radius + radius - n.radius;
    const float near_side = (edge.x * tip.x + edge.y * tip.y) / max(reach, 1e-6f);
    float k = 1.0f;
    if (over) k = look.clip_miter != 0u ? clamp((limit - near_side) / max(reach - near_side, 1e-6f), 0.0f, 1.0f) : 0.0f;
    return float2(n.x + edge.x + (tip.x - edge.x) * k, n.y + edge.y + (tip.y - edge.y) * k);
}

// 部品の外側の線の、at 番目 (0〜4) の点。offset = 縁から外へずらす量 (px)
STROKE_FN float2 outline_point(Piece p, Node a, Node b, uint at, Look look, float offset) {
    const uint kind = p.kind & 255u, from = (p.kind >> 8u) & 255u, to = (p.kind >> 16u) & 255u;
    const float radius = a.radius + offset;
    float2 result = float2(b.x, b.y);
    if (kind == PIECE_BODY) {
        // 右の縁 → 次の点 → 左の縁
        if (at == 0u) {
            result = along_edge(a, node_direction(a, REF_OUT, look.pen), radius);
        } else if (at == 1u) {
            result = along_edge(b, node_direction(b, 0u, look.pen), b.radius + offset);
        } else if (at == 3u) {
            result = along_edge(b, node_direction(b, REF_MINUS, look.pen), b.radius + offset);
        } else if (at == 4u) {
            result = along_edge(a, node_direction(a, REF_OUT | REF_MINUS, look.pen), radius);
        }
    } else if (kind == PIECE_ARC) {
        const uint index = min(p.first + at, p.count);
        if (index == p.count) {
            result = along_edge(a, node_direction(a, to, look.pen), radius);
        } else if (index == 0u) {
            result = along_edge(a, node_direction(a, from, look.pen), radius);
        } else {
            result = along_edge(a, rotated(node_direction(a, from, look.pen), p.sweep * (float(index) / float(p.count))), radius);
        }
    } else if (kind == PIECE_SQUARE) {
        // 向きは端の右と左。端の外へ向かう向きは、縁の向きを回して出す
        const float2 r = node_direction(a, from, look.pen), l = node_direction(a, to, look.pen);
        const float ahead = (at == 1u || at == 2u) ? (p.sweep > 0.0f ? radius : look.soft) : 0.0f;
        result = along_edge(a, at <= 1u ? r : l, radius) + float2((r.y - l.y) * 0.5f, (l.x - r.x) * 0.5f) * ahead;
    } else {
        // 角。始まりの縁 → 先 → 終わりの縁
        if (at == 0u) {
            result = along_edge(a, node_direction(a, from, look.pen), radius);
        } else if (at >= 3u || kind == PIECE_BEVEL) {
            result = along_edge(a, node_direction(a, to, look.pen), radius);
        } else {
            result = miter_corner(a, from, to, at == 1u ? from : to, look, radius);
        }
    }
    return result;
}

struct Corner {
    float2 p;       // 場所
    float edge;     // 縁の濃さ (1 = 中、0 = 帯の外側)
    float forward;  // 1 = 次の点 (Piece::next) の側にある
};

// 部品 p の corner 番目 (0〜11) の頂点が、外側の線のどこか
struct CornerPlace {
    uint at;       // outline_point() の番号
    float side;    // 帯の内側の縁なら -1、外側の縁なら 1
    bool center;   // 点 a そのもの
};

STROKE_FN CornerPlace corner_place(Piece p, uint corner) {
    CornerPlace c;
    if ((p.kind & PIECE_SOFT) == 0u) {
        // 中身: a の点を中心にした扇 (三角形 4 枚)。帯の分だけ細くする
        c.center = corner % 3u == 0u;
        c.at = c.center ? 0u : corner / 3u + max(corner % 3u, 1u) - 1u;
        c.side = -1.0f;
    } else {
        // 帯: 外側の線に沿った四角形 2 枚。本体は右の縁と左の縁、ほかは順番に
        const uint quad = corner / 6u, k = corner % 6u;
        const bool outer = k == 1u || k == 2u || k == 4u, ahead = k == 2u || k == 4u || k == 5u;
        c.center = false;
        c.at = ((p.kind & 255u) == PIECE_BODY ? quad * 3u : quad + ((p.kind & PIECE_SECOND) != 0u ? 2u : 0u)) + (ahead ? 1u : 0u);
        c.side = outer ? 1.0f : -1.0f;
    }
    return c;
}

// 面の縁の点を、外へ 1px ずらすときの動き。とがった先では、遠くへ行きすぎないようにする
STROKE_FN float2 rim_step(Node n) {
    const float x = n.in_y + n.out_y, y = -n.in_x - n.out_x, k = 1.0f / max(1.0f + n.in_x * n.out_x + n.in_y * n.out_y, 0.25f);
    return float2(x * k, y * k);
}
// 面の部品の頂点が、縁の外側 (1) か内側 (-1) か
STROKE_FN float rim_side(Piece p, uint corner) { return (p.kind & 255u) == PIECE_RIM && (corner == 1u || corner == 2u || corner == 4u) ? 1.0f : -1.0f; }

// 部品 p の corner 番目 (0〜11) の頂点。使わない三角形は 1 点につぶれる。a・b = corner_nodes() の点
STROKE_FN Corner expand_piece(Piece p, Node a, Node b, uint corner, Look look) {
    Corner c;
    if ((p.kind & 255u) >= PIECE_FILL) {
        const float side = rim_side(p, corner);
        c.p = along_edge(a, rim_step(a), side * look.soft);
        c.edge = side > 0.0f ? 0.0f : 1.0f;
        c.forward = 0.0f;
    } else {
        const CornerPlace q = corner_place(p, corner);
        c.p = float2(a.x, a.y);
        if (!q.center) c.p = outline_point(p, a, b, q.at, look, q.side * look.soft);
        c.edge = (p.kind & PIECE_SOFT) != 0u && q.side > 0.0f ? 0.0f : 1.0f;
        c.forward = (p.kind & 255u) == PIECE_BODY && q.at >= 1u && q.at <= 3u ? 1.0f : 0.0f;
    }
    return c;
}

// 部品の色の位置。x = 点 a の側、y = 点 b の側 (角と端は、どちらも a の位置)
STROKE_FN float2 color_at(Piece p, Node a, Node b) {
    const bool body = (p.kind & 255u) == PIECE_BODY;
    return float2(body ? a.at_out : a.at_in, body ? b.at_in : a.at_in);
}

// 頂点の色の位置。端の丸や四角の中では、線の向きに沿って変わる
STROKE_FN float color_place(Piece p, Node a, Node b, Corner c) {
    const float2 ends = color_at(p, a, b);
    float at = ends.x + (ends.y - ends.x) * c.forward;
    if ((p.kind & 255u) != PIECE_BODY) at = at + a.at_beyond * ((c.p.x - a.x) * a.in_x + (c.p.y - a.y) * a.in_y);
    return at;
}

// 端の面からどれだけ内側か (負なら外側で、描かない)。端が丸くないのに、ペン「丸」の縁が端の先へ出るときに使う
STROKE_FN float inside_end(Node end, float2 p, bool is_start) {
    const float d = is_start ? (p.x - end.x) * end.out_x + (p.y - end.y) * end.out_y
                             : (end.x - p.x) * end.in_x + (end.y - p.y) * end.in_y;
    return d;
}

// ---- 立体の線 (docs/s6-3d.md) ----
// 部品の形は、点ごとの平らな座標 (Node の x・y) で作り、そこから画面へは、点ごとの写し方で運ぶ。
// 写し方は「画面の px × 奥行き」と「奥行き」で持つので、遠近のある面・帯の上でも、まっすぐな縁はまっすぐのまま、色もゆがまない

// 点の写し方 (48 バイト)。w = カメラからの奥行きから、基準の奥行き (base) を引いたもの
struct Place {
    float x, y, w;           // 点の場所 (画面の px × 奥行き)
    float ux, uy, uw;        // 平らな座標の x が 1 増えたときの変わり方
    float vx, vy, vw;        // y が 1 増えたとき
    float color_x, color_y;  // 色の位置の変わり方 (画面の X・Y・奥行きが基準のとき)
    float unused;
};

struct SpaceCorner {
    float x, y, w;       // 画面の px × 奥行き、奥行き - base
    float2 p;            // 平らな座標での場所
    float edge, forward; // Corner と同じ
    float end_soft;      // 端の面の帯の幅の半分 (平らな座標で)
};

// 平らな座標で v だけ離れた縁を、画面で縁に垂直に 1px 動かすのに要る、v の倍率
STROKE_FN float edge_step(Place q, float base, float2 v) {
    const float w = q.w + base, x = q.x / w, y = q.y / w;
    const float2 du = float2((q.ux - x * q.uw) / w, (q.uy - y * q.uw) / w), dv = float2((q.vx - x * q.vw) / w, (q.vy - y * q.vw) / w);
    const float2 along = float2(dv.x * v.x - du.x * v.y, dv.y * v.x - du.y * v.y);  // 縁の向き
    const float area = abs(du.x * dv.y - du.y * dv.x) * (v.x * v.x + v.y * v.y);
    return sqrt(along.x * along.x + along.y * along.y) / max(area, 1e-9f);
}

// 面の部品の頂点
STROKE_FN SpaceCorner sheet_in_space(Piece p, Node a, Place pa, float base, uint corner, Look look) {
    const float side = rim_side(p, corner);
    // 縁に垂直に 1px 動く量は、前後の縁の向きで決める。角では rim_step() が、その分だけ長い
    const float step = look.soft != 0.0f ? (edge_step(pa, base, float2(a.in_y, -a.in_x)) + edge_step(pa, base, float2(a.out_y, -a.out_x))) * 0.5f : 0.0f;
    const float2 v = rim_step(a) * (step * look.soft * side);
    SpaceCorner c;
    c.p = float2(a.x, a.y) + v;
    c.edge = side > 0.0f ? 0.0f : 1.0f;
    c.forward = 0.0f;
    c.end_soft = 0.0f;
    c.x = pa.x + pa.ux * v.x + pa.vx * v.y;
    c.y = pa.y + pa.uy * v.x + pa.vy * v.y;
    c.w = pa.w + pa.uw * v.x + pa.vw * v.y;
    return c;
}

// 画像ブラシの部品の、corner 番目 (0〜11) の頂点。右半分と左半分の、四角形 2 枚ずつ
struct BrushCorner {
    bool ahead;  // 点 b の側
    float side;  // 1 = 右の縁、-1 = 左の縁、0 = 線の芯
};
STROKE_FN BrushCorner brush_corner(Piece p, uint corner) {
    const uint k = corner % 6u;
    BrushCorner c;
    c.ahead = k == 2u || k == 4u || k == 5u;
    c.side = k == 1u || k == 2u || k == 4u ? (corner < 6u ? 1.0f : -1.0f) : 0.0f;
    if ((p.kind & (corner < 6u ? BRUSH_LEFT : BRUSH_RIGHT)) != 0u) {  // 使わない方は、1 点につぶす
        c.ahead = false;
        c.side = 0.0f;
    }
    return c;
}

STROKE_FN SpaceCorner brush_in_space(Piece p, Node a, Node b, Place pa, Place pb, float base, uint corner, Look look) {
    const BrushCorner q = brush_corner(p, corner);
    Node n = a;
    Place place = pa;
    float2 way = float2(a.out_x, a.out_y);
    if (q.ahead) {
        n = b;
        place = pb;
        way = float2(b.in_x, b.in_y);
    }
    const float2 right = float2(-way.y * q.side, way.x * q.side);
    // 縁の外へ、画面で 1px 以上広げておく。縁のなめらかさは、画素ごとに決める
    const float margin = look.soft > 0.0f ? max(look.soft, 1.0f) * edge_step(place, base, right) : 0.0f;
    const float reach = (n.radius + margin) * n.z;
    const float dx = right.x * reach, dy = right.y * reach;
    SpaceCorner c;
    c.p = float2(n.x + dx, n.y + dy);
    c.edge = 1.0f;
    c.forward = q.ahead ? 1.0f : 0.0f;
    c.end_soft = look.soft != 0.0f ? look.soft * edge_step(pa, base, float2(a.in_x, a.in_y)) : 0.0f;
    c.x = place.x + place.ux * dx + place.vx * dy;
    c.y = place.y + place.uy * dx + place.vy * dy;
    c.w = place.w + place.uw * dx + place.vw * dy;
    return c;
}

// 画像のどこか。割合 (0 = 点 a の面、1 = 点 b の面) は from / (from + to)、幅の中の位置 (-1〜1) は across / radius。
// どれも平らな座標でまっすぐに変わるので、曲がった所や太さの変わる所でも、画素ごとに割れば正しい位置になる
struct BrushSpot {
    float from, to;
    float across, radius;
};
STROKE_FN BrushSpot brush_spot(Piece p, Node a, Node b, uint corner, float2 at) {
    const BrushCorner q = brush_corner(p, corner);
    BrushSpot s;
    s.from = (at.x - a.x) * a.out_x + (at.y - a.y) * a.out_y;
    s.to = (b.x - at.x) * b.in_x + (b.y - at.y) * b.in_y;
    // とがった角の先は、手前と先の区間を、そのまま延ばしたもの
    if (b.z > 1.0f) s.to = a.radius * sqrt(b.z * b.z - 1.0f) - s.from;
    if (a.z > 1.0f) s.from = b.radius * sqrt(a.z * a.z - 1.0f) - s.to;
    const float dx = q.ahead ? at.x - b.x : at.x - a.x, dy = q.ahead ? at.y - b.y : at.y - a.y, z = q.ahead ? b.z : a.z;
    s.across = q.side * sqrt(dx * dx + dy * dy) / max(z, 1.0f);
    s.radius = q.ahead ? b.radius : a.radius;
    return s;
}

// 線の部品の頂点
STROKE_FN SpaceCorner line_in_space(Piece p, Node a, Node b, Place pa, Place pb, float base, uint corner, Look look) {
    const CornerPlace q = corner_place(p, corner);
    SpaceCorner c;
    c.edge = (p.kind & PIECE_SOFT) != 0u && q.side > 0.0f ? 0.0f : 1.0f;
    const bool forward = (p.kind & 255u) == PIECE_BODY && q.at >= 1u && q.at <= 3u;
    c.forward = forward ? 1.0f : 0.0f;
    c.end_soft = look.soft != 0.0f ? look.soft * edge_step(pa, base, float2(a.in_x, a.in_y)) : 0.0f;
    STROKE_PRECISE float2 at = float2(a.x, a.y);
    if (!q.center) {
        // 縁から外へずらす量は、画面で同じ幅になるように、点ごと・向きごとに決める
        Look own = look;
        own.soft = c.end_soft;
        at = outline_point(p, a, b, q.at, own, 0.0f);
        if (look.soft * q.side != 0.0f) {
            const float2 one = outline_point(p, a, b, q.at, own, 1.0f), v = one - at;
            float k = 0.0f;
            if (v.x * v.x + v.y * v.y > 1e-6f) {
                if (forward) k = edge_step(pb, base, v);
                else k = edge_step(pa, base, v);
            }
            at = at + v * (k * look.soft * q.side);
        }
    }
    c.p = at;
    STROKE_PRECISE float x = pa.x, y = pa.y, w = pa.w;
    if (forward) {
        const float dx = at.x - b.x, dy = at.y - b.y;
        x = pb.x + pb.ux * dx + pb.vx * dy;
        y = pb.y + pb.uy * dx + pb.vy * dy;
        w = pb.w + pb.uw * dx + pb.vw * dy;
    } else {
        const float dx = at.x - a.x, dy = at.y - a.y;
        x = pa.x + pa.ux * dx + pa.vx * dy;
        y = pa.y + pa.uy * dx + pa.vy * dy;
        w = pa.w + pa.uw * dx + pa.vw * dy;
    }
    c.x = x;
    c.y = y;
    c.w = w;
    return c;
}

// a・b = corner_nodes() の点、pa・pb = その写し方
STROKE_FN SpaceCorner expand_in_space(Piece p, Node a, Node b, Place pa, Place pb, float base, uint corner, Look look) {
    SpaceCorner c;  // 関数の途中で返すと、fxc が「値の入らない道がある」と止まる
    if ((p.kind & 255u) == PIECE_BRUSH) c = brush_in_space(p, a, b, pa, pb, base, corner, look);
    else if ((p.kind & 255u) >= PIECE_FILL) c = sheet_in_space(p, a, pa, base, corner, look);
    else c = line_in_space(p, a, b, pa, pb, base, corner, look);
    return c;
}

// 深度の決め方。大きいものが残る
struct DepthLook {
    uint mode;      // DEPTH_…
    float far_w;    // 一番奥の奥行き - base
    float scale;    // 手前ほど大きくする量
    float step;     // 順位 1 つ分
};
#define DEPTH_NEAREST 0u  // 手前のもの (0.5〜1)。同じ奥行きなら、順位の大きいもの
#define DEPTH_DENSEST 1u  // 濃いもの (0〜0.5)。中身の外にだけ出る縁の帯と、1px より細い所
#define DEPTH_RANKED 2u   // 順位の大きいもの。同じ順位の中では、濃いもの

// 頂点の深度 × 奥行き。深度は画面の上でまっすぐに変わるので、面どうしが交わる線も正しく出る。
// w = 奥行き - base、level = 濃さ (0〜254)
STROKE_FN float space_depth(DepthLook look, float base, float w, float rank, float level) {
    const float deep = w + base;
    float z = 0.5f * deep + 0.5f * (look.scale * (look.far_w - w) + rank * look.step * deep);
    if (look.mode == DEPTH_DENSEST) z = (level + 1.0f) / 512.0f * deep;
    if (look.mode == DEPTH_RANKED) z = (rank + (level + 1.0f) / 256.0f) * look.step * deep;
    return z;
}

// 奥行きの絵 (本体に渡す板を作るため。space_cover.hpp) の、画素の真ん中での値。1 / 奥行き に比例し、手前ほど大きい (0〜0.495)。
// front = 線の一番手前の奥行き
#define COVER_SHARE 0.495f
// 画素の真ん中が、線の縁からどれだけ内側か (px) を、0〜1 で持つ値。-0.5px で 0、1px で 1
STROKE_FN float cover_share(float inside) { return clamp((0.5f + inside) / 1.5f, 0.0f, 1.0f); }
// 奥行きの絵に入れる値。share が least より大きければ 0.5 を足し、少しにじむだけの所は、ほかの線に譲る
STROKE_FN float cover_value(float near_by, float share, float least) { return share > least ? near_by + 0.5f : near_by; }
// どれを残すか (大きいもの)。同じ面の中では、縁を残す
STROKE_FN float cover_order(float value, float near_by, float share) { return value - near_by * (0.002f * share); }
