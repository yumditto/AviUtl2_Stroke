#include "source_items.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <system_error>

#include "log.hpp"
#include "stroke/morph.hpp"
#include "stroke/path_edit.hpp"
#include "stroke/shapes.hpp"
#include "text_shaper.hpp"
#include "trail_reader.hpp"

namespace stroke::host {

namespace {

void convert_clicked(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR);
void add_clicked(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR);
void remove_clicked(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR);
void smooth_clicked(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR);

// --- 項目。名前と選択肢の番号はプロジェクトに保存されるキーになる (docs/PROJECT.md 6.1) ---
constexpr wchar_t kSource[] = L"種類";
constexpr wchar_t kClosed[] = L"閉じる";
auto group_source = FILTER_ITEM_GROUP(L"線の元");
FILTER_ITEM_SELECT::ITEM source_list[] = {{L"パス", static_cast<int>(Source::Path)}, {L"図形", static_cast<int>(Source::Shape)},
                                          {L"テキスト", static_cast<int>(Source::Text)}, {L"SVG", static_cast<int>(Source::Svg)},
                                          {L"軌跡", static_cast<int>(Source::Trail)}, {nullptr, 0}};
auto source_item = FILTER_ITEM_SELECT(kSource, static_cast<int>(Source::Path), source_list);
auto morph_item = FILTER_ITEM_TRACK(L"形", 1.0, 1.0, kShapeSlots, 0.01);
auto closed_item = FILTER_ITEM_CHECK(kClosed, false);
FILTER_ITEM_SELECT::ITEM shape_list[] = {
    {L"直線", static_cast<int>(ShapeKind::Line)},          //
    {L"円", static_cast<int>(ShapeKind::Circle)},          //
    {L"円弧", static_cast<int>(ShapeKind::Arc)},           //
    {L"角丸四角", static_cast<int>(ShapeKind::Rectangle)}, //
    {L"多角形", static_cast<int>(ShapeKind::Polygon)},     //
    {L"星", static_cast<int>(ShapeKind::Star)},            //
    {L"ハート", static_cast<int>(ShapeKind::Heart)},       //
    {L"波", static_cast<int>(ShapeKind::Wave)},            //
    {L"無限大", static_cast<int>(ShapeKind::Infinity)},    //
    {L"らせん", static_cast<int>(ShapeKind::Helix)},       //
    {nullptr, 0},
};
auto shape_item = FILTER_ITEM_SELECT(L"図形", static_cast<int>(ShapeKind::Circle), shape_list);
auto shape_width_item = FILTER_ITEM_TRACK(L"幅", 400.0, 0.0, 8000.0, 0.1, nullptr, 0.25);
auto shape_height_item = FILTER_ITEM_TRACK(L"高さ", 400.0, 0.0, 8000.0, 0.1, nullptr, 0.25);
auto sides_item = FILTER_ITEM_TRACK(L"角の数", 5.0, kMinSides, kMaxSides, 1.0);
auto corner_item = FILTER_ITEM_TRACK(L"丸み", 0.0, 0.0, 2000.0, 0.1, nullptr, 0.25);
auto inner_item = FILTER_ITEM_TRACK(L"内側", 45.0, 0.0, 100.0, 0.1);
auto start_angle_item = FILTER_ITEM_TRACK(L"開始角", 0.0, -3600.0, 3600.0, 0.1, nullptr, 0.1);
auto sweep_angle_item = FILTER_ITEM_TRACK(L"角度", 270.0, -360.0, 360.0, 0.1);
auto waves_item = FILTER_ITEM_TRACK(L"山の数", 3.0, 0.0, kMaxWaves, 0.01);
auto turns_item = FILTER_ITEM_TRACK(L"巻き数", 3.0, 0.0, kMaxTurns, 0.01);

auto text_item = FILTER_ITEM_TEXT(L"テキスト", L"Stroke");
auto font_item = FILTER_ITEM_FONT(L"フォント", L"Yu Gothic UI");
auto text_size_item = FILTER_ITEM_TRACK(L"テキスト::サイズ", 300.0, 1.0, 4000.0, 0.1, nullptr, 0.25);
auto text_spacing_item = FILTER_ITEM_TRACK(L"テキスト::字間", 0.0, -1000.0, 1000.0, 0.1, nullptr, 0.1);
auto text_leading_item = FILTER_ITEM_TRACK(L"テキスト::行間", 0.0, -1000.0, 1000.0, 0.1, nullptr, 0.1);
FILTER_ITEM_SELECT::ITEM align_list[] = {{L"左", static_cast<int>(TextAlign::Left)}, {L"中央", static_cast<int>(TextAlign::Center)}, {L"右", static_cast<int>(TextAlign::Right)}, {nullptr, 0}};
auto text_align_item = FILTER_ITEM_SELECT(L"テキスト::文字揃え", static_cast<int>(TextAlign::Center), align_list);

auto svg_item = FILTER_ITEM_FILE(L"SVG", L"", L"SVG (*.svg)\0*.svg\0");
auto svg_size_item = FILTER_ITEM_TRACK(L"SVG::大きさ", 600.0, 0.0, 8000.0, 0.1, nullptr, 0.25);

auto trail_layer_item = FILTER_ITEM_TRACK(L"軌跡::レイヤー", 1.0, 1.0, 1000.0, 1.0, nullptr, 0.05);
FILTER_ITEM_SELECT::ITEM trail_range_list[] = {{L"今まで", static_cast<int>(TrailRange::UpToNow)}, {L"全体", static_cast<int>(TrailRange::Whole)}, {nullptr, 0}};
auto trail_range_item = FILTER_ITEM_SELECT(L"軌跡::範囲", static_cast<int>(TrailRange::UpToNow), trail_range_list);
auto trail_length_item = FILTER_ITEM_TRACK(L"軌跡::長さ", 1.0, 0.0, 600.0, 0.01, L"始まりから", 0.05);

// ボタンは隠せない。隠す条件の対象は、値を持つ項目・グループ・セパレーターだけで (filter2.h)、グループを隠してもボタンは残る
// (12/30 に実機で確認)。いつも出したまま 1 つのグループにまとめ、合わないときに押したら、何もしないで理由をログに出す
auto group_button = FILTER_ITEM_GROUP(L"点の操作");
auto add_button = FILTER_ITEM_BUTTON(L"点を追加", add_clicked);
auto remove_button = FILTER_ITEM_BUTTON(L"点を削除", remove_clicked);
auto smooth_button = FILTER_ITEM_BUTTON(L"なめらか", smooth_clicked);
auto convert_button = FILTER_ITEM_BUTTON(L"パスに変換", convert_clicked);

using DataItem = FILTER_ITEM_DATA<PathData>;
DataItem slots[kShapeSlots] = {{L"形1"}, {L"形2"}, {L"形3"}, {L"形4"}, {L"形5"}, {L"形6"}, {L"形7"}, {L"形8"}};

// 使わない項目を隠す。1 つの項目に条件がいくつかあれば、どれかに合うと隠れる
using Hide = FILTER_ITEM_HIDE_RULE;
constexpr auto kOther = Hide::OPERATOR::NOT_EQUAL;
constexpr auto kLess = Hide::OPERATOR::LESS;
constexpr auto kGreater = Hide::OPERATOR::GREATER;
Hide hides[] = {
    {L"形", kSource, kOther, static_cast<int>(Source::Path)},
    {kClosed, kSource, kOther, static_cast<int>(Source::Path)},
    {L"図形", kSource, kOther, static_cast<int>(Source::Shape)},
    {L"幅", kSource, kOther, static_cast<int>(Source::Shape)},
    {L"高さ", kSource, kOther, static_cast<int>(Source::Shape)},
    {L"高さ", L"図形", Hide::OPERATOR::EQUAL, static_cast<int>(ShapeKind::Line)},
    {L"角の数", kSource, kOther, static_cast<int>(Source::Shape)},
    {L"角の数", L"図形", kLess, static_cast<int>(ShapeKind::Polygon)},
    {L"角の数", L"図形", kGreater, static_cast<int>(ShapeKind::Star)},
    {L"丸み", kSource, kOther, static_cast<int>(Source::Shape)},
    {L"丸み", L"図形", kLess, static_cast<int>(ShapeKind::Rectangle)},
    {L"丸み", L"図形", kGreater, static_cast<int>(ShapeKind::Star)},
    {L"内側", kSource, kOther, static_cast<int>(Source::Shape)},
    {L"内側", L"図形", kOther, static_cast<int>(ShapeKind::Star)},
    {L"開始角", kSource, kOther, static_cast<int>(Source::Shape)},
    {L"開始角", L"図形", kOther, static_cast<int>(ShapeKind::Arc)},
    {L"角度", kSource, kOther, static_cast<int>(Source::Shape)},
    {L"角度", L"図形", kOther, static_cast<int>(ShapeKind::Arc)},
    {L"山の数", kSource, kOther, static_cast<int>(Source::Shape)},
    {L"山の数", L"図形", kOther, static_cast<int>(ShapeKind::Wave)},
    {L"巻き数", kSource, kOther, static_cast<int>(Source::Shape)},
    {L"巻き数", L"図形", kOther, static_cast<int>(ShapeKind::Helix)},
    {L"テキスト", kSource, kOther, static_cast<int>(Source::Text)},
    {L"フォント", kSource, kOther, static_cast<int>(Source::Text)},
    {L"テキスト::サイズ", kSource, kOther, static_cast<int>(Source::Text)},
    {L"テキスト::字間", kSource, kOther, static_cast<int>(Source::Text)},
    {L"テキスト::行間", kSource, kOther, static_cast<int>(Source::Text)},
    {L"テキスト::文字揃え", kSource, kOther, static_cast<int>(Source::Text)},
    {L"SVG", kSource, kOther, static_cast<int>(Source::Svg)},
    {L"SVG::大きさ", kSource, kOther, static_cast<int>(Source::Svg)},
    {L"軌跡::レイヤー", kSource, kOther, static_cast<int>(Source::Trail)},
    {L"軌跡::範囲", kSource, kOther, static_cast<int>(Source::Trail)},
    {L"軌跡::長さ", kSource, kOther, static_cast<int>(Source::Trail)},
    {L"軌跡::長さ", L"軌跡::範囲", kOther, static_cast<int>(TrailRange::UpToNow)},
};

Source source_kind() { return static_cast<Source>(std::clamp(source_item.value, 0, static_cast<int>(Source::Trail))); }

const wchar_t* problem_text(PathProblem p) {
    switch (p) {
        case PathProblem::None: return L"";
        case PathProblem::Missing: return L"データがありません";
        case PathProblem::Size: return L"データの大きさが違います";
        case PathProblem::Version: return L"知らない版のデータです (新しいプラグインで作ったもの)";
        case PathProblem::Count: return L"点の数が多すぎます";
        case PathProblem::NotFinite: return L"数ではない値か、大きすぎる値があります";
    }
    return L"";
}

ShapeParams shape_params(const Values& v = {}) {
    ShapeParams s;
    s.kind = static_cast<ShapeKind>(std::clamp(shape_item.value, 0, kShapeKindCount - 1));
    s.width = static_cast<float>(v(shape_width_item));
    s.height = static_cast<float>(v(shape_height_item));
    s.sides = static_cast<int>(std::lround(v(sides_item)));
    s.corner = static_cast<float>(v(corner_item));
    s.inner = static_cast<float>(v(inner_item));
    s.start_angle = static_cast<float>(v(start_angle_item));
    s.sweep_angle = static_cast<float>(v(sweep_angle_item));
    s.waves = static_cast<float>(v(waves_item));
    s.turns = static_cast<float>(v(turns_item));
    return s;
}

double morph_value(const Values& v = {}) {
    const double value = v(morph_item);
    return std::isfinite(value) ? std::clamp(value, 1.0, static_cast<double>(kShapeSlots)) - 1.0 : 0.0;
}
int nearest_slot() { return static_cast<int>(std::lround(morph_value())); }

// 形の中身。まだ作っていない形 (点が 0 個) は、手前にある形と同じ
struct Found {
    PathData data;
    int origin = 0;
    PathProblem problem = PathProblem::None;  // 見つけた形か、途中の形が読めなかった理由
    int problem_slot = 0;
};
template <typename Load>  // Load: (番号, 出力) → PathProblem
Found find_shape(int slot, Load load) {
    Found f;
    for (int k = slot; k >= 0; --k) {
        const PathProblem p = load(k, f.data);
        f.origin = k;
        if (p != PathProblem::None && f.problem == PathProblem::None) {
            f.problem = p;
            f.problem_slot = k;
        }
        if (p == PathProblem::None && (k == 0 || f.data.count > 0)) break;
    }
    return f;
}

Found found_now(int slot) {
    return find_shape(slot, [](int k, PathData& out) {
        return load_path_data(slots[k].value, static_cast<std::size_t>(std::max(slots[k].size, 0)), out);
    });
}

std::string to_utf8(const wchar_t* text) {
    char buffer[256] = {};
    WideCharToMultiByte(CP_UTF8, 0, text, -1, buffer, sizeof(buffer) - 1, nullptr, nullptr);
    return buffer;
}

// ボタンの押された効果。edit の関数だけを使って読み書きする (まとめて 1 回の「元に戻す」になる)
struct Clicked {
    EDIT_SECTION* edit;
    EFFECT_HANDLE effect;

    Found shape(int slot) const {
        return find_shape(slot, [&](int k, PathData& out) {
            const int size = edit->get_effect_data_value(effect, slots[k].name, nullptr, 0);
            if (size != static_cast<int>(sizeof(PathData))) {
                out = PathData{};
                return size <= 0 ? PathProblem::Missing : PathProblem::Size;
            }
            PathData raw;
            edit->get_effect_data_value(effect, slots[k].name, &raw, size);
            return load_path_data(&raw, sizeof(raw), out);
        });
    }
    bool write(int slot, PathData& data) const { return edit->set_effect_data_value(effect, slots[slot].name, &data, static_cast<int>(sizeof(data))); }
    // 選択肢の値の書き方 (名前か番号か) は、今の値に合わせる
    bool select_source(Source value) const {
        const char* now = edit->get_effect_item_value(effect, kSource);
        char* end = nullptr;
        const bool number = now && *now && (std::strtol(now, &end, 10), end && *end == '\0');
        const int v = static_cast<int>(value);
        return edit->set_effect_item_value(effect, kSource, number ? std::to_string(v).c_str() : to_utf8(source_list[v].name).c_str());
    }
};

template <typename Work>
void on_click(const wchar_t* button, EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, Work work) {
    try {
        EFFECT_HANDLE e = edit && edit->find_effect ? edit->find_effect(object, effect) : nullptr;
        if (!e) {
            log_warn(format(L"「%ls」: 効果が見つかりません", button));
            return;
        }
        const std::wstring result = work(Clicked{edit, e});
        if (!result.empty()) log_info(format(L"「%ls」: ", button) + result);
    } catch (...) {
        log_warn(format(L"「%ls」の途中で例外が発生しました", button));
    }
}

// 選んだ点に効くボタン
void change_point(const wchar_t* button, EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, bool (*change)(PathData&), const wchar_t* refused) {
    on_click(button, edit, object, effect, [&](const Clicked& c) -> std::wstring {
        if (source_item.value != static_cast<int>(Source::Path)) return format(L"%lsの点は、「パスに変換」を押すと直せます", source_list[static_cast<int>(source_kind())].name);
        const int slot = nearest_slot();
        Found f = c.shape(slot);
        if (f.problem != PathProblem::None) return format(L"「形%d」を読めません: %ls", f.problem_slot + 1, problem_text(f.problem));
        f.data.flags = closed_item.value ? kPathClosed : 0;
        if (!change(f.data)) return refused;
        return c.write(slot, f.data) ? L"" : L"書き込めません";
    });
}

void add_clicked(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR) {
    change_point(L"点を追加", edit, object, effect, add_point, L"点は 256 個までです");
}
void remove_clicked(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR) {
    change_point(L"点を削除", edit, object, effect, remove_point, L"点を 2 個より少なくはできません");
}
void smooth_clicked(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR) {
    change_point(L"なめらか", edit, object, effect, toggle_smooth, L"変えられる点がありません");
}

// --- テキストと SVG を読む ---

void load_text(SourceCache& c, EDIT_SECTION* edit) {
    const std::wstring text = text_item.value ? text_item.value : L"", font = font_item.value ? font_item.value : L"";
    if (c.letters && c.text == text && c.font == font) return;
    c.letters = nullptr;
    IDWriteFont* const found = edit && edit->get_font ? edit->get_font(font.c_str()) : nullptr;
    c.letters = std::make_shared<const TextShape>(shape_text(text, found, font, c.text_note));
    c.text = text;
    c.font = font;
}

constexpr std::uintmax_t kMostSvg = 32u << 20;  // これより大きいファイルは読まない

void load_svg(SourceCache& c) {
    const std::filesystem::path file = svg_item.value ? svg_item.value : L"";
    std::error_code no_time, no_size;
    const std::int64_t time = file.empty() ? 0 : static_cast<std::int64_t>(std::filesystem::last_write_time(file, no_time).time_since_epoch().count());
    const std::uintmax_t size = file.empty() ? 0 : std::filesystem::file_size(file, no_size);
    if (c.svg && c.file == file.native() && c.file_time == time && c.file_size == size) return;
    c.svg = nullptr;
    SvgLines lines;
    c.file_note.clear();
    if (!file.empty()) {
        if (no_time || no_size) {
            c.file_note = L"SVG のファイルが見つかりません。";
        } else if (size > kMostSvg) {
            c.file_note = L"SVG のファイルが大きすぎます。";
        } else {
            std::ifstream in(file, std::ios::binary);
            lines = read_svg({std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()});
            if (!lines.ok) c.file_note = L"SVG として読めないファイルです。";
            else if (lines.has_text) c.file_note = L"SVG の中の文字は描けません。作ったソフトで「パスに変換」してください。";
            else if (lines.path.empty()) c.file_note = L"SVG の中に、描ける線がありません。";
        }
    }
    c.svg = std::make_shared<const SvgLines>(std::move(lines));
    c.file = file.native();
    c.file_time = time;
    c.file_size = size;
}

// 最後に描いた軌跡。ボタンの処理からは、ほかのオブジェクトの座標を読めないので、描いたときのものを使う
struct LastTrail {
    std::mutex mutex;
    EFFECT_HANDLE effect = nullptr;
    std::shared_ptr<const Path> path;
};
LastTrail g_last_trail;

const wchar_t* source_name(Source kind) {
    return kind == Source::Shape ? shape_list[static_cast<int>(shape_params().kind)].name : source_list[static_cast<int>(kind)].name;
}

void convert_clicked(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR) {
    on_click(L"パスに変換", edit, object, effect, [&](const Clicked& c) -> std::wstring {
        const Source kind = source_kind();
        if (kind == Source::Path) return L"もうパスです";
        SourceCache cache;
        if (kind == Source::Text) load_text(cache, edit);
        if (kind == Source::Svg) load_svg(cache);
        if (kind == Source::Trail) {
            const std::lock_guard lock(g_last_trail.mutex);
            if (g_last_trail.effect == c.effect) cache.trail = g_last_trail.path;
            if (!cache.trail) return L"先に、軌跡をプレビューに表示してから押してください";
        }
        const Path lines = source_line(source_values({}, cache));
        std::size_t count = 0;
        for (const Contour& line : lines) count += line.points.size();
        if (count == 0) return L"線がありません";
        if (count > kMaxPathPoints) return format(L"点が %zu 個になるので、変えられません (%u 個まで)。文字や形の数を減らしてください", count, kMaxPathPoints);
        PathData data;
        if (!path_from(lines, data)) return L"この線は点にできません";
        const int slot = nearest_slot();
        if (!c.write(slot, data) || !c.edit->set_effect_item_value(c.effect, kClosed, (data.flags & kPathClosed) != 0 ? "1" : "0") || !c.select_source(Source::Path)) {
            return L"書き込めません。「種類」を「パス」に変えてください";
        }
        return format(L"%ls を「形%d」に入れました (点 %u 個)", source_name(kind), slot + 1, data.count);
    });
}

LineSource read_source(const SourceValues& values) {
    LineSource s;
    switch (values.kind) {
        case Source::Path: break;
        case Source::Shape:
            s.line = {make_shape(values.shape)};
            s.label = shape_list[static_cast<int>(values.shape.kind)].name;
            return s;
        case Source::Text:
            if (values.letters) s.line = place_text(*values.letters, values.place);
            return s;
        case Source::Svg:
            if (values.svg) s.line = scaled(values.svg->path, values.size);
            return s;
        case Source::Trail:
            if (values.trail) s.line = *values.trail;
            return s;
    }
    const double value = values.morph;
    const std::uint32_t flags = closed_item.value ? kPathClosed : 0;
    const auto read = [&](int slot) {
        Found f = found_now(slot);
        f.data.flags = flags;
        if (f.problem != PathProblem::None && s.warning.empty()) {
            s.warning = format(L"「形%d」を読めないので、%lsで描きます: %ls。", f.problem_slot + 1, f.problem_slot == 0 ? L"初めの形" : L"手前の形", problem_text(f.problem));
        }
        return f;
    };
    const int from = std::min(static_cast<int>(std::floor(value)), kShapeSlots - 1), to = std::min(from + 1, kShapeSlots - 1);
    const double t = value - from;
    const Found a = read(from);
    s.line = to_path(a.data);
    s.slot = static_cast<int>(std::lround(value));
    s.origin = a.origin;
    s.path = a.data;
    s.editable = a.problem == PathProblem::None;
    if (t > 0.0) {
        const Found b = read(to);
        if (b.origin != a.origin) s.line = morph_path(s.line, to_path(b.data), t);
        if (s.slot == to) {
            s.origin = b.origin;
            s.path = b.data;
            s.editable = b.problem == PathProblem::None;
        }
    }
    s.label = t > 0.0 ? format(L"パス 形%.2f(直すのは形%d)", value + 1.0, s.slot + 1) : format(L"パス 形%d", from + 1);
    return s;
}

}  // namespace

SourceValues source_values(const Values& v, const SourceCache& cache) {
    SourceValues s;
    s.kind = source_kind();
    switch (s.kind) {
        case Source::Path: s.morph = morph_value(v); break;
        case Source::Shape: s.shape = shape_params(v); break;
        case Source::Text:
            s.letters = cache.letters;
            s.place = {v(text_size_item), v(text_spacing_item), v(text_leading_item), static_cast<TextAlign>(std::clamp(text_align_item.value, 0, 2))};
            break;
        case Source::Svg:
            s.svg = cache.svg;
            s.size = v(svg_size_item);
            break;
        case Source::Trail: s.trail = cache.trail; break;
    }
    return s;
}

LineSource read_line_source(const FILTER_PROC_VIDEO& video, SourceCache& cache) {
    std::wstring warning, label;
    double read_ms = 0;
    switch (source_kind()) {
        case Source::Path:
        case Source::Shape: break;
        case Source::Text:
            load_text(cache, video.edit);
            warning = cache.text_note;
            label = format(L"テキスト %zu字 %zu行 サイズ=%.1f 字間=%.1f 行間=%.1f 揃え=%d フォント=%ls", cache.letters->letters.size(), cache.letters->lines.size(),
                           text_size_item.value, text_spacing_item.value, text_leading_item.value, text_align_item.value, cache.font.substr(0, 80).c_str());
            break;
        case Source::Svg:
            load_svg(cache);
            warning = cache.file_note;
            label = format(L"SVG 線%zu本 大きさ=%.1f 入れなかった形=%d", cache.svg->path.size(), svg_size_item.value, cache.svg->skipped);
            break;
        case Source::Trail: {
            TrailResult r = read_trail(video, {static_cast<int>(std::lround(trail_layer_item.value)), static_cast<TrailRange>(std::clamp(trail_range_item.value, 0, 1)),
                                               trail_length_item.value});
            warning = std::move(r.warning);
            label = std::move(r.label);
            read_ms = r.ms;
            cache.trail = std::make_shared<const Path>(trail_path(r.spots));
            const std::lock_guard lock(g_last_trail.mutex);
            g_last_trail.effect = video.object->effect_handle;
            g_last_trail.path = cache.trail;
            break;
        }
    }
    LineSource s = read_source(source_values({}, cache));
    if (!label.empty()) s.label = std::move(label);
    s.warning += warning;
    s.read_ms = read_ms;
    return s;
}

Path source_line(const SourceValues& values) { return read_source(values).line; }

DataItem& slot_item(int slot) { return slots[std::clamp(slot, 0, kShapeSlots - 1)]; }

PathData* editable_slot(int slot, int origin) {
    const auto usable = [](const DataItem& item) {
        return item.value && check_path_data(item.value, static_cast<std::size_t>(std::max(item.size, 0))) == PathProblem::None;
    };
    DataItem &item = slot_item(slot), &from = slot_item(origin);
    if (!usable(item)) return nullptr;
    if (item.value->count == 0 && slot != origin) {
        if (!usable(from)) return nullptr;
        *item.value = *from.value;
    }
    return item.value;
}

void add_source_items(std::vector<void*>& items) {
    items.insert(items.end(), {&group_source, &source_item, &morph_item, &closed_item, &shape_item, &shape_width_item, &shape_height_item, &sides_item,
                               &corner_item, &inner_item, &start_angle_item, &sweep_angle_item, &waves_item, &turns_item,                            //
                               &text_item, &font_item, &text_size_item, &text_spacing_item, &text_leading_item, &text_align_item,                         //
                               &svg_item, &svg_size_item, &trail_layer_item, &trail_range_item, &trail_length_item,                                      //
                               &group_button, &add_button, &remove_button, &smooth_button, &convert_button});
}

void add_source_data(std::vector<void*>& items) {
    for (int i = 0; i < kShapeSlots; ++i) {
        if (i > 0) {  // 形 2〜8 は「まだ作っていない」で始まる
            slots[i].default_value.count = 0;
            std::fill(std::begin(slots[i].default_value.points), std::end(slots[i].default_value.points), PathPoint{});
        }
        items.push_back(&slots[i]);
    }
}

void add_source_hides(std::vector<void*>& items) {
    for (Hide& h : hides) items.push_back(&h);
}

}  // namespace stroke::host
