// Tracy's platform hooks on Switch (libnx, libounce), loaded through
// TRACY_PLATFORM_HEADER: thread IDs come from the kernel, and there are no user
// names. Tracy compiles its thread functions even with profiling off.
#pragma once

#include <stdint.h>

#define TRACY_HAS_CUSTOM_THREAD_ID
#define TRACY_HAS_CUSTOM_USER_INFO

// libnx's svcGetThreadId (Result, Handle and u64 as plain integers, so this
// header needn't include switch.h)
extern "C" uint32_t svcGetThreadId(uint64_t* thread_id, uint32_t handle);

static inline uint32_t PlatformGetThreadId() {
  uint64_t id = 0;
  svcGetThreadId(&id, 0xFFFF8000); // CUR_THREAD_HANDLE
  return static_cast<uint32_t>(id);
}

static inline const char* PlatformGetUserLogin() { return "switch"; }
static inline const char* PlatformGetUserFullName() { return "switch"; }
