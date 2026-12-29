#include "stroke_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <utility>

#include "shader_code.hpp"

namespace stroke::render {

namespace {

using Microsoft::WRL::ComPtr;

// stroke_line.hlsl の cbuffer と同じ並び
struct LineConstants {
    float p0[2], p1[2];
    float image_size[2];
    float radius, strength;
    float color[4];
};
static_assert(sizeof(LineConstants) == 48);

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
    ComPtr<ID3DBlob> vs, ps;
    if (!load_shader("stroke_line", "vsmain", "vs_5_0", vs, error) || !load_shader("stroke_line", "psmain", "ps_5_0", ps, error)) {
        return false;
    }
    Renderer r;
    // 本体のデバイスが SINGLETHREADED で作られていれば合わせる
    const D3D_FEATURE_LEVEL level = device->GetFeatureLevel();
    const UINT flags = (device->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED) != 0
                           ? static_cast<UINT>(D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED)
                           : 0u;
    hr = device1->CreateDeviceContextState(flags, &level, 1, D3D11_SDK_VERSION, __uuidof(ID3D11Device), nullptr, &r.state_);
    if (SUCCEEDED(hr)) hr = device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &r.vs_);
    if (SUCCEEDED(hr)) hr = device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &r.ps_);
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = sizeof(LineConstants);
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (SUCCEEDED(hr)) hr = device->CreateBuffer(&bd, nullptr, &r.constants_);
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    if (SUCCEEDED(hr)) hr = device->CreateRasterizerState(&rd, &r.raster_);
    D3D11_DEPTH_STENCIL_DESC dd{};  // 深度は使わない
    dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    dd.FrontFace = dd.BackFace = {D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_COMPARISON_ALWAYS};
    if (SUCCEEDED(hr)) hr = device->CreateDepthStencilState(&dd, &r.depth_);
    if (FAILED(hr)) {
        error = hr_text(L"描画の準備に失敗", hr);
        return false;
    }
    r.device_ = device;
    *this = std::move(r);
    return true;
}

bool Renderer::draw_line(ID3D11Texture2D* target, const LineParams& line, std::wstring& error) {
    if (!target) {
        error = L"描き込む画像がありません";
        return false;
    }
    D3D11_TEXTURE2D_DESC desc{};
    target->GetDesc(&desc);
    ComPtr<ID3D11Device> device;
    target->GetDevice(&device);
    if (!ensure(device.Get(), error)) return false;
    ComPtr<ID3D11DeviceContext> ctx;
    device->GetImmediateContext(&ctx);
    ComPtr<ID3D11DeviceContext1> ctx1;
    HRESULT hr = ctx.As(&ctx1);
    ComPtr<ID3D11RenderTargetView> rtv;
    if (SUCCEEDED(hr)) hr = device->CreateRenderTargetView(target, nullptr, &rtv);
    if (FAILED(hr)) {
        error = hr_text(L"描き込めない画像です", hr);
        return false;
    }

    // 1px より細い線は、1px のまま薄くする (ちらつかないように)
    const float width = std::isfinite(line.width) ? std::max(line.width, 0.0f) : 0.0f;
    LineConstants c{};
    c.p0[0] = line.x0;
    c.p0[1] = line.y0;
    c.p1[0] = line.x1;
    c.p1[1] = line.y1;
    c.image_size[0] = static_cast<float>(desc.Width);
    c.image_size[1] = static_cast<float>(desc.Height);
    c.radius = std::max(width, 1.0f) * 0.5f;
    c.strength = std::min(width, 1.0f);
    c.color[0] = line.color.r;
    c.color[1] = line.color.g;
    c.color[2] = line.color.b;
    c.color[3] = 1.0f;
    D3D11_MAPPED_SUBRESOURCE m{};
    hr = ctx->Map(constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
    if (FAILED(hr)) {
        error = hr_text(L"値を GPU に渡せません", hr);
        return false;
    }
    std::memcpy(m.pData, &c, sizeof(c));
    ctx->Unmap(constants_.Get(), 0);

    const StateSwap swap(ctx1.Get(), state_.Get());
    const float clear[4] = {};
    ctx->ClearRenderTargetView(rtv.Get(), clear);
    if (c.strength <= 0.0f) return true;
    const D3D11_VIEWPORT vp{0.0f, 0.0f, c.image_size[0], c.image_size[1], 0.0f, 1.0f};
    ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
    ctx->OMSetDepthStencilState(depth_.Get(), 0);
    ctx->RSSetViewports(1, &vp);
    ctx->RSSetState(raster_.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ctx->VSSetShader(vs_.Get(), nullptr, 0);
    ctx->VSSetConstantBuffers(0, 1, constants_.GetAddressOf());
    ctx->PSSetShader(ps_.Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, constants_.GetAddressOf());
    ctx->Draw(4, 0);  // 1 枚だけなので、混ぜる設定は要らない (書いた値がそのまま残る)
    return true;
}

void Renderer::reset() { *this = Renderer{}; }

}  // namespace stroke::render
