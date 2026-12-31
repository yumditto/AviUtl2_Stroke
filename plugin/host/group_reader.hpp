#pragma once
// ほかのオブジェクトに効いているグループ制御の動きを読む (docs/s5-sources.md)
//
// 本体の get_output_image_param() は、グループ制御の動きを含まない (2026/12/31 に実機で確認)。get_group_matrix() は
// 自分に効いている分しか答えないので、上のレイヤーにある「グループ制御」の値を、時間をずらして読む
#include "aviutl2_sdk.hpp"

#include <vector>

#include "stroke/trail.hpp"

namespace stroke::host {

class GroupReader {
public:
    // layer = 動きを読むオブジェクトのレイヤー (0 から)、now = 今のフレーム (シーンの)
    GroupReader(const FILTER_PROC_VIDEO& video, int layer, int now);

    // object の frame の時点での場所に、効いているグループ制御を全部掛ける。
    // 自分にも効いているものは、本体がこのあと線にも掛けるので、その分を先に戻しておく
    Vec3 place(OBJECT_HANDLE object, int frame, const Vec3& at);

    int count() const { return most_; }                                // 一度に効いていた数 (ログ用)
    int shared() const { return static_cast<int>(shared_.size()); }    // そのうち、自分にも効いているもの

private:
    // 1 つのレイヤーで、from 〜 to の間にあるもの
    struct Slot {
        int from = 0, to = -1;
        OBJECT_HANDLE group = nullptr;  // グループ制御でなければ nullptr
        int layers = 0;                 // 対象レイヤー数 (0 = 下の全部)
        bool follows = false;           // さらに上のグループ制御も効くか
    };
    const Slot& slot(int layer, int frame);
    // 効いているグループ制御。近い (内側の) 順
    void find(int frame, std::vector<OBJECT_HANDLE>& out);
    GroupMove read(OBJECT_HANDLE group, int frame) const;

    EDIT_SECTION* edit_ = nullptr;  // 本体が古くて読めないときは nullptr
    int layer_ = 0;
    std::vector<Slot> slots_;
    std::vector<OBJECT_HANDLE> found_;
    std::vector<GroupMove> shared_;  // 自分にも効いているものの、今の値。外側の順
    int most_ = 0;
};

}  // namespace stroke::host
