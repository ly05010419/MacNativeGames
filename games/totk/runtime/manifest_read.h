/* Shared exact-byte, NUL-safe manifest.tsv reader and parser for romfs.c and aoc_romfs.c.
   Reads exact bytes via fread(), splits on '\n' with memchr(), rejects embedded NUL bytes,
   checks ferror(), and validates the exact 4-column TSV format (path\tsize\tsha256\torig_sha256). */
#pragma once
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum {
    MANIFEST_LINE_OK = 1,
    MANIFEST_LINE_EOF = 0,
    MANIFEST_LINE_ERR_IO = -1,
    MANIFEST_LINE_ERR_NUL = -2,
    MANIFEST_LINE_ERR_LONG = -3,
} ManifestLineStatus;

typedef struct {
    FILE *fp;
    uint8_t buf[4096];
    size_t pos, end;
    int eof;
} ManifestReader;

static inline void manifest_reader_init(ManifestReader *r, FILE *fp) {
    r->fp = fp;
    r->pos = r->end = 0;
    r->eof = 0;
}

/* Read the next raw line into out[0..cap-1] as a NUL-terminated string with trailing \r/\n stripped.
   Rejects embedded '\0' bytes anywhere in the raw line, lines >= cap bytes, and stream I/O errors. */
static inline ManifestLineStatus manifest_reader_next(ManifestReader *r, char *out, size_t cap) {
    size_t len = 0;
    int saw_any = 0;
    for (;;) {
        if (r->pos == r->end) {
            if (r->eof) break;
            r->pos = 0;
            r->end = fread(r->buf, 1, sizeof r->buf, r->fp);
            if (r->end == 0) {
                if (ferror(r->fp)) return MANIFEST_LINE_ERR_IO;
                r->eof = 1;
                break;
            }
        }
        saw_any = 1;
        size_t avail = r->end - r->pos;
        const uint8_t *nl = memchr(r->buf + r->pos, '\n', avail);
        size_t take = nl ? (size_t)(nl - (r->buf + r->pos)) : avail;
        if (memchr(r->buf + r->pos, '\0', take) != NULL) return MANIFEST_LINE_ERR_NUL;
        if (len + take >= cap) return MANIFEST_LINE_ERR_LONG;
        if (take) {
            memcpy(out + len, r->buf + r->pos, take);
            len += take;
        }
        r->pos += take + (nl ? 1 : 0);
        if (nl) {
            if (len && out[len - 1] == '\r') len--;
            out[len] = '\0';
            return MANIFEST_LINE_OK;
        }
    }
    if (!saw_any) return MANIFEST_LINE_EOF;
    if (len && out[len - 1] == '\r') len--;
    out[len] = '\0';
    return MANIFEST_LINE_OK;
}

static inline int manifest_is_hex64_lower(const char *s) {
    size_t n = 0;
    for (; s[n]; n++)
        if (!((s[n] >= '0' && s[n] <= '9') || (s[n] >= 'a' && s[n] <= 'f'))) return 0;
    return n == 64;
}

static inline int manifest_parse_line(char *line, const char **name_out, uint64_t *size_out,
                                      const char **sha_out, const char **orig_out) {
    char *t1 = strchr(line, '\t');
    char *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
    char *t3 = t2 ? strchr(t2 + 1, '\t') : NULL;
    if (!t1 || !t2 || !t3 || strchr(t3 + 1, '\t')) return 0;
    *t1 = *t2 = *t3 = '\0';
    const char *name = line, *size_s = t1 + 1, *sha = t2 + 1, *orig = t3 + 1;
    if (!*name || strlen(name) >= 4096 || !*size_s) return 0;
    for (const char *p = size_s; *p; p++)
        if (*p < '0' || *p > '9') return 0;
    errno = 0;
    char *end = NULL;
    unsigned long long sz = strtoull(size_s, &end, 10);
    if (errno != 0 || !end || *end != '\0') return 0;
    if (!manifest_is_hex64_lower(sha)) return 0;
    if (strcmp(orig, "-") && !manifest_is_hex64_lower(orig)) return 0;
    *name_out = name;
    *size_out = (uint64_t)sz;
    *sha_out = sha;
    *orig_out = orig;
    return 1;
}
