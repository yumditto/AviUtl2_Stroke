#pragma once
// 線の元と見た目から、描くものを作る。メディアオブジェクトとフィルタ効果で共用する
#include <chrono>
#include <mutex>
#include <string>
#include <vector>

#include "instance.hpp"
#include "look_items.hpp"
#include "source_items.hpp"
#include "space_placer.hpp"
#include "stroke_renderer.hpp"

namespace stroke::host {

// 縁のにじみの分の余白
inline constexpr float kMargin = 1.0f;
// 画像の 1 辺の上限 (本体の上限と同じ) と、縦横がどちらも大きいときの上限 (1 枚 512MB まで)
inline constexpr int kMaxCanvas = 16384;
inline constexpr int kMaxCanvasBoth = 8192;

// 描くもの全部
struct Drawing {
    StrokeMesh mesh;
    StrokeStyle style;
    SpaceMesh space;                   // 立体の線 (in_space のとき)。mesh の代わり
    bool in_space = false;
    bool opaque = false;               // 立体の線で、どこも透けない
    bool painted = false;              // 塗りがある
    std::vector<render::Copy> copies;  // 1 本だけなら空
    bool separate = false;             // コピーごとに形が違う
    Bounds area;                       // 元の線が入る範囲 (トリムする前。画面の X・Y が基準の色で使う)
    double shape_ms = 0, sort_ms = 0;  // 立体の線の、形の計算と、描く順に並べるのにかかった時間 (ログ用)
    Bounds bounds;                     // 全部のコピーが入る範囲。立体の線では、画面での範囲 (px)
};

struct LineInput {
    const Path& path;                      // 描く線
    const SourceCache* sources = nullptr;  // リピーターの「時間」で、線の形も前の時間の値で作り直すとき
    double shift = 0;                      // 線全体を外側へずらす量 (px)
    const SvgLines* mark = nullptr;        // 端の飾りの「SVG」の形
};

// d は前に描いたときの物。中身は捨てるが、大きな場所は使い回す
void compose(Drawing& d, LineCache& cache, const LineInput& line, const LookItems& items, const Look& look, PastValues& past, double tolerance);

// 立体として描く線か (docs/s6-3d.md)
bool needs_space(const Path& line, const LookItems& items, const Look& look, const Values& v);
// 立体の線。view = オブジェクトの座標から、絵の px への写し方。screen = 絵に出る範囲 (px)。ここに出ない所は作らない。
// 無ければ全部を作り、d.bounds を、トリムする前の線の範囲にする
void compose_space(Drawing& d, LineCache& cache, const LineInput& line, const LookItems& items, const Look& look, const Gradient& gradient, PastValues& past, double tolerance,
                   const View& view, const Bounds* screen);

// 描く場所 (origin) 以外を入れる。v = compose() に渡した時間の値。turn = 重ねる時間の番号 (0 から)
render::DrawParams draw_params(const Drawing& d, const LookItems& items, const Values& v, Instance& inst, const Gradient& gradient, bool best, std::size_t turn);
// どれかの項目の値が、times の間に変わるか。items = 項目の並び (本体に渡すもの)
bool anything_moves(void* const* items, const LookItems& look, PastValues& past, const std::vector<double>& times);
// 全部の絵が入る範囲。何も無い絵は数えない
Bounds bounds_of(const std::vector<Drawing>& drawings, Bounds Drawing::*area);
// 端の飾りの SVG を読む。使っていなければ何もしない。読めないときは、理由を warning に足す
const SvgLines* mark_svg(Instance& inst, const LookItems& items, std::wstring& warning);

// --- ログ ---
void log_colors(Instance& inst, const LookItems& items, const Gradient& gradient);
// 描いたものの数と、描くのに使ったもの
std::wstring draw_label(const Drawing& d, const render::DrawParams& params, const render::DrawReport& report, const D3D11_TEXTURE2D_DESC& target);
// line が前と同じなら出さない。extra と時間は、変わっても出し直さない
void log_drawing(Instance& inst, const std::wstring& line, const std::wstring& extra, std::chrono::steady_clock::time_point start, const render::DrawReport& report);
// 本体の 3D 空間に置いたときの、行列とカメラ。長いので、別の行にする
void log_space(Instance& inst, const std::wstring& line);
// 同じ警告を続けて出さない。text が空なら、次にまた出せるようにする
void show_warning(Instance& inst, const std::wstring& text);

// 本体の D3D11 の文脈は 1 つなので、描くのは 1 つずつにする。これを持っている間だけ、描く道具を使える
class RenderGate {
public:
    RenderGate();
    render::Renderer& renderer() { return renderer_; }
    // 描くもの。ふつうは 1 つ、モーションブラーでは重ねる数だけ
    std::vector<Drawing>& drawings(std::size_t count) {
        drawings_.resize(count);
        return drawings_;
    }
    std::vector<std::uint8_t>& alpha() { return alpha_; }  // 元の画像の不透明度を読む場所
    SpacePlacer& placer() { return placer_; }
    static void shutdown();

private:
    static std::mutex mutex_;
    static render::Renderer renderer_;
    static std::vector<Drawing> drawings_;
    static std::vector<std::uint8_t> alpha_;
    static SpacePlacer placer_;
    std::lock_guard<std::mutex> lock_;
};

}  // namespace stroke::host
