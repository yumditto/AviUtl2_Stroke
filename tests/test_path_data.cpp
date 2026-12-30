#include <doctest.h>

#include <cstddef>
#include <cstring>
#include <limits>
#include <vector>

#include "stroke/path_data.hpp"

using namespace stroke;

TEST_CASE("初めの形は、2 点のゆるい S 字") {
    const PathData p;
    CHECK(p.version == 1);
    CHECK(p.count == 2);
    CHECK(p.points[0].x == -200.0f);
    CHECK(p.points[0].y == 60.0f);
    CHECK(p.points[0].ox == 150.0f);
    CHECK(p.points[0].oy == -260.0f);
    CHECK(p.points[1].x == 200.0f);
    CHECK(p.points[1].y == -60.0f);
    CHECK(p.points[1].ix == -150.0f);
    CHECK(p.points[1].iy == 260.0f);
    CHECK(p.points[0].width == 1.0f);
    CHECK(p.points[1].width == 1.0f);
    CHECK(p.points[255].width == 1.0f);
    CHECK(check_path_data(&p, sizeof(p)) == PathProblem::None);
}

TEST_CASE("保存の並びが変わっていない (変えると前のプロジェクトが読めなくなる)") {
    CHECK(offsetof(PathData, count) == 4);
    CHECK(offsetof(PathData, flags) == 8);
    CHECK(offsetof(PathData, selected) == 12);
    CHECK(offsetof(PathData, points) == 16);
    CHECK(offsetof(PathPoint, ix) == 12);
    CHECK(offsetof(PathPoint, ox) == 24);
    CHECK(offsetof(PathPoint, width) == 36);
    CHECK(offsetof(PathPoint, twist) == 40);
    CHECK(offsetof(PathPoint, flags) == 44);
}

TEST_CASE("書いて読み直すと同じ値になる") {
    PathData p;
    p.count = 3;
    p.points[2] = {10, 20, 30, 1, 2, 3, 4, 5, 6, 0.5f, 45.0f, 1};
    std::vector<char> bytes(sizeof(p) + 1);
    std::memcpy(bytes.data() + 1, &p, sizeof(p));  // 並びのずれた場所からも読める
    PathData q;
    CHECK(load_path_data(bytes.data() + 1, sizeof(p), q) == PathProblem::None);
    CHECK(std::memcmp(&p, &q, sizeof(p)) == 0);
}

TEST_CASE("壊れたデータは理由を返し、初めの形になる") {
    const PathData initial;
    PathData broken;
    PathData out;
    std::size_t size = sizeof(PathData);
    PathProblem expected = PathProblem::None;
    SUBCASE("大きさが違う") {
        size = 100;
        expected = PathProblem::Size;
    }
    SUBCASE("新しい版") {
        broken.version = 2;
        expected = PathProblem::Version;
    }
    SUBCASE("点の数が多すぎる") {
        broken.count = 257;
        expected = PathProblem::Count;
    }
    SUBCASE("NaN") {
        broken.points[1].y = std::numeric_limits<float>::quiet_NaN();
        expected = PathProblem::NotFinite;
    }
    SUBCASE("無限大") {
        broken.points[0].ox = std::numeric_limits<float>::infinity();
        expected = PathProblem::NotFinite;
    }
    SUBCASE("大きすぎる値") {
        broken.points[0].x = 1.0e30f;
        expected = PathProblem::NotFinite;
    }
    CHECK(check_path_data(&broken, size) == expected);
    CHECK(load_path_data(&broken, size, out) == expected);
    CHECK(std::memcmp(&out, &initial, sizeof(out)) == 0);
    CHECK(load_path_data(nullptr, sizeof(PathData), out) == PathProblem::Missing);
}

TEST_CASE("使っていない点の値は調べない") {
    PathData p;
    p.points[5].x = std::numeric_limits<float>::quiet_NaN();
    CHECK(check_path_data(&p, sizeof(p)) == PathProblem::None);
    p.count = 0;
    CHECK(check_path_data(&p, sizeof(p)) == PathProblem::None);
}

TEST_CASE("点を動かす") {
    PathData p;
    CHECK(move_point(p, 1, 50.0f, -30.0f));
    CHECK(p.points[1].x == 50.0f);
    CHECK(p.points[1].y == -30.0f);
    CHECK(p.selected == 1);
    CHECK_FALSE(move_point(p, 2, 0.0f, 0.0f));  // 無い点
    CHECK_FALSE(move_point(p, 0, std::numeric_limits<float>::quiet_NaN(), 0.0f));
    CHECK(p.points[0].x == -200.0f);
}
