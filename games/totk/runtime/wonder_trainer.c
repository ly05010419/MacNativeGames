/* Super Mario Bros. Wonder NS2 (v327680): runs a TalNX2 trainer file (a text list of code changes) the player put at
   user-data/cheats/<build>.tnx. The file is the player's own; the app carries none.

   patch=OFF|signature|D;old bytes;new bytes         bytes of main replaced
   cave=OFF|signature|D;old word;code;fixups;slot    the word at OFF becomes a branch to a copy of code placed near main
     fixups, "index:kind:target" (hex): kind 0 branch to main+target, 1 the replaced word, 2 branch back to OFF+4
     slot, "index:n": the word that holds the value the player chose
   value=name;s32|f32;default;min;max

   Nothing is written unless the word in memory is the one the file expects. Every change is put back when switched off.
   once= lines (a write through a pointer chain that makes the game show a new number at once) are not run: a number set
   by a cheat shows the next time the game changes it. */
#ifdef GAME_WONDER2
#include <copyfile.h>
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "wonder_trainer.h"
#include "wonder_trainer_builtin.h"

#define TRAINER_FILE "user-data/cheats/EC47E6F8846D2A7B.tnx"
enum { MAX_CHEATS = 64, MAX_SITES = 64, MAX_WORDS = 56, SLOT = 256, BLOCK = MAX_SITES * SLOT };

typedef struct {
    int cheat, cave, words, value_at, nfix, installed;
    uint32_t off, orig, code[MAX_WORDS];
    struct { int at, kind; uint32_t target; } fix[8];
} site_t;

static wonder_cheat_t cheats[MAX_CHEATS];
static site_t sites[MAX_SITES];
static int ncheats, nsites, loaded;
static uint8_t *block, *block_rw;

static int hex_bytes(const char *s, uint8_t *out, int cap) {
    int n = 0;
    for (; s[0] && s[1] && n < cap; s += 2) { unsigned b; if (sscanf(s, "%2x", &b) != 1) return -1; out[n++] = (uint8_t)b; }
    return *s ? -1 : n;
}

/* One patch= or cave= line into sites; 0: not understood, the cheat is refused. */
static int parse_site(char *text, int cave) {
    if (nsites == MAX_SITES) return 0;
    site_t *s = &sites[nsites];
    memset(s, 0, sizeof *s);
    s->cheat = ncheats - 1; s->cave = cave; s->value_at = -1;
    char *sig = strchr(text, '|'), *rest = sig ? strchr(sig + 1, '|') : NULL;
    if (!rest) return 0;
    s->off = (uint32_t)strtoul(text, NULL, 16);
    char *p = rest + 1, *f[5] = {0};
    for (int i = 0; i < 5 && p; i++) f[i] = strsep(&p, ";");
    if (!f[1] || !f[2]) return 0;
    if (!cave) {
        uint8_t a[4], b[4];
        if (hex_bytes(f[1], a, 4) != 4 || hex_bytes(f[2], b, 4) != 4) return 0;
        memcpy(&s->orig, a, 4); memcpy(&s->code[0], b, 4); s->words = 1;
    } else {
        uint8_t raw[MAX_WORDS * 4];
        int n = hex_bytes(f[2], raw, sizeof raw);
        if (n <= 0 || n % 4) return 0;
        s->orig = (uint32_t)strtoul(f[1], NULL, 16);   /* written as the instruction word */
        s->words = n / 4; memcpy(s->code, raw, (size_t)n);
        for (char *list = f[3]; list && *list;) {
            char *one = strsep(&list, ",");
            unsigned at, kind, target;
            if (sscanf(one, "%x:%x:%x", &at, &kind, &target) != 3 || at >= (unsigned)s->words || kind > 2 || s->nfix == 8) return 0;
            s->fix[s->nfix].at = (int)at; s->fix[s->nfix].kind = (int)kind; s->fix[s->nfix].target = target; s->nfix++;
        }
        if (f[4] && *f[4]) { unsigned at, which; if (sscanf(f[4], "%x:%x", &at, &which) != 2 || at >= (unsigned)s->words) return 0; s->value_at = (int)at; }
    }
    nsites++;
    return 1;
}

int wonder_trainer_load(void) {
    if (loaded) return ncheats;
    loaded = 1;
    FILE *f = fopen(TRAINER_FILE, "r");   /* the player's own file, else the built-in table */
    if (!f) f = fmemopen((void *)wonder_trainer_builtin, sizeof wonder_trainer_builtin - 1, "r");
    if (!f) return 0;
    static char line[2048];
    wonder_cheat_t *c = NULL;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strcmp(line, "[cheat]")) {
            if (ncheats == MAX_CHEATS) break;
            c = &cheats[ncheats++];
            continue;
        }
        if (!c) continue;
        if (!strncmp(line, "name=", 5)) snprintf(c->name, sizeof c->name, "%s", line + 5);
        else if (!strncmp(line, "group=", 6)) snprintf(c->group, sizeof c->group, "%s", line + 6);
        else if (!strncmp(line, "note=", 5)) snprintf(c->note, sizeof c->note, "%s", line + 5);
        else if (!strncmp(line, "value=", 6)) {
            char *p = line + 6, *f2[5] = {0};
            for (int i = 0; i < 5 && p; i++) f2[i] = strsep(&p, ";");
            if (!f2[4]) { c->refused = 1; continue; }
            c->has_value = 1; c->is_float = !strcmp(f2[1], "f32");
            c->value = atof(f2[2]); c->min = atof(f2[3]); c->max = atof(f2[4]);
        } else if (!strncmp(line, "patch=", 6)) { if (!parse_site(line + 6, 0)) c->refused = 1; }
        else if (!strncmp(line, "cave=", 5)) { if (!parse_site(line + 5, 1)) c->refused = 1; }
    }
    fclose(f);
    fprintf(stderr, "[trainer] %d cheats, %d places read from %s\n", ncheats, nsites, access(TRAINER_FILE, R_OK) ? "the built-in table" : TRAINER_FILE);
    return ncheats;
}

const wonder_cheat_t *wonder_trainer_cheat(int i) { return i >= 0 && i < ncheats ? &cheats[i] : NULL; }

/* A writable second view of the pages holding [p, p+n): the first view stays executable. */
static uint8_t *writable(const uint8_t *p, size_t n) {
    mach_vm_address_t page = (uintptr_t)p & ~(uintptr_t)(getpagesize() - 1), at = 0;
    mach_vm_size_t size = (uintptr_t)p + n - page;
    vm_prot_t cur, max;
    if (mach_vm_remap(mach_task_self(), &at, size, 0, VM_FLAGS_ANYWHERE, mach_task_self(), page, FALSE, &cur, &max, VM_INHERIT_NONE)) return NULL;
    if (mach_vm_protect(mach_task_self(), at, size, FALSE, VM_PROT_READ | VM_PROT_WRITE)) { mach_vm_deallocate(mach_task_self(), at, size); return NULL; }
    return (uint8_t *)(uintptr_t)(at + ((uintptr_t)p - page));
}

static int put_word(uint8_t *at, uint32_t word) {
    uint8_t *rw = writable(at, 4);
    if (!rw) return 0;
    __atomic_store_n((uint32_t *)rw, word, __ATOMIC_SEQ_CST);
    sys_icache_invalidate(at, 4);
    mach_vm_deallocate(mach_task_self(), (uintptr_t)rw & ~(uintptr_t)(getpagesize() - 1), 4);
    return 1;
}

/* B / BL at pc to target (within 128 MB); 0: too far. */
static int aim(uint32_t *word, uint64_t pc, uint64_t target) {
    int64_t d = (int64_t)(target - pc) / 4;
    if ((*word & 0x7c000000) != 0x14000000 || d < -(1 << 25) || d >= (1 << 25)) return 0;
    *word = (*word & 0xfc000000) | ((uint32_t)d & 0x03ffffff);
    return 1;
}

/* Instructions that mean something else at another address cannot be moved into a cave as they are. */
static int pc_relative(uint32_t w) {
    return (w & 0x1f000000) == 0x10000000 || (w & 0x7c000000) == 0x14000000 || (w & 0xff000010) == 0x54000000 ||
           (w & 0x7c000000) == 0x34000000 || (w & 0x3b000000) == 0x18000000;
}

/* The caves go in the page the loader keeps after main's image (loader.c map_module: main's size is its image plus one
   writable page, which nothing uses for this game): always within a branch's 128 MB, where the memory around the module
   is taken. */
static int make_block(const uint8_t *main_base, size_t size) {
    _Static_assert(MAX_SITES * SLOT <= 0x4000, "the caves fit the page");
    if (block) return block_rw != NULL;
    uint8_t *page = (uint8_t *)main_base + size - 0x4000;
    for (int i = 0; i < 0x4000; i++) if (page[i]) return 0;   /* something else is there */
    block_rw = writable(page, BLOCK);
    if (!block_rw || mach_vm_protect(mach_task_self(), (uintptr_t)page, 0x4000, FALSE, VM_PROT_READ | VM_PROT_EXECUTE)) { block_rw = NULL; return 0; }
    block = page;
    return 1;
}

static void set_slot(int k) {
    const site_t *s = &sites[k];
    const wonder_cheat_t *c = &cheats[s->cheat];
    if (s->value_at < 0 || !block_rw || !s->installed) return;
    uint32_t bits;
    if (c->is_float) { float v = (float)c->value; memcpy(&bits, &v, 4); } else bits = (uint32_t)(int32_t)c->value;
    __atomic_store_n((uint32_t *)(block_rw + k * SLOT) + s->value_at, bits, __ATOMIC_SEQ_CST);
}

/* The cave's code for site k, ready to run; 0: it cannot be built. */
static int build_cave(int k, uint8_t *main_base) {
    site_t *s = &sites[k];
    uint32_t code[MAX_WORDS];
    uint64_t here = (uintptr_t)(block + k * SLOT);
    memcpy(code, s->code, (size_t)s->words * 4);
    for (int i = 0; i < s->nfix; i++) {
        int at = s->fix[i].at;
        if (s->fix[i].kind == 1) { if (pc_relative(s->orig)) return 0; code[at] = s->orig; continue; }
        uint64_t to = (uintptr_t)main_base + (s->fix[i].kind == 0 ? s->fix[i].target : s->off + 4 + s->fix[i].target);
        if (!aim(&code[at], here + 4u * at, to)) return 0;
    }
    memcpy(block_rw + k * SLOT, code, (size_t)s->words * 4);
    sys_icache_invalidate(block + k * SLOT, (size_t)s->words * 4);
    return 1;
}

/* The save as it was before the first cheat of any run. */
static void keep_save(void) {
    struct stat st;
    if (!stat("user-data/save-before-cheats", &st) || stat("user-data/save", &st)) return;
    if (copyfile("user-data/save", "user-data/save-before-cheats", NULL, COPYFILE_ALL | COPYFILE_RECURSIVE))
        fprintf(stderr, "[trainer] the save could not be copied to user-data/save-before-cheats\n");
}

const char *wonder_trainer_set(int i, int on, uint8_t *main_base, size_t size) {
    if (i < 0 || i >= ncheats || !main_base) return "not available";
    wonder_cheat_t *c = &cheats[i];
    if (c->refused) return "this cheat is not understood";
    if (on == c->on) return NULL;
    if (on) {
        /* every place is checked before any is changed; two cheats may not take one place */
        for (int k = 0; k < nsites; k++) {
            if (sites[k].cheat != i) continue;
            uint32_t now;
            if (sites[k].off + 4 > size) return "outside the game's code";
            memcpy(&now, main_base + sites[k].off, 4);
            if (now != sites[k].orig) return "the game's code there is not what the file expects (another cheat?)";
        }
        keep_save();
        if (!make_block(main_base, size)) return "no memory near the game's code";
        for (int k = 0; k < nsites; k++) {
            if (sites[k].cheat != i) continue;
            if (sites[k].cave && !build_cave(k, main_base)) return "its code cannot be placed";
        }
    }
    for (int k = 0; k < nsites; k++) {
        site_t *s = &sites[k];
        if (s->cheat != i) continue;
        uint32_t word = s->orig;
        if (on) {
            if (s->cave) {
                s->installed = 1; set_slot(k);
                word = 0x14000000;
                if (!aim(&word, (uintptr_t)(main_base + s->off), (uintptr_t)(block + k * SLOT))) return "its code is too far";
            } else word = s->code[0];
        }
        if (!put_word(main_base + s->off, word)) return "the game's code cannot be written";
        s->installed = on;
    }
    c->on = on;
    fprintf(stderr, "[trainer] %s %s\n", c->name, on ? "on" : "off");
    return NULL;
}

void wonder_trainer_value(int i, double value) {
    if (i < 0 || i >= ncheats) return;
    wonder_cheat_t *c = &cheats[i];
    c->value = value < c->min ? c->min : value > c->max ? c->max : value;
    for (int k = 0; k < nsites; k++) if (sites[k].cheat == i) set_slot(k);
}
#endif
