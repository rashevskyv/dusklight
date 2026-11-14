# Switch 2 (kaiHEN) version of devkitPro's NintendoSwitch platform, loaded
# through Switch2.cmake: devkitPro's settings with libounce as NX_ROOT, the
# Switch 2 portlibs on the include and library paths, and __SWITCH2__.
include_guard(GLOBAL)

set(NX_ROOT ${DEVKITPRO}/libounce)
foreach(lang IN ITEMS C CXX)
	set(CMAKE_${lang}_STANDARD_INCLUDE_DIRECTORIES
		"${NX_ROOT}/include;${DEVKITPRO}/portlibs/switch2/include;${DEVKITPRO}/portlibs/switch/include"
		CACHE STRING "")
endforeach()

include(${DEVKITPRO}/cmake/Platform/NintendoSwitch.cmake)

foreach(lang IN ITEMS C CXX ASM)
	string(APPEND CMAKE_${lang}_FLAGS_INIT " -D__SWITCH2__")
endforeach()
# newlib hides POSIX and BSD declarations (strerror_r, fdopen, ...) in strict
# modes like -std=c++20; glibc toolchains expose them (g++ defines _GNU_SOURCE).
foreach(lang IN ITEMS C CXX)
	string(APPEND CMAKE_${lang}_FLAGS_INIT " -D_DEFAULT_SOURCE")
endforeach()
string(PREPEND CMAKE_EXE_LINKER_FLAGS_INIT "-L${DEVKITPRO}/portlibs/switch2/lib ")
# No dynamic loader (CMake's generic default is libdl)
set(CMAKE_DL_LIBS "")
