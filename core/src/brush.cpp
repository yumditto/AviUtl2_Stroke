// 画像ブラシ: 線のどこに、画像の何枚目が来るか (docs/s8-paint-marks-brush.md)
#include <algorithm>
#include <cmath>
#include <utility>

#include "line_slice.hpp"
#include "stroke/bezier.hpp"

namespace stroke::slicing {

namespace {

constexpr double kLeastLength = 0.25;  // 画像 1 枚の、一番短い長さ (px)
constexpr double kLeastCut = 24.0;     // 線をまとまりに切る長さの、一番短いもの (px)
constexpr double kMostImages = 20000;  // 1 本の線に「並べる」画像の数の上限

// total の中にちょうど収まるように、unit を少しだけ変える
double fitted(double unit, double total) { return total > 0.0 ? total / std::max(std::round(total / unit), 1.0) : unit; }

// 長いまっすぐな所の、角から少し離れた場所に点を足す。描く側は、角でない点で線をまとまりに切り、まとまりどうしを重ねるので、
// 点が角にしか無い線でも、自分と交わる所で画像が正しく重なる
std::vector<FlatPoint> with_cuts(const std::vector<FlatPoint>& pts, double width) {
    std::vector<FlatPoint> out;
    out.reserve(pts.size());
    for (std::size_t i = 0; i < pts.size(); ++i) {
        out.push_back(pts[i]);
        if (i + 1 == pts.size()) break;
        const FlatPoint &a = pts[i], &b = pts[i + 1];
        const double length = b.s - a.s, away = std::max(width * std::max(a.width, b.width), kLeastCut) * 1.5;
        if (!(length > away * 3.0)) continue;
        for (const double s : {a.s + away, b.s - away}) {
            const double t = (s - a.s) / length;
            FlatPoint c = between(a, b, s);
            c.at_in = c.at_out = a.at_out + (b.at_in - a.at_out) * t;
            c.reel_in = c.reel_out = a.reel_out + (b.reel_in - a.reel_out) * t;
            c.fade = a.fade;
            out.push_back(c);
        }
    }
    return out;
}

}  // namespace

double reel_at(const BrushLook& brush, double at, double total, bool ring) {
    double unit = std::max(brush.length, kLeastLength);
    if (brush.fit == BrushFit::Stretch) {
        unit = std::max(total, 1e-9);
    } else if (brush.fit == BrushFit::Place) {
        unit = std::max({brush.pitch, kLeastLength, total / kMostImages});
        // 線の端や閉じ目で、画像が半端に切れないようにする。見えている範囲から数えるときは、長さが変わるたびに全部が動いてしまうので、しない
        if (brush.along != Along::Visible) unit = fitted(unit, total);
    } else if (ring) {
        unit = fitted(unit, total);  // 閉じ目で、絵が続くように
    }
    return at / unit - brush.shift;
}

void add_line(std::vector<FlatContour>& out, FlatContour line, const BrushLook& brush) {
    if (!brush.on || brush.fit != BrushFit::Place) {
        if (brush.on) line.points = with_cuts(line.points, brush.width);
        out.push_back(std::move(line));
        return;
    }
    const std::vector<FlatPoint>& pts = line.points;
    const double length = pts.back().s, half = std::max(brush.length, kLeastLength) * 0.5;
    for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
        const FlatPoint &a = pts[i], &b = pts[i + 1];
        const double span = b.reel_in - a.reel_out;
        if (!(span > 1e-12) || !(b.s > a.s)) continue;
        // 画像 1 枚ずつのます目の、真ん中に置く
        for (double k = std::ceil(a.reel_out - 0.5); k + 0.5 < b.reel_in; k += 1.0) {
            const double t = (k + 0.5 - a.reel_out) / span, s = a.s + (b.s - a.s) * t;
            FlatPoint c = between(a, b, s);
            // 線の端に近いものは小さくする。トリムやずらしを動かしたときに、急に現れたり消えたりしない
            const double room = line.closed ? 1.0 : std::min(s, length - s) / (b.s - a.s) * span;
            const double size = std::clamp(room * 2.0 + 1e-6, 0.0, 1.0);
            if (size < 1e-3) continue;
            c.at_in = c.at_out = a.at_out + (b.at_in - a.at_out) * t;
            c.fade = a.fade;
            Vec3 along = brush.follow ? c.out : Vec3{1, 0, 0};
            const double flat = std::hypot(along.x, along.y);
            const Vec3 side = flat > 1e-6 ? Vec3{-along.y / flat, along.x / flat, 0.0} : Vec3{0, 1, 0};  // オブジェクトの面の上で、進む向きの右
            along = along * std::cos(brush.angle) + side * std::sin(brush.angle);
            const Vec3 reach = along * (half * c.width * size);
            c.width *= size;
            c.in = c.out = along;
            if (!(norm(reach) > 1e-6)) continue;
            FlatPoint start = c, end = c;
            start.p = c.p - reach;
            end.p = c.p + reach;
            start.s = 0.0;
            end.s = norm(reach) * 2.0;
            start.reel_in = start.reel_out = 0.0;
            end.reel_in = end.reel_out = 1.0;
            FlatContour image;
            image.points = {start, end};
            image.line = line.line;
            image.letter = line.letter;
            image.image = true;
            out.push_back(std::move(image));
        }
    }
}

}  // namespace stroke::slicing
