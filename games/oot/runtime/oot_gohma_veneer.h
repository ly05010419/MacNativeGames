/* The words of Gohma's fight counter (oot_gohma.h), kept free of the runtime so tests/oot_gohma_native runs them on arm64.
   Only x16 / x17 (and NZCV at the destructor's entry) change; every other register, sp and lr are as at the site.

   Made: at the factory's `str x8, [x0]` (x8 the climb action's vtable, x0 the new object) a branch to six words:
     str x8, [x0]; adrp x16, page; ldr w17, [x16, #cell]; add w17, w17, #1; str w17, [x16, #cell]; b site + 4
   (x16 / x17 are dead there: the factory's call has just clobbered them and only ldp / retab follow).
   Gone: at the shared node destructor's first word (pacibsp) a branch to eleven words:
     ldr x17, [x0]; adrp x16, vtable; add x16, x16, :lo12:vtable; cmp x17, x16; b.ne 1f;
     adrp x16, page; ldr w17, [x16, #cell]; sub w17, w17, #1; str w17, [x16, #cell];
     1: pacibsp; b site + 4
   (at a function's entry x16 / x17 and the flags are free; the destructor still finds the object's own vtable). */
#pragma once
#include <stdint.h>

enum { OOT_GOHMA_MADE_WORDS = 6, OOT_GOHMA_GONE_WORDS = 11 };
static const char *oot_gohma_branch(uint64_t from, uint64_t to, uint32_t *word) {
    const int64_t d = (int64_t)to - (int64_t)from;
    if ((d & 3) || d < -(1LL << 27) || d >= (1LL << 27)) return "branch out of range";
    *word = 0x14000000 | ((uint32_t)(d / 4) & 0x03ffffff);
    return 0;
}
static const char *oot_gohma_adrp(unsigned reg, uint64_t at, uint64_t target, uint32_t *word) {
    const int64_t pages = ((int64_t)(target & ~4095ULL) - (int64_t)(at & ~4095ULL)) / 4096;
    if (pages < -(1LL << 20) || pages >= (1LL << 20)) return "adrp out of range";
    *word = 0x90000000 | reg | (((uint32_t)pages & 3) << 29) | ((((uint32_t)pages >> 2) & 0x7ffff) << 5);
    return 0;
}
static int oot_gohma_cell_ok(uint64_t page, uint32_t cell) { return !(page & 4095) && !(cell & 3) && cell < 16384; }
/* Offsets in one image: stub (the veneer), site, page (4 KiB aligned) + cell. jump: the word that replaces the site's. */
static const char *oot_gohma_made(uint64_t stub, uint64_t site, uint32_t site_word, uint64_t page, uint32_t cell,
                                  uint32_t out[OOT_GOHMA_MADE_WORDS], uint32_t *jump) {
    if (site_word != 0xf9000008u) return "the factory site is not str x8, [x0]";
    if (!oot_gohma_cell_ok(page, cell)) return "page or cell not aligned";
    const char *e;
    out[0] = site_word;
    if ((e = oot_gohma_adrp(16, stub + 4, page, &out[1]))) return e;
    out[2] = 0xb9400000 | ((cell / 4) << 10) | (16 << 5) | 17;   /* ldr w17, [x16, #cell] */
    out[3] = 0x11000631;                                          /* add w17, w17, #1 */
    out[4] = 0xb9000000 | ((cell / 4) << 10) | (16 << 5) | 17;   /* str w17, [x16, #cell] */
    if ((e = oot_gohma_branch(stub + 20, site + 4, &out[5]))) return e;
    return oot_gohma_branch(site, stub, jump);
}
static const char *oot_gohma_gone(uint64_t stub, uint64_t site, uint32_t site_word, uint64_t vtable, uint64_t page,
                                  uint32_t cell, uint32_t out[OOT_GOHMA_GONE_WORDS], uint32_t *jump) {
    if (site_word != 0xd503237fu) return "the destructor site is not pacibsp";
    if (!oot_gohma_cell_ok(page, cell) || (vtable & 7)) return "page, cell or vtable not aligned";
    const char *e;
    out[0] = 0xf9400011;                                          /* ldr x17, [x0] */
    if ((e = oot_gohma_adrp(16, stub + 4, vtable, &out[1]))) return e;
    out[2] = 0x91000210 | ((uint32_t)(vtable & 4095) << 10);     /* add x16, x16, #lo12 */
    out[3] = 0xeb10023f;                                          /* cmp x17, x16 */
    out[4] = 0x54000001 | (5 << 5);                               /* b.ne +5 words (the pacibsp) */
    if ((e = oot_gohma_adrp(16, stub + 20, page, &out[5]))) return e;
    out[6] = 0xb9400000 | ((cell / 4) << 10) | (16 << 5) | 17;   /* ldr w17, [x16, #cell] */
    out[7] = 0x51000631;                                          /* sub w17, w17, #1 */
    out[8] = 0xb9000000 | ((cell / 4) << 10) | (16 << 5) | 17;   /* str w17, [x16, #cell] */
    out[9] = site_word;                                           /* pacibsp, as at the site */
    if ((e = oot_gohma_branch(stub + 40, site + 4, &out[10]))) return e;
    return oot_gohma_branch(site, stub, jump);
}
