/* Breath of the Wild add-on content (botw.md): the DLC's RomFS images, read-only volumes beside the game's (romfs.c), listed
   by nn::aoc and mounted as the game asks (nn::fs::MountAddOnContent("aoc", 1, ...)). The game lists two add-on contents
   (index 1: the expansion pass packs, 7,094 files; index 2: one file) and mounts index 1 only. Each volume is the image
   games/botw/scripts/extract_aoc_romfs.py extracted and indexed, verified against aoc-config.txt in the game data folder
   (game_data.h, scripts/prepare_romfs_backend.py --aoc: SHA-256 of the image
   once, then a proof record as romfs.c keeps one; the index on every start). Built into the Breath of the Wild runtimes
   and the Donkey Kong Bananza runtime only (Bananza's one pack: its .nup or dump folder through scripts/import_dump.py --addons).
   Breath of the Wild, Nintendo Switch 2 Edition (GAME_BOTW2) has a third: its upgrade pack, mounted as "aocup", from its .nup;
   fs_host.c and services.c reach it through the macros of fs_host.h. */
#if defined(GAME_BOTW) || defined(GAME_DKB) || defined(GAME_BOTW2)
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
#define AOC_TAG "[botw] "
#else
#define AOC_TAG "[dkb] "
#endif
#include "runtime.h"
#include "handle_close.h"   /* the closes of add-on content files (PR #2564) */
#include "image_steady.h"   /* a file that changes while it is hashed */
#ifdef GAME_BOTW2
#include "start_notice.h"   /* overlay_file_check / overlay_content_fail for aocup: TOTK_ROMFS_MODS */
#include "bw2_overlay_guard.h"
#include "manifest_read.h"
#endif
#include "game_data.h"
#include "game_version.h"
#include "fs_host.h"
#include "romfs_path.h"
#include "totk_ui_lang.h"
#include <CommonCrypto/CommonDigest.h>
#include <TargetConditionals.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#define NOT_FOUND 0x202u
#define UNSUPPORTED 0x6402u
#define INVALID 0xe402u
#ifdef GAME_BOTW2
#define AOC_MAX 3
#else
#define AOC_MAX 2
#endif
#define AOC_NH 1024
#define AOC_MAX_CHUNKS 64
#define AOC_HANDLE_BASE 0x400000000ULL   /* its own range: fs_host.c uses 0x200000000 (files) and 0x300000000 (directories), romfs.c 0x100000000 */
typedef struct { uint64_t offset, size; uint32_t name, len; } Entry;
#ifdef GAME_BOTW2
typedef struct { uint64_t index, size; char *path; dev_t dev; ino_t ino; struct timespec mtime; } AocOverlay;
typedef struct { int fd; _Atomic uint32_t refs; } AocFile;
static void aoc_file_put(AocFile *f) {
    if (f && atomic_fetch_sub_explicit(&f->refs, 1, memory_order_acq_rel) == 1) {
        close(f->fd);
        free(f);
    }
}
#endif
typedef struct {
    int index; uint64_t image_size; const char *image_sha, *index_sha;
    uint8_t *index_bytes; size_t index_size; uint64_t file_count, strings_offset; int image_fd; char mount[32];
    _Atomic int loaded; pthread_mutex_t load_lock;
    int chunk_fds[AOC_MAX_CHUNKS]; unsigned nchunks; uint64_t chunk_size;
#ifdef GAME_BOTW2
    AocOverlay *overlays; size_t noverlay, overlay_cap;
#endif
} Vol;
static Vol vols[AOC_MAX] = {   /* sizes and hashes: config_load */
#ifdef GAME_BOTW2
    {1, 0, NULL, NULL, NULL, 0, 0, 0, -1, "", 0, PTHREAD_MUTEX_INITIALIZER, {0}, 0, 0, NULL, 0, 0},
    {2, 0, NULL, NULL, NULL, 0, 0, 0, -1, "", 0, PTHREAD_MUTEX_INITIALIZER, {0}, 0, 0, NULL, 0, 0},
    {3, 0, NULL, NULL, NULL, 0, 0, 0, -1, "", 0, PTHREAD_MUTEX_INITIALIZER, {0}, 0, 0, NULL, 0, 0},
#else
    {1, 0, NULL, NULL, NULL, 0, 0, 0, -1, "", 0, PTHREAD_MUTEX_INITIALIZER, {0}, 0, 0},
    {2, 0, NULL, NULL, NULL, 0, 0, 0, -1, "", 0, PTHREAD_MUTEX_INITIALIZER, {0}, 0, 0},
#endif
};
static struct {
    uint8_t vol, last_vol; uint64_t entry, last, closer;
#ifdef GAME_BOTW2
    uint32_t ovl; AocFile *file;
#endif
} handles[AOC_NH];   /* entry = file index + 1; 0 is free;
   last, last_vol, closer: what a free slot last held and the thread that closed it (handle_close.h) */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static void need(int c, const char *m) { if (!c) runtime_fail(m); }
static pthread_once_t config_once = PTHREAD_ONCE_INIT;
static unsigned present_mask;   /* bit index - 1: the volume was extracted and indexed */
static void config_load(void) {
#ifdef GAME_DKB   /* an app packed before Bananza's add-on content (2026-11-23) has no such file, and no packs */
    char path[4096]; runtime_game_data_path("aoc-config.txt", path, sizeof path);
    if (access(path, R_OK)) return;
#endif
    present_mask =(unsigned)runtime_game_number("aoc-config.txt", "AOC_PRESENT_MASK");
    for (int i = 0; i < AOC_MAX; i++) {
        if (!((present_mask >> i) & 1)) continue;
        char key[32]; Vol *v = &vols[i];
        snprintf(key, sizeof key, "AOC%d_IMAGE_SIZE", v->index); v->image_size = runtime_game_number("aoc-config.txt", key);
        snprintf(key, sizeof key, "AOC%d_IMAGE_SHA256", v->index); v->image_sha = runtime_game_sha256("aoc-config.txt", key);
        snprintf(key, sizeof key, "AOC%d_INDEX_SHA256", v->index); v->index_sha = runtime_game_sha256("aoc-config.txt", key);
    }
}
static int present(const Vol *v) { pthread_once(&config_once, config_load); return (present_mask >> (v->index - 1)) & 1; }
static void vol_dir(const Vol *v, char *out, size_t cap) {
    const char *dir = getenv("TOTK_AOC");   /* the folder holding <index>/; default beside the game's RomFS */
    need(snprintf(out, cap, "%s/%d", dir && *dir ? dir : "extracted/" TOTK_GAME_DIR "/aoc", v->index) < (int)cap, "add-on content path");
}
static int vol_data_dir(const Vol *v, char *out, size_t cap) {
    const char *dir = getenv("TOTK_AOC_DATA");   /* optional external image folder (iOS Documents/GameData/aoc/<index>) */
    if (!dir || !*dir) return 0;
    need(snprintf(out, cap, "%s/%d", dir, v->index) < (int)cap, "add-on content data path");
    return 1;
}
static ssize_t aoc_pread(const Vol *v, void *buf, size_t n, off_t off) {
    if (!v->nchunks) return pread(v->image_fd, buf, n, off);
    uint64_t c = (uint64_t)off / v->chunk_size, o = (uint64_t)off % v->chunk_size;
    if (c >= v->nchunks) return 0;
    if (n > v->chunk_size - o) n = (size_t)(v->chunk_size - o);
    return pread(v->chunk_fds[c], buf, n, (off_t)o);
}
static Entry entry(const Vol *v, uint64_t i) { Entry e; memcpy(&e, v->index_bytes + 24 + i * 24, 24); return e; }
static const char *entry_name(const Vol *v, Entry e) { return (const char *)v->index_bytes + v->strings_offset + e.name; }
static uint64_t lower(const Vol *v, const char *name) { uint64_t lo = 0, hi = v->file_count; while (lo < hi) { uint64_t m = lo + (hi - lo) / 2; if (strcmp(entry_name(v, entry(v, m)), name) < 0) lo = m + 1; else hi = m; } return lo; }
#ifdef GAME_BOTW2
static void sha_overlay_file(int fd, uint64_t size, const char *expected, const char *what) {
    size_t cap = size < (8u << 20) ? (size_t)size : (8u << 20);
    CC_SHA256_CTX c; CC_SHA256_Init(&c);
    uint8_t *buf = malloc(cap ? cap : 1); need(buf != NULL, "aocup overlay hash buffer");
    for (uint64_t done = 0; done < size;) {
        size_t chunk = size - done > cap ? cap : (size_t)(size - done);
        ssize_t n = pread(fd, buf, chunk, (off_t)done);
        need(n > 0, "aocup overlay read");
        CC_SHA256_Update(&c, buf, (CC_LONG)n); done += (uint64_t)n;
    }
    uint8_t d[32]; char hex[65]; CC_SHA256_Final(d, &c); free(buf);
    for (unsigned i = 0; i < 32; i++) snprintf(hex + i * 2, 3, "%02x", d[i]);
    if (strcmp(hex, expected)) {
        fprintf(stderr, AOC_TAG "aocup overlay: %s SHA-256 %s, manifest says %s\n", what, hex, expected);
        overlay_content_fail(what);
    }
}
static int aocup_overlay_order(const void *a, const void *b) {
    uint64_t x = ((const AocOverlay *)a)->index, y = ((const AocOverlay *)b)->index;
    return (x > y) - (x < y);
}
static uint32_t aocup_overlay_slot(const Vol *v, uint64_t i) {
    size_t lo = 0, hi = v->noverlay;
    while (lo < hi) { size_t m = lo + (hi - lo) / 2; if (v->overlays[m].index < i) lo = m + 1; else hi = m; }
    return lo < v->noverlay && v->overlays[lo].index == i ? (uint32_t)(lo + 1) : 0;
}
/* Load player mod overrides from TOTK_ROMFS_MODS/manifest.tsv for the Upgrade Pack (aocup:, index 3).
   Because aocup: has higher priority than conorig:, mods overlaid only on conorig: are silently shadowed whenever
   aocup: holds an upgraded copy (2,796 overlapping files plus aocup:-only .TexH.sbfres). The manifest's original
   SHA-256 column refers to conorig: (or "-"), so we verify each matching mod file's size and SHA-256 on disk and keep
   its filesystem identity (dev, ino, size, mtime) for open-time verification, while skipping protected NS2 files.
   Built into a local table and published onto v only after the entire manifest passes validation. */
static void overlay_load(Vol *v) {
    const char *dir = getenv("TOTK_ROMFS_MODS");
    if (!dir || !*dir || !strcmp(dir, "0")) return;
    char path[4096]; need(snprintf(path, sizeof path, "%s/manifest.tsv", dir) < (int)sizeof path, "aocup overlay path");
    errno = 0; FILE *m = fopen(path, "r");
    if (!m) {
        if (errno == ENOENT) return;
        fprintf(stderr, AOC_TAG "aocup overlay: cannot open %s (%s)\n", path, strerror(errno));
        runtime_fail("aocup overlay manifest cannot be opened");
    }
    start_notice_mods(dir);
    AocOverlay *ov = NULL; size_t nov = 0, cap = 0, skipped = 0;
    ManifestReader mr; manifest_reader_init(&mr, m);
    char line[8192];
    for (;;) {
        ManifestLineStatus st_line = manifest_reader_next(&mr, line, sizeof line);
        if (st_line == MANIFEST_LINE_EOF) break;
        if (st_line == MANIFEST_LINE_ERR_IO) { fclose(m); runtime_fail("aocup overlay manifest read error"); }
        if (st_line == MANIFEST_LINE_ERR_NUL) { fclose(m); runtime_fail("aocup overlay manifest line contains NUL byte"); }
        if (st_line == MANIFEST_LINE_ERR_LONG) { fclose(m); runtime_fail("aocup overlay manifest line too long"); }
        if (!line[0] || line[0] == '#') continue;
        const char *name = NULL, *sha = NULL, *orig = NULL; uint64_t size = 0;
        if (!manifest_parse_line(line, &name, &size, &sha, &orig)) { fclose(m); runtime_fail("aocup overlay manifest line"); }
        if (!romfs_path_valid_relative(name)) { fclose(m); runtime_fail("aocup overlay path"); }
        uint64_t i = lower(v, name);
        if (i >= v->file_count || strcmp(entry_name(v, entry(v, i)), name)) continue;
        if (bw2_overlay_path_blocked(name)) {
            fprintf(stderr, AOC_TAG "aocup overlay: skipping protected NS2 file %s\n", name);
            skipped++; continue;
        }
        Entry orig_e = entry(v, i);
        char file[8200]; need(snprintf(file, sizeof file, "%s/%s", dir, name) < (int)sizeof file, "aocup overlay file path");
        struct stat st; int fd = overlay_file_check(file, size, &st);
        sha_overlay_file(fd, size, sha, name);
        char why[256] = "";
        if (bw2_overlay_fd_blocked(name, fd, size, v->image_fd, orig_e.offset, orig_e.size, pread, why, sizeof why)) {
            close(fd);
            fprintf(stderr, AOC_TAG "aocup overlay: skipping protected NS2 archive %s (%s)\n", name, why);
            skipped++; continue;
        }
        close(fd);
        if (nov == cap) {
            cap = cap ? cap * 2 : 16;
            ov = realloc(ov, cap * sizeof *ov);
            need(ov != NULL, "aocup overlay table");
        }
        char *copy = strdup(file); need(copy != NULL, "aocup overlay path copy");
        ov[nov++] = (AocOverlay){i, size, copy, st.st_dev, st.st_ino, st.st_mtimespec};
    }
    fclose(m);
    if (nov) {
        qsort(ov, nov, sizeof *ov, aocup_overlay_order);
        for (size_t k = 1; k < nov; k++)
            if (ov[k].index == ov[k - 1].index)
                overlay_same_file_fail(entry_name(v, entry(v, ov[k].index)), ov[k - 1].path, ov[k].path);
    }
    v->overlays = ov; v->noverlay = nov; v->overlay_cap = cap;
    if (nov || skipped)
        fprintf(stderr, AOC_TAG "aocup overlay: %zu files from %s (%zu protected skipped)\n", nov, dir, skipped);
    start_notice_off();
}
#endif
static void sha_fd(int fd, const char *expected, uint64_t total, const char *what) {
    CC_SHA256_CTX c; CC_SHA256_Init(&c); uint8_t *buf = malloc(8 << 20); need(buf != NULL, "hash buffer"); uint64_t done = 0;
    for (;;) { ssize_t n = pread(fd, buf, 8 << 20, (off_t)done); if (n < 0) runtime_fail("add-on content read"); if (!n) break; CC_SHA256_Update(&c, buf, (CC_LONG)n); done += (uint64_t)n;
        if (total) runtime_boot_progress(what, done, total); }
    free(buf);
    uint8_t d[32]; CC_SHA256_Final(d, &c); char hex[65]; for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    if (total && done != total) runtime_fail("add-on content image size changed while hashing");
    if (strcmp(hex, expected)) { fprintf(stderr, AOC_TAG "add-on content %s: SHA-256 %s, expected %s\n", what, hex, expected); runtime_fail("add-on content image does not match the extraction record"); }
}
static void sha_vol(const Vol *v, const char *expected, uint64_t total, const char *what) {
    CC_SHA256_CTX c; CC_SHA256_Init(&c); uint8_t *buf = malloc(8 << 20); need(buf != NULL, "hash buffer"); uint64_t done = 0;
    for (;;) { ssize_t n = aoc_pread(v, buf, 8 << 20, (off_t)done); if (n < 0) runtime_fail("add-on content read"); if (!n) break; CC_SHA256_Update(&c, buf, (CC_LONG)n); done += (uint64_t)n;
        if (total && (done % (256u << 20) < (8u << 20) || done == total)) runtime_boot_progress(what, done, total); }
    free(buf);
    uint8_t d[32]; CC_SHA256_Final(d, &c); char hex[65]; for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    if (total && done != total) runtime_fail("add-on content image size changed while hashing");
    if (strcmp(hex, expected)) { fprintf(stderr, AOC_TAG "add-on content %s: SHA-256 %s, expected %s\n", what, hex, expected); runtime_fail("add-on content image does not match the extraction record"); }
}
typedef struct { uint64_t size, dev, ino; int64_t mtime_s, mtime_ns, ctime_s, ctime_ns; char sha[65]; } Proof;
static Proof proof_for(const struct stat *s, const char *sha, int is_external) {
    Proof p; memset(&p, 0, sizeof p); p.size = (uint64_t)s->st_size; p.dev = (uint64_t)s->st_dev; p.ino = (uint64_t)s->st_ino;
#if !TARGET_OS_IPHONE
    (void)is_external;
    p.mtime_s = s->st_mtimespec.tv_sec; p.mtime_ns = s->st_mtimespec.tv_nsec; p.ctime_s = s->st_ctimespec.tv_sec; p.ctime_ns = s->st_ctimespec.tv_nsec;
#else
    if (is_external) {
        /* Writable Documents/GameData/aoc/<idx>/romfs.bin: bind dev/ino/mtime (omit ctime like chunk_proofs so app
           reinstalls keep valid proofs while equal-sized replacements re-run full SHA-256). */
        p.mtime_s = s->st_mtimespec.tv_sec; p.mtime_ns = s->st_mtimespec.tv_nsec;
    } else {
        /* iOS rewrites ctime and birthtime when a sealed app bundle is read for the first time (romfs.c proof_equal), and a
           reinstall moves the bundle: the record names the bytes only (size and the expected SHA-256 the hash proved). */
        p.dev = p.ino = 0;
    }
#endif
    snprintf(p.sha, sizeof p.sha, "%s", sha); return p;
}
/* The image's full SHA-256 once; afterwards a record of the file's identity (size, inode, times, expected hash) in the
   volume's folder (TOTK_ROMFS_PROOF_DIR elsewhere, as romfs.c); TOTK_ROMFS_VERIFY=full hashes again. */
static void verify_image_ex(Vol *v, const char *dir, int is_external) {
    const char *pdir = getenv("TOTK_ROMFS_PROOF_DIR"); if (pdir && *pdir) dir = pdir;
    struct stat st; need(fstat(v->image_fd, &st) == 0 && S_ISREG(st.st_mode) && (uint64_t)st.st_size == v->image_size, "add-on content image size");
    Proof want = proof_for(&st, v->image_sha, is_external), saved;
    char path[4096], tmp[4096]; need(snprintf(path, sizeof path, "%s/.aoc%d-verified-v1", dir, v->index) < (int)sizeof path, "add-on content proof path");
    int force = getenv("TOTK_ROMFS_VERIFY") && !strcmp(getenv("TOTK_ROMFS_VERIFY"), "full");
    int pf = open(path, O_RDONLY | O_NOFOLLOW);
    if (pf >= 0) { int ok = read(pf, &saved, sizeof saved) == (ssize_t)sizeof saved; close(pf);
        if (ok && !force && !memcmp(&saved, &want, sizeof want)) { fprintf(stderr, AOC_TAG "add-on content %d unchanged; reused the SHA-256 verification record\n", v->index); return; } }
    char what[64]; snprintf(what, sizeof what, "%s %d", TOTK_UI("校验追加内容", "Verifying add-on content"), v->index);
    fprintf(stderr, AOC_TAG "verifying add-on content %d SHA-256 (%llu bytes)%s\n", v->index, (unsigned long long)v->image_size, force ? " [forced]" : "");
    for (int pass = 1, steady = 0; !steady; pass++) {
        sha_fd(v->image_fd, v->image_sha, v->image_size, what);
        struct stat now; need(fstat(v->image_fd, &now) == 0 && (uint64_t)now.st_size == v->image_size, "add-on content image stat");
        steady = image_steady("add-on content", &st, &now, pass); need(steady >= 0, "add-on content changed during verification");
        st = now; want = proof_for(&st, v->image_sha, is_external);
    }
    if (snprintf(tmp, sizeof tmp, "%s/.aoc%d-verified-v1.%ld.tmp", dir, v->index, (long)getpid()) >= (int)sizeof tmp) return;
    int out = open(tmp, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (out >= 0) { int ok = write(out, &want, sizeof want) == (ssize_t)sizeof want && fsync(out) == 0; close(out); if (!ok || rename(tmp, path) != 0) unlink(tmp); }
}
__attribute__((unused)) static void verify_image(Vol *v, const char *dir) { verify_image_ex(v, dir, 0); }
static void chunk_proofs(const Vol *v, Proof *out) {
    /* As romfs.c chunk_proofs: omit ctime so reinstalling an iOS app keeps the proof for unchanged Documents/GameData parts. */
    for (unsigned c = 0; c < v->nchunks; c++) {
        struct stat st; need(fstat(v->chunk_fds[c], &st) == 0 && S_ISREG(st.st_mode), "add-on content part stat");
        Proof p; memset(&p, 0, sizeof p);
        p.size = (uint64_t)st.st_size; p.dev = (uint64_t)st.st_dev; p.ino = (uint64_t)st.st_ino;
        p.mtime_s = st.st_mtimespec.tv_sec; p.mtime_ns = st.st_mtimespec.tv_nsec;
        snprintf(p.sha, sizeof p.sha, "%s", v->image_sha);
        out[c] = p;
    }
}
static void verify_chunks(Vol *v, const char *dir) {
    const char *pdir = getenv("TOTK_ROMFS_PROOF_DIR"); if (pdir && *pdir) dir = pdir;
    Proof want[AOC_MAX_CHUNKS], saved[AOC_MAX_CHUNKS], after[AOC_MAX_CHUNKS];
    size_t bytes = v->nchunks * sizeof(Proof); chunk_proofs(v, want);
    char path[4096], tmp[4096]; need(snprintf(path, sizeof path, "%s/.aoc%d-verified-parts-v1", dir, v->index) < (int)sizeof path, "add-on content proof path");
    int force = getenv("TOTK_ROMFS_VERIFY") && !strcmp(getenv("TOTK_ROMFS_VERIFY"), "full");
    int pf = open(path, O_RDONLY | O_NOFOLLOW);
    if (pf >= 0) {
        struct stat pst; int ok = fstat(pf, &pst) == 0 && (size_t)pst.st_size == bytes && read(pf, saved, bytes) == (ssize_t)bytes;
        close(pf);
        if (ok && !force && !memcmp(saved, want, bytes)) { fprintf(stderr, AOC_TAG "add-on content %d unchanged (%u parts); reused the SHA-256 verification record\n", v->index, v->nchunks); return; }
    }
    char what[64]; snprintf(what, sizeof what, "%s %d", TOTK_UI("校验追加内容", "Verifying add-on content"), v->index);
    fprintf(stderr, AOC_TAG "verifying add-on content %d SHA-256 (%llu bytes, %u parts)%s\n", v->index, (unsigned long long)v->image_size, v->nchunks, force ? " [forced]" : "");
    sha_vol(v, v->image_sha, v->image_size, what);
    chunk_proofs(v, after);
    int steady = !memcmp(want, after, bytes);
    need(steady, "add-on content parts changed during verification");
    if (snprintf(tmp, sizeof tmp, "%s/.aoc%d-verified-parts-v1.%ld.tmp", dir, v->index, (long)getpid()) >= (int)sizeof tmp) return;
    int out = open(tmp, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (out >= 0) { int ok = write(out, after, bytes) == (ssize_t)bytes && fsync(out) == 0; close(out); if (!ok || rename(tmp, path) != 0) unlink(tmp); }
}
static int open_split_image(Vol *v, const char *dir) {
    char path[4200]; uint64_t total = 0; v->nchunks = 0; v->chunk_size = 0;
    for (unsigned i = 0; i < AOC_MAX_CHUNKS && total < v->image_size; i++) {
        need(snprintf(path, sizeof path, "%s/romfs.bin.%03u", dir, i) < (int)sizeof path, "add-on content part path");
        int fd = open(path, O_RDONLY);
        if (fd < 0) break;
        struct stat st; need(fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0, "add-on content part stat");
        if (i == 0) v->chunk_size = (uint64_t)st.st_size;
        else if ((uint64_t)st.st_size > v->chunk_size) runtime_fail("add-on content part size mismatch");
        v->chunk_fds[v->nchunks++] = fd;
        total += (uint64_t)st.st_size;
    }
    if (!v->nchunks) return 0;
    for (unsigned i = 0; i + 1 < v->nchunks; i++) {
        struct stat st; need(fstat(v->chunk_fds[i], &st) == 0 && (uint64_t)st.st_size == v->chunk_size, "add-on content interior part truncated");
    }
    need(total == v->image_size, "add-on content split image size");
    v->image_fd = v->chunk_fds[0];
    return 1;
}
static int split_marker_committed(const Vol *v, const char *dir) {
    if (!v->image_sha || strlen(v->image_sha) != 64) return 0;
    char path[4200];
    if (snprintf(path, sizeof path, "%s/romfs.sha256", dir) >= (int)sizeof path) return 0;
    int fd = open(path, O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return 0;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 64 || st.st_size > 256) { close(fd); return 0; }
    char buf[257];
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n < 64) return 0;
    buf[n] = '\0';
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ' || buf[n - 1] == '\t'))
        buf[--n] = '\0';
    return n == 64 && !strcmp(buf, v->image_sha);
}
static int has_split_fragment(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return 0;
    int found = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, "romfs.bin.", 10)) continue;
        const char *p = de->d_name + 10;
        if (!*p) continue;
        int digits = 1;
        for (; *p; p++) if (*p < '0' || *p > '9') { digits = 0; break; }
        if (digits) { found = 1; break; }
    }
    closedir(d);
    return found;
}
static int open_vol_image(Vol *v, const char *img_dir) {
    /* When install_device.py has committed split parts for this exact image SHA (romfs.sha256 == v->image_sha),
       prefer the split image so a stale monolithic romfs.bin left in Documents/GameData/aoc/<idx>/ cannot shadow it. */
    int prefer_split = split_marker_committed(v, img_dir);
    if (prefer_split) {
        if (open_split_image(v, img_dir)) return 1;
        if (has_split_fragment(img_dir)) runtime_fail("add-on content split image missing part 0");
    }
    char path[4200];
    need(snprintf(path, sizeof path, "%s/romfs.bin", img_dir) < (int)sizeof path, "add-on content image path");
    v->image_fd = open(path, O_RDONLY);
    if (v->image_fd >= 0) {
        v->nchunks = 0;
        return 0;
    }
    if (!prefer_split && open_split_image(v, img_dir)) return 1;
    runtime_fail("add-on content image missing");
    return 0;
}
static void vol_load(Vol *v) {
    if (atomic_load_explicit(&v->loaded, memory_order_acquire)) return;
    pthread_mutex_lock(&v->load_lock);
    if (atomic_load_explicit(&v->loaded, memory_order_acquire)) { pthread_mutex_unlock(&v->load_lock); return; }
    need(present(v), "add-on content not extracted");
    char dir[4096], data_dir[4096], path[4200]; vol_dir(v, dir, sizeof dir);
    need(snprintf(path, sizeof path, "%s/runtime-index.bin", dir) < (int)sizeof path, "add-on content index path");
    int fd = open(path, O_RDONLY); need(fd >= 0, "add-on content index missing (games/botw/scripts/extract_aoc_romfs.py, then make)");
    struct stat st; need(fstat(fd, &st) == 0 && st.st_size >= 24 && st.st_size < 64 * 1024 * 1024, "add-on content index size");
    sha_fd(fd, v->index_sha, 0, "index");
    v->index_size = (size_t)st.st_size; v->index_bytes = mmap(NULL, v->index_size, PROT_READ, MAP_PRIVATE, fd, 0); close(fd); need(v->index_bytes != MAP_FAILED, "map add-on content index");
    need(!memcmp(v->index_bytes, "TOTKRFS1", 8), "add-on content index format"); memcpy(&v->file_count, v->index_bytes + 8, 8); memcpy(&v->strings_offset, v->index_bytes + 16, 8);
    need(v->file_count < 1000000 && v->strings_offset == 24 + v->file_count * 24 && v->strings_offset < v->index_size, "add-on content index layout");
    const char *previous = NULL;
    for (uint64_t i = 0; i < v->file_count; i++) { Entry e = entry(v, i);
        need(e.offset <= v->image_size && e.size <= v->image_size - e.offset, "add-on content file bounds");
        need(e.name < v->index_size - v->strings_offset && e.len > 1 && e.len <= v->index_size - v->strings_offset - e.name, "add-on content name bounds");
        const char *n = entry_name(v, e); need(n[e.len - 1] == 0 && strlen(n) == e.len - 1 && romfs_path_valid_relative(n), "add-on content file name");
        need(!previous || strcmp(previous, n) < 0, "add-on content index order"); previous = n; }
    const char *img_dir = dir;
    if (vol_data_dir(v, data_dir, sizeof data_dir)) {
        char p0[4200], p1[4200];
        if ((snprintf(p0, sizeof p0, "%s/romfs.bin", data_dir) < (int)sizeof p0 && access(p0, R_OK) == 0) ||
            (snprintf(p1, sizeof p1, "%s/romfs.bin.000", data_dir) < (int)sizeof p1 && access(p1, R_OK) == 0))
            img_dir = data_dir;
    }
    int is_external = img_dir != dir;
    if (open_vol_image(v, img_dir)) {
        verify_chunks(v, img_dir);
    } else {
        verify_image_ex(v, img_dir, is_external);
    }
#ifdef GAME_BOTW2
    if (v->index == 3) overlay_load(v);
#endif
    atomic_store_explicit(&v->loaded, 1, memory_order_release);
    pthread_mutex_unlock(&v->load_lock);
    fprintf(stderr, AOC_TAG "add-on content %d ready: %llu files, %llu bytes%s\n", v->index, (unsigned long long)v->file_count, (unsigned long long)v->image_size, v->nchunks ? " (split)" : "");
}
/* nn::aoc */
void runtime_aoc_announce(void) {
    int n = 0; for (int i = 0; i < AOC_MAX; i++) n += present(&vols[i]);
    fprintf(stderr, AOC_TAG "add-on content: %d of %d packs extracted (TOTK_AOC: the folder holding <index>/romfs.bin)\n", n, AOC_MAX);
}
int runtime_aoc_count(void) { int n = 0; for (int i = 0; i < AOC_MAX; i++) n += present(&vols[i]); return n; }
int runtime_aoc_list(int *out, int offset, int count) {
    int n = 0, seen = 0;
    for (int i = 0; i < AOC_MAX && n < count; i++) { if (!present(&vols[i])) continue; if (seen++ < offset) continue; if (out) out[n] = vols[i].index; n++; }
    return n;
}
/* nn::fs */
unsigned runtime_aoc_cache_size(uint64_t *out, int index) {
    if (!out || index < 1 || index > AOC_MAX) return INVALID;
    *out = 0;
#if defined(GAME_DKB) || defined(GAME_BOTW2)   /* a real mount's cache is the size of the pack's file table (nxnative hle_fs.c): this index's, at least a page */
    *out = 0x1000; const Vol *v = &vols[index - 1]; char dir[4096], path[4200]; struct stat st;
    if (present(v)) { vol_dir(v, dir, sizeof dir);
        if (snprintf(path, sizeof path, "%s/runtime-index.bin", dir) < (int)sizeof path && !stat(path, &st) && (uint64_t)st.st_size > *out) *out = (uint64_t)st.st_size; }
#endif
    return 0;
}
unsigned runtime_aoc_mount(const char *name, int index, void *cache, uint64_t size) {
    (void)cache; (void)size;
    if (!name || !*name || strlen(name) >= sizeof vols[0].mount || strchr(name, '/') || strchr(name, ':') || index < 1 || index > AOC_MAX) return INVALID;
    Vol *v = &vols[index - 1]; if (!present(v)) return NOT_FOUND;
    vol_load(v);
    pthread_mutex_lock(&lock); snprintf(v->mount, sizeof v->mount, "%s", name); pthread_mutex_unlock(&lock);
    fprintf(stderr, AOC_TAG "fs mount %s: -> add-on content %d\n", name, index);
    return 0;
}
static Vol *vol_of_path(const char *path, const char **rel) {
    if (!path) return NULL;
    Vol *found = NULL; char mname[32] = "";
    pthread_mutex_lock(&lock);
    for (int i = 0; i < AOC_MAX; i++) {
        Vol *v = &vols[i];
        if (!atomic_load_explicit(&v->loaded, memory_order_acquire) || !v->mount[0]) continue;
        size_t n = strlen(v->mount);
        if (strncmp(path, v->mount, n) || path[n] != ':') continue;
        memcpy(mname, v->mount, n + 1); found = v; break;
    }
    pthread_mutex_unlock(&lock);
    if (found && rel) *rel = romfs_path_relative(mname, path);
    return found;
}
int runtime_aoc_owns(const char *path) { return vol_of_path(path, NULL) != NULL; }
int runtime_aoc_owns_name(const char *name) {
    if (!name || !*name) return 0;
    int own = 0;
    pthread_mutex_lock(&lock);
    for (int i = 0; i < AOC_MAX; i++)
        if (atomic_load_explicit(&vols[i].loaded, memory_order_acquire) && vols[i].mount[0] && !strcmp(vols[i].mount, name)) { own = 1; break; }
    pthread_mutex_unlock(&lock);
    return own;
}
void runtime_aoc_unmount(const char *name) {
    if (!name || !*name) return;
    int unmounted[AOC_MAX], count = 0;
    pthread_mutex_lock(&lock);
    for (int i = 0; i < AOC_MAX; i++)
        if (atomic_load_explicit(&vols[i].loaded, memory_order_acquire) && vols[i].mount[0] && !strcmp(vols[i].mount, name)) {
            vols[i].mount[0] = 0; unmounted[count++] = vols[i].index;
        }
    pthread_mutex_unlock(&lock);
    for (int i = 0; i < count; i++) fprintf(stderr, AOC_TAG "fs unmount %s (add-on content %d)\n", name, unmounted[i]);
}
/* TOTK_AOC_TRACE=1: which files of the packs the game opens (the first 256, and every file it asks for that is not there). */
static void trace_open(const char *path, int found, int overlay) {
    static int on = -1; static _Atomic int shown;
    if (on < 0) { const char *e = getenv("TOTK_AOC_TRACE"); on = e && *e && strcmp(e, "0"); }
    if (on && (!found || atomic_fetch_add(&shown, 1) < 256)) fprintf(stderr, AOC_TAG "add-on open %s: %s\n", path, found ? (overlay ? "ok (overlay)" : "ok") : "NOT FOUND");
}
unsigned runtime_aoc_open(uint64_t *out, const char *path, int mode) {
    const char *p = NULL; Vol *v = vol_of_path(path, &p);
    if (!out || mode != 1) return UNSUPPORTED;
    if (!v || !p) return NOT_FOUND;
    uint64_t i = lower(v, p); int found = i < v->file_count && !strcmp(p, entry_name(v, entry(v, i)));
#ifdef GAME_BOTW2
    uint32_t ov = found ? aocup_overlay_slot(v, i) : 0; AocFile *ofile = NULL;
#else
    uint32_t ov = 0;
#endif
    trace_open(path, found, ov != 0);
    if (!found) return NOT_FOUND;
#ifdef GAME_BOTW2
    if (ov) {
        const AocOverlay *o = &v->overlays[ov - 1];
        int fd = open(o->path, O_RDONLY | O_CLOEXEC);
        struct stat st;
        if (fd < 0 || fstat(fd, &st) != 0 || (uint64_t)st.st_size != o->size || st.st_dev != o->dev || st.st_ino != o->ino ||
            st.st_mtimespec.tv_sec != o->mtime.tv_sec || st.st_mtimespec.tv_nsec != o->mtime.tv_nsec) {
            if (fd >= 0) close(fd);
            fprintf(stderr, AOC_TAG "aocup overlay: %s is missing or changed since the start check\n", o->path);
            runtime_fail("aocup overlay file changed while the game ran (restart the game)");
        }
        ofile = malloc(sizeof *ofile);
        if (!ofile) { close(fd); runtime_fail("aocup overlay file allocation"); }
        ofile->fd = fd; atomic_init(&ofile->refs, 1);
    }
#endif
    pthread_mutex_lock(&lock);
    for (unsigned j = 1; j < AOC_NH; j++) if (!handles[j].entry) {
        handles[j].vol = (uint8_t)(v - vols); handles[j].entry = i + 1;
#ifdef GAME_BOTW2
        handles[j].ovl = ov; handles[j].file = ofile;
#endif
        *out = AOC_HANDLE_BASE + j; pthread_mutex_unlock(&lock); return 0;
    }
    pthread_mutex_unlock(&lock);
#ifdef GAME_BOTW2
    aoc_file_put(ofile);
#endif
    runtime_fail("add-on content file handle table full"); return INVALID;
}
int runtime_aoc_handle(uint64_t h) { return h > AOC_HANDLE_BASE && h < AOC_HANDLE_BASE + AOC_NH; }
#ifdef GAME_BOTW2
static int handle_entry(uint64_t h, Vol **v, Entry *e, uint32_t *ovl, AocFile **ofile) {
    if (!runtime_aoc_handle(h)) return 0;
    uint64_t j = h - AOC_HANDLE_BASE;
    pthread_mutex_lock(&lock);
    uint64_t i = handles[j].entry; uint8_t vi = handles[j].vol;
    uint32_t ov = i ? handles[j].ovl : 0;
    AocFile *f = (i && ov) ? handles[j].file : NULL;
    if (f && ofile) atomic_fetch_add_explicit(&f->refs, 1, memory_order_relaxed);
    pthread_mutex_unlock(&lock);
    if (!i) return 0;
    if (ovl) *ovl = ov;
    if (ofile) *ofile = f;
    *v = &vols[vi]; *e = entry(*v, i - 1); return 1;
}
#else
static int handle_entry(uint64_t h, Vol **v, Entry *e) {
    if (!runtime_aoc_handle(h)) return 0;
    pthread_mutex_lock(&lock); uint64_t i = handles[h - AOC_HANDLE_BASE].entry; uint8_t vi = handles[h - AOC_HANDLE_BASE].vol; pthread_mutex_unlock(&lock);
    if (!i) return 0; *v = &vols[vi]; *e = entry(*v, i - 1); return 1;
}
#endif
unsigned runtime_aoc_read(uint64_t *out, uint64_t h, int64_t offset, void *buffer, uint64_t size) {
    Vol *v; Entry e;
#ifdef GAME_BOTW2
    uint32_t ov = 0; AocFile *ofile = NULL;
    if (!out || offset < 0 || !handle_entry(h, &v, &e, &ov, &ofile)) return INVALID;
    int rfd = v->image_fd; uint64_t base = e.offset, fsize = e.size;
    if (ov) {
        if (!ofile) return INVALID;
        rfd = ofile->fd; base = 0; fsize = v->overlays[ov - 1].size;
    }
    if ((uint64_t)offset > fsize || (!buffer && size)) { aoc_file_put(ofile); return INVALID; }
#ifdef AOC_TEST_BEFORE_PREAD
    if (ov) AOC_TEST_BEFORE_PREAD(rfd);
#endif
#else
    if (!out || offset < 0 || !handle_entry(h, &v, &e)) return INVALID;
    uint64_t base = e.offset, fsize = e.size;
    if ((uint64_t)offset > fsize || (!buffer && size)) return INVALID;
#endif
    uint64_t n = size; if (n > fsize - (uint64_t)offset) n = fsize - (uint64_t)offset; uint64_t done = 0;
    dm_guest_write_prepare(buffer, (size_t)n);
    while (done < n) { size_t chunk = (size_t)(n - done); if (chunk > 8 << 20) chunk = 8 << 20;
#ifdef GAME_BOTW2
        ssize_t r = ov ? pread(rfd, (uint8_t *)buffer + done, chunk, (off_t)(base + (uint64_t)offset + done))
                       : aoc_pread(v, (uint8_t *)buffer + done, chunk, (off_t)(base + (uint64_t)offset + done));
#else
        ssize_t r = aoc_pread(v, (uint8_t *)buffer + done, chunk, (off_t)(base + (uint64_t)offset + done));
#endif
        if (r <= 0) {
#ifdef GAME_BOTW2
            aoc_file_put(ofile);
#endif
            runtime_fail("add-on content read failure");
        }
        done += (uint64_t)r; }
#ifdef GAME_BOTW2
    aoc_file_put(ofile);
#endif
    *out = done; return 0;
}
unsigned runtime_aoc_size(int64_t *out, uint64_t h) {
    Vol *v; Entry e;
#ifdef GAME_BOTW2
    uint32_t ov = 0;
    if (!out || !handle_entry(h, &v, &e, &ov, NULL)) return INVALID;
    if (ov) { *out = (int64_t)v->overlays[ov - 1].size; return 0; }
#else
    if (!out || !handle_entry(h, &v, &e)) return INVALID;
#endif
    *out = (int64_t)e.size; return 0;
}
void runtime_aoc_close(uint64_t h) {   /* the check and the release under one lock (PR #2564, handle_close.h) */
    if (!runtime_aoc_handle(h)) handle_close_fail("close invalid add-on content handle", h, NULL, 0);
    uint64_t j = h - AOC_HANDLE_BASE; pthread_mutex_lock(&lock);
    if (!handles[j].entry) {
        Vol *v = &vols[handles[j].last_vol]; uint64_t last = handles[j].last, closer = handles[j].closer; pthread_mutex_unlock(&lock);
        handle_close_fail("close invalid add-on content handle", h,
                          !last ? "" : atomic_load_explicit(&v->loaded, memory_order_acquire) && last - 1 < v->file_count ? entry_name(v, entry(v, last - 1)) : "a file of add-on content", closer);
    }
#ifdef GAME_BOTW2
    AocFile *f = handles[j].ovl ? handles[j].file : NULL;
    handles[j].ovl = 0; handles[j].file = NULL;
#endif
    handles[j].last = handles[j].entry; handles[j].last_vol = handles[j].vol; handles[j].entry = 0; handles[j].closer = handle_thread();
    pthread_mutex_unlock(&lock);
#ifdef GAME_BOTW2
    aoc_file_put(f);
#endif
}
unsigned runtime_aoc_entry_type(int *out, const char *path) {
    const char *p = NULL; Vol *v = vol_of_path(path, &p); if (!out) return INVALID; if (!v || !p) return NOT_FOUND;
    uint64_t i = lower(v, p); if (i < v->file_count && !strcmp(entry_name(v, entry(v, i)), p)) { *out = 1; return 0; }
    char dir[4096]; if (snprintf(dir, sizeof dir, "%s/", p) >= (int)sizeof dir) return INVALID;
    i = lower(v, dir); if (i < v->file_count && !strncmp(entry_name(v, entry(v, i)), dir, strlen(dir))) { *out = 0; return 0; }
    return NOT_FOUND;
}
#endif
