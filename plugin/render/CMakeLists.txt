# 描画 (自前の D3D11)。SDK は使わない
# シェーダ (.hlsl) は、ビルド時に fxc で中間コードにしてプラグインに埋め込む。fxc が無い環境 (MinGW) では、
# 埋め込んだソースを実行時に D3DCompile でコンパイルする。一覧は shaders.cmake
if(POLICY CMP0147)
  cmake_policy(SET CMP0147 NEW)  # Visual Studio でも fxc を並べて動かす (CMake 3.27 以降)
endif()
include(shaders.cmake)

add_library(stroke_render STATIC
  shader_code.cpp
  host_matrix.cpp
  stroke_renderer.cpp
)
target_include_directories(stroke_render
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
  PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_compile_definitions(stroke_render PUBLIC UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
# d3dcompiler_47.dll は Windows 10 以降に標準で入っている
target_link_libraries(stroke_render PUBLIC stroke::core d3d11 d3dcompiler)
if(TARGET stroke_shader_data)
  target_link_libraries(stroke_render INTERFACE $<TARGET_OBJECTS:stroke_shader_data>)
  # 上の書き方だけでは、Visual Studio で順番が決まらない (使う側が先にリンクされて、.res が無いと言われる)
  add_dependencies(stroke_render stroke_shader_data)
endif()
stroke_configure_target(stroke_render)
