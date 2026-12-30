// S3 の場面: プレビューの印・点の追加・形 1〜8・ボタン (docs/s3-path-edit.md)
#include <chrono>
#include <numbers>
#include <set>

#include "kit.hpp"
#include "stroke/bezier.hpp"
#include "stroke/morph.hpp"
#include "stroke/path_edit.hpp"

namespace stroke::host_test {

namespace {

using host::Grab;

float gap(float x0, float y0, float x1, float y1) { return std::hypot(x1 - x0, y1 - y0); }

// マウスの座標は足し引きを通るので、最後の桁は合わない
bool near_to(const PathPoint& p, float x, float y) { return gap(p.x, p.y, x, y) < 0.01f; }

struct Kit {
    FakeHost& host;
    FILTER_ITEM_SELECT* source = host.item<FILTER_ITEM_SELECT>(L"種類");
    FILTER_ITEM_SELECT* shape = host.item<FILTER_ITEM_SELECT>(L"図形");
    FILTER_ITEM_SELECT* pen = host.item<FILTER_ITEM_SELECT>(L"ペン");
    FILTER_ITEM_SELECT* mode = host.item<FILTER_ITEM_SELECT>(L"太さ::モード");
    FILTER_ITEM_TRACK* morph = host.item<FILTER_ITEM_TRACK>(L"形");
    FILTER_ITEM_TRACK* width = host.item<FILTER_ITEM_TRACK>(L"太さ");
    FILTER_ITEM_TRACK* twist_start = host.item<FILTER_ITEM_TRACK>(L"始点のねじれ");
    FILTER_ITEM_TRACK* twist_end = host.item<FILTER_ITEM_TRACK>(L"終点のねじれ");
    FILTER_ITEM_TRACK* corner = host.item<FILTER_ITEM_TRACK>(L"丸み");
    FILTER_ITEM_CHECK* closed = host.item<FILTER_ITEM_CHECK>(L"閉じる");
    FILTER_ITEM_CHECK* log = host.item<FILTER_ITEM_CHECK>(L"ログ出力");

    bool ok() const { return source && shape && pen && mode && morph && width && corner && closed && log && twist_start && twist_end; }
    PathData& path(int slot = 0) { return host.data(slot); }
    StrokeStyle style() const {
        StrokeStyle s;
        s.width = static_cast<float>(width->value);
        s.pen = static_cast<Pen>(pen->value);
        return s;
    }
};

// 印が (x, y) に出ているか
void check_at(const char* name, const Frame& f, Grab kind, int i, double x, double y, float slack = 0.02f) {
    const Anchor* a = f.find(kind, i);
    check(a != nullptr, "%s: 印が無い", name);
    if (a) check(gap(f.anchor_x(*a), f.anchor_y(*a), static_cast<float>(x), static_cast<float>(y)) < slack, "%s: 印が (%.2f, %.2f) に出ている (正しくは (%.2f, %.2f))", name, f.anchor_x(*a), f.anchor_y(*a), x, y);
}

// どの形でも守ること: 番号が重ならない・近すぎてつかめない印が無い・吸着先に、触っている点が入らない
void check_marks(const char* name, const Frame& f, const PathData& path, float apart = 14.0f) {
    std::set<int> seen;
    for (const Anchor& a : f.anchors) {
        check(seen.insert(a.index).second, "%s: 番号 %d の印が 2 つある", name, a.index);
        const bool point = a.index < host::kGrabStep;
        check(a.flag == (point ? ANCHOR_HANDLE::FLAG_SNAP : ANCHOR_HANDLE::FLAG_SMALL_POINT), "%s: 印 %d のフラグが %d", name, a.index, a.flag);
        for (const Anchor& b : f.anchors) {
            if (&a < &b) check(gap(a.x, a.y, b.x, b.y) >= apart, "%s: 印 %d と %d が近すぎる (%.1f px)", name, a.index, b.index, gap(a.x, a.y, b.x, b.y));
        }
    }
    check(f.points() == static_cast<int>(path.count), "%s: 点の印が %d 個 (点は %u 個)", name, f.points(), path.count);
    const PathPoint& s = path.points[std::min(path.selected, path.count - 1)];
    for (const VECTOR_XYZ& t : f.targets) {
        const float x = f.param.x - f.param.cx + t.x, y = f.param.y - f.param.cy + t.y;
        check(gap(x, y, s.x, s.y) > 0.01f || (s.x == 0 && s.y == 0), "%s: 触っている点が吸着先に入っている", name);
    }
}

void placed(Kit& k) {
    k.host.reset();
    const Frame f = k.host.render();
    const PathData& p = k.path();
    check_marks("置いた直後", f, p);
    check(f.count(Grab::In) == 1 && f.count(Grab::Out) == 1 && f.count(Grab::Insert) == 1 && f.count(Grab::Extend) == 2 && f.count(Grab::Width) == 2 &&
              f.count(Grab::WidthLeft) == 2 && f.count(Grab::Twist) == 0,
          "置いた直後: 印の数が違う");
    check_at("出るハンドル", f, Grab::Out, 0, p.points[0].x + p.points[0].ox, p.points[0].y + p.points[0].oy);
    check_at("入るハンドル", f, Grab::In, 1, p.points[1].x + p.points[1].ix, p.points[1].y + p.points[1].iy);
    const Vec3 middle = *segment_point(p, 0, 0.5);
    check_at("点を足す印", f, Grab::Insert, 0, middle.x, middle.y);
    check(f.lines.size() > 20, "形をなぞる線が %zu 本", f.lines.size());
    save(f, L"70_marks.png", 800, 640);
    // 描くだけでは、保存データが変わらない
    const PathData before = p;
    k.host.reference_frame = true;
    k.host.render();
    k.host.reference_frame = false;
    k.host.render();
    check(std::memcmp(&before, &p, sizeof(p)) == 0, "描いただけで保存データが変わる");
}

// 完了条件の流れ: 置く → 点とハンドルを動かす → 点を足す → 太さを変える
void s_curve(Kit& k) {
    k.host.reset();
    PathData want = k.path();
    k.host.drag(k.host.render(), Grab::Point, 0, -240, 100);
    move_point(want, 0, -240, 100);
    k.host.drag(k.host.render(), Grab::Out, 0, 40, -220);
    move_handle(want, 0, Side::Out, 40, -220, false);
    k.host.drag(k.host.render(), Grab::In, 1, -30, 210);
    move_handle(want, 1, Side::In, -30, 210, false);
    Frame f = k.host.render();
    check(std::memcmp(&want, &k.path(), sizeof(want)) == 0, "S 字: 点とハンドルが、動かした所に無い");
    check_mesh("S 字", f, to_path(want), k.style(), 0.25f);
    check_marks("S 字", f, k.path());

    // 太さの印: 右でも左でも、線の縁についてくる
    for (const Grab side : {Grab::Width, Grab::WidthLeft}) {
        f = k.host.render();
        const Anchor* a = f.find(side, 1);
        check(a != nullptr, "S 字: 太さの印が、触った点に無い");
        if (!a) return;
        const PathPoint p = k.path().points[1];
        const float ax = f.anchor_x(*a), ay = f.anchor_y(*a), length = gap(ax, ay, p.x, p.y), nx = (ax - p.x) / length, ny = (ay - p.y) / length;
        k.host.drag(f, side, 1, ax + nx * 15.0f, ay + ny * 15.0f);
        check(std::abs(k.path().points[1].width - (p.width + 1.5f)) < 0.01f, "太さの印を 15px 動かすと、倍率が %.3f から %.3f になった", p.width, k.path().points[1].width);
        const Frame g = k.host.render();
        check_at("太さの印", g, side, 1, ax + nx * 15.0f, ay + ny * 15.0f, 0.05f);
        k.host.hold(true, false);
        k.host.drag(f, side, 1, ax + nx * 12.7f, ay + ny * 12.7f);
        check(std::abs(k.path().points[1].width - (p.width + 1.3f)) < 0.001f, "Shift で、太さが 10%% ずつにならない (%.3f)", k.path().points[1].width);
        k.host.hold(false, false);
        k.host.drag(f, side, 1, p.x - nx * 50.0f, p.y - ny * 50.0f);
        check(k.path().points[1].width == 0.0f, "太さの印を反対側まで動かすと、倍率が %.3f になった", k.path().points[1].width);
        k.host.drag(f, side, 1, ax + nx * 15.0f, ay + ny * 15.0f);
    }
    f = k.host.render();
    save(f, L"71_s_curve.png", 800, 640);
    check_mesh("太さを変えた S 字", f, to_path(k.path()), k.style(), 0.25f);
    check(k.path().points[0].width == 1.0f, "触っていない点の太さが変わった");
}

void handles(Kit& k) {
    k.host.reset();
    PathPoint middle = pt(0, 0, -100, 0, 50, 0);
    middle.flags = kPointSmooth;
    const auto put = [&] { set_points(k.path(), {pt(-250, 60), middle, pt(250, 60)}); };
    // なめらかな点: 反対側は、長さを変えずに一直線になる
    put();
    Frame f = k.host.render();
    k.host.drag(f, Grab::Out, 1, 30, -40);
    PathPoint p = k.path().points[1];
    check(gap(p.ox, p.oy, 30, -40) < 0.001f && gap(p.ix, p.iy, -60, 80) < 0.001f, "なめらかな点の反対側のハンドルが (%.2f, %.2f)", p.ix, p.iy);
    check(k.path().selected == 1, "ハンドルを動かしても、その点が選ばれない");
    // Alt: 片側だけ。その後は、キーなしでも別々に動く
    k.host.hold(false, true);
    k.host.drag(f, Grab::Out, 1, 0, 70);
    k.host.hold(false, false);
    p = k.path().points[1];
    check(gap(p.ox, p.oy, 0, 70) < 0.001f && gap(p.ix, p.iy, -60, 80) < 0.001f && (p.flags & kPointSmooth) == 0, "Alt で片側だけにならない");
    k.host.drag(k.host.render(), Grab::In, 1, -90, -90);
    check(k.path().points[1].oy == 70 && k.path().points[1].iy == -90, "片側だけにした点のハンドルが、また一緒に動く");
    // Shift: 点から見て、縦か横
    put();
    k.host.hold(true, false);
    k.host.drag(k.host.render(), Grab::Out, 1, 20, 90);
    check(k.path().points[1].ox == 0 && k.path().points[1].oy == 90, "Shift でハンドルが縦にならない");
    put();
    f = k.host.render();
    k.host.drag(f, Grab::Point, 1, 55, 12);
    check(k.path().points[1].x == 55 && k.path().points[1].y == 0, "Shift で点が横にまっすぐ動かない");
    k.host.drag(f, Grab::Point, 1, 12, -55);  // 同じドラッグの続きで、縦の方が大きくなった
    check(k.path().points[1].x == 0 && k.path().points[1].y == -55, "Shift で点が縦にまっすぐ動かない (%.1f, %.1f)", k.path().points[1].x, k.path().points[1].y);
    // Shift の間は、吸着先を出さない。離して動かすと戻る
    check(k.host.render().targets.empty(), "Shift で点を動かしている間も、吸着先が出ている");
    k.host.hold(false, false);
    k.host.drag(f, Grab::Point, 1, 40, -55);
    check(!k.host.render().targets.empty(), "Shift を離しても、吸着先が戻らない");
}

// ほんの少し動かすと、選ぶだけ。動き出した後は、元の場所の近くへも置ける
void nudge(Kit& k) {
    k.host.reset();
    const PathPoint before = k.path().points[1];
    const Frame f = k.host.render();
    k.host.drag(f, Grab::Point, 1, before.x + 1.5f, before.y - 1.5f);
    check(k.path().selected == 1 && k.path().points[1].x == before.x && k.path().points[1].y == before.y, "少し動かしただけで、点の場所が変わる");
    k.host.drag(f, Grab::Point, 1, before.x + 30, before.y);
    k.host.drag(f, Grab::Point, 1, before.x + 1, before.y);
    check(near_to(k.path().points[1], before.x + 1, before.y), "動き出した後に、1px だけずらした所へ置けない");
}

void add_by_drag(Kit& k) {
    // 引っ張り始めた所では、形が変わらない
    k.host.reset();
    const Path before = to_path(k.path());
    Frame f = k.host.render();
    const Vec3 at = *segment_point(k.path(), 0, 0.5);
    k.host.drag(f, Grab::Insert, 0, static_cast<float>(at.x), static_cast<float>(at.y));
    check(k.path().count == 3 && k.path().selected == 1, "点が増えない (%u 個)", k.path().count);
    check_mesh("足した直後", k.host.render(), before, k.style(), 0.25f);
    // 同じドラッグの続きでは、足した点が動く
    for (int step = 1; step <= 8; ++step) {
        const float x = static_cast<float>(at.x) + static_cast<float>(step) * 7.5f, y = static_cast<float>(at.y) - static_cast<float>(step) * 11.0f;
        k.host.drag(f, Grab::Insert, 0, x, y);
        check(k.path().count == 3, "1 回のドラッグで点が %u 個になった", k.path().count);
        const Frame g = k.host.render();
        check_at("足した点", g, Grab::Point, 1, x, y);
        check_marks("足した点", g, k.path());
    }
    f = k.host.render();
    save(f, L"72_added.png", 800, 640);

    // 端の先の印: 線の終わりと初め
    k.host.reset();
    f = k.host.render();
    const PathPoint first = k.path().points[0], last = k.path().points[1];
    k.host.drag(f, Grab::Extend, 1, 300, 80);
    k.host.drag(f, Grab::Extend, 1, 330, 120);
    check(k.path().count == 3 && near_to(k.path().points[2], 330, 120) && k.path().selected == 2, "線の終わりが伸びない");
    check(k.path().points[1].x == last.x && k.path().points[0].x == first.x, "伸ばすと、元の点が動く");
    check(is_smooth(k.path(), 1), "ハンドルのある端から伸ばすと、角になる");
    f = k.host.render();
    k.host.drag(f, Grab::Extend, 0, -320, -90);
    k.host.drag(f, Grab::Extend, 0, -330, -100);
    check(k.path().count == 4 && near_to(k.path().points[0], -330, -100) && k.path().selected == 0, "線の初めが伸びない");
    check(k.path().points[1].x == first.x && near_to(k.path().points[3], 330, 120), "初めを伸ばすと、ほかの点が動く");
    f = k.host.render();
    check_marks("伸ばした後", f, k.path());
    check_mesh("伸ばした後", f, to_path(k.path()), k.style(), 0.25f);
    save(f, L"73_extended.png", 800, 640);
    // Shift: 端の点から見て、縦か横
    k.host.hold(true, false);
    k.host.drag(f, Grab::Extend, 3, 420, 150);
    k.host.drag(f, Grab::Extend, 3, 430, 160);
    k.host.hold(false, false);
    check(k.path().count == 5 && near_to(k.path().points[4], 430, 120), "Shift で、横にまっすぐ伸びない");

    // 折れ線から: 点が 1 個でも、両側に伸ばせる。まっすぐな線には、ハンドルが付かない
    set_points(k.path(), {pt(-50, 20)});
    f = k.host.render();
    check(f.points() == 1 && f.count(Grab::Extend) == 1, "点が 1 個のときの、伸ばす印が %d 個", f.count(Grab::Extend));
    k.host.drag(f, Grab::Extend, 0, 60, 30);
    k.host.drag(f, Grab::Extend, 0, 90, 30);
    check(k.path().count == 2 && near_to(k.path().points[1], 90, 30) && k.path().points[0].x == -50 && k.path().points[0].ox == 0, "1 個の点から線を引けない");
}

void closed_line(Kit& k) {
    k.host.reset();
    set_points(k.path(), {pt(-180, 100), pt(180, 100), pt(0, -140)});
    Frame f = k.host.render();
    check(f.count(Grab::Insert) == 2 && f.count(Grab::Extend) == 2, "開いた線の印の数が違う");
    k.closed->value = true;
    f = k.host.render();
    Path want = to_path(k.path());
    want[0].closed = true;
    check_mesh("閉じた線", f, want, k.style(), 0.25f);
    check_marks("閉じた線", f, k.path());
    check(f.count(Grab::Insert) == 3 && f.count(Grab::Extend) == 0, "閉じた線の印の数が違う");
    save(f, L"74_closed.png", 800, 640);
    k.host.drag(f, Grab::Insert, 2, -200, -60);  // 最後の点と最初の点の間
    check(k.path().count == 4 && k.path().points[3].x == -200 && k.path().flags == kPathClosed, "閉じる区間に点を足せない");
    k.closed->value = false;
    check(k.host.render().count(Grab::Extend) == 2, "「閉じる」を外しても、開いた線に戻らない");
}

void ribbon(Kit& k) {
    k.host.reset();
    set_points(k.path(), {pt(-260, 40, 0, 0, 120, -160), pt(0, 0, -80, 60, 80, -60), pt(260, -40, -120, 160)});
    k.path().points[1].flags = kPointSmooth;
    k.path().selected = 1;
    k.width->value = 70;
    k.pen->value = static_cast<int>(Pen::Flat);
    Frame f = k.host.render();
    check(f.count(Grab::Twist) == 3, "平らなペンで、ねじれの印が %d 個", f.count(Grab::Twist));
    const Anchor* a = f.find(Grab::Twist, 1);
    if (!a) return;
    // 線を軸に、60 度・270 度・1 周と少し
    const PathPoint p = k.path().points[1];
    const float dx = f.anchor_x(*a) - p.x, dy = f.anchor_y(*a) - p.y;
    float total = 0;
    for (const float to : {60.0f, 150.0f, 270.0f, 380.0f}) {
        const float r = to * std::numbers::pi_v<float> / 180.0f;
        k.host.drag(f, Grab::Twist, 1, p.x + dx * std::cos(r) - dy * std::sin(r), p.y + dx * std::sin(r) + dy * std::cos(r));
        total = k.path().points[1].twist;
        check(std::abs(total - to) < 0.05f, "ねじれの印を %.0f 度まで回すと %.2f 度になった", to, total);
        const Frame g = k.host.render();
        const Anchor* b = g.find(Grab::Twist, 1);
        check(b && std::abs(std::remainder(std::atan2(g.anchor_y(*b) - p.y, g.anchor_x(*b) - p.x) - std::atan2(dy, dx) - r, 2 * std::numbers::pi_v<float>)) < 0.01f,
              "ねじれの印が、回した所についてこない");
        if (to == 60.0f) {
            check_marks("ねじれ", g, k.path());
            check_mesh("ねじれ", g, to_path(k.path()), k.style(), 0.5f);
            save(g, L"75_twist.png", 800, 640);
        }
    }
    k.host.hold(true, false);
    const float r = 52.0f * std::numbers::pi_v<float> / 180.0f;
    k.path().points[1].twist = 0;
    k.host.drag(f, Grab::Twist, 1, p.x + dx * std::cos(r) - dy * std::sin(r), p.y + dx * std::sin(r) + dy * std::cos(r));
    k.host.hold(false, false);
    check(std::abs(k.path().points[1].twist - 45.0f) < 0.01f, "Shift で、ねじれが 15 度ずつにならない (%.2f)", k.path().points[1].twist);
    // トラックバーのねじれ: 始点から終点へまっすぐ変わる角度が、点のねじれに足される
    k.path().points[1].twist = 0;
    k.twist_end->value = 360;
    const PathData still = k.path();
    f = k.host.render();
    save(f, L"79_twist_track.png", 800, 640);
    check_mesh("トラックバーのねじれ", f, to_path(k.path()), k.style(), 0.5f, 1.0f, false, Layout(), 0, 360);
    check_marks("トラックバーのねじれ", f, k.path());
    check(std::memcmp(&still, &k.path(), sizeof(still)) == 0, "トラックバーのねじれで、保存データが変わる");
    const Anchor* t = f.find(Grab::Twist, 1);
    check(t != nullptr, "トラックバーでねじると、ねじれの印が消える");
    if (t) {  // 印は合計の角度の向きに出て、つかんだだけでは変わらない
        k.host.drag(f, Grab::Twist, 1, f.anchor_x(*t), f.anchor_y(*t));
        check(std::abs(std::remainder(k.path().points[1].twist, 360.0f)) < 0.05f, "ねじれの印をつかんだだけで、点のねじれが %.2f 度になる", k.path().points[1].twist);
    }
    k.path().points[1].twist = 0;
    k.twist_start->value = k.twist_end->value = 60;  // 同じ値なら、線全体が同じだけ回る
    f = k.host.render();
    save(f, L"79_twist_same.png", 800, 640);
    check_mesh("線全体のねじれ", f, to_path(k.path()), k.style(), 0.5f, 1.0f, false, Layout(), 60, 60);
    k.pen->value = static_cast<int>(Pen::Round);
    const Frame round = k.host.render();
    k.twist_start->value = k.twist_end->value = 0;
    check(same(round.picture, k.host.render().picture), "丸いペンなのに、ねじれで絵が変わる");
}

void shapes_1_to_8(Kit& k) {
    k.host.reset();
    set_points(k.path(0), {pt(-220, 60, 0, 0, 100, -200), pt(0, 0, -60, 90, 60, -90), pt(220, -60, -100, 200)});
    const PathData first = k.path(0);
    const Frame one = k.host.render();
    // まだ作っていない形は、手前の形と同じ。描いただけでは作られない
    for (const double v : {1.5, 2.0, 5.37, 8.0}) {
        k.morph->value = v;
        check(same(one.picture, k.host.render().picture), "まだ作っていない「形」%.2f が、形 1 と違う", v);
    }
    check(k.path(1).count == 0 && k.path(7).count == 0, "描いただけで、形 2〜8 が作られた");
    // 形 2 にして動かすと、形 1 の写しから作られる。形 1 は変わらない
    k.morph->value = 2;
    k.host.drag(k.host.render(), Grab::Point, 1, 40, 150);
    PathData want = first;
    move_point(want, 1, 40, 150);
    check(std::memcmp(&k.path(1), &want, sizeof(want)) == 0, "形 2 が、形 1 を写したものになっていない");
    check(std::memcmp(&k.path(0), &first, sizeof(first)) == 0, "形 2 を直すと、形 1 が変わる");
    k.morph->value = 4;
    check_mesh("形 4 (まだ作っていない)", k.host.render(), to_path(k.path(1)), k.style(), 0.25f);

    // 間の形。直すのは近い方
    for (const double t : {0.25, 0.5, 0.8}) {
        k.morph->value = 1 + t;
        const Frame f = k.host.render();
        check_mesh("形 1 と 2 の間", f, morph_path(to_path(k.path(0)), to_path(k.path(1)), t), k.style(), 0.25f);
        const PathData& edit = k.path(t < 0.5 ? 0 : 1);
        check_at("間のとき直す形", f, Grab::Point, 1, edit.points[1].x, edit.points[1].y);
        if (t == 0.5) save(f, L"76_morph.png", 800, 640);
    }
    // 点の数が違っても、両端の形はそのまま
    set_points(k.path(2), {pt(-200, -100), pt(200, -100), pt(200, 100), pt(-200, 100), pt(-200, 0)});
    k.morph->value = 3;
    check_mesh("形 3", k.host.render(), to_path(k.path(2)), k.style(), 0.25f);
    k.morph->value = 2.5;
    check_mesh("形 2 と 3 の間", k.host.render(), morph_path(to_path(k.path(1)), to_path(k.path(2)), 0.5), k.style(), 0.25f);

    // 読めない形: 手前の形で描き、警告を 1 回だけ出し、書き換えない。戻すと警告も消える
    k.path(2).version = 9;
    const PathData broken = k.path(2);
    k.host.warnings.clear();
    k.morph->value = 3;
    const Frame f = k.host.render();
    k.host.render();
    check_mesh("読めない形 3", f, to_path(k.path(1)), k.style(), 0.25f);
    check(k.host.warnings.size() == 1 && contains(k.host.warnings, L"「形3」を読めないので、手前の形で描きます"), "読めない形の警告が %zu 回", k.host.warnings.size());
    check(f.anchors.empty(), "読めない形をつかめる");
    k.host.press(L"点を追加");
    check(std::memcmp(&broken, &k.path(2), sizeof(broken)) == 0 && k.host.writes == 0, "読めない形が書き換わった");
}

void convert(Kit& k) {
    for (int kind = 0; kind < kShapeKindCount; ++kind) {
        for (const float corner : {0.0f, 40.0f}) {
            k.host.reset();
            k.source->value = 1;
            k.shape->value = kind;
            k.corner->value = corner;
            const Frame before = k.host.render();
            check(before.anchors.empty(), "図形 %d に印が出る", kind);
            check(k.host.press(L"パスに変換"), "「パスに変換」ボタンが無い");
            check(k.source->value == 0, "図形 %d: 「種類」がパスにならない", kind);
            const Frame after = k.host.render();
            check(same(before.picture, after.picture), "図形 %d (丸み %.0f) をパスにすると、絵が変わる", kind, corner);
            check(after.points() == static_cast<int>(k.path().count) && after.points() >= 2, "図形 %d: 点が %d 個", kind, after.points());
            check(k.host.warnings.empty(), "図形 %d: 警告が出る", kind);
            // 点を動かさなくても、印が出ている
            check(after.count(Grab::Width) >= 1 && (after.points() > 8 || after.count(Grab::Width) + after.count(Grab::WidthLeft) >= after.points()),
                  "図形 %d: 変換した直後の太さの印が %d 個", kind, after.count(Grab::Width));
            if (kind == static_cast<int>(ShapeKind::Heart) && corner == 0) save(after, L"77_heart_path.png", 800, 640);
        }
    }
    // 今の「形」に入る
    k.host.reset();
    k.source->value = 1;
    k.morph->value = 3;
    k.host.press(L"パスに変換");
    check(k.path(2).count == 8 && k.path(0).count == 2 && k.closed->value, "「形」3 のときに、形 3 へ入らない");
}

void buttons(Kit& k) {
    k.host.reset();
    // 点を追加: 形は変わらない。線の終わりなら先へ伸びる
    const Path before = to_path(k.path());
    check(k.host.press(L"点を追加"), "「点を追加」ボタンが無い");
    check(k.path().count == 3 && k.path().selected == 1 && k.host.writes == 1, "「点を追加」で点が %u 個、書き込みが %d 回", k.path().count, k.host.writes);
    const Frame added = k.host.render();
    check_mesh("点を追加", added, before, k.style(), 0.25f);
    check(added.find(Grab::Width, 1) && added.find(Grab::In, 1) && added.find(Grab::Out, 1), "「点を追加」の直後に、足した点の印が出ない");
    k.path().selected = 2;
    k.host.press(L"点を追加");
    check(k.path().count == 4 && k.path().selected == 3, "線の終わりで「点を追加」しても伸びない");
    // なめらか ↔ 角
    k.path().selected = 1;
    k.host.press(L"なめらか");
    check(!is_smooth(k.path(), 1) && k.path().points[1].ox == 0, "「なめらか」で角にならない");
    k.host.press(L"なめらか");
    check(is_smooth(k.path(), 1) && gap(0, 0, k.path().points[1].ox, k.path().points[1].oy) > 10, "「なめらか」で、なめらかに戻らない");
    // 点を削除: 2 個までは減らせる。それより減らすときは、書き換えずにログに出す
    k.host.press(L"点を削除");
    k.host.press(L"点を削除");
    check(k.path().count == 2, "「点を削除」で点が %u 個", k.path().count);
    const int writes = k.host.writes;
    k.host.press(L"点を削除");
    check(k.path().count == 2 && k.host.writes == writes && contains(k.host.log, L"「点を削除」: 点を 2 個より少なくはできません"), "2 個のときの「点を削除」が違う");
    // まだ作っていない形 2 で押すと、手前の形の写しに足す
    k.morph->value = 2;
    k.host.press(L"点を追加");
    check(k.path(1).count == 3 && k.path(0).count == 2, "形 2 で「点を追加」すると、形 1 が %u 個、形 2 が %u 個", k.path(0).count, k.path(1).count);
    // 図形のときは何もしない
    k.source->value = 1;
    const int now = k.host.writes;
    k.host.press(L"点を追加");
    k.host.press(L"なめらか");
    check(k.host.writes == now, "図形のときに、点のボタンが書き換える");
    check(k.host.warnings.empty(), "ボタンで警告が出る");
}

// 点が多いとき: 印を減らす。上限なら、増やす印を出さない
void many_points(Kit& k) {
    k.host.reset();
    for (const std::uint32_t n : {std::uint32_t{40}, kMaxPathPoints}) {
        PathData& p = k.path();
        p.count = n;
        for (std::uint32_t i = 0; i < n; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(n - 1);
            p.points[i] = pt(-800 + 1600 * t, 300 * std::sin(t * 30), -3, 0, 3, 0);
        }
        p.selected = 10;
        const Frame f = k.host.render();
        check(f.points() == static_cast<int>(n) && f.count(Grab::In) == 3 && f.count(Grab::Out) == 3, "点が %u 個: ハンドルの印が %d 個", n, f.count(Grab::In));
        check(f.count(Grab::Insert) <= 2 && f.count(Grab::Extend) == (n < kMaxPathPoints ? 2 : 0), "点が %u 個: 足す印が %d 個", n, f.count(Grab::Insert));
        check(f.lines.size() < 1700, "点が %u 個: 線が %zu 本", n, f.lines.size());
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 20; ++i) {
            k.host.drag(f, Grab::Point, 10, f.anchor_x(*f.find(10)), 100.0f + static_cast<float>(i));
            k.host.render();
        }
        std::printf("点 %u 個を動かしながら描く: 1 回 %.1f ms (読み戻しも入れて、WARP)\n", n, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 20.0);
    }
    // 上限の 1 つ手前から足して、続けて動かす
    k.path().count = kMaxPathPoints - 1;
    k.path().selected = kMaxPathPoints - 2;
    const Frame f = k.host.render();
    check(k.host.drag(f, Grab::Extend, static_cast<int>(kMaxPathPoints) - 2, 900, 300), "最後の 1 個を足せない");
    k.host.drag(f, Grab::Extend, static_cast<int>(kMaxPathPoints) - 2, 910, 310);
    check(k.path().count == kMaxPathPoints && near_to(k.path().points[kMaxPathPoints - 1], 910, 310), "上限の点が動かない");
}

// 点ごとの太さは、なめらかにつながる
void point_widths(Kit& k) {
    k.host.reset();
    k.width->value = 60;
    set_points(k.path(), {pt(-300, 60, 0, 0, 90, -150, 0.1f), pt(-60, 0, -70, 60, 70, -60, 1.6f), pt(130, 20, -60, -40, 60, 40, 0.5f), pt(300, -60, -60, 40, 0, 0, 1.2f)});
    k.path().selected = 1;
    const Frame f = k.host.render();
    save(f, L"78_point_widths.png", 800, 640);
    check_mesh("点ごとの太さ", f, to_path(k.path()), k.style(), 0.25f);
    check_marks("点ごとの太さ", f, k.path());
    // 太さのモードを変えても、印は線の縁にある
    k.mode->value = 1;  // 始終 (100% → 0%)
    const Frame g = k.host.render();
    const Anchor* a = g.find(Grab::Width, 1);
    check(a != nullptr, "太さのモードを変えると、太さの印が消える");
    if (!a) return;
    const PathPoint p = k.path().points[1];
    const double scale = 1.0 - place_of(k.path(), 1);
    check(std::abs(gap(g.anchor_x(*a), g.anchor_y(*a), p.x, p.y) - (30.0 * scale * 1.6 + 36.0)) < 0.5, "始終のとき、太さの印が縁から離れている");
}

void drag_log(Kit& k) {
    k.host.reset();
    k.log->value = true;
    Frame f = k.host.render();
    k.host.log.clear();
    k.host.drag(f, Grab::Out, 0, 10, 20);
    k.host.drag(f, Grab::Out, 0, 12, 22);
    k.host.hold(false, true);
    k.host.drag(f, Grab::Out, 0, 14, 24);
    k.host.hold(false, false);
    check(k.host.log.size() == 2 && contains(k.host.log, L"アンカー 形1 出るハンドル1") && contains(k.host.log, L"Alt=1"), "ドラッグのログが %zu 行", k.host.log.size());
    k.host.render();
    for (const std::wstring& l : k.host.log) print_utf8("log", l);
    k.host.reset();
}

}  // namespace

void path_scenes(FakeHost& host) {
    host.reset();
    count_samples(host);
    Kit k{host};
    if (!k.ok()) {
        check(false, "S3 の項目が足りない");
        return;
    }
    placed(k);
    s_curve(k);
    handles(k);
    nudge(k);
    add_by_drag(k);
    closed_line(k);
    ribbon(k);
    shapes_1_to_8(k);
    convert(k);
    buttons(k);
    many_points(k);
    point_widths(k);
    drag_log(k);
}

}  // namespace stroke::host_test
