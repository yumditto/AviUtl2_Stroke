# 計算の部品。Windows と SDK に依存しない (CI で検査する)
add_library(stroke_core STATIC
  src/bezier.cpp
  src/brush.cpp
  src/canvas.cpp
  src/dash.cpp
  src/deform.cpp
  src/gradient.cpp
  src/hug_outline.cpp
  src/image_outline.cpp
  src/layout.cpp
  src/morph.cpp
  src/noise.cpp
  src/order.cpp
  src/outline.cpp
  src/outline_union.cpp
  src/paint.cpp
  src/parallel.cpp
  src/parallel_merge.cpp
  src/path.cpp
  src/path_data.cpp
  src/path_edit.cpp
  src/repeater.cpp
  src/shapes.cpp
  src/space.cpp
  src/space_cover.cpp
  src/space_mesh.cpp
  src/stroke_mesh.cpp
  src/svg.cpp
  src/text_shape.cpp
  src/trail.cpp
  src/width.cpp
)
add_library(stroke::core ALIAS stroke_core)
target_include_directories(stroke_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
find_package(Threads REQUIRED)
target_link_libraries(stroke_core PUBLIC Threads::Threads PRIVATE stroke_clipper2 stroke_nanosvg)
stroke_configure_target(stroke_core)
