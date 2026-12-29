# プラグイン層 (Windows 専用)。計算は core に置き、ここは薄く保つ
#   host/      … AviUtl2 SDK を直接呼ぶ所は全部ここ
#   render/    … D3D11 の描画。SDK は使わない
#   host_test/ … 仮の本体。stroke.aux2 を読み込んで、WARP で描かせて確かめる

set(STROKE_SDK_INCLUDE_DIR ${PROJECT_SOURCE_DIR}/third_party/aviutl2_sdk_mirror/include/aviutl2_sdk)
if(NOT EXISTS ${STROKE_SDK_INCLUDE_DIR}/filter2.h)
  message(FATAL_ERROR "AviUtl2 SDK が見つかりません。'git submodule update --init' を実行してください")
endif()

add_library(aviutl2_sdk INTERFACE)
target_include_directories(aviutl2_sdk SYSTEM INTERFACE ${STROKE_SDK_INCLUDE_DIR})
target_include_directories(aviutl2_sdk INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/host)
target_compile_definitions(aviutl2_sdk INTERFACE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)

add_subdirectory(render)
add_subdirectory(host)
if(STROKE_BUILD_TESTS)
  add_subdirectory(host_test)
  add_subdirectory(proto)
endif()
