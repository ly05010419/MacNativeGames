/* Closing host file and directory handles (2026-12-14, after PR #2564), through the calls the game makes.
 *
 * A host file whose descriptor is 0 is a file like any other: open() returns the lowest free descriptor, and fd 0 is
 * free once standard input is closed. A close of a handle that is not open stops the game, and says what the slot held
 * and which thread closed it (shared/runtime/handle_close.h).
 *
 * Built by tests/test_file_handles.py with one runtime's fs_host.c, for every game built from it. The functions below
 * are the ones these calls reach; the test makes stubs that stop it for everything else fs_host.c calls. */
#include <fcntl.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define FILE_BASE 0x200000000ULL   /* fs_host.c's handle ranges (aoc_romfs.c lists them all) */
#define NFILES 1024
#define DIR_BASE 0x300000000ULL
#define NDIRS 256
#define STUB __attribute__((weak))

void *runtime_fs_host_override(const char *name);

static jmp_buf failed_at;
static char failure[1024];
_Noreturn void runtime_fail(const char *message) {
    snprintf(failure, sizeof failure, "%s", message);
    longjmp(failed_at, 1);
}

STUB uint64_t runtime_now_ns(void) { return 1000000000ull; }
STUB void dm_guest_write_prepare(void *addr, size_t n) { (void)addr; (void)n; }
STUB void hle_bind_system_event(void *event, int autoclear) { (void)event; (void)autoclear; }
STUB void hle_signal_system_event(void *event) { (void)event; }
STUB int runtime_romfs_owns(const char *path) { (void)path; return 0; }
STUB int runtime_romfs_handle(uint64_t h) { (void)h; return 0; }
STUB int runtime_romfs_directory_handle(uint64_t h) { (void)h; return 0; }
STUB int runtime_romfs_dir_handle(uint64_t h) { (void)h; return 0; }
STUB int runtime_aoc_owns(const char *path) { (void)path; return 0; }
STUB int runtime_aoc_handle(uint64_t h) { (void)h; return 0; }
STUB int runtime_dlc_owns(const char *path) { (void)path; return 0; }
STUB void runtime_autoload_save_file_opened(const char *path) { (void)path; }
STUB void runtime_fs_log(const char *what, const char *path) { (void)what; (void)path; }
STUB void runtime_cloud_save_changed(void) {}
STUB void runtime_account_uid(uint64_t out[2]) { out[0] = 1; out[1] = 2; }
STUB int runtime_core_away(void) { return 1; }
STUB void runtime_core_back(int *away) { (void)away; }

typedef unsigned (*mount_fn)(const char *);
typedef unsigned (*create_fn)(const char *, int64_t);
typedef unsigned (*open_fn)(uint64_t *, const char *, int);
typedef unsigned (*read_fn)(uint64_t *, uint64_t, int64_t, void *, uint64_t);
typedef unsigned (*write_fn)(uint64_t, int64_t, const void *, uint64_t, const int32_t *);
typedef void (*close_fn)(uint64_t);

static unsigned checks;
#define CHECK(ok, what) do { if (!(ok)) { fprintf(stderr, "FAIL: %s (failure: \"%s\")\n", what, failure); return 1; } checks++; } while (0)

static void *call(const char *name) {
    void *fn = runtime_fs_host_override(name);
    if (!fn) { fprintf(stderr, "FAIL: fs_host.c has no %s\n", name); exit(1); }
    return fn;
}

/* Closes h; the reason it stopped with, or "" when it returned. */
static const char *close_failure(close_fn close_it, uint64_t h) {
    failure[0] = 0;
    if (!setjmp(failed_at)) close_it(h);
    return failure;
}

static int says(const char *text, const char *a, const char *b, const char *c) {
    return strstr(text, a) && strstr(text, b) && (!c || strstr(text, c));
}

int main(void) {
    mount_fn mount_temp = call("_ZN2nn2fs21MountTemporaryStorageEPKc");
    create_fn create_file = call("_ZN2nn2fs10CreateFileEPKcl");
    mount_fn create_directory = call("_ZN2nn2fs15CreateDirectoryEPKc");
    open_fn open_file = call("_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci");
    read_fn read_file = call("_ZN2nn2fs8ReadFileEPmNS0_10FileHandleElPvm");
    write_fn write_file = call("_ZN2nn2fs9WriteFileENS0_10FileHandleElPKvmRKNS0_11WriteOptionE");
    close_fn close_file = call("_ZN2nn2fs9CloseFileENS0_10FileHandleE");
    open_fn open_directory = call("_ZN2nn2fs13OpenDirectoryEPNS0_15DirectoryHandleEPKci");
    close_fn close_directory = call("_ZN2nn2fs14CloseDirectoryENS0_15DirectoryHandleE");

    CHECK(mount_temp("temp") == 0, "mount temporary storage (TOTK_PROFILE_DIR)");
    CHECK(create_file("temp:/zero.bin", 0) == 0 && create_file("temp:/next.bin", 0) == 0, "create two files");
    CHECK(create_file("temp:/twice.bin", 0) == 0 && create_directory("temp:/folder") == 0, "create a file and a folder");

    /* A file on descriptor 0: open, write, read back, and a second file beside it. */
    close(0);
    uint64_t zero = 0, next = 0;
    CHECK(open_file(&zero, "temp:/zero.bin", 7) == 0, "open a file while descriptor 0 is free");
    CHECK(fcntl(0, F_GETFD) != -1, "the file has descriptor 0");
    CHECK(write_file(zero, 0, "zero", 4, NULL) == 0, "write the file on descriptor 0");
    char back[5] = {0}; uint64_t n = 0;
    CHECK(read_file(&n, zero, 0, back, 4) == 0 && n == 4 && !memcmp(back, "zero", 4), "read it back");
    CHECK(open_file(&next, "temp:/next.bin", 1) == 0 && next != zero, "a second file takes another slot");
    CHECK(!*close_failure(close_file, next) && !*close_failure(close_file, zero), "both close");

    /* A handle closed twice, one never opened, one outside the table. */
    uint64_t twice = 0;
    CHECK(open_file(&twice, "temp:/twice.bin", 1) == 0 && !*close_failure(close_file, twice), "open and close a file");
    CHECK(says(close_failure(close_file, twice), "close invalid file handle", "already closed", "temp:/twice.bin")
          && strstr(failure, "closed it") && strstr(failure, "this close: thread"),
          "a second close stops the game, naming the file and the threads");
    CHECK(says(close_failure(close_file, FILE_BASE + NFILES - 1), "close invalid file handle", "never opened", NULL),
          "a handle never opened");
    CHECK(says(close_failure(close_file, FILE_BASE + NFILES), "close invalid file handle", "outside its table", NULL),
          "a handle outside the table");

    /* The same for a directory. */
    uint64_t folder = 0;
    CHECK(open_directory(&folder, "temp:/folder", 3) == 0 && !*close_failure(close_directory, folder), "open and close a folder");
    CHECK(says(close_failure(close_directory, folder), "close invalid directory handle", "already closed", "temp:/folder"),
          "a folder closed twice");
    CHECK(says(close_failure(close_directory, DIR_BASE + NDIRS - 1), "close invalid directory handle", "never opened", NULL),
          "a folder never opened");

    printf("pass: file handles, %u checks\n", checks);
    return 0;
}
