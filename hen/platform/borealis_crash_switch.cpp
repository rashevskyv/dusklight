// borealis::crash on Switch 2, in place of borealis's src/crash.cpp (POSIX
// signals and dladdr, which libnx doesn't have). CPU exceptions are reported by
// hen_crash.c; this does the rest of what borealis's install() does: report an
// uncaught C++ exception (std::terminate) on stderr and in the log file, the
// way borealis words it, then abort. The crash report file goes next to the log.
#include <borealis/crash.hpp>
#include <borealis/log.hpp>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>

#include <unistd.h>
#include <unwind.h>

#include <switch.h>

extern "C" void hen_crash_set_log_path(const char* path);

namespace borealis::crash {
namespace {

std::terminate_handler g_prevTerminate = nullptr;

void writeStr(int fd, const char* s) {
  if (fd >= 0 && s != nullptr) {
    ::write(fd, s, std::strlen(s));
  }
}

// The stack at std::terminate, as module offsets for aarch64-none-elf-addr2line
// (on a throw from a noexcept function, such as a destructor, the throwing
// frames are still on the stack).
struct BacktraceState {
  uintptr_t frames[48];
  int count = 0;
};

_Unwind_Reason_Code collectFrame(_Unwind_Context* context, void* arg) {
  auto* state = static_cast<BacktraceState*>(arg);
  if (state->count >= 48) {
    return _URC_END_OF_STACK;
  }
  state->frames[state->count++] = _Unwind_GetIP(context);
  return _URC_NO_REASON;
}

void writeBacktrace(int fd) {
  if (fd < 0) {
    return;
  }
  BacktraceState state;
  _Unwind_Backtrace(collectFrame, &state);
  MemoryInfo info{};
  u32 page;
  const uintptr_t base = R_SUCCEEDED(svcQueryMemory(&info, &page, reinterpret_cast<u64>(&collectFrame))) ? info.addr : 0;
  char line[64];
  writeStr(fd, "terminate backtrace (module offsets):");
  for (int i = 0; i < state.count; ++i) {
    snprintf(line, sizeof(line), " 0x%lx", static_cast<unsigned long>(state.frames[i] - base));
    writeStr(fd, line);
  }
  writeStr(fd, "\n");
}

void writeTerminateMessage(int fd, const char* body, const char* what) {
  writeStr(fd, "\nterminate: ");
  writeStr(fd, body);
  writeStr(fd, what);
  writeStr(fd, "\n");
}

void onTerminate() {
  const char* body = "unknown reason";
  const char* what = nullptr;
  if (std::exception_ptr ep = std::current_exception()) {
    try {
      std::rethrow_exception(ep);
    } catch (const std::exception& e) {
      body = "uncaught exception: ";
      what = e.what();
    } catch (...) {
      body = "uncaught non-std exception";
    }
  } else {
    body = "no active exception";
  }
  writeTerminateMessage(STDERR_FILENO, body, what);
  writeBacktrace(STDERR_FILENO);
  writeTerminateMessage(borealis::log::file_descriptor(), body, what);
  writeBacktrace(borealis::log::file_descriptor());
  if (g_prevTerminate != nullptr) {
    g_prevTerminate();
  }
  std::abort();
}

}  // namespace

void install() {
  if (const char* logPath = borealis::log::file_path(); logPath != nullptr && *logPath != '\0') {
    static std::string crashPath;
    crashPath = logPath;
    const size_t slash = crashPath.rfind('/');
    crashPath = (slash == std::string::npos ? std::string{} : crashPath.substr(0, slash + 1)) + "crash.txt";
    hen_crash_set_log_path(crashPath.c_str());
  }
  g_prevTerminate = std::set_terminate(&onTerminate);
}

}  // namespace borealis::crash
