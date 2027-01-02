// 「やわらか」の、濃さで変わる色 (docs/s7-soft-deform.md)。stroke_resolve.hlsl と stroke_soft.hlsl で共用する。先に stroke_color.hlsl を読んでおく

// color = 乗算していないリニアの色、alpha = 濃さ。hue・saturation = 薄い所の色相と彩度、light = 濃い所の明るさ
float3 soft_tint(float3 color, float alpha, float hue, float saturation, float light) {
    const float thin = 1.0 - alpha;
    if (hue != 0.0) {
        Tint t;
        t.r = color.r;
        t.g = color.g;
        t.b = color.b;
        t = turned_hue(t, hue * thin);
        color = float3(t.r, t.g, t.b);
    }
    const float most = max(color.r, max(color.g, color.b)), least = min(color.r, min(color.g, color.b));
    if (most > least) color = lerp(color, (color - least) * (most / (most - least)), saturation * thin);  // 白が混ざった分を抜く
    return lerp(color, max(most, 1.0), light * alpha * alpha * alpha);
}
