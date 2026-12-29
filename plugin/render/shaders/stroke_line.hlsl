// まっすぐな線を 1 本描く (S0)。端は丸。S1 で、区間のリストを描く方式に置き換える (docs/PROJECT.md 5.6)
//
// 線を囲む四角形を出し、画素ごとに線の芯からの距離を計算して、縁の 1px を濃さでならす。
// 出力は乗算済みα・sRGB の曲線を掛けた値 (本体の画像と同じ。docs/s0-foundation.md)

cbuffer Line : register(b0) {
    float2 p0;         // 始点 (画像の左上が原点、px)
    float2 p1;         // 終点
    float2 image_size;
    float radius;      // 太さの半分 (0.5px 以上。細い線は strength で薄くする)
    float strength;    // 濃さ (0〜1)
    float4 color;      // rgb = 本体へ渡す値 (1.0 を超えてよい)
};

struct Varying {
    float4 position : SV_Position;
};

Varying vsmain(uint id : SV_VertexID) {
    const float2 corner = float2((id & 1u) != 0u ? 1.0 : -1.0, (id & 2u) != 0u ? 1.0 : -1.0);
    const float2 d = p1 - p0;
    const float len = length(d);
    const float2 along = len > 1e-4 ? d / len : float2(1.0, 0.0);  // 長さ 0 なら丸い点
    const float2 across = float2(-along.y, along.x);
    const float reach = radius + 1.0;  // 縁をならす分
    const float2 pos = (p0 + p1) * 0.5 + along * (corner.x * (len * 0.5 + reach)) + across * (corner.y * reach);
    Varying o;
    o.position = float4(pos.x / image_size.x * 2.0 - 1.0, 1.0 - pos.y / image_size.y * 2.0, 0.0, 1.0);
    return o;
}

float4 psmain(Varying v) : SV_Target {
    const float2 d = p1 - p0;
    const float2 q = v.position.xy - p0;
    const float t = saturate(dot(q, d) / max(dot(d, d), 1e-8));
    const float dist = length(q - d * t);
    const float a = saturate(radius + 0.5 - dist) * strength;
    return float4(color.rgb * a, a);
}
