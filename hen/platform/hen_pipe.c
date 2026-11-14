// pipe() and poll() for Switch 2 homebrew. libounce has no pipe(), and its
// poll() only knows sockets. Dawn's system events need both: a pipe per event
// (CreateSystemEventPipe), one byte written to signal it, and poll() waiting
// for any of them (WaitAnySystemEvent).
//
// pipe() makes an in-process pipe whose two ends are ordinary newlib file
// descriptors (a devoptab), so read(), write(), close() and dup() work on them.
// poll() is wrapped (link with -Wl,--wrap=poll): it waits on pipe ends here and
// passes socket-only calls to libounce's poll().
#include <switch.h>

#include <errno.h>
#include <poll.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/iosupport.h>
#include <sys/stat.h>
#include <unistd.h>

#define PIPE_CAPACITY 4096

typedef struct {
	unsigned char data[PIPE_CAPACITY];
	size_t head;
	size_t length;
	int readers;
	int writers;
} Pipe;

typedef struct {
	Pipe* pipe;
	bool writeEnd;
} PipeEnd;

// One lock and one condition for all pipes: they carry a byte per GPU event,
// and a waiter in poll() may watch several pipes at once.
static Mutex s_lock;
static CondVar s_changed;
static int s_device = -1;

static int pipeClose(struct _reent* r, void* fd) {
	(void) r;
	PipeEnd* end = fd;
	mutexLock(&s_lock);
	Pipe* pipe = end->pipe;
	if (end->writeEnd) {
		--pipe->writers;
	} else {
		--pipe->readers;
	}
	bool unused = pipe->readers == 0 && pipe->writers == 0;
	condvarWakeAll(&s_changed);
	mutexUnlock(&s_lock);
	if (unused) {
		free(pipe);
	}
	return 0;
}

static ssize_t pipeWrite(struct _reent* r, void* fd, const char* ptr, size_t len) {
	PipeEnd* end = fd;
	if (!end->writeEnd) {
		r->_errno = EBADF;
		return -1;
	}
	mutexLock(&s_lock);
	Pipe* pipe = end->pipe;
	size_t written = 0;
	while (written < len) {
		if (pipe->readers == 0) {
			mutexUnlock(&s_lock);
			r->_errno = EPIPE;
			return written ? (ssize_t) written : -1;
		}
		if (pipe->length == PIPE_CAPACITY) {
			condvarWait(&s_changed, &s_lock);
			continue;
		}
		size_t tail = (pipe->head + pipe->length) % PIPE_CAPACITY;
		pipe->data[tail] = (unsigned char) ptr[written++];
		++pipe->length;
		condvarWakeAll(&s_changed);
	}
	mutexUnlock(&s_lock);
	return (ssize_t) written;
}

static ssize_t pipeRead(struct _reent* r, void* fd, char* ptr, size_t len) {
	PipeEnd* end = fd;
	if (end->writeEnd) {
		r->_errno = EBADF;
		return -1;
	}
	mutexLock(&s_lock);
	Pipe* pipe = end->pipe;
	while (pipe->length == 0 && pipe->writers > 0) {
		condvarWait(&s_changed, &s_lock);
	}
	size_t count = 0;
	while (count < len && pipe->length > 0) {
		ptr[count++] = (char) pipe->data[pipe->head];
		pipe->head = (pipe->head + 1) % PIPE_CAPACITY;
		--pipe->length;
	}
	condvarWakeAll(&s_changed);
	mutexUnlock(&s_lock);
	return (ssize_t) count;
}

static int pipeFstat(struct _reent* r, void* fd, struct stat* st) {
	(void) r;
	(void) fd;
	memset(st, 0, sizeof(*st));
	st->st_mode = S_IFIFO | 0600;
	return 0;
}

static devoptab_t s_devoptab = {
	.name = "pipe",
	.structSize = sizeof(PipeEnd),
	.close_r = pipeClose,
	.write_r = pipeWrite,
	.read_r = pipeRead,
	.fstat_r = pipeFstat,
};

static bool pipeDevice(void) {
	static bool tried;
	mutexLock(&s_lock);
	if (!tried) {
		tried = true;
		condvarInit(&s_changed);
		s_device = AddDevice(&s_devoptab);
	}
	mutexUnlock(&s_lock);
	return s_device >= 0;
}

int pipe(int fds[2]) {
	if (!pipeDevice()) {
		errno = EMFILE;
		return -1;
	}
	Pipe* p = calloc(1, sizeof(Pipe));
	if (!p) {
		errno = ENOMEM;
		return -1;
	}
	for (int i = 0; i < 2; ++i) {
		int fd = __alloc_handle(s_device);
		if (fd < 0) {
			if (i == 1) {
				close(fds[0]);
			} else {
				free(p);
			}
			errno = EMFILE;
			return -1;
		}
		PipeEnd* end = __get_handle(fd)->fileStruct;
		end->pipe = p;
		end->writeEnd = i == 1;
		fds[i] = fd;
	}
	mutexLock(&s_lock);
	p->readers = 1;
	p->writers = 1;
	mutexUnlock(&s_lock);
	return 0;
}

int __real_poll(struct pollfd* fds, nfds_t count, int timeout);

static PipeEnd* pipeEnd(int fd) {
	if (s_device < 0 || fd < 0) {
		return NULL;
	}
	__handle* handle = __get_handle(fd);
	return handle && (int) handle->device == s_device ? handle->fileStruct : NULL;
}

// Readiness of the pipe ends in fds; the lock is held. Other descriptors are
// left alone.
static int pipeReady(struct pollfd* fds, nfds_t count) {
	int ready = 0;
	for (nfds_t i = 0; i < count; ++i) {
		PipeEnd* end = pipeEnd(fds[i].fd);
		if (!end) {
			continue;
		}
		short revents = 0;
		if (end->writeEnd) {
			if (end->pipe->readers == 0) {
				revents |= POLLERR;
			} else if (end->pipe->length < PIPE_CAPACITY) {
				revents |= fds[i].events & POLLOUT;
			}
		} else {
			if (end->pipe->length > 0) {
				revents |= fds[i].events & POLLIN;
			}
			if (end->pipe->writers == 0) {
				revents |= POLLHUP;
			}
		}
		fds[i].revents = revents;
		ready += revents != 0;
	}
	return ready;
}

int __wrap_poll(struct pollfd* fds, nfds_t count, int timeout) {
	nfds_t pipes = 0;
	for (nfds_t i = 0; i < count; ++i) {
		pipes += pipeEnd(fds[i].fd) != NULL;
	}
	if (pipes == 0) {
		return __real_poll(fds, count, timeout);
	}

	u64 deadline = timeout < 0 ? UINT64_MAX : armGetSystemTick() + armNsToTicks((u64) timeout * 1000000);
	if (pipes == count) {
		mutexLock(&s_lock);
		int ready;
		while ((ready = pipeReady(fds, count)) == 0) {
			u64 now = armGetSystemTick();
			if (timeout == 0 || now >= deadline) {
				break;
			}
			u64 wait = timeout < 0 ? UINT64_MAX : armTicksToNs(deadline - now);
			condvarWaitTimeout(&s_changed, &s_lock, wait);
		}
		mutexUnlock(&s_lock);
		return ready;
	}

	// Pipes and sockets together: check both every millisecond
	for (;;) {
		mutexLock(&s_lock);
		int ready = pipeReady(fds, count);
		mutexUnlock(&s_lock);
		for (nfds_t i = 0; i < count; ++i) {
			if (!pipeEnd(fds[i].fd)) {
				struct pollfd one = fds[i];
				int n = __real_poll(&one, 1, 0);
				if (n < 0) {
					return -1;
				}
				fds[i].revents = one.revents;
				ready += one.revents != 0;
			}
		}
		if (ready || timeout == 0 || armGetSystemTick() >= deadline) {
			return ready;
		}
		svcSleepThread(1000000);
	}
}
