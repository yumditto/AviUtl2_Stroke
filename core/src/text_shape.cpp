#include "stroke/text_shape.hpp"

#include <algorithm>
#include <cmath>

namespace stroke {

Path place_text(const TextShape& shape, const TextPlace& place) {
    Path out;
    const auto sane = [](double v, double most) { return std::isfinite(v) ? std::clamp(v, -most, most) : 0.0; };
    const double k = std::max(sane(place.size, 1e5), 0.0) / kTextEm, spacing = sane(place.spacing, 1e5), leading = sane(place.leading, 1e5);
    if (!(k > 0.0) || shape.lines.empty()) return out;
    const double height = shape.height * k + leading * static_cast<double>(shape.lines.size() - 1);
    int letter = 0;
    for (const TextLetter& l : shape.letters) {
        if (l.line >= shape.lines.size() || l.outline.empty()) continue;
        const TextLine& line = shape.lines[l.line];
        const double width = line.width * k + spacing * std::max(line.count - 1, 0);
        const double left = place.align == TextAlign::Left ? 0.0 : place.align == TextAlign::Center ? -width * 0.5 : -width;
        const double x = left + spacing * l.place, y = line.baseline * k + leading * static_cast<double>(l.line) - height * 0.5;
        for (const Contour& c : l.outline) {
            Contour moved = c;
            moved.letter = letter;
            for (PathPoint& p : moved.points) {
                p.x = static_cast<float>(p.x * k + x);
                p.y = static_cast<float>(p.y * k + y);
                for (float* v : {&p.ix, &p.iy, &p.ox, &p.oy}) *v = static_cast<float>(*v * k);
            }
            out.push_back(std::move(moved));
        }
        ++letter;
    }
    return out;
}

}  // namespace stroke
