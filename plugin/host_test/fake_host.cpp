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
std::vector<FILTER_PLUGIN_TABLE*> g_registered;

// 0〜数十の値だけ (画像の値)
std::uint16_t float_to_half(float v) {
    if (!(v > 0.0f)) return 0;
    int exp = 0;
    const float m = std::frexp(v, &exp);  // v = m × 2^exp、0.5 <= m < 1
    if (exp + 14 <= 0) return static_cast<std::uint16_t>(std::lround(std::ldexp(v, 24)));
    const int mant = static_cast<int>(std::lround(std::ldexp(m, 11))) - 1024;
    return static_cast<std::uint16_t>(((exp + 14) << 10) + mant);  // 繰り上がりは、そのまま指数に入る
}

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

// --- ほかのオブジェクト ---
OBJECT_HANDLE handle_of(std::size_t i) { return reinterpret_cast<OBJECT_HANDLE>(std::uintptr_t{0x100} + i); }
double scene_frame(double offset) { return FakeHost::kOwnStart + g_now.host->frame + offset * 60.0; }
OBJECT_HANDLE group_handle(std::size_t i) { return reinterpret_cast<OBJECT_HANDLE>(std::uintptr_t{0x800} + i); }
const FakeGroup* group_of(OBJECT_HANDLE object) {
    for (std::size_t i = 0; i < g_now.host->groups.size(); ++i) {
        if (object == group_handle(i)) return &g_now.host->groups[i];
    }
    return nullptr;
}
OBJECT_HANDLE get_image_object(int layer, double offset) {
    const auto at = static_cast<int>(std::floor(scene_frame(offset) + 1e-6));
    for (std::size_t i = 0; i < g_now.host->movers.size(); ++i) {
        const Mover& m = g_now.host->movers[i];
        if (m.layer == layer && at >= m.start && at <= m.end) return handle_of(i);
    }
    return nullptr;
}
bool get_output_image_param(OBJECT_HANDLE object, double offset, OBJECT_IMAGE_PARAM* param, int size) {
    ++g_now.host->spots_read;
    for (std::size_t i = 0; i < g_now.host->movers.size(); ++i) {
        if (object != handle_of(i) || size != static_cast<int>(sizeof(OBJECT_IMAGE_PARAM))) continue;
        const auto [x, y] = g_now.host->movers[i].place(scene_frame(offset));
        *param = {x, y, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1};
        return true;
    }
    return false;
}
OBJECT_LAYER_FRAME get_object_layer_frame(OBJECT_HANDLE object) {
    for (std::size_t i = 0; i < g_now.host->movers.size(); ++i) {
        if (object == handle_of(i)) return {g_now.host->movers[i].layer, g_now.host->movers[i].start, g_now.host->movers[i].end};
    }
    if (const FakeGroup* g = group_of(object)) return {g->layer, g->start, g->end};
    return {-1, -1, -1};
}
OBJECT_HANDLE find_object(int layer, int frame) {
    OBJECT_HANDLE best = nullptr;
    int at = 0;
    const auto offer = [&](OBJECT_HANDLE h, int on, int start, int end) {
        if (on != layer || end < frame || (best && start >= at)) return;
        best = h;
        at = start;
    };
    for (std::size_t i = 0; i < g_now.host->movers.size(); ++i) offer(handle_of(i), g_now.host->movers[i].layer, g_now.host->movers[i].start, g_now.host->movers[i].end);
    for (std::size_t i = 0; i < g_now.host->groups.size(); ++i) offer(group_handle(i), g_now.host->groups[i].layer, g_now.host->groups[i].start, g_now.host->groups[i].end);
    return best;
}
int count_object_effect(OBJECT_HANDLE object, LPCWSTR effect) { return group_of(object) && std::wcscmp(effect, L"グループ制御") == 0 ? 1 : 0; }
LPCSTR get_object_item_value(OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR item) {
    static std::string text;
    const FakeGroup* const g = group_of(object);
    if (!g || std::wcscmp(effect, L"グループ制御") != 0 || std::wcscmp(item, L"対象レイヤー数") != 0) return nullptr;
    text = std::to_string(g->layers);
    return text.c_str();
}
bool get_object_track_value(OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR item, double frame, double* value) {
    const FakeGroup* const g = group_of(object);
    if (!g || std::wcscmp(effect, L"グループ制御") != 0) return false;
    const GroupMove m = g->place(frame);
    for (const auto& [name, v] : {std::pair{L"X", m.x}, std::pair{L"Y", m.y}, std::pair{L"Z軸回転", m.angle}, std::pair{L"拡大率", m.scale * 100}}) {
        if (std::wcscmp(item, name) != 0) continue;
        *value = v;
        return true;
    }
    return false;
}
bool get_object_flag(OBJECT_HANDLE object, OBJECT_FLAG_TYPE type) {
    if (type != OBJECT_FLAG_TYPE::ENABLE_GROUP) return false;
    const FakeGroup* const g = group_of(object);
    return g ? g->follows : g_now.host->movers_in_group;
}
bool get_layer_enable(int layer) {
    const std::vector<int>& hidden = g_now.host->hidden_layers;
    return std::find(hidden.begin(), hidden.end(), layer) == hidden.end();
}
OBJECT_HANDLE get_group_control_object(int index) {
    const std::vector<int>& own = g_now.host->own_groups;
    return index >= 0 && index < static_cast<int>(own.size()) ? group_handle(static_cast<std::size_t>(own[static_cast<std::size_t>(index)])) : nullptr;
}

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
    if (is(L"text")) return sizeof(FILTER_ITEM_TEXT);
    if (is(L"font")) return sizeof(FILTER_ITEM_FONT);
    if (is(L"file")) return sizeof(FILTER_ITEM_FILE);
    return 0;
}

// ボタンに渡す、編集の関数。値はそのまま項目に入れる。
// 選択肢を名前で渡すか番号で渡すかは、本物で未確認なので、名前の方だけをまねる (番号はどちらでも通る作りにしてある)
const OBJECT_HANDLE kObject = reinterpret_cast<OBJECT_HANDLE>(std::uintptr_t{0x10});
const EFFECT_HANDLE kEffect = reinterpret_cast<EFFECT_HANDLE>(std::uintptr_t{0x20});
std::string to_utf8(const wchar_t* text) {
    char buffer[256] = {};
    WideCharToMultiByte(CP_UTF8, 0, text, -1, buffer, sizeof(buffer) - 1, nullptr, nullptr);
    return buffer;
}
EFFECT_HANDLE edit_find_effect(OBJECT_HANDLE object, LPCWSTR effect) {
    return object == kObject && (!effect || std::wcscmp(effect, g_now.host->table()->name) == 0) ? kEffect : nullptr;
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
    g_registered.clear();
    HOST_APP_TABLE host{};
    host.register_filter_plugin = [](FILTER_PLUGIN_TABLE* t) { g_registered.push_back(t); };
    static EDIT_HANDLE edit{};
    edit.get_edit_state = [] { return g_now.host->edit_state; };
    host.create_edit_handle = [] { return &edit; };
    register_plugin(&host);
    if (g_registered.size() != 2) {
        error = "登録された効果が 2 つではない";
        return false;
    }
    for (FILTER_PLUGIN_TABLE* t : g_registered) {
        if (!t || !t->name || !t->items || !t->func_proc_video || !t->func_create || !t->func_destroy || (t->flag & FILTER_PLUGIN_TABLE::FLAG_VIDEO) == 0) {
            error = "効果の登録がおかしい";
            return false;
        }
        Registered r;
        r.table = t;
        r.userdata = t->func_create(static_cast<std::int64_t>(effects_.size() + 1));
        for (void** p = t->items; *p; ++p) {
            const char* bytes = static_cast<const char*>(*p);
            r.placed.emplace_back(bytes, bytes + item_size(*static_cast<const Head*>(*p)));
        }
        effects_.push_back(std::move(r));
    }
    // 本体は効果を名前で見分けるので、同じ名前だと取り違える。片方だけが、自分で画像を作る
    if (std::wcscmp(g_registered[0]->name, g_registered[1]->name) == 0 || (g_registered[0]->flag & FILTER_PLUGIN_TABLE::FLAG_INPUT) == 0 ||
        (g_registered[1]->flag & FILTER_PLUGIN_TABLE::FLAG_INPUT) != 0) {
        error = "メディアオブジェクトとフィルタ効果の登録がおかしい";
        return false;
    }
    use(Effect::Media);
    use_own_data();
    return true;
}

void FakeHost::use(Effect effect) {
    now_ = static_cast<std::size_t>(effect);
    table_ = effects_[now_].table;
    userdata_ = effects_[now_].userdata;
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
    const std::vector<std::vector<char>>& placed = effects_[now_].placed;
    for (std::size_t i = 0; i < placed.size(); ++i) {
        if (!placed[i].empty()) std::memcpy(table_->items[i], placed[i].data(), placed[i].size());
    }
    use_own_data();
    hold(false, false);
    moves.clear();
    movers.clear();
    spots_read = 0;
    frame = 0;
    asked = 0;
    no_past = false;
    log.clear();
    warnings.clear();
    writes = 0;
}

void FakeHost::unload() {
    for (std::size_t i = 0; i < effects_.size(); ++i) effects_[i].table->func_destroy(static_cast<std::int64_t>(i + 1), effects_[i].userdata);
    effects_.clear();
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
    g_now.image.Reset();
    return run(with_anchor, {0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1}, 0, 0);
}

Frame FakeHost::render_on(const Picture& image, const OBJECT_IMAGE_PARAM& start) {
    set_image_data(nullptr, image.width, image.height);
    std::vector<std::uint16_t> data;
    data.reserve(image.pixels.size() * 4);
    for (const Pixel& p : image.pixels) {
        for (const float v : {p.r, p.g, p.b, p.a}) data.push_back(float_to_half(v));
    }
    if (g_now.image) context_->UpdateSubresource(g_now.image.Get(), 0, nullptr, data.data(), static_cast<UINT>(image.width) * 8, 0);
    return run(true, start, image.width, image.height);
}

Frame FakeHost::run(bool with_anchor, const OBJECT_IMAGE_PARAM& start, int width, int height) {
    Frame result;
    g_now.frame = &result;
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
    object.width = width;
    object.height = height;
    object.layer = object.effect_layer = kOwnLayer;
    object.frame_s = kOwnStart;
    object.frame_e = kOwnStart + object.frame_total - 1;
    object.handle = kObject;
    object.effect_handle = kEffect;
    for (const auto& [name, move] : moves) item<FILTER_ITEM_TRACK>(name.c_str())->value = move(frame);
    EDIT_SECTION edit{};
    edit.get_effect_track_info = past_info;
    edit.get_effect_track_value = past_value;
    edit.get_object_layer_frame = get_object_layer_frame;
    edit.find_object = find_object;
    edit.count_object_effect = count_object_effect;
    edit.get_object_item_value = get_object_item_value;
    edit.get_object_track_value = get_object_track_value;
    edit.get_object_flag = get_object_flag;
    edit.get_layer_enable = get_layer_enable;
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
    video.get_image_object = get_image_object;
    video.get_output_image_param = get_output_image_param;
    video.get_group_control_object = get_group_control_object;
    video.anchor = with_anchor ? &anchor : nullptr;
    video.userdata = userdata_;
    result.param = start;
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
    button->callback2(&edit, kObject, table_->name, name);
    return true;
}

}  // namespace stroke::host_test
