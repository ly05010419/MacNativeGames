/* nn::fs host implementation for the functions main imports. RomFS paths and handles go to the
   verified read-only backend (romfs.c); save, temporary and cache storage are host directories under
   the profile directory. Application save data is created on first start, as the system launcher does
   for titles that declare save data. Writes reach the host file immediately; Commit flushes them.
   Because of that, quitting in the middle of a save (the game writes several files, then commits) would leave a slot half
   written: runtime_fs_save_busy tells the window close to wait until the save is done (runtime/frontend.m). */
#include "autoload.h"
#include "runtime.h"
#include "fs_host.h"
#include "handle_close.h"   /* the closes of files and directories (PR #2564) */
#include "game_version.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <sys/stat.h>
#include <unistd.h>

#define R_PATH_NOT_FOUND 0x202u
#define R_ALREADY_EXISTS 0x402u
#define R_NOT_EMPTY 0x1002u
#define R_TARGET_NOT_FOUND 0x7d402u
#define R_INVALID_ARGUMENT 0x2ee202u
#define R_INVALID_PATH 0x2ee602u
#define R_OPEN_MODE 0x307402u
#define R_APPEND_REQUIRED 0x2f5e02u
#ifdef GAME_BOTW
#define TOTK_APPLICATION_ID 0x01007ef00011e000ULL   /* Breath of the Wild: its own save data is the one that exists */
#elif defined(GAME_NS2)
#define TOTK_APPLICATION_ID GAME_TITLE_ID   /* a Switch 2 game (game_version.h) */
#else
#define TOTK_APPLICATION_ID 0x0100f2c0115b6000ULL
#endif
enum { M_FREE, M_SAVE, M_TEMP, M_CACHE };
enum { OPEN_READ = 1, OPEN_WRITE = 2, OPEN_APPEND = 4 };
#define FILE_BASE 0x200000000ULL
#define DIR_BASE 0x300000000ULL
#define NFILES 1024
#define NDIRS 256

typedef struct { int kind; char name[32]; char root[1024]; } Mount;
typedef struct { int fd, mode, save; } File;   /* save: on a save-data mount (counts for runtime_fs_save_busy) */
typedef struct { DIR *dir; char path[1024]; int mode; } Dir;
static Mount mounts[16];
static File files[NFILES];
/* Whether each file slot is open, and what each file and directory slot last held (handle_close.h): a host file can
   have descriptor 0, so a free file slot is not "fd 0". */
static HandleNote file_notes[NFILES], dir_notes[NDIRS];
static Dir dirs[NDIRS];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static char profile[1024], save_root[1024], device_save_root[1024];
static int use_dm_save;
static pthread_once_t once = PTHREAD_ONCE_INIT;

static void need(int c, const char *m) { if (!c) runtime_fail(m); }

/* Save in progress: a save-data file open for writing, or save data changed in the last 3 s and not committed yet (TOTK
   writes a slot's files back to back and then commits; between the files nothing is open for a moment). */
static _Atomic int save_writers, save_dirty;
static _Atomic uint64_t save_changed_ns;
static void save_touched(void) { atomic_store(&save_changed_ns, runtime_now_ns()); atomic_store(&save_dirty, 1); }
int runtime_fs_save_busy(void) {
    if (atomic_load(&save_writers) > 0) return 1;
    return atomic_load(&save_dirty) && runtime_now_ns() - atomic_load(&save_changed_ns) < 3000000000ull;
}
static void make_dir(const char *p) { if (mkdir(p, 0700) && errno != EEXIST) runtime_fail("create profile storage directory"); }
static void make_one_dir(const char *path) {
    struct stat st;
    if (!stat(path, &st)) {
        if (!S_ISDIR(st.st_mode)) runtime_fail("create save directory");
        return;
    }
    if (mkdir(path, 0700) && errno != EEXIST) runtime_fail("create save directory");
}
static void make_dir_tree(const char *path) {
    char tmp[1024];
    need(snprintf(tmp, sizeof tmp, "%s", path) < (int)sizeof tmp, "save directory path");
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') { *p = 0; make_one_dir(tmp); *p = '/'; }
    }
    make_one_dir(tmp);
}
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
/* cloud_save.m (the game binaries); the probes that link this file alone keep their saves local. */
__attribute__((weak)) void runtime_cloud_save_start(const char *save_dir, const char *profile_dir) { (void)save_dir; (void)profile_dir; }
__attribute__((weak)) void runtime_cloud_save_changed(void) {}
__attribute__((weak)) void runtime_cloud_save_quit(void) {}
static void init(void) {
    const char *dir = getenv("TOTK_PROFILE_DIR"); if (!dir) dir = "user-data";
    need(snprintf(profile, sizeof profile, "%s", dir) < (int)sizeof profile, "profile path");
    char p[1100]; make_dir(profile);
    snprintf(p, sizeof p, "%s/temp", profile); remove_tree(p); make_dir(p);
    snprintf(p, sizeof p, "%s/cache", profile); make_dir(p);
    const char *dm_save = getenv("DM_SAVE");
    if (dm_save && *dm_save) {
        use_dm_save = 1;
        need(snprintf(save_root, sizeof save_root, "%s", dm_save) < (int)sizeof save_root, "save path");
        size_t len = strlen(save_root);
        while (len > 1 && save_root[len - 1] == '/') save_root[--len] = 0;
        need(snprintf(device_save_root, sizeof device_save_root, "%s_device", save_root) < (int)sizeof device_save_root, "device save path");
        make_dir_tree(save_root);
        fprintf(stderr, "[totk] host save storage (DM_SAVE): %s\n", save_root);
    } else {
        use_dm_save = 0;
        device_save_root[0] = 0;
        uint64_t uid[2]; runtime_account_uid(uid);
        snprintf(p, sizeof p, "%s/save", profile); make_dir(p);
        need(snprintf(save_root, sizeof save_root, "%s/save/%016llx%016llx", profile, (unsigned long long)uid[1], (unsigned long long)uid[0]) < (int)sizeof save_root, "save path");
        make_dir(save_root);                                   /* launcher-style EnsureSaveData */
        fprintf(stderr, "[totk] host save storage: %s\n", save_root);
        runtime_cloud_save_start(save_root, profile);   /* the sync folder's copy, when it is newer, before the game reads a save */
    }
}
static void ready(void) { pthread_once(&once, init); }

/* ---------- mounts and paths ---------- */
static unsigned mount_add(const char *name, int kind, const char *root) {
    if (!name || !*name || strlen(name) >= 32 || strchr(name, ':') || strchr(name, '/')) return R_INVALID_ARGUMENT;
    pthread_mutex_lock(&lock);
    int slot = -1;
    for (int i = 0; i < 16; i++) { if (mounts[i].kind && !strcmp(mounts[i].name, name)) { pthread_mutex_unlock(&lock); return R_ALREADY_EXISTS; } if (!mounts[i].kind && slot < 0) slot = i; }
    if (slot < 0) runtime_fail("fs mount table full");
    mounts[slot].kind = kind; strcpy(mounts[slot].name, name); snprintf(mounts[slot].root, sizeof mounts[slot].root, "%s", root);
    pthread_mutex_unlock(&lock);
    fprintf(stderr, "[totk] fs mount %s: -> %s\n", name, root);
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
    const char *rest = colon + 1;
    for (const char *q = rest + 1; *q;) { const char *e = strchr(q, '/'); size_t len = e ? (size_t)(e - q) : strlen(q); if (!e && !len) break; if (!component_ok(q, len) || memchr(q, '\\', len)) return R_INVALID_PATH; q = e ? e + 1 : q + len; }
    if (snprintf(out, cap, "%s%s", root, rest) >= (int)cap) return R_INVALID_PATH;
    size_t L = strlen(out); while (L > strlen(root) && out[L - 1] == '/') out[--L] = 0;
    return 0;
}
static unsigned host_path(const char *path, char *out, size_t cap) { return host_path_kind(path, out, cap, NULL); }
/* A change to save data through a path (create, delete, rename, directories): marks the save as in progress. */
static unsigned save_change_path(const char *path, char *out, size_t cap) {
    int kind = M_FREE; unsigned r = host_path_kind(path, out, cap, &kind);
    if (!r && kind == M_SAVE) save_touched();
    return r;
}
static unsigned errno_result(void) { return errno == ENOENT || errno == ENOTDIR ? R_PATH_NOT_FOUND : errno == EEXIST ? R_ALREADY_EXISTS : errno == ENOTEMPTY ? R_NOT_EMPTY : R_INVALID_ARGUMENT; }

/* ---------- storage mounts ---------- */
static unsigned mount_save(const char *name, const uint64_t *uid) {
    ready(); uint64_t me[2]; runtime_account_uid(me);
    if (!uid || uid[0] != me[0] || uid[1] != me[1]) return R_TARGET_NOT_FOUND;
    return mount_add(name, M_SAVE, save_root);
}
static unsigned mount_device_save(const char *name) {   /* reached only with DM_SAVE (runtime_fs_host_override) */
    ready();
    if (!use_dm_save) return R_TARGET_NOT_FOUND;
    make_dir_tree(device_save_root);
    return mount_add(name, M_SAVE, device_save_root);
}
static unsigned char save_exists(uint64_t application, const uint64_t *uid) {
    ready(); uint64_t me[2]; runtime_account_uid(me);
    return application == TOTK_APPLICATION_ID && uid && uid[0] == me[0] && uid[1] == me[1];
}
/* Other titles' save data (e.g. data-link bonuses) is not present on this host. */
static unsigned mount_save_ro(const char *name, uint64_t application, const uint64_t *uid) {
    if (!save_exists(application, uid)) return R_TARGET_NOT_FOUND;
    return mount_add(name, M_SAVE, save_root);
}
/* The application's own save for a user, and EnsureSaveData on it (games/wonder's copy; Donkey Kong Bananza ensures its save at
   start): the local user's save storage always exists (ready() creates it); nobody else has one here. */
/* nn::fs::IsMounted: the host's mount table and the RomFS mount (Donkey Kong Bananza checks its mounts; from seedds/nxnative
   hle_fs.c, MIT). bool in w0. */
static unsigned is_mounted(const char *name) {
    if (!name || !*name || strlen(name) >= 32) return 0;
    char probe[40]; snprintf(probe, sizeof probe, "%s:", name);
    if (runtime_romfs_owns(probe)) return 1;
    pthread_mutex_lock(&lock); unsigned found = 0;
    for (int i = 0; i < 16; i++) if (mounts[i].kind && !strcmp(mounts[i].name, name)) found = 1;
    pthread_mutex_unlock(&lock); return found;
}
/* nn::fs::GetDirectoryEntryCount: the entries ReadDirectory would give, counted on a fresh listing of the same folder. */
static unsigned directory_entry_count(int64_t *count, uint64_t h) {
    if (runtime_romfs_dir_handle(h)) { int64_t n = runtime_romfs_dir_count(h); if (count) *count = n; return n < 0 ? R_INVALID_ARGUMENT : 0; }
    if (h < DIR_BASE || h >= DIR_BASE + NDIRS || !count) return R_INVALID_ARGUMENT;
    Dir *d = &dirs[h - DIR_BASE]; if (!d->dir) return R_INVALID_ARGUMENT;
    DIR *dir = opendir(d->path); if (!dir) return errno_result();
    int64_t n = 0; struct dirent *e;
    while ((e = readdir(dir))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || strlen(e->d_name) > 768) continue;
        char child[2048]; snprintf(child, sizeof child, "%s/%s", d->path, e->d_name); struct stat st; if (stat(child, &st)) continue;
        if (d->mode & (S_ISDIR(st.st_mode) ? 1 : 2)) n++;
    }
    closedir(dir); *count = n; return 0;
}
/* Save data sizes (Pokemon Pokopia asks before it writes, and extends when short): the host's save folder has no fixed size,
   so it reports room to spare and accepts every extension. */
#define HOST_SAVE_ROOM (1ULL << 30)
static unsigned free_space(int64_t *out, const char *path) { (void)path; if (!out) return R_INVALID_ARGUMENT; *out = (int64_t)(16ULL << 30); return 0; }
static unsigned save_data_size(int64_t *size, int64_t *journal, const uint64_t *uid) { (void)uid; if (size) *size = (int64_t)HOST_SAVE_ROOM; if (journal) *journal = (int64_t)HOST_SAVE_ROOM; return 0; }
static unsigned device_save_data_size(int64_t *size, int64_t *journal) { return save_data_size(size, journal, NULL); }
static unsigned save_data_size_max(int64_t *size, int64_t *journal) { if (size) *size = (int64_t)(4 * HOST_SAVE_ROOM); if (journal) *journal = (int64_t)(4 * HOST_SAVE_ROOM); return 0; }
static unsigned extend_save_data(const uint64_t *uid, int64_t size, int64_t journal) { (void)uid; (void)size; (void)journal; return 0; }
static unsigned extend_device_save_data(int64_t size, int64_t journal) { return extend_save_data(NULL, size, journal); }
/* The fs library's allocator (SDK 20): the host's file system allocates nothing from it. */
static void fs_allocator(void *alloc, void *dealloc) { (void)alloc; (void)dealloc; }
/* A thread's file system context (from games/wonder's copy of this file): kept per thread, never consulted by the host. */
typedef struct { uint8_t bytes[64]; } FsContext;
static const FsContext default_context;
static __thread const FsContext *thread_context;
static const FsContext *get_fs_context(void) { return thread_context ? thread_context : &default_context; }
static void set_fs_context(const FsContext *context) { thread_context = context; }
static unsigned char own_save_exists(const uint64_t *uid) { return save_exists(TOTK_APPLICATION_ID, uid); }
static unsigned ensure_save(const uint64_t *uid) { return own_save_exists(uid) ? 0 : R_TARGET_NOT_FOUND; }
static unsigned mount_temp(const char *name) { ready(); char p[1100]; snprintf(p, sizeof p, "%s/temp", profile); return mount_add(name, M_TEMP, p); }
static void cache_dir(int index, char *out, size_t cap) { snprintf(out, cap, "%s/cache/%d", profile, index); }
static unsigned create_cache(int index, int64_t size, int64_t journal) {
    ready(); if (index < 0 || size < 0 || journal < 0) return R_INVALID_ARGUMENT;
    char p[1100]; cache_dir(index, p, sizeof p);
    if (mkdir(p, 0700)) return errno == EEXIST ? R_ALREADY_EXISTS : errno_result();
    return 0;
}
static unsigned delete_cache(int index) { ready(); char p[1100]; cache_dir(index, p, sizeof p); return remove_tree(p) ? R_TARGET_NOT_FOUND : 0; }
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
static void unmount(const char *name) {
    pthread_mutex_lock(&lock);
    for (int i = 0; i < 16; i++) if (mounts[i].kind && !strcmp(mounts[i].name, name)) { mounts[i].kind = M_FREE; pthread_mutex_unlock(&lock); return; }
    pthread_mutex_unlock(&lock);
    BOTW_AOC_UNMOUNT(name) if (!runtime_romfs_owns(name)) runtime_fail("unmount of unknown fs mount");
}
static unsigned commit(const char *name) {
    pthread_mutex_lock(&lock); int found = 0, save = 0;
    for (int i = 0; i < 16; i++) if (mounts[i].kind && !strcmp(mounts[i].name, name)) { found = 1; save = mounts[i].kind == M_SAVE; }
    pthread_mutex_unlock(&lock);
    if (!found) return R_PATH_NOT_FOUND;
    for (int i = 0; i < NFILES; i++) { pthread_mutex_lock(&lock); int fd = file_notes[i].open ? files[i].fd : -1; pthread_mutex_unlock(&lock); if (fd >= 0) fcntl(fd, F_FULLFSYNC); }
    if (save && !(getenv("TOTK_PROBE_NEGATIVE") && atoi(getenv("TOTK_PROBE_NEGATIVE")) == 23)) atomic_store(&save_dirty, 0);   /* 23: probe-save's negative control */
    if (save && !use_dm_save) runtime_cloud_save_changed();   /* a complete save: copied to the sync folder shortly */
    return 0;
}

/* ---------- files ---------- */
static File *file_of(uint64_t h, int *fd, int *mode) {
    if (h < FILE_BASE || h >= FILE_BASE + NFILES) return NULL;
    pthread_mutex_lock(&lock); File *f = &files[h - FILE_BASE]; int v = file_notes[h - FILE_BASE].open; if (fd) *fd = f->fd; if (mode) *mode = f->mode; pthread_mutex_unlock(&lock);
    return v ? f : NULL;
}
void runtime_fs_log(const char *what, const char *path);
/* Fortune's Weave: per-handle read accounting for Map/Tex bntx archives — if only the header arrives while the
   texel data never does, the streaming read (not the parse) is what stops the model textures. */
static struct { uint64_t h; char path[80]; uint64_t total; } g_maptex_reads[16];
static int g_nmaptex;
static void maptex_note_open(uint64_t h, const char *path) {
    for (int k = 0; k < g_nmaptex; k++) if (g_maptex_reads[k].h == h) return;
    if (g_nmaptex >= 16) return;
    int k = g_nmaptex++;
    g_maptex_reads[k].h = h; g_maptex_reads[k].total = 0;
    const char *base = strrchr(path, '/'); snprintf(g_maptex_reads[k].path, sizeof g_maptex_reads[k].path, "%s", base ? base + 1 : path);
    fprintf(stderr, "[totk-fs] MAPTEX 追踪 %s (h=%llu)\n", g_maptex_reads[k].path, (unsigned long long)h);
}
static void maptex_note_read(uint64_t h, uint64_t done) {
    for (int k = 0; k < g_nmaptex; k++) if (g_maptex_reads[k].h == h) {
        uint64_t before = g_maptex_reads[k].total; g_maptex_reads[k].total += done;
        if (before / (4u << 20) != g_maptex_reads[k].total / (4u << 20))
            fprintf(stderr, "[totk-fs] MAPTEX %s 累计读取 %llu 字节\n", g_maptex_reads[k].path, (unsigned long long)g_maptex_reads[k].total);
        return;
    }
}
static unsigned open_file(uint64_t *out, const char *path, int mode) {
    if (path && !runtime_romfs_owns(path)) runtime_fs_log(mode & 2 ? "write" : "read", path);
    if (runtime_romfs_owns(path)) { {   /* which top-level RomFS folders the game actually reads: a folder that is never
            opened means its subsystem never ran (fonts, layouts, UI atlases). */
            static char seen[64][32]; static int nseen, logged;
            char top[32]; const char *q = path ? path : "";
            if (!strncmp(q, "Contents:/", 10)) q += 10; else if (!strncmp(q, "Contents/", 9)) q += 9;
            { char *colon = strchr(q, ':'); if (colon) q = colon + 1; }
            int i = 0; for (; q && q[i] && q[i] != '/' && i < 31; i++) top[i] = q[i]; top[i] = 0;
            int have = 0; for (int k = 0; k < nseen; k++) if (!strcmp(seen[k], top)) { have = 1; break; }
            if (!have && nseen < 64 && logged < 64) { strcpy(seen[nseen++], top); logged++;
                fprintf(stderr, "[totk-fs] 首次读 %s/ 下的文件（第 %d 个目录）\n", top, nseen); }
            { static int few; if (few < 120) { few++; fprintf(stderr, "[totk-fs] open %s\n", path ? path : "(null)"); } }
            if (path && (strstr(path, "/Map/") || strstr(path, "/Character/") || strstr(path, "/Model/"))) { static int nmap; if (nmap < 600) { nmap++; fprintf(stderr, "[totk-fs] MAP %s\n", path); } }
            if (path && strstr(path, "/Font/")) { static int nf; if (nf < 24) { nf++; fprintf(stderr, "[totk-fs] FONT %s\n", path); } }
            if (path && strstr(path, "/Sound/")) { static int nsnd; if (nsnd < 120) { nsnd++; fprintf(stderr, "[totk-fs] SOUND %s\n", path); }
                if (strstr(path, "data_snd.elf")) { static int ntraced; if (ntraced++ < 2) { uint64_t fp = 0, lr = 0;
                    if (runtime_guest_caller(&fp, &lr)) { fprintf(stderr, "[totk-fs] SOUND 调用链（%s）:\n", path); runtime_trace_guest(fp, lr); } } } }
            if (path && strstr(path, "/Msg/")) { static int nm; if (nm < 40) { nm++; fprintf(stderr, "[totk-fs] MSG %s\n", path);
                if (strstr(path, ".msbp") || strstr(path, ".msbt")) { static int traced; if (traced < 4) { traced++; uint64_t fp = 0, lr = 0;
                    if (runtime_guest_caller(&fp, &lr)) { fprintf(stderr, "[totk-fs] MSG 调用链（%s）:\n", path); runtime_trace_guest(fp, lr); } } } } } }
        unsigned rr = runtime_romfs_open(out, path, mode);
        if (rr == 0 && out && path && strstr(path, "/Map/Tex/")) maptex_note_open(*out, path);
        /* The size the RomFS index gives is what the game allocates and reads: a zero or wrong size makes a font parse fail
           with no error from the game at all. */
        if (rr == 0 && path && (strstr(path, "/Layout/") || strstr(path, "/UI/"))) {
      static int sl = 0;
      if (sl++ < 40) fprintf(stderr, "[totk-fs] LAYOUT %s\n", path);
  }
  if (rr == 0 && path && strstr(path, "/Font/")) { static int ns; if (ns < 24) { ns++; int64_t fs = -1;
            runtime_romfs_size(&fs, *out); fprintf(stderr, "[totk-fs] FONT 尺寸 %lld %s\n", (long long)fs, path);
            { static _Atomic int traced; if (atomic_fetch_add(&traced, 1) < 2) { uint64_t fp = 0, lr = 0;
                if (runtime_guest_caller(&fp, &lr)) { fprintf(stderr, "[totk-fs] FONT 调用链（%s）:\n", path); runtime_trace_guest(fp, lr); } } } } }
        if (rr == R_PATH_NOT_FOUND) { static _Atomic long miss; long n = atomic_fetch_add(&miss, 1);
            if (n < 200) fprintf(stderr, "[totk-fs] 打不开 %s（第 %ld 个）\n", path, n); }
        return rr; } BOTW_AOC_OPEN(out, path, mode)
    if (!out || !(mode & (OPEN_READ | OPEN_WRITE)) || (mode & ~7)) return R_INVALID_ARGUMENT;
    char p[1100]; int kind = M_FREE; unsigned r = host_path_kind(path, p, sizeof p, &kind); if (r) return r;
    struct stat st; if (stat(p, &st)) return R_PATH_NOT_FOUND; if (!S_ISREG(st.st_mode)) return R_PATH_NOT_FOUND;
    int save_writer = kind == M_SAVE && (mode & OPEN_WRITE);
    int fd = open(p, (mode & OPEN_WRITE ? (mode & OPEN_READ ? O_RDWR : O_WRONLY) : O_RDONLY) | O_NOFOLLOW);
    if (fd < 0) return errno_result();
    runtime_autoload_save_file_opened(path);   /* TOTK_AUTOLOAD: a slot's caption.sav starts the presses, its progress.sav ends them */
    pthread_mutex_lock(&lock);
    for (int i = 0; i < NFILES; i++) if (!file_notes[i].open) {
        files[i] = (File){fd, mode, save_writer}; handle_note_open(&file_notes[i], path); *out = FILE_BASE + (uint64_t)i; pthread_mutex_unlock(&lock);
        if (save_writer) { atomic_fetch_add(&save_writers, 1); save_touched(); }
        return 0;
    }
    pthread_mutex_unlock(&lock); runtime_fail("host file handle table full");
}
static unsigned read_file(uint64_t *out, uint64_t h, int64_t offset, void *buffer, uint64_t size) {
    if (runtime_romfs_handle(h)) { unsigned r = runtime_romfs_read(out, h, offset, buffer, size); if (!r) maptex_note_read(h, *out); return r; } BOTW_AOC_READ(out, h, offset, buffer, size)
    int fd, mode; if (!out || offset < 0 || (!buffer && size) || !file_of(h, &fd, &mode)) return R_INVALID_ARGUMENT;
    if (!(mode & OPEN_READ)) return R_OPEN_MODE;
    dm_guest_write_prepare(buffer, (size_t)size);
    uint64_t done = 0;
    while (done < size) {
        size_t chunk = (size_t)(size - done);
        uint8_t *dst = (uint8_t *)buffer + done;
        off_t off = offset + (off_t)done;
        ssize_t n; int efault_retries = 0;
        for (;;) {
            n = pread(fd, dst, chunk, off);
            if (n >= 0) break;
            if (errno == EINTR) continue;
            if (errno == EFAULT) {
                dm_guest_write_prepare(dst, chunk);
                if (efault_retries++ == 0) continue;
                uint8_t stage[65536]; size_t sub = chunk < sizeof stage ? chunk : sizeof stage;
                do { n = pread(fd, stage, sub, off); } while (n < 0 && errno == EINTR);
                if (n > 0) { memcpy(dst, stage, (size_t)n); break; }
                if (n == 0) break;
            }
            fprintf(stderr, "[totk] host save read error: errno=%d (%s) off=%lld done=%llu/%llu\n",
                errno, strerror(errno), (long long)off, (unsigned long long)done, (unsigned long long)size);
            runtime_fail("host save read failure");
        }
        if (!n) break;
        done += (uint64_t)n;
    }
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
        static int delay_ms = -1; if (delay_ms < 0) { const char *e = getenv("TOTK_SAVE_WRITE_DELAY_MS"); delay_ms = e ? atoi(e) : 0; }
        if (delay_ms > 0) usleep((useconds_t)delay_ms * 1000);   /* tests only: slow saves down so a window close lands in the middle of one */
    }
    while (done < size) {
        ssize_t n;
        do { n = pwrite(fd, (const uint8_t *)buffer + done, (size_t)(size - done), offset + (off_t)done); } while (n < 0 && errno == EINTR);
        if (n <= 0) { fprintf(stderr, "[totk] host save write error: errno=%d (%s)\n", errno, strerror(errno)); runtime_fail("host save write failure"); }
        done += (uint64_t)n;
    }
    if (option && (*option & 1)) fcntl(fd, F_FULLFSYNC);
    return 0;
}
static unsigned file_size(int64_t *out, uint64_t h) {
    if (runtime_romfs_handle(h)) return runtime_romfs_size(out, h); BOTW_AOC_SIZE(out, h)
    int fd; struct stat st; if (!out || !file_of(h, &fd, NULL) || fstat(fd, &st)) return R_INVALID_ARGUMENT;
    *out = st.st_size; return 0;
}
static unsigned set_file_size(uint64_t h, int64_t size) {
    int fd, mode; if (size < 0 || !file_of(h, &fd, &mode)) return R_INVALID_ARGUMENT;
    if (!(mode & OPEN_WRITE)) return R_OPEN_MODE;
    if (files[h - FILE_BASE].save) save_touched();
    return ftruncate(fd, size) ? errno_result() : 0;
}
static unsigned flush_file(uint64_t h) { int fd; if (!file_of(h, &fd, NULL)) return R_INVALID_ARGUMENT; fcntl(fd, F_FULLFSYNC); return 0; }
static void close_file(uint64_t h) {
    if (runtime_romfs_handle(h)) { runtime_romfs_close(h); return; } BOTW_AOC_CLOSE(h)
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
static unsigned entry_type(int *out, const char *path) {
    if (runtime_romfs_owns(path)) return runtime_romfs_entry_type(out, path); BOTW_AOC_TYPE(out, path)
    char p[1100]; unsigned r = host_path(path, p, sizeof p); if (r) return r; struct stat st;
    if (!out) return R_INVALID_ARGUMENT; if (stat(p, &st)) return R_PATH_NOT_FOUND;
    *out = S_ISDIR(st.st_mode) ? 0 : 1; return 0;
}

/* ---------- directories ---------- */
typedef struct { char name[769]; uint8_t pad0[3]; int8_t type; uint8_t pad1[3]; int64_t size; } DirectoryEntry;
_Static_assert(sizeof(DirectoryEntry) == 0x310, "nn::fs::DirectoryEntry");
static unsigned create_directory(const char *path) { char p[1100]; unsigned r = save_change_path(path, p, sizeof p); if (r) return r; return mkdir(p, 0700) ? errno_result() : 0; }
static unsigned delete_recursive(const char *path) { char p[1100]; unsigned r = save_change_path(path, p, sizeof p); if (r) return r; struct stat st; if (stat(p, &st)) return R_PATH_NOT_FOUND; return remove_tree(p) ? R_INVALID_ARGUMENT : 0; }
static unsigned open_directory(uint64_t *out, const char *path, int mode) {
    if (path && strstr(path, "Sound/")) { static int nsd; if (nsd < 40) { nsd++; fprintf(stderr, "[totk-fs] SOUND 目录枚举 mode=%d %s\n", mode, path); } }
    if (runtime_romfs_owns(path)) return runtime_romfs_open_dir(out, path, mode);
    BOTW_AOC_DIRECTORY(path)
    char p[1100]; unsigned r = host_path(path, p, sizeof p); if (r) return r; if (!out || mode < 1 || mode > 3) return R_INVALID_ARGUMENT;
    DIR *d = opendir(p); if (!d) return errno_result();
    pthread_mutex_lock(&lock);
    for (int i = 0; i < NDIRS; i++) if (!dirs[i].dir) { dirs[i].dir = d; dirs[i].mode = mode; strcpy(dirs[i].path, p); handle_note_open(&dir_notes[i], path); *out = DIR_BASE + (uint64_t)i; pthread_mutex_unlock(&lock); return 0; }
    pthread_mutex_unlock(&lock); runtime_fail("host directory handle table full");
}
static unsigned read_directory(int64_t *count, DirectoryEntry *out, uint64_t h, int64_t max) {
    if (runtime_romfs_dir_handle(h)) return runtime_romfs_read_dir(count, out, h, max);
    if (h < DIR_BASE || h >= DIR_BASE + NDIRS || !count || max < 0 || (!out && max)) return R_INVALID_ARGUMENT;
    Dir *d = &dirs[h - DIR_BASE]; if (!d->dir) return R_INVALID_ARGUMENT;
    int64_t n = 0; struct dirent *e;
    while (n < max && (e = readdir(d->dir))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || strlen(e->d_name) > 768) continue;
        char child[2048]; snprintf(child, sizeof child, "%s/%s", d->path, e->d_name); struct stat st; if (stat(child, &st)) continue;
        int is_dir = S_ISDIR(st.st_mode); if (!(d->mode & (is_dir ? 1 : 2))) continue;
        memset(&out[n], 0, sizeof *out); strcpy(out[n].name, e->d_name); out[n].type = is_dir ? 0 : 1; out[n].size = is_dir ? 0 : st.st_size; n++;
    }
    *count = n; return 0;
}
static void close_directory(uint64_t h) {
    /* RomFS folders (romfs.c), open or not, so a second close of one says so; host folders start at DIR_BASE */
    if (h >= 0x200000000ULL && h < DIR_BASE) { runtime_romfs_close_dir(h); return; }
    if (h < DIR_BASE || h >= DIR_BASE + NDIRS) handle_close_fail("close invalid directory handle", h, NULL, 0);
    pthread_mutex_lock(&lock); Dir *d = &dirs[h - DIR_BASE]; HandleNote *note = &dir_notes[h - DIR_BASE];   /* one lock (PR #2564) */
    if (!d->dir) { HandleNote was = *note; pthread_mutex_unlock(&lock); handle_close_fail("close invalid directory handle", h, was.held, was.closer); }
    closedir(d->dir); d->dir = NULL; handle_note_close(note); pthread_mutex_unlock(&lock);
}
/* The fs priority only orders I/O inside the system fs process; host I/O is unordered. */
static void set_priority(int priority) { (void)priority; }

/* make probe-save: the "save in progress" state the window close waits on, through the fs entry points the game uses
   (a fresh profile in build/probe-save-profile; no game). */
void runtime_save_probe(void) {
    const char *dir = "build/probe-save-profile";   /* a fresh profile each run (a failed run leaves it for a look) */
    remove_tree(dir); setenv("TOTK_PROFILE_DIR", dir, 1);
    unsigned checks = 0; uint64_t uid[2]; runtime_account_uid(uid); uint64_t h = 0;
#define CHECK(c, what) do { checks++; if (!(c)) { fprintf(stderr, "save probe: %s\n", what); runtime_fail("save probe failed"); } } while (0)
    CHECK(mount_save("save", uid) == 0 && mount_temp("temp") == 0, "mount save and temporary storage");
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
#undef CHECK
    remove_tree(dir);
    printf("{\"status\":\"pass\",\"probe\":\"probe-save\",\"checks\":%u,\"scope\":\"save-in-progress state (runtime_fs_save_busy) through open / write / close / create / rename / delete / commit on a save mount; reads and temporary storage do not count; stale uncommitted changes do not hold a close\"}\n", checks);
}

/* FEFW calls nn::fs::DisableGlobalFileDataCache / EnableGlobalFileDataCache during system init; on hardware they open
 * fsp-srv over IPC. Here the host FS layer has no global file-data cache to toggle, so both are silent successes
 * (return 0 satisfies both the void and Result interpretations of the import). */
static uint64_t global_cache_noop(void) { return 0; }
static uint64_t global_cache_enable_noop(void *cache, uint64_t size) { (void)cache; (void)size; return 0; }

void *runtime_fs_host_override(const char *name) {
    static const struct { const char *name; void *fn; } map[] = {
        {"_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci", open_file}, {"_ZN2nn2fs11GetFileSizeEPlNS0_10FileHandleE", file_size}, BOTW_AOC_TABLE
        {"_ZN2nn2fs9CloseFileENS0_10FileHandleE", close_file}, {"_ZN2nn2fs12GetEntryTypeEPNS0_18DirectoryEntryTypeEPKc", entry_type},
        {"_ZN2nn2fs8ReadFileEPmNS0_10FileHandleElPvm", read_file}, {"_ZN2nn2fs8ReadFileEPmNS0_10FileHandleElPvmRKNS0_10ReadOptionE", read_options},
        {"_ZN2nn2fs8ReadFileENS0_10FileHandleElPvm", read_exact},
        {"_ZN2nn2fs9WriteFileENS0_10FileHandleElPKvmRKNS0_11WriteOptionE", write_file},
        {"_ZN2nn2fs11SetFileSizeENS0_10FileHandleEl", set_file_size}, {"_ZN2nn2fs9FlushFileENS0_10FileHandleE", flush_file},
        {"_ZN2nn2fs10CreateFileEPKcl", create_file}, {"_ZN2nn2fs10DeleteFileEPKc", delete_file}, {"_ZN2nn2fs10RenameFileEPKcS2_", rename_file},
        {"_ZN2nn2fs15CreateDirectoryEPKc", create_directory}, {"_ZN2nn2fs26DeleteDirectoryRecursivelyEPKc", delete_recursive},
        {"_ZN2nn2fs13OpenDirectoryEPNS0_15DirectoryHandleEPKci", open_directory},
        {"_ZN2nn2fs13ReadDirectoryEPlPNS0_14DirectoryEntryENS0_15DirectoryHandleEl", read_directory},
        {"_ZN2nn2fs14CloseDirectoryENS0_15DirectoryHandleE", close_directory},
        {"_ZN2nn2fs13MountSaveDataEPKcRKNS_7account3UidE", mount_save},
        {"_ZN2nn2fs19MountDeviceSaveDataEPKc", mount_device_save},
        {"_ZN2nn2fs21GetDeviceSaveDataSizeEPlS1_", device_save_data_size},
        {"_ZN2nn2fs20ExtendDeviceSaveDataEll", extend_device_save_data},
        {"_ZN2nn2fs21MountSaveDataReadOnlyEPKcNS_13ApplicationIdERKNS_7account3UidE", mount_save_ro},
        {"_ZN2nn2fs18IsSaveDataExistingENS_13ApplicationIdERKNS_7account3UidE", save_exists},
        {"_ZN2nn2fs9IsMountedEPKc", is_mounted},
        {"_ZN2nn2fs22GetDirectoryEntryCountEPlNS0_15DirectoryHandleE", directory_entry_count},
        {"_ZN2nn2fs16GetFreeSpaceSizeEPlPKc", free_space}, {"_ZN2nn2fs15GetSaveDataSizeEPlS1_RKNS_7account3UidE", save_data_size},
        {"_ZN2nn2fs18GetSaveDataSizeMaxEPlS1_", save_data_size_max}, {"_ZN2nn2fs14ExtendSaveDataERKNS_7account3UidEll", extend_save_data},
        {"_ZN2nn2fs12SetAllocatorEPFPvmEPFvS1_mE", fs_allocator},
        {"_ZN2nn2fs25GetCurrentThreadFsContextEv", get_fs_context}, {"_ZN2nn2fs25SetCurrentThreadFsContextEPKNS0_9FsContextE", set_fs_context},
        {"_ZN2nn2fs18IsSaveDataExistingERKNS_7account3UidE", own_save_exists}, {"_ZN2nn2fs14EnsureSaveDataERKNS_7account3UidE", ensure_save},
        {"_ZN2nn2fs21MountTemporaryStorageEPKc", mount_temp}, {"_ZN2nn2fs7UnmountEPKc", unmount}, {"_ZN2nn2fs6CommitEPKc", commit},
#ifdef GAME_BOTW
        {"_ZN2nn2fs14CommitSaveDataEPKc", commit},   /* SDK 7 (Breath of the Wild 1.6.0) */
#endif
       
        {"_ZN2nn2fs18CreateCacheStorageEill", create_cache}, {"_ZN2nn2fs18DeleteCacheStorageEi", delete_cache},
        {"_ZN2nn2fs17MountCacheStorageEPKci", mount_cache},
        {"_ZN2nn2fs20OpenCacheStorageListEPNS0_22CacheStorageListHandleE", open_cache_list},
        {"_ZN2nn2fs20ReadCacheStorageListEPiPNS0_16CacheStorageInfoENS0_22CacheStorageListHandleEi", read_cache_list},
        {"_ZN2nn2fs21CloseCacheStorageListENS0_22CacheStorageListHandleE", close_cache_list},
        {"_ZN2nn2fs26SetPriorityOnCurrentThreadENS0_8PriorityE", set_priority},
        {"_ZN2nn2fs26DisableGlobalFileDataCacheEv", global_cache_noop},
        {"_ZN2nn2fs25EnableGlobalFileDataCacheEPvm", global_cache_enable_noop},
    };
    /* Device save data is the host's only with an external DM_SAVE (its _device folder); without one the game's own
       library answers these three, as it did before DM_SAVE was read here. */
    const char *dm_save = getenv("DM_SAVE");
    if (strstr(name, "DeviceSaveData") && !(dm_save && *dm_save)) return NULL;
    for (size_t i = 0; i < sizeof map / sizeof *map; i++) if (!strcmp(name, map[i].name)) return map[i].fn;
    return NULL;
}
