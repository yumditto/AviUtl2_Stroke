// 線を描く (docs/s1-renderer.md)。頂点バッファは使わず、部品の番号から三角形を作る
// 頂点シェーダは、平らな線の vsmain と、立体の線の vsspace。vscover と pscover は、立体の線の、画素ごとの奥行き
//
// 深度には「コピーの番号 + 濃さ」を入れ、大きいものだけ通す。同じコピーの中では、中身は先に描いた 1 枚だけが残り、
// 縁の帯は中身の外にだけ出るので、角の内側・自分との交差・半透明でも濃くならない。
// コピーどうしは番号が違うので、ふつうに重なって透ける。同じ形のコピーは 1 回でまとめて描き (instance)、
// 形が違うコピーは、点に番号を付けて 1 つの並びにしておく (Node::copy)。
// 縁の帯は、画素の中の点 (MSAA) ごとに濃さを調べて平均する。点の数 (8) の段より細かい、なめらかな縁になる。
// 色は、線の上の位置 (または画面の X・Y) から表を引く。位置は画素ごとに計算する (docs/s2-width-color-trim.md)。
// 線に沿って色が変わるときは、丸いブラシを動かしたときに、その画素へ最後に触れた丸の位置を使う (stroke_touch.hlsl)
// 出力は乗算済みα・リニア。本体の画像の値へ直すのは stroke_resolve.hlsl

#define STROKE_FN
#define STROKE_PRECISE precise
#include "stroke_expand.hlsl"
#include "stroke_color.hlsl"
#define STROKE_NODES StructuredBuffer<Node>
#include "stroke_touch.hlsl"

cbuffer Draw : register(b0) {
    float2 origin;     // 描く範囲の左上から見た、オブジェクトの原点 (px)
    float2 tile_size;  // 描く範囲の大きさ (px)
    Look look;
    ColorLook color;
    uint4 ramp_total;  // 表の全体の合計
    uint samples;      // MSAA の点の数
    float opacity;
    uint first_copy;   // 0 番目の instance の、コピーの番号
    uint first_piece;  // 0 番目の頂点の、部品の番号
    float4 sample_at[8];  // 画素の真ん中から見た、点の場所 (px)
    DepthLook depth_look;  // 立体の線 (vsspace) だけで使う
    float base_w;          // 立体の線: Place::w から引いてある奥行き
    float front_w;         // vscover だけで使う。一番手前の奥行き
    float cover_band;      // vscover だけで使う。線のまわりの帯の幅の半分 (px)
    float cover_least;     // pscover だけで使う。cover_share() がこれより大きければ、その線の画素とみなす
    float soft_blur;       // 「やわらか」(stroke_soft.hlsl) だけで使う。ぼかし (0〜1)
    float soft_inner;      // 同じく、内部の濃さ (0〜1)
    uint trace;            // 1 = 色が線に沿って変わる (stroke_touch.hlsl)
    uint copy_step;        // instance が 1 つ進むと、コピーの番号がいくつ変わるか (1 か、-1 を表す 0xffffffff)
};

// 塗り (docs/s8-paint-marks-brush.md)。塗りが無ければ 0 のまま
cbuffer Paint : register(b1) {
    ColorLook paint_color;
    uint4 paint_total;     // 塗りの色の表の、全体の合計
    float4 paint_axis;     // 色の位置。w = 0: dot(xy, 場所) + z、w = 1: length(場所 - xy) * z
    float paint_opacity;
    uint paint_over_soft;  // 「やわらか」の線に塗りがある。濃さで変わる色と不透明度を、重ねる前に付ける (下の 4 つ)
    float line_opacity;
    float line_hue;
    float line_saturation;
    float line_light;
    float2 paint_unused;
};

struct Copy {
    float4 turn;        // 回転と拡大 (x' = turn.x * x + turn.y * y、y' = turn.z * x + turn.w * y)
    float2 move;
    float opacity;
    float width;        // 太さの倍率
    float scale;        // turn の拡大率
    float hue;          // 色相をずらす量 (1 = 1 周)
    float shift;        // 色の位置をずらす量 (ColorLook::offset に足す)
    uint jumps;         // JUMP_… (stroke_color.hlsl)
};

StructuredBuffer<Node> nodes : register(t0);
StructuredBuffer<Piece> pieces : register(t1);
StructuredBuffer<Copy> copies : register(t2);
StructuredBuffer<uint4> ramp : register(t3);  // 色の表 (初めからの合計。stroke_color.hlsl)
StructuredBuffer<Place> places : register(t4);  // 立体の線: 点の写し方
StructuredBuffer<uint> ranks : register(t5);    // 立体の線: 部品の順位
StructuredBuffer<uint4> paint_ramp : register(t6);  // 塗りの色の表

#define VARY_SOFT 1u   // 縁があるので、濃さを調べる
#define VARY_PAINT 2u  // 塗り
#define VARY_MARK 4u   // 端の飾り

// 部品が面なら、その印
uint sheet_flags(Piece piece) { return (piece.kind & 255u) < PIECE_FILL ? 0u : (piece.kind & PIECE_PAINT) != 0u ? VARY_PAINT : VARY_MARK; }

struct Varying {
    float4 position : SV_Position;
    float strength : STRENGTH;              // 1px より細い所の薄さ
    float at : COLOR_AT;                    // 色の位置
    nointerpolation float2 limit : LIMIT;   // この部品の中での、色の位置の範囲
    nointerpolation float3 copy : COPY;     // コピーの不透明度・色相・色の位置
    float3 edge : EDGE;                     // 縁の帯・線の始まりの面・終わりの面の濃さ (0〜1 に切ってから掛ける)
    nointerpolation uint soft : SOFT;       // VARY_…
    float3 place : PLACE;                   // 平らな座標での場所と、部品の中での割合 (last_touch() の p・forward)
    nointerpolation uint3 trail : TRAIL;    // Trail::first・count と、Copy::jumps
    nointerpolation float2 size : SIZE;     // touch_radius() の size
};

// 点 first から番号を step ずつ進めて、count 個先までたどれる線の、Trail::first・count
uint3 trail_of(uint first, uint count, uint step, Copy copy) { return uint3(first, trace != 0u ? touch_count(nodes[first + count * step], count, copy.jumps) : 0u, copy.jumps); }

// touch_radius() の size
float2 touch_size(float width, float scale) { return width != 1.0 || scale != 1.0 ? float2(max(width, 1e-6), 0.5 / max(scale, 1e-6)) : float2(0.0, 0.0); }

struct VertexOut {
    Varying v;
    float2 inside : SV_ClipDistance0;
};

VertexOut vsmain(uint vertex : SV_VertexID, uint instance : SV_InstanceID) {
    Piece piece = pieces[vertex / 12u + first_piece];
    const CornerNodes at = corner_nodes(piece, vertex % 12u);
    Node a = nodes[at.a];
    Node b = nodes[at.b];
    const uint sheet = sheet_flags(piece);
    const uint number = first_copy + instance * copy_step + uint(a.copy);
    const Copy copy = copies[number];
    Look own = look;
    if (copy.width != 1.0 || copy.scale != 1.0) {
        if (sheet == 0u) {
            a = copied_node(a, copy.width, copy.scale);
            b = copied_node(b, copy.width, copy.scale);
            if (copy.width != 1.0) piece = copied_piece(piece, a, look.pen);
        }
        own.soft /= max(copy.scale, 1e-6);  // 帯の幅は、画面で同じにする
    }
    const Corner c = expand_piece(piece, a, b, vertex % 12u, own);

    VertexOut o;
    o.v.edge = float3(c.edge, 1.0, 1.0);
    o.inside = float2(1.0, 1.0);
    const bool hard = (piece.kind & PIECE_HARD_CLIP) != 0u;
    if (piece.clip_start != 0u) {
        const float d = inside_end(nodes[piece.clip_start - 1u], c.p, true);
        o.inside.x = hard ? d : d + own.soft;
        o.v.edge.y = hard ? 1.0 : 0.5 + d / (2.0 * own.soft);
    }
    if (piece.clip_end != 0u) {
        const float d = inside_end(nodes[piece.clip_end - 1u], c.p, false);
        o.inside.y = hard ? d : d + own.soft;
        o.v.edge.z = hard ? 1.0 : 0.5 + d / (2.0 * own.soft);
    }
    o.v.soft = ((piece.kind & PIECE_SOFT) != 0u || (!hard && (piece.clip_start | piece.clip_end) != 0u) ? VARY_SOFT : 0u) | sheet;

    const float strength = lerp(a.strength * a.fade, b.strength * b.fade, c.forward);
    o.v.strength = strength;
    o.v.copy = float3(copy.opacity, copy.hue, copy.shift);
    // 色の位置。画面の X・Y が基準なら、コピーを動かす前の場所で決める
    const float2 ends = color_at(piece, a, b);
    o.v.at = color.basis == COLOR_ALONG ? color_place(piece, a, b, c) : ((color.basis == COLOR_X ? c.p.x : c.p.y) - color.from) * color.scale;
    o.v.limit = color.basis == COLOR_ALONG && a.at_beyond == 0.0 ? float2(min(ends.x, ends.y), max(ends.x, ends.y)) : float2(0.0, 1.0);
    o.v.place = float3(c.p, c.forward);
    o.v.trail = trail_of(piece.node, trail_count(piece), 1u, copy);
    o.v.size = touch_size(copy.width, copy.scale);
    const float2 q = float2(copy.turn.x * c.p.x + copy.turn.y * c.p.y, copy.turn.z * c.p.x + copy.turn.w * c.p.y) + copy.move + origin;
    // 帯は、一番濃い所でも中身より必ず小さくする。同じ深さになると、下を通る線の帯の色が上の線に混ざる
    const float level = c.edge * strength * ((piece.kind & PIECE_SOFT) != 0u ? 250.0 : 254.0);
    const float depth = (float(number) + (sheet == VARY_PAINT ? 0.5 : level + 1.0) / 256.0) / 65536.0;  // 塗りは、同じコピーの線の下
    o.v.position = float4(q.x / tile_size.x * 2.0 - 1.0, 1.0 - q.y / tile_size.y * 2.0, depth, 1.0);
    if (copy.opacity < 0.0001) o.v.position = float4(0.0, 0.0, 0.0, 1.0);  // 見えないコピーは、1 点につぶして画素を塗らない
    return o;
}

// 立体の線 (docs/s6-3d.md)。遠近は GPU に任せる (position.w = カメラからの奥行き)
VertexOut vsspace(uint vertex : SV_VertexID) {
    const uint number = vertex / 12u + first_piece;
    const Piece piece = pieces[number];
    const CornerNodes at = corner_nodes(piece, vertex % 12u);
    const uint next = at.b;
    const Node a = nodes[at.a], b = nodes[next];
    const SpaceCorner c = expand_in_space(piece, a, b, places[at.a], places[next], base_w, vertex % 12u, look);
    const Copy copy = copies[uint(a.copy)];

    VertexOut o;
    o.v.edge = float3(c.edge, 1.0, 1.0);
    o.inside = float2(1.0, 1.0);
    const bool hard = (piece.kind & PIECE_HARD_CLIP) != 0u;
    if (piece.clip_start != 0u) {
        const float d = inside_end(nodes[piece.clip_start - 1u], c.p, true);
        o.inside.x = hard ? d : d + c.end_soft;
        o.v.edge.y = hard ? 1.0 : 0.5 + d / (2.0 * c.end_soft);
    }
    if (piece.clip_end != 0u) {
        const float d = inside_end(nodes[piece.clip_end - 1u], c.p, false);
        o.inside.y = hard ? d : d + c.end_soft;
        o.v.edge.z = hard ? 1.0 : 0.5 + d / (2.0 * c.end_soft);
    }
    const bool soft = (piece.kind & PIECE_SOFT) != 0u;
    o.v.soft = (soft || (!hard && (piece.clip_start | piece.clip_end) != 0u) ? VARY_SOFT : 0u) | sheet_flags(piece);
    const float strength = lerp(a.strength * a.fade, b.strength * b.fade, c.forward);
    o.v.strength = strength;
    o.v.copy = float3(copy.opacity, copy.hue, copy.shift);
    if (color.basis == COLOR_ALONG) {
        Corner flat_corner;
        flat_corner.p = c.p;
        flat_corner.edge = c.edge;
        flat_corner.forward = c.forward;
        const float2 ends = color_at(piece, a, b);
        o.v.at = color_place(piece, a, b, flat_corner);
        o.v.limit = a.at_beyond == 0.0 ? float2(min(ends.x, ends.y), max(ends.x, ends.y)) : float2(0.0, 1.0);
    } else {
        // 画面の X・Y・奥行きが基準。点での位置と、幅の中での変わり方 (コピーを動かす前の場所で決めてある)
        const uint from = c.forward > 0.5 ? next : at.a;
        const Place q = places[from];
        o.v.at = nodes[from].at_in + q.color_x * (c.p.x - nodes[from].x) + q.color_y * (c.p.y - nodes[from].y);
        o.v.limit = float2(0.0, 1.0);
    }
    o.v.place = float3(c.p, c.forward);
    o.v.trail = trail_of(piece.node, trail_count(piece), 1u, copy);
    o.v.size = float2(0.0, 0.0);
    const float deep = c.w + base_w;
    const float2 q = float2(c.x, c.y) + origin * deep;
    const float level = c.edge * strength * (soft ? 250.0 : 254.0);
    o.v.position = float4(q.x / tile_size.x * 2.0 - deep, deep - q.y / tile_size.y * 2.0, space_depth(depth_look, base_w, c.w, float(ranks[number]), level), deep);
    return o;
}

struct CoverVarying {
    linear noperspective centroid float4 position : SV_Position;  // centroid は、SV_DepthLessEqual を使うときの決まり
    noperspective float3 inside : INSIDE;  // 縁・線の始まりの面・終わりの面から、どれだけ内側か (px)
};
struct CoverOut {
    CoverVarying v;
    float2 inside : SV_ClipDistance0;
};

// 立体の線の、画素ごとの一番手前の奥行き (space_cover.hpp)。中身は本当の縁までを、帯は縁の両側を覆う
CoverOut vscover(uint vertex : SV_VertexID) {
    const uint number = vertex / 12u + first_piece;
    const Piece piece = pieces[number];
    const CornerNodes at = corner_nodes(piece, vertex % 12u);
    const uint next = at.b;
    const Node a = nodes[at.a], b = nodes[next];
    const bool band = (piece.kind & PIECE_SOFT) != 0u;
    Look own = look;
    own.soft = band ? cover_band : 0.0;
    const SpaceCorner c = expand_in_space(piece, a, b, places[at.a], places[next], base_w, vertex % 12u, own);
    CoverOut o;
    o.v.inside = float3(band ? (c.edge * 2.0 - 1.0) * cover_band : cover_band, cover_band, cover_band);
    o.inside = float2(1.0, 1.0);
    if ((piece.clip_start | piece.clip_end) != 0u) {
        const bool hard = (piece.kind & PIECE_HARD_CLIP) != 0u;
        const float one = max(edge_step(places[piece.node], base_w, float2(a.in_x, a.in_y)), 1e-6), room = hard ? 0.0 : cover_band * one;
        if (piece.clip_start != 0u) {
            const float d = inside_end(nodes[piece.clip_start - 1u], c.p, true);
            o.inside.x = d + room;
            o.v.inside.y = hard ? cover_band : d / one;
        }
        if (piece.clip_end != 0u) {
            const float d = inside_end(nodes[piece.clip_end - 1u], c.p, false);
            o.inside.y = d + room;
            o.v.inside.z = hard ? cover_band : d / one;
        }
    }
    const float deep = c.w + base_w;
    const float2 q = float2(c.x, c.y) + origin * deep;
    o.v.position = float4(q.x / tile_size.x * 2.0 - deep, deep - q.y / tile_size.y * 2.0, COVER_SHARE * front_w + 0.5 * deep, deep);
    const float strength = min(a.strength * a.fade, b.strength * b.fade) * copies[uint(a.copy)].opacity;
    if (strength < 1.0 / 512.0) o.v.position = float4(0.0, 0.0, 0.0, 1.0);  // 薄くて見えない所
    return o;
}

struct CoverPixel {
    float value : SV_Target0;
    float share : SV_Target1;
    float order : SV_DepthLessEqual;
};

CoverPixel pscover(CoverVarying v) {
    const float near_by = v.position.z - 0.5;
    CoverPixel o;
    o.share = cover_share(min(v.inside.x, min(v.inside.y, v.inside.z)));
    o.value = cover_value(near_by, o.share, cover_least);
    o.order = cover_order(o.value, near_by, o.share);
    return o;
}

// 表の中の 1 か所までの合計を、整数の部分と、段の中の端数に分けたもの
struct RampSum {
    uint4 whole;
    float4 rest;
};

RampSum ramp_sum(StructuredBuffer<uint4> table, uint4 total, ColorLook way, float u) {
    const RampSpot s = ramp_spot(u, way);
    const uint4 before = table[s.cell];
    const float4 cell = float4(table[s.cell + 1u] - before);
    RampSum r;
    r.whole = s.turns * total + (s.back ? 0u - before : before);
    r.rest = cell * (s.back ? -s.part : s.part);
    return r;
}

// 画素の幅の中の平均の色 (乗算済みα)。C++ の ramp_color() と同じ計算
float4 ramp_color(StructuredBuffer<uint4> table, uint4 total, ColorLook way, float at, float width, float shift) {
    const float2 range = ramp_range(at, width, way) - shift;
    const float wide = range.y - range.x, unit = 1.0 / (float(way.cells) * 524288.0);  // kRampOne
    if (wide >= 1.0) return float4(total) * unit;
    const RampSum a = ramp_sum(table, total, way, range.x), b = ramp_sum(table, total, way, range.y);
    // 端数の誤差で 0.9999999 になった不透明の色は、1.0 に戻す。半精度の画像へ切り捨てで書く GPU だと、0.9995 に下がってしまう
    return min((float4(b.whole - a.whole) + b.rest - a.rest) * (unit / wide * 1.000001), 1.0);
}

// 色相をずらす。c は乗算済みα、turn = 色相をずらす量
float4 turned_color(float4 c, float turn) {
    if (turn != 0.0 && c.a > 0.0) {
        Tint t;
        t.r = c.r / c.a;
        t.g = c.g / c.a;
        t.b = c.b / c.a;
        t = turned_hue(t, turn);
        c.rgb = float3(t.r, t.g, t.b) * c.a;
    }
    return c;
}

// 線の色 (乗算済みα)
float4 line_color(float at, float width, float turn, float shift) { return turned_color(ramp_color(ramp, ramp_total, color, at, width, shift), turn); }

// 塗りの色 (乗算済みα。塗りの不透明度も入れる)。p = 平らな座標での場所
float4 paint_at(float2 p, float turn) {
    const float at = paint_axis.w > 0.5 ? length(p - paint_axis.xy) * paint_axis.z : dot(paint_axis.xy, p) + paint_axis.z;
    return turned_color(ramp_color(paint_ramp, paint_total, paint_color, at, length(float2(ddx(at), ddy(at))), 0.0), turn) * paint_opacity;
}

// 線に沿って変わる色。dx・dy = 隣の画素との、平らな座標での差
float4 touch_color(Touch t, float2 dx, float2 dy, float3 copy, uint jumps) {
    const float wide = length(float2(dot(t.speed, dx), dot(t.speed, dy)));  // 画素の幅が、線の何 px に当たるか
    float4 c = line_color(t.at, wide * abs(t.slope), copy.y, copy.z);
    const float share = 0.5 - t.seam / max(wide, 1e-6);
    [branch] if (share > 0.0) c = lerp(c, line_color(t.other, 0.0, copy.y, copy.z), share);  // 閉じ目をまたぐ画素
    [branch] if ((jumps & (JUMP_FALLS_AT_SEAM | JUMP_FALLS_AT_TURN)) != 0u) {
        // 見えている部品の場所から、先へ一番近い、透ける方へ跳ぶ所。閉じ目の先は、1 を足した位置で考える
        const float one = max(max(length(dx), length(dy)) * abs(t.pace), 1e-6), from = t.from - one * 0.5, repeat = max(color.repeat, 1e-3), offset = color.offset + copy.z;
        const float to = t.at < t.from ? t.at + 1.0 : t.at;
        float jump = 9.0;
        if ((jumps & JUMP_FALLS_AT_TURN) != 0u) {
            jump = (floor(from * repeat - offset) + 1.0 + offset) / repeat;
            if (jump >= 1.0) jump = 1.0 + (floor(-offset) + 1.0 + offset) / repeat;
        }
        if ((jumps & JUMP_FALLS_AT_SEAM) != 0u) jump = min(jump, 1.0);
        [branch] if (jump < to + max(one, wide * abs(t.slope)) * 0.5) c = lerp(line_color((jump > 1.0 ? jump - 1.0 : jump) - 0.75 / (repeat * float(color.cells)), 0.0, copy.y, copy.z), c, saturate(0.5 + (t.from - jump) / one));
    }
    return c;
}

// 縁の帯の中で、この画素がどれだけ濃いか。画素の中の点ごとの濃さの平均
float edge_cover(Varying v) {
    float cover = 1.0;
    if ((v.soft & VARY_SOFT) != 0u) {
        const float3 dx = ddx(v.edge), dy = ddy(v.edge);
        float sum = 0.0, count = 0.0;
        for (uint i = 0u; i < samples; ++i) {
            // 帯の外の点は数えない (少しの余裕は、計算の誤差の分)
            const float3 e = v.edge + dx * sample_at[i].x + dy * sample_at[i].y;
            if (min(e.x, min(e.y, e.z)) < -0.01 || e.x > 1.01) continue;
            const float3 f = saturate(e);
            sum += f.x * f.y * f.z;
            count += 1.0;
        }
        cover = sum / max(count, 1.0);
    }
    return cover;
}

float4 psmain(Varying v) : SV_Target {
    const float2 dx = ddx(v.place.xy), dy = ddy(v.place.xy);
    const float wide = length(float2(ddx(v.at), ddy(v.at)));
    const bool painted = (v.soft & VARY_PAINT) != 0u;
    float4 c;
    [branch] if (painted) {
        c = paint_at(v.place.xy, v.copy.y);
    } else if (trace != 0u && (v.soft & VARY_MARK) == 0u) {
        const Trail trail = {v.trail.xy, 1u};
        c = touch_color(last_touch(nodes, trail, saturate(v.place.z), v.place.xy, v.size, max(length(dx), length(dy))), dx, dy, v.copy, v.trail.z);
    } else {
        c = line_color(clamp(v.at, v.limit.x, v.limit.y), wide, v.copy.y, v.copy.z);
    }
    const float cover = v.strength * edge_cover(v);
    float3 rgb = c.rgb * (painted ? 1.0 : color.glow);
    // 1.0 を超える明るさは、画素を少ししか覆わない所では抑える。そのまま薄めても 1.0 を超えたままで、
    // 画面では縁の段がはっきり見えてしまうため。平均の取り方は stroke_resolve.hlsl と同じ
    const float peak = max(rgb.r, max(rgb.g, rgb.b)) / max(c.a, 1e-6);
    if (peak > 1.0) rgb /= cover + (1.0 - cover) * peak;
    return float4(rgb, c.a) * (cover * (painted ? 1.0 : opacity) * v.copy.x);
}
