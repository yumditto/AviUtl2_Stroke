// 画像ブラシ (docs/s8-paint-marks-brush.md)。線の代わりに、画像を線に沿って曲げて貼る。塗りと端の飾りは stroke_mesh.hlsl と同じ
//
// 画像の部品 (PIECE_BRUSH) は、線に垂直な面で区切った四角形。頂点では、両側の面までの長さと、線の芯からの長さだけを決め、
// 画像のどこかは画素ごとに割って出す。こうすると、曲がりや太さの変わり目で、絵が折れない。
// 画像は、リニア・乗算済みα に直して、小さい絵 (ミップ) も作ってある (psimage)。線の色を掛けて使う

#include "stroke_mesh.hlsl"

Texture2D<float4> brush_image : register(t7);
SamplerState brush_sampler : register(s0);

#define VARY_BRUSH 8u  // 画像

struct BrushVarying {
    Varying v;
    float4 spot : SPOT;                   // BrushSpot
    nointerpolation float2 reel : REEL;   // 点 a と点 b が、画像の何枚目か
};
struct BrushOut {
    BrushVarying b;
    float2 inside : SV_ClipDistance0;
};

BrushOut vsbrush(uint vertex : SV_VertexID) {
    const VertexOut same = vsspace(vertex);
    BrushOut o;
    o.b.v = same.v;
    o.inside = same.inside;
    o.b.spot = float4(0.0, 1.0, 0.0, 1.0);
    o.b.reel = float2(0.0, 0.0);
    const Piece piece = pieces[vertex / 12u + first_piece];
    [branch] if ((piece.kind & 255u) == PIECE_BRUSH) {
        const Node a = nodes[piece.node], b = nodes[piece.next];
        const BrushSpot s = brush_spot(piece, a, b, vertex % 12u, same.v.place.xy);
        o.b.spot = float4(s.from, s.to, s.across, s.radius);
        o.b.reel = float2(a.slope_out, b.slope_in);
        o.b.v.soft = VARY_BRUSH;
        // 角の内側は、2 つの区間のどちらかだけが残るように、帯なしで切る。線の端は、帯でなめらかにする
        if ((piece.kind & BRUSH_HARD_START) != 0u) {
            o.inside.x = inside_end(nodes[piece.clip_start - 1u], same.v.place.xy, true);
            o.b.v.edge.y = 1.0;
        } else if (piece.clip_start != 0u) {
            o.b.v.soft |= VARY_SOFT;
        }
        if ((piece.kind & BRUSH_HARD_END) != 0u) {
            o.inside.y = inside_end(nodes[piece.clip_end - 1u], same.v.place.xy, false);
            o.b.v.edge.z = 1.0;
        } else if (piece.clip_end != 0u) {
            o.b.v.soft |= VARY_SOFT;
        }
        if (color.basis == COLOR_ALONG) {
            o.b.v.at = lerp(a.at_out, b.at_in, same.v.place.z);
            o.b.v.limit = float2(min(a.at_out, b.at_in), max(a.at_out, b.at_in));
        }
    }
    return o;
}

float4 psbrush(BrushVarying i) : SV_Target {
    const float between = i.spot.x + i.spot.y;
    const float u = lerp(i.reel.x, i.reel.y, i.spot.x / (abs(between) > 1e-6 ? between : 1e-6)), v = i.spot.z / max(i.spot.w, 1e-6);
    const float2 dx = float2(ddx(u), ddx(v) * 0.5), dy = float2(ddy(u), ddy(v) * 0.5);
    const float wide = length(float2(ddx(i.v.at), ddy(i.v.at)));
    const float one = max(2.0 * length(float2(dx.y, dy.y)), 1e-6);  // 幅の方向で、1px が v のいくつ分か
    float4 result = psmain(i.v);
    [branch] if ((i.v.soft & VARY_BRUSH) != 0u) {
        const float low = min(i.reel.x, i.reel.y), high = max(i.reel.x, i.reel.y);
        const float2 at = float2(clamp(u, low, high), 0.5 + 0.5 * clamp(v, -1.0, 1.0));
        float4 c = brush_image.SampleGrad(brush_sampler, at, dx, dy);
        c *= line_color(clamp(i.v.at, i.v.limit.x, i.v.limit.y), wide, i.v.copy.y, i.v.copy.z);
        float cover = i.v.strength * saturate(0.5 + (1.0 - abs(v)) / one) * edge_cover(i.v);
        float3 rgb = c.rgb * color.glow;
        const float peak = max(rgb.r, max(rgb.g, rgb.b)) / max(c.a, 1e-6);
        if (peak > 1.0) rgb /= cover + (1.0 - cover) * peak;  // stroke_mesh.hlsl の psmain と同じ
        result = float4(rgb, c.a) * (cover * opacity * i.v.copy.x);
    }
    return result;
}

// 本体の画像を、リニア・乗算済みα に直す。step が 2 以上なら、step × step 画素を平均して小さくする
Texture2D<float4> source : register(t8);
cbuffer Image : register(b2) {
    int2 image_size;
    int image_step;
    int image_unused;
};

float4 psimage(float4 position : SV_Position) : SV_Target {
    const int2 base = int2(position.xy) * image_step;
    float4 sum = 0.0;
    for (int y = 0; y < image_step; ++y) {
        for (int x = 0; x < image_step; ++x) {
            const float4 c = source.Load(int3(min(base + int2(x, y), image_size - 1), 0));
            if (c.a > 0.0) {
                const float3 v = max(c.rgb / c.a, 0.0);
                sum += float4((v <= 0.04045 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4)) * c.a, c.a);
            }
        }
    }
    return sum / float(image_step * image_step);
}
