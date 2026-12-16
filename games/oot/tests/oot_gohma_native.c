/* Native arm64 test of runtime/oot_gohma_veneer.h (driven by oot_gohma_native.py). Built twice: with -DGEN it checks
   the encodings and prints both veneers' words (the script lays them into assembly between entry and body labels);
   without, it calls them. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../runtime/oot_gohma_veneer.h"

enum { STUB = 0x10000, SITE = 0x20000, PAGE = 0x40000, VT = 0x51a0, CELL = 3072 };

#ifdef GEN
static uint32_t adrp16(uint64_t at, uint64_t to) {
    uint32_t p = (uint32_t)(((int64_t)(to & ~4095ULL) - (int64_t)(at & ~4095ULL)) / 4096);
    return 0x90000010u | ((p & 3) << 29) | (((p >> 2) & 0x7ffff) << 5);
}
int main(void) {
    uint32_t mv[OOT_GOHMA_MADE_WORDS], gv[OOT_GOHMA_GONE_WORDS], mj, gj;
    const char *e = oot_gohma_made(STUB, SITE, 0xf9000008u, PAGE, CELL, mv, &mj);
    if (!e) e = oot_gohma_gone(STUB + 32, SITE + 64, 0xd503237fu, VT, PAGE, CELL, gv, &gj);
    if (e) { fprintf(stderr, "%s\n", e); return 1; }
    if (mv[1] != adrp16(STUB + 4, PAGE) || gv[1] != adrp16(STUB + 36, VT) || gv[5] != adrp16(STUB + 52, PAGE)) return 2;
    if (gv[2] != (0x91000210u | (0x1a0u << 10))) return 3;
    if (mv[5] != (0x14000000u | (((uint32_t)((SITE + 4) - (STUB + 20)) / 4) & 0x03ffffff))) return 4;
    if (gv[10] != (0x14000000u | (((uint32_t)((SITE + 68) - (STUB + 72)) / 4) & 0x03ffffff))) return 5;
    if (mj != (0x14000000u | (((uint32_t)(int32_t)(STUB - SITE) / 4) & 0x03ffffff))) return 6;
    if (gj != (0x14000000u | (((uint32_t)(int32_t)(STUB + 32 - SITE - 64) / 4) & 0x03ffffff))) return 7;
    /* refusals: other words at the sites, an unaligned cell or vtable, a branch out of range */
    if (!oot_gohma_made(STUB, SITE, 0xf9000009u, PAGE, CELL, mv, &mj)) return 8;
    if (!oot_gohma_gone(STUB, SITE, 0xd503233fu, VT, PAGE, CELL, gv, &gj)) return 9;
    if (!oot_gohma_made(STUB, SITE, 0xf9000008u, PAGE, CELL + 2, mv, &mj)) return 10;
    if (!oot_gohma_gone(STUB, SITE, 0xd503237fu, VT + 4, PAGE, CELL, gv, &gj)) return 11;
    if (!oot_gohma_made(STUB, STUB + 0x10000000, 0xf9000008u, PAGE, CELL, mv, &mj)) return 12;
    oot_gohma_made(STUB, SITE, 0xf9000008u, PAGE, CELL, mv, &mj);
    oot_gohma_gone(STUB + 32, SITE + 64, 0xd503237fu, VT, PAGE, CELL, gv, &gj);
    printf("made"); for (int i = 0; i < OOT_GOHMA_MADE_WORDS; i++) printf(" %08x", mv[i]);
    printf("\ngone"); for (int i = 0; i < OOT_GOHMA_GONE_WORDS; i++) printf(" %08x", gv[i]);
    printf("\n");
    return 0;
}
#else
extern unsigned char gohma_page[16384];
extern uint64_t gohma_vt[2], gohma_seen[8];
extern void made(uint64_t obj, uint64_t x1, uint64_t x2, uint64_t x3, uint64_t x4, uint64_t x5, uint64_t x6, uint64_t x7, uint64_t vtable);
extern uint64_t gone(uint64_t obj, uint64_t x1, uint64_t x2, uint64_t x3, uint64_t x4, uint64_t x5, uint64_t x6, uint64_t x7);
static int32_t count(void) { int32_t n; memcpy(&n, gohma_page + CELL, 4); return n; }
static void kept(uint64_t x0) { assert(gohma_seen[0] == x0); for (int r = 1; r < 8; r++) assert(gohma_seen[r] == (uint64_t)(10 + r)); }
int main(void) {
    uint64_t a[5] = {0}, other[5] = {0};
    made((uint64_t)a, 11, 12, 13, 14, 15, 16, 17, (uint64_t)gohma_vt);
    assert(a[0] == (uint64_t)gohma_vt && count() == 1); kept((uint64_t)a);   /* the factory's store still happens */
    uint64_t b[5] = {0};
    made((uint64_t)b, 11, 12, 13, 14, 15, 16, 17, (uint64_t)gohma_vt);
    assert(count() == 2);
    other[0] = (uint64_t)&gohma_vt[1];                                       /* another node: its own vtable */
    assert(gone((uint64_t)other, 11, 12, 13, 14, 15, 16, 17) == (uint64_t)other && count() == 2); kept((uint64_t)other);
    assert(gone((uint64_t)a, 11, 12, 13, 14, 15, 16, 17) == (uint64_t)a && count() == 1); kept((uint64_t)a);
    assert(gone((uint64_t)b, 11, 12, 13, 14, 15, 16, 17) == (uint64_t)b && count() == 0);
    for (int i = 0; i < 16384; i++) if (i < CELL || i >= CELL + 4) assert(!gohma_page[i]);
    puts("native ARM64 Gohma fight counter: made +1 twice, another node's destructor ignored, hers -1 to 0, arguments kept, pacibsp/retab pair intact");
    return 0;
}
#endif
