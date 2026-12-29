# 仮の本体: できあがった stroke.aux2 を読み込み、WARP (CPU で描く D3D11) のデバイスを渡して、描画とアンカーを確かめる。
# CI の Windows ジョブで実行する (docs/s0-foundation.md)
add_executable(stroke_host_test
  fake_host.cpp
  image_io.cpp
  main.cpp
)
target_link_libraries(stroke_host_test PRIVATE aviutl2_sdk stroke::core stroke_render windowscodecs ole32)
stroke_configure_target(stroke_host_test)
if(MINGW)
  target_link_options(stroke_host_test PRIVATE -static -static-libgcc -static-libstdc++)
endif()
add_dependencies(stroke_host_test stroke)
# .aux2 を隣に写して、そこから読む
add_custom_command(TARGET stroke_host_test POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:stroke> $<TARGET_FILE_DIR:stroke_host_test>)
if(NOT CMAKE_CROSSCOMPILING)
  set(_args --out ${CMAKE_BINARY_DIR}/host-test)
  if(STROKE_PRECOMPILE_SHADERS STREQUAL "ON")
    list(APPEND _args --built-in)
  endif()
  add_test(NAME stroke_host_test COMMAND stroke_host_test ${_args})
endif()
