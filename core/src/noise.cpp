#include "stroke/noise.hpp"

#include <array>
#include <cmath>

namespace stroke {

namespace {

// 立方体の 12 本の辺の真ん中へ向かう向き (Ken Perlin の改良版と同じ)
constexpr std::array<std::array<double, 3>, 12> kEdges{{{1, 1, 0}, {-1, 1, 0}, {1, -1, 0}, {-1, -1, 0}, {1, 0, 1}, {-1, 0, 1}, {1, 0, -1}, {-1, 0, -1}, {0, 1, 1}, {0, -1, 1}, {0, 1, -1}, {0, -1, -1}}};

double fade(double t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }
double lerp(double a, double b, double t) { return a + (b - a) * t; }

}  // namespace

NoiseField::NoiseField(std::uint32_t seed) : key_(noise_bits(seed, 1, 0)), x_(noise(seed, 0, 0)), y_(noise(seed, 0, 1)), z_(noise(seed, 0, 2)) {}

NoiseField::Value NoiseField::at(double x, double y, double z) const {
    // 格子の点の上はいつも 0 になるので、シードごとに格子をずらす
    x += x_;
    y += y_;
    z += z_;
    const double fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
    const auto cell = [](double v) { return static_cast<std::uint64_t>(static_cast<std::int64_t>(v)); };
    const std::uint64_t base = key_ + cell(fx) * 0x9E3779B97F4A7C15ull + cell(fy) * 0xC2B2AE3D27D4EB4Full + cell(fz) * 0x165667B19E3779F9ull;
    x -= fx;
    y -= fy;
    z -= fz;
    const double u = fade(x), v = fade(y), w = fade(z);
    double first[8], second[8];
    for (unsigned k = 0; k < 8; ++k) {
        const unsigned i = k & 1u, j = k >> 1 & 1u, l = k >> 2;
        const std::uint64_t h = noise_mix(base + i * 0x9E3779B97F4A7C15ull + j * 0xC2B2AE3D27D4EB4Full + l * 0x165667B19E3779F9ull);
        const double dx = x - i, dy = y - j, dz = z - l;
        const auto toward = [&](std::uint64_t bits) {
            const std::array<double, 3>& g = kEdges[static_cast<std::size_t>((bits & 0xFFFFFFull) * 12u >> 24)];
            return g[0] * dx + g[1] * dy + g[2] * dz;
        };
        first[k] = toward(h);
        second[k] = toward(h >> 32);
    }
    const auto blend = [&](const double* c) {
        return lerp(lerp(lerp(c[0], c[1], u), lerp(c[2], c[3], u), v), lerp(lerp(c[4], c[5], u), lerp(c[6], c[7], u), v), w) * 1.6;  // そのままでは小さめなので、山の高さが 1 くらいになるようにする
    };
    return {blend(first), blend(second)};
}

}  // namespace stroke
