#pragma once
// 仮の本体の 3D 空間: カメラ・奥行き・ほかのオブジェクト (docs/s6-3d.md)。
// 行列の並びと奥行きの向きは、12/23 に実機で読んだものに合わせてある。回転の順番と、draw_poly の細かい動きは、本物で未確認
#include "aviutl2_sdk.hpp"

#include <d3d11_1.h>
#include <wrl/client.h>

#include <array>
#include <optional>
#include <string>
#include <vector>

#include "stroke/space.hpp"

namespace stroke::host_test {

struct Pixel;
struct Picture;

class FakeSpace {
public:
    // --- 本体の設定 ---
    bool supported = true;            // draw_poly などの関数がある本体か
    int width = 1920, height = 1080;  // 描画先の大きさ
    bool camera_on = false;           // カメラ制御が効いているか
    Vec3 eye{0, 0, -kHostDistance}, target{};
    OBJECT_IMAGE_PARAM own{0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1};  // 「標準描画」の値
    TurnOrder order = TurnOrder::YXZ;                               // この本体の、回転の順番
    std::optional<Move3> group;       // 自分に効いているグループ制御をまとめたもの
    // 後ろに付いたフィルタ効果のまね: 画像のまわりを広げて、下に色を敷く。push = オブジェクトを右へ動かす
    struct Effect {
        int left = 0, top = 0, right = 0, bottom = 0;
        std::array<float, 4> under{0, 0, 0, 0};  // 乗算済み α
        float push = 0;
    };
    std::optional<Effect> effect;

    // --- 使った記録 ---
    int polygons = 0;     // draw_poly に渡された、絵を貼った三角形の数
    int effects_run = 0;  // exec_effect の回数
    int frame_width = -1, frame_height = -1;  // set_default_anchor で渡された大きさ

    bool create(ID3D11Device* device, ID3D11DeviceContext* context);
    void reset();  // 設定を初めに戻す (描画先は消さない)
    void clear();  // 描画先を消す
    // ほかのオブジェクト: 四角い板。corners は本体の座標で、順に 4 つ。色は乗算済み α
    void card(const std::array<Vec3, 4>& corners, const std::array<float, 4>& color);
    Picture screen() const;

    View view() const;        // 本体の座標 → 描画先の px
    Move3 object(const OBJECT_IMAGE_PARAM& param) const;  // オブジェクトの座標 → 本体の座標
    bool draw(VERTEX_TYPE type, const void* list, int count, ID3D11Texture2D* image, SAMPLER_MODE sampler, const OBJECT_IMAGE_PARAM& param);
    ID3D11Texture2D* target_image() const { return screen_.Get(); }
    bool camera(CAMERA_PARAM& out) const;

private:
    template <typename T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;
    struct Vertex {
        float x, y, z;
        float r, g, b, a;
        float u, v;
    };
    struct Eye {
        Vec3 right, down, ahead;
    };
    Eye axes() const;
    bool run(const std::vector<Vertex>& list, ID3D11Texture2D* image, SAMPLER_MODE sampler);

    ID3D11Device* device_ = nullptr;
    ID3D11DeviceContext* context_ = nullptr;
    ComPtr<ID3D11Texture2D> screen_;
    ComPtr<ID3D11RenderTargetView> color_;
    ComPtr<ID3D11DepthStencilView> depth_;
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> color_ps_, image_ps_;
    ComPtr<ID3D11InputLayout> layout_;
    ComPtr<ID3D11Buffer> constants_;
    ComPtr<ID3D11BlendState> blend_;
    ComPtr<ID3D11DepthStencilState> nearer_;
    ComPtr<ID3D11RasterizerState> raster_;
    ComPtr<ID3D11SamplerState> dot_, clip_;
};

}  // namespace stroke::host_test
