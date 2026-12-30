#pragma once
// 形のモーフ (docs/s3-path-edit.md)。2 つのパスの間の形を作る
#include "stroke/path.hpp"

namespace stroke {

// t = 0 で a、1 で b とちょうど同じ形。
// 点の数が同じ線は、点どうしをまっすぐ動かす。違う線は、形を変えずに点を足して数をそろえてから動かす
Path morph_path(const Path& a, const Path& b, double t);

}  // namespace stroke
