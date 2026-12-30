#include "stroke/gradient.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <numbers>

#include "stroke/color.hpp"

namespace stroke {

namespace {

constexpr double kPi = std::numbers::pi;

struct Vec {
    double x = 0, y = 0, z = 0;
};
Vec mix(const Vec& a, const Vec& b, double t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t}; }

double to_linear(double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); }

// Oklab (Björn Ottosson, https://bottosson.github.io/posts/oklab/)。リニアの sRGB との変換
Vec to_oklab(const Vec& c) {
    const double l = std::cbrt(0.4122214708 * c.x + 0.5363325363 * c.y + 0.0514459929 * c.z);
    const double m = std::cbrt(0.2119034982 * c.x + 0.6806995451 * c.y + 0.1073969566 * c.z);
    const double s = std::cbrt(0.0883024619 * c.x + 0.2817188376 * c.y + 0.6299787005 * c.z);
    return {0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s, 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
            0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s};
}
Vec from_oklab(const Vec& c) {
    const double l = c.x + 0.3963377774 * c.y + 0.2158037573 * c.z, m = c.x - 0.1055613458 * c.y - 0.0638541728 * c.z,
                 s = c.x - 0.0894841775 * c.y - 1.2914855480 * c.z;
    const double l3 = l * l * l, m3 = m * m * m, s3 = s * s * s;
    return {4.0767416621 * l3 - 3.3077115913 * m3 + 0.2309699292 * s3, -1.2684380046 * l3 + 2.6097574011 * m3 - 0.3413193965 * s3,
            -0.0041960863 * l3 - 0.7034186147 * m3 + 1.7076147010 * s3};
}

// 色相は 0〜1、彩度・明度も 0〜1 (sRGB の値から)
Vec to_hsl(const Vec& c) {
    const double hi = std::max({c.x, c.y, c.z}), lo = std::min({c.x, c.y, c.z}), d = hi - lo, l = (hi + lo) * 0.5;
    if (d < 1e-9) return {0.0, 0.0, l};
    const double s = d / (1.0 - std::abs(2.0 * l - 1.0));
    double h = hi == c.x ? (c.y - c.z) / d : hi == c.y ? (c.z - c.x) / d + 2.0 : (c.x - c.y) / d + 4.0;
    h /= 6.0;
    return {h - std::floor(h), s, l};
}
Vec from_hsl(const Vec& c) {
    const double chroma = (1.0 - std::abs(2.0 * c.z - 1.0)) * c.y, h = (c.x - std::floor(c.x)) * 6.0;
    const auto one = [&](double shift) {
        double k = std::fmod(h + shift, 6.0);
        k = std::clamp(std::abs(k - 3.0) - 1.0, 0.0, 1.0);
        return c.z + chroma * (k - 0.5);
    };
    return {one(0.0), one(4.0), one(2.0)};
}

// 混ぜる空間での色。色相のある空間では、(色相 0〜1, 彩度, 明るさ)
struct Mixed {
    Vec c;
    double a = 1;
    bool gray = false;  // 色相が無い
};

bool has_hue(ColorMix m) { return m == ColorMix::Oklch || m == ColorMix::Hsl; }

Mixed enter(const ColorStop& s, ColorMix space, double hue) {
    Vec srgb{s.r / 255.0, s.g / 255.0, s.b / 255.0};
    if (hue != 0.0) {
        Vec hsl = to_hsl(srgb);
        hsl.x += hue;
        srgb = from_hsl(hsl);
    }
    const Vec linear{to_linear(srgb.x), to_linear(srgb.y), to_linear(srgb.z)};
    Mixed m;
    m.a = s.a / 255.0;
    switch (space) {
        case ColorMix::Oklab: m.c = to_oklab(linear); break;
        case ColorMix::Oklch: {
            const Vec lab = to_oklab(linear);
            const double chroma = std::hypot(lab.y, lab.z);
            m.gray = chroma < 1e-4;
            m.c = {std::atan2(lab.z, lab.y) / (2.0 * kPi), chroma, lab.x};
            break;
        }
        case ColorMix::Linear: m.c = linear; break;
        case ColorMix::Srgb: m.c = srgb; break;
        case ColorMix::Hsl:
            m.c = to_hsl(srgb);
            m.gray = m.c.y < 1e-6;
            break;
    }
    return m;
}

Rgba leave(const Mixed& m, ColorMix space) {
    Vec c = m.c;
    if (space == ColorMix::Oklab) c = from_oklab(c);
    if (space == ColorMix::Oklch) c = from_oklab({c.z, c.y * std::cos(2.0 * kPi * c.x), c.y * std::sin(2.0 * kPi * c.x)});
    if (space == ColorMix::Hsl) c = from_hsl(c);
    if (space == ColorMix::Srgb || space == ColorMix::Hsl) c = {to_linear(std::max(c.x, 0.0)), to_linear(std::max(c.y, 0.0)), to_linear(std::max(c.z, 0.0))};
    const auto one = [&](double v) { return static_cast<float>(std::clamp(v, 0.0, 1.0) * m.a); };  // 混ぜた色が sRGB の外へ出ることがある
    return {one(c.x), one(c.y), one(c.z), static_cast<float>(m.a)};
}

// 透明な側の色が混ざらないように、αを掛けてから混ぜる (色相だけは掛けない)
Mixed blend(const Mixed& a, const Mixed& b, double t, bool hue) {
    Mixed m;
    m.a = a.a + (b.a - a.a) * t;
    const double k = m.a > 0.0 ? b.a * t / m.a : t;
    m.c = mix(a.c, b.c, k);
    if (hue) {
        const double from = a.gray ? b.c.x : a.c.x, to = b.gray ? a.c.x : b.c.x;
        const double turn = to - from;
        m.c.x = from + (turn - std::round(turn)) * t;  // 近い方を回る
    }
    return m;
}

// 色の並びを、混ぜる空間に直して、位置の順にしたもの
struct Row {
    std::vector<double> at;
    std::vector<Mixed> color;
    double gap = 1;  // ループのときの、終わりの色から初めの色までの間隔
};

Row make_row(const ColorStops& list, const Gradient& g, double hue) {
    const int count = std::clamp(list.count, 1, kMaxColors);
    std::vector<ColorStop> stops(list.stops.begin(), list.stops.begin() + count);
    for (ColorStop& s : stops) s.at = std::isfinite(s.at) ? std::clamp(s.at, 0.0f, 1.0f) : 0.0f;
    std::stable_sort(stops.begin(), stops.end(), [](const ColorStop& a, const ColorStop& b) { return a.at < b.at; });
    // 位置が全部同じときも、等間隔に並べる。ループなら、終わりから初めへの間隔も同じにする
    const bool even = count > 1 && (g.even || stops.front().at == stops.back().at);
    Row row;
    for (int i = 0; i < count; ++i) {
        const ColorStop& s = stops[static_cast<std::size_t>(i)];
        row.at.push_back(even ? static_cast<double>(i) / (g.loop ? count : count - 1) : static_cast<double>(s.at));
        row.color.push_back(enter(s, g.mix, hue));
    }
    if (count > 1) {
        // 平均と同じ間隔を空ける (足りなければ、後で全体を縮める)
        const double span = row.at.back() - row.at.front();
        row.gap = std::max(1.0 - span, span / (count - 1));
    }
    return row;
}

// 色の数を count 個に増やす。増やした分は元の色と同じ所に重ねるので、見た目は変わらない
Row spread(const Row& row, std::size_t count) {
    Row out;
    out.gap = row.gap;
    const std::size_t have = row.at.size();
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t k = count > 1 ? (i * (have - 1) * 2 + count - 1) / ((count - 1) * 2) : 0;  // 四捨五入
        out.at.push_back(row.at[k]);
        out.color.push_back(row.color[k]);
    }
    return out;
}

class Steps {
public:
    explicit Steps(const Gradient& g) : space_(g.mix), blend_(std::clamp(std::isfinite(g.blend) ? static_cast<double>(g.blend) : 1.0, 0.0, 1.0)) {
        const double hue = std::isfinite(g.hue) ? static_cast<double>(g.hue) / 360.0 : 0.0;
        const double morph = std::isfinite(g.morph) ? std::clamp(static_cast<double>(g.morph), 0.0, 1.0) : 0.0;
        Row row = make_row(morph < 1.0 ? static_cast<const ColorStops&>(g) : g.second, g, hue);
        if (morph > 0.0 && morph < 1.0) {
            // 色2 との間。位置の順に組にするので、途中で色の順番が入れ替わって急に変わることが無い
            Row other = make_row(g.second, g, hue);
            const std::size_t count = std::max(row.at.size(), other.at.size());
            // 1 色だけの側は、どこも同じ色なので、位置は相手に合わせる
            if (row.at.size() == 1 && count > 1) row = {other.at, std::vector<Mixed>(count, row.color[0]), other.gap};
            if (other.at.size() == 1 && count > 1) other = {row.at, std::vector<Mixed>(count, other.color[0]), row.gap};
            row = spread(row, count);
            other = spread(other, count);
            for (std::size_t k = 0; k < count; ++k) row.at[k] += (other.at[k] - row.at[k]) * morph;
            row.gap += (other.gap - row.gap) * morph;
            second_ = std::move(other.color);
            morph_ = morph;
        }
        at_ = std::move(row.at);
        color_ = std::move(row.color);
        if (g.loop && at_.size() > 1) {
            const double k = 1.0 / (at_.back() - at_.front() + row.gap), first = at_.front();
            for (double& t : at_) t = first + (t - first) * k;
            at_.push_back(at_.front() + 1.0);
            // 初めの色より前は、前の回の続き
            at_.insert(at_.begin(), at_[at_.size() - 2] - 1.0);
            for (std::vector<Mixed>* list : {&color_, &second_}) {
                if (list->empty()) continue;
                list->push_back(list->front());
                list->insert(list->begin(), (*list)[list->size() - 2]);
            }
        }
    }

    Rgba at(double t) {
        while (now_ > 0 && t < at_[now_]) --now_;
        while (now_ + 1 < at_.size() && t >= at_[now_ + 1]) ++now_;
        double x = 0.0;
        if (t >= at_[now_] && now_ + 1 < at_.size()) {
            x = (t - at_[now_]) / (at_[now_ + 1] - at_[now_]);
            if (blend_ < 1.0) x = blend_ > 1e-6 ? std::clamp((x - 0.5) / blend_ + 0.5, 0.0, 1.0) : (x < 0.5 ? 0.0 : 1.0);
        }
        const Mixed a = pick(color_, x);
        if (second_.empty()) return leave(a, space_);
        const Mixed b = pick(second_, x);
        // 色相で混ぜると、回る向きが場所ごとに変わって境目が出ることがあるので、色と色2 の間は Oklab で混ぜる
        if (has_hue(space_)) return leave(blend(oklab(a), oklab(b), morph_, false), ColorMix::Oklab);
        return leave(blend(a, b, morph_, false), space_);
    }

    // 色の変わり方が折れる所 (小さい順)
    std::vector<double> breaks() const {
        std::vector<double> out;
        for (std::size_t i = 0; i < at_.size(); ++i) {
            out.push_back(at_[i]);
            if (i + 1 >= at_.size()) break;
            const double m = (at_[i] + at_[i + 1]) * 0.5, h = (at_[i + 1] - at_[i]) * 0.5 * blend_;
            out.push_back(m - h);
            out.push_back(m + h);
        }
        std::sort(out.begin(), out.end());
        return out;
    }

private:
    Mixed pick(const std::vector<Mixed>& list, double x) const {
        if (x <= 0.0 || x >= 1.0) return list[x <= 0.0 ? now_ : now_ + 1];
        return blend(list[now_], list[now_ + 1], x, has_hue(space_));
    }
    Mixed oklab(const Mixed& m) const {
        const Rgba c = leave(m, space_);
        const double k = c.a > 0.0f ? 1.0 / static_cast<double>(c.a) : 0.0;
        return {to_oklab({c.r * k, c.g * k, c.b * k}), m.a, false};
    }

    ColorMix space_;
    double blend_, morph_ = 0;
    std::vector<double> at_;
    std::vector<Mixed> color_, second_;  // second_ = 色2 (混ぜないときは空)
    std::size_t now_ = 0;
};

}  // namespace

Rgba color_at(const Gradient& gradient, double t) { return Steps(gradient).at(t); }

Ramp make_ramp(const Gradient& gradient) {
    static std::atomic<std::uint64_t> next{1};
    Ramp ramp;
    ramp.id = next++;
    ramp.sums.resize(kRampCells + 1);
    Steps steps(gradient);
    const std::vector<double> breaks = steps.breaks();
    auto edge = breaks.begin();
    std::array<std::uint32_t, 4> sum{};
    for (int i = 0; i < kRampCells; ++i) {
        // 1 段の中の平均。折れる所で分けて、それぞれの真ん中の値を使う (縞の境目の場所が、段の幅に丸められない)
        const double from = static_cast<double>(i) / kRampCells, to = static_cast<double>(i + 1) / kRampCells;
        double value[4] = {}, a = from;
        while (edge != breaks.end() && *edge <= from) ++edge;
        while (a < to) {
            const double b = edge != breaks.end() && *edge < to ? *edge++ : to;
            if (b > a) {
                const Rgba c = steps.at((a + b) * 0.5);
                const double w = (b - a) * kRampCells;
                value[0] += c.r * w;
                value[1] += c.g * w;
                value[2] += c.b * w;
                value[3] += c.a * w;
            }
            a = b;
        }
        for (std::size_t k = 0; k < 4; ++k) sum[k] += static_cast<std::uint32_t>(std::lround(std::clamp(value[k], 0.0, 1.0) * kRampOne));
        ramp.sums[static_cast<std::size_t>(i) + 1] = sum;
    }
    return ramp;
}

Rgba ramp_color(const Ramp& ramp, const expand::ColorLook& look, float at, float width) {
    const expand::float2 range = expand::ramp_range(at, width, look);
    const float cells = (range.y - range.x) * static_cast<float>(look.cells);
    float out[4];
    const expand::RampSpot a = expand::ramp_spot(range.x, look), b = expand::ramp_spot(range.y, look);
    for (std::size_t k = 0; k < 4; ++k) {
        const std::uint32_t total = ramp.sums.back()[k];
        if (range.y - range.x >= 1.0f) {
            out[k] = static_cast<float>(total) / static_cast<float>(look.cells) / static_cast<float>(kRampOne);
            continue;
        }
        const auto whole = [&](const expand::RampSpot& s) { return s.turns * total + (s.back ? 0u - ramp.sums[s.cell][k] : ramp.sums[s.cell][k]); };
        const auto part = [&](const expand::RampSpot& s) {
            return static_cast<float>(ramp.sums[s.cell + 1][k] - ramp.sums[s.cell][k]) * (s.back ? -s.part : s.part);
        };
        out[k] = (static_cast<float>(whole(b) - whole(a)) + part(b) - part(a)) / cells / static_cast<float>(kRampOne);
    }
    return {out[0], out[1], out[2], out[3]};
}

}  // namespace stroke
