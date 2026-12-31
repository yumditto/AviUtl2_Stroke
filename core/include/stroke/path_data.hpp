#pragma once
// パスのデータ (docs/PROJECT.md 5.2)。
// プロジェクトファイルにこの並びのまま保存されるので、項目の順番と大きさを変えない。変えるときは version を上げる
#include <cstddef>
#include <cstdint>

namespace stroke {

inline constexpr std::uint32_t kPathVersion = 1;
inline constexpr std::uint32_t kMaxPathPoints = 256;

struct PathPoint {                  // 48 バイト
    float x = 0, y = 0, z = 0;      // 点
    float ix = 0, iy = 0, iz = 0;   // 入るハンドル (点からの差)
    float ox = 0, oy = 0, oz = 0;   // 出るハンドル (点からの差)
    float width = 1.0f;             // 点ごとの太さの倍率
    float twist = 0.0f;             // 点ごとのねじれ (度)
    std::uint32_t flags = 0;        // 1 = なめらか、2 = ここから新しい線、4 = その線は閉じる、8 = その線は手前の線と同じまとまり (4 と 8 は、線の初めの点に付ける)
};

struct PathData {                      // 16 + 48 × 256 = 12,304 バイト
    std::uint32_t version = kPathVersion;
    std::uint32_t count = 2;
    std::uint32_t flags = 0;           // 1 = 閉じる
    std::uint32_t selected = 0;        // 最後に触った点
    // 初めの形 = ゆるい S 字 (12/29 ゆむさん)
    PathPoint points[kMaxPathPoints] = {{-200, 60, 0, 0, 0, 0, 150, -260, 0}, {200, -60, 0, -150, 260, 0, 0, 0, 0}};
};
static_assert(sizeof(PathPoint) == 48);
static_assert(sizeof(PathData) == 16 + 48 * 256);
static_assert(sizeof(PathData) <= 16 * 1024);  // 本体の汎用データの上限

enum class PathProblem {
    None,
    Missing,     // データが無い
    Size,        // 大きさが違う
    Version,     // 知らない版 (新しいプラグインで作ったデータなど)
    Count,       // 点の数が多すぎる
    NotFinite,   // NaN・無限大・大きすぎる値
};

// 保存されていたデータを確かめる。読むだけで、書き換えない
PathProblem check_path_data(const void* data, std::size_t size);

// 確かめてから out に写す。問題があれば out は初めの形になる
PathProblem load_path_data(const void* data, std::size_t size, PathData& out);

// 点を動かす。点の番号・値がおかしければ何もしないで false
bool move_point(PathData& path, std::uint32_t index, float x, float y);

}  // namespace stroke
