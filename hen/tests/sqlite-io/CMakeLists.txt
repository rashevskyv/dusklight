# sqlite-io (main.c): SQLite with aurora's Switch 2 flags, and the POSIX file
# calls it relies on. -DSQLITE_SOURCE_DIR=<sqlite amalgamation> (the one aurora
# fetched: <build>/_deps/sqlite3-src). Mac, or Switch 2 with the Switch2.cmake toolchain.
cmake_minimum_required(VERSION 3.25)
project(sqlite_io C)
add_executable(sqlite-io main.c ${SQLITE_SOURCE_DIR}/sqlite3.c)
target_include_directories(sqlite-io PRIVATE ${SQLITE_SOURCE_DIR})
if (NINTENDO_SWITCH)
  target_compile_definitions(sqlite-io PRIVATE SQLITE_OMIT_WAL=1 SQLITE_MAX_MMAP_SIZE=0 SQLITE_OMIT_LOAD_EXTENSION=1
    SQLITE_DEFAULT_UNIX_VFS="unix-none" SQLITE_DISABLE_DIRSYNC=1)
  target_sources(sqlite-io PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../platform/hen_posix.c
    ${CMAKE_CURRENT_LIST_DIR}/../../platform/hen_fs.c)
  target_include_directories(sqlite-io PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../platform/include)
  target_link_options(sqlite-io PRIVATE -Wl,--wrap=rename)
  nx_generate_nacp(sqlite-io.nacp NAME "sqlite-io" AUTHOR "wowilookgood" VERSION "0.1")
  nx_create_nro(sqlite-io NACP sqlite-io.nacp)
endif ()
