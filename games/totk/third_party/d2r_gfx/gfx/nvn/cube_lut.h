// A colour filter file: the .cube 3D lookup table (Adobe / Resolve "Cube LUT Specification 1.0"; user 2026-12-10, a
// player's Breath of the Wild filter). Plain C, no Metal: botw_finish.h loads it, tests/test_cube_lut.py checks it alone.
// Read: TITLE, LUT_3D_SIZE (2..128), DOMAIN_MIN / DOMAIN_MAX (default 0 0 0 / 1 1 1), comments (#) and blank lines, then
// size^3 lines of three numbers, red changing fastest, then green, then blue: the order of a 3D texture's texels
// (x = red, y = green, z = blue). A 1D table (LUT_1D_SIZE), a missing size, a count other than size^3, a number that is
// not finite or a line that is not three numbers is refused with its reason, so a broken file never reaches the picture.
#ifndef CUBE_LUT_H
#define CUBE_LUT_H
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { int size; float dmin[3], dmax[3]; float *rgb; } cube_lut;   // rgb: size^3 * 3 floats, malloc'd

static inline const char *cube_skip(const char *p, const char *end) { while (p < end && (*p == ' ' || *p == '\t' || *p == '\r')) p++; return p; }
/* Three finite numbers from [p, end) (one line) and nothing after them but blanks: 1 read. */
static inline int cube_three(const char *p, const char *end, float out[3]) {
    char buf[160]; size_t n = (size_t)(end - p); if (n >= sizeof buf) return 0;
    memcpy(buf, p, n); buf[n] = 0;
    char *s = buf, *e;
    for (int i = 0; i < 3; i++) { double v = strtod(s, &e); if (e == s || !isfinite(v)) return 0; out[i] = (float)v; s = e; }
    while (*s == ' ' || *s == '\t' || *s == '\r') s++;
    return *s == 0;
}
static inline int cube_key(const char *q, const char *le, const char *k) { size_t n = strlen(k); return (size_t)(le - q) >= n && !strncmp(q, k, n) && (q + n == le || q[n] == ' ' || q[n] == '\t' || q[n] == '\r'); }
/* Parses text[0..len): 1 with *out filled (free out->rgb), 0 with the reason in err. */
static inline int cube_parse(const char *text, size_t len, cube_lut *out, char *err, size_t errsz) {
    memset(out, 0, sizeof *out);
    out->dmax[0] = out->dmax[1] = out->dmax[2] = 1;
    const char *p = text, *end = text + len; size_t want = 0, got = 0; int line = 0;
    while (p < end) {
        const char *nl = (const char *)memchr(p, '\n', (size_t)(end - p)), *le = nl ? nl : end; line++;
        const char *q = cube_skip(p, le);
        if (q < le && *q != '#') {
            if (cube_key(q, le, "TITLE")) {}
            else if (cube_key(q, le, "LUT_1D_SIZE")) { snprintf(err, errsz, "line %d: a 1D table (LUT_1D_SIZE); only 3D is read", line); goto fail; }
            else if (cube_key(q, le, "LUT_3D_SIZE")) {
                if (out->rgb) { snprintf(err, errsz, "line %d: LUT_3D_SIZE twice", line); goto fail; }
                char *e; long n = strtol(q + 11, &e, 10);
                if (e == q + 11 || n < 2 || n > 128) { snprintf(err, errsz, "line %d: LUT_3D_SIZE not in 2..128", line); goto fail; }
                out->size = (int)n; want = (size_t)n * (size_t)n * (size_t)n;
                if (!(out->rgb = (float *)malloc(want * 3 * sizeof(float)))) { snprintf(err, errsz, "no memory for %zu entries", want); goto fail; }
            } else if (cube_key(q, le, "DOMAIN_MIN") || cube_key(q, le, "DOMAIN_MAX")) {
                if (!cube_three(q + 10, le, q[8] == 'I' ? out->dmin : out->dmax)) { snprintf(err, errsz, "line %d: DOMAIN is not three numbers", line); goto fail; }
            } else if (*q >= 'A' && *q <= 'Z') {
                snprintf(err, errsz, "line %d: unknown keyword %.20s", line, q); goto fail;
            } else {
                if (!out->rgb) { snprintf(err, errsz, "line %d: data before LUT_3D_SIZE", line); goto fail; }
                if (got >= want) { snprintf(err, errsz, "more than %d^3 = %zu entries", out->size, want); goto fail; }
                if (!cube_three(q, le, out->rgb + got * 3)) { snprintf(err, errsz, "line %d: not three finite numbers", line); goto fail; }
                got++;
            }
        }
        p = nl ? nl + 1 : end;
    }
    if (!out->rgb) { snprintf(err, errsz, "no LUT_3D_SIZE"); goto fail; }
    if (got != want) { snprintf(err, errsz, "%zu entries, %d^3 = %zu wanted", got, out->size, want); goto fail; }
    for (int i = 0; i < 3; i++) if (!(out->dmax[i] > out->dmin[i])) { snprintf(err, errsz, "DOMAIN_MAX not above DOMAIN_MIN"); goto fail; }
    return 1;
fail:
    free(out->rgb); out->rgb = NULL; out->size = 0;
    return 0;
}
/* Reads and parses a file of at most 64 MiB: 1 read; 0 with the reason (no such file included) in err. */
static inline int cube_load(const char *path, cube_lut *out, char *err, size_t errsz) {
    memset(out, 0, sizeof *out);
    FILE *f = fopen(path, "rb"); if (!f) { snprintf(err, errsz, "no file %s", path); return 0; }
    long n = -1;
    if (!fseek(f, 0, SEEK_END)) n = ftell(f);
    if (n < 0 || n > (64L << 20) || fseek(f, 0, SEEK_SET)) { fclose(f); snprintf(err, errsz, "%s unreadable or over 64 MiB", path); return 0; }
    char *buf = (char *)malloc((size_t)n + 1);
    size_t r = buf ? fread(buf, 1, (size_t)n, f) : 0; fclose(f);
    if (!buf || r != (size_t)n) { free(buf); snprintf(err, errsz, "%s read short", path); return 0; }
    int ok = cube_parse(buf, (size_t)n, out, err, errsz);
    free(buf);
    return ok;
}
#endif
