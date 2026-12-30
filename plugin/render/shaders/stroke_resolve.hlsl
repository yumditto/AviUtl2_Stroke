// MSAA で描いた絵を、画素ごとに平均して本体の画像へ写す (docs/s1-renderer.md)
//
// 平均はリニア・乗算済みα で取り、最後に sRGB の曲線を掛ける (docs/PROJECT.md 5.5)。1.0 を超える明るさも同じ曲線のまま伸ばす。
// 1.0 を超える点は、明るさの分だけ軽く数える (docs/PROJECT.md 5.6)。ふつうに平均すると、線が半分しか無い画素も 1.0 を超え、
// 画面では縁がギザギザに見えるため。1.0 以下の色だけなら、ふつうの平均と同じ

Texture2DMS<float4> source : register(t0);

cbuffer Resolve : register(b0) {
    uint2 target_origin;  // このタイルの、本体の画像の中での左上 (px)
    uint samples;         // 1 画素の点の数
    uint scale;           // 縦横に何倍で描いたか (1 か 2)
};

float4 vsmain(uint id : SV_VertexID) : SV_Position {
    // 画面を覆う三角形 1 枚
    return float4((id & 1u) != 0u ? 3.0 : -1.0, (id & 2u) != 0u ? -3.0 : 1.0, 0.0, 1.0);
}

float3 encode(float3 v) {
    const float3 curve = 1.055 * pow(max(v, 1e-8), 1.0 / 2.4) - 0.055;
    return v <= 0.0031308 ? max(v, 0.0) * 12.92 : curve;
}

float4 psmain(float4 position : SV_Position) : SV_Target {
    const uint2 base = (uint2(position.xy) - target_origin) * scale;
    float4 sum = 0.0;
    float count = 0.0;
    for (uint y = 0u; y < scale; ++y) {
        for (uint x = 0u; x < scale; ++x) {
            for (uint i = 0u; i < samples; ++i) {
                const float4 c = source.Load(int2(base + uint2(x, y)), i);
                const float weight = 1.0 / max(max(c.r, max(c.g, c.b)) / max(c.a, 1e-6), 1.0);
                sum += float4(c.rgb * weight, c.a);
                count += weight;
            }
        }
    }
    if (sum.a <= 0.0) return float4(0.0, 0.0, 0.0, 0.0);
    sum = float4(sum.rgb / count, sum.a / float(samples * scale * scale));
    return float4(encode(sum.rgb / sum.a) * sum.a, sum.a);
}
