#include "stroke/noise.hpp"

#include <cmath>

namespace stroke {

namespace {

std::uint64_t mixed(std::uint64_t z) {
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

double fade(double t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }
double lerp(double a, double b, double t) { return a + (b - a) * t; }

// 格子の点から (x, y, z) だけ離れた所の値。向きは、立方体の 12 本の辺の真ん中へ向かうもの (Ken Perlin の改良版と同じ)
double corner(std::uint64_t key, std::int64_t ix, std::int64_t iy, std::int64_t iz, double x, double y, double z) {
    const std::uint64_t h = mixed(mixed(mixed(key + static_cast<std::uint64_t>(ix)) + static_cast<std::uint64_t>(iy)) + static_cast<std::uint64_t>(iz));
    switch (h % 12) {
        case 0: return x + y;
        case 1: return y - x;
        case 2: return x - y;
        case 3: return -x - y;
        case 4: return x + z;
        case 5: return z - x;
        case 6: return x - z;
        case 7: return -x - z;
        case 8: return y + z;
        case 9: return z - y;
        case 10: return y - z;
        default: return -y - z;
    }
}

}  // namespace

double smooth_noise(std::uint32_t seed, std::uint32_t kind, double x, double y, double z) {
    // 格子の点の上はいつも 0 になるので、模様ごとに格子をずらす
    x += noise(seed, 0, kind * 3);
    y += noise(seed, 0, kind * 3 + 1);
    z += noise(seed, 0, kind * 3 + 2);
    const double fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
    const auto ix = static_cast<std::int64_t>(fx), iy = static_cast<std::int64_t>(fy), iz = static_cast<std::int64_t>(fz);
    x -= fx;
    y -= fy;
    z -= fz;
    const std::uint64_t key = mixed((static_cast<std::uint64_t>(seed) << 32 | kind) + 0x9E3779B97F4A7C15ull);
    const double u = fade(x), v = fade(y), w = fade(z);
    double level[2];
    for (int k = 0; k < 2; ++k) {
        const double dz = z - k;
        const double top = lerp(corner(key, ix, iy, iz + k, x, y, dz), corner(key, ix + 1, iy, iz + k, x - 1, y, dz), u);
        const double bottom = lerp(corner(key, ix, iy + 1, iz + k, x, y - 1, dz), corner(key, ix + 1, iy + 1, iz + k, x - 1, y - 1, dz), u);
        level[k] = lerp(top, bottom, v);
    }
    return lerp(level[0], level[1], w) * 1.6;  // そのままでは小さめなので、山の高さが 1 くらいになるようにする
}

}  // namespace stroke
