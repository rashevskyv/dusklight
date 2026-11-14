// nod's C API (include/nod.h, from nod 2.0.0-alpha.12) for GameCube discs in
// plain ISO form, written in C++ for targets without Rust's std (libnx,
// libounce). Behaviour follows nod-ffi's lib.rs at that version; differences
// are listed in README.md.

#include <nod.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

static_assert(sizeof(NodDiscHeader) == 0x400, "NodDiscHeader must match the on-disc header");

namespace {

constexpr uint32_t kHandleMagic = 0x4E4F4448;  // 'NODH'
constexpr uint64_t kBootSize = 0x440;           // boot.bin: disc header, debug header, boot header
constexpr uint64_t kBootHeaderOffset = 0x420;   // boot header (dol, fst offsets) inside boot.bin
constexpr uint64_t kBi2Size = 0x2000;
constexpr uint64_t kApploaderOffset = kBootSize + kBi2Size;
constexpr uint64_t kApploaderHeaderSize = 0x20;
constexpr uint64_t kDolHeaderSize = 0x100;
constexpr uint64_t kFstNodeSize = 12;
constexpr size_t kBufReadSize = 0x10000;

// Last error, per thread, as in nod (`nod_error_message`).
thread_local std::string t_error;
thread_local bool t_hasError = false;

void clearError() {
  t_hasError = false;
  t_error.clear();
}

NodResult fail(NodResult result, std::string message) {
  t_error = std::move(message);
  t_hasError = true;
  return result;
}

uint32_t be32(const uint8_t* p) {
  return (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | uint32_t{p[3]};
}

// The caller's stream. Every handle opened from one disc shares it; calls into it
// are serialized, and `close` runs when the last handle is freed (as in nod).
struct Stream {
  NodDiscStream cb;
  uint64_t length = 0;
  std::mutex lock;

  explicit Stream(const NodDiscStream& stream) : cb(stream) {}
  ~Stream() { cb.close(cb.user_data); }
  Stream(const Stream&) = delete;
  Stream& operator=(const Stream&) = delete;

  // Reads exactly `len` bytes at `offset`. A short read is an error, as in nod.
  bool readExact(uint64_t offset, void* out, size_t len) {
    auto* dst = static_cast<uint8_t*>(out);
    std::lock_guard guard(lock);
    while (len > 0) {
      const int64_t n = cb.read_at(cb.user_data, offset, dst, len);
      if (n <= 0 || static_cast<uint64_t>(n) > len) {
        return false;
      }
      dst += n;
      offset += static_cast<uint64_t>(n);
      len -= static_cast<size_t>(n);
    }
    return true;
  }
};

struct FstNode {
  uint8_t kind;          // 0 file, 1 directory, anything else invalid (reported as a file)
  uint32_t nameOffset;   // into the string table
  uint32_t offset;       // file: data offset on disc; directory: parent index
  uint32_t length;       // file: size in bytes; directory: index one past its last child
};

// What nod reads when it opens a partition (GameCube: the whole disc).
struct PartitionData {
  std::vector<uint8_t> boot, bi2, apploader, fst, dol;

  // Nodes and string table of the FST, as nod's `Fst::new` splits them.
  bool fstNodes(const char** error, uint32_t* count, const uint8_t** strings, size_t* stringsLen) const {
    if (fst.size() < kFstNodeSize) {
      *error = "FST root node not found";
      return false;
    }
    const uint64_t stringBase = uint64_t{be32(fst.data() + 8)} * kFstNodeSize;
    if (stringBase > fst.size()) {
      *error = "FST string table out of bounds";
      return false;
    }
    *count = be32(fst.data() + 8);
    *strings = fst.data() + stringBase;
    *stringsLen = fst.size() - stringBase;
    return true;
  }

  FstNode node(uint32_t index) const {
    const uint8_t* p = fst.data() + uint64_t{index} * kFstNodeSize;
    return FstNode{p[0], be32(p) & 0xFFFFFF, be32(p + 4), be32(p + 8)};
  }
};

enum class Kind { Disc, Partition, File };

}  // namespace

struct NodHandle {
  uint32_t magic = kHandleMagic;
  Kind kind;
  std::shared_ptr<Stream> stream;
  std::shared_ptr<const PartitionData> partition;  // Partition handles
  uint8_t header[sizeof(NodDiscHeader)] = {};      // Disc handles
  uint64_t base = 0;  // where the handle's data starts in the stream
  uint64_t size = 0;  // and its length
  uint64_t pos = 0;
  // nod_buf_read's window: `bufLen` bytes from `bufStart`.
  std::vector<uint8_t> buf;
  uint64_t bufStart = 0;
  size_t bufLen = 0;

  NodHandle(Kind kind, std::shared_ptr<Stream> stream) : kind(kind), stream(std::move(stream)) {}
  ~NodHandle() { magic = 0; }
};

namespace {

bool validHandle(const NodHandle* handle) { return handle != nullptr && handle->magic == kHandleMagic; }

NodResult invalidHandle(const NodHandle* handle) {
  return fail(NodResult::NOD_RESULT_ERR_INVALID_HANDLE, handle == nullptr ? "null handle" : "invalid handle");
}

// Names of image formats nod can read and this reader can't, by their magic.
const char* compressedFormatName(const uint8_t* p) {
  if (std::memcmp(p, "RVZ\x01", 4) == 0) return "RVZ";
  if (std::memcmp(p, "WIA\x01", 4) == 0) return "WIA";
  if (std::memcmp(p, "WBFS", 4) == 0) return "WBFS";
  if (std::memcmp(p, "CISO", 4) == 0) return "CISO";
  if (std::memcmp(p, "EGGS", 4) == 0) return "NFS";
  if (std::memcmp(p, "\x01\xC0\x0B\xB1", 4) == 0) return "GCZ";
  if (std::memcmp(p, "\xAE\x0F\x38\xA2", 4) == 0) return "TGC";
  return nullptr;
}

NodResult readBlob(Stream& stream, uint64_t offset, uint64_t len, std::vector<uint8_t>& out, const char* what) {
  if (offset > stream.length || len > stream.length - offset) {
    return fail(NodResult::NOD_RESULT_ERR_IO, std::string(what) + ": out of the disc image's bounds");
  }
  out.resize(static_cast<size_t>(len));
  if (!stream.readExact(offset, out.data(), out.size())) {
    return fail(NodResult::NOD_RESULT_ERR_IO, std::string("Reading ") + what);
  }
  return NodResult::NOD_RESULT_OK;
}

// nod's `read_part_meta` for a GameCube disc.
NodResult readPartitionData(Stream& stream, PartitionData& part) {
  NodResult r;
  if ((r = readBlob(stream, 0, kBootSize, part.boot, "boot.bin")) != NodResult::NOD_RESULT_OK) return r;
  if ((r = readBlob(stream, kBootSize, kBi2Size, part.bi2, "bi2.bin")) != NodResult::NOD_RESULT_OK) return r;

  std::vector<uint8_t> apploaderHeader;
  if ((r = readBlob(stream, kApploaderOffset, kApploaderHeaderSize, apploaderHeader, "apploader header")) !=
      NodResult::NOD_RESULT_OK) {
    return r;
  }
  const uint64_t apploaderSize =
      kApploaderHeaderSize + be32(apploaderHeader.data() + 0x14) + be32(apploaderHeader.data() + 0x18);
  if ((r = readBlob(stream, kApploaderOffset, apploaderSize, part.apploader, "apploader")) !=
      NodResult::NOD_RESULT_OK) {
    return r;
  }

  const uint8_t* bootHeader = part.boot.data() + kBootHeaderOffset;
  const uint64_t dolOffset = be32(bootHeader + 0);
  const uint64_t fstOffset = be32(bootHeader + 4);
  const uint64_t fstSize = be32(bootHeader + 8);
  if ((r = readBlob(stream, fstOffset, fstSize, part.fst, "partition FST")) != NodResult::NOD_RESULT_OK) return r;

  // The DOL ends where its furthest text or data section ends.
  std::vector<uint8_t> dolHeader;
  if ((r = readBlob(stream, dolOffset, kDolHeaderSize, dolHeader, "DOL header")) != NodResult::NOD_RESULT_OK) {
    return r;
  }
  uint64_t dolSize = 0;
  for (int i = 0; i < 18; ++i) {  // 7 text + 11 data sections: offsets at 0x00, sizes at 0x90
    dolSize = std::max(dolSize, uint64_t{be32(dolHeader.data() + i * 4)} + be32(dolHeader.data() + 0x90 + i * 4));
  }
  if (dolSize < kDolHeaderSize) {
    return fail(NodResult::NOD_RESULT_ERR_FORMAT, "DOL sections end inside the DOL header");
  }
  return readBlob(stream, dolOffset, dolSize, part.dol, "DOL");
}

NodResult openPartition(NodHandle* disc, NodHandle** out) {
  auto part = std::make_shared<PartitionData>();
  if (const NodResult r = readPartitionData(*disc->stream, *part); r != NodResult::NOD_RESULT_OK) {
    return r;
  }
  auto* handle = new NodHandle(Kind::Partition, disc->stream);
  handle->partition = std::move(part);
  handle->size = disc->size;
  *out = handle;
  return NodResult::NOD_RESULT_OK;
}

// stdio stream for nod_disc_open.
struct FileStream {
  FILE* file;
};

int64_t fileReadAt(void* userData, uint64_t offset, void* out, size_t len) {
  auto* fs = static_cast<FileStream*>(userData);
  if (fseeko(fs->file, static_cast<off_t>(offset), SEEK_SET) != 0) {
    return -1;
  }
  const size_t n = fread(out, 1, len, fs->file);
  if (n == 0 && ferror(fs->file)) {
    return -1;
  }
  return static_cast<int64_t>(n);
}

int64_t fileLen(void* userData) {
  auto* fs = static_cast<FileStream*>(userData);
  if (fseeko(fs->file, 0, SEEK_END) != 0) {
    return -1;
  }
  return static_cast<int64_t>(ftello(fs->file));
}

void fileClose(void* userData) {
  auto* fs = static_cast<FileStream*>(userData);
  fclose(fs->file);
  delete fs;
}

}  // namespace

extern "C" {

const char* nod_error_message(void) { return t_hasError ? t_error.c_str() : nullptr; }

NodResult nod_disc_open_stream(const NodDiscStream* stream, const NodDiscOptions* options, NodHandle** out) {
  (void)options;  // no preloader; encryption modes only concern Wii discs
  clearError();
  if (stream == nullptr || out == nullptr) {
    return fail(NodResult::NOD_RESULT_ERR_INVALID_HANDLE, "null pointer argument");
  }
  // From here on the stream is ours: it is closed when the last handle goes, or
  // right away if opening fails (nod drops it the same way).
  auto shared = std::make_shared<Stream>(*stream);
  const int64_t len = shared->cb.stream_len(shared->cb.user_data);
  if (len < 0) {
    return fail(NodResult::NOD_RESULT_ERR_IO, "NodDiscStream.stream_len callback failed");
  }
  shared->length = static_cast<uint64_t>(len);

  auto handle = std::make_unique<NodHandle>(Kind::Disc, shared);
  if (shared->length < sizeof(handle->header) ||
      !shared->readExact(0, handle->header, sizeof(handle->header))) {
    return fail(NodResult::NOD_RESULT_ERR_FORMAT, "Disc image is too small");
  }
  if (const char* format = compressedFormatName(handle->header)) {
    return fail(NodResult::NOD_RESULT_ERR_FORMAT,
                std::string(format) + " images aren't supported by this reader; convert the disc to ISO");
  }
  NodDiscHeader header;
  std::memcpy(&header, handle->header, sizeof(header));
  if (NOD_MAGIC_EQ(header.wii_magic, WII_MAGIC)) {
    return fail(NodResult::NOD_RESULT_ERR_FORMAT, "Wii discs aren't supported by this reader");
  }
  if (!NOD_MAGIC_EQ(header.gcn_magic, GCN_MAGIC)) {
    return fail(NodResult::NOD_RESULT_ERR_FORMAT, "Not a GameCube disc image");
  }
  handle->size = shared->length;
  *out = handle.release();
  return NodResult::NOD_RESULT_OK;
}

NodResult nod_disc_open(const char* path, const NodDiscOptions* options, NodHandle** out) {
  clearError();
  if (path == nullptr || out == nullptr) {
    return fail(NodResult::NOD_RESULT_ERR_INVALID_HANDLE, "null pointer argument");
  }
  FILE* file = fopen(path, "rb");
  if (file == nullptr) {
    return fail(NodResult::NOD_RESULT_ERR_IO, std::string(path) + ": " + std::strerror(errno));
  }
  const NodDiscStream stream{new FileStream{file}, fileReadAt, fileLen, fileClose};
  return nod_disc_open_stream(&stream, options, out);
}

NodResult nod_disc_open_partition(NodHandle* disc, uint32_t index, const NodPartitionOptions* options,
                                  NodHandle** out) {
  (void)options;  // hash validation only concerns Wii discs
  clearError();
  if (out == nullptr) {
    return fail(NodResult::NOD_RESULT_ERR_INVALID_HANDLE, "null pointer argument");
  }
  if (!validHandle(disc)) {
    return invalidHandle(disc);
  }
  if (disc->kind != Kind::Disc) {
    return fail(NodResult::NOD_RESULT_ERR_INVALID_HANDLE, "handle is not a disc");
  }
  if (index != 0) {
    return fail(NodResult::NOD_RESULT_ERR_FORMAT, "disc format error: GameCube discs only have one partition");
  }
  return openPartition(disc, out);
}

NodResult nod_disc_open_partition_kind(NodHandle* disc, uint32_t kind, const NodPartitionOptions* options,
                                       NodHandle** out) {
  (void)options;
  clearError();
  if (out == nullptr) {
    return fail(NodResult::NOD_RESULT_ERR_INVALID_HANDLE, "null pointer argument");
  }
  if (!validHandle(disc)) {
    return invalidHandle(disc);
  }
  if (disc->kind != Kind::Disc) {
    return fail(NodResult::NOD_RESULT_ERR_INVALID_HANDLE, "handle is not a disc");
  }
  if (kind != NOD_PARTITION_KIND_DATA) {
    return fail(NodResult::NOD_RESULT_ERR_FORMAT, "disc format error: GameCube discs only have a data partition");
  }
  return openPartition(disc, out);
}

NodResult nod_partition_open_file(NodHandle* partition, uint32_t fst_index, NodHandle** out) {
  clearError();
  if (out == nullptr) {
    return fail(NodResult::NOD_RESULT_ERR_INVALID_HANDLE, "null pointer argument");
  }
  if (!validHandle(partition)) {
    return invalidHandle(partition);
  }
  if (partition->kind != Kind::Partition) {
    return fail(NodResult::NOD_RESULT_ERR_INVALID_HANDLE, "handle is not a partition");
  }
  const PartitionData& part = *partition->partition;
  const char* error;
  uint32_t count;
  const uint8_t* strings;
  size_t stringsLen;
  if (!part.fstNodes(&error, &count, &strings, &stringsLen)) {
    return fail(NodResult::NOD_RESULT_ERR_FORMAT, error);
  }
  if (fst_index >= count) {
    return fail(NodResult::NOD_RESULT_ERR_NOT_FOUND,
                "FST index " + std::to_string(fst_index) + " out of range (total: " + std::to_string(count) + ")");
  }
  const FstNode node = part.node(fst_index);
  if (node.kind != 0) {
    return fail(NodResult::NOD_RESULT_ERR_FORMAT, "node is not a file");
  }
  const Stream& stream = *partition->stream;
  if (node.offset > stream.length || node.length > stream.length - node.offset) {
    return fail(NodResult::NOD_RESULT_ERR_IO, "file data is outside the disc image");
  }
  auto* handle = new NodHandle(Kind::File, partition->stream);
  handle->base = node.offset;
  handle->size = node.length;
  *out = handle;
  return NodResult::NOD_RESULT_OK;
}

void nod_free(NodHandle* handle) {
  if (validHandle(handle)) {
    delete handle;
  }
}

int64_t nod_read(NodHandle* handle, uint8_t* buf, size_t len) {
  clearError();
  if (!validHandle(handle)) {
    invalidHandle(handle);
    return -1;
  }
  if (buf == nullptr && len > 0) {
    fail(NodResult::NOD_RESULT_ERR_INVALID_HANDLE, "null pointer argument");
    return -1;
  }
  if (handle->pos >= handle->size) {
    return 0;
  }
  const size_t n = static_cast<size_t>(std::min<uint64_t>(len, handle->size - handle->pos));
  if (!handle->stream->readExact(handle->base + handle->pos, buf, n)) {
    fail(NodResult::NOD_RESULT_ERR_IO, "NodDiscStream.read_at callback failed");
    return -1;
  }
  handle->pos += n;
  return static_cast<int64_t>(n);
}

int64_t nod_seek(NodHandle* handle, int64_t offset, int32_t whence) {
  clearError();
  if (!validHandle(handle)) {
    invalidHandle(handle);
    return -1;
  }
  // As nod's readers seek: relative positions saturate at 0 and UINT64_MAX and
  // the disc can't seek from its end. A file seeks in disc offsets (nod's
  // WindowedReader: from the start it adds with wrap-around, as nod's release
  // builds do) and is then clamped to the file.
  const auto saturatingAdd = [](uint64_t base, int64_t delta) -> uint64_t {
    if (delta < 0) {
      const uint64_t d = static_cast<uint64_t>(-(delta + 1)) + 1;
      return d > base ? 0 : base - d;
    }
    const uint64_t d = static_cast<uint64_t>(delta);
    return d > UINT64_MAX - base ? UINT64_MAX : base + d;
  };
  const uint64_t begin = handle->base;
  const uint64_t end = handle->base + handle->size;
  uint64_t pos;  // in stream offsets
  switch (whence) {
  case 0: pos = begin + static_cast<uint64_t>(offset); break;
  case 1: pos = saturatingAdd(begin + handle->pos, offset); break;
  case 2:
    if (handle->kind == Kind::Disc) {
      fail(NodResult::NOD_RESULT_ERR_OTHER, "BlockIOReader: SeekFrom::End is not supported");
      return -1;
    }
    pos = saturatingAdd(end, offset);
    break;
  default:
    fail(NodResult::NOD_RESULT_ERR_OTHER, "invalid whence value: " + std::to_string(whence));
    return -1;
  }
  if (handle->kind == Kind::File) {
    pos = std::clamp(pos, begin, end);
  }
  handle->pos = pos - begin;
  return static_cast<int64_t>(handle->pos);
}

const void* nod_buf_read(NodHandle* handle, size_t* out_len) {
  clearError();
  if (out_len != nullptr) {
    *out_len = 0;
  }
  if (!validHandle(handle)) {
    invalidHandle(handle);
    return nullptr;
  }
  if (out_len == nullptr) {
    fail(NodResult::NOD_RESULT_ERR_INVALID_HANDLE, "null pointer argument");
    return nullptr;
  }
  if (handle->pos < handle->bufStart || handle->pos >= handle->bufStart + handle->bufLen) {
    if (handle->pos >= handle->size) {
      return nullptr;
    }
    const size_t n = static_cast<size_t>(std::min<uint64_t>(kBufReadSize, handle->size - handle->pos));
    handle->buf.resize(kBufReadSize);
    if (!handle->stream->readExact(handle->base + handle->pos, handle->buf.data(), n)) {
      handle->bufLen = 0;
      fail(NodResult::NOD_RESULT_ERR_IO, "NodDiscStream.read_at callback failed");
      return nullptr;
    }
    handle->bufStart = handle->pos;
    handle->bufLen = n;
  }
  const size_t skip = static_cast<size_t>(handle->pos - handle->bufStart);
  *out_len = handle->bufLen - skip;
  return handle->buf.data() + skip;
}

void nod_buf_consume(NodHandle* handle, size_t n) {
  if (!validHandle(handle)) {
    return;
  }
  const uint64_t end = handle->bufStart + handle->bufLen;
  if (handle->pos >= handle->bufStart && handle->pos < end) {
    handle->pos += std::min<uint64_t>(n, end - handle->pos);
  }
}

NodResult nod_disc_header(const NodHandle* disc, NodDiscHeader* out) {
  clearError();
  if (out == nullptr) {
    return fail(NodResult::NOD_RESULT_ERR_INVALID_HANDLE, "null pointer argument");
  }
  if (!validHandle(disc)) {
    return invalidHandle(disc);
  }
  if (disc->kind != Kind::Disc) {
    return fail(NodResult::NOD_RESULT_ERR_INVALID_HANDLE, "handle is not a disc");
  }
  std::memcpy(out, disc->header, sizeof(*out));
  return NodResult::NOD_RESULT_OK;
}

NodResult nod_disc_meta(const NodHandle* disc, NodDiscMeta* out) {
  clearError();
  if (out == nullptr) {
    return fail(NodResult::NOD_RESULT_ERR_INVALID_HANDLE, "null pointer argument");
  }
  if (!validHandle(disc)) {
    return invalidHandle(disc);
  }
  if (disc->kind != Kind::Disc) {
    return fail(NodResult::NOD_RESULT_ERR_INVALID_HANDLE, "handle is not a disc");
  }
  *out = NodDiscMeta{};
  out->format = NOD_FORMAT_ISO;
  out->compression.kind = NOD_COMPRESSION_KIND_NONE;
  out->lossless = true;
  out->disc_size = disc->size;
  return NodResult::NOD_RESULT_OK;
}

uint64_t nod_disc_size(const NodHandle* disc) {
  clearError();
  return validHandle(disc) && disc->kind == Kind::Disc ? disc->size : 0;
}

size_t nod_disc_partitions(const NodHandle* disc, NodPartitionInfo* out, size_t cap) {
  (void)disc;
  (void)out;
  (void)cap;
  clearError();
  return 0;  // nod lists no partitions for GameCube discs
}

bool nod_partition_is_wii(const NodHandle* partition) {
  (void)partition;
  clearError();
  return false;
}

NodResult nod_partition_meta(const NodHandle* partition, NodPartitionMeta* out) {
  clearError();
  if (out == nullptr) {
    return fail(NodResult::NOD_RESULT_ERR_INVALID_HANDLE, "null pointer argument");
  }
  if (!validHandle(partition)) {
    return invalidHandle(partition);
  }
  if (partition->kind != Kind::Partition) {
    return fail(NodResult::NOD_RESULT_ERR_INVALID_HANDLE, "handle is not a partition");
  }
  const PartitionData& part = *partition->partition;
  *out = NodPartitionMeta{};
  out->raw_boot = {part.boot.data(), part.boot.size()};
  out->raw_bi2 = {part.bi2.data(), part.bi2.size()};
  out->raw_apploader = {part.apploader.data(), part.apploader.size()};
  out->raw_dol = {part.dol.data(), part.dol.size()};
  out->raw_fst = {part.fst.data(), part.fst.size()};
  return NodResult::NOD_RESULT_OK;
}

}  // extern "C"

namespace {

// A node's name as nod returns it; nod decodes Shift JIS to UTF-8, this passes
// the bytes through (identical for ASCII names, see README.md).
std::string nodeName(const FstNode& node, const uint8_t* strings, size_t stringsLen, bool* ok) {
  *ok = node.nameOffset < stringsLen;
  if (!*ok) {
    return {};
  }
  const auto* start = reinterpret_cast<const char*>(strings + node.nameOffset);
  const size_t maxLen = stringsLen - node.nameOffset;
  const size_t len = strnlen(start, maxLen);
  *ok = len < maxLen;
  return *ok ? std::string(start, len) : std::string{};
}

}  // namespace

extern "C" {

uint32_t nod_partition_find_file(const NodHandle* partition, const char* path, NodNodeKind* out_kind,
                                 uint32_t* out_length) {
  clearError();
  if (path == nullptr) {
    fail(NodResult::NOD_RESULT_ERR_INVALID_HANDLE, "null pointer argument");
    return NOD_FST_STOP;
  }
  if (!validHandle(partition) || partition->kind != Kind::Partition) {
    fail(NodResult::NOD_RESULT_ERR_INVALID_HANDLE, "handle is not a partition");
    return NOD_FST_STOP;
  }
  const PartitionData& part = *partition->partition;
  const char* error;
  uint32_t count;
  const uint8_t* strings;
  size_t stringsLen;
  if (!part.fstNodes(&error, &count, &strings, &stringsLen)) {
    fail(NodResult::NOD_RESULT_ERR_FORMAT, error);
    return NOD_FST_STOP;
  }

  // Walk the path's components down the tree, matching names without regard to
  // ASCII case. Empty components ("a//b", leading or trailing '/') are skipped.
  std::vector<std::string_view> parts;
  for (std::string_view rest{path}; !rest.empty();) {
    const size_t slash = rest.find('/');
    const std::string_view part = rest.substr(0, slash);
    if (!part.empty()) {
      parts.push_back(part);
    }
    rest = slash == std::string_view::npos ? std::string_view{} : rest.substr(slash + 1);
  }
  const auto equalsIgnoreCase = [](std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
             const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
             return lower(x) == lower(y);
           });
  };

  uint32_t found = 0;  // the root, for an empty path
  uint32_t idx = 1;
  uint32_t end = count;
  for (size_t i = 0; i < parts.size(); ++i) {
    found = NOD_FST_STOP;
    while (idx < end) {
      const FstNode node = part.node(idx);
      bool ok;
      const std::string name = nodeName(node, strings, stringsLen, &ok);
      const bool isDir = node.kind == 1;
      if (ok && equalsIgnoreCase(name, parts[i])) {
        found = idx;
        break;
      }
      idx = isDir ? std::max(node.length, idx + 1) : idx + 1;
    }
    if (found == NOD_FST_STOP) {
      return NOD_FST_STOP;
    }
    const FstNode node = part.node(found);
    if (i + 1 < parts.size()) {
      if (node.kind != 1) {
        return NOD_FST_STOP;  // a file in the middle of the path
      }
      idx = found + 1;
      end = std::min(node.length, count);
    }
  }
  const FstNode node = part.node(found);
  if (out_kind != nullptr) {
    *out_kind = node.kind == 1 ? NOD_NODE_KIND_DIRECTORY : NOD_NODE_KIND_FILE;
  }
  if (out_length != nullptr) {
    *out_length = node.length;
  }
  return found;
}

void nod_partition_iterate_fst(const NodHandle* partition, NodFstCallback callback, void* user_data) {
  clearError();
  if (!validHandle(partition)) {
    invalidHandle(partition);
    return;
  }
  if (partition->kind != Kind::Partition) {
    fail(NodResult::NOD_RESULT_ERR_INVALID_HANDLE, "handle is not a partition");
    return;
  }
  const PartitionData& part = *partition->partition;
  const char* error;
  uint32_t count;
  const uint8_t* strings;
  size_t stringsLen;
  if (!part.fstNodes(&error, &count, &strings, &stringsLen)) {
    fail(NodResult::NOD_RESULT_ERR_FORMAT, error);
    return;
  }
  for (uint32_t idx = 1; idx < count;) {  // the root (index 0) is skipped, as in nod
    const FstNode node = part.node(idx);
    bool ok;
    std::string name = nodeName(node, strings, stringsLen, &ok);
    if (!ok) {
      name = "<invalid>";
    }
    const NodNodeKind kind = node.kind == 1 ? NOD_NODE_KIND_DIRECTORY : NOD_NODE_KIND_FILE;
    idx = callback(idx, kind, name.c_str(), node.length, user_data);
  }
}

}  // extern "C"
