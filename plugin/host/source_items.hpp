#pragma once
// 「線の元」の項目とボタン: 種類・図形・形 1〜8 (docs/s3-path-edit.md)
#include "aviutl2_sdk.hpp"

#include <string>
#include <vector>

#include "stroke/path.hpp"
#include "stroke/path_data.hpp"
#include "stroke/shapes.hpp"
#include "values.hpp"

namespace stroke::host {

inline constexpr int kShapeSlots = 8;  // 形 1〜8

// 今の項目の値から決まる、線の元
struct LineSource {
    bool is_shape = false;
    Path line;                    // 描く線。「形」が半端な値なら、2 つの形の間
    std::wstring label;           // ログ用 (図形の名前か、形の番号)
    std::wstring warning;         // 読めない形があったとき
    // プレビューで直せる形 (「形」に一番近い番号)
    bool editable = false;
    int slot = 0;                 // 0〜7
    int origin = 0;               // その形の中身がある所。まだ作っていない形は、手前の形と同じに見える
    PathData path;                // その形の中身。flags には「閉じる」が入っている
};
LineSource read_line_source();

// 線の形を決めるトラックバーの値。リピーターの「時間」で、コピーごとに読む。同じなら、同じ線になる
struct SourceValues {
    bool is_shape = false;
    ShapeParams shape;
    double morph = 0;  // 0〜7
    bool operator==(const SourceValues&) const = default;
};
SourceValues source_values(const Values& v);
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
