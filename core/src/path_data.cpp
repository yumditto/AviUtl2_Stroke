#include "stroke/path_data.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

namespace stroke {

namespace {

// 座標の上限。これより大きい値は壊れたデータとみなす (float で 1px 未満を表せる範囲)
constexpr float kMaxCoordinate = 1.0e6f;

bool usable(float v) { return std::isfinite(v) && std::abs(v) <= kMaxCoordinate; }

bool usable(const PathPoint& p) {
    const float values[] = {p.x, p.y, p.z, p.ix, p.iy, p.iz, p.ox, p.oy, p.oz, p.width, p.twist};
    return std::all_of(std::begin(values), std::end(values), [](float v) { return usable(v); });
}

// 問題が無ければ out に写しが入る。渡されたポインタの並び (アラインメント) は当てにしない
PathProblem read(const void* data, std::size_t size, PathData& out) {
    if (!data) return PathProblem::Missing;
    if (size != sizeof(PathData)) return PathProblem::Size;
    std::memcpy(&out, data, sizeof(PathData));
    if (out.version != kPathVersion) return PathProblem::Version;
    if (out.count > kMaxPathPoints) return PathProblem::Count;
    if (!std::all_of(out.points, out.points + out.count, [](const PathPoint& p) { return usable(p); })) return PathProblem::NotFinite;
    return PathProblem::None;
}

}  // namespace

PathProblem check_path_data(const void* data, std::size_t size) {
    PathData copy;
    return read(data, size, copy);
}

PathProblem load_path_data(const void* data, std::size_t size, PathData& out) {
    const PathProblem problem = read(data, size, out);
    if (problem != PathProblem::None) out = PathData{};
    return problem;
}

bool move_point(PathData& path, std::uint32_t index, float x, float y) {
    if (index >= path.count || index >= kMaxPathPoints || !usable(x) || !usable(y)) return false;
    path.points[index].x = x;
    path.points[index].y = y;
    path.selected = index;
    return true;
}

}  // namespace stroke
