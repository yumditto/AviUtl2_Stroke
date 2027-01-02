#include "stroke/stroke_mesh.hpp"

#include <algorithm>

#include "mesh_builder.hpp"

namespace stroke {

using building::Node;
using building::Piece;
using building::uint;

StrokeMesh build_mesh(const std::vector<FlatContour>& lines, const StrokeStyle& style, double tolerance) { return build_mesh(lines, style, tolerance, Extras{}); }

StrokeMesh build_mesh(const std::vector<FlatContour>& lines, const StrokeStyle& style, double tolerance, const Extras& extras) {
    building::MeshBuilder<building::Point> builder(style, tolerance);
    builder.end_marks = extras.marks;
    std::size_t points = 0;
    for (const FlatContour& line : lines) points += line.points.size();
    builder.reserve(points, lines.size());
    // 塗りは線の下。「やわらか」は部品の順に描くので、手前から描くときは最後にする
    const auto fill = [&] {
        for (const FillShape& f : extras.fills) builder.add_fill(f.sheet, f.fade, [](std::size_t) { return 1.0; }, [](std::size_t) {});
    };
    if (!style.front_first()) fill();
    builder.add_all(lines);
    if (style.front_first()) fill();
    return builder.finish(style);
}

expand::Look look_of(const StrokeStyle& style, float soft) {
    return {static_cast<uint>(style.pen), style.clip_miter ? 1u : 0u, std::max(style.miter_limit, 1.0f), soft};
}

expand::Corner mesh_corner(const StrokeMesh& mesh, const StrokeStyle& style, std::size_t piece, unsigned corner) {
    const Piece& p = mesh.pieces[piece];
    const expand::CornerNodes at = expand::corner_nodes(p, corner);
    return expand::expand_piece(p, mesh.nodes[at.a], mesh.nodes[at.b], corner, look_of(style, 0.0f));
}

}  // namespace stroke
