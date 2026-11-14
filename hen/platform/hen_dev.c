// Test options of development builds (HEN_DEV; a release build does not compile this file).
// For timed runs and A/B comparisons on the console. All are taken out of argv before the
// game's own parser sees it.
//
//   --hen-exit-after S           quit after S seconds (SDL's quit event)
//   --hen-clear-caches           delete aurora's pipeline and Dawn caches first
//   --hen-cold-driver            empty the Vulkan driver's shader cache first
//   --hen-pipeline-workers N     aurora's pipeline compile threads (default 5)
//   --hen-no-file-defer          the driver writes its cache file itself (hen_file_defer.c)
//   --hen-release-stacks         unmap unjoined threads' stacks at exit (loaders before kaiHEN 0.0.4)
//   --hen-render-height N, --hen-handheld-output-height N, --hen-handheld-render-height N,
//   --hen-opt-aniso N, --hen-frame-stats, --hen-no-hold, --hen-cache-wait
//                                aurora's test switches (extern/aurora/lib/hen_opts.hpp)
//   --hen-screenshot-at S[,S], --hen-screenshot-frame N[,N], --hen-shot-label TEXT
//                                test screenshots (extern/aurora/lib/gfx/hen_shot.hpp)
//   --hen-director PORT          chained test runs, when built with HEN_CHAIN_DIR
#include "hen_app.h"

#include <SDL3/SDL_events.h>

#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#if HEN_CHAIN
#include <hen_chain.h>
#endif

#define HEN_DATA_DIR "/switch/Dusklight/"

static int s_cleared = -1, s_coldDriver = -1, s_exitAfter, s_releaseStacks;
static const char* s_workers;
static char s_optReport[512];

// Each sets one environment variable that aurora reads once.
static const struct {
	const char* flag;
	const char* env;
	int hasValue;
} s_envFlags[] = {
	{"--hen-render-height", "AURORA_OPT_RENDER_HEIGHT", 1},                    // docked internal height
	{"--hen-handheld-output-height", "AURORA_OPT_HANDHELD_OUTPUT_HEIGHT", 1},  // handheld swapchain height
	{"--hen-handheld-render-height", "AURORA_OPT_HANDHELD_RENDER_HEIGHT", 1},  // handheld internal height
	{"--hen-opt-aniso", "AURORA_OPT_ANISO", 1},                                // cap on anisotropic filtering (1-16)
	{"--hen-frame-stats", "AURORA_OPT_FRAME_STATS", 0},                        // "frame stats" line once a second
	{"--hen-no-hold", "AURORA_OPT_NO_HOLD", 0},                                // show frames with draws missing
	{"--hen-cache-wait", "AURORA_OPT_CACHE_WAIT", 0},                          // Dawn cache loads wait for the writer
	{"--hen-screenshot-at", "AURORA_SHOT_AT", 1},                              // seconds after start
	{"--hen-screenshot-frame", "AURORA_SHOT_FRAMES", 1},                       // presented frame numbers
	{"--hen-shot-label", "AURORA_SHOT_LABEL", 1},                              // file name stem (default "shot")
};

static int remove_files(const char* dir, const char* const* names, int count) {
	int removed = 0;
	for (int i = 0; i < count; ++i) {
		char path[256];
		snprintf(path, sizeof(path), "%s%s", dir, names[i]);
		removed += unlink(path) == 0;
	}
	return removed;
}

// Every program's entries: the driver's cache folder is shared.
static int clear_driver_cache(void) {
	static const char dir[] = "/config/ouncevk/shader-cache/";
	char names[64][80];
	int n = 0;
	DIR* d = opendir(dir);
	if (d == NULL) {
		return 0;
	}
	for (struct dirent* e; (e = readdir(d)) != NULL && n < 64;) {
		if (e->d_name[0] != '.') {
			snprintf(names[n++], sizeof(names[0]), "%s", e->d_name);
		}
	}
	closedir(d);
	int removed = 0;
	for (int i = 0; i < n; i++) {
		char path[160];
		snprintf(path, sizeof(path), "%s%s", dir, names[i]);
		removed += unlink(path) == 0;
	}
	return removed;
}

void hen_dev_options(void) {
#if HEN_CHAIN
	// (the log host of a chained start. The library prints its lines, and keeps the console
	// awake in a directed run, from a constructor: after userAppInit, before main.)
	static const struct hen_chain_options chain = {.dir = "sdmc:/switch/dusklight"};
	hen_chain_init(&chain);
#endif
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	char start[32];
	snprintf(start, sizeof(start), "%lld", (long long) ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
	setenv("AURORA_SHOT_T0_MS", start, 1);

	int clear = 0;
	while (hen_app_take_option("--hen-clear-caches", 0) != NULL) {
		clear = 1;
	}
	if (clear) {
		static const char* const files[] = {"dawn_cache.db",         "dawn_cache.db-journal",     "dawn_cache.db-wal",
		                                    "dawn_cache.db-shm",     "pipeline_cache.db",         "pipeline_cache.db-journal",
		                                    "pipeline_cache.db-wal", "pipeline_cache.db-shm"};
		s_cleared = remove_files(HEN_DATA_DIR, files, sizeof(files) / sizeof(files[0]));
	}
	s_workers = hen_app_take_option("--hen-pipeline-workers", 1);
	if (s_workers != NULL) {
		setenv("AURORA_PIPELINE_WORKERS", s_workers, 1);
	}
	const char* exitAfter = hen_app_take_option("--hen-exit-after", 1);
	s_exitAfter = exitAfter != NULL ? atoi(exitAfter) : 0;
	s_releaseStacks = hen_app_take_option("--hen-release-stacks", 0) != NULL;
	extern int hen_file_defer;
	if (hen_app_take_option("--hen-no-file-defer", 0) != NULL) {
		hen_file_defer = 0;
	}
	size_t len = 0;
	for (size_t k = 0; k < sizeof(s_envFlags) / sizeof(s_envFlags[0]); ++k) {
		for (const char* value; (value = hen_app_take_option(s_envFlags[k].flag, s_envFlags[k].hasValue)) != NULL;) {
			setenv(s_envFlags[k].env, value, 1);
			if (len < sizeof(s_optReport) - 1) {
				const int n = snprintf(s_optReport + len, sizeof(s_optReport) - len, " %s=%s", s_envFlags[k].env, value);
				len = len + (size_t) n < sizeof(s_optReport) ? len + (size_t) n : sizeof(s_optReport) - 1;
			}
		}
	}
	if (hen_app_take_option("--hen-cold-driver", 0) != NULL) {
		s_coldDriver = clear_driver_cache();
	}
}

static void* exit_timer(void* arg) {
	(void) arg;
	sleep((unsigned) s_exitAfter);
	printf("hen: --hen-exit-after %d: quitting\n", s_exitAfter);
	SDL_Event quit = {.type = SDL_EVENT_QUIT};
	SDL_PushEvent(&quit);
	return NULL;
}

void hen_dev_report(void) {
	extern int hen_file_defer;
	if (s_coldDriver >= 0) {
		printf("hen: --hen-cold-driver: removed %d file(s) from the driver's shader cache\n", s_coldDriver);
	}
	if (s_optReport[0] != 0) {
		printf("hen: test options:%s\n", s_optReport);
	}
	if (!hen_file_defer) {
		printf("hen: --hen-no-file-defer: the driver writes its cache file itself\n");
	}
	if (s_exitAfter > 0) {
		pthread_t timer;
		pthread_create(&timer, NULL, exit_timer, NULL);
		pthread_detach(timer);
		printf("hen: --hen-exit-after %d\n", s_exitAfter);
	}
	if (s_workers != NULL) {
		printf("hen: --hen-pipeline-workers %s\n", s_workers);
	}
	if (s_cleared >= 0) {
		printf("hen: --hen-clear-caches: removed %d cache file(s) from " HEN_DATA_DIR "\n", s_cleared);
	}
}

void hen_dev_main_returned(void) {
#if HEN_CHAIN
	hen_chain_next();  // (what the loader starts next, asked while stdout still works)
#endif
}

// Heap ranges that aren't plain read-write heap (locked by a mapping).
static int count_locked_heap(u64* bytes) {
	extern char* fake_heap_start;
	extern char* fake_heap_end;
	int ranges = 0;
	*bytes = 0;
	u64 addr = (u64) (uintptr_t) fake_heap_start;
	const u64 end = (u64) (uintptr_t) fake_heap_end;
	while (addr < end) {
		MemoryInfo info;
		u32 page;
		if (R_FAILED(svcQueryMemory(&info, &page, addr)) || info.addr + info.size <= addr) {
			break;
		}
		const u64 rangeEnd = info.addr + info.size < end ? info.addr + info.size : end;
		if (!((info.type & 0xff) == MemType_Heap && info.perm == Perm_Rw && info.attr == 0)) {
			++ranges;
			*bytes += rangeEnd - addr;
		}
		addr = rangeEnd;
	}
	return ranges;
}

int hen_thread_release_stacks(void* (**funcs)(void*), int max, size_t* bytes);

// --hen-release-stacks: unmaps the stacks of threads nobody joined (hen_thread.c says why),
// as loaders before kaiHEN 0.0.4 needed for the next app to get the whole heap back. Reports
// them by start routine.
int hen_dev_release_stacks(void) {
	if (!s_releaseStacks) {
		return 0;
	}
	void* (*funcs[32])(void*);
	size_t bytes = 0;
	const int n = hen_thread_release_stacks(funcs, 32, &bytes);
	const u64 base = hen_app_module_base();
	char line[1024];
	int len = snprintf(line, sizeof(line), "hen: exit: released %d thread stack(s) never joined (%lu KiB), routines:",
	                   n, (unsigned long) (bytes >> 10));
	for (int i = 0; i < n && i < 32 && len < (int) sizeof(line) - 24; i++) {
		len += snprintf(line + len, sizeof(line) - len, " 0x%lx", (u64) (uintptr_t) funcs[i] - base);
	}
	u64 locked = 0;
	const int ranges = count_locked_heap(&locked);
	extern int hen_thread_stack_stats[6];
	snprintf(line + len, sizeof(line) - len,
	         "; heap still locked: %d range(s), %lu KiB; pthreads finished %d (no Thread %d, stack in use %d, unmapped "
	         "already %d (type 0x%x), unmap failed rc 0x%x)\n",
	         ranges, (unsigned long) (locked >> 10), hen_thread_stack_stats[0], hen_thread_stack_stats[1],
	         hen_thread_stack_stats[2], hen_thread_stack_stats[3], hen_thread_stack_stats[4], hen_thread_stack_stats[5]);
	hen_app_trace(line);
	return 1;
}
