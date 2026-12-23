/* How a path is read (shared/runtime/fs_path.h) against the answers of the console's own library: each result below is what
   nn::fs::detail::FileSystemAccessor::SetUpPath of eleven games' SDKs gave for that path (2026-12-22, all the same; "too
   long", the mount and the folder below are the library's rules put into cases). No game files. Built by the root Makefile
   (make check-c) and by tests/test_fs_path.py. */
#include "../shared/runtime/fs_path.h"
#include <stdlib.h>

static int failures, cases;
static void expect(int ok, const char *what, const char *path) {
    cases++;
    if (!ok) { failures++; fprintf(stderr, "FAIL: %s: \"%.60s\"\n", what, path ? path : "(null)"); }
}

/* Reads path into a buffer of exactly the size the header names, with nothing it may touch after it. */
static void reads_as(const char *path, unsigned result, const char *text) {
    struct { char out[FS_PATH_SIZE], after[16]; } b;
    memset(&b, 0x55, sizeof b);
    unsigned got = fs_path_normalize(path, b.out);
    int same = got == result && (result || !strcmp(b.out, text));
    for (size_t i = 0; i < sizeof b.after; i++) same &= b.after[i] == 0x55;
    if (!same) fprintf(stderr, "result %#x \"%.60s\", the library's %#x \"%.60s\"\n", got, got ? "" : b.out, result, result ? "" : text);
    expect(same, "reads differently", path);
}

static char *repeated(const char *part, size_t times, const char *end) {
    size_t length = strlen(part);
    char *s = malloc(length * times + strlen(end) + 1);
    if (!s) abort();
    for (size_t i = 0; i < times; i++) memcpy(s + i * length, part, length);
    strcpy(s + times * length, end);
    return s;
}

int main(void) {
    static const struct { const char *path; unsigned result; const char *text; } library[] = {
        {"//G00/STGDAT01.BIN", 0, "/G00/STGDAT01.BIN"},   /* Pokopia: "save:/" and "/G00" */
        {"/", 0, "/"}, {"//", 0, "/"}, {"/.", 0, "/"}, {"/./", 0, "/"}, {"/a/..", 0, "/"}, {"/a/../", 0, "/"}, {"/\\/", 0, "/"},
        {"/G00//", 0, "/G00"}, {"/a//", 0, "/a"}, {"/a/./b", 0, "/a/b"}, {"/.a/..b/", 0, "/.a/..b"}, {"/..a", 0, "/..a"},
        {"/a/.../b", 0, "/a/.../b"}, {"/...", 0, "/..."}, {"/....", 0, "/...."}, {"/a/..b", 0, "/a/..b"}, {"/a/b..", 0, "/a/b.."},
        {"\\a\\b", 0, "/a/b"}, {"/a\\..\\b", 0, "/b"}, {"/a/b/../../c/./d//e/", 0, "/c/d/e"}, {"/ ", 0, "/ "}, {"/a /b", 0, "/a /b"},
        {"/..", FS_PATH_ABOVE_ROOT, NULL}, {"/a/../..", FS_PATH_ABOVE_ROOT, NULL}, {"/../a:b", FS_PATH_ABOVE_ROOT, NULL},
        {"/a/../../b:", FS_PATH_ABOVE_ROOT, NULL}, {"/a:b/..", FS_PATH_BAD_CHARACTER, NULL},
        {"/a*", FS_PATH_BAD_CHARACTER, NULL}, {"/a?", FS_PATH_BAD_CHARACTER, NULL}, {"/<a", FS_PATH_BAD_CHARACTER, NULL},
        {"/>a", FS_PATH_BAD_CHARACTER, NULL}, {"/a|b", FS_PATH_BAD_CHARACTER, NULL},
        {"", FS_PATH_BAD_FORMAT, NULL}, {"a", FS_PATH_BAD_FORMAT, NULL}, {"a/b", FS_PATH_BAD_FORMAT, NULL},
        {".", FS_PATH_BAD_FORMAT, NULL}, {"./a", FS_PATH_BAD_FORMAT, NULL}, {"..", FS_PATH_BAD_FORMAT, NULL},
        {"/dir/文件.bin", 0, "/dir/文件.bin"},
    };
    for (size_t i = 0; i < sizeof library / sizeof library[0]; i++) reads_as(library[i].path, library[i].result, library[i].text);
    reads_as(NULL, FS_PATH_BAD_FORMAT, NULL);

    /* The longest path is 0x300 characters, counted once it is cleaned up. */
    char *longest = repeated("/abc", 0xc0, ""), *over = repeated("/abc", 0xc0, "/d"), *one = repeated("x", 0x300, "");
    char *shrinks = repeated("/", 0x1000, "a"), *climbs = repeated("/abc/..", 0x400, "/d"), *trailing = repeated("/abc", 0xc0, "////");
    char *slashed = repeated("/", 1, one);
    reads_as(longest, 0, longest); reads_as(trailing, 0, longest); reads_as(over, FS_PATH_TOO_LONG, NULL);
    reads_as(slashed, FS_PATH_TOO_LONG, NULL); reads_as(shrinks, 0, "/a"); reads_as(climbs, 0, "/d");

    /* The mount in front of it. */
    size_t length = 99;
    expect(!fs_path_mount("save:/G00", &length) && length == 4, "the mount's name", "save:/G00");
    expect(!fs_path_mount("save:\\G00", &length) && length == 4, "a backslash after the mount", "save:\\G00");
    length = 99;
    expect(fs_path_mount(NULL, &length) == FS_PATH_NONE, "no path", NULL);
    expect(fs_path_mount("", &length) == FS_PATH_NO_MOUNT, "an empty path", "");
    expect(fs_path_mount("/G00/a", &length) == FS_PATH_NO_MOUNT, "a path without a mount", "/G00/a");
    expect(fs_path_mount(":/G00", &length) == FS_PATH_NO_MOUNT, "a mount without a name", ":/G00");
    expect(fs_path_mount("save:", &length) == FS_PATH_BAD_FORMAT, "a mount alone", "save:");
    expect(fs_path_mount("save:G00", &length) == FS_PATH_BAD_FORMAT && length == 99, "no slash after the mount", "save:G00");

    /* The file on the Mac: never outside the mount's folder, never a cut-off name. */
    char out[32];
    expect(!fs_path_in_folder("/mac/save", "//G00/A.BIN", out, sizeof out) && !strcmp(out, "/mac/save/G00/A.BIN"), "a file in the folder", out);
    expect(!fs_path_in_folder("/mac/save", "/G00/..", out, sizeof out) && !strcmp(out, "/mac/save"), "the mount itself", out);
    expect(fs_path_in_folder("/mac/save", "/G00/../../b", out, sizeof out) == FS_PATH_ABOVE_ROOT, "a file outside", "/G00/../../b");
    expect(!fs_path_in_folder("/mac/save", "/a234567890123456789 1", out, sizeof out) && strlen(out) == sizeof out - 1, "the last name that fits", out);
    expect(fs_path_in_folder("/mac/save", "/a234567890123456789 12", out, sizeof out) == FS_PATH_TOO_LONG, "a name that does not fit", "");

    if (failures) return 1;
    printf("PASS: %d paths read as the console's library reads them\n", cases);
    return 0;
}
