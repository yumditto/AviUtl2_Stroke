#pragma once
// プレビューとボタンからの、パスの編集 (docs/s3-path-edit.md)。保存データを直接書き換える。
// 番号がおかしい・点がいっぱい・値が壊れているときは、何もしないで false (か、番号なし) を返す。
// 閉じた線かどうかは PathData::flags (全部の線) か、線の初めの点の flags (その線だけ) で決まる
#include <cstdint>
#include <optional>

#include "stroke/path.hpp"
#include "stroke/path_data.hpp"

namespace stroke {

inline constexpr std::uint32_t kPointSmooth = 1u;   // PathPoint::flags: 両側のハンドルが一直線になる点
inline constexpr std::uint32_t kPointNewLine = 2u;  // PathPoint::flags: ここから新しい線
inline constexpr std::uint32_t kPointClosed = 4u;   // PathPoint::flags: その線は閉じる (線の初めの点に付ける)
inline constexpr std::uint32_t kPointSameShape = 8u;  // PathPoint::flags: 手前の線と同じまとまり (文字の穴など。線の初めの点に付ける)
inline constexpr std::uint32_t kPathClosed = 1u;    // PathData::flags: 全部の線を閉じる
inline constexpr float kMaxPointWidth = 100.0f;     // 点ごとの太さの倍率の上限
inline constexpr float kMaxDepth = 20000.0f;        // 点の奥行きの上限 (px)
inline constexpr float kMaxTwist = 3600.0f;         // 点ごとのねじれの上限 (度)

enum class Side : int { In = 0, Out = 1 };  // 入るハンドル・出るハンドル

// 隣の点。開いた線の端では無い
std::optional<std::uint32_t> previous_point(const PathData& path, std::uint32_t index);
std::optional<std::uint32_t> next_point(const PathData& path, std::uint32_t index);

// 使われるハンドルか (隣の点があるか)。長さが 0 でも真
bool has_side(const PathData& path, std::uint32_t index, Side side);

// 両側がなめらかにつながる点か。端の点では、ハンドルが出ているか
bool is_smooth(const PathData& path, std::uint32_t index);

// 点での線の向き (長さ 1)。角では、入る向きと出る向きの真ん中
Vec3 direction_at(const PathData& path, std::uint32_t index);

// 点の場所の、1 本の線の長さに対する割合 (0〜1)
double place_of(const PathData& path, std::uint32_t index);

// 点 index から次の点までの曲線の、t の所。次の点が無ければ番号なし
std::optional<Vec3> segment_point(const PathData& path, std::uint32_t index, double t);

// ハンドルの先を (x, y) へ動かす。奥行きの傾きは変えない。なめらかな点では、反対側のハンドルが長さを変えずに一直線になる。
// single = この側だけを動かす (その後は、なめらかな点ではなくなる)
bool move_handle(PathData& path, std::uint32_t index, Side side, float x, float y, bool single);

// 点 index と次の点の間の、t の所に点を足す。形は変わらない。足した点の番号を返す
std::optional<std::uint32_t> insert_point(PathData& path, std::uint32_t index, double t);

// 開いた線の端 index の先に点を足して、(x, y) に置く。足した点の番号を返す
std::optional<std::uint32_t> extend_line(PathData& path, std::uint32_t index, float x, float y);
// extend_line() で足した端の点を動かす。端の手前の点がなめらかなら、流れに合わせてハンドルも決め直す
bool move_new_end(PathData& path, std::uint32_t index, float x, float y);

// 点の奥行きを変える。前後の点との間の奥行きがなめらかに変わるように、ハンドルの奥行きも、変えた分だけ直す
// (元の値に戻せば、ハンドルも元に戻る)
bool set_point_depth(PathData& path, std::uint32_t index, float z);

bool set_point_width(PathData& path, std::uint32_t index, float width);
// 今のねじれから、近い方へ回して degrees の向きに合わせる (何周もできる)
bool turn_point_twist(PathData& path, std::uint32_t index, float degrees);

// ボタン。どれも最後に触った点 (selected) に効く
bool add_point(PathData& path);       // 次の点との真ん中に足す。線の終わりの点なら、先へ伸ばす
bool remove_point(PathData& path);    // 線の点が 2 個のときは消さない
bool toggle_smooth(PathData& path);   // なめらか → 角 (ハンドルなし) → なめらか

// 図形・文字などの線を、保存データにする。点が無いか、多すぎれば false。
// 全部の線が閉じていれば kPathClosed、閉じた線と開いた線が混ざっていれば、線ごとに kPointClosed を付ける
bool path_from(const Path& path, PathData& out);

}  // namespace stroke
