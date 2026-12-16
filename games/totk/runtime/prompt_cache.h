/* The scalable-font cache adapter of Tears of the Kingdom 1.4.3 and its Nintendo Switch 2 Edition (the same code built
   again; prompt_cache_v143.h and tk2_patches.h give the addresses).
   The guarded flush calls publish glyph rectangles after rasterization. The
   renderer replaces only those rectangles in its own texture copy; it never
   writes into the game's font cache or changes text metrics.

   Layout from the flush (1.4.3 main+0xcd8810, the Edition's main+0xcd9e80: the same offsets, as often, in each):
   cache+0x28/0x2c are atlas dimensions; +0x1880 counts 24-byte row lists starting at +0x80. Their nodes are
   glyph+0x10; glyph+0x30 is the code point, +0x40/42 the atlas coordinates,
   and +0x44/46 the bitmap extent. The atlas uses bottom-origin coordinates; +0x1e98 is its memory pool (mapped through
   the game's own nvnMemoryPoolMap veneer, the one the flush calls) and +0x1ea0 the offset in it.
   These offsets must be re-verified before enabling another game version. */
#pragma once
#include "runtime.h"
#include "prompt_bindings.h"
#include "../third_party/d2r_gfx/gfx/nvn/totk_prompt_icons.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Where a version keeps the flush: its two calls (bl), the flush itself and the pool-map veneer the flush calls. */
typedef struct { const char *name; size_t calls[2], original, map; } PromptCacheSites;

#if !TARGET_OS_IPHONE
static void (*prompt_cache_original)(void *);
static void *(*prompt_cache_map)(void *);
static uint64_t prompt_cache_u64(const void *p, size_t off) {
    uint64_t v; memcpy(&v, (const char *)p + off, sizeof v); return v;
}
static uint32_t prompt_cache_u32(const void *p, size_t off) {
    uint32_t v; memcpy(&v, (const char *)p + off, sizeof v); return v;
}
static uint16_t prompt_cache_u16(const void *p, size_t off) {
    uint16_t v; memcpy(&v, (const char *)p + off, sizeof v); return v;
}
static int prompt_cache_region_compare(const void *left, const void *right) {
    const TotkPromptRegion *a = left, *b = right;
    if (a->y != b->y) return a->y < b->y ? -1 : 1;
    if (a->x != b->x) return a->x < b->x ? -1 : 1;
    if (a->codepoint != b->codepoint) return a->codepoint < b->codepoint ? -1 : 1;
    return 0;
}
static void prompt_cache_update(void *cache) {
    prompt_cache_original(cache);
    unsigned width = prompt_cache_u32(cache, 0x28), height = prompt_cache_u32(cache, 0x2c);
    unsigned rows = prompt_cache_u32(cache, 0x1880), count = 0;
    if (!width || !height || width > 8192 || height > 16384 || rows > 256) return;
    TotkPromptRegion regions[512];
    PromptBindings b = {.device = PROMPT_KEYBOARD};
    for (unsigned row = 0; row < rows; row++) {
        uintptr_t head = (uintptr_t)cache + 0x80 + row * 24;
        uintptr_t node = prompt_cache_u64((void *)head, 8);
        unsigned visited = 0;
        while (node != head && node && visited++ < 4096) {
            const void *glyph = (void *)(node - 0x10);
            unsigned cp = prompt_cache_u32(glyph, 0x30);
            PromptIcon icon;
            if (count < 512 && prompt_resolve(&b, cp, &icon)) {
                unsigned x = prompt_cache_u16(glyph, 0x40) + 1, y = prompt_cache_u16(glyph, 0x42);
                unsigned w = prompt_cache_u16(glyph, 0x44), h = prompt_cache_u16(glyph, 0x46);
                if (w && h && w <= width && h <= height && x <= width - w && y <= height - h)
                    regions[count++] = (TotkPromptRegion){cp, x, height - y - h, w, h};
            }
            node = prompt_cache_u64((void *)node, 8);
        }
    }
    const uint8_t *memory = prompt_cache_map((void *)prompt_cache_u64(cache, 0x1e98));
    if (!memory) return;
    memory += prompt_cache_u64(cache, 0x1ea0);
    /* Row lists are ordered by use. Their ordering must not invalidate GPU
       bindings when the same cached glyphs are merely drawn in another order. */
    qsort(regions, count, sizeof *regions, prompt_cache_region_compare);
    totk_prompt_set_atlas(memory, width, height, width, regions, count);
}
/* Checks both calls, then writes the 16-byte veneer at `stub` (8-byte aligned, empty, its end at most `limit`) and points
   the calls at it. TOTK_PROMPT_ICONS=0 leaves the game alone. */
static void prompt_cache_hook(Module *m, const PromptCacheSites *s, size_t stub, size_t limit) {
    const char *enabled = getenv("TOTK_PROMPT_ICONS");
    if ((enabled && !strcmp(enabled, "0")) || getenv("TOTK_EXPORT_IOS")) return;
    if (stub % 8 || stub + 16 > limit) runtime_fail("prompt cache: no veneer space");
    for (unsigned i = 0; i < 2; i++) {
        uint32_t expected = 0x94000000u | ((uint32_t)((int64_t)s->original - s->calls[i]) / 4 & 0x03ffffff);
        if (prompt_cache_u32(m->base, s->calls[i]) != expected) {
            fprintf(stderr, "[totk-input] prompt cache: unexpected %s flush call at main+%#zx\n", s->name, s->calls[i]);
            runtime_fail("prompt cache: unexpected flush call");
        }
    }
    for (unsigned i = 0; i < 16; i++)
        if (m->base[stub + i]) runtime_fail("prompt cache: veneer space occupied");
    prompt_cache_original = (void (*)(void *))(m->base + s->original);
    prompt_cache_map = (void *(*)(void *))(m->base + s->map);
    uint32_t code[4] = {0x58000050, 0xd61f0200, 0, 0};   /* ldr x16, #8; br x16; the hook's address */
    void *hook = runtime_hle_wrap_named(prompt_cache_update, "prompt cache update");
    memcpy(code + 2, &hook, sizeof hook); memcpy(m->base + stub, code, sizeof code);
    for (unsigned i = 0; i < 2; i++) {
        uint32_t branch = 0x94000000u | ((uint32_t)((int64_t)stub - s->calls[i]) / 4 & 0x03ffffff);
        memcpy(m->base + s->calls[i], &branch, sizeof branch);
    }
    fprintf(stderr, "[totk-input] live prompt cache hook enabled (%s)\n", s->name);
}
#endif
