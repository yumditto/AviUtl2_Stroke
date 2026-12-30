// MSAA で描いた絵を、画素ごとに平均して本体の画像へ写す (docs/s1-renderer.md)
//
// 平均はリニア・乗算済みα で取り、最後に sRGB の曲線を掛ける (docs/PROJECT.md 5.5)。1.0 を超える明るさも同じ曲線のまま伸ばす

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
    for (uint y = 0u; y < scale; ++y) {
        for (uint x = 0u; x < scale; ++x) {
            for (uint i = 0u; i < samples; ++i) sum += source.Load(int2(base + uint2(x, y)), i);
        }
    }
    sum /= float(samples * scale * scale);
    if (sum.a <= 0.0) return float4(0.0, 0.0, 0.0, 0.0);
    return float4(encode(sum.rgb / sum.a) * sum.a, sum.a);
}
