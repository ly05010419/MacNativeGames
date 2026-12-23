/* The paths a game hands to nn::fs, through every game's own fs_host.c and romfs.c (shared/runtime/fs_path.h has the
 * reason): its save data, its RomFS and its add-on content, by the calls the game makes.
 *
 * Pokopia copies one place of its save to another with "save://G00/STGDAT01.BIN", a path the console reads as
 * "save:/G00/STGDAT01.BIN". The runtime called it invalid; the game looks for "not found" alone, so it went on with a
 * handle nobody had set and closed it, which ended the game (reports 707 and 802). copy_save below is that routine, call
 * for call. Built by tests/test_fs_path.py; whatever else the game's files call is a stub that stops this program. */
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define STUB __attribute__((weak))
#define PATH_NOT_FOUND 0x202u

void *runtime_fs_override(const char *name);   /* romfs.c: every nn::fs function the runtime answers */
void give_romfs(int image, const char *const names[3], const char *const text[3]);   /* tests/fs_path_data.c */
#ifdef TEST_ADD_ON
void give_add_on(int image, const char *const names[3], const char *const text[3]);
#endif

static jmp_buf *stop_at;   /* where the test goes on when the runtime stops the game */
static char failure[1024];
_Noreturn void runtime_fail(const char *message) {
    snprintf(failure, sizeof failure, "%s", message);
    longjmp(*stop_at, 1);
}

STUB uint64_t runtime_now_ns(void) { return 1000000000ull; }
STUB void dm_guest_write_prepare(void *addr, size_t n) { (void)addr; (void)n; }
STUB void hle_bind_system_event(void *event, int autoclear) { (void)event; (void)autoclear; }
STUB void hle_signal_system_event(void *event) { (void)event; }
STUB int runtime_aoc_owns(const char *path) { (void)path; return 0; }
STUB int runtime_aoc_handle(uint64_t h) { (void)h; return 0; }
STUB int runtime_dlc_owns(const char *path) { (void)path; return 0; }
STUB int runtime_pak_kind(const char *path) { (void)path; return -1; }   /* ARK: its pak files hold nothing here */
STUB unsigned runtime_pak_list(const char *path, int (*emit)(void *, const char *, int, int64_t), void *ctx) { (void)path; (void)emit; (void)ctx; return PATH_NOT_FOUND; }
STUB void runtime_autoload_save_file_opened(const char *path) { (void)path; }
STUB void runtime_autoload_file_opened(const char *path) { (void)path; }
STUB void runtime_fs_log(const char *what, const char *path) { (void)what; (void)path; }
STUB void runtime_cloud_save_changed(void) {}
STUB void runtime_account_uid(uint64_t out[2]) { out[0] = 1; out[1] = 2; }
STUB int runtime_core_away(void) { return 1; }
STUB void runtime_core_back(int *away) { (void)away; }

typedef struct { char name[769]; uint8_t pad0[3]; int8_t type; uint8_t pad1[3]; int64_t size; } Listed;   /* nn::fs::DirectoryEntry */
_Static_assert(sizeof(Listed) == 0x310, "nn::fs::DirectoryEntry");

static unsigned (*mount_rom)(const char *, void *, uint64_t), (*mount_program)(const char *, int, void *, uint64_t), (*mount_temp)(const char *);
static unsigned (*entry_type)(int *, const char *), (*open_file)(uint64_t *, const char *, int), (*file_size)(int64_t *, uint64_t);
static unsigned (*read_file)(uint64_t *, uint64_t, int64_t, void *, uint64_t);
static unsigned (*write_file)(uint64_t, int64_t, const void *, uint64_t, const int32_t *);
static unsigned (*create_file)(const char *, int64_t), (*create_directory)(const char *), (*delete_file)(const char *);
static unsigned (*rename_file)(const char *, const char *), (*delete_tree)(const char *);
static unsigned (*open_directory)(uint64_t *, const char *, int), (*read_directory)(int64_t *, Listed *, uint64_t, int64_t);
static void (*close_file)(uint64_t), (*close_directory)(uint64_t);

static void *call(const char *name) {
    void *fn = runtime_fs_override(name);
    if (!fn) { fprintf(stderr, "FAIL: the runtime has no %s\n", name); exit(1); }
    return fn;
}

static void look_up(void) {
    mount_rom = call("_ZN2nn2fs8MountRomEPKcPvm");
    mount_program = runtime_fs_override("_ZN2nn2fs8MountRomEPKciPvm");   /* newer libraries: the RomFS of program 0, the whole of it in every game */
    mount_temp = call("_ZN2nn2fs21MountTemporaryStorageEPKc");
    entry_type = call("_ZN2nn2fs12GetEntryTypeEPNS0_18DirectoryEntryTypeEPKc");
    open_file = call("_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci");
    file_size = call("_ZN2nn2fs11GetFileSizeEPlNS0_10FileHandleE");
    read_file = call("_ZN2nn2fs8ReadFileEPmNS0_10FileHandleElPvm");
    write_file = call("_ZN2nn2fs9WriteFileENS0_10FileHandleElPKvmRKNS0_11WriteOptionE");
    close_file = call("_ZN2nn2fs9CloseFileENS0_10FileHandleE");
    create_file = call("_ZN2nn2fs10CreateFileEPKcl");
    create_directory = call("_ZN2nn2fs15CreateDirectoryEPKc");
    delete_file = call("_ZN2nn2fs10DeleteFileEPKc");
    rename_file = call("_ZN2nn2fs10RenameFileEPKcS2_");
    delete_tree = call("_ZN2nn2fs26DeleteDirectoryRecursivelyEPKc");
    open_directory = call("_ZN2nn2fs13OpenDirectoryEPNS0_15DirectoryHandleEPKci");
    read_directory = call("_ZN2nn2fs13ReadDirectoryEPlPNS0_14DirectoryEntryENS0_15DirectoryHandleEl");
    close_directory = call("_ZN2nn2fs14CloseDirectoryENS0_15DirectoryHandleE");
}

static unsigned checks, failures;
static void check(int ok, const char *what, const char *path) {
    checks++;
    if (!ok) { failures++; fprintf(stderr, "FAIL: %s: %s%s%s\n", what, path ? path : "(null)", *failure ? ": the game was stopped: " : "", failure); }
    failure[0] = 0;
}

/* The bytes of a file a game opens by path; "" when it does not open. */
static const char *contents(const char *path) {
    static char text[64];
    uint64_t handle = 0, got = 0; int64_t size = -1;
    memset(text, 0, sizeof text);
    if (open_file(&handle, path, 1)) return "";
    if (file_size(&size, handle) || size < 0 || size >= (int64_t)sizeof text || read_file(&got, handle, 0, text, (uint64_t)size) || got != (uint64_t)size) text[0] = 0;
    close_file(handle);
    return text;
}

/* The names in a folder, each followed by a space, a folder's with its slash; NULL when it does not open, "?" when this game
   has no RomFS listing (the runtime stops it and says so). */
static const char *listing(const char *path) {
    static char text[256];
    static Listed entries[8];
    uint64_t handle = 0; int64_t n = 0; size_t at = 0;
    jmp_buf here, *outer = stop_at;
    stop_at = &here;
    if (setjmp(here)) {
        stop_at = outer;
        if (!strstr(failure, "listing not implemented")) return NULL;
        failure[0] = 0;
        return "?";
    }
    unsigned result = open_directory(&handle, path, 3);
    stop_at = outer;
    if (result) return NULL;
    if (read_directory(&n, entries, handle, 8)) n = 0;
    text[0] = 0;
    for (int64_t i = 0; i < n; i++) at += (size_t)snprintf(text + at, sizeof text - at, "%.32s%s ", entries[i].name, entries[i].type ? "" : "/");
    close_directory(handle);
    return text;
}

/* Pokopia 2.0.1 main+112d97c: 1 for a copy made or nothing to copy, 0 for a failure. Only "not found" is told apart from
   the other results, and in starts as whatever its stack held: the value in both reports. */
static int copy_save(const char *prefix, const char *from_folder, const char *to_folder, const char *name) {
    char from[0x300], to[0x300], from_file[0x300], to_file[0x300], data[64];
    uint64_t in = 0x5661746144617465, out = 0, got = 0; int64_t size = 0; int type;
    snprintf(from, sizeof from, "%s/%s", prefix, from_folder); snprintf(to, sizeof to, "%s/%s", prefix, to_folder);
    snprintf(from_file, sizeof from_file, "%s/%s", from, name); snprintf(to_file, sizeof to_file, "%s/%s", to, name);
    if (entry_type(&type, to) != PATH_NOT_FOUND && entry_type(&type, to_file) != PATH_NOT_FOUND) delete_file(to_file);
    if (entry_type(&type, from) == PATH_NOT_FOUND || entry_type(&type, from_file) == PATH_NOT_FOUND) return 1;
    if (open_file(&in, from_file, 1) == PATH_NOT_FOUND) return 0;
    if (file_size(&size, in) || size > (int64_t)sizeof data || read_file(&got, in, 0, data, (uint64_t)size) || got != (uint64_t)size
        || (entry_type(&type, to) == PATH_NOT_FOUND && create_directory(to))
        || (entry_type(&type, to_file) == PATH_NOT_FOUND && create_file(to_file, (int64_t)got))
        || open_file(&out, to_file, 6) == PATH_NOT_FOUND) { close_file(in); return 0; }
    const int32_t flush = 1; unsigned written = write_file(out, 0, data, got, &flush);
    close_file(in); close_file(out);
    return !written;
}

/* The same, 0 also when the runtime stopped the game in it. */
static int copies(void) {
    jmp_buf here, *outer = stop_at;
    int copied = 0;
    stop_at = &here;
    if (!setjmp(here)) copied = copy_save("save:/", "G00", "G00_1", "STGDAT01.BIN");
    stop_at = outer;
    return copied && !strcmp(contents("save:/G00_1/STGDAT01.BIN"), "house");
}

static void save_data(void) {
    uint64_t handle = 0;
    check(!mount_temp("save"), "mount", "save");
    check(!create_directory("save://G00"), "make a folder", "save://G00");
    check(!create_file("save://G00/STGDAT01.BIN", 5) && !open_file(&handle, "save://G00//STGDAT01.BIN", 6)
          && !write_file(handle, 0, "house", 5, NULL), "make a file and write it", "save://G00/STGDAT01.BIN");
    if (handle) close_file(handle);
    check(copies(), "copy one place of the save to another", "save://G00_1/STGDAT01.BIN");
    check(copies(), "copy it again, over the first copy", "save://G00_1/STGDAT01.BIN");

    static const char *const same[] = {"save:/G00/STGDAT01.BIN", "save:///G00//STGDAT01.BIN", "save:/./G00/./STGDAT01.BIN",
        "save:/G00_1/../G00/STGDAT01.BIN", "save:\\G00\\STGDAT01.BIN", "save:/G00/STGDAT01.BIN/"};
    for (size_t i = 0; i < sizeof same / sizeof same[0]; i++) {
        int type = -1;
        check(!entry_type(&type, same[i]) && type == 1, "its type", same[i]);
        check(!strcmp(contents(same[i]), "house"), "its bytes", same[i]);
    }
    static const char *const folders[] = {"save:/", "save://", "save:/G00/..", "save:/G00", "save:/G00/", "save:/G00_1/../G00//"};
    for (size_t i = 0; i < sizeof folders / sizeof folders[0]; i++) {
        int type = -1;
        check(!entry_type(&type, folders[i]) && type == 0, "a folder's type", folders[i]);
    }
    const char *list = listing("save://G00//");
    check(list && !strcmp(list, "STGDAT01.BIN "), "a folder's names", "save://G00//");
    list = listing("save://");
    check(list && strlen(list) == strlen("G00/ G00_1/ ") && strstr(list, "G00/ ") && strstr(list, "G00_1/ "), "the mount's names", "save://");

    /* What the library refuses, with its results; "not found" is only for a path that could be there. */
    static const struct { const char *path; unsigned result; } refused[] = {
        {"save://G00/NOT.BIN", PATH_NOT_FOUND}, {"other://G00/STGDAT01.BIN", PATH_NOT_FOUND},
        {"save:/../out.bin", 0x2eec02}, {"save:/G00/../../out.bin", 0x2eec02}, {"save:/out.bin?", 0x2ee802}, {"save:/a:b", 0x2ee802},
        {"save:out.bin", 0x2eea02}, {"out.bin", 0x2f6202}, {"", 0x2f6202},
    };
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        const char *path = refused[i].path; int type = -1; uint64_t h = 0;
        check(entry_type(&type, path) == refused[i].result, "the result of asking its type", path);
        check(open_file(&h, path, 1) == refused[i].result, "the result of opening it", path);
        if (refused[i].result == PATH_NOT_FOUND) continue;
        check(create_file(path, 4) == refused[i].result, "the result of making it", path);
        check(create_directory(path) == refused[i].result, "the result of making it a folder", path);
        check(rename_file("save:/G00/STGDAT01.BIN", path) == refused[i].result, "the result of renaming to it", path);
    }

    check(!rename_file("save://G00_1//STGDAT01.BIN", "save:/G00_1/./RENAMED.BIN") && !strcmp(contents("save:/G00_1/RENAMED.BIN"), "house"),
          "rename", "save:/G00_1/./RENAMED.BIN");
    check(!delete_file("save://G00_1/RENAMED.BIN") && !*contents("save:/G00_1/RENAMED.BIN"), "delete a file", "save://G00_1/RENAMED.BIN");
    int type;
    check(!delete_tree("save://G00_1/") && entry_type(&type, "save:/G00_1") == PATH_NOT_FOUND, "delete a folder", "save://G00_1/");
}

static int root_is_folder;   /* what the game's GetEntryType says of "rom:/" */
/* The game's data, its RomFS or its add-on content. 1 when this game lists the folders of its RomFS (add-on content has a
   listing in one game only; a listing there is has to be right). */
static int game_data(const char *mount, int romfs) {
    static const struct { const char *path, *text, *names; } asked[] = {   /* text: a file's; names: a folder's; neither: not there */
        {"/Sound/Resource/Stream/line.bwav", "sound", NULL}, {"//Sound/Resource//Stream/line.bwav", "sound", NULL},
        {"/./Sound/Resource/./Stream/line.bwav", "sound", NULL}, {"/Layout/../Sound/Resource/../Resource/Stream/line.bwav", "sound", NULL},
        {"\\Sound\\Resource\\Stream\\line.bwav", "sound", NULL}, {"/Sound/Resource/Stream/line.bwav/", "sound", NULL},
        {"//top.bin", "top", NULL}, {"/Layout//Common.bin", "layout", NULL},
        {"/Sound", NULL, "Resource/ "}, {"/Sound/", NULL, "Resource/ "}, {"//Sound//Resource//", NULL, "Stream/ "},
        {"/Sound/Resource/Stream/..", NULL, "Stream/ "}, {"\\Sound\\Resource\\Stream\\", NULL, "line.bwav "},
        {"/Sound/Resource/Stream/line", NULL, NULL}, {"/Soun", NULL, NULL}, {"/Soun/", NULL, NULL}, {"//Sound//top.bin", NULL, NULL},
    };
    int lists = 1;
    char path[128];
    for (size_t i = 0; i < sizeof asked / sizeof asked[0]; i++) {
        int type = -1; uint64_t handle = 0;
        snprintf(path, sizeof path, "%s:%s", mount, asked[i].path);
        unsigned result = entry_type(&type, path);
        if (asked[i].text) {
            check(!result && type == 1, "a data file's type", path);
            check(!strcmp(contents(path), asked[i].text), "a data file's bytes", path);
            continue;
        }
        check(asked[i].names ? !result && type == 0 : result == PATH_NOT_FOUND, asked[i].names ? "a data folder's type" : "data that is not there", path);
        check(open_file(&handle, path, 1) == PATH_NOT_FOUND, "no file to open", path);
        const char *names = listing(path);
        if (names && *names == '?') { lists = 0; continue; }
        if (!romfs && !names) continue;
        check(asked[i].names ? names && !strcmp(names, asked[i].names) : !names, "a data folder's names", path);
    }
    /* What the library refuses is not there, or has the library's result. */
    static const struct { const char *path; unsigned result; } refused[] = {
        {"/../top.bin", 0x2eec02}, {"/Sound/../../top.bin", 0x2eec02}, {"/Sound//..//../top.bin", 0x2eec02}, {"/top.bin:", 0x2ee802}, {"top.bin", 0x2eea02},
    };
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        int type = -1; uint64_t handle = 0;
        snprintf(path, sizeof path, "%s:%s", mount, refused[i].path);
        unsigned asks = entry_type(&type, path), opens = open_file(&handle, path, 1);
        check(asks == PATH_NOT_FOUND || asks == refused[i].result, "the type of a path the library refuses", path);
        check(opens == PATH_NOT_FOUND || opens == refused[i].result, "opening a path the library refuses", path);
        const char *names = listing(path);
        check(!names || *names == '?', "the names of a path the library refuses", path);
    }
    static char longer[0x1000];   /* longer than any path the library takes */
    snprintf(longer, sizeof longer, "%s:/", mount); memset(longer + strlen(longer), 'x', 0x900);
    int type = -1; uint64_t handle = 0;
    check(entry_type(&type, longer) == PATH_NOT_FOUND && open_file(&handle, longer, 1) == PATH_NOT_FOUND, "a name longer than any path", mount);
    if (!romfs) return lists;
    /* The mount itself is a folder on the console; most games' romfs.c says it is not there. tests/test_fs_path.py knows which. */
    type = -1;
    unsigned root = entry_type(&type, "rom://");
    root_is_folder = !root;
    check(root == PATH_NOT_FOUND || (!root && type == 0), "the type of the mount itself", "rom://");
    if (!lists) return 0;
    const char *names = listing("rom://");   /* fefw answers "not found" for its root (runtime_romfs_open_dir) */
    check(!names || !strcmp(names, "Layout/ Sound/ top.bin "), "the names at the top", "rom://");
    return 1;
}

int main(void) {
    static const char *const names[3] = {"Layout/Common.bin", "Sound/Resource/Stream/line.bwav", "top.bin"};
    static const char *const text[3] = {"layout", "sound", "top"};
    FILE *image = tmpfile();
    if (!image) { perror("tmpfile"); return 1; }
    for (int i = 0; i < 3; i++) fputs(text[i], image);
    fflush(image);

    look_up();
    jmp_buf top; stop_at = &top;
    if (setjmp(top)) { fprintf(stderr, "FAIL: the game was stopped: %s\n", failure); return 1; }
    save_data();
    give_romfs(fileno(image), names, text);
    check(!(mount_program ? mount_program("rom", 0, NULL, 0) : mount_rom("rom", NULL, 0)), "mount", "rom");
    int lists = game_data("rom", 1);
#ifdef TEST_ADD_ON
    give_add_on(fileno(image), names, text);
    game_data("aoc", 0);
#endif
    if (failures) return 1;
    printf("pass: %u checks%s%s\n", checks, lists ? ", RomFS folders listed" : "", root_is_folder ? ", its root a folder" : "");
    return 0;
}
