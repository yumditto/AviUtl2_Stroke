#pragma once
// 「やわらか」の部品を、GPU と同じ計算で画素に描く (docs/s7-soft-deform.md)
#include <algorithm>
#include <cmath>
#include <vector>

#include "stroke/soft_shape.hpp"
#include "stroke/stroke_mesh.hpp"

namespace stroke::test {

struct SoftPicture {
    int width = 0, height = 0;
    std::vector<double> alpha, share;  // 重ねた濃さと、分け前の合計
    double at(int x, int y) const { return alpha[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)]; }
    double sum(int x, int y) const { return share[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)]; }
};

// 絵の真ん中が (0, 0)。center = 芯の濃さ、blur = ぼかし (0〜1)
inline SoftPicture draw_soft(const StrokeMesh& mesh, int width, int height, float center, float blur) {
    using namespace expand;
    SoftPicture out{width, height, std::vector<double>(static_cast<std::size_t>(width) * static_cast<std::size_t>(height)),
                    std::vector<double>(static_cast<std::size_t>(width) * static_cast<std::size_t>(height))};
    for (const Piece& piece : mesh.pieces) {
        const Node &a = mesh.nodes[piece.node], &b = mesh.nodes[piece.next];
        SoftLine l = soft_line(piece, a, b);
        l.edge_a = l.edge_b = kSoftEdge;
        float2 q[4];
        const uint index[4] = {0, 1, 2, 5};
        for (int i = 0; i < 4; ++i) q[i] = soft_corner(l, index[i]).p;
        float left = 1e30f, right = -1e30f, top = 1e30f, bottom = -1e30f;
        for (const float2& p : q) {
            left = std::min(left, p.x);
            right = std::max(right, p.x);
            top = std::min(top, p.y);
            bottom = std::max(bottom, p.y);
        }
        const float ox = static_cast<float>(width) * 0.5f, oy = static_cast<float>(height) * 0.5f;
        for (int y = std::max(static_cast<int>(top + oy - 1), 0); y < std::min(static_cast<int>(bottom + oy + 2), height); ++y) {
            for (int x = std::max(static_cast<int>(left + ox - 1), 0); x < std::min(static_cast<int>(right + ox + 2), width); ++x) {
                const float2 p(static_cast<float>(x) + 0.5f - ox, static_cast<float>(y) + 0.5f - oy);
                bool plus = false, minus = false;
                for (int i = 0; i < 4; ++i) {
                    const float2 e = q[(i + 1) % 4] - q[i], d = p - q[i];
                    (e.x * d.y - e.y * d.x > 0.0f ? plus : minus) = true;
                }
                if (plus && minus) continue;
                const SoftSpot s = soft_spot(l, p, blur);
                const float strength = a.strength * a.fade + (b.strength * b.fade - a.strength * a.fade) * s.forward;
                // stroke_soft.hlsl の layers_of() と同じ
                float before = 0.0f, after = s.density * strength;
                if ((piece.clip_start | piece.clip_end) != 0 && s.density > 0.0f) {
                    std::vector<SoftStrand> behind;
                    const auto look = [&](uint corner, uint count) {
                        if (corner == 0) return;
                        const Node* const n = &mesh.nodes[corner - 1];
                        const float gone = soft_gone(l, s, *n);
                        for (uint i = 0; i < count; ++i) {
                            behind.push_back(soft_strand(*n, *(n - i - 1), *(n - i), p, gone, l.edge_a, blur));
                            if (behind.back().density <= 0.0f) behind.pop_back();
                        }
                    };
                    look(piece.clip_start, piece.first);
                    look(piece.clip_end, piece.count);
                    const auto partner = [&](const SoftStrand& base, float& most) {
                        SoftStrand found = base;
                        most = soft_alone(base);
                        for (const SoftStrand& other : behind) {
                            if (const float both = soft_both(base, other); both > most) most = both, found = other;
                        }
                        return found;
                    };
                    SoftStrand mate = partner({s.density, strength, 1.0f, s.way}, after);
                    if (!behind.empty()) {
                        if (after <= s.density * strength) mate = *std::max_element(behind.begin(), behind.end(), [](const SoftStrand& c, const SoftStrand& d) { return soft_alone(c) < soft_alone(d); });
                        float first = 0.0f, second = 0.0f;
                        partner(partner(mate, first), second);
                        before = std::max(first, second);
                        after = std::max(after, before);
                    }
                }
                const std::size_t at = static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x);
                if (s.density > 0.0f) out.share[at] += static_cast<double>(s.share);
                out.alpha[at] += (1.0 - out.alpha[at]) * static_cast<double>(soft_alpha(s.share, center, before, after));
            }
        }
    }
    return out;
}

}  // namespace stroke::test
