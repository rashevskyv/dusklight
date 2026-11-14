#!/bin/bash
# Builds the Switch 2 dependencies of the Dusklight port into one prefix:
#   SDL3  devkitPro's Switch port (github.com/devkitPro/SDL, branch
#         switch-sdl-3.4) rebased onto release-3.4.10, with
#         hen/patches/sdl3-switch2.patch applied
#   Dawn  github.com/encounter/dawn at 1155e0ed (the commit aurora pins),
#         unmodified: Vulkan + Null backends, one static library, Switch platform
#
#   hen/build-deps.sh [sdl3|dawn ...]      (default: both)
#
# Environment, all four required:
#   DEVKITPRO   devkitPro tree with the ounce devkit (libounce, OunceVK)
#   HEN_DEPS    build and install folder (the prefix is $HEN_DEPS/prefix)
#   SDL3_DIR    SDL3 checkout, patched as above
#   DAWN_DIR    Dawn checkout
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
for var in DEVKITPRO HEN_DEPS SDL3_DIR DAWN_DIR; do
	[ -n "${!var:-}" ] || { echo "Set $var (see the top of $0)" >&2; exit 1; }
done
export DEVKITPRO
deps=$HEN_DEPS
sdl3=$SDL3_DIR
dawn=$DAWN_DIR
jobs=$(sysctl -n hw.ncpu 2>/dev/null || nproc)
[ -f "$DEVKITPRO/libounce/switch2_rules" ] || { echo "The ounce devkit isn't in $DEVKITPRO" >&2; exit 1; }
toolchain=(-DCMAKE_TOOLCHAIN_FILE="$here/cmake/Switch2.cmake" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$deps/prefix")
# No build-machine paths in the libraries (assert messages, debug information).
# CMake reads these when it first configures a build folder.
maps="-ffile-prefix-map=$sdl3=SDL -ffile-prefix-map=$dawn=dawn -ffile-prefix-map=$deps=deps -ffile-prefix-map=$DEVKITPRO=devkitpro"
export CFLAGS="${CFLAGS:-} $maps" CXXFLAGS="${CXXFLAGS:-} $maps" ASMFLAGS="${ASMFLAGS:-} $maps"

build_sdl3() {
	cmake -S "$sdl3" -B "$deps/build/sdl3" "${toolchain[@]}" \
		-DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DSDL_TEST_LIBRARY=OFF \
		-DSDL_GPU=OFF -DSDL_RENDER_GPU=OFF -DSDL_VULKAN=OFF -DSDL_CAMERA=OFF -DSDL_HIDAPI=OFF -DSDL_DIALOG=OFF
	cmake --build "$deps/build/sdl3" -j"$jobs"
	cmake --install "$deps/build/sdl3"
}

build_dawn() {
	# The configure step fetches Dawn's third-party sources into $dawn/third_party
	# and applies Dawn's Switch patch to its abseil. Only the library target is
	# built: abseil's own extras (its failure signal handler) don't build here.
	cmake -S "$dawn" -B "$deps/build/dawn" "${toolchain[@]}" \
		-DDAWN_FETCH_DEPENDENCIES=ON -DDAWN_ENABLE_INSTALL=ON -DDAWN_BUILD_MONOLITHIC_LIBRARY=STATIC \
		-DDAWN_PLATFORM_SWITCH=ON -DDAWN_BUILD_PROTOBUF=OFF -DTINT_BUILD_IR_BINARY=OFF -DDAWN_USE_BUILT_DXC=OFF \
		-DDAWN_ENABLE_VULKAN=ON -DDAWN_ENABLE_NULL=ON -DDAWN_ENABLE_D3D11=OFF -DDAWN_ENABLE_D3D12=OFF \
		-DDAWN_ENABLE_METAL=OFF -DDAWN_ENABLE_DESKTOP_GL=OFF -DDAWN_ENABLE_OPENGLES=OFF \
		-DDAWN_USE_X11=OFF -DDAWN_USE_WAYLAND=OFF -DDAWN_USE_GLFW=OFF -DDAWN_SUPPORTS_GLFW_FOR_WINDOWING=OFF \
		-DDAWN_BUILD_SAMPLES=OFF -DDAWN_BUILD_TESTS=OFF -DDAWN_BUILD_BENCHMARKS=OFF \
		-DTINT_BUILD_TESTS=OFF -DTINT_BUILD_CMD_TOOLS=OFF -DTINT_BUILD_BENCHMARKS=OFF
	cmake --build "$deps/build/dawn" --target webgpu_dawn -j"$jobs"
	cmake --install "$deps/build/dawn"
}

targets=("$@")
[ ${#targets[@]} -gt 0 ] || targets=(sdl3 dawn)
for t in "${targets[@]}"; do
	case $t in
	sdl3) build_sdl3 ;;
	dawn) build_dawn ;;
	*) echo "unknown target: $t" >&2; exit 2 ;;
	esac
done
