#include "fake_space.hpp"

#include <d3dcompiler.h>

#include <cmath>
#include <cstring>

#include "fake_host.hpp"
#include "stroke/bezier.hpp"

namespace stroke::host_test {

namespace {

constexpr char kShader[] = R"HLSL(
cbuffer Camera : register(b0) { row_major float4x4 m; };
Texture2D image : register(t0);
SamplerState way : register(s0);
struct Varying { float4 p : SV_Position; float4 c : COLOR; float2 uv : TEXCOORD; };
Varying vsmain(float3 p : POSITION, float4 c : COLOR, float2 uv : TEXCOORD) {
    Varying o;
    o.p = mul(m, float4(p, 1.0));
    o.c = c;
    o.uv = uv;
    return o;
}
float4 pscolor(Varying v) : SV_Target { return v.c; }
float4 psimage(Varying v) : SV_Target {
    const float4 c = image.Sample(way, v.uv) * v.c.a;
    if (c.a <= 0.0) discard;
    return c;
}
)HLSL";

Vec3 cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

}  // namespace

bool FakeSpace::create(ID3D11Device* device, ID3D11DeviceContext* context) {
    device_ = device;
    context_ = context;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = static_cast<UINT>(width);
    d.Height = static_cast<UINT>(height);
    d.MipLevels = d.ArraySize = 1;
    d.SampleDesc.Count = 1;
    d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> depth;
    ComPtr<ID3DBlob> vs, color, image;
    bool ok = SUCCEEDED(device->CreateTexture2D(&d, nullptr, &screen_)) && SUCCEEDED(device->CreateRenderTargetView(screen_.Get(), nullptr, &color_));
    d.Format = DXGI_FORMAT_D32_FLOAT;
    d.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    ok = ok && SUCCEEDED(device->CreateTexture2D(&d, nullptr, &depth)) && SUCCEEDED(device->CreateDepthStencilView(depth.Get(), nullptr, &depth_));
    const auto compile = [&](const char* entry, const char* kind, ComPtr<ID3DBlob>& out) {
        return SUCCEEDED(D3DCompile(kShader, sizeof(kShader) - 1, nullptr, nullptr, nullptr, entry, kind, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, nullptr));
    };
    ok = ok && compile("vsmain", "vs_5_0", vs) && compile("pscolor", "ps_5_0", color) && compile("psimage", "ps_5_0", image);
    if (!ok) return false;
    const D3D11_INPUT_ELEMENT_DESC layout[3] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                                {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                                {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 28, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    D3D11_BUFFER_DESC b{};
    b.ByteWidth = 64;
    b.Usage = D3D11_USAGE_DEFAULT;
    b.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_BLEND_DESC blend{};
    blend.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
    CD3D11_DEPTH_STENCIL_DESC z{CD3D11_DEFAULT()};
    z.DepthFunc = D3D11_COMPARISON_GREATER_EQUAL;
    CD3D11_RASTERIZER_DESC raster{CD3D11_DEFAULT()};
    raster.CullMode = D3D11_CULL_NONE;
    CD3D11_SAMPLER_DESC sampler{CD3D11_DEFAULT()};
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
    std::fill(std::begin(sampler.BorderColor), std::end(sampler.BorderColor), 0.0f);
    ok = SUCCEEDED(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vs_)) &&
         SUCCEEDED(device->CreatePixelShader(color->GetBufferPointer(), color->GetBufferSize(), nullptr, &color_ps_)) &&
         SUCCEEDED(device->CreatePixelShader(image->GetBufferPointer(), image->GetBufferSize(), nullptr, &image_ps_)) &&
         SUCCEEDED(device->CreateInputLayout(layout, 3, vs->GetBufferPointer(), vs->GetBufferSize(), &layout_)) && SUCCEEDED(device->CreateBuffer(&b, nullptr, &constants_)) &&
         SUCCEEDED(device->CreateBlendState(&blend, &blend_)) && SUCCEEDED(device->CreateDepthStencilState(&z, &nearer_)) && SUCCEEDED(device->CreateRasterizerState(&raster, &raster_)) &&
         SUCCEEDED(device->CreateSamplerState(&sampler, &clip_));
    sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    ok = ok && SUCCEEDED(device->CreateSamplerState(&sampler, &dot_));
    if (ok) clear();
    return ok;
}

void FakeSpace::reset() {
    supported = true;
    camera_on = false;
    eye = {0, 0, -kHostDistance};
    target = {};
    own = {0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1};
    order = TurnOrder::YXZ;
    group.reset();
    effect.reset();
    polygons = effects_run = 0;
    frame_width = frame_height = -1;
}

void FakeSpace::clear() {
    const float none[4] = {};
    context_->ClearRenderTargetView(color_.Get(), none);
    context_->ClearDepthStencilView(depth_.Get(), D3D11_CLEAR_DEPTH, 0.0f, 0);
}

FakeSpace::Eye FakeSpace::axes() const {
    const Vec3 ahead = unit(target - eye), right = unit(cross({0, 1, 0}, ahead));
    return {right, cross(ahead, right), ahead};
}

View FakeSpace::view() const {
    const Eye e = axes();
    float m[4][4] = {};
    const double zoom = kHostDistance * height / 1080.0;
    const auto put = [&](int row, const Vec3& v, double by) {
        m[row][0] = static_cast<float>(v.x * by);
        m[row][1] = static_cast<float>(v.y * by);
        m[row][2] = static_cast<float>(v.z * by);
        m[row][3] = static_cast<float>(-dot(v, eye) * by);
    };
    put(0, e.right, 2.0 * zoom / width);
    put(1, e.down, -2.0 * zoom / height);
    m[2][3] = static_cast<float>(kHostNear);
    put(3, e.ahead, 1.0);
    return *view_from_matrix(m, width, height);
}

bool FakeSpace::camera(CAMERA_PARAM& out) const {
    if (!camera_on) return false;
    const Eye e = axes();
    const auto xyz = [](const Vec3& v) { return VECTOR_XYZ(static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)); };
    out = {xyz(eye), xyz(target), xyz(target), xyz(e.down * -1.0), 0, static_cast<float>(kHostDistance), 0};
    return true;
}

Move3 FakeSpace::object(const OBJECT_IMAGE_PARAM& p) const {
    const Move3 m = Move3::make({own.x + p.x, own.y + p.y, own.z + p.z}, own.rx + p.rx, own.ry + p.ry, own.rz + p.rz, static_cast<double>(own.sx) * p.sx, order);
    return group ? *group * m : m;
}

bool FakeSpace::run(const std::vector<Vertex>& list, ID3D11Texture2D* image, SAMPLER_MODE sampler) {
    // 本体と同じ並び: 行 × (x, y, z, 1)
    const View v = view();
    float m[4][4] = {};
    const auto put = [&](int row, const Row& r, double by, const Row& w, double back) {
        m[row][0] = static_cast<float>(r.x * by + w.x * back);
        m[row][1] = static_cast<float>(r.y * by + w.y * back);
        m[row][2] = static_cast<float>(r.z * by + w.z * back);
        m[row][3] = static_cast<float>(r.k * by + w.k * back);
    };
    put(0, v.x, 2.0 / width, v.w, -1.0);
    put(1, v.y, -2.0 / height, v.w, 1.0);
    m[2][3] = static_cast<float>(kHostNear);
    put(3, v.w, 1.0, v.w, 0.0);
    context_->UpdateSubresource(constants_.Get(), 0, nullptr, m, 0, 0);
    D3D11_BUFFER_DESC b{};
    b.ByteWidth = static_cast<UINT>(list.size() * sizeof(Vertex));
    b.Usage = D3D11_USAGE_IMMUTABLE;
    b.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    const D3D11_SUBRESOURCE_DATA data{list.data(), 0, 0};
    ComPtr<ID3D11Buffer> vertices;
    if (FAILED(device_->CreateBuffer(&b, &data, &vertices))) return false;
    ComPtr<ID3D11ShaderResourceView> srv;
    if (image && FAILED(device_->CreateShaderResourceView(image, nullptr, &srv))) return false;
    const UINT stride = sizeof(Vertex), offset = 0;
    const D3D11_VIEWPORT area{0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1};
    context_->IASetInputLayout(layout_.Get());
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->IASetVertexBuffers(0, 1, vertices.GetAddressOf(), &stride, &offset);
    context_->VSSetShader(vs_.Get(), nullptr, 0);
    context_->VSSetConstantBuffers(0, 1, constants_.GetAddressOf());
    context_->PSSetShader((image ? image_ps_ : color_ps_).Get(), nullptr, 0);
    context_->PSSetShaderResources(0, 1, srv.GetAddressOf());
    context_->PSSetSamplers(0, 1, (sampler == SAMPLER_MODE::DOT ? dot_ : clip_).GetAddressOf());
    context_->RSSetState(raster_.Get());
    context_->RSSetViewports(1, &area);
    context_->OMSetRenderTargets(1, color_.GetAddressOf(), depth_.Get());
    context_->OMSetDepthStencilState(nearer_.Get(), 0);
    context_->OMSetBlendState(blend_.Get(), nullptr, 0xFFFFFFFFu);
    context_->Draw(static_cast<UINT>(list.size()), 0);
    ID3D11ShaderResourceView* const none = nullptr;
    context_->PSSetShaderResources(0, 1, &none);
    return true;
}

bool FakeSpace::draw(VERTEX_TYPE type, const void* list, int count, ID3D11Texture2D* image, SAMPLER_MODE sampler, const OBJECT_IMAGE_PARAM& param) {
    if (count <= 0 || count % 3 != 0) return false;
    const Move3 m = object(param);
    std::vector<Vertex> out;
    out.reserve(static_cast<std::size_t>(count));
    const auto place = [&](float x, float y, float z) {
        const Vec3 p = m.at({x, y, z});
        return std::array{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)};
    };
    const float alpha = own.alpha * param.alpha;
    if (type == VERTEX_TYPE::TRIANGLE_COLOR) {
        for (const VERTEX_COLOR* v = static_cast<const VERTEX_COLOR*>(list); count > 0; --count, ++v) {
            const auto p = place(v->x, v->y, v->z);
            out.push_back({p[0], p[1], p[2], v->r * alpha, v->g * alpha, v->b * alpha, v->a * alpha, 0, 0});
        }
        return run(out, nullptr, sampler);
    }
    if (type != VERTEX_TYPE::TRIANGLE_TEXTURE || !image) return false;
    polygons += count / 3;
    for (const VERTEX_TEXTURE* v = static_cast<const VERTEX_TEXTURE*>(list); count > 0; --count, ++v) {
        const auto p = place(v->x, v->y, v->z);
        out.push_back({p[0], p[1], p[2], 1, 1, 1, v->a * alpha, v->u, v->v});
    }
    return run(out, image, sampler);
}

void FakeSpace::card(const std::array<Vec3, 4>& c, const std::array<float, 4>& color) {
    std::vector<Vertex> list;
    for (const std::size_t i : {0u, 1u, 2u, 0u, 2u, 3u}) {
        list.push_back({static_cast<float>(c[i].x), static_cast<float>(c[i].y), static_cast<float>(c[i].z), color[0], color[1], color[2], color[3], 0, 0});
    }
    run(list, nullptr, SAMPLER_MODE::CLIP);
}

Picture FakeSpace::screen() const { return read_back(device_, context_, screen_.Get()); }

}  // namespace stroke::host_test
