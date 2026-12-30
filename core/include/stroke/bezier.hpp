#pragma once
// 3 次ベジェの計算。折れ線 (path.cpp)・編集 (path_edit.cpp)・モーフ (morph.cpp) で共用する
#include <array>
#include <cstddef>
#include <utility>

#include "stroke/path.hpp"

namespace stroke {

inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(const Vec3& a, double k) { return {a.x * k, a.y * k, a.z * k}; }
double dot(const Vec3& a, const Vec3& b);
double norm(const Vec3& a);
Vec3 unit(const Vec3& v);  // 長さ 0 のときは (0, 0, 0)

struct Cubic {
    Vec3 p0, c1, c2, p1;
};

inline Vec3 position(const PathPoint& p) { return {p.x, p.y, p.z}; }
inline Vec3 in_handle(const PathPoint& p) { return {p.ix, p.iy, p.iz}; }
inline Vec3 out_handle(const PathPoint& p) { return {p.ox, p.oy, p.oz}; }
void set_position(PathPoint& p, const Vec3& v);
void set_in_handle(PathPoint& p, const Vec3& v);
void set_out_handle(PathPoint& p, const Vec3& v);

// from から to への曲線
Cubic segment_between(const PathPoint& from, const PathPoint& to);

Vec3 point_at(const Cubic& c, double t);
// t で 2 つに分ける。つなげると元の曲線とちょうど同じ
std::pair<Cubic, Cubic> split_at(const Cubic& c, double t);

// 端での向き (長さ 1)。ハンドルが点と重なっていれば、その次の点の向き
Vec3 start_direction(const Cubic& c);
Vec3 end_direction(const Cubic& c);

// 曲線の長さと、長さから t を引く表
class ArcLength {
public:
    explicit ArcLength(const Cubic& c);
    double total() const { return sums_.back(); }
    double at(double t) const;         // 0〜t の長さ
    double t_at(double length) const;  // 始まりから length 進んだ所の t

private:
    static constexpr std::size_t kSteps = 16;
    double piece(double t0, double t1) const;
    Vec3 a_, b_, c_;  // 速さ = a t² + b t + c
    std::array<double, kSteps + 1> sums_{};
};

}  // namespace stroke
