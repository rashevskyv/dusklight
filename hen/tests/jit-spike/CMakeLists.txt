# kaiHEN JIT / code-patch spike (main.c; spec: hen/MODS-PORT-PLAN.md section 4).
# Needs only libounce and libkaihen. Out of tree, from the repo root:
#   cmake -S hen/tests/jit-spike -B <build> -DCMAKE_TOOLCHAIN_FILE=hen/cmake/Switch2.cmake
#   cmake --build <build>
cmake_minimum_required(VERSION 3.25)
project(jit_spike C)

add_executable(jit-spike main.c)
target_link_libraries(jit-spike PRIVATE kaihen)

nx_generate_nacp(jit-spike.nacp NAME "jit-spike" AUTHOR "wowilookgood" VERSION "0.1")
nx_create_nro(jit-spike NACP jit-spike.nacp)
