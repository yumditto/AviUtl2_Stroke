// 字の並べ方 (カーニング・合字・無い文字の代わりのフォント) は DirectWrite の IDWriteTextLayout に任せ、並んだ字を輪郭にする。
// 元: yumditto/AviUtl2_Element3D plugin/render/dwrite_glyph_source.cpp (9531310)。輪郭の受け取り方と、フォントの探し方を使った
#include "text_shaper.hpp"

#include "aviutl2_sdk.hpp"

#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <map>
#include <utility>
#include <vector>

#include "log.hpp"
#include "stroke/bezier.hpp"
#include "stroke/outline.hpp"

namespace stroke::host {

namespace {

using Microsoft::WRL::ComPtr;

constexpr FLOAT kEm = static_cast<FLOAT>(kTextEm);
constexpr double kMergeTolerance = kTextEm * 2e-4;  // 重なりを探すときの、曲線のずれの上限
constexpr UINT32 kMostText = 20000;                 // 文字数の上限

// DirectWrite が呼び返すだけの物。借りている間だけ使われるので、数は数えない
template <typename Base>
class Borrowed : public Base {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (!supports(riid)) return E_NOINTERFACE;
        *object = static_cast<Base*>(this);
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    virtual ~Borrowed() = default;

protected:
    virtual bool supports(REFIID riid) const = 0;
};

// 輪郭を受け取る
class OutlineSink final : public Borrowed<IDWriteGeometrySink> {
public:
    Path take() { return std::move(path_); }

    void STDMETHODCALLTYPE SetFillMode(D2D1_FILL_MODE) override {}
    void STDMETHODCALLTYPE SetSegmentFlags(D2D1_PATH_SEGMENT) override {}
    void STDMETHODCALLTYPE BeginFigure(D2D1_POINT_2F p, D2D1_FIGURE_BEGIN) override { line_.move_to(at(p)); }
    void STDMETHODCALLTYPE AddLines(const D2D1_POINT_2F* points, UINT32 count) override {
        for (UINT32 i = 0; i < count; ++i) line_.line_to(at(points[i]));
    }
    void STDMETHODCALLTYPE AddBeziers(const D2D1_BEZIER_SEGMENT* curves, UINT32 count) override {
        for (UINT32 i = 0; i < count; ++i) line_.cubic_to(at(curves[i].point1), at(curves[i].point2), at(curves[i].point3));
    }
    // 塗るときは、開いた形も閉じて扱われるので、いつも閉じる
    void STDMETHODCALLTYPE EndFigure(D2D1_FIGURE_END) override {
        Contour c = line_.finish(true);
        if (c.points.size() > 1) path_.push_back(std::move(c));
    }
    HRESULT STDMETHODCALLTYPE Close() override { return S_OK; }

private:
    bool supports(REFIID riid) const override { return riid == __uuidof(IUnknown) || riid == __uuidof(ID2D1SimplifiedGeometrySink); }
    static Vec3 at(const D2D1_POINT_2F& p) { return {p.x, p.y, 0.0}; }
    ContourBuilder line_;
    Path path_;
};

// 1 文字 (切り離せない並び) の、行と番号
struct Cluster {
    UINT32 start = 0, length = 0;  // 文字列の中の場所
    std::size_t line = 0;
    int place = 0;
};

Path moved(const Path& path, double x) {
    Path out = path;
    for (Contour& c : out) {
        for (PathPoint& p : c.points) p.x = static_cast<float>(p.x + x);
    }
    return out;
}

// 並んだ字を受け取って、文字ごとの輪郭にする
class LetterRenderer final : public Borrowed<IDWriteTextRenderer> {
public:
    LetterRenderer(const std::vector<Cluster>& clusters, std::vector<TextLetter>& out) : clusters_(clusters), out_(out) {}

    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* disabled) override {
        *disabled = TRUE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* m) override {
        *m = {1, 0, 0, 1, 0, 0};
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* pixels) override {
        *pixels = 1;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT, FLOAT, const DWRITE_UNDERLINE*, IUnknown*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH*, IUnknown*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void*, FLOAT, FLOAT, IDWriteInlineObject*, BOOL, BOOL, IUnknown*) override { return S_OK; }

    HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*, FLOAT x, FLOAT, DWRITE_MEASURING_MODE, const DWRITE_GLYPH_RUN* run, const DWRITE_GLYPH_RUN_DESCRIPTION* text,
                                           IUnknown*) override {
        if (!run || !text || run->glyphCount == 0) return S_OK;
        if ((run->bidiLevel & 1) != 0 || !text->clusterMap) {  // 右から左へ書く文字は、ひと続きを 1 文字とみなす
            add(text->textPosition, x, *run, 0, run->glyphCount);
            return S_OK;
        }
        double pen = x;
        for (UINT32 from = 0; from < text->stringLength;) {
            const UINT32 first = text->clusterMap[from];
            UINT32 to = from + 1;
            while (to < text->stringLength && text->clusterMap[to] == first) ++to;
            const UINT32 last = to < text->stringLength ? text->clusterMap[to] : run->glyphCount;
            if (last > first && last <= run->glyphCount) {
                add(text->textPosition + from, pen, *run, first, last - first);
                for (UINT32 g = first; g < last; ++g) pen += run->glyphAdvances ? run->glyphAdvances[g] : 0.0;
            }
            from = to;
        }
        return S_OK;
    }

private:
    bool supports(REFIID riid) const override {
        return riid == __uuidof(IUnknown) || riid == __uuidof(IDWritePixelSnapping) || riid == __uuidof(IDWriteTextRenderer);
    }

    void add(UINT32 position, double x, const DWRITE_GLYPH_RUN& run, UINT32 first, UINT32 count) {
        const auto after = std::upper_bound(clusters_.begin(), clusters_.end(), position, [](UINT32 p, const Cluster& c) { return p < c.start; });
        if (after == clusters_.begin()) return;
        const Cluster& own = *(after - 1);
        // 同じ字は 1 回だけ作る
        const UINT16 glyph = run.glyphIndices[first];
        const bool plain = count == 1 && (!run.glyphOffsets || (run.glyphOffsets[first].advanceOffset == 0 && run.glyphOffsets[first].ascenderOffset == 0));
        const auto key = std::make_pair(run.fontFace, std::make_pair(glyph, run.fontEmSize));
        Path outline;
        if (const auto known = made_.find(key); plain && known != made_.end()) {
            outline = known->second;
        } else {
            OutlineSink sink;
            if (FAILED(run.fontFace->GetGlyphRunOutline(run.fontEmSize, run.glyphIndices + first, run.glyphAdvances ? run.glyphAdvances + first : nullptr,
                                                        run.glyphOffsets ? run.glyphOffsets + first : nullptr, count, run.isSideways, run.bidiLevel & 1, &sink))) {
                return;
            }
            outline = merge_overlaps(sink.take(), kMergeTolerance);
            face_clockwise(outline);
            if (plain) {
                faces_.emplace_back(run.fontFace);  // 番地を目印に使うので、放されないようにする
                made_.emplace(key, outline);
            }
        }
        if (outline.empty()) return;  // 空白
        out_.push_back({moved(outline, x), own.line, own.place});
    }

    const std::vector<Cluster>& clusters_;
    std::vector<TextLetter>& out_;
    std::map<std::pair<IDWriteFontFace*, std::pair<UINT16, FLOAT>>, Path> made_;
    std::vector<ComPtr<IDWriteFontFace>> faces_;
};

ComPtr<IDWriteFont> find_font(IDWriteFactory* factory, const wchar_t* name) {
    ComPtr<IDWriteFontCollection> all;
    UINT32 index = 0;
    BOOL exists = FALSE;
    ComPtr<IDWriteFontFamily> family;
    ComPtr<IDWriteFont> font;
    if (FAILED(factory->GetSystemFontCollection(&all, FALSE)) || FAILED(all->FindFamilyName(name, &index, &exists)) || !exists) return nullptr;
    if (FAILED(all->GetFontFamily(index, &family))) return nullptr;
    if (FAILED(family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &font))) return nullptr;
    return font;
}

ComPtr<IDWriteTextFormat> format_of(IDWriteFactory* factory, IDWriteFont* font) {
    ComPtr<IDWriteFontFamily> family;
    ComPtr<IDWriteFontCollection> all;
    ComPtr<IDWriteLocalizedStrings> names;
    UINT32 length = 0;
    if (FAILED(font->GetFontFamily(&family)) || FAILED(family->GetFontCollection(&all)) || FAILED(family->GetFamilyNames(&names)) ||
        FAILED(names->GetStringLength(0, &length))) {
        return nullptr;
    }
    std::wstring name(length + 1, L'\0');
    if (FAILED(names->GetString(0, name.data(), length + 1))) return nullptr;
    ComPtr<IDWriteTextFormat> out;
    if (FAILED(factory->CreateTextFormat(name.c_str(), all.Get(), font->GetWeight(), font->GetStyle(), font->GetStretch(), kEm, L"ja-JP", &out))) return nullptr;
    out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    return out;
}

}  // namespace

TextShape shape_text(const std::wstring& text, IDWriteFont* font, const std::wstring& name, std::wstring& note) {
    TextShape shape;
    note.clear();
    const UINT32 count = static_cast<UINT32>(std::min<std::size_t>(text.size(), kMostText));
    if (count < text.size()) note = format(L"テキストが長すぎるので、初めの %u 文字だけを描きます。", count);
    if (count == 0) return shape;
    ComPtr<IDWriteFactory> factory;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(factory.GetAddressOf())))) {
        note = L"DirectWrite を使えないので、テキストを描けません。";
        return shape;
    }
    ComPtr<IDWriteFont> found = font;
    if (!found && !name.empty()) found = find_font(factory.Get(), name.c_str());
    if (!found) {
        note += L"フォント「" + name + L"」が見つからないので、別のフォントで描きます。";
        for (const wchar_t* other : {L"Yu Gothic UI", L"Meiryo UI", L"MS UI Gothic", L"Segoe UI", L"Tahoma"}) {
            if (!found) found = find_font(factory.Get(), other);
        }
    }
    const ComPtr<IDWriteTextFormat> style = found ? format_of(factory.Get(), found.Get()) : nullptr;
    ComPtr<IDWriteTextLayout> layout;
    constexpr FLOAT kWide = 1.0e7f;  // 折り返さない
    if (!style || FAILED(factory->CreateTextLayout(text.c_str(), count, style.Get(), kWide, kWide, &layout))) {
        note = L"フォント「" + name + L"」で、テキストを並べられません。";
        return shape;
    }

    UINT32 line_count = 0, cluster_count = 0;
    layout->GetLineMetrics(nullptr, 0, &line_count);
    std::vector<DWRITE_LINE_METRICS> lines(line_count);
    layout->GetClusterMetrics(nullptr, 0, &cluster_count);
    std::vector<DWRITE_CLUSTER_METRICS> metrics(cluster_count);
    if (FAILED(layout->GetLineMetrics(lines.data(), line_count, &line_count)) || FAILED(layout->GetClusterMetrics(metrics.data(), cluster_count, &cluster_count))) {
        note = L"テキストの並びを読めません。";
        return shape;
    }
    std::vector<Cluster> clusters;
    UINT32 position = 0, line_end = 0;
    std::size_t next = 0;
    for (const DWRITE_LINE_METRICS& line : lines) {
        TextLine own;
        own.baseline = shape.height + line.baseline;
        shape.height += line.height;
        line_end += line.length;
        double width = 0.0;
        for (int place = 0; next < metrics.size() && position < line_end; ++next, ++place) {
            const DWRITE_CLUSTER_METRICS& m = metrics[next];
            clusters.push_back({position, m.length, shape.lines.size(), place});
            position += m.length;
            width += m.width;
            if (!m.isWhitespace && !m.isNewline) {
                own.width = width;
                own.count = place + 1;
            }
        }
        shape.lines.push_back(own);
    }
    LetterRenderer renderer(clusters, shape.letters);
    if (FAILED(layout->Draw(nullptr, &renderer, 0, 0))) note = L"文字の輪郭を読めません。";
    return shape;
}

}  // namespace stroke::host
