/* Closing RomFS and add-on content handles (2026-12-14, after PR #2564).
 *
 * The close checks the handle and frees its slot under one lock, and a close of a handle that is not open stops the
 * game, saying whether it was never opened or already closed (and by which thread). Built by tests/test_file_handles.py
 * with one game's romfs.c, or aoc_romfs.c with TEST_AOC, as HANDLE_SOURCE: this file includes it, so it gives the
 * runtime an index of one file and sets a slot open the way an open does (no RomFS image is mounted), then closes it
 * with the runtime's own close. */
#include HANDLE_SOURCE   /* -DHANDLE_SOURCE='"<game>/runtime/romfs.c"' from the test */
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static jmp_buf failed_at;
static char failure[1024];
_Noreturn void runtime_fail(const char *message) {
    snprintf(failure, sizeof failure, "%s", message);
    longjmp(failed_at, 1);
}

/* A RomFS index of one file: a 24-byte head, the file's entry (all 0, so its name is at the start of the names) and
   the names, at 48. */
#define NAME "Test/Twice.bin"
static uint8_t one_file[48 + sizeof NAME];
#ifdef TEST_AOC
#define FIRST AOC_HANDLE_BASE
#define SLOTS AOC_NH
#define CLOSE runtime_aoc_close
#define WHAT "close invalid add-on content handle"
static void open_slot(uint64_t j) {
    memcpy(one_file + 48, NAME, sizeof NAME);
    vols[0].index_bytes = one_file; vols[0].strings_offset = 48; vols[0].file_count = 1; vols[0].loaded = 1;
    handles[j].vol = 0; handles[j].entry = 1;
}
#else
#define FIRST 0x100000000ULL
#define SLOTS NH
#define CLOSE runtime_romfs_close
#define WHAT "close invalid file handle"
static void open_slot(uint64_t j) {
    memcpy(one_file + 48, NAME, sizeof NAME);
    index_bytes = one_file; strings_offset = 48; file_count = 1;
    handles[j] = 1;
}
#endif

/* Closes h; the reason it stopped with, or "" when it returned. */
static const char *close_failure(uint64_t h) {
    failure[0] = 0;
    if (!setjmp(failed_at)) CLOSE(h);
    return failure;
}

int main(void) {
    unsigned checks = 0;
#define CHECK(ok, what) do { if (!(ok)) { fprintf(stderr, "FAIL: %s (failure: \"%s\")\n", what, failure); return 1; } checks++; } while (0)
    open_slot(5);
    CHECK(!*close_failure(FIRST + 5), "close an open handle");
    const char *twice = close_failure(FIRST + 5);
    CHECK(strstr(twice, WHAT) && strstr(twice, "already closed") && strstr(twice, "closed it") && strstr(twice, "this close: thread"),
          "a second close stops the game, naming the thread that closed it");
    CHECK(strstr(twice, "it held " NAME " and thread"), "a second close names the file the handle held");
    CHECK(strstr(close_failure(FIRST + 7), "never opened"), "a handle never opened");
    CHECK(strstr(close_failure(FIRST + SLOTS), "outside its table"), "a handle outside the table");
    printf("pass: %s handles, %u checks\n", WHAT, checks);
    return 0;
}
