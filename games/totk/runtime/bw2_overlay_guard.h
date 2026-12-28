/* Breath of the Wild NS2 (GAME_BOTW2) player-overlay protection shared by romfs.c (content:/conorig:) and
   aoc_romfs.c (aocup:). Never allow player mods from TOTK_ROMFS_MODS to override Switch 2 runtime modules,
   NRR/NRO files in any directory, NVN2 shader archives, Pack/Bootup_Graphics.pack, or version markers —
   neither directly by path nor hidden inside SARC / Yaz0-SARC archive payloads — and fail closed on corrupt
   archives, overlapping-slice DAG bombs, or resource-budget exhaustion. */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

static inline unsigned char bw2_norm_char(unsigned char c) {
    if (c == '\\') return '/';
    return (c >= 'A' && c <= 'Z') ? (unsigned char)(c + ('a' - 'A')) : c;
}

static inline int bw2_eq_ci(const char *a, const char *b) {
    while (*a && *b) {
        if (bw2_norm_char((unsigned char)*a) != bw2_norm_char((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == 0 && *b == 0;
}

static inline int bw2_suffix_ci(const char *s, const char *suf) {
    size_t sl = strlen(s), tl = strlen(suf);
    if (sl < tl) return 0;
    for (size_t i = 0; i < tl; i++)
        if (bw2_norm_char((unsigned char)s[sl - tl + i]) != bw2_norm_char((unsigned char)suf[i])) return 0;
    return 1;
}

static inline int bw2_contains_ci(const char *s, const char *needle) {
    size_t nl = strlen(needle);
    if (!nl) return 1;
    for (const char *p = s; *p; p++) {
        size_t i = 0;
        while (i < nl && p[i] && bw2_norm_char((unsigned char)p[i]) == bw2_norm_char((unsigned char)needle[i])) i++;
        if (i == nl) return 1;
    }
    return 0;
}

static inline int bw2_has_segment_ci(const char *path, const char *seg) {
    size_t sl = strlen(seg);
    for (const char *p = path; *p;) {
        const char *sep = p;
        while (*sep && *sep != '/' && *sep != '\\') sep++;
        size_t len = (size_t)(sep - p);
        if (len == sl) {
            size_t i = 0;
            while (i < sl && bw2_norm_char((unsigned char)p[i]) == bw2_norm_char((unsigned char)seg[i])) i++;
            if (i == sl) return 1;
        }
        if (!*sep) break;
        p = sep + 1;
    }
    return 0;
}

static inline int bw2_overlay_protected(const char *name) {
    if (!name || !*name) return 1;
    if (bw2_has_segment_ci(name, ".nrr") || bw2_has_segment_ci(name, ".nro")) return 1;
    if (bw2_suffix_ci(name, ".nro") || bw2_suffix_ci(name, ".snro") ||
        bw2_suffix_ci(name, ".nrr") || bw2_suffix_ci(name, ".snrr")) return 1;
    if (bw2_contains_ci(name, "Nin_Ounce_NVN2")) return 1;
    if (bw2_eq_ci(name, "Pack/Bootup_Graphics.pack") ||
        bw2_eq_ci(name, "System/AoCUpgradeVersion.txt") ||
        bw2_eq_ci(name, "System/Version.txt")) return 1;
    return bw2_suffix_ci(name, ".sharcb") || bw2_suffix_ci(name, ".sbfsha") ||
           bw2_suffix_ci(name, ".bfsha") || bw2_suffix_ci(name, ".bnsh") || bw2_suffix_ci(name, ".sharc");
}

static inline int bw2_overlay_path_blocked(const char *name) {
    return bw2_overlay_protected(name);
}

static inline int bw2_sarc_ext(const char *path) {
    if (!path) return 0;
    return bw2_suffix_ci(path, ".pack") || bw2_suffix_ci(path, ".sarc") ||
           bw2_suffix_ci(path, ".ssarc") || bw2_suffix_ci(path, ".blarc") ||
           bw2_suffix_ci(path, ".sblarc") || bw2_suffix_ci(path, ".bactorpack") ||
           bw2_suffix_ci(path, ".sbactorpack") || bw2_suffix_ci(path, ".beventpack") ||
           bw2_suffix_ci(path, ".sbeventpack") || bw2_suffix_ci(path, ".sbmapopen");
}

static inline int bw2_yaz0_ext(const char *path) {
    if (!path) return 0;
    return bw2_suffix_ci(path, ".szs") || bw2_suffix_ci(path, ".sbfres") ||
           bw2_suffix_ci(path, ".sbitemico");
}

static inline int bw2_zstd_ok_ext(const char *path) {
    return path && bw2_suffix_ci(path, ".sbfres");
}

/* --- Bounded SARC / Yaz0 payload inspection for direct-manifest overlays --- */
#define BW2_MAX_ARCHIVE_DEPTH 8
#define BW2_MAX_ARCHIVE_BYTES (512u << 20)
#define BW2_MAX_TOTAL_DECOMPRESSED (512u << 20)
#define BW2_MAX_TOTAL_COMPARED (512u << 20)
#define BW2_MAX_TOTAL_NODES 65536u
#define BW2_MAX_NAME_LEN 4096u

typedef struct {
    uint64_t nodes_visited;
    uint64_t bytes_decompressed;
    uint64_t bytes_compared;
} Bw2Budget;

static inline int bw2_budget_charge_decomp(Bw2Budget *b, uint64_t bytes) {
    if (!b) return bytes <= BW2_MAX_ARCHIVE_BYTES;
    if (bytes > BW2_MAX_TOTAL_DECOMPRESSED || b->bytes_decompressed > BW2_MAX_TOTAL_DECOMPRESSED - bytes) return 0;
    b->bytes_decompressed += bytes;
    return 1;
}

static inline int bw2_budget_charge_cmp(Bw2Budget *b, uint64_t bytes) {
    if (!b) return 1;
    if (bytes > BW2_MAX_TOTAL_COMPARED || b->bytes_compared > BW2_MAX_TOTAL_COMPARED - bytes) return 0;
    b->bytes_compared += bytes;
    return 1;
}

static inline uint16_t bw2_u16(const uint8_t *p, int be) {
    return be ? (uint16_t)(((uint16_t)p[0] << 8) | p[1])
              : (uint16_t)(((uint16_t)p[1] << 8) | p[0]);
}

static inline uint32_t bw2_u32(const uint8_t *p, int be) {
    return be ? (((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3])
              : (((uint32_t)p[3] << 24) | ((uint32_t)p[2] << 16) | ((uint32_t)p[1] << 8) | p[0]);
}

static inline int bw2_is_zstd_magic(const uint8_t *p, size_t len) {
    return len >= 8 && p[0] == 0x28 && p[1] == 0xB5 && p[2] == 0x2F && p[3] == 0xFD;
}

static inline int bw2_yaz0_decompress(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_cap,
                                      size_t *out_len, int prefix_only) {
    if (src_len < 16 || memcmp(src, "Yaz0", 4) != 0) return 0;
    uint32_t unpacked = bw2_u32(src + 4, 1);
    if (!prefix_only && dst_cap < (size_t)unpacked) return 0;
    size_t target = (prefix_only && dst_cap < (size_t)unpacked) ? dst_cap : (size_t)unpacked;
    size_t i = 16, n = 0;
    while (n < target) {
        if (i >= src_len) return 0;
        uint8_t code = src[i++];
        for (int bit = 0; bit < 8 && n < target; bit++) {
            if (code & (0x80u >> bit)) {
                if (i >= src_len) return 0;
                dst[n++] = src[i++];
            } else {
                if (i + 2 > src_len) return 0;
                uint8_t b1 = src[i++], b2 = src[i++];
                size_t dist = (size_t)(((b1 & 0x0Fu) << 8) | b2) + 1;
                size_t len = (size_t)(b1 >> 4);
                if (len == 0) {
                    if (i >= src_len) return 0;
                    len = (size_t)src[i++] + 0x12u;
                } else {
                    len += 2u;
                }
                if (dist > n) return 0;
                if (len > (size_t)unpacked - n) return 0; /* back-ref overshoots declared uncompressed size */
                if (len > target - n) len = target - n;   /* prefix probe cap only (n + len <= unpacked) */
                for (size_t k = 0; k < len; k++) dst[n + k] = dst[n - dist + k];
                n += len;
            }
        }
    }
    if (out_len) *out_len = n;
    return 1;
}

/* Zero-allocation stream integrity validator for non-SARC Yaz0 assets (.szs, .sbfres, .sbitemico, etc.).
   Enforces declared size cap, cumulative decompression budget, back-ref distance, and no early EOF or overshoot. */
static inline int bw2_yaz0_validate(const uint8_t *src, size_t src_len, Bw2Budget *budget) {
    if (src_len < 16 || memcmp(src, "Yaz0", 4) != 0) return 0;
    uint32_t unpacked = bw2_u32(src + 4, 1);
    if (unpacked > BW2_MAX_ARCHIVE_BYTES || !bw2_budget_charge_decomp(budget, unpacked)) return 0;
    size_t i = 16, n = 0;
    while (n < (size_t)unpacked) {
        if (i >= src_len) return 0;
        uint8_t code = src[i++];
        for (int bit = 0; bit < 8 && n < (size_t)unpacked; bit++) {
            if (code & (0x80u >> bit)) {
                if (i >= src_len) return 0;
                i++;
                n++;
            } else {
                if (i + 2 > src_len) return 0;
                uint8_t b1 = src[i++], b2 = src[i++];
                size_t dist = (size_t)(((b1 & 0x0Fu) << 8) | b2) + 1;
                size_t len = (size_t)(b1 >> 4);
                if (len == 0) {
                    if (i >= src_len) return 0;
                    len = (size_t)src[i++] + 0x12u;
                } else {
                    len += 2u;
                }
                if (dist > n || len > (size_t)unpacked - n) return 0;
                n += len;
            }
        }
    }
    return 1;
}

typedef struct {
    const uint8_t *base;
    size_t len;
    int be;
    uint32_t data_off;
    const uint8_t *sfat_nodes;
    uint16_t count;
    const uint8_t *sfnt_names;
    size_t sfnt_avail;
} Bw2Sarc;

static inline int bw2_sarc_parse(const uint8_t *buf, size_t len, Bw2Sarc *out) {
    if (len < 0x20 || memcmp(buf, "SARC", 4) != 0) return 0;
    int be = -1;
    if (buf[6] == 0xFE && buf[7] == 0xFF) be = 1;
    else if (buf[6] == 0xFF && buf[7] == 0xFE) be = 0;
    else return 0;
    uint16_t hdr_len = bw2_u16(buf + 4, be);
    uint32_t file_size = bw2_u32(buf + 8, be);
    uint32_t data_off = bw2_u32(buf + 0x0C, be);
    if (hdr_len < 0x14 || (size_t)file_size != len || (size_t)hdr_len + 12u > len || data_off > len) return 0;
    if (memcmp(buf + hdr_len, "SFAT", 4) != 0) return 0;
    uint16_t sfat_hdr = bw2_u16(buf + hdr_len + 4, be);
    uint16_t count = bw2_u16(buf + hdr_len + 6, be);
    if (sfat_hdr < 12) return 0;
    size_t sfat_end = (size_t)hdr_len + (size_t)sfat_hdr + (size_t)count * 16u;
    if (sfat_end + 8u > len || memcmp(buf + sfat_end, "SFNT", 4) != 0) return 0;
    uint16_t sfnt_hdr = bw2_u16(buf + sfat_end + 4, be);
    if (sfnt_hdr < 8 || sfat_end + sfnt_hdr > data_off) return 0;
    out->base = buf;
    out->len = len;
    out->be = be;
    out->data_off = data_off;
    out->sfat_nodes = buf + hdr_len + sfat_hdr;
    out->count = count;
    out->sfnt_names = buf + sfat_end + sfnt_hdr;
    out->sfnt_avail = data_off - (sfat_end + sfnt_hdr);
    return 1;
}

static inline int bw2_sarc_entry(const Bw2Sarc *s, uint16_t idx, const char **name_out,
                                 const uint8_t **data_out, size_t *size_out) {
    const uint8_t *node = s->sfat_nodes + (size_t)idx * 16u;
    uint32_t attr = bw2_u32(node + 4, s->be);
    uint32_t start = bw2_u32(node + 8, s->be);
    uint32_t end = bw2_u32(node + 12, s->be);
    if ((attr >> 24) == 0) return 0; /* nameless SFAT entry: fail closed */
    size_t name_off = (size_t)(attr & 0x00FFFFFFu) * 4u;
    if (name_off >= s->sfnt_avail) return 0;
    size_t max_scan = s->sfnt_avail - name_off;
    if (max_scan > BW2_MAX_NAME_LEN + 1u) max_scan = BW2_MAX_NAME_LEN + 1u;
    const uint8_t *nul = memchr(s->sfnt_names + name_off, '\0', max_scan);
    if (!nul || nul == s->sfnt_names + name_off) return 0;
    if (start > end || (size_t)s->data_off + (size_t)end > s->len) return 0;
    *name_out = (const char *)(s->sfnt_names + name_off);
    *data_out = s->base + s->data_off + start;
    *size_out = (size_t)(end - start);
    return 1;
}

typedef struct { uint32_t start, end; } Bw2Span;

static inline int bw2_span_cmp(const void *a, const void *b) {
    const Bw2Span *x = (const Bw2Span *)a, *y = (const Bw2Span *)b;
    if (x->start != y->start) return (x->start > y->start) - (x->start < y->start);
    return (x->end > y->end) - (x->end < y->end);
}

/* Reject overlapping or duplicated non-empty SFAT data slices so SARC DAG bombs cannot multiply work. */
static inline int bw2_sarc_has_overlaps(const Bw2Sarc *s) {
    if (s->count < 2) return 0;
    Bw2Span *spans = malloc((size_t)s->count * sizeof *spans);
    if (!spans) return 1;
    size_t n = 0;
    for (uint16_t i = 0; i < s->count; i++) {
        const uint8_t *node = s->sfat_nodes + (size_t)i * 16u;
        uint32_t start = bw2_u32(node + 8, s->be);
        uint32_t end = bw2_u32(node + 12, s->be);
        if (start > end) { free(spans); return 1; }
        if (end > start) spans[n++] = (Bw2Span){start, end};
    }
    int bad = 0;
    if (n >= 2) {
        qsort(spans, n, sizeof *spans, bw2_span_cmp);
        for (size_t i = 1; i < n; i++)
            if (spans[i].start < spans[i - 1].end) { bad = 1; break; }
    }
    free(spans);
    return bad;
}

/* Sorted member index for O(log M) lookups against an original volume SARC (avoids O(N^2) linear scans). */
typedef struct { const char *name; const uint8_t *data; size_t size; } Bw2SarcItem;
typedef struct { Bw2SarcItem *items; size_t count; } Bw2SarcIndex;

static inline int bw2_sarc_item_cmp(const void *a, const void *b) {
    return strcmp(((const Bw2SarcItem *)a)->name, ((const Bw2SarcItem *)b)->name);
}

static inline int bw2_sarc_index_build(const Bw2Sarc *s, Bw2SarcIndex *idx) {
    idx->items = NULL; idx->count = 0;
    if (!s->count) return 1;
    Bw2SarcItem *arr = malloc((size_t)s->count * sizeof *arr);
    if (!arr) return 0;
    for (uint16_t i = 0; i < s->count; i++) {
        if (!bw2_sarc_entry(s, i, &arr[i].name, &arr[i].data, &arr[i].size)) {
            free(arr); return 0;
        }
    }
    qsort(arr, (size_t)s->count, sizeof *arr, bw2_sarc_item_cmp);
    idx->items = arr; idx->count = (size_t)s->count;
    return 1;
}

static inline void bw2_sarc_index_free(Bw2SarcIndex *idx) {
    if (!idx) return;
    free(idx->items);
    idx->items = NULL; idx->count = 0;
}

static inline int bw2_sarc_index_find(const Bw2SarcIndex *idx, const char *target,
                                      const uint8_t **data_out, size_t *size_out) {
    size_t lo = 0, hi = idx->count;
    while (lo < hi) {
        size_t m = lo + (hi - lo) / 2;
        int c = strcmp(idx->items[m].name, target);
        if (c < 0) lo = m + 1;
        else if (c > 0) hi = m;
        else { *data_out = idx->items[m].data; *size_out = idx->items[m].size; return 1; }
    }
    return 0;
}

static inline int bw2_read_exact(int fd, uint64_t offset, uint8_t *buf, size_t len,
                                 ssize_t (*pread_fn)(int, void *, size_t, off_t)) {
    size_t done = 0;
    while (done < len) {
        ssize_t n = pread_fn(fd, buf + done, len - done, (off_t)(offset + done));
        if (n <= 0) return 0;
        done += (size_t)n;
    }
    return 1;
}

/* Unpack a SARC or Yaz0-SARC buffer if it is one, enforcing the shared decompression budget and
   validating non-SARC Yaz0 stream integrity without allocating full output buffers.
   Returns: 1 = unpacked SARC (*raw_out valid, *owned_out must be freed),
            0 = valid non-SARC (plain non-archive, valid zstd .sbfres, or validated non-SARC Yaz0),
           -1 = corrupt, truncated, or exceeds budget (fail closed). */
static inline int bw2_unpack_sarc_buf(const char *path, const uint8_t *buf, size_t len, Bw2Budget *budget,
                                      const uint8_t **raw_out, size_t *raw_len_out, uint8_t **owned_out) {
    *raw_out = NULL; *raw_len_out = 0; *owned_out = NULL;
    int need_sarc = bw2_sarc_ext(path);
    int need_yaz0 = bw2_yaz0_ext(path);
    int is_sarc = len >= 4 && !memcmp(buf, "SARC", 4);
    int is_yaz0 = len >= 4 && !memcmp(buf, "Yaz0", 4);
    if (is_sarc) {
        *raw_out = buf; *raw_len_out = len; return 1;
    }
    if (is_yaz0) {
        if (len < 16) return -1;
        uint8_t peek[16]; size_t plen = 0;
        if (!bw2_yaz0_decompress(buf, len, peek, sizeof peek, &plen, 1)) return -1;
        if (plen < 4 || memcmp(peek, "SARC", 4) != 0) {
            if (need_sarc) return -1;
            return bw2_yaz0_validate(buf, len, budget) ? 0 : -1;
        }
        uint32_t unpacked = bw2_u32(buf + 4, 1);
        if (unpacked < 0x20 || unpacked > BW2_MAX_ARCHIVE_BYTES) return -1;
        if (!bw2_budget_charge_decomp(budget, unpacked)) return -1;
        uint8_t *tmp = malloc(unpacked);
        if (!tmp) return -1;
        size_t got = 0;
        if (!bw2_yaz0_decompress(buf, len, tmp, unpacked, &got, 0) || got != unpacked) {
            free(tmp); return -1;
        }
        *raw_out = tmp; *raw_len_out = unpacked; *owned_out = tmp; return 1;
    }
    if (need_sarc) return -1;
    if (need_yaz0) return (bw2_zstd_ok_ext(path) && bw2_is_zstd_magic(buf, len)) ? 0 : -1;
    return 0;
}

typedef struct {
    int fd;
    uint64_t offset, size;
    ssize_t (*pread_fn)(int, void *, size_t, off_t);
    int tried;
    uint8_t *file_buf, *unpacked_buf;
    int has_sarc;
    Bw2Sarc sarc;
    Bw2SarcIndex index;
} Bw2OrigSarc;

static inline void bw2_orig_sarc_ensure(Bw2OrigSarc *orig, Bw2Budget *budget) {
    if (!orig || orig->tried) return;
    orig->tried = 1;
    if (orig->fd < 0 || orig->size < 4 || orig->size > BW2_MAX_ARCHIVE_BYTES || !orig->pread_fn) return;
    orig->file_buf = malloc((size_t)orig->size);
    if (!orig->file_buf) return;
    if (!bw2_read_exact(orig->fd, orig->offset, orig->file_buf, (size_t)orig->size, orig->pread_fn)) return;
    const uint8_t *raw = NULL; size_t raw_len = 0;
    if (bw2_unpack_sarc_buf(NULL, orig->file_buf, (size_t)orig->size, budget, &raw, &raw_len, &orig->unpacked_buf) == 1 &&
        bw2_sarc_parse(raw, raw_len, &orig->sarc) &&
        bw2_sarc_index_build(&orig->sarc, &orig->index)) {
        orig->has_sarc = 1;
    }
}

static inline void bw2_orig_sarc_free(Bw2OrigSarc *orig) {
    if (!orig) return;
    bw2_sarc_index_free(&orig->index);
    free(orig->unpacked_buf);
    free(orig->file_buf);
    orig->unpacked_buf = orig->file_buf = NULL;
    orig->has_sarc = 0;
}

static inline int bw2_overlay_buf_blocked(const char *path, const uint8_t *buf, size_t len,
                                          const uint8_t *orig_buf, size_t orig_len,
                                          Bw2OrigSarc *lazy_orig, Bw2Budget *budget, int depth,
                                          char *why, size_t why_cap) {
    if (depth > BW2_MAX_ARCHIVE_DEPTH) {
        snprintf(why, why_cap, "archive nested too deeply");
        return 1;
    }
    const uint8_t *raw = NULL; size_t raw_len = 0; uint8_t *owned_raw = NULL;
    int kind = bw2_unpack_sarc_buf(path, buf, len, budget, &raw, &raw_len, &owned_raw);
    if (kind == 0) return 0;
    if (kind < 0) {
        snprintf(why, why_cap, "unreadable or oversized Yaz0/SARC archive");
        return 1;
    }
    Bw2Sarc cur;
    if (!bw2_sarc_parse(raw, raw_len, &cur)) {
        free(owned_raw);
        snprintf(why, why_cap, "malformed SARC archive");
        return 1;
    }
    if (bw2_sarc_has_overlaps(&cur)) {
        free(owned_raw);
        snprintf(why, why_cap, "overlapping SARC member slices");
        return 1;
    }
    int has_orig_index = 0;
    Bw2Sarc orig_sarc;
    Bw2SarcIndex orig_index = { NULL, 0 };
    uint8_t *owned_orig = NULL;
    if (orig_buf && orig_len) {
        const uint8_t *oraw = NULL; size_t olen = 0;
        if (bw2_unpack_sarc_buf(NULL, orig_buf, orig_len, budget, &oraw, &olen, &owned_orig) == 1 &&
            bw2_sarc_parse(oraw, olen, &orig_sarc) &&
            bw2_sarc_index_build(&orig_sarc, &orig_index)) {
            has_orig_index = 1;
        }
    }
    int blocked = 0;
    for (uint16_t i = 0; i < cur.count; i++) {
        if (++budget->nodes_visited > BW2_MAX_TOTAL_NODES) {
            snprintf(why, why_cap, "archive exceeds inspection node budget");
            blocked = 1; break;
        }
        const char *mname = NULL; const uint8_t *mdata = NULL; size_t mlen = 0;
        if (!bw2_sarc_entry(&cur, i, &mname, &mdata, &mlen)) {
            snprintf(why, why_cap, "malformed SARC entry");
            blocked = 1; break;
        }
        int prot = bw2_overlay_path_blocked(mname);
        int maybe_archive = (mlen >= 4 && (!memcmp(mdata, "SARC", 4) || !memcmp(mdata, "Yaz0", 4))) ||
                            bw2_sarc_ext(mname) || bw2_yaz0_ext(mname);
        if (!prot && !maybe_archive) continue;
        const Bw2SarcIndex *oi = has_orig_index ? &orig_index : NULL;
        if (!oi && lazy_orig) {
            bw2_orig_sarc_ensure(lazy_orig, budget);
            if (lazy_orig->has_sarc) oi = &lazy_orig->index;
        }
        const uint8_t *odata = NULL; size_t olen = 0;
        int in_orig = oi ? bw2_sarc_index_find(oi, mname, &odata, &olen) : 0;
        int same_as_orig = 0;
        if (in_orig && olen == mlen) {
            if (!bw2_budget_charge_cmp(budget, mlen)) {
                snprintf(why, why_cap, "archive exceeds comparison byte budget");
                blocked = 1; break;
            }
            same_as_orig = (mlen == 0 || memcmp(odata, mdata, mlen) == 0);
        }
        if (prot) {
            /* Preserve an unmodified protected member carried forward from the volume's own pack (e.g. TitleBG.pack),
               but reject any added or modified protected NS2 member. */
            if (same_as_orig) continue;
            snprintf(why, why_cap, "protected NS2 member %s", mname);
            blocked = 1; break;
        }
        if (maybe_archive) {
            if (same_as_orig) continue;
            if (bw2_overlay_buf_blocked(mname, mdata, mlen, in_orig ? odata : NULL, in_orig ? olen : 0,
                                        NULL, budget, depth + 1, why, why_cap)) {
                blocked = 1; break;
            }
        }
    }
    bw2_sarc_index_free(&orig_index);
    free(owned_orig);
    free(owned_raw);
    return blocked;
}

/* Inspect an already-verified player overlay file fd on GAME_BOTW2.
   Plain non-archive files and NS2 zstd .sbfres return 0 after a single <=64-byte pread with zero heap allocations. */
static inline int bw2_overlay_fd_blocked(const char *path, int fd, uint64_t size,
                                         int orig_fd, uint64_t orig_off, uint64_t orig_size,
                                         ssize_t (*orig_pread)(int, void *, size_t, off_t),
                                         char *why, size_t why_cap) {
    int need_sarc = bw2_sarc_ext(path);
    int need_yaz0 = bw2_yaz0_ext(path);
    if (size < 4) {
        if (need_sarc || need_yaz0) { snprintf(why, why_cap, "truncated archive file"); return 1; }
        return 0;
    }
    uint8_t hdr[64];
    size_t hlen = size < sizeof hdr ? (size_t)size : sizeof hdr;
    if (!bw2_read_exact(fd, 0, hdr, hlen, pread)) {
        snprintf(why, why_cap, "overlay header read error");
        return 1;
    }
    int is_sarc = !memcmp(hdr, "SARC", 4);
    int is_yaz0 = !memcmp(hdr, "Yaz0", 4);
    if (!is_sarc && !is_yaz0) {
        if (need_sarc) { snprintf(why, why_cap, "corrupt or non-SARC archive"); return 1; }
        if (need_yaz0) {
            if (bw2_zstd_ok_ext(path) && bw2_is_zstd_magic(hdr, hlen)) return 0;
            snprintf(why, why_cap, "corrupt archive asset");
            return 1;
        }
        return 0;
    }
    if (is_yaz0 && hlen < 16) {
        snprintf(why, why_cap, "truncated Yaz0 header");
        return 1;
    }
    if (size > BW2_MAX_ARCHIVE_BYTES) {
        snprintf(why, why_cap, "overlay archive too large");
        return 1;
    }
    uint8_t *buf = malloc((size_t)size);
    if (!buf) { snprintf(why, why_cap, "out of memory inspecting archive"); return 1; }
    if (!bw2_read_exact(fd, 0, buf, (size_t)size, pread)) {
        free(buf); snprintf(why, why_cap, "overlay archive read error"); return 1;
    }
    Bw2OrigSarc lazy_orig = { orig_fd, orig_off, orig_size, orig_pread, 0, NULL, NULL, 0, {0}, {NULL, 0} };
    Bw2Budget budget = { 0, 0, 0 };
    int blocked = bw2_overlay_buf_blocked(path, buf, (size_t)size, NULL, 0, &lazy_orig, &budget, 0, why, why_cap);
    bw2_orig_sarc_free(&lazy_orig);
    free(buf);
    return blocked;
}
