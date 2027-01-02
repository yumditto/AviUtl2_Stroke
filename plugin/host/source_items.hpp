#pragma once
// 「線の元」の項目とボタン: 種類・図形・形 1〜8 (docs/s3-path-edit.md)、テキスト・SVG・軌跡 (docs/s5-sources.md)
#include "aviutl2_sdk.hpp"

#include <memory>
#include <string>
#include <vector>

#include "stroke/path.hpp"
#include "stroke/path_data.hpp"
#include "source_cache.hpp"
#include "values.hpp"

namespace stroke::host {

inline constexpr int kShapeSlots = 8;  // 形 1〜8

// 今の項目の値から決まる、線の元
struct LineSource {
    Path line;                    // 描く線。「形」が半端な値なら、2 つの形の間
    std::wstring label;           // ログ用 (図形の名前、形の番号など)
    std::wstring warning;         // 読めない形があったとき
    double read_ms = 0;           // 「軌跡」を読むのにかかった時間
    // プレビューで直せる形 (「形」に一番近い番号)
    bool editable = false;
    int slot = 0;                 // 0〜7
    int origin = 0;               // その形の中身がある所。まだ作っていない形は、手前の形と同じに見える
    PathData path;                // その形の中身。flags には「閉じる」が入っている
};
// 文字・SVG・軌跡は、読んだものを cache に置く
LineSource read_line_source(const FILTER_PROC_VIDEO& video, SourceCache& cache);

// 線の元が「軌跡」で、線の先が動くとき、times (今から何フレーム後か) ごとの線。ほかのときは空
std::vector<std::shared_ptr<const Path>> trails_around(const FILTER_PROC_VIDEO& video, const std::vector<double>& times);

SourceValues source_values(const Values& v, const SourceCache& cache);
// いくつかのスレッドから同時に呼べる
Path source_line(const SourceValues& values);

// 汎用データの項目。アンカーのコールバックの中では、value が指すデータを書き換えてよい
FILTER_ITEM_DATA<PathData>& slot_item(int slot);
// 直す形のデータ。まだ作っていない形なら、origin の形を写してから返す。読めないデータなら nullptr
PathData* editable_slot(int slot, int origin);

// 項目の並びに足す。隠す条件は最後に置くので、別にもらう
void add_source_items(std::vector<void*>& items);
void add_source_data(std::vector<void*>& items);
void add_source_hides(std::vector<void*>& items);

}  // namespace stroke::host
