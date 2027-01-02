// 描き方「やわらか」(docs/s7-soft-deform.md)。1 区間を台形 1 枚で覆い、画素ごとに濃さを決めて、線の初めから順に重ねる (soft_shape.hlsl)
// 色が線に沿って変わるとき (trace) は、線が逆に並んでいて、終わりの方から先に、先に描いたものの下へ重ねていく (docs/s7-overlap.md)
// 深度も MSAA も使わない。色と濃さはリニア・乗算済みα で重ねていき、本体の画像の値へ直すのは stroke_resolve.hlsl の pssoft
// 設定 (Draw)・点や部品の並び・色の表は stroke_mesh.hlsl と同じ。look.soft には、縁をなめらかにする幅の半分 (px) が入っている

#include "stroke_mesh.hlsl"
#include "soft_shape.hlsl"

struct SoftVarying {
    linear noperspective centroid float4 position : SV_Position;  // centroid は、SV_DepthLessEqual を使うときの決まり
    float3 at : PLACE;                         // 平らな座標での場所と、色の位置 (画面の X・Y・奥行きが基準のとき)
    nointerpolation float4 ends : ENDS;        // 点 a と点 b の場所
    nointerpolation float4 turns : TURNS;      // SoftLine::turn_a・turn_b
    nointerpolation float4 sizes : SIZES;      // radius_a・radius_b・edge_a・edge_b
    nointerpolation float4 folds : FOLDS;      // fold_a・fold_b と、点 a・点 b の濃さ
    nointerpolation float2 run : RUN;          // SoftLine::from・to
    nointerpolation uint4 corners : CORNERS;   // 近くのとがった角と、その向こうの区間の数 (Piece の clip_start・first・clip_end・count)
    nointerpolation float4 colors : COLORS;    // 点 a・点 b の色の位置と、線の端の先での増え方
    nointerpolation float3 copy : COPY;        // コピーの不透明度・色相・色の位置
    nointerpolation float2 size : SIZE;        // 太さを変えたコピーの、太さの倍率と拡大率 (Copy::width・scale)
    nointerpolation uint3 trail : TRAIL;       // Trail::first・count と、Copy::jumps
    nointerpolation float3 along : ALONG;      // SoftLine::along と kind (整数)
};

SoftVarying packed(Piece piece, SoftLine l, Node a, Node b, Copy copy, float2 p) {
    SoftVarying o;
    o.at = float3(p, 0.0);
    o.ends = float4(l.a, l.b);
    o.turns = float4(l.turn_a, l.turn_b);
    o.sizes = float4(l.radius_a, l.radius_b, l.edge_a, l.edge_b);
    o.folds = float4(l.fold_a, l.fold_b, a.strength * a.fade, b.strength * b.fade);
    o.colors = float4(a.at_out, b.at_in, a.at_beyond, b.at_beyond);
    o.run = float2(l.from, l.to);
    o.corners = uint4(piece.clip_start, piece.first, piece.clip_end, piece.count);
    o.copy = float3(copy.opacity, copy.hue, copy.shift);
    o.size = float2(1.0, 1.0);
    o.trail = trail_of(piece.next, uint(piece.sweep), 0xffffffffu, copy);  // 線は逆に並んでいるので、番号の小さい方へたどる
    o.along = float3(l.along, float(l.kind));
    o.position = float4(0.0, 0.0, 0.0, 1.0);
    return o;
}

SoftLine unpacked(SoftVarying v) {
    SoftLine l;
    l.a = v.ends.xy;
    l.b = v.ends.zw;
    l.along = v.along.xy;
    l.turn_a = v.turns.xy;
    l.turn_b = v.turns.zw;
    l.radius_a = v.sizes.x;
    l.radius_b = v.sizes.y;
    l.edge_a = v.sizes.z;
    l.edge_b = v.sizes.w;
    l.fold_a = v.folds.x;
    l.fold_b = v.folds.y;
    l.from = v.run.x;
    l.to = v.run.y;
    l.kind = uint(v.along.z);
    return l;
}

SoftVarying vssoft(uint vertex : SV_VertexID, uint instance : SV_InstanceID) {
    const Piece piece = pieces[vertex / SOFT_VERTICES + first_piece];
    Node a = nodes[piece.node], b = nodes[piece.next];
    const Copy copy = copies[first_copy + instance * copy_step + uint(a.copy)];
    if (copy.width != 1.0 || copy.scale != 1.0) {
        const float fold_a = a.slope_in, fold_b = b.slope_in;
        a = copied_node(a, copy.width, copy.scale);
        b = copied_node(b, copy.width, copy.scale);
        a.slope_in = fold_a;
        b.slope_in = fold_b;
    }
    SoftLine l = soft_line(piece, a, b);
    l.edge_a = l.edge_b = look.soft / max(copy.scale, 1e-6);  // 画面で同じ幅にする
    const SoftCorner c = soft_corner(l, vertex % SOFT_VERTICES);
    SoftVarying o = packed(piece, l, a, b, copy, c.p);
    o.size = float2(copy.width, copy.scale);
    o.at.z = ((color.basis == COLOR_X ? c.p.x : c.p.y) - color.from) * color.scale;
    const float2 q = float2(copy.turn.x * c.p.x + copy.turn.y * c.p.y, copy.turn.z * c.p.x + copy.turn.w * c.p.y) + copy.move + origin;
    o.position = float4(q.x / tile_size.x * 2.0 - 1.0, 1.0 - q.y / tile_size.y * 2.0, 0.5, 1.0);
    if (copy.opacity < 0.0001) o.position = float4(0.0, 0.0, 0.0, 1.0);  // 見えないコピーは、1 点につぶして画素を塗らない
    return o;
}

// 立体の線。前後の順は、部品の並びで決まっている。深度は、奥行きの絵 (pssoftcover) だけで使う
SoftVarying vssoftspace(uint vertex : SV_VertexID) {
    const Piece piece = pieces[vertex / SOFT_VERTICES + first_piece];
    const Node a = nodes[piece.node], b = nodes[piece.next];
    const Place pa = places[piece.node], pb = places[piece.next];
    const Copy copy = copies[uint(a.copy)];
    SoftLine l = soft_line(piece, a, b);
    l.edge_a = look.soft * edge_step(pa, base_w, float2(-l.turn_a.y, l.turn_a.x));
    l.edge_b = look.soft * edge_step(pb, base_w, float2(-l.turn_b.y, l.turn_b.x));
    const SoftCorner c = soft_corner(l, vertex % SOFT_VERTICES);
    const uint from = c.ahead ? piece.next : piece.node;
    const Place q = places[from];
    const float2 d = c.p - (c.ahead ? l.b : l.a);
    SoftVarying o = packed(piece, l, a, b, copy, c.p);
    o.at.z = nodes[from].at_in + q.color_x * d.x + q.color_y * d.y;
    const float deep = q.w + q.uw * d.x + q.vw * d.y + base_w;
    const float2 s = float2(q.x + q.ux * d.x + q.vx * d.y, q.y + q.uy * d.x + q.vy * d.y) + origin * deep;
    o.position = float4(s.x / tile_size.x * 2.0 - deep, deep - s.y / tile_size.y * 2.0, COVER_SHARE * front_w + 0.5 * deep, deep);
    if (max(a.strength * a.fade, b.strength * b.fade) * copy.opacity < 1.0 / 512.0) o.position = float4(0.0, 0.0, 0.0, 1.0);  // 薄くて見えない所
    return o;
}

// とがった角の向こうの線を全部調べて、base と組にしたときに一番濃いもの (partner) を探す。densest = 1 本だけで一番濃いもの
struct SoftSearch {
    float most;
    SoftStrand partner, densest;
};

void search(SoftVarying v, SoftLine l, SoftSpot s, uint corner, uint count, SoftStrand base, inout SoftSearch found) {
    if (corner == 0u) return;
    const Node turn = nodes[corner - 1u];
    const float gone = soft_gone(l, s, turn), edge = lerp(l.edge_a, l.edge_b, s.forward);
    const bool sized = v.size.x != 1.0 || v.size.y != 1.0;
    Node b = turn;
    if (sized) b = copied_node(b, v.size.x, v.size.y);
    [loop] for (uint i = 1u; i <= count; ++i) {
        Node a = nodes[corner - 1u - i];
        if (sized) a = copied_node(a, v.size.x, v.size.y);
        const SoftStrand strand = soft_strand(turn, a, b, v.at.xy, gone, edge, soft_blur);
        b = a;
        [branch] if (strand.density > 0.0) {
            const float both = soft_both(base, strand);
            if (both > found.most) {
                found.most = both;
                found.partner = strand;
            }
            if (soft_alone(strand) > soft_alone(found.densest)) found.densest = strand;
        }
    }
}

SoftSearch search_all(SoftVarying v, SoftLine l, SoftSpot s, SoftStrand base) {
    SoftSearch found;
    found.most = soft_alone(base);
    found.partner = base;
    found.densest = base;
    found.densest.density = 0.0;
    search(v, l, s, v.corners.x, v.corners.y, base, found);
    search(v, l, s, v.corners.z, v.corners.w, base, found);
    return found;
}

// x = 手前の線だけの濃さ、y = この区間も入れた濃さ。どちらも、線の 2 か所の組 (soft_both()) のうち、一番濃いもの。
// 手前の線だけの組は、全部は調べない。この区間の相手から始めて、その相手、そのまた相手とたどる。この区間の組に近い組が見つかるので、
// 同じ濃さの短い区間がたくさん並んでも、小さなずれが積み重ならない
float2 layers_of(SoftVarying v, SoftLine l, SoftSpot s, float strength) {
    const float alone = s.density * strength;
    float2 r = float2(0.0, alone);
    [branch] if ((v.corners.x | v.corners.z) != 0u && s.density > 0.0 && s.share > 0.0) {
        SoftStrand own;
        own.density = s.density;
        own.strength = strength;
        own.keep = 1.0;
        own.way = s.way;
        SoftSearch found = search_all(v, l, s, own);
        r.y = found.most;
        [branch] if (found.densest.density > 0.0) {
            if (found.most <= alone) found.partner = found.densest;
            found = search_all(v, l, s, found.partner);
            r.x = found.most;
            found = search_all(v, l, s, found.partner);
            r.x = max(r.x, found.most);
            r.y = max(r.x, r.y);
        }
    }
    return r;
}

float4 pssoft(SoftVarying v) : SV_Target {
    const SoftLine l = unpacked(v);
    const SoftSpot s = soft_spot(l, v.at.xy, soft_blur);
    const float2 layers = layers_of(v, l, s, lerp(v.folds.z, v.folds.w, s.forward));
    float at = v.at.z;
    if (color.basis == COLOR_ALONG) at = lerp(v.colors.x, v.colors.y, s.beyond) + v.colors.z * s.past_a + v.colors.w * s.past_b;
    at = saturate(at);
    const float2 dx = ddx(v.at.xy), dy = ddy(v.at.xy);
    const float wide = length(float2(ddx(at), ddy(at)));
    float4 c = 0.0;
    [branch] if (trace == 0u) {
        c = line_color(at, wide, v.copy.y, v.copy.z);
    } else if (layers.y > layers.x && s.share > 0.0) {
        const Trail trail = {v.trail.xy, 0xffffffffu};
        c = touch_color(soft_touch(nodes, trail, 1.0 - s.beyond, v.at.xy, touch_size(v.size.x, v.size.y), soft_blur), dx, dy, v.copy, v.trail.z);
    }
    const float whole = soft_inner * v.copy.x * c.a;
    const float alpha = whole > 0.0 ? soft_alpha(s.share, whole, layers.x, layers.y) : 0.0;
    float3 rgb = c.rgb / max(c.a, 1e-6) * color.glow;
    // 1.0 を超える明るさは、縁の画素では抑える (stroke_mesh.hlsl の psmain と同じ)
    const float peak = max(rgb.r, max(rgb.g, rgb.b));
    if (peak > 1.0) rgb /= s.cover + (1.0 - s.cover) * peak;
    return float4(rgb, 1.0) * alpha;
}

struct SoftCoverPixel {
    float value : SV_Target0;
    float order : SV_DepthLessEqual;
};

// 立体の線の、画素ごとの一番手前の奥行き (space_cover.hpp)。ぼけて薄い所は、ほかの線に譲る
SoftCoverPixel pssoftcover(SoftVarying v) {
    const SoftLine l = unpacked(v);
    const SoftSpot s = soft_spot(l, v.at.xy, soft_blur);
    // となりの区間との境は、点の所の面。計算の誤差で、どちらにも入らない画素が出ないように、少し重ねる
    const bool first = (l.kind & (SOFT_ROUND_A | SOFT_HARD_A)) == SOFT_ROUND_A, last = (l.kind & (SOFT_ROUND_B | SOFT_HARD_B)) == SOFT_ROUND_B;
    const bool before = !first && dot(v.at.xy - l.a, l.turn_a) < -l.edge_a * SOFT_CREASE;
    const bool after = !last && dot(v.at.xy - l.b, l.turn_b) > l.edge_b * SOFT_CREASE;
    if (s.density <= 0.0 || before || after) discard;
    const float near_by = v.position.z - 0.5;
    SoftCoverPixel o;
    o.value = cover_value(near_by, s.density, cover_least);
    o.order = cover_order(o.value, near_by, s.density);
    return o;
}
