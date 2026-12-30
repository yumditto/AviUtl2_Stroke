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

void anchor_move_point(int index, float x, float y, float z, int flag, void (*callback)(ANCHOR_SECTION*)) {
    g_now.frame->anchors.push_back({index, x, y, z, flag, callback, {}});
}
void anchor_move_point_param(int index, float x, float y, float z, int flag, void* param, int param_size, void (*callback)(ANCHOR_SECTION*)) {
    const char* p = static_cast<const char*>(param);
    g_now.frame->anchors.push_back({index, x, y, z, flag, callback, std::vector<char>(p, p + param_size)});
}
void anchor_line(float x0, float y0, float, float x1, float y1, float, int) { g_now.frame->lines.push_back({x0, y0, x1, y1, false, {}}); }
void anchor_line_color(float x0, float y0, float, float x1, float y1, float, int, PIXEL_RGBA color) {
    g_now.frame->lines.push_back({x0, y0, x1, y1, true, color});
}
void anchor_dot(float x, float y, float, int flag) { g_now.frame->dots.push_back({x, y, flag, {}}); }
void anchor_dot_color(float x, float y, float, int flag, PIXEL_RGBA color) { g_now.frame->dots.push_back({x, y, flag, color}); }
void anchor_target(VECTOR_XYZ* list, int count, int) { g_now.frame->targets.assign(list, list + count); }

// どの項目も、先頭は type・name の順
struct Head {
    LPCWSTR type;
    LPCWSTR name;
};
std::size_t item_size(const Head& h) {
    const auto is = [&](const wchar_t* type) { return std::wcscmp(h.type, type) == 0; };
    if (is(L"track2")) return sizeof(FILTER_ITEM_TRACK);
    if (is(L"check")) return sizeof(FILTER_ITEM_CHECK);
    if (is(L"select")) return sizeof(FILTER_ITEM_SELECT);
    return 0;
}

// ボタンに渡す、編集の関数。値はそのまま項目に入れる。
// 選択肢を名前で渡すか番号で渡すかは、本物で未確認なので、名前の方だけをまねる (番号はどちらでも通る作りにしてある)
const OBJECT_HANDLE kObject = reinterpret_cast<OBJECT_HANDLE>(std::uintptr_t{0x10});
const EFFECT_HANDLE kEffect = reinterpret_cast<EFFECT_HANDLE>(std::uintptr_t{0x20});
const wchar_t* const kEffectName = L"ストローク";

std::string to_utf8(const wchar_t* text) {
    char buffer[256] = {};
    WideCharToMultiByte(CP_UTF8, 0, text, -1, buffer, sizeof(buffer) - 1, nullptr, nullptr);
    return buffer;
}
EFFECT_HANDLE edit_find_effect(OBJECT_HANDLE object, LPCWSTR effect) {
    return object == kObject && (!effect || std::wcscmp(effect, kEffectName) == 0) ? kEffect : nullptr;
}
int edit_get_data(EFFECT_HANDLE effect, LPCWSTR name, void* data, int size) {
    const auto* item = g_now.host->item<FILTER_ITEM_DATA<PathData>>(name);
    if (effect != kEffect || !item || std::wcscmp(item->type, L"data") != 0) return 0;
    if (data) std::memcpy(data, item->value, static_cast<std::size_t>(std::min(size, item->size)));
    return data ? std::min(size, item->size) : item->size;
}
bool edit_set_data(EFFECT_HANDLE effect, LPCWSTR name, void* data, int size) {
    auto* item = g_now.host->item<FILTER_ITEM_DATA<PathData>>(name);
    if (effect != kEffect || !item || std::wcscmp(item->type, L"data") != 0 || size != static_cast<int>(sizeof(PathData))) return false;
    std::memcpy(item->value, data, sizeof(PathData));
    item->size = size;
    ++g_now.host->writes;
    return true;
}
LPCSTR edit_get_value(EFFECT_HANDLE effect, LPCWSTR name) {
    static std::string value;
    const auto* head = g_now.host->item<Head>(name);
    if (effect != kEffect || !head) return nullptr;
    if (std::wcscmp(head->type, L"check") == 0) {
        value = g_now.host->item<FILTER_ITEM_CHECK>(name)->value ? "1" : "0";
    } else if (std::wcscmp(head->type, L"select") == 0) {
        const auto* item = g_now.host->item<FILTER_ITEM_SELECT>(name);
        for (const auto* i = item->list; i->name; ++i) {
            if (i->value == item->value) value = to_utf8(i->name);
        }
    } else {
        return nullptr;
    }
    return value.c_str();
}
bool edit_set_value(EFFECT_HANDLE effect, LPCWSTR name, LPCSTR value) {
    const auto* head = g_now.host->item<Head>(name);
    if (effect != kEffect || !head) return false;
    if (std::wcscmp(head->type, L"check") == 0) {
        g_now.host->item<FILTER_ITEM_CHECK>(name)->value = std::strcmp(value, "1") == 0;
    } else if (std::wcscmp(head->type, L"select") == 0) {
        auto* item = g_now.host->item<FILTER_ITEM_SELECT>(name);
        const auto* i = item->list;
        while (i->name && to_utf8(i->name) != value) ++i;
        if (!i->name) return false;
        item->value = i->value;
    } else {
        return false;
    }
    ++g_now.host->writes;
    return true;
}

// 描画の中から、前の時間の値を聞く関数
bool past_info(EFFECT_HANDLE effect, LPCWSTR name, TRACK_INFO* info, int size) {
    if (effect != kEffect || size != static_cast<int>(sizeof(TRACK_INFO)) || !g_now.host->item<FILTER_ITEM_TRACK>(name)) return false;
    *info = {};
    if (g_now.host->moves.count(name) > 0) info->mode = L"直線移動";
    return true;
}
bool past_value(EFFECT_HANDLE effect, LPCWSTR name, double frame, double* value) {
    const auto move = g_now.host->moves.find(name);
    if (effect != kEffect || g_now.host->no_past || move == g_now.host->moves.end()) return false;
    ++g_now.host->asked;
    *value = move->second(frame);
    return true;
}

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
    for (void** p = table_->items; *p; ++p) {
        const char* bytes = static_cast<const char*>(*p);
        placed_.emplace_back(bytes, bytes + item_size(*static_cast<const Head*>(*p)));
    }
    use_own_data();
    return true;
}

void FakeHost::use_own_data() {
    for (int i = 0; i < 8; ++i) {
        auto* d = item<FILTER_ITEM_DATA<PathData>>((L"形" + std::to_wstring(i + 1)).c_str());
        if (!d) continue;
        data_[i] = d->default_value;
        d->value = &data_[i];
        d->size = static_cast<int>(sizeof(PathData));
    }
}

void FakeHost::reset() {
    for (std::size_t i = 0; i < placed_.size(); ++i) {
        if (!placed_[i].empty()) std::memcpy(table_->items[i], placed_[i].data(), placed_[i].size());
    }
    use_own_data();
    hold(false, false);
    moves.clear();
    frame = 0;
    asked = 0;
    no_past = false;
    log.clear();
    warnings.clear();
    writes = 0;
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

void* FakeHost::find(const wchar_t* name, const wchar_t* type) const {
    for (void** p = table_->items; *p; ++p) {
        const auto* head = static_cast<const Head*>(*p);
        if (std::wcscmp(head->name, name) != 0) continue;
        if (type ? std::wcscmp(head->type, type) == 0 : std::wcscmp(head->type, L"group") != 0 && std::wcscmp(head->type, L"hiderule") != 0) return *p;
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
    Frame result;
    g_now.frame = &result;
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
    object.frame = frame;
    object.frame_total = 300;
    object.time = frame / 60.0;
    object.time_total = 5.0;
    object.handle = kObject;
    object.effect_handle = kEffect;
    for (const auto& [name, move] : moves) item<FILTER_ITEM_TRACK>(name.c_str())->value = move(frame);
    EDIT_SECTION edit{};
    edit.get_effect_track_info = past_info;
    edit.get_effect_track_value = past_value;
    ANCHOR_HANDLE anchor{};
    anchor.set_anchor_move_point = anchor_move_point;
    anchor.set_anchor_move_point_param = anchor_move_point_param;
    anchor.set_anchor_line = anchor_line;
    anchor.set_anchor_line_color = anchor_line_color;
    anchor.set_anchor_point = anchor_dot;
    anchor.set_anchor_point_color = anchor_dot_color;
    anchor.set_anchor_target = anchor_target;
    FILTER_PROC_VIDEO video{};
    video.scene = &scene;
    video.object = &object;
    video.edit = &edit;
    video.param = &result.param;
    video.set_image_data = set_image_data;
    video.get_image_texture2d = get_image_texture2d;
    video.anchor = with_anchor ? &anchor : nullptr;
    video.userdata = userdata_;
    result.param = {0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1};
    result.ok = table_->func_proc_video(&video);
    if (g_now.image) result.picture = read_back(device_.Get(), context_.Get(), g_now.image.Get());
    g_now.image.Reset();
    g_now.frame = nullptr;
    return result;
}

const Anchor* Frame::find(int index) const {
    const auto it = std::find_if(anchors.begin(), anchors.end(), [&](const Anchor& a) { return a.index == index; });
    return it == anchors.end() ? nullptr : &*it;
}

int Frame::count(host::Grab kind) const {
    return static_cast<int>(std::count_if(anchors.begin(), anchors.end(), [&](const Anchor& a) { return a.index / host::kGrabStep == static_cast<int>(kind); }));
}

bool FakeHost::drag(const Frame& start, int index, float x, float y) {
    const Anchor* anchor = start.find(index);
    if (!anchor) return false;
    std::vector<char> param = anchor->param;
    ANCHOR_SECTION a{};
    a.index = index;
    a.dx = x - start.anchor_x(*anchor);
    a.dy = y - start.anchor_y(*anchor);
    a.x = anchor->x + a.dx;
    a.y = anchor->y + a.dy;
    a.origin_x = anchor->x;
    a.origin_y = anchor->y;
    a.param = param.empty() ? nullptr : param.data();
    a.userdata = userdata_;
    anchor->callback(&a);
    return true;
}

void FakeHost::hold(bool shift, bool alt) {
    BYTE keys[256] = {};
    keys[VK_SHIFT] = shift ? 0x80 : 0;
    keys[VK_MENU] = alt ? 0x80 : 0;
    SetKeyboardState(keys);
}

bool FakeHost::press(const wchar_t* name) {
    const auto* button = static_cast<const FILTER_ITEM_BUTTON*>(find(name, L"button"));
    if (!button || !button->callback2) return false;
    EDIT_SECTION edit{};
    edit.find_effect = edit_find_effect;
    edit.get_effect_data_value = edit_get_data;
    edit.set_effect_data_value = edit_set_data;
    edit.get_effect_item_value = edit_get_value;
    edit.set_effect_item_value = edit_set_value;
    button->callback2(&edit, kObject, kEffectName, name);
    return true;
}

}  // namespace stroke::host_test
