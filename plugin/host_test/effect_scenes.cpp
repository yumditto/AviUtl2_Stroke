// S5 の場面: フィルタ効果「輪郭ストローク」 (docs/s5-sources.md)
#include <functional>
#include <set>

#include "panel.hpp"

namespace stroke::host_test {

namespace {

enum Compose { kAlone = 0, kOver = 1, kUnder = 2, kInside = 3 };

constexpr float kSameColor = 0.004f;

// 本体の画像 (半精度の小数) に、誤差なしで入る値にそろえる
Pixel exact(float r, float g, float b, float a) {
    const auto v = [](float x) { return std::round(x * 2048.0f) / 2048.0f; };
    return {v(r), v(g), v(b), v(a)};
}

// 画素の中を 8x8 に分けて数えた、形 (inside が 0 以上なら中) の画像。原点は画像の真ん中
Picture paint(int width, int height, const Pixel& color, const std::function<bool(float, float)>& inside) {
    Picture p;
    p.width = width;
    p.height = height;
    p.pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            int hit = 0;
            for (int j = 0; j < 8; ++j) {
                for (int i = 0; i < 8; ++i) {
                    const float px = static_cast<float>(x) + (static_cast<float>(i) + 0.5f) / 8 - static_cast<float>(width) * 0.5f;
                    const float py = static_cast<float>(y) + (static_cast<float>(j) + 0.5f) / 8 - static_cast<float>(height) * 0.5f;
                    if (inside(px, py)) ++hit;
                }
            }
            const float a = static_cast<float>(hit) / 64.0f * color.a;
            p.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)] = exact(color.r * a, color.g * a, color.b * a, a);
        }
    }
    return p;
}

Picture disc(int width, int height, float radius, const Pixel& color = {0.2f, 0.4f, 0.8f, 1}) {
    return paint(width, height, color, [=](float x, float y) { return std::hypot(x, y) <= radius; });
}

// 標準のテキストの代わり。Windows の文字の描き方 (縁は 256 段階でなめらか) で描く
Picture written(const wchar_t* text, int size, const Pixel& color, int extra = 12) {
    Picture p;
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return p;
    const wchar_t* font_name = L"Yu Gothic UI";
    HFONT font = nullptr;
    for (const wchar_t* name : {L"Yu Gothic UI", L"Noto Sans CJK JP", L"Meiryo UI", L"MS Gothic"}) {
        font = CreateFontW(-size, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, name);
        SelectObject(dc, font);
        wchar_t got[LF_FACESIZE] = {};
        GetTextFaceW(dc, LF_FACESIZE, got);
        font_name = name;
        if (std::wcscmp(got, name) == 0) break;
        SelectObject(dc, GetStockObject(SYSTEM_FONT));
        DeleteObject(font);
        font = nullptr;
    }
    if (!font) {
        font = CreateFontW(-size, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, font_name);
        SelectObject(dc, font);
    }
    SIZE extent{};
    const int length = static_cast<int>(std::wcslen(text));
    GetTextExtentPoint32W(dc, text, length, &extent);
    p.width = extent.cx + extra * 2;
    p.height = extent.cy + extra * 2;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = p.width;
    info.bmiHeader.biHeight = -p.height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bitmap && bits) {
        HGDIOBJ before = SelectObject(dc, bitmap);
        SetTextColor(dc, RGB(255, 255, 255));
        SetBkMode(dc, TRANSPARENT);
        TextOutW(dc, extra, extra, text, length);
        GdiFlush();
        const auto* v = static_cast<const std::uint8_t*>(bits);
        const std::size_t count = static_cast<std::size_t>(p.width) * static_cast<std::size_t>(p.height);
        p.pixels.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            const float a = static_cast<float>(v[i * 4 + 1]) / 255.0f * color.a;
            p.pixels.push_back(exact(color.r * a, color.g * a, color.b * a, a));
        }
        SelectObject(dc, before);
        DeleteObject(bitmap);
    }
    DeleteDC(dc);
    DeleteObject(font);
    return p;
}

// 元の画像を、描いた後の画像と同じ見方で比べるためのもの
Frame as_frame(const Picture& picture, float cx = 0, float cy = 0) {
    Frame f;
    f.ok = true;
    f.picture = picture;
    f.param.cx = cx;
    f.param.cy = cy;
    return f;
}

// 決まった式で重ねた絵と比べる。line = 「線だけ」で描いた絵。
// 画像の縁の画素で、まわりの線の濃さが違う所は、線がどちら側を覆うかで式が変わるので、ここでは見ない (edge_mix_scene() が正解の形と比べる)
void check_mix(const char* name, const Frame& out, const Frame& line, const Frame& image, int mode) {
    const auto at = [](const Frame& f, float x, float y) {
        const int px = static_cast<int>(std::lround(x - f.left())), py = static_cast<int>(std::lround(y - f.top()));
        return px < 0 || py < 0 || px >= f.picture.width || py >= f.picture.height ? Pixel{} : f.picture.at(px, py);
    };
    float worst = 0, bad_x = 0, bad_y = 0;
    int untouched = 0, moved = 0;
    for (int y = 0; y < out.picture.height; ++y) {
        for (int x = 0; x < out.picture.width; ++x) {
            const float px = out.left() + static_cast<float>(x), py = out.top() + static_cast<float>(y);
            const Pixel o = out.picture.at(x, y), l = at(line, px, py), i = at(image, px, py);
            bool even = i.a <= 0 || i.a >= 1;
            if (!even) {
                even = true;
                for (int k = 0; k < 9; ++k) even = even && at(line, px + static_cast<float>(k % 3 - 1), py + static_cast<float>(k / 3 - 1)).a == l.a;
            }
            const auto mix = [&](float a, float b) {
                if (mode == kOver) return a + b * (1 - l.a);
                if (mode == kUnder) return b + a * (1 - i.a);
                return a * i.a + b * (1 - l.a);
            };
            const float d = !even ? 0 : std::max({std::abs(o.a - mix(l.a, i.a)), std::abs(o.r - mix(l.r, i.r)), std::abs(o.g - mix(l.g, i.g)), std::abs(o.b - mix(l.b, i.b))});
            if (d > worst) {
                worst = d;
                bad_x = px;
                bad_y = py;
            }
            if (l.a > 0) continue;
            ++untouched;
            if (o.r != i.r || o.g != i.g || o.b != i.b || o.a != i.a) ++moved;
        }
    }
    check(out.ok && worst < kSameColor, "%s: 重ね方の式と %.3f 違う (%.0f, %.0f)", name, worst, bad_x, bad_y);
    check(untouched > 0 && moved == 0, "%s: 線の無い所の画素が %d 個変わった", name, moved);
}

void register_checks(FakeHost& host) {
    const FILTER_PLUGIN_TABLE* table = host.table();
    check(std::wcscmp(table->name, L"輪郭ストローク") == 0, "フィルタ効果の名前が違う");
    check(table->flag == (FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_USERDATA), "フィルタ効果のフラグが %d", table->flag);
    std::set<std::wstring> names, groups;
    for (void** p = table->items; *p; ++p) {
        const auto* head = static_cast<const LPCWSTR*>(*p);
        if (std::wcscmp(head[0], L"group") == 0) {
            check(groups.insert(head[1]).second, "同じ名前のグループがある");
        } else if (std::wcscmp(head[0], L"hiderule") == 0) {
            const bool good = names.count(head[1]) + groups.count(head[1]) >= 1 && names.count(head[2]) == 1;
            check(good, "隠す条件の項目の名前が違う");
            if (!good) print_utf8("条件", std::wstring(head[1]) + L" ← " + head[2]);
        } else {
            check(names.insert(head[1]).second, "同じ名前の項目がある");
        }
    }
}

// 輪郭の場所・位置・重ね方
void circle_scenes(FakeHost& host, Panel& p) {
    const float radius = 90.3f;
    const Picture image = disc(260, 240, radius);
    const auto ring = [&](const char* name, const Frame& f, float inner, float outer) {
        float worst = 0;
        double area = 0;
        for (int y = 0; y < f.picture.height; ++y) {
            for (int x = 0; x < f.picture.width; ++x) {
                const float r = std::hypot(f.left() + static_cast<float>(x) + 0.5f, f.top() + static_cast<float>(y) + 0.5f);
                const float want = std::clamp(outer - r + 0.5f, 0.0f, 1.0f) * std::clamp(r - inner + 0.5f, 0.0f, 1.0f);
                worst = std::max(worst, std::abs(f.picture.at(x, y).a - want));
                area += f.picture.at(x, y).a;
            }
        }
        const double want_area = 3.14159265 * (outer * outer - inner * inner);
        // 輪郭の場所のずれ (0.25px まで) の分だけ、縁の濃さも違う
        check(f.ok && worst < edge_slack() + 0.25f, "%s: 濃さが正解と %.3f 違う", name, worst);
        check(std::abs(area - want_area) < want_area * 0.02, "%s: 面積 %.0f (正解 %.0f)", name, area, want_area);
    };
    check(p.select(L"合成") == kAlone && p.track(L"太さ") == 6, "置いた直後の見た目が、決めたものと違う");
    p.track(L"太さ") = 8;
    const Frame line = host.render_on(image);
    ring("円の縁取り", line, radius - 4, radius + 4);
    p.track(L"位置") = 100;
    ring("外側の縁取り", host.render_on(image), radius, radius + 8);
    p.track(L"位置") = -100;
    ring("内側の縁取り", host.render_on(image), radius - 8, radius);
    p.track(L"位置") = 0;
    check(same(line.picture, host.render_on(image).picture), "同じ値で 2 回描くと違う絵になる");

    // 重ね方。半透明の線と、縁のぼけた画像でも、式の通り
    p.track(L"不透明度") = 60;
    p.track(L"太さ") = 20;
    set_colors(p.color(), {{0xff8020}});
    p.select(L"合成") = kAlone;
    const Frame thick = host.render_on(image);
    const Frame original = as_frame(image);
    for (const auto& [mode, name] : {std::pair{+kOver, "線を上に"}, std::pair{+kUnder, "線を下に"}, std::pair{+kInside, "内側だけ"}}) {
        p.select(L"合成") = mode;
        check_mix(name, host.render_on(image), thick, original, mode);
    }
    p.select(L"合成") = kInside;
    check(host.render_on(image).picture.width == image.width, "「内側だけ」なのに画像が広がる");

    // 奇数の大きさ・端まで絵のある画像・中心座標のずれた画像でも、元の画素が動かない
    p.track(L"不透明度") = 100;
    for (const auto& [w, h] : {std::pair{101, 77}, std::pair{100, 77}, std::pair{1, 1}, std::pair{3, 200}}) {
        const Picture solid = paint(w, h, {0.9f, 0.3f, 0.1f, 1}, [](float, float) { return true; });
        OBJECT_IMAGE_PARAM start{120, -40, 0, 0, 0, 30, 2, 1, 1, 13.5f, -7, 0, 0.5f};
        const Frame placed = as_frame(solid, start.cx, start.cy);
        p.select(L"合成") = kAlone;
        Frame a = host.render_on(solid, start);
        const Frame kept = a;
        p.select(L"合成") = kUnder;
        Frame b = host.render_on(solid, start);
        check(b.param.x == start.x && b.param.y == start.y && b.param.rz == start.rz && b.param.sx == start.sx && b.param.alpha == start.alpha, "座標・回転・拡大率が変わる");
        a.param.x = a.param.y = b.param.x = b.param.y = 0;  // 中心座標だけで比べる
        check_mix("大きさのいろいろな画像", b, a, placed, kUnder);
        if (w == 1) continue;  // 小さすぎる点には線が付かない
        check(kept.picture.width >= w + 20 && kept.picture.height >= h + 20, "%dx%d の画像の線が、画像からはみ出す", w, h);
    }

    // 穴のある形・離れた形
    p.reset();
    p.select(L"合成") = kAlone;
    p.track(L"太さ") = 6;
    p.rainbow();
    const Picture ringed = paint(300, 220, {0.7f, 0.7f, 0.7f, 1}, [](float x, float y) {
        const float r = std::hypot(x + 40, y);
        return (r < 90 && r > 45) || std::hypot(x - 110, y) < 20;
    });
    p.select(L"合成") = kOver;
    p.track(L"トリム::終了") = 70;
    save(host.render_on(ringed), L"90_effect_ring.png");
    p.select(L"トリム::順番") = 1;
    save(host.render_on(ringed), L"90_effect_ring_order.png");
}

// 線と画像の境目。画素の中を細かく数えた正解と比べる。線が画像にちょうど沿う「位置」100 と -100 でも、すき間や濃い所ができない
void edge_mix_scene(FakeHost& host, Panel& p) {
    p.reset();
    const float radius = 70.3f, half = 5;
    const Picture image = disc(200, 190, radius, {0, 0, 1, 1});
    set_colors(p.color(), {{0xff0000}});
    p.track(L"太さ") = half * 2;
    const float slack = edge_slack() + 0.1f;  // 0.1 = 画像から見つけた輪郭の、場所のずれ (px) の分
    for (const float opacity : {1.0f, 0.6f}) {
        p.track(L"不透明度") = opacity * 100;
        for (const int mode : {+kOver, +kUnder, +kInside}) {
            float worst = 0, gap = 0, fat = 0, at = 0;
            for (const float position : {-100.0f, -97.0f, -90.0f, -40.0f, -3.0f, -0.5f, 0.0f, 0.5f, 3.0f, 40.0f, 90.0f, 97.0f, 100.0f}) {
                p.track(L"位置") = position;
                p.select(L"合成") = mode;
                const Frame f = host.render_on(image);
                const float middle = radius + half * position / 100;
                for (int y = 0; y < f.picture.height; ++y) {
                    for (int x = 0; x < f.picture.width; ++x) {
                        const float px = f.left() + static_cast<float>(x), py = f.top() + static_cast<float>(y);
                        const float r = std::hypot(px + 0.5f, py + 0.5f);
                        if (std::abs(r - radius) > half * 2 + 3) continue;
                        // 赤 = 見えている線、青 = 見えている画像
                        float red = 0, blue = 0;
                        for (int k = 0; k < 64; ++k) {
                            const float q = std::hypot(px + (static_cast<float>(k % 8) + 0.5f) / 8, py + (static_cast<float>(k / 8) + 0.5f) / 8);
                            const bool in = q <= radius, on = std::abs(q - middle) <= half;
                            const float line = !on || (mode == kInside && !in) || (mode == kUnder && in) ? 0 : opacity;
                            red += line / 64;
                            blue += in ? (1 - line) / 64 : 0;
                        }
                        const Pixel& got = f.picture.at(x, y);
                        const float d = std::max({std::abs(got.r - red), std::abs(got.b - blue), std::abs(got.a - red - blue)});
                        if (d > worst) {
                            worst = d;
                            at = position;
                        }
                        if (mode == kInside || opacity < 1) continue;
                        // 線の外の縁より内側は、全部つながっている。画像より内側の線は、画像の縁を太らせない
                        if (r < std::max(radius, middle + half) - 1.5f) gap = std::max(gap, 1 - got.a);
                        if (position == -100) fat = std::max(fat, std::abs(got.a - blue - red));
                    }
                }
            }
            check(worst < slack, "境目の濃さが正解と %.3f 違う (合成 %d 位置 %.1f 不透明度 %.1f)", worst, mode, at, opacity);
            // 残りは、輪郭の場所のずれの分。ふつうの重ね方では 0.25 を超える
            check(gap < 0.1f, "画像と線の間に、%.3f のすき間がある (合成 %d)", gap, mode);
            check(fat < 0.15f, "画像の内側の線が、画像の縁を %.3f 濃くする (合成 %d)", fat, mode);
            std::printf("境目 (合成 %d、不透明度 %.1f): 正解との差 %.3f、すき間 %.3f、縁の太り %.3f\n", mode, opacity, worst, gap, fat);
        }
    }
    // タイルのつなぎ目でも同じ。円の画像に、円の縁をまたぐ線を重ねる
    render::Renderer renderer;
    render::DrawReport report;
    const Ramp white = make_ramp(Gradient{});
    StrokeStyle style;
    style.width = 9;
    const StrokeMesh mesh = build_mesh(flatten({make_shape({ShapeKind::Circle, 400, 400})}, 0.05, 32), style, 0.05);
    const Picture round = disc(420, 420, 198);
    D3D11_TEXTURE2D_DESC d{};
    d.Width = static_cast<UINT>(round.width);
    d.Height = static_cast<UINT>(round.height);
    d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA data{round.pixels.data(), static_cast<UINT>(sizeof(Pixel) * d.Width), 0};
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    check(SUCCEEDED(host.device()->CreateTexture2D(&d, &data, &texture)), "画像を作れない");
    for (const int scale : {1, 2}) {
        render::DrawParams params;
        params.ramp = &white;
        params.style = style;
        params.scale = scale;
        params.blend = render::Blend::Over;
        std::vector<std::uint8_t> alpha;
        std::wstring error;
        Frame drawn[2];
        for (const int tile : {2048, 128}) {
            renderer.reset();
            renderer.max_tile = tile;
            check(renderer.capture(texture.Get(), round.width, round.height, alpha, error), "画像を写せない");
            drawn[tile == 128] = render_direct(host, renderer, mesh, params, report);
        }
        const Difference apart = differ(drawn[0], drawn[1]);
        check(drawn[0].ok && drawn[1].ok && report.tiles > 8 && apart.worst < 0.26f / static_cast<float>(scale * scale), "タイルに分けると、重ねた絵が %.3f 違う (%d 倍、%d 枚)", apart.worst, scale,
              report.tiles);
    }
}

// 「位置」を -100 から 100 まで動かしたとき、途中で線が消えたり、急に変わったりしない
void position_scene(FakeHost& host, Panel& p) {
    p.reset();
    const Picture white = written(L"永遠の光 Stroke", 100, {1, 1, 1, 1});
    if (white.pixels.empty()) return;
    p.track(L"太さ") = 8;
    for (const int join : {0, 1, 2}) {
        p.select(L"角") = join;
        double before = 0, jump = 0, at = 0;
        for (double v = -10; v <= 10; v += 0.5) {
            p.track(L"位置") = v;
            const double area = span_of(host.render_on(white)).area;
            if (v > -10 && std::abs(area - before) > jump) {
                jump = std::abs(area - before);
                at = v;
            }
            before = area;
        }
        check(jump < before * 0.01, "「位置」が %.1f の所で、線の面積が %.1f%% 変わる (角 %d)", at, jump / before * 100, join);
    }
}

void threshold_scenes(FakeHost& host, Panel& p) {
    p.reset();
    p.select(L"合成") = kAlone;
    const Picture faint = disc(200, 200, 60, {1, 1, 1, 0.3f});
    check(span_of(host.render_on(faint)).area == 0, "しきい値 50 で、不透明度 30%% の円に線が付く");
    p.track(L"しきい値") = 15;
    const double area = span_of(host.render_on(faint)).area;
    check(std::abs(area - 2 * 3.14159265 * 60 * 6) < 45, "しきい値 15 で、不透明度 30%% の円の線の面積が %.0f", area);
    p.track(L"しきい値") = 0;
    check(host.render_on(faint).ok, "しきい値 0 で描けない");
    p.track(L"しきい値") = 100;
    check(host.render_on(faint).ok, "しきい値 100 で描けない");

    // 何も無い画像・画像の無いオブジェクトは、そのまま
    p.reset();
    host.warnings.clear();
    const Picture empty = paint(120, 90, {}, [](float, float) { return false; });
    const Frame f = host.render_on(empty);
    check(f.ok && span_of(f).area == 0 && host.warnings.empty(), "空の画像に何か描いた");
    host.fail_image = true;
    check(host.render_on(empty).ok, "画像の無いオブジェクトで失敗する");
    host.fail_image = false;

    // 途中でほかの画像を描いても、同じ絵になる (輪郭の作り置きが混ざらない)
    const Picture one = disc(200, 200, 60), two = disc(200, 200, 60.5f);
    const Frame before = host.render_on(one);
    check(!same(before.picture, host.render_on(two).picture), "画像が変わったのに、前の絵のまま");
    check(same(before.picture, host.render_on(one).picture), "途中でほかの画像を描くと、絵が変わる");
}

void state_scene(FakeHost& host, Panel& p) {
    p.reset();
    const Picture image = disc(200, 200, 60);
    HostState state;
    if (!state.create(host.device())) return check(false, "状態の見本を作れない");
    for (const int mode : {+kAlone, +kOver, +kUnder, +kInside}) {
        p.select(L"合成") = mode;
        host.render_on(image);
        state.apply(host.context());
        host.render_on(image);
        check(state.still_there(host.context()), "描いた後に、本体の D3D11 の状態が変わっている (合成 %d)", mode);
        host.context()->ClearState();
    }
}

void text_samples(FakeHost& host, Panel& p) {
    p.reset();
    const Picture white = written(L"永遠の光 Stroke", 150, {1, 1, 1, 1});
    check(!white.pixels.empty(), "見本の文字を描けない");
    if (white.pixels.empty()) return;
    host.warnings.clear();
    save(host.render_on(white), L"91_effect_placed.png", 1280, 300);
    set_colors(p.color(), {{0xff4060, 0}, {0xffc020, 50}, {0x20b0ff, 100}});
    p.track(L"太さ") = 8;
    p.track(L"位置") = 100;
    p.select(L"合成") = kOver;
    save(host.render_on(white), L"92_effect_outside.png", 1280, 300);
    p.select(L"トリム::順番") = 1;
    p.track(L"トリム::ずらし") = 60;
    p.select(L"合成") = kAlone;
    for (const auto& [end, name] : {std::pair{30, L"93_effect_write_30.png"}, std::pair{65, L"93_effect_write_65.png"}, std::pair{100, L"93_effect_write_100.png"}}) {
        p.track(L"トリム::終了") = end;
        const Frame f = host.render_on(white);
        check(f.ok && span_of(f).area > 0, "書き順の絵が描けない");
        save(f, name, 1280, 300);
    }
    // 破線・リピーターも使える
    p.reset();
    p.select(L"合成") = kUnder;
    set_colors(p.color(), {{0xff4060}});
    p.track(L"太さ") = 5;
    p.track(L"位置") = 100;
    p.track(L"リピーター::数") = 4;
    p.track(L"リピーター::平行") = 9;
    p.track(L"リピーター::色相") = 50;
    save(host.render_on(white), L"94_effect_parallel.png", 1280, 300);
    check(host.warnings.empty(), "文字の画像で警告が出た");
    for (const std::wstring& w : host.warnings) print_utf8("warn", w);
}

// 重さの目安。WARP なので、GPU の時間は実機の目安にならない
void weight(FakeHost& host, Panel& p) {
    p.reset();
    p.tick(L"ログ出力") = true;
    const Picture full = paint(1920, 1080, {1, 1, 1, 1}, [](float x, float y) {
        const float r = std::hypot(std::fmod(x + 9600, 160.0f) - 80, std::fmod(y + 9600, 160.0f) - 80);
        return r < 60 && r > 30;
    });
    host.log.clear();
    check(host.render_on(full).ok, "1920x1080 の画像で描けない");
    host.render_on(full);
    for (const std::wstring& l : host.log) print_utf8("log", l);
    check(contains(host.log, L"輪郭 元の画像=1920x1080"), "ログが出ない");
}

}  // namespace

void effect_scenes(FakeHost& host) {
    count_samples(host);
    host.use(Effect::Outline);
    Panel p{host};
    register_checks(host);
    circle_scenes(host, p);
    edge_mix_scene(host, p);
    position_scene(host, p);
    threshold_scenes(host, p);
    state_scene(host, p);
    text_samples(host, p);
    weight(host, p);
    p.reset();
    host.use(Effect::Media);
}

}  // namespace stroke::host_test
