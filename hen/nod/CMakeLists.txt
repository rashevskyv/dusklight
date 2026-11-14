# nod's C API for GameCube ISOs, in C++ (see README.md). Provides nod::nod for
# aurora and borealis in place of the Rust library.
add_library(nod_gcn STATIC src/nod_gcn.cpp)
target_include_directories(nod_gcn PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include)
target_compile_features(nod_gcn PRIVATE cxx_std_17)
set_target_properties(nod_gcn PROPERTIES OUTPUT_NAME nod)
if (NOT TARGET nod::nod)
  add_library(nod::nod ALIAS nod_gcn)
endif ()
