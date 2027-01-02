# 仮の本体: できあがった stroke.aux2 を読み込み、WARP (CPU で描く D3D11) のデバイスを渡して、描画とアンカーを確かめる。
# CI の Windows ジョブで実行する (docs/s0-foundation.md)
add_executable(stroke_host_test
  blur_scenes.cpp
  brush_scenes.cpp
  deform_scenes.cpp
  effect_scenes.cpp
  fake_host.cpp
  fake_space.cpp
  image_io.cpp
  main.cpp
  overlap_scenes.cpp
  paint_scenes.cpp
  path_scenes.cpp
  repeat_scenes.cpp
  repeat_limits.cpp
  soft_scenes.cpp
  source_scenes.cpp
  space_limits.cpp
  space_scenes.cpp
  style_scenes.cpp
)
target_link_libraries(stroke_host_test PRIVATE aviutl2_sdk stroke::core stroke_render windowscodecs ole32)
# 正解の形を作る部品 (mesh_probe.hpp) を、core の単体テストと共用する
target_include_directories(stroke_host_test PRIVATE ${PROJECT_SOURCE_DIR}/tests)
stroke_configure_target(stroke_host_test)
if(MINGW)
  target_link_options(stroke_host_test PRIVATE -static -static-libgcc -static-libstdc++)
endif()
# .aux2 を隣に写して、そこから読む。テスト本体を作り直さないときも写すように、毎回動く別のターゲットにする
add_custom_target(stroke_host_test_plugin ALL
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:stroke> $<TARGET_FILE_DIR:stroke_host_test>
  VERBATIM)
add_dependencies(stroke_host_test_plugin stroke stroke_host_test)
if(NOT CMAKE_CROSSCOMPILING)
  set(_args --out ${CMAKE_BINARY_DIR}/host-test)
  if(STROKE_PRECOMPILE_SHADERS STREQUAL "ON")
    list(APPEND _args --built-in)
  endif()
  add_test(NAME stroke_host_test_shape COMMAND stroke_host_test --part shape ${_args})
  add_test(NAME stroke_host_test_style COMMAND stroke_host_test --part style ${_args})
  add_test(NAME stroke_host_test_path COMMAND stroke_host_test --part path ${_args})
  add_test(NAME stroke_host_test_repeat COMMAND stroke_host_test --part repeat ${_args})
  add_test(NAME stroke_host_test_limits COMMAND stroke_host_test --part limits ${_args})
  add_test(NAME stroke_host_test_source COMMAND stroke_host_test --part source ${_args})
  add_test(NAME stroke_host_test_effect COMMAND stroke_host_test --part effect ${_args})
  add_test(NAME stroke_host_test_space COMMAND stroke_host_test --part space ${_args})
  add_test(NAME stroke_host_test_space_limits COMMAND stroke_host_test --part space_limits ${_args})
  add_test(NAME stroke_host_test_soft COMMAND stroke_host_test --part soft ${_args})
  add_test(NAME stroke_host_test_overlap COMMAND stroke_host_test --part overlap ${_args})
  add_test(NAME stroke_host_test_overlap_cost COMMAND stroke_host_test --part overlap_cost ${_args})
  add_test(NAME stroke_host_test_paint COMMAND stroke_host_test --part paint ${_args})
  add_test(NAME stroke_host_test_brush COMMAND stroke_host_test --part brush ${_args})
  add_test(NAME stroke_host_test_blur COMMAND stroke_host_test --part blur ${_args})
  add_test(NAME stroke_host_test_deform COMMAND stroke_host_test --part deform ${_args})
endif()
