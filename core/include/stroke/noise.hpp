#pragma once
// 「シード + 番号」だけから決まる乱数 (docs/PROJECT.md 8.3)
#include <cstdint>

namespace stroke {

// 0〜1。kind は、同じ番号で別の乱数が要るときの種類。SplitMix64 (Sebastiano Vigna、パブリックドメイン)
inline double noise(std::uint32_t seed, std::uint32_t index, std::uint32_t kind) {
    std::uint64_t z = (static_cast<std::uint64_t>(seed) << 32 | index) + 0x9E3779B97F4A7C15ull * (kind + 1u);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    z ^= z >> 31;
    return static_cast<double>(z >> 11) * 0x1.0p-53;
}

// なめらかに変わる乱数 (勾配ノイズ)。だいたい -1〜1 で、1 だけ離れると別の値になる。kind = 別の模様が要るときの種類
double smooth_noise(std::uint32_t seed, std::uint32_t kind, double x, double y, double z);

}  // namespace stroke
