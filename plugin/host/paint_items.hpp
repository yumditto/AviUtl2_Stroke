#pragma once
// 「端の飾り」と「塗り」の項目 (docs/s8-paint-marks-brush.md)
#include "aviutl2_sdk.hpp"

#include <string>
#include <vector>

#include "stroke/canvas.hpp"
#include "stroke/gradient.hpp"
#include "stroke/paint.hpp"
#include "stroke_renderer.hpp"
#include "values.hpp"

namespace stroke::host {

using ColorList = FILTER_ITEM_COLOR_LIST<kMaxColors>;
// 色リストの今の値
void read_colors(const ColorList& list, Gradient& g);

// 塗りの色の並べ方。番号はプロジェクトに保存されるので、変えない
enum class PaintShape : int { Linear = 0, Round = 1 };

inline FILTER_ITEM_SELECT::ITEM mark_list[] = {{L"なし", static_cast<int>(MarkKind::None)},        {L"矢印", static_cast<int>(MarkKind::Arrow)},
                                               {L"開いた矢印", static_cast<int>(MarkKind::OpenArrow)}, {L"丸", static_cast<int>(MarkKind::Circle)},
                                               {L"四角", static_cast<int>(MarkKind::Square)},      {L"ひし形", static_cast<int>(MarkKind::Diamond)},
                                               {L"バー", static_cast<int>(MarkKind::Bar)},         {L"SVG", static_cast<int>(MarkKind::Svg)},
                                               {nullptr, 0}};
inline FILTER_ITEM_SELECT::ITEM paint_shape_list[] = {{L"直線", static_cast<int>(PaintShape::Linear)}, {L"円形", static_cast<int>(PaintShape::Round)}, {nullptr, 0}};
inline FILTER_ITEM_SELECT::ITEM fill_sync_list[] = {{L"線と一緒に広がる", static_cast<int>(FillSync::WithLine)},
                                                    {L"だんだん濃くなる", static_cast<int>(FillSync::Fade)},
                                                    {L"いつも全部", static_cast<int>(FillSync::Always)},
                                                    {nullptr, 0}};

struct PaintItems {
    FILTER_ITEM_GROUP group_mark{L"端の飾り", false};
    FILTER_ITEM_SELECT start_item{L"端の飾り::始点", static_cast<int>(MarkKind::None), mark_list};
    FILTER_ITEM_SELECT end_item{L"端の飾り::終点", static_cast<int>(MarkKind::None), mark_list};
    FILTER_ITEM_TRACK size_item{L"端の飾り::大きさ", 300.0, 0.0, 5000.0, 0.1, nullptr, 0.2};  // 線の太さに対する割合
    FILTER_ITEM_CHECK along_item{L"端の飾り::線に沿う", true};
    FILTER_ITEM_TRACK angle_item{L"端の飾り::回転", 0.0, -3600.0, 3600.0, 0.1, nullptr, 0.1};
    FILTER_ITEM_FILE svg_item{L"端の飾り::SVG", L"", L"SVG (*.svg)\0*.svg\0"};

    FILTER_ITEM_GROUP group_paint{L"塗り", false};
    FILTER_ITEM_CHECK paint_item{L"塗り::塗る", false};
    ColorList color_item{L"塗り::色", FILTER_ITEM_COLOR_LIST_FLAG::USE_POSITION | FILTER_ITEM_COLOR_LIST_FLAG::USE_ALPHA_CHANNEL, PIXEL_RGBA::FROM_CODE(0x3c8cff)};
    FILTER_ITEM_CHECK even_item{L"塗り::等間隔", true};
    FILTER_ITEM_SELECT shape_item{L"塗り::グラデーション", static_cast<int>(PaintShape::Linear), paint_shape_list};
    FILTER_ITEM_TRACK turn_item{L"塗り::角度", 0.0, -3600.0, 3600.0, 0.1, nullptr, 0.1};  // 0 = 上から下へ
    FILTER_ITEM_TRACK opacity_item{L"塗り::不透明度", 100.0, 0.0, 100.0, 0.1};
    FILTER_ITEM_SELECT sync_item{L"塗り::トリム", static_cast<int>(FillSync::WithLine), fill_sync_list};

    MarkLook marks(const Values& v) const;  // svg は入らない
    bool uses_svg() const { return start_item.value == static_cast<int>(MarkKind::Svg) || end_item.value == static_cast<int>(MarkKind::Svg); }
    bool painted(const Values& v) const { return paint_item.value && v(opacity_item) > 0.0; }
    FillSync sync() const { return static_cast<FillSync>(std::clamp(sync_item.value, 0, 2)); }
    Gradient gradient(ColorMix mix) const;
    // 塗りの色の置き方。area = 線の全体が入る範囲
    render::PaintLook look(const Values& v, const Bounds& area, const Ramp& ramp) const;
    std::wstring label() const;  // ログ用

    void add_to(std::vector<void*>& items);
    void add_hides(std::vector<void*>& items);
};

}  // namespace stroke::host
