// Condition variables under the HEN loader, which runs one program after another in the same
// process.
//
// A thread a program leaves behind at exit cannot be ended from outside, only paused. If it was
// waiting on a condition variable, the kernel still has it queued under that variable's address
// and its mutex's. The next program's allocator hands out the same addresses, so a "wake one"
// for a new variable there can go to the leftover, or the leftover is handed the mutex, and the
// thread that should have run sleeps for good. Seen as a boot that hangs at a black screen,
// rare at first and then at every launch in the session, because every hung run leaves one
// more such thread. Two things, both through link-time wraps (CMakeLists.txt):
//
// - every wait notes its variable; at exit hen_cond_end_waiting() signals the noted ones and
//   each thread woken that way ends inside the wait, never returning to this program's code
//   (hen_thread_leave puts its stack on the list hen_thread_release_stacks unmaps);
// - a "wake one" becomes a "wake all" (hen_cond_wake_all = 0 turns that off): always allowed,
//   since waits may wake spuriously, and it takes leftovers of an earlier program off the
//   kernel's queue (they stay paused). No cost that shows in measurements.
#include <switch.h>

#include <sys/lock.h>

void hen_thread_leave(void);  // hen_thread.c

int hen_cond_wake_all = 1;

int __real___syscall_cond_signal(_COND_T* cond);
int __syscall_cond_broadcast(_COND_T* cond);
int __wrap___syscall_cond_signal(_COND_T* cond) {
	return hen_cond_wake_all ? __syscall_cond_broadcast(cond) : __real___syscall_cond_signal(cond);
}

#define HEN_WAIT_SLOTS 256
static _COND_T* volatile s_waitSlot[HEN_WAIT_SLOTS];
static volatile int s_waitSlotsUsed;
static volatile int s_exitStarted;
static __thread int t_waitSlot = -1;
static __thread int t_exitThread;

int __real___syscall_cond_wait(_COND_T* cond, _LOCK_T* lock, uint64_t timeout_ns);
int __wrap___syscall_cond_wait(_COND_T* cond, _LOCK_T* lock, uint64_t timeout_ns) {
	if (t_waitSlot < 0) {
		const int slot = __atomic_fetch_add(&s_waitSlotsUsed, 1, __ATOMIC_RELAXED);
		t_waitSlot = slot < HEN_WAIT_SLOTS ? slot : HEN_WAIT_SLOTS;
	}
	if (s_exitStarted && !t_exitThread) {
		hen_thread_leave();
	}
	if (t_waitSlot < HEN_WAIT_SLOTS) {
		s_waitSlot[t_waitSlot] = cond;
	}
	const int rc = __real___syscall_cond_wait(cond, lock, timeout_ns);
	if (t_waitSlot < HEN_WAIT_SLOTS) {
		s_waitSlot[t_waitSlot] = NULL;
	}
	if (s_exitStarted && !t_exitThread) {
		hen_thread_leave();
	}
	return rc;
}

// At exit, from the thread that runs the exit handlers, once the program's own shutdown is
// over: wakes every thread still waiting on a condition variable so that it ends. Returns how
// many variables were signalled.
int hen_cond_end_waiting(void) {
	int signalled = 0;
	t_exitThread = 1;
	s_exitStarted = 1;
	const int used = s_waitSlotsUsed < HEN_WAIT_SLOTS ? s_waitSlotsUsed : HEN_WAIT_SLOTS;
	for (int i = 0; i < used; i++) {
		_COND_T* const cond = s_waitSlot[i];
		if (cond != NULL) {
			__syscall_cond_broadcast(cond);
			signalled++;
		}
	}
	return signalled;
}
