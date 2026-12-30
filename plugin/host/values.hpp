#pragma once
// トラックバーの値を読む。ふつうは今の値、リピーターの「時間」では前の時間の値 (docs/s4-dash-repeater.md)
#include "aviutl2_sdk.hpp"

#include <map>

namespace stroke::host {

class Values {
public:
    Values() = default;  // 今の値

    double operator()(const FILTER_ITEM_TRACK& item) const;

private:
    friend class PastValues;
    class PastValues* past_ = nullptr;
    double frame_ = 0;
};

// 前の時間の値を本体に聞く。動く設定になっていない項目は聞かない
class PastValues {
public:
    explicit PastValues(const FILTER_PROC_VIDEO& video);
    // delay 秒だけ前 (負なら後) の値。オブジェクトの始まりと終わりで止まる
    Values at(double delay);
    bool failed() const { return failed_; }  // 読めない項目があった (今の値を使った)

private:
    friend class Values;
    double read(const FILTER_ITEM_TRACK& item, double frame);

    EDIT_SECTION* edit_ = nullptr;
    EFFECT_HANDLE effect_ = nullptr;
    double now_ = 0, last_ = 0, rate_ = 60;
    std::map<const FILTER_ITEM_TRACK*, bool> moving_;
    bool failed_ = false;
};

}  // namespace stroke::host
