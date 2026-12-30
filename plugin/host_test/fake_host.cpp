#include "fake_host.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>

namespace stroke::host_test {

namespace {

using Microsoft::WRL::ComPtr;

// SDK の関数は状態を渡せないので、描いている間の状態をここに置く
struct Current {
    FakeHost* host = nullptr;
    ComPtr<ID3D11Texture2D> image;
    Frame* frame = nullptr;
};
Current g_now;
FILTER_PLUGIN_TABLE* g_registered = nullptr;
int g_registered_count = 0;

float half_to_float(std::uint16_t h) {
    const int exp = (h >> 10) & 0x1F, mant = h & 0x3FF;
    const float sign = (h & 0x8000) != 0 ? -1.0f : 1.0f;
    if (exp == 31) return mant ? std::nanf("") : sign * INFINITY;
    if (exp == 0) return sign * std::ldexp(static_cast<float>(mant), -24);
    return sign * std::ldexp(static_cast<float>(mant | 0x400), exp - 25);
}

void set_image_data(const PIXEL_RGBA*, int width, int height) {
    g_now.image.Reset();
    // 本体は、上限を超える画像を頼まれると、失敗せずに上限の大きさで作る (2026/12/29 に実機で確認)
    constexpr int kMax = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    width = std::min(width, kMax);
    height = std::min(height, kMax);
    D3D11_TEXTURE2D_DESC d{};
    d.Width = static_cast<UINT>(width);
    d.Height = static_cast<UINT>(height);
    d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (width <= 0 || height <= 0 || g_now.host->fail_image) return;
    if (FAILED(g_now.host->device()->CreateTexture2D(&d, nullptr, &g_now.image))) return;
    // 前の絵が残っている (初期化されていない) 画像をまねる。桃色が残ったら、プラグインが消し忘れている
    ComPtr<ID3D11RenderTargetView> rtv;
    if (SUCCEEDED(g_now.host->device()->CreateRenderTargetView(g_now.image.Get(), nullptr, &rtv))) {
        const float pink[4] = {1.0f, 0.0f, 0.5f, 1.0f};
        g_now.host->context()->ClearRenderTargetView(rtv.Get(), pink);
    }
}

ID3D11Texture2D* get_image_texture2d() { return g_now.image.Get(); }

void anchor_move_point(int index, float x, float y, float z, int, void (*callback)(ANCHOR_SECTION*)) {
    g_now.frame->anchors.push_back({index, x, y, z, callback, {}});
}
void anchor_move_point_param(int index, float x, float y, float z, int, void* param, int param_size, void (*callback)(ANCHOR_SECTION*)) {
    const char* p = static_cast<const char*>(param);
    g_now.frame->anchors.push_back({index, x, y, z, callback, std::vector<char>(p, p + param_size)});
}
void anchor_line(float, float, float, float, float, float, int) { ++g_now.frame->lines; }

void log_line(LOG_HANDLE*, LPCWSTR message) { g_now.host->log.emplace_back(message); }
void warn_line(LOG_HANDLE*, LPCWSTR message) { g_now.host->warnings.emplace_back(message); }

template <typename F>
F symbol(HMODULE module, const char* name) {
    F f = nullptr;
    const FARPROC p = GetProcAddress(module, name);
    static_assert(sizeof(f) == sizeof(p));
    std::memcpy(&f, &p, sizeof(f));
    return f;
}

}  // namespace

Picture read_back(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11Texture2D* image) {
    Picture p;
    D3D11_TEXTURE2D_DESC d{};
    image->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(device->CreateTexture2D(&d, nullptr, &staging))) return p;
    ctx->CopyResource(staging.Get(), image);
    if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) return p;
    p.width = static_cast<int>(d.Width);
    p.height = static_cast<int>(d.Height);
    p.pixels.resize(static_cast<std::size_t>(d.Width) * d.Height);
    std::vector<std::uint16_t> row(static_cast<std::size_t>(d.Width) * 4);
    for (UINT y = 0; y < d.Height; ++y) {
        std::memcpy(row.data(), static_cast<const char*>(m.pData) + static_cast<std::size_t>(y) * m.RowPitch, row.size() * 2);
        for (std::size_t x = 0; x < d.Width; ++x) {
            p.pixels[static_cast<std::size_t>(y) * d.Width + x] = {half_to_float(row[x * 4]), half_to_float(row[x * 4 + 1]),
                                                                    half_to_float(row[x * 4 + 2]), half_to_float(row[x * 4 + 3])};
        }
    }
    ctx->Unmap(staging.Get(), 0);
    return p;
}

bool FakeHost::load(const std::wstring& plugin, std::string& error) {
    g_now.host = this;
    const HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                         D3D11_SDK_VERSION, &device_, nullptr, &context_);
    if (FAILED(hr)) {
        error = "WARP のデバイスを作れません";
        return false;
    }
    module_ = LoadLibraryW(plugin.c_str());
    if (!module_) {
        error = "stroke.aux2 を読み込めません (エラー " + std::to_string(GetLastError()) + ")";
        return false;
    }
    // 本体と同じ順: 必要な版 → ログ → 初期化 → 登録
    const auto required = symbol<DWORD (*)()>(module_, "RequiredVersion");
    const auto init_logger = symbol<void (*)(LOG_HANDLE*)>(module_, "InitializeLogger");
    const auto init = symbol<bool (*)(DWORD)>(module_, "InitializePlugin");
    const auto register_plugin = symbol<void (*)(HOST_APP_TABLE*)>(module_, "RegisterPlugin");
    const auto common = symbol<COMMON_PLUGIN_TABLE* (*)()>(module_, "GetCommonPluginTable");
    if (!required || !init_logger || !init || !register_plugin || !common || !common()->name) {
        error = "外部に公開する関数が足りません";
        return false;
    }
    required_version_ = required();
    static LOG_HANDLE logger{log_line, log_line, warn_line, warn_line, log_line};
    init_logger(&logger);
    if (!init(2012400)) {
        error = "InitializePlugin が false を返しました";
        return false;
    }
    g_registered = nullptr;
    g_registered_count = 0;
    HOST_APP_TABLE host{};
    host.register_filter_plugin = [](FILTER_PLUGIN_TABLE* t) {
        g_registered = t;
        ++g_registered_count;
    };
    static EDIT_HANDLE edit{};
    edit.get_edit_state = [] { return g_now.host->edit_state; };
    host.create_edit_handle = [] { return &edit; };
    register_plugin(&host);
    table_ = g_registered;
    if (!table_ || g_registered_count != 1 || !table_->func_proc_video || !table_->func_create || !table_->func_destroy) {
        error = "メディアオブジェクトの登録がおかしい";
        return false;
    }
    userdata_ = table_->func_create(1);
    return true;
}

void FakeHost::unload() {
    if (table_) table_->func_destroy(1, userdata_);
    if (module_) {
        if (const auto uninit = symbol<void (*)()>(module_, "UninitializePlugin")) uninit();
        FreeLibrary(module_);
    }
    g_now = Current{};
    table_ = nullptr;
    module_ = nullptr;
    userdata_ = nullptr;
}

void* FakeHost::find(const wchar_t* name) const {
    // どの項目も、先頭は type・name の順
    struct Head {
        LPCWSTR type;
        LPCWSTR name;
    };
    for (void** p = table_->items; *p; ++p) {
        const auto* head = static_cast<const Head*>(*p);
        if (std::wcscmp(head->name, name) == 0 && std::wcscmp(head->type, L"group") != 0) return *p;
    }
    return nullptr;
}

void FakeHost::set_data(const wchar_t* name, void* data, int size) {
    if (auto* i = item<FILTER_ITEM_DATA<PathData>>(name)) {
        i->value = static_cast<PathData*>(data);
        i->size = size;
    }
}

Frame FakeHost::render(bool with_anchor) {
    Frame frame;
    g_now.frame = &frame;
    g_now.image.Reset();
    SCENE_INFO scene{};
    scene.width = 1920;
    scene.height = 1080;
    scene.rate = 60;
    scene.scale = 1;
    scene.flag = reference_frame ? SCENE_INFO::FLAG_REFERENCE_FRAME : 0;
    OBJECT_INFO object{};
    object.id = object.effect_id = 1;
    object.num = 1;
    ANCHOR_HANDLE anchor{};
    anchor.set_anchor_move_point = anchor_move_point;
    anchor.set_anchor_move_point_param = anchor_move_point_param;
    anchor.set_anchor_line = anchor_line;
    FILTER_PROC_VIDEO video{};
    video.scene = &scene;
    video.object = &object;
    video.param = &frame.param;
    video.set_image_data = set_image_data;
    video.get_image_texture2d = get_image_texture2d;
    video.anchor = with_anchor ? &anchor : nullptr;
    video.userdata = userdata_;
    frame.param = {0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1};
    frame.ok = table_->func_proc_video(&video);
    if (g_now.image) frame.picture = read_back(device_.Get(), context_.Get(), g_now.image.Get());
    g_now.image.Reset();
    g_now.frame = nullptr;
    return frame;
}

void FakeHost::drag(const Frame& start, std::size_t i, float x, float y) {
    const Anchor& anchor = start.anchors.at(i);
    std::vector<char> param = anchor.param;
    ANCHOR_SECTION a{};
    a.index = anchor.index;
    a.dx = x - start.anchor_x(anchor);
    a.dy = y - start.anchor_y(anchor);
    a.x = anchor.x + a.dx;
    a.y = anchor.y + a.dy;
    a.origin_x = anchor.x;
    a.origin_y = anchor.y;
    a.param = param.empty() ? nullptr : param.data();
    a.userdata = userdata_;
    anchor.callback(&a);
}

}  // namespace stroke::host_test
