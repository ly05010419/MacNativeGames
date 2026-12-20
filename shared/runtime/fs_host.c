/* nn::fs host implementation for the functions main imports. RomFS paths and handles go to the
   verified read-only backend (romfs.c); save, temporary and cache storage are host directories under
   the profile directory. Application save data is created on first start, as the system launcher does
   for titles that declare save data. Writes reach the host file immediately; Commit flushes them.
   Because of that, quitting in the middle of a save (the game writes several files, then commits) would leave a slot half
   written: runtime_fs_save_busy tells the window close to wait until the save is done (runtime/frontend.m). */
#include "autoload.h"
#include "runtime.h"
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_PLA)
int runtime_module_offset(uint64_t pc, const char **name, uint64_t *off);   /* loader.c */
#endif
#endif
#include "fs_host.h"
#include "handle_close.h"   /* the closes of files and directories (PR #2564) */
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA)
#elif defined(GAME_PSV) || defined(GAME_XC3)
#include "control_config.h"
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
#include "game_version.h"
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
#include "dlc.h"
#endif
#endif
#endif
#endif
#include <dirent.h>
#if defined(GAME_ORI)
#include <sys/statvfs.h>
#endif
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
#include <stdbool.h>
#endif
#endif
#endif
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <sys/stat.h>
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_XC3)
#include <sys/statvfs.h>
#endif
#endif
#include <unistd.h>

#define R_PATH_NOT_FOUND 0x202u
#define R_ALREADY_EXISTS 0x402u
#define R_NOT_EMPTY 0x1002u
#define R_TARGET_NOT_FOUND 0x7d402u
#define R_INVALID_ARGUMENT 0x2ee202u
#define R_INVALID_PATH 0x2ee602u
#define R_OPEN_MODE 0x307402u
#define R_APPEND_REQUIRED 0x2f5e02u
#if defined(GAME_MVDK)
#ifdef GAME_BOTW
#define TOTK_APPLICATION_ID 0x01007ef00011e000ULL   /* Breath of the Wild: its own save data is the one that exists */
#elif defined(GAME_MVDK)
#define TOTK_APPLICATION_ID 0x0100b99019412000ULL   /* Mario vs. Donkey Kong */
#elif defined(GAME_WONDER)
#define TOTK_APPLICATION_ID 0x010015100b514000ULL   /* Super Mario Bros. Wonder */
#else
#define TOTK_APPLICATION_ID 0x0100f2c0115b6000ULL
#endif
enum { M_FREE, M_SAVE, M_TEMP, M_CACHE };
#elif defined(GAME_LM3)
#define TOTK_APPLICATION_ID 0x0100dca0064a6000ULL   /* Luigi's Mansion 3 */
enum { M_FREE, M_SAVE, M_TEMP, M_CACHE };
#elif defined(GAME_ORI)
#include "game_version.h"
#define TOTK_APPLICATION_ID GAME_TITLE_ID
enum { M_FREE, M_SAVE, M_TEMP, M_CACHE };
#elif defined(GAME_TOMODACHI)
#ifndef NATIVE_APPLICATION_ID
#define NATIVE_APPLICATION_ID 0x0100f2c0115b6000ULL
#endif
#define TOTK_APPLICATION_ID NATIVE_APPLICATION_ID
enum { M_FREE, M_SAVE, M_TEMP, M_CACHE };
#elif defined(GAME_WONDER)
#ifdef GAME_BOTW
#define TOTK_APPLICATION_ID 0x01007ef00011e000ULL   /* Breath of the Wild: its own save data is the one that exists */
#elif defined(GAME_WONDER)
#define TOTK_APPLICATION_ID 0x010015100b514000ULL   /* Super Mario Bros. Wonder */
#else
#define TOTK_APPLICATION_ID 0x0100f2c0115b6000ULL
#endif
enum { M_FREE, M_SAVE, M_TEMP, M_CACHE };
#else
#if defined(GAME_OT0) || defined(GAME_PLA)
#include "game_version.h"
#define TOTK_APPLICATION_ID GAME_TITLE_ID
enum { M_FREE, M_SAVE, M_TEMP, M_CACHE };
#elif defined(GAME_XC3)
#include "game_version.h"
#define TOTK_APPLICATION_ID GAME_TITLE_ID
enum { M_FREE, M_SAVE, M_TEMP, M_CACHE, M_AOC };   /* M_AOC: an add-on's extracted RomFS, read-only */
#elif defined(GAME_PSV)
#include "game_version.h"
#define PSV_APPLICATION_ID GAME_TITLE_ID
enum { M_FREE, M_SAVE, M_TEMP, M_CACHE };
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
#define TOTK_APPLICATION_ID GAME_TITLE_ID   /* game_version.h: the game's own save data is the one that exists */
enum { M_FREE, M_SAVE, M_TEMP, M_CACHE };
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
#if defined(GAME_MK8DX)
#define R_UNSUPPORTED 0x313802u   /* fs UnsupportedOperation: a write to read-only storage */
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
#define R_UNSUPPORTED 0x313802u   /* fs UnsupportedOperation: a write to read-only storage */
#endif
#endif
#endif
#endif
#include "game_version.h"
#define TOTK_APPLICATION_ID GAME_TITLE_ID
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
enum { M_FREE, M_SAVE, M_TEMP, M_CACHE };
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
enum { M_FREE, M_SAVE, M_TEMP, M_CACHE };
#else
#if defined(GAME_MK8DX)
enum { M_FREE, M_SAVE, M_TEMP, M_CACHE, M_AOC, M_SYSDATA };   /* M_AOC, M_SYSDATA: read-only folders */
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
enum { M_FREE, M_SAVE, M_TEMP, M_CACHE, M_AOC, M_SYSDATA };   /* M_AOC, M_SYSDATA: read-only folders */
#else
enum { M_FREE, M_SAVE, M_TEMP, M_CACHE };
#endif
#endif
#endif
#endif
#endif
#endif
enum { OPEN_READ = 1, OPEN_WRITE = 2, OPEN_APPEND = 4 };
#define FILE_BASE 0x200000000ULL
#define DIR_BASE 0x300000000ULL
#define NFILES 1024
#define NDIRS 256

typedef struct { int kind; char name[32]; char root[1024]; } Mount;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
typedef struct { int fd, mode, save; } File;   /* save: on a save-data mount (counts for runtime_fs_save_busy) */
typedef struct { DIR *dir; char path[1024]; int mode; } Dir;
#elif defined(GAME_ORI)
typedef struct { int fd, mode, save; } File;   /* save: on a save-data mount (counts for runtime_fs_save_busy) */
typedef struct DirectoryEntry DirectoryEntry;
typedef struct { DIR *dir; char path[1024]; int mode; DirectoryEntry *rom; int64_t nrom, pos; } Dir;   /* rom: a RomFS folder's children (runtime_romfs_list) */
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
typedef struct { int fd, mode, save; } File;   /* save: on a save-data mount (counts for runtime_fs_save_busy) */
/* A RomFS directory is a snapshot of its children taken at open (rom != NULL; dir stays NULL). */
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
typedef struct { int fd, mode, save; } File;   /* save: on a save-data mount (counts for runtime_fs_save_busy) */
/* A RomFS directory is a snapshot of its children taken at open (rom != NULL; dir stays NULL; from games/by3). */
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
typedef struct { int fd, mode, save; } File;   /* save: on a save-data mount (counts for runtime_fs_save_busy) */
#else
#if defined(GAME_ACNH)
typedef struct { int fd, mode, save, dlc; uint64_t base, size; } File;   /* DLC files are bounded read-only image slices. */
#else
typedef struct { int fd, mode, save; } File;   /* save: on a save-data mount (counts for runtime_fs_save_busy) */
#endif
#endif
/* A RomFS directory is a snapshot of its children taken at open (rom != NULL; dir stays NULL). */
#endif
struct RomEntry; typedef struct { DIR *dir; char path[1024]; int mode; struct RomEntry *rom; int64_t nrom, pos; } Dir;
#endif
static Mount mounts[16];
static File files[NFILES];
/* Whether each file slot is open, and what each file and directory slot last held (handle_close.h): a host file can
   have descriptor 0, so a free file slot is not "fd 0". */
static HandleNote file_notes[NFILES], dir_notes[NDIRS];
static Dir dirs[NDIRS];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
static char profile[1024], save_root[1024];
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_XC3)
static char profile[1024], save_root[1024];
#elif defined(GAME_TMNT)
__attribute__((weak)) void runtime_cloud_save_start(const char *s, const char *p) { (void)s; (void)p; }
__attribute__((weak)) void runtime_cloud_save_changed(void) {}
__attribute__((weak)) void runtime_cloud_save_quit(void) {}
static char profile[1024], save_root[1024];
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
static char profile[1024], save_root[1024];
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
static char profile[1024], save_root[1024];
#else
#if defined(GAME_MK8DX)
static char profile[1024], save_root[1024], device_root[1024];
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
static char profile[1024], save_root[1024], device_root[1024];
#else
static char profile[1024], save_root[1024];
#endif
#endif
#endif
#endif
#endif
#endif
static pthread_once_t once = PTHREAD_ONCE_INIT;

static void need(int c, const char *m) { if (!c) runtime_fail(m); }

#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
/* cloud_save.m (the game binary); standalone tests that link this file alone keep their saves local. */
__attribute__((weak)) void runtime_cloud_save_start(const char *save_dir, const char *profile_dir) { (void)save_dir; (void)profile_dir; }
__attribute__((weak)) void runtime_cloud_save_changed(void) {}
__attribute__((weak)) void runtime_cloud_save_quit(void) {}

#endif
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
/* Save in progress: a save-data file open for writing, or save data changed in the last 3 s and not committed yet (TOTK
   writes a slot's files back to back and then commits; between the files nothing is open for a moment). */
#else
#if defined(GAME_PSV)
/* Save in progress: a save-data file open for writing, or save data changed in the last 3 s and not committed yet (the earlier port
   writes a slot's files back to back and then commits; between the files nothing is open for a moment). */
#else
/* Save in progress: a save-data file open for writing, or save data changed in the last 3 s and not committed yet (TOTK
   writes a slot's files back to back and then commits; between the files nothing is open for a moment). */
#endif
#endif
static _Atomic int save_writers, save_dirty;
static _Atomic uint64_t save_changed_ns;
static void save_touched(void) { atomic_store(&save_changed_ns, runtime_now_ns()); atomic_store(&save_dirty, 1); }
int runtime_fs_save_busy(void) {
    if (atomic_load(&save_writers) > 0) return 1;
    return atomic_load(&save_dirty) && runtime_now_ns() - atomic_load(&save_changed_ns) < 3000000000ull;
}
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
/* cloud_save.m (the game binaries); the probes that link this file alone keep their saves local. */
__attribute__((weak)) void runtime_cloud_save_start(const char *save_dir, const char *profile_dir) { (void)save_dir; (void)profile_dir; }
__attribute__((weak)) void runtime_cloud_save_changed(void) {}
__attribute__((weak)) void runtime_cloud_save_quit(void) {}
#endif
#endif
#endif
#endif
static void make_dir(const char *p) { if (mkdir(p, 0700) && errno != EEXIST) runtime_fail("create profile storage directory"); }
static int remove_tree(const char *path) {
    DIR *d = opendir(path); if (!d) return errno == ENOENT ? 0 : -1;
    struct dirent *e; int ok = 0; char child[2048];
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(child, sizeof child, "%s/%s", path, e->d_name);
        ok |= e->d_type == DT_DIR ? remove_tree(child) : unlink(child);
    }
    closedir(d);
    return ok | rmdir(path);
}
static void init(void) {
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
    const char *dir = getenv("TOTK_PROFILE_DIR"); if (!dir) dir = "user-data";
#else
#if defined(GAME_PSV)
    const char *dir = getenv("PSV_PROFILE_DIR"); if (!dir) dir = "user-data";
#else
    const char *dir = getenv("TOTK_PROFILE_DIR"); if (!dir) dir = "user-data";
#endif
#endif
    need(snprintf(profile, sizeof profile, "%s", dir) < (int)sizeof profile, "profile path");
    uint64_t uid[2]; runtime_account_uid(uid);
    char p[1100]; make_dir(profile);
    snprintf(p, sizeof p, "%s/save", profile); make_dir(p);
    need(snprintf(save_root, sizeof save_root, "%s/save/%016llx%016llx", profile, (unsigned long long)uid[1], (unsigned long long)uid[0]) < (int)sizeof save_root, "save path");
    make_dir(save_root);                                   /* launcher-style EnsureSaveData */
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
    runtime_cloud_save_start(save_root, profile);          /* the sync folder's copy, when it is newer, before the game reads a save */
#endif
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_XC3)
#elif defined(GAME_TMNT)
    runtime_cloud_save_start(save_root, profile);
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
#if defined(GAME_MK8DX)
    /* Device save data (MountDeviceSaveData) is a save of its own, beside the account's: Mario Kart 8 Deluxe mounts both
       (CommonSave and UserSave) and at boot deletes CommonSave:/userdata.dat, which in a shared folder was UserSave's own
       file (found in nxnative's notes on this game; games/mk8dx CHANGELOG). */
    need(snprintf(device_root, sizeof device_root, "%s/save/device", profile) < (int)sizeof device_root, "device save path");
    make_dir(device_root);
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    /* Device save data (MountDeviceSaveData) is a save of its own, beside the account's: Mario Kart 8 Deluxe mounts both
       (CommonSave and UserSave) and at boot deletes CommonSave:/userdata.dat, which in a shared folder was UserSave's own
       file (found in nxnative's notes on this game; games/mk8dx CHANGELOG). */
    need(snprintf(device_root, sizeof device_root, "%s/save/device", profile) < (int)sizeof device_root, "device save path");
    make_dir(device_root);
#endif
#endif
#endif
#endif
#endif
#endif
    snprintf(p, sizeof p, "%s/temp", profile); remove_tree(p); make_dir(p);
    snprintf(p, sizeof p, "%s/cache", profile); make_dir(p);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
    fprintf(stderr, "[totk] host save storage: %s\n", save_root);
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    fprintf(stderr, "[totk] host save storage: %s\n", save_root);
#elif defined(GAME_PSV)
    fprintf(stderr, "[psv] host save storage: %s\n", save_root);
#else
    fprintf(stderr, "[totk] host save storage: %s\n", save_root);
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
    runtime_cloud_save_start(save_root, profile);   /* the sync folder's copy, when it is newer, before the game reads a save */
#endif
#endif
#endif
#endif
}
static void ready(void) { pthread_once(&once, init); }

/* ---------- mounts and paths ---------- */
static unsigned mount_add(const char *name, int kind, const char *root) {
    if (!name || !*name || strlen(name) >= 32 || strchr(name, ':') || strchr(name, '/')) return R_INVALID_ARGUMENT;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
    char prefix[40]; snprintf(prefix, sizeof prefix, "%s:/", name);
#endif
#endif
#endif
#endif
    pthread_mutex_lock(&lock);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
    if (runtime_dlc_owns(prefix) || runtime_romfs_owns(prefix)) { pthread_mutex_unlock(&lock); return R_ALREADY_EXISTS; }
#endif
#endif
#endif
#endif
    int slot = -1;
    for (int i = 0; i < 16; i++) { if (mounts[i].kind && !strcmp(mounts[i].name, name)) { pthread_mutex_unlock(&lock); return R_ALREADY_EXISTS; } if (!mounts[i].kind && slot < 0) slot = i; }
    if (slot < 0) runtime_fail("fs mount table full");
    mounts[slot].kind = kind; strcpy(mounts[slot].name, name); snprintf(mounts[slot].root, sizeof mounts[slot].root, "%s", root);
    pthread_mutex_unlock(&lock);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
    fprintf(stderr, "[totk] fs mount %s: -> %s\n", name, root);
#else
#if defined(GAME_PSV)
    fprintf(stderr, "[psv] fs mount %s: -> %s\n", name, root);
#else
    fprintf(stderr, "[totk] fs mount %s: -> %s\n", name, root);
#endif
#endif
    return 0;
}
static int component_ok(const char *c, size_t n) { return n && !(n == 1 && c[0] == '.') && !(n == 2 && c[0] == '.' && c[1] == '.'); }
/* "name:/a/b" -> host path; 0 on success; *kind = the mount's kind (M_SAVE ...) when kind is given */
static unsigned host_path_kind(const char *path, char *out, size_t cap, int *kind) {
    if (!path) return R_INVALID_PATH;
    const char *colon = strchr(path, ':');
    if (!colon || colon[1] != '/') return R_INVALID_PATH;
    size_t n = (size_t)(colon - path);
    pthread_mutex_lock(&lock);
    const Mount *m = NULL;
    for (int i = 0; i < 16; i++) if (mounts[i].kind && strlen(mounts[i].name) == n && !strncmp(mounts[i].name, path, n)) m = &mounts[i];
    char root[1024]; if (m) strcpy(root, m->root);
    int k = m ? m->kind : M_FREE;
    pthread_mutex_unlock(&lock);
    if (!m) return R_PATH_NOT_FOUND;
    if (kind) *kind = k;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
    const char *rest = colon + 1;
    for (const char *q = rest + 1; *q;) { const char *e = strchr(q, '/'); size_t len = e ? (size_t)(e - q) : strlen(q); if (!e && !len) break; if (!component_ok(q, len) || memchr(q, '\\', len)) return R_INVALID_PATH; q = e ? e + 1 : q + len; }
    if (snprintf(out, cap, "%s%s", root, rest) >= (int)cap) return R_INVALID_PATH;
    size_t L = strlen(out); while (L > strlen(root) && out[L - 1] == '/') out[--L] = 0;
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    const char *rest = colon + 1;
    for (const char *q = rest + 1; *q;) { const char *e = strchr(q, '/'); size_t len = e ? (size_t)(e - q) : strlen(q); if (!e && !len) break; if (!component_ok(q, len) || memchr(q, '\\', len)) return R_INVALID_PATH; q = e ? e + 1 : q + len; }
    if (snprintf(out, cap, "%s%s", root, rest) >= (int)cap) return R_INVALID_PATH;
    size_t L = strlen(out); while (L > strlen(root) && out[L - 1] == '/') out[--L] = 0;
#else
#if defined(GAME_DREAD)
    /* Repeated separators collapse, as Horizon's fs normalizes them (Metroid Dread opens savedata://userdata/); "." and ".."
       stay invalid here, since this becomes a host path. */
    size_t L = (size_t)snprintf(out, cap, "%s", root); if (L >= cap) return R_INVALID_PATH;
    for (const char *q = colon + 1; *q;) {
        while (*q == '/') q++;
        if (!*q) break;
        const char *e = strchr(q, '/'); size_t len = e ? (size_t)(e - q) : strlen(q);
        if (!component_ok(q, len) || memchr(q, '\\', len)) return R_INVALID_PATH;
        if (L + 1 + len >= cap) return R_INVALID_PATH;
        out[L++] = '/'; memcpy(out + L, q, len); L += len; out[L] = 0;
        q += len;
    }
#else
    const char *rest = colon + 1;
    for (const char *q = rest + 1; *q;) { const char *e = strchr(q, '/'); size_t len = e ? (size_t)(e - q) : strlen(q); if (!e && !len) break; if (!component_ok(q, len) || memchr(q, '\\', len)) return R_INVALID_PATH; q = e ? e + 1 : q + len; }
    if (snprintf(out, cap, "%s%s", root, rest) >= (int)cap) return R_INVALID_PATH;
    size_t L = strlen(out); while (L > strlen(root) && out[L - 1] == '/') out[--L] = 0;
#endif
#endif
#endif
    return 0;
}
static unsigned host_path(const char *path, char *out, size_t cap) { return host_path_kind(path, out, cap, NULL); }
/* A change to save data through a path (create, delete, rename, directories): marks the save as in progress. */
static unsigned save_change_path(const char *path, char *out, size_t cap) {
    int kind = M_FREE; unsigned r = host_path_kind(path, out, cap, &kind);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
#elif defined(GAME_XC3)
    if (!r && kind == M_AOC) return R_INVALID_ARGUMENT;   /* add-on content is read-only */
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
#if defined(GAME_MK8DX)
    if (!r && (kind == M_AOC || kind == M_SYSDATA)) return R_UNSUPPORTED;
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    if (!r && (kind == M_AOC || kind == M_SYSDATA)) return R_UNSUPPORTED;
#endif
#endif
#endif
#endif
#endif
#endif
    if (!r && kind == M_SAVE) save_touched();
    return r;
}
static unsigned errno_result(void) { return errno == ENOENT || errno == ENOTDIR ? R_PATH_NOT_FOUND : errno == EEXIST ? R_ALREADY_EXISTS : errno == ENOTEMPTY ? R_NOT_EMPTY : R_INVALID_ARGUMENT; }

/* ---------- storage mounts ---------- */
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
#if defined(GAME_MK8DX)
#else
#if defined(GAME_W3)
static void enable_file_data_cache(void *buffer, uint64_t size) { (void)buffer; (void)size; }
static void disable_file_data_cache(void) {}
#endif
#endif
#endif
#endif
#endif
#endif
static unsigned mount_save(const char *name, const uint64_t *uid) {
    ready(); uint64_t me[2]; runtime_account_uid(me);
    if (!uid || uid[0] != me[0] || uid[1] != me[1]) return R_TARGET_NOT_FOUND;
    return mount_add(name, M_SAVE, save_root);
}
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_PLA)
static unsigned char *fs_context_block;
static void *fs_context_get(void) {
    if (!fs_context_block) fs_context_block = calloc(1, 0x400);
    return fs_context_block;
}
static unsigned fs_context_set(const void *c) { (void)c; return 0; }
static unsigned fs_set_allocator(void *(*alloc)(size_t), void (*free_fn)(void *, size_t), unsigned long extra) {
    (void)alloc; (void)free_fn; (void)extra; return 0;
}
static unsigned save_exists_uid(const uint64_t *uid) {
    ready(); uint64_t me[2]; runtime_account_uid(me);
    return uid && uid[0] == me[0] && uid[1] == me[1];
}
#endif
#endif
static unsigned char save_exists(uint64_t application, const uint64_t *uid) {
    ready(); uint64_t me[2]; runtime_account_uid(me);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
    return application == TOTK_APPLICATION_ID && uid && uid[0] == me[0] && uid[1] == me[1];
}
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT)
    return application == TOTK_APPLICATION_ID && uid && uid[0] == me[0] && uid[1] == me[1];
}
#elif defined(GAME_XC3)
    return application == TOTK_APPLICATION_ID && uid && uid[0] == me[0] && uid[1] == me[1];
}
/* IsSaveDataExisting(uid) and IsSaveDataExisting(bool *, uid) (Xenoblade Chronicles 3, before it mounts its save):
   this title's own save data, which exists for the local account once storage is ready (see ensure_save). */
static unsigned char own_save_exists(const uint64_t *uid) { return save_exists(TOTK_APPLICATION_ID, uid); }
static unsigned own_save_exists_out(unsigned char *exists, const uint64_t *uid) { *exists = save_exists(TOTK_APPLICATION_ID, uid); return 0; }
#elif defined(GAME_PSV)
    return application == PSV_APPLICATION_ID && uid && uid[0] == me[0] && uid[1] == me[1];
}
/* IsSaveDataExisting(uid) and IsSaveDataExisting(bool *, uid) (Xenoblade Chronicles 3, before it mounts its save):
   this title's own save data, which exists for the local account once storage is ready (see ensure_save). */
static unsigned char own_save_exists(const uint64_t *uid) { return save_exists(PSV_APPLICATION_ID, uid); }
static unsigned own_save_exists_out(unsigned char *exists, const uint64_t *uid) { *exists = save_exists(PSV_APPLICATION_ID, uid); return 0; }
#else
    return application == TOTK_APPLICATION_ID && uid && uid[0] == me[0] && uid[1] == me[1];
#if defined(GAME_XCX)
}
/* The current-title overloads have different ABIs from the explicit app-id
   overload. Query the same real local profile, rather than entering SDK NAND IPC. */
static unsigned char current_save_exists(const uint64_t *uid){return save_exists(TOTK_APPLICATION_ID,uid);}
static unsigned current_save_exists_result(unsigned char *out,const uint64_t *uid){
 if(!out||!uid)return R_INVALID_ARGUMENT;
 *out=current_save_exists(uid);return 0;
#endif
}
#endif
#endif
/* Other titles' save data (e.g. data-link bonuses) is not present on this host. */
static unsigned mount_save_ro(const char *name, uint64_t application, const uint64_t *uid) {
    if (!save_exists(application, uid)) return R_TARGET_NOT_FOUND;
    return mount_add(name, M_SAVE, save_root);
}
#if defined(GAME_MVDK) || defined(GAME_WONDER)
static unsigned char own_save_exists(const uint64_t *uid) { return save_exists(TOTK_APPLICATION_ID, uid); }
/* The local user's save storage always exists (ready() creates it); nobody else has one here. */
static unsigned ensure_save(const uint64_t *uid) { return own_save_exists(uid) ? 0 : R_TARGET_NOT_FOUND; }
#endif
static unsigned mount_temp(const char *name) { ready(); char p[1100]; snprintf(p, sizeof p, "%s/temp", profile); return mount_add(name, M_TEMP, p); }
static void cache_dir(int index, char *out, size_t cap) { snprintf(out, cap, "%s/cache/%d", profile, index); }
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_XC3)
static void cache_size_path(int index, char *out, size_t cap) { snprintf(out, cap, "%s/cache/%d.size", profile, index); }
#endif
#endif
static unsigned create_cache(int index, int64_t size, int64_t journal) {
    ready(); if (index < 0 || size < 0 || journal < 0) return R_INVALID_ARGUMENT;
    char p[1100]; cache_dir(index, p, sizeof p);
    if (mkdir(p, 0700)) return errno == EEXIST ? R_ALREADY_EXISTS : errno_result();
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_XC3)
    cache_size_path(index, p, sizeof p); FILE *f = fopen(p, "w");
    need(f && fprintf(f, "%lld %lld\n", (long long)size, (long long)journal) > 0 && fclose(f) == 0, "record cache storage size");
#endif
#endif
    return 0;
}
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
static unsigned delete_cache(int index) { ready(); char p[1100]; cache_dir(index, p, sizeof p); return remove_tree(p) ? R_TARGET_NOT_FOUND : 0; }
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_XC3)
static unsigned delete_cache(int index) {
    ready(); char p[1100]; cache_dir(index, p, sizeof p); if (remove_tree(p)) return R_TARGET_NOT_FOUND;
    cache_size_path(index, p, sizeof p); unlink(p); return 0;
}
static unsigned cache_size(int64_t *size, int64_t *journal, int index) {
    ready(); if (!size || !journal || index < 0) return R_INVALID_ARGUMENT;
    char p[1100]; cache_size_path(index, p, sizeof p); FILE *f = fopen(p, "r"); long long a = 0, b = 0;
    if (!f) return R_TARGET_NOT_FOUND;
    int ok = fscanf(f, "%lld %lld", &a, &b) == 2; fclose(f);
    if (!ok) runtime_fail("cache storage size record unreadable");
    *size = a; *journal = b; return 0;
}
#else
static unsigned delete_cache(int index) { ready(); char p[1100]; cache_dir(index, p, sizeof p); return remove_tree(p) ? R_TARGET_NOT_FOUND : 0; }
#endif
#endif
static unsigned mount_cache(const char *name, int index) {
    ready(); char p[1100]; cache_dir(index, p, sizeof p); struct stat st;
    if (stat(p, &st) || !S_ISDIR(st.st_mode)) return R_TARGET_NOT_FOUND;
    return mount_add(name, M_CACHE, p);
}
typedef struct { int32_t index; uint8_t reserved[0x1c]; } CacheStorageInfo;
typedef struct { int list[64]; int count, next; } CacheList;
static unsigned open_cache_list(uint64_t *out) {
    ready(); if (!out) return R_INVALID_ARGUMENT;
    CacheList *l = calloc(1, sizeof *l); need(l != NULL, "cache list allocation");
    char p[1100]; snprintf(p, sizeof p, "%s/cache", profile); DIR *d = opendir(p); struct dirent *e;
    while (d && (e = readdir(d)) && l->count < 64) { char *end; long v = strtol(e->d_name, &end, 10); if (*e->d_name && !*end && v >= 0) l->list[l->count++] = (int)v; }
    if (d) closedir(d);
    *out = (uint64_t)(uintptr_t)l; return 0;
}
static unsigned read_cache_list(int *count, CacheStorageInfo *out, uint64_t h, int max) {
    CacheList *l = (CacheList *)(uintptr_t)h; if (!l || !count || max < 0 || (!out && max)) return R_INVALID_ARGUMENT;
    int n = 0; while (n < max && l->next < l->count) { memset(&out[n], 0, sizeof *out); out[n++].index = l->list[l->next++]; }
    *count = n; return 0;
}
static void close_cache_list(uint64_t h) { free((void *)(uintptr_t)h); }
#if defined(GAME_LM3) || defined(GAME_ORI)
/* SDK 7.3.2 forms: the application is implicit, and the host's file calls need no guest allocator. */
static unsigned char save_exists_own(const uint64_t *uid) { return save_exists(TOTK_APPLICATION_ID, uid); }
static unsigned ensure_save(const uint64_t *uid) { return save_exists_own(uid) ? 0 : R_TARGET_NOT_FOUND; }
static void set_allocator(void *allocate, void *release) { (void)allocate; (void)release; }
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
static unsigned char is_mounted(const char *name) {
    if (!name || !*name) return 0;
    if (runtime_romfs_mounted(name)) return 1;
    pthread_mutex_lock(&lock);
    int found = 0;
    for (int i = 0; i < 16; i++) if (mounts[i].kind && !strcmp(mounts[i].name, name)) { found = 1; break; }
    pthread_mutex_unlock(&lock);
    return (unsigned char)found;
}
#endif
#endif
static void unmount(const char *name) {
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
    if (runtime_dlc_unmount(name)) return;
#endif
#endif
#endif
#endif
    pthread_mutex_lock(&lock);
    for (int i = 0; i < 16; i++) if (mounts[i].kind && !strcmp(mounts[i].name, name)) { mounts[i].kind = M_FREE; pthread_mutex_unlock(&lock); return; }
    pthread_mutex_unlock(&lock);
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    BOTW_AOC_UNMOUNT(name) if (!runtime_romfs_owns(name)) runtime_fail("unmount of unknown fs mount");
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI)
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
    if (!runtime_romfs_unmount(name)) runtime_fail("unmount of unknown fs mount");
#else
    if (!runtime_romfs_owns(name)) runtime_fail("unmount of unknown fs mount");
#endif
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
    if (!runtime_romfs_owns(name)) runtime_fail("unmount of unknown fs mount");
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    BOTW_AOC_UNMOUNT(name) if (!runtime_romfs_owns(name)) runtime_fail("unmount of unknown fs mount");
#else
#if defined(GAME_ALC) || defined(GAME_EOW) || defined(GAME_XCX)
    if (!runtime_romfs_owns(name)) runtime_fail("unmount of unknown fs mount");
#elif defined(GAME_DREAD)
    if (!runtime_romfs_unmount(name)) { fprintf(stderr, "[totk] Unmount(%s): not mounted\n", name ? name : "(null)"); runtime_fail("unmount of unknown fs mount"); }
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
    if (!runtime_romfs_owns(name)) runtime_fail("unmount of unknown fs mount");
#else
#if defined(GAME_MK8DX)
    if (!runtime_romfs_owns(name)) runtime_fail("unmount of unknown fs mount");
#else
#if defined(GAME_P5R) || defined(GAME_W3)
    /* The RomFS stays readable after Unmount and a later MountRom with its name is accepted (Persona 5 Royal mounts app0
       for its app_config files, unmounts it and mounts it again for the game). */
    char rom[40]; snprintf(rom, sizeof rom, "%s:", name ? name : "");
    if (!name || !runtime_romfs_owns(rom)) runtime_fail("unmount of unknown fs mount");
#else
#if defined(GAME_JAMBOREE)
    if (!runtime_romfs_unmount(name)) runtime_fail("unmount of unknown fs mount");
#else
    if (!runtime_romfs_owns(name)) runtime_fail("unmount of unknown fs mount");
#endif
#endif
#endif
#endif
#endif
#endif
}
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
/* EnsureSaveData(uid) (Bayonetta 3): the profile's save folder is made when storage starts; only the local account owns one. */
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
/* EnsureSaveData(uid) (as games/by3; Super Mario Odyssey 1.4.1 calls it after GetLastOpenedUser): the profile's save
   folder is made when storage starts; only the local account owns one. */
#else
#if defined(GAME_ALC)
/* EnsureSaveData(uid) (Astral Chain): the profile's save folder is made when storage starts; only the local account owns one. */
#else
/* EnsureSaveData(uid) (Bayonetta 3): the profile's save folder is made when storage starts; only the local account owns one. */
#endif
#endif
static unsigned ensure_save(const uint64_t *uid) {
    ready(); uint64_t me[2]; runtime_account_uid(me);
    if (!uid || uid[0] != me[0] || uid[1] != me[1]) runtime_fail("EnsureSaveData for an unknown account");
    return 0;
#endif
}
static unsigned commit(const char *name) {
    pthread_mutex_lock(&lock); int found = 0, save = 0;
    for (int i = 0; i < 16; i++) if (mounts[i].kind && !strcmp(mounts[i].name, name)) { found = 1; save = mounts[i].kind == M_SAVE; }
    pthread_mutex_unlock(&lock);
    if (!found) return R_PATH_NOT_FOUND;
    for (int i = 0; i < NFILES; i++) { pthread_mutex_lock(&lock); int fd = file_notes[i].open ? files[i].fd : -1; pthread_mutex_unlock(&lock); if (fd >= 0) fcntl(fd, F_FULLFSYNC); }
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
    if (save && !(getenv("TOTK_PROBE_NEGATIVE") && atoi(getenv("TOTK_PROBE_NEGATIVE")) == 23)) atomic_store(&save_dirty, 0);   /* 23: probe-save's negative control */
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
    if (save) runtime_cloud_save_changed();                /* a complete save: copied to the sync folder shortly */
#endif
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_XC3)
    if (save && !(getenv("TOTK_PROBE_NEGATIVE") && atoi(getenv("TOTK_PROBE_NEGATIVE")) == 23)) atomic_store(&save_dirty, 0);   /* 23: probe-save's negative control */
#elif defined(GAME_PSV)
    if (save && !(getenv("PSV_PROBE_NEGATIVE") && atoi(getenv("PSV_PROBE_NEGATIVE")) == 23)) atomic_store(&save_dirty, 0);   /* 23: probe-save's negative control */
#elif defined(GAME_TMNT)
    if (save && !(getenv("TOTK_PROBE_NEGATIVE") && atoi(getenv("TOTK_PROBE_NEGATIVE")) == 23)) atomic_store(&save_dirty, 0);   /* 23: probe-save's negative control */
    if (save) runtime_cloud_save_changed();
#else
    if (save && !(getenv("TOTK_PROBE_NEGATIVE") && atoi(getenv("TOTK_PROBE_NEGATIVE")) == 23)) atomic_store(&save_dirty, 0);   /* 23: probe-save's negative control */
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
    if (save) runtime_cloud_save_changed();   /* a complete save: copied to the sync folder shortly */
#endif
#endif
#endif
#endif
    return 0;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_PLA)
}

/* TOTK_AUTOLOAD: PLA keeps both of its save files directly in the save root (no per-slot directory, no caption.sav),
   so the auto-loader asks the host whether the profile already holds one instead of waiting for the game to read it. */
int runtime_fs_save_file_exists(const char *name) {
    if (!name || !*name || strchr(name, '/') || strchr(name, '\\')) return 0;
    ready();
    char p[1100];
    if (snprintf(p, sizeof p, "%s/%s", save_root, name) >= (int)sizeof p) return 0;
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode);
#endif
#endif
}

/* ---------- files ---------- */
static File *file_of(uint64_t h, int *fd, int *mode) {
    if (h < FILE_BASE || h >= FILE_BASE + NFILES) return NULL;
    pthread_mutex_lock(&lock); File *f = &files[h - FILE_BASE]; int v = file_notes[h - FILE_BASE].open; if (fd) *fd = f->fd; if (mode) *mode = f->mode; pthread_mutex_unlock(&lock);
    return v ? f : NULL;
}
void runtime_fs_log(const char *what, const char *path);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#elif defined(GAME_PLA)
static unsigned fs_read_count;
unsigned runtime_fs_read_count(void) { return fs_read_count; }
#else
#if defined(GAME_EOW)
/* TOTK_FS_LOG=2: also every read, size query and close of a RomFS file (which handle, where, how much, the result). */
static int fs_log_level(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_FS_LOG"); v = e ? atoi(e) : 0; } return v; }
static void fs_log_handle(const char *what, uint64_t h, int64_t a, uint64_t b, unsigned r) {
    if (fs_log_level() >= 2) fprintf(stderr, "[totk-fs] %s h=%#llx %lld %llu -> %#x\n", what, (unsigned long long)h, (long long)a, (unsigned long long)b, r);
}
#endif
#endif
#endif
static unsigned open_file(uint64_t *out, const char *path, int mode) {
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_PLA)
    if (mode & 1) fs_read_count++;
    /* PLA_AUDIO_FS_LOG=1 (diagnostic): does the game open its sound banks at all? A sound engine that never reads its
       bank files never starts, which is one way audio can be silent without any host error. */
    { const char *fl = getenv("PLA_AUDIO_FS_LOG");
      if (path && fl && (*fl == 'a' || strstr(path, "wwise") || strstr(path, "/sound/") || strstr(path, ".bnk") || strstr(path, ".pck"))) {
          /* The host function runs on the HLE thunk's stack; the thunk saved the guest's x29/x30 as its own frame
             record, so the guest call chain starts there (Apple's arm64 ABI keeps frame pointers). */
          uint64_t fp; __asm__ volatile("mov %0, x29" : "=r"(fp));   /* my frame; [0] = the HLE thunk's frame */
          uint64_t *thr = fp ? (uint64_t *)(uintptr_t)((uint64_t *)fp)[0] : NULL;
          uint64_t gf = thr ? thr[0] : 0, gl = thr ? thr[1] : 0;     /* the thunk saved the guest's x29 / x30 */
          const char *m = "?"; uint64_t off = 0;
          runtime_module_offset(gl, &m, &off);
          fprintf(stderr, "[audiofs] open %s mode %d <- %s+0x%llx -> %s\n", path, mode, m, (unsigned long long)off,
              runtime_romfs_owns(path) ? "romfs" : "host");
          if (getenv("PLA_AUDIO_CHAIN") && gf) runtime_trace_guest(gf, gl);
      } }
#endif
#endif
    if (path && !runtime_romfs_owns(path)) runtime_fs_log(mode & 2 ? "write" : "read", path);
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    if (runtime_romfs_owns(path)) return runtime_romfs_open(out, path, mode); BOTW_AOC_OPEN(out, path, mode)
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI)
    if (runtime_romfs_owns(path)) return runtime_romfs_open(out, path, mode);
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
    if (runtime_romfs_owns(path)) return runtime_romfs_open(out, path, mode);
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    if (runtime_romfs_owns(path)) return runtime_romfs_open(out, path, mode); BOTW_AOC_OPEN(out, path, mode)
#else
#if defined(GAME_EOW)
    if (runtime_romfs_owns(path)) { unsigned r = runtime_romfs_open(out, path, mode); fs_log_handle("open", r ? 0 : *out, mode, 0, r); return r; }
#else
    if (runtime_romfs_owns(path)) return runtime_romfs_open(out, path, mode);
#endif
#endif
#endif
    if (!out || !(mode & (OPEN_READ | OPEN_WRITE)) || (mode & ~7)) return R_INVALID_ARGUMENT;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
    char p[1100]; int kind = M_FREE; unsigned r = host_path_kind(path, p, sizeof p, &kind); if (r) return r;
    struct stat st; if (stat(p, &st)) return R_PATH_NOT_FOUND; if (!S_ISREG(st.st_mode)) return R_PATH_NOT_FOUND;
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
    char p[1100]; int kind = M_FREE; unsigned r = host_path_kind(path, p, sizeof p, &kind); if (r) return r;
    struct stat st; if (stat(p, &st)) return R_PATH_NOT_FOUND; if (!S_ISREG(st.st_mode)) return R_PATH_NOT_FOUND;
#elif defined(GAME_XC3)
    char p[1100]; int kind = M_FREE; unsigned r = host_path_kind(path, p, sizeof p, &kind); if (r) return r;
    struct stat st; if (stat(p, &st)) return R_PATH_NOT_FOUND; if (!S_ISREG(st.st_mode)) return R_PATH_NOT_FOUND;
    if (kind == M_AOC && (mode & OPEN_WRITE)) return R_INVALID_ARGUMENT;   /* add-on content is read-only */
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
    char p[1100]; int kind = M_FREE; unsigned r = host_path_kind(path, p, sizeof p, &kind); if (r) return r;
    struct stat st; if (stat(p, &st)) return R_PATH_NOT_FOUND; if (!S_ISREG(st.st_mode)) return R_PATH_NOT_FOUND;
#else
#if defined(GAME_ACNH)
    int dlc = runtime_dlc_owns(path), fd, kind = M_FREE; uint64_t base = 0, size = 0;
    char p[1100]; unsigned r;
    if (dlc) {
        r = runtime_dlc_open(&fd, &base, &size, path, mode); if (r) return r;
    } else {
        r = host_path_kind(path, p, sizeof p, &kind); if (r) return r;
        struct stat st; if (stat(p, &st)) return R_PATH_NOT_FOUND; if (!S_ISREG(st.st_mode)) return R_PATH_NOT_FOUND;
        fd = open(p, (mode & OPEN_WRITE ? (mode & OPEN_READ ? O_RDWR : O_WRONLY) : O_RDONLY) | O_NOFOLLOW);
        if (fd < 0) return errno_result();
    }
#elif defined(GAME_KIRBY)
    char p[1100]; int kind = M_FREE; unsigned r = host_path_kind(path, p, sizeof p, &kind); if (r) return r;
    struct stat st; if (stat(p, &st)) return R_PATH_NOT_FOUND; if (!S_ISREG(st.st_mode)) return R_PATH_NOT_FOUND;
#else
    char p[1100]; int kind = M_FREE; unsigned r = host_path_kind(path, p, sizeof p, &kind); if (r) return r;
#if defined(GAME_MK8DX)
    if ((kind == M_AOC || kind == M_SYSDATA) && (mode & OPEN_WRITE)) return R_UNSUPPORTED;
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    if ((kind == M_AOC || kind == M_SYSDATA) && (mode & OPEN_WRITE)) return R_UNSUPPORTED;
#endif
#endif
    struct stat st; if (stat(p, &st)) return R_PATH_NOT_FOUND; if (!S_ISREG(st.st_mode)) return R_PATH_NOT_FOUND;
#endif
#endif
#endif
#endif
    int save_writer = kind == M_SAVE && (mode & OPEN_WRITE);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
    int fd = open(p, (mode & OPEN_WRITE ? (mode & OPEN_READ ? O_RDWR : O_WRONLY) : O_RDONLY) | O_NOFOLLOW);
    if (fd < 0) return errno_result();
    runtime_autoload_save_file_opened(path);   /* TOTK_AUTOLOAD: a slot's caption.sav starts the presses, its progress.sav ends them */
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    int fd = open(p, (mode & OPEN_WRITE ? (mode & OPEN_READ ? O_RDWR : O_WRONLY) : O_RDONLY) | O_NOFOLLOW);
    if (fd < 0) return errno_result();
    runtime_autoload_save_file_opened(path);   /* TOTK_AUTOLOAD: a slot's caption.sav starts the presses, its progress.sav ends them */
#elif defined(GAME_PSV)
    int fd = open(p, (mode & OPEN_WRITE ? (mode & OPEN_READ ? O_RDWR : O_WRONLY) : O_RDONLY) | O_NOFOLLOW);
    if (fd < 0) return errno_result();
    runtime_autoload_save_file_opened(path);   /* PSV_AUTOLOAD: a slot's caption.sav starts the presses, its progress.sav ends them */
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
    int fd = open(p, (mode & OPEN_WRITE ? (mode & OPEN_READ ? O_RDWR : O_WRONLY) : O_RDONLY) | O_NOFOLLOW);
    if (fd < 0) return errno_result();
#else
#if defined(GAME_ACNH)
#else
    int fd = open(p, (mode & OPEN_WRITE ? (mode & OPEN_READ ? O_RDWR : O_WRONLY) : O_RDONLY) | O_NOFOLLOW);
    if (fd < 0) return errno_result();
#endif
#endif
    runtime_autoload_save_file_opened(path);   /* TOTK_AUTOLOAD: a slot's caption.sav starts the presses, its progress.sav ends them */
#endif
#endif
    pthread_mutex_lock(&lock);
    for (int i = 0; i < NFILES; i++) if (!file_notes[i].open) {
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
        files[i] = (File){fd, mode, save_writer}; handle_note_open(&file_notes[i], path); *out = FILE_BASE + (uint64_t)i; pthread_mutex_unlock(&lock);
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
        files[i] = (File){fd, mode, save_writer}; handle_note_open(&file_notes[i], path); *out = FILE_BASE + (uint64_t)i; pthread_mutex_unlock(&lock);
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
        files[i] = (File){fd, mode, save_writer}; handle_note_open(&file_notes[i], path); *out = FILE_BASE + (uint64_t)i; pthread_mutex_unlock(&lock);
#else
#if defined(GAME_ACNH)
        files[i] = (File){fd, mode, save_writer, dlc, base, size}; handle_note_open(&file_notes[i], path); *out = FILE_BASE + (uint64_t)i; pthread_mutex_unlock(&lock);
#else
        files[i] = (File){fd, mode, save_writer}; handle_note_open(&file_notes[i], path); *out = FILE_BASE + (uint64_t)i; pthread_mutex_unlock(&lock);
#endif
#endif
#endif
#endif
        if (save_writer) { atomic_fetch_add(&save_writers, 1); save_touched(); }
        return 0;
    }
    pthread_mutex_unlock(&lock); runtime_fail("host file handle table full");
}
static unsigned read_file(uint64_t *out, uint64_t h, int64_t offset, void *buffer, uint64_t size) {
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    if (runtime_romfs_handle(h)) return runtime_romfs_read(out, h, offset, buffer, size); BOTW_AOC_READ(out, h, offset, buffer, size)
    int fd, mode; if (!out || offset < 0 || (!buffer && size) || !file_of(h, &fd, &mode)) return R_INVALID_ARGUMENT;
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI)
    if (runtime_romfs_handle(h)) return runtime_romfs_read(out, h, offset, buffer, size);
    int fd, mode; if (!out || offset < 0 || (!buffer && size) || !file_of(h, &fd, &mode)) return R_INVALID_ARGUMENT;
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
    if (runtime_romfs_handle(h)) return runtime_romfs_read(out, h, offset, buffer, size);
    int fd, mode; if (!out || offset < 0 || (!buffer && size) || !file_of(h, &fd, &mode)) return R_INVALID_ARGUMENT;
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    if (runtime_romfs_handle(h)) return runtime_romfs_read(out, h, offset, buffer, size); BOTW_AOC_READ(out, h, offset, buffer, size)
    int fd, mode; if (!out || offset < 0 || (!buffer && size) || !file_of(h, &fd, &mode)) return R_INVALID_ARGUMENT;
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_XCX)
    if (runtime_romfs_handle(h)) return runtime_romfs_read(out, h, offset, buffer, size);
    int fd, mode; if (!out || offset < 0 || (!buffer && size) || !file_of(h, &fd, &mode)) return R_INVALID_ARGUMENT;
#elif defined(GAME_EOW)
    if (runtime_romfs_handle(h)) { unsigned r = runtime_romfs_read(out, h, offset, buffer, size); fs_log_handle("read", h, offset, size, r); return r; }
    int fd, mode; if (!out || offset < 0 || (!buffer && size) || !file_of(h, &fd, &mode)) return R_INVALID_ARGUMENT;
#else
    if (runtime_romfs_handle(h)) return runtime_romfs_read(out, h, offset, buffer, size);
#if defined(GAME_ACNH)
    int fd, mode; File *file;
    if (!out || offset < 0 || (!buffer && size) || !(file = file_of(h, &fd, &mode))) return R_INVALID_ARGUMENT;
#else
    int fd, mode; if (!out || offset < 0 || (!buffer && size) || !file_of(h, &fd, &mode)) return R_INVALID_ARGUMENT;
#endif
#endif
#endif
#endif
    if (!(mode & OPEN_READ)) return R_OPEN_MODE;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
    uint64_t base = 0;
    if (file->dlc) {
        if ((uint64_t)offset > file->size) return R_INVALID_ARGUMENT;
        if (size > file->size - (uint64_t)offset) size = file->size - (uint64_t)offset;
        base = file->base;
    }
#endif
#endif
#endif
#endif
    dm_guest_write_prepare(buffer, (size_t)size);
    uint64_t done = 0;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
    while (done < size) { ssize_t n = pread(fd, (uint8_t *)buffer + done, (size_t)(size - done), offset + (off_t)done); if (n < 0) runtime_fail("host save read failure"); if (!n) break; done += (uint64_t)n; }
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    while (done < size) { ssize_t n = pread(fd, (uint8_t *)buffer + done, (size_t)(size - done), offset + (off_t)done); if (n < 0) runtime_fail("host save read failure"); if (!n) break; done += (uint64_t)n; }
#elif defined(GAME_PSV)
    while (done < size) {
        ssize_t n = pread(fd, (uint8_t *)buffer + done, (size_t)(size - done), offset + (off_t)done);
        if (n < 0 && errno == EINTR) continue;
        /* EFAULT: a page of the guest buffer was write-protected again by the GPU layer's dirty tracker (see romfs.c):
           read into host memory and copy, so the copy's faults take the tracker's normal path. */
        if (n < 0 && errno == EFAULT) { size_t k = (size_t)(size - done); uint8_t *tmp = malloc(k); if (!tmp) runtime_fail("save read bounce buffer");
            n = pread(fd, tmp, k, offset + (off_t)done); if (n > 0) memcpy((uint8_t *)buffer + done, tmp, (size_t)n); free(tmp); }
        if (n < 0) runtime_fail("host save read failure"); if (!n) break; done += (uint64_t)n;
    }
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
    while (done < size) { ssize_t n = pread(fd, (uint8_t *)buffer + done, (size_t)(size - done), offset + (off_t)done); if (n < 0) runtime_fail("host save read failure"); if (!n) break; done += (uint64_t)n; }
#else
#if defined(GAME_ACNH)
    while (done < size) { ssize_t n = pread(fd, (uint8_t *)buffer + done, (size_t)(size - done), (off_t)(base + (uint64_t)offset + done)); if (n < 0) runtime_fail("host file read failure"); if (!n) break; done += (uint64_t)n; }
#else
    while (done < size) { ssize_t n = pread(fd, (uint8_t *)buffer + done, (size_t)(size - done), offset + (off_t)done); if (n < 0) runtime_fail("host save read failure"); if (!n) break; done += (uint64_t)n; }
#endif
#endif
#endif
#endif
    *out = done; return 0;
}
static unsigned read_options(uint64_t *out, uint64_t h, int64_t off, void *buf, uint64_t size, const void *options) { (void)options; return read_file(out, h, off, buf, size); }
static unsigned read_exact(uint64_t h, int64_t off, void *buf, uint64_t size) { uint64_t n = 0; unsigned r = read_file(&n, h, off, buf, size); return r ? r : n == size ? 0 : R_INVALID_ARGUMENT; }
static unsigned write_file(uint64_t h, int64_t offset, const void *buffer, uint64_t size, const int32_t *option) {
    int fd, mode; File *f = offset < 0 || (!buffer && size) ? NULL : file_of(h, &fd, &mode); if (!f) return R_INVALID_ARGUMENT;
    if (!(mode & OPEN_WRITE)) return R_OPEN_MODE;
    struct stat st; if (fstat(fd, &st)) runtime_fail("host save stat");
    if ((uint64_t)offset + size > (uint64_t)st.st_size && !(mode & OPEN_APPEND)) return R_APPEND_REQUIRED;
    uint64_t done = 0;
    if (f->save) {
        save_touched();
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
        static int delay_ms = -1; if (delay_ms < 0) { const char *e = getenv("TOTK_SAVE_WRITE_DELAY_MS"); delay_ms = e ? atoi(e) : 0; }
#else
#if defined(GAME_PSV)
        static int delay_ms = -1; if (delay_ms < 0) { const char *e = getenv("PSV_SAVE_WRITE_DELAY_MS"); delay_ms = e ? atoi(e) : 0; }
#else
        static int delay_ms = -1; if (delay_ms < 0) { const char *e = getenv("TOTK_SAVE_WRITE_DELAY_MS"); delay_ms = e ? atoi(e) : 0; }
#endif
#endif
        if (delay_ms > 0) usleep((useconds_t)delay_ms * 1000);   /* tests only: slow saves down so a window close lands in the middle of one */
    }
    while (done < size) { ssize_t n = pwrite(fd, (const uint8_t *)buffer + done, (size_t)(size - done), offset + (off_t)done); if (n <= 0) runtime_fail("host save write failure"); done += (uint64_t)n; }
    if (option && (*option & 1)) fcntl(fd, F_FULLFSYNC);
    return 0;
}
static unsigned file_size(int64_t *out, uint64_t h) {
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    if (runtime_romfs_handle(h)) return runtime_romfs_size(out, h); BOTW_AOC_SIZE(out, h)
    int fd; struct stat st; if (!out || !file_of(h, &fd, NULL) || fstat(fd, &st)) return R_INVALID_ARGUMENT;
    *out = st.st_size; return 0;
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI)
    if (runtime_romfs_handle(h)) return runtime_romfs_size(out, h);
    int fd; struct stat st; if (!out || !file_of(h, &fd, NULL) || fstat(fd, &st)) return R_INVALID_ARGUMENT;
    *out = st.st_size; return 0;
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
    if (runtime_romfs_handle(h)) return runtime_romfs_size(out, h);
    int fd; struct stat st; if (!out || !file_of(h, &fd, NULL) || fstat(fd, &st)) return R_INVALID_ARGUMENT;
    *out = st.st_size; return 0;
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    if (runtime_romfs_handle(h)) return runtime_romfs_size(out, h); BOTW_AOC_SIZE(out, h)
    int fd; struct stat st; if (!out || !file_of(h, &fd, NULL) || fstat(fd, &st)) return R_INVALID_ARGUMENT;
    *out = st.st_size; return 0;
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_XCX)
    if (runtime_romfs_handle(h)) return runtime_romfs_size(out, h);
    int fd; struct stat st; if (!out || !file_of(h, &fd, NULL) || fstat(fd, &st)) return R_INVALID_ARGUMENT;
    *out = st.st_size; return 0;
#elif defined(GAME_EOW)
    if (runtime_romfs_handle(h)) { unsigned r = runtime_romfs_size(out, h); fs_log_handle("size", h, out ? *out : -1, 0, r); return r; }
    int fd; struct stat st; if (!out || !file_of(h, &fd, NULL) || fstat(fd, &st)) return R_INVALID_ARGUMENT;
    *out = st.st_size; return 0;
#else
    if (runtime_romfs_handle(h)) return runtime_romfs_size(out, h);
#if defined(GAME_ACNH)
    int fd; struct stat st; File *file;
    if (!out || !(file = file_of(h, &fd, NULL)) || fstat(fd, &st)) return R_INVALID_ARGUMENT;
    *out = file->dlc ? (int64_t)file->size : st.st_size; return 0;
#else
    int fd; struct stat st; if (!out || !file_of(h, &fd, NULL) || fstat(fd, &st)) return R_INVALID_ARGUMENT;
    *out = st.st_size; return 0;
#endif
#endif
#endif
#endif
}
static unsigned set_file_size(uint64_t h, int64_t size) {
    int fd, mode; if (size < 0 || !file_of(h, &fd, &mode)) return R_INVALID_ARGUMENT;
    if (!(mode & OPEN_WRITE)) return R_OPEN_MODE;
    if (files[h - FILE_BASE].save) save_touched();
    return ftruncate(fd, size) ? errno_result() : 0;
}
static unsigned flush_file(uint64_t h) { int fd; if (!file_of(h, &fd, NULL)) return R_INVALID_ARGUMENT; fcntl(fd, F_FULLFSYNC); return 0; }
static void close_file(uint64_t h) {
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    if (runtime_romfs_handle(h)) { runtime_romfs_close(h); return; } BOTW_AOC_CLOSE(h)
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI)
    if (runtime_romfs_handle(h)) { runtime_romfs_close(h); return; }
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
    if (runtime_romfs_handle(h)) { runtime_romfs_close(h); return; }
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    if (runtime_romfs_handle(h)) { runtime_romfs_close(h); return; } BOTW_AOC_CLOSE(h)
#else
#if defined(GAME_EOW)
    if (runtime_romfs_handle(h)) { fs_log_handle("close", h, 0, 0, 0); runtime_romfs_close(h); return; }
#else
    if (runtime_romfs_handle(h)) { runtime_romfs_close(h); return; }
#endif
#endif
#endif
    if (h < FILE_BASE || h >= FILE_BASE + NFILES) handle_close_fail("close invalid file handle", h, NULL, 0);
    pthread_mutex_lock(&lock);   /* the check and the release under one lock (PR #2564) */
    HandleNote *note = &file_notes[h - FILE_BASE];
    if (!note->open) { HandleNote was = *note; pthread_mutex_unlock(&lock); handle_close_fail("close invalid file handle", h, was.held, was.closer); }
    int fd = files[h - FILE_BASE].fd, save = files[h - FILE_BASE].save;
    files[h - FILE_BASE].fd = -1; handle_note_close(note);
    pthread_mutex_unlock(&lock);
    close(fd);
    if (save) { save_touched(); atomic_fetch_sub(&save_writers, 1); }
}
static unsigned create_file(const char *path, int64_t size) {
    char p[1100]; unsigned r = save_change_path(path, p, sizeof p); if (r) return r; if (size < 0) return R_INVALID_ARGUMENT;
    int fd = open(p, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600); if (fd < 0) return errno_result();
    int bad = ftruncate(fd, size); close(fd); return bad ? errno_result() : 0;
}
static unsigned delete_file(const char *path) { char p[1100]; unsigned r = save_change_path(path, p, sizeof p); if (r) return r; return unlink(p) ? errno_result() : 0; }
static unsigned rename_file(const char *from, const char *to) {
    char a[1100], b[1100]; unsigned r = save_change_path(from, a, sizeof a); if (!r) r = host_path(to, b, sizeof b); if (r) return r;
    struct stat st; if (!stat(b, &st)) return R_ALREADY_EXISTS;
    return rename(a, b) ? errno_result() : 0;
}
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_PLA)
static int et_trace(void) { static int on = -1; if (on < 0) on = getenv("PLA_FS_ET_TRACE") != NULL; return on; }
#endif
#endif
static unsigned entry_type(int *out, const char *path) {
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    if (runtime_romfs_owns(path)) return runtime_romfs_entry_type(out, path); BOTW_AOC_TYPE(out, path)
#elif defined(GAME_LM3) || defined(GAME_TOMODACHI)
    if (runtime_romfs_owns(path)) return runtime_romfs_entry_type(out, path);
#elif defined(GAME_ORI)
    if (runtime_romfs_owns(path)) { void runtime_fs_log(const char *, const char *); unsigned r = runtime_romfs_entry_type(out, path); runtime_fs_log(r ? "type-miss" : "type", path); return r; }
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_XC3)
    if (runtime_romfs_owns(path)) return runtime_romfs_entry_type(out, path);
#elif defined(GAME_PLA)
    if (et_trace()) fprintf(stderr, "[fs-et] \"%s\"\n", path ? path : "(null)");
    if (runtime_romfs_owns(path)) { unsigned r = runtime_romfs_entry_type(out, path); if (et_trace()) fprintf(stderr, "[fs-et]   romfs -> %#x type=%d\n", r, out ? *out : -1); return r; }
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    if (runtime_romfs_owns(path)) return runtime_romfs_entry_type(out, path); BOTW_AOC_TYPE(out, path)
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_XCX)
    if (runtime_romfs_owns(path)) return runtime_romfs_entry_type(out, path);
#elif defined(GAME_EOW)
    if (runtime_romfs_owns(path)) { unsigned r = runtime_romfs_entry_type(out, path); if (fs_log_level() >= 2) fprintf(stderr, "[totk-fs] entry %s -> %#x\n", path, r); return r; }
#else
    if (runtime_romfs_owns(path)) return runtime_romfs_entry_type(out, path);
#if defined(GAME_ACNH)
    if (runtime_dlc_owns(path)) return runtime_dlc_entry_type(out, path);
#endif
#endif
#endif
#endif
    char p[1100]; unsigned r = host_path(path, p, sizeof p); if (r) return r; struct stat st;
    if (!out) return R_INVALID_ARGUMENT; if (stat(p, &st)) return R_PATH_NOT_FOUND;
    *out = S_ISDIR(st.st_mode) ? 0 : 1; return 0;
}

/* ---------- directories ---------- */
#if defined(GAME_ORI)
struct DirectoryEntry { char name[769]; uint8_t pad0[3]; int8_t type; uint8_t pad1[3]; int64_t size; };
#else
typedef struct { char name[769]; uint8_t pad0[3]; int8_t type; uint8_t pad1[3]; int64_t size; } DirectoryEntry;
#endif
_Static_assert(sizeof(DirectoryEntry) == 0x310, "nn::fs::DirectoryEntry");
static unsigned create_directory(const char *path) { char p[1100]; unsigned r = save_change_path(path, p, sizeof p); if (r) return r; return mkdir(p, 0700) ? errno_result() : 0; }
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_DREAD)
static unsigned delete_directory(const char *path) { char p[1100]; unsigned r = save_change_path(path, p, sizeof p); if (r) return r; return rmdir(p) ? errno_result() : 0; }   /* empty folders only, as Horizon */
#endif
#endif
#endif
static unsigned delete_recursive(const char *path) { char p[1100]; unsigned r = save_change_path(path, p, sizeof p); if (r) return r; struct stat st; if (stat(p, &st)) return R_PATH_NOT_FOUND; return remove_tree(p) ? R_INVALID_ARGUMENT : 0; }
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
static unsigned open_directory(uint64_t *out, const char *path, int mode) {
    if (runtime_romfs_owns(path)) { fprintf(stderr, "[totk] OpenDirectory on RomFS %s\n", path); runtime_fail("RomFS directory listing not implemented"); }
    char p[1100]; unsigned r = host_path(path, p, sizeof p); if (r) return r; if (!out || mode < 1 || mode > 3) return R_INVALID_ARGUMENT;
    DIR *d = opendir(p); if (!d) return errno_result();
    pthread_mutex_lock(&lock);
    for (int i = 0; i < NDIRS; i++) if (!dirs[i].dir) { dirs[i].dir = d; dirs[i].mode = mode; strcpy(dirs[i].path, p); handle_note_open(&dir_notes[i], path); *out = DIR_BASE + (uint64_t)i; pthread_mutex_unlock(&lock); return 0; }
#elif defined(GAME_ORI)
unsigned runtime_romfs_list(const char *path, int mode, void (*add)(void *, const char *, size_t, int, int64_t), void *ctx);
typedef struct { DirectoryEntry *e; int64_t n, cap; } RomList;
static void rom_add(void *ctx, const char *name, size_t len, int is_dir, int64_t size) {
    RomList *l = ctx; if (len > 768) return;
    if (l->n == l->cap) { l->cap = l->cap ? 2 * l->cap : 64; l->e = realloc(l->e, (size_t)l->cap * sizeof *l->e); need(l->e != NULL, "RomFS directory listing"); }
    DirectoryEntry *d = &l->e[l->n++]; memset(d, 0, sizeof *d); memcpy(d->name, name, len); d->type = is_dir ? 0 : 1; d->size = size;
}
static unsigned open_directory(uint64_t *out, const char *path, int mode) {
    if (!out || mode < 1 || mode > 3) return R_INVALID_ARGUMENT;
    DIR *d = NULL; RomList l = {0}; char p[1100] = "";
    if (runtime_romfs_owns(path)) { unsigned r = runtime_romfs_list(path, mode, rom_add, &l); if (r) { free(l.e); return r; } if (!l.e) l.e = malloc(1); }
    else { unsigned r = host_path(path, p, sizeof p); if (r) return r; d = opendir(p); if (!d) return errno_result(); }
    pthread_mutex_lock(&lock);
    for (int i = 0; i < NDIRS; i++) if (!dirs[i].dir && !dirs[i].rom) {
        dirs[i] = (Dir){.dir = d, .mode = mode, .rom = l.e, .nrom = l.n}; strcpy(dirs[i].path, p);
        handle_note_open(&dir_notes[i], path); *out = DIR_BASE + (uint64_t)i; pthread_mutex_unlock(&lock); return 0;
    }
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_EOW)
static unsigned clean_recursive(const char *path) {   /* CleanDirectoryRecursively: empty the directory, keep it */
    char p[1100]; unsigned r = save_change_path(path, p, sizeof p); if (r) return r;
    if (getenv("TOTK_FS_LOG")) fprintf(stderr, "[totk-fs] CleanDirectoryRecursively %s\n", path ? path : "(null)");
    DIR *d = opendir(p); if (!d) return errno_result();
    struct dirent *e; int bad = 0; char child[2048];
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(child, sizeof child, "%s/%s", p, e->d_name);
        bad |= e->d_type == DT_DIR ? remove_tree(child) : unlink(child);
    }
    closedir(d);
    return bad ? R_INVALID_ARGUMENT : 0;
}
#endif
#endif
struct RomEntry { char name[769]; int is_dir; int64_t size; };
typedef struct { struct RomEntry *list; int64_t n, cap; } RomList;
static void rom_add(void *ctx, const char *name, int is_dir, int64_t size) {
    RomList *l = ctx;
    if (l->n == l->cap) { l->cap = l->cap ? l->cap * 2 : 64; l->list = realloc(l->list, (size_t)l->cap * sizeof *l->list); need(l->list != NULL, "RomFS directory listing"); }
    struct RomEntry *e = &l->list[l->n++]; snprintf(e->name, sizeof e->name, "%s", name); e->is_dir = is_dir; e->size = size;
}
static unsigned open_rom_directory(uint64_t *out, const char *path, int mode) {
    if (!out || mode < 1 || mode > 3) return R_INVALID_ARGUMENT;
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    RomList l = {0}; unsigned r = runtime_romfs_list(path, mode, rom_add, &l);
    if (r) { fprintf(stderr, "[totk] RomFS directory %s: result %#x\n", path, r); free(l.list); return r; }
    fprintf(stderr, "[totk] RomFS directory %s: %lld entries\n", path, (long long)l.n);
#elif defined(GAME_PSV)
    RomList l = {0}; unsigned r = runtime_romfs_list(path, mode, rom_add, &l);
    if (r) { fprintf(stderr, "[psv] RomFS directory %s: result %#x\n", path, r); free(l.list); return r; }
    fprintf(stderr, "[psv] RomFS directory %s: %lld entries\n", path, (long long)l.n);
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
    RomList l = {0}; unsigned r = runtime_romfs_list(path, mode, rom_add, &l);
#else
#if defined(GAME_ACNH)
    RomList l = {0}; unsigned r = runtime_dlc_owns(path)
        ? runtime_dlc_directory(path, mode, rom_add, &l) : runtime_romfs_list(path, mode, rom_add, &l);
#else
    RomList l = {0}; unsigned r = runtime_romfs_list(path, mode, rom_add, &l);
#endif
#endif
    if (r) { fprintf(stderr, "[totk] RomFS directory %s: result %#x\n", path, r); free(l.list); return r; }
    fprintf(stderr, "[totk] RomFS directory %s: %lld entries\n", path, (long long)l.n);
#endif
    pthread_mutex_lock(&lock);
    for (int i = 0; i < NDIRS; i++) if (!dirs[i].dir && !dirs[i].rom) {
        dirs[i] = (Dir){.mode = mode, .rom = l.list ? l.list : calloc(1, sizeof *l.list), .nrom = l.n};
        snprintf(dirs[i].path, sizeof dirs[i].path, "%s", path); handle_note_open(&dir_notes[i], path); *out = DIR_BASE + (uint64_t)i; pthread_mutex_unlock(&lock); return 0;
    }
    pthread_mutex_unlock(&lock); runtime_fail("host directory handle table full");
}
static unsigned open_directory(uint64_t *out, const char *path, int mode) {
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_XC3)
    if (getenv("TOTK_FS_LOG")) fprintf(stderr, "[totk-fs] OpenDirectory %s mode %d\n", path ? path : "(null)", mode);
    if (runtime_romfs_owns(path)) return open_rom_directory(out, path, mode);
#elif defined(GAME_PSV)
    if (getenv("PSV_FS_LOG")) fprintf(stderr, "[psv-fs] OpenDirectory %s mode %d\n", path ? path : "(null)", mode);
    if (runtime_romfs_owns(path)) return open_rom_directory(out, path, mode);
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    if (runtime_romfs_owns(path)) return open_rom_directory(out, path, mode);
#else
    if (getenv("TOTK_FS_LOG")) fprintf(stderr, "[totk-fs] OpenDirectory %s mode %d\n", path ? path : "(null)", mode);
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
    if (runtime_romfs_owns(path)) return open_rom_directory(out, path, mode);
#else
#if defined(GAME_ACNH)
    if (runtime_romfs_owns(path) || runtime_dlc_owns(path)) return open_rom_directory(out, path, mode);
#else
    if (runtime_romfs_owns(path)) return open_rom_directory(out, path, mode);
#endif
#endif
#endif
    char p[1100]; unsigned r = host_path(path, p, sizeof p); if (r) return r; if (!out || mode < 1 || mode > 3) return R_INVALID_ARGUMENT;
    DIR *d = opendir(p); if (!d) return errno_result();
    pthread_mutex_lock(&lock);
    for (int i = 0; i < NDIRS; i++) if (!dirs[i].dir && !dirs[i].rom) { dirs[i].dir = d; dirs[i].mode = mode; strcpy(dirs[i].path, p); handle_note_open(&dir_notes[i], path); *out = DIR_BASE + (uint64_t)i; pthread_mutex_unlock(&lock); return 0; }
#endif
    pthread_mutex_unlock(&lock); runtime_fail("host directory handle table full");
}
static unsigned read_directory(int64_t *count, DirectoryEntry *out, uint64_t h, int64_t max) {
    if (h < DIR_BASE || h >= DIR_BASE + NDIRS || !count || max < 0 || (!out && max)) return R_INVALID_ARGUMENT;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
    Dir *d = &dirs[h - DIR_BASE]; if (!d->dir) return R_INVALID_ARGUMENT;
#elif defined(GAME_ORI)
    Dir *d = &dirs[h - DIR_BASE]; if (!d->dir && !d->rom) return R_INVALID_ARGUMENT;
    if (d->rom) {   /* a RomFS folder: its listing, from where the last read stopped */
        int64_t n = d->nrom - d->pos < max ? d->nrom - d->pos : max;
        memcpy(out, d->rom + d->pos, (size_t)n * sizeof *out); d->pos += n; *count = n; return 0;
    }
#else
    Dir *d = &dirs[h - DIR_BASE]; if (!d->dir && !d->rom) return R_INVALID_ARGUMENT;
#endif
    int64_t n = 0; struct dirent *e;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
    if (d->rom) {
        for (; n < max && d->pos < d->nrom; n++, d->pos++) {
            const struct RomEntry *r = &d->rom[d->pos];
            memset(&out[n], 0, sizeof *out); strcpy(out[n].name, r->name); out[n].type = r->is_dir ? 0 : 1; out[n].size = r->size;
        }
        *count = n; return 0;
    }
#endif
    while (n < max && (e = readdir(d->dir))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || strlen(e->d_name) > 768) continue;
        char child[2048]; snprintf(child, sizeof child, "%s/%s", d->path, e->d_name); struct stat st; if (stat(child, &st)) continue;
        int is_dir = S_ISDIR(st.st_mode); if (!(d->mode & (is_dir ? 1 : 2))) continue;
        memset(&out[n], 0, sizeof *out); strcpy(out[n].name, e->d_name); out[n].type = is_dir ? 0 : 1; out[n].size = is_dir ? 0 : st.st_size; n++;
    }
    *count = n; return 0;
}
static void close_directory(uint64_t h) {
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
    if (h < DIR_BASE || h >= DIR_BASE + NDIRS) handle_close_fail("close invalid directory handle", h, NULL, 0);
    pthread_mutex_lock(&lock); Dir *d = &dirs[h - DIR_BASE]; HandleNote *note = &dir_notes[h - DIR_BASE];   /* one lock (PR #2564) */
    if (!d->dir) { HandleNote was = *note; pthread_mutex_unlock(&lock); handle_close_fail("close invalid directory handle", h, was.held, was.closer); }
    closedir(d->dir); d->dir = NULL; handle_note_close(note); pthread_mutex_unlock(&lock);
#elif defined(GAME_ORI)
    if (h < DIR_BASE || h >= DIR_BASE + NDIRS) handle_close_fail("close invalid directory handle", h, NULL, 0);
    pthread_mutex_lock(&lock); Dir *d = &dirs[h - DIR_BASE]; HandleNote *note = &dir_notes[h - DIR_BASE];   /* one lock (PR #2564) */
    if (!d->dir && !d->rom) { HandleNote was = *note; pthread_mutex_unlock(&lock); handle_close_fail("close invalid directory handle", h, was.held, was.closer); }
    if (d->dir) closedir(d->dir);
    free(d->rom); *d = (Dir){0}; handle_note_close(note); pthread_mutex_unlock(&lock);
#else
    if (h < DIR_BASE || h >= DIR_BASE + NDIRS) handle_close_fail("close invalid directory handle", h, NULL, 0);
    pthread_mutex_lock(&lock); Dir *d = &dirs[h - DIR_BASE]; HandleNote *note = &dir_notes[h - DIR_BASE];   /* one lock (PR #2564) */
    if (!d->dir && !d->rom) { HandleNote was = *note; pthread_mutex_unlock(&lock); handle_close_fail("close invalid directory handle", h, was.held, was.closer); }
    if (d->rom) { free(d->rom); d->rom = NULL; } else { closedir(d->dir); d->dir = NULL; }
    handle_note_close(note); pthread_mutex_unlock(&lock);
#endif
}
#if defined(GAME_MVDK) || defined(GAME_WONDER)
/* The thread's FS context (error handling policy) is only read by the SDK's own file-system client, which the host replaces. */
typedef struct { uint8_t bytes[64]; } FsContext;
static const FsContext default_context;
static __thread const FsContext *thread_context;
static const FsContext *get_fs_context(void) { return thread_context ? thread_context : &default_context; }
static void set_fs_context(const FsContext *context) { thread_context = context; }
#endif
/* The fs priority only orders I/O inside the system fs process; host I/O is unordered. */
static void set_priority(int priority) { (void)priority; }
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_EOW) || defined(GAME_XCX)
#elif defined(GAME_DREAD)
/* SetAllocator (Metroid Dread calls it first thing): the allocator of the SDK's own fs library. The host answers fs
   itself and never allocates guest memory for it, so there is nothing to keep. */
static void set_allocator(void *(*alloc)(uint64_t), void (*release)(void *, uint64_t)) { (void)alloc; (void)release; }
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
static void set_fs_allocator(void *a, void *b) { (void)a; (void)b; }
static int access_log_disabled(void) { return 0; }
static int handle_access_log_disabled(const void *p) { (void)p; return 0; }
#endif
#endif
#endif
#endif

#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#elif defined(GAME_ORI)
/* ---------- calls other games make (scripts/try_game.py: Paper Mario: The Thousand-Year Door, Ori and the Blind Forest) ----------
   Without these the SDK reached the fsp-srv service, which the host does not provide. */
static unsigned enable_file_data_cache(void *buffer, uint64_t size) { (void)buffer; (void)size; return 0; }   /* macOS caches files itself */
static unsigned directory_entry_count(int64_t *out, uint64_t h) {   /* entries of the open directory's mode, from the start */
    if (h < DIR_BASE || h >= DIR_BASE + NDIRS || !out) return R_INVALID_ARGUMENT;
    pthread_mutex_lock(&lock); Dir d = dirs[h - DIR_BASE]; pthread_mutex_unlock(&lock);
    if (d.rom) { *out = d.nrom; return 0; }
    if (!d.dir) return R_INVALID_ARGUMENT;
    DIR *again = opendir(d.path); if (!again) return errno_result();
    int64_t n = 0; struct dirent *e;
    while ((e = readdir(again))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || strlen(e->d_name) > 768) continue;
        char child[2048]; snprintf(child, sizeof child, "%s/%s", d.path, e->d_name); struct stat st; if (stat(child, &st)) continue;
        if (d.mode & (S_ISDIR(st.st_mode) ? 1 : 2)) n++;
    }
    closedir(again); *out = n; return 0;
}
static unsigned delete_directory(const char *path) { char p[1100]; unsigned r = save_change_path(path, p, sizeof p); if (r) return r; return rmdir(p) ? errno_result() : 0; }
static unsigned rename_directory(const char *from, const char *to) {
    char a[1100], b[1100]; unsigned r = save_change_path(from, a, sizeof a); if (!r) r = host_path(to, b, sizeof b); if (r) return r;
    struct stat st; if (stat(a, &st) || !S_ISDIR(st.st_mode)) return R_PATH_NOT_FOUND;
    if (!stat(b, &st)) return R_ALREADY_EXISTS;
    return rename(a, b) ? errno_result() : 0;
}
static unsigned clean_directory(const char *path) {   /* everything inside, keeping the directory */
    char p[1100]; unsigned r = save_change_path(path, p, sizeof p); if (r) return r;
    struct stat st; if (stat(p, &st) || !S_ISDIR(st.st_mode)) return R_PATH_NOT_FOUND;
    if (remove_tree(p)) return R_INVALID_ARGUMENT;
    return mkdir(p, 0700) ? errno_result() : 0;
}
static unsigned read_exact_options(uint64_t h, int64_t off, void *buf, uint64_t size, const void *options) { (void)options; return read_exact(h, off, buf, size); }
static int file_open_mode(uint64_t h) {
    if (runtime_romfs_handle(h)) return OPEN_READ;
    int mode; if (!file_of(h, NULL, &mode)) runtime_fail("GetFileOpenMode of an invalid file handle");
    return mode;
}
static unsigned commit_many(const char *const *names, int count) {
    if (count < 0 || (count && !names)) return R_INVALID_ARGUMENT;
    for (int i = 0; i < count; i++) { unsigned r = commit(names[i]); if (r) return r; }
    return 0;
}
static unsigned free_space(int64_t *out, const char *path) {
    char p[1100]; unsigned r = host_path(path, p, sizeof p); if (r) return r;
    struct statvfs s; if (!out || statvfs(p, &s)) return R_INVALID_ARGUMENT;
    *out = (int64_t)s.f_bavail * (int64_t)s.f_frsize; return 0;
}
/* A RAM disk: a host directory emptied at every mount, like temporary storage; the game's buffer is not used. */
static uint64_t ram_disk_buffer_size(uint64_t size) { return size; }
static unsigned mount_ram_disk(const char *name, void *buffer, uint64_t size) {
    (void)buffer; (void)size; ready();
    if (!name || !*name || strchr(name, '/') || strlen(name) >= 32) return R_INVALID_ARGUMENT;
    char p[1100]; snprintf(p, sizeof p, "%s/ramdisk", profile); make_dir(p);
    snprintf(p, sizeof p, "%s/ramdisk/%s", profile, name); remove_tree(p); make_dir(p);
    return mount_add(name, M_TEMP, p);
}
/* Add-on content: none here (the launcher passes no DLC to a trial), as on a console without any. */
static unsigned aoc_cache_size(uint64_t *out, int index) { (void)index; if (!out) return R_INVALID_ARGUMENT; *out = 0; return 0; }
static unsigned mount_aoc(const char *name, int index, void *buffer, uint64_t size) {
    (void)buffer; (void)size; fprintf(stderr, "[totk] fs: add-on content %d not installed (mount %s)\n", index, name ? name : "?");
    return R_TARGET_NOT_FOUND;
}

#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
/* Super Smash Bros. Ultimate 13.0.2 (SDK 8.2.1) reaches six entry points the earlier games did not. SetAllocator is
   nninitStartup's first call; the SDK version opens fsp-srv to ask whether access logging is on, and the host fs
   allocates nothing in guest memory, so it only takes note. */
static void set_allocator(void *alloc, void *release) { (void)alloc; (void)release; }
/* Libraries outside nn::fs ask the same question before they log a call: nn::album::GetExtraMovieFileList calls
   nn::fs::detail::IsEnabledAccessLog(), and its SDK version opens fsp-srv for the global access log mode (adventure mode,
   2026-10-24). The access log is a development setting, off on a retail console, so nothing is logged. */
static unsigned char access_log_off(void) { return 0; }
static unsigned delete_directory(const char *path) { char p[1100]; unsigned r = save_change_path(path, p, sizeof p); if (r) return r; return rmdir(p) ? errno_result() : 0; }
static unsigned char save_exists_own(const uint64_t *uid) { return save_exists(TOTK_APPLICATION_ID, uid); }
/* MountCacheStorage(name) mounts index 0. The console creates that cache storage when the game is installed (control.nacp
   of 13.0.2: CacheStorageSize 0xc000, journal 0xc000, one index), so the first mount here creates it. */
static unsigned mount_cache_first(const char *name) {
    ready(); char p[1100]; snprintf(p, sizeof p, "%s/cache", profile); mkdir(p, 0700);
    unsigned r = create_cache(0, 0xc000, 0xc000); if (r && r != R_ALREADY_EXISTS) return r;
    return mount_cache(name, 0);
}
/* The sizes the save data was created with: control.nacp of 13.0.2 (user account save 0x6000000, journal 0xa00000). */
static unsigned save_data_size(int64_t *size, int64_t *journal, const uint64_t *uid) {
    if (!size || !journal || !save_exists_own(uid)) return R_TARGET_NOT_FOUND;
    *size = 0x6000000; *journal = 0xa00000; return 0;
}
static unsigned directory_entry_count(int64_t *count, uint64_t h) {
    if (h < DIR_BASE || h >= DIR_BASE + NDIRS || !count) return R_INVALID_ARGUMENT;
    Dir *d = &dirs[h - DIR_BASE]; if (!d->dir && !d->rom) return R_INVALID_ARGUMENT;
    if (d->rom) { *count = d->nrom; return 0; }
    DIR *s = opendir(d->path); if (!s) return errno_result();
    int64_t n = 0; struct dirent *e;
    while ((e = readdir(s))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || strlen(e->d_name) > 768) continue;
        char child[2048]; snprintf(child, sizeof child, "%s/%s", d->path, e->d_name); struct stat st; if (stat(child, &st)) continue;
        if (d->mode & (S_ISDIR(st.st_mode) ? 1 : 2)) n++;
    }
    closedir(s); *count = n; return 0;
}

#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
#if defined(GAME_MK8DX)
/* ---------- Mario Kart 8 Deluxe (SDK 4.4): device save, add-on content, system data ---------- */
static unsigned mount_device_save(const char *name) { ready(); return mount_add(name, M_SAVE, device_root); }
/* IsSaveDataExisting(uid) (SDK 4.4: no application id): the local user's save always exists (made at start). */
static unsigned char save_exists_uid(const uint64_t *uid) { return save_exists(TOTK_APPLICATION_ID, uid); }
/* Add-on content: TOTK_AOC_DIR (default extracted/aoc) holds one folder per content index with its files, extracted from
   the player's own add-on content (scripts/index_romfs_image.py --extract). */
static void aoc_dir(int index, char *out, size_t cap) {
    const char *dir = getenv("TOTK_AOC_DIR"); if (!dir || !*dir) dir = "extracted/aoc";
    snprintf(out, cap, "%s/%d", dir, index);
}
static int aoc_present(int index) { char p[1100]; struct stat st; aoc_dir(index, p, sizeof p); return index > 0 && index < 2000 && !stat(p, &st) && S_ISDIR(st.st_mode); }
int runtime_aoc_list(int *out, int offset, int count) {
    int n = 0, seen = 0;
    for (int i = 1; i < 2000 && n < count; i++) if (aoc_present(i)) { if (seen++ >= offset) { if (out) out[n] = i; n++; } }
    return n;
}
int runtime_aoc_count(void) { int n = 0; for (int i = 1; i < 2000; i++) n += aoc_present(i); return n; }
#include "romfs_work_size.h"   /* the add-on content mount cache (tests/test_mk8dx.py) */
static unsigned aoc_cache_size(uint64_t *out, int index) {
    if (!out) return R_INVALID_ARGUMENT;
    if (!aoc_present(index)) return R_TARGET_NOT_FOUND;
    char p[1100]; aoc_dir(index, p, sizeof p); *out = romfs_work_size(p);
    fprintf(stderr, "[totk] add-on content %d: mount cache %#llx bytes\n", index, (unsigned long long)*out);
    return 0;
}
static unsigned mount_aoc(const char *name, int index, void *cache, uint64_t size) {
    (void)cache; (void)size; ready();
    if (!aoc_present(index)) return R_TARGET_NOT_FOUND;
    char p[1100]; aoc_dir(index, p, sizeof p); return mount_add(name, M_AOC, p);
}
/* System data: the host ships none of the console's. MiiModel (0100000000000802) gets a stand-in (runtime/mii_host.c,
   which writes it); any other id is absent. */
const char *runtime_mii_model_dir(void);   /* runtime/mii_host.c: the stand-in folder, NULL when it cannot be written */
static unsigned sysdata_cache_size(uint64_t *out, uint64_t id) { if (!out) return R_INVALID_ARGUMENT; (void)id; *out = 0x1000; return 0; }
static unsigned mount_sysdata(const char *name, uint64_t id, void *cache, uint64_t size) {
    (void)cache; (void)size; ready();
    const char *dir = id == 0x0100000000000802ULL ? runtime_mii_model_dir() : NULL;
    fprintf(stderr, "[totk] system data %016llx as %s: %s\n", (unsigned long long)id, name ? name : "(null)", dir ? dir : "absent on this host");
    if (!dir) return R_TARGET_NOT_FOUND;
    return mount_add(name, M_SYSDATA, dir);
}

#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
/* ---------- device save, add-on content, system data (Mario Kart 8 Deluxe's answers, games/mk8dx) ---------- */
static unsigned mount_device_save(const char *name) { ready(); return mount_add(name, M_SAVE, device_root); }
/* IsSaveDataExisting(uid) (SDK 4.4: no application id): the local user's save always exists (made at start). */
static unsigned char save_exists_uid(const uint64_t *uid) { return save_exists(TOTK_APPLICATION_ID, uid); }
/* Add-on content: TOTK_AOC_DIR (default extracted/aoc) holds one folder per content index with its files, extracted from
   the player's own add-on content (scripts/index_romfs_image.py --extract). */
static void aoc_dir(int index, char *out, size_t cap) {
    const char *dir = getenv("TOTK_AOC_DIR"); if (!dir || !*dir) dir = "extracted/aoc";
    snprintf(out, cap, "%s/%d", dir, index);
}
static int aoc_present(int index) { char p[1100]; struct stat st; aoc_dir(index, p, sizeof p); return index > 0 && index < 2000 && !stat(p, &st) && S_ISDIR(st.st_mode); }
int runtime_aoc_list(int *out, int offset, int count) {
    int n = 0, seen = 0;
    for (int i = 1; i < 2000 && n < count; i++) if (aoc_present(i)) { if (seen++ >= offset) { if (out) out[n] = i; n++; } }
    return n;
}
int runtime_aoc_count(void) { int n = 0; for (int i = 1; i < 2000; i++) n += aoc_present(i); return n; }
#include "romfs_work_size.h"   /* the add-on content mount cache (games/mk8dx/tests/test_mk8dx.py) */
static unsigned aoc_cache_size(uint64_t *out, int index) {
    if (!out) return R_INVALID_ARGUMENT;
    if (!aoc_present(index)) return R_TARGET_NOT_FOUND;
    char p[1100]; aoc_dir(index, p, sizeof p); *out = romfs_work_size(p);
    fprintf(stderr, "[totk] add-on content %d: mount cache %#llx bytes\n", index, (unsigned long long)*out);
    return 0;
}
static unsigned mount_aoc(const char *name, int index, void *cache, uint64_t size) {
    (void)cache; (void)size; ready();
    if (!aoc_present(index)) return R_TARGET_NOT_FOUND;
    char p[1100]; aoc_dir(index, p, sizeof p); return mount_add(name, M_AOC, p);
}
/* System data: the host ships none of the console's; every id is absent. */
static unsigned sysdata_cache_size(uint64_t *out, uint64_t id) { if (!out) return R_INVALID_ARGUMENT; (void)id; *out = 0x1000; return 0; }
static unsigned mount_sysdata(const char *name, uint64_t id, void *cache, uint64_t size) {
    (void)cache; (void)size; ready();
    fprintf(stderr, "[totk] system data %016llx as %s: absent on this host\n", (unsigned long long)id, name ? name : "(null)");
    return R_TARGET_NOT_FOUND;
}

/* ---------- SDK 15.3.2 (Red Dead Redemption): the fs library's allocator and cache, directory counts, save size ---------- */
/* The fs library's allocator and its global file data cache: the host's file system allocates and caches nothing in the
   guest (games/totk's and games/dread's answers). */
static void set_allocator(void *alloc, void *release) { (void)alloc; (void)release; }
static unsigned enable_global_file_cache(void *buffer, uint64_t size) { (void)buffer; (void)size; return 0; }
/* nn::fs::DeleteDirectory: empty folders only, as Horizon (games/totk). */
static unsigned delete_directory(const char *path) { char p[1100]; unsigned r = save_change_path(path, p, sizeof p); if (r) return r; return rmdir(p) ? errno_result() : 0; }
/* nn::fs::GetDirectoryEntryCount: what ReadDirectory gives from the start, counted on a fresh listing (games/totk), or
   the RomFS listing's size. */
static unsigned directory_entry_count(int64_t *count, uint64_t h) {
    if (h < DIR_BASE || h >= DIR_BASE + NDIRS || !count) return R_INVALID_ARGUMENT;
    Dir *d = &dirs[h - DIR_BASE]; if (!d->dir && !d->rom) return R_INVALID_ARGUMENT;
    if (d->rom) { *count = d->nrom; return 0; }
    DIR *dir = opendir(d->path); if (!dir) return errno_result();
    int64_t n = 0; struct dirent *e;
    while ((e = readdir(dir))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || strlen(e->d_name) > 768) continue;
        char child[2048]; snprintf(child, sizeof child, "%s/%s", d->path, e->d_name); struct stat st; if (stat(child, &st)) continue;
        if (d->mode & (S_ISDIR(st.st_mode) ? 1 : 2)) n++;
    }
    closedir(dir); *count = n; return 0;
}
/* nn::fs::GetSaveDataSize: the room of a host save (a folder, which grows as needed), as games/totk answers. */
#define HOST_SAVE_ROOM (1ULL << 30)
static unsigned save_data_size(int64_t *size, int64_t *journal, const uint64_t *uid) { (void)uid; if (size) *size = (int64_t)HOST_SAVE_ROOM; if (journal) *journal = (int64_t)HOST_SAVE_ROOM; return 0; }

#endif
#endif
#endif
#endif
#endif
#endif
/* make probe-save: the "save in progress" state the window close waits on, through the fs entry points the game uses
   (a fresh profile in build/probe-save-profile; no game). */
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
enum { DEVICE_SAVE_START = 0x6f00000, DEVICE_SAVE_MAX = 0x24000000 };
static unsigned commit_option(const char *name, const void *option);
static unsigned device_save_size(int64_t *size, int64_t *journal);
static unsigned extend_device_save(int64_t size, int64_t journal);
static unsigned restore_flag(bool *out, const char *mount);
static unsigned rename_directory(const char *from, const char *to);
static unsigned directory_entry_count(int64_t *out, uint64_t h);
#endif
#endif
#endif
#endif
void runtime_save_probe(void) {
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
    char dir[] = "build/probe-save-XXXXXX";  /* 每次新建测试目录，不删除已有存档。 */
    need(mkdtemp(dir) != NULL, "create unique save probe directory"); setenv("TOTK_PROFILE_DIR", dir, 1);
    unsigned checks = 0; uint64_t uid[2]; runtime_account_uid(uid); uint64_t h = 0;
#else
    const char *dir = "build/probe-save-profile";   /* a fresh profile each run (a failed run leaves it for a look) */
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
    remove_tree(dir); setenv("TOTK_PROFILE_DIR", dir, 1);
#else
#if defined(GAME_PSV)
    remove_tree(dir); setenv("PSV_PROFILE_DIR", dir, 1);
#else
    remove_tree(dir); setenv("TOTK_PROFILE_DIR", dir, 1);
#endif
#endif
    unsigned checks = 0; uint64_t uid[2]; runtime_account_uid(uid); uint64_t h = 0;
#endif
#define CHECK(c, what) do { checks++; if (!(c)) { fprintf(stderr, "save probe: %s\n", what); runtime_fail("save probe failed"); } } while (0)
    CHECK(mount_save("save", uid) == 0 && mount_temp("temp") == 0, "mount save and temporary storage");
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
    CHECK(is_mounted("save") && is_mounted("temp") && !is_mounted("absent") && !is_mounted(NULL), "mount status matches host state");
#endif
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_XCX)
    unsigned char exists = 0; uint64_t other_uid[2] = {uid[0] ^ 1, uid[1]};
    CHECK(current_save_exists(uid) && !current_save_exists(other_uid), "current-title save existence checks account identity");
    CHECK(current_save_exists_result(&exists, uid) == 0 && exists, "Result/out-bool save existence overload");
    CHECK(current_save_exists_result(&exists, other_uid) == 0 && !exists, "other account has no save");
    CHECK(current_save_exists_result(NULL, uid) == R_INVALID_ARGUMENT && current_save_exists_result(&exists, NULL) == R_INVALID_ARGUMENT, "save existence rejects null arguments");
#endif
#endif
#endif
    CHECK(!runtime_fs_save_busy(), "idle at start");
    CHECK(create_file("save:/a.sav", 16) == 0 && runtime_fs_save_busy(), "creating a save file starts a save");
    CHECK(commit("save") == 0 && !runtime_fs_save_busy(), "commit ends it");
    CHECK(open_file(&h, "save:/a.sav", OPEN_WRITE) == 0 && runtime_fs_save_busy(), "a save file open for writing");
    static const char data[16] = "progress";
    CHECK(write_file(h, 0, data, sizeof data, NULL) == 0 && runtime_fs_save_busy(), "writing");
    atomic_store(&save_changed_ns, runtime_now_ns() - 10000000000ull);
    CHECK(runtime_fs_save_busy(), "a file open for writing is busy however long ago it was written");
    close_file(h);
    CHECK(runtime_fs_save_busy(), "closed but not committed yet (the next file of the save follows)");
    CHECK(commit("save") == 0 && !runtime_fs_save_busy(), "committed");
    CHECK(open_file(&h, "save:/a.sav", OPEN_READ) == 0 && !runtime_fs_save_busy(), "reading is not saving");
    close_file(h);
    CHECK(create_file("save:/b.sav", 4) == 0 && runtime_fs_save_busy(), "second change");
    atomic_store(&save_changed_ns, runtime_now_ns() - 4000000000ull);
    CHECK(!runtime_fs_save_busy(), "uncommitted changes older than 3 s are not a save in progress");
    CHECK(create_file("temp:/t.bin", 4) == 0 && !runtime_fs_save_busy(), "temporary storage does not count");
    CHECK(rename_file("save:/b.sav", "save:/c.sav") == 0 && runtime_fs_save_busy(), "renaming save data");
    CHECK(commit("save") == 0 && !runtime_fs_save_busy() && delete_file("save:/c.sav") == 0 && runtime_fs_save_busy() && commit("save") == 0, "delete and commit");
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
    unmount("temp"); CHECK(!is_mounted("temp") && is_mounted("save"), "unmounted temporary storage is absent");
    unmount("save"); CHECK(!is_mounted("save"), "unmounted save storage is absent");
#endif
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
    /* Animal Crossing 3.0.1's save calls (2026-10-29): commit with options, the device save size and its extension,
       the restore flag, renaming a directory, counting a directory's entries. */
    CHECK(create_file("save:/d.sav", 4) == 0 && commit_option("save", NULL) == 0 && !runtime_fs_save_busy(), "commit with options");
    int64_t size = 0, journal = 0;
    CHECK(device_save_size(&size, &journal) == 0 && size == DEVICE_SAVE_START && journal == DEVICE_SAVE_START, "a new device save has the NACP's size");
    CHECK(extend_device_save(0x10000000, 0x10000000) == 0 && device_save_size(&size, &journal) == 0 && size == 0x10000000 && journal == 0x10000000, "extended and remembered");
    CHECK(extend_device_save(DEVICE_SAVE_START, DEVICE_SAVE_START) && extend_device_save(DEVICE_SAVE_MAX + 1ll, DEVICE_SAVE_MAX) &&
          device_save_size(&size, &journal) == 0 && size == 0x10000000, "no shrinking, no growth past the NACP's maximum");
    bool restored = true; CHECK(restore_flag(&restored, "save") == 0 && !restored, "never restored from a backup");
    CHECK(create_directory("save:/slot1") == 0 && create_file("save:/slot1/main.dat", 8) == 0 && create_directory("save:/slot2") == 0, "two slots");
    CHECK(rename_directory("save:/slot1", "save:/slot2") == R_ALREADY_EXISTS, "a rename onto an existing directory is refused");
    CHECK(rename_directory("save:/slot1", "save:/slot3") == 0 && runtime_fs_save_busy(), "a directory renamed in save data");
    int type = -1; CHECK(entry_type(&type, "save:/slot3/main.dat") == 0 && type == 1 && entry_type(&type, "save:/slot1") == R_PATH_NOT_FOUND, "its files moved with it");
    CHECK(rename_directory("save:/missing", "save:/x") == R_PATH_NOT_FOUND, "a missing directory");
    uint64_t d = 0; int64_t count = -1, read = 0; DirectoryEntry entries[8];
    CHECK(open_directory(&d, "save:/", 3) == 0 && directory_entry_count(&count, d) == 0, "count the save root");
    CHECK(read_directory(&read, entries, d, 8) == 0 && read == count && count == 4, "counting does not move the listing (a.sav d.sav slot2 slot3)");
    close_directory(d);
    CHECK(open_directory(&d, "save:/", 1) == 0 && directory_entry_count(&count, d) == 0 && count == 2, "directories only");
    close_directory(d); commit("save");
#endif
#endif
#endif
#endif
#undef CHECK
    remove_tree(dir);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
    printf("{\"status\":\"pass\",\"probe\":\"probe-save\",\"checks\":%u,\"scope\":\"save-in-progress state (runtime_fs_save_busy) through open / write / close / create / rename / delete / commit on a save mount; reads and temporary storage do not count; stale uncommitted changes do not hold a close\"}\n", checks);
}

#else
#if defined(GAME_OT0)
    printf("{\"status\":\"pass\",\"probe\":\"probe-save\",\"checks\":%u,\"scope\":\"save-in-progress state (runtime_fs_save_busy) through open / write / close / create / rename / delete / commit on a save mount; reads and temporary storage do not count; stale uncommitted changes do not hold a close\"}\n", checks);
}

#define SAVE_SIZE_MAX 0x8c00000LL
#define SAVE_JOURNAL_SIZE_MAX 0x900000LL
static void set_allocator(void *alloc, void *release) { (void)alloc; (void)release; }
static void enable_file_data_cache(void *buffer, uint64_t size) { (void)buffer; (void)size; }
static unsigned save_size_max(int64_t *size, int64_t *journal) {
    if (!size || !journal) return R_INVALID_ARGUMENT;
    *size = SAVE_SIZE_MAX; *journal = SAVE_JOURNAL_SIZE_MAX; return 0;
}
static unsigned extend_save(const uint64_t *uid, int64_t size, int64_t journal) {
    if (!save_exists(TOTK_APPLICATION_ID, uid)) return R_TARGET_NOT_FOUND;
    if (size < 0 || journal < 0 || size > SAVE_SIZE_MAX || journal > SAVE_JOURNAL_SIZE_MAX) return R_INVALID_ARGUMENT;
    return 0;
}
static int64_t tree_bytes(const char *path) {
    struct stat st; if (lstat(path, &st)) return 0;
    if (!S_ISDIR(st.st_mode)) return S_ISREG(st.st_mode) ? (st.st_size + 0x3fff) & ~0x3fffLL : 0;
    DIR *d = opendir(path); if (!d) return 0; int64_t n = 0; struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char child[2048]; snprintf(child, sizeof child, "%s/%s", path, e->d_name); n += tree_bytes(child);
    }
    closedir(d); return n;
}
static unsigned free_space(int64_t *out, const char *path) {
    if (!out || !path) return R_INVALID_ARGUMENT;
    const char *colon = strchr(path, ':'); size_t len = colon ? (size_t)(colon - path) : strlen(path);
    pthread_mutex_lock(&lock); Mount m = {0};
    for (int i = 0; i < 16; i++) if (mounts[i].kind && strlen(mounts[i].name) == len && !strncmp(mounts[i].name, path, len)) { m = mounts[i]; break; }
    pthread_mutex_unlock(&lock);
    if (!m.kind) return R_TARGET_NOT_FOUND;
    if (m.kind == M_SAVE) { int64_t used = tree_bytes(m.root); *out = used < SAVE_SIZE_MAX ? SAVE_SIZE_MAX - used : 0; return 0; }
    struct statvfs fs; if (statvfs(m.root, &fs)) return errno_result();
    *out = (int64_t)fs.f_bavail * (int64_t)fs.f_frsize; return 0;
}
static unsigned directory_entry_count(int64_t *count, uint64_t h) {
    if (h < DIR_BASE || h >= DIR_BASE + NDIRS || !count) return R_INVALID_ARGUMENT;
    Dir *d = &dirs[h - DIR_BASE]; if (!d->dir && !d->rom) return R_INVALID_ARGUMENT;
    if (d->rom) { *count = d->nrom; return 0; }
    DIR *s = opendir(d->path); if (!s) return errno_result();
    int64_t n = 0; struct dirent *e;
    while ((e = readdir(s))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || strlen(e->d_name) > 768) continue;
        char child[2048]; snprintf(child, sizeof child, "%s/%s", d->path, e->d_name); struct stat st; if (stat(child, &st)) continue;
        if (d->mode & (S_ISDIR(st.st_mode) ? 1 : 2)) n++;
    }
    closedir(s); *count = n; return 0;
}
static unsigned mount_cache_first(const char *name) { return mount_cache(name, 0); }
static unsigned aoc_cache_size(uint64_t *out, int index) { (void)index; if (!out) return R_INVALID_ARGUMENT; *out = 0; return 0; }
static unsigned mount_aoc(const char *name, int index, void *cache, uint64_t size) {
    (void)cache; (void)size; fprintf(stderr, "[totk] MountAddOnContent(%s, %d): no add-on content on this host\n", name ? name : "?", index);
    return R_TARGET_NOT_FOUND;
}
#elif defined(GAME_XC3)
    printf("{\"status\":\"pass\",\"probe\":\"probe-save\",\"checks\":%u,\"scope\":\"save-in-progress state (runtime_fs_save_busy) through open / write / close / create / rename / delete / commit on a save mount; reads and temporary storage do not count; stale uncommitted changes do not hold a close\"}\n", checks);
}

/* The save's size from this version's control.nacp (assets/expected-v*.json); its size maximum there is 0, so it
   never grows past that. */
#define SAVE_SIZE_MAX GAME_SAVE_SIZE
#define SAVE_JOURNAL_SIZE_MAX GAME_SAVE_JOURNAL_SIZE
static void set_allocator(void *alloc, void *release) { (void)alloc; (void)release; }
static void enable_file_data_cache(void *buffer, uint64_t size) { (void)buffer; (void)size; }
static unsigned save_size_max(int64_t *size, int64_t *journal) {
    if (!size || !journal) return R_INVALID_ARGUMENT;
    *size = SAVE_SIZE_MAX; *journal = SAVE_JOURNAL_SIZE_MAX; return 0;
}
static unsigned extend_save(const uint64_t *uid, int64_t size, int64_t journal) {
    if (!save_exists(TOTK_APPLICATION_ID, uid)) return R_TARGET_NOT_FOUND;
    if (size < 0 || journal < 0 || size > SAVE_SIZE_MAX || journal > SAVE_JOURNAL_SIZE_MAX) return R_INVALID_ARGUMENT;
    return 0;
}
static int64_t tree_bytes(const char *path) {
    struct stat st; if (lstat(path, &st)) return 0;
    if (!S_ISDIR(st.st_mode)) return S_ISREG(st.st_mode) ? (st.st_size + 0x3fff) & ~0x3fffLL : 0;
    DIR *d = opendir(path); if (!d) return 0; int64_t n = 0; struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char child[2048]; snprintf(child, sizeof child, "%s/%s", path, e->d_name); n += tree_bytes(child);
    }
    closedir(d); return n;
}
static unsigned free_space(int64_t *out, const char *path) {
    if (!out || !path) return R_INVALID_ARGUMENT;
    const char *colon = strchr(path, ':'); size_t len = colon ? (size_t)(colon - path) : strlen(path);
    pthread_mutex_lock(&lock); Mount m = {0};
    for (int i = 0; i < 16; i++) if (mounts[i].kind && strlen(mounts[i].name) == len && !strncmp(mounts[i].name, path, len)) { m = mounts[i]; break; }
    pthread_mutex_unlock(&lock);
    if (!m.kind) return R_TARGET_NOT_FOUND;
    if (m.kind == M_SAVE) { int64_t used = tree_bytes(m.root); *out = used < SAVE_SIZE_MAX ? SAVE_SIZE_MAX - used : 0; return 0; }
    struct statvfs fs; if (statvfs(m.root, &fs)) return errno_result();
    *out = (int64_t)fs.f_bavail * (int64_t)fs.f_frsize; return 0;
}
static unsigned directory_entry_count(int64_t *count, uint64_t h) {
    if (h < DIR_BASE || h >= DIR_BASE + NDIRS || !count) return R_INVALID_ARGUMENT;
    Dir *d = &dirs[h - DIR_BASE]; if (!d->dir && !d->rom) return R_INVALID_ARGUMENT;
    if (d->rom) { *count = d->nrom; return 0; }
    DIR *s = opendir(d->path); if (!s) return errno_result();
    int64_t n = 0; struct dirent *e;
    while ((e = readdir(s))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || strlen(e->d_name) > 768) continue;
        char child[2048]; snprintf(child, sizeof child, "%s/%s", d->path, e->d_name); struct stat st; if (stat(child, &st)) continue;
        if (d->mode & (S_ISDIR(st.st_mode) ? 1 : 2)) n++;
    }
    closedir(s); *count = n; return 0;
}
static unsigned mount_cache_first(const char *name) { return mount_cache(name, 0); }
/* Add-on content (Xenoblade Chronicles 3 2.2.1: Expansion Pass waves 1-4): scripts/extract_aoc.py verifies each add-on
   against assets/expected-aoc.json and writes its RomFS files to extracted/aoc/<index>/romfs (with index.json), next to
   extracted/<version> in the work folder or the app's game folder (the working directory). nn::aoc lists the indices
   present; MountAddOnContent mounts that folder read-only. 2.2.1 only (the add-ons need it); XC3_AOC=0 hides them all. */
static int aoc_present(int index) {
#ifndef XC3_GAME_V221
    (void)index; return 0;   /* 1.0.0: no add-ons */
#endif
    if (index < 1 || index > 64) return 0;
    const char *off = getenv("XC3_AOC"); if (off && !strcmp(off, "0")) return 0;
    char p[256]; struct stat st;
    snprintf(p, sizeof p, "extracted/aoc/%d/index.json", index); if (stat(p, &st) || !S_ISREG(st.st_mode)) return 0;
    snprintf(p, sizeof p, "extracted/aoc/%d/romfs", index); return !stat(p, &st) && S_ISDIR(st.st_mode);
}
int runtime_aoc_list(int *out, int offset, int count) {   /* out may be NULL: the count only (CountAddOnContent) */
    int n = 0, written = 0;
    for (int i = 1; i <= 64; i++) if (aoc_present(i)) { if (n >= offset && written < count && out) out[written++] = i; n++; }
    static int logged; if (!logged++) fprintf(stderr, "[totk] add-on content: %d present%s\n", n, n ? " (extracted/aoc)" : "");
    return out ? written : n;
}
static unsigned aoc_cache_size(uint64_t *out, int index) { (void)index; if (!out) return R_INVALID_ARGUMENT; *out = 0; return 0; }
static unsigned mount_aoc(const char *name, int index, void *cache, uint64_t size) {
    (void)cache; (void)size;
    if (!aoc_present(index)) { fprintf(stderr, "[totk] MountAddOnContent(%s, %d): not present\n", name ? name : "?", index); return R_TARGET_NOT_FOUND; }
    char root[256]; snprintf(root, sizeof root, "extracted/aoc/%d/romfs", index);
    return mount_add(name, M_AOC, root);
}
#elif defined(GAME_PSV)
    printf("{\"status\":\"pass\",\"probe\":\"probe-save\",\"checks\":%u,\"scope\":\"save-in-progress state (runtime_fs_save_busy) through open / write / close / create / rename / delete / commit on a save mount; reads and temporary storage do not count; stale uncommitted changes do not hold a close\"}\n", checks);
}

/* The save's size from this version's control.nacp (assets/expected-v*.json); its size maximum there is 0, so it
   never grows past that. */
#define SAVE_SIZE_MAX GAME_SAVE_SIZE
#define SAVE_JOURNAL_SIZE_MAX GAME_SAVE_JOURNAL_SIZE
static void set_allocator(void *alloc, void *release) { (void)alloc; (void)release; }
static void enable_file_data_cache(void *buffer, uint64_t size) { (void)buffer; (void)size; }
static unsigned save_size_max(int64_t *size, int64_t *journal) {
    if (!size || !journal) return R_INVALID_ARGUMENT;
    *size = SAVE_SIZE_MAX; *journal = SAVE_JOURNAL_SIZE_MAX; return 0;
}
static unsigned extend_save(const uint64_t *uid, int64_t size, int64_t journal) {
    if (!save_exists(PSV_APPLICATION_ID, uid)) return R_TARGET_NOT_FOUND;
    if (size < 0 || journal < 0 || size > SAVE_SIZE_MAX || journal > SAVE_JOURNAL_SIZE_MAX) return R_INVALID_ARGUMENT;
    return 0;
}
static int64_t tree_bytes(const char *path) {
    struct stat st; if (lstat(path, &st)) return 0;
    if (!S_ISDIR(st.st_mode)) return S_ISREG(st.st_mode) ? (st.st_size + 0x3fff) & ~0x3fffLL : 0;
    DIR *d = opendir(path); if (!d) return 0; int64_t n = 0; struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char child[2048]; snprintf(child, sizeof child, "%s/%s", path, e->d_name); n += tree_bytes(child);
    }
    closedir(d); return n;
}
static unsigned free_space(int64_t *out, const char *path) {
    if (!out || !path) return R_INVALID_ARGUMENT;
    const char *colon = strchr(path, ':'); size_t len = colon ? (size_t)(colon - path) : strlen(path);
    pthread_mutex_lock(&lock); Mount m = {0};
    for (int i = 0; i < 16; i++) if (mounts[i].kind && strlen(mounts[i].name) == len && !strncmp(mounts[i].name, path, len)) { m = mounts[i]; break; }
    pthread_mutex_unlock(&lock);
    if (!m.kind) return R_TARGET_NOT_FOUND;
    if (m.kind == M_SAVE) { int64_t used = tree_bytes(m.root); *out = used < SAVE_SIZE_MAX ? SAVE_SIZE_MAX - used : 0; return 0; }
    struct statvfs fs; if (statvfs(m.root, &fs)) return errno_result();
    *out = (int64_t)fs.f_bavail * (int64_t)fs.f_frsize; return 0;
}
static unsigned directory_entry_count(int64_t *count, uint64_t h) {
    if (h < DIR_BASE || h >= DIR_BASE + NDIRS || !count) return R_INVALID_ARGUMENT;
    Dir *d = &dirs[h - DIR_BASE]; if (!d->dir && !d->rom) return R_INVALID_ARGUMENT;
    if (d->rom) { *count = d->nrom; return 0; }
    DIR *s = opendir(d->path); if (!s) return errno_result();
    int64_t n = 0; struct dirent *e;
    while ((e = readdir(s))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || strlen(e->d_name) > 768) continue;
        char child[2048]; snprintf(child, sizeof child, "%s/%s", d->path, e->d_name); struct stat st; if (stat(child, &st)) continue;
        if (d->mode & (S_ISDIR(st.st_mode) ? 1 : 2)) n++;
    }
    closedir(s); *count = n; return 0;
}
static unsigned mount_cache_first(const char *name) { return mount_cache(name, 0); }
static unsigned aoc_cache_size(uint64_t *out, int index) { (void)index; if (!out) return R_INVALID_ARGUMENT; *out = 0; return 0; }
static unsigned mount_aoc(const char *name, int index, void *cache, uint64_t size) {
    (void)cache; (void)size; fprintf(stderr, "[psv] MountAddOnContent(%s, %d): no add-on content on this host\n", name ? name : "?", index);
    return R_TARGET_NOT_FOUND;
}
#elif defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT)
    printf("{\"status\":\"pass\",\"probe\":\"probe-save\",\"checks\":%u,\"scope\":\"save-in-progress state (runtime_fs_save_busy) through open / write / close / create / rename / delete / commit on a save mount; reads and temporary storage do not count; stale uncommitted changes do not hold a close\"}\n", checks);
}

#else
#if defined(GAME_ALC) || defined(GAME_EOW) || defined(GAME_XCX)
    printf("{\"status\":\"pass\",\"probe\":\"probe-save\",\"checks\":%u,\"scope\":\"save-in-progress state (runtime_fs_save_busy) through open / write / close / create / rename / delete / commit on a save mount; reads and temporary storage do not count; stale uncommitted changes do not hold a close\"}\n", checks);
}

#elif defined(GAME_DREAD)
    printf("{\"status\":\"pass\",\"probe\":\"probe-save\",\"checks\":%u,\"scope\":\"save-in-progress state (runtime_fs_save_busy) through open / write / close / create / rename / delete / commit on a save mount; reads and temporary storage do not count; stale uncommitted changes do not hold a close\"}\n", checks);
}

/* TOTK_FS_LOG: the result of each save-side path operation as well (a game may quit on one it cannot handle). */
static int fs_result_log(void) { static int on = -1; if (on < 0) on = getenv("TOTK_FS_LOG") != NULL; return on; }
static unsigned logged(const char *op, const char *path, unsigned r) { if (fs_result_log() && path && !runtime_romfs_owns(path)) fprintf(stderr, "[totk-fs] %s %s -> %#x\n", op, path, r); return r; }
static unsigned log_open_file(uint64_t *out, const char *path, int mode) { return logged("OpenFile", path, open_file(out, path, mode)); }
static unsigned log_create_file(const char *path, int64_t size) { return logged("CreateFile", path, create_file(path, size)); }
static unsigned log_delete_file(const char *path) { return logged("DeleteFile", path, delete_file(path)); }
static unsigned log_rename_file(const char *from, const char *to) { return logged("RenameFile", from, rename_file(from, to)); }
static unsigned log_create_directory(const char *path) { return logged("CreateDirectory", path, create_directory(path)); }
static unsigned log_open_directory(uint64_t *out, const char *path, int mode) { return logged("OpenDirectory", path, open_directory(out, path, mode)); }
static unsigned log_commit(const char *name) { return logged("Commit", name, commit(name)); }
#else
#if defined(GAME_ACNH)
    printf("{\"status\":\"pass\",\"probe\":\"probe-save\",\"checks\":%u,\"scope\":\"save-in-progress state (runtime_fs_save_busy) through open / write / close / create / rename / delete / commit on a save mount; reads and temporary storage do not count; stale uncommitted changes do not hold a close; commit with options, device save size and extension, restore flag, directory rename and entry count\"}\n", checks);
}

static unsigned mount_device_save(const char *name) {
    ready();
    return mount_add(name, M_SAVE, save_root);
}
static unsigned mount_device_save_app(const char *name, uint64_t app_id) {
    (void)app_id;
    ready();
    return mount_add(name, M_SAVE, save_root);
}
static unsigned clean_directory(const char *path) {
    char p[1100]; unsigned r = save_change_path(path, p, sizeof p); if (r) return r;
    DIR *d = opendir(p); if (!d) return R_PATH_NOT_FOUND;
    struct dirent *e; char child[2048];
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(child, sizeof child, "%s/%s", p, e->d_name);
        if (e->d_type == DT_DIR) remove_tree(child); else unlink(child);
    }
    closedir(d);
    return 0;
}
static unsigned commit_multi(const char *const *names, int count) {
    ready();
    unsigned res = 0;
    for (int i = 0; i < count; i++) {
        unsigned r = commit(names[i]);
        if (r) res = r;
    }
    return res;
}
/* Commit with options (Animal Crossing 3.0.1): the options only concern the system's journal; the same flush. */
static unsigned commit_option(const char *name, const void *option) { (void)option; return commit(name); }
/* The device save's size. Animal Crossing (2.0 and later) reads it and grows it with ExtendDeviceSaveData before it
   saves more (its NACP: 0x6f00000 bytes and as much journal at the start, up to 0x24000000 each). Host files have no
   fixed size, so the size the game asked for is only remembered (device-save-size.txt in the profile folder) and
   reported back; it starts at the NACP's size, as a new save on a console does. */
static void device_save_size_path(char *out, size_t cap) { ready(); snprintf(out, cap, "%s/device-save-size.txt", profile); }
static void device_save_size_read(int64_t *size, int64_t *journal) {
    char p[1100]; device_save_size_path(p, sizeof p); *size = *journal = DEVICE_SAVE_START;
    FILE *f = fopen(p, "r"); long long a, b;
    if (f) { if (fscanf(f, "%lld %lld", &a, &b) == 2 && a >= DEVICE_SAVE_START && b >= DEVICE_SAVE_START && a <= DEVICE_SAVE_MAX && b <= DEVICE_SAVE_MAX) { *size = a; *journal = b; } fclose(f); }
}
static unsigned device_save_size(int64_t *size, int64_t *journal) {
    if (!size || !journal) return R_INVALID_ARGUMENT;
    device_save_size_read(size, journal);
    static int once; if (!once++) fprintf(stderr, "[totk] device save size %#llx, journal %#llx\n", (long long)*size, (long long)*journal);
    return 0;
}
static unsigned extend_device_save(int64_t size, int64_t journal) {
    int64_t now, now_journal; device_save_size_read(&now, &now_journal);
    if (size < now || journal < now_journal || size > DEVICE_SAVE_MAX || journal > DEVICE_SAVE_MAX) {
        fprintf(stderr, "[totk] device save extension to %#llx / %#llx refused (now %#llx / %#llx, at most %#x)\n",
                (long long)size, (long long)journal, (long long)now, (long long)now_journal, DEVICE_SAVE_MAX);
        return R_INVALID_ARGUMENT;
    }
    char p[1100], t[1200]; device_save_size_path(p, sizeof p); snprintf(t, sizeof t, "%s.tmp", p);
    FILE *f = fopen(t, "w"); int ok = f && fprintf(f, "%lld %lld\n", (long long)size, (long long)journal) > 0;
    if (f && fclose(f)) ok = 0;
    if (!ok || rename(t, p)) { unlink(t); fprintf(stderr, "[totk] device save size could not be recorded in %s\n", p); return R_INVALID_ARGUMENT; }
    fprintf(stderr, "[totk] device save extended to %#llx, journal %#llx\n", (long long)size, (long long)journal);
    return 0;
}
/* Saves restored from a backup on a console are flagged; never here. */
static unsigned restore_flag(bool *out, const char *mount) { (void)mount; if (!out) return R_INVALID_ARGUMENT; *out = false; return 0; }
static unsigned rename_directory(const char *from, const char *to) {
    char a[1100], b[1100]; unsigned r = save_change_path(from, a, sizeof a); if (!r) r = host_path(to, b, sizeof b); if (r) return r;
    struct stat st; if (stat(a, &st) || !S_ISDIR(st.st_mode)) return R_PATH_NOT_FOUND;
    if (!stat(b, &st)) return R_ALREADY_EXISTS;
    return rename(a, b) ? errno_result() : 0;
}
/* The entries a directory handle lists (its mode: directories, files or both), without moving its read position. */
static unsigned directory_entry_count(int64_t *out, uint64_t h) {
    if (h < DIR_BASE || h >= DIR_BASE + NDIRS || !out) return R_INVALID_ARGUMENT;
    pthread_mutex_lock(&lock); Dir d = dirs[h - DIR_BASE]; pthread_mutex_unlock(&lock);
    if (d.rom) { *out = d.nrom; return 0; }
    if (!d.dir) return R_INVALID_ARGUMENT;
    DIR *again = opendir(d.path); if (!again) return errno_result();
    int64_t n = 0; struct dirent *e;
    while ((e = readdir(again))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || strlen(e->d_name) > 768) continue;
        char child[2048]; snprintf(child, sizeof child, "%s/%s", d.path, e->d_name); struct stat st; if (stat(child, &st)) continue;
        if (d.mode & (S_ISDIR(st.st_mode) ? 1 : 2)) n++;
    }
    closedir(again); *out = n; return 0;
}
static unsigned mount_rom(const char *name, void *cache, size_t cache_size) {
    (void)name; (void)cache; (void)cache_size;
    return 0;
}
static unsigned query_mount_rom(size_t *out) {
    if (out) *out = 0;
    return 0;
}
static unsigned mount_aoc(const char *name, int index, void *cache, size_t cache_size) {
    (void)cache; (void)cache_size;
    if (!name || strlen(name) >= 32) return R_INVALID_ARGUMENT;
    char prefix[40]; snprintf(prefix, sizeof prefix, "%s:/", name);
    if (runtime_romfs_owns(prefix)) return R_ALREADY_EXISTS;
    pthread_mutex_lock(&lock); int exists = 0;
    for (unsigned i = 0; i < 16; i++) if (mounts[i].kind && !strcmp(name, mounts[i].name)) exists = 1;
    unsigned result = exists ? R_ALREADY_EXISTS : runtime_dlc_mount(name, index);
    pthread_mutex_unlock(&lock); return result;
}
static unsigned query_mount_aoc(size_t *out, int index) {
    if (!out) return R_INVALID_ARGUMENT;
    if (!runtime_dlc_has(index)) return R_TARGET_NOT_FOUND;
    *out = 0;
    return 0;
}
static unsigned mount_system_data(const char *name, uint64_t data_id, void *cache, size_t cache_size) {
    (void)name; (void)data_id; (void)cache; (void)cache_size;
    return 0;
}
static unsigned mount_system_data_simple(const char *name, uint64_t data_id) {
    (void)name; (void)data_id;
    return 0;
}
static unsigned query_mount_system_data(size_t *out, uint64_t data_id) {
    (void)data_id;
    if (out) *out = 0;
    return 0;
#else
    printf("{\"status\":\"pass\",\"probe\":\"probe-save\",\"checks\":%u,\"scope\":\"save-in-progress state (runtime_fs_save_busy) through open / write / close / create / rename / delete / commit on a save mount; reads and temporary storage do not count; stale uncommitted changes do not hold a close\"}\n", checks);
#endif
}

#endif
#endif
#endif
void *runtime_fs_host_override(const char *name) {
    static const struct { const char *name; void *fn; } map[] = {
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
        {"_ZN2nn2fs9IsMountedEPKc", is_mounted},
#endif
#if defined(GAME_MVDK) || defined(GAME_WONDER)
        {"_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci", open_file}, {"_ZN2nn2fs11GetFileSizeEPlNS0_10FileHandleE", file_size}, BOTW_AOC_TABLE
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI)
        {"_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci", open_file}, {"_ZN2nn2fs11GetFileSizeEPlNS0_10FileHandleE", file_size},
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
        {"_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci", open_file}, {"_ZN2nn2fs11GetFileSizeEPlNS0_10FileHandleE", file_size},
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
        {"_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci", open_file}, {"_ZN2nn2fs11GetFileSizeEPlNS0_10FileHandleE", file_size}, BOTW_AOC_TABLE
#else
#if defined(GAME_ALC) || defined(GAME_EOW) || defined(GAME_XCX)
        {"_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci", open_file}, {"_ZN2nn2fs11GetFileSizeEPlNS0_10FileHandleE", file_size},
#elif defined(GAME_DREAD)
        {"_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci", log_open_file}, {"_ZN2nn2fs11GetFileSizeEPlNS0_10FileHandleE", file_size},
#else
#if defined(GAME_ACNH)
        {"_ZN2nn2fs19MountDeviceSaveDataEPKc", mount_device_save},
        {"_ZN2nn2fs19MountDeviceSaveDataEPKcNS_3ncm13ApplicationIdE", mount_device_save_app},
        {"_ZN2nn2fs25CleanDirectoryRecursivelyEPKc", clean_directory},
        {"_ZN2nn2fs6CommitEPKPKci", commit_multi},
        {"_ZN2nn2fs6CommitEPKcRKNS0_12CommitOptionE", commit_option},
        {"_ZN2nn2fs21GetDeviceSaveDataSizeEPlS1_", device_save_size},
        {"_ZN2nn2fs20ExtendDeviceSaveDataEll", extend_device_save},
        {"_ZN2nn2fs22GetSaveDataRestoreFlagEPbPKc", restore_flag},
        {"_ZN2nn2fs15RenameDirectoryEPKcS2_", rename_directory},
        {"_ZN2nn2fs22GetDirectoryEntryCountEPlNS0_15DirectoryHandleE", directory_entry_count},
        {"_ZN2nn2fs8MountRomEPKcPvm", mount_rom},
        {"_ZN2nn2fs22QueryMountRomCacheSizeEPm", query_mount_rom},
        {"_ZN2nn2fs17MountAddOnContentEPKciPvm", mount_aoc},
        {"_ZN2nn2fs31QueryMountAddOnContentCacheSizeEPmi", query_mount_aoc},
        {"_ZN2nn2fs15MountSystemDataEPKcNS_3ncm12SystemDataIdEPvm", mount_system_data},
        {"_ZN2nn2fs15MountSystemDataEPKcNS_3ncm12SystemDataIdE", mount_system_data_simple},
        {"_ZN2nn2fs29QueryMountSystemDataCacheSizeEPmNS_3ncm12SystemDataIdE", query_mount_system_data},
#endif
        {"_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci", open_file}, {"_ZN2nn2fs11GetFileSizeEPlNS0_10FileHandleE", file_size},
#endif
#endif
#endif
        {"_ZN2nn2fs9CloseFileENS0_10FileHandleE", close_file}, {"_ZN2nn2fs12GetEntryTypeEPNS0_18DirectoryEntryTypeEPKc", entry_type},
        {"_ZN2nn2fs8ReadFileEPmNS0_10FileHandleElPvm", read_file}, {"_ZN2nn2fs8ReadFileEPmNS0_10FileHandleElPvmRKNS0_10ReadOptionE", read_options},
        {"_ZN2nn2fs8ReadFileENS0_10FileHandleElPvm", read_exact},
        {"_ZN2nn2fs9WriteFileENS0_10FileHandleElPKvmRKNS0_11WriteOptionE", write_file},
        {"_ZN2nn2fs11SetFileSizeENS0_10FileHandleEl", set_file_size}, {"_ZN2nn2fs9FlushFileENS0_10FileHandleE", flush_file},
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
        {"_ZN2nn2fs10CreateFileEPKcl", create_file}, {"_ZN2nn2fs10DeleteFileEPKc", delete_file}, {"_ZN2nn2fs10RenameFileEPKcS2_", rename_file},
        {"_ZN2nn2fs15CreateDirectoryEPKc", create_directory}, {"_ZN2nn2fs26DeleteDirectoryRecursivelyEPKc", delete_recursive},
        {"_ZN2nn2fs13OpenDirectoryEPNS0_15DirectoryHandleEPKci", open_directory},
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
        {"_ZN2nn2fs10CreateFileEPKcl", create_file}, {"_ZN2nn2fs10DeleteFileEPKc", delete_file}, {"_ZN2nn2fs10RenameFileEPKcS2_", rename_file},
        {"_ZN2nn2fs15CreateDirectoryEPKc", create_directory}, {"_ZN2nn2fs26DeleteDirectoryRecursivelyEPKc", delete_recursive},
        {"_ZN2nn2fs13OpenDirectoryEPNS0_15DirectoryHandleEPKci", open_directory},
#else
#if defined(GAME_DREAD)
        {"_ZN2nn2fs10CreateFileEPKcl", log_create_file}, {"_ZN2nn2fs10DeleteFileEPKc", log_delete_file}, {"_ZN2nn2fs10RenameFileEPKcS2_", log_rename_file},
        {"_ZN2nn2fs15CreateDirectoryEPKc", log_create_directory}, {"_ZN2nn2fs26DeleteDirectoryRecursivelyEPKc", delete_recursive},
        {"_ZN2nn2fs15DeleteDirectoryEPKc", delete_directory}, {"_ZN2nn2fs12SetAllocatorEPFPvmEPFvS1_mE", set_allocator},   /* Metroid Dread */
        {"_ZN2nn2fs13OpenDirectoryEPNS0_15DirectoryHandleEPKci", log_open_directory},
#elif defined(GAME_EOW)
        {"_ZN2nn2fs10CreateFileEPKcl", create_file}, {"_ZN2nn2fs10DeleteFileEPKc", delete_file}, {"_ZN2nn2fs10RenameFileEPKcS2_", rename_file},
        {"_ZN2nn2fs15CreateDirectoryEPKc", create_directory}, {"_ZN2nn2fs26DeleteDirectoryRecursivelyEPKc", delete_recursive}, {"_ZN2nn2fs25CleanDirectoryRecursivelyEPKc", clean_recursive},
        {"_ZN2nn2fs13OpenDirectoryEPNS0_15DirectoryHandleEPKci", open_directory},
#else
        {"_ZN2nn2fs10CreateFileEPKcl", create_file}, {"_ZN2nn2fs10DeleteFileEPKc", delete_file}, {"_ZN2nn2fs10RenameFileEPKcS2_", rename_file},
        {"_ZN2nn2fs15CreateDirectoryEPKc", create_directory}, {"_ZN2nn2fs26DeleteDirectoryRecursivelyEPKc", delete_recursive},
        {"_ZN2nn2fs13OpenDirectoryEPNS0_15DirectoryHandleEPKci", open_directory},
#endif
#endif
#endif
        {"_ZN2nn2fs13ReadDirectoryEPlPNS0_14DirectoryEntryENS0_15DirectoryHandleEl", read_directory},
        {"_ZN2nn2fs14CloseDirectoryENS0_15DirectoryHandleE", close_directory},
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
#if defined(GAME_MK8DX)
#else
#if defined(GAME_W3)
        /* The Witcher 3 (nnMain+0xac) gives the SDK a file data cache first; the host reads the RomFS image itself, so the
           cache is not used (as games/xc3, ori, ot0 and pokesv answer it). */
        {"_ZN2nn2fs25EnableGlobalFileDataCacheEPvm", enable_file_data_cache},
        {"_ZN2nn2fs26DisableGlobalFileDataCacheEv", disable_file_data_cache},
#endif
#endif
#endif
#endif
#endif
#endif
        {"_ZN2nn2fs13MountSaveDataEPKcRKNS_7account3UidE", mount_save},
        {"_ZN2nn2fs21MountSaveDataReadOnlyEPKcNS_13ApplicationIdERKNS_7account3UidE", mount_save_ro},
        {"_ZN2nn2fs18IsSaveDataExistingENS_13ApplicationIdERKNS_7account3UidE", save_exists},
#if defined(GAME_MVDK) || defined(GAME_WONDER)
        {"_ZN2nn2fs18IsSaveDataExistingERKNS_7account3UidE", own_save_exists}, {"_ZN2nn2fs14EnsureSaveDataERKNS_7account3UidE", ensure_save},
        {"_ZN2nn2fs25GetCurrentThreadFsContextEv", get_fs_context}, {"_ZN2nn2fs25SetCurrentThreadFsContextEPKNS0_9FsContextE", set_fs_context},
        {"_ZN2nn2fs21MountTemporaryStorageEPKc", mount_temp}, {"_ZN2nn2fs7UnmountEPKc", unmount}, {"_ZN2nn2fs6CommitEPKc", commit},
#ifdef GAME_BOTW
        {"_ZN2nn2fs14CommitSaveDataEPKc", commit},   /* SDK 7 (Breath of the Wild 1.6.0) */
#endif
       
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI)
        {"_ZN2nn2fs21MountTemporaryStorageEPKc", mount_temp}, {"_ZN2nn2fs7UnmountEPKc", unmount}, {"_ZN2nn2fs6CommitEPKc", commit},
#else
#if defined(GAME_OT0) || defined(GAME_PLA)
        {"_ZN2nn2fs21MountTemporaryStorageEPKc", mount_temp}, {"_ZN2nn2fs7UnmountEPKc", unmount}, {"_ZN2nn2fs6CommitEPKc", commit},
        {"_ZN2nn2fs14CommitSaveDataEPKc", commit}, {"_ZN2nn2fs14EnsureSaveDataERKNS_7account3UidE", ensure_save},   /* Bayonetta 3 */
#elif defined(GAME_PSV) || defined(GAME_XC3)
        {"_ZN2nn2fs18IsSaveDataExistingERKNS_7account3UidE", own_save_exists},
        {"_ZN2nn2fs18IsSaveDataExistingEPbRKNS_7account3UidE", own_save_exists_out},   /* Xenoblade Chronicles 3 */
        {"_ZN2nn2fs21MountTemporaryStorageEPKc", mount_temp}, {"_ZN2nn2fs7UnmountEPKc", unmount}, {"_ZN2nn2fs6CommitEPKc", commit},
        {"_ZN2nn2fs14CommitSaveDataEPKc", commit}, {"_ZN2nn2fs14EnsureSaveDataERKNS_7account3UidE", ensure_save},   /* Bayonetta 3 */
#elif defined(GAME_SSBU)
        {"_ZN2nn2fs21MountTemporaryStorageEPKc", mount_temp}, {"_ZN2nn2fs7UnmountEPKc", unmount}, {"_ZN2nn2fs6CommitEPKc", commit},
        {"_ZN2nn2fs14CommitSaveDataEPKc", commit},   /* SDK 7 (Breath of the Wild 1.6.0) */
        {"_ZN2nn2fs14EnsureSaveDataERKNS_7account3UidE", ensure_save},   /* Super Mario Odyssey 1.4.1 */
        {"_ZN2nn2fs12SetAllocatorEPFPvmEPFvS1_mE", set_allocator}, {"_ZN2nn2fs15DeleteDirectoryEPKc", delete_directory},   /* Smash 13.0.2 */
        {"_ZN2nn2fs18IsSaveDataExistingERKNS_7account3UidE", save_exists_own}, {"_ZN2nn2fs17MountCacheStorageEPKc", mount_cache_first},
        {"_ZN2nn2fs15GetSaveDataSizeEPlS1_RKNS_7account3UidE", save_data_size},
        {"_ZN2nn2fs22GetDirectoryEntryCountEPlNS0_15DirectoryHandleE", directory_entry_count},
       
#elif defined(GAME_TMNT)
        {"_ZN2nn2fs21MountTemporaryStorageEPKc", mount_temp}, {"_ZN2nn2fs7UnmountEPKc", unmount}, {"_ZN2nn2fs6CommitEPKc", commit},
        {"_ZN2nn2fs14CommitSaveDataEPKc", commit},   /* SDK 7 (Breath of the Wild 1.6.0) */
        {"_ZN2nn2fs14EnsureSaveDataERKNS_7account3UidE", ensure_save},   /* Super Mario Odyssey 1.4.1 */
        {"_ZN2nn2fs12SetAllocatorEPFPvmEPFvS1_mE", set_allocator}, {"_ZN2nn2fs15DeleteDirectoryEPKc", delete_directory},   /* Smash 13.0.2 */
        {"_ZN2nn2fs18IsSaveDataExistingERKNS_7account3UidE", save_exists_own}, {"_ZN2nn2fs17MountCacheStorageEPKc", mount_cache_first},
        {"_ZN2nn2fs15GetSaveDataSizeEPlS1_RKNS_7account3UidE", save_data_size},
        {"_ZN2nn2fs22GetDirectoryEntryCountEPlNS0_15DirectoryHandleE", directory_entry_count},

#else
#if defined(GAME_ALC)
        {"_ZN2nn2fs21MountTemporaryStorageEPKc", mount_temp}, {"_ZN2nn2fs7UnmountEPKc", unmount}, {"_ZN2nn2fs6CommitEPKc", commit},
        {"_ZN2nn2fs14CommitSaveDataEPKc", commit}, {"_ZN2nn2fs14EnsureSaveDataERKNS_7account3UidE", ensure_save},   /* Astral Chain */
#elif defined(GAME_DREAD)
        {"_ZN2nn2fs21MountTemporaryStorageEPKc", mount_temp}, {"_ZN2nn2fs7UnmountEPKc", unmount}, {"_ZN2nn2fs6CommitEPKc", log_commit},
        {"_ZN2nn2fs14CommitSaveDataEPKc", log_commit}, {"_ZN2nn2fs14EnsureSaveDataERKNS_7account3UidE", ensure_save},   /* Bayonetta 3 */
#elif defined(GAME_XCX)
        {"_ZN2nn2fs18IsSaveDataExistingERKNS_7account3UidE", current_save_exists},
        {"_ZN2nn2fs18IsSaveDataExistingEPbRKNS_7account3UidE", current_save_exists_result},
        {"_ZN2nn2fs21MountTemporaryStorageEPKc", mount_temp}, {"_ZN2nn2fs7UnmountEPKc", unmount}, {"_ZN2nn2fs6CommitEPKc", commit},
        {"_ZN2nn2fs14CommitSaveDataEPKc", commit}, {"_ZN2nn2fs14EnsureSaveDataERKNS_7account3UidE", ensure_save},   /* Bayonetta 3 */
#else
        {"_ZN2nn2fs21MountTemporaryStorageEPKc", mount_temp}, {"_ZN2nn2fs7UnmountEPKc", unmount}, {"_ZN2nn2fs6CommitEPKc", commit},
        {"_ZN2nn2fs14CommitSaveDataEPKc", commit}, {"_ZN2nn2fs14EnsureSaveDataERKNS_7account3UidE", ensure_save},   /* Bayonetta 3 */
#endif
#endif
#endif
        {"_ZN2nn2fs18CreateCacheStorageEill", create_cache}, {"_ZN2nn2fs18DeleteCacheStorageEi", delete_cache},
        {"_ZN2nn2fs17MountCacheStorageEPKci", mount_cache},
        {"_ZN2nn2fs20OpenCacheStorageListEPNS0_22CacheStorageListHandleE", open_cache_list},
        {"_ZN2nn2fs20ReadCacheStorageListEPiPNS0_16CacheStorageInfoENS0_22CacheStorageListHandleEi", read_cache_list},
        {"_ZN2nn2fs21CloseCacheStorageListENS0_22CacheStorageListHandleE", close_cache_list},
        {"_ZN2nn2fs26SetPriorityOnCurrentThreadENS0_8PriorityE", set_priority},
#if defined(GAME_MVDK) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#elif defined(GAME_LM3)
        {"_ZN2nn2fs18IsSaveDataExistingERKNS_7account3UidE", save_exists_own}, {"_ZN2nn2fs14EnsureSaveDataERKNS_7account3UidE", ensure_save},
        {"_ZN2nn2fs12SetAllocatorEPFPvmEPFvS1_mE", set_allocator},
#elif defined(GAME_ORI)
        {"_ZN2nn2fs18IsSaveDataExistingERKNS_7account3UidE", save_exists_own}, {"_ZN2nn2fs14EnsureSaveDataERKNS_7account3UidE", ensure_save},
        {"_ZN2nn2fs12SetAllocatorEPFPvmEPFvS1_mE", set_allocator},
        {"_ZN2nn2fs25EnableGlobalFileDataCacheEPvm", enable_file_data_cache},
        {"_ZN2nn2fs22GetDirectoryEntryCountEPlNS0_15DirectoryHandleE", directory_entry_count},
        {"_ZN2nn2fs15DeleteDirectoryEPKc", delete_directory}, {"_ZN2nn2fs15RenameDirectoryEPKcS2_", rename_directory},
        {"_ZN2nn2fs25CleanDirectoryRecursivelyEPKc", clean_directory},
        {"_ZN2nn2fs8ReadFileENS0_10FileHandleElPvmRKNS0_10ReadOptionE", read_exact_options},
        {"_ZN2nn2fs15GetFileOpenModeENS0_10FileHandleE", file_open_mode}, {"_ZN2nn2fs6CommitEPKPKci", commit_many},
        {"_ZN2nn2fs16GetFreeSpaceSizeEPlPKc", free_space},
        {"_ZN2nn2fs20GetRamDiskBufferSizeEm", ram_disk_buffer_size}, {"_ZN2nn2fs12MountRamDiskEPKcPvm", mount_ram_disk},
        {"_ZN2nn2fs31QueryMountAddOnContentCacheSizeEPmi", aoc_cache_size}, {"_ZN2nn2fs17MountAddOnContentEPKciPvm", mount_aoc},
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_XC3)
        {"_ZN2nn2fs12SetAllocatorEPFPvmEPFvS1_mE", set_allocator},
        {"_ZN2nn2fs25EnableGlobalFileDataCacheEPvm", enable_file_data_cache},
        {"_ZN2nn2fs18GetSaveDataSizeMaxEPlS1_", save_size_max},
        {"_ZN2nn2fs14ExtendSaveDataERKNS_7account3UidEll", extend_save},
        {"_ZN2nn2fs16GetFreeSpaceSizeEPlPKc", free_space},
        {"_ZN2nn2fs22GetDirectoryEntryCountEPlNS0_15DirectoryHandleE", directory_entry_count},
        {"_ZN2nn2fs17MountCacheStorageEPKc", mount_cache_first},
        {"_ZN2nn2fs19GetCacheStorageSizeEPlS1_i", cache_size},
        {"_ZN2nn2fs31QueryMountAddOnContentCacheSizeEPmi", aoc_cache_size},
        {"_ZN2nn2fs17MountAddOnContentEPKciPvm", mount_aoc},
#elif defined(GAME_PLA)
        /* PLA: fs state is per-thread via FsContext; the SDK's real implementation would open fsp-srv. */
        {"_ZN2nn2fs25GetCurrentThreadFsContextEv", fs_context_get},
        {"_ZN2nn2fs25SetCurrentThreadFsContextEPKNS0_9FsContextE", fs_context_set},
        {"_ZN2nn2fs12SetAllocatorEPFPvmEPFvS1_mE", fs_set_allocator},
        {"_ZN2nn2fs18IsSaveDataExistingERKNS_7account3UidE", save_exists_uid},
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
        {"_ZN2nn2fs6detail18IsEnabledAccessLogEv", access_log_off}, {"_ZN2nn2fs6detail18IsEnabledAccessLogEj", access_log_off},
#else
#if defined(GAME_ALC) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
        {"_ZN2nn2fs12SetAllocatorEPFPvmEPFvS1_mE", set_fs_allocator},
        {"_ZN2nn2fs6detail18IsEnabledAccessLogEv", access_log_disabled},
        {"_ZN2nn2fs6detail18IsEnabledAccessLogEj", access_log_disabled},
        {"_ZN2nn2fs6detail24IsEnabledHandleAccessLogEPKv", handle_access_log_disabled},
#else
#if defined(GAME_MK8DX)
        /* Mario Kart 8 Deluxe (SDK 4.4) */
        {"_ZN2nn2fs19MountDeviceSaveDataEPKc", mount_device_save},
        {"_ZN2nn2fs18IsSaveDataExistingERKNS_7account3UidE", save_exists_uid},
        {"_ZN2nn2fs31QueryMountAddOnContentCacheSizeEPmi", aoc_cache_size}, {"_ZN2nn2fs17MountAddOnContentEPKciPvm", mount_aoc},
        {"_ZN2nn2fs29QueryMountSystemDataCacheSizeEPmNS_3ncm12SystemDataIdE", sysdata_cache_size},
        {"_ZN2nn2fs15MountSystemDataEPKcNS_3ncm12SystemDataIdEPvm", mount_sysdata},
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
        /* Mario Kart 8 Deluxe (SDK 4.4) */
        {"_ZN2nn2fs19MountDeviceSaveDataEPKc", mount_device_save},
        {"_ZN2nn2fs18IsSaveDataExistingERKNS_7account3UidE", save_exists_uid},
        {"_ZN2nn2fs31QueryMountAddOnContentCacheSizeEPmi", aoc_cache_size}, {"_ZN2nn2fs17MountAddOnContentEPKciPvm", mount_aoc},
        {"_ZN2nn2fs29QueryMountSystemDataCacheSizeEPmNS_3ncm12SystemDataIdE", sysdata_cache_size},
        {"_ZN2nn2fs15MountSystemDataEPKcNS_3ncm12SystemDataIdEPvm", mount_sysdata},
        /* Red Dead Redemption (SDK 15.3.2) */
        {"_ZN2nn2fs12SetAllocatorEPFPvmEPFvS1_mE", set_allocator},
        {"_ZN2nn2fs32EnableDefaultGlobalFileDataCacheEPvm", enable_global_file_cache},
        {"_ZN2nn2fs15DeleteDirectoryEPKc", delete_directory},
        {"_ZN2nn2fs22GetDirectoryEntryCountEPlNS0_15DirectoryHandleE", directory_entry_count},
        {"_ZN2nn2fs15GetSaveDataSizeEPlS1_RKNS_7account3UidE", save_data_size},
#endif
#endif
#endif
#endif
#endif
#endif
    };
    for (size_t i = 0; i < sizeof map / sizeof *map; i++) if (!strcmp(name, map[i].name)) return map[i].fn;
    return NULL;
}
