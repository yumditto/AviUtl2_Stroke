#include "stroke/stroke_mesh.hpp"

#include <algorithm>

#include "mesh_builder.hpp"

namespace stroke {

using building::Node;
using building::Piece;
using building::uint;

StrokeMesh build_mesh(const std::vector<FlatContour>& lines, const StrokeStyle& style, double tolerance) {
    building::MeshBuilder<building::Point> builder(style, tolerance);
    std::size_t points = 0;
    for (const FlatContour& line : lines) points += line.points.size();
    builder.reserve(points, lines.size());
    for (const FlatContour& line : lines) builder.add(line);
    return builder.finish(style);
}

expand::Look look_of(const StrokeStyle& style, float soft) {
    return {static_cast<uint>(style.pen), style.clip_miter ? 1u : 0u, std::max(style.miter_limit, 1.0f), soft};
}

expand::Corner mesh_corner(const StrokeMesh& mesh, const StrokeStyle& style, std::size_t piece, unsigned corner) {
    const Piece& p = mesh.pieces[piece];
    return expand::expand_piece(p, mesh.nodes[p.node], mesh.nodes[(p.kind & 255u) == expand::kBody ? p.next : p.node], corner, look_of(style, 0.0f));
}

}  // namespace stroke
