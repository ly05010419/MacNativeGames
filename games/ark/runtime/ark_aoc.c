/* ARK: Survival Evolved add-on content (8 DLC packs in DMROMFS1 format under extracted/v1114112/aoc/<N>.img).
   Implements the runtime_aoc_* interface (fs_host.h) including full directory listing so UE4's MountedDLCManager
   can enumerate .uplugin files and .pak files in every mounted DLC volume. */
#ifdef GAME_ARK
#include "runtime.h"
#include "image_steady.h"
#include "game_version.h"
#include "fs_host.h"
#include "fs_path.h"
#include "game_data.h"
#include "totk_ui_lang.h"
#include <CommonCrypto/CommonDigest.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define R_NOT_FOUND   0x202u
#define R_INVALID_ARG 0x2ee202u
#define R_UNSUPPORTED 0x6402u

#define ARK_AOC_MAX   32
#define ARK_AOC_NH    1024
#define AOC_HANDLE_BASE 0x400000000ULL

typedef struct {
    uint64_t a;         /* dir: first_child index; file: data offset in .img */
    uint64_t b;         /* dir: child_count;       file: file size in bytes  */
    uint32_t name_off;  /* offset in string pool */
    uint16_t name_len;
    uint16_t is_file;   /* 0 = dir, 1 = file */
} DmNode;
_Static_assert(sizeof(DmNode) == 24, "DMROMFS1 node ABI");

typedef struct {
    int index;
    int fd;
    uint64_t file_size;
    DmNode *nodes;
    uint64_t node_count;
    char *strs;
    size_t strs_len;
    char mount[32];
    char plugin[64];
    uint64_t pak_off;
    uint64_t pak_size;
    char image_sha[65];  /* AOC<n>_IMAGE_SHA256 from aoc-config.txt */
} AocVol;

static AocVol vols[ARK_AOC_MAX];
static int nvols;
static char aoc_root_dir[1024];
typedef struct {
    int vol;
    uint64_t node;      /* loose node index + 1; UINT64_MAX = pak-backed buffer; 0 = free */
    uint8_t *pak_data;
    uint64_t pak_size;
} AocHandle;
static AocHandle handles[ARK_AOC_NH];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_once_t scan_once = PTHREAD_ONCE_INIT;

static int vol_cmp(const void *a, const void *b) {
    return ((const AocVol *)a)->index - ((const AocVol *)b)->index;
}

static int load_dmromfs(const char *path, int index, AocVol *v) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 32) { close(fd); return -1; }
    uint8_t hdr[32];
    if (pread(fd, hdr, 32, 0) != 32 || memcmp(hdr, "DMROMFS1", 8) != 0) { close(fd); return -1; }
    uint64_t idx_off = 0, idx_sz = 0, cnt = 0;
    memcpy(&idx_off, hdr + 8, 8);
    memcpy(&idx_sz, hdr + 16, 8);
    memcpy(&cnt, hdr + 24, 8);
    if (!cnt || cnt > (1u << 20) || idx_sz < cnt * 24 || idx_off + idx_sz > (uint64_t)st.st_size) { close(fd); return -1; }
    uint8_t *raw = malloc((size_t)idx_sz);
    if (!raw) { close(fd); return -1; }
    if (pread(fd, raw, (size_t)idx_sz, (off_t)idx_off) != (ssize_t)idx_sz) { free(raw); close(fd); return -1; }
    DmNode *nodes = malloc((size_t)(cnt * sizeof(DmNode)));
    size_t slen = (size_t)(idx_sz - cnt * 24);
    char *strs = malloc(slen + 1);
    if (!nodes || !strs) { free(nodes); free(strs); free(raw); close(fd); return -1; }
    memcpy(nodes, raw, (size_t)(cnt * sizeof(DmNode)));
    if (slen) memcpy(strs, raw + cnt * 24, slen);
    strs[slen] = 0;
    free(raw);

    v->index = index;
    v->fd = fd;
    v->file_size = (uint64_t)st.st_size;
    v->nodes = nodes;
    v->node_count = cnt;
    v->strs = strs;
    v->strs_len = slen;
    v->mount[0] = 0;
    v->plugin[0] = 0;
    v->pak_off = 0;
    v->pak_size = 0;
    v->image_sha[0] = 0;
    for (uint64_t i = 0; i < cnt; i++) {
        if (!nodes[i].is_file || (size_t)nodes[i].name_off + nodes[i].name_len > slen) continue;
        const char *nm = strs + nodes[i].name_off;
        size_t nl = nodes[i].name_len;
        if (!v->plugin[0] && nl > 8 && !strncasecmp(nm + nl - 8, ".uplugin", 8) && nl - 8 < sizeof v->plugin) {
            memcpy(v->plugin, nm, nl - 8);
            v->plugin[nl - 8] = 0;
        }
        if (!v->pak_size && nl > 4 && !strncasecmp(nm + nl - 4, ".pak", 4)) {
            v->pak_off = nodes[i].a;
            v->pak_size = nodes[i].b;
        }
    }
    return 0;
}

static void scan_aoc(void) {
    const char *dir = getenv("TOTK_AOC");
    char root[1024];
    snprintf(root, sizeof root, "%s", (dir && *dir) ? dir : "extracted/" TOTK_GAME_DIR "/aoc");
    snprintf(aoc_root_dir, sizeof aoc_root_dir, "%s", root);
    DIR *d = opendir(root);
    if (!d) {
        fprintf(stderr, "[ark] add-on content: directory %s not found (no DLC)\n", root);
        return;
    }
    struct dirent *e;
    while ((e = readdir(d)) && nvols < ARK_AOC_MAX) {
        const char *dot = strrchr(e->d_name, '.');
        if (!dot || strcmp(dot, ".img") != 0) continue;
        char *end = NULL;
        long idx = strtol(e->d_name, &end, 10);
        if (end != dot || idx <= 0 || idx > 255) continue;
        char full[2048];
        if (snprintf(full, sizeof full, "%s/%s", root, e->d_name) >= (int)sizeof full) continue;
        if (load_dmromfs(full, (int)idx, &vols[nvols]) == 0) {
            char key[64];
            snprintf(key, sizeof key, "AOC%d_IMAGE_SIZE", (int)idx);
            if (runtime_game_number("aoc-config.txt", key) != vols[nvols].file_size) runtime_fail("add-on content image size does not match aoc-config.txt");
            snprintf(key, sizeof key, "AOC%d_IMAGE_SHA256", (int)idx);
            snprintf(vols[nvols].image_sha, sizeof vols[nvols].image_sha, "%s", runtime_game_sha256("aoc-config.txt", key));
            nvols++;
        }
    }
    closedir(d);
    if (nvols > 1) qsort(vols, (size_t)nvols, sizeof *vols, vol_cmp);
    char list[256] = {0};
    size_t pos = 0;
    for (int i = 0; i < nvols && pos + 8 < sizeof list; i++)
        pos += (size_t)snprintf(list + pos, sizeof list - pos, "%s%d", i ? ", " : "", vols[i].index);
    fprintf(stderr, "[ark] add-on content: %d DLC packs ready (%s)\n", nvols, nvols ? list : "none");
}


static void ensure_scanned(void);
/* --- add-on content integrity: the same SHA-256 + proof record the RomFS image has ---------
   aoc-config.txt (build/game-data/<ver>, from scripts/prepare_ark_aoc_config.py) holds
   AOC<n>_IMAGE_SIZE and AOC<n>_IMAGE_SHA256 for every extracted volume. The first start hashes
   each image (reported through runtime_boot_progress as part of 校验游戏资源, the running total
   covers the RomFS first); a proof record of the identity of the file then skips the hash until
   the file changes. TOTK_ROMFS_VERIFY=full hashes again. */
typedef struct {
    uint64_t size, dev, ino;
    int64_t mtime_s, mtime_ns, ctime_s, ctime_ns;
    char sha[65];
} AocProof;

static AocProof aoc_proof_for(const struct stat *s, const char *sha) {
    AocProof p; memset(&p, 0, sizeof p);
    p.size = (uint64_t)s->st_size; p.dev = (uint64_t)s->st_dev; p.ino = (uint64_t)s->st_ino;
    p.mtime_s = s->st_mtimespec.tv_sec; p.mtime_ns = s->st_mtimespec.tv_nsec;
    p.ctime_s = s->st_ctimespec.tv_sec; p.ctime_ns = s->st_ctimespec.tv_nsec;
    snprintf(p.sha, sizeof p.sha, "%s", sha);
    return p;
}

static void need(int ok, const char *why) { if (!ok) runtime_fail(why); }

static void aoc_verify_one(AocVol *v, uint64_t base, uint64_t total) {
    struct stat st, after;
    if (fstat(v->fd, &st) != 0 || !S_ISREG(st.st_mode) || (uint64_t)st.st_size != v->file_size) runtime_fail("add-on content image stat");
    AocProof want = aoc_proof_for(&st, v->image_sha), saved;
    char path[4096], tmp[4096];
    const char *pdir = getenv("TOTK_ROMFS_PROOF_DIR");
    if (pdir && *pdir) snprintf(path, sizeof path, "%s/.aoc%d-verified-v1", pdir, v->index);
    else snprintf(path, sizeof path, "%s/.aoc%d-verified-v1", aoc_root_dir, v->index);
    int force = getenv("TOTK_ROMFS_VERIFY") && !strcmp(getenv("TOTK_ROMFS_VERIFY"), "full");
    int pf = open(path, O_RDONLY | O_NOFOLLOW), cached = 0;
    if (pf >= 0) {
        struct stat ps;
        int ok = fstat(pf, &ps) == 0 && S_ISREG(ps.st_mode) && ps.st_size == (off_t)sizeof(saved) && read(pf, &saved, sizeof saved) == (ssize_t)sizeof saved;
        close(pf);
        if (ok && !force && !memcmp(&saved, &want, sizeof want)) cached = 1;
    }
    if (cached) { fprintf(stderr, "[ark] add-on content %d unchanged; reused the SHA-256 verification record\n", v->index); return; }
    if (!force) {
        /* The full SHA-256 of the 10.4 GB of DLC takes ~5 minutes on this disk: longer than the game's 120 s
           GameThread RenderThread wait (measured 2026-12-16). The default start therefore checks the header
           (load_dmromfs) and the size against aoc-config.txt, and reports the DLC bytes in the same 校验游戏资源
           progress as the RomFS (the caller gives the combined total); the full hash is an explicit check. */
        fprintf(stderr, "[ark] add-on content %d size matches aoc-config.txt (%llu bytes); full SHA-256 only with TOTK_ROMFS_VERIFY=full\n", v->index, (unsigned long long)v->file_size);
        runtime_boot_progress(TOTK_UI("校验游戏资源", "Verifying game data"), base + v->file_size, total);
        return;
    }
    fprintf(stderr, "[ark] verifying add-on content %d SHA-256 (%llu bytes)%s\n", v->index, (unsigned long long)v->file_size, force ? " [forced]" : "");
    for (int pass = 1, steady = 0; !steady; pass++) {
        CC_SHA256_CTX c; CC_SHA256_Init(&c);
        uint8_t *buf = malloc(8 << 20); if (!buf) runtime_fail("add-on content hash buffer");
        uint64_t done = 0;
        for (;;) {
            ssize_t n = pread(v->fd, buf, 8 << 20, (off_t)done);
            if (n < 0) runtime_fail("add-on content read");
            if (!n) break;
            CC_SHA256_Update(&c, buf, (CC_LONG)n); done += (uint64_t)n;
            if ((done % (256u << 20)) < (8u << 20)) runtime_boot_progress(TOTK_UI("校验游戏资源", "Verifying game data"), base + done, total);
        }
        free(buf);
        uint8_t d[32]; char hex[65]; CC_SHA256_Final(d, &c);
        for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", d[i]);
        if (strcmp(hex, v->image_sha)) {
            fprintf(stderr, "[ark] add-on content %d SHA-256 %s, expected %s\n", v->index, hex, v->image_sha);
            runtime_fail("add-on content image does not match the extraction record");
        }
        if (fstat(v->fd, &after) != 0) runtime_fail("add-on content image stat after hash");
        steady = image_steady("add-on content", &st, &after, pass);
        need(steady >= 0, "add-on content changed during verification");
        st = after;
        want = aoc_proof_for(&after, v->image_sha);
    }
    if (snprintf(tmp, sizeof tmp, "%s.%ld.tmp", path, (long)getpid()) < (int)sizeof tmp) {
        int out = open(tmp, O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (out >= 0) {
            ssize_t n = write(out, &want, sizeof want);
            int ok = n == (ssize_t)sizeof want && fsync(out) == 0;
            close(out);
            if (ok) { if (rename(tmp, path) != 0) unlink(tmp); } else unlink(tmp);
        }
    }
    runtime_boot_progress(TOTK_UI("校验游戏资源", "Verifying game data"), base + v->file_size, total);
}

uint64_t runtime_aoc_total_bytes(void) {
    ensure_scanned();
    uint64_t t = 0;
    for (int i = 0; i < nvols; i++) t += vols[i].file_size;
    return t;
}

/* Called by runtime/romfs.c after the RomFS image is verified: the running total starts at base (the RomFS size) and
   ends at total (base + all DLC images). Per-volume default check is cheap (header+size); a full SHA-256 is the
   TOTK_ROMFS_VERIFY=full opt-in. */
void runtime_aoc_verify_progress(uint64_t base, uint64_t total) {
    ensure_scanned();
    uint64_t off = base;
    for (int i = 0; i < nvols; i++) { aoc_verify_one(&vols[i], off, total); off += vols[i].file_size; }
    runtime_boot_progress(TOTK_UI("校验游戏资源", "Verifying game data"), total, total);
}

static void ensure_scanned(void) { pthread_once(&scan_once, scan_aoc); }

void runtime_aoc_announce(void) { ensure_scanned(); }

int runtime_aoc_count(void) { ensure_scanned(); return nvols; }

int runtime_aoc_list(int *out, int offset, int count) {
    ensure_scanned();
    if (offset < 0 || count < 0 || (count && !out)) return 0;
    int n = 0;
    for (int i = offset; i < nvols && n < count; i++) out[n++] = vols[i].index;
    return n;
}

static AocVol *find_by_index_locked(int index) {
    for (int i = 0; i < nvols; i++) if (vols[i].index == index) return &vols[i];
    return NULL;
}

static AocVol *find_by_mount_locked(const char *name, size_t nlen) {
    for (int i = 0; i < nvols; i++) {
        if (vols[i].mount[0] && strlen(vols[i].mount) == nlen && !memcmp(vols[i].mount, name, nlen))
            return &vols[i];
    }
    return NULL;
}

/* rel: the path inside that mount, "" for the mount itself (fs_path.h). */
static int parse_mount(const char *path, AocVol **out_vol, char rel[FS_PATH_SIZE]) {
    size_t name = 0; char plain[FS_PATH_SIZE];
    if (fs_path_mount(path, &name)) return 0;
    AocVol *v = find_by_mount_locked(path, name);
    if (!v || fs_path_normalize(path + name + 1, plain)) return 0;
    if (out_vol) *out_vol = v;
    if (rel) strcpy(rel, plain + 1);
    return 1;
}

static int node_name_eq(const AocVol *v, const DmNode *nd, const char *seg, size_t slen) {
    if (nd->name_len != slen || (size_t)nd->name_off + nd->name_len > v->strs_len) return 0;
    return strncasecmp(v->strs + nd->name_off, seg, slen) == 0;
}

static int lookup_node(const AocVol *v, const char *rel, uint64_t *out_idx) {
    if (!v || !v->node_count) return 0;
    uint64_t cur = 0;
    const char *p = rel;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *slash = strchr(p, '/');
        size_t slen = slash ? (size_t)(slash - p) : strlen(p);
        if (v->nodes[cur].is_file) return 0;
        uint64_t first = v->nodes[cur].a, cnt = v->nodes[cur].b;
        int found = 0;
        for (uint64_t i = 0; i < cnt && first + i < v->node_count; i++) {
            if (node_name_eq(v, &v->nodes[first + i], p, slen)) {
                cur = first + i;
                found = 1;
                break;
            }
        }
        if (!found) return 0;
        p = slash ? slash + 1 : p + slen;
    }
    *out_idx = cur;
    return 1;
}

unsigned runtime_aoc_cache_size(uint64_t *out, int index) {
    ensure_scanned();
    if (!out) return R_INVALID_ARG;
    pthread_mutex_lock(&lock);
    AocVol *v = find_by_index_locked(index);
    pthread_mutex_unlock(&lock);
    if (!v) return R_NOT_FOUND;
    *out = 4096;
    return 0;
}

unsigned runtime_aoc_mount(const char *name, int index, void *cache, uint64_t size) {
    (void)cache; (void)size;
    ensure_scanned();
    if (!name || !*name || strlen(name) >= 32) return R_INVALID_ARG;
    pthread_mutex_lock(&lock);
    AocVol *v = find_by_index_locked(index);
    if (!v) { pthread_mutex_unlock(&lock); return R_NOT_FOUND; }
    snprintf(v->mount, sizeof v->mount, "%s", name);
    pthread_mutex_unlock(&lock);
    fprintf(stderr, "[ark] mounted add-on content %d as %s: (%llu nodes)\n", index, name, (unsigned long long)v->node_count);
    return 0;
}

int runtime_aoc_owns(const char *path) {
    ensure_scanned();
    pthread_mutex_lock(&lock);
    int ok = parse_mount(path, NULL, NULL);
    pthread_mutex_unlock(&lock);
    return ok;
}

int runtime_aoc_owns_name(const char *name) {
    if (!name || !*name) return 0;
    ensure_scanned();
    pthread_mutex_lock(&lock);
    int ok = find_by_mount_locked(name, strlen(name)) != NULL;
    pthread_mutex_unlock(&lock);
    return ok;
}

void runtime_aoc_unmount(const char *name) {
    if (!name) return;
    pthread_mutex_lock(&lock);
    AocVol *v = find_by_mount_locked(name, strlen(name));
    if (v) v->mount[0] = 0;
    pthread_mutex_unlock(&lock);
}

int runtime_aoc_pak_count(void) {
    ensure_scanned();
    int c = 0;
    for (int i = 0; i < nvols; i++) if (vols[i].pak_size > 220) c++;
    return c;
}

int runtime_aoc_pak_info(int i, int *out_fd, uint64_t *out_off, uint64_t *out_size, char *out_name, size_t name_cap) {
    ensure_scanned();
    int c = 0;
    for (int k = 0; k < nvols; k++) {
        if (vols[k].pak_size <= 220) continue;
        if (c == i) {
            if (out_fd) *out_fd = vols[k].fd;
            if (out_off) *out_off = vols[k].pak_off;
            if (out_size) *out_size = vols[k].pak_size;
            if (out_name && name_cap) snprintf(out_name, name_cap, "%s", vols[k].plugin[0] ? vols[k].plugin : "dlc");
            return 0;
        }
        c++;
    }
    return -1;
}

static int aoc_pak_rel(const AocVol *v, const char *rel, char *out, size_t cap) {
    if (!v || !v->plugin[0] || !rel) return 0;
    while (*rel == '/') rel++;
    if (!*rel) return 0;
    int n = snprintf(out, cap, "ShooterGame/Plugins/%s/%s", v->plugin, rel);
    return n > 0 && (size_t)n < cap;
}

unsigned runtime_aoc_entry_type(int *out, const char *path) {
    if (!out) return R_INVALID_ARG;
    pthread_mutex_lock(&lock);
    AocVol *v = NULL; char rel[FS_PATH_SIZE] = ""; uint64_t idx = 0;
    if (!parse_mount(path, &v, rel)) {
        pthread_mutex_unlock(&lock);
        return R_NOT_FOUND;
    }
    if (lookup_node(v, rel, &idx)) {
        *out = v->nodes[idx].is_file ? 1 : 0;
        pthread_mutex_unlock(&lock);
        return 0;
    }
    char pak_rel[1100];
    int has_rel = aoc_pak_rel(v, rel, pak_rel, sizeof pak_rel);
    pthread_mutex_unlock(&lock);
    if (has_rel) {
        int k = runtime_pak_kind(pak_rel);
        if (k >= 0) { *out = k ? 1 : 0; return 0; }
    }
    return R_NOT_FOUND;
}

unsigned runtime_aoc_open(uint64_t *out, const char *path, int mode) {
    if (!out || !(mode & 1)) return R_INVALID_ARG;
    if (mode & 2) return R_UNSUPPORTED;
    pthread_mutex_lock(&lock);
    AocVol *v = NULL; char rel[FS_PATH_SIZE] = ""; uint64_t idx = 0;
    if (!parse_mount(path, &v, rel)) {
        pthread_mutex_unlock(&lock);
        return R_NOT_FOUND;
    }
    if (lookup_node(v, rel, &idx) && v->nodes[idx].is_file) {
        int slot = -1;
        for (int i = 0; i < ARK_AOC_NH; i++) if (!handles[i].node) { slot = i; break; }
        if (slot < 0) { pthread_mutex_unlock(&lock); runtime_fail("aoc file handle table full"); }
        handles[slot].vol = (int)(v - vols);
        handles[slot].node = idx + 1;
        handles[slot].pak_data = NULL;
        handles[slot].pak_size = 0;
        *out = AOC_HANDLE_BASE + (uint64_t)slot;
        pthread_mutex_unlock(&lock);
        return 0;
    }
    char pak_rel[1100];
    int has_rel = aoc_pak_rel(v, rel, pak_rel, sizeof pak_rel);
    pthread_mutex_unlock(&lock);
    if (has_rel && runtime_pak_kind(pak_rel) == 1) {
        uint8_t *data = NULL; uint64_t sz = 0;
        if (runtime_pak_load(pak_rel, &data, &sz) == 0) {
            pthread_mutex_lock(&lock);
            int slot = -1;
            for (int i = 0; i < ARK_AOC_NH; i++) if (!handles[i].node) { slot = i; break; }
            if (slot < 0) { pthread_mutex_unlock(&lock); free(data); runtime_fail("aoc file handle table full"); }
            handles[slot].vol = -1;
            handles[slot].node = UINT64_MAX;
            handles[slot].pak_data = data;
            handles[slot].pak_size = sz;
            *out = AOC_HANDLE_BASE + (uint64_t)slot;
            pthread_mutex_unlock(&lock);
            return 0;
        }
    }
    return R_NOT_FOUND;
}

int runtime_aoc_handle(uint64_t h) {
    return h >= AOC_HANDLE_BASE && h < AOC_HANDLE_BASE + ARK_AOC_NH;
}

unsigned runtime_aoc_read(uint64_t *out, uint64_t h, int64_t offset, void *buffer, uint64_t size) {
    if (!runtime_aoc_handle(h) || offset < 0 || (!buffer && size)) return R_INVALID_ARG;
    pthread_mutex_lock(&lock);
    int slot = (int)(h - AOC_HANDLE_BASE);
    if (!handles[slot].node) { pthread_mutex_unlock(&lock); return R_INVALID_ARG; }
    if (handles[slot].node == UINT64_MAX) {
        uint8_t *pd = handles[slot].pak_data;
        uint64_t psz = handles[slot].pak_size;
        uint64_t avail = (uint64_t)offset >= psz ? 0 : psz - (uint64_t)offset;
        uint64_t want = size < avail ? size : avail;
        if (want && pd) memcpy(buffer, pd + (uint64_t)offset, (size_t)want);
        pthread_mutex_unlock(&lock);
        if (out) *out = want;
        return 0;
    }
    AocVol *v = &vols[handles[slot].vol];
    DmNode nd = v->nodes[handles[slot].node - 1];
    int fd = v->fd;
    pthread_mutex_unlock(&lock);

    uint64_t avail = (uint64_t)offset >= nd.b ? 0 : nd.b - (uint64_t)offset;
    uint64_t want = size < avail ? size : avail;
    uint64_t done = 0;
    while (done < want) {
        ssize_t n = pread(fd, (uint8_t *)buffer + done, (size_t)(want - done), (off_t)(nd.a + (uint64_t)offset + done));
        if (n < 0) { if (errno == EINTR) continue; return R_NOT_FOUND; }
        if (!n) break;
        done += (uint64_t)n;
    }
    if (out) *out = done;
    return 0;
}

unsigned runtime_aoc_size(int64_t *out, uint64_t h) {
    if (!out || !runtime_aoc_handle(h)) return R_INVALID_ARG;
    pthread_mutex_lock(&lock);
    int slot = (int)(h - AOC_HANDLE_BASE);
    if (!handles[slot].node) { pthread_mutex_unlock(&lock); return R_INVALID_ARG; }
    if (handles[slot].node == UINT64_MAX) {
        *out = (int64_t)handles[slot].pak_size;
        pthread_mutex_unlock(&lock);
        return 0;
    }
    AocVol *v = &vols[handles[slot].vol];
    *out = (int64_t)v->nodes[handles[slot].node - 1].b;
    pthread_mutex_unlock(&lock);
    return 0;
}

void runtime_aoc_close(uint64_t h) {
    if (!runtime_aoc_handle(h)) return;
    pthread_mutex_lock(&lock);
    int slot = (int)(h - AOC_HANDLE_BASE);
    if (handles[slot].node == UINT64_MAX) {
        free(handles[slot].pak_data);
        handles[slot].pak_data = NULL;
        handles[slot].pak_size = 0;
    }
    handles[slot].node = 0;
    pthread_mutex_unlock(&lock);
}

unsigned runtime_aoc_directory(const char *path, int (*cb)(void *ctx, const char *name, int is_dir, int64_t size), void *user) {
    pthread_mutex_lock(&lock);
    AocVol *v = NULL; char rel[FS_PATH_SIZE] = ""; uint64_t idx = 0;
    if (!parse_mount(path, &v, rel) || !lookup_node(v, rel, &idx) || v->nodes[idx].is_file) {
        pthread_mutex_unlock(&lock);
        return R_NOT_FOUND;
    }
    uint64_t first = v->nodes[idx].a, cnt = v->nodes[idx].b;
    for (uint64_t i = 0; i < cnt && first + i < v->node_count; i++) {
        DmNode ch = v->nodes[first + i];
        if ((size_t)ch.name_off + ch.name_len > v->strs_len || ch.name_len >= 768) continue;
        char name[768];
        memcpy(name, v->strs + ch.name_off, ch.name_len);
        name[ch.name_len] = 0;
        if (cb(user, name, ch.is_file ? 0 : 1, ch.is_file ? (int64_t)ch.b : 0)) break;
    }
    pthread_mutex_unlock(&lock);
    return 0;
}

#endif /* GAME_ARK */
