#include "brush_items.hpp"

#include <cmath>
#include <numbers>

#include "log.hpp"

namespace stroke::host {

namespace {

using Hide = FILTER_ITEM_HIDE_RULE;
constexpr auto kEqual = Hide::OPERATOR::EQUAL;
constexpr auto kOther = Hide::OPERATOR::NOT_EQUAL;
constexpr wchar_t kSource[] = L"画像ブラシ::種類";
constexpr wchar_t kFit[] = L"画像ブラシ::貼り方";
constexpr int kNone = static_cast<int>(BrushSource::None);
constexpr int kPlace = static_cast<int>(BrushFit::Place);
Hide hides[] = {
    {L"画像ブラシ::ファイル", kSource, kOther, static_cast<int>(BrushSource::File)},
    {L"画像ブラシ::レイヤー", kSource, kOther, static_cast<int>(BrushSource::Layer)},
    {kFit, kSource, kEqual, kNone},
    {L"画像ブラシ::長さ", kSource, kEqual, kNone},
    {L"画像ブラシ::長さ", kFit, kEqual, static_cast<int>(BrushFit::Stretch)},
    {L"画像ブラシ::間隔", kSource, kEqual, kNone},
    {L"画像ブラシ::間隔", kFit, kOther, kPlace},
    {L"画像ブラシ::ずらし", kSource, kEqual, kNone},
    {L"画像ブラシ::線に沿う", kSource, kEqual, kNone},
    {L"画像ブラシ::線に沿う", kFit, kOther, kPlace},
    {L"画像ブラシ::回転", kSource, kEqual, kNone},
    {L"画像ブラシ::回転", kFit, kOther, kPlace},
    {L"画像ブラシ::範囲", kSource, kEqual, kNone},
    // 画像ブラシでは使わない項目
    {L"描き方", kSource, kOther, kNone},
    {L"始点の端", kSource, kOther, kNone},
    {L"終点の端", kSource, kOther, kNone},
    {L"破線::端", kSource, kOther, kNone},
    {L"やわらか", kSource, kOther, kNone},
    {L"やわらか::ぼかし", kSource, kOther, kNone},
    {L"やわらか::内部", kSource, kOther, kNone},
    {L"やわらか::薄い所の色相", kSource, kOther, kNone},
    {L"やわらか::薄い所の彩度", kSource, kOther, kNone},
    {L"やわらか::濃い所の明るさ", kSource, kOther, kNone},
};

constexpr wchar_t kResource[] = L"resource:stroke_brush";  // 描き終わると、本体が捨てる

}  // namespace

void BrushItems::load(FILTER_PROC_VIDEO& video, std::wstring& warning) {
    picture = {};
    const auto source = static_cast<BrushSource>(source_item.value);
    std::wstring from, name;
    if (source == BrushSource::File) {
        const std::wstring file = file_item.value ? file_item.value : L"";
        if (file.empty()) {
            warning += L"「画像ブラシ」の画像ファイルを選んでください。選ぶまでは、ふつうの線で描きます。";
            return;
        }
        from = L"image:" + file;
        name = L"の画像ファイル (" + file + L")";
    } else if (source == BrushSource::Layer) {
        const int layer = static_cast<int>(std::lround(layer_item.value));
        if (layer == video.object->layer + 1) {
            warning += L"「画像ブラシ」に、自分のレイヤーは選べません。ふつうの線で描きます。";
            return;
        }
        from = format(L"layer:%d+", layer);  // + = そのオブジェクトに付いた効果も入れる
        name = format(L"のレイヤー %d の絵", layer);
    } else {
        return;
    }
    ID3D11Texture2D* image = nullptr;
    if (video.copy_image_resource && video.get_image_resource_texture2d && video.copy_image_resource(kResource, from.c_str())) {
        image = video.get_image_resource_texture2d(kResource);
    }
    int width = 0, height = 0;
    if (!image || !video.get_image_resource_size || !video.get_image_resource_size(kResource, &width, &height) || width <= 0 || height <= 0) {
        warning += L"「画像ブラシ」" + name + L"を読めないので、ふつうの線で描きます。";
        return;
    }
    picture = {image, width, height, true};
}

BrushLook BrushItems::look(const Values& v, double width) const {
    BrushLook b;
    b.on = true;
    b.fit = static_cast<BrushFit>(std::clamp(fit_item.value, 0, kBrushFitCount - 1));
    b.along = static_cast<Along>(std::clamp(along_item.value, 0, 2));
    b.width = width;
    b.length = width * picture.width / std::max(picture.height, 1) * std::max(v(length_item), 0.0) / 100.0;
    b.pitch = b.length * std::max(v(pitch_item), 0.0) / 100.0;
    b.shift = v(shift_item) / 100.0;
    b.follow = follow_item.value;
    b.angle = std::remainder(v(angle_item), 360.0) * std::numbers::pi / 180.0;
    return b;
}

std::wstring BrushItems::label() const {
    if (source_item.value == kNone) return {};
    std::wstring s = format(L" 画像ブラシ=%ls", brush_source_list[std::clamp(source_item.value, 0, 2)].name);
    if (source_item.value == static_cast<int>(BrushSource::Layer)) s += format(L"%.0f", layer_item.value);
    if (!on()) return s + L"(絵が無い)";
    return s + format(L"(%dx%d %ls 長さ%.1f 間隔%.1f ずらし%.1f %ls %.1f° %ls)", picture.width, picture.height, brush_fit_list[std::clamp(fit_item.value, 0, 2)].name, length_item.value,
                      pitch_item.value, shift_item.value, follow_item.value ? L"線に沿う" : L"向き固定", angle_item.value, brush_along_list[std::clamp(along_item.value, 0, 2)].name);
}

void BrushItems::add_to(std::vector<void*>& items) {
    items.insert(items.end(), {&group, &source_item, &file_item, &layer_item, &fit_item, &length_item, &pitch_item, &shift_item, &follow_item, &angle_item, &along_item});
}

void BrushItems::add_hides(std::vector<void*>& items) {
    for (Hide& h : hides) items.push_back(&h);
}

}  // namespace stroke::host
