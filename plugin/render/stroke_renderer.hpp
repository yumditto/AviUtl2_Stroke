#pragma once
// 本体の D3D11 デバイスで線を描く。SDK には触らない (画像を受け取って描き込むだけ)
//
// 本体の状態を壊さないように、ID3D11DeviceContext1::SwapDeviceContextState で状態を丸ごと入れ替えてから描き、元に戻す
// (yumditto/AviUtl2_Element3D plugin/render/d3d_renderer.cpp (024efc0) と同じ方法。実機で動いた実績がある)
#include <d3d11_1.h>
#include <wrl/client.h>

#include <string>

#include "stroke/color.hpp"

namespace stroke::render {

// D3D11 がどの GPU でも保証する画像の 1 辺の上限 (16384)。これより大きい画像は、作れる環境と作れない環境がある
inline constexpr int kMaxTextureSize = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;

// まっすぐな線。座標は画像の左上を原点にした px
struct LineParams {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    float width = 1.0f;
    Rgb color;  // 本体へ渡す値 (sRGB の曲線を掛けたもの。1.0 を超えてよい)
};

class Renderer {
public:
    // target を透明に消してから線を描く。失敗したら false (error に理由)
    bool draw_line(ID3D11Texture2D* target, const LineParams& line, std::wstring& error);
    // デバイスの物を全部放す
    void reset();

private:
    bool ensure(ID3D11Device* device, std::wstring& error);

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3DDeviceContextState> state_;  // 自前の状態
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depth_;
};

}  // namespace stroke::render
