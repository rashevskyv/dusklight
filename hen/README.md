# hen/

Everything the Switch 2 port adds outside Dusklight's own sources. Install, status and build steps are in [README.switch2.md](README.switch2.md).

| Path | What it is |
|---|---|
| `build-deps.sh` | Builds SDL3 and Dawn for Switch 2 into one prefix. |
| `patches/sdl3-switch2.patch` | The port's changes to devkitPro's SDL3 Switch port. |
| `cmake/Switch2.cmake`, `cmake/Platform/` | CMake toolchain: devkitPro's Switch toolchain with libounce and the Switch 2 portlibs. |
| `cmake/Dusklight.cmake`, `cmake/HenDeps.cmake` | Included by the top-level `CMakeLists.txt` on Switch: dependency providers, SQLite flags, the `.nro`. |
| `platform/` | What libounce and newlib lack for Dawn, aurora and SQLite: `pipe` and `poll`, POSIX file semantics on the SD card, thread stacks and cores, the malloc lock, the Vulkan entry point, start-up and exit (`hen_app.c`). |
| `platform/hen_dev.c` | Test options of development builds (`-DHEN_DEV=ON`). Not compiled otherwise. |
| `nod/` | nod's C API for GameCube ISOs in C++, with its own README. |
| `tests/` | `first-frame` (aurora clearing the screen) and `sqlite-io` (the file calls SQLite relies on). |

The renderer's changes are in the aurora submodule (`extern/aurora`): the NWindow surface, resolution per console mode, the frame hold and the asynchronous Dawn cache.
