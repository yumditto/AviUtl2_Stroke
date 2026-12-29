// 仮の本体で stroke.aux2 を動かすテスト
//
//   stroke_host_test.exe [--out DIR] [--plugin FILE] [--built-in]
//     --out      描いた絵 (PNG) を書く所
//     --plugin   読み込む .aux2 (既定: この exe の隣の stroke.aux2)
//     --built-in シェーダがビルド時に作ったものでなければ失敗にする (CI の Windows 用)
//
// 終了コード: 0 = 全部 OK、1 = どれかが違う、2 = 動かせない
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstring>
#include <filesystem>
#include <limits>
#include <set>

#include "fake_host.hpp"
#include "image_io.hpp"
#include "shader_code.hpp"
#include "stroke/color.hpp"
#include "stroke_renderer.hpp"

namespace {

using namespace stroke;
using namespace stroke::host_test;
using Microsoft::WRL::ComPtr;

int g_failures = 0, g_checks = 0;

void check(bool ok, const char* fmt, ...) {
    ++g_checks;
    if (ok) return;
    ++g_failures;
    va_list args;
    va_start(args, fmt);
    std::printf("NG  ");
    std::vprintf(fmt, args);
    std::printf("\n");
    va_end(args);
}

struct Line {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0, width = 20;
    Rgb color{1, 1, 1};
};

// 画素の中を 16x16 に分けて数えた、丸いペンの線の面積の割合 (シェーダとは別の方法で出した正解)
float true_coverage(const Line& l, float px, float py, float radius) {
    int hit = 0;
    const float dx = l.x1 - l.x0, dy = l.y1 - l.y0, dd = std::max(dx * dx + dy * dy, 1e-8f);
    for (int j = 0; j < 16; ++j) {
        for (int i = 0; i < 16; ++i) {
            const float x = px + (static_cast<float>(i) + 0.5f) / 16.0f - l.x0, y = py + (static_cast<float>(j) + 0.5f) / 16.0f - l.y0;
            const float t = std::clamp((x * dx + y * dy) / dd, 0.0f, 1.0f);
            if (std::hypot(x - dx * t, y - dy * t) <= radius) ++hit;
        }
    }
    return static_cast<float>(hit) / 256.0f;
}

// 描いた絵が、オブジェクトの座標で正しい場所にあるか・形と色が合っているか・画像の外へはみ出していないか
void check_line(const char* name, const Frame& f, const Line& l) {
    const Picture& p = f.picture;
    check(f.ok, "%s: 描けていない", name);
    if (p.pixels.empty()) {
        check(false, "%s: 画像が無い", name);
        return;
    }
    const float radius = std::max(l.width, 1.0f) * 0.5f, strength = std::min(l.width, 1.0f);
    float worst = 0.0f, worst_color = 0.0f;
    double area = 0.0, expected_area = 0.0;
    for (int y = 0; y < p.height; ++y) {
        for (int x = 0; x < p.width; ++x) {
            const Pixel& c = p.at(x, y);
            const float want = true_coverage(l, f.left() + static_cast<float>(x), f.top() + static_cast<float>(y), radius) * strength;
            worst = std::max(worst, std::abs(c.a - want));
            worst_color = std::max({worst_color, std::abs(c.r - l.color.r * c.a), std::abs(c.g - l.color.g * c.a), std::abs(c.b - l.color.b * c.a)});
            area += c.a;
            expected_area += want;
        }
    }
    // 1 画素の中を直線とみなして濃さを出しているので、斜めの縁では正確な面積と少し違う
    check(worst < 0.13f, "%s: 濃さが正解と %.3f 違う画素がある", name, worst);
    check(std::abs(area - expected_area) <= expected_area * 0.02 + 0.5, "%s: 面積 %.1f (正解 %.1f)", name, area, expected_area);
    // 0.13 の差は、濃さの丸め (16 ビット浮動小数) より十分大きい。色はそれより厳しく見る
    check(worst_color < 0.004f * std::max(1.0f, l.color.r), "%s: 色が %.4f 違う画素がある", name, worst_color);
    const double full = std::hypot(l.x1 - l.x0, l.y1 - l.y0) * 2.0 * radius + 3.14159265 * radius * radius;
    check(std::abs(expected_area - full * strength) < full * strength * 0.02 + 0.5, "%s: 線が画像からはみ出している (%.1f / %.1f)", name,
          expected_area, full * strength);
}

// 両端のアンカーが、線の端の真ん中に出ているか
void check_anchors(const char* name, const Frame& f, const Line& l) {
    check(f.anchors.size() == 2, "%s: アンカーが %zu 個", name, f.anchors.size());
    if (f.anchors.size() != 2) return;
    const float x[2] = {l.x0, l.x1}, y[2] = {l.y0, l.y1};
    for (std::size_t i = 0; i < 2; ++i) {
        const float ax = f.anchor_x(f.anchors[i]), ay = f.anchor_y(f.anchors[i]);
        check(std::hypot(ax - x[i], ay - y[i]) < 0.01f, "%s: 点 %zu が (%.1f, %.1f) に出ている (線の端は (%.1f, %.1f))", name, i + 1, ax, ay, x[i],
              y[i]);
    }
}

bool same(const Picture& a, const Picture& b) {
    return a.width == b.width && a.height == b.height && !a.pixels.empty() &&
           std::memcmp(a.pixels.data(), b.pixels.data(), a.pixels.size() * sizeof(Pixel)) == 0;
}

// 灰色の画面の真ん中にオブジェクトを置いた絵。アンカーの場所に印を付ける
Image compose(const Frame& f, int width, int height) {
    Image out;
    out.width = width;
    out.height = height;
    out.rgb.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3, 0);
    const int left = static_cast<int>(std::lround(f.left())) + width / 2, top = static_cast<int>(std::lround(f.top())) + height / 2;
    const auto put = [&](int x, int y, const Pixel& c) {
        if (x < 0 || y < 0 || x >= width || y >= height) return;
        std::uint8_t* d = &out.rgb[(static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 3];
        const float v[3] = {c.r, c.g, c.b};
        for (int i = 0; i < 3; ++i) d[i] = static_cast<std::uint8_t>(std::lround(std::clamp(v[i] + 0.19f * (1.0f - std::min(c.a, 1.0f)), 0.0f, 1.0f) * 255.0f));
    };
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) put(x, y, {});
    }
    for (int y = 0; y < f.picture.height; ++y) {
        for (int x = 0; x < f.picture.width; ++x) put(left + x, top + y, f.picture.at(x, y));
    }
    for (const Anchor& a : f.anchors) {
        const int cx = static_cast<int>(std::lround(f.anchor_x(a))) + width / 2, cy = static_cast<int>(std::lround(f.anchor_y(a))) + height / 2;
        for (int i = -5; i <= 5; ++i) {
            for (const int e : {-5, 5}) {
                put(cx + i, cy + e, {1.0f, 0.55f, 0.1f, 1.0f});
                put(cx + e, cy + i, {1.0f, 0.55f, 0.1f, 1.0f});
            }
        }
    }
    return out;
}

// 本体が使っている状態の見本。プラグインが描いた後も同じ物が付いたままか
struct HostState {
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11Buffer> buffer;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11RasterizerState> raster;
    D3D11_VIEWPORT viewport{3, 4, 50, 60, 0, 1};

    bool create(ID3D11Device* device) {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = td.Height = 64;
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.SampleDesc.Count = 1;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> tex;
        const D3D11_BUFFER_DESC bd{64, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
        D3D11_BLEND_DESC blend_desc{};
        blend_desc.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE,
                                      D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_BACK;
        return SUCCEEDED(device->CreateTexture2D(&td, nullptr, &tex)) && SUCCEEDED(device->CreateRenderTargetView(tex.Get(), nullptr, &rtv)) &&
               SUCCEEDED(device->CreateBuffer(&bd, nullptr, &buffer)) && SUCCEEDED(device->CreateBlendState(&blend_desc, &blend)) &&
               SUCCEEDED(device->CreateRasterizerState(&rd, &raster));
    }
    void apply(ID3D11DeviceContext* ctx) const {
        ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
        const float factor[4] = {0.1f, 0.2f, 0.3f, 0.4f};
        ctx->OMSetBlendState(blend.Get(), factor, 0x0F0F0F0F);
        ctx->VSSetConstantBuffers(0, 1, buffer.GetAddressOf());
        ctx->PSSetConstantBuffers(0, 1, buffer.GetAddressOf());
        ctx->RSSetState(raster.Get());
        ctx->RSSetViewports(1, &viewport);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
    }
    bool still_there(ID3D11DeviceContext* ctx) const {
        ComPtr<ID3D11RenderTargetView> r;
        ComPtr<ID3D11Buffer> vs, ps;
        ComPtr<ID3D11BlendState> b;
        ComPtr<ID3D11RasterizerState> rs;
        ComPtr<ID3D11VertexShader> shader;
        float factor[4];
        UINT mask = 0, count = 1;
        D3D11_VIEWPORT vp{};
        D3D11_PRIMITIVE_TOPOLOGY topology{};
        ctx->OMGetRenderTargets(1, &r, nullptr);
        ctx->OMGetBlendState(&b, factor, &mask);
        ctx->VSGetConstantBuffers(0, 1, &vs);
        ctx->PSGetConstantBuffers(0, 1, &ps);
        ctx->VSGetShader(&shader, nullptr, nullptr);
        ctx->RSGetState(&rs);
        ctx->RSGetViewports(&count, &vp);
        ctx->IAGetPrimitiveTopology(&topology);
        return r == rtv && b == blend && vs == buffer && ps == buffer && rs == raster && !shader && mask == 0x0F0F0F0F && factor[2] == 0.3f &&
               count == 1 && std::memcmp(&vp, &viewport, sizeof(vp)) == 0 && topology == D3D11_PRIMITIVE_TOPOLOGY_LINELIST;
    }
};

bool contains(const std::vector<std::wstring>& lines, const wchar_t* text) {
    return std::any_of(lines.begin(), lines.end(), [&](const std::wstring& l) { return l.find(text) != std::wstring::npos; });
}

void check_shaders() {
    for (const render::ShaderVariant& v : render::shader_variants()) {
        ComPtr<ID3DBlob> compiled;
        std::wstring error;
        check(render::compile_shader(v, compiled, error), "シェーダ %s.%s を実行時に作れない", v.file, v.entry);
        check(render::built_shader(v) != nullptr, "シェーダ %s.%s がビルド時に入っていない", v.file, v.entry);
    }
}

}  // namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::filesystem::path out, plugin;
    bool built_in = false;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--out" && i + 1 < argc) out = argv[++i];
        else if (a == L"--plugin" && i + 1 < argc) plugin = argv[++i];
        else if (a == L"--built-in") built_in = true;
    }
    if (plugin.empty()) {
        wchar_t exe[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        plugin = std::filesystem::path(exe).parent_path() / L"stroke.aux2";
    }
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 2;

    FakeHost host;
    std::string error;
    if (!host.load(plugin.wstring(), error)) {
        std::printf("動かせません: %s\n", error.c_str());
        return 2;
    }
    const auto save = [&](const Frame& f, const wchar_t* name) {
        if (out.empty()) return;
        std::error_code ec;
        std::filesystem::create_directories(out, ec);
        std::wstring e;
        check(write_png((out / name).wstring(), compose(f, 640, 360), e), "PNG を書けない");
    };

    // --- 登録 ---
    FILTER_PLUGIN_TABLE* table = host.table();
    check(host.required_version() == 2012200, "必要な本体の版が %lu", host.required_version());
    check(std::wcscmp(table->name, L"ストローク") == 0, "名前が違う");
    check((table->flag & (FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT | FILTER_PLUGIN_TABLE::FLAG_USERDATA)) == table->flag &&
              (table->flag & FILTER_PLUGIN_TABLE::FLAG_INPUT) != 0,
          "フラグが違う");
    std::set<std::wstring> names;
    for (void** p = table->items; *p; ++p) {
        const auto* head = static_cast<const LPCWSTR*>(*p);
        if (std::wcscmp(head[0], L"group") == 0) continue;
        check(names.insert(head[1]).second, "同じ名前の項目がある");
    }
    auto* width = host.item<FILTER_ITEM_TRACK>(L"太さ");
    auto* color = host.item<FILTER_ITEM_COLOR>(L"色");
    auto* log = host.item<FILTER_ITEM_CHECK>(L"ログ出力");
    auto* placement = host.item<FILTER_ITEM_SELECT>(L"検証::合わせ方");
    auto* image_width = host.item<FILTER_ITEM_TRACK>(L"検証::画像の幅");
    auto* brightness = host.item<FILTER_ITEM_TRACK>(L"検証::明るさ");
    auto* shape = host.item<FILTER_ITEM_DATA<PathData>>(L"形1");
    if (!width || !color || !log || !placement || !image_width || !brightness || !shape) {
        std::printf("動かせません: 項目が足りません\n");
        return 2;
    }
    check(shape->size == static_cast<int>(sizeof(PathData)) && shape->size <= 16 * 1024, "形1 の大きさが %d", shape->size);

    // --- 置いた直後 ---
    PathData data = *shape->value;  // 本体がオブジェクトごとに持つ保存データの代わり
    host.set_data(L"形1", &data, sizeof(data));
    Frame f = host.render();
    check_line("置いた直後", f, {-200, 0, 200, 0, 20});
    check(f.anchors.size() == 2 && f.lines == 1, "アンカーが %zu 個、線が %d 本", f.anchors.size(), f.lines);
    check(f.picture.width % 2 == 0 && f.picture.height % 2 == 0, "画像の大きさが奇数");
    save(f, L"1_placed.png");
    check(same(f.picture, host.render().picture), "同じ値で 2 回描くと違う絵になる");

    // --- アンカーで動かす。どの合わせ方でも、点と線の端はマウスの場所にあり、もう片方の点は動かない ---
    const char* const placement_names[] = {"中心で合わせる", "座標で合わせる", "左右対称の画像"};
    for (const int way : {2, 1, 0}) {
        const char* name = placement_names[way];
        data = PathData{};
        placement->value = way;
        f = host.render();
        check_anchors(name, f, {-200, 0, 200, 0, 20});
        if (f.anchors.size() != 2) continue;
        for (int step = 1; step <= 10; ++step) {  // 1 回のドラッグの途中。毎回、画像の大きさと中心が変わる
            const float t = static_cast<float>(step) / 10.0f;
            const Line now{-200, 0, 200.0f - 80.0f * t, -110.0f * t, 20};
            host.drag(f, 1, now.x1, now.y1);
            const Frame dragged = host.render();
            check_line(name, dragged, now);
            check_anchors(name, dragged, now);
        }
        f = host.render();  // 離して、もう片方をつかみ直す
        if (f.anchors.size() == 2) host.drag(f, 0, -231.5f, 73.25f);
        check_anchors(name, host.render(), {-231.5f, 73.25f, 120, -110, 20});
    }
    check(data.points[1].x == 120.0f && data.points[1].y == -110.0f, "点 2 が保存データに書かれていない");
    check(data.points[0].x == -231.5f && data.points[0].y == 73.25f && data.selected == 0, "点 1 が保存データに書かれていない");
    const Line moved{-231.5f, 73.25f, 120, -110, 20};
    f = host.render();
    check_line("動かした後", f, moved);
    check(f.param.x == 0.0f && f.param.y == 0.0f && f.param.cx != 0.0f, "「中心で合わせる」なのに座標が動いている");
    save(f, L"2_dragged.png");
    placement->value = 1;
    f = host.render();
    check_line("座標で合わせる", f, moved);
    check(f.param.cx == 0.0f && f.param.x != 0.0f, "「座標で合わせる」なのに中心が動いている");
    placement->value = 2;
    f = host.render();
    check_line("左右対称の画像", f, moved);
    check(f.param.cx == 0.0f && f.param.x == 0.0f, "「左右対称の画像」なのに位置がずれている");
    placement->value = 0;

    // --- 保存して開き直す ---
    f = host.render();
    {
        PathData reopened;
        std::memcpy(&reopened, &data, sizeof(data));
        host.set_data(L"形1", &reopened, sizeof(reopened));
        check(same(f.picture, host.render().picture), "開き直すと違う絵になる");
        host.set_data(L"形1", &data, sizeof(data));
    }
    check(!host.render(false).picture.pixels.empty(), "アンカーが使えないとき (出力中など) に描けない");

    // --- 太さと色 ---
    width->value = 0.4;
    f = host.render();
    check_line("0.4px の線", f, {moved.x0, moved.y0, moved.x1, moved.y1, 0.4f});
    save(f, L"3_thin.png");
    width->value = 0.0;
    f = host.render();
    check(f.ok && std::all_of(f.picture.pixels.begin(), f.picture.pixels.end(), [](const Pixel& p) { return p.a == 0.0f && p.r == 0.0f; }),
          "太さ 0 で何かが描かれる");
    width->value = 120.0;
    color->value = PIXEL_RGBA::FROM_CODE(0xff8020);
    f = host.render();
    check_line("太い橙の線", f, {moved.x0, moved.y0, moved.x1, moved.y1, 120, {1.0f, 128 / 255.0f, 32 / 255.0f}});
    save(f, L"4_thick.png");
    brightness->value = 4.0;
    f = host.render();
    const Rgb hot = display_color(0xff, 0x80, 0x20, 4.0f);
    check(hot.r > 1.8f, "明るさの計算がおかしい");
    check_line("明るさ 4.0", f, {moved.x0, moved.y0, moved.x1, moved.y1, 120, hot});
    brightness->value = 1.0;
    color->value = PIXEL_RGBA::FROM_CODE(0xffffff);
    width->value = 20.0;

    // --- 点が少ない・長さ 0 ---
    const PathData good = data;
    data.points[1] = data.points[0];
    check_line("長さ 0", host.render(), {moved.x0, moved.y0, moved.x0, moved.y0, 20});
    data.count = 1;
    f = host.render();
    check_line("点が 1 個", f, {moved.x0, moved.y0, moved.x0, moved.y0, 20});
    check(f.anchors.size() == 1, "点が 1 個のときのアンカーが %zu 個", f.anchors.size());
    data.count = 0;
    f = host.render();
    check(f.ok && f.anchors.empty(), "点が 0 個のとき");

    // --- 壊れたデータ・新しい版: 初めの形で描き、警告を 1 回だけ出し、データを書き換えない ---
    const auto broken = [&](const char* name, int size, const wchar_t* reason) {
        const PathData keep = data;
        host.set_data(L"形1", &data, size);
        host.warnings.clear();
        const Frame b = host.render();
        host.render();
        check_line(name, b, {-200, 0, 200, 0, 20});
        check(b.anchors.empty(), "%s: 壊れたデータをつかめる", name);
        check(host.warnings.size() == 1 && contains(host.warnings, reason), "%s: 警告が %zu 回", name, host.warnings.size());
        check(std::memcmp(&keep, &data, sizeof(data)) == 0, "%s: データが書き換わった", name);
        data = good;
        host.set_data(L"形1", &data, sizeof(data));
        host.render();
    };
    data = good;
    data.version = 2;
    broken("新しい版", sizeof(data), L"知らない版");
    data.count = 5000;
    broken("点が多すぎる", sizeof(data), L"点の数");
    data.points[1].x = std::numeric_limits<float>::quiet_NaN();
    broken("NaN", sizeof(data), L"数ではない");
    broken("短いデータ", 100, L"大きさ");
    broken("空のデータ", 0, L"大きさ");

    // --- 大きな画像 ---
    data.points[0] = {-200, 0, 0};
    data.points[1] = {200, 0, 0};
    image_width->value = render::kMaxTextureSize;
    f = host.render();
    check(f.ok && f.picture.width == render::kMaxTextureSize, "幅 16384 の画像に描けない");
    check(f.picture.pixels.empty() || f.picture.at(render::kMaxTextureSize / 2, f.picture.height / 2).a == 1.0f, "幅 16384 の画像の真ん中に線が無い");
    // 頼んだ大きさより小さい画像が来ても、線の場所は変わらない
    image_width->value = 20000;
    f = host.render();
    check(f.picture.width == render::kMaxTextureSize, "幅 20000 を頼んだ画像の幅が %d", f.picture.width);
    check_line("幅 20000", f, {-200, 0, 200, 0, 20});
    image_width->value = 0;
    host.fail_image = true;
    host.warnings.clear();
    f = host.render();
    check(!f.ok && host.warnings.size() == 1, "本体が画像を作れないとき、失敗と警告にならない (結果 %d、警告 %zu 回)", f.ok, host.warnings.size());
    host.fail_image = false;
    data.points[0].x = -20000;
    data.points[1].x = 20000;
    host.warnings.clear();
    f = host.render();
    check(f.ok && f.picture.width == 8192 && contains(host.warnings, L"線が長すぎる"), "長すぎる線を切れていない (幅 %d)", f.picture.width);
    data = good;
    check(host.render().ok, "元に戻しても描けない");

    // --- ログ ---
    check(host.log.size() == 1, "ログ出力がオフなのに %zu 行出た", host.log.size());
    log->value = true;
    host.log.clear();
    f = host.render();
    host.render();
    check(host.log.size() == 1, "同じ描画のログが %zu 行出た", host.log.size());
    if (!f.anchors.empty()) {
        host.drag(f, 0, 1, 2);
        host.drag(f, 0, 3, 4);
        check(host.log.size() == 2, "1 回のドラッグでログが %zu 行になった", host.log.size());
    }
    if (built_in) {
        check(contains(host.log, L"実行時0個"), "シェーダが実行時にコンパイルされている (shaders.cmake への足し忘れ)");
        check_shaders();
    }

    // --- 本体の D3D11 の状態 ---
    HostState state;
    if (state.create(host.device())) {
        state.apply(host.context());
        host.render(false);
        check(state.still_there(host.context()), "描いた後に、本体の D3D11 の状態が変わっている");
        host.context()->ClearState();
        check(!state.still_there(host.context()), "状態の比べ方がおかしい");
    } else {
        check(false, "状態の見本を作れない");
    }

    // --- 時間 (CPU で描く WARP なので、実機の重さではない) ---
    log->value = false;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 50; ++i) host.render();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 50.0;

    for (const std::wstring& l : host.log) {
        char utf8[4096] = {};
        WideCharToMultiByte(CP_UTF8, 0, l.c_str(), -1, utf8, sizeof(utf8), nullptr, nullptr);
        std::printf("log %s\n", utf8);
    }
    host.unload();
    std::printf("%d 個の確認のうち %d 個が NG (1 回の描画と読み戻し %.2f ms、WARP)\n", g_checks, g_failures, ms);
    return g_failures ? 1 : 0;
}
