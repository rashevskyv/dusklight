# nod-dump (nod-dump.cpp) against this reader or against nod itself.
#
#   Mac, this reader:  cmake -S hen/nod/tests -B <build>
#   Mac, nod (Rust):   cmake -S hen/nod/tests -B <build> -DNOD_DUMP_RUST_DIR=<nod checkout, built with
#                      `cargo build --release -p nod-ffi`>
#   Switch 2:          cmake -S hen/nod/tests -B <build> -DCMAKE_TOOLCHAIN_FILE=hen/cmake/Switch2.cmake
cmake_minimum_required(VERSION 3.25)
project(nod_dump C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(NOD_DUMP_RUST_DIR "" CACHE PATH "nod checkout to test instead of this reader")

include(FetchContent)
FetchContent_Declare(xxhash
  URL https://github.com/Cyan4973/xxHash/archive/refs/tags/v0.8.3.tar.gz
  URL_HASH SHA256=aae608dfe8213dfd05d909a57718ef82f30722c392344583d3f39050c7f29a80
  DOWNLOAD_EXTRACT_TIMESTAMP FALSE
  SOURCE_SUBDIR no-build)  # header only (XXH_INLINE_ALL): fetch, don't build
FetchContent_MakeAvailable(xxhash)

add_executable(nod-dump nod-dump.cpp)
target_include_directories(nod-dump PRIVATE ${xxhash_SOURCE_DIR})

if (NOD_DUMP_RUST_DIR)
  target_include_directories(nod-dump PRIVATE ${NOD_DUMP_RUST_DIR}/nod-ffi/include)
  target_link_libraries(nod-dump PRIVATE ${NOD_DUMP_RUST_DIR}/target/release/${CMAKE_SHARED_LIBRARY_PREFIX}nod${CMAKE_SHARED_LIBRARY_SUFFIX})
  set_target_properties(nod-dump PROPERTIES BUILD_RPATH ${NOD_DUMP_RUST_DIR}/target/release)
else ()
  add_subdirectory(.. nod)
  target_link_libraries(nod-dump PRIVATE nod::nod)
endif ()

if (NINTENDO_SWITCH)
  target_sources(nod-dump PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../platform/hen_crash.c)  # crash reports
  nx_generate_nacp(nod-dump.nacp NAME "nod-dump" AUTHOR "wowilookgood" VERSION "0.1")
  nx_create_nro(nod-dump NACP nod-dump.nacp)
endif ()
