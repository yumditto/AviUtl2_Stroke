cmake_minimum_required(VERSION 3.21)
# 製品名は未定 (docs/PROJECT.md)。CMake とコードの中では stroke と呼ぶ
project(stroke VERSION 0.0.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 配布する DLL が VC++ 再頒布パッケージに依存しないよう、MSVC では静的ランタイムにする
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(STROKE_BUILD_TESTS "core の単体テストをビルドする" ${PROJECT_IS_TOP_LEVEL})
option(STROKE_WARNINGS_AS_ERRORS "警告をエラーとして扱う (CI 用)" OFF)
if(WIN32)
  set(_stroke_plugin_default ON)
else()
  set(_stroke_plugin_default OFF)
endif()
option(STROKE_BUILD_PLUGIN "プラグイン (stroke.aux2) をビルドする (Windows / MinGW のみ)" ${_stroke_plugin_default})

include(cmake/CompileOptions.cmake)

add_subdirectory(third_party/clipper2)
add_subdirectory(third_party/nanosvg)
add_subdirectory(core)

if(STROKE_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

if(STROKE_BUILD_PLUGIN)
  if(NOT WIN32)
    message(FATAL_ERROR "STROKE_BUILD_PLUGIN は Windows 向けのビルドでだけ使えます")
  endif()
  add_subdirectory(plugin)
endif()
