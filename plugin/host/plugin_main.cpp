// stroke.aux2 の入口 (汎用プラグイン)
#include "aviutl2_sdk.hpp"

#include "drawing.hpp"
#include "filter_effect.hpp"
#include "log.hpp"
#include "look_items.hpp"
#include "media_object.hpp"
#include "product.hpp"
#include "shader_code.hpp"

namespace {
COMMON_PLUGIN_TABLE common_table = {stroke::host::kProductName, stroke::host::kVersionText};
}

EXTERN_C __declspec(dllexport) DWORD RequiredVersion() { return stroke::host::kRequiredVersion; }

EXTERN_C __declspec(dllexport) void InitializeLogger(LOG_HANDLE* logger) { stroke::host::set_logger(logger); }

EXTERN_C __declspec(dllexport) bool InitializePlugin(DWORD version) {
    using namespace stroke::host;
    log_info(format(L"%ls 本体の版=%lu シェーダ: ", kVersionText, static_cast<unsigned long>(version)) +
             stroke::render::shader_code_status().note);
    return true;
}

EXTERN_C __declspec(dllexport) void UninitializePlugin() { stroke::host::RenderGate::shutdown(); }

EXTERN_C __declspec(dllexport) COMMON_PLUGIN_TABLE* GetCommonPluginTable(void) { return &common_table; }

EXTERN_C __declspec(dllexport) void RegisterPlugin(HOST_APP_TABLE* host) {
    host->register_filter_plugin(stroke::host::media_object_table());
    host->register_filter_plugin(stroke::host::filter_effect_table());
    stroke::host::look_items_set_edit(host->create_edit_handle());
}
