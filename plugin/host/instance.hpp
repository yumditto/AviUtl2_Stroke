#pragma once
// 効果 1 つごとに持つもの (FLAG_USERDATA)
#include <string>

namespace stroke::host {

struct Instance {
    bool log = false;         // 最後に描いたときの「ログ出力」
    std::wstring last_line;   // 同じ行を何度も出さないため
    std::wstring last_warning;
    std::wstring last_drag;
};

}  // namespace stroke::host
