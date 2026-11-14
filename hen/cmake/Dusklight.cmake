# Dusklight on Switch 2: settings and dependencies for the top-level
# CMakeLists.txt, which includes this when NINTENDO_SWITCH is set (the
# hen/cmake/Switch2.cmake toolchain), before it adds aurora.
#
#   cmake -S . -B <build> -DCMAKE_TOOLCHAIN_FILE=hen/cmake/Switch2.cmake \
#         -DCMAKE_PREFIX_PATH=<deps prefix> -DHEN_DAWN_SOURCE_DIR=<dawn checkout>
include_guard(GLOBAL)

# No build-machine paths in the program (assert messages, debug information):
# source, build, Dawn, dependency and devkitPro folders get short names.
set(_hen_maps "-ffile-prefix-map=${CMAKE_SOURCE_DIR}=dusklight")
foreach(_dir IN LISTS CMAKE_PREFIX_PATH)
	string(APPEND _hen_maps " -ffile-prefix-map=${_dir}=deps")
endforeach()
string(APPEND _hen_maps " -ffile-prefix-map=${HEN_DAWN_SOURCE_DIR}=dawn -ffile-prefix-map=$ENV{DEVKITPRO}=devkitpro"
	" -ffile-prefix-map=${CMAKE_BINARY_DIR}=build")
foreach(_lang IN ITEMS C CXX ASM)
	string(APPEND CMAKE_${_lang}_FLAGS " ${_hen_maps}")
endforeach()

# aurora: SDL3 and Dawn are the Switch 2 builds in CMAKE_PREFIX_PATH (see
# hen/build-deps.sh); nod is the port's C++ reader for GameCube ISOs (hen/nod).
set(AURORA_DAWN_PROVIDER system CACHE STRING "" FORCE)
set(AURORA_SDL3_PROVIDER system CACHE STRING "" FORCE)
set(AURORA_NOD_PROVIDER system CACHE STRING "" FORCE)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../nod ${CMAKE_BINARY_DIR}/hen_nod)
set(nod_FOUND TRUE)  # AuroraNodProvider's system branch: use nod::nod as is

# GNU ld resolves static archives in one pass; the top-level CMakeLists groups
# the JSystem libraries (which reference each other) when CMake knows how.
# devkitPro's platform file doesn't say, so say it here.
set(CMAKE_LINK_GROUP_USING_RESCAN "LINKER:--start-group" "LINKER:--end-group")
set(CMAKE_LINK_GROUP_USING_RESCAN_SUPPORTED TRUE)

# Dusklight: no code mods (they load native libraries) and no Opus.
set(DUSK_ENABLE_CODE_MODS OFF CACHE BOOL "" FORCE)
set(DUSK_ENABLE_OPUS OFF CACHE BOOL "" FORCE)

# borealis: no network services (no HTTP, Discord or Sentry back ends). The
# HTTP, WebSocket and update APIs build with their "no back end" sources and
# fail at run time.
set(BOREALIS_HTTP_BACKEND none CACHE STRING "" FORCE)
set(BOREALIS_ENABLE_DISCORD OFF CACHE BOOL "" FORCE)
set(BOREALIS_ENABLE_SENTRY OFF CACHE BOOL "" FORCE)
set(BOREALIS_BUILD_TESTS OFF CACHE BOOL "" FORCE)

# HEN_DEV: a development build. It adds the test options of
# hen/platform/hen_dev.c (timed runs, cold caches, A/B switches) and aurora's
# frame and load statistics and test screenshots (AURORA_HEN_DEV). OFF, the
# release build, compiles none of it.
option(HEN_DEV "Development build: test options, statistics, test screenshots" OFF)
set(AURORA_HEN_DEV ${HEN_DEV} CACHE BOOL "" FORCE)
# HEN_CHAIN_DIR: optional, development builds only. A built checkout of a
# chained test launcher library (include/hen_chain.h, lib/libhen_chain.a) that
# lets the computer that sent the program say what runs next. It is not part
# of this repository; left empty, the program builds without it.
set(HEN_CHAIN_DIR "" CACHE PATH "Chained test launcher library (optional, development builds)")
set(HEN_CHAIN OFF)
if(HEN_DEV AND HEN_CHAIN_DIR)
	if(NOT EXISTS "${HEN_CHAIN_DIR}/include/hen_chain.h" OR NOT EXISTS "${HEN_CHAIN_DIR}/lib/libhen_chain.a")
		message(FATAL_ERROR "HEN_CHAIN_DIR: no built library in ${HEN_CHAIN_DIR}")
	endif()
	set(HEN_CHAIN ON)
endif()
message(STATUS "hen: HEN_DEV ${HEN_DEV}, chained test launcher ${HEN_CHAIN}")

include(${CMAKE_CURRENT_LIST_DIR}/HenDeps.cmake)

# Headers newlib and libounce lack (dlfcn.h), for every target in the build
include_directories(${CMAKE_CURRENT_LIST_DIR}/../platform/include)

# The .nro: Dusklight's res/ in romfs (SDL's base path on Switch is romfs:/),
# and its icon as the 256x256 JPEG hbmenu wants (made with macOS's sips).
function(hen_dusklight_nro target)
	target_link_libraries(${target} PRIVATE hen_platform)
	target_sources(${target} PRIVATE ${HEN_PLATFORM_DIR}/hen_app.c)  # romfs, sockets, log, exit
	if(HEN_DEV)
		target_sources(${target} PRIVATE ${HEN_PLATFORM_DIR}/hen_dev.c)  # test options
		set_source_files_properties(${HEN_PLATFORM_DIR}/hen_app.c PROPERTIES COMPILE_DEFINITIONS "HEN_DEV=1")
		if(HEN_CHAIN)
			set_source_files_properties(${HEN_PLATFORM_DIR}/hen_dev.c PROPERTIES
				COMPILE_DEFINITIONS "HEN_DEV=1;HEN_CHAIN=1" INCLUDE_DIRECTORIES "${HEN_CHAIN_DIR}/include")
			target_link_libraries(${target} PRIVATE ${HEN_CHAIN_DIR}/lib/libhen_chain.a)
		else()
			set_source_files_properties(${HEN_PLATFORM_DIR}/hen_dev.c PROPERTIES COMPILE_DEFINITIONS "HEN_DEV=1;HEN_CHAIN=0")
		endif()
	else()
		set_source_files_properties(${HEN_PLATFORM_DIR}/hen_app.c PROPERTIES COMPILE_DEFINITIONS "HEN_DEV=0")
	endif()
	target_link_options(${target} PRIVATE -Wl,--wrap=main)  # exit diagnostics in hen_app.c
	set(_romfs ${CMAKE_CURRENT_BINARY_DIR}/romfs)
	file(MAKE_DIRECTORY ${_romfs})
	add_custom_command(TARGET ${target} POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/res ${_romfs}/res
		COMMENT "Staging romfs")
	set(_icon_args)
	find_program(HEN_SIPS sips)
	if(HEN_SIPS)
		set(_icon ${CMAKE_CURRENT_BINARY_DIR}/icon.jpg)
		execute_process(COMMAND ${HEN_SIPS} -s format jpeg -z 256 256 ${CMAKE_SOURCE_DIR}/res/icon.png --out ${_icon}
			OUTPUT_QUIET RESULT_VARIABLE _sips_result)
		if(_sips_result EQUAL 0)
			set(_icon_args ICON ${_icon})
		endif()
	endif()
	nx_generate_nacp(${target}.nacp NAME "Dusklight (Switch 2 port)" AUTHOR "wowilookgood"
		VERSION "${BOREALIS_APP_SHORT_VERSION}")
	nx_create_nro(${target} NACP ${target}.nacp ${_icon_args} ROMFS ${_romfs})
endfunction()
