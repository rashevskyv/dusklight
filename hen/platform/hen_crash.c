// Not reached on the HEN release of 2026-11-09: its loader doesn't pass CPU
// exceptions on to the app (tested with nod-dump --crash, with and without
// __nx_exception_ignoredebug; no debugger attached: the app just crashed, with no
// report on stderr or the SD card). Kept for loader versions that do.
//
// Crash reports for Switch 2 homebrew. When a CPU exception reaches the app
// (libnx's __libnx_exception_handler, run on its own stack), print what
// happened to stderr (nxlink) and to a file on the SD card:
// - the exception, and PC, LR and the fault address as offsets into the
//   module, which `aarch64-none-elf-addr2line -fCie <app>.elf <offset>` resolves;
// - all registers;
// - a frame-pointer backtrace and, as a fallback, a scan of the stack for
//   return addresses into the module's code.
// The handler then returns, and libnx ends the app as it would have without it.
//
// Every read of the crashed thread's memory is checked with svcQueryMemory
// first, and the report is built with snprintf and written with write(): no
// stdio stream locks, no allocation.
#include <switch.h>

#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

// libnx uses these for the handler's stack (the crashed thread's may be gone).
u8 __nx_exception_stack[0x10000] __attribute__((aligned(16)));
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);
// Report even when the process says a debugger is attached (libnx otherwise
// leaves the exception to the debugger).
u32 __nx_exception_ignoredebug = 1;

extern char __start__[];      // the module's base (switch.ld)
extern char __code_start[];   // its code ...
extern char __rodata_start[]; // ... ends where read-only data starts

static const char* s_logPath = "sdmc:/switch/hen-crash.txt";

void hen_crash_set_log_path(const char* path) { s_logPath = path; }

static int s_logFd = -1;

static void out(const char* fmt, ...) {
  char line[256];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(line, sizeof(line), fmt, ap);
  va_end(ap);
  if (n < 0) {
    return;
  }
  if (n >= (int)sizeof(line)) {
    n = sizeof(line) - 1;
  }
  write(STDERR_FILENO, line, n);
  if (s_logFd >= 0) {
    write(s_logFd, line, n);
  }
}

static bool readable(u64 addr, u64 len) {
  MemoryInfo info;
  u32 page;
  if (R_FAILED(svcQueryMemory(&info, &page, addr))) {
    return false;
  }
  return (info.perm & Perm_R) && info.type != MemType_Unmapped && addr + len <= info.addr + info.size;
}

static u64 base(void) { return (u64)__start__; }

static bool inCode(u64 addr) { return addr >= (u64)__code_start && addr < (u64)__rodata_start; }

static const char* describe(u32 desc) {
  switch (desc) {
  case ThreadExceptionDesc_InstructionAbort: return "instruction abort";
  case ThreadExceptionDesc_MisalignedPC: return "misaligned PC";
  case ThreadExceptionDesc_MisalignedSP: return "misaligned SP";
  case ThreadExceptionDesc_SError: return "SError";
  case ThreadExceptionDesc_BadSVC: return "bad SVC";
  case ThreadExceptionDesc_Trap: return "trap";
  case ThreadExceptionDesc_Other: return "data abort or other";
  default: return "unknown";
  }
}

// An address as "0x<absolute> (+0x<offset into the module>)" when it is in the
// module's code, else just the absolute address.
static void addr(const char* label, u64 a) {
  if (inCode(a)) {
    out("  %-4s 0x%016lx  elf+0x%lx\n", label, a, a - base());
  } else {
    out("  %-4s 0x%016lx\n", label, a);
  }
}

void __libnx_exception_handler(ThreadExceptionDump* ctx) {
  s_logFd = s_logPath ? open(s_logPath, O_WRONLY | O_CREAT | O_TRUNC, 0644) : -1;

  u64 tid = 0;
  svcGetThreadId(&tid, CUR_THREAD_HANDLE);
  out("\n*** hen crash: %s (desc 0x%x, ESR 0x%08x) in thread %lu ***\n", describe(ctx->error_desc),
      ctx->error_desc, ctx->esr, tid);
  out("  module base 0x%016lx, code 0x%lx-0x%lx\n", base(), (u64)__code_start, (u64)__rodata_start);
  addr("pc", ctx->pc.x);
  addr("lr", ctx->lr.x);
  out("  far  0x%016lx   sp 0x%016lx   fp 0x%016lx   pstate 0x%08x\n", ctx->far.x, ctx->sp.x, ctx->fp.x,
      ctx->pstate);
  for (int i = 0; i < 29; i += 2) {
    if (i + 1 < 29) {
      out("  x%-2d 0x%016lx   x%-2d 0x%016lx\n", i, ctx->cpu_gprs[i].x, i + 1, ctx->cpu_gprs[i + 1].x);
    } else {
      out("  x%-2d 0x%016lx\n", i, ctx->cpu_gprs[i].x);
    }
  }

  out("  backtrace (frame pointers):\n");
  u64 fp = ctx->fp.x;
  for (int depth = 0; depth < 64 && fp != 0 && (fp & 0xF) == 0 && readable(fp, 16); ++depth) {
    const u64* frame = (const u64*)fp;
    const u64 ret = frame[1];
    if (ret == 0) {
      break;
    }
    out("    #%-2d 0x%016lx%s", depth, ret, inCode(ret) ? "" : "\n");
    if (inCode(ret)) {
      out("  elf+0x%lx\n", ret - 4 - base());  // the call, not the return address
    }
    if (frame[0] <= fp) {
      break;  // frames go up the stack
    }
    fp = frame[0];
  }

  out("  stack scan (words that point into the code, from sp):\n");
  int found = 0;
  for (u64 p = ctx->sp.x & ~7ul; found < 32 && p < (ctx->sp.x & ~7ul) + 0x4000; p += 8) {
    if (!readable(p, 8)) {
      break;
    }
    const u64 v = *(const u64*)p;
    if (inCode(v)) {
      out("    [sp+0x%04lx] elf+0x%lx\n", p - ctx->sp.x, v - 4 - base());
      ++found;
    }
  }
  out("*** end of crash report%s%s ***\n", s_logFd >= 0 ? ", also in " : "", s_logFd >= 0 ? s_logPath : "");
  if (s_logFd >= 0) {
    close(s_logFd);
  }
}
