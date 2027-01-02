#pragma once
// 仮の本体のテストで共用する部品: 正解との比べ方・絵の書き出し・項目の値の入れ方
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>

#include "fake_host.hpp"
#include "image_io.hpp"
#include "mesh_probe.hpp"
#include "shader_code.hpp"
#include "stroke/color.hpp"
#include "stroke/gradient.hpp"
#include "stroke/layout.hpp"
#include "stroke/repeater.hpp"
#include "stroke/shapes.hpp"
#include "stroke/stroke_mesh.hpp"
#include "stroke_renderer.hpp"

namespace stroke::host_test {

using Microsoft::WRL::ComPtr;

inline std::filesystem::path g_out;  // 絵を書く所 (空なら書かない)

inline int g_failures = 0, g_checks = 0;

inline void check(bool ok, const char* fmt, ...) {
    ++g_checks;
    if (ok) return;
    ++g_failures;
    va_list args;
    va_start(args, fmt);
    std::printf("NG  ");
    std::vprintf(fmt, args);
    std::printf("\n");
    va_end(args);
}

struct Line {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0, width = 20;
    Rgb color{1, 1, 1};  // 本体の画像の値 (sRGB)
};

// 描いた絵の、縁の粗さの許し方。点の数で決まる (WARP は 8 点。手元の Wine は 4 点までしか使えない)
inline int g_samples = 8;
inline float edge_slack(bool best = false) { return (g_samples >= 8 ? 0.25f : 0.38f) * (best ? 0.5f : 1.0f); }

// 画素の中を 16x16 に分けて数えた、丸いペンの線の面積の割合 (シェーダとは別の方法で出した正解)
inline float true_coverage(const Line& l, float px, float py, float radius) {
    int hit = 0;
    const float dx = l.x1 - l.x0, dy = l.y1 - l.y0, dd = std::max(dx * dx + dy * dy, 1e-8f);
    for (int j = 0; j < 16; ++j) {
        for (int i = 0; i < 16; ++i) {
            const float x = px + (static_cast<float>(i) + 0.5f) / 16.0f - l.x0, y = py + (static_cast<float>(j) + 0.5f) / 16.0f - l.y0;
            const float t = std::clamp((x * dx + y * dy) / dd, 0.0f, 1.0f);
            if (std::hypot(x - dx * t, y - dy * t) <= radius) ++hit;
        }
    }
    return static_cast<float>(hit) / 256.0f;
}

// 描いた絵が、オブジェクトの座標で正しい場所にあるか・形と色が合っているか・画像の外へはみ出していないか
inline void check_line(const char* name, const Frame& f, const Line& l, bool best = false) {
    const Picture& p = f.picture;
    check(f.ok, "%s: 描けていない", name);
    if (p.pixels.empty()) {
        check(false, "%s: 画像が無い", name);
        return;
    }
    const float radius = std::max(l.width, 1.0f) * 0.5f, strength = std::min(l.width, 1.0f);
    float worst = 0.0f, worst_color = 0.0f;
    double area = 0.0, expected_area = 0.0;
    for (int y = 0; y < p.height; ++y) {
        for (int x = 0; x < p.width; ++x) {
            const Pixel& c = p.at(x, y);
            const float want = true_coverage(l, f.left() + static_cast<float>(x), f.top() + static_cast<float>(y), radius) * strength;
            worst = std::max(worst, std::abs(c.a - want));
            worst_color = std::max({worst_color, std::abs(c.r - l.color.r * c.a), std::abs(c.g - l.color.g * c.a), std::abs(c.b - l.color.b * c.a)});
            area += c.a;
            expected_area += want;
        }
    }
    check(worst < edge_slack(best), "%s: 濃さが正解と %.3f 違う画素がある", name, worst);
    check(std::abs(area - expected_area) <= expected_area * 0.01 + 0.5, "%s: 面積 %.1f (正解 %.1f)", name, area, expected_area);
    check(worst_color < 0.004f, "%s: 色が %.4f 違う画素がある", name, worst_color);
    const double full = std::hypot(l.x1 - l.x0, l.y1 - l.y0) * 2.0 * radius + 3.14159265 * radius * radius;
    check(std::abs(expected_area - full * strength) < full * strength * 0.02 + 0.5, "%s: 線が画像からはみ出している (%.1f / %.1f)", name,
          expected_area, full * strength);
}

// core の計算 (単体テストで正解の形と比べてある) から作った形と比べる。1 画素を (1 / step)² に分けて数える。
// 正解は部品の形から数える (1px より細い所は薄い)。opacity = 不透明度
inline void check_mesh(const char* name, const Frame& f, const StrokeMesh& mesh, const StrokeStyle& style, float step, float opacity = 1.0f, bool best = false) {
    const Picture& p = f.picture;
    check(f.ok && !p.pixels.empty(), "%s: 描けていない", name);
    if (p.pixels.empty()) return;
    test::Grid g;
    g.step = step;
    g.left = f.left();
    g.top = f.top();
    const int n = static_cast<int>(std::lround(1.0f / step));
    g.width = p.width * n;
    g.height = p.height * n;
    test::cover_into(g, mesh, style);
    float worst = 0.0f;
    double area = 0.0, want_area = 0.0;
    int bad_x = 0, bad_y = 0, holes = 0, hole_x = 0, hole_y = 0;
    const auto filled = [&](int x, int y) {
        for (int j = 0; j < n; ++j) {
            for (int i = 0; i < n; ++i) {
                if (g.level(x * n + i, y * n + j) < 1.0f) return false;
            }
        }
        return true;
    };
    for (int y = 0; y < p.height; ++y) {
        for (int x = 0; x < p.width; ++x) {
            // 線の中 (まわりの画素も全部中) なのに薄い所。部品のつなぎ目のすき間 (2 本の縁がちょうど接する所は、わずかに薄くなるので除く)
            if (x > 0 && y > 0 && x + 1 < p.width && y + 1 < p.height && p.at(x, y).a < opacity * 0.8f && filled(x, y) && filled(x - 1, y) &&
                filled(x + 1, y) && filled(x, y - 1) && filled(x, y + 1)) {
                ++holes;
                hole_x = x;
                hole_y = y;
            }
            float sum = 0;
            for (int j = 0; j < n; ++j) {
                for (int i = 0; i < n; ++i) sum += g.level(x * n + i, y * n + j);
            }
            const float want = sum / static_cast<float>(n * n) * opacity, d = std::abs(p.at(x, y).a - want);
            area += p.at(x, y).a;
            want_area += want;
            if (d <= worst) continue;
            worst = d;
            bad_x = x;
            bad_y = y;
        }
    }
    check(holes == 0, "%s: 線の中に穴が %d 個ある (%.0f, %.0f)、濃さ %.3f", name, holes, f.left() + static_cast<float>(hole_x), f.top() + static_cast<float>(hole_y),
          p.at(hole_x, hole_y).a);
    const float slack = edge_slack(best) + step * 0.6f;
    check(worst < slack, "%s: 濃さが正解と %.3f 違う画素がある (%.0f, %.0f)", name, worst, f.left() + static_cast<float>(bad_x), f.top() + static_cast<float>(bad_y));
    check(std::abs(area - want_area) <= want_area * 0.01 + 1.0, "%s: 面積 %.1f (正解 %.1f)", name, area, want_area);
}
inline void check_mesh(const char* name, const Frame& f, const Path& path, const StrokeStyle& style, float step, float opacity = 1.0f, bool best = false,
                const Layout& layout = Layout(), double twist_start = 0, double twist_end = 0) {
    if (f.picture.pixels.empty()) return check(false, "%s: 描けていない", name);
    const std::vector<FlatContour> lines = flatten(path, 0.02, style.width * 0.5, {style.pen == Pen::Flat, twist_start, twist_end});
    check_mesh(name, f, build_mesh(lay_out(lines, layout, style.width * 0.5, 0.02), style, 0.02), style, step, opacity, best);
}

// 両端のアンカーが、線の端の真ん中に出ているか
inline void check_anchors(const char* name, const Frame& f, const Line& l) {
    check(f.points() == 2, "%s: 点が %d 個", name, f.points());
    if (f.points() != 2) return;
    const float x[2] = {l.x0, l.x1}, y[2] = {l.y0, l.y1};
    for (int i = 0; i < 2; ++i) {
        const float ax = f.anchor_x(*f.find(i)), ay = f.anchor_y(*f.find(i));
        check(std::hypot(ax - x[i], ay - y[i]) < 0.01f, "%s: 点 %d が (%.1f, %.1f) に出ている (線の端は (%.1f, %.1f))", name, i + 1, ax, ay, x[i],
              y[i]);
    }
}

inline bool same(const Picture& a, const Picture& b) {
    return a.width == b.width && a.height == b.height && !a.pixels.empty() &&
           std::memcmp(a.pixels.data(), b.pixels.data(), a.pixels.size() * sizeof(Pixel)) == 0;
}

// 灰色の画面の真ん中にオブジェクトを置いた絵。アンカーの場所に印を付ける
inline Image compose(const Frame& f, int width, int height) {
    Image out;
    out.width = width;
    out.height = height;
    out.rgb.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3, 0);
    const int left = static_cast<int>(std::lround(f.left())) + width / 2, top = static_cast<int>(std::lround(f.top())) + height / 2;
    const auto put = [&](int x, int y, const Pixel& c) {
        if (x < 0 || y < 0 || x >= width || y >= height) return;
        std::uint8_t* d = &out.rgb[(static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 3];
        const float v[3] = {c.r, c.g, c.b};
        for (int i = 0; i < 3; ++i) d[i] = static_cast<std::uint8_t>(std::lround(std::clamp(v[i] + 0.19f * (1.0f - std::min(c.a, 1.0f)), 0.0f, 1.0f) * 255.0f));
    };
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) put(x, y, {});
    }
    for (int y = 0; y < f.picture.height; ++y) {
        for (int x = 0; x < f.picture.width; ++x) put(left + x, top + y, f.picture.at(x, y));
    }
    // 印の見た目は本物と同じではない (大きさと場所だけの目安)
    const auto to_x = [&](float x) { return f.param.x - f.param.cx + x + static_cast<float>(width) * 0.5f; };
    const auto to_y = [&](float y) { return f.param.y - f.param.cy + y + static_cast<float>(height) * 0.5f; };
    const auto ink = [](const PIXEL_RGBA& c) { return Pixel{c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, 1.0f}; };
    const Pixel plain{0.25f, 0.55f, 1.0f, 1.0f};
    for (const AnchorLine& l : f.lines) {
        const float dx = l.x1 - l.x0, dy = l.y1 - l.y0;
        const int n = std::max(1, static_cast<int>(std::hypot(dx, dy) * 2.0f));
        for (int i = 0; i <= n; ++i) {
            if (l.colored && i % 12 >= 7) continue;
            const float t = static_cast<float>(i) / static_cast<float>(n);
            put(static_cast<int>(std::lround(to_x(l.x0 + dx * t))), static_cast<int>(std::lround(to_y(l.y0 + dy * t))), l.colored ? ink(l.color) : plain);
        }
    }
    const auto disc = [&](float x, float y, float inner, float outer, const Pixel& c) {
        const int r = static_cast<int>(outer) + 1, cx = static_cast<int>(std::lround(to_x(x))), cy = static_cast<int>(std::lround(to_y(y)));
        for (int j = -r; j <= r; ++j) {
            for (int i = -r; i <= r; ++i) {
                const float d = std::hypot(static_cast<float>(i), static_cast<float>(j));
                if (d >= inner && d <= outer) put(cx + i, cy + j, c);
            }
        }
    };
    for (const Anchor& a : f.anchors) disc(a.x, a.y, 0, (a.flag & ANCHOR_HANDLE::FLAG_SMALL_POINT) != 0 ? 3.5f : 6.0f, plain);
    for (const AnchorDot& d : f.dots) {
        const bool little = (d.flag & ANCHOR_HANDLE::FLAG_SMALL_POINT) != 0;
        disc(d.x, d.y, little ? 3.5f : 6.5f, little ? 5.5f : 9.0f, ink(d.color));
    }
    return out;
}

// 本体が使っている状態の見本。プラグインが描いた後も同じ物が付いたままか
struct HostState {
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11Buffer> buffer;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11RasterizerState> raster;
    D3D11_VIEWPORT viewport{3, 4, 50, 60, 0, 1};

    bool create(ID3D11Device* device) {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = td.Height = 64;
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.SampleDesc.Count = 1;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> tex;
        const D3D11_BUFFER_DESC bd{64, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
        D3D11_BLEND_DESC blend_desc{};
        blend_desc.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE,
                                      D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_BACK;
        return SUCCEEDED(device->CreateTexture2D(&td, nullptr, &tex)) && SUCCEEDED(device->CreateRenderTargetView(tex.Get(), nullptr, &rtv)) &&
               SUCCEEDED(device->CreateBuffer(&bd, nullptr, &buffer)) && SUCCEEDED(device->CreateBlendState(&blend_desc, &blend)) &&
               SUCCEEDED(device->CreateRasterizerState(&rd, &raster));
    }
    void apply(ID3D11DeviceContext* ctx) const {
        ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
        const float factor[4] = {0.1f, 0.2f, 0.3f, 0.4f};
        ctx->OMSetBlendState(blend.Get(), factor, 0x0F0F0F0F);
        ctx->VSSetConstantBuffers(0, 1, buffer.GetAddressOf());
        ctx->PSSetConstantBuffers(0, 1, buffer.GetAddressOf());
        ctx->RSSetState(raster.Get());
        ctx->RSSetViewports(1, &viewport);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
    }
    bool still_there(ID3D11DeviceContext* ctx) const {
        ComPtr<ID3D11RenderTargetView> r;
        ComPtr<ID3D11Buffer> vs, ps;
        ComPtr<ID3D11BlendState> b;
        ComPtr<ID3D11RasterizerState> rs;
        ComPtr<ID3D11VertexShader> shader;
        float factor[4];
        UINT mask = 0, count = 1;
        D3D11_VIEWPORT vp{};
        D3D11_PRIMITIVE_TOPOLOGY topology{};
        ctx->OMGetRenderTargets(1, &r, nullptr);
        ctx->OMGetBlendState(&b, factor, &mask);
        ctx->VSGetConstantBuffers(0, 1, &vs);
        ctx->PSGetConstantBuffers(0, 1, &ps);
        ctx->VSGetShader(&shader, nullptr, nullptr);
        ctx->RSGetState(&rs);
        ctx->RSGetViewports(&count, &vp);
        ctx->IAGetPrimitiveTopology(&topology);
        return r == rtv && b == blend && vs == buffer && ps == buffer && rs == raster && !shader && mask == 0x0F0F0F0F && factor[2] == 0.3f &&
               count == 1 && std::memcmp(&vp, &viewport, sizeof(vp)) == 0 && topology == D3D11_PRIMITIVE_TOPOLOGY_LINELIST;
    }
};

inline bool contains(const std::vector<std::wstring>& lines, const wchar_t* text) {
    return std::any_of(lines.begin(), lines.end(), [&](const std::wstring& l) { return l.find(text) != std::wstring::npos; });
}

inline void print_utf8(const char* head, const std::wstring& line) {
    char utf8[4096] = {};
    WideCharToMultiByte(CP_UTF8, 0, line.c_str(), -1, utf8, sizeof(utf8), nullptr, nullptr);
    std::printf("%s %s\n", head, utf8);
}

inline void check_shaders() {
    for (const render::ShaderVariant& v : render::shader_variants()) {
        ComPtr<ID3DBlob> compiled;
        std::wstring error;
        check(render::compile_shader(v, compiled, error), "シェーダ %s.%s を実行時に作れない", v.file, v.entry);
        check(render::built_shader(v) != nullptr, "シェーダ %s.%s がビルド時に入っていない", v.file, v.entry);
    }
}

// 描画の部品 (stroke_render) を直接使って描いた絵
inline Frame render_direct(FakeHost& host, render::Renderer& renderer, const StrokeMesh& mesh, render::DrawParams params, render::DrawReport& report) {
    Frame f;
    const Canvas canvas = fit_canvas(mesh.bounds, 1.0f, 16384);
    int width = canvas.width, height = canvas.height;
    float left = static_cast<float>(canvas.left), top = static_cast<float>(canvas.top);
    if (!params.copies.empty()) {  // コピーがはみ出さない大きさ
        width = 1920;
        height = 1080;
        left = -960;
        top = -540;
    }
    D3D11_TEXTURE2D_DESC d{};
    d.Width = static_cast<UINT>(width);
    d.Height = static_cast<UINT>(height);
    d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> image;
    if (FAILED(host.device()->CreateTexture2D(&d, nullptr, &image))) return f;
    params.mesh = &mesh;
    params.origin_x = -left;
    params.origin_y = -top;
    std::wstring error;
    f.ok = renderer.draw(image.Get(), {&params, 1}, report, error);
    f.picture = read_back(host.device(), host.context(), image.Get());
    f.param.cx = -(left + static_cast<float>(width) * 0.5f);
    f.param.cy = -(top + static_cast<float>(height) * 0.5f);
    return f;
}

inline PathPoint pt(float x, float y, float ix = 0, float iy = 0, float ox = 0, float oy = 0, float w = 1) {
    PathPoint p;
    p.x = x;
    p.y = y;
    p.ix = ix;
    p.iy = iy;
    p.ox = ox;
    p.oy = oy;
    p.width = w;
    return p;
}

using ColorList = FILTER_ITEM_COLOR_LIST<kMaxColors>;
struct Swatch {
    int code = 0xffffff;
    float at = 0;     // 位置 (0〜100)
    int alpha = 255;
};
inline void set_colors(ColorList* item, std::initializer_list<Swatch> colors) {
    item->num = 0;
    for (const Swatch& c : colors) {
        ColorList::VALUE& v = item->value[item->num++];
        v = ColorList::VALUE(PIXEL_RGBA::FROM_CODE(c.code));
        v.color.a = static_cast<unsigned char>(c.alpha);
        v.position = static_cast<unsigned int>(std::lround(c.at * 100.0f)) & 0x7FFFFFFFu;
    }
}

inline const PathData kPlaced;  // 置いた直後の形

inline void set_points(PathData& data, std::initializer_list<PathPoint> points, bool closed = false) {
    data = kPlaced;
    data.count = 0;
    data.flags = closed ? 1 : 0;
    for (const PathPoint& p : points) data.points[data.count++] = p;
}

// 本体のデバイスで使える MSAA の点の数を調べる
inline void count_samples(FakeHost& host) {
    auto* log = host.item<FILTER_ITEM_CHECK>(L"ログ出力");
    log->value = true;
    host.render();
    for (const int n : {8, 4, 1}) {
        if (contains(host.log, (L"MSAA=" + std::to_wstring(n) + L"倍").c_str())) g_samples = n;
    }
    log->value = false;
    host.log.clear();
}

inline void save(const Frame& f, const wchar_t* name, int width = 640, int height = 360) {
    if (g_out.empty()) return;
    std::error_code ec;
    std::filesystem::create_directories(g_out, ec);
    std::wstring e;
    check(write_png((g_out / name).wstring(), compose(f, width, height), e), "PNG を書けない");
}

// S2 の場面 (太さ・色・トリム)。style_scenes.cpp
void style_scenes(FakeHost& host);
// S3 の場面 (パスの編集)。path_scenes.cpp
void path_scenes(FakeHost& host);
// S4 の場面 (破線・リピーター)。repeat_scenes.cpp
void repeat_scenes(FakeHost& host);
// S4 の場面 (無茶な値・タイル・重さ)。repeat_limits.cpp
void repeat_limits(FakeHost& host);
// S5 の場面 (テキスト・SVG・軌跡・順番)。source_scenes.cpp
void source_scenes(FakeHost& host);
// S5 の場面 (フィルタ効果)。effect_scenes.cpp
void effect_scenes(FakeHost& host);
// 3D (S6)
void space_scenes(FakeHost& host);
void space_limits(FakeHost& host);
// S7 の場面 (やわらか)。soft_scenes.cpp
void soft_scenes(FakeHost& host);
// S7 の場面 (変形)。deform_scenes.cpp
void deform_scenes(FakeHost& host);
// S8 の場面 (塗り・端の飾り)。paint_scenes.cpp
void paint_scenes(FakeHost& host);
// S8 の場面 (モーションブラー)。blur_scenes.cpp
void blur_scenes(FakeHost& host);
// S8 の場面 (画像ブラシ)。brush_scenes.cpp
void brush_scenes(FakeHost& host);
void overlap_scenes(FakeHost& host);
void overlap_cost(FakeHost& host);

}  // namespace stroke::host_test
