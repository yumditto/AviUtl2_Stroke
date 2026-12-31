#include "stroke/space_mesh.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

#include "mesh_builder.hpp"
#include "stroke/bezier.hpp"
#include "stroke/share_work.hpp"

namespace stroke {

using building::Node;
using building::Piece;
using building::uint;
using expand::Place;

namespace {

constexpr double kOrderShare = 1.0 / 1024.0;  // 同じ奥行きのときに順位で決める分。奥行きの差がこれより小さいと、順位が勝つ
constexpr double kFlatEnough = 0.05;         // 全部の線が、1 つの面からこれ以上離れていなければ、平らとみなす (オブジェクトの px)

bool is_body(const Piece& p) { return (p.kind & 255u) == expand::kBody; }

// 部品の、線の芯からの一番遠い所 (太さの半分に対する倍率)
double reach_of(const Piece& p, const StrokeStyle& style) {
    const uint kind = p.kind & 255u;
    return kind == expand::kMiter ? std::max(style.miter_limit, 1.0f) : kind == expand::kSquare ? 1.5 : 1.0;
}

// 帯を重ねなくてよい、濃さが 1 の中身か
bool is_solid(const Piece& p, const std::vector<Node>& nodes) {
    const auto full = [&](uint i) { return nodes[i].strength * nodes[i].fade >= 0.9999f; };
    const bool soft_end = (p.clip_start | p.clip_end) != 0u && (p.kind & expand::kHardClip) == 0u;
    return !soft_end && full(p.node) && (!is_body(p) || full(p.next));
}

float density(const Piece& p, const std::vector<Node>& nodes) {
    const float a = nodes[p.node].strength * nodes[p.node].fade;
    return is_body(p) ? std::min(a, nodes[p.next].strength * nodes[p.next].fade) : a;
}

// 縁の帯の部品の数 (1 か 2)
bool two_bands(const Piece& p) {
    const uint kind = p.kind & 255u;
    return kind == expand::kMiter || kind == expand::kSquare || (kind == expand::kArc && p.first + 2 < p.count);
}

struct Range {
    double low = std::numeric_limits<double>::infinity(), high = -std::numeric_limits<double>::infinity();
    void add(double v) {
        low = std::min(low, v);
        high = std::max(high, v);
    }
};

// 全部の点が 1 つの面に乗っているか。x・y は zoom で割って、オブジェクトの長さにそろえる。
// 面に固定した帯と、ねじれる帯では、線の縁も同じ面に乗っていなければならない
bool all_flat(std::span<const SpacePart> parts, double zoom) {
    const double by = 1.0 / std::max(zoom, 1e-9);
    const auto each = [&](const auto& visit) {
        for (const SpacePart& part : parts) {
            for (std::size_t i = 0; i < part.places.size(); ++i) {
                const Place& q = part.places[i];
                const double r = part.nodes[i].radius;
                const Vec3 p{q.x * by, q.y * by, q.w};
                visit(p);
                if (part.on_screen) continue;
                visit(p + Vec3{q.ux * by, q.uy * by, q.uw} * r);
                visit(p + Vec3{q.vx * by, q.vy * by, q.vw} * r);
            }
        }
    };
    bool any = false;
    Vec3 origin, along, normal;
    double most = 0.0;
    each([&](const Vec3& p) {
        if (!any) origin = p;
        any = true;
        const double d = norm(p - origin);
        if (d > most) {
            most = d;
            along = (p - origin) * (1.0 / d);
        }
    });
    if (!any || most < kFlatEnough) return true;
    most = 0.0;
    each([&](const Vec3& p) {
        const Vec3 d = p - origin, side{along.y * d.z - along.z * d.y, along.z * d.x - along.x * d.z, along.x * d.y - along.y * d.x};
        const double n = norm(side);
        if (n > most) {
            most = n;
            normal = side * (1.0 / n);
        }
    });
    if (most < kFlatEnough) return true;
    double away = 0.0;
    each([&](const Vec3& p) { away = std::max(away, std::abs(dot(p - origin, normal))); });
    return away < kFlatEnough;
}

}  // namespace

SpacePart build_space_part(const std::vector<SpaceLine>& lines, const StrokeStyle& style, double tolerance, const SpaceFrame& frame) {
    SpacePart part;
    building::MeshBuilder<building::SpacePoint> builder(style, tolerance);
    std::size_t points = 0;
    for (const SpaceLine& line : lines) points += line.line.points.size();
    builder.reserve(points, lines.size());
    builder.places.reserve(points + lines.size() * 2);
    builder.base_w = frame.base_w;
    builder.depth_zoom = frame.zoom;
    builder.section_length = frame.section;
    for (const SpaceLine& line : lines) builder.add(line);
    part.nodes = std::move(builder.mesh.nodes);
    part.places = std::move(builder.places);
    part.pieces = builder.take_pieces();
    part.sections.reserve(builder.sections.size());
    for (const auto& s : builder.sections) {
        if (s.count > 0) part.sections.push_back({s.nearness(), static_cast<std::uint32_t>(s.first), static_cast<std::uint32_t>(s.count)});
    }
    part.on_screen = !lines.empty() && lines.front().on_screen;
    return part;
}

void SpaceMesh::clear() {
    nodes.clear();
    places.clear();
    pieces.clear();
    ranks.clear();
    bodies.clear();
    solid = 0;
    bounds = {};
}

void arrange(SpaceMesh& all, std::span<SpacePart> parts, const StrokeStyle& style, Overlap overlap, const SpaceFrame& frame, std::size_t workers) {
    const double base_w = frame.base_w;
    all.clear();
    all.overlap = overlap;
    all.base_w = static_cast<float>(base_w);
    // 点は、コピーの順につなぐ
    std::vector<std::size_t> first_node{0}, first_piece{0};
    for (const SpacePart& part : parts) {
        first_node.push_back(first_node.back() + part.nodes.size());
        first_piece.push_back(first_piece.back() + part.pieces.size());
    }
    const std::size_t total = first_piece.back();
    if (total == 0) return;
    all.nodes.resize(first_node.back());
    all.places.resize(first_node.back());
    std::vector<Range> depth(parts.size()), across(parts.size()), down(parts.size());
    share_work(parts.size(), workers, [&](std::size_t i) {
        SpacePart& part = parts[i];
        const uint base = static_cast<uint>(first_node[i]);
        std::vector<float> reach(part.nodes.size(), 1.0f);
        for (Piece& p : part.pieces) {
            reach[p.node] = std::max(reach[p.node], static_cast<float>(reach_of(p, style)));
            p.node += base;
            p.next = is_body(p) ? p.next + base : p.node;
            if (p.clip_start) p.clip_start += base;
            if (p.clip_end) p.clip_end += base;
        }
        for (std::size_t k = 0; k < part.nodes.size(); ++k) {
            Node n = part.nodes[k];
            n.copy = static_cast<float>(i);
            all.nodes[base + k] = n;
            const Place& q = part.places[k];
            all.places[base + k] = q;
            const double r = static_cast<double>(n.radius) * reach[k], w = q.w + base_w;
            const double tilt = std::hypot(q.uw, q.vw) * r;
            depth[i].add(q.w - tilt);
            depth[i].add(q.w + tilt);
            // 縁までの長さ。奥行きの違いで大きく写る分も入れる
            const double closest = std::max(w - tilt, w * 0.25), x = q.x / w, y = q.y / w;
            const double wide = std::hypot(q.ux - x * q.uw, q.vx - x * q.vw) * r / closest + 1.0;
            const double high = std::hypot(q.uy - y * q.uw, q.vy - y * q.vw) * r / closest + 1.0;
            across[i].add(x - wide);
            across[i].add(x + wide);
            down[i].add(y - high);
            down[i].add(y + high);
        }
    });
    Range w, x, y;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (parts[i].nodes.empty()) continue;
        for (const auto& [to, from] : {std::pair{&w, &depth[i]}, {&x, &across[i]}, {&y, &down[i]}}) {
            to->add(from->low);
            to->add(from->high);
        }
    }
    const auto edge = [](double v) { return static_cast<float>(std::clamp(v, -1e9, 1e9)); };
    all.bounds = {edge(x.low), edge(y.low), edge(x.high), edge(y.high)};

    const bool flat = all_flat(parts, frame.zoom);
    // 並べる順。order = 部品の番号 (parts を順につないだもの)
    std::vector<uint> order, soft;
    std::vector<const Piece*> source(total);
    for (std::size_t i = 0; i < parts.size(); ++i) {
        for (std::size_t k = 0; k < parts[i].pieces.size(); ++k) source[first_piece[i] + k] = &parts[i].pieces[k];
    }
    struct Placed {
        double nearness;
        uint first, count;
        uint copy;
    };
    std::vector<Placed> sections;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (flat && overlap != Overlap::Line) {  // 同じ面の上のコピーは、コピーの順に重ねる
            if (!parts[i].pieces.empty()) sections.push_back({0.0, static_cast<uint>(first_piece[i]), static_cast<uint>(parts[i].pieces.size()), static_cast<uint>(i)});
            continue;
        }
        for (const SpaceSection& s : parts[i].sections) sections.push_back({s.nearness, static_cast<uint>(first_piece[i]) + s.first, s.count, static_cast<uint>(i)});
    }
    if (overlap != Overlap::Line && !flat) {
        std::stable_sort(sections.begin(), sections.end(), [](const Placed& a, const Placed& b) { return a.nearness < b.nearness; });
    }
    const auto push = [&](uint piece, uint kind, uint rank) {
        Piece p = *source[piece];
        p.kind |= kind;
        all.pieces.push_back(p);
        all.ranks.push_back(rank);
        if (kind == 0 && density(p, all.nodes) > 1.0f / 512.0f) all.bodies.push_back(static_cast<std::uint32_t>(all.pieces.size() - 1));
    };
    const auto push_bands = [&](uint piece, uint rank) {
        push(piece, expand::kSoft, rank);
        if (two_bands(*source[piece])) push(piece, expand::kSoft | expand::kSecond, rank);
    };
    all.pieces.reserve(total * 2 + total / 2);
    all.ranks.reserve(total * 2 + total / 2);
    all.bodies.reserve(total);

    // 奥行き → 深度。0〜1 に収め、順位の分を空けておく
    const double front = std::max(w.low + base_w, base_w * 1e-6 + 1e-3);
    double room = std::max(w.high + base_w - front, 0.0);
    room = std::max(room, front * 1e-3) * 1.02;
    const double back = front + room - room * 0.01;
    expand::DepthLook nearest{expand::kNearest, static_cast<float>(back - base_w), 0.0f, 0.0f};
    if (flat) {
        nearest.step = static_cast<float>(1.0 / static_cast<double>(total + 1));
    } else {
        nearest.scale = static_cast<float>((1.0 - kOrderShare) * front / room);
        nearest.step = static_cast<float>(kOrderShare / static_cast<double>(total + 1));
    }
    all.solid_depth = nearest;

    if (overlap == Overlap::Layers) {
        const std::size_t steps = std::bit_ceil(std::max<std::size_t>(sections.size(), 256));
        all.soft_depth = {expand::kRanked, 0.0f, 0.0f, static_cast<float>(1.0 / static_cast<double>(steps))};
        for (std::size_t k = 0; k < sections.size(); ++k) {
            const Placed& s = sections[k];
            // 1 つのまとまりの中は、平らな線と同じ: 濃い中身から、線の終わりの方を先に
            order.clear();
            for (uint i = s.count; i-- > 0;) order.push_back(s.first + i);
            std::stable_sort(order.begin(), order.end(), [&](uint a, uint b) { return density(*source[a], all.nodes) > density(*source[b], all.nodes); });
            for (const uint i : order) push(i, 0, static_cast<uint>(k));
            for (const uint i : order) push_bands(i, static_cast<uint>(k));
        }
        return;
    }

    // 濃さ 1 の中身は、深度だけで前後が決まる
    for (uint i = 0; i < total; ++i) {
        if (is_solid(*source[i], all.nodes)) push(i, 0, i);
    }
    all.solid = all.pieces.size();
    if (overlap == Overlap::Line) {
        all.soft_depth = {expand::kDensest, 0.0f, 0.0f, 0.0f};
        order.clear();
        for (uint i = static_cast<uint>(total); i-- > 0;) order.push_back(i);
        std::stable_sort(order.begin(), order.end(), [&](uint a, uint b) { return density(*source[a], all.nodes) > density(*source[b], all.nodes); });
        for (const uint i : order) {
            if (!is_solid(*source[i], all.nodes)) push(i, 0, i);
        }
        for (const uint i : order) push_bands(i, i);
        return;
    }
    all.soft_depth = nearest;
    for (const Placed& s : sections) {
        for (uint i = s.first; i < s.first + s.count; ++i) {
            if (!is_solid(*source[i], all.nodes)) push(i, 0, i);
        }
        for (uint i = s.first; i < s.first + s.count; ++i) push_bands(i, i);
    }
}

expand::SpaceCorner space_corner(const SpaceMesh& mesh, const StrokeStyle& style, std::size_t piece, unsigned corner, float soft) {
    const Piece& p = mesh.pieces[piece];
    const uint next = is_body(p) ? p.next : p.node;
    return expand::expand_in_space(p, mesh.nodes[p.node], mesh.nodes[next], mesh.places[p.node], mesh.places[next], mesh.base_w, corner, look_of(style, soft));
}

}  // namespace stroke
