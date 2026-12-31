#pragma once
// 本体がポリゴンを描いた直後に残っている、頂点シェーダの行列を読む (SDK に、描くときの行列を読む関数が無いため)
//
// 元: yumditto/AviUtl2_Element3D plugin/scene3d/host_space_gpu.cpp (bf59fa9) の read_matrix()・probe_vertices()。
// 実機で動いた実績がある。行列の型と、定数バッファだけを読めたときの扱いを、このプラグインに合わせて変えた
#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <string>

namespace stroke::render {

struct HostMatrix {
    bool ok = false;
    float world[4][4] = {};   // 本体の座標 → クリップ座標 (行 × (x, y, z, 1))
    float object[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};  // 渡した頂点 → 本体の座標。本体が頂点に先に掛けた動き
    float all[4][4] = {};     // world × object
    bool object_read = false; // object が分かった (分からなければ、動かしていないとみなす)
    std::wstring note;        // 読めなかった理由・分かったこと (ログ用)
    double ms = 0;            // 読むのに待った時間
};

// 行列を読むために先に描く、見えない三角形 (面積 0) の頂点。原点と、X・Y・Z の向きの点
inline constexpr float kProbeLength = 100.0f;
inline constexpr int kProbeVertices = 9;
std::array<std::array<float, 3>, kProbeVertices> probe_points();

class MatrixReader {
public:
    HostMatrix read(ID3D11DeviceContext* context);
    void reset() { constants_ = vertices_ = {}; }

private:
    // 本体のバッファを CPU で読むための置き場。使い回す
    struct Readback {
        Microsoft::WRL::ComPtr<ID3D11Device> device;
        Microsoft::WRL::ComPtr<ID3D11Buffer> buffer;
        UINT size = 0, offset = 0, bytes = 0;
    };
    static bool begin(ID3D11DeviceContext* context, ID3D11Buffer* source, UINT offset, UINT bytes, Readback& to);
    static bool finish(ID3D11DeviceContext* context, const Readback& from, void* out);

    Readback constants_, vertices_;
};

}  // namespace stroke::render
