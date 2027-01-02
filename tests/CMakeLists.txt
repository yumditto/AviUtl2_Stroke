# doctest は third_party に版固定で同梱 (v2.5.3, MIT)
add_library(stroke_doctest INTERFACE)
target_include_directories(stroke_doctest SYSTEM INTERFACE ${PROJECT_SOURCE_DIR}/third_party/doctest)

add_executable(stroke_core_tests
  main.cpp
  test_canvas.cpp
  test_color.cpp
  test_dash.cpp
  test_deform.cpp
  test_gradient.cpp
  test_layout.cpp
  test_image_outline.cpp
  test_morph.cpp
  test_order.cpp
  test_brush.cpp
  test_paint.cpp
  test_outline.cpp
  test_path_data.cpp
  test_path_edit.cpp
  test_repeater.cpp
  test_shapes.cpp
  test_sources.cpp
  test_space.cpp
  test_soft.cpp
  test_stroke_mesh.cpp
  test_touch.cpp
  test_width.cpp
)
target_link_libraries(stroke_core_tests PRIVATE stroke::core stroke_doctest)
stroke_configure_target(stroke_core_tests)
add_test(NAME stroke_core_tests COMMAND stroke_core_tests)
