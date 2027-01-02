// MSAA で描いた絵を、画素ごとに平均して本体の画像へ写す (docs/s1-renderer.md)
//
// 平均はリニア・乗算済みα で取り、最後に sRGB の曲線を掛ける (docs/PROJECT.md 5.5)。1.0 を超える明るさも同じ曲線のまま伸ばす。
// 1.0 を超える点は、明るさの分だけ軽く数える (docs/PROJECT.md 5.6)。ふつうに平均すると、線が半分しか無い画素も 1.0 を超え、
// 画面では縁がギザギザに見えるため。1.0 以下の色だけなら、ふつうの平均と同じ

//
// 内蔵モーションブラーでは、時間をずらした絵を、リニア・乗算済みα のまま 1 枚に足していき (pssum・pssoftsum)、最後に曲線を掛ける (psblur・psblurmix)
//
// 「やわらか」(pssoft・pssoftmix) は、1 画素に 1 点の絵から写す。重なり終わった濃さから、薄い所と濃い所の色を変える (docs/s7-soft-deform.md)

#define STROKE_FN
#include "stroke_color.hlsl"
#include "soft_tint.hlsl"

Texture2DMS<float4> source : register(t0);
Texture2D<float4> image : register(t1);  // フィルタ効果の元の画像 (乗算済みα)
Texture2D<float4> soft_source : register(t2);
Texture2D<float4> summed : register(t4);  // 足し終わった絵。target_origin から始まる

cbuffer Resolve : register(b0) {
    int2 target_origin;  // source の左上が、本体の画像のどこか (px)
    uint samples;        // 1 画素の点の数
    uint scale;          // 縦横に何倍で描いたか (1 か 2)
    int2 image_place;    // 元の画像の左上が、本体の画像のどこか (px)
    int2 image_size;
    uint mode;           // 重ね方 (stroke_renderer.hpp の Blend)
    // ここから下は「やわらか」だけ
    float soft_opacity;     // 線全体の不透明度
    float thin_hue;         // 薄い所の色相をずらす量 (1 = 1 周)
    float thin_saturation;  // 薄い所をあざやかにする量 (0〜1)
    float dense_light;      // 濃い所を白く光らせる量 (0〜1)
    float share;  // 足すときに掛ける割合 (1 / 回数)
    float2 unused;
};

float4 vsmain(uint id : SV_VertexID) : SV_Position {
    // 画面を覆う三角形 1 枚
    return float4((id & 1u) != 0u ? 3.0 : -1.0, (id & 2u) != 0u ? -3.0 : 1.0, 0.0, 1.0);
}

float3 encode(float3 v) {
    const float3 curve = 1.055 * pow(max(v, 1e-8), 1.0 / 2.4) - 0.055;
    return v <= 0.0031308 ? max(v, 0.0) * 12.92 : curve;
}

// 本体の画像の画素 p での、線の色 (リニア。α は掛けていない) とα
float4 crisp_color(int2 p) {
    const int2 base = (p - target_origin) * int(scale);
    float4 sum = 0.0;
    float count = 0.0;
    for (uint y = 0u; y < scale; ++y) {
        for (uint x = 0u; x < scale; ++x) {
            for (uint i = 0u; i < samples; ++i) {
                const float4 c = source.Load(base + int2(x, y), i);
                const float weight = 1.0 / max(max(c.r, max(c.g, c.b)) / max(c.a, 1e-6), 1.0);
                sum += float4(c.rgb * weight, c.a);
                count += weight;
            }
        }
    }
    if (sum.a <= 0.0) return float4(0.0, 0.0, 0.0, 0.0);
    sum = float4(sum.rgb / count, sum.a / float(samples * scale * scale));
    return float4(sum.rgb / sum.a, min(sum.a, 1.0));  // 何百本も重なると、丸めで 1 を少し超えることがある
}

// 1 枚を分けて重ねるために、濃さは 1 より少し下で止めてある (soft_shape.hlsl の SOFT_DENSEST)
static const float kSoftFull = 1.0 / 0.9998;

float4 soft_color(int2 p) {
    const int2 base = (p - target_origin) * int(scale);
    float4 sum = 0.0;
    float count = 0.0;
    for (uint y = 0u; y < scale; ++y) {
        for (uint x = 0u; x < scale; ++x) {
            const float4 c = soft_source.Load(int3(base + int2(x, y), 0));
            const float weight = 1.0 / max(max(c.r, max(c.g, c.b)) / max(c.a, 1e-6), 1.0);
            sum += float4(c.rgb * weight, c.a);
            count += weight;
        }
    }
    if (sum.a <= 0.0) return float4(0.0, 0.0, 0.0, 0.0);
    const float dense = sum.a / float(scale * scale), alpha = min(dense * kSoftFull, 1.0);
    return float4(soft_tint(sum.rgb / (count * dense), alpha, thin_hue, thin_saturation, dense_light), alpha);
}

float4 summed_color(int2 p) {
    const float4 sum = summed.Load(int3(p - target_origin, 0));
    if (sum.a <= 0.0) return float4(0.0, 0.0, 0.0, 0.0);
    return float4(sum.rgb / sum.a, min(sum.a, 1.0));
}

// 本体の画像の画素 p での、線の色 (sRGB の曲線を掛けた、乗算済みα)。kind は、コンパイルのときに決まる
static const uint kCrisp = 0u;
static const uint kSoft = 1u;
static const uint kSummed = 2u;
float4 line_at(int2 p, uint kind) {
    const float4 c = kind == kSoft ? soft_color(p) : kind == kSummed ? summed_color(p) : crisp_color(p);
    return float4(encode(c.rgb) * c.a, c.a) * (kind == kSoft ? soft_opacity : 1.0);
}

float4 psmain(float4 position : SV_Position) : SV_Target { return line_at(int2(position.xy), kCrisp); }
float4 pssoft(float4 position : SV_Position) : SV_Target { return line_at(int2(position.xy), kSoft); }
float4 psblur(float4 position : SV_Position) : SV_Target { return line_at(int2(position.xy), kSummed); }

// 1 回分の絵を、足す絵 (summed) の同じ画素へ
float4 pssum(float4 position : SV_Position) : SV_Target {
    const float4 c = crisp_color(int2(position.xy) + target_origin);
    return float4(c.rgb * c.a, c.a) * share;
}
float4 pssoftsum(float4 position : SV_Position) : SV_Target {
    const float4 c = soft_color(int2(position.xy) + target_origin);
    return float4(c.rgb * c.a, c.a) * (share * soft_opacity);
}

// 手前から順に描く「やわらか」で、もう透けていない画素に、深度で印を付ける。その下に重ねても何も変わらないので、次からは塗らない (docs/s7-overlap.md)
void pscovered(float4 position : SV_Position) {
    if (soft_source.Load(int3(position.xy, 0)).a < 0.9995) discard;
}

float4 image_at(int2 p) {
    p -= image_place;
    return any(p < 0) || any(p >= image_size) ? float4(0.0, 0.0, 0.0, 0.0) : image.Load(int3(p, 0));
}

// 元の画像と重ねる (docs/s5-sources.md)
//
// 画像の縁の画素は、画像が一部だけを覆っている。ふつうの重ね方は、線がその画素を「むらなく」覆うと考えるので、線が画像に
// ちょうど沿うと、どちらも半分の画素の濃さが 0.5 + 0.5 x 0.5 = 0.75 になり、画像と線の間にすき間が見える。
// そこで、線がこの画素の、画像の外側と内側のどちらを覆っているかを、まわりの画素から見分ける。
// 外側と内側で線の濃さが同じなら、ふつうの重ね方と同じ式になる
static const uint kOver = 1u;
static const uint kUnder = 2u;

float4 mixed(int2 p, uint kind) {
    const float4 stroke = line_at(p, kind), base = image_at(p);
    if (stroke.a <= 0.0) discard;  // 元の画像がそのまま残る
    const float c = base.a;
    float outside = c > 0.0 ? 0.0 : stroke.a, inside = stroke.a - outside;
    [branch] if (c > 0.0 && c < 1.0) {
        // 画像の薄くなる方 (外側) と濃くなる方 (内側) の、線の濃さ。画像の濃さの差が大きい画素ほど重く見る。
        // 差が無ければ、この画素の濃さになる
        const float steady = 0.05;
        float most = stroke.a;
        float2 sum = stroke.a * steady, weight = steady;
        [loop] for (int i = 0; i < 9; ++i) {
            if (i == 4) continue;
            const int2 q = p + int2(i % 3 - 1, i / 3 - 1);
            const float a = line_at(q, kind).a, step = image_at(q).a - c;
            const float2 w = float2(max(-step, 0.0), max(step, 0.0));
            most = max(most, a);
            sum += a * w;
            weight += w;
        }
        const float2 share = sum / weight * float2(1.0 - c, c);
        // 線の分け前。どちらも、その側の広さより多くは覆えない
        outside = clamp(stroke.a * share.x / (share.x + share.y), stroke.a - c * most, (1.0 - c) * most);
        inside = max(stroke.a - outside, 0.0);
        outside = max(outside, share.x);  // 輪郭の場所がわずかにずれていても、すき間を残さない
    }
    const float3 color = stroke.rgb / stroke.a;
    if (mode == kUnder) return base + float4(color, 1.0) * outside;
    const float4 rest = c > 0.0 ? base * (1.0 - inside / c) : base;
    return rest + float4(color, 1.0) * (mode == kOver ? inside + outside : inside);
}

float4 psmix(float4 position : SV_Position) : SV_Target { return mixed(int2(position.xy), kCrisp); }
float4 pssoftmix(float4 position : SV_Position) : SV_Target { return mixed(int2(position.xy), kSoft); }
float4 psblurmix(float4 position : SV_Position) : SV_Target { return mixed(int2(position.xy), kSummed); }
