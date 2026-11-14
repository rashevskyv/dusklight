// SQLite and the POSIX file calls it relies on, step by step, on Switch 2
// (aurora's caches failed with "database disk image is malformed" on a fresh
// database). Built with aurora's SQLite flags; also runs on the Mac.
//   sqlite-io [folder]   (default: /switch/hen-probes on Switch, . elsewhere)
#include <errno.h>
#include <fcntl.h>
#include <sqlite3.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __SWITCH__
#include <switch.h>
void userAppInit(void) {
	socketInitializeDefault();
	nxlinkStdio();
	setvbuf(stdout, NULL, _IONBF, 0);
}
void userAppExit(void) { socketExit(); }
// Dusklight gets these from Mesa (libouncevk, weak, returning 0); SQLite calls geteuid.
__attribute__((weak)) uid_t geteuid(void) { return 0; }
#endif

static char g_path[512];

static void fileCalls(const char* dir) {
	char path[512];
	snprintf(path, sizeof(path), "%s/sqlite-io-raw.bin", dir);
	unlink(path);
	int fd = open(path, O_RDWR | O_CREAT, 0644);
	printf("open(O_RDWR|O_CREAT) = %d (errno %d)\n", fd, fd < 0 ? errno : 0);
	if (fd < 0) return;
	struct stat st;
	fstat(fd, &st);
	printf("fstat new: size %lld ino %llu dev %llu mode %o\n", (long long)st.st_size, (unsigned long long)st.st_ino,
	       (unsigned long long)st.st_dev, (unsigned)st.st_mode);
	char buf[4096];
	memset(buf, 'A', sizeof(buf));
	printf("lseek 0 -> %lld, write 100 -> %zd\n", (long long)lseek(fd, 0, SEEK_SET), write(fd, buf, 100));
	fstat(fd, &st);
	printf("fstat after 100 bytes: size %lld\n", (long long)st.st_size);
	// Write past the end (SQLite's journal does: header at 0, pages from 512)
	memset(buf, 'B', sizeof(buf));
	off_t o = lseek(fd, 1000, SEEK_SET);
	ssize_t w = write(fd, buf, 24);
	printf("lseek 1000 -> %lld, write 24 -> %zd (errno %d)\n", (long long)o, w, w < 0 ? errno : 0);
	fstat(fd, &st);
	printf("fstat after write at 1000: size %lld (POSIX: 1024)\n", (long long)st.st_size);
	memset(buf, 0x55, sizeof(buf));
	lseek(fd, 0, SEEK_SET);
	ssize_t r = read(fd, buf, 1100);
	int gapZero = 1;
	for (int i = 100; i < 1000 && i < r; ++i) gapZero &= buf[i] == 0;
	printf("read 1100 from 0 -> %zd; [0]=%c [99]=%c gap 100..999 zero=%d [1000]=%c [1023]=%c\n", r, buf[0], buf[99],
	       gapZero, r > 1000 ? buf[1000] : '?', r > 1023 ? buf[1023] : '?');
	// Read past the end
	lseek(fd, 5000, SEEK_SET);
	r = read(fd, buf, 100);
	printf("read 100 at 5000 (past end) -> %zd (errno %d)\n", r, r < 0 ? errno : 0);
	// ftruncate down and up
	int t = ftruncate(fd, 512);
	fstat(fd, &st);
	printf("ftruncate 512 -> %d, size %lld\n", t, (long long)st.st_size);
	t = ftruncate(fd, 8192);
	fstat(fd, &st);
	lseek(fd, 4096, SEEK_SET);
	r = read(fd, buf, 16);
	printf("ftruncate 8192 -> %d, size %lld, read at 4096 -> %zd byte0=%d\n", t, (long long)st.st_size, r, r > 0 ? buf[0] : -1);
	// fsync, fdatasync
	printf("fsync -> %d (errno %d)\n", fsync(fd), errno);
	// Second descriptor to the same file sees writes?
	int fd2 = open(path, O_RDONLY);
	const int openErr = fd2 < 0 ? errno : 0;
	lseek(fd, 0, SEEK_SET);
	write(fd, "XYZ", 3);
	char c[3] = {0};
	r = fd2 >= 0 ? read(fd2, c, 3) : -1;
	printf("second open (read-only) while open for writing -> %d (errno %d); read after write on first -> %zd '%.3s'\n",
	       fd2, openErr, r, c);
	if (fd2 >= 0) close(fd2);
	struct stat st2;
	const int sr = stat(path, &st2);
	printf("stat(path) while open for writing -> %d (errno %d) size %lld\n", sr, sr ? errno : 0, sr ? -1LL : (long long)st2.st_size);
	struct flock lk = {.l_type = F_WRLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 1};
	int l = fcntl(fd, F_SETLK, &lk);
	printf("fcntl F_SETLK -> %d (errno %d)\n", l, l < 0 ? errno : 0);
	close(fd);
	printf("unlink -> %d\n", unlink(path));
	int dfd = open(dir, O_RDONLY);
	printf("open(dir, O_RDONLY) -> %d (errno %d)\n", dfd, dfd < 0 ? errno : 0);
	if (dfd >= 0) close(dfd);
}

static int step(sqlite3* db, const char* sql) {
	char* err = NULL;
	int rc = sqlite3_exec(db, sql, NULL, NULL, &err);
	printf("  %-60s rc %d ext %d %s\n", sql, rc, sqlite3_extended_errcode(db), rc ? (err ? err : sqlite3_errmsg(db)) : "");
	sqlite3_free(err);
	return rc;
}

static void dumpHeader(void) {
	FILE* f = fopen(g_path, "rb");
	if (!f) {
		printf("  (no file)\n");
		return;
	}
	unsigned char h[100] = {0};
	size_t n = fread(h, 1, sizeof(h), f);
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	fclose(f);
	printf("  file size %ld, header (%zu):", size, n);
	for (size_t i = 0; i < 32 && i < n; ++i) printf(" %02x", h[i]);
	printf("\n");
}

int main(int argc, char** argv) {
#ifdef __SWITCH__
	const char* dir = argc > 1 ? argv[1] : "/switch/hen-probes";
	mkdir("/switch/hen-probes", 0777);
#else
	const char* dir = argc > 1 ? argv[1] : ".";
#endif
	printf("sqlite-io: SQLite %s, default VFS %s, folder %s\n", sqlite3_libversion(), sqlite3_vfs_find(NULL)->zName, dir);
	fileCalls(dir);
#ifdef __SWITCH__
	extern int hen_fs_posix_sdmc(void);
	printf("\nhen_fs_posix_sdmc() -> %d; the same calls again:\n", hen_fs_posix_sdmc());
	fileCalls(dir);
	printf("\n");
#endif

	snprintf(g_path, sizeof(g_path), "%s/sqlite-io.db", dir);
	unlink(g_path);
	char journal[600];
	snprintf(journal, sizeof(journal), "%s-journal", g_path);
	unlink(journal);
	sqlite3* db = NULL;
	int rc = sqlite3_open(g_path, &db);
	printf("open %s -> %d %s\n", g_path, rc, sqlite3_errmsg(db));
	dumpHeader();
	step(db, "PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL;");
	dumpHeader();
	step(db, "BEGIN");
	step(db, "CREATE TABLE IF NOT EXISTS t (k INTEGER PRIMARY KEY, v BLOB)");
	step(db, "COMMIT");
	dumpHeader();
	step(db, "BEGIN IMMEDIATE");
	step(db, "INSERT INTO t (v) VALUES (zeroblob(5000)), (zeroblob(100))");
	step(db, "COMMIT");
	dumpHeader();
	sqlite3_close(db);
	rc = sqlite3_open(g_path, &db);
	printf("reopen -> %d\n", rc);
	step(db, "SELECT count(*) FROM t");
	step(db, "PRAGMA integrity_check");
	sqlite3_close(db);
	printf("done\n");
	return 0;
}
