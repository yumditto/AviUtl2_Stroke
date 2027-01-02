#include "stroke/space_mesh.hpp"

#include <algorithm>
#include <array>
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
    if (expand::is_sheet(p)) return 1.0;
    return kind == expand::kMiter ? std::max(style.miter_limit, 1.0f) : kind == expand::kSquare ? 1.5 : 1.0;
}

// 帯を重ねなくてよい、濃さが 1 の中身か
bool is_solid(const Piece& p, const std::vector<Node>& nodes) {
    const auto full = [&](uint i) { return nodes[i].strength * nodes[i].fade >= 0.9999f; };
    const bool soft_end = (p.clip_start | p.clip_end) != 0u && (p.kind & expand::kHardClip) == 0u;
    if (expand::is_sheet(p)) return (p.kind & 255u) == expand::kFill && full(p.node) && full(p.next) && full(p.first);
    return !soft_end && full(p.node) && (!is_body(p) || full(p.next));
}

float density(const Piece& p, const std::vector<Node>& nodes) {
    const float a = nodes[p.node].strength * nodes[p.node].fade;
    return is_body(p) ? std::min(a, nodes[p.next].strength * nodes[p.next].fade) : a;
}

// 縁の帯の部品がいくつ要るか。面 (塗りと飾り) は、三角形には要らず、縁 (kRim) はそれ自体が帯
std::uint8_t count_bands(const Piece& p) {
    const uint kind = p.kind & 255u;
    if (kind == expand::kFill || kind == expand::kBrush) return 0;
    return kind == expand::kMiter || kind == expand::kSquare || (kind == expand::kArc && p.first + 2 < p.count) ? 2 : 1;
}

struct Range {
    double low = std::numeric_limits<double>::infinity(), high = -std::numeric_limits<double>::infinity();
    void add(double v) {
        low = std::min(low, v);
        high = std::max(high, v);
    }
};

// 全部の点が 1 つの面に乗っているか。x・y は zoom で割って、オブジェクトの長さにそろえる。
// 面に固定した帯と、ねじれる帯では、線の縁も同じ面に乗っていなければならない。skip 個ごとの点だけを見る
bool all_flat(std::span<const SpacePart> parts, double zoom, std::size_t skip) {
    const double by = 1.0 / std::max(zoom, 1e-9);
    const auto each = [&](const auto& visit) {
        std::size_t i = 0;
        for (const SpacePart& part : parts) {
            for (; i < part.places.size(); i += skip) {
                const Place& q = part.places[i];
                const double r = part.nodes[i].radius;
                const Vec3 p{q.x * by, q.y * by, q.w};
                visit(p);
                if (part.on_screen) continue;
                visit(p + Vec3{q.ux * by, q.uy * by, q.uw} * r);
                visit(p + Vec3{q.vx * by, q.vy * by, q.vw} * r);
            }
            i -= part.places.size();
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

SpacePart build_space_part(const std::vector<SpaceLine>& lines, const StrokeStyle& style, double tolerance, const SpaceFrame& frame, std::span<const SpaceFill> fills,
                           const Marks* marks) {
    SpacePart part;
    building::MeshBuilder<building::SpacePoint> builder(style, tolerance);
    std::size_t points = 0;
    for (const SpaceLine& line : lines) points += line.line.points.size();
    builder.reserve(points, lines.size());
    builder.places.reserve(points + lines.size() * 2);
    builder.base_w = frame.base_w;
    builder.depth_zoom = frame.zoom;
    builder.section_length = frame.section;
    builder.end_marks = marks;
    const auto fill = [&] {
        for (const SpaceFill& f : fills) {
            builder.add_fill(f.sheet, 1.0, [&](std::size_t i) { return f.fade[i]; }, [&](std::size_t i) { builder.places.push_back(builder.gpu_place(f.spots[i])); });
        }
    };
    if (!fills.empty()) builder.fill_section(fill);
    builder.add_all(lines);
    part.nodes = std::move(builder.mesh.nodes);
    part.places = std::move(builder.places);
    part.pieces = builder.take_pieces();
    part.sections.reserve(builder.sections.size());
    for (const auto& s : builder.sections) {
        if (s.count > 0) part.sections.push_back({s.nearness(), static_cast<std::uint32_t>(s.first), static_cast<std::uint32_t>(s.count), s.under});
    }
    // 塗りは、自分の線の一番奥より、さらに奥にあるものとして並べる
    double farthest = std::numeric_limits<double>::infinity();
    for (const SpaceSection& s : part.sections) farthest = s.under ? farthest : std::min(farthest, s.nearness);
    for (SpaceSection& s : part.sections) {
        if (s.under && std::isfinite(farthest)) s.nearness = farthest;
        else if (s.under && !part.places.empty()) s.nearness = 1.0 / std::max(part.places.front().w + frame.base_w, 1e-6);
    }
    part.on_screen = !lines.empty() && lines.front().on_screen;
    return part;
}

void SpaceMesh::clear() {
    nodes.clear();
    places.clear();
    pieces.clear();
    ranks.clear();
    solid = 0;
    bounds = {};
}

// 描く順のまとまり。Overlap::Layers と Solid では奥から (「やわらか」の StrokeStyle::front_first() では手前から)
struct Block {
    double nearness = 0;
    std::size_t part = 0;
    uint first = 0, count = 0;     // part の中の部品
    std::size_t piece = 0;         // 書き込む場所
};

// 部品の、一番後ろの点 (奥行きを比べるため)
uint last_node(const Piece& p) { return expand::is_sheet(p) ? p.node : p.next; }

// 「やわらか」の線で、続きのまとまりとの間にほかのまとまりが挟まる所に、SOFT_CUT_A・B を付ける
void cut_apart(std::vector<Piece>& pieces, std::span<const SpacePart> parts, const std::vector<Block>& blocks) {
    // 部品ごとの、まとまりの順 (描く順での番号)
    std::vector<std::vector<std::size_t>> rows(parts.size());
    for (std::size_t k = 0; k < blocks.size(); ++k) rows[blocks[k].part].push_back(k);
    for (std::size_t i = 0; i < parts.size(); ++i) {
        std::vector<std::size_t>& row = rows[i];
        std::sort(row.begin(), row.end(), [&](std::size_t a, std::size_t b) { return blocks[a].first < blocks[b].first; });
        const auto split = [&](std::size_t before, std::size_t after) {
            const Block &a = blocks[before], &b = blocks[after];
            if (std::max(before, after) - std::min(before, after) == 1) return;
            const Piece &last = parts[i].pieces[a.first + a.count - 1], &first = parts[i].pieces[b.first];
            // まとまりの中は、線の順か、その逆の順に並んでいる
            for (const std::size_t at : {a.piece, a.piece + a.count - 1}) {
                if (pieces[at].node == last.node) pieces[at].kind |= expand::kSoftCutB;
            }
            for (const std::size_t at : {b.piece, b.piece + b.count - 1}) {
                if (pieces[at].node == first.node) pieces[at].kind |= expand::kSoftCutA;
            }
        };
        std::size_t start = 0;  // 今の線の、初めのまとまり
        for (std::size_t k = 0; k < row.size(); ++k) {
            const Block& b = blocks[row[k]];
            const Piece& last = parts[i].pieces[b.first + b.count - 1];
            if (k + 1 < row.size() && parts[i].pieces[blocks[row[k + 1]].first].node == last.next) {
                split(row[k], row[k + 1]);
                continue;
            }
            const uint end = last.kind & (expand::kSoftRoundB | expand::kSoftHardB);
            const bool closed = end == 0u || end == (expand::kSoftRoundB | expand::kSoftHardB);
            if (closed && start != k) split(row[k], row[start]);
            start = k + 1;
        }
    }
}

void arrange(SpaceMesh& all, std::span<SpacePart> parts, const StrokeStyle& style, Overlap overlap, const SpaceFrame& frame, std::size_t workers) {
    const double base_w = frame.base_w;
    all.overlap = overlap;
    all.base_w = static_cast<float>(base_w);
    // 点は、コピーの順につなぐ
    std::vector<std::size_t> first_node{0}, first_piece{0};
    for (const SpacePart& part : parts) {
        first_node.push_back(first_node.back() + part.nodes.size());
        first_piece.push_back(first_piece.back() + part.pieces.size());
    }
    const std::size_t total = first_piece.back();
    if (total == 0) return all.clear();
    // 大きさを変えるだけで、前の中身を消さない (何 MB もあるので、消すのにも時間が掛かる)
    all.nodes.resize(first_node.back());
    all.places.resize(first_node.back());
    std::vector<Range> depth(parts.size()), across(parts.size()), down(parts.size());
    // 部品ごとに、描く順を決めるための値
    struct Trait {
        float density;
        bool solid, inside;  // inside = 中身がある (面の縁の帯には無い)
        std::uint8_t bands;
    };
    std::vector<std::vector<Trait>> traits(parts.size());
    share_work(parts.size(), workers, [&](std::size_t i) {
        SpacePart& part = parts[i];
        const uint base = static_cast<uint>(first_node[i]);
        std::vector<float> reach(part.nodes.size(), 1.0f);
        traits[i].reserve(part.pieces.size());
        for (Piece& p : part.pieces) {
            traits[i].push_back({density(p, part.nodes), is_solid(p, part.nodes), (p.kind & expand::kSoft) == 0u, count_bands(p)});
            reach[p.node] = std::max(reach[p.node], static_cast<float>(reach_of(p, style)));
            if (expand::is_brush(p)) {
                for (const uint n : {p.node, p.next}) reach[n] = std::max(reach[n], part.nodes[n].z);
            }
            if (!is_body(p) && !style.trace && !expand::is_sheet(p)) p.next = p.node;
            expand::shift_nodes(p, base);
        }
        const auto length = [](double a, double b) { return std::sqrt(a * a + b * b); };
        for (std::size_t k = 0; k < part.nodes.size(); ++k) {
            Node n = part.nodes[k];
            n.copy = static_cast<float>(i);
            all.nodes[base + k] = n;
            const Place& q = part.places[k];
            all.places[base + k] = q;
            const double r = static_cast<double>(n.radius) * reach[k], w = q.w + base_w;
            const double tilt = length(q.uw, q.vw) * r;
            depth[i].add(q.w - tilt);
            depth[i].add(q.w + tilt);
            // 縁までの長さ。奥行きの違いで大きく写る分も入れる
            const double closest = std::max(w - tilt, w * 0.25), x = q.x / w, y = q.y / w;
            const double wide = length(q.ux - x * q.uw, q.vx - x * q.vw) * r / closest + 1.0;
            const double high = length(q.uy - y * q.uw, q.vy - y * q.vw) * r / closest + 1.0;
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

    // とびとびの点だけで立体と分かれば、残りは見なくてよい
    const std::size_t skip = all.nodes.size() / 1000 + 1;
    const bool flat = (skip == 1 || all_flat(parts, frame.zoom, skip)) && all_flat(parts, frame.zoom, 1);

    // 奥行き → 深度。0〜1 に収め、順位の分を空けておく
    const double front = std::max(w.low + base_w, base_w * 1e-6 + 1e-3);
    all.front_w = static_cast<float>(front);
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

    std::vector<Block> blocks;
    const bool front_first = style.front_first();
    for (std::size_t k = 0; k < parts.size(); ++k) {
        const std::size_t i = front_first ? parts.size() - 1 - k : k;
        const uint count = static_cast<uint>(parts[i].pieces.size());
        if (count == 0) continue;
        // 同じ面の上のコピーは、コピーの順に重ねる
        if (!style.brush && (flat || (overlap == Overlap::Line && !style.soft))) {
            uint below = 0;  // 塗りは初めに並んでいる
            for (const SpaceSection& s : parts[i].sections) below = s.under ? s.first + s.count : below;
            const Block fill{0.0, i, 0, below}, line{0.0, i, below, count - below};
            for (const Block& b : front_first ? std::array{line, fill} : std::array{fill, line}) {
                if (b.count > 0) blocks.push_back(b);
            }
        } else {  // 塗りは、手前から並べるときは線の後、奥から並べるときは線の前
            for (const bool under : {!front_first, front_first}) {
                for (const SpaceSection& s : parts[i].sections) {
                    if (s.under == under) blocks.push_back({s.nearness, i, s.first, s.count});
                }
            }
        }
    }
    if ((overlap != Overlap::Line || style.soft) && !flat) {
        // 「やわらか」は深度を使わないので、ぴったり重なるコピー (180 度回した円など) が、計算の誤差で入れ替わらないように、わずかな差は同じとみなす
        if (style.soft) {
            for (Block& b : blocks) b.nearness = std::round(b.nearness * base_w * 1e6);
        }
        std::stable_sort(blocks.begin(), blocks.end(), [&](const Block& a, const Block& b) { return front_first ? a.nearness > b.nearness : a.nearness < b.nearness; });
    }

    if (style.soft) {
        // 深度は使わず、奥から順に重ねる。まとまりの中は線の順で、奥へ向かうまとまりだけ、逆の順。
        // front_first なら、線が逆に並んでいて、手前から順に描く。どちらも、奥行きが変わらないまとまりでは、並んでいる順のまま
        all.solid = 0;
        all.ranks.clear();
        all.pieces.resize(total);
        std::size_t piece = 0;
        for (Block& b : blocks) {
            b.piece = piece;
            piece += b.count;
        }
        share_work(blocks.size(), workers, [&](std::size_t k) {
            const Block& b = blocks[k];
            const SpacePart& part = parts[b.part];
            const Piece* const from = part.pieces.data() + b.first;
            const uint base = static_cast<uint>(first_node[b.part]);
            const float start = part.places[from[0].node - base].w, end = part.places[last_node(from[b.count - 1]) - base].w;
            const bool away = !flat && (front_first ? end < start : end > start);
            for (uint i = 0; i < b.count; ++i) all.pieces[b.piece + i] = from[away ? b.count - 1 - i : i];
        });
        if (!flat) cut_apart(all.pieces, parts, blocks);
        return;
    }

    // 濃さ 1 の中身は、深度だけで前後が決まるので、初めにまとめて描く。その後が、残りの中身と縁の帯
    const bool layers = overlap == Overlap::Layers;
    std::vector<std::size_t> first_solid{0};
    for (const std::vector<Trait>& t : traits) {
        first_solid.push_back(first_solid.back() + (layers ? 0 : static_cast<std::size_t>(std::count_if(t.begin(), t.end(), [](const Trait& v) { return v.solid; }))));
    }
    all.solid = first_solid.back();
    std::size_t pieces = all.solid;
    for (Block& b : blocks) {
        b.piece = pieces;
        for (uint i = b.first; i < b.first + b.count; ++i) {
            const Trait& t = traits[b.part][i];
            pieces += t.bands;
            if (t.inside && (layers || !t.solid)) ++pieces;
        }
    }
    all.pieces.resize(pieces);
    all.ranks.resize(pieces);

    const auto put = [&](Block& to, uint i, uint kind, uint rank) {
        Piece p = parts[to.part].pieces[i];
        p.kind |= kind;
        all.pieces[to.piece] = p;
        all.ranks[to.piece] = rank;
        ++to.piece;
    };
    const auto put_bands = [&](Block& to, uint i, uint rank) {
        if (traits[to.part][i].bands > 0) put(to, i, expand::kSoft, rank);
        if (traits[to.part][i].bands > 1) put(to, i, expand::kSoft | expand::kSecond, rank);
    };
    if (!layers) {
        share_work(parts.size(), workers, [&](std::size_t i) {
            Block to{0.0, i, 0, 0, first_solid[i]};
            for (uint k = 0; k < parts[i].pieces.size(); ++k) {
                if (traits[i][k].solid) put(to, k, 0, static_cast<uint>(first_piece[i]) + k);
            }
        });
    }
    if (overlap == Overlap::Solid) {
        all.soft_depth = nearest;
        share_work(blocks.size(), workers, [&](std::size_t k) {
            Block b = blocks[k];
            const uint base = static_cast<uint>(first_piece[b.part]);
            for (uint i = b.first; i < b.first + b.count; ++i) {
                if (traits[b.part][i].inside && !traits[b.part][i].solid) put(b, i, 0, base + i);
            }
            for (uint i = b.first; i < b.first + b.count; ++i) put_bands(b, i, base + i);
        });
        return;
    }
    // 1 つのまとまりの中は、平らな線と同じ: 濃い中身から、線の終わりの方を先に
    if (layers) {
        const std::size_t steps = std::bit_ceil(std::max<std::size_t>(blocks.size(), 256));
        all.soft_depth = {expand::kRanked, 0.0f, 0.0f, static_cast<float>(1.0 / static_cast<double>(steps))};
    } else {
        all.soft_depth = {expand::kDensest, 0.0f, 0.0f, 0.0f};
    }
    share_work(blocks.size(), workers, [&](std::size_t k) {
        Block b = blocks[k];
        const std::vector<Trait>& t = traits[b.part];
        const uint base = static_cast<uint>(first_piece[b.part]);
        std::vector<uint> order;
        order.reserve(b.count);
        for (uint i = b.count; i-- > 0;) order.push_back(b.first + i);
        const auto denser = [&](uint i, uint j) { return t[i].density > t[j].density; };
        if (!std::is_sorted(order.begin(), order.end(), denser)) std::stable_sort(order.begin(), order.end(), denser);
        for (const uint i : order) {
            if (t[i].inside && (layers || !t[i].solid)) put(b, i, 0, layers ? static_cast<uint>(k) : base + i);
        }
        for (const uint i : order) put_bands(b, i, layers ? static_cast<uint>(k) : base + i);
    });
}

expand::SpaceCorner space_corner(const SpaceMesh& mesh, const StrokeStyle& style, std::size_t piece, unsigned corner, float soft) {
    const Piece& p = mesh.pieces[piece];
    const expand::CornerNodes at = expand::corner_nodes(p, corner);
    return expand::expand_in_space(p, mesh.nodes[at.a], mesh.nodes[at.b], mesh.places[at.a], mesh.places[at.b], mesh.base_w, corner, look_of(style, soft));
}

}  // namespace stroke
