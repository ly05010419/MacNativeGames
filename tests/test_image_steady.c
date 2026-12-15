/* The start check of a game data image (shared/runtime/image_steady.h), run by tests/test_image_steady.py with a game's own
 * romfs.c, or aoc_romfs.c with TEST_AOC: the file's attributes or its times change while verify_image hashes it. */
#include <unistd.h>
#include <sys/stat.h>
#include <sys/time.h>
static ssize_t counted_pread(int fd, void *to, size_t size, off_t at);
#define pread counted_pread
#include HANDLE_SOURCE
#undef pread
#include <setjmp.h>

static jmp_buf failed_at;
static char failure[256];
_Noreturn void runtime_fail(const char *message) { snprintf(failure, sizeof failure, "%s", message); longjmp(failed_at, 1); }

void runtime_boot_progress(const char *stage, uint64_t done, uint64_t total) { (void)stage; (void)done; (void)total; }

#define BYTES "game data"
#define BYTES_SHA "f0b21bf007b642ee3fcfaaa207ceeec9e5d57f74d6cc7d1d63c2d7d200994048"
enum { NOTHING, ATTRIBUTES, WRITTEN_ONCE, WRITTEN_ALWAYS };
static int change, hashes;
static ssize_t counted_pread(int fd, void *to, size_t size, off_t at) {
    if (at == 0) {   /* a hash starts */
        hashes++;
        struct timeval then[2] = {{1000000 + hashes, 0}, {1000000 + hashes, 0}};
        if (change == ATTRIBUTES) { usleep(2000); fchmod(fd, 0600); fchmod(fd, 0644); }
        if (change == WRITTEN_ALWAYS || (change == WRITTEN_ONCE && hashes == 1)) futimes(fd, then);
    }
    return pread(fd, to, size, at);
}

/* verify_image on a fresh copy of the file; its reason to stop, or "". */
static const char *verify(const char *dir, int what) {
    char path[1024]; snprintf(path, sizeof path, "%s/image", dir);
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (fd < 0 || write(fd, BYTES, sizeof BYTES - 1) != sizeof BYTES - 1) return "test file";
    change = what; hashes = 0; failure[0] = 0;
    if (!setjmp(failed_at)) {
#ifdef TEST_AOC
        vols[0].image_fd = fd; vols[0].image_size = sizeof BYTES - 1; vols[0].image_sha = BYTES_SHA;
        verify_image(&vols[0], dir);
#else
        verify_image(fd, dir);
#endif
        int first = hashes; change = NOTHING;   /* the next start: the record made just now is good */
#ifdef TEST_AOC
        verify_image(&vols[0], dir);
#else
        verify_image(fd, dir);
#endif
        if (hashes != first) snprintf(failure, sizeof failure, "the record was not used at the next start");
    }
    close(fd);
    return failure;
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
#ifdef TEST_SHA_VARIABLE
    romfs_image_sha256 = BYTES_SHA; romfs_image_size = sizeof BYTES - 1;
#endif
#define CHECK(ok, what) do { if (!(ok)) { fprintf(stderr, "FAIL: %s (%d hashes, \"%s\")\n", what, hashes, failure); return 1; } } while (0)
    CHECK(!*verify(argv[1], NOTHING) && hashes == 1, "an untouched file is hashed once");
    CHECK(!*verify(argv[1], ATTRIBUTES) && hashes == 1, "touched attributes neither stop the game nor hash again");
    CHECK(!*verify(argv[1], WRITTEN_ONCE) && hashes == 2, "a file written to once is hashed again");
    CHECK(strstr(verify(argv[1], WRITTEN_ALWAYS), "changed during verification") && hashes == IMAGE_PASSES, "a file that keeps changing stops the game");
    puts("pass: image steady");
    return 0;
}
