#pragma once
// 「シード + 番号」だけから決まる乱数 (docs/PROJECT.md 8.3)
#include <cstdint>

namespace stroke {

// SplitMix64 (Sebastiano Vigna、パブリックドメイン)
inline std::uint64_t noise_mix(std::uint64_t z) {
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ z >> 31;
}
inline std::uint64_t noise_bits(std::uint32_t seed, std::uint32_t index, std::uint32_t kind) {
    return noise_mix((static_cast<std::uint64_t>(seed) << 32 | index) + 0x9E3779B97F4A7C15ull * (kind + 1u));
}
// 0〜1。kind は、同じ番号で別の乱数が要るときの種類
inline double noise(std::uint32_t seed, std::uint32_t index, std::uint32_t kind) { return static_cast<double>(noise_bits(seed, index, kind) >> 11) * 0x1.0p-53; }

// 場所でなめらかに変わる乱数 (勾配ノイズ)。だいたい -1〜1 で、1 だけ離れると別の値になる。関係のない 2 つの値を、まとめて出す
class NoiseField {
public:
    struct Value {
        double x = 0, y = 0;
    };
    explicit NoiseField(std::uint32_t seed);
    Value at(double x, double y, double z) const;

private:
    std::uint64_t key_;
    double x_, y_, z_;
};

}  // namespace stroke
