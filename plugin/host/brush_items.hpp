#pragma once
// 「画像ブラシ」の項目 (docs/s8-paint-marks-brush.md)
#include "aviutl2_sdk.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "stroke/layout.hpp"
#include "stroke_renderer.hpp"
#include "values.hpp"

namespace stroke::host {

// 画像をどこから持ってくるか。番号はプロジェクトに保存されるので、変えない
enum class BrushSource : int { None = 0, File = 1, Layer = 2 };

inline FILTER_ITEM_SELECT::ITEM brush_source_list[] = {{L"なし", static_cast<int>(BrushSource::None)},
                                                       {L"画像ファイル", static_cast<int>(BrushSource::File)},
                                                       {L"レイヤー", static_cast<int>(BrushSource::Layer)},
                                                       {nullptr, 0}};
inline FILTER_ITEM_SELECT::ITEM brush_fit_list[] = {{L"くり返す", static_cast<int>(BrushFit::Repeat)},
                                                    {L"伸ばす", static_cast<int>(BrushFit::Stretch)},
                                                    {L"並べる", static_cast<int>(BrushFit::Place)},
                                                    {nullptr, 0}};
inline FILTER_ITEM_SELECT::ITEM brush_along_list[] = {
    {L"パス全体", static_cast<int>(Along::Whole)}, {L"見えている範囲", static_cast<int>(Along::Visible)}, {L"破線ごと", static_cast<int>(Along::Dash)}, {nullptr, 0}};

struct BrushItems {
    FILTER_ITEM_GROUP group{L"画像ブラシ", false};
    FILTER_ITEM_SELECT source_item{L"画像ブラシ::種類", static_cast<int>(BrushSource::None), brush_source_list};
    FILTER_ITEM_FILE file_item{L"画像ブラシ::ファイル", L"",
                               L"画像ファイル (*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp;*.tif;*.tiff)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp;*.tif;*.tiff\0"
                               L"すべてのファイル (*.*)\0*.*\0"};
    FILTER_ITEM_TRACK layer_item{L"画像ブラシ::レイヤー", 1.0, 1.0, 1000.0, 1.0, nullptr, 0.05};
    FILTER_ITEM_SELECT fit_item{L"画像ブラシ::貼り方", static_cast<int>(BrushFit::Repeat), brush_fit_list};
    FILTER_ITEM_TRACK length_item{L"画像ブラシ::長さ", 100.0, 1.0, 5000.0, 0.1, nullptr, 0.2};    // 100 = 画像の縦横比のまま
    FILTER_ITEM_TRACK pitch_item{L"画像ブラシ::間隔", 100.0, 1.0, 5000.0, 0.1, nullptr, 0.2};     // 100 = 隣の画像と、ちょうど触れる
    FILTER_ITEM_TRACK shift_item{L"画像ブラシ::ずらし", 0.0, -100000.0, 100000.0, 0.1, nullptr, 0.01};  // 100 = 画像 1 枚分
    FILTER_ITEM_CHECK follow_item{L"画像ブラシ::線に沿う", true};
    FILTER_ITEM_TRACK angle_item{L"画像ブラシ::回転", 0.0, -3600.0, 3600.0, 0.1, nullptr, 0.1};
    FILTER_ITEM_SELECT along_item{L"画像ブラシ::範囲", static_cast<int>(Along::Whole), brush_along_list};

    // 描く前に呼ぶ。画像を本体から受け取って picture に入れる。使わないときや、受け取れないとき (理由を warning に足す) は空になり、ふつうの線で描く
    void load(FILTER_PROC_VIDEO& video, std::wstring& warning);
    bool on() const { return picture.image != nullptr; }
    // width = 線の太さ (px)
    BrushLook look(const Values& v, double width) const;
    std::wstring label() const;  // ログ用

    void add_to(std::vector<void*>& items);
    void add_hides(std::vector<void*>& items);

    render::BrushImage picture;  // 今の絵の画像。描き終わるまで使える
};

}  // namespace stroke::host
