/* TOTK_PCHTXT=<file>: an emulator ExeFS patch for main in pchtxt form, as community mods ship them (for example
   TOTK-Ultrawide's aspect-ratio patch), for trying them here. One reader for both games (game_patches.c and
   game_patches_botw.c include it). Mac only: the phone's code is patched at build. Its @nsobid must be main's build id,
   read from the extracted ExeFS (extracted/<TOTK_GAME_DIR>/exefs/main at 0x40); the lines after @enabled are
   "<main address> <bytes>", @disabled switches the lines that follow off again (a section the author keeps without
   applying it) and @stop ends the file. "@flag offset_shift 0x100" must come before the first patch line: it says the
   addresses leave out the NSO header only the IPS form counts, which is how they are applied here; a file without it,
   or with another shift, would land 0x100 bytes off and stops the start. "@flag print_values" (a display option of the
   patching tools) is accepted, any other flag stops the start. The same reading as the build's --mod
   (scripts/mod_exefs.py). A line outside main or with a byte that is not two hex digits stops the start, and so does a
   line on one of the caller's reserved sites. It is applied before the runtime's own patches, whose checks of the
   original words then refuse a file that overlaps them. */
#ifndef PCHTXT_H
#define PCHTXT_H
#include "game_patches.h"
#include "game_version.h"
#include "start_notice.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

typedef struct { uint32_t off, size; } PchtxtSite;

static int pchtxt_hex_digit(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* main.rewritten-words: "MNGWORD1", the rewritten image's 64-hex SHA-256 (m->digest), u32 count, u32 word offsets
   (4-byte aligned, strictly ascending, all inside [0, image_end)), little-endian (scripts/rewritten_words.py). */
static uint32_t *pchtxt_load_rewritten_words(const Module *m, uint64_t image_end, uint32_t *out_count) {
    *out_count = 0;
    if (!m->digest || strlen(m->digest) != 64)
        runtime_fail("TOTK_PCHTXT: rewritten main has no verified SHA-256 digest");
    char path[256];
    snprintf(path, sizeof path, "extracted/%s/exefs/main.rewritten-words", TOTK_GAME_DIR);
    FILE *f = fopen(path, "rb");
    if (!f) {
        char reason[512];
        snprintf(reason, sizeof reason, "TOTK_PCHTXT: cannot open %s (%s); update the app once so rewritten instructions can be checked", path, strerror(errno));
        runtime_fail(reason);
    }
    struct stat st;
    char magic[8], digest[64];
    uint32_t count = 0;
    int ok = fstat(fileno(f), &st) == 0 && st.st_size >= 76 &&
             fread(magic, 1, 8, f) == 8 && !memcmp(magic, "MNGWORD1", 8) &&
             fread(digest, 1, 64, f) == 64 && !strncmp(digest, m->digest, 64) &&
             fread(&count, 4, 1, f) == 1 &&
             (uint64_t)count <= image_end / 4 &&
             (uint64_t)st.st_size == 76ull + 4ull * (uint64_t)count;
    uint32_t *words = NULL;
    if (ok && count) {
        words = malloc((size_t)count * sizeof *words);
        ok = words != NULL && fread(words, 4, count, f) == count;
    }
    fclose(f);
    for (uint32_t k = 0; ok && k < count; k++)
        ok = !(words[k] & 3u) && (uint64_t)words[k] + 4 <= image_end && (k == 0 || words[k] > words[k - 1]);
    if (!ok) {
        free(words);
        runtime_fail("TOTK_PCHTXT: main.rewritten-words is corrupt or does not match this app's rewritten main");
    }
    *out_count = count;
    return words;
}

static int pchtxt_touches_rewritten(const uint32_t *rw, uint32_t count, uint64_t at, size_t byte_len, uint32_t *hit) {
    if (!count || !byte_len) return 0;
    uint64_t start_word = at & ~3ull;
    if (start_word > UINT32_MAX) return 0;
    uint32_t lo = 0, hi = count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if ((uint64_t)rw[mid] < start_word) lo = mid + 1;
        else hi = mid;
    }
    if (lo < count && (uint64_t)rw[lo] < at + byte_len) {
        *hit = rw[lo];
        return 1;
    }
    return 0;
}

/* tag: the log prefix ("totk", "botw"); reserved / extra: sites a line may not touch (none: NULL, 0). */
static void pchtxt_apply_extra(Module *m, const char *tag, const PchtxtSite *reserved, size_t reserved_count,
                               const PchtxtSite *extra, size_t extra_count) {
    const char *path = getenv("TOTK_PCHTXT");
    if (!path || !*path) return;
    /* the player's own file: eight starts of one Mac ended at a path that was not there, with nothing on the screen */
    start_notice_on("环境变量 TOTK_PCHTXT 指定的补丁文件用不了。让它指向一个存在的、为这个游戏版本做的 .pchtxt 文件，或者去掉这个变量，再开游戏。",
                    "The patch file the environment variable TOTK_PCHTXT names cannot be used. Point it at a .pchtxt file that exists and was made for this version of the game, or unset it, then start the game again.");
    FILE *f = fopen(path, "r");
    if (!f) {
        char reason[900];
        snprintf(reason, sizeof reason, "TOTK_PCHTXT: cannot open %s (%s); point it at a patch file that exists, or unset it", path, strerror(errno));
        runtime_fail(reason);
    }
    char nso[256], want[41] = {0}; uint8_t id[20];
    snprintf(nso, sizeof nso, "extracted/%s/exefs/main", TOTK_GAME_DIR);
    FILE *n = fopen(nso, "rb");
    if (n) {
        if (fseek(n, 0x40, SEEK_SET) || fread(id, 1, sizeof id, n) != sizeof id) runtime_fail("TOTK_PCHTXT: cannot read main's build id from extracted/<version>/exefs/main");
        fclose(n);
        for (int i = 0; i < 20; i++) snprintf(want + 2 * i, 3, "%02X", id[i]);
    } else {
        snprintf(nso, sizeof nso, "extracted/%s/exefs/main.build-id", TOTK_GAME_DIR);
        FILE *b = fopen(nso, "r");
        if (!b || fscanf(b, "%40[0-9A-Fa-f]", want) != 1 || strlen(want) != 40) runtime_fail("TOTK_PCHTXT: cannot read main's build id from extracted/<version>/exefs/main or main.build-id");
        fclose(b);
    }
    /* Retail module bounds: main's own code/rodata/data/bss end at key_off; past key_off sit the host key page,
       the rewriter's patch area (patch_off..file_size), the veneer tail and the host data page. */
    uint64_t image_end = m->file_size;
    if (m->key_off && m->key_off < image_end) image_end = m->key_off;
    if (m->patch_off && m->patch_off < image_end) image_end = m->patch_off;
    uint32_t rw_count = 0;
    uint32_t *rw = ((m->digest && m->digest[0]) || m->patch_off) ? pchtxt_load_rewritten_words(m, image_end, &rw_count) : NULL;
    char line[1024]; int enabled = 0, matched = 0, shifted = 0; unsigned count = 0, bytes = 0;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "@nsobid-", 8)) {
            if (strncasecmp(line + 8, want, 40)) runtime_fail("TOTK_PCHTXT is for another build of main");
            matched = 1; continue;
        }
        if (!strncmp(line, "@enabled", 8)) { enabled = 1; continue; }
        if (!strncmp(line, "@disabled", 9)) { enabled = 0; continue; }
        if (!strncmp(line, "@flag", 5)) {
            char name[64] = "", value[64] = "";
            sscanf(line + 5, "%63s %63s", name, value);
            if (!strcmp(name, "print_values")) continue;
            if (strcmp(name, "offset_shift")) runtime_fail("TOTK_PCHTXT: only @flag offset_shift 0x100 and print_values are supported");
            if (strtoull(value, NULL, 16) != 0x100) runtime_fail("TOTK_PCHTXT: @flag offset_shift must be 0x100 (the addresses are main addresses)");
            shifted = 1; continue;
        }
        if (!strncmp(line, "@stop", 5)) break;
        unsigned long long at; char hex[512];
        if (!enabled || line[0] == '@' || sscanf(line, "%llx %511s", &at, hex) != 2) continue;
        size_t len = strlen(hex);
        if (!matched) runtime_fail("TOTK_PCHTXT: patches before its @nsobid line");
        if (!shifted) runtime_fail("TOTK_PCHTXT: no @flag offset_shift 0x100 before the first patch line");
        size_t byte_len = len / 2;
        if (!byte_len || len % 2 || at > image_end || byte_len > image_end - at) runtime_fail("TOTK_PCHTXT: a patch line is malformed or outside main");
        for (size_t i = 0; i < len; i++)
            if (pchtxt_hex_digit(hex[i]) < 0) runtime_fail("TOTK_PCHTXT: a patch line's bytes are not hex digits");
        for (size_t i = 0; i < reserved_count; i++)
            if (at < (uint64_t)reserved[i].off + reserved[i].size && (uint64_t)reserved[i].off < at + byte_len) {
                fprintf(stderr, "[%s] TOTK_PCHTXT: main+%#llx touches main+%#x, which the app patches or checks itself\n", tag, at, reserved[i].off);
                runtime_fail("TOTK_PCHTXT: a patch line touches a site the app patches or checks itself");
            }
        for (size_t i = 0; i < extra_count; i++)
            if (at < (uint64_t)extra[i].off + extra[i].size && (uint64_t)extra[i].off < at + byte_len) {
                fprintf(stderr, "[%s] TOTK_PCHTXT: main+%#llx touches main+%#x, which the app patches or checks itself\n", tag, at, extra[i].off);
                runtime_fail("TOTK_PCHTXT: a patch line touches a site the app patches or checks itself");
            }
        uint32_t rw_hit = 0;
        if (pchtxt_touches_rewritten(rw, rw_count, at, byte_len, &rw_hit)) {
            fprintf(stderr, "[%s] TOTK_PCHTXT: main+%#llx touches rewritten word main+%#x\n", tag, at, rw_hit);
            runtime_fail("TOTK_PCHTXT: a patch line touches a rewritten word of main");
        }
        for (size_t i = 0; i < byte_len; i++) m->base[at + i] = (uint8_t)(pchtxt_hex_digit(hex[2 * i]) << 4 | pchtxt_hex_digit(hex[2 * i + 1]));
        count++; bytes += (unsigned)byte_len;
    }
    fclose(f);
    free(rw);
    if (!matched) runtime_fail("TOTK_PCHTXT has no @nsobid line");
    start_notice_off();
    fprintf(stderr, "[%s] TOTK_PCHTXT %s: %u patches, %u bytes in main (build id %s)\n", tag, path, count, bytes, want);
}

static inline void pchtxt_apply(Module *m, const char *tag, const PchtxtSite *reserved, size_t reserved_count) {
    pchtxt_apply_extra(m, tag, reserved, reserved_count, NULL, 0);
}
#endif
