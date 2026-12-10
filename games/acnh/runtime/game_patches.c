#include "game_patches.h"
#define ASPECT_CHANGED_HOOK   /* runtime_aspect_changed below: cameras here take their ratio only when made */
#include "aspect_patch.h"   /* shared/runtime: the picture in the screen's shape, as the Zelda ports' */
#include "game_version.h"
#include "world_survey.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <TargetConditionals.h>
#include <unistd.h>

/* ACNH 1.2.1 game-code hooks: one thread per context in main+0x1be5b30 (acnh_ctx_lock.c; ACNH_CTX_LOCK=0 leaves it out),
   diagnostics-only draw hook (acnh_draw_hook.c, ACNH_DRAWHOOK=1), and LocationAdjuster NULL guards (acnh_ui_patch.c). */
void acnh_ctx_lock_install(Module *m);
void acnh_draw_hook_install(Module *m);
void acnh_ui_patch_install(Module *m);
/* The screen's shape (user 2026-11-20: "动森 全屏支持 iphone 不要黑边 真正全屏"; shared/runtime/aspect_patch.h, as Tears of the
   Kingdom's): the three places 3.0.3's sead::PerspectiveProjection takes its aspect ratio, the viewport's width over its
   height into +0xb0 (the projection made, main+0x3db3654; its fovy set, main+0x3db3830; the field camera's own, main+0x1513cc0,
   which NXNative's notes on this game call the views that follow the field camera), each the fdiv that leaves the ratio
   in s0. While a ratio sits on the data page after main the stub puts it instead: the camera sees the wider view (more
   at the sides, shapes in proportion), the 16:9 canvas holds it squeezed across and the present widens it over the
   screen (nvn_mtl.m present_stretch), the HUD squeezed back (uw_ui_squeeze). iPhone / iPad: always the screen's shape
   (TOTK_ASPECT=0 for 16:9); Mac: TOTK_ASPECT. The stubs sit in main's text padding (from text_end, 3 x 32 bytes); the
   iOS export runs this on the Mac, so the embedded text carries them. */
#if ACNH_VERSION_RAW == 2228224
static uint8_t *acnh_main;   /* main's base, for runtime_aspect_changed */
static void acnh_aspect_install(Module *m) {
    static const uint64_t sites[] = {0x1513cc0, 0x3db3654, 0x3db3830};
    uint64_t data_off = (m->file_size + 0x3fff) & ~0x3fffULL;   /* main's extra page (loader.c map_module) */
    aspect_install(m, "3.0.3", sites, sizeof sites / sizeof *sites, 0, (m->text_end + 15) & ~15ULL, 0, data_off);
    acnh_main = m->base;
}

/* The field's bands follow the ratio (user 2026-12-10: "做 改游戏自己的地面绘制范围"; at 3440x474 the ground and
   trees at the sides were missing, the houses drawn; then "地面加载正常了 但是 物品 还是 没有加载"). Every frame the
   game sets two tile ranges the field unit drawer walks, both sized for the 16:9 view, while the field's view volume
   already has the window's ratio (run ud6: side planes (-0.578, 0, 0.816), tan 1.411 = 7.257 x tan 11 deg):
     ground: main+0x11fdecc, x from (player x - 142.5) / 10 to that + 28.5 (14.25 tiles each side; run ud6: x 73..101),
             stored by main+0x11fe014 (stp w8, w10, [x19, #0xe0]; w8 the least x, w9 the most, stored next), walked by
             main+0x11fcb0c;
     items:  main+0x14686bc, x from (camera x - 87.5) / 10 to that + 17.5 (8.75 tiles each side; run it1: x 78..96),
             stored by main+0x14688a4 (str w10, [x19, #0x1a38], the most x; w13, the least, stored next), walked by
             main+0x11fc610 from the drawer's +0x1a28..+0x1a3c.
   Each store branches to a stub that first widens x by the tiles on the data page, which runtime_aspect_changed sets to
   the band's half width x (ratio / (16/9) - 1), the band at most 4.5 times as wide: the drawer's items (one per unit
   drawn, capacity 10000 at drawer+0x510) were 1,094 to 1,755 a frame at 16:9. The stubs use only loads, stores, add and
   sub, so the flags the game's next csel reads stay. The view volume still culls what is out of sight.
   A third limit is the model area (user 2026-12-10: "人物走动的时候 游戏物品才渲染"): the things the model renderer
   draws, not the drawer, stayed at x 735..985 at 16:9 and 3440x474 alike (runs pd3, pd4, fl1; vertex shaders
   281adecf98d2cbf9, b5574d00cea61756 and 8 more), and came in only as the player walked toward them. The game puts
   them into its model table (up to 1000, main+0x10c74a0) tile by tile (5 units) inside tile trapezoids it sets every
   frame (main+0x10d7454: tiles x27+0x130..+0x204; run ar2 at 3440x474: x 142..207, z 126..214). main+0x1125ddc, called
   only there, makes each from the player's position minus / plus the left and right reaches, two of the game's own
   parameters summed into s8 and s9; s3 = position - s8 at main+0x1125fec or main+0x112614c (one per branch). Each of
   those two instructions branches to a stub that first multiplies s8 and s9 by the same factor as the bands
   (ACNH_REACH_SLOT, float bits). Asking the game for its full pass (bit 0 of the halfword at main+0x4fdfb34) did not
   widen them (run fl1): the reach, not a missed refresh, is the limit. With the reach widened the things came in only
   once the player walked (run vf1: standing x 735..985, after walking 385..1145): the game redoes the trapezoids and
   the table when the player moves, or when that bit is set (main+0x10d982c reads it, main+0x10d9a3c clears it; the
   game sets it itself at main+0x10d3098, 0x10d640c, 0x10d7c28, 0x10d7d24). Setting it with the reach widened brought
   them in standing (run fl2: x 355..1145, 192 draws of 281adecf98d2cbf9 against 120), so a new factor sets it too.
   The game's own writers of that halfword read, change and store it, so a request can be lost if one runs at the same
   instant; then the things come in on the next step, as before. */
#define ACNH_BAND_SLOT 0x90           /* two int32 on the data page (aspect_math.h uses 56..80, the resolution table 0x100) */
#define ACNH_BAND_MAX 4.5             /* the widest band, in times the game's */
#define ACNH_REACH_SLOT 0x98          /* float bits on the data page, after the bands' two int32: the model area's factor */
#define ACNH_REACH_FSUB 0x1e283803u   /* fsub s3, s0, s8 */
static const struct { uint64_t site; unsigned scratch; } acnh_reach[] = {
    {0x1125fec, 5},   /* s5: next written by fcvtzs s5, s3 at +0x1126000 before any read */
    {0x112614c, 4},   /* s4: next written by fcvtzs s4, s3 at +0x1126160 before any read */
};
#define ACNH_REACHES (sizeof acnh_reach / sizeof *acnh_reach)
static _Atomic(uint32_t) *acnh_reach_slot;
#define ACNH_REFRESH_FLAGS 0x4fdfb34  /* main: the field's halfword of requests; bit 0 = put every tile in again */
static const struct {
    const char *name; uint64_t site; uint32_t store; double half; unsigned lo, hi;   /* the registers of the least and most x */
} acnh_bands[] = {
    {"ground", 0x11fe014, 0x291c2a68u /* stp w8, w10, [x19, #0xe0] */, 14.25, 8, 9},
    {"items", 0x14688a4, 0xb91a3a6au /* str w10, [x19, #0x1a38] */, 8.75, 13, 10},
};
#define ACNH_BANDS (sizeof acnh_bands / sizeof *acnh_bands)
static _Atomic(int32_t) *acnh_band_slot;   /* one per band */
static void acnh_band_install(Module *m) {
    uint64_t data_off = (m->file_size + 0x3fff) & ~0x3fffULL, stubs = (m->text_end + 15) & ~15ULL;
    uint64_t at = stubs + 3 * ASPECT_STUB + 3 * 48, page_end = (m->text_end + 0x3fff) & ~0x3fffULL;   /* after the aspect and trace stubs */
    uint64_t reach_at = at + 32 * ACNH_BANDS;   /* the model area's stubs, 32 bytes each */
    if (reach_at + 32 * ACNH_REACHES > page_end || data_off + ACNH_REACH_SLOT + 4 > m->size) { fprintf(stderr, "[acnh] field bands: no room, the game's 16:9 bands\n"); return; }
    for (unsigned b = 0; b < ACNH_BANDS; b++) {
        uint64_t site = acnh_bands[b].site, t = at + 32 * b;
        uint32_t got; memcpy(&got, m->base + site, 4);
#if TARGET_OS_IPHONE
        if (got != aspect_b(site, t)) { fprintf(stderr, "[acnh] field bands: +%#llx is not the export's branch (%08x), the game's bands\n", (unsigned long long)site, got); return; }
#else
        if (got != acnh_bands[b].store) { fprintf(stderr, "[acnh] field bands: +%#llx is %08x, not %08x; the game's bands\n", (unsigned long long)site, got, acnh_bands[b].store); return; }
        for (unsigned i = 0; i < 32; i++) if (m->base[t + i]) { fprintf(stderr, "[acnh] field bands: text padding in use\n"); return; }
#endif
    }
    for (unsigned r = 0; r < ACNH_REACHES; r++) {
        uint64_t site = acnh_reach[r].site, t = reach_at + 32 * r;
        uint32_t got; memcpy(&got, m->base + site, 4);
#if TARGET_OS_IPHONE
        if (got != aspect_b(site, t)) { fprintf(stderr, "[acnh] field bands: +%#llx is not the export's branch (%08x), the game's bands\n", (unsigned long long)site, got); return; }
#else
        if (got != ACNH_REACH_FSUB) { fprintf(stderr, "[acnh] field bands: +%#llx is %08x, not %08x; the game's bands\n", (unsigned long long)site, got, ACNH_REACH_FSUB); return; }
        for (unsigned i = 0; i < 32; i++) if (m->base[t + i]) { fprintf(stderr, "[acnh] field bands: text padding in use\n"); return; }
#endif
    }
    acnh_reach_slot = (_Atomic(uint32_t) *)(void *)(m->base + data_off + ACNH_REACH_SLOT);
    atomic_store(acnh_reach_slot, aspect_float_bits(1.0f));   /* the game's own until a ratio comes */
#if !TARGET_OS_IPHONE
    for (unsigned r = 0; r < ACNH_REACHES; r++) {
        uint64_t site = acnh_reach[r].site, t = reach_at + 32 * r;
        unsigned v = acnh_reach[r].scratch;
        uint32_t code[8] = {
            0xf81f0ff0,                                                    /* str x16, [sp, #-16]! */
            aspect_adrp(16, t + 4, data_off),                              /* adrp x16, <data page> */
            0xbd400000u | (ACNH_REACH_SLOT / 4) << 10 | 16 << 5 | v,       /* ldr s<v>, [x16, #slot]: the factor */
            0xf84107f0,                                                    /* ldr x16, [sp], #16 */
            0x1e200800u | v << 16 | 8 << 5 | 8,                            /* fmul s8, s8, s<v>: the left reach */
            0x1e200800u | v << 16 | 9 << 5 | 9,                            /* fmul s9, s9, s<v>: the right reach */
            ACNH_REACH_FSUB,                                               /* the game's fsub s3, s0, s8 */
            aspect_b(t + 28, site + 4)};                                   /* b <after it> */
        uint32_t jump = aspect_b(site, t);
        if (!code[1] || !code[7] || !jump) { fprintf(stderr, "[acnh] field bands: out of range\n"); return; }
        memcpy(m->base + t, code, sizeof code);
        memcpy(m->base + site, &jump, 4);
    }
    for (unsigned b = 0; b < ACNH_BANDS; b++) {
        uint64_t site = acnh_bands[b].site, t = at + 32 * b, slot = ACNH_BAND_SLOT + 4 * b;
        unsigned lo = acnh_bands[b].lo, hi = acnh_bands[b].hi;
        uint32_t code[8] = {
            0xf81f0fec,                                                    /* str x12, [sp, #-16]!: kept (the items site reads w12 next) */
            aspect_adrp(12, t + 4, data_off),                              /* adrp x12, <data page> */
            0xb9400000u | (uint32_t)(slot / 4) << 10 | 12 << 5 | 12,       /* ldr w12, [x12, #slot] */
            0x4b0c0000u | lo << 5 | lo,                                    /* sub w<lo>, w<lo>, w12: the least x */
            0x0b0c0000u | hi << 5 | hi,                                    /* add w<hi>, w<hi>, w12: the most x */
            0xf84107ec,                                                    /* ldr x12, [sp], #16 */
            acnh_bands[b].store,                                           /* the game's store */
            aspect_b(t + 28, site + 4)};                                   /* b <after it> */
        uint32_t jump = aspect_b(site, t);
        if (!code[1] || !code[7] || !jump) { fprintf(stderr, "[acnh] field bands: out of range\n"); return; }
        memcpy(m->base + t, code, sizeof code);
        memcpy(m->base + site, &jump, 4);
    }
#endif
    acnh_band_slot = (_Atomic(int32_t) *)(void *)(m->base + data_off + ACNH_BAND_SLOT);
    fprintf(stderr, "[acnh] field bands (ground, items, model area): follow the picture's ratio (stubs +%#llx)\n", (unsigned long long)at);
}
static void acnh_band_set(float a) {
    if (!acnh_band_slot) return;
    double f = a > 0 ? a / (16.0 / 9.0) : 1;
    if (f > ACNH_BAND_MAX) f = ACNH_BAND_MAX;
    for (unsigned b = 0; b < ACNH_BANDS; b++) {
        int32_t extra = f > 1 ? (int32_t)ceil(acnh_bands[b].half * (f - 1)) : 0;
        if (atomic_exchange(&acnh_band_slot[b], extra) != extra)
            fprintf(stderr, "[acnh] field band %s: %d more tiles each side (ratio %.4f)\n", acnh_bands[b].name, extra, a);
    }
    float reach = (float)(f > 1 ? f : 1);
    if (acnh_reach_slot && atomic_exchange(acnh_reach_slot, aspect_float_bits(reach)) != aspect_float_bits(reach)) {
        if (acnh_main) atomic_fetch_or((_Atomic(uint16_t) *)(void *)(acnh_main + ACNH_REFRESH_FLAGS), 1);   /* the game's own full pass */
        fprintf(stderr, "[acnh] model area: the left and right reach x %.3f (ratio %.4f), the game asked to put every tile in again\n", reach, a);
    }
}

/* The live cameras follow the ratio (2026-12-09: with 自适应 on, the window 4.88:1, the 3D stayed 16:9 and the picture
   was stretched). The three sites run only when a scene makes its views (ACNH_ASPECT_TRACE: 5 at start, 1 + 2 + 3 when
   a scene loads, none while playing or when the window changes; the operation mode message remakes the title's views
   but not the island's), so a ratio picked later never reached a camera already made. The views are the game's own
   list: agl's layer renderer (the global at main+0x4abdb78, which every site reads: main+0x1513a74, +0x1513bfc), its
   layer count at +0x20 and layers at +0x28; a layer holds its viewport (+0x30..+0x3c) and its projection (+0x80). On a
   change each layer's perspective projection (vtable [main+0x4abd858] + 0x10, as main+0x3db3600 makes it) gets the
   ratio at +0xb0, or its own viewport's width / height for the game's own 16:9, and its dirty flag (+0x8) set, so the
   game builds the matrix again before its next use (main+0x37e5654). */
void runtime_aspect_changed(float a) {
    acnh_band_set(a);
    if (!acnh_main) return;
    uint64_t global, renderer, layers, vt;
    memcpy(&global, acnh_main + 0x4abdb78, 8); memcpy(&vt, acnh_main + 0x4abd858, 8);
    if (!global || !vt) return;
    memcpy(&renderer, (void *)(uintptr_t)global, 8);
    if (!renderer) return;
    uint32_t n; memcpy(&n, (void *)(uintptr_t)(renderer + 0x20), 4); memcpy(&layers, (void *)(uintptr_t)(renderer + 0x28), 8);
    if (!layers || n > 64) { fprintf(stderr, "[acnh] aspect to the cameras: %u layers, not read\n", n); return; }
    unsigned done = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint64_t layer, proj, pvt; memcpy(&layer, (void *)(uintptr_t)(layers + 8ull * i), 8);
        if (!layer) continue;
        memcpy(&proj, (void *)(uintptr_t)(layer + 0x80), 8);
        if (!proj) continue;
        memcpy(&pvt, (void *)(uintptr_t)proj, 8);
        if (pvt != vt + 0x10) continue;
        float r[4]; memcpy(r, (void *)(uintptr_t)(layer + 0x30), sizeof r);
        float want = a > 0 ? a : (r[3] - r[1] > 0 ? (r[2] - r[0]) / (r[3] - r[1]) : 0);
        if (!(want > 0)) continue;
        _Atomic(uint32_t) *aspect = (_Atomic(uint32_t) *)(uintptr_t)(proj + 0xb0);
        _Atomic(uint8_t) *dirty = (_Atomic(uint8_t) *)(uintptr_t)(proj + 0x8);
        atomic_store_explicit(aspect, aspect_float_bits(want), memory_order_relaxed);
        atomic_store_explicit(dirty, 1, memory_order_release);
        done++;
    }
    static unsigned last_n = ~0u, last_done = ~0u;
    if (n != last_n || done != last_done) fprintf(stderr, "[acnh] aspect %.4f to the cameras: %u of %u layers' perspective projections\n", a, done, n);
    last_n = n; last_done = done;
}

/* Diagnostic, off unless ACNH_ASPECT_TRACE=1 (2026-12-09: with 自适应 on the title's 3D kept 16:9 while the window was
   4.88:1, so the picture was stretched): each aspect site first goes through a counter that adds 1 and keeps the
   projection the site writes (data page +0x200 + 16 i: count, projection), then on to its stub. A thread logs, once a
   second, each site's count and its last projection's aspect (+0xb0) and dirty flag (+0x8), to find out when the game
   hands a projection its ratio. */
#define ACNH_TRACE_SLOT 0x200
static uint8_t *acnh_trace_page;
static void *acnh_aspect_trace_loop(void *arg) {
    (void)arg;
    uint64_t last[3] = {0};
    for (unsigned tick = 0;; tick++) {
        sleep(1);
        char line[400]; int n = snprintf(line, sizeof line, "[acnh] aspect trace: ratio slot %.4f;", runtime_aspect_now());
        int changed = 0;
        for (int i = 0; i < 3; i++) {
            uint64_t c, p; memcpy(&c, acnh_trace_page + ACNH_TRACE_SLOT + 16 * i, 8); memcpy(&p, acnh_trace_page + ACNH_TRACE_SLOT + 16 * i + 8, 8);
            float a = 0; uint8_t d = 0;
            if (p && !(p & 7)) { memcpy(&a, (void *)(uintptr_t)(p + 0xb0), 4); d = *(uint8_t *)(uintptr_t)(p + 8); }
            n += snprintf(line + n, sizeof line - n, " site %d: %llu calls (+%llu), projection %#llx aspect %.4f dirty %u;",
                          i, (unsigned long long)c, (unsigned long long)(c - last[i]), (unsigned long long)p, a, d);
            changed |= c != last[i]; last[i] = c;
        }
        if (changed || tick % 10 == 0) fprintf(stderr, "%s\n", line);
    }
    return NULL;
}
static void acnh_aspect_trace_install(Module *m) {
    const char *e = getenv("ACNH_ASPECT_TRACE");
    if (!e || strcmp(e, "1")) return;
    static const uint64_t sites[] = {0x1513cc0, 0x3db3654, 0x3db3830};
    static const unsigned proj[] = {21, 0, 20};   /* the register holding the projection at each site (main.dis) */
    uint64_t data_off = (m->file_size + 0x3fff) & ~0x3fffULL, stubs = (m->text_end + 15) & ~15ULL, at = stubs + 3 * ASPECT_STUB;
    uint64_t page_end = (m->text_end + 0x3fff) & ~0x3fffULL;
    if (at + 3 * 48 > page_end || data_off + ACNH_TRACE_SLOT + 48 > m->size) { fprintf(stderr, "[acnh] aspect trace: no room\n"); return; }
    for (unsigned i = 0; i < 3 * 48; i++) if (m->base[at + i]) { fprintf(stderr, "[acnh] aspect trace: padding in use\n"); return; }
    for (unsigned i = 0; i < 3; i++) {
        uint32_t got; memcpy(&got, m->base + sites[i], 4);
        if (got != aspect_b(sites[i], stubs + ASPECT_STUB * i)) { fprintf(stderr, "[acnh] aspect trace: site +%#llx has no stub\n", (unsigned long long)sites[i]); return; }
    }
    for (unsigned i = 0; i < 3; i++) {
        uint64_t t = at + 48 * i, c = ACNH_TRACE_SLOT + 16 * i, p = c + 8;
        uint32_t code[12] = {
            0xf81f0fea,                                   /* str x10, [sp, #-16]! */
            0xf90007eb,                                   /* str x11, [sp, #8] */
            aspect_adrp(10, t + 8, data_off),             /* adrp x10, <data page> */
            0xf9400000u | (uint32_t)(c / 8) << 10 | 10 << 5 | 11,   /* ldr x11, [x10, #count] */
            0x9100056b,                                   /* add x11, x11, #1 */
            0xf9000000u | (uint32_t)(c / 8) << 10 | 10 << 5 | 11,   /* str x11, [x10, #count] */
            0xf9000000u | (uint32_t)(p / 8) << 10 | 10 << 5 | proj[i],   /* str x<proj>, [x10, #projection] */
            0xf94007eb,                                   /* ldr x11, [sp, #8] */
            0xf84107ea,                                   /* ldr x10, [sp], #16 */
            aspect_b(t + 36, stubs + ASPECT_STUB * i),    /* b <the site's stub> */
            0, 0};
        uint32_t jump = aspect_b(sites[i], t);
        if (!code[2] || !code[9] || !jump) { fprintf(stderr, "[acnh] aspect trace: out of range\n"); return; }
        memcpy(m->base + t, code, sizeof code);
        memcpy(m->base + sites[i], &jump, 4);
    }
    acnh_trace_page = m->base + data_off;
    pthread_t th; pthread_create(&th, NULL, acnh_aspect_trace_loop, NULL); pthread_detach(th);
    fprintf(stderr, "[acnh] aspect trace on: 3 sites counted (counters at +%#llx)\n", (unsigned long long)at);
}
#endif
/* The game's own resolution table (3.0.3): main+0x4076728 holds 960x540, 1280x720, 1600x900, 1920x1080, 2560x1440 and
   3840x2160 as float pairs. Every frame main+0x1527ebc picks entry 3 (console) or 1 (handheld) for the 3D views' render
   scale (the entry over the framebuffer's size) and the display buffer's crop; the framebuffer itself is made at start from
   the platform config's sizes, fixed 1920x1080 immediates. A resolution is one entry everywhere: the create arg's display
   size (main+0x5c9b78), the platform config's static display size (slot 7, +0x5cdd14) and slot 3's size (+0x5cdcc0), the
   layouts' DrawInfo framebuffer size as floats and integers (+0x31cee58, +0x31cee98), and the console mode's entry 3 of the
   table copy below (its index is left alone), so the framebuffer is made at that size and the 3D draws it at scale 1. Read at start: graphics-resolution.txt (the
   settings panel, the next launch) or ACNH_RESOLUTION=<entry 0..5> first. The sites are the ones NXNative's notes on this
   game list for its screen shape (dm/games/01006F8002326000/patches.py, MIT; none of its code is used); each word is checked
   to be the original before it is changed. */
#if ACNH_VERSION_RAW == 2228224
static const unsigned acnh_res_sizes[6][2] = {{960, 540}, {1280, 720}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3840, 2160}};
static int acnh_res_entry = 3;   /* the entry in force: 3, the game's 1920x1080, unless one was chosen */
static uint32_t movz_w(unsigned rd, unsigned imm) { return 0x52800000u | imm << 5 | rd; }
static uint32_t movz_x(unsigned rd, unsigned imm) { return 0xd2800000u | imm << 5 | rd; }
static uint32_t movz_x16(unsigned rd, unsigned imm) { return 0xd2a00000u | imm << 5 | rd; }   /* lsl #16 */
static uint32_t movk_x32(unsigned rd, unsigned imm) { return 0xf2c00000u | imm << 5 | rd; }
static uint32_t movk_x48(unsigned rd, unsigned imm) { return 0xf2e00000u | imm << 5 | rd; }
static unsigned float_hi(float v) { uint32_t b; memcpy(&b, &v, 4); return b >> 16; }   /* every entry's low half is 0 */
static int acnh_res_pick(void) {   /* the Resolution row's entry: ACNH_RESOLUTION, else graphics-resolution.txt, else 3 */
    const char *e = getenv("ACNH_RESOLUTION"); char word[16];
    if (!e && runtime_setting_word("graphics-resolution.txt", word, sizeof word)) e = word;
    if (!e || !*e) return 3;
    char *end; long v = strtol(e, &end, 10);
    if (end == e || v < 0 || v > 5) { fprintf(stderr, "[acnh] resolution: \"%s\" is not an entry 0..5, 1920x1080\n", e); return 3; }
    return (int)v;
}
/* The start's entry: the framebuffers are made at it and the canvas never goes above it. With 自适应窗口分辨率 on
   (graphics-window-res.txt, the settings panel; TOTK_ASPECT and ACNH_RESOLUTION decide first) it is the smallest entry
   whose 16:9 size covers the largest screen both ways once widened or narrowed to its shape (as the Zelda games' canvas
   covers the window's pixels both ways, up to their start's swapchain), and at least the Resolution row's pick, so
   turning it off goes back to that pick. 3440x1440: 3840x2160. Mac only. */
static int acnh_res_wanted(void) {
    int k = acnh_res_pick();
#if TARGET_OS_OSX
    char word[16]; unsigned sw, sh;
    if (!getenv("ACNH_RESOLUTION") && !getenv("TOTK_ASPECT") && runtime_setting_word("graphics-window-res.txt", word, sizeof word)
        && !strncmp(word, "on", 2) && runtime_display_max_px(&sw, &sh)) {
        double need = sh > sw * 9.0 / 16 ? sh : sw * 9.0 / 16; int c = 5;
        for (int i = 0; i < 6; i++) if (acnh_res_sizes[i][1] >= need) { c = i; break; }
        if (c > k) { fprintf(stderr, "[acnh] resolution: 自适应窗口分辨率 on, framebuffers %ux%u to cover the screen %ux%u\n", acnh_res_sizes[c][0], acnh_res_sizes[c][1], sw, sh); k = c; }
    }
#endif
    return k;
}
/* The framebuffer pool's growth over 1920x1080 for entry k (12.8 bytes a pixel), page-rounded; 0 at or below 1080p. */
static uint64_t acnh_res_grow(int k) {
    uint64_t px = (uint64_t)acnh_res_sizes[k][0] * acnh_res_sizes[k][1], base = 1920ull * 1080;
    return px > base ? ((px - base) * 64 / 5 + 0xfff) & ~0xfffull : 0;
}
static uint32_t acnh_res_rt_pool(int k) {   /* the render-target pool for entry k: 0x4c00000 x the pixels over 1920x1080, whole MiB */
    uint64_t px = (uint64_t)acnh_res_sizes[k][0] * acnh_res_sizes[k][1], base = 1920ull * 1080;
    uint64_t n = px > base ? (0x4c00000ull * px / base + 0xfffff) & ~0xfffffull : 0x4c00000;
    return (uint32_t)n;
}
/* The canvas changes while the game runs (自适应窗口分辨率, as the Zelda games' runtime_output_canvas_set): the three
   readers of the resolution table (the create arg's display size main+0x5c9b58, slot 7's +0x5cdcf4, and the per-frame pick
   +0x1527ecc) read a copy of it on main's extra data page instead, and the pick keeps the console mode's entry 3 (its
   index also picks the 2048 shadow map at +0x1527fa8; any other index gives the handheld 1536). Entry 3 is the start's
   size, so the framebuffers are made at it; afterwards only entry 3 changes, never above that size, and the pick sets the
   3D render scale (the entry over the framebuffer) and the display buffer's crop from it, as the Switch does for its
   720p handheld mode in the same buffers. */
#define ACNH_RES_TABLE_SLOT 0x100   /* the table copy on the data page after main (aspect_math.h uses 56..80) */
static float *acnh_res_table;   /* the copy: 6 width / height float pairs */
static unsigned acnh_res_max_w = 1920, acnh_res_max_h = 1080;   /* the framebuffers' size: the start's */
static uint32_t adrp_to(unsigned rd, uint64_t pc, uint64_t target) {
    int64_t pages = (int64_t)(target >> 12) - (int64_t)(pc >> 12);
    return 0x90000000u | ((uint32_t)pages & 3) << 29 | ((uint32_t)(pages >> 2) & 0x7ffff) << 5 | rd;
}
static uint32_t add_imm(unsigned rd, unsigned rn, unsigned imm) { return 0x91000000u | imm << 10 | rn << 5 | rd; }
static int acnh_res_table_install(Module *m, int k) {
    uint64_t data_off = (m->file_size + 0x3fff) & ~0x3fffULL, at = data_off + ACNH_RES_TABLE_SLOT;
    if (at + 48 > m->size) { fprintf(stderr, "[acnh] resolution: no data page after main; the canvas cannot change while running\n"); return 0; }
    const float *orig = (const float *)(void *)(m->base + 0x4076728);
    for (int i = 0; i < 6; i++)
        if (orig[2 * i] != (float)acnh_res_sizes[i][0] || orig[2 * i + 1] != (float)acnh_res_sizes[i][1]) {
            fprintf(stderr, "[acnh] resolution: the table's entry %d is %gx%g, not %ux%u\n", i, orig[2 * i], orig[2 * i + 1], acnh_res_sizes[i][0], acnh_res_sizes[i][1]);
            return 0;
        }
    const struct { uint64_t at; uint32_t was; unsigned rd; } readers[] = {{0x5c9b58, 0xb001d569, 9}, {0x5cdcf4, 0xb001d549, 9}, {0x1527ecc, 0xf0015a6b, 11}};
    for (unsigned i = 0; i < 3; i++) {
        uint32_t a, b; memcpy(&a, m->base + readers[i].at, 4); memcpy(&b, m->base + readers[i].at + 4, 4);
        uint32_t add_was = add_imm(readers[i].rd, readers[i].rd, 0x728);
        if (a != readers[i].was || b != add_was || adrp_to(readers[i].rd, readers[i].at, 0x4076728) != a) {   /* the encoder rebuilds the original */
            fprintf(stderr, "[acnh] resolution: +%#llx is %08x %08x, not %08x %08x\n", (unsigned long long)readers[i].at, a, b, readers[i].was, add_was); return 0; }
    }
    float *copy = (float *)(void *)(m->base + at);
    memcpy(copy, orig, 48);
    copy[6] = (float)acnh_res_sizes[k][0]; copy[7] = (float)acnh_res_sizes[k][1];   /* entry 3: the start's size */
    for (unsigned i = 0; i < 3; i++) {
        uint32_t w[2] = {adrp_to(readers[i].rd, readers[i].at, at), add_imm(readers[i].rd, readers[i].rd, (unsigned)(at & 0xfff))};
        memcpy(m->base + readers[i].at, w, 8);
    }
    acnh_res_table = copy; acnh_res_max_w = acnh_res_sizes[k][0]; acnh_res_max_h = acnh_res_sizes[k][1];
    return 1;
}
static void acnh_res_table_back(void) { acnh_res_table[6] = 1920; acnh_res_table[7] = 1080; acnh_res_max_w = 1920; acnh_res_max_h = 1080; }
static void acnh_resolution_install(Module *m) {
    int k = acnh_res_wanted();
    if (!acnh_res_table_install(m, k)) { fprintf(stderr, "[acnh] resolution: the game's 1920x1080 kept\n"); return; }
    if (k == 3) { fprintf(stderr, "[acnh] resolution 1920x1080 (the canvas can change while running, up to that size)\n"); return; }
    unsigned w = acnh_res_sizes[k][0], h = acnh_res_sizes[k][1];
    const struct { uint64_t at; uint32_t was, now; } sites[] = {
        {0x5c9b78, 0x52808708, movz_w(8, h)}, {0x5c9b7c, 0x5280f009, movz_w(9, w)},                  /* create arg +0x60 */
        {0x5cdd14, 0x52808709, movz_w(9, h)}, {0x5cdd18, 0x5280f008, movz_w(8, w)},                  /* slot 7 */
        {0x5cdcc0, 0xd280f008, movz_x(8, w)}, {0x5cdcc4, 0xf2c08708, movk_x32(8, h)},                /* slot 3 +0x14 */
        {0x31cee58, 0xd2a89e18, movz_x16(24, float_hi((float)w))}, {0x31cee60, 0xf2e890f8, movk_x48(24, float_hi((float)h))},   /* DrawInfo +0x108 */
        {0x31cee98, 0xd280f008, movz_x(8, w)}, {0x31cee9c, 0xf2c08708, movk_x32(8, h)},              /* DrawInfo +0x138 */
        /* The render targets' GPU pool: create arg +0xa8, 0x4c00000 at 1920x1080 (the physical and virtual pools of that
           size, TOTK_POOL_LOG / vpool), host memory. Its allocator (main+0x3867170, 64 KiB blocks) returned 0 at 2560x1440
           (main+0x3849414, then the fault at +0x38497e0), so it takes the pixels' ratio, in MiB. */
        {0x5c9b90, 0x52a0980a, 0x52a0000au | acnh_res_rt_pool(k) >> 16 << 5},
    };
    enum { N = sizeof sites / sizeof *sites };
    /* The framebuffers' memory pool (the second pool the game makes, inside FWGfxSystem) is 12.8 bytes a pixel: 0x1950000 at
       1920x1080, 0x2d00000 at 2560x1440 (TOTK_POOL_LOG, both runs). It comes out of cSys, whose size is the first entry of
       the game's heap size table (main+0x404d658: cSys 0xa8df000, cGfx, cRes, cSnd, cScene, cDbg); AppSysHeap takes what cSys
       has left (size 0, main+0x6ba760), so at 2K it kept 0x1d58 bytes and the next 0x2640-byte allocation returned 0
       (TOTK_CRASH_HEAPS at the crash, main+0x37c6a10). cSys grows by the pool's growth, and the memory reported to the game
       by the same (runtime_output_res_extra_bytes): no other heap gets less. */
    uint64_t grow = acnh_res_grow(k), rt_grow = acnh_res_rt_pool(k) - 0x4c00000ull;
    if (grow) {
        uint64_t was[2]; memcpy(was, m->base + 0x404d658, 16);
        if (was[0] != 0xa8df000 || was[1] != 0x9900000) { fprintf(stderr, "[acnh] resolution: the heap size table is %#llx %#llx, not cSys 0xa8df000 cGfx 0x9900000; the game's 1920x1080 kept\n", (unsigned long long)was[0], (unsigned long long)was[1]); acnh_res_table_back(); return; }
    }
    for (unsigned i = 0; i < N; i++) {
        uint32_t got; memcpy(&got, m->base + sites[i].at, 4);
        if (got != sites[i].was) { fprintf(stderr, "[acnh] resolution: +%#llx is %08x, not %08x; the game's 1920x1080 kept\n", (unsigned long long)sites[i].at, got, sites[i].was); acnh_res_table_back(); return; }
    }
    for (unsigned i = 0; i < N; i++) memcpy(m->base + sites[i].at, &sites[i].now, 4);
    if (grow) { uint64_t now[2] = {0xa8df000 + grow, 0x9900000 + rt_grow}; memcpy(m->base + 0x404d658, now, 16);
        fprintf(stderr, "[acnh] resolution: cSys heap %#llx (+%llu KiB for the framebuffers), cGfx heap %#llx (+%llu KiB for the render-target pool)\n",
                (unsigned long long)now[0], (unsigned long long)(grow >> 10), (unsigned long long)now[1], (unsigned long long)(rt_grow >> 10)); }
    acnh_res_entry = k;
    fprintf(stderr, "[acnh] resolution: render-target pool %#x\n", acnh_res_rt_pool(k));
    fprintf(stderr, "[acnh] resolution %ux%u: the game's own table entry %d (framebuffer, layouts and 3D at that size; %u sites)\n", w, h, k, N);
}
#endif
void runtime_game_patches(Module *m) {
    runtime_survey_init(m);
#if ACNH_VERSION_RAW == 2228224
    acnh_aspect_install(m);
    acnh_aspect_trace_install(m);
    acnh_band_install(m);
    acnh_band_set(runtime_aspect_now());
    acnh_resolution_install(m);
#endif
#if ACNH_VERSION_RAW == 458752
    acnh_ctx_lock_install(m);
    acnh_draw_hook_install(m);
    acnh_ui_patch_install(m);
#endif
    fprintf(stderr,"[acnh] verified main mapped at %p\n", (void *)m->base);
}
void runtime_frame_step_pin(double ms) { (void)ms; }
void runtime_frame_step_update(uint64_t now_ns) { (void)now_ns; }
int runtime_output_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
#if ACNH_VERSION_RAW == 2228224
uint64_t runtime_output_res_extra_bytes(void) { static int k = -1; if (k < 0) k = acnh_res_wanted(); return acnh_res_grow(k) + acnh_res_rt_pool(k) - 0x4c00000ull; }   /* services.c app_pool: cSys's and cGfx's growth */
#else
uint64_t runtime_output_res_extra_bytes(void) { return 0; }
#endif
#if ACNH_VERSION_RAW == 2228224
uint64_t runtime_output_size_current(void) {   /* the canvas now: entry 3 of the table copy */
    if (!acnh_res_table) return (uint64_t)acnh_res_sizes[acnh_res_entry][1] << 32 | acnh_res_sizes[acnh_res_entry][0];
    uint64_t pair = atomic_load((_Atomic uint64_t *)(void *)(acnh_res_table + 6)); float f[2]; memcpy(f, &pair, 8);
    return (uint64_t)(unsigned)f[1] << 32 | (unsigned)f[0];
}
int runtime_acnh_resolution(void) { return acnh_res_entry; }
int runtime_acnh_canvas_max(unsigned *w, unsigned *h) { if (!acnh_res_table) return 0; *w = acnh_res_max_w; *h = acnh_res_max_h; return 1; }
int runtime_acnh_canvas_set(unsigned w, unsigned h, int message);
int runtime_acnh_canvas_reset(void) {
    if (!acnh_res_table) return 0;
    int k = acnh_res_pick(); unsigned w = acnh_res_sizes[k][0], h = acnh_res_sizes[k][1];
    if (w > acnh_res_max_w || h > acnh_res_max_h) { w = acnh_res_max_w; h = acnh_res_max_h; }
    return runtime_acnh_canvas_set(w, h, 0);
}
/* The canvas at w x h (at most the start's size): entry 3 of the table copy, which the game's per-frame pick reads.
   message: also push nn::oe "operation mode changed" (30), as the Zelda games do to have the game lay out again. */
int runtime_acnh_canvas_set(unsigned w, unsigned h, int message) {
    if (!acnh_res_table || w < 640 || h < 360 || w > acnh_res_max_w || h > acnh_res_max_h) return 0;
    float f[2] = {(float)w, (float)h}; uint64_t pair; memcpy(&pair, f, 8);
    atomic_store((_Atomic uint64_t *)(void *)(acnh_res_table + 6), pair);
    if (message) runtime_oe_push_message(30);
    fprintf(stderr, "[acnh] canvas %ux%u (framebuffers %ux%u)%s\n", w, h, acnh_res_max_w, acnh_res_max_h, message ? ", operation mode message pushed" : "");
    return 1;
}
#else
uint64_t runtime_output_size_current(void) { return (uint64_t)1080 << 32 | 1920; }
int runtime_acnh_resolution(void) { return 3; }
int runtime_acnh_canvas_max(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
int runtime_acnh_canvas_reset(void) { return 0; }
int runtime_acnh_canvas_set(unsigned w, unsigned h, int message) { (void)w; (void)h; (void)message; return 0; }
#endif
int runtime_output_res_toggle(void) { return 0; }
int runtime_output_mode_cycle(void) { return 0; }
int runtime_aspect_toggle(void) { return 0; }
#if ACNH_VERSION_RAW != 2228224   /* 1.2.1 / 3.0.1: no aspect sites found; the game's own 16:9 */
float runtime_aspect_now(void) { return 0; }
void runtime_aspect_view(double w, double h) { (void)w; (void)h; }
int runtime_aspect_fit(int on) { (void)on; return 0; }
float runtime_aspect_ratio(void) { return 0; }
int runtime_aspect_set_ratio(float r) { (void)r; return 0; }
void runtime_aspect_changed(float a) { (void)a; }
#endif
