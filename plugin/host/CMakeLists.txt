# stroke.aux2 (汎用プラグイン)。メディアオブジェクトを register_filter_plugin で登録する
add_library(stroke SHARED
  anchors.cpp
  brush_items.cpp
  drawing.cpp
  filter_effect.cpp
  log.cpp
  look_items.cpp
  media_object.cpp
  paint_items.cpp
  plugin_main.cpp
  repeat_items.cpp
  source_items.cpp
  space_placer.cpp
  svg_file.cpp
  text_shaper.cpp
  group_reader.cpp
  trail_reader.cpp
  values.cpp
)
set_target_properties(stroke PROPERTIES PREFIX "" SUFFIX ".aux2")
target_link_libraries(stroke PRIVATE aviutl2_sdk stroke::core stroke_render dwrite)
stroke_configure_target(stroke)
if(MINGW)
  # MinGW ランタイム DLL に依存しないよう静的リンク (コンパイル確認用。配布物は MSVC でビルド)
  target_link_options(stroke PRIVATE -static -static-libgcc -static-libstdc++)
endif()
