#pragma once
// トラックバーの値を読む。ふつうは今の値、リピーターの「時間」では前の時間の値 (docs/s4-dash-repeater.md)
#include "aviutl2_sdk.hpp"

#include <map>

namespace stroke::host {

class Values {
public:
    Values() = default;  // 今の値 (時間は 0)

    double operator()(const FILTER_ITEM_TRACK& item) const;
    // リピーターの「時間」でずらす前の値。コピーごとに変えられないもの (頂点シェーダに 1 つだけ渡すものなど) に使う
    double shared(const FILTER_ITEM_TRACK& item) const;
    double seconds() const { return seconds_; }  // オブジェクトの初めからの時間

private:
    friend class PastValues;
    class PastValues* past_ = nullptr;
    double frame_ = 0, seconds_ = 0;
    double base_ = 0;  // ずらす前のフレーム
};

// 前の時間の値を本体に聞く。動く設定になっていない項目は聞かない
class PastValues {
public:
    explicit PastValues(const FILTER_PROC_VIDEO& video);
    // 描く時間を、今から frames フレームだけ後にする (小数も、負もよい)。内蔵モーションブラーで使う
    void move_to(double frames) { shift_ = frames; }
    double shift() const { return shift_; }
    // 描く時間の、delay 秒だけ前 (負なら後) の値。オブジェクトの始まりと終わりで止まる
    Values at(double delay);
    Values now() { return at(0.0); }
    bool moves(const FILTER_ITEM_TRACK& item);  // 動く設定になっているか
    bool readable() const;                      // ほかの時間の値を聞けるか (本体が古いと聞けない)
    bool failed() const { return failed_; }     // 読めない項目があった (今の値を使った)

private:
    friend class Values;
    double read(const FILTER_ITEM_TRACK& item, double frame);

    EDIT_SECTION* edit_ = nullptr;
    EFFECT_HANDLE effect_ = nullptr;
    double now_ = 0, last_ = 0, rate_ = 60, shift_ = 0;
    std::map<const FILTER_ITEM_TRACK*, bool> moving_;
    bool failed_ = false;
};

}  // namespace stroke::host
