cmake_minimum_required(VERSION 3.24)
project(KkriegerMac LANGUAGES C CXX)

if(NOT APPLE)
  message(FATAL_ERROR "This target builds the macOS player.")
endif()

set(game "${CMAKE_CURRENT_LIST_DIR}/../werkkzeug3_kkrieger")
set(v2 "${CMAKE_CURRENT_LIST_DIR}/../v2")

option(KKRIEGER_3383_FIXTURE "Build the development export for regression testing" OFF)
set(KKRIEGER_2004_DATA "${CMAKE_CURRENT_LIST_DIR}/../.macos-build/kkrieger-2004.kx"
    CACHE FILEPATH "Document produced by import_2004.py")
if(KKRIEGER_3383_FIXTURE)
  set(level "${game}/data/kkrieger3383.kx")
  set(level_hash "f96af47de9558161b3203240af412c8050a574d2b72ac56323e7bb69554fcac6")
else()
  set(level "${KKRIEGER_2004_DATA}")
  set(level_hash "91f4a259108475be630469ca5944684e64bd51f46a329164fc36bd90747298d3")
  if(NOT EXISTS "${level}")
    message(FATAL_ERROR "Run macos/import_2004.py first and set KKRIEGER_2004_DATA to its output. See README.MD.")
  endif()
  add_compile_definitions(KKRIEGER_2004=1)
endif()
file(SHA256 "${level}" actual_hash)
if(NOT actual_hash STREQUAL level_hash)
  message(FATAL_ERROR "Unexpected game data in ${level}")
endif()
get_filename_component(level_name "${level}" NAME)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${level}")

set(game_sources
  ${game}/_types.cpp
  ${game}/_viruz2.cpp
  ${game}/engine.cpp
  ${game}/genbitmap.cpp
  ${game}/genblobspline.cpp
  ${game}/geneffect.cpp
  ${game}/genmaterial.cpp
  ${game}/genmesh.cpp
  ${game}/genminmesh.cpp
  ${game}/genoverlay.cpp
  ${game}/genscene.cpp
  ${game}/kdoc.cpp
  ${game}/kkriegergame.cpp
  ${game}/mainplayer.cpp
  ${game}/materials/material11.cpp
  ${game}/materials/material20.cpp
  ${game}/materials/materialdirect.cpp
  ${game}/materials/rtmanager.cpp
  ${game}/player_kkrieger/kkrieger_oplist.cpp
  ${game}/shadercodegen.cpp
)
add_library(kkrieger-core OBJECT ${game_sources} ${v2}/synth_core.cpp)
target_include_directories(kkrieger-core PRIVATE "${game}" "${game}/materials")
target_compile_features(kkrieger-core PRIVATE cxx_std_17)
target_compile_options(kkrieger-core PRIVATE
  -fms-extensions
  -Wno-writable-strings
  -Wno-ignored-attributes
  -Wno-register
)
target_compile_definitions(kkrieger-core PRIVATE sMACOS=1)
foreach(source IN LISTS game_sources)
  set_source_files_properties("${source}" PROPERTIES COMPILE_OPTIONS "-include;${CMAKE_CURRENT_LIST_DIR}/config.hpp")
endforeach()
set_source_files_properties("${v2}/synth_core.cpp" PROPERTIES COMPILE_DEFINITIONS "V2_NATIVE=1")

find_package(SDL2 CONFIG REQUIRED COMPONENTS SDL2-static)
find_library(CORE_TEXT CoreText REQUIRED)
find_library(CORE_GRAPHICS CoreGraphics REQUIRED)
find_library(CORE_FOUNDATION CoreFoundation REQUIRED)
find_library(IMAGE_IO ImageIO REQUIRED)
find_library(OPENGL OpenGL REQUIRED)
find_library(CARBON Carbon REQUIRED)

include(FetchContent)
cmake_policy(SET CMP0135 NEW)
FetchContent_Declare(MojoShader
  URL https://codeload.github.com/icculus/mojoshader/tar.gz/d4b40d87737d770fd62f256f9e718a65d223504f
  URL_HASH SHA256=5208f406f2863fead3e976d55ffbd8280d5213f960cdec17c13c8496f913596a
)
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
set(FLIP_VIEWPORT ON)
set(DEPTH_CLIPPING ON)
FetchContent_MakeAvailable(MojoShader)

set_source_files_properties("${level}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
add_executable(Kkrieger MACOSX_BUNDLE system.cpp renderer.cpp "${level}")
target_compile_definitions(Kkrieger PRIVATE
  GAME_DATA_NAME="${level_name}" GAME_DATA_SHA256="${level_hash}")
set_target_properties(Kkrieger PROPERTIES
  LINK_DEPENDS "${level}"
  MACOSX_BUNDLE_BUNDLE_NAME ".kkrieger"
  MACOSX_BUNDLE_GUI_IDENTIFIER "org.kkrieger.macos"
)
target_include_directories(Kkrieger PRIVATE "${game}" "${mojoshader_SOURCE_DIR}")
target_compile_features(Kkrieger PRIVATE cxx_std_17)
target_compile_definitions(Kkrieger PRIVATE sMACOS=1 GL_SILENCE_DEPRECATION)
target_compile_options(Kkrieger PRIVATE -fms-extensions -Wno-ignored-attributes -include "${CMAKE_CURRENT_LIST_DIR}/config.hpp")
target_link_libraries(Kkrieger PRIVATE kkrieger-core SDL2::SDL2-static mojoshader
  "${CORE_TEXT}" "${CORE_GRAPHICS}" "${CORE_FOUNDATION}" "${IMAGE_IO}" "${OPENGL}" "${CARBON}")

# Seal the level resource and the executable together for Launch Services.
add_custom_command(TARGET Kkrieger POST_BUILD
  COMMAND /usr/bin/codesign --force --sign - "$<TARGET_BUNDLE_DIR:Kkrieger>"
  VERBATIM
)

enable_testing()
add_test(NAME macos-replay COMMAND Kkrieger --smoke-test)
