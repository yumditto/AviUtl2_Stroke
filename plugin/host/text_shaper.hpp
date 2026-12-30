#pragma once
// フォントから文字の輪郭を取り出して、行に並べる (DirectWrite)
#include <string>

#include "stroke/text_shape.hpp"

struct IDWriteFont;

namespace stroke::host {

// font = 本体の get_font() が返したもの。無ければ、name という名前のフォントを Windows から探し、それも無ければ Yu Gothic UI を使う。
// note には、頼んだとおりにできなかった理由が入る
TextShape shape_text(const std::wstring& text, IDWriteFont* font, const std::wstring& name, std::wstring& note);

}  // namespace stroke::host
