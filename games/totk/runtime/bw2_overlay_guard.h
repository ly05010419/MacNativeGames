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

/* --- Bounded SARC / Yaz0-SARC payload inspection for direct-manifest overlays --- */
#define BW2_MAX_ARCHIVE_DEPTH 8
#define BW2_MAX_ARCHIVE_BYTES (512u << 20)
#define BW2_MAX_TOTAL_DECOMPRESSED (512u << 20)
#define BW2_MAX_TOTAL_NODES 65536u

typedef struct {
    uint64_t nodes_visited;
    uint64_t bytes_decompressed;
} Bw2Budget;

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
    const uint8_t *nul = memchr(s->sfnt_names + name_off, '\0', s->sfnt_avail - name_off);
    if (!nul) return 0;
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

static inline int bw2_sarc_find(const Bw2Sarc *s, const char *target, const uint8_t **data_out, size_t *size_out) {
    for (uint16_t i = 0; i < s->count; i++) {
        const char *name = NULL; const uint8_t *data = NULL; size_t size = 0;
        if (!bw2_sarc_entry(s, i, &name, &data, &size)) return 0;
        if (!strcmp(name, target)) { *data_out = data; *size_out = size; return 1; }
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

/* Unpack a SARC or Yaz0-SARC buffer if it is one, enforcing the shared decompression budget.
   Returns: 1 = unpacked SARC (*raw_out valid, *owned_out must be freed),
            0 = valid non-SARC (not SARC/Yaz0, or valid Yaz0 decompressing to non-SARC when !require_sarc),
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
        if (plen < 4 || memcmp(peek, "SARC", 4) != 0) return need_sarc ? -1 : 0;
        uint32_t unpacked = bw2_u32(buf + 4, 1);
        if (unpacked < 0x20 || unpacked > BW2_MAX_ARCHIVE_BYTES) return -1;
        if (budget) {
            if (unpacked > BW2_MAX_TOTAL_DECOMPRESSED ||
                budget->bytes_decompressed > BW2_MAX_TOTAL_DECOMPRESSED - unpacked) return -1;
            budget->bytes_decompressed += unpacked;
        }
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
} Bw2OrigSarc;

static inline void bw2_orig_sarc_ensure(Bw2OrigSarc *orig) {
    if (!orig || orig->tried) return;
    orig->tried = 1;
    if (orig->fd < 0 || orig->size < 4 || orig->size > BW2_MAX_ARCHIVE_BYTES || !orig->pread_fn) return;
    orig->file_buf = malloc((size_t)orig->size);
    if (!orig->file_buf) return;
    if (!bw2_read_exact(orig->fd, orig->offset, orig->file_buf, (size_t)orig->size, orig->pread_fn)) return;
    const uint8_t *raw = NULL; size_t raw_len = 0;
    if (bw2_unpack_sarc_buf(NULL, orig->file_buf, (size_t)orig->size, NULL, &raw, &raw_len, &orig->unpacked_buf) == 1)
        orig->has_sarc = bw2_sarc_parse(raw, raw_len, &orig->sarc);
}

static inline void bw2_orig_sarc_free(Bw2OrigSarc *orig) {
    if (!orig) return;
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
    int has_orig_sarc = 0;
    Bw2Sarc orig_sarc;
    uint8_t *owned_orig = NULL;
    if (orig_buf && orig_len) {
        const uint8_t *oraw = NULL; size_t olen = 0;
        if (bw2_unpack_sarc_buf(NULL, orig_buf, orig_len, NULL, &oraw, &olen, &owned_orig) == 1)
            has_orig_sarc = bw2_sarc_parse(oraw, olen, &orig_sarc);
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
        const Bw2Sarc *os = has_orig_sarc ? &orig_sarc : NULL;
        if (!os && lazy_orig) {
            bw2_orig_sarc_ensure(lazy_orig);
            if (lazy_orig->has_sarc) os = &lazy_orig->sarc;
        }
        const uint8_t *odata = NULL; size_t olen = 0;
        int in_orig = os ? bw2_sarc_find(os, mname, &odata, &olen) : 0;
        if (prot) {
            /* Preserve an unmodified protected member carried forward from the volume's own pack (e.g. TitleBG.pack),
               but reject any added or modified protected NS2 member. */
            if (in_orig && olen == mlen && (mlen == 0 || memcmp(odata, mdata, mlen) == 0)) continue;
            snprintf(why, why_cap, "protected NS2 member %s", mname);
            blocked = 1; break;
        }
        if (maybe_archive) {
            if (in_orig && olen == mlen && (mlen == 0 || memcmp(odata, mdata, mlen) == 0)) continue;
            if (bw2_overlay_buf_blocked(mname, mdata, mlen, in_orig ? odata : NULL, in_orig ? olen : 0,
                                        NULL, budget, depth + 1, why, why_cap)) {
                blocked = 1; break;
            }
        }
    }
    free(owned_orig);
    free(owned_raw);
    return blocked;
}

/* Inspect an already-verified player overlay file fd on GAME_BOTW2.
   Non-archive and valid Yaz0-non-SARC files return 0 after a single <=64-byte pread with zero heap allocations. */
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
    if (is_yaz0) {
        if (hlen < 16) { snprintf(why, why_cap, "truncated Yaz0 header"); return 1; }
        uint8_t peek[16]; size_t plen = 0;
        if (!bw2_yaz0_decompress(hdr, hlen, peek, sizeof peek, &plen, 1)) {
            if (size <= hlen) { snprintf(why, why_cap, "unreadable Yaz0 stream"); return 1; }
        } else if (plen < 4 || memcmp(peek, "SARC", 4) != 0) {
            if (need_sarc) { snprintf(why, why_cap, "expected SARC inside Yaz0 archive"); return 1; }
            return 0; /* valid Yaz0-compressed non-SARC (e.g. .sbfres, .sbitemico, .sbyml, .srsizetable) */
        }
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
    Bw2OrigSarc lazy_orig = { orig_fd, orig_off, orig_size, orig_pread, 0, NULL, NULL, 0, {0} };
    Bw2Budget budget = { 0, 0 };
    int blocked = bw2_overlay_buf_blocked(path, buf, (size_t)size, NULL, 0, &lazy_orig, &budget, 0, why, why_cap);
    bw2_orig_sarc_free(&lazy_orig);
    free(buf);
    return blocked;
}
