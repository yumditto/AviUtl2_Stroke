#pragma once
// 仮の本体。AviUtl2 の代わりに stroke.aux2 を読み込み、項目の値を渡して描かせる。
// 本物と同じかどうかは分からないので、ここで通っても「実機で確認済み」とは書かない (docs/AI_RULES.md)
#include "aviutl2_sdk.hpp"

#include <d3d11_1.h>
#include <wrl/client.h>

#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "../host/anchors.hpp"
#include "fake_space.hpp"
#include "stroke/trail.hpp"
#include "stroke/path_data.hpp"

namespace stroke::host_test {

struct Pixel {
    float r = 0, g = 0, b = 0, a = 0;
};

struct Picture {
    int width = 0, height = 0;
    std::vector<Pixel> pixels;
    const Pixel& at(int x, int y) const { return pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)]; }
};

// 画像を GPU から読み戻す。読めなければ空
Picture read_back(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11Texture2D* image);

// 本体のタイムラインにある、ほかのオブジェクト。フレームはシーンの番号
struct Mover {
    int layer = 0;  // 0 から
    int start = 0, end = 0;
    std::function<Vec3(double)> place;
};

// ほかのレイヤーにあるグループ制御
struct FakeGroup {
    int layer = 0;  // 0 から
    int start = 0, end = 0;
    int layers = 0;  // 対象レイヤー数 (0 = 下の全部)
    std::function<GroupMove(double)> place;
    bool follows = true;  // さらに上のグループ制御の対象か
};

// 仮の本体が登録を受け取る効果
enum class Effect { Media = 0, Outline = 1 };

struct Anchor {
    int index = 0;
    float x = 0, y = 0, z = 0;  // プラグインが渡した座標
    int flag = 0;
    void (*callback)(ANCHOR_SECTION*) = nullptr;
    std::vector<char> param;    // set_anchor_move_point_param() で渡されたデータの写し
};

// 動かせない印: 線・色つきの点
struct AnchorLine {
    float x0 = 0, y0 = 0, z0 = 0, x1 = 0, y1 = 0, z1 = 0;
    bool colored = false;  // 指定色の破線。false なら既定色の線
    PIXEL_RGBA color{};
};
struct AnchorDot {
    float x = 0, y = 0, z = 0;
    int flag = 0;
    PIXEL_RGBA color{};
};

struct Frame {
    bool ok = false;              // func_proc_video の戻り値
    Picture picture;              // 描いた画像 (画像が無ければ空)
    OBJECT_IMAGE_PARAM param{};   // 描いた後の座標
    std::vector<Anchor> anchors;
    std::vector<AnchorLine> lines;
    std::vector<AnchorDot> dots;
    std::vector<VECTOR_XYZ> targets;  // 吸着先
    // 画像の左上の、オブジェクトの原点から見た座標
    float left() const { return param.x - param.cx - static_cast<float>(picture.width) * 0.5f; }
    float top() const { return param.y - param.cy - static_cast<float>(picture.height) * 0.5f; }
    // アンカーがプレビューに出る場所。本体はアンカーにも座標と中心座標を効かせる (2026/12/29 に実機で確認。docs/s0-foundation.md)
    float anchor_x(const Anchor& a) const { return param.x - param.cx + a.x; }
    float anchor_y(const Anchor& a) const { return param.y - param.cy + a.y; }

    // 番号で探す。無ければ nullptr
    const Anchor* find(int index) const;
    const Anchor* find(host::Grab kind, int i = 0) const { return find(static_cast<int>(kind) * host::kGrabStep + i); }
    int count(host::Grab kind) const;  // その種類の印の数
    int points() const { return count(host::Grab::Point); }
};

class FakeHost {
public:
    bool load(const std::wstring& plugin, std::string& error);
    void unload();

    // どちらの効果を動かすか。初めはメディアオブジェクト。項目の名前は、選んだ効果の中から探す
    void use(Effect effect);
    FILTER_PLUGIN_TABLE* table() const { return table_; }
    DWORD required_version() const { return required_version_; }
    ID3D11Device* device() const { return device_.Get(); }
    ID3D11DeviceContext* context() const { return context_.Get(); }

    // 項目を名前で探す。無ければ nullptr
    template <typename T>
    T* item(const wchar_t* name) const {
        return static_cast<T*>(find(name));
    }
    // 保存データの差し替え (プロジェクトを開いたとき・別のオブジェクトを描くとき)
    void set_data(const wchar_t* name, void* data, int size);

    Frame render(bool with_anchor = true);
    // 画像 (乗算済み α) を持っているオブジェクトに付いたフィルタ効果として描く。start = 描く前の座標
    Frame render_on(const Picture& image, const OBJECT_IMAGE_PARAM& start = {0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1});
    // start で index 番のアンカーをつかみ、マウスを (x, y) まで動かす。x, y はオブジェクトの原点から見た場所。
    // 本体が渡す座標は「つかんだ座標 + マウスの動き」で、ドラッグ中に中心座標が変わっても、つかんだときのまま (2026/12/29 に実機で確認)
    // 同じ start で続けて呼ぶと、1 回のドラッグの続きになる。番号のアンカーが無ければ false
    bool drag(const Frame& start, int index, float x, float y);
    bool drag(const Frame& start, host::Grab kind, int i, float x, float y) { return drag(start, static_cast<int>(kind) * host::kGrabStep + i, x, y); }
    // カメラを回しているとき: 画面の上で、アンカーを (dx, dy) px 動かす。
    // on_plane = 本体が、オブジェクトの面の上の動きとして渡す本体か。false なら、画面と平行に動かしたものとして渡す (どちらかは実機で未確認)
    bool drag_on_screen(const Frame& start, host::Grab kind, int i, double dx, double dy, bool on_plane);
    // ドラッグ中に押しているキー
    void hold(bool shift, bool alt);
    // ダイアログのボタンを押す。ボタンが無ければ false
    bool press(const wchar_t* name);
    int writes = 0;  // ボタンの処理が、値を書き換えた回数

    // オブジェクトが持つ保存データ (形1〜形8)
    PathData& data(int slot) { return data_[slot]; }
    // 項目を全部、初めの値に戻す
    void reset();

    // 本体の状態 (EDIT_HANDLE::EDIT_STATE_…)。ファイル出力中のまね
    int edit_state = EDIT_HANDLE::EDIT_STATE_EDIT;

    // 今のフレームと、トラックバーの動き (名前, フレーム) → 値。入っている項目だけが「動く設定」になる
    int frame = 0;
    std::map<std::wstring, std::function<double(double)>> moves;
    int asked = 0;         // 前の時間の値を聞かれた回数
    bool no_past = false;  // 前の時間の値を返さない本体のまね

    // 軌跡で読まれる、ほかのオブジェクト。自分はレイヤー 5 (0 からの番号で 4) の、シーンの 100 フレーム目から 300 フレーム
    std::vector<Mover> movers;
    static constexpr int kOwnLayer = 4, kOwnStart = 100;
    std::vector<FakeGroup> groups;
    std::vector<int> own_groups;     // 自分に効いているグループ制御 (groups の番号。近い順)
    std::vector<int> hidden_layers;  // 表示を消したレイヤー
    bool movers_in_group = true;     // movers がグループ制御の対象か
    int spots_read = 0;  // ほかのオブジェクトの座標を聞かれた回数

    // 本体のモーションブラー・シーンチェンジが、別の時間を参照して描かせているときのまね
    bool reference_frame = false;

    // 本体の 3D 空間
    FakeSpace space;

    // 画像ファイル (パス → 絵) と、ほかのレイヤーの絵 (画面に出る番号、1 から)。絵は乗算済み α
    std::map<std::wstring, Picture> files;
    std::map<int, Picture> layers;
    std::vector<std::wstring> copied;  // copy_image_resource() のコピー元に渡された名前

    // true なら画像を作らない (本体が作れなかったときのまね)
    bool fail_image = false;

    std::vector<std::wstring> log;       // プラグインが出したログ
    std::vector<std::wstring> warnings;

private:
    struct Registered {
        FILTER_PLUGIN_TABLE* table = nullptr;
        void* userdata = nullptr;
        std::vector<std::vector<char>> placed;  // 登録したときの項目 (置いた直後の値)
    };
    void* find(const wchar_t* name, const wchar_t* type = nullptr) const;
    void use_own_data();
    void call_drag(const Anchor& anchor, float x, float y, float z);
    Frame run(bool with_anchor, const OBJECT_IMAGE_PARAM& start, int width, int height);

    std::vector<Registered> effects_;
    std::size_t now_ = 0;
    PathData data_[8];
    HMODULE module_ = nullptr;
    FILTER_PLUGIN_TABLE* table_ = nullptr;
    void* userdata_ = nullptr;
    DWORD required_version_ = 0;
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
};

}  // namespace stroke::host_test
