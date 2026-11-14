# Dusklight on Switch 2

An unofficial port of [Dusklight](https://github.com/TwilitRealm/dusklight) v2.0.3 to a Switch 2 running kaiHEN, modified from upstream commit 77705f8bb in November 2026.
<!-- LINK PLACEHOLDER: link kaiHEN and its devkit here once their repositories are public -->
It is not affiliated with Twilit Realm. Report problems in this fork's issue tracker, not upstream.

## Status

Measured on 2026-11-13 on one console and one 4K TV with the USA GameCube disc (GZ2E01):

| Mode | Output | Internal | Frame rate (median) |
|---|---|---|---|
| Docked | 3840x2160 | 1440p | 60.0 fps |
| Handheld | 1920x1080 | 1080p | 60.0 fps |

The game boots, plays and saves. Resolution is automatic: docking or undocking while the game runs switches it, in 403 ms to handheld and 596 ms back to 4K, one long frame each.

Not tested: 1080p TVs, the European and Japanese discs, sleep and the HOME menu, the capture button.

Not available: Wii discs, RVZ images, code mods, the updater, Discord presence.

## Install

No game data is included. You need your own dump of the game as a plain GameCube `.iso`; `nodtool convert image.rvz image.iso` converts a compressed one. An image that does not hash as a retail disc is reported as corrupt or modified.

1. Copy `dusklight.nro` to `/switch/` on the SD card.
2. Copy your image to `/switch/Dusklight/`. The first `.iso` or `.gcm` there, by name, is used.
3. Start Dusklight from the homebrew menu.

Saves, settings and shader caches also live in `/switch/Dusklight/`.

## Differences from the PC version

- Resolution follows the console's mode; the Internal Resolution setting is removed.
- "Unlock Framerate" (60 fps) is the default.
- Options go in `/switch/Dusklight/hen-args.txt`, separated by spaces: `--hen-log-file PATH` writes the log to the card, `--hen-output-height N` sets the docked output height.

## Known issues

- The first visit to an area hitches while its pipelines compile. The last complete frame stays up meanwhile, for up to 265 ms measured. The worst single frame was 162 ms, at a save load. Compiled pipelines are cached on the card.
- Docked output is always requested as 4K. If a 1080p TV shows a cropped picture, put `--hen-output-height 1080` in the args file.
- With a report, attach the file written by `--hen-log-file /switch/Dusklight/log.txt`.

## Building

Needs a devkitPro tree with the ounce devkit (20261113f), CMake 3.25+ and Python 3. Built on macOS only so far. Prerequisites:

- this repository with its submodules; `extern/aurora` is pinned to the port's aurora fork;
- [devkitPro's SDL](https://github.com/devkitPro/SDL), branch `switch-sdl-3.4`, rebased onto `release-3.4.10`, with `hen/patches/sdl3-switch2.patch` applied (`git apply`);
- [encounter/dawn](https://github.com/encounter/dawn) at 1155e0ed, unmodified.

```sh
export DEVKITPRO=/path/to/devkitpro
export HEN_DEPS=/path/to/deps SDL3_DIR=/path/to/SDL DAWN_DIR=/path/to/dawn
hen/build-deps.sh
cmake -S . -B build/switch2 \
  -DCMAKE_TOOLCHAIN_FILE=hen/cmake/Switch2.cmake \
  -DCMAKE_PREFIX_PATH=$HEN_DEPS/prefix -DHEN_DAWN_SOURCE_DIR=$DAWN_DIR
cmake --build build/switch2 --target dusklight_nro
```

`-DHEN_DEV=ON` adds test options and statistics. [hen/README.md](README.md) lists the folders.

## Credits and licence

The game is the work of the Dusklight team at Twilit Realm, built on the [TP decompilation](https://github.com/zeldaret/tp) and [Aurora](https://github.com/encounter/aurora). The port uses devkitPro's toolchain and SDL port, and Dawn.

CC0 1.0, as upstream ([LICENSE.md](../LICENSE.md)). `hen/nod/include/nod.h` is from nod, MIT (`hen/nod/LICENSE-MIT`).
