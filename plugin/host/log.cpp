#include "log.hpp"

namespace stroke::host {

namespace {
LOG_HANDLE* g_logger = nullptr;
constexpr wchar_t kPrefix[] = L"[stroke] ";
}  // namespace

void set_logger(LOG_HANDLE* logger) { g_logger = logger; }

void log_info(const std::wstring& message) {
    if (g_logger && g_logger->info) g_logger->info(g_logger, (kPrefix + message).c_str());
}

void log_warn(const std::wstring& message) {
    if (g_logger && g_logger->warn) g_logger->warn(g_logger, (kPrefix + message).c_str());
}

}  // namespace stroke::host
