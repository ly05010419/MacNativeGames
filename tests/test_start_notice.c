/* A mods folder that no longer matches its manifest, run by tests/test_start_notice.py with a game's own romfs.c: the
 * reason the game ends with names the file and what is wrong with it, and the player is told what to do
 * (shared/runtime/start_notice.h). TEST_PREFIX: the prefix of the runtime's environment names; TEST_NO_MODS: a runtime
 * that loads only the app's own overlay; TEST_SHA4: the SHA-256 of "1234". */
#include <CoreFoundation/CoreFoundation.h>
static SInt32 shown_notice(CFTimeInterval timeout, CFOptionFlags flags, CFURLRef icon, CFURLRef sound, CFURLRef localization,
                           CFStringRef header, CFStringRef message, CFStringRef button);
#define CFUserNotificationDisplayNotice shown_notice
#include HANDLE_SOURCE
#undef CFUserNotificationDisplayNotice
#include <setjmp.h>

static jmp_buf failed_at;
static char failure[1100], title[300], text[4000];
static int notices;
static SInt32 shown_notice(CFTimeInterval timeout, CFOptionFlags flags, CFURLRef icon, CFURLRef sound, CFURLRef localization,
                           CFStringRef header, CFStringRef message, CFStringRef button) {
    (void)timeout; (void)flags; (void)icon; (void)sound; (void)localization; (void)button;
    notices++;
    CFStringGetCString(header, title, sizeof title, kCFStringEncodingUTF8);
    CFStringGetCString(message, text, sizeof text, kCFStringEncodingUTF8);
    return 0;
}
/* as mng_fail does after the reason is written (exit_reason.h) */
_Noreturn void runtime_fail(const char *message) {
    snprintf(failure, sizeof failure, "%s", message);
    if (mng_exit_notice_hook) mng_exit_notice_hook(message);
    longjmp(failed_at, 1);
}

static char dir[1024], mods[1100];
static int put(const char *folder, const char *name, const char *bytes) {
    char path[2200]; snprintf(path, sizeof path, "%s/%s", folder, name);
    FILE *f = fopen(path, "w"); if (!f) { perror(path); exit(2); } fputs(bytes, f); fclose(f);
    return open(path, O_RDONLY);
}
/* a RomFS of two files, both "1234" */
static void small_romfs(void) {
    static struct { uint64_t magic, files, strings; Entry entries[2]; char names[16]; } index = {
        0, 2, 24 + 2 * 24, {{0, 4, 0, 7}, {0, 4, 8, 7}}, "One.bin\0Two.bin"};
    _Static_assert(offsetof(__typeof__(index), names) == 24 + 2 * 24, "as the index of a real RomFS");
    index_bytes = (void *)&index; index_size = sizeof index; file_count = 2; strings_offset = 24 + 2 * 24;
    image_fd = put(dir, "romfs.bin", "1234");
#ifdef TEST_SHA_VARIABLE   /* read from the game's config at the start; the record of a checked mods folder has it */
    romfs_image_sha256 = TEST_SHA4; romfs_image_size = 4;
#endif
}
/* overlay_init with the folder as the player's mods (or the app's overlay): the reason it ended with, or "" */
static const char *load(void) {
    failure[0] = title[0] = text[0] = 0; notices = 0; noverlay = 0;
    if (!setjmp(failed_at)) overlay_init();
    return failure;
}
#define CHECK(ok, what) do { if (!(ok)) { fprintf(stderr, "FAIL: %s\n  reason \"%s\"\n  notice %d \"%s\" \"%s\"\n", what, failure, notices, title, text); return 1; } } while (0)

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    snprintf(dir, sizeof dir, "%s", argv[1]);
    snprintf(mods, sizeof mods, "%s/mods", dir);
    if (mkdir(mods, 0755)) return 2;
    small_romfs();
#ifdef TEST_NO_MODS
    setenv(TEST_PREFIX "_ROMFS_PATCHES", mods, 1);
    enum { TOLD = 0 };
#else
    setenv(TEST_PREFIX "_ROMFS_PATCHES", "0", 1); setenv(TEST_PREFIX "_ROMFS_MODS", mods, 1);
    enum { TOLD = 1 };
#endif
    setenv("TOTK_SLOT_OWNER", "user", 1); setenv("TOTK_UI_LANG", "en", 1);
    put(mods, "manifest.tsv", TEST_LINES);
    put(mods, "One.bin", "1234");
    CHECK(strstr(load(), "missing or wrong size") && strstr(failure, "/mods/Two.bin cannot be opened (No such file or directory)"), "a file that is gone is named, and why it cannot be opened");
    CHECK(notices == TOLD, "the player is told once when the mods folder does not match its list");
    if (TOLD) {
        CHECK(strstr(title, "could not start") && strstr(text, "Apply mods") && strstr(text, mods) && strstr(text, failure), "the notice says what to do, with which folder, and the reason");
        setenv("TOTK_UI_LANG", "zh", 1); load();
        CHECK(strstr(title, "没能启动") && strstr(text, "应用模组") && strstr(text, mods) && strstr(text, failure), "in Chinese on a Mac in Chinese");
        setenv("TOTK_UI_LANG", "en", 1);
        setenv("TOTK_SLOT_OWNER", "claude", 1); load();
        CHECK(*failure && !notices, "a test run shows nothing");
        unsetenv("TOTK_SLOT_OWNER"); load();
        CHECK(*failure && !notices, "a tool or a probe shows nothing");
        setenv("TOTK_SLOT_OWNER", "user", 1);
    }
    put(mods, "Two.bin", "12345");
    CHECK(strstr(load(), "missing or wrong size") && strstr(failure, "/mods/Two.bin has 5 bytes, its manifest.tsv says 4"), "a file of another size is named, with both sizes");
    CHECK(notices == TOLD, "told as well");
    put(mods, "Two.bin", "4321");
    CHECK(strstr(load(), "integrity mismatch") && strstr(failure, "Two.bin") && notices == TOLD, "a file with other content is named");
    put(mods, "Two.bin", "1234");
    CHECK(!*load() && !notices, "a folder that matches loads");
    CHECK(noverlay == 2, "both files are loaded");
    CHECK(!mng_exit_notice_hook, "and a later failure is not blamed on the mods");
    if (TOLD) {   /* the app's own overlay replaces the same file, and the mod was not made over it */
        char app[1100]; snprintf(app, sizeof app, "%s/app", dir); mkdir(app, 0755);
        put(app, "manifest.tsv", TEST_LINE_B); put(app, "One.bin", "abcd");
        setenv(TEST_PREFIX "_ROMFS_PATCHES", app, 1);
        CHECK(strstr(load(), "two overlays replace the same file One.bin") && strstr(failure, "/app/One.bin") && strstr(failure, "/mods/One.bin"), "both folders and the file are named");
        CHECK(notices == 1, "told as well");
    }
    puts("pass: start notice");
    return 0;
}
