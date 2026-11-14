// newlib's malloc lock, replaced. newlib (libc.a mlock.o) guards malloc with a
// libnx recursive mutex, and under contention libnx's mutex hands ownership
// over through the kernel on every unlock: with two threads allocating at once,
// malloc throughput fell from 4.0 M to 0.1 M operations/s, total.
// Every thread in the app allocates
// (game, aurora's render and pipeline workers, Dawn, Mesa's compiler, audio).
//
// Defining __malloc_lock/__malloc_unlock here keeps mlock.o out of the link.
// This lock spins briefly (malloc's critical sections are short), then yields,
// then sleeps briefly so a lower-priority holder on the same core gets to run.
// Recursive: newlib's realloc and memalign take it again while holding it.
#include <switch.h>

#include <stdatomic.h>
#include <stdint.h>

struct _reent;

static _Atomic(uintptr_t) s_owner;  // the holder's TLS pointer, 0 when free
static unsigned s_depth;

static inline uintptr_t self(void) { return (uintptr_t) armGetTls(); }

void __malloc_lock(struct _reent* r) {
	(void) r;
	const uintptr_t me = self();
	if (atomic_load_explicit(&s_owner, memory_order_relaxed) == me) {
		++s_depth;
		return;
	}
	for (unsigned attempt = 0;; ++attempt) {
		uintptr_t expected = 0;
		if (atomic_load_explicit(&s_owner, memory_order_relaxed) == 0 &&
		    atomic_compare_exchange_weak_explicit(&s_owner, &expected, me, memory_order_acquire,
		                                          memory_order_relaxed)) {
			break;
		}
		if (attempt < 256) {
			__asm__ volatile("yield");
		} else if (attempt < 272) {
			svcSleepThread(0);  // let another thread of this priority on this core run
		} else {
			svcSleepThread(20000);  // 20 us: let anyone run, including a lower-priority holder
		}
	}
	s_depth = 1;
}

void __malloc_unlock(struct _reent* r) {
	(void) r;
	if (--s_depth == 0) {
		atomic_store_explicit(&s_owner, 0, memory_order_release);
	}
}
