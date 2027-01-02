#pragma once
// 本体の D3D11 デバイスで線を描く (描き方「くっきり」は docs/s1-renderer.md、「やわらか」は docs/s7-soft-deform.md)。SDK には触らない (画像を受け取って描き込むだけ)
//
// 本体の状態を壊さないように、ID3D11DeviceContext1::SwapDeviceContextState で状態を丸ごと入れ替えてから描き、元に戻す
// (yumditto/AviUtl2_Element3D plugin/render/d3d_renderer.cpp (024efc0) と同じ方法。実機で動いた実績がある)
#include <d3d11_1.h>
#include <wrl/client.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "stroke/gradient.hpp"
#include "stroke/soft_shape.hpp"
#include "stroke/space_cover.hpp"
#include "stroke/space_mesh.hpp"
#include "stroke/stroke_mesh.hpp"

namespace stroke::render {

// D3D11 がどの GPU でも保証する画像の 1 辺の上限 (16384)
inline constexpr int kMaxTextureSize = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;

// 同じ線をずらして重ねるときの 1 つ分 (リピーター)。後のものほど上に重なる。stroke_mesh.hlsl と同じ並び
struct Copy {
    float turn[4] = {1, 0, 0, 1};  // x' = turn[0] x + turn[1] y、y' = turn[2] x + turn[3] y
    float move[2] = {0, 0};
    float opacity = 1;
    float width = 1;  // 太さの倍率。1 より大きいときは、部品を作るときの StrokeStyle::spread に入れておく
    float scale = 1;  // turn の拡大率
    float hue = 0;    // 色相をずらす量 (1 = 1 周)
    float shift = 0;  // 色の位置をずらす量 (ColorLook::offset に足す)
    std::uint32_t jumps = 0;  // color_jumps()。Renderer が入れる
};
static_assert(sizeof(Copy) == 48);
inline constexpr std::size_t kMaxCopies = 65535;  // 深度で見分けられる数

// 元の画像との重ね方。本体と同じ、ガンマ済み・乗算済み α のまま重ねる。番号は stroke_resolve.hlsl と同じ
enum class Blend : std::uint32_t {
    Alone = 0,   // 線だけ
    Over = 1,    // 線を上に
    Under = 2,   // 線を下に
    Inside = 3,  // 線を、元の画像の不透明な所だけに
};

// 描き方「やわらか」(docs/s7-soft-deform.md)。どれも 0〜1。色相だけは 1 = 1 周
struct SoftLook {
    float blur = 1;             // ぼかし
    float inner = 1;            // 内部 (芯の濃さ)
    float thin_hue = 0;         // 薄い所の色相
    float thin_saturation = 0;  // 薄い所の彩度
    float dense_light = 0;      // 濃い所の明るさ
    bool operator==(const SoftLook&) const = default;
};

// 塗り (docs/s8-paint-marks-brush.md)。部品に塗りの面があるときだけ使う
struct PaintLook {
    const Ramp* ramp = nullptr;  // 塗りの色の表。無ければ、塗りは無い
    float axis[4] = {0, 0, 0, 0};  // 色の位置。[3] = 0 なら [0] x + [1] y + [2]、1 なら ([0], [1]) からの長さ × [2]
    float opacity = 1;
};

// 画像ブラシの画像 (docs/s8-paint-marks-brush.md)。本体の画像の値 (ガンマ済み・乗算済み α) のまま渡す
struct BrushImage {
    ID3D11Texture2D* image = nullptr;
    int width = 0, height = 0;  // 左上から使う大きさ。0 なら全部
    bool wrap = true;           // 右の端の先に、左の端が続く (くり返す)
};

struct DrawParams {
    const StrokeMesh* mesh = nullptr;
    const SpaceMesh* space = nullptr;  // 立体の線 (docs/s6-3d.md)。あれば mesh の代わりに描く。原点は、画面の (0, 0) の場所になる
    StrokeStyle style;             // mesh を作ったときと同じもの
    SoftLook soft;                 // style.soft のときだけ使う
    const Ramp* ramp = nullptr;    // 色の表
    expand::ColorLook color{expand::kColorAlong, 0, 0, 1, 0, 0, static_cast<expand::uint>(kRampCells), 1};
    PaintLook paint;
    BrushImage brush;              // style.brush のときだけ使う。重ねる時間のどれも、初めの画像を使う
    float opacity = 1;
    float origin_x = 0, origin_y = 0;  // 画像の左上から見た、オブジェクトの原点 (px)
    std::span<const Copy> copies;  // 空なら、そのまま 1 つ。立体の線では、不透明度・色相・色の位置だけを使う
    bool separate = false;         // コピーごとに形が違う (点に番号が付いていて、番号の順に並んでいる。merge_meshes())
    int scale = 1;                 // 縦横に何倍で描いて縮めるか (1 か 2)
    bool measure = false;          // GPU の時間を測る (終わるまで待つ)
    Blend blend = Blend::Alone;    // Alone でなければ、capture() で写した画像に重ねる
    int image_x = 0, image_y = 0;  // 写した画像を置く場所 (target の左上から。px)
    bool depth = false;            // 立体の線の、画素ごとの奥行きも描く (map_depth() で読む)
    bool opaque = false;           // 線のどこも透けない
};

struct DrawReport {
    int samples = 0;                // MSAA の点の数
    int draws = 0;  // 線を描く命令の数
    int marks = 0;  // もう透けていない画素を省いた回数 (Renderer::mark_every)
    int times = 1;                  // 時間をずらして重ねた数 (内蔵モーションブラー)
    int tiles = 0, drawn_tiles = 0; // 分けた数と、線があって描いた数
    std::uint64_t memory = 0;       // 描くための画像の大きさ (バイト)
    double gpu_ms = -1;             // 測れなければ負
    double wait_ms = 0;             // 測るために待った時間
    std::wstring note;              // 画質を下げたときの理由
};

class Renderer {
public:
    // target を透明に消してから線を描く。失敗したら false (error に理由)。
    // times が 2 つ以上なら、全部を描いて平均する (内蔵モーションブラー)。画像の場所・重ね方・品質は、どれも同じにする
    bool draw(ID3D11Texture2D* target, std::span<const DrawParams> times, DrawReport& report, std::wstring& error);
    // フィルタ効果の元の画像を、自分の画像に写す (draw() で重ねるため)。不透明度を alpha に読み戻す (0〜255、width × height)
    bool capture(ID3D11Texture2D* image, int width, int height, std::vector<std::uint8_t>& alpha, std::wstring& error);
    // draw() で一緒に描いた、target と同じ大きさの奥行き。GPU が描き終わるまで待つ。data が無ければ、何も描いていないか、失敗 (error)。
    // 読み終わったら unmap_depth() を呼ぶ
    DepthPicture map_depth(std::wstring& error);
    void unmap_depth();
    // デバイスの物を全部放す
    void reset();

    // 1 回に描く範囲の上限 (縦横、描く画素で)。テストで小さくする
    int max_tile = 2048;
    // 「やわらか」で、1 回の命令で塗る画素の数の目安。深度で省けないので、太い線を重ねると、同じ画素を何度も塗る。テストで小さくする
    double pixels_per_draw = 5e8;
    // 手前から順に描く「やわらか」では、絵の広さのこの倍を塗るたびに、もう透けていない画素を省く (mark_covered())。テストでは、大きくして省かないようにもする
    double mark_every = 1.5;

private:
    template <typename T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    // 並びを GPU に渡す入れ物。足りなくなったら大きくする
    struct List {
        ComPtr<ID3D11Buffer> buffer;
        ComPtr<ID3D11ShaderResourceView> view;
        std::size_t capacity = 0;
    };

    bool ensure(ID3D11Device* device, std::wstring& error);
    HRESULT ensure_surface(int width, int height, std::wstring& note);
    HRESULT ensure_soft_surface(int width, int height, bool front_first);
    void mark_covered(int width, int height);
    HRESULT draw_depth(const SpaceMesh& space, const DrawParams& params, int width, int height, bool first, bool last);
    struct Job;
    struct Tile;
    HRESULT upload(const Job& job);
    static bool touches(const Job& job, Tile& tile);
    HRESULT draw_lines(const Job& job, const Tile& tile, DrawReport& report);
    enum class Resolve { Once, Add, Finish };  // そのまま本体の画像へ / 足していく絵へ / 足し終わった絵を本体の画像へ
    HRESULT resolve(const Job& job, const Tile& tile, ID3D11RenderTargetView* to, Resolve how, float share);
    HRESULT ensure_sum(int width, int height);
    HRESULT fill(List& list, const void* data, std::size_t count, std::size_t stride);
    HRESULT prepare_image(const BrushImage& brush);
    HRESULT set_constants(ID3D11Buffer* buffer, const void* data, std::size_t size);

    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext1> context_;
    ComPtr<ID3DDeviceContextState> state_;  // 自前の状態
    ComPtr<ID3D11VertexShader> mesh_vs_, space_vs_, cover_vs_, soft_vs_, soft_space_vs_, resolve_vs_, alpha_vs_, brush_vs_;
    ComPtr<ID3D11PixelShader> mesh_ps_, cover_ps_, soft_ps_, soft_sheet_ps_, soft_cover_ps_, resolve_ps_, mix_ps_, soft_resolve_ps_, soft_mix_ps_, covered_ps_, alpha_ps_, sum_ps_, soft_sum_ps_, blur_ps_, blur_mix_ps_, brush_ps_, image_ps_;
    ComPtr<ID3D11Buffer> mesh_constants_, resolve_constants_, paint_constants_, image_constants_;
    ComPtr<ID3D11RasterizerState> raster_;
    ComPtr<ID3D11DepthStencilState> newer_copy_, behind_, no_depth_;
    ComPtr<ID3D11BlendState> over_, under_, densest_, add_;
    ComPtr<ID3D11Query> disjoint_, begin_, end_;
    List nodes_, pieces_, copies_, ramp_, places_, ranks_, paint_ramp_;
    std::uint64_t ramp_id_ = 0, paint_ramp_id_ = 0;  // ramp_・paint_ramp_ に入っている表の番号

    // MSAA の描き込み先。使い回す
    ComPtr<ID3D11RenderTargetView> color_;
    ComPtr<ID3D11ShaderResourceView> color_view_;
    ComPtr<ID3D11DepthStencilView> depth_;
    int surface_width_ = 0, surface_height_ = 0, samples_ = 0;

    // 「やわらか」の描き込み先 (1 画素に 1 点)。使い回す
    ComPtr<ID3D11RenderTargetView> soft_color_;
    ComPtr<ID3D11ShaderResourceView> soft_color_view_;
    ComPtr<ID3D11DepthStencilView> soft_covered_;  // 手前から順に描くときの、もう塗らなくてよい画素の印
    int soft_width_ = 0, soft_height_ = 0;

    // 時間をずらした絵を足していく所 (リニア・乗算済みα)。使い回す
    ComPtr<ID3D11RenderTargetView> sum_;
    ComPtr<ID3D11ShaderResourceView> sum_view_;
    int sum_width_ = 0, sum_height_ = 0;

    // 元の画像の写しと、その不透明度。足りなくなったら大きくする
    struct Captured {
        ComPtr<ID3D11Texture2D> image, alpha, staging;
        ComPtr<ID3D11ShaderResourceView> view;
        ComPtr<ID3D11RenderTargetView> target;
        DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
        int room_x = 0, room_y = 0;  // 作った大きさ
        int width = 0, height = 0;   // 入っている画像の大きさ
    };
    Captured captured_;

    // 画像ブラシの画像 (リニア・乗算済みα、小さい絵も全部)。大きさごとに使い回し、使っていないものから捨てる
    struct BrushRoom {
        ComPtr<ID3D11RenderTargetView> target;
        ComPtr<ID3D11ShaderResourceView> view;
        int width = 0, height = 0;
        std::uint64_t used = 0;
    };
    std::vector<BrushRoom> brushes_;
    ComPtr<ID3D11ShaderResourceView> brush_view_;  // 今の絵で使うもの
    ComPtr<ID3D11SamplerState> brush_wrap_, brush_clamp_;
    std::uint64_t brush_turn_ = 0;

    // 立体の線の奥行き。足りなくなったら大きくする
    struct DepthRoom {
        ComPtr<ID3D11Texture2D> image, staging, share, share_staging;
        ComPtr<ID3D11RenderTargetView> target, share_target;
        ComPtr<ID3D11DepthStencilView> depth;
        int width = 0, height = 0;
        bool ready = false, shared = false;  // staging・share_staging に写してある
    };
    DepthRoom near_;
};

}  // namespace stroke::render
