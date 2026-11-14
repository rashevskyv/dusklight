// Prints what a nod implementation reads from a disc image, for comparing two
// implementations (or two images of the same disc) line by line: the disc
// header, the partition metadata blobs, every FST entry with a hash of the
// file's contents (read in uneven chunks, then again after a seek and through
// nod_buf_read), path lookups, seek and error edge cases, and the hash of the
// whole disc read through the disc handle, as Dusklight's disc check does.
//
//   nod-dump [--quick] <disc image>
//
// --quick skips reading file contents and the whole disc (a fast run that
// still opens every handle and walks the FST). On Switch, --close-socket
// closes the nxlink socket before exiting, as the first version did, and
// --crash writes through a null pointer (to check crash reports).
//
// Lines starting with "impl:" (the image format) and "time:" are expected to
// differ between implementations, images and machines; compare the rest:
//   diff <(grep -vE '^(impl|time):' a.txt) <(grep -vE '^(impl|time):' b.txt)
#include <nod.h>

#define XXH_INLINE_ALL
#include <xxhash.h>

#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef __SWITCH__
#include <switch.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace {

double secondsSince(std::chrono::steady_clock::time_point start) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

std::string hex(XXH128_hash_t h) {
  char buf[33];
  snprintf(buf, sizeof(buf), "%016" PRIx64 "%016" PRIx64, h.high64, h.low64);
  return buf;
}

std::string hashBytes(const void* data, size_t len) { return hex(XXH3_128bits(data, len)); }

const char* resultName(NodResult r) {
  switch (r) {
  case NOD_RESULT_OK: return "OK";
  case NOD_RESULT_ERR_IO: return "ERR_IO";
  case NOD_RESULT_ERR_FORMAT: return "ERR_FORMAT";
  case NOD_RESULT_ERR_NOT_FOUND: return "ERR_NOT_FOUND";
  case NOD_RESULT_ERR_INVALID_HANDLE: return "ERR_INVALID_HANDLE";
  case NOD_RESULT_ERR_OTHER: return "ERR_OTHER";
  }
  return "?";
}

// The image, read through stdio like aurora's SDL_IOStream.
int64_t readAt(void* user, uint64_t offset, void* out, size_t len) {
  FILE* f = static_cast<FILE*>(user);
  if (fseeko(f, static_cast<off_t>(offset), SEEK_SET) != 0) return -1;
  const size_t n = fread(out, 1, len, f);
  return n == 0 && ferror(f) ? -1 : static_cast<int64_t>(n);
}
int64_t streamLen(void* user) {
  FILE* f = static_cast<FILE*>(user);
  if (fseeko(f, 0, SEEK_END) != 0) return -1;
  return ftello(f);
}
int g_closed = 0;
void streamClose(void* user) {
  fclose(static_cast<FILE*>(user));
  ++g_closed;
}

struct Entry {
  uint32_t index;
  bool dir;
  uint32_t size;
  std::string path;
};

struct Walk {
  std::vector<Entry> entries;
  std::vector<std::pair<std::string, uint32_t>> dirs;  // path, end index
};

uint32_t onNode(uint32_t index, NodNodeKind kind, const char* name, uint32_t size, void* user) {
  auto* walk = static_cast<Walk*>(user);
  while (!walk->dirs.empty() && index >= walk->dirs.back().second) walk->dirs.pop_back();
  std::string path = (walk->dirs.empty() ? std::string{} : walk->dirs.back().first) + "/" + name;
  const bool dir = kind == NOD_NODE_KIND_DIRECTORY;
  walk->entries.push_back({index, dir, size, path});
  if (dir) walk->dirs.emplace_back(path, size);
  return index + 1;
}

// Reads exactly `len` bytes (a nod_read may return fewer than asked).
bool readFull(NodHandle* h, uint8_t* out, size_t len) {
  while (len > 0) {
    const int64_t n = nod_read(h, out, len);
    if (n <= 0) return false;
    out += n;
    len -= static_cast<size_t>(n);
  }
  return true;
}

std::string err() { return nod_error_message() ? nod_error_message() : "(none)"; }

std::string withError(NodResult r) { return std::string(resultName(r)) + (r == NOD_RESULT_OK ? "" : " \"" + err() + "\""); }

// Reads a handle to its end in chunks of uneven sizes; returns false on a read error.
bool readAll(NodHandle* h, std::vector<uint8_t>& out, uint64_t expect) {
  static const size_t chunks[] = {65536, 13, 1 << 20, 4093, 262144, 1};
  out.resize(static_cast<size_t>(expect));
  size_t got = 0;
  for (int i = 0;; ++i) {
    size_t want = chunks[i % 6];
    if (got + want > out.size()) want = out.size() - got;
    if (want == 0) {
      uint8_t extra;
      return nod_read(h, &extra, 1) == 0;  // at the end, reads return 0
    }
    const int64_t n = nod_read(h, out.data() + got, want);
    if (n <= 0) return false;
    got += static_cast<size_t>(n);
  }
}

bool g_quick = false;
size_t g_allocMiB = 0;

int run(const char* path) {
  FILE* f = fopen(path, "rb");
  if (f == nullptr) {
    printf("cannot open %s\n", path);
    return 1;
  }
  const NodDiscStream stream{f, readAt, streamLen, streamClose};
  NodHandle* disc = nullptr;
  NodResult r = nod_disc_open_stream(&stream, nullptr, &disc);
  printf("open: %s\n", resultName(r));
  if (r != NOD_RESULT_OK) {
    printf("error: %s\n", nod_error_message() ? nod_error_message() : "(none)");
    return 1;
  }

  NodDiscMeta dm{};
  r = nod_disc_meta(disc, &dm);
  printf("impl: disc_meta %s format=%d compression=%d lossless=%d\n", resultName(r), dm.format, dm.compression.kind,
         dm.lossless);
  printf("disc_size: %" PRIu64 "\n", nod_disc_size(disc));
  printf("partitions: %zu\n", nod_disc_partitions(disc, nullptr, 0));

  NodDiscHeader h{};
  r = nod_disc_header(disc, &h);
  printf("header: %s id=%.6s disc=%u version=%u audio=%u bufsize=%u gcn=%d wii=%d title=\"%.64s\" hash=%s\n",
         resultName(r), h.game_id, h.disc_num, h.disc_version, h.audio_streaming, h.audio_stream_buf_size,
         NOD_MAGIC_EQ(h.gcn_magic, GCN_MAGIC), NOD_MAGIC_EQ(h.wii_magic, WII_MAGIC), h.game_title,
         hashBytes(&h, sizeof(h)).c_str());

  NodHandle* part = nullptr;
  printf("partition kind update: %s\n",
         withError(nod_disc_open_partition_kind(disc, NOD_PARTITION_KIND_UPDATE, nullptr, &part)).c_str());
  printf("partition index 1: %s\n", withError(nod_disc_open_partition(disc, 1, nullptr, &part)).c_str());
  NodHandle* part0 = nullptr;
  printf("partition index 0: %s\n", resultName(nod_disc_open_partition(disc, 0, nullptr, &part0)));
  r = nod_disc_open_partition_kind(disc, NOD_PARTITION_KIND_DATA, nullptr, &part);
  printf("partition kind data: %s\n", resultName(r));
  if (r != NOD_RESULT_OK) return 1;
  printf("is_wii: %d\n", nod_partition_is_wii(part));

  NodPartitionMeta pm{};
  r = nod_partition_meta(part, &pm);
  printf("partition_meta: %s\n", resultName(r));
  const struct {
    const char* name;
    NodBlob blob;
  } blobs[] = {{"boot", pm.raw_boot}, {"bi2", pm.raw_bi2}, {"apploader", pm.raw_apploader}, {"dol", pm.raw_dol},
               {"fst", pm.raw_fst},   {"ticket", pm.raw_ticket}, {"tmd", pm.raw_tmd},
               {"cert_chain", pm.raw_cert_chain}, {"h3_table", pm.raw_h3_table}};
  for (const auto& b : blobs) {
    printf("meta %s: present=%d size=%zu hash=%s\n", b.name, b.blob.data != nullptr, b.blob.size,
           b.blob.data ? hashBytes(b.blob.data, b.blob.size).c_str() : "-");
  }

  Walk walk;
  nod_partition_iterate_fst(part, onNode, &walk);
  printf("fst entries: %zu\n", walk.entries.size());

  // Every file: chunked read, a seek into the middle, nod_buf_read; and a lookup by path.
  const auto filesStart = std::chrono::steady_clock::now();
  size_t files = 0, dirs = 0, found = 0;
  uint64_t bytes = 0;
  std::vector<uint8_t> data, tail;
  for (const Entry& e : walk.entries) {
    std::string upper = e.path;
    for (char& c : upper) c = (c >= 'a' && c <= 'z') ? c - 'a' + 'A' : c;
    NodNodeKind fk{};
    uint32_t flen = 0;
    const uint32_t fi = nod_partition_find_file(part, upper.c_str(), &fk, &flen);
    const bool lookup = fi == e.index && (fk == NOD_NODE_KIND_DIRECTORY) == e.dir && flen == e.size;
    found += lookup;
    if (e.dir) {
      ++dirs;
      NodHandle* fh = nullptr;
      printf("D %u end=%u find=%d open=%s %s\n", e.index, e.size, lookup,
             resultName(nod_partition_open_file(part, e.index, &fh)), e.path.c_str());
      continue;
    }
    ++files;
    NodHandle* fh = nullptr;
    r = nod_partition_open_file(part, e.index, &fh);
    std::string hash = "-";
    const char* seek = "-";
    const char* buf = "-";
    if (r == NOD_RESULT_OK) {
      if (g_quick) {
        nod_free(fh);
        printf("F %u size=%u find=%d open=%s %s\n", e.index, e.size, lookup, resultName(r), e.path.c_str());
        continue;
      }
      hash = readAll(fh, data, e.size) ? hashBytes(data.data(), data.size()) : "READ-ERROR";
      bytes += e.size;
      // Seek to the middle and read the rest.
      const uint64_t mid = e.size / 2;
      tail.assign(e.size - mid, 0);
      seek = nod_seek(fh, static_cast<int64_t>(mid), 0) == static_cast<int64_t>(mid) &&
                     readFull(fh, tail.data(), tail.size()) &&
                     std::memcmp(tail.data(), data.data() + mid, tail.size()) == 0
                 ? "ok"
                 : "BAD";
      // nod_buf_read over the first 1 MiB.
      nod_seek(fh, 0, 0);
      size_t at = 0, len = 0;
      bool same = true;
      const size_t limit = std::min<size_t>(data.size(), 1 << 20);
      while (at < limit) {
        const void* p = nod_buf_read(fh, &len);
        if (p == nullptr || len == 0) break;
        const size_t take = std::min(len, limit - at);
        same = same && std::memcmp(p, data.data() + at, take) == 0;
        nod_buf_consume(fh, take);
        at += take;
      }
      buf = same && at == limit ? "ok" : "BAD";
      nod_free(fh);
    }
    printf("F %u size=%u find=%d open=%s seek=%s buf=%s hash=%s %s\n", e.index, e.size, lookup, resultName(r), seek,
           buf, hash.c_str(), e.path.c_str());
  }
  printf("files: %zu dirs: %zu bytes: %" PRIu64 " found by path: %zu\n", files, dirs, bytes, found);
  const double filesTime = secondsSince(filesStart);
  printf("time: files %.1f s (each read in full, half again after a seek, up to 1 MiB through nod_buf_read)\n",
         filesTime);

  // Lookups that must fail or hit the root.
  for (const char* p : {"/", "", "//", "/nonexistent", "/res/nonexistent", "/res/../res"}) {
    NodNodeKind k{};
    uint32_t l = 0;
    const uint32_t i = nod_partition_find_file(part, p, &k, &l);
    printf("find \"%s\": %d kind=%d len=%u\n", p, i == NOD_FST_STOP ? -1 : static_cast<int>(i), i == NOD_FST_STOP ? -1 : k,
           i == NOD_FST_STOP ? 0 : l);
  }

  // Seek edge cases on the first non-empty file, the partition and the disc.
  for (const Entry& e : walk.entries) {
    if (e.dir || e.size < 16) continue;
    NodHandle* fh = nullptr;
    nod_partition_open_file(part, e.index, &fh);
    // (each call on its own line: argument evaluation order is unspecified)
    const int64_t s1 = nod_seek(fh, -1, 0);
    const int64_t s2 = nod_seek(fh, static_cast<int64_t>(e.size) + 100, 0);
    const int64_t s3 = nod_seek(fh, -5, 2);
    const int64_t s4 = nod_seek(fh, 10, 2);
    const int64_t s5 = nod_seek(fh, -1000000000, 1);
    const int64_t s6 = nod_seek(fh, 0, 9);
    printf("file seek (size %u): start-1=%" PRId64 " start+big=%" PRId64 " end-5=%" PRId64 " end+10=%" PRId64
           " cur-big=%" PRId64 " whence9=%" PRId64 "\n",
           e.size, s1, s2, s3, s4, s5, s6);
    uint8_t b[8];
    nod_seek(fh, -3, 2);
    const int64_t r1 = nod_read(fh, b, 8);
    const int64_t r2 = nod_read(fh, b, 8);
    printf("file read at end-3: %" PRId64 " then %" PRId64 "\n", r1, r2);
    nod_free(fh);
    break;
  }
  const int64_t p1 = nod_seek(part, -10, 2);
  const int64_t p2 = nod_seek(part, -1000000000000LL, 1);
  printf("partition seek: end-10=%" PRId64 " cur-big=%" PRId64 "\n", p1, p2);
  const int64_t d1 = nod_seek(disc, 0, 2);
  const int64_t d2 = nod_seek(disc, 5, 0);
  printf("disc seek: end=%" PRId64 " start+5=%" PRId64 "\n", d1, d2);
  NodHandle* bad = nullptr;
  printf("open_file on a directory: %s\n", withError(nod_partition_open_file(part, 1, &bad)).c_str());
  printf("open_file out of range: %s\n",
         withError(nod_partition_open_file(part, static_cast<uint32_t>(walk.entries.size() + 1), &bad)).c_str());
  printf("open_file on disc handle: %s\n", withError(nod_partition_open_file(disc, 1, &bad)).c_str());
  printf("header on partition handle: %s\n", withError(nod_disc_header(part, &h)).c_str());
  printf("disc seek error: \"%s\"\n", (nod_seek(disc, 0, 2), err()).c_str());
  nod_free(nullptr);

  // The whole disc, read through the disc handle as Dusklight's disc check does.
  nod_seek(disc, 0, 0);
  if (g_quick) {
    nod_free(part0);
    nod_free(disc);
    nod_free(part);
    printf("stream closed after freeing everything: %d\n", g_closed);
    return 0;
  }
  const auto discStart = std::chrono::steady_clock::now();
  XXH3_state_t* state = XXH3_createState();
  XXH3_128bits_reset(state);
  std::vector<uint8_t> chunk(1 << 20);
  uint64_t total = 0;
  for (;;) {
    const int64_t n = nod_read(disc, chunk.data(), chunk.size());
    if (n < 0) {
      printf("disc read error at %" PRIu64 "\n", total);
      break;
    }
    if (n == 0) break;
    XXH3_128bits_update(state, chunk.data(), static_cast<size_t>(n));
    total += static_cast<uint64_t>(n);
  }
  printf("disc read: %" PRIu64 " bytes xxh3_128=%s\n", total, hex(XXH3_128bits_digest(state)).c_str());
  XXH3_freeState(state);
  const double discTime = secondsSince(discStart);
  printf("time: disc %.1f s, %.1f MB/s\n", discTime, discTime > 0 ? total / discTime / 1e6 : 0.0);

  nod_free(part0);
  nod_free(disc);
  printf("stream closed after freeing the disc but not the partition: %d\n", g_closed);
  nod_free(part);
  printf("stream closed after freeing everything: %d\n", g_closed);
  return 0;
}

}  // namespace

#ifdef __SWITCH__
// Exit trace: what runs after main returns, in order (static and thread_local
// destructors and atexit handlers, then libnx's userAppExit). Written to the
// nxlink socket directly: newlib closes stdout partway through exit.
bool g_closeSocket = false;
bool g_crash = false;
int g_sock = -1;

void trace(const char* msg) {
  if (g_sock >= 0) {
    send(g_sock, msg, strlen(msg), 0);
  }
}

struct ExitTrace {
  ~ExitTrace() { trace("exit: static destructors\n"); }
} g_exitTrace;

__attribute__((destructor)) void finiTrace() { trace("exit: fini_array\n"); }

extern "C" void userAppInit(void) {
  socketInitializeDefault();
  g_sock = nxlinkStdio();
  setvbuf(stdout, nullptr, _IONBF, 0);
}

extern "C" void userAppExit(void) {
  trace("exit: userAppExit\n");
  socketExit();
}
#endif

int main(int argc, char** argv) {
  int arg = 1;
  for (; arg < argc && argv[arg][0] == '-'; ++arg) {
    if (strcmp(argv[arg], "--quick") == 0) {
      g_quick = true;
#ifdef __SWITCH__
    } else if (strcmp(argv[arg], "--close-socket") == 0) {
      g_closeSocket = true;
    } else if (strcmp(argv[arg], "--alloc") == 0 && arg + 1 < argc) {
      g_allocMiB = strtoul(argv[++arg], nullptr, 10);
    } else if (strcmp(argv[arg], "--crash") == 0) {
      g_crash = true;
#endif
    }
  }
#ifdef __SWITCH__
  atexit([] { trace("exit: atexit handlers\n"); });
  // A crash report left by hen_crash.c from an earlier run
  if (FILE* report = fopen("sdmc:/switch/hen-crash.txt", "r")) {
    printf("previous crash report (sdmc:/switch/hen-crash.txt):\n");
    char line[256];
    while (fgets(line, sizeof(line), report)) fputs(line, stdout);
    fclose(report);
    remove("sdmc:/switch/hen-crash.txt");
  } else {
    printf("no previous crash report\n");
  }
  u64 debugger = 0, total = 0, used = 0;
  svcGetInfo(&debugger, InfoType_DebuggerAttached, INVALID_HANDLE, 0);
  svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
  svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
  printf("debugger attached: %lu, memory used %lu of %lu MiB\n", debugger, used >> 20, total >> 20);
  if (g_allocMiB > 0) {
    std::vector<uint8_t> block(g_allocMiB << 20, 1);
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    printf("allocated and filled %zu MiB (memory used %lu MiB), freeing\n", g_allocMiB, used >> 20);
  }
  if (g_crash) {
    printf("crashing on purpose\n");
    *static_cast<volatile int*>(nullptr) = 1;
  }
#endif
  int rc = 2;
  if (arg >= argc) {
    printf("usage: nod-dump [--quick] <disc image>\n");
  } else {
    rc = run(argv[arg]);
  }
  printf("done: %d\n", rc);
#ifdef __SWITCH__
  if (g_closeSocket && g_sock >= 0) {
    close(g_sock);
  }
#endif
  return rc;
}
