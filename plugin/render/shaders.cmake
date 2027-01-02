# シェーダの一覧。ビルド時の fxc・実行時のコンパイル・CI の確認 (仮の本体のテストの --shaders) が、全部この一覧を使う。
# 新しいシェーダは、ここに足して load_shader() (shader_code.hpp) で受け取る。一覧に無いものを使うと、テストが失敗する。
# 元: yumditto/AviUtl2_Element3D plugin/render/shaders.cmake (024efc0)。一覧と名前を変え、core と共用のファイルを読めるようにした

# shaders/ の .hlsl。#include されるだけのものも入れる
# stroke_expand・stroke_color・stroke_touch・soft_shape は core の C++ と共用なので、core/include/stroke/ にある
set(_shader_files
  stroke_expand
  stroke_color
  stroke_touch
  soft_shape
  soft_tint
  stroke_alpha
  stroke_mesh
  stroke_brush
  stroke_soft
  stroke_resolve)
set(_shared_dir ${PROJECT_SOURCE_DIR}/core/include/stroke)
foreach(_name IN LISTS _shader_files)
  set(_path_${_name} ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${_name}.hlsl)
  if(NOT EXISTS ${_path_${_name}})
    set(_path_${_name} ${_shared_dir}/${_name}.hlsl)
  endif()
endforeach()

# ファイル|入口|種類|マクロ (名前=値)… の並び。マクロの順は load_shader() に渡す順と同じにする
set(_shader_variants
  "stroke_alpha|vsmain|vs_5_0"
  "stroke_alpha|psmain|ps_5_0"
  "stroke_mesh|vsmain|vs_5_0"
  "stroke_mesh|vsspace|vs_5_0"
  "stroke_mesh|vscover|vs_5_0"
  "stroke_mesh|psmain|ps_5_0"
  "stroke_mesh|pscover|ps_5_0"
  "stroke_brush|vsbrush|vs_5_0"
  "stroke_brush|psbrush|ps_5_0"
  "stroke_brush|psimage|ps_5_0"
  "stroke_soft|vssoft|vs_5_0"
  "stroke_soft|vssoftspace|vs_5_0"
  "stroke_soft|pssoft|ps_5_0"
  "stroke_soft|pssoftsheet|ps_5_0"
  "stroke_soft|pssoftcover|ps_5_0"
  "stroke_resolve|vsmain|vs_5_0"
  "stroke_resolve|psmain|ps_5_0"
  "stroke_resolve|psmix|ps_5_0"
  "stroke_resolve|pssoft|ps_5_0"
  "stroke_resolve|pssoftmix|ps_5_0"
  "stroke_resolve|pscovered|ps_5_0"
  "stroke_resolve|pssum|ps_5_0"
  "stroke_resolve|pssoftsum|ps_5_0"
  "stroke_resolve|psblur|ps_5_0"
  "stroke_resolve|psblurmix|ps_5_0"
)

# --- .hlsl を C++ の文字列として埋め込む (実行時にコンパイルするとき用) ---
# .hlsl を変えたら再構成される
set(_generated ${CMAKE_CURRENT_BINARY_DIR}/generated)
set(_content "#pragma once\n// 自動生成 (plugin/render/shaders.cmake)。編集しないこと\n#include <string>\n#include <string_view>\n\nnamespace stroke::render::shaders {\n")
string(APPEND _content "template <std::size_t N>\nstd::string join(const std::string_view (&parts)[N]) {\n    std::string s;\n    for (const std::string_view p : parts) s += p;\n    return s;\n}\n")
set(_table "struct File {\n    std::string_view name;\n    const std::string* text;\n};\ninline const File kFiles[] = {\n")
foreach(_name IN LISTS _shader_files)
  set(_src ${_path_${_name}})
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_src})
  file(READ ${_src} _hlsl)
  # #include しているファイル (下の fxc の依存に使う)
  string(REGEX MATCHALL "#include \"[a-z_]+\\.hlsl\"" _found "${_hlsl}")
  list(TRANSFORM _found REPLACE "#include \"([a-z_]+)\\.hlsl\"" "\\1")
  set(_includes_${_name} ${_found})
  # MSVC は 1 つの文字列リテラルを 16380 バイトまで (C2026)、隣り合うリテラルをつないだものも 65535 バイトまで (C1091)
  # しか扱えないので、行の境目で 12000 バイト以下に分けた配列にして、読み込み時につなぐ (長さの上限なし)
  string(APPEND _content "inline constexpr std::string_view k_${_name}_parts[] = {\n")
  while(TRUE)
    string(LENGTH "${_hlsl}" _len)
    if(_len LESS_EQUAL 12000)
      string(APPEND _content "    R\"HLSL(${_hlsl})HLSL\"};\n")
      break()
    endif()
    string(SUBSTRING "${_hlsl}" 0 12000 _head)
    string(FIND "${_head}" "\n" _cut REVERSE)
    if(_cut LESS 0)
      message(FATAL_ERROR "${_src}: 12000 バイトの中に改行がない")
    endif()
    math(EXPR _cut "${_cut} + 1")
    string(SUBSTRING "${_hlsl}" 0 ${_cut} _head)
    string(SUBSTRING "${_hlsl}" ${_cut} -1 _hlsl)
    string(APPEND _content "    R\"HLSL(${_head})HLSL\",\n")
  endwhile()
  string(APPEND _content "inline const std::string k_${_name} = join(k_${_name}_parts);\n")
  string(APPEND _table "    {\"${_name}\", &k_${_name}},\n")
endforeach()
string(APPEND _content "${_table}};\n}  // namespace stroke::render::shaders\n")
file(CONFIGURE OUTPUT ${_generated}/render_shaders.hpp CONTENT "${_content}" @ONLY)

# --- fxc を探す ---
set(STROKE_PRECOMPILE_SHADERS AUTO CACHE STRING
  "シェーダを fxc でコンパイルして埋め込む (AUTO: MSVC で fxc が見つかれば / ON: 見つからなければエラー / OFF: 実行時にコンパイルする)")
set_property(CACHE STROKE_PRECOMPILE_SHADERS PROPERTY STRINGS AUTO ON OFF)
set(_precompile FALSE)
if(NOT STROKE_PRECOMPILE_SHADERS STREQUAL "OFF")
  if(MSVC)
    # ビルドに使う版の Windows SDK → 開発者用の窓の環境変数 → 入っている中で一番新しい版
    set(_kits "ProgramFiles(x86)")
    set(_kits "$ENV{${_kits}}/Windows Kits/10/bin")
    file(TO_CMAKE_PATH "${_kits}" _kits)
    file(GLOB _kit_dirs "${_kits}/10.*")
    list(SORT _kit_dirs COMPARE NATURAL ORDER DESCENDING)
    list(TRANSFORM _kit_dirs APPEND "/x64")
    file(TO_CMAKE_PATH "$ENV{WindowsSdkVerBinPath}" _sdk_bin)
    find_program(STROKE_FXC fxc HINTS "${_kits}/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64" "${_sdk_bin}/x64" ${_kit_dirs}
      DOC "Windows SDK の fxc.exe")
  endif()
  if(STROKE_FXC)  # MinGW でも、-DSTROKE_FXC=… で渡せば使う
    set(_precompile TRUE)
  elseif(STROKE_PRECOMPILE_SHADERS STREQUAL "ON")
    message(FATAL_ERROR "fxc が見つかりません。Windows SDK を入れるか、-DSTROKE_FXC=<fxc.exe> で場所を渡してください")
  endif()
endif()

# name から #include をたどった .hlsl の全部
function(_stroke_shader_sources name out)
  set(_all ${name})
  set(_todo ${name})
  while(_todo)
    list(POP_FRONT _todo _one)
    foreach(_inc IN LISTS _includes_${_one})
      if(NOT _inc IN_LIST _all)
        list(APPEND _all ${_inc})
        list(APPEND _todo ${_inc})
      endif()
    endforeach()
  endwhile()
  set(_paths "")
  foreach(_one IN LISTS _all)
    list(APPEND _paths ${_path_${_one}})
  endforeach()
  set(${out} ${_paths} PARENT_SCOPE)
endfunction()

# --- 一覧の表 (shader_table.hpp) と、fxc の中間コードのリソース ---
set(_table "#pragma once\n// 自動生成 (plugin/render/shaders.cmake)。編集しないこと\n#include \"shader_code.hpp\"\n\nnamespace stroke::render::shaders {\n")
string(APPEND _table "inline constexpr ShaderVariant kVariants[] = {\n    // ファイル・入口・種類・マクロ・リソースの番号\n")
set(_rc "// 自動生成 (plugin/render/shaders.cmake)。編集しないこと\n")
set(_objects "")
set(_id 100)
foreach(_variant IN LISTS _shader_variants)
  string(REPLACE "|" ";" _parts "${_variant}")
  list(POP_FRONT _parts _file _entry _target)
  math(EXPR _id "${_id} + 1")
  list(JOIN _parts " " _defines)
  string(APPEND _table "    {\"${_file}\", \"${_entry}\", \"${_target}\", \"${_defines}\", ${_id}},\n")
  if(_precompile)
    list(TRANSFORM _parts REPLACE "=.*" "" OUTPUT_VARIABLE _suffix)
    list(JOIN _suffix "." _suffix)
    string(JOIN "." _object ${_file} ${_entry} ${_suffix} cso)
    set(_object ${CMAKE_CURRENT_BINARY_DIR}/shaders/${_object})
    set(_macros "")
    foreach(_define IN LISTS _parts)
      list(APPEND _macros /D ${_define})
    endforeach()
    _stroke_shader_sources(${_file} _sources)
    add_custom_command(OUTPUT ${_object}
      COMMAND ${STROKE_FXC} /nologo /O3 /I ${_shared_dir} ${_macros} /E ${_entry} /T ${_target} /Fo ${_object} ${_path_${_file}}
      DEPENDS ${_sources}
      COMMENT "fxc ${_file}.${_entry} ${_defines}"
      VERBATIM)
    list(APPEND _objects ${_object})
    string(APPEND _rc "${_id} STROKE_SHADER \"${_object}\"\n")
  endif()
endforeach()
string(APPEND _table "};\n")
if(_precompile)
  string(APPEND _table "inline constexpr bool kBuiltIn = true;  // fxc の中間コードをリソースに入れてある\n")
else()
  string(APPEND _table "inline constexpr bool kBuiltIn = false;  // 実行時にコンパイルする\n")
endif()
string(APPEND _table "}  // namespace stroke::render::shaders\n")
file(CONFIGURE OUTPUT ${_generated}/shader_table.hpp CONTENT "${_table}" @ONLY)

if(_precompile)
  message(STATUS "シェーダ: ビルド時に作って埋め込む (${STROKE_FXC})")
  file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/shaders)
  file(CONFIGURE OUTPUT ${_generated}/shader_data.rc CONTENT "${_rc}" @ONLY)
  set_source_files_properties(${_generated}/shader_data.rc PROPERTIES OBJECT_DEPENDS "${_objects}")
  # 静的ライブラリの中のリソースはリンクで落ちるので、オブジェクトのまま使う側 (.aux2・見た目のテスト) へ渡す
  add_library(stroke_shader_data OBJECT ${_generated}/shader_data.rc ${_objects})
  set_target_properties(stroke_shader_data PROPERTIES LINKER_LANGUAGE CXX)
else()
  message(STATUS "シェーダ: 実行時にコンパイルする (fxc を使わない)")
endif()
