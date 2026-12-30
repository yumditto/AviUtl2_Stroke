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
#include "mesh_probe.hpp"
#include "stroke/color.hpp"
#include "stroke/shapes.hpp"
#include "stroke/stroke_mesh.hpp"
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
    Rgb color{1, 1, 1};  // 本体の画像の値 (sRGB)
};

// 描いた絵の、縁の粗さの許し方。点の数で決まる (WARP は 8 点。手元の Wine は 4 点までしか使えない)
int g_samples = 8;
float edge_slack(bool best = false) { return (g_samples >= 8 ? 0.25f : 0.38f) * (best ? 0.5f : 1.0f); }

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
void check_line(const char* name, const Frame& f, const Line& l, bool best = false) {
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
    check(worst < edge_slack(best), "%s: 濃さが正解と %.3f 違う画素がある", name, worst);
    check(std::abs(area - expected_area) <= expected_area * 0.01 + 0.5, "%s: 面積 %.1f (正解 %.1f)", name, area, expected_area);
    check(worst_color < 0.004f, "%s: 色が %.4f 違う画素がある", name, worst_color);
    const double full = std::hypot(l.x1 - l.x0, l.y1 - l.y0) * 2.0 * radius + 3.14159265 * radius * radius;
    check(std::abs(expected_area - full * strength) < full * strength * 0.02 + 0.5, "%s: 線が画像からはみ出している (%.1f / %.1f)", name,
          expected_area, full * strength);
}

// core の計算 (単体テストで正解の形と比べてある) から作った形と比べる。1 画素を (1 / step)² に分けて数える。
// 正解は部品の形から数える (1px より細い所は薄い)。opacity = 不透明度
void check_mesh(const char* name, const Frame& f, const Path& path, const StrokeStyle& style, float step, float opacity = 1.0f, bool best = false) {
    const Picture& p = f.picture;
    check(f.ok && !p.pixels.empty(), "%s: 描けていない", name);
    if (p.pixels.empty()) return;
    const StrokeMesh mesh = build_mesh(flatten(path, 0.02, style.width * 0.5), style, 0.02);
    test::Grid g;
    g.step = step;
    g.left = f.left();
    g.top = f.top();
    const int n = static_cast<int>(std::lround(1.0f / step));
    g.width = p.width * n;
    g.height = p.height * n;
    test::cover_into(g, mesh, style);
    float worst = 0.0f;
    double area = 0.0, want_area = 0.0;
    int bad_x = 0, bad_y = 0;
    for (int y = 0; y < p.height; ++y) {
        for (int x = 0; x < p.width; ++x) {
            float sum = 0;
            for (int j = 0; j < n; ++j) {
                for (int i = 0; i < n; ++i) sum += g.level(x * n + i, y * n + j);
            }
            const float want = sum / static_cast<float>(n * n) * opacity, d = std::abs(p.at(x, y).a - want);
            area += p.at(x, y).a;
            want_area += want;
            if (d <= worst) continue;
            worst = d;
            bad_x = x;
            bad_y = y;
        }
    }
    const float slack = edge_slack(best) + step * 0.6f;
    check(worst < slack, "%s: 濃さが正解と %.3f 違う画素がある (%.0f, %.0f)", name, worst, f.left() + static_cast<float>(bad_x), f.top() + static_cast<float>(bad_y));
    check(std::abs(area - want_area) <= want_area * 0.01 + 1.0, "%s: 面積 %.1f (正解 %.1f)", name, area, want_area);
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

void print_utf8(const char* head, const std::wstring& line) {
    char utf8[4096] = {};
    WideCharToMultiByte(CP_UTF8, 0, line.c_str(), -1, utf8, sizeof(utf8), nullptr, nullptr);
    std::printf("%s %s\n", head, utf8);
}

void check_shaders() {
    for (const render::ShaderVariant& v : render::shader_variants()) {
        ComPtr<ID3DBlob> compiled;
        std::wstring error;
        check(render::compile_shader(v, compiled, error), "シェーダ %s.%s を実行時に作れない", v.file, v.entry);
        check(render::built_shader(v) != nullptr, "シェーダ %s.%s がビルド時に入っていない", v.file, v.entry);
    }
}

// 描画の部品 (stroke_render) を直接使って描いた絵
Frame render_direct(FakeHost& host, render::Renderer& renderer, const StrokeMesh& mesh, render::DrawParams params, render::DrawReport& report) {
    Frame f;
    const Canvas canvas = fit_canvas(mesh.bounds, 1.0f, 16384);
    int width = canvas.width, height = canvas.height;
    float left = static_cast<float>(canvas.left), top = static_cast<float>(canvas.top);
    if (!params.copies.empty()) {  // コピーがはみ出さない大きさ
        width = 1920;
        height = 1080;
        left = -960;
        top = -540;
    }
    D3D11_TEXTURE2D_DESC d{};
    d.Width = static_cast<UINT>(width);
    d.Height = static_cast<UINT>(height);
    d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> image;
    if (FAILED(host.device()->CreateTexture2D(&d, nullptr, &image))) return f;
    params.mesh = &mesh;
    params.origin_x = -left;
    params.origin_y = -top;
    std::wstring error;
    f.ok = renderer.draw(image.Get(), params, report, error);
    f.picture = read_back(host.device(), host.context(), image.Get());
    f.param.cx = -(left + static_cast<float>(width) * 0.5f);
    f.param.cy = -(top + static_cast<float>(height) * 0.5f);
    return f;
}

PathPoint pt(float x, float y, float ix = 0, float iy = 0, float ox = 0, float oy = 0, float w = 1) {
    PathPoint p;
    p.x = x;
    p.y = y;
    p.ix = ix;
    p.iy = iy;
    p.ox = ox;
    p.oy = oy;
    p.width = w;
    return p;
}

void set_points(PathData& data, std::initializer_list<PathPoint> points, bool closed = false) {
    data = PathData{};
    data.count = 0;
    data.flags = closed ? 1 : 0;
    for (const PathPoint& p : points) data.points[data.count++] = p;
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
        if (std::wcscmp(head[0], L"hiderule") == 0) {  // 隠す項目と条件の項目の名前が、どちらもあるか
            check(names.count(head[1]) == 1 && names.count(head[2]) == 1, "隠す条件の項目の名前が違う");
            continue;
        }
        check(names.insert(head[1]).second, "同じ名前の項目がある");
    }
    auto* source = host.item<FILTER_ITEM_SELECT>(L"種類");
    auto* shape = host.item<FILTER_ITEM_SELECT>(L"図形");
    auto* shape_width = host.item<FILTER_ITEM_TRACK>(L"幅");
    auto* shape_height = host.item<FILTER_ITEM_TRACK>(L"高さ");
    auto* sides = host.item<FILTER_ITEM_TRACK>(L"角の数");
    auto* corner = host.item<FILTER_ITEM_TRACK>(L"丸み");
    auto* sweep = host.item<FILTER_ITEM_TRACK>(L"角度");
    auto* width = host.item<FILTER_ITEM_TRACK>(L"太さ");
    auto* start_cap = host.item<FILTER_ITEM_SELECT>(L"始点の端");
    auto* end_cap = host.item<FILTER_ITEM_SELECT>(L"終点の端");
    auto* join = host.item<FILTER_ITEM_SELECT>(L"角");
    auto* miter_limit = host.item<FILTER_ITEM_TRACK>(L"角の限界");
    auto* opacity = host.item<FILTER_ITEM_TRACK>(L"不透明度");
    auto* color = host.item<FILTER_ITEM_COLOR>(L"色");
    auto* quality = host.item<FILTER_ITEM_SELECT>(L"品質");
    auto* log = host.item<FILTER_ITEM_CHECK>(L"ログ出力");
    auto* saved = host.item<FILTER_ITEM_DATA<PathData>>(L"形1");
    if (!source || !shape || !shape_width || !shape_height || !sides || !corner || !sweep || !width || !start_cap || !end_cap || !join ||
        !miter_limit || !opacity || !color || !quality || !log || !saved) {
        std::printf("動かせません: 項目が足りません\n");
        return 2;
    }
    check(saved->size == static_cast<int>(sizeof(PathData)) && saved->size <= 16 * 1024, "形1 の大きさが %d", saved->size);

    // 今の設定で描くはずの形
    const auto style_now = [&] {
        StrokeStyle s;
        s.width = static_cast<float>(width->value);
        s.start = static_cast<Cap>(start_cap->value);
        s.end = static_cast<Cap>(end_cap->value);
        s.join = static_cast<Join>(join->value);
        s.miter_limit = static_cast<float>(miter_limit->value);
        return s;
    };
    const auto shape_now = [&] {
        ShapeParams s;
        s.kind = static_cast<ShapeKind>(shape->value);
        s.width = static_cast<float>(shape_width->value);
        s.height = static_cast<float>(shape_height->value);
        s.sides = static_cast<int>(sides->value);
        s.corner = static_cast<float>(corner->value);
        s.sweep_angle = static_cast<float>(sweep->value);
        return Path{make_shape(s)};
    };

    // --- 置いた直後 ---
    PathData data = *saved->value;  // 本体がオブジェクトごとに持つ保存データの代わり
    host.set_data(L"形1", &data, sizeof(data));
    log->value = true;
    host.render();
    for (const int n : {8, 4, 1}) {
        if (contains(host.log, (L"MSAA=" + std::to_wstring(n) + L"倍").c_str())) g_samples = n;
    }
    log->value = false;
    host.log.clear();
    for (const std::wstring& w : host.warnings) print_utf8("warn", w);
    Frame f = host.render();
    if (!f.ok) {
        std::printf("動かせません: 線を描けません\n");
        return 2;
    }
    check_mesh("置いた直後", f, to_path(PathData{}), StrokeStyle{}, 0.25f);
    check_anchors("置いた直後", f, {-200, 60, 200, -60, 20});
    check(f.anchors.size() == 2 && f.lines == 1, "アンカーが %zu 個、線が %d 本", f.anchors.size(), f.lines);
    check(f.picture.width % 2 == 0 && f.picture.height % 2 == 0, "画像の大きさが奇数");
    save(f, L"01_placed.png");
    check(same(f.picture, host.render().picture), "同じ値で 2 回描くと違う絵になる");

    // --- アンカーで動かす。点と線の端はマウスの場所にあり、もう片方の点は動かない ---
    set_points(data, {pt(-200, 0), pt(200, 0)});
    f = host.render();
    check_line("動かす前", f, {-200, 0, 200, 0, 20});
    check_anchors("動かす前", f, {-200, 0, 200, 0, 20});
    for (int step = 1; step <= 10 && f.anchors.size() == 2; ++step) {  // 1 回のドラッグの途中。毎回、画像の大きさと中心が変わる
        const float t = static_cast<float>(step) / 10.0f;
        const Line now{-200, 0, 200.0f - 80.0f * t, -110.0f * t, 20};
        host.drag(f, 1, now.x1, now.y1);
        const Frame dragged = host.render();
        check_line("ドラッグの途中", dragged, now);
        check_anchors("ドラッグの途中", dragged, now);
    }
    f = host.render();  // 離して、もう片方をつかみ直す
    if (f.anchors.size() == 2) host.drag(f, 0, -231.5f, 73.25f);
    check(data.points[1].x == 120.0f && data.points[1].y == -110.0f, "点 2 が保存データに書かれていない");
    check(data.points[0].x == -231.5f && data.points[0].y == 73.25f && data.selected == 0, "点 1 が保存データに書かれていない");
    const Line moved{-231.5f, 73.25f, 120, -110, 20};
    f = host.render();
    check_line("動かした後", f, moved);
    check_anchors("動かした後", f, moved);
    check(f.param.x == 0.0f && f.param.y == 0.0f && f.param.cx != 0.0f, "座標が動いている");

    // --- 保存して開き直す ---
    {
        PathData reopened;
        std::memcpy(&reopened, &data, sizeof(data));
        host.set_data(L"形1", &reopened, sizeof(reopened));
        check(same(f.picture, host.render().picture), "開き直すと違う絵になる");
        host.set_data(L"形1", &data, sizeof(data));
    }
    check(!host.render(false).picture.pixels.empty(), "アンカーが使えないとき (出力中など) に描けない");

    // --- 太さ・色・不透明度 ---
    width->value = 0.0;
    f = host.render();
    check(f.ok && std::all_of(f.picture.pixels.begin(), f.picture.pixels.end(), [](const Pixel& p) { return p.a == 0.0f && p.r == 0.0f; }),
          "太さ 0 で何かが描かれる");
    width->value = 120.0;
    color->value = PIXEL_RGBA::FROM_CODE(0xff8020);
    check_line("太い橙の線", host.render(), {moved.x0, moved.y0, moved.x1, moved.y1, 120, {1.0f, 128 / 255.0f, 32 / 255.0f}});
    color->value = PIXEL_RGBA::FROM_CODE(0xffffff);
    width->value = 20.0;

    // --- 細い線: 0.5px の斜め線。少しずつ動かしても、濃さの合計が変わらない (ちらつかない) ---
    width->value = 0.5;
    const auto thin = [&](bool best, float& slack) {
        quality->value = best ? 2 : 1;
        double lo = 1e9, hi = 0, total = 0;
        int columns = 0;
        for (int step = 0; step < 16; ++step) {
            const float t = static_cast<float>(step) / 16.0f;
            set_points(data, {pt(-150 + t, -40 + t * 0.7f), pt(150 + t, 40 + t * 0.7f)});
            const Frame g = host.render();
            // 線の途中の、縦の列の濃さの合計
            for (int x = g.picture.width / 2 - 30; x < g.picture.width / 2 + 30; ++x) {
                double sum = 0;
                for (int y = 0; y < g.picture.height; ++y) sum += g.picture.at(x, y).a;
                lo = std::min(lo, sum);
                hi = std::max(hi, sum);
                total += sum;
                ++columns;
            }
            if (step == 0) save(g, best ? L"02_thin_best.png" : L"02_thin_preview.png");
        }
        const double mean = total / columns;
        slack = static_cast<float>(std::max(hi - mean, mean - lo) / mean);
        const double want = 0.5 * std::hypot(300.0, 80.0) / 300.0;
        check(std::abs(mean - want) < 0.005, "0.5px の線の濃さが %.3f (正解 %.3f)", mean, want);
    };
    float ripple_preview = 0, ripple_best = 0;
    thin(false, ripple_preview);
    thin(true, ripple_best);
    check(ripple_preview < (g_samples >= 8 ? 0.13f : 0.3f), "0.5px の線の濃さが %.0f%% 揺れる (プレビュー)", ripple_preview * 100);
    check(ripple_best < (g_samples >= 8 ? 0.05f : 0.13f), "0.5px の線の濃さが %.0f%% 揺れる (最高)", ripple_best * 100);
    std::printf("0.5px の斜めの線の濃さの揺れ: プレビュー %.1f%%、最高 %.1f%% (1 画素 %d 点)\n", ripple_preview * 100, ripple_best * 100, g_samples);
    quality->value = 0;

    // --- 見た目の場面 (docs/PROJECT.md 7.1 の「形」) ---
    // 太さが 0 → 200px に変わる S 字
    width->value = 200;
    set_points(data, {pt(-190, 50, 0, 0, 160, -330, 0), pt(190, -10, -160, 330, 0, 0, 1)});
    f = host.render();
    save(f, L"03_s_curve.png");
    check_mesh("S 字", f, to_path(data), style_now(), 0.5f);

    // 10 度の鋭い角 × 角 3 種
    width->value = 24;
    const float a10 = 10.0f * 3.14159265f / 180.0f;
    set_points(data, {pt(-200, -20), pt(100, -20), pt(100 - 300 * std::cos(a10), -20 + 300 * std::sin(a10))});
    start_cap->value = end_cap->value = static_cast<int>(Cap::Butt);
    const wchar_t* const corner_files[] = {L"04_corner_miter.png", L"04_corner_round.png", L"04_corner_bevel.png"};
    miter_limit->value = 20;
    for (int i = 0; i < 3; ++i) {
        join->value = i;
        f = host.render();
        save(f, corner_files[i]);
        check_mesh("鋭い角", f, to_path(data), style_now(), 0.25f);
    }
    miter_limit->value = 4;
    join->value = static_cast<int>(Join::Miter);
    f = host.render();
    save(f, L"04_corner_limit.png");
    check_mesh("角の限界", f, to_path(data), style_now(), 0.25f);
    join->value = static_cast<int>(Join::Round);
    start_cap->value = end_cap->value = static_cast<int>(Cap::Round);

    // 半透明の 8 の字: 交差しても濃くならない
    source->value = 1;
    shape->value = static_cast<int>(ShapeKind::Infinity);
    shape_width->value = 460;
    shape_height->value = 220;
    width->value = 50;
    opacity->value = 50;
    f = host.render();
    save(f, L"05_eight.png");
    check_mesh("半透明の 8 の字", f, shape_now(), style_now(), 0.25f, 0.5f);
    check(std::all_of(f.picture.pixels.begin(), f.picture.pixels.end(), [](const Pixel& p) { return p.a <= 0.501f; }), "交差した所が濃い");
    check(f.anchors.empty() && f.lines == 0, "図形なのにアンカーが出る");
    opacity->value = 100;

    // 円のつなぎ目: 切り落としの端・ベベルの角でも、切れ目が出ない
    shape->value = static_cast<int>(ShapeKind::Circle);
    shape_width->value = shape_height->value = 260;
    width->value = 40;
    start_cap->value = end_cap->value = static_cast<int>(Cap::Butt);
    join->value = static_cast<int>(Join::Bevel);
    f = host.render();
    save(f, L"06_circle.png");
    check_mesh("円", f, shape_now(), style_now(), 0.25f);

    // 曲がりの半径より太い線
    source->value = 0;
    start_cap->value = end_cap->value = static_cast<int>(Cap::Round);
    join->value = static_cast<int>(Join::Round);
    width->value = 110;
    set_points(data, {pt(-120, 90, 0, 0, 60, -300), pt(120, 90, -60, -300)});
    f = host.render();
    save(f, L"07_tight.png");
    check_mesh("曲がりの半径より太い線", f, to_path(data), style_now(), 0.5f);

    // 端の 3 種
    width->value = 60;
    set_points(data, {pt(-150, 30, 0, 0, 80, -90), pt(150, -20, -80, 90)});
    for (int i = 0; i < 3; ++i) {
        start_cap->value = i;
        end_cap->value = (i + 1) % 3;
        f = host.render();
        if (i == 1) save(f, L"08_caps.png");
        check_mesh("端", f, to_path(data), style_now(), 0.25f);
    }
    start_cap->value = end_cap->value = 0;

    // 図形の全部
    source->value = 1;
    width->value = 22;
    shape_width->value = 300;
    shape_height->value = 220;
    const wchar_t* const shape_files[] = {L"10_line.png",    L"11_circle.png", L"12_arc.png",   L"13_rect.png",    L"14_polygon.png",
                                          L"15_star.png",    L"16_heart.png",  L"17_wave.png",  L"18_infinity.png"};
    for (int i = 0; i < kShapeKindCount; ++i) {
        shape->value = i;
        corner->value = i == static_cast<int>(ShapeKind::Rectangle) ? 40 : 0;
        f = host.render();
        save(f, shape_files[i]);
        check_mesh("図形", f, shape_now(), style_now(), 0.25f);
    }
    corner->value = 0;

    // --- 品質: プレビューと最高で、形・位置・色が同じ。自動は、ファイル出力中だけ最高になる ---
    shape->value = static_cast<int>(ShapeKind::Star);
    join->value = static_cast<int>(Join::Miter);
    color->value = PIXEL_RGBA::FROM_CODE(0x3080ff);
    quality->value = 1;
    const Frame preview = host.render();
    save(preview, L"20_star_preview.png");
    quality->value = 2;
    const Frame best = host.render();
    save(best, L"20_star_best.png");
    check_mesh("最高", best, shape_now(), style_now(), 0.125f, 1.0f, true);
    check(preview.picture.width == best.picture.width && preview.picture.height == best.picture.height && preview.left() == best.left() &&
              preview.top() == best.top(),
          "品質で画像の大きさか場所が変わる");
    {
        float worst = 0, solid = 0;
        double sum_preview = 0, sum_best = 0;
        for (std::size_t i = 0; i < std::min(preview.picture.pixels.size(), best.picture.pixels.size()); ++i) {
            const Pixel &p = preview.picture.pixels[i], &q = best.picture.pixels[i];
            worst = std::max(worst, std::abs(p.a - q.a));
            sum_preview += p.a;
            sum_best += q.a;
            if (p.a == 1.0f && q.a == 1.0f) solid = std::max({solid, std::abs(p.r - q.r), std::abs(p.g - q.g), std::abs(p.b - q.b)});
        }
        check(worst < edge_slack() * 1.5f && std::abs(sum_preview - sum_best) < sum_best * 0.005, "品質で形が変わる (%.3f、面積 %.0f と %.0f)", worst,
              sum_preview, sum_best);
        check(solid < 0.002f, "品質で色が変わる (%.4f)", solid);
    }
    quality->value = 0;
    check(same(host.render().picture, preview.picture), "編集中の「自動」がプレビューと違う");
    host.edit_state = EDIT_HANDLE::EDIT_STATE_SAVE;
    check(same(host.render().picture, best.picture), "出力中の「自動」が最高と違う");
    host.edit_state = EDIT_HANDLE::EDIT_STATE_PLAY;
    check(same(host.render().picture, preview.picture), "再生中の「自動」がプレビューと違う");
    host.edit_state = EDIT_HANDLE::EDIT_STATE_EDIT;
    color->value = PIXEL_RGBA::FROM_CODE(0xffffff);
    join->value = static_cast<int>(Join::Round);

    // --- どの順番で描いても、同じ値なら同じ絵 (折れ線の作り置きが、前の値に引きずられない) ---
    shape->value = static_cast<int>(ShapeKind::Heart);
    width->value = 30;
    const Frame before = host.render();
    width->value = 700;
    host.render();
    shape->value = static_cast<int>(ShapeKind::Wave);
    host.render();
    source->value = 0;
    host.render();
    source->value = 1;
    shape->value = static_cast<int>(ShapeKind::Heart);
    width->value = 30;
    check(same(before.picture, host.render().picture), "途中でほかの値を描くと、絵が変わる");
    source->value = 0;
    width->value = 20;

    // --- 描画の部品だけのテスト: タイルのつなぎ目・コピー ---
    {
        render::Renderer renderer;
        render::DrawReport report;
        StrokeStyle style;
        style.width = 37;
        const Path eight{make_shape({ShapeKind::Infinity, 700, 420})};
        for (const int scale : {1, 2}) {
            const StrokeMesh mesh = build_mesh(flatten(eight, 0.05, 32), style, 0.05);
            render::DrawParams params;
            params.style = style;
            params.scale = scale;
            renderer.max_tile = 2048;
            const Frame whole = render_direct(host, renderer, mesh, params, report);
            check(whole.ok && report.tiles == 1, "タイル 1 枚で描けない (%d 枚)", report.tiles);
            renderer.reset();
            renderer.max_tile = 128;
            const Frame split = render_direct(host, renderer, mesh, params, report);
            check(report.tiles > 20 && report.drawn_tiles < report.tiles, "タイルが %d 枚 (描いたのは %d 枚)", report.tiles, report.drawn_tiles);
            int differ = 0;
            for (std::size_t i = 0; i < std::min(whole.picture.pixels.size(), split.picture.pixels.size()); ++i) {
                if (std::abs(whole.picture.pixels[i].a - split.picture.pixels[i].a) > 0.26f / static_cast<float>(scale * scale)) ++differ;
            }
            check(differ == 0 && !whole.picture.pixels.empty(), "タイルに分けると %d 画素が違う (%d 倍)", differ, scale);
            renderer.reset();
        }
        renderer.max_tile = 2048;
        // 半透明のコピーを少しずつずらして重ねる。重なった枚数だけ濃くなり、1 つのコピーの中では濃くならない
        const StrokeMesh ring = build_mesh(flatten({make_shape({ShapeKind::Infinity, 300, 200})}, 0.1, 32), style, 0.1);
        std::vector<render::Copy> copies(3);
        copies[1].move[0] = 40;
        copies[2].move[0] = 80;
        for (render::Copy& c : copies) c.opacity = 0.5f;
        render::DrawParams params;
        params.style = style;
        params.copies = copies;
        const Frame stacked = render_direct(host, renderer, ring, params, report);
        save(stacked, L"21_copies.png");
        std::set<int> levels;
        for (int y = 1; y + 1 < stacked.picture.height; ++y) {
            for (int x = 1; x + 1 < stacked.picture.width; ++x) {
                const float a = stacked.picture.at(x, y).a;
                if (a > 0 && a == stacked.picture.at(x - 1, y).a && a == stacked.picture.at(x + 1, y).a && a == stacked.picture.at(x, y - 1).a &&
                    a == stacked.picture.at(x, y + 1).a) {
                    levels.insert(static_cast<int>(std::lround(a * 1000)));
                }
            }
        }
        check(levels == std::set<int>({500, 750, 875}), "コピーの重なりの濃さが %zu 種類", levels.size());

        // 重さの目安。WARP なので、実機の重さではない
        std::vector<render::Copy> many(200);
        for (std::size_t i = 0; i < many.size(); ++i) {
            const float a = static_cast<float>(i) * 0.0314159f;
            many[i].turn[0] = many[i].turn[3] = std::cos(a);
            many[i].turn[1] = -std::sin(a);
            many[i].turn[2] = std::sin(a);
            many[i].opacity = 0.1f;
        }
        StrokeStyle fine = style;
        fine.width = 8;
        const StrokeMesh thin_ring = build_mesh(flatten({make_shape({ShapeKind::Infinity, 900, 400})}, 0.1, 4), fine, 0.1);
        params.style = fine;
        params.copies = many;
        params.measure = true;
        const Frame fan = render_direct(host, renderer, thin_ring, params, report);
        save(fan, L"22_200_copies.png");
        check(fan.ok, "200 コピーを描けない");
        std::printf("200 コピー (部品 %zu 個ずつ、1920x1080): GPU %.1f ms\n", thin_ring.pieces.size(), report.gpu_ms);
    }

    // --- 点が少ない・長さ 0 ---
    set_points(data, {pt(moved.x0, moved.y0), pt(moved.x1, moved.y1)});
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
        check_mesh(name, b, to_path(PathData{}), StrokeStyle{}, 0.25f);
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
    data.points[0].x = -5000;
    data.points[1].x = 5000;
    data.points[0].y = data.points[1].y = 0;
    host.warnings.clear();
    f = host.render();
    check(f.ok && f.picture.width == 10022 && host.warnings.empty(), "長さ 10000 の線の幅が %d", f.picture.width);
    check_line("長さ 10000", f, {-5000, 0, 5000, 0, 20});
    data.points[0].x = -20000;
    data.points[1].x = 20000;
    f = host.render();
    check(f.ok && f.picture.width == 16384 && contains(host.warnings, L"線が大きすぎる"), "長すぎる線を切れていない (幅 %d)", f.picture.width);
    host.fail_image = true;
    host.warnings.clear();
    f = host.render();
    check(!f.ok && host.warnings.size() == 1, "本体が画像を作れないとき、失敗と警告にならない (結果 %d、警告 %zu 回)", f.ok, host.warnings.size());
    host.fail_image = false;
    data = good;
    check(host.render().ok, "元に戻しても描けない");

    // --- ログ ---
    check(host.log.empty(), "ログ出力がオフなのに %zu 行出た", host.log.size());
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

    for (const std::wstring& l : host.log) print_utf8("log", l);
    host.unload();
    std::printf("%d 個の確認のうち %d 個が NG (1 回の描画と読み戻し %.2f ms、WARP)\n", g_checks, g_failures, ms);
    return g_failures ? 1 : 0;
}
