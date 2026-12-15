/* ShooterGame-Switch.pak (version 11) as a read-only layer under the loose RomFS.
   The cooked card keeps ICU and the rest of the content here. The index is the
   path-hash primary index plus the full directory index; file bytes are zlib
   (compression slot 1), Oodle (slot 2) or stored. Oodle is the game's own
   OodleLZ_Decompress, called in this process with a caller scratch buffer. */
#include "fs_host.h"
#include "runtime.h"
#include <CommonCrypto/CommonDigest.h>
#include <errno.h>
#include <stdatomic.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <zlib.h>

#define PAK_REL "ShooterGame/Content/Paks/ShooterGame-Switch.pak"
#define PAK_MAX (1024u << 20)
#define PAK_MAX_SRCS 32

enum { COMP_NONE = 0, COMP_ZLIB = 1, COMP_OODLE = 2 };

typedef struct {
    int fd;              /* -1 = base ShooterGame-Switch.pak via runtime_romfs_loose_pread */
    uint64_t base;       /* byte offset of .pak inside .img (0 for base) */
    uint64_t size;       /* .pak size in bytes */
    uint8_t *encoded;
    uint32_t encoded_size;
    uint8_t comp_map[8]; /* pak compression slot 1..4 -> COMP_ZLIB / COMP_OODLE */
} PakSrc;

static pthread_once_t once = PTHREAD_ONCE_INIT;
static int ready;
static PakSrc srcs[PAK_MAX_SRCS];
static int nsrcs;
typedef struct { uint32_t str; uint32_t enc; uint8_t dir; uint8_t src; } Rec;
static Rec *recs;
static char *strs;
static uint32_t nrec, recs_cap, strs_len, strs_cap;
static const char *sort_strs;
static int sort_desc;   /* 1: later pak sources (DLCs) win duplicate paths; 0: base-first */

static int rec_cmp(const void *a, const void *b) {
    const Rec *ra = (const Rec *)a, *rb = (const Rec *)b;
    int c = strcasecmp(sort_strs + ra->str, sort_strs + rb->str);
    if (c) return c;
    return sort_desc ? (int)rb->src - (int)ra->src : (int)ra->src - (int)rb->src;
}
static int rec_key(const void *key, const void *elem) {
    return strcasecmp(key, sort_strs + ((const Rec *)elem)->str);
}

static int pread_src(const PakSrc *s, uint64_t off, void *buf, uint64_t n) {
    if (off + n > s->size) return -1;
    if (s->fd < 0) return runtime_romfs_loose_pread(PAK_REL, off, buf, n);
    uint64_t done = 0;
    while (done < n) {
        ssize_t r = pread(s->fd, (uint8_t *)buf + done, (size_t)(n - done), (off_t)(s->base + off + done));
        if (r < 0) { if (errno == EINTR) continue; return -1; }
        if (!r) return -1;
        done += (uint64_t)r;
    }
    return 0;
}
static int rd_u32(const uint8_t *p, uint32_t n, uint32_t *q, uint32_t *out) {
    if (*q + 4 > n) return 0;
    memcpy(out, p + *q, 4); *q += 4; return 1;
}
static int rd_str(const uint8_t *p, uint32_t n, uint32_t *q, char *out, uint32_t cap) {
    int32_t len; if (!rd_u32(p, n, q, (uint32_t *)&len) || !len) return 0;
    if (len < 0) {
        uint32_t bytes = (uint32_t)(-len) * 2;
        if (*q + bytes > n || (uint32_t)(-len) >= cap) return 0;
        for (int32_t i = 0; i < -len - 1; i++) out[i] = (char)p[*q + (uint32_t)i * 2];
        out[-len - 1] = 0; *q += bytes; return 1;
    }
    if (*q + (uint32_t)len > n || (uint32_t)len >= cap) return 0;
    memcpy(out, p + *q, (uint32_t)len - 1); out[len - 1] = 0; *q += (uint32_t)len; return 1;
}
static int add_rec(const char *path, uint32_t enc, int dir, int src_idx) {
    uint32_t n = (uint32_t)strlen(path) + 1;
    if (strs_len + n > strs_cap) { uint32_t cap = strs_cap ? strs_cap : 1u << 20; while (cap < strs_len + n) cap *= 2; char *g = realloc(strs, cap); if (!g) return 0; strs = g; strs_cap = cap; }
    if (nrec + 1 > recs_cap) { uint32_t cap = recs_cap ? recs_cap * 2 : 4096; Rec *g = realloc(recs, cap * sizeof *recs); if (!g) return 0; recs = g; recs_cap = cap; }
    memcpy(strs + strs_len, path, n);
    recs[nrec++] = (Rec){strs_len, enc, (uint8_t)dir, (uint8_t)src_idx}; strs_len += n; return 1;
}
static void add_dir_chain(const char *dir, int src_idx) {
    char buf[1100];
    size_t len = strlen(dir);
    if (!len || len >= sizeof buf) return;
    memcpy(buf, dir, len + 1);
    add_rec(buf, 0, 1, src_idx);
    while (len > 0) {
        char *sl = strrchr(buf, '/');
        if (!sl) break;
        *sl = 0;
        len = (size_t)(sl - buf);
        if (len) add_rec(buf, 0, 1, src_idx);
    }
}
static void strip_mount_prefix(const char *mount, char *out, size_t cap) {
    const char *p = mount;
    while (*p) {
        if (p[0] == '.' && p[1] == '.' && (p[2] == '/' || p[2] == '\\')) { p += 3; continue; }
        if (*p == '/' || *p == '\\') { p++; continue; }
        break;
    }
    size_t len = strlen(p);
    while (len && (p[len - 1] == '/' || p[len - 1] == '\\')) len--;
    if (!len || len + 2 > cap) { out[0] = 0; return; }
    for (size_t i = 0; i < len; i++) out[i] = (p[i] == '\\') ? '/' : p[i];
    out[len] = '/';
    out[len + 1] = 0;
}
static int load_one_pak(int src_idx) {
    PakSrc *s = &srcs[src_idx];
    if (s->size < 220) return -1;
    uint8_t tail[220];
    if (pread_src(s, s->size - 220, tail, 220)) return -1;
    uint8_t *mag = NULL;
    for (int i = 220 - 4; i >= 0; i--) if (tail[i] == 0xe1 && tail[i + 1] == 0x12 && tail[i + 2] == 0x6f && tail[i + 3] == 0x5a) { mag = tail + i; break; }
    if (!mag) return -1;
    uint64_t index_off, index_size; uint32_t ver;
    memcpy(&ver, mag + 4, 4); memcpy(&index_off, mag + 8, 8); memcpy(&index_size, mag + 16, 8);
    if (ver < 10 || index_size < 64 || index_size > 64u << 20) return -1;
    /* Parse footer compression method names (32 bytes each, starting at mag + 44). */
    memset(s->comp_map, 0, sizeof s->comp_map);
    s->comp_map[1] = COMP_ZLIB;
    s->comp_map[2] = COMP_OODLE;
    size_t tail_rem = (size_t)((tail + 220) - (mag + 44));
    for (unsigned slot = 1; slot <= 5 && (slot - 1) * 32 + 32 <= tail_rem; slot++) {
        char mname[33];
        memcpy(mname, mag + 44 + (slot - 1) * 32, 32);
        mname[32] = 0;
        if (!mname[0]) continue;
        if (!strcasecmp(mname, "Zlib")) s->comp_map[slot] = COMP_ZLIB;
        else if (!strcasecmp(mname, "Oodle")) s->comp_map[slot] = COMP_OODLE;
    }
    uint8_t *index = malloc(index_size); if (!index || pread_src(s, index_off, index, index_size)) { free(index); return -1; }
    uint32_t q = 0; char mount[256], prefix[256];
    if (!rd_str(index, (uint32_t)index_size, &q, mount, sizeof mount)) { free(index); return -1; }
    strip_mount_prefix(mount, prefix, sizeof prefix);
    uint32_t count; if (!rd_u32(index, (uint32_t)index_size, &q, &count)) { free(index); return -1; }
    (void)count;
    q += 8; /* path hash seed */
    uint32_t has; if (!rd_u32(index, (uint32_t)index_size, &q, &has) || !has) { free(index); return -1; }
    q += 8 + 8 + 20;
    uint32_t has_full; if (!rd_u32(index, (uint32_t)index_size, &q, &has_full) || !has_full) { free(index); return -1; }
    uint64_t full_off, full_size; memcpy(&full_off, index + q, 8); memcpy(&full_size, index + q + 8, 8); q += 16 + 20;
    uint32_t enc_size; if (!rd_u32(index, (uint32_t)index_size, &q, &enc_size) || q + enc_size > index_size) { free(index); return -1; }
    s->encoded = malloc(enc_size); if (!s->encoded) { free(index); return -1; }
    memcpy(s->encoded, index + q, enc_size); s->encoded_size = enc_size;
    uint8_t *full = malloc(full_size);
    if (!full || pread_src(s, full_off, full, full_size)) { free(full); free(index); return -1; }
    uint32_t ndirs, fq = 0; if (!rd_u32(full, (uint32_t)full_size, &fq, &ndirs)) { free(full); free(index); return -1; }
    for (uint32_t d = 0; d < ndirs; d++) {
        char dir[768], name[768], fdir[1100], path[1100];
        if (!rd_str(full, (uint32_t)full_size, &fq, dir, sizeof dir)) break;
        const char *dp = dir;
        while (*dp == '/') dp++;
        size_t dl = strlen(dp);
        while (dl && dp[dl - 1] == '/') dl--;
        int fdl = snprintf(fdir, sizeof fdir, "%s%.*s", prefix, (int)dl, dp);
        if (fdl < 0 || fdl >= (int)sizeof fdir) {
            uint32_t nfiles; if (!rd_u32(full, (uint32_t)full_size, &fq, &nfiles)) break;
            for (uint32_t f = 0; f < nfiles; f++) { uint32_t enc; if (!rd_str(full, (uint32_t)full_size, &fq, name, sizeof name) || !rd_u32(full, (uint32_t)full_size, &fq, &enc)) { ndirs = 0; break; } }
            continue;
        }
        while (fdl > 0 && fdir[fdl - 1] == '/') fdir[--fdl] = 0;
        if (fdl) add_dir_chain(fdir, src_idx);
        uint32_t nfiles; if (!rd_u32(full, (uint32_t)full_size, &fq, &nfiles)) break;
        for (uint32_t f = 0; f < nfiles; f++) {
            uint32_t enc; if (!rd_str(full, (uint32_t)full_size, &fq, name, sizeof name) || !rd_u32(full, (uint32_t)full_size, &fq, &enc)) { ndirs = 0; break; }
            const char *np = name; while (*np == '/') np++;
            if (snprintf(path, sizeof path, "%s%s%s", fdir, fdl ? "/" : "", np) >= (int)sizeof path) continue;
            add_rec(path, (uint32_t)enc, 0, src_idx);
        }
    }
    free(full); free(index);
    return 0;
}
static void load_index(void) {
    /* Source 0: base ShooterGame-Switch.pak inside RomFS (size queried dynamically). */
    nsrcs = 0;
    uint64_t base_sz = 0;
    if (runtime_romfs_loose_size(PAK_REL, &base_sz) == 0 && base_sz > 220) {
        srcs[0] = (PakSrc){ .fd = -1, .base = 0, .size = base_sz };
        if (load_one_pak(0) == 0) nsrcs = 1;
    }
#ifdef GAME_ARK
    int n_aoc = runtime_aoc_pak_count();
    for (int i = 0; i < n_aoc && nsrcs < PAK_MAX_SRCS; i++) {
        int fd = -1; uint64_t off = 0, sz = 0; char pname[64] = {0};
        if (runtime_aoc_pak_info(i, &fd, &off, &sz, pname, sizeof pname) == 0 && fd >= 0 && sz > 220) {
            srcs[nsrcs] = (PakSrc){ .fd = fd, .base = off, .size = sz };
            if (load_one_pak(nsrcs) == 0) nsrcs++;
        }
    }
#endif
    sort_strs = strs;
    /* Base-first is the historical (and card-image) order. ARK_PAK_PRIORITY=dlc selects
       later-pak-wins for A/B runs; the DLC6 pak carries older duplicates of base maps. */
    const char *pak_priority = getenv("ARK_PAK_PRIORITY");
    sort_desc = pak_priority && (!strcasecmp(pak_priority, "dlc") || !strcmp(pak_priority, "1"));
    fprintf(stderr, "[ark] pak priority: %s\n", sort_desc ? "dlc-first" : "base-first");
    qsort(recs, nrec, sizeof *recs, rec_cmp);
    /* Drop duplicate paths. A file beats a directory; the default base-first order keeps
       src 0, while ARK_PAK_PRIORITY=dlc lets the later DLC copy win for A/B runs. */
    uint32_t w = 0;
    for (uint32_t i = 0; i < nrec; i++) {
        if (w && !strcasecmp(strs + recs[w - 1].str, strs + recs[i].str)) {
            if (recs[w - 1].dir && !recs[i].dir) recs[w - 1] = recs[i];
            continue;
        }
        recs[w++] = recs[i];
    }
    nrec = w; ready = nrec > 0;
    fprintf(stderr, "[ark] pak index: %u paths (%d paks)\n", nrec, nsrcs);
}
static void ensure(void) { pthread_once(&once, load_index); }
static Rec *find_rec(const char *rel) {
    ensure(); if (!ready || !rel) return NULL;
    size_t len = strlen(rel);
    if (len && rel[len - 1] == '/') {
        char buf[1100];
        while (len && rel[len - 1] == '/') len--;
        if (!len || len >= sizeof buf) return NULL;
        memcpy(buf, rel, len); buf[len] = 0;
        return bsearch(buf, recs, nrec, sizeof *recs, rec_key);
    }
    return bsearch(rel, recs, nrec, sizeof *recs, rec_key);
}
int runtime_pak_kind(const char *rel) {
    Rec *r = find_rec(rel); if (!r) return -1; return r->dir ? 0 : 1;
}

static int inflate_zlib(const uint8_t *in, uint32_t n, uint8_t *out, uint32_t out_n) {
    z_stream z; memset(&z, 0, sizeof z);
    if (inflateInit(&z) != Z_OK) return -1;
    z.next_in = (Bytef *)in; z.avail_in = n; z.next_out = out; z.avail_out = out_n;
    int rc = inflate(&z, Z_FINISH); uLong got = z.total_out; inflateEnd(&z);
    return rc == Z_STREAM_END && got == out_n ? 0 : -1;
}

/* OodleLZ_Decompress(comp, compSize, raw, rawLen, fuzzSafe, checkCRC, verbosity,
   decBufBase, decBufSize, callback, callbackUser, scratch, scratchSize, threadPhase).
   The rewritten body reads the last six as 64-bit stack slots. A null decBufBase is
   rewritten to the output, so the two pointers are the same block. threadPhase 3
   runs every phase in this call. The scratch is larger than the 0xD0000 the body
   demands, so it does not ask the game allocator for a workspace. */
typedef int64_t (*OodleDec)(const void *, int64_t, void *, int64_t, int64_t, int64_t, int64_t,
    void *, int64_t, void *, void *, void *, int64_t, int64_t);
static _Atomic(OodleDec) oodle_dec;
static pthread_key_t oodle_scratch_key;
static int oodle_key_ready;
static pthread_mutex_t oodle_mu = PTHREAD_MUTEX_INITIALIZER;
enum { OODLE_SCRATCH = 16u << 20 };

static uint8_t *oodle_thread_scratch(void) {
    uint8_t *s = pthread_getspecific(oodle_scratch_key);
    if (s) return s;
    void *mem = NULL;
    if (posix_memalign(&mem, 64, OODLE_SCRATCH)) return NULL;
    pthread_setspecific(oodle_scratch_key, mem);
    return (uint8_t *)mem;
}

static int span_at(uint64_t address, const uint8_t **start, size_t *n) {
    uint64_t base = 0, size = 0; unsigned state = 0, perm = 0, attr = 0;
    if (!runtime_module_query(address, &base, &size, &state, &perm, &attr) || !size) return -1;
    *start = (const uint8_t *)(uintptr_t)base; *n = (size_t)size; return perm & 4 ? 1 : 0;
}
static const uint8_t *find_bytes(const uint8_t *p, size_t n, const void *needle, size_t nn) {
    if (nn > n) return NULL;
    const uint8_t *hit = memmem(p, n, needle, nn);
    return hit;
}
static int oodle_ready(void) {
    if (atomic_load_explicit(&oodle_dec, memory_order_acquire)) return 0;
    pthread_mutex_lock(&oodle_mu);
    if (atomic_load_explicit(&oodle_dec, memory_order_relaxed)) { pthread_mutex_unlock(&oodle_mu); return 0; }
    uint8_t *mod = runtime_module_base("main");
    if (!mod) { pthread_mutex_unlock(&oodle_mu); return -1; }
    const uint8_t *text = NULL, *ro = NULL; size_t text_n = 0, ro_n = 0;
    if (span_at((uint64_t)(uintptr_t)mod, &text, &text_n) != 1) { pthread_mutex_unlock(&oodle_mu); return -1; }
    if (span_at((uint64_t)(uintptr_t)(text + text_n), &ro, &ro_n) != 0) { ro = text; ro_n = text_n; }
    static const char name[] = "OodleLZ_Decompress";
    const uint8_t *str = find_bytes(ro, ro_n, name, sizeof name);
    if (!str && ro != text) str = find_bytes(text, text_n, name, sizeof name);
    if (!str) { fprintf(stderr, "[ark] OodleLZ_Decompress was not found\n"); pthread_mutex_unlock(&oodle_mu); return -1; }
    uint64_t str_off = (uint64_t)(str - mod);
    const uint8_t *hit = NULL;
    for (size_t i = 0; i + 4 <= text_n; i += 4) {
        uint32_t w; memcpy(&w, text + i, 4);
        if ((w & 0x9f000000u) != 0x90000000u) continue;
        unsigned rd = w & 31u;
        int64_t imm = (int64_t)(((w >> 5) & 0x7ffffu) << 2 | ((w >> 29) & 3u));
        if (imm & (1 << 20)) imm -= 1 << 21;
        uint64_t pc = (uint64_t)(text + i - mod);
        uint64_t page = (pc & ~0xfffull) + ((uint64_t)imm << 12);
        for (unsigned k = 1; k < 9 && i + (size_t)k * 4 + 4 <= text_n; k++) {
            uint32_t w2; memcpy(&w2, text + i + (size_t)k * 4, 4);
            if ((w2 & 0xff800000u) != 0x91000000u || ((w2 >> 5) & 31u) != rd) continue;
            unsigned sh = (w2 >> 22) & 3u; if (sh > 1) continue;
            uint32_t add = ((w2 >> 10) & 0xfffu) << (sh ? 12 : 0);
            if (page + add != str_off) continue;
            hit = text + i; break;
        }
        if (hit) break;
    }
    if (!hit) { fprintf(stderr, "[ark] OodleLZ_Decompress was not found\n"); pthread_mutex_unlock(&oodle_mu); return -1; }
    const uint8_t *fn = NULL;
    for (size_t back = 4; back <= 0x100 && hit - back >= text; back += 4) {
        uint32_t w; memcpy(&w, hit - back, 4);
        if (w == 0xa9ba6ffcu) { fn = hit - back; break; } /* stp x28, x27, [sp, #-0x60]! */
    }
    if (!fn) { fprintf(stderr, "[ark] OodleLZ_Decompress was not found\n"); pthread_mutex_unlock(&oodle_mu); return -1; }
    if (!oodle_key_ready) {
        if (pthread_key_create(&oodle_scratch_key, free) != 0) { pthread_mutex_unlock(&oodle_mu); return -1; }
        oodle_key_ready = 1;
    }
    atomic_store_explicit(&oodle_dec, (OodleDec)(void *)fn, memory_order_release);
    fprintf(stderr, "[ark] OodleLZ_Decompress at main+0x%llx (per-thread scratch)\n", (unsigned long long)(fn - mod));
    pthread_mutex_unlock(&oodle_mu);
    return 0;
}
static int inflate_oodle(const uint8_t *in, uint32_t n, uint8_t *out, uint32_t out_n) {
    if (oodle_ready()) return -1;
    uint8_t *scratch = oodle_thread_scratch();
    if (!scratch) return -1;
    OodleDec fn = atomic_load_explicit(&oodle_dec, memory_order_acquire);
    int64_t got = fn(in, n, out, out_n, 1, 0, 0, out, out_n, NULL, NULL, scratch, OODLE_SCRATCH, 3);
    if (got != (int64_t)out_n) fprintf(stderr, "[ark] Oodle block %u bytes decoded %lld of %u\n", n, (long long)got, out_n);
    return got == (int64_t)out_n ? 0 : -1;
}

static int ini_replace_once(uint8_t **bufp, uint64_t *lenp, const char *from, const char *to) {
    size_t flen = strlen(from), tlen = strlen(to);
    uint8_t *buf = *bufp;
    uint64_t len = *lenp;
    if (len < flen) return 0;
    uint8_t *hit = (uint8_t *)memmem(buf, (size_t)len, from, flen);
    if (!hit) return 0;
    size_t pre = (size_t)(hit - buf);
    size_t post = (size_t)len - pre - flen;
    uint64_t nlen = (uint64_t)(pre + tlen + post);
    uint8_t *nbuf = malloc((size_t)nlen);
    if (!nbuf) return 0;
    if (pre) memcpy(nbuf, buf, pre);
    if (tlen) memcpy(nbuf + pre, to, tlen);
    if (post) memcpy(nbuf + pre + tlen, hit + flen, post);
    free(buf);
    *bufp = nbuf;
    *lenp = nlen;
    return 1;
}

static void patch_default_engine_ini(uint8_t **bufp, uint64_t *lenp) {
    const char *env = getenv("ARK_PHYSICS_FIX");
    if (env && !strcmp(env, "0")) return;
    int hits = 0;
    hits += ini_replace_once(bufp, lenp, "MaxPhysicsDeltaTime=0.033333", "MaxPhysicsDeltaTime=0.016667");
    hits += ini_replace_once(bufp, lenp, "bSubstepping=False", "bSubstepping=True");
    hits += ini_replace_once(bufp, lenp, "MaxSubstepDeltaTime=0.0167", "MaxSubstepDeltaTime=0.016667");
    hits += ini_replace_once(bufp, lenp, "bDisableCCD=True", "bDisableCCD=False");
    hits += ini_replace_once(bufp, lenp, "PhysXTreeRebuildRate=100", "PhysXTreeRebuildRate=50");
    hits += ini_replace_once(bufp, lenp, "AsyncLoadingTimeLimit=5.000000", "AsyncLoadingTimeLimit=20.000000");
    static int logged = 0;
    if (hits > 0 && !logged) {
        logged = 1;
        fprintf(stderr, "[ark] DefaultEngine.ini: applied %d physics/streaming overrides (substepping=1, ccd=1, max_dt=0.016667, async_limit=20ms)\n", hits);
    }
}
typedef struct {
    const PakSrc *s;
    uint64_t offset;
    uint64_t uncompressed;
    uint32_t comp_slot;
    uint32_t comp;
} PakMeta;

static int parse_pak_meta(const Rec *r, PakMeta *m) {
    if (!r || r->dir || r->src >= nsrcs) return -1;
    const PakSrc *s = &srcs[r->src];
    const uint8_t *encoded = s->encoded;
    uint32_t encoded_size = s->encoded_size;
    if (!encoded || r->enc + 4 > encoded_size) return -1;
    uint32_t flags; memcpy(&flags, encoded + r->enc, 4); uint32_t q = r->enc + 4;
    uint32_t comp_slot = (flags >> 23) & 0x3f;
    uint32_t comp = comp_slot < 8 ? s->comp_map[comp_slot] : 0xffu;
    uint32_t off32 = flags >> 31, un32 = (flags >> 30) & 1, sz32 = (flags >> 29) & 1;
    if ((flags & 0x3f) == 0x3f) q += 4;
    if (q + (off32 ? 4 : 8) + (un32 ? 4 : 8) > encoded_size) return -1;
    uint64_t offset, uncompressed;
    if (off32) { uint32_t v; memcpy(&v, encoded + q, 4); offset = v; q += 4; } else { memcpy(&offset, encoded + q, 8); q += 8; }
    if (un32) { uint32_t v; memcpy(&v, encoded + q, 4); uncompressed = v; q += 4; } else { memcpy(&uncompressed, encoded + q, 8); q += 8; }
    if (comp_slot) {
        if (q + (sz32 ? 4 : 8) > encoded_size) return -1;
    }
    if (uncompressed > PAK_MAX) return -1;
    if (comp_slot && comp != COMP_ZLIB && comp != COMP_OODLE) return -1;
    *m = (PakMeta){ s, offset, uncompressed, comp_slot, comp };
    return 0;
}

int runtime_pak_load(const char *rel, uint8_t **out, uint64_t *size) {
    Rec *r = find_rec(rel);
    PakMeta m;
    if (!out || !size || parse_pak_meta(r, &m) != 0) return -1;
    if (!m.uncompressed) { *out = NULL; *size = 0; return 0; }
    uint8_t *data = malloc((size_t)m.uncompressed); if (!data) return -1;
    if (!m.comp_slot) {
        if (pread_src(m.s, m.offset + 53, data, m.uncompressed)) { free(data); return -1; }
    } else {
        uint8_t top[56]; if (pread_src(m.s, m.offset, top, sizeof top)) { free(data); return -1; }
        uint32_t nb; memcpy(&nb, top + 48, 4);
        if (!nb || nb > 65536) { free(data); return -1; }
        uint32_t table = 52 + nb * 16 + 5;
        uint8_t *hdr = malloc(table); if (!hdr || pread_src(m.s, m.offset, hdr, table)) { free(hdr); free(data); return -1; }
        uint32_t block_size; memcpy(&block_size, hdr + 52 + nb * 16 + 1, 4);
        uint64_t filled = 0;
        uint8_t *src = NULL; uint32_t src_cap = 0;
        for (uint32_t i = 0; i < nb; i++) {
            uint64_t a, b; memcpy(&a, hdr + 52 + i * 16, 8); memcpy(&b, hdr + 60 + i * 16, 8);
            if (b < a || b - a > PAK_MAX || filled >= m.uncompressed) { free(src); free(hdr); free(data); return -1; }
            uint32_t cn = (uint32_t)(b - a);
            uint32_t expect = (uint32_t)(m.uncompressed - filled);
            if (block_size && expect > block_size) expect = block_size;
            if (cn > src_cap) {
                uint8_t *ns = realloc(src, cn);
                if (!ns) { free(src); free(hdr); free(data); return -1; }
                src = ns; src_cap = cn;
            }
            int bad = pread_src(m.s, m.offset + a, src, cn) || (m.comp == COMP_OODLE ? inflate_oodle(src, cn, data + filled, expect) : inflate_zlib(src, cn, data + filled, expect));
            if (bad) { free(src); free(hdr); free(data); return -1; }
            filled += expect;
        }
        free(src); free(hdr);
        if (filled != m.uncompressed) { free(data); return -1; }
    }
    if (!strcasecmp(rel, "ShooterGame/Config/DefaultEngine.ini"))
        patch_default_engine_ini(&data, &m.uncompressed);
    *out = data; *size = m.uncompressed; return 0;
}

/* Streaming chunked reader: avoids decompressing multi-hundred-MB .uexp/.ubulk files on open. */
#define PAK_CACHE_SLOTS 4u
typedef struct { uint64_t a, b; } PakBlock;
struct PakStream {
    PakMeta m;
    uint32_t nb;
    uint32_t block_size;
    PakBlock *blocks;
    pthread_mutex_t mu;
    uint8_t *comp_buf;
    uint32_t comp_cap;
    uint8_t *cache_data[PAK_CACHE_SLOTS];
    uint32_t cache_blk[PAK_CACHE_SLOTS];
    uint32_t cache_len[PAK_CACHE_SLOTS];
    uint32_t cache_age[PAK_CACHE_SLOTS];
    uint32_t clock;
};

PakStream *runtime_pak_stream_open(const char *rel, uint64_t *size) {
    Rec *r = find_rec(rel);
    PakMeta m;
    if (!size || parse_pak_meta(r, &m) != 0) return NULL;
    PakStream *st = calloc(1, sizeof *st);
    if (!st) return NULL;
    st->m = m;
    pthread_mutex_init(&st->mu, NULL);
    for (unsigned i = 0; i < PAK_CACHE_SLOTS; i++) st->cache_blk[i] = UINT32_MAX;
    if (m.comp_slot && m.uncompressed) {
        uint8_t top[56];
        if (pread_src(m.s, m.offset, top, sizeof top)) { pthread_mutex_destroy(&st->mu); free(st); return NULL; }
        uint32_t nb; memcpy(&nb, top + 48, 4);
        if (!nb || nb > 65536) { pthread_mutex_destroy(&st->mu); free(st); return NULL; }
        uint32_t table = 52 + nb * 16 + 5;
        uint8_t *hdr = malloc(table);
        if (!hdr || pread_src(m.s, m.offset, hdr, table)) { free(hdr); pthread_mutex_destroy(&st->mu); free(st); return NULL; }
        uint32_t bsz; memcpy(&bsz, hdr + 52 + nb * 16 + 1, 4);
        if (!bsz) {
            if (nb == 1 && m.uncompressed <= UINT32_MAX) bsz = (uint32_t)m.uncompressed;
            else { free(hdr); pthread_mutex_destroy(&st->mu); free(st); return NULL; }
        }
        PakBlock *blks = malloc((size_t)nb * sizeof *blks);
        if (!blks) { free(hdr); pthread_mutex_destroy(&st->mu); free(st); return NULL; }
        for (uint32_t i = 0; i < nb; i++) {
            memcpy(&blks[i].a, hdr + 52 + i * 16, 8);
            memcpy(&blks[i].b, hdr + 60 + i * 16, 8);
            if (blks[i].b < blks[i].a || blks[i].b - blks[i].a > PAK_MAX) {
                free(blks); free(hdr); pthread_mutex_destroy(&st->mu); free(st); return NULL;
            }
        }
        free(hdr);
        st->nb = nb;
        st->block_size = bsz;
        st->blocks = blks;
    }
    *size = m.uncompressed;
    return st;
}

int runtime_pak_stream_read(PakStream *st, uint64_t off, void *buf, uint64_t n) {
    if (!st || off > st->m.uncompressed || n > st->m.uncompressed - off) return -1;
    if (!n) return 0;
    if (!st->m.comp_slot) return pread_src(st->m.s, st->m.offset + 53 + off, buf, n);
    pthread_mutex_lock(&st->mu);
    uint64_t done = 0;
    while (done < n) {
        uint64_t cur = off + done;
        uint32_t bi = (uint32_t)(cur / st->block_size);
        uint32_t boff = (uint32_t)(cur % st->block_size);
        if (bi >= st->nb) { pthread_mutex_unlock(&st->mu); return -1; }
        unsigned slot = PAK_CACHE_SLOTS;
        for (unsigned k = 0; k < PAK_CACHE_SLOTS; k++) {
            if (st->cache_blk[k] == bi) { slot = k; break; }
        }
        if (slot == PAK_CACHE_SLOTS) {
            /* Pick empty or LRU slot. */
            slot = 0;
            for (unsigned k = 1; k < PAK_CACHE_SLOTS; k++) {
                if (st->cache_blk[k] == UINT32_MAX) { slot = k; break; }
                if (st->cache_blk[slot] != UINT32_MAX && st->cache_age[k] < st->cache_age[slot]) slot = k;
            }
            uint64_t blk_start = (uint64_t)bi * st->block_size;
            uint32_t expect = (uint32_t)(st->m.uncompressed - blk_start);
            if (expect > st->block_size) expect = st->block_size;
            if (!st->cache_data[slot]) {
                st->cache_data[slot] = malloc(st->block_size);
                if (!st->cache_data[slot]) { pthread_mutex_unlock(&st->mu); return -1; }
            }
            uint32_t cn = (uint32_t)(st->blocks[bi].b - st->blocks[bi].a);
            if (cn > st->comp_cap) {
                uint8_t *nc = realloc(st->comp_buf, cn);
                if (!nc) { pthread_mutex_unlock(&st->mu); return -1; }
                st->comp_buf = nc; st->comp_cap = cn;
            }
            int bad = pread_src(st->m.s, st->m.offset + st->blocks[bi].a, st->comp_buf, cn) ||
                      (st->m.comp == COMP_OODLE
                           ? inflate_oodle(st->comp_buf, cn, st->cache_data[slot], expect)
                           : inflate_zlib(st->comp_buf, cn, st->cache_data[slot], expect));
            if (bad) { st->cache_blk[slot] = UINT32_MAX; pthread_mutex_unlock(&st->mu); return -1; }
            st->cache_blk[slot] = bi;
            st->cache_len[slot] = expect;
        }
        st->cache_age[slot] = ++st->clock;
        if (boff >= st->cache_len[slot]) { pthread_mutex_unlock(&st->mu); return -1; }
        uint32_t avail = st->cache_len[slot] - boff;
        uint64_t take = n - done;
        if (take > avail) take = avail;
        memcpy((uint8_t *)buf + done, st->cache_data[slot] + boff, (size_t)take);
        done += take;
    }
    pthread_mutex_unlock(&st->mu);
    return 0;
}

void runtime_pak_stream_close(PakStream *st) {
    if (!st) return;
    for (unsigned i = 0; i < PAK_CACHE_SLOTS; i++) free(st->cache_data[i]);
    free(st->comp_buf);
    free(st->blocks);
    pthread_mutex_destroy(&st->mu);
    free(st);
}

unsigned runtime_pak_list(const char *dir, int (*emit)(void *, const char *, int, int64_t), void *ctx) {
    ensure(); if (!ready || !emit) return 0;
    size_t dl = dir ? strlen(dir) : 0;
    while (dl && dir[dl - 1] == '/') dl--;
    char prefix[1100];
    if (dl && snprintf(prefix, sizeof prefix, "%.*s/", (int)dl, dir) >= (int)sizeof prefix) return 0;
    const char *pre = dl ? prefix : "";
    size_t pl = strlen(pre);
    uint32_t start = 0;
    if (pl) {
        uint32_t lo = 0, hi = nrec;
        while (lo < hi) {
            uint32_t mid = lo + (hi - lo) / 2;
            if (strncasecmp(strs + recs[mid].str, pre, pl) < 0) lo = mid + 1;
            else hi = mid;
        }
        start = lo;
    }
    for (uint32_t i = start; i < nrec; i++) {
        const char *path = strs + recs[i].str;
        if (pl && strncasecmp(path, pre, pl) != 0) break;
        const char *rest = path + pl;
        if (!*rest || strchr(rest, '/')) continue;
        uint64_t sz = 0;
        const PakSrc *s = recs[i].src < nsrcs ? &srcs[recs[i].src] : NULL;
        if (s && !recs[i].dir && s->encoded && recs[i].enc + 8 <= s->encoded_size) {
            uint32_t flags; memcpy(&flags, s->encoded + recs[i].enc, 4); uint32_t qq = recs[i].enc + 4;
            if ((flags & 0x3f) == 0x3f) qq += 4;
            qq += (flags >> 31) ? 4 : 8;
            if (((flags >> 30) & 1) && qq + 4 <= s->encoded_size) { uint32_t v; memcpy(&v, s->encoded + qq, 4); sz = v; }
            else if (!((flags >> 30) & 1) && qq + 8 <= s->encoded_size) memcpy(&sz, s->encoded + qq, 8);
        }
        if (emit(ctx, rest, recs[i].dir, (int64_t)sz)) return 0;
    }
    return 0;
}

#ifdef GAME_ARK
/* Parallel NVN1 shader extractor: scans base ShooterGame-Switch.pak (GlobalShaderCache + all .uexp)
   using native TLS parallel Oodle, extracts every unique (control, code) pair matching NVN1 magic
   (0x98761234 + 0x12345678/0x12345679), deduplicates by exact runtime SHA-256 key, and writes NS2SHC01. */
typedef struct {
    uint8_t key[32];
    uint8_t used;
} ShKeySlot;

typedef struct {
    FILE *fp;
    pthread_mutex_t mu;
    ShKeySlot *ht;
    uint32_t ht_cap, ht_cnt;
    uint32_t written;
    uint32_t by_stage[6];
    _Atomic uint32_t next_idx;
    _Atomic uint32_t files_done;
    uint32_t *targets;
    uint32_t ntargets;
} ExtractCtx;

static int sh_ht_insert(ExtractCtx *c, const uint8_t key[32]) {
    if (!c->ht || (c->ht_cnt + 1) * 10 > c->ht_cap * 7) {
        uint32_t ncap = c->ht_cap ? c->ht_cap * 2 : 16384;
        ShKeySlot *nht = calloc(ncap, sizeof *nht);
        if (!nht) return 0;
        for (uint32_t i = 0; i < c->ht_cap; i++) {
            if (!c->ht[i].used) continue;
            uint32_t h; memcpy(&h, c->ht[i].key, 4);
            uint32_t j = h & (ncap - 1);
            while (nht[j].used) j = (j + 1) & (ncap - 1);
            nht[j] = c->ht[i];
        }
        free(c->ht); c->ht = nht; c->ht_cap = ncap;
    }
    uint32_t h; memcpy(&h, key, 4);
    uint32_t j = h & (c->ht_cap - 1);
    for (;;) {
        if (!c->ht[j].used) {
            memcpy(c->ht[j].key, key, 32);
            c->ht[j].used = 1;
            c->ht_cnt++;
            return 1;
        }
        if (memcmp(c->ht[j].key, key, 32) == 0) return 0;
        j = (j + 1) & (c->ht_cap - 1);
    }
}

/* Raw LZ4 block decoder (UE4 FShaderMapResourceCode / GlobalShaderCache / Material .uexp). */
static size_t lz4_block_decode(const uint8_t *src, size_t src_n, uint8_t *dst, size_t dst_cap) {
    size_t i = 0, o = 0;
    while (i < src_n) {
        uint8_t tok = src[i++];
        size_t lit = tok >> 4;
        if (lit == 15) {
            while (i < src_n) { uint8_t b = src[i++]; lit += b; if (b != 255) break; }
        }
        if (i + lit > src_n || o + lit > dst_cap) break;
        memcpy(dst + o, src + i, lit);
        i += lit; o += lit;
        if (i >= src_n) break;
        if (i + 2 > src_n) break;
        size_t off = (size_t)src[i] | ((size_t)src[i + 1] << 8);
        i += 2;
        if (!off || off > o) break;
        size_t ml = (size_t)(tok & 15) + 4;
        if ((tok & 15) == 15) {
            while (i < src_n) { uint8_t b = src[i++]; ml += b; if (b != 255) break; }
        }
        if (o + ml > dst_cap) break;
        size_t s = o - off;
        for (size_t k = 0; k < ml; k++) dst[o++] = dst[s + k];
    }
    return o;
}

static void emit_nvn1_from_lslg(ExtractCtx *c, const char *label, const uint8_t *out, size_t out_n) {
    if (out_n < 0x900 || memcmp(out, "LSLG", 4) != 0) return;
    static const uint8_t ctl_mag[4] = {0x34, 0x12, 0x76, 0x98};
    static const uint8_t gfx_mag[4] = {0x78, 0x56, 0x34, 0x12};
    static const uint8_t cmp_mag[4] = {0x79, 0x56, 0x34, 0x12};
    const uint8_t *ctl = memmem(out, out_n, ctl_mag, 4);
    if (!ctl || (size_t)((out + out_n) - ctl) < 0x7cc) return;
    uint32_t ver = 0, sz20 = 0, code_len = 0, stage = 0;
    memcpy(&ver, ctl + 4, 4);
    if (ver == 0xc9u) return;
    memcpy(&sz20, ctl + 0x20, 4);
    uint32_t ctl_len = (sz20 >= 0x7ccu && sz20 < 0x880u) ? sz20 : 0x880u;
    if ((size_t)((out + out_n) - ctl) < ctl_len) return;
    memcpy(&code_len, ctl + 0x704, 4);
    memcpy(&stage, ctl + 0x714, 4);
    if (stage > 5 || code_len < 0x30u || code_len > out_n || (code_len & 3u)) return;
    const uint8_t *code = memmem(out, (size_t)(ctl - out), stage == 5 ? cmp_mag : gfx_mag, 4);
    if (!code || (size_t)((out + out_n) - code) < code_len) return;

    uint8_t key[32];
    CC_SHA256_CTX sha;
    CC_SHA256_Init(&sha);
    CC_SHA256_Update(&sha, ctl, ctl_len);
    CC_SHA256_Update(&sha, code, code_len);
    CC_SHA256_Final(key, &sha);

    pthread_mutex_lock(&c->mu);
    if (sh_ht_insert(c, key)) {
        uint16_t ln = (uint16_t)(strlen(label) > 200 ? 200 : strlen(label));
        uint8_t hdr[14];
        memcpy(hdr, &stage, 4);
        memcpy(hdr + 4, &ctl_len, 4);
        memcpy(hdr + 8, &code_len, 4);
        memcpy(hdr + 12, &ln, 2);
        fwrite(hdr, 1, 14, c->fp);
        fwrite(label, 1, ln, c->fp);
        fwrite(ctl, 1, ctl_len, c->fp);
        fwrite(code, 1, code_len, c->fp);
        c->written++;
        c->by_stage[stage]++;
    }
    pthread_mutex_unlock(&c->mu);
}

static void scan_blob_for_nvn1(ExtractCtx *c, const char *label, const uint8_t *buf, uint64_t len, uint8_t *dec, size_t dec_cap) {
    if (!buf || len < 64) return;
    static const uint8_t lslg[4] = {'L', 'S', 'L', 'G'};
    const uint8_t *p = buf, *end = buf + len;
    while (p + 4 <= end) {
        const uint8_t *hit = memmem(p, (size_t)(end - p), lslg, 4);
        if (!hit) break;
        p = hit + 4;
        /* 1. Try LZ4-compressed LSLG block (token 1 or 2 bytes before "LSLG"). */
        int found = 0;
        for (size_t back = 2; back >= 1; back--) {
            if ((size_t)(hit - buf) < back) continue;
            const uint8_t *src = hit - back;
            size_t avail = (size_t)(end - src);
            size_t src_n = avail > 131072 ? 131072 : avail;
            if ((size_t)(src - buf) >= 4) {
                uint32_t cl = 0; memcpy(&cl, src - 4, 4);
                if (cl >= 32 && cl <= avail && cl <= (4u << 20)) src_n = cl;
            }
            size_t out_n = lz4_block_decode(src, src_n, dec, dec_cap);
            if (out_n >= 0x900 && memcmp(dec, "LSLG", 4) == 0) {
                emit_nvn1_from_lslg(c, label, dec, out_n);
                found = 1;
                break;
            }
        }
        /* 2. Fallback: uncompressed LSLG block. */
        if (!found && (size_t)(end - hit) >= 0x900) {
            size_t span = (size_t)(end - hit);
            if (span > dec_cap) span = dec_cap;
            emit_nvn1_from_lslg(c, label, hit, span);
        }
    }
}

static void *extract_worker(void *arg) {
    ExtractCtx *c = (ExtractCtx *)arg;
    const size_t dec_cap = 512u << 10;
    uint8_t *dec = malloc(dec_cap);
    if (!dec) return NULL;
    for (;;) {
        uint32_t k = atomic_fetch_add(&c->next_idx, 1);
        if (k >= c->ntargets) break;
        const char *rel = strs + recs[c->targets[k]].str;
        uint8_t *data = NULL; uint64_t sz = 0;
        if (runtime_pak_load(rel, &data, &sz) == 0 && data) {
            scan_blob_for_nvn1(c, rel, data, sz, dec, dec_cap);
            free(data);
        }
        uint32_t done = atomic_fetch_add(&c->files_done, 1) + 1;
        if (done % 5000u == 0 || done == c->ntargets) {
            fprintf(stderr, "[ark-extract] scanned %u / %u files -> %u unique shaders (VS=%u FS=%u GS=%u CS=%u)\n",
                    done, c->ntargets, c->written, c->by_stage[0], c->by_stage[1], c->by_stage[2], c->by_stage[5]);
        }
    }
    free(dec);
    return NULL;
}

int runtime_ark_extract_shaders(const char *out_corpus) {
    ensure();
    if (!ready) { fprintf(stderr, "[ark-extract] pak index not ready\n"); return 1; }
    const char *dump_rel = getenv("ARK_DUMP_PAK_FILE");
    if (dump_rel && *dump_rel) {
        uint8_t *data = NULL; uint64_t sz = 0;
        if (runtime_pak_load(dump_rel, &data, &sz) != 0 || !data) {
            fprintf(stderr, "[ark-extract] failed to load %s\n", dump_rel);
            return 1;
        }
        FILE *df = fopen(out_corpus, "wb");
        if (!df) { free(data); return 1; }
        fwrite(data, 1, (size_t)sz, df);
        fclose(df);
        free(data);
        fprintf(stderr, "[ark-extract] dumped %s (%llu bytes) -> %s\n", dump_rel, (unsigned long long)sz, out_corpus);
        return 0;
    }
    int all_paks = getenv("ARK_EXTRACT_ALL_PAKS") && atoi(getenv("ARK_EXTRACT_ALL_PAKS")) != 0;
    uint32_t *targets = malloc((size_t)nrec * sizeof *targets);
    if (!targets) return 1;
    uint32_t nt = 0;
    for (uint32_t i = 0; i < nrec; i++) {
        if (recs[i].dir) continue;
        if (!all_paks && recs[i].src != 0) continue;
        const char *p = strs + recs[i].str;
        size_t l = strlen(p);
        if ((l > 5 && !strcasecmp(p + l - 5, ".uexp")) ||
            (l > 4 && !strcasecmp(p + l - 4, ".bin"))) {
            targets[nt++] = i;
        }
    }
    FILE *fp = fopen(out_corpus, "wb");
    if (!fp) { free(targets); fprintf(stderr, "[ark-extract] cannot open %s\n", out_corpus); return 1; }
    uint8_t magic[12] = {'N','S','2','S','H','C','0','1', 0,0,0,0};
    fwrite(magic, 1, 12, fp);

    ExtractCtx ctx = {0};
    ctx.fp = fp;
    pthread_mutex_init(&ctx.mu, NULL);
    ctx.targets = targets;
    ctx.ntargets = nt;
    fprintf(stderr, "[ark-extract] scanning %u candidate files (%s) on 8 threads...\n",
            nt, all_paks ? "base + all DLC paks" : "base game pak");

    pthread_t th[8];
    for (int i = 0; i < 8; i++) pthread_create(&th[i], NULL, extract_worker, &ctx);
    for (int i = 0; i < 8; i++) pthread_join(th[i], NULL);

    fseek(fp, 8, SEEK_SET);
    fwrite(&ctx.written, 4, 1, fp);
    fclose(fp);
    free(ctx.ht);
    free(targets);
    pthread_mutex_destroy(&ctx.mu);
    fprintf(stderr, "[ark-extract] done: %u unique shaders written to %s (VS=%u FS=%u GS=%u TC=%u TE=%u CS=%u)\n",
            ctx.written, out_corpus, ctx.by_stage[0], ctx.by_stage[1], ctx.by_stage[2],
            ctx.by_stage[3], ctx.by_stage[4], ctx.by_stage[5]);
    return 0;
}
#endif
