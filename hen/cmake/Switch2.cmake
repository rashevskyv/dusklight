# CMake toolchain for Switch 2 homebrew under kaiHEN, with the ounce devkit:
# devkitPro's Switch toolchain, with libounce in place of libnx and the Switch 2
# portlibs (OunceVK's Vulkan, EGL and GLES) searched before the Switch 1 ones.
#
#   cmake -DCMAKE_TOOLCHAIN_FILE=hen/cmake/Switch2.cmake ...
#
# DEVKITPRO must point at a devkitPro tree with the ounce devkit installed.
if(NOT DEFINED ENV{DEVKITPRO})
	message(FATAL_ERROR "Set DEVKITPRO to a devkitPro tree with the ounce devkit")
endif()

include($ENV{DEVKITPRO}/cmake/Switch.cmake)

# Platform/NintendoSwitch.cmake next to this file wraps devkitPro's (it sets
# the compiler and linker flags when the project starts)
list(PREPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_LIST_DIR})

# Search the Switch 2 portlibs and libounce first, and never libnx
list(REMOVE_ITEM ${DKP_PREFIX_VAR} ${DEVKITPRO}/libnx)
__dkp_platform_prefix(${DEVKITPRO}/portlibs/switch2 ${DEVKITPRO}/libounce)
set(DKP_INSTALL_PREFIX_INIT ${DEVKITPRO}/portlibs/switch2)

# pkg-config: the Switch 2 portlibs, then the Switch 1 ones
set(PKG_CONFIG_EXECUTABLE ${CMAKE_CURRENT_LIST_DIR}/switch2-pkg-config CACHE FILEPATH "" FORCE)

# Never pick up the build machine's packages (Homebrew, macOS frameworks)
set(CMAKE_FIND_FRAMEWORK NEVER)
set(CMAKE_FIND_APPBUNDLE NEVER)
set(CMAKE_FIND_USE_PACKAGE_REGISTRY OFF)
set(CMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY OFF)
