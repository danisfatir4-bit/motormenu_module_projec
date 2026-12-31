cmake_minimum_required(VERSION 3.22)
project(motormenu LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

set(IMGUI_DIR ${CMAKE_SOURCE_DIR}/third_party/imgui)

# Dobby sebagai static library
set(DOBBY_GENERATE_SHARED OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/Dobby EXCLUDE_FROM_ALL)

add_library(motormenu SHARED
  src/main.cpp src/mod.cpp src/menu.cpp src/il2cpp.cpp
  ${IMGUI_DIR}/imgui.cpp
  ${IMGUI_DIR}/imgui_draw.cpp
  ${IMGUI_DIR}/imgui_tables.cpp
  ${IMGUI_DIR}/imgui_widgets.cpp
  ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp)

target_include_directories(motormenu PRIVATE
  src third_party/zygisk ${IMGUI_DIR} ${IMGUI_DIR}/backends)
target_compile_definitions(motormenu PRIVATE IMGUI_IMPL_OPENGL_ES3)
target_compile_options(motormenu PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_libraries(motormenu PRIVATE dobby log android EGL GLESv3)
target_link_options(motormenu PRIVATE -Wl,--exclude-libs,ALL -Wl,-z,max-page-size=16384 -s)

# Magisk/Zygisk mencari  zygisk/arm64-v8a.so
set_target_properties(motormenu PROPERTIES PREFIX "" OUTPUT_NAME "arm64-v8a")
