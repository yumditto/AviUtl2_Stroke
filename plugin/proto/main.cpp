// 描き方の試作の比べ (S1)。結果は docs/s1-renderer.md
//   案 1: MSAA 8 倍 + 深度にコピーの番号 (プレビュー = 1 倍、最高 = 縦横 2 倍)。案 3 の帯の幅をほぼ 0 にして描く
//   案 3: 案 1 の縁に細いぼかしの帯を足す。プラグインに入れる stroke_render をそのまま使う
//   案 2: 区間ごとに線からの距離を計算し、濃さの一番大きいものを残す (MAX)。コピーごとに別の画像へ描いてから重ねる
// 使い方: stroke_proto.exe [絵を書くフォルダ] [--gpu]   (--gpu を付けると、WARP ではなく本物の GPU で測る)
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <windows.h>
#include <wrl/client.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "image_io.hpp"
#include "mesh_probe.hpp"
#include "stroke/shapes.hpp"
#include "stroke_renderer.hpp"

using namespace stroke;
using Microsoft::WRL::ComPtr;

namespace {

constexpr int kWidth = 1920, kHeight = 1080;

const char kDistanceShader[] = R"(
struct Node { float x, y, z, s, in_x, in_y, out_x, out_y, radius, strength, slope_in, slope_out; };
struct Copy { float4 turn; float2 move; float opacity; float unused; };
StructuredBuffer<Node> nodes : register(t0);
StructuredBuffer<Copy> copies : register(t2);
cbuffer C : register(b0) { float2 origin; float2 size; float opacity; uint copy_index; float2 pad; };
struct V { float4 p : SV_Position; nointerpolation uint id : ID; };
float2 place(uint i) {
    const Copy c = copies[copy_index];
    const float2 q = float2(nodes[i].x, nodes[i].y);
    return float2(dot(c.turn.xy, q), dot(c.turn.zw, q)) + c.move + origin;
}
V vs(uint v : SV_VertexID, uint i : SV_InstanceID) {
    const float2 a = place(i), b = place(i + 1);
    const float2 d = b - a;
    const float len = length(d);
    const float2 t = len > 1e-4 ? d / len : float2(1, 0), n = float2(-t.y, t.x);
    const float r = max(nodes[i].radius, nodes[i + 1].radius) + 1.0;
    const float2 c = float2((v & 1) ? 1 : -1, (v & 2) ? 1 : -1);
    const float2 q = (a + b) * 0.5 + t * c.x * (len * 0.5 + r) + n * c.y * r;
    V o;
    o.p = float4(q.x / size.x * 2 - 1, 1 - q.y / size.y * 2, 0, 1);
    o.id = i;
    return o;
}
// 太さの違う 2 つの円を包む形までの距離
float4 ps(V v) : SV_Target {
    const float2 a = place(v.id), b = place(v.id + 1);
    const float ra = nodes[v.id].radius, rb = nodes[v.id + 1].radius;
    const float2 ba = b - a, pa = v.p.xy - a;
    const float h = length(ba);
    float d, k;
    if (h <= abs(ra - rb) + 1e-4) {
        d = min(length(pa) - ra, length(v.p.xy - b) - rb);
        k = ra > rb ? 0.0 : 1.0;
    } else {
        const float2 u = ba / h;
        const float2 p = float2(abs(dot(pa, float2(-u.y, u.x))), dot(pa, u));
        const float e = (ra - rb) / h, f = sqrt(1.0 - e * e), g = dot(p, float2(-e, f));
        if (g < 0.0) { d = length(p) - ra; k = 0.0; }
        else if (g > f * h) { d = length(p - float2(0, h)) - rb; k = 1.0; }
        else { d = dot(p, float2(f, e)) - ra; k = g / (f * h); }
    }
    const float a1 = saturate(0.5 - d) * lerp(nodes[v.id].strength, nodes[v.id + 1].strength, k);
    return float4(a1, 0, 0, 0);
}
Texture2D<float> mask : register(t0);
float4 full_vs(uint id : SV_VertexID) : SV_Position { return float4((id & 1) ? 3.0 : -1.0, (id & 2) ? -3.0 : 1.0, 0.0, 1.0); }
float4 full_ps(float4 p : SV_Position) : SV_Target { return mask.Load(int3(p.xy, 0)) * opacity; }
)";

struct Constants {
    float origin[2], size[2];
    float opacity;
    std::uint32_t copy_index;
    float pad[2];
};

struct Scene {
    const char* name;
    const wchar_t* file;
    Path path;
    StrokeStyle style;
    float opacity = 1;
    std::vector<render::Copy> copies;
    float truth_step = 0.125f;  // 0 なら絵の正しさは比べない
};

class Distance {
public:
    bool init(ID3D11Device* device) {
        device_ = device;
        device->GetImmediateContext(&ctx_);
        ComPtr<ID3DBlob> vs, ps, fvs, fps, log;
        const auto compile = [&](const char* entry, const char* target, ComPtr<ID3DBlob>& out) {
            if (SUCCEEDED(D3DCompile(kDistanceShader, sizeof(kDistanceShader) - 1, nullptr, nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, &log))) return true;
            std::printf("%s\n", log ? static_cast<const char*>(log->GetBufferPointer()) : "?");
            return false;
        };
        if (!compile("vs", "vs_5_0", vs) || !compile("ps", "ps_5_0", ps) || !compile("full_vs", "vs_5_0", fvs) || !compile("full_ps", "ps_5_0", fps)) return false;
        device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vs_);
        device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &ps_);
        device->CreateVertexShader(fvs->GetBufferPointer(), fvs->GetBufferSize(), nullptr, &full_vs_);
        device->CreatePixelShader(fps->GetBufferPointer(), fps->GetBufferSize(), nullptr, &full_ps_);
        const D3D11_BUFFER_DESC bd{sizeof(Constants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
        device->CreateBuffer(&bd, nullptr, &constants_);
        D3D11_TEXTURE2D_DESC td{};
        td.Width = kWidth;
        td.Height = kHeight;
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R16_FLOAT;
        td.SampleDesc.Count = 1;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> mask;
        device->CreateTexture2D(&td, nullptr, &mask);
        device->CreateRenderTargetView(mask.Get(), nullptr, &mask_rtv_);
        device->CreateShaderResourceView(mask.Get(), nullptr, &mask_srv_);
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        rd.ScissorEnable = TRUE;
        device->CreateRasterizerState(&rd, &raster_);
        D3D11_BLEND_DESC b{};
        b.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_MAX, D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_MAX, D3D11_COLOR_WRITE_ENABLE_ALL};
        device->CreateBlendState(&b, &max_);
        b.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
        return SUCCEEDED(device->CreateBlendState(&b, &over_));
    }

    void draw(ID3D11RenderTargetView* target, const StrokeMesh& mesh, const Scene& scene) {
        const auto buffer = [&](const void* data, std::size_t size, std::size_t stride, ComPtr<ID3D11ShaderResourceView>& view) {
            const D3D11_BUFFER_DESC bd{static_cast<UINT>(size), D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, static_cast<UINT>(stride)};
            const D3D11_SUBRESOURCE_DATA init{data, 0, 0};
            ComPtr<ID3D11Buffer> b;
            device_->CreateBuffer(&bd, &init, &b);
            device_->CreateShaderResourceView(b.Get(), nullptr, &view);
        };
        const std::vector<render::Copy> copies = scene.copies.empty() ? std::vector<render::Copy>(1) : scene.copies;
        ComPtr<ID3D11ShaderResourceView> nodes, list;
        buffer(mesh.nodes.data(), mesh.nodes.size() * sizeof(expand::Node), sizeof(expand::Node), nodes);
        buffer(copies.data(), copies.size() * sizeof(render::Copy), sizeof(render::Copy), list);
        const float clear[4] = {};
        ctx_->ClearRenderTargetView(target, clear);
        const D3D11_VIEWPORT vp{0, 0, kWidth, kHeight, 0, 1};
        ctx_->RSSetViewports(1, &vp);
        ctx_->RSSetState(raster_.Get());
        ctx_->OMSetDepthStencilState(nullptr, 0);
        for (std::size_t i = 0; i < copies.size(); ++i) {
            // このコピーが入る四角だけを消して、描いて、重ねる
            const render::Copy& c = copies[i];
            float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
            for (const float bx : {mesh.bounds.left, mesh.bounds.right}) {
                for (const float by : {mesh.bounds.top, mesh.bounds.bottom}) {
                    const float x = c.turn[0] * bx + c.turn[1] * by + c.move[0] + kWidth / 2, y = c.turn[2] * bx + c.turn[3] * by + c.move[1] + kHeight / 2;
                    x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
                }
            }
            const D3D11_RECT area{static_cast<LONG>(std::max(x0 - 2, 0.0f)), static_cast<LONG>(std::max(y0 - 2, 0.0f)),
                                  static_cast<LONG>(std::min(x1 + 2, static_cast<float>(kWidth))), static_cast<LONG>(std::min(y1 + 2, static_cast<float>(kHeight)))};
            const Constants k{{kWidth / 2, kHeight / 2}, {kWidth, kHeight}, scene.opacity * c.opacity, static_cast<std::uint32_t>(i), {}};
            ctx_->UpdateSubresource(constants_.Get(), 0, nullptr, &k, 0, 0);
            ID3D11ShaderResourceView* none = nullptr;
            ctx_->PSSetShaderResources(0, 1, &none);
            ctx_->ClearRenderTargetView(mask_rtv_.Get(), clear);
            ctx_->RSSetScissorRects(1, &area);
            ctx_->OMSetRenderTargets(1, mask_rtv_.GetAddressOf(), nullptr);
            ctx_->OMSetBlendState(max_.Get(), nullptr, 0xFFFFFFFFu);
            ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
            ID3D11ShaderResourceView* const views[3] = {nodes.Get(), nullptr, list.Get()};
            ctx_->VSSetShader(vs_.Get(), nullptr, 0);
            ctx_->PSSetShader(ps_.Get(), nullptr, 0);
            ctx_->VSSetConstantBuffers(0, 1, constants_.GetAddressOf());
            ctx_->PSSetConstantBuffers(0, 1, constants_.GetAddressOf());
            ctx_->VSSetShaderResources(0, 3, views);
            ctx_->PSSetShaderResources(0, 3, views);
            ctx_->DrawInstanced(4, static_cast<UINT>(mesh.nodes.size() - 1), 0, 0);
            ctx_->OMSetRenderTargets(1, &target, nullptr);
            ctx_->OMSetBlendState(over_.Get(), nullptr, 0xFFFFFFFFu);
            ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx_->VSSetShader(full_vs_.Get(), nullptr, 0);
            ctx_->PSSetShader(full_ps_.Get(), nullptr, 0);
            ctx_->PSSetShaderResources(0, 1, mask_srv_.GetAddressOf());
            ctx_->Draw(3, 0);
        }
        ctx_->ClearState();
    }

private:
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> ctx_;
    ComPtr<ID3D11VertexShader> vs_, full_vs_;
    ComPtr<ID3D11PixelShader> ps_, full_ps_;
    ComPtr<ID3D11Buffer> constants_;
    ComPtr<ID3D11RenderTargetView> mask_rtv_;
    ComPtr<ID3D11ShaderResourceView> mask_srv_;
    ComPtr<ID3D11RasterizerState> raster_;
    ComPtr<ID3D11BlendState> max_, over_;
};

float half_to_float(std::uint16_t h) {
    const int exp = (h >> 10) & 0x1F, mant = h & 0x3FF;
    if (exp == 0) return std::ldexp(static_cast<float>(mant), -24);
    return std::ldexp(static_cast<float>(mant | 0x400), exp - 25);
}

PathPoint pt(float x, float y, float ix = 0, float iy = 0, float ox = 0, float oy = 0, float w = 1) {
    PathPoint p;
    p.x = x, p.y = y, p.ix = ix, p.iy = iy, p.ox = ox, p.oy = oy, p.width = w;
    return p;
}

StrokeStyle width_of(float w) {
    StrokeStyle s;
    s.width = w;
    return s;
}

}  // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::filesystem::path out;
    bool gpu = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--gpu") == 0) gpu = true;
        else out = argv[i];
    }
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 2;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    if (FAILED(D3D11CreateDevice(nullptr, gpu ? D3D_DRIVER_TYPE_HARDWARE : D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &ctx))) return 2;
    Distance distance;
    if (!distance.init(device.Get())) return 1;
    render::Renderer msaa;

    std::vector<render::Copy> fan(200);
    for (std::size_t i = 0; i < fan.size(); ++i) {
        const float a = static_cast<float>(i) * 0.0314159f;
        fan[i].turn[0] = fan[i].turn[3] = std::cos(a);
        fan[i].turn[1] = -std::sin(a);
        fan[i].turn[2] = std::sin(a);
        fan[i].opacity = 0.1f;
    }
    const std::vector<Scene> scenes = {
        {"少し傾いた線 (太さ 20)", L"tilt", {{{pt(-300, -13), pt(300, 13)}, false}}, width_of(20), 1, {}},
        {"0.5px の斜めの線", L"thin", {{{pt(-300, -80), pt(300, 80)}, false}}, width_of(0.5f), 1, {}},
        {"0 → 200px の S 字", L"s", {{{pt(-300, 100, 0, 0, 260, -520, 0), pt(300, -40, -260, 520, 0, 0, 1)}, false}}, width_of(200), 1, {}, 0.25f},
        {"半透明の 8 の字 (太さ 50)", L"eight", {make_shape({ShapeKind::Infinity, 900, 420})}, width_of(50), 0.5f, {}},
        {"星 (太さ 24)", L"star", {make_shape({ShapeKind::Star, 700, 700})}, width_of(24), 1, {}},
        {"8 の字 x 200 コピー (太さ 8)", L"copies", {make_shape({ShapeKind::Infinity, 900, 400})}, width_of(8), 1, fan, 0},
    };

    D3D11_TEXTURE2D_DESC td{};
    td.Width = kWidth;
    td.Height = kHeight;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> image, staging;
    device->CreateTexture2D(&td, nullptr, &image);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    device->CreateTexture2D(&td, nullptr, &staging);
    ComPtr<ID3D11RenderTargetView> rtv;
    device->CreateRenderTargetView(image.Get(), nullptr, &rtv);
    ComPtr<ID3D11Query> done;
    const D3D11_QUERY_DESC qd{D3D11_QUERY_EVENT, 0};
    device->CreateQuery(&qd, &done);

    std::printf("| 場面 | 描き方 | 時間 (真ん中の値) | 縁のずれ (二乗平均) | 一番大きいずれ |\n|---|---|---|---|---|\n");
    for (const Scene& scene : scenes) {
        const StrokeMesh mesh = build_mesh(flatten(scene.path, 0.05, scene.style.width * 0.5), scene.style, 0.05);
        // 正解: 1 画素を細かく分けて数える
        std::vector<float> truth;
        if (scene.truth_step > 0) {
            test::Grid g;
            const int n = static_cast<int>(1.0f / scene.truth_step + 0.5f);
            g.step = scene.truth_step;
            g.left = -kWidth / 2;
            g.top = -kHeight / 2;
            g.width = kWidth * n;
            g.height = kHeight * n;
            test::cover_into(g, build_mesh(flatten(scene.path, 0.01, scene.style.width * 0.5), scene.style, 0.01), scene.style);
            truth.resize(static_cast<std::size_t>(kWidth) * kHeight);
            for (int j = 0; j < g.height; ++j) {
                for (int i = 0; i < g.width; ++i) {
                    if (g.at(i, j)) truth[static_cast<std::size_t>(j / n) * kWidth + static_cast<std::size_t>(i / n)] += scene.opacity * std::min(scene.style.width, 1.0f) / static_cast<float>(n * n);
                }
            }
        }
        for (int way = 0; way < 5; ++way) {
            const char* const names[] = {"案1 プレビュー", "案1 最高", "案3 プレビュー", "案3 最高", "案2 距離"};
            int samples = 0;
            const auto draw = [&] {
                if (way == 4) return distance.draw(rtv.Get(), mesh, scene);
                render::DrawParams p;
                p.mesh = &mesh;
                p.style = scene.style;
                p.opacity = scene.opacity;
                p.origin_x = kWidth / 2;
                p.origin_y = kHeight / 2;
                p.copies = scene.copies;
                p.scale = way % 2 + 1;
                msaa.soft = way < 2 ? 0.001f : -1.0f;
                render::DrawReport report;
                std::wstring error;
                if (!msaa.draw(image.Get(), p, report, error)) std::printf("描けない\n");
                samples = report.samples;
            };
            std::vector<double> times;
            const auto start = std::chrono::steady_clock::now();
            while (times.size() < 3 || (times.size() < 40 && std::chrono::steady_clock::now() - start < std::chrono::milliseconds(1500))) {
                const auto t0 = std::chrono::steady_clock::now();
                draw();
                ctx->End(done.Get());
                BOOL finished = FALSE;
                while (ctx->GetData(done.Get(), &finished, sizeof(finished), 0) != S_OK) Sleep(0);
                times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            }
            std::sort(times.begin(), times.end());

            ctx->CopyResource(staging.Get(), image.Get());
            D3D11_MAPPED_SUBRESOURCE m{};
            ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m);
            std::vector<float> alpha(static_cast<std::size_t>(kWidth) * kHeight);
            for (int y = 0; y < kHeight; ++y) {
                const auto* row = reinterpret_cast<const std::uint16_t*>(static_cast<const char*>(m.pData) + static_cast<std::size_t>(y) * m.RowPitch);
                for (int x = 0; x < kWidth; ++x) alpha[static_cast<std::size_t>(y) * kWidth + static_cast<std::size_t>(x)] = half_to_float(row[x * 4 + 3]);
            }
            ctx->Unmap(staging.Get(), 0);
            double sum = 0, worst = 0;
            int edge = 0;
            for (std::size_t i = 0; i < truth.size(); ++i) {
                const double d = std::abs(static_cast<double>(alpha[i]) - truth[i]);
                const bool is_edge = truth[i] > 0.001 && truth[i] < scene.opacity * 0.999;
                if (is_edge || d > 0.01) sum += d * d, ++edge;
                worst = std::max(worst, d);
            }
            std::printf("| %s | %s%s | %.1f ms | ", scene.name, names[way], way < 4 && samples != 8 ? " ※8 点が使えない環境" : "", times[times.size() / 2]);
            if (truth.empty()) std::printf("— | — |\n");
            else std::printf("%.3f | %.3f |\n", std::sqrt(sum / std::max(edge, 1)), worst);
            if (!out.empty()) {
                std::error_code ec;
                std::filesystem::create_directories(out, ec);
                host_test::Image png;
                png.width = kWidth;
                png.height = kHeight;
                for (const float a : alpha) {
                    const auto v = static_cast<std::uint8_t>(std::min(a, 1.0f) * 206.0f + 48.5f + (1.0f - std::min(a, 1.0f)) * 0.0f);
                    png.rgb.insert(png.rgb.end(), {v, v, v});
                }
                std::wstring error;
                host_test::write_png((out / (std::wstring(L"proto_") + scene.file + L"_" + std::to_wstring(way) + L".png")).wstring(), png, error);
            }
        }
    }
    return 0;
}
