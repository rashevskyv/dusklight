# nod for GameCube ISOs, in C++

aurora (`lib/dolphin/dvd`) and borealis (`disc.cpp`, Dusklight's disc check)
read the game disc through nod's C API. nod is a Rust crate, and Rust has no std
for libnx/libounce, so the Switch 2 build uses this instead: the same API
(`include/nod.h`, nod 2.0.0-alpha.12's header, unchanged) implemented in C++ for
GameCube discs in plain ISO form. CMake target: `nod::nod` (`nod_gcn`).

`include/nod.h` is from [nod](https://github.com/encounter/nod), copyright 2021
Luke Street, MIT licence (`LICENSE-MIT`; nod is MIT or Apache-2.0).

## Scope

- GameCube discs, ISO (raw) images. Other formats nod reads (RVZ, WIA, GCZ,
  CISO, WBFS, TGC, NFS) and Wii discs fail to open with `NOD_RESULT_ERR_FORMAT`
  and a message saying so. Convert with nod's CLI:
  `nodtool convert <image.rvz> <image.iso>` (lossless; it checks the result
  against Redump).
- Every function in `nod.h` is implemented, following nod-ffi's `lib.rs`:
  handles of one disc share the caller's stream, calls into it are serialized,
  and its `close` runs when the last handle is freed, or at once if opening
  fails. Seeking follows nod's readers (file handles clamp to the file, the disc
  handle can't seek from its end).

Differences from nod:
- FST names are passed through as bytes; nod decodes them from Shift JIS. The
  same for ASCII names (every name on GZ2E01 is ASCII).
- `nod_read` returns as much as asked, up to the end; nod may return less (the
  API allows both).
- `nod_partition_find_file` searches only inside the matched directory; nod's
  search can run on past it. Same results for every path on GZ2E01.
- No preloader threads; error messages for damaged images differ.

## Verification

`tests/nod-dump.cpp` prints what an implementation reads from a disc image:
- the disc header, and every partition metadata blob (boot, bi2, apploader,
  DOL, FST) with its hash;
- each FST entry with a hash of the file's contents, read in uneven chunks,
  again after a seek, and through `nod_buf_read`;
- a lookup of every path in upper case;
- seek and error edge cases;
- the hash of the whole disc read through the disc handle, as Dusklight's disc
  check reads it.

```sh
# this reader (macOS or Linux); add -DCMAKE_TOOLCHAIN_FILE=hen/cmake/Switch2.cmake for an .nro
cmake -S hen/nod/tests -B build/nod-dump && cmake --build build/nod-dump
# nod itself: cargo build --release -p nod-ffi in a nod checkout, then
cmake -S hen/nod/tests -B build/nod-dump-rust -DNOD_DUMP_RUST_DIR=<nod checkout>
diff <(grep -vE '^(impl|time):' a.txt) <(grep -vE '^(impl|time):' b.txt)
```

2026-11-09, GZ2E01 (USA), an RVZ dump matching Redump, converted to ISO with nodtool:
- nod reading the RVZ and nod reading the ISO: identical apart from the format
  line.
- nod and this reader, both on the ISO (Mac): identical, 3,801 lines:
  - 3,656 files and 104 directories, 1.04 GB of file data;
  - the whole-disc XXH3-128 is `14e886f08e548a000afde98a3195e788`, the hash
    Dusklight accepts for GZ2E01.
- An RVZ, a 100-byte file and a truncated ISO fail cleanly.
- This reader on the Switch 2 (`nod-dump.nro`, the same ISO on the SD card):
  identical to nod on the Mac.
  - Whole disc read in 3.7 s (392 MB/s).
  - Per-file pass in 14.1 s: every file in full, half of each again after a
    seek, and up to 1 MiB of each through `nod_buf_read`.
