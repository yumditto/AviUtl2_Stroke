#include "stroke_renderer.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <utility>
#include <vector>

#include "shader_code.hpp"

namespace stroke::render {

namespace {

using Microsoft::WRL::ComPtr;

constexpr DXGI_FORMAT kColorFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
constexpr DXGI_FORMAT kDepthFormat = DXGI_FORMAT_D32_FLOAT;
constexpr int kBytesPerColor = 8;
constexpr DXGI_FORMAT kSumFormat = DXGI_FORMAT_R32G32B32A32_FLOAT;  // 何十枚も足すので、丸めが積もらないように
// 縁の帯の幅の半分 (描く画素で)。面積の正解に一番近くなる幅で、点が少ないほど広い (docs/s1-renderer.md)
float best_soft(int samples) { return samples >= 8 ? 3.0f / 16.0f : samples >= 4 ? 0.25f : 0.5f; }

// stroke_mesh.hlsl の cbuffer と同じ並び
struct MeshConstants {
    float origin[2];
    float tile_size[2];
    expand::Look look;
    expand::ColorLook color;
    std::uint32_t ramp_total[4];
    std::uint32_t samples;
    float opacity;
    std::uint32_t first_copy, first_piece;
    float sample_at[8][4];
    expand::DepthLook depth_look;
    float base_w, front_w, cover_band, cover_least;
    float soft_blur, soft_inner;
    std::uint32_t trace, copy_step;
};
static_assert(sizeof(MeshConstants) == 272);
static_assert(kRampOne == 524288);  // stroke_mesh.hlsl の ramp_color() と同じ

// stroke_mesh.hlsl の cbuffer Paint と同じ並び
struct PaintConstants {
    expand::ColorLook color;
    std::uint32_t total[4];
    float axis[4];
    float opacity;
    std::uint32_t over_soft;
    float line_opacity, line_hue, line_saturation, line_light, unused[2];
};
static_assert(sizeof(PaintConstants) == 96);

// stroke_brush.hlsl の cbuffer Image と同じ並び
struct ImageConstants {
    std::int32_t size[2];
    std::int32_t step, unused;
};
static_assert(sizeof(ImageConstants) == 16);
constexpr int kMostBrush = 4096;            // 画像ブラシの画像の、1 辺の上限 (px)。大きい画像は、縮めて使う
constexpr std::size_t kMostBrushRooms = 4;  // 大きさの違う画像を、いくつまで持っておくか

// 画素の中の点の場所 (1/16px)。D3D11_STANDARD_MULTISAMPLE_PATTERN で決まっている並び
constexpr int kPattern8[8][2] = {{1, -3}, {-1, 3}, {5, 1}, {-3, -5}, {-5, 5}, {-7, -1}, {3, 7}, {7, -7}};
constexpr int kPattern4[4][2] = {{-2, -6}, {6, -2}, {-6, 2}, {2, 6}};

// stroke_resolve.hlsl の cbuffer と同じ並び
struct ResolveConstants {
    std::int32_t target_origin[2];
    std::uint32_t samples, scale;
    std::int32_t image_place[2], image_size[2];
    std::uint32_t mode;
    float soft_opacity, thin_hue, thin_saturation, dense_light, share, unused[2];
};
static_assert(sizeof(ResolveConstants) == 64);

std::wstring hr_text(const wchar_t* what, HRESULT hr) {
    wchar_t buf[160];
    std::swprintf(buf, std::size(buf), L"%ls (hr=0x%08lX)", what, static_cast<unsigned long>(hr));
    return buf;
}

// 本体の状態を退避して自前の状態にし、抜けるときに必ず戻す
class StateSwap {
public:
    StateSwap(ID3D11DeviceContext1* ctx, ID3DDeviceContextState* own) : ctx_(ctx) { ctx_->SwapDeviceContextState(own, &host_); }
    ~StateSwap() {
        ctx_->ClearState();  // 自前の状態に本体の画像を残さない (消えるのは今の = 自前の状態だけ)
        ctx_->SwapDeviceContextState(host_.Get(), nullptr);
    }
    StateSwap(const StateSwap&) = delete;
    StateSwap& operator=(const StateSwap&) = delete;

private:
    ID3D11DeviceContext1* ctx_;
    ComPtr<ID3DDeviceContextState> host_;
};

// 部品が入る範囲 (描く画素)。線の無いタイルを飛ばすために使う
struct Rect {
    float left, top, right, bottom;
    bool touches(float x0, float y0, float x1, float y1) const { return left < x1 && right > x0 && top < y1 && bottom > y0; }
};

std::vector<Rect> piece_rects(const DrawParams& p) {
    std::vector<Rect> out;
    out.reserve(p.mesh->pieces.size());
    for (const expand::Piece& piece : p.mesh->pieces) {
        const std::uint32_t kind = piece.kind & 255u;
        const expand::Node& a = p.mesh->nodes[piece.node];
        if (expand::is_sheet(piece)) {
            Rect r{1e30f, 1e30f, -1e30f, -1e30f};
            expand::each_node(piece, [&](std::uint32_t i) {
                const expand::Node& n = p.mesh->nodes[i];
                r = {std::min(r.left, n.x), std::min(r.top, n.y), std::max(r.right, n.x), std::max(r.bottom, n.y)};
            });
            const float x = p.origin_x, y = p.origin_y, s = static_cast<float>(p.scale);
            out.push_back({(r.left - 2.0f + x) * s, (r.top - 2.0f + y) * s, (r.right + 2.0f + x) * s, (r.bottom + 2.0f + y) * s});
            continue;
        }
        const expand::Node& b = p.mesh->nodes[kind == expand::kBody ? piece.next : piece.node];
        float reach = std::max(a.radius, b.radius);
        if (kind == expand::kMiter) reach *= std::max(p.style.miter_limit, 1.0f);
        if (kind == expand::kSquare) reach *= 1.5f;
        reach += 1.0f;
        const float x = p.origin_x, y = p.origin_y, s = static_cast<float>(p.scale);
        out.push_back({(std::min(a.x, b.x) - reach + x) * s, (std::min(a.y, b.y) - reach + y) * s, (std::max(a.x, b.x) + reach + x) * s,
                       (std::max(a.y, b.y) + reach + y) * s});
    }
    return out;
}

// コピー 1 つが入る範囲と、その部品 (形が違うコピーのとき)
struct CopyArea {
    Rect rect;
    std::uint32_t first = 0, count = 0;
};

std::vector<CopyArea> copy_areas(const DrawParams& p, std::span<const Copy> copies) {
    struct Local {
        float left = 1e30f, top = 1e30f, right = -1e30f, bottom = -1e30f, radius = 0;
        std::uint32_t first = 0, count = 0;
    };
    std::vector<Local> locals(p.separate ? copies.size() : 1);
    for (std::size_t i = 0; i < p.mesh->pieces.size(); ++i) {
        const expand::Piece& piece = p.mesh->pieces[i];
        const std::uint32_t kind = piece.kind & 255u;
        const expand::Node& a = p.mesh->nodes[piece.node];
        Local& l = locals[p.separate ? static_cast<std::size_t>(a.copy) : 0];
        if (l.count++ == 0) l.first = static_cast<std::uint32_t>(i);
        if (expand::is_sheet(piece)) {
            expand::each_node(piece, [&](std::uint32_t at) {
                const expand::Node& n = p.mesh->nodes[at];
                l.left = std::min(l.left, n.x);
                l.right = std::max(l.right, n.x);
                l.top = std::min(l.top, n.y);
                l.bottom = std::max(l.bottom, n.y);
            });
            continue;
        }
        const float reach = a.radius * (kind == expand::kMiter ? std::max(p.style.miter_limit, 1.0f) : kind == expand::kSquare ? 1.5f : 1.0f);
        l.radius = std::max(l.radius, reach);
        l.left = std::min(l.left, a.x);
        l.right = std::max(l.right, a.x);
        l.top = std::min(l.top, a.y);
        l.bottom = std::max(l.bottom, a.y);
        if (kind != expand::kBody) continue;
        const expand::Node& b = p.mesh->nodes[piece.next];
        l.radius = std::max(l.radius, b.radius);
        l.left = std::min(l.left, b.x);
        l.right = std::max(l.right, b.x);
        l.top = std::min(l.top, b.y);
        l.bottom = std::max(l.bottom, b.y);
    }
    std::vector<CopyArea> out;
    for (std::size_t i = 0; i < copies.size(); ++i) {
        const Local& l = locals[p.separate ? i : 0];
        const Copy& c = copies[i];
        if (l.count == 0) {
            out.push_back({{1, 1, -1, -1}, 0, 0});
            continue;
        }
        Rect r{1e30f, 1e30f, -1e30f, -1e30f};
        for (const float x : {l.left, l.right}) {
            for (const float y : {l.top, l.bottom}) {
                const float u = c.turn[0] * x + c.turn[1] * y, v = c.turn[2] * x + c.turn[3] * y;
                r = {std::min(r.left, u), std::min(r.top, v), std::max(r.right, u), std::max(r.bottom, v)};
            }
        }
        const float reach = l.radius * std::max(c.width, 1.0f) * std::max(c.scale, 0.0f) + 2.0f, s = static_cast<float>(p.scale);
        const float x = c.move[0] + p.origin_x, y = c.move[1] + p.origin_y;
        out.push_back({{(r.left - reach + x) * s, (r.top - reach + y) * s, (r.right + reach + x) * s, (r.bottom + reach + y) * s}, l.first, l.count});
    }
    return out;
}

// 1 回の命令で描くコピーの数。1 回の仕事が長すぎると Windows が GPU を止めるので、分けて送る (docs/PROJECT.md 8.3)
constexpr std::size_t kCopiesPerDraw = 100;
// 色が線に沿って変わるときは、画素ごとに線をたどるので、少なくする。「やわらか」の 1 画素は、重く数える (docs/s7-overlap.md)
constexpr std::size_t kTracedPerDraw = 25;
constexpr double kTracedWeight = 6.0;
// もう透けていない画素を省くのは、多くても、1 枚でだいたいこの回数 (Renderer::mark_every)
constexpr double kMostMarks = 32.0;
// 立体の線では、1 回の命令で描く部品の数
constexpr std::size_t kPiecesPerDraw = 50000;
// 「やわらか」の部品が塗る画素の数の見積もりを、初めから足していったもの (部品の数 + 1 個)。scale = 絵の細かさ、most = 1 つの部品が塗る上限
std::vector<double> soft_loads(const DrawParams& p, double scale, double most) {
    const SpaceMesh* const space = p.space;
    const std::vector<expand::Node>& nodes = space ? space->nodes : p.mesh->nodes;
    const std::vector<expand::Piece>& pieces = space ? space->pieces : p.mesh->pieces;
    std::vector<double> sums{0.0};
    sums.reserve(pieces.size() + 1);
    for (const expand::Piece& piece : pieces) {
        const expand::Node &a = nodes[piece.node], &b = nodes[piece.next];
        const double wide = std::max(a.radius, b.radius) + 1.0, length = std::hypot(b.x - a.x, b.y - a.y);
        double zoom = scale;
        if (space) {
            const expand::Place& q = space->places[piece.node];
            zoom *= std::hypot(q.ux, q.uy, std::hypot(q.vx, q.vy)) / std::max(static_cast<double>(q.w) + space->base_w, 1.0);
        }
        if (expand::is_sheet(piece)) {
            // 三角形は半分の広さ。飾りは、縁の線の数だけ調べる
            const std::uint32_t kind = piece.kind & 255u;
            double left = 1e30, right = -1e30, top = 1e30, bottom = -1e30;
            expand::each_node(piece, [&](std::uint32_t i) {
                left = std::min(left, static_cast<double>(nodes[i].x));
                right = std::max(right, static_cast<double>(nodes[i].x));
                top = std::min(top, static_cast<double>(nodes[i].y));
                bottom = std::max(bottom, static_cast<double>(nodes[i].y));
            });
            const double area = kind == expand::kRim ? std::hypot(right - left, bottom - top) * 2.0 + 4.0 : (right - left + 2.0) * (bottom - top + 2.0) * (kind == expand::kFill ? 0.5 : 1.0);
            sums.push_back(sums.back() + std::min(area * zoom * zoom, most) * (kind == expand::kBlot ? 1.0 + piece.count / 8.0 : 0.2));
            continue;
        }
        const double corners = 1.0 + (piece.first + piece.count);  // とがった角の向こうの線を調べる分
        sums.push_back(sums.back() + std::min((length * 5.0 + wide) * wide * 2.0 * zoom * zoom, most) * corners);
    }
    return sums;
}

// from から、1 回の命令で描く部品の数。most = 残りの数
std::size_t draw_count(const std::vector<double>& loads, std::size_t from, std::size_t most, double limit) {
    if (loads.empty()) return most;
    const auto end = loads.begin() + static_cast<std::ptrdiff_t>(from + most) + 1;
    const auto over = std::upper_bound(loads.begin() + static_cast<std::ptrdiff_t>(from) + 1, end, loads[from] + limit);
    return std::clamp(static_cast<std::size_t>(over - loads.begin()) - from - 1, std::size_t{1}, most);
}

}  // namespace

bool Renderer::ensure(ID3D11Device* device, std::wstring& error) {
    if (device_.Get() == device) return true;
    reset();
    ComPtr<ID3D11Device1> device1;
    HRESULT hr = device->QueryInterface(IID_PPV_ARGS(&device1));
    if (FAILED(hr)) {
        error = hr_text(L"ID3D11Device1 が使えません", hr);
        return false;
    }
    Renderer r;
    r.max_tile = max_tile;
    r.pixels_per_draw = pixels_per_draw;
    r.mark_every = mark_every;
    // シェーダの全部
    struct Entry {
        const char *file, *entry;
        ComPtr<ID3D11VertexShader>* vs;
        ComPtr<ID3D11PixelShader>* ps;
        ComPtr<ID3DBlob> code;
    };
    Entry entries[] = {
        {"stroke_mesh", "vsmain", &r.mesh_vs_, nullptr, {}},
        {"stroke_mesh", "vsspace", &r.space_vs_, nullptr, {}},
        {"stroke_mesh", "vscover", &r.cover_vs_, nullptr, {}},
        {"stroke_mesh", "psmain", nullptr, &r.mesh_ps_, {}},
        {"stroke_mesh", "pscover", nullptr, &r.cover_ps_, {}},
        {"stroke_soft", "vssoft", &r.soft_vs_, nullptr, {}},
        {"stroke_soft", "vssoftspace", &r.soft_space_vs_, nullptr, {}},
        {"stroke_soft", "pssoft", nullptr, &r.soft_ps_, {}},
        {"stroke_soft", "pssoftsheet", nullptr, &r.soft_sheet_ps_, {}},
        {"stroke_soft", "pssoftcover", nullptr, &r.soft_cover_ps_, {}},
        {"stroke_resolve", "vsmain", &r.resolve_vs_, nullptr, {}},
        {"stroke_resolve", "psmain", nullptr, &r.resolve_ps_, {}},
        {"stroke_resolve", "psmix", nullptr, &r.mix_ps_, {}},
        {"stroke_resolve", "pssoft", nullptr, &r.soft_resolve_ps_, {}},
        {"stroke_resolve", "pssoftmix", nullptr, &r.soft_mix_ps_, {}},
        {"stroke_resolve", "pscovered", nullptr, &r.covered_ps_, {}},
        {"stroke_resolve", "pssum", nullptr, &r.sum_ps_, {}},
        {"stroke_resolve", "pssoftsum", nullptr, &r.soft_sum_ps_, {}},
        {"stroke_resolve", "psblur", nullptr, &r.blur_ps_, {}},
        {"stroke_resolve", "psblurmix", nullptr, &r.blur_mix_ps_, {}},
        {"stroke_brush", "vsbrush", &r.brush_vs_, nullptr, {}},
        {"stroke_brush", "psbrush", nullptr, &r.brush_ps_, {}},
        {"stroke_brush", "psimage", nullptr, &r.image_ps_, {}},
        {"stroke_alpha", "vsmain", &r.alpha_vs_, nullptr, {}},
        {"stroke_alpha", "psmain", nullptr, &r.alpha_ps_, {}},
    };
    for (Entry& e : entries) {
        if (!load_shader(e.file, e.entry, e.vs ? "vs_5_0" : "ps_5_0", e.code, error)) return false;
    }
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    hr = context.As(&r.context_);
    // 本体のデバイスが SINGLETHREADED で作られていれば合わせる
    const D3D_FEATURE_LEVEL level = device->GetFeatureLevel();
    const UINT flags = (device->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED) != 0
                           ? static_cast<UINT>(D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED)
                           : 0u;
    if (SUCCEEDED(hr)) {
        hr = device1->CreateDeviceContextState(flags, &level, 1, D3D11_SDK_VERSION, __uuidof(ID3D11Device), nullptr, &r.state_);
    }
    for (const Entry& e : entries) {
        if (FAILED(hr)) break;
        hr = e.vs ? device->CreateVertexShader(e.code->GetBufferPointer(), e.code->GetBufferSize(), nullptr, &*e.vs)
                  : device->CreatePixelShader(e.code->GetBufferPointer(), e.code->GetBufferSize(), nullptr, &*e.ps);
    }

    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.ByteWidth = sizeof(MeshConstants);
    if (SUCCEEDED(hr)) hr = device->CreateBuffer(&bd, nullptr, &r.mesh_constants_);
    bd.ByteWidth = sizeof(ResolveConstants);
    if (SUCCEEDED(hr)) hr = device->CreateBuffer(&bd, nullptr, &r.resolve_constants_);
    bd.ByteWidth = sizeof(PaintConstants);
    if (SUCCEEDED(hr)) hr = device->CreateBuffer(&bd, nullptr, &r.paint_constants_);
    bd.ByteWidth = sizeof(ImageConstants);
    if (SUCCEEDED(hr)) hr = device->CreateBuffer(&bd, nullptr, &r.image_constants_);
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_ANISOTROPIC;
    sd.MaxAnisotropy = 16;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    sd.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    if (SUCCEEDED(hr)) hr = device->CreateSamplerState(&sd, &r.brush_wrap_);
    sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    if (SUCCEEDED(hr)) hr = device->CreateSamplerState(&sd, &r.brush_clamp_);

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    rd.MultisampleEnable = TRUE;
    if (SUCCEEDED(hr)) hr = device->CreateRasterizerState(&rd, &r.raster_);

    D3D11_DEPTH_STENCIL_DESC dd{};
    dd.FrontFace = dd.BackFace = {D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_COMPARISON_ALWAYS};
    dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    if (SUCCEEDED(hr)) hr = device->CreateDepthStencilState(&dd, &r.no_depth_);
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dd.DepthFunc = D3D11_COMPARISON_GREATER;  // stroke_mesh.hlsl の頭を見る
    if (SUCCEEDED(hr)) hr = device->CreateDepthStencilState(&dd, &r.newer_copy_);
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    if (SUCCEEDED(hr)) hr = device->CreateDepthStencilState(&dd, &r.behind_);

    D3D11_BLEND_DESC blend{};
    blend.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE,
                             D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
    if (SUCCEEDED(hr)) hr = device->CreateBlendState(&blend, &r.over_);
    // 先に描いたものの下に重ねる (手前から順に描くとき)
    blend.RenderTarget[0] = {TRUE, D3D11_BLEND_INV_DEST_ALPHA, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, D3D11_BLEND_INV_DEST_ALPHA,
                             D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
    if (SUCCEEDED(hr)) hr = device->CreateBlendState(&blend, &r.under_);
    blend.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_MAX, D3D11_BLEND_ONE,
                             D3D11_BLEND_ONE, D3D11_BLEND_OP_MAX, D3D11_COLOR_WRITE_ENABLE_ALL};
    if (SUCCEEDED(hr)) hr = device->CreateBlendState(&blend, &r.densest_);
    blend.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE,
                             D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
    if (SUCCEEDED(hr)) hr = device->CreateBlendState(&blend, &r.add_);
    if (FAILED(hr)) {
        error = hr_text(L"描画の準備に失敗", hr);
        return false;
    }
    // 時間を測れなくても、描くことはできる
    D3D11_QUERY_DESC q{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
    device->CreateQuery(&q, &r.disjoint_);
    q.Query = D3D11_QUERY_TIMESTAMP;
    device->CreateQuery(&q, &r.begin_);
    device->CreateQuery(&q, &r.end_);
    r.device_ = device;
    *this = std::move(r);
    return true;
}

// width × height 以上の MSAA の画像を用意する。大きすぎて作れないときは、点の数を減らす
HRESULT Renderer::ensure_surface(int width, int height, std::wstring& note) {
    // 線が少し動くたびに作り直さないように、128px 刻みにする
    const int w = std::min((width + 127) / 128 * 128, max_tile), h = std::min((height + 127) / 128 * 128, max_tile);
    if (surface_width_ >= w && surface_height_ >= h) return S_OK;
    color_.Reset();
    color_view_.Reset();
    depth_.Reset();
    const int new_width = std::max(w, surface_width_), new_height = std::max(h, surface_height_);
    surface_width_ = surface_height_ = samples_ = 0;
    HRESULT hr = E_FAIL;
    for (const UINT samples : {8u, 4u, 1u}) {
        UINT color_levels = 0, depth_levels = 0;
        device_->CheckMultisampleQualityLevels(kColorFormat, samples, &color_levels);
        device_->CheckMultisampleQualityLevels(kDepthFormat, samples, &depth_levels);
        if (color_levels == 0 || depth_levels == 0) continue;
        D3D11_TEXTURE2D_DESC d{};
        d.Width = static_cast<UINT>(new_width);
        d.Height = static_cast<UINT>(new_height);
        d.MipLevels = d.ArraySize = 1;
        // 点の並びを、どの GPU でも同じにする
        d.SampleDesc = {samples, samples > 1 ? static_cast<UINT>(D3D11_STANDARD_MULTISAMPLE_PATTERN) : 0u};
        d.Usage = D3D11_USAGE_DEFAULT;
        ComPtr<ID3D11Texture2D> color, depth;
        d.Format = kColorFormat;
        d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        hr = device_->CreateTexture2D(&d, nullptr, &color);
        d.Format = kDepthFormat;
        d.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        if (SUCCEEDED(hr)) hr = device_->CreateTexture2D(&d, nullptr, &depth);
        if (SUCCEEDED(hr)) hr = device_->CreateRenderTargetView(color.Get(), nullptr, &color_);
        if (SUCCEEDED(hr)) hr = device_->CreateShaderResourceView(color.Get(), nullptr, &color_view_);
        if (SUCCEEDED(hr)) hr = device_->CreateDepthStencilView(depth.Get(), nullptr, &depth_);
        if (SUCCEEDED(hr)) {
            surface_width_ = new_width;
            surface_height_ = new_height;
            samples_ = static_cast<int>(samples);
            return S_OK;
        }
        note += hr_text(L"GPU のメモリが足りないので、縁のなめらかさを下げました", hr);
    }
    return hr;
}

// 「やわらか」は 1 画素に 1 点なので、MSAA は要らない。深度は、手前から順に描くときの印だけに使う
HRESULT Renderer::ensure_soft_surface(int width, int height, bool front_first) {
    const int w = std::max(std::min((width + 127) / 128 * 128, max_tile), soft_width_), h = std::max(std::min((height + 127) / 128 * 128, max_tile), soft_height_);
    if (soft_color_ && soft_width_ >= w && soft_height_ >= h && (soft_covered_ || !front_first)) return S_OK;
    front_first = front_first || soft_covered_;
    soft_color_.Reset();
    soft_color_view_.Reset();
    soft_covered_.Reset();
    soft_width_ = soft_height_ = 0;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = static_cast<UINT>(w);
    d.Height = static_cast<UINT>(h);
    d.MipLevels = d.ArraySize = 1;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.Format = kColorFormat;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> color;
    HRESULT hr = device_->CreateTexture2D(&d, nullptr, &color);
    if (SUCCEEDED(hr)) hr = device_->CreateRenderTargetView(color.Get(), nullptr, &soft_color_);
    if (SUCCEEDED(hr)) hr = device_->CreateShaderResourceView(color.Get(), nullptr, &soft_color_view_);
    if (front_first) {
        ComPtr<ID3D11Texture2D> covered;
        d.Format = kDepthFormat;
        d.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        if (SUCCEEDED(hr)) hr = device_->CreateTexture2D(&d, nullptr, &covered);
        if (SUCCEEDED(hr)) hr = device_->CreateDepthStencilView(covered.Get(), nullptr, &soft_covered_);
    }
    if (FAILED(hr)) {
        soft_color_.Reset();
        return hr;
    }
    soft_width_ = w;
    soft_height_ = h;
    return S_OK;
}

// 手前から順に描いている途中で、もう透けていない画素に印を付ける。線を描くための設定は、変えた分を元に戻す
void Renderer::mark_covered(int width, int height) {
    ID3D11DeviceContext1* ctx = context_.Get();
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    ctx->VSGetShader(&vertex, nullptr, nullptr);
    ctx->PSGetShader(&pixel, nullptr, nullptr);
    ctx->OMSetRenderTargets(0, nullptr, soft_covered_.Get());
    ctx->OMSetDepthStencilState(newer_copy_.Get(), 0);
    D3D11_VIEWPORT area{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 1.0f, 1.0f};  // 印は、一番手前の深度
    ctx->RSSetViewports(1, &area);
    ctx->VSSetShader(resolve_vs_.Get(), nullptr, 0);
    ctx->PSSetShader(covered_ps_.Get(), nullptr, 0);
    ctx->PSSetShaderResources(2, 1, soft_color_view_.GetAddressOf());
    ctx->Draw(3, 0);
    ID3D11ShaderResourceView* const none = nullptr;
    ctx->PSSetShaderResources(2, 1, &none);
    ctx->PSSetShader(pixel.Get(), nullptr, 0);
    ctx->VSSetShader(vertex.Get(), nullptr, 0);
    area.MinDepth = 0.0f;
    ctx->RSSetViewports(1, &area);
    ctx->OMSetDepthStencilState(behind_.Get(), 0);
    ctx->OMSetRenderTargets(1, soft_color_.GetAddressOf(), soft_covered_.Get());
}

HRESULT Renderer::set_constants(ID3D11Buffer* buffer, const void* data, std::size_t size) {
    D3D11_MAPPED_SUBRESOURCE m{};
    const HRESULT hr = context_->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
    if (FAILED(hr)) return hr;
    std::memcpy(m.pData, data, size);
    context_->Unmap(buffer, 0);
    return S_OK;
}

HRESULT Renderer::fill(List& list, const void* data, std::size_t count, std::size_t stride) {
    if (count == 0) return S_OK;
    if (list.capacity < count) {
        list = {};
        const std::size_t capacity = std::max<std::size_t>(count + count / 2, 256);
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = static_cast<UINT>(capacity * stride);
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = static_cast<UINT>(stride);
        HRESULT hr = device_->CreateBuffer(&bd, nullptr, &list.buffer);
        if (SUCCEEDED(hr)) hr = device_->CreateShaderResourceView(list.buffer.Get(), nullptr, &list.view);
        if (FAILED(hr)) return hr;
        list.capacity = capacity;
    }
    return set_constants(list.buffer.Get(), data, count * stride);
}

bool Renderer::capture(ID3D11Texture2D* image, int width, int height, std::vector<std::uint8_t>& alpha, std::wstring& error) {
    alpha.clear();
    captured_.width = captured_.height = 0;
    if (!image || width <= 0 || height <= 0) {
        error = L"元の画像がありません";
        return false;
    }
    ComPtr<ID3D11Device> device;
    image->GetDevice(&device);
    if (!ensure(device.Get(), error)) return false;
    D3D11_TEXTURE2D_DESC desc{};
    image->GetDesc(&desc);
    width = std::min(width, static_cast<int>(desc.Width));
    height = std::min(height, static_cast<int>(desc.Height));
    Captured& c = captured_;
    HRESULT hr = S_OK;
    if (c.format != desc.Format || c.room_x < width || c.room_y < height) {
        // 文字が 1 つ増えるたびに作り直さないように、128px 刻みにする
        const int x = std::min(std::max((width + 127) / 128 * 128, c.room_x), kMaxTextureSize), y = std::min(std::max((height + 127) / 128 * 128, c.room_y), kMaxTextureSize);
        c = {};
        D3D11_TEXTURE2D_DESC d{};
        d.Width = static_cast<UINT>(x);
        d.Height = static_cast<UINT>(y);
        d.MipLevels = d.ArraySize = 1;
        d.SampleDesc.Count = 1;
        d.Format = desc.Format;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        hr = device_->CreateTexture2D(&d, nullptr, &c.image);
        if (SUCCEEDED(hr)) hr = device_->CreateShaderResourceView(c.image.Get(), nullptr, &c.view);
        d.Format = DXGI_FORMAT_R8_UNORM;
        d.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (SUCCEEDED(hr)) hr = device_->CreateTexture2D(&d, nullptr, &c.alpha);
        if (SUCCEEDED(hr)) hr = device_->CreateRenderTargetView(c.alpha.Get(), nullptr, &c.target);
        d.Usage = D3D11_USAGE_STAGING;
        d.BindFlags = 0;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (SUCCEEDED(hr)) hr = device_->CreateTexture2D(&d, nullptr, &c.staging);
        if (FAILED(hr)) {
            c = {};
            error = hr_text(L"元の画像を写せません", hr);
            return false;
        }
        c.format = desc.Format;
        c.room_x = x;
        c.room_y = y;
    }
    ID3D11DeviceContext1* ctx = context_.Get();
    const D3D11_BOX all{0, 0, 0, static_cast<UINT>(width), static_cast<UINT>(height), 1};
    {
        const StateSwap swap(ctx, state_.Get());
        ctx->CopySubresourceRegion(c.image.Get(), 0, 0, 0, 0, image, 0, &all);
        ctx->OMSetRenderTargets(1, c.target.GetAddressOf(), nullptr);
        ctx->OMSetDepthStencilState(no_depth_.Get(), 0);
        ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
        ctx->RSSetState(raster_.Get());
        const D3D11_VIEWPORT area{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
        ctx->RSSetViewports(1, &area);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(alpha_vs_.Get(), nullptr, 0);
        ctx->PSSetShader(alpha_ps_.Get(), nullptr, 0);
        ctx->PSSetShaderResources(0, 1, c.view.GetAddressOf());
        ctx->Draw(3, 0);
        ctx->CopySubresourceRegion(c.staging.Get(), 0, 0, 0, 0, c.alpha.Get(), 0, &all);
    }
    D3D11_MAPPED_SUBRESOURCE m{};
    hr = ctx->Map(c.staging.Get(), 0, D3D11_MAP_READ, 0, &m);
    if (FAILED(hr)) {
        error = hr_text(L"元の画像を読めません", hr);
        return false;
    }
    const std::size_t row = static_cast<std::size_t>(width);
    alpha.resize(row * static_cast<std::size_t>(height));
    for (std::size_t y = 0; y < static_cast<std::size_t>(height); ++y) std::memcpy(alpha.data() + y * row, static_cast<const std::uint8_t*>(m.pData) + y * m.RowPitch, row);
    ctx->Unmap(c.staging.Get(), 0);
    c.width = width;
    c.height = height;
    return true;
}

// 画像ブラシの画像を、リニア・乗算済みα の自分の画像に写し、小さい絵も作る
HRESULT Renderer::prepare_image(const BrushImage& brush) {
    brush_view_.Reset();
    if (!brush.image) return E_INVALIDARG;
    D3D11_TEXTURE2D_DESC from{};
    brush.image->GetDesc(&from);
    const int width = brush.width > 0 ? std::min(brush.width, static_cast<int>(from.Width)) : static_cast<int>(from.Width);
    const int height = brush.height > 0 ? std::min(brush.height, static_cast<int>(from.Height)) : static_cast<int>(from.Height);
    const int step = (std::max(width, height) + kMostBrush - 1) / kMostBrush, w = (width + step - 1) / step, h = (height + step - 1) / step;
    // 受け取った画像を、そのままシェーダで読めるとは限らない
    ComPtr<ID3D11ShaderResourceView> source;
    HRESULT hr = (from.BindFlags & D3D11_BIND_SHADER_RESOURCE) != 0 ? device_->CreateShaderResourceView(brush.image, nullptr, &source) : E_FAIL;
    if (FAILED(hr)) {
        D3D11_TEXTURE2D_DESC d = from;
        d.Usage = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        d.CPUAccessFlags = d.MiscFlags = 0;
        ComPtr<ID3D11Texture2D> copy;
        hr = device_->CreateTexture2D(&d, nullptr, &copy);
        if (SUCCEEDED(hr)) context_->CopyResource(copy.Get(), brush.image);
        if (SUCCEEDED(hr)) hr = device_->CreateShaderResourceView(copy.Get(), nullptr, &source);
    }
    if (FAILED(hr)) return hr;

    auto room = std::find_if(brushes_.begin(), brushes_.end(), [&](const BrushRoom& r) { return r.width == w && r.height == h; });
    if (room == brushes_.end()) {
        if (brushes_.size() >= kMostBrushRooms) {
            brushes_.erase(std::min_element(brushes_.begin(), brushes_.end(), [](const BrushRoom& a, const BrushRoom& b) { return a.used < b.used; }));
        }
        BrushRoom made;
        D3D11_TEXTURE2D_DESC d{};
        d.Width = static_cast<UINT>(w);
        d.Height = static_cast<UINT>(h);
        d.MipLevels = 0;  // 1 × 1 まで全部
        d.ArraySize = 1;
        d.SampleDesc.Count = 1;
        d.Format = kColorFormat;
        d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        d.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        ComPtr<ID3D11Texture2D> image;
        hr = device_->CreateTexture2D(&d, nullptr, &image);
        const D3D11_RENDER_TARGET_VIEW_DESC top = CD3D11_RENDER_TARGET_VIEW_DESC(D3D11_RTV_DIMENSION_TEXTURE2D, kColorFormat);
        if (SUCCEEDED(hr)) hr = device_->CreateRenderTargetView(image.Get(), &top, &made.target);
        if (SUCCEEDED(hr)) hr = device_->CreateShaderResourceView(image.Get(), nullptr, &made.view);
        if (FAILED(hr)) return hr;
        made.width = w;
        made.height = h;
        brushes_.push_back(std::move(made));
        room = brushes_.end() - 1;
    }
    room->used = ++brush_turn_;

    const ImageConstants c{{width, height}, step, 0};
    hr = set_constants(image_constants_.Get(), &c, sizeof(c));
    if (FAILED(hr)) return hr;
    ID3D11DeviceContext1* const ctx = context_.Get();
    ID3D11ShaderResourceView* const none = nullptr;
    ctx->PSSetShaderResources(7, 1, &none);
    ctx->OMSetRenderTargets(1, room->target.GetAddressOf(), nullptr);
    ctx->OMSetDepthStencilState(no_depth_.Get(), 0);
    ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
    ctx->RSSetState(raster_.Get());
    const D3D11_VIEWPORT area{0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f};
    ctx->RSSetViewports(1, &area);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(resolve_vs_.Get(), nullptr, 0);
    ctx->PSSetShader(image_ps_.Get(), nullptr, 0);
    ctx->PSSetShaderResources(8, 1, source.GetAddressOf());
    ctx->PSSetConstantBuffers(2, 1, image_constants_.GetAddressOf());
    ctx->Draw(3, 0);
    ctx->PSSetShaderResources(8, 1, &none);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    ctx->GenerateMips(room->view.Get());
    brush_view_ = room->view;
    return S_OK;
}

// 画素の真ん中で一番手前の線の奥行きを描き、CPU で読める画像へ写す。絵より先に描くので、CPU が読む間に GPU は絵を描ける。
// 点や部品の並びは、もう GPU に渡してある。時間をずらした絵を重ねるときは、first から last まで何度も呼び、全部の中で一番手前を残す
HRESULT Renderer::draw_depth(const SpaceMesh& space, const DrawParams& params, int width, int height, bool first, bool last) {
    HRESULT hr = S_OK;
    if (near_.width < width || near_.height < height) {
        const int w = std::max((width + 127) / 128 * 128, near_.width), h = std::max((height + 127) / 128 * 128, near_.height);
        near_ = {};
        DepthRoom room;
        D3D11_TEXTURE2D_DESC d{};
        d.Width = static_cast<UINT>(w);
        d.Height = static_cast<UINT>(h);
        d.MipLevels = d.ArraySize = 1;
        d.SampleDesc.Count = 1;
        d.Format = DXGI_FORMAT_R32_FLOAT;
        d.BindFlags = D3D11_BIND_RENDER_TARGET;
        hr = device_->CreateTexture2D(&d, nullptr, &room.image);
        if (SUCCEEDED(hr)) hr = device_->CreateRenderTargetView(room.image.Get(), nullptr, &room.target);
        d.Format = DXGI_FORMAT_R8_UNORM;
        if (SUCCEEDED(hr)) hr = device_->CreateTexture2D(&d, nullptr, &room.share);
        if (SUCCEEDED(hr)) hr = device_->CreateRenderTargetView(room.share.Get(), nullptr, &room.share_target);
        d.Usage = D3D11_USAGE_STAGING;
        d.BindFlags = 0;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (SUCCEEDED(hr)) hr = device_->CreateTexture2D(&d, nullptr, &room.share_staging);
        d.Format = DXGI_FORMAT_R32_FLOAT;
        if (SUCCEEDED(hr)) hr = device_->CreateTexture2D(&d, nullptr, &room.staging);
        d.Usage = D3D11_USAGE_DEFAULT;
        d.CPUAccessFlags = 0;
        d.Format = kDepthFormat;
        d.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        ComPtr<ID3D11Texture2D> depth;
        if (SUCCEEDED(hr)) hr = device_->CreateTexture2D(&d, nullptr, &depth);
        if (SUCCEEDED(hr)) hr = device_->CreateDepthStencilView(depth.Get(), nullptr, &room.depth);
        if (FAILED(hr)) return hr;
        room.width = w;
        room.height = h;
        near_ = std::move(room);
    }
    ID3D11DeviceContext1* ctx = context_.Get();
    if (first) {
        const float clear[4] = {};
        ctx->ClearRenderTargetView(near_.target.Get(), clear);
        ctx->ClearRenderTargetView(near_.share_target.Get(), clear);
        ctx->ClearDepthStencilView(near_.depth.Get(), D3D11_CLEAR_DEPTH, 0.0f, 0);
    }
    ID3D11RenderTargetView* const targets[2] = {near_.target.Get(), near_.share_target.Get()};
    ctx->OMSetRenderTargets(params.opaque ? 2 : 1, targets, near_.depth.Get());
    ctx->OMSetDepthStencilState(newer_copy_.Get(), 0);
    ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
    ctx->RSSetState(raster_.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const D3D11_VIEWPORT area{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
    ctx->RSSetViewports(1, &area);
    ID3D11ShaderResourceView* const lists[6] = {nodes_.view.Get(), pieces_.view.Get(), copies_.view.Get(), nullptr, places_.view.Get(), ranks_.view.Get()};
    const bool soft = params.style.soft;
    const UINT vertices = soft ? expand::kSoftVertices : expand::kVerticesPerPiece;
    ctx->VSSetShader((soft ? soft_space_vs_ : cover_vs_).Get(), nullptr, 0);
    ctx->VSSetShaderResources(0, 6, lists);
    ctx->VSSetConstantBuffers(0, 1, mesh_constants_.GetAddressOf());
    ctx->PSSetShader((soft ? soft_cover_ps_ : cover_ps_).Get(), nullptr, 0);
    ctx->PSSetShaderResources(0, 1, nodes_.view.GetAddressOf());  // 「やわらか」の飾りの縁
    ctx->PSSetConstantBuffers(0, 1, mesh_constants_.GetAddressOf());
    MeshConstants m{};
    m.origin[0] = params.origin_x;
    m.origin[1] = params.origin_y;
    m.tile_size[0] = static_cast<float>(width);
    m.tile_size[1] = static_cast<float>(height);
    m.look = look_of(params.style, soft ? expand::kSoftEdge : 0.0f);
    m.soft_blur = params.soft.blur;
    m.base_w = space.base_w;
    m.front_w = space.front_w;
    m.cover_band = expand::kCoverBand;
    // 透けない線では、少しだけ覆う画素も、手前の線の板で塗る。「やわらか」では、芯の 1/4 より濃い所を、その線の画素とみなす
    m.cover_least = soft ? 0.25f : expand::cover_share(params.opaque ? -0.48f : 0.0f);
    const std::vector<double> loads = soft ? soft_loads(params, 1.0, static_cast<double>(width) * height) : std::vector<double>();
    for (std::size_t from = 0, count = 0; from < space.pieces.size() && SUCCEEDED(hr); from += count) {
        count = draw_count(loads, from, std::min(space.pieces.size() - from, kPiecesPerDraw), pixels_per_draw);
        m.first_piece = static_cast<std::uint32_t>(from);
        hr = set_constants(mesh_constants_.Get(), &m, sizeof(m));
        if (SUCCEEDED(hr)) ctx->Draw(static_cast<UINT>(count) * vertices, 0);
        if (soft && count < space.pieces.size()) ctx->Flush();
    }
    if (FAILED(hr)) return hr;
    if (!last) return hr;
    const D3D11_BOX all{0, 0, 0, static_cast<UINT>(width), static_cast<UINT>(height), 1};
    ctx->CopySubresourceRegion(near_.staging.Get(), 0, 0, 0, 0, near_.image.Get(), 0, &all);
    if (params.opaque) ctx->CopySubresourceRegion(near_.share_staging.Get(), 0, 0, 0, 0, near_.share.Get(), 0, &all);
    ID3D11RenderTargetView* const none[2] = {};
    ctx->OMSetRenderTargets(2, none, nullptr);
    ID3D11ShaderResourceView* const unused = nullptr;
    ctx->PSSetShaderResources(0, 1, &unused);
    ctx->Flush();
    near_.ready = true;
    near_.shared = params.opaque;
    return S_OK;
}

DepthPicture Renderer::map_depth(std::wstring& error) {
    DepthPicture picture;
    if (!near_.ready) return picture;
    near_.ready = false;
    D3D11_MAPPED_SUBRESOURCE m{};
    HRESULT hr = context_->Map(near_.staging.Get(), 0, D3D11_MAP_READ, 0, &m);
    if (SUCCEEDED(hr)) {
        picture.data = static_cast<const float*>(m.pData);
        picture.pitch = m.RowPitch / sizeof(float);
        if (near_.shared) hr = context_->Map(near_.share_staging.Get(), 0, D3D11_MAP_READ, 0, &m);
        if (FAILED(hr)) context_->Unmap(near_.staging.Get(), 0);
    }
    if (FAILED(hr)) {
        error = hr_text(L"線の奥行きを読めません", hr);
        return {};
    }
    if (near_.shared) {
        picture.share = static_cast<const std::uint8_t*>(m.pData);
        picture.share_pitch = m.RowPitch;
    }
    return picture;
}

void Renderer::unmap_depth() {
    context_->Unmap(near_.staging.Get(), 0);
    if (near_.shared) context_->Unmap(near_.share_staging.Get(), 0);
}

// 1 回分の絵を描くのに使う値
struct Renderer::Job {
    Job(const DrawParams& p, int width, int height, int tile, const Renderer& r);

    const DrawParams& params;
    const SpaceMesh* space;
    const std::vector<expand::Node>& nodes;
    const std::vector<expand::Piece>& pieces;
    bool soft, front_first, painted;
    bool sheets = false;  // 「やわらか」で、面がある
    bool split = false;   // 絵が 1 回に描く範囲より大きい
    std::vector<Copy> copies{Copy{}};
    std::vector<Rect> rects;      // 部品のある所。空なら、分けずに描く
    std::vector<CopyArea> areas;  // コピーのある所。空なら、分けずに描く
    std::vector<double> loads;
    double largest = 1.0;  // 一番大きいコピーの、広さの倍率
    std::size_t copies_per_draw = kCopiesPerDraw;
    double most_pixels = 0, mark_pixels = 0, draw_pixels = 0;

    static bool any(const DrawParams& p) { return !(p.space ? p.space->pieces : p.mesh->pieces).empty() && (p.opacity > 0.0f || p.paint.ramp) && p.ramp; }
};

// width・height = 描く画素での大きさ。tile = 1 回に描く範囲の上限
Renderer::Job::Job(const DrawParams& p, int width, int height, int tile, const Renderer& r)
    : params(p), space(p.space), nodes(space ? space->nodes : p.mesh->nodes), pieces(space ? space->pieces : p.mesh->pieces), soft(p.style.soft), front_first(p.style.front_first()),
      painted(p.paint.ramp != nullptr) {
    const int scale = std::clamp(params.scale, 1, 2);
    sheets = soft && std::any_of(pieces.begin(), pieces.end(), [](const expand::Piece& piece) { return expand::is_sheet(piece); });
    if (!params.copies.empty()) copies.assign(params.copies.begin(), params.copies.begin() + static_cast<std::ptrdiff_t>(std::min(params.copies.size(), kMaxCopies)));
    for (std::size_t i = 0; params.style.trace && i < copies.size(); ++i) {
        expand::ColorLook own = params.color;
        own.offset += copies[i].shift;
        copies[i].jumps = i > 0 && copies[i].shift == copies[i - 1].shift ? copies[i - 1].jumps : color_jumps(*params.ramp, own);
    }
    split = width > tile || height > tile;
    if (split && !space && params.copies.empty()) rects = piece_rects(params);
    if (copies.size() > 1 && !space && (split || params.separate)) areas = copy_areas(params, copies);
    const double most = static_cast<double>(std::min(width, tile)) * std::min(height, tile);
    if (soft) loads = soft_loads(params, scale, most);
    // 同じ形のコピーを何本ずつ描くか
    for (const Copy& c : copies) largest = std::max(largest, static_cast<double>(c.scale) * c.scale * std::max(c.width, 1.0f));
    copies_per_draw = params.style.trace ? kTracedPerDraw : kCopiesPerDraw;
    most_pixels = r.pixels_per_draw / (params.style.trace ? kTracedWeight : 1.0);
    const bool shared = !space && !params.separate;  // 同じ部品を、コピーの数だけ描く
    const double all_pixels = soft ? loads.back() * (shared ? largest * static_cast<double>(copies.size()) : 1.0) : 0.0;
    mark_pixels = std::max(most * r.mark_every, all_pixels / kMostMarks);
    draw_pixels = front_first ? std::min(most_pixels, mark_pixels) : most_pixels;
    if (soft && shared) copies_per_draw = static_cast<std::size_t>(std::clamp(draw_pixels / std::max(loads.back() * largest, 1.0), 1.0, static_cast<double>(copies_per_draw)));
}

// 点・部品・色の表を GPU に渡す
HRESULT Renderer::upload(const Job& job) {
    const DrawParams& params = job.params;
    const SpaceMesh* const space = job.space;
    HRESULT hr = S_OK;
    if (SUCCEEDED(hr)) hr = fill(nodes_, job.nodes.data(), job.nodes.size(), sizeof(expand::Node));
    if (SUCCEEDED(hr)) hr = fill(pieces_, job.pieces.data(), job.pieces.size(), sizeof(expand::Piece));
    if (SUCCEEDED(hr) && space) hr = fill(places_, space->places.data(), space->places.size(), sizeof(expand::Place));
    if (SUCCEEDED(hr) && space) hr = fill(ranks_, space->ranks.data(), space->ranks.size(), sizeof(std::uint32_t));
    if (SUCCEEDED(hr)) hr = fill(copies_, job.copies.data(), job.copies.size(), sizeof(Copy));
    if (SUCCEEDED(hr) && ramp_id_ != params.ramp->id) {
        ramp_id_ = 0;
        hr = fill(ramp_, params.ramp->sums.data(), params.ramp->sums.size(), sizeof(params.ramp->sums[0]));
        if (SUCCEEDED(hr)) ramp_id_ = params.ramp->id;
    }
    if (SUCCEEDED(hr) && job.painted) {
        const Ramp& ramp = *params.paint.ramp;
        if (paint_ramp_id_ != ramp.id) {
            paint_ramp_id_ = 0;
            hr = fill(paint_ramp_, ramp.sums.data(), ramp.sums.size(), sizeof(ramp.sums[0]));
            if (SUCCEEDED(hr)) paint_ramp_id_ = ramp.id;
        }
        PaintConstants c{};
        c.color = {expand::kColorAlong, 0, 0, 1, 0, 0, static_cast<expand::uint>(kRampCells), 1};
        std::copy(ramp.sums.back().begin(), ramp.sums.back().end(), c.total);
        std::copy(std::begin(params.paint.axis), std::end(params.paint.axis), c.axis);
        c.opacity = std::clamp(params.paint.opacity, 0.0f, 1.0f);
        c.over_soft = job.soft ? 1 : 0;
        c.line_opacity = std::min(params.opacity, 1.0f);
        c.line_hue = params.soft.thin_hue;
        c.line_saturation = params.soft.thin_saturation;
        c.line_light = params.soft.dense_light;
        if (SUCCEEDED(hr)) hr = set_constants(paint_constants_.Get(), &c, sizeof(c));
    }
    return hr;
}

// 描く範囲 1 つ分 (描く画素で)
struct Renderer::Tile {
    int left = 0, top = 0, width = 0, height = 0;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // 線を描く範囲。重ねるときは、まわりが 1px 広い
    std::size_t begin = 0, end = 0;      // 入るコピーの、最初と最後
};

// この範囲に線があるか。あれば、入るコピーの番号を tile に入れる
bool Renderer::touches(const Job& job, Tile& t) {
    const auto here = [&](const Rect& r) { return r.touches(static_cast<float>(t.x0), static_cast<float>(t.y0), static_cast<float>(t.x1), static_cast<float>(t.y1)); };
    if (!job.rects.empty() && std::none_of(job.rects.begin(), job.rects.end(), here)) return false;
    t.begin = 0;
    t.end = job.copies.size();
    if (!job.split || job.areas.empty()) return true;
    const auto inside = [&](const CopyArea& a) { return here(a.rect); };
    t.begin = static_cast<std::size_t>(std::find_if(job.areas.begin(), job.areas.end(), inside) - job.areas.begin());
    t.end = static_cast<std::size_t>(job.areas.rend() - std::find_if(job.areas.rbegin(), job.areas.rend(), inside));
    return t.begin < t.end;
}

// 自分の画像に線を描く (「くっきり」は MSAA)。点や部品は、もう GPU に渡してある
HRESULT Renderer::draw_lines(const Job& job, const Tile& t, DrawReport& report) {
    const DrawParams& params = job.params;
    const SpaceMesh* const space = job.space;
    const std::vector<expand::Piece>& pieces = job.pieces;
    const std::vector<Copy>& copies = job.copies;
    const std::vector<CopyArea>& areas = job.areas;
    const std::vector<double>& loads = job.loads;
    const bool soft = job.soft, front_first = job.front_first, painted = job.painted;
    const double largest = job.largest, most_pixels = job.most_pixels, mark_pixels = job.mark_pixels, draw_pixels = job.draw_pixels;
    const std::size_t copies_per_draw = job.copies_per_draw, begin = t.begin, end = t.end;
    const int x0 = t.x0, y0 = t.y0, x1 = t.x1, y1 = t.y1;
    const UINT vertices = soft ? expand::kSoftVertices : expand::kVerticesPerPiece;
    const float clear[4] = {};
    ID3D11DeviceContext1* const ctx = context_.Get();
    HRESULT hr = S_OK;
    const float s = static_cast<float>(std::clamp(params.scale, 1, 2));
    MeshConstants m{};
    m.color = params.color;
    std::copy(params.ramp->sums.back().begin(), params.ramp->sums.back().end(), m.ramp_total);
    m.opacity = std::min(params.opacity, 1.0f);
    m.origin[0] = params.origin_x - static_cast<float>(x0) / s;
    m.origin[1] = params.origin_y - static_cast<float>(y0) / s;
    m.tile_size[0] = static_cast<float>(x1 - x0) / s;
    m.tile_size[1] = static_cast<float>(y1 - y0) / s;
    m.look = look_of(params.style, (soft ? expand::kSoftEdge : best_soft(samples_)) / s);
    m.soft_blur = params.soft.blur;
    m.soft_inner = std::clamp(params.soft.inner, 0.0f, 1.0f);
    m.trace = params.style.trace ? 1 : 0;
    m.copy_step = front_first ? 0xffffffffu : 1u;
    m.samples = static_cast<std::uint32_t>(samples_);
    for (int i = 0; samples_ > 1 && i < samples_; ++i) {
        const int* const at = samples_ == 8 ? kPattern8[i] : kPattern4[i];
        m.sample_at[i][0] = static_cast<float>(at[0]) / 16.0f;
        m.sample_at[i][1] = static_cast<float>(at[1]) / 16.0f;
    }
    ID3D11ShaderResourceView* const none[3] = {};
    ctx->PSSetShaderResources(0, 3, none);
    if (soft) {
        ctx->ClearRenderTargetView(soft_color_.Get(), clear);
        if (front_first) ctx->ClearDepthStencilView(soft_covered_.Get(), D3D11_CLEAR_DEPTH, 0.0f, 0);
        ctx->OMSetRenderTargets(1, soft_color_.GetAddressOf(), front_first ? soft_covered_.Get() : nullptr);
    } else {
        ctx->ClearRenderTargetView(color_.Get(), clear);
        ctx->ClearDepthStencilView(depth_.Get(), D3D11_CLEAR_DEPTH, 0.0f, 0);
        ctx->OMSetRenderTargets(1, color_.GetAddressOf(), depth_.Get());
    }
    ctx->OMSetDepthStencilState((front_first ? behind_ : soft ? no_depth_ : newer_copy_).Get(), 0);
    // 1 本だけなら、縁の帯どうしが重なる所 (交差・角・曲線のつなぎ目) は濃い方を残す。
    // コピーがあるときは、コピーどうしを重ねるので、そこだけわずかに濃くなる (docs/s4-dash-repeater.md)
    ctx->OMSetBlendState((front_first ? under_ : soft || painted || copies.size() > 1 ? over_ : densest_).Get(), nullptr, 0xFFFFFFFFu);
    const D3D11_VIEWPORT area{0.0f, 0.0f, static_cast<float>(x1 - x0), static_cast<float>(y1 - y0), 0.0f, 1.0f};
    ctx->RSSetViewports(1, &area);
    ID3D11ShaderResourceView* const lists[6] = {nodes_.view.Get(), pieces_.view.Get(), copies_.view.Get(), nullptr, places_.view.Get(), ranks_.view.Get()};
    const bool brush = params.style.brush && space && !soft;
    ctx->VSSetShader((soft ? (space ? soft_space_vs_ : soft_vs_) : brush ? brush_vs_ : space ? space_vs_ : mesh_vs_).Get(), nullptr, 0);
    ctx->VSSetShaderResources(0, space ? 6 : 3, lists);
    ctx->VSSetConstantBuffers(0, 1, mesh_constants_.GetAddressOf());
    ctx->PSSetShader((brush ? brush_ps_ : !soft ? mesh_ps_ : job.sheets ? soft_sheet_ps_ : soft_ps_).Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, mesh_constants_.GetAddressOf());
    ctx->PSSetShaderResources(3, 1, ramp_.view.GetAddressOf());
    if (brush) {
        ctx->PSSetShaderResources(7, 1, brush_view_.GetAddressOf());
        ctx->PSSetSamplers(0, 1, (params.brush.wrap ? brush_wrap_ : brush_clamp_).GetAddressOf());
    }
    if (painted) {
        ctx->PSSetConstantBuffers(1, 1, paint_constants_.GetAddressOf());
        ctx->PSSetShaderResources(6, 1, paint_ramp_.view.GetAddressOf());
    }
    if (soft || params.style.trace) ctx->PSSetShaderResources(0, 1, nodes_.view.GetAddressOf());  // とがった角の向こうの線や、色のために線の先を見る
    // 手前から順に描くとき、1 回の命令の後に呼ぶ。pixels = その命令で塗った画素の数の見積もり
    double unsent = 0, unmarked = 0;
    const auto drawn = [&](double pixels) {
        unsent += std::max(pixels, most_pixels / 16.0);
        unmarked += pixels;
        if (unmarked >= mark_pixels * 0.5) {
            mark_covered(x1 - x0, y1 - y0);
            ++report.marks;
            unmarked = 0;
        }
        if (unsent + draw_pixels > most_pixels) {
            ctx->Flush();
            unsent = 0;
        }
    };
    // 立体の線。濃さ 1 の中身は、手前のもので上書きする。残り (縁の帯と、半透明のもの) は space_mesh.hpp の Overlap を見る
    for (std::size_t from = 0; space && from < pieces.size() && SUCCEEDED(hr);) {
        const bool solid = from < space->solid;
        const std::size_t count = draw_count(loads, from, std::min((solid ? space->solid : pieces.size()) - from, kPiecesPerDraw), draw_pixels);
        m.first_piece = static_cast<std::uint32_t>(from);
        m.depth_look = solid ? space->solid_depth : space->soft_depth;
        m.base_w = space->base_w;
        m.front_w = space->front_w;
        hr = set_constants(mesh_constants_.Get(), &m, sizeof(m));
        if (FAILED(hr)) break;
        if (!soft) {
            ctx->OMSetBlendState(solid ? nullptr : (space->overlap == Overlap::Line ? densest_ : over_).Get(), nullptr, 0xFFFFFFFFu);
            ctx->OMSetDepthStencilState((!solid && space->overlap == Overlap::Solid ? behind_ : newer_copy_).Get(), 0);
        }
        ctx->Draw(static_cast<UINT>(count) * vertices, 0);
        ++report.draws;
        if (front_first) drawn(loads[from + count] - loads[from]);
        else if (pieces.size() > kPiecesPerDraw || (soft && count < pieces.size())) ctx->Flush();
        from += count;
    }
    for (std::size_t done = 0; !space && done < end - begin && SUCCEEDED(hr); done += copies_per_draw) {
        const std::size_t some = std::min(copies_per_draw, end - begin - done), from = front_first ? end - done - some : begin + done, to = from + some;
        std::size_t first = 0, count = pieces.size();
        if (params.separate && !areas.empty()) {
            first = pieces.size();
            std::size_t past = 0;
            for (std::size_t i = from; i < to; ++i) {
                if (areas[i].count == 0) continue;
                first = std::min<std::size_t>(first, areas[i].first);
                past = std::max<std::size_t>(past, areas[i].first + areas[i].count);
            }
            count = past > first ? past - first : 0;
        }
        if (count == 0) continue;
        m.first_copy = params.separate ? 0 : static_cast<std::uint32_t>(front_first ? to - 1 : from);
        const std::size_t instances = params.separate ? 1 : to - from, last = first + count;
        while (first < last && SUCCEEDED(hr)) {
            const std::size_t part = instances > 1 ? last - first : draw_count(loads, first, last - first, draw_pixels / largest);
            m.first_piece = static_cast<std::uint32_t>(first);
            hr = set_constants(mesh_constants_.Get(), &m, sizeof(m));
            if (FAILED(hr)) break;
            ctx->DrawInstanced(static_cast<UINT>(part) * vertices, static_cast<UINT>(instances), 0, 0);
            ++report.draws;
            if (front_first) drawn((loads[first + part] - loads[first]) * largest * static_cast<double>(instances));
            else if (part < count || end - begin > copies_per_draw) ctx->Flush();
            first += part;
        }
    }
    return hr;
}

// 画素ごとに平均して、target へ写す。to = 本体の画像か、足していく絵
HRESULT Renderer::resolve(const Job& job, const Tile& t, ID3D11RenderTargetView* to, const Resolve how, float share) {
    const DrawParams& params = job.params;
    const int scale = std::clamp(params.scale, 1, 2);
    const bool soft = job.soft, painted = job.painted, mix = params.blend != Blend::Alone && captured_.width > 0;
    ID3D11DeviceContext1* const ctx = context_.Get();
    const ResolveConstants r{{t.x0 / scale, t.y0 / scale},
                             static_cast<std::uint32_t>(samples_),
                             static_cast<std::uint32_t>(scale),
                             {params.image_x, params.image_y},
                             {captured_.width, captured_.height},
                             static_cast<std::uint32_t>(params.blend),
                             painted ? 1.0f : std::min(params.opacity, 1.0f),  // 塗りがあるときは、重ねる前に付けてある
                             painted ? 0.0f : params.soft.thin_hue,
                             painted ? 0.0f : params.soft.thin_saturation,
                             painted ? 0.0f : params.soft.dense_light,
                             share,
                             {}};
    const HRESULT hr = set_constants(resolve_constants_.Get(), &r, sizeof(r));
    if (FAILED(hr)) return hr;
    ctx->OMSetRenderTargets(1, &to, nullptr);
    ctx->OMSetDepthStencilState(no_depth_.Get(), 0);
    ctx->OMSetBlendState(how == Resolve::Add ? add_.Get() : nullptr, nullptr, 0xFFFFFFFFu);
    D3D11_VIEWPORT place{static_cast<float>(t.left / scale), static_cast<float>(t.top / scale), static_cast<float>(t.width / scale), static_cast<float>(t.height / scale), 0.0f, 1.0f};
    if (how == Resolve::Add) place = {0.0f, 0.0f, static_cast<float>((t.x1 - t.x0) / scale), static_cast<float>((t.y1 - t.y0) / scale), 0.0f, 1.0f};
    ctx->RSSetViewports(1, &place);
    ctx->VSSetShader(resolve_vs_.Get(), nullptr, 0);
    const ComPtr<ID3D11PixelShader>& pixel = how == Resolve::Add     ? (soft ? soft_sum_ps_ : sum_ps_)
                                             : how == Resolve::Finish ? (mix ? blur_mix_ps_ : blur_ps_)
                                             : soft                   ? (mix ? soft_mix_ps_ : soft_resolve_ps_)
                                                                      : (mix ? mix_ps_ : resolve_ps_);
    ctx->PSSetShader(pixel.Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, resolve_constants_.GetAddressOf());
    const bool drawn = how != Resolve::Finish;
    ID3D11ShaderResourceView* const pictures[5] = {drawn && !soft ? color_view_.Get() : nullptr, mix && how != Resolve::Add ? captured_.view.Get() : nullptr,
                                                   drawn && soft ? soft_color_view_.Get() : nullptr, nullptr, drawn ? nullptr : sum_view_.Get()};
    ctx->PSSetShaderResources(0, 5, pictures);
    ctx->Draw(3, 0);
    ID3D11ShaderResourceView* const none[5] = {};
    ctx->PSSetShaderResources(0, 5, none);
    return S_OK;
}

// 時間をずらした絵を足していく画像 (本体の画像の画素で)
HRESULT Renderer::ensure_sum(int width, int height) {
    const int w = std::max((width + 127) / 128 * 128, sum_width_), h = std::max((height + 127) / 128 * 128, sum_height_);
    if (sum_ && sum_width_ >= w && sum_height_ >= h) return S_OK;
    sum_.Reset();
    sum_view_.Reset();
    sum_width_ = sum_height_ = 0;
    constexpr UINT kNeeded = D3D11_FORMAT_SUPPORT_RENDER_TARGET | D3D11_FORMAT_SUPPORT_BLENDABLE | D3D11_FORMAT_SUPPORT_TEXTURE2D;
    UINT support = 0;
    const bool fine = SUCCEEDED(device_->CheckFormatSupport(kSumFormat, &support)) && (support & kNeeded) == kNeeded;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = static_cast<UINT>(w);
    d.Height = static_cast<UINT>(h);
    d.MipLevels = d.ArraySize = 1;
    d.SampleDesc.Count = 1;
    d.Format = fine ? kSumFormat : kColorFormat;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> image;
    HRESULT hr = device_->CreateTexture2D(&d, nullptr, &image);
    if (SUCCEEDED(hr)) hr = device_->CreateRenderTargetView(image.Get(), nullptr, &sum_);
    if (SUCCEEDED(hr)) hr = device_->CreateShaderResourceView(image.Get(), nullptr, &sum_view_);
    if (FAILED(hr)) {
        sum_.Reset();
        return hr;
    }
    sum_width_ = w;
    sum_height_ = h;
    return S_OK;
}

bool Renderer::draw(ID3D11Texture2D* target, std::span<const DrawParams> times, DrawReport& report, std::wstring& error) {
    report = {};
    near_.ready = false;
    if (!target || times.empty()) {
        error = L"描き込む画像がありません";
        return false;
    }
    const DrawParams& common = times.front();  // どの時間でも同じもの (画像の場所・重ね方・品質) は、初めのものを使う
    D3D11_TEXTURE2D_DESC desc{};
    target->GetDesc(&desc);
    ComPtr<ID3D11Device> device;
    target->GetDevice(&device);
    if (!ensure(device.Get(), error)) return false;
    ComPtr<ID3D11RenderTargetView> rtv;
    HRESULT hr = device->CreateRenderTargetView(target, nullptr, &rtv);
    if (FAILED(hr)) {
        error = hr_text(L"描き込めない画像です", hr);
        return false;
    }

    const StateSwap swap(context_.Get(), state_.Get());
    ID3D11DeviceContext1* ctx = context_.Get();
    const float clear[4] = {};
    const bool measure = common.measure && disjoint_ && begin_ && end_;
    if (measure) {
        ctx->Begin(disjoint_.Get());
        ctx->End(begin_.Get());
    }
    ctx->ClearRenderTargetView(rtv.Get(), clear);
    const bool mix = common.blend != Blend::Alone && captured_.width > 0;
    if (mix) {  // 線の無い所には、元の画像がそのまま残る
        const int x = std::max(common.image_x, 0), y = std::max(common.image_y, 0);
        const int w = std::min(captured_.width, static_cast<int>(desc.Width) - x), h = std::min(captured_.height, static_cast<int>(desc.Height) - y);
        if (w > 0 && h > 0 && captured_.format == desc.Format) {
            const D3D11_BOX all{0, 0, 0, static_cast<UINT>(w), static_cast<UINT>(h), 1};
            ctx->CopySubresourceRegion(target, 0, static_cast<UINT>(x), static_cast<UINT>(y), 0, captured_.image.Get(), 0, &all);
        }
    }
    const int scale = std::clamp(common.scale, 1, 2);
    const int width = static_cast<int>(desc.Width) * scale, height = static_cast<int>(desc.Height) * scale;
    const int room = std::max(max_tile / 128 * 128, 128);
    const int margin = mix ? scale : 0;  // 重ねるときは隣の画素も見るので、まわりを 1px 広く描く
    const int tile = room - margin * 2;
    const bool blur = times.size() > 1;
    std::vector<Job> jobs;
    jobs.reserve(times.size());
    for (const DrawParams& p : times) {
        if (Job::any(p)) jobs.emplace_back(p, width, height, tile, *this);
    }
    if (!jobs.empty()) {
        const bool soft = jobs.front().soft, front_first = std::any_of(jobs.begin(), jobs.end(), [](const Job& j) { return j.front_first; });
        const int need_width = std::min(width + margin * 2, room), need_height = std::min(height + margin * 2, room);
        hr = soft ? ensure_soft_surface(need_width, need_height, front_first) : ensure_surface(need_width, need_height, report.note);
        if (SUCCEEDED(hr) && blur) hr = ensure_sum(need_width / scale, need_height / scale);
        if (SUCCEEDED(hr) && jobs.front().params.style.brush) hr = prepare_image(common.brush);
        if (SUCCEEDED(hr) && !blur) hr = upload(jobs.front());
        report.samples = soft ? 1 : samples_;
        report.memory = soft ? static_cast<std::uint64_t>(soft_width_) * static_cast<std::uint64_t>(soft_height_) * (kBytesPerColor + (soft_covered_ ? 4 : 0))
                             : static_cast<std::uint64_t>(surface_width_) * static_cast<std::uint64_t>(surface_height_) * static_cast<std::uint64_t>(samples_) *
                                   (kBytesPerColor + 4);
        if (blur) report.memory += static_cast<std::uint64_t>(sum_width_) * static_cast<std::uint64_t>(sum_height_) * kBytesPerColor * 2;
        report.times = static_cast<int>(times.size());

        if (SUCCEEDED(hr) && !blur && common.depth && common.space) hr = draw_depth(*common.space, common, static_cast<int>(desc.Width), static_cast<int>(desc.Height), true, true);
        ctx->RSSetState(raster_.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        for (int top = 0; top < height && SUCCEEDED(hr); top += tile) {
            for (int left = 0; left < width && SUCCEEDED(hr); left += tile) {
                const int w = std::min(tile, width - left), h = std::min(tile, height - top);
                Tile t{left, top, w, h, left - margin, top - margin, left + w + margin, top + h + margin};
                ++report.tiles;
                if (!blur) {
                    if (!touches(jobs.front(), t)) continue;  // 線が無い
                    ++report.drawn_tiles;
                    hr = draw_lines(jobs.front(), t, report);
                    if (SUCCEEDED(hr)) hr = resolve(jobs.front(), t, rtv.Get(), Resolve::Once, 1.0f);
                    continue;
                }
                // 時間をずらした絵を 1 枚ずつ描いて、足していく
                const Job* last = nullptr;
                for (std::size_t i = 0; i < jobs.size() && SUCCEEDED(hr); ++i) {
                    const Job& job = jobs[i];
                    const bool deep = common.depth && job.space && left == 0 && top == 0;
                    const bool here = touches(job, t);
                    if (!here && !deep) continue;
                    hr = upload(job);
                    if (SUCCEEDED(hr) && deep) hr = draw_depth(*job.space, job.params, static_cast<int>(desc.Width), static_cast<int>(desc.Height), i == 0, i + 1 == jobs.size());
                    if (!here || FAILED(hr)) continue;
                    if (!last) ctx->ClearRenderTargetView(sum_.Get(), clear);
                    hr = draw_lines(job, t, report);
                    if (SUCCEEDED(hr)) hr = resolve(job, t, sum_.Get(), Resolve::Add, 1.0f / static_cast<float>(times.size()));
                    ctx->Flush();
                    last = &job;
                }
                if (!last || FAILED(hr)) continue;
                ++report.drawn_tiles;
                hr = resolve(*last, t, rtv.Get(), Resolve::Finish, 1.0f);
            }
        }
    }
    if (measure) {
        ctx->End(end_.Get());
        ctx->End(disjoint_.Get());
        // 「ログ出力」のときだけなので、終わるまで待つ (長くても 0.5 秒)
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};
        const auto start = std::chrono::steady_clock::now();
        HRESULT done = S_FALSE;
        while ((done = ctx->GetData(disjoint_.Get(), &clock, sizeof(clock), 0)) == S_FALSE &&
               std::chrono::steady_clock::now() - start < std::chrono::milliseconds(500)) {
            Sleep(0);
        }
        report.wait_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        UINT64 t0 = 0, t1 = 0;
        if (done == S_OK && !clock.Disjoint && clock.Frequency > 0 && ctx->GetData(begin_.Get(), &t0, sizeof(t0), 0) == S_OK &&
            ctx->GetData(end_.Get(), &t1, sizeof(t1), 0) == S_OK && t1 >= t0) {
            report.gpu_ms = static_cast<double>(t1 - t0) * 1000.0 / static_cast<double>(clock.Frequency);
        }
    }
    if (FAILED(hr)) {
        error = hr_text(L"線を描けません", hr);
        return false;
    }
    return true;
}

void Renderer::reset() {
    const int tile = max_tile;
    const double pixels = pixels_per_draw, every = mark_every;
    *this = Renderer{};
    max_tile = tile;
    pixels_per_draw = pixels;
    mark_every = every;
}

}  // namespace stroke::render
