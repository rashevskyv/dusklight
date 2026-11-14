// First frame on Switch 2: aurora (GX on Dawn/WebGPU) clearing the screen
// through Dawn's Vulkan backend on OunceVK. The clear colour cycles, so a live
// picture is easy to tell from a frozen one. Runs for 10 seconds (or until +)
// and prints frame times over nxlink.
#include <aurora/aurora.h>
#include <aurora/event.h>
#include <aurora/main.h>
#include <dolphin/gx.h>
#include <switch.h>

#include <stdio.h>
#include <stdlib.h>

static const char* levelName(AuroraLogLevel level) {
  switch (level) {
  case LOG_DEBUG:
    return "DEBUG";
  case LOG_INFO:
    return "INFO";
  case LOG_WARNING:
    return "WARNING";
  case LOG_ERROR:
    return "ERROR";
  case LOG_FATAL:
    return "FATAL";
  }
  return "?";
}

static void logCallback(AuroraLogLevel level, const char* module, const char* message, unsigned int len) {
  (void)len;
  printf("[%s %s] %s\n", levelName(level), module, message);
  if (level == LOG_FATAL) {
    fflush(stdout);
    abort();
  }
}

int main(int argc, char* argv[]) {
  socketInitializeDefault();
  nxlinkStdio();
  printf("first-frame: starting\n");

  const AuroraConfig config = {
      .appName = "aurora first frame",
      .logCallback = &logCallback,
      .desiredBackend = BACKEND_VULKAN,
      .vsync = true,
      .startFullscreen = true,
      .windowWidth = 1920,
      .windowHeight = 1080,
  };
  AuroraInfo info = aurora_initialize(argc, argv, &config);
  printf("first-frame: backend %d, window %ux%u, framebuffer %ux%u\n", info.backend, info.windowSize.width,
         info.windowSize.height, info.windowSize.fb_width, info.windowSize.fb_height);

  PadState pad;
  padInitializeDefault(&pad);

  const u64 start = armGetSystemTick();
  u64 last = start;
  u64 worst = 0;
  unsigned frames = 0;
  bool exiting = false;
  while (!exiting) {
    const AuroraEvent* event = aurora_update();
    while (event != NULL && event->type != AURORA_NONE) {
      if (event->type == AURORA_EXIT) {
        exiting = true;
      }
      ++event;
    }
    padUpdate(&pad);
    if (padGetButtonsDown(&pad) & HidNpadButton_Plus) {
      exiting = true;
    }
    if (exiting || !aurora_begin_frame()) {
      continue;
    }
    const unsigned t = frames % 360;
    GXSetCopyClear((GXColor){.r = (u8)(t < 120 ? 255 - t * 2 : 15), .g = (u8)(t < 240 && t >= 120 ? 255 - (t - 120) * 2 : 15),
                             .b = (u8)(t >= 240 ? 255 - (t - 240) * 2 : 15), .a = 255},
                   GX_MAX_Z24);
    aurora_end_frame();

    const u64 now = armGetSystemTick();
    if (now - last > worst) {
      worst = now - last;
    }
    last = now;
    if (++frames % 60 == 0) {
      const double seconds = (double)armTicksToNs(now - start) / 1e9;
      printf("first-frame: %u frames, %.1f fps, worst frame %.1f ms\n", frames, frames / seconds,
             (double)armTicksToNs(worst) / 1e6);
      worst = 0;
    }
    if (armTicksToNs(now - start) > 10000000000ull) {
      exiting = true;
    }
  }

  printf("first-frame: exiting after %u frames\n", frames);
  aurora_shutdown();
  socketExit();
  return 0;
}
