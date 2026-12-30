# 計算の部品。Windows と SDK に依存しない (CI で検査する)
add_library(stroke_core STATIC
  src/canvas.cpp
  src/gradient.cpp
  src/layout.cpp
  src/path.cpp
  src/path_data.cpp
  src/shapes.cpp
  src/stroke_mesh.cpp
  src/width.cpp
)
add_library(stroke::core ALIAS stroke_core)
target_include_directories(stroke_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
stroke_configure_target(stroke_core)
