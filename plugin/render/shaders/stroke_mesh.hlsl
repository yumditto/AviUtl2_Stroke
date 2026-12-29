// 線を描く (docs/s1-renderer.md)。頂点バッファは使わず、部品の番号から三角形を作る
//
// 深度には「コピーの番号 + 濃さ」を入れ、大きいものだけ通す。同じコピーの中では、中身は先に描いた 1 枚だけが残り、
// 縁の帯は中身の外にだけ出るので、角の内側・自分との交差・半透明でも濃くならない。
// コピーどうしは番号が違うので、ふつうに重なって透ける。
// 縁の帯は、画素の中の点 (MSAA) ごとに濃さを調べて平均する。点の数 (8) の段より細かい、なめらかな縁になる。
// 出力は乗算済みα・リニア。本体の画像の値へ直すのは stroke_resolve.hlsl

#define STROKE_FN
#define STROKE_PRECISE precise
#include "stroke_expand.hlsl"

cbuffer Draw : register(b0) {
    float4 color;      // rgb = リニアの色、a = 不透明度
    float2 origin;     // 描く範囲の左上から見た、オブジェクトの原点 (px)
    float2 tile_size;  // 描く範囲の大きさ (px)
    Look look;
    uint samples;      // MSAA の点の数
    uint3 unused;
    float4 sample_at[8];  // 画素の真ん中から見た、点の場所 (px)
};

struct Copy {
    float4 turn;        // 回転と拡大 (x' = turn.x * x + turn.y * y、y' = turn.z * x + turn.w * y)
    float2 move;
    float opacity;
    float unused;
};

StructuredBuffer<Node> nodes : register(t0);
StructuredBuffer<Piece> pieces : register(t1);
StructuredBuffer<Copy> copies : register(t2);

struct Varying {
    float4 position : SV_Position;
    float strength : STRENGTH;
    float3 edge : EDGE;                     // 縁の帯・線の始まりの面・終わりの面の濃さ (0〜1 に切ってから掛ける)
    nointerpolation uint soft : SOFT;       // 0 = 中だけなので、濃さを調べなくてよい
};

struct VertexOut {
    Varying v;
    float2 inside : SV_ClipDistance0;
};

VertexOut vsmain(uint vertex : SV_VertexID, uint instance : SV_InstanceID) {
    const Piece piece = pieces[vertex / 12u];
    const Node a = nodes[piece.node];
    const Node b = nodes[(piece.kind & 255u) == PIECE_BODY ? piece.next : piece.node];
    const Corner c = expand_piece(piece, a, b, vertex % 12u, look);

    VertexOut o;
    o.v.edge = float3(c.edge, 1.0, 1.0);
    o.inside = float2(1.0, 1.0);
    const bool hard = (piece.kind & PIECE_HARD_CLIP) != 0u;
    if (piece.clip_start != 0u) {
        const float d = inside_end(nodes[piece.clip_start - 1u], c.p, true);
        o.inside.x = hard ? d : d + look.soft;
        o.v.edge.y = hard ? 1.0 : 0.5 + d / (2.0 * look.soft);
    }
    if (piece.clip_end != 0u) {
        const float d = inside_end(nodes[piece.clip_end - 1u], c.p, false);
        o.inside.y = hard ? d : d + look.soft;
        o.v.edge.z = hard ? 1.0 : 0.5 + d / (2.0 * look.soft);
    }
    o.v.soft = (piece.kind & PIECE_SOFT) != 0u || (!hard && (piece.clip_start | piece.clip_end) != 0u) ? 1u : 0u;

    const Copy copy = copies[instance];
    const float strength = lerp(a.strength, b.strength, c.forward);
    o.v.strength = strength * copy.opacity;
    const float2 q = float2(copy.turn.x * c.p.x + copy.turn.y * c.p.y, copy.turn.z * c.p.x + copy.turn.w * c.p.y) + copy.move + origin;
    const float depth = (float(instance) + (c.edge * strength * 254.0 + 1.0) / 256.0) / 65536.0;
    o.v.position = float4(q.x / tile_size.x * 2.0 - 1.0, 1.0 - q.y / tile_size.y * 2.0, depth, 1.0);
    return o;
}

float4 psmain(Varying v) : SV_Target {
    float a = color.a * v.strength;
    if (v.soft != 0u) {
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
        a *= sum / max(count, 1.0);
    }
    return float4(color.rgb * a, a);
}
