#include "host_matrix.hpp"

#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>

namespace stroke::render {

using Microsoft::WRL::ComPtr;

std::array<std::array<float, 3>, kProbeVertices> probe_points() {
    const std::array<float, 3> o{0, 0, 0}, x{kProbeLength, 0, 0}, y{0, kProbeLength, 0}, z{0, 0, kProbeLength};
    return {o, o, x, o, o, y, o, o, z};
}

// GPU に写しを頼む (待たない)。範囲がバッファに無ければ false
bool MatrixReader::begin(ID3D11DeviceContext* context, ID3D11Buffer* source, UINT offset, UINT bytes, Readback& to) {
    D3D11_BUFFER_DESC d{};
    source->GetDesc(&d);
    if (d.ByteWidth < offset + bytes) return false;
    const bool whole = (d.BindFlags & D3D11_BIND_CONSTANT_BUFFER) != 0;  // 定数バッファは一部だけを写せないことがある
    const UINT size = whole ? d.ByteWidth : bytes;
    ComPtr<ID3D11Device> device;
    context->GetDevice(&device);
    if (!to.buffer || to.device != device || to.size != size) {
        to = {};
        D3D11_BUFFER_DESC s{};
        s.ByteWidth = size;
        s.Usage = D3D11_USAGE_STAGING;
        s.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(device->CreateBuffer(&s, nullptr, &to.buffer))) return false;
        to.device = device;
        to.size = size;
    }
    if (whole) {
        context->CopyResource(to.buffer.Get(), source);
    } else {
        const D3D11_BOX box{offset, 0, 0, offset + bytes, 1, 1};
        context->CopySubresourceRegion(to.buffer.Get(), 0, 0, 0, 0, source, 0, &box);
    }
    to.offset = whole ? offset : 0;
    to.bytes = bytes;
    return true;
}

// 頼んだ写しを読む (GPU が写し終わるのを待つ)
bool MatrixReader::finish(ID3D11DeviceContext* context, const Readback& from, void* out) {
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(context->Map(from.buffer.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
    std::memcpy(out, static_cast<const char*>(m.pData) + from.offset, from.bytes);
    context->Unmap(from.buffer.Get(), 0);
    return true;
}

HostMatrix MatrixReader::read(ID3D11DeviceContext* context) {
    HostMatrix r;
    if (!context) {
        r.note = L"デバイスがありません";
        return r;
    }
    const auto start = std::chrono::steady_clock::now();
    // 2 つの写しを頼んでから読む (GPU を待つのは 1 回)
    ComPtr<ID3D11Buffer> constants, vertices;
    context->VSGetConstantBuffers(0, 1, &constants);
    const bool asked = constants && begin(context, constants.Get(), 0, sizeof(r.world), constants_);
    UINT stride = 0, offset = 0;
    context->IAGetVertexBuffers(0, 1, &vertices, &stride, &offset);
    const bool asked_vertices = vertices && stride >= sizeof(float) * 3 && stride <= 256 && begin(context, vertices.Get(), offset, stride * static_cast<UINT>(kProbeVertices), vertices_);
    if (!constants) r.note = L"頂点シェーダの定数がありません";
    else if (!asked || !finish(context, constants_, r.world)) r.note = L"頂点シェーダの定数を読めません";
    else r.ok = true;
    // 渡した頂点を、本体が動かしてから渡していれば、読み戻した場所から分かる
    std::vector<char> bytes(asked_vertices ? static_cast<std::size_t>(stride) * kProbeVertices : 0);
    if (asked_vertices && finish(context, vertices_, bytes.data())) {
        const auto at = [&](std::size_t i) {
            std::array<float, 3> p{};
            std::memcpy(p.data(), bytes.data() + static_cast<std::size_t>(stride) * i, sizeof(p));
            return p;
        };
        const std::array<float, 3> o = at(0), axis[3] = {at(2), at(5), at(8)};
        bool usable = true, moved = false;
        for (int c = 0; c < 3; ++c) {
            r.object[c][3] = o[static_cast<std::size_t>(c)];
            for (int a = 0; a < 3; ++a) {
                const float v = (axis[a][static_cast<std::size_t>(c)] - o[static_cast<std::size_t>(c)]) / kProbeLength;
                r.object[c][a] = v;
                usable = usable && std::isfinite(v);
                moved = moved || std::abs(v) > 1e-6f;
            }
            usable = usable && std::isfinite(r.object[c][3]);
        }
        r.object_read = usable && moved;
    } else {
        r.note += L" 頂点を読めません";
    }
    if (!r.object_read) {
        for (int a = 0; a < 4; ++a) {
            for (int b = 0; b < 4; ++b) r.object[a][b] = a == b ? 1.0f : 0.0f;
        }
    }
    for (int a = 0; a < 4; ++a) {
        for (int b = 0; b < 4; ++b) {
            float sum = 0;
            for (int k = 0; k < 4; ++k) sum += r.world[a][k] * r.object[k][b];
            r.all[a][b] = sum;
        }
    }
    r.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return r;
}

}  // namespace stroke::render
