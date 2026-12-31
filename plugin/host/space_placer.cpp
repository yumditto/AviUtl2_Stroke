#include "space_placer.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>

#include "log.hpp"
#include "stroke/bezier.hpp"
#include "stroke/share_work.hpp"
#include "stroke/trail.hpp"

namespace stroke::host {

namespace {

using Microsoft::WRL::ComPtr;

constexpr int kBeyond = 2;        // 画面の外まで描いておく幅 (px)
constexpr int kBeyondMore = 256;  // 後ろにフィルタ効果があるとき。ぼかしや発光が、画面の外の線からも届くように
constexpr int kBatch = 3 * 100000;  // 1 回で渡す頂点の数 (上限は SDK に書かれていないので分ける)

static_assert(sizeof(HostVertex) == sizeof(VERTEX_TEXTURE) && offsetof(HostVertex, u) == offsetof(VERTEX_TEXTURE, u) &&
              offsetof(HostVertex, a) == offsetof(VERTEX_TEXTURE, a));

// このオブジェクトの「線」より後ろに、効いているフィルタ効果があるか。分からなければ、あるとみなす
bool has_more_effects(const FILTER_PROC_VIDEO& video) {
    const EDIT_SECTION* const e = video.edit;
    if (!e || !e->get_effect_list || !e->get_effect_enable || !video.object->effect_handle) return true;
    EFFECT_HANDLE list[256] = {};
    const int count = std::min(e->get_effect_list(video.object->handle, list, static_cast<int>(std::size(list))), static_cast<int>(std::size(list)));
    int own = 0;
    while (own < count && list[own] != video.object->effect_handle) ++own;
    if (own >= count) return true;
    int enabled = 0;
    for (int i = own + 1; i < count; ++i) enabled += e->get_effect_enable(list[i]) ? 1 : 0;
    // 最後の 1 つは「標準描画」などの、画面に出すためのもの
    return enabled > 1;
}

std::wstring matrix_text(const float (&m)[4][4]) {
    std::wstring s;
    for (const auto& r : m) s += format(L"[%.6g %.6g %.6g %.6g]", static_cast<double>(r[0]), static_cast<double>(r[1]), static_cast<double>(r[2]), static_cast<double>(r[3]));
    return s;
}

// カメラ制御の値から作った写り方と、本体の行列の写り方を比べる (docs/PROJECT.md 9.2 の 9)。返すのは一番大きいずれ (px)
std::optional<double> camera_error(const CAMERA_PARAM& c, const View& world, double width, double height, double scale) {
    const Vec3 eye{c.pos.x, c.pos.y, c.pos.z}, target{c.target.x, c.target.y, c.target.z}, up{c.up.x, c.up.y, c.up.z};
    const auto cross = [](const Vec3& a, const Vec3& b) { return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; };
    const Vec3 ahead = unit(target - eye);
    const Vec3 right = unit(cross(ahead, up)), above = cross(right, ahead);
    if (norm(ahead) < 0.5 || norm(right) < 0.5) return std::nullopt;
    double best = 1e30;
    for (const double flip_x : {1.0, -1.0}) {  // 上の向きの符号と左右は、資料に書かれていないので、合う方を使う
        for (const double flip_y : {1.0, -1.0}) {
            double most = 0.0;
            for (const Vec3 d : {Vec3{}, Vec3{200, 0, 0}, Vec3{0, 200, 0}, Vec3{0, 0, 200}}) {
                const Vec3 p = target + d, from = p - eye;
                const double w = world.w.at(p), deep = dot(from, ahead);
                if (w <= 1.0 || deep <= 1.0) return std::nullopt;
                const double x = width * 0.5 + flip_x * dot(from, right) / deep * c.distance * scale, y = height * 0.5 + flip_y * dot(from, above) / deep * c.distance * scale;
                most = std::max(most, std::hypot(world.x.at(p) / w - x, world.y.at(p) / w - y));
            }
            best = std::min(best, most);
        }
    }
    return best;
}

// 本体の行列を読むための、見えない三角形
bool draw_probe(const FILTER_PROC_VIDEO& video) {
    std::vector<VERTEX_COLOR> probe;
    for (const auto& p : render::probe_points()) probe.push_back({p[0], p[1], p[2], 0, 0, 0, 0});
    return video.draw_poly(VERTEX_TYPE::TRIANGLE_COLOR, probe.data(), static_cast<int>(probe.size()), nullptr);
}

double ms_since(std::chrono::steady_clock::time_point start) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(); }

}  // namespace

std::optional<TurnMatch> read_turn_order(const FILTER_PROC_VIDEO& video) {
    if (!video.draw_poly || !video.get_framebuffer_texture2d || !video.param || !video.get_output_image_param) return std::nullopt;
    OBJECT_IMAGE_PARAM own{};
    ID3D11Texture2D* const screen = video.get_framebuffer_texture2d();
    if (!screen || !video.get_output_image_param(nullptr, 0.0, &own, static_cast<int>(sizeof(own)))) return std::nullopt;
    // 3 つの軸を別々の角度だけ回して、三角形がどこへ動いたかを読む
    const OBJECT_IMAGE_PARAM keep = *video.param;
    *video.param = {0, 0, 0, 30, 40, 50, 1, 1, 1, 0, 0, 0, 1};
    const bool drawn = draw_probe(video);
    *video.param = keep;
    if (!drawn) return std::nullopt;
    ComPtr<ID3D11Device> device;
    screen->GetDevice(&device);
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    render::MatrixReader reader;
    const render::HostMatrix m = reader.read(context.Get());
    if (!m.object_read) return std::nullopt;
    const GroupMove move{own.x, own.y, own.rz + 50.0, own.sx, own.z, own.rx + 30.0, own.ry + 40.0};
    return match_turn_order(m.object, std::span(&move, 1));
}

bool SpacePlacer::open(FILTER_PROC_VIDEO& video, bool log, std::wstring& error) {
    label_.clear();
    times_.clear();
    if (!video.draw_poly || !video.get_framebuffer_texture2d || !video.set_default_anchor || !video.set_sampler_mode || !video.param) {
        error = L"本体が古いので、3D 空間に置けません";
        return false;
    }
    ID3D11Texture2D* const screen = video.get_framebuffer_texture2d();
    if (!screen) {
        error = L"本体の描画先がありません";
        return false;
    }
    D3D11_TEXTURE2D_DESC desc{};
    screen->GetDesc(&desc);
    width_ = static_cast<int>(desc.Width);
    height_ = static_cast<int>(desc.Height);
    more_ = has_more_effects(video);
    // オブジェクトの原点を中心にして描く。中心の座標は使わない
    video.param->cx = video.param->cy = video.param->cz = 0;
    if (!draw_probe(video)) {
        error = L"本体の draw_poly が使えません";
        return false;
    }
    ComPtr<ID3D11Device> device;
    screen->GetDevice(&device);
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    const render::HostMatrix m = reader_.read(context.Get());
    const std::optional<View> view = m.ok ? view_from_matrix(m.all, width_, height_) : std::nullopt;
    if (log || !view) {
        label_ = format(L" 3D: 描画先=%dx%d 後ろの効果=%d 行列=", width_, height_, more_ ? 1 : 0) + matrix_text(m.world) + L" 物=" + matrix_text(m.object) + m.note;
    }
    if (!view) {
        error = L"本体のカメラを読めません:" + label_;
        return false;
    }
    view_ = *view;
    times_ = format(L" 行列=%.2fms", m.ms);
    if (!log) return true;

    // 資料に書かれていないことを、実機のログで確かめる
    const std::optional<View> world = view_from_matrix(m.world, width_, height_);
    CAMERA_PARAM camera{};
    if (!video.get_camera_param || !video.get_camera_param(&camera, static_cast<int>(sizeof(camera)))) {
        label_ += L" カメラ制御=なし";
    } else {
        const double scale = video.scene->height > 0 ? static_cast<double>(height_) / video.scene->height : 1.0;
        const std::optional<double> gap = world ? camera_error(camera, *world, width_, height_, scale) : std::nullopt;
        label_ += format(L" カメラ制御=位置(%.1f, %.1f, %.1f) 目標(%.1f, %.1f, %.1f) 上(%.3f, %.3f, %.3f) 傾き%.1f 距離%.1f", camera.pos.x, camera.pos.y, camera.pos.z, camera.target.x,
                         camera.target.y, camera.target.z, camera.up.x, camera.up.y, camera.up.z, camera.angle, camera.distance);
        label_ += gap ? format(L" 行列とのずれ=%.3fpx", *gap) : L" 行列とは比べられない";
    }
    OBJECT_IMAGE_PARAM own{};
    if (m.object_read && video.get_output_image_param && video.get_output_image_param(nullptr, 0.0, &own, static_cast<int>(sizeof(own)))) {
        const GroupMove move{own.x, own.y, own.rz, own.sx, own.z, own.rx, own.ry};
        const TurnMatch match = match_turn_order(m.object, std::span(&move, 1));
        label_ += format(L" 座標=(%.1f, %.1f, %.1f) 回転=(%.1f, %.1f, %.1f) 拡大=%.3f 回転の順=%d(ずれ %.3f%ls)", own.x, own.y, own.z, own.rx, own.ry, own.rz, own.sx,
                         static_cast<int>(match.order), std::min(match.error, 1e9), match.only ? L"、ほかの順では合わない" : L"");
    }
    return true;
}

Bounds SpacePlacer::screen() const {
    const int room = more_ ? kBeyondMore : kBeyond;
    return {static_cast<float>(-room), static_cast<float>(-room), static_cast<float>(width_ + room), static_cast<float>(height_ + room)};
}

ScreenArea SpacePlacer::picture(const Bounds& bounds) const {
    const Bounds all = screen();
    const auto edge = [](float v, float low, float high) { return static_cast<int>(std::clamp(v, low, high)); };
    const int left = edge(std::floor(bounds.left) - 1.0f, all.left, all.right), top = edge(std::floor(bounds.top) - 1.0f, all.top, all.bottom);
    const int right = edge(std::ceil(bounds.right) + 1.0f, all.left, all.right), bottom = edge(std::ceil(bounds.bottom) + 1.0f, all.top, all.bottom);
    return {left, top, std::max((right - left + 1) / 2 * 2, 2), std::max((bottom - top + 1) / 2 * 2, 2)};
}

bool SpacePlacer::place(FILTER_PROC_VIDEO& video, render::Renderer& renderer, const SpaceMesh& mesh, const ScreenArea& picture, std::wstring& error) {
    if (mesh.pieces.empty()) return true;
    ScreenArea area = picture;
    bool moved = false;
    if (more_ && video.exec_effect) {
        const auto start = std::chrono::steady_clock::now();
        const OBJECT_IMAGE_PARAM before = *video.param;
        if (!video.exec_effect(nullptr, nullptr, 0, nullptr)) {
            error = L"後ろのフィルタ効果を掛けられません";  // 絵はそのまま置く
        }
        OBJECT_IMAGE_PARAM& p = *video.param;
        ID3D11Texture2D* const image = video.get_image_texture2d();
        if (!image) return true;  // 効果が画像を消した
        D3D11_TEXTURE2D_DESC desc{};
        image->GetDesc(&desc);
        // 効果は、絵のまわりを広げたり切ったりする。原点が動いた分だけ、板の場所をずらす
        const int w = static_cast<int>(desc.Width), h = static_cast<int>(desc.Height);
        area = {area.left + static_cast<int>(std::lround((area.width - w) * 0.5 - static_cast<double>(p.cx))),
                area.top + static_cast<int>(std::lround((area.height - h) * 0.5 - static_cast<double>(p.cy))), w, h};
        p.cx = p.cy = p.cz = 0;
        const auto differs = [](float a, float b) { return std::abs(a - b) > 1e-4f; };
        moved = differs(p.x, before.x) || differs(p.y, before.y) || differs(p.z, before.z) || differs(p.rx, before.rx) || differs(p.ry, before.ry) || differs(p.rz, before.rz) ||
                differs(p.sx, before.sx) || differs(p.sy, before.sy) || differs(p.sz, before.sz);
        times_ += format(L" 効果=%.2fms(%dx%d)", ms_since(start), w, h);
    }
    auto start = std::chrono::steady_clock::now();
    std::wstring reason;
    DepthPicture depth = renderer.map_depth(reason);
    depth.area = picture;
    depth.front = static_cast<double>(mesh.front_w);
    if (!depth.data) {
        if (reason.empty()) return true;  // 不透明度が 0 などで、何も描いていない
        error = reason;
        return false;
    }
    times_ += format(L" 奥行き待ち=%.2fms", ms_since(start));
    start = std::chrono::steady_clock::now();
    cover_picture(board_, room_, depth, view_, area, more_, worker_count(static_cast<std::size_t>(area.width) * static_cast<std::size_t>(area.height) / 4096, kSpaceWorkers));
    renderer.unmap_depth();
    times_ += format(L" 板=%zu(%.2fms)", board_.size() / 6, ms_since(start));
    if (board_.empty()) return true;
    // 絵の画素と画面の画素が 1 対 1 なので、補間しない。後ろの効果がオブジェクトを動かしたときだけ、ずれるので補間する
    video.set_sampler_mode(moved ? SAMPLER_MODE::CLIP : SAMPLER_MODE::DOT);
    if (video.set_culling_state) video.set_culling_state(false);
    start = std::chrono::steady_clock::now();
    for (std::size_t from = 0; from < board_.size(); from += static_cast<std::size_t>(kBatch)) {
        const int count = static_cast<int>(std::min(board_.size() - from, static_cast<std::size_t>(kBatch)));
        if (!video.draw_poly(VERTEX_TYPE::TRIANGLE_TEXTURE, board_.data() + from, count, L"object")) {
            error = L"本体の draw_poly が失敗しました";
            return false;
        }
    }
    times_ += format(L" 本体へ=%.2fms", ms_since(start));
    return true;
}

void SpacePlacer::reset() {
    reader_.reset();
    board_ = {};
    room_ = {};
}

}  // namespace stroke::host
