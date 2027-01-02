#pragma once
// 描いた絵を、本体の 3D 空間に置く (docs/s6-3d.md)。
// 本体の行列を読んで、本体と同じカメラで絵を描き、線と同じ奥行きの小さな板に貼って draw_poly で渡す。
// 元: yumditto/AviUtl2_Element3D plugin/scene3d/media_object.cpp (bf59fa9) の begin_host_space()・draw_host_space()
#include "aviutl2_sdk.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "host_matrix.hpp"
#include "stroke/space.hpp"
#include "stroke/space_cover.hpp"
#include "stroke/space_mesh.hpp"
#include "stroke/trail.hpp"
#include "stroke_renderer.hpp"

namespace stroke::host {

// 立体の計算に使うスレッドの数の上限。平らな線より計算が多いので、多めにする
inline constexpr std::size_t kSpaceWorkers = 8;

// 本体の回転の順番を、見えない三角形を描かせて調べる。オブジェクトがグループ制御の中にあると、分からないことがある。
// 本体が古くて読めなければ、番号なし
std::optional<TurnMatch> read_turn_order(const FILTER_PROC_VIDEO& video);

class SpacePlacer {
public:
    // 見えない三角形を本体に描かせて、このオブジェクトの行列を読む。できなければ、理由を error に入れて false
    bool open(FILTER_PROC_VIDEO& video, bool log, std::wstring& error);
    const View& view() const { return view_; }  // オブジェクトの座標 → 本体の描画先の px (左上が原点)

    // 線を描く所 (px)。ここに出ない線は、作らなくてよい
    Bounds screen() const;
    // 描く範囲。線の入る範囲のうち、画面に出る所。大きさは偶数
    ScreenArea picture(const Bounds& bounds) const;
    // オブジェクトの画像に描いた絵 (area) を、線の奥行きで本体に描かせる。後ろのフィルタ効果は、先に絵へ掛ける
    // renderer は、絵と一緒に奥行きを描き終わったもの。front_w = 描いた SpaceMesh の front_w
    bool place(FILTER_PROC_VIDEO& video, render::Renderer& renderer, float front_w, const ScreenArea& picture, std::wstring& error);

    // ログ用。label は、同じ絵なら変わらないもの
    const std::wstring& label() const { return label_; }
    const std::wstring& times() const { return times_; }
    void reset();

private:
    render::MatrixReader reader_;
    std::vector<HostVertex> board_;
    CoverRoom room_;
    View view_;
    int width_ = 0, height_ = 0;  // 本体の描画先の大きさ
    bool more_ = false;           // 後ろにフィルタ効果がある
    std::wstring label_, times_;
};

}  // namespace stroke::host
