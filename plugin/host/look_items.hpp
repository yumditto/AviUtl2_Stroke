#pragma once
// 線の見た目の項目: 「線」「太さ」「色」「トリム」「破線」「リピーター」「描画」。
// メディアオブジェクトとフィルタ効果で同じ並びを使う。本体が項目へ今の値を書き込むので、1 組ずつ別に持つ
#include "aviutl2_sdk.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "brush_items.hpp"
#include "deform_items.hpp"
#include "paint_items.hpp"
#include "repeat_items.hpp"
#include "space_items.hpp"
#include "stroke/canvas.hpp"
#include "stroke/gradient.hpp"
#include "stroke/layout.hpp"
#include "stroke/repeater.hpp"
#include "stroke/stroke_mesh.hpp"
#include "values.hpp"

namespace stroke::host {

enum class DrawStyle : int { Crisp = 0, Soft = 1 };  // 描き方
enum class Quality : int { Auto = 0, Preview = 1, Best = 2 };
// 色の基準。奥行きは、メディアオブジェクトだけが選べる (docs/s6-3d.md)
enum class Basis : int { Whole = 0, Visible = 1, Dash = 2, ScreenX = 3, ScreenY = 4, Depth = 5 };
// ペン。球は、メディアオブジェクトだけが選べる
enum class PenChoice : int { Round = 0, Flat = 1, Ball = 2 };

inline FILTER_ITEM_SELECT::ITEM draw_style_list[] = {{L"くっきり", static_cast<int>(DrawStyle::Crisp)}, {L"やわらか", static_cast<int>(DrawStyle::Soft)}, {nullptr, 0}};
inline FILTER_ITEM_SELECT::ITEM cap_list[] = {
    {L"丸", static_cast<int>(Cap::Round)}, {L"四角", static_cast<int>(Cap::Square)}, {L"切り落とし", static_cast<int>(Cap::Butt)}, {nullptr, 0}};
inline FILTER_ITEM_SELECT::ITEM join_list[] = {
    {L"マイター", static_cast<int>(Join::Miter)}, {L"丸", static_cast<int>(Join::Round)}, {L"ベベル", static_cast<int>(Join::Bevel)}, {nullptr, 0}};
inline FILTER_ITEM_SELECT::ITEM pen_list[] = {{L"丸", static_cast<int>(PenChoice::Round)}, {L"平", static_cast<int>(PenChoice::Flat)}, {nullptr, 0}};
inline FILTER_ITEM_SELECT::ITEM space_pen_list[] = {
    {L"丸", static_cast<int>(PenChoice::Round)}, {L"平", static_cast<int>(PenChoice::Flat)}, {L"球", static_cast<int>(PenChoice::Ball)}, {nullptr, 0}};
inline FILTER_ITEM_SELECT::ITEM width_mode_list[] = {{L"一定", static_cast<int>(WidthMode::Constant)},
                                                     {L"始終", static_cast<int>(WidthMode::Ends)},
                                                     {L"始中終", static_cast<int>(WidthMode::Three)},
                                                     {L"プロファイル", static_cast<int>(WidthMode::Profile)},
                                                     {nullptr, 0}};
inline FILTER_ITEM_SELECT::ITEM width_profile_list[] = {{L"涙", static_cast<int>(WidthProfile::Tear)},      {L"葉", static_cast<int>(WidthProfile::Leaf)},
                                                        {L"筆", static_cast<int>(WidthProfile::Brush)},     {L"両端細", static_cast<int>(WidthProfile::Tapered)},
                                                        {L"先太", static_cast<int>(WidthProfile::Swell)},   {L"脈", static_cast<int>(WidthProfile::Pulse)},
                                                        {nullptr, 0}};
inline FILTER_ITEM_SELECT::ITEM along_list[] = {{L"パス全体", static_cast<int>(Along::Whole)}, {L"見えている範囲", static_cast<int>(Along::Visible)}, {L"破線ごと", static_cast<int>(Along::Dash)}, {nullptr, 0}};
inline FILTER_ITEM_SELECT::ITEM basis_list[] = {{L"パス全体", static_cast<int>(Basis::Whole)},
                                                {L"見えている範囲", static_cast<int>(Basis::Visible)},
                                                {L"破線ごと", static_cast<int>(Basis::Dash)},
                                                {L"画面のX", static_cast<int>(Basis::ScreenX)},
                                                {L"画面のY", static_cast<int>(Basis::ScreenY)},
                                                {nullptr, 0}};
inline FILTER_ITEM_SELECT::ITEM space_basis_list[] = {{L"パス全体", static_cast<int>(Basis::Whole)},
                                                      {L"見えている範囲", static_cast<int>(Basis::Visible)},
                                                      {L"破線ごと", static_cast<int>(Basis::Dash)},
                                                      {L"画面のX", static_cast<int>(Basis::ScreenX)},
                                                      {L"画面のY", static_cast<int>(Basis::ScreenY)},
                                                      {L"奥行きZ", static_cast<int>(Basis::Depth)},
                                                      {nullptr, 0}};
inline FILTER_ITEM_SELECT::ITEM mix_list[] = {{L"Oklab", static_cast<int>(ColorMix::Oklab)}, {L"OkLCh", static_cast<int>(ColorMix::Oklch)},
                                              {L"リニアRGB", static_cast<int>(ColorMix::Linear)}, {L"sRGB", static_cast<int>(ColorMix::Srgb)},
                                              {L"HSL", static_cast<int>(ColorMix::Hsl)}, {nullptr, 0}};
inline FILTER_ITEM_SELECT::ITEM quality_list[] = {{L"自動", static_cast<int>(Quality::Auto)},
                                                  {L"プレビュー", static_cast<int>(Quality::Preview)},
                                                  {L"最高", static_cast<int>(Quality::Best)},
                                                  {nullptr, 0}};
inline FILTER_ITEM_SELECT::ITEM order_list[] = {{L"同時", static_cast<int>(OrderMode::Together)},
                                                {L"順番", static_cast<int>(OrderMode::InTurn)},
                                                {L"ランダム", static_cast<int>(OrderMode::Random)},
                                                {nullptr, 0}};
inline FILTER_ITEM_SELECT::ITEM order_unit_list[] = {{L"文字・形ごと", static_cast<int>(OrderUnit::Letter)}, {L"線ごと", static_cast<int>(OrderUnit::Line)}, {nullptr, 0}};

inline constexpr int kPreviewBlur = 8;  // プレビューで重ねる数

// 今の値で描く線。リピーターの「時間」では、これがコピーごとに変わる
struct Look {
    StrokeStyle style;
    Layout layout;
    Ribbon ribbon;
    Deform deform;
    double half = 0;  // 太さの半分 (px)
    double wide = 1;  // 太さのモードの、一番太い所の倍率
    // 立体 (docs/s6-3d.md)
    Facing facing = Facing::Plane;
    double fade_near = 0, fade_far = 0;
    // 塗りと端の飾り (docs/s8-paint-marks-brush.md)
    MarkLook mark;
    bool painted = false;
    FillSync sync = FillSync::WithLine;
};

// 名前と選択肢の番号はプロジェクトに保存されるキーになる (docs/PROJECT.md 6.1)
struct LookItems {
    // with_space = 立体の項目を出す (メディアオブジェクト)。「輪郭ストローク」は平らなまま (docs/s6-3d.md)
    explicit LookItems(bool with_space);

    FILTER_ITEM_GROUP group_line{L"線"};
    FILTER_ITEM_SELECT draw_style_item{L"描き方", static_cast<int>(DrawStyle::Crisp), draw_style_list};
    FILTER_ITEM_TRACK width_item{L"太さ", 20.0, 0.0, 2000.0, 0.1, nullptr, 0.25};
    FILTER_ITEM_SELECT start_cap_item{L"始点の端", static_cast<int>(Cap::Round), cap_list};
    FILTER_ITEM_SELECT end_cap_item{L"終点の端", static_cast<int>(Cap::Round), cap_list};
    FILTER_ITEM_SELECT join_item{L"角", static_cast<int>(Join::Round), join_list};
    FILTER_ITEM_TRACK miter_limit_item{L"角の限界", 4.0, 1.0, 20.0, 0.01};
    FILTER_ITEM_SELECT pen_item{L"ペン", static_cast<int>(Pen::Round), pen_list};
    FILTER_ITEM_TRACK twist_start_item{L"始点のねじれ", 0.0, -3600.0, 3600.0, 0.1, nullptr, 0.1};
    FILTER_ITEM_TRACK twist_end_item{L"終点のねじれ", 0.0, -3600.0, 3600.0, 0.1, nullptr, 0.1};
    FILTER_ITEM_TRACK opacity_item{L"不透明度", 100.0, 0.0, 100.0, 0.1};

    // ここから下は「グループ::名前」。画面には :: の後ろだけが出る
    // 「描き方」が「やわらか」のときだけ出る (docs/s7-soft-deform.md)
    FILTER_ITEM_GROUP group_soft{L"やわらか"};
    FILTER_ITEM_TRACK soft_blur_item{L"やわらか::ぼかし", 100.0, 0.0, 100.0, 0.1};
    FILTER_ITEM_TRACK soft_inner_item{L"やわらか::内部", 100.0, 0.0, 100.0, 0.1};
    FILTER_ITEM_TRACK soft_hue_item{L"やわらか::薄い所の色相", 0.0, -360.0, 360.0, 0.1};
    FILTER_ITEM_TRACK soft_saturation_item{L"やわらか::薄い所の彩度", 0.0, 0.0, 100.0, 0.1};
    FILTER_ITEM_TRACK soft_light_item{L"やわらか::濃い所の明るさ", 0.0, 0.0, 100.0, 0.1};

    FILTER_ITEM_GROUP group_width{L"太さ"};
    FILTER_ITEM_SELECT width_mode_item{L"太さ::モード", static_cast<int>(WidthMode::Constant), width_mode_list};
    FILTER_ITEM_TRACK width_start_item{L"太さ::始点", 100.0, 0.0, 1000.0, 0.1, nullptr, 0.2};
    FILTER_ITEM_TRACK width_middle_item{L"太さ::中間", 100.0, 0.0, 1000.0, 0.1, nullptr, 0.2};
    FILTER_ITEM_TRACK width_middle_at_item{L"太さ::中間の位置", 50.0, 1.0, 99.0, 0.1};
    FILTER_ITEM_TRACK width_end_item{L"太さ::終点", 0.0, 0.0, 1000.0, 0.1, nullptr, 0.2};
    FILTER_ITEM_SELECT width_profile_item{L"太さ::プロファイル", static_cast<int>(WidthProfile::Tear), width_profile_list};
    FILTER_ITEM_SELECT width_along_item{L"太さ::範囲", static_cast<int>(Along::Whole), along_list};

    FILTER_ITEM_GROUP group_color{L"色"};
    ColorList color_item{L"色", FILTER_ITEM_COLOR_LIST_FLAG::USE_POSITION | FILTER_ITEM_COLOR_LIST_FLAG::USE_ALPHA_CHANNEL,
                         PIXEL_RGBA::FROM_CODE(0xffffff)};
    // オンなら、リストの位置を使わず、色の数で等間隔に並べる。色を足すたびに位置を直さなくてよい
    FILTER_ITEM_CHECK color_even_item{L"色::等間隔", true};
    FILTER_ITEM_SELECT color_basis_item{L"色::基準", static_cast<int>(Basis::Whole), basis_list};
    FILTER_ITEM_TRACK color_offset_item{L"色::オフセット", 0.0, -10000.0, 10000.0, 0.01, nullptr, 0.02};
    FILTER_ITEM_TRACK color_repeat_item{L"色::繰り返し", 1.0, 0.0, 100.0, 0.01, nullptr, 0.1};
    FILTER_ITEM_CHECK color_mirror_item{L"色::ミラー", false};
    FILTER_ITEM_CHECK color_loop_item{L"色::ループ", false};
    FILTER_ITEM_TRACK color_blend_item{L"色::ブレンド", 100.0, 0.0, 100.0, 0.1};
    FILTER_ITEM_SELECT color_mix_item{L"色::補間", static_cast<int>(ColorMix::Oklab), mix_list};
    FILTER_ITEM_TRACK color_hue_item{L"色::色相", 0.0, -3600.0, 3600.0, 0.1, nullptr, 0.1};
    FILTER_ITEM_TRACK color_glow_item{L"色::発光", 0.0, 0.0, 20.0, 0.01, L"なし", 0.5};

    FILTER_ITEM_GROUP group_trim{L"トリム"};
    FILTER_ITEM_TRACK trim_start_item{L"トリム::開始", 0.0, 0.0, 100.0, 0.01};
    FILTER_ITEM_TRACK trim_end_item{L"トリム::終了", 100.0, 0.0, 100.0, 0.01};
    FILTER_ITEM_TRACK trim_offset_item{L"トリム::オフセット", 0.0, -10000.0, 10000.0, 0.01, nullptr, 0.02};
    FILTER_ITEM_CHECK trim_loop_item{L"トリム::ループ", true};
    // 線が何本もあるとき (文字など) の、描く順番
    FILTER_ITEM_SELECT order_item{L"トリム::順番", static_cast<int>(OrderMode::Together), order_list};
    FILTER_ITEM_SELECT order_unit_item{L"トリム::単位", static_cast<int>(OrderUnit::Letter), order_unit_list};
    FILTER_ITEM_TRACK order_shift_item{L"トリム::ずらし", 100.0, 0.0, 100.0, 0.1};
    FILTER_ITEM_TRACK order_seed_item{L"トリム::シード", 0.0, 0.0, 9999.0, 1.0};

    FILTER_ITEM_GROUP group_draw{L"描画", false};
    FILTER_ITEM_SELECT quality_item{L"品質", static_cast<int>(Quality::Auto), quality_list};
    // 内蔵モーションブラー (docs/s8-paint-marks-brush.md)。このオブジェクトの項目と「軌跡」の動きだけがぶれる
    FILTER_ITEM_CHECK blur_item{L"モーションブラー", false};
    FILTER_ITEM_TRACK shutter_item{L"シャッター", 180.0, 0.0, 720.0, 0.1};  // 360 = 1 フレームの間ずっと
    FILTER_ITEM_TRACK blur_count_item{L"回数", 32.0, 2.0, 128.0, 1.0};      // 「最高」で重ねる数。プレビューは kPreviewBlur まで
    FILTER_ITEM_CHECK log_item{L"ログ出力", false};

    PaintItems paint;
    BrushItems brush;  // 描く前に load() を呼んでおく
    DeformItems deform;
    RepeatItems repeat;
    SpaceItems space;  // 立体の項目を出さないときは、初めの値のまま

    // 値を読む
    Look read(const Values& v) const;
    Gradient gradient(const Values& v) const;
    Gradient paint_gradient() const { return paint.gradient(color_mix()); }
    float color_offset(const Values& v) const;
    // 色の置き方。area = 線の全体が入る範囲 (画面の X・Y が基準のとき、その端から端まで)
    expand::ColorLook color_look(const Values& v, const Bounds& area) const;
    ColorMix color_mix() const { return static_cast<ColorMix>(std::clamp(color_mix_item.value, 0, kColorMixCount - 1)); }
    bool soft() const { return draw_style_item.value == static_cast<int>(DrawStyle::Soft); }
    bool best_quality() const;  // 「最高」で描くか。「自動」は、書き出しのときだけ
    // モーションブラーで重ねる時間 (今から何フレーム後か)。使わないときは、0 の 1 つだけ
    std::vector<double> blur_times(bool best) const;
    std::wstring label(const Look& look) const;         // ログ用
    std::wstring color_label(const Gradient& g) const;  // ログ用。色の並びの値を全部 (本体が色を足したときの位置も分かる)

    void add_to(std::vector<void*>& items);
    void add_hides(std::vector<void*>& items);

private:
    bool with_space_;
};

// ファイルの出力中かどうかを知るために使う
void look_items_set_edit(EDIT_HANDLE* edit);

}  // namespace stroke::host
