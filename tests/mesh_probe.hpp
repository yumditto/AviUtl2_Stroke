#pragma once
// 部品を三角形に広げた形と、正解の形 (曲線の上に円を細かく並べたもの) を、点の並びで比べる
#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

#include "stroke/stroke_mesh.hpp"

namespace stroke::test {

struct Triangle {
    expand::float2 v[3];
    const expand::Node* start = nullptr;  // 端の面で切るとき
    const expand::Node* end = nullptr;
    float strength[3] = {1, 1, 1};  // 頂点の濃さ (1px より細い所は薄い)
    // 点の濃さ (1〜255。中にある点だけで使う)
    unsigned char level(float x, float y) const {
        if (std::min({strength[0], strength[1], strength[2]}) >= 1.0f) return 255;
        const auto part = [&](int i, int k) {
            return std::abs((static_cast<double>(v[i].x) - x) * (static_cast<double>(v[k].y) - y) - (static_cast<double>(v[i].y) - y) * (static_cast<double>(v[k].x) - x));
        };
        const double a = part(1, 2), b = part(2, 0), c = part(0, 1), sum = std::max(a + b + c, 1e-12);
        return static_cast<unsigned char>(std::clamp((strength[0] * a + strength[1] * b + strength[2] * c) / sum * 255.0 + 0.5, 1.0, 255.0));
    }
    bool contains(float x, float y) const {
        const auto side = [&](int i, int k) {
            return (static_cast<double>(v[k].x) - v[i].x) * (static_cast<double>(y) - v[i].y) -
                   (static_cast<double>(v[k].y) - v[i].y) * (static_cast<double>(x) - v[i].x);
        };
        const double a = side(0, 1), b = side(1, 2), c = side(2, 0);
        if (!((a >= 0 && b >= 0 && c >= 0) || (a <= 0 && b <= 0 && c <= 0))) return false;
        if (start && expand::inside_end(*start, {x, y}, true) < 0.0f) return false;
        return !(end && expand::inside_end(*end, {x, y}, false) < 0.0f);
    }
};

inline std::vector<Triangle> triangles(const StrokeMesh& mesh, const StrokeStyle& style) {
    std::vector<Triangle> out;
    for (std::size_t i = 0; i < mesh.pieces.size(); ++i) {
        const expand::Piece& p = mesh.pieces[i];
        for (unsigned k = 0; k < expand::kVerticesPerPiece; k += 3) {
            Triangle t;
            const float fade = mesh.nodes[p.node].fade, a = mesh.nodes[p.node].strength * fade;
            const float b = (p.kind & 255u) == expand::kBody ? mesh.nodes[p.next].strength * fade : a;
            for (unsigned j = 0; j < 3; ++j) {
                const expand::Corner c = mesh_corner(mesh, style, i, k + j);
                t.v[j] = c.p;
                t.strength[j] = a + (b - a) * c.forward;
            }
            const double area = (static_cast<double>(t.v[1].x) - t.v[0].x) * (static_cast<double>(t.v[2].y) - t.v[0].y) -
                                (static_cast<double>(t.v[1].y) - t.v[0].y) * (static_cast<double>(t.v[2].x) - t.v[0].x);
            if (area == 0.0) continue;
            if (p.clip_start) t.start = &mesh.nodes[p.clip_start - 1];
            if (p.clip_end) t.end = &mesh.nodes[p.clip_end - 1];
            out.push_back(t);
        }
    }
    return out;
}

// 点の並び。どの三角形かに入っていれば、その濃さ (1〜255)
struct Grid {
    float left = 0, top = 0, step = 1;
    int width = 0, height = 0;
    std::vector<unsigned char> hit;
    float x(int i) const { return left + (static_cast<float>(i) + 0.5f) * step; }
    float y(int j) const { return top + (static_cast<float>(j) + 0.5f) * step; }
    bool at(int i, int j) const { return hit[static_cast<std::size_t>(j) * static_cast<std::size_t>(width) + static_cast<std::size_t>(i)] != 0; }
    float level(int i, int j) const { return static_cast<float>(hit[static_cast<std::size_t>(j) * static_cast<std::size_t>(width) + static_cast<std::size_t>(i)]) / 255.0f; }
};

// g の場所と大きさはそのままで、塗られる点を調べる
inline void cover_into(Grid& g, const StrokeMesh& mesh, const StrokeStyle& style) {
    const float step = g.step;
    g.hit.assign(static_cast<std::size_t>(g.width) * static_cast<std::size_t>(g.height), 0);
    for (const Triangle& t : triangles(mesh, style)) {
        const auto [x0, x1] = std::minmax({t.v[0].x, t.v[1].x, t.v[2].x});
        const auto [y0, y1] = std::minmax({t.v[0].y, t.v[1].y, t.v[2].y});
        const int i0 = std::max(0, static_cast<int>((x0 - g.left) / step) - 1), i1 = std::min(g.width - 1, static_cast<int>((x1 - g.left) / step) + 1);
        const int j0 = std::max(0, static_cast<int>((y0 - g.top) / step) - 1), j1 = std::min(g.height - 1, static_cast<int>((y1 - g.top) / step) + 1);
        for (int j = j0; j <= j1; ++j) {
            for (int i = i0; i <= i1; ++i) {
                unsigned char& h = g.hit[static_cast<std::size_t>(j) * static_cast<std::size_t>(g.width) + static_cast<std::size_t>(i)];
                if (h < 255 && t.contains(g.x(i), g.y(j))) h = std::max(h, t.level(g.x(i), g.y(j)));
            }
        }
    }
}

// 部品の全部が入る範囲
inline Grid cover(const StrokeMesh& mesh, const StrokeStyle& style, float step, float margin = 3.0f) {
    Grid g;
    g.step = step;
    g.left = mesh.bounds.left - margin;
    g.top = mesh.bounds.top - margin;
    g.width = static_cast<int>((mesh.bounds.right - mesh.bounds.left + margin * 2) / step) + 1;
    g.height = static_cast<int>((mesh.bounds.bottom - mesh.bounds.top + margin * 2) / step) + 1;
    cover_into(g, mesh, style);
    return g;
}

struct Mismatch {
    int missing = 0;  // 線の中なのに塗られていない (欠け)
    int extra = 0;    // 線の外なのに塗られている (はみ出し)
    float x = 0, y = 0;
};

// distance(x, y) = 正解の縁までの距離 (中が負)。縁から slack より近い所は比べない
inline Mismatch compare(const Grid& g, const std::function<double(double, double)>& distance, double slack) {
    Mismatch m;
    for (int j = 0; j < g.height; ++j) {
        for (int i = 0; i < g.width; ++i) {
            const double d = distance(g.x(i), g.y(j));
            const bool bad = (d < -slack && !g.at(i, j)) || (d > slack && g.at(i, j));
            if (!bad) continue;
            ++(d < 0 ? m.missing : m.extra);
            m.x = g.x(i);
            m.y = g.y(j);
        }
    }
    return m;
}

// ベジェの上に細かく円を並べた形 (折れ線にする計算を使わない、別の方法の正解)
struct Circles {
    struct C {
        double x, y, r;
    };
    std::vector<C> list;

    Circles(const Path& path, double width, int per_segment = 2000) {
        for (const Contour& c : path) {
            const std::size_t n = c.points.size();
            const std::size_t segments = c.closed && n > 1 ? n : (n > 0 ? n - 1 : 0);
            if (segments == 0 && n == 1) list.push_back({c.points[0].x, c.points[0].y, width * 0.5 * c.points[0].width});
            const std::size_t first = list.size();
            std::vector<double> s, at{0.0};  // 円の場所と、点の場所 (線の初めからの長さ)
            double length = 0;
            for (std::size_t i = 0; i < segments; ++i) {
                const PathPoint &a = c.points[i], &b = c.points[(i + 1) % n];
                for (int k = 0; k <= per_segment; ++k) {
                    const double t = static_cast<double>(k) / per_segment, u = 1 - t;
                    const double k0 = u * u * u, k1 = 3 * u * u * t, k2 = 3 * u * t * t, k3 = t * t * t;
                    const double x = k0 * a.x + k1 * (static_cast<double>(a.x) + a.ox) + k2 * (static_cast<double>(b.x) + b.ix) + k3 * b.x;
                    const double y = k0 * a.y + k1 * (static_cast<double>(a.y) + a.oy) + k2 * (static_cast<double>(b.y) + b.iy) + k3 * b.y;
                    if (k > 0) length += std::hypot(x - list.back().x, y - list.back().y);
                    list.push_back({x, y, 0});
                    s.push_back(length);
                }
                at.push_back(length);
            }
            // 点と点の間の太さは、行き過ぎない曲線でつなぐ (S3 から。曲線そのものは test_morph.cpp で確かめる)
            const PointWidths widths(c, at, length);
            for (std::size_t k = 0; k < s.size(); ++k) list[first + k].r = width * 0.5 * widths.width(s[k]);
        }
    }
    double operator()(double x, double y) const {
        double best = 1e30;
        for (const C& c : list) best = std::min(best, std::hypot(x - c.x, y - c.y) - c.r);
        return best;
    }
};

}  // namespace stroke::test
