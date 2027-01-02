// 線に沿ったグラデーションの色の位置 (docs/s7-overlap.md)。C++ (core のテスト) と HLSL (画素シェーダ) の両方で、このファイルをそのまま使う
// (書き方の決まりは stroke_expand.hlsl と同じ)
//
// 線の太さの丸いブラシを、線に沿って初めから終わりまで動かし、後の丸を上に重ねたときの色にする。画素の色は「最後に触れた丸」の色。
// 線に垂直な板を並べると、急な曲がりや角の内側で板が折り返し、その折り目が段差に見える。丸なら、段差が内側へ向かって消えていく。
//
// 画素に見えている部品は、その画素に触れる最後の丸の、すぐ手前にある。そこから線を先へたどり、丸が画素から離れる所を探す。

// 太さや拡大率の違うコピーの、丸の大きさ。x = 太さの倍率 (Copy::width)、y = 一番細い線の、太さの半分。x が 0 なら、点に入っている太さのまま
STROKE_FN float touch_radius(Node n, float2 size) { return size.x > 0.0f ? max(n.radius * n.strength * size.x, size.y) : n.radius; }

// たどる線。点 first から、番号を step (1 か、-1 を表す 0xffffffff) ずつ進めて count 個先の点まで
struct Trail {
    uint first, count, step;
};

// 色の位置が跳ぶ所の描き方 (gradient.hpp の color_jumps())。ふつうは、先の色が丸い形で上に重なる (docs/s7-overlap.md)
#define JUMP_STOPS 1u          // 閉じ目で線がほかの所と交わるとき、終わりの色を上にする (閉じ目で色が変わるときだけ)
#define JUMP_ENDS 8u           // 閉じ目が角のとき、終わりの色を上にする (終わりの方が透けるときは、しない)
#define JUMP_FALLS_AT_SEAM 2u  // 閉じ目の先が、手前より透ける。透ける方を上に重ねると、手前がえぐれて見えるので、まっすぐに切る
#define JUMP_FALLS_AT_TURN 4u  // 表の終わりから初めへ戻る所で、同じ

// 閉じた線では、たどる点が閉じ目の先へ少し続いていて、線の終わりの丸の上に、初めの丸が重なる。
// ただし、閉じ目で線が自分と重なるとき (角と、「無限大」の交わる所など) は、終わりの丸を一番上にするために、閉じ目で止める。
// 線の部品は終わりの方が上にあるので、先へ続けると、閉じ目の所だけ初めの方の丸い玉が乗って見える。
// last = たどってよい最後の点。そういう閉じ目の先の点なら、fade に -(閉じ目から足した点の数) が入っている (角では、さらに -0.5)。mesh_builder.hpp の go_around()
STROKE_FN uint touch_count(Node last, uint count, uint jumps) {
    if (last.fade >= 0.0f) return count;
    const uint extra = uint(-last.fade);
    const bool corner = -last.fade - float(extra) > 0.25f;
    return (jumps & (corner ? JUMP_ENDS : JUMP_STOPS)) != 0u ? count - min(count, extra) : count;
}

// 画素に最後に触れた丸
struct Touch {
    float at;      // 色の位置
    float from;    // 見えている部品の場所の、色の位置。at より大きければ、間に閉じ目がある
    float pace;    // そこで線を 1px 進むときの、色の位置の増え方
    float slope;   // 線を 1px 進むときの、色の位置の変わり方
    float2 speed;  // 画素が 1px 動くときの、丸の場所 (線に沿った px) の変わり方
    float seam;    // 閉じた線の閉じ目 (色の位置が跳ぶ所) までの、線に沿った長さ (px)
    float other;   // 閉じ目の反対側の、色の位置
};

#define TOUCH_STEPS 256u  // たどる回数の上限 (「くっきり」では、ふつうは 10 回まで)

// 線を逆にたどるときは、点に入る側と出る側も逆
STROKE_FN float2 touch_sides(Node n, Trail trail) { return trail.step == 1u ? float2(n.at_in, n.at_out) : float2(n.at_out, n.at_in); }

// 見えている部品の場所
struct TouchFoot {
    float s;      // 線の初めからの長さ
    float grow;   // 丸の大きさの倍率。丸の外の画素 (とがった角の先・四角い端・縁の帯) では、ちょうど届く丸で考える
    float slack;  // 丸の縁までの余裕
};
STROKE_FN TouchFoot touch_foot(Node a, Node b, float forward, float2 p, float2 size) {
    const float ra = touch_radius(a, size), r = max(ra + (touch_radius(b, size) - ra) * forward, 1e-6f);
    const float x = p.x - (a.x + (b.x - a.x) * forward), y = p.y - (a.y + (b.y - a.y) * forward), d = sqrt(x * x + y * y);
    TouchFoot f;
    f.s = a.z + (b.z - a.z) * forward;
    f.grow = max(d / r, 1.0f);
    f.slack = max(r * f.grow - d, 0.0f);
    return f;
}

// 点 n の丸の縁までの余裕。負なら、画素に触れない
STROKE_FN float touch_rest(Node n, float2 p, float2 size, float grow) {
    const float x = p.x - n.x, y = p.y - n.y;
    return touch_radius(n, size) * grow - sqrt(x * x + y * y);
}

// 点 a の丸は画素に触れ、点 b の丸は触れない。間の、ちょうど離れる所。foot = 点 a から、見えている部品の場所までの割合 (それより手前へは戻らない)
struct TouchExit {
    float run, length;  // 点 a からの長さと、点 a から b までの長さ
    float2 speed;       // Touch::speed
};
STROKE_FN TouchExit touch_exit(Node a, Node b, float2 p, float2 size, float grow, float foot, float one) {
    const float wx = b.x - a.x, wy = b.y - a.y, n = max(sqrt(wx * wx + wy * wy), 1e-6f), ux = wx / n, uy = wy / n;
    const float qx = p.x - a.x, qy = p.y - a.y, ra = touch_radius(a, size) * grow, m = (touch_radius(b, size) * grow - ra) / n;
    const float middle = qx * ux + qy * uy + ra * m, rest = qx * qx + qy * qy - ra * ra, lead = 1.0f - m * m;
    TouchExit t;
    t.length = n;
    if (lead > 1e-3f) {
        t.run = (middle + sqrt(max(middle * middle - lead * rest, 0.0f))) / lead;
    } else {  // 太さが、線の長さより速く変わる所
        const float in_a = touch_rest(a, p, size, grow), in_b = touch_rest(b, p, size, grow);
        t.run = n * clamp(in_a / max(in_a - in_b, 1e-6f), 0.0f, 1.0f);
    }
    t.run = clamp(t.run, foot * n, max(foot, 1.0f) * n);
    t.speed = float2(ux, uy);
    if (grow <= 1.0f) {
        // 丸の縁の近くでは、画素が少し動くだけで、丸の場所が大きく変わる。1px の中での変わり方までにする
        const float ex = qx - ux * t.run, ey = qy - uy * t.run, r = ra + m * t.run;
        const float turn = max(-(ex * ux + ey * uy + r * m), sqrt(max(r, one) * one));  // 離れる丸の中心は、画素より先にある
        t.speed = float2(ex / turn, ey / turn);
    }
    return t;
}

// 見えている部品の場所の、x = 色の位置 (Touch::from)、y = Touch::pace
STROKE_FN float2 touch_start(STROKE_NODES list, Trail trail, float forward) {
    const Node n = list[trail.first], m = list[trail.first + min(1u, trail.count) * trail.step];
    const float2 a = touch_sides(n, trail), b = touch_sides(m, trail);
    const float wx = m.x - n.x, wy = m.y - n.y;
    return trail.count > 0u ? float2(a.y + (b.x - a.y) * clamp(forward, 0.0f, 1.0f), (b.x - a.y) / max(sqrt(wx * wx + wy * wy), 1e-6f)) : float2(a.x, 0.0f);
}

// 「くっきり」。forward = 見えている部品の場所 (点 trail.first から次の点までの割合)、p = 画素の場所、one = 画面の 1px の長さ
STROKE_FN Touch last_touch(STROKE_NODES list, Trail trail, float forward, float2 p, float2 size, float one) {
    const TouchFoot foot = touch_foot(list[trail.first], list[trail.first + min(1u, trail.count) * trail.step], forward, p, size);
    const float2 began = touch_start(list, trail, forward);
    // 丸が画素から離れるまで、点から点へ進む。丸の縁までの余裕の半分までは、途中の点を調べなくても離れない
    uint from = 0u, stride = 1u;
    float s = foot.s, slack = foot.slack;
    bool left = false;
    for (uint i = 0u; i < TOUCH_STEPS && from < trail.count && !left; ++i) {
        const uint to = min(from + stride, trail.count), steps = to - from;
        const Node n = list[trail.first + to * trail.step];
        const float run = abs(n.z - s);
        if (steps == 1u || run <= slack * 0.5f) {
            const float rest = touch_rest(n, p, size, foot.grow);
            if (rest >= 0.0f) {
                from = to;
                s = n.z;
                slack = rest;
                stride = uint(clamp(rest * 0.5f * float(steps) / max(run, 1e-6f), 1.0f, 4096.0f));
            } else {
                left = steps == 1u;
                stride = 1u;
            }
        } else {
            stride = max(steps / 2u, 1u);
        }
    }
    const Node a = list[trail.first + from * trail.step];
    const float2 here = touch_sides(a, trail);
    Touch t;
    t.at = here.x;
    t.from = began.x;
    t.pace = began.y;
    t.slope = 0.0f;
    t.speed = float2(0.0f, 0.0f);
    t.seam = 1e9f;
    t.other = t.at;
    if (left) {
        const Node b = list[trail.first + (from + 1u) * trail.step];
        const float2 next = touch_sides(b, trail);
        const TouchExit e = touch_exit(a, b, p, size, foot.grow, from == 0u ? forward : 0.0f, one);
        t.slope = (next.x - here.y) / e.length;
        t.at = here.y + t.slope * e.run;
        t.speed = e.speed;
        if (here.x != here.y) {
            t.seam = e.run;
            t.other = here.x;
        }
        if (next.x != next.y && from + 1u < trail.count && e.length - e.run < t.seam) {
            t.seam = e.length - e.run;
            t.other = next.y;
        }
    }
    return t;
}

// 「やわらか」。丸の縁もぼけているので、いろいろな半径の丸で「最後に触れた所」を求めて、ぼけの濃さで平均した所にする。
// 1 つの半径だけで決めると、後の線がまだ透けている所で、前の線の丸と後の線の丸が急につながり、色の跳ぶ輪が見えてしまう。
// 半径 r の丸が離れる所までの長さを r で平均したものは、そこまでで一番遠ざかった所の濃さを、線に沿って足したものと同じなので、1 回たどるだけで求まる

// 画素から一番遠ざかった所までの長さ far_by (丸の半径を 1 とする) より大きい丸の割合。blur = ぼかし (0〜1)
STROKE_FN float touch_share(float far_by, float blur) {
    const float t = clamp((1.0f - far_by) / max(blur, 1e-3f), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// forward が 0〜1 の外なら、その区間をまっすぐ延ばした所。色の位置は、閉じ目で跳ばないように、跳んだ分 (jump) を足しながらたどる
STROKE_FN Touch soft_touch(STROKE_NODES list, Trail trail, float forward, float2 p, float2 size, float blur) {
    Node a = list[trail.first];
    float2 here = touch_sides(a, trail);
    float place = here.x, jump = 0.0f, seam = here.y, before = here.x, after = here.y, far_by = 0.0f;  // seam = 最後に通った閉じ目
    bool seamed = here.x != here.y, left = false;
    if (trail.count > 0u) place = here.y;
    const float2 began = touch_start(list, trail, forward);
    Touch t;
    t.from = began.x;
    t.pace = began.y;
    t.slope = 1.0f;
    t.speed = float2(0.0f, 0.0f);
    for (uint i = 1u; i <= min(trail.count, TOUCH_STEPS) && !left; ++i) {
        const Node b = list[trail.first + i * trail.step];
        const float2 next = touch_sides(b, trail);
        const float wx = b.x - a.x, wy = b.y - a.y, n = max(sqrt(wx * wx + wy * wy), 1e-6f), slope = (next.x - here.y) / n;
        const float ra = touch_radius(a, size), rb = touch_radius(b, size);
        float from = 0.0f;
        if (i == 1u) {
            from = forward;
            place += slope * n * from;
            const float x = p.x - (a.x + wx * from), y = p.y - (a.y + wy * from);
            far_by = sqrt(x * x + y * y) / max(ra + (rb - ra) * from, 1e-6f);
            const float ahead = slope * (1.0f - touch_share(far_by, blur));
            t.speed = float2(wx * ahead / n, wy * ahead / n);
        }
        const float rest = touch_rest(b, p, size, 1.0f);
        float to = 1.0f;
        if (rest < 0.0f) {
            left = true;
            to = from;
            if (far_by < 1.0f) to = touch_exit(a, b, p, size, 1.0f, from, 1.0f).run / n;
        }
        const float length = (to - from) * n;
        const uint cuts = uint(clamp(abs(length) * 8.0f / max(ra, rb), 0.0f, 7.0f)) + 1u;
        for (uint k = 0u; k < cuts; ++k) {
            const float at = from + (to - from) * (float(k) + 0.5f) / float(cuts), r = max(ra + (rb - ra) * at, 1e-6f);
            const float x = p.x - (a.x + wx * at), y = p.y - (a.y + wy * at), d = sqrt(x * x + y * y), run = slope * length / float(cuts);
            const float share = touch_share(max(d / r, far_by), blur);
            place += share * run;
            if (d / r > far_by) {  // 画素が動いたときの、濃さの変わり方
                const float q = clamp((1.0f - d / r) / max(blur, 1e-3f), 0.0f, 1.0f), change = -6.0f * q * (1.0f - q) * run / (max(blur, 1e-3f) * r * max(d, 1e-6f));
                t.speed = t.speed + float2(x * change, y * change);
            }
        }
        if (next.x != next.y && i < trail.count) {
            seamed = true;
            seam = next.x + jump;
            before = next.x;
            after = next.y;
        }
        jump += next.x - next.y;
        far_by = max(far_by, 1.0f - rest / max(rb, 1e-6f));
        left = left || touch_share(far_by, blur) < 1e-3f;
        a = b;
        here = next;
    }
    t.at = place;
    t.other = place;
    t.seam = 1e9f;
    if (seamed) {
        const bool past = place >= seam;
        t.at = (past ? after : before) + place - seam;
        t.other = past ? before : after;
        t.seam = abs(place - seam);
    }
    return t;
}
