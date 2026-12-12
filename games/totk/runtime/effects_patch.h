/* The settings panel's effects page, its game-code half (Mac): model LOD distance, render distance, field of view, shadow
   resolution and depth of field. Tears of the Kingdom 1.4.3 (game_patches_v143.c) and its Nintendo Switch 2 Edition
   (tk2_patches.h) install the same stubs from this one copy; each gives its own sites (EffectSites), every word checked
   against the verified program before anything is written. The NS2 Edition is 1.4.3's code compiled again: its sites
   were found by their shape and compared with 1.4.3's instruction by instruction (2026-12-12, tk2_patches.h says where).

   - Model LOD distance (TOTK_LOD_SCALE=<K>, 2026-10-30). The renderer picks a model's level of detail from the view-space
     depth z of its bounding sphere: v = z + bias, the first level while v >= renderer+<lod_limit>, beyond that one level
     per 1/k of depth (bias and k from the model's LOD table). One function does it (1.4.3 main+0x1ee8424, NS2
     main+0x1f71d64); callers that see its vtable slot inline it, so the sum appears at 12 sites. Each `fadd v, z, bias`
     branches to a stub computing z * c + bias, c = 1/K read from the data page at every call, so the level at depth d
     is the one the game picks at d / K (K = 1: the same bits as fadd). The community "LOD Improvement" pchtxt patches
     only the function, which the inlined copies never call.
   - Render distance (TOTK_FAR_SCALE=<K>): the camera update copies the controller's near / far (+0x134 / +0x138) and FOV
     (+0x13c) into the projection (+0x98 / +0x9c / +0xa0, sead's PerspectiveProjection order). The far load branches to a
     stub that keeps the game's value on the data page (slot + 4, for "farscale" to print) and multiplies it by the
     factor. x8 is reloaded a few words on and s2 is caller-saved across the sinf / cosf calls that follow (they read s0
     only), so the stub may use both. The game's far is 25000, more than the whole map: a smaller factor cuts the
     distance (fewer distant draws); the panel offers 1x to 10x.
   - Field of view (TOTK_FOV_SCALE=<K>): the same camera update loads the controller's vertical FOV (+0x13c, radians),
     stores it at the projection's +0xa0 and derives the sine, cosine and tangent of half of it (sead's setFovy,
     inlined). The load branches to a stub that keeps the game's value (slot + 4) and multiplies it by the factor, so
     every value sead derives agrees (widening only the tangent left the lighting wrong). The game's own zooms (bow,
     scope) scale with it. Vert+ (TOTK_ASPECT_VERT=1) takes that load first; the FOV then stays the game's. The event
     camera setup keeps its own.
   - Shadow resolution (TOTK_SHADOW_SCALE=<K>): the shadow setup works out each cascade's size as align8(max(32, s0 x
     base)) from the settings' base size (+0x190 / +0x194, 800 x 800) and a scale the game clamps, stores it (+0x3d8 /
     +0x3f8) and makes or updates the cascade's textures from it at once. Each multiply branches to a stub that
     multiplies by K from the data page, so the textures, viewports and everything sized from those fields follow; K = 1
     is the game's own (an exact multiply by 1). s3 is free there. That path does not size the sun's map in the world
     (800 x 800, array of 4): the sun's cascade setup picks a size from its table, aligns it to 8 and stores it as width
     and height. The align's add (where both ways to the size meet) branches to a stub that multiplies the size by K
     first, so whatever size the game picks for the sun follows, and no other target is touched. The table goes up to
     3072, so the product is capped at 8192: the map has four layers, and at 16384 their 2 GiB would overflow the int
     nvnTextureGetStorageSize returns.
   - Depth of field off (UltraCam turns it off through the game's DOF state rather than a shader, and so does this). The
     game runs its DOF passes only while a DOF request is stored: the camera's DOF requester takes them at one entry
     (focus distance, f-number, blur level per requester type; callers: the event commands ExecuteCameraSetDof /
     ExecuteCameraSetCoCDof) and the final blur at another (the event command only). With DOF off both entries return
     without storing, so no DOF is requested; an event command still marks itself done, so cutscenes go on. x9 is free
     at both entries (a function's first word).
   The factors and the flag sit on the data page after main; only the Mac's settings panel and input commands write them.
   The iOS export (TOTK_EXPORT_IOS) runs 1.4.3's patches on the Mac to make the phone's code, where that page would read 0
   (no LOD distance, no far plane, no field of view, the smallest shadow map), so the export leaves these out: the phone
   runs the game's own code there. Always installed on the Mac otherwise: at factor 1 and DOF on, the game's own values. */
#pragma once
#include "game_patches.h"
#include "runtime.h"
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <TargetConditionals.h>

#define EFFECTS_LOD_SITES 12
/* The data page's slots (1.4.3's since 2026-10-30; the NS2 Edition uses the same, its page has nothing there). */
#define LOD_DATA_SLOT 0x180u
#define FAR_DATA_SLOT 0x184u      /* the factor; +4 the game's far */
#define FOV_DATA_SLOT 0x190u      /* the factor; +4 the game's vertical FOV */
#define SHADOW_DATA_SLOT 0x198u
#define DOF_DATA_SLOT 0x19cu
/* The stubs, from the block's start, in 1.4.3's order: LOD, far, FOV, shadow, DOF, sun. */
enum { EFFECTS_LOD_STUB = 0, EFFECTS_LOD_WORDS = 5,
       EFFECTS_FAR_STUB = EFFECTS_LOD_STUB + EFFECTS_LOD_SITES * EFFECTS_LOD_WORDS * 4,   /* 240 */
       EFFECTS_FOV_STUB = EFFECTS_FAR_STUB + 24, EFFECTS_SHADOW_STUB = EFFECTS_FOV_STUB + 24,
       EFFECTS_DOF_STUB = EFFECTS_SHADOW_STUB + 32, EFFECTS_SUN_STUB = EFFECTS_DOF_STUB + 48,
       EFFECTS_STUB_BYTES = EFFECTS_SUN_STUB + 36 };   /* 404 */

typedef struct { uint64_t off; uint32_t original; } EffectsWord;
typedef struct {
    const char *name;                                  /* "1.4.3", "Tears of the Kingdom NS2": in the log and the failures */
    uint64_t lod[EFFECTS_LOD_SITES]; uint32_t lod_next; /* each fadd, and the load after it (masked with 0xfffffc00) */
    EffectsWord far, fov, camera_guards[4];            /* the far and FOV loads; the camera words the stubs rely on */
    EffectsWord shadow[2], shadow_next[2];             /* the cascade size multiplies (fmul) and the fcvtzs after them */
    uint32_t shadow_by_k[2];                           /* each multiply again with s3 (K) as its second operand */
    EffectsWord sun, sun_next;                         /* add w<r>, w<r>, #7 and the and that aligns it */
    unsigned sun_scratch;                              /* a w register free at the add */
    EffectsWord dof[2], dof_next[2];                   /* the DOF requester's two entries (their first two words) */
} EffectsSites;

#if !TARGET_OS_IPHONE
static _Atomic uint32_t *lod_factor, *far_factor, *fov_factor, *shadow_factor, *dof_flag;
static const float *far_game;
static double lod_k = 1, far_k = 1, fov_k = 1, shadow_k = 1;   /* asked for (the settings panel may ask before the patches) */
static int dof_off, fov_taken;   /* fov_taken: Vert+ holds the FOV load, the FOV stays the game's */

static int effects_live(void) { return !getenv("TOTK_EXPORT_IOS"); }
static void effects_factor_store(_Atomic uint32_t *slot, double k) { float f = (float)k; uint32_t bits; memcpy(&bits, &f, 4); atomic_store(slot, bits); }
static double effects_env(const char *name, double lo, double hi) {
    const char *e = getenv(name); if (!e || !*e) return 0;
    double k = strtod(e, NULL);
    if (!(k >= lo && k <= hi)) { fprintf(stderr, "[totk] %s takes %g to %g\n", name, lo, hi); runtime_fail("factor out of range"); }
    return k;
}
static uint32_t effects_word(const Module *m, uint64_t off) { uint32_t w; memcpy(&w, m->base + off, 4); return w; }
static void effects_check(const Module *m, const EffectsSites *s, const EffectsWord *w, unsigned n, const char *what) {
    for (unsigned i = 0; i < n; i++) {
        if (w[i].off + 4 > m->text_end || effects_word(m, w[i].off) != w[i].original) {
            fprintf(stderr, "[totk] %s %s: main+%#llx is %08x where the verified program has %08x\n", s->name, what,
                    (unsigned long long)w[i].off, w[i].off + 4 > m->text_end ? 0 : effects_word(m, w[i].off), w[i].original);
            runtime_fail("effects page patch: the game's code does not match");
        }
    }
}
static uint32_t effects_b(uint64_t from, uint64_t to) {
    int64_t d = (int64_t)to - (int64_t)from;
    if ((d & 3) || d < -(1LL << 27) || d >= (1LL << 27)) runtime_fail("effects page patch: branch out of range");
    return 0x14000000u | ((uint32_t)(d >> 2) & 0x3ffffffu);
}
static uint32_t effects_adrp(unsigned reg, uintptr_t pc, uintptr_t target) {
    int64_t pages = (int64_t)(target >> 12) - (int64_t)(pc >> 12);
    if (pages < -(1 << 20) || pages >= (1 << 20)) runtime_fail("effects page patch: data page out of ADRP range");
    uint32_t imm = (uint32_t)pages & 0x1fffff;
    return 0x90000000u | ((imm & 3) << 29) | ((imm >> 2) << 5) | reg;
}
static uint32_t effects_ldr_literal(unsigned reg, uint64_t pc, uint64_t target) {   /* ldr s<reg>, <target> */
    int64_t d = (int64_t)target - (int64_t)pc;
    if ((d & 3) || d < -(1LL << 20) || d >= (1LL << 20)) runtime_fail("effects page patch: literal out of range");
    return 0x1c000000u | (((uint32_t)(d >> 2) & 0x7ffffu) << 5) | reg;
}
static void effects_place(Module *m, uint64_t at, const uint32_t *code, size_t bytes) {
    for (size_t i = 0; i < bytes; i++) if (m->base[at + i]) runtime_fail("effects page patch: stub space in use");
    memcpy(m->base + at, code, bytes);
}
static void effects_jump(Module *m, uint64_t site, uint64_t stub) { uint32_t j = effects_b(site, stub); memcpy(m->base + site, &j, 4); }
#endif

/* Checks every site, then writes the stubs from `block` (EFFECTS_STUB_BYTES, empty, below `limit`) and the branches.
   `data` is the data page's offset in main. */
static void effects_install(Module *m, const EffectsSites *s, uint64_t block, uint64_t limit, uint64_t data) {
#if TARGET_OS_IPHONE
    (void)m; (void)s; (void)block; (void)limit; (void)data;
#else
    if (!effects_live()) return;
    if (block < m->patch_off || block + EFFECTS_STUB_BYTES > limit || data + DOF_DATA_SLOT + 4 > m->size)
        runtime_fail("effects page patch: stub or data layout");
    { double k = effects_env("TOTK_LOD_SCALE", 0.1, 100); if (k) lod_k = k; }
    { double k = effects_env("TOTK_FAR_SCALE", 0.001, 100); if (k) far_k = k; }
    { double k = effects_env("TOTK_FOV_SCALE", 0.5, 2); if (k) fov_k = k; }
    { double k = effects_env("TOTK_SHADOW_SCALE", 0.25, 8); if (k) shadow_k = k; }
    const uintptr_t base = (uintptr_t)m->base;

    /* Every word first: nothing is written to a program that differs. */
    for (unsigned i = 0; i < EFFECTS_LOD_SITES; i++) {
        uint32_t add = effects_word(m, s->lod[i]), next = effects_word(m, s->lod[i] + 4);
        unsigned d = add & 31, n = (add >> 5) & 31, k = (add >> 16) & 31;
        if (s->lod[i] + 8 > m->text_end || (add & 0xffe0fc00u) != 0x1e202800u || (next & 0xfffffc00u) != s->lod_next ||
            d == 31 || n == 31 || k == 31) {
            fprintf(stderr, "[totk] %s LOD distance: main+%#llx is %08x %08x\n", s->name, (unsigned long long)s->lod[i], add, next);
            runtime_fail("effects page patch: the LOD code does not match");
        }
    }
    effects_check(m, s, &s->far, 1, "render distance");
    effects_check(m, s, s->camera_guards, 4, "camera");
    if ((s->far.original & 0xffc0001fu) != 0xbd400000u || (s->fov.original & 0xffc0001fu) != 0xbd400000u)
        runtime_fail("effects page patch: the far / FOV loads must load s0");
    fov_taken = s->fov.off + 4 > m->text_end || effects_word(m, s->fov.off) != s->fov.original;
    effects_check(m, s, s->shadow, 2, "shadow resolution"); effects_check(m, s, s->shadow_next, 2, "shadow resolution");
    effects_check(m, s, &s->sun, 1, "sun's shadow size"); effects_check(m, s, &s->sun_next, 1, "sun's shadow size");
    effects_check(m, s, s->dof, 2, "depth of field"); effects_check(m, s, s->dof_next, 2, "depth of field");
    const unsigned sun_r = s->sun.original & 31, sun_t = s->sun_scratch;
    if (s->sun.original != (0x11001c00u | sun_r << 5 | sun_r) || sun_t > 30 || sun_t == sun_r)
        runtime_fail("effects page patch: the sun's size add");

    /* LOD: str d31, [sp, #-16]!; ldr s31, 1/K; fmadd sd, sn (depth), s31, ss (bias); ldr d31, [sp], #16; b back */
    for (unsigned i = 0; i < EFFECTS_LOD_SITES; i++) {
        uint32_t add = effects_word(m, s->lod[i]);
        unsigned d = add & 31, n = (add >> 5) & 31, k = (add >> 16) & 31;
        uint64_t at = block + EFFECTS_LOD_STUB + i * EFFECTS_LOD_WORDS * 4;
        uint32_t w[EFFECTS_LOD_WORDS] = {0xfc1f0fffu, effects_ldr_literal(31, at + 4, data + LOD_DATA_SLOT),
                                         0x1f000000u | 31u << 16 | k << 10 | n << 5 | d, 0xfc4107ffu, effects_b(at + 16, s->lod[i] + 4)};
        effects_place(m, at, w, sizeof w);
    }
    /* Far / FOV: the game's load; adrp x8, data; str s0, [x8, #slot+4]; ldr s2, [x8, #slot]; fmul s0, s0, s2; b back */
    const EffectsWord *loads[2] = {&s->far, &s->fov}; const unsigned slots[2] = {FAR_DATA_SLOT, FOV_DATA_SLOT};
    const uint64_t at_load[2] = {block + EFFECTS_FAR_STUB, block + EFFECTS_FOV_STUB};
    for (unsigned i = 0; i < 2; i++) {
        if (i == 1 && fov_taken) continue;
        uint64_t at = at_load[i];
        uint32_t w[6] = {loads[i]->original, effects_adrp(8, base + at + 4, base + data),
                         0xbd000100u | ((slots[i] + 4) / 4) << 10, 0xbd400102u | (slots[i] / 4) << 10, 0x1e220800u,
                         effects_b(at + 20, loads[i]->off + 4)};
        effects_place(m, at, w, sizeof w);
    }
    /* Shadow cascades: the game's multiply; ldr s3, K; the multiply by s3; b back */
    for (unsigned i = 0; i < 2; i++) {
        uint64_t at = block + EFFECTS_SHADOW_STUB + i * 16;
        uint32_t w[4] = {s->shadow[i].original, effects_ldr_literal(3, at + 4, data + SHADOW_DATA_SLOT), s->shadow_by_k[i],
                         effects_b(at + 12, s->shadow[i].off + 4)};
        effects_place(m, at, w, sizeof w);
    }
    /* DOF: adrp x9, data; ldr w9, [x9, #slot]; cbnz w9, ret; the entry's first word; b back; ret (no request stored) */
    for (unsigned i = 0; i < 2; i++) {
        uint64_t at = block + EFFECTS_DOF_STUB + i * 24;
        uint32_t w[6] = {effects_adrp(9, base + at, base + data), 0xb9400129u | (DOF_DATA_SLOT / 4) << 10, 0x35000069u,
                         s->dof[i].original, effects_b(at + 16, s->dof[i].off + 4), 0xd65f03c0u};
        effects_place(m, at, w, sizeof w);
    }
    /* The sun: ldr s18, K; scvtf s19, w<r>; fmul s19, s19, s18; fcvtzs w<r>, s19; mov w<t>, #8192; cmp w<r>, w<t>;
       csel w<r>, w<r>, w<t>, lt; the game's add; b back. s18, s19 and the flags are free there. */
    {
        uint64_t at = block + EFFECTS_SUN_STUB;
        uint32_t w[9] = {effects_ldr_literal(18, at, data + SHADOW_DATA_SLOT), 0x1e220013u | sun_r << 5, 0x1e320a73u,
                         0x1e380260u | sun_r, 0x52840000u | sun_t, 0x6b00001fu | sun_t << 16 | sun_r << 5,
                         0x1a80b000u | sun_t << 16 | sun_r << 5 | sun_r, s->sun.original, effects_b(at + 32, s->sun.off + 4)};
        effects_place(m, at, w, sizeof w);
    }

    lod_factor = (_Atomic uint32_t *)(void *)(m->base + data + LOD_DATA_SLOT); effects_factor_store(lod_factor, 1.0 / lod_k);
    far_factor = (_Atomic uint32_t *)(void *)(m->base + data + FAR_DATA_SLOT); effects_factor_store(far_factor, far_k);
    far_game = (const float *)(const void *)(m->base + data + FAR_DATA_SLOT + 4);
    if (!fov_taken) { fov_factor = (_Atomic uint32_t *)(void *)(m->base + data + FOV_DATA_SLOT); effects_factor_store(fov_factor, fov_k); }
    shadow_factor = (_Atomic uint32_t *)(void *)(m->base + data + SHADOW_DATA_SLOT); effects_factor_store(shadow_factor, shadow_k);
    dof_flag = (_Atomic uint32_t *)(void *)(m->base + data + DOF_DATA_SLOT); atomic_store(dof_flag, (uint32_t)dof_off);

    for (unsigned i = 0; i < EFFECTS_LOD_SITES; i++) effects_jump(m, s->lod[i], block + EFFECTS_LOD_STUB + i * EFFECTS_LOD_WORDS * 4);
    effects_jump(m, s->far.off, block + EFFECTS_FAR_STUB);
    if (!fov_taken) effects_jump(m, s->fov.off, block + EFFECTS_FOV_STUB);
    for (unsigned i = 0; i < 2; i++) effects_jump(m, s->shadow[i].off, block + EFFECTS_SHADOW_STUB + i * 16);
    for (unsigned i = 0; i < 2; i++) effects_jump(m, s->dof[i].off, block + EFFECTS_DOF_STUB + i * 24);
    effects_jump(m, s->sun.off, block + EFFECTS_SUN_STUB);
    fprintf(stderr, "[totk] %s effects page: LOD distance x%g at %u sites, render distance x%g, field of view %s, shadow "
                    "resolution x%g (cascades and the sun's map), depth of field %s; stubs main+%#llx\n",
            s->name, lod_k, (unsigned)EFFECTS_LOD_SITES, far_k, fov_taken ? "the game's (Vert+ holds the load)" : "scaled",
            shadow_k, dof_off ? "off" : "on", (unsigned long long)block);
#endif
}

#if !TARGET_OS_IPHONE
/* The settings panel and the input file's "farscale" / "lodscale" / "fovscale" / "shadowscale": in force at once, or
   from the patches' installation. */
void runtime_dof_set(int on) { dof_off = !on; if (dof_flag) atomic_store(dof_flag, (uint32_t)dof_off); fprintf(stderr, "[totk] depth of field %s\n", on ? "on" : "off"); }
int runtime_dof_on(void) { return !dof_off; }
void runtime_shadow_scale_set(double k) {
    shadow_k = k; if (shadow_factor) effects_factor_store(shadow_factor, k);
    fprintf(stderr, "[totk] shadowscale: shadow resolution x%g\n", k);
}
double runtime_shadow_scale(void) { return shadow_k; }
int runtime_shadow_scale_locked(void) { const char *e = getenv("TOTK_SHADOW_SCALE"); return e && *e; }
void runtime_fov_scale_set(double k) {
    fov_k = k; if (fov_factor) effects_factor_store(fov_factor, k);
    float g = fov_factor ? ((const volatile float *)fov_factor)[1] : 0;
    fprintf(stderr, "[totk] fovscale: field of view x%g (the game's vertical FOV now %.1f degrees)\n", k, g * 57.29578f);
}
double runtime_fov_scale(void) { return fov_k; }
int runtime_fov_scale_locked(void) { const char *e = getenv("TOTK_FOV_SCALE"); return e && *e; }
int runtime_fov_available(void) { return !fov_taken; }
void runtime_far_scale_set(double k) {
    far_k = k; if (far_factor) effects_factor_store(far_factor, k);
    fprintf(stderr, "[totk] farscale: render distance x%g (the game's far plane %.1f)\n", k, far_game ? *(const volatile float *)far_game : 0.0f);
}
void runtime_lod_scale_set(double k) {
    lod_k = k; if (lod_factor) effects_factor_store(lod_factor, 1.0 / k);
    fprintf(stderr, "[totk] lodscale: LOD distance x%g\n", k);
}
double runtime_far_scale(void) { return far_k; }
double runtime_lod_scale(void) { return lod_k; }
int runtime_far_scale_locked(void) { const char *e = getenv("TOTK_FAR_SCALE"); return e && *e; }
int runtime_lod_scale_locked(void) { const char *e = getenv("TOTK_LOD_SCALE"); return e && *e; }
#endif
