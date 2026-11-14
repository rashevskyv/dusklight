# aurora on Switch 2: the first-frame test (main.c), built with the Switch2.cmake
# toolchain against the Switch 2 SDL3 and Dawn (see hen/cmake/HenDeps.cmake):
#   cmake -S hen/tests/first-frame -B <build> -DCMAKE_TOOLCHAIN_FILE=hen/cmake/Switch2.cmake \
#         -DCMAKE_PREFIX_PATH=<deps prefix> -DHEN_DAWN_SOURCE_DIR=<dawn checkout>
cmake_minimum_required(VERSION 3.25)
project(aurora_first_frame C CXX)

set(AURORA_DAWN_PROVIDER system CACHE STRING "")
set(AURORA_SDL3_PROVIDER system CACHE STRING "")
set(AURORA_ENABLE_DVD OFF CACHE BOOL "")
set(AURORA_ENABLE_CARD OFF CACHE BOOL "")
set(AURORA_ENABLE_THP OFF CACHE BOOL "")
set(AURORA_ENABLE_RMLUI OFF CACHE BOOL "")
set(AURORA_CACHE_USE_ZSTD OFF CACHE BOOL "")

set(DUSKLIGHT_DIR ${CMAKE_CURRENT_LIST_DIR}/../../..)
include(${DUSKLIGHT_DIR}/hen/cmake/HenDeps.cmake)
add_subdirectory(${DUSKLIGHT_DIR}/extern/aurora aurora)
hen_configure_aurora_deps()

add_executable(first_frame main.c)
target_link_libraries(first_frame PRIVATE aurora::core aurora::gx aurora::main aurora::vi hen_platform)

nx_generate_nacp(first_frame.nacp NAME "aurora first frame" AUTHOR "wowilookgood" VERSION "0.1")
nx_create_nro(first_frame NACP first_frame.nacp)
