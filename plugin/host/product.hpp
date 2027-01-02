#pragma once
// 名前と版。製品名は未定 (S10 までに決める) なので、出てくる所を全部ここに集める
namespace stroke::host {

inline constexpr wchar_t kProductName[] = L"LuminousStroke";
inline constexpr wchar_t kVersionText[] = L"LuminousStroke v0.8.1 (S8)";
// メディアオブジェクトの名前。プロジェクトに保存される名前なので、配った後は変えない
inline constexpr wchar_t kMediaObjectName[] = L"ストローク";
// フィルタ効果の名前。本体は効果を名前だけで見分ける (effect.name) ので、メディアオブジェクトと同じ名前にしない
inline constexpr wchar_t kFilterEffectName[] = L"輪郭ストローク";

// 必要な本体の版。SDK 2026/12/12 版の関数 (get_camera_param など) は、同じ日の 2.1.22 から入った
// 書式は 2.1.3a = 2010301 (メジャー・マイナー 2 桁・番号 2 桁・英字 2 桁)
inline constexpr unsigned long kRequiredVersion = 2012200;

}  // namespace stroke::host
