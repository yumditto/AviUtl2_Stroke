#pragma once
// 本体のログへの出力
#include "aviutl2_sdk.hpp"

#include <cstdio>
#include <iterator>
#include <string>

namespace stroke::host {

void set_logger(LOG_HANDLE* logger);
void log_info(const std::wstring& message);  // 頭に [stroke] が付く
void log_warn(const std::wstring& message);

// 本体のログは 1 行 1024 文字まで
template <typename... Args>
std::wstring format(const wchar_t* fmt, Args... args) {
    wchar_t buf[1024];
    const int n = std::swprintf(buf, std::size(buf), fmt, args...);
    return n > 0 ? std::wstring(buf, static_cast<std::size_t>(n)) : std::wstring();
}

}  // namespace stroke::host
