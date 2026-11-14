# Dependencies of aurora-based programs on Switch 2 (the tests and Dusklight).
# Include this before aurora, and call hen_configure_aurora_deps() after it
# (and after borealis, when there is one).
#
# Expects CMAKE_PREFIX_PATH to hold the prefix with the Switch 2 builds of SDL3
# and Dawn, and HEN_DAWN_SOURCE_DIR the Dawn checkout that Dawn was built from.
include_guard(GLOBAL)

set(HEN_PLATFORM_DIR ${CMAKE_CURRENT_LIST_DIR}/../platform)

# Dawn's installed config links Threads::Threads without finding it
find_package(Threads REQUIRED)
set(CMAKE_FIND_PACKAGE_TARGETS_GLOBAL ON)
find_package(Dawn REQUIRED CONFIG)
set(CMAKE_FIND_PACKAGE_TARGETS_GLOBAL OFF)

# abseil: Dawn's static library already holds the abseil code it uses, built
# from its Switch-patched copy. aurora gets those headers and Dawn's code
# rather than a second, unpatched abseil.
if(NOT HEN_DAWN_SOURCE_DIR OR NOT EXISTS ${HEN_DAWN_SOURCE_DIR}/third_party/abseil-cpp/absl)
	message(FATAL_ERROR "Set HEN_DAWN_SOURCE_DIR to the Dawn checkout (with third_party/abseil-cpp)")
endif()
foreach(component IN ITEMS flat_hash_map btree)
	add_library(absl::${component} INTERFACE IMPORTED GLOBAL)
	set_target_properties(absl::${component} PROPERTIES
		INTERFACE_INCLUDE_DIRECTORIES ${HEN_DAWN_SOURCE_DIR}/third_party/abseil-cpp
		INTERFACE_LINK_LIBRARIES dawn::webgpu_dawn)
endforeach()

add_subdirectory(${HEN_PLATFORM_DIR} hen_platform)

function(hen_configure_aurora_deps)
	# SQLite without memory mapping or loadable extensions (Horizon maps no
	# files; newlib has no dlfcn.h; platform/include/sys/mman.h declares the
	# mmap SQLite's tables refer to). No file locking (the "unix-none" VFS by
	# default): libnx files don't support fcntl locks, and each cache database
	# has one connection in one process. WAL in exclusive locking mode (the
	# default here), which keeps the WAL index in heap memory instead of a
	# mapped -shm file: the caches ask for WAL with synchronous=NORMAL, so a
	# commit appends to the -wal file without a sync. In rollback-journal mode a
	# commit took ~130 ms on the SD card. No directory fsync (directories can't
	# be opened as files).
	if(TARGET sqlite3)
		get_target_property(_real sqlite3 ALIASED_TARGET)
		if(NOT _real)
			target_compile_definitions(sqlite3 PRIVATE SQLITE_DEFAULT_LOCKING_MODE=1 SQLITE_MAX_MMAP_SIZE=0
				SQLITE_OMIT_LOAD_EXTENSION=1 SQLITE_DEFAULT_UNIX_VFS="unix-none" SQLITE_DISABLE_DIRSYNC=1)
		endif()
	endif()
	# imgui's "open in shell" default uses execvp/waitpid
	if(TARGET imgui)
		target_compile_definitions(imgui PUBLIC IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS)
	endif()
	# borealis::crash: Switch version (POSIX signals and dladdr aren't there)
	if(TARGET borealis_crash)
		set_property(TARGET borealis_crash PROPERTY SOURCES ${HEN_PLATFORM_DIR}/borealis_crash_switch.cpp)
	endif()
	if(TARGET TracyClient)
		target_compile_definitions(TracyClient PRIVATE "TRACY_PLATFORM_HEADER=\"${HEN_PLATFORM_DIR}/tracy_switch.h\"")
	endif()
endfunction()
