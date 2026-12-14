/* A merged code mod's start check (Ocarina of Time, 2026-12-04, user: "做 12"). build.py merge_mod_code merges a mod's
   main patches (.pchtxt / .ips) into the retail main before the rewrite and lists the ranges they changed in
   rewritten/<game>/main.mod-edits.txt: "<offset hex> <size> <patch file>" a line, "#" a comment. This runtime then writes
   its own game patches over main (game_patches_ns2.c runtime_game_patches); one that lands on a mod's bytes would undo
   or break the mod without a word. So the ranges are copied before those patches and compared after them, and a change
   stops the start naming the patch file and the address: no list of the runtime's sites has to be kept by hand, the
   bytes themselves say it. (The exclusive-acquire pass that follows changes every plain ldxr of the code, the mod's too,
   and keeps its meaning: it runs after the comparison.) Pure functions: tests/test_oot_code_mods.py compiles them. */
#ifndef MOD_EDITS_GUARD_H
#define MOD_EDITS_GUARD_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MOD_EDITS_MAX = 65536, MOD_EDIT_MAX_BYTES = 1 << 20 };

typedef struct { uint64_t off, size; char file[160]; } ModEdit;
typedef struct { ModEdit *e; unsigned n; uint8_t *before; size_t bytes; } ModEdits;

static inline void mod_edits_free(ModEdits *me) { free(me->e); free(me->before); memset(me, 0, sizeof *me); }

/* The file's text, for a module of `limit` bytes: 0, or -1 with the reason in err (a malformed line, a range outside the
   module, too many). */
static inline int mod_edits_parse(const char *text, uint64_t limit, ModEdits *me, char *err, size_t errn) {
    memset(me, 0, sizeof *me);
    unsigned line = 0;
    for (const char *p = text; *p; ) {
        const char *end = strchr(p, '\n'); size_t len = end ? (size_t)(end - p) : strlen(p);
        char buf[512]; line++;
        if (len >= sizeof buf) { snprintf(err, errn, "line %u is too long", line); mod_edits_free(me); return -1; }
        memcpy(buf, p, len); buf[len] = 0; p += len + (end != NULL);
        char *s = buf; while (*s == ' ' || *s == '\t' || *s == '\r') s++;
        if (!*s || *s == '#') continue;
        char *rest; unsigned long long off = strtoull(s, &rest, 16), size;
        if (rest == s || (*rest != ' ' && *rest != '\t')) { snprintf(err, errn, "line %u: no offset", line); mod_edits_free(me); return -1; }
        s = rest; size = strtoull(s, &rest, 10);
        if (rest == s || !size || size > MOD_EDIT_MAX_BYTES) { snprintf(err, errn, "line %u: bad size", line); mod_edits_free(me); return -1; }
        if (off >= limit || size > limit - off) { snprintf(err, errn, "line %u: main+%#llx..+%llu is outside main", line, off, size); mod_edits_free(me); return -1; }
        if (me->n >= MOD_EDITS_MAX) { snprintf(err, errn, "more than %u ranges", MOD_EDITS_MAX); mod_edits_free(me); return -1; }
        ModEdit *grown = (ModEdit *)realloc(me->e, (me->n + 1) * sizeof *grown);
        if (!grown) { snprintf(err, errn, "out of memory"); mod_edits_free(me); return -1; }
        me->e = grown; ModEdit *e = &me->e[me->n++];
        e->off = off; e->size = size;
        while (*rest == ' ' || *rest == '\t') rest++;
        snprintf(e->file, sizeof e->file, "%s", *rest ? rest : "a code patch");
        size_t n = strlen(e->file); while (n && (e->file[n - 1] == '\r' || e->file[n - 1] == ' ')) e->file[--n] = 0;
        me->bytes += size;
    }
    return 0;
}

/* Copy every range's bytes as they are now (before the game patches): 0, or -1 when memory runs out. */
static inline int mod_edits_snapshot(ModEdits *me, const uint8_t *base) {
    if (!me->n) return 0;
    me->before = (uint8_t *)malloc(me->bytes);
    if (!me->before) return -1;
    size_t at = 0;
    for (unsigned i = 0; i < me->n; i++) { memcpy(me->before + at, base + me->e[i].off, me->e[i].size); at += me->e[i].size; }
    return 0;
}

/* The first range whose bytes changed since the snapshot (its index; *where = the first changed offset), or -1. */
static inline int mod_edits_changed(const ModEdits *me, const uint8_t *base, uint64_t *where) {
    size_t at = 0;
    for (unsigned i = 0; i < me->n; i++) {
        const ModEdit *e = &me->e[i];
        for (uint64_t k = 0; k < e->size; k++)
            if (base[e->off + k] != me->before[at + k]) { *where = e->off + k; return (int)i; }
        at += e->size;
    }
    return -1;
}
#endif
