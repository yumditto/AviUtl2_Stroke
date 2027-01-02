#include "stroke/svg.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include "nanosvg.h"
#include "stroke/outline.hpp"

namespace stroke {

namespace {

bool is_on(const NSVGpaint& p) { return p.type != NSVG_PAINT_NONE && p.type != NSVG_PAINT_UNDEF; }
bool has_line(const NSVGshape& s) { return is_on(s.stroke) && std::isfinite(s.strokeWidth) && s.strokeWidth > 0.0f; }
bool painted(const NSVGshape& s) { return (s.flags & NSVG_FLAGS_VISIBLE) != 0 && (is_on(s.fill) || has_line(s)); }

void add_shape(Path& out, const NSVGshape& s, int letter) {
    const std::size_t first = out.size();
    for (const NSVGpath* p = s.paths; p; p = p->next) {
        if (p->npts < 4) continue;
        const auto at = [&](int i) { return Vec3{p->pts[i * 2], p->pts[i * 2 + 1], 0.0}; };
        bool usable = true;
        for (int i = 0; i < p->npts * 2; ++i) usable = usable && std::isfinite(p->pts[i]) && std::abs(p->pts[i]) < 1.0e6f;
        if (!usable) continue;
        ContourBuilder line;
        line.move_to(at(0));
        for (int i = 1; i + 2 < p->npts; i += 3) line.cubic_to(at(i), at(i + 1), at(i + 2));
        Contour c = line.finish(p->closed != 0);
        c.letter = letter;
        c.even_odd = s.fillRule == NSVG_FILLRULE_EVENODD;
        out.push_back(std::move(c));
    }
    std::reverse(out.begin() + static_cast<std::ptrdiff_t>(first), out.end());  // NanoSVG は、後に書いた線を先に並べる
}

}  // namespace

SvgLines read_svg(const std::string& text) {
    SvgLines out;
    if (text.find("<svg") == std::string::npos) return out;
    std::vector<char> buffer(text.begin(), text.end());  // NanoSVG は、渡した文字列を書き換える
    buffer.push_back('\0');
    const std::unique_ptr<NSVGimage, void (*)(NSVGimage*)> image(nsvgParse(buffer.data(), "px", 96.0f), nsvgDelete);
    if (!image) return out;
    out.ok = true;
    out.has_text = text.find("<text") != std::string::npos;
    int count = 0;
    for (const NSVGshape* s = image->shapes; s; s = s->next) {
        if (!painted(*s)) {  // アイコンの、大きさだけを決める透明な四角など
            ++out.skipped;
            continue;
        }
        add_shape(out.path, *s, count++);
        out.paints.push_back({is_on(s->fill), has_line(*s) ? s->strokeWidth : 0.0});
    }
    const Extent e = extent_of(out.path);
    const double size = std::max(e.width(), e.height());
    if (!(size > 0.0)) {
        out.path.clear();
        out.paints.clear();
        return out;
    }
    for (SvgPaint& p : out.paints) p.line /= size;
    const Vec3 middle{(e.left + e.right) * 0.5, (e.top + e.bottom) * 0.5, 0.0};
    for (Contour& c : out.path) {
        for (PathPoint& p : c.points) {
            set_position(p, (position(p) - middle) * (1.0 / size));
            set_in_handle(p, in_handle(p) * (1.0 / size));
            set_out_handle(p, out_handle(p) * (1.0 / size));
        }
    }
    return out;
}

Path scaled(const Path& path, double scale) {
    Path out = path;
    const float k = static_cast<float>(scale);
    for (Contour& c : out) {
        for (PathPoint& p : c.points) {
            for (float* v : {&p.x, &p.y, &p.z, &p.ix, &p.iy, &p.iz, &p.ox, &p.oy, &p.oz}) *v *= k;
        }
    }
    return out;
}

}  // namespace stroke
