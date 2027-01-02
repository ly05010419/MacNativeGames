/* Breath of the Wild NS2's game-code patches (games/totk/runtime/bw2_patches.h, through game_patches_ns2.c with
   GAME_BOTW2): patch a module image laid out as the verified NS2 main that holds the verified words at every site, then
   run the patched code: each site is entered with the registers the game has there and left at a "br x28" put on the
   first word after it. argv[1]: patch (default), as-shipped (the caller sets TOTK_REALTIME=0), or one of the switches'
   names (the caller sets it to 0), mismatch (one word differs), tail-in-use. */
#include "runtime.h"
#include "game_patches.h"
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>

_Noreturn void runtime_fail(const char *message) { printf("runtime_fail: %s\n", message); exit(3); }
void *runtime_symbol(const char *name) { (void)name; return NULL; }
int runtime_mouse_enabled(void) { return 0; }
uint64_t runtime_now_ns(void) { return 0; }
void *runtime_hle_wrap_named(void *fn, const char *name) { (void)name; return fn; }
static int mfx_output_flag, mfx_target_flag;
int mfxup_output_enabled(void) { return mfx_output_flag; }
void dm_gfx_set_flag(const char *name, int v) { if (!strcmp(name, "mfx_output")) mfx_output_flag = v; if (!strcmp(name, "mfx_target")) mfx_target_flag = v; }
static char last_saved_name[64], last_saved_word[64];
int runtime_setting_word(const char *name, char *word, size_t size) {
    const char *v = !strcmp(name, "graphics-fov.txt") ? getenv("TEST_FOV_FILE")
                  : !strcmp(name, "shadows.txt") ? getenv("TEST_SHADOW_FILE") : NULL;
    if (!v) return 0;
    snprintf(word, size, "%s", v);
    return 1;
}
void runtime_setting_save(const char *name, const char *word, const char *what) {
    (void)what;
    snprintf(last_saved_name, sizeof last_saved_name, "%s", name);
    snprintf(last_saved_word, sizeof last_saved_word, "%s", word);
}
extern int runtime_fov_available(void);
extern int runtime_fov_scale_locked(void);
extern double runtime_fov_scale(void);
extern void runtime_fov_scale_set(double k);
extern int runtime_shadow_res_available(void);
extern int runtime_shadow_res_locked(void);
extern int runtime_shadow_res_saved(void);
extern void runtime_shadow_res_save(int size);
extern int runtime_game_fps_limit(void);

static unsigned failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* The NS2 main's layout (runtime-tables.bin of the 1.9.0 NS2 app, 2026-12-16). */
enum { FILE_SIZE = 0x23178a8, TEXT_END = 0x16627f0, RO_OFF = 0x1663000, DATA_OFF = 0x1c70000, KEY_OFF = 0x1fa0000,
       PATCH_OFF = 0x1fb0000, DATA_PAGE = 0x2318000, SIZE = DATA_PAGE + 0x4000, BLOCK = 0x23178b0 };
static const struct { uint32_t off, word; } SITES[] = {
    {0x13cc980, 0xbd403261}, {0x13cc984, 0x2a1f03e8}, {0x13cc988, 0x1e202020}, {0x13cc98c, 0x3900a268},   /* VFR::calc */
    {0x13cc990, 0x54000040}, {0x13cc994, 0xbd003e61}, {0x13cc9a8, 0xf9405a69},
    {0xf36900, 0x1e230000}, {0xf36904, 0x1e2c1001}, {0xf36908, 0xb0004388}, {0xf3690c, 0x1e210800}, {0xf36910, 0xbd47d101},   /* fade */
    {0xf59070, 0x1e230000}, {0xf59074, 0xf0007e53}, {0xf59078, 0x910ea273}, {0xf5907c, 0x1e2c1001},   /* UI animation */
    {0xf59080, 0x2a1f03e0}, {0xf59084, 0xf9400268}, {0xf59088, 0x1e210800}, {0xf5908c, 0xbd0b2100},
    {0xb69760, 0xd0009948}, {0xb69764, 0xaa1f03f5}, {0xb69768, 0xf9432d08}, {0xb6976c, 0x52800036}, {0xb69770, 0xbd400108},   /* held buttons */
    {0x8c9ebc, 0xaa0003f3}, {0x8c9ed0, 0xbd401660}, {0x8c9ee0, 0x1e202821}, {0x8c9f58, 0x1e201829}, {0x8c9f68, 0x1e200921},   /* camera blend */
    {0x8c9f6c, 0x17ffffd9},
    {0x1400fa4, 0x97b7f35e}, {0x1400fa8, 0x1e2c1001}, {0x1400fac, 0x1e212000}, {0x1400fb0, 0x1e204c28}, {0x1400fd8, 0xf0005908},   /* sound */
    {0x252538, 0xbd410680}, {0x25253c, 0x7100041f}, {0x252544, 0xbd410a81}, {0x252548, 0x1e2bd002}, {0x25254c, 0x1e220800},   /* arrow */
    {0x252550, 0xbd410e83}, {0x252554, 0x1e220821}, {0x252558, 0x1e220862}, {0x252590, 0xf9404288},
    {0x1125f64, 0x3d800260}, {0x1125f68, 0x97f98185}, {0x1125f6c, 0x3dc007e1}, {0x1125f70, 0x1e200820},   /* moving platforms */
    {0xf8657c, 0xfd400400}, {0xf865a0, 0x941b683c},
    {0x16606d0, 0x900041d0}, {0x16606d4, 0xf9402a11}, {0x16606d8, 0x91014210}, {0x16606dc, 0xd61f0220},   /* atan2f's import */
    {0x51d68, 0x1e204008}, {0x51e74, 0xbd400020}, {0x51e7c, 0xaa0103f8}, {0x51e80, 0xbd400061}, {0x51e84, 0x1e212000},   /* emitters */
    {0x51e88, 0x5400008a}, {0x51e8c, 0x1e282800}, {0x51f24, 0x1e38005a}, {0x51f2c, 0x34000a5a}, {0x51f38, 0x1e213809},
    {0x51f78, 0x1e282920}, {0x52074, 0xb900031f}, {0x52078, 0x17fffff7},
    /* the docked branch of the display-mode routine, and the task's setter it calls (bw2_canvas.h) */
    {0xf3da48, 0xd2a8a408}, {0xf3da4c, 0x910003e2}, {0xf3da50, 0x2a1f03e1}, {0xf3da54, 0xf2e8a408}, {0xf3da58, 0xf9090a68},
    {0xf3da5c, 0xd2814008}, {0xf3da60, 0xf2c0b408}, {0xf3da64, 0xf90003e8}, {0xf3da68, 0x90007f48}, {0xf3da6c, 0x913d0108},
    {0xf3da70, 0xf9400100}, {0xf3da74, 0x97f7bcd0}, {0xf3da78, 0xf0007a88}, {0xf3da7c, 0x2a1f03e1}, {0xf3da80, 0xf9450908},
    {0xf3da84, 0x2a1f03e2}, {0xf3da88, 0x52814003}, {0xf3da8c, 0xf9400100}, {0xf3da90, 0x5280b404}, {0xf3da94, 0x97f05868},
    {0xd2cdb4, 0x7100043f}, {0xd2cdb8, 0x540000e0}, {0xd2cdbc, 0x35000141}, {0xd2cdc0, 0xb9400048}, {0xd2cdc4, 0xb904c008},
    {0xd2cdc8, 0xb9400448}, {0xd2cdcc, 0xb904c408}, {0xd2cdd0, 0xd65f03c0},
    /* the main camera's update (the vertical FOV and the picture ratio) */
    {0xdb6de0, 0x39006276}, {0xdb6de4, 0xbd00ca60}, {0xdb6de8, 0xbd407680}, {0xdb6dec, 0x97f6d911}, {0xb6d248, 0xbd00a000},
    {0xdb6df0, 0xbd406e80}, {0xdb6df4, 0x39006276}, {0xdb6df8, 0xbd00aa60}, {0xdb6dfc, 0xbd407280}, {0xdb6e00, 0x39006276},
    {0xdb6e04, 0xbd00ae60}, {0xdb6e08, 0x2d4806a0}, {0xdb6e0c, 0x2d470ea2}, {0xdb6e10, 0x39006276}, {0xdb6e14, 0x1e233821},
    {0xdb6e18, 0x1e223800}, {0xdb6e1c, 0x1e211800}, {0xdb6e20, 0xbd00c260},
    /* the pouch's Link's camera (the picture ratio) */
    {0x9e768c, 0x9406172e}, {0x9eac98, 0xa94a2269}, {0x9eac9c, 0xbd407920}, {0x9eaca0, 0xbd00b500}, {0x9eaca4, 0xbd407d20},
    {0x9eacac, 0x39002109}, {0x9eacb0, 0xbd00b900}, {0x9eacb4, 0xa94a0268}, {0x9eacbc, 0xbd407500}, {0x9eacc8, 0x1406095a},
    /* the sun shadow cascade table (main+0xf26550) */
    {0xf265f8, 0x52810008}, {0xf265fc, 0x79009a68}, {0xf26600, 0xd2803c08}, {0xf26604, 0xf2a08708},
    {0xf26608, 0xf2c08708}, {0xf2660c, 0xf2e0b408}, {0xf26610, 0xf8044268},
    /* Havok deactivation: ST world step (0xfbfb6c), MT world step (0x1450f24), free/constrained bodies (0xfc3124, 0xfc4160), class 2 pos (0x1421464) */
    {0xfbfb68, 0xf9400a88}, {0xfbfb6c, 0x394fbd0a}, {0xfbfb70, 0x11000549}, {0xfbfb74, 0x1100154a},
    {0xfbfb78, 0x390fbd09}, {0xfbfb7c, 0x7200095f}, {0xfbfb80, 0x54000081}, {0xfbfb84, 0x394fb50a},
    {0xfbfb88, 0x5200014a}, {0xfbfb8c, 0x390fb50a}, {0xfbfb90, 0x7200093f}, {0xfbfb94, 0x54000081},
    {0xfbfb98, 0x394fb50a}, {0xfbfb9c, 0x521f014a}, {0xfbfba0, 0x390fb50a}, {0xfbfba4, 0x72000d3f},
    {0xfbfba8, 0x540000c1}, {0xfbfbac, 0x394fb909}, {0xfbfbb0, 0x5280002a}, {0xfbfbb4, 0x390fbd1f},
    {0xfbfbb8, 0x4b090149}, {0xfbfbbc, 0x390fb909}, {0xfbfbc0, 0xf9400a88}, {0xfbfbc4, 0xd503201f},
    {0x1450f20, 0xf9400a68}, {0x1450f24, 0x394fbd0a}, {0x1450f28, 0x11000549}, {0x1450f2c, 0x1100154a},
    {0x1450f30, 0x390fbd09}, {0x1450f34, 0x7200095f}, {0x1450f38, 0x54000081}, {0x1450f3c, 0x394fb50a},
    {0x1450f40, 0x5200014a}, {0x1450f44, 0x390fb50a}, {0x1450f48, 0x7200093f}, {0x1450f4c, 0x54000081},
    {0x1450f50, 0x394fb50a}, {0x1450f54, 0x521f014a}, {0x1450f58, 0x390fb50a}, {0x1450f5c, 0x72000d3f},
    {0x1450f60, 0x540000c1}, {0x1450f64, 0x394fb909}, {0x1450f68, 0x5280002a}, {0x1450f6c, 0x390fbd1f},
    {0x1450f70, 0x4b090149}, {0x1450f74, 0x390fb909}, {0x1450f78, 0xf9400a68}, {0x1450f80, 0xb9404909},
    {0xfc3124, 0x394034f3}, {0xfc3128, 0x11000673}, {0xfc312c, 0x390034f3}, {0xfc3130, 0x7200067f},
    {0xfc3134, 0x540001c0}, {0xfc3138, 0x79401cf3}, {0xfc316c, 0x72000e7f}, {0xfc3170, 0x54000940},
    {0xfc3174, 0xaa1f03f3}, {0xfc3194, 0x8b161416},
    {0xfc4160, 0x394036f8}, {0xfc4164, 0x11000718}, {0xfc4168, 0x390036f8}, {0xfc416c, 0x7200071f},
    {0xfc4170, 0x54000200}, {0xfc4174, 0x79401ef8}, {0xfc41b0, 0x72000f1f}, {0xfc41b4, 0x54000b00},
    {0xfc41b8, 0xaa1f03f8}, {0xfc41d8, 0x8b1b141b},
    {0x142144c, 0xbd035e80}, {0x142145c, 0xbd4d4d00}, {0x1421460, 0x1e210901}, {0x1421464, 0x1e200900},
    {0x1421468, 0x6d4123e9}, {0x142146c, 0xbd036281}, {0x1421470, 0x1e200801}, {0x1421474, 0xbd036681},
    {0x1421478, 0x1e221001}, {0x142147c, 0x1e210800}, {0x1421480, 0x1e200800}, {0x1421484, 0xbd036a80},
    /* the size statics' initialisers and the heaps */
    {0x8f9974, 0xd2814009}, {0x8f9980, 0xf2c0b409}, {0x8f99a8, 0xd2814009}, {0x8f99b4, 0xf2c0b409}, {0xf39104, 0xd2814009}, {0xf39110, 0xf2c0b409},
    {0x8f990c, 0xd281e009}, {0x8f9918, 0xf2c10e09}, {0x8f9940, 0xd281e009}, {0x8f994c, 0xf2c10e09},
    {0xf38f4c, 0x52a3980a}, {0x8f9530, 0x52a18000}, {0x8f9194, 0xd2a53008}, {0x8f919c, 0xf2c00048}, {0x1220, 0xd2a5b000}, {0x1224, 0xf2c00040},
};
static Module m;
static uint32_t word_at(uint64_t off) { uint32_t w; memcpy(&w, m.base + off, 4); return w; }
static void put(uint64_t off, uint32_t w) { memcpy(m.base + off, &w, 4); }

/* Enter main+off with x[0..28] and d8 / d9 / s0 / s1 as given; leave at a br x28. */
typedef struct { uint64_t x[29]; float s0, s1, s2, s8, s9; uint64_t nzcv; } Regs;
extern void enter(Regs *r, void *at);
__asm__(".text\n.p2align 2\n.globl _enter\n_enter:\n"
        "  stp x29, x30, [sp, #-176]!\n  stp x19, x20, [sp, #16]\n  stp x21, x22, [sp, #32]\n  stp x23, x24, [sp, #48]\n"
        "  stp x25, x26, [sp, #64]\n  stp x27, x28, [sp, #80]\n  stp d8, d9, [sp, #96]\n  str x0, [sp, #112]\n  mov x16, x1\n"
        "  mov x17, x0\n  ldp s0, s1, [x17, #232]\n  ldp s2, s8, [x17, #240]\n  ldr s9, [x17, #248]\n"
        "  ldr x12, [x17, #256]\n  msr nzcv, x12\n"
        "  ldp x7, x8, [x17, #56]\n  ldp x9, x10, [x17, #72]\n  ldr x11, [x17, #88]\n"
        "  ldp x19, x20, [x17, #152]\n  ldp x21, x22, [x17, #168]\n  ldp x23, x24, [x17, #184]\n  ldr x0, [x17]\n"
        "  adr x28, 1f\n  sub sp, sp, #32\n  blr x16\n1:\n  add sp, sp, #32\n"
        "  ldr x17, [sp, #112]\n  stp s0, s1, [x17, #232]\n  stp s2, s8, [x17, #240]\n  str s9, [x17, #248]\n"
        "  mrs x12, nzcv\n  str x12, [x17, #256]\n"
        "  stp x9, x10, [x17, #72]\n  str x11, [x17, #88]\n"
        "  stp x19, x20, [x17, #152]\n  stp x23, x24, [x17, #184]\n"
        "  ldp x19, x20, [sp, #16]\n  ldp x21, x22, [sp, #32]\n  ldp x23, x24, [sp, #48]\n"
        "  ldp x25, x26, [sp, #64]\n  ldp x27, x28, [sp, #80]\n  ldp d8, d9, [sp, #96]\n  ldp x29, x30, [sp], #176\n  ret\n");
enum { BR_X28 = 0xd61f0380 };
static void code_runs(int on) {   /* the image's code: executable for a call, writable between */
    mprotect(m.base, DATA_PAGE, PROT_READ | PROT_WRITE);
    if (!on) return;
    if (mprotect(m.base, (TEXT_END + 0x3fff) & ~0x3fff, PROT_READ | PROT_EXEC) || mprotect(m.base + PATCH_OFF, DATA_PAGE - PATCH_OFF, PROT_READ | PROT_EXEC)) { perror("mprotect"); exit(4); }
    sys_icache_invalidate(m.base, (TEXT_END + 0x3fff) & ~0x3fff); sys_icache_invalidate(m.base + PATCH_OFF, DATA_PAGE - PATCH_OFF);
}
static void run(uint64_t from, uint64_t to, Regs *r) {
    const uint32_t was = word_at(to);
    code_runs(0); put(to, BR_X28);
    code_runs(1); enter(r, m.base + from);
    code_runs(0); put(to, was);
}
static void run2(uint64_t from, uint64_t to1, uint64_t to2, Regs *r) {
    const uint32_t w1 = word_at(to1), w2 = word_at(to2);
    code_runs(0); put(to1, BR_X28); put(to2, BR_X28);
    code_runs(1); enter(r, m.base + from);
    code_runs(0); put(to1, w1); put(to2, w2);
}
static int near_to(float a, float b) { return fabsf(a - b) <= 2e-6f * fmaxf(1, fabsf(b)); }

/* Every patched place at the frame length on the page (ratio = seconds * 30). */
static void run_all(float ratio) {
    static float object[0x400], counter;
    uint64_t pointer = (uintptr_t)object;
    Regs r;
    memset(object, 0, sizeof object); memset(&r, 0, sizeof r);
    object[0x30 / 4] = 0.5f; r.s0 = 0.5f; r.x[19] = pointer;   /* interval / 2 = the ratio before: the shipped path keeps it */
    run(0x13cc980, 0x13cc998, &r);
    CHECK(near_to(object[0x3c / 4], ratio), "VFR ratio %g at %g", object[0x3c / 4], ratio);

    memset(&r, 0, sizeof r); r.x[0] = 1;
    run(0xf36900, 0xf36914, &r);
    CHECK(near_to(r.s0, ratio), "fade step %g at %g", r.s0, ratio);

    memset(&r, 0, sizeof r); r.x[0] = 1; memcpy(m.base + 0x1f243a8, &pointer, 8);
    run(0xf59070, 0xf59090, &r);
    CHECK(near_to(object[0xb20 / 4], ratio), "UI animation step %g at %g", object[0xb20 / 4], ratio);

    memset(&r, 0, sizeof r);
    run(0xb69760, 0xb69774, &r);
    CHECK(near_to(r.s8, ratio), "held buttons count %g at %g", r.s8, ratio);

    for (int started = 0; started < 2; started++) {
        memset(&r, 0, sizeof r); object[0x14 / 4] = started ? 0.25f : 0; r.x[19] = pointer; r.s9 = 0.1f; r.s0 = ratio;
        run(0x8c9f68, 0x8c9ed0, &r);
        CHECK(near_to(r.s1, 0.1f * (started ? ratio : fmaxf(ratio, 0.5f))), "camera blend step %g at %g, started %d", r.s1, ratio, started);
    }
    const float deltas[] = {ratio, ratio * 0.2f, 0};
    for (int i = 0; i < 3; i++) {
        memset(&r, 0, sizeof r); r.s0 = deltas[i];
        run(0x1400fa8, 0x1400fb4, &r);
        CHECK(near_to(r.s8, fmaxf(deltas[i], fminf(0.5f, ratio))), "sound frame %g for %g at %g", r.s8, deltas[i], ratio);
    }
    memset(&r, 0, sizeof r); r.x[20] = pointer; object[0x104 / 4] = 0.5f; object[0x108 / 4] = -2; object[0x10c / 4] = 8;
    run(0x252544, 0x25255c, &(Regs){.x[20] = pointer});
    r.s0 = 0.5f; r.s1 = 0; run(0x252544, 0x25255c, &r);
    CHECK(near_to(r.s0, 0.5f * 0.9375f * ratio) && near_to(r.s1, -2 * 0.9375f * ratio) && near_to(r.s2, 8 * 0.9375f * ratio),
          "arrow gravity %g %g %g at %g", r.s0, r.s1, r.s2, ratio);

    void *import = (void *)atan2f; memcpy(m.base + 0x1e98050, &import, 8);
    for (int i = 0; i < 4; i++) {
        const float angle = (float[]){1e-4f, 1.7e-3f, 0.3f, 2.5f}[i];
        float *q = object + 0x200; q[0] = sinf(angle / 2) * 0.6f; q[1] = 0; q[2] = sinf(angle / 2) * -0.8f; q[3] = (i & 1 ? -1 : 1) * cosf(angle / 2);
        memset(&r, 0, sizeof r); r.x[0] = (uintptr_t)q;
        run(0x1125f68, 0x1125f6c, &r);
        CHECK(fabsf(r.s0 - angle) < 1e-5f * fmaxf(angle, 0.01f) + 5e-7f, "platform turn %.9g for %.9g", r.s0, angle);
    }
    const float step = 0.8f * ratio * 2, over[] = {0, 0.1f, 100};
    for (int i = 0; i < 3; i++) {
        memset(&r, 0, sizeof r); r.s1 = 1; r.s0 = 1 + over[i]; r.s8 = step; r.x[24] = (uintptr_t)&counter; counter = -1;
        run(0x52074, 0x52054, &r);
        const float want = fminf(over[i], 2 * step) + step - 0.8f;
        CHECK(fabsf(counter - want) < 3e-5f, "emitter counter %g, not %g, at %g", counter, want, ratio);
    }
}
static uint64_t u64_at(uint64_t off) { uint64_t v; memcpy(&v, m.base + off, 8); return v; }
static void put64(uint64_t off, uint64_t v) { memcpy(m.base + off, &v, 8); }
static uint64_t pack(unsigned w, unsigned h) { return (uint64_t)h << 32 | w; }
static unsigned movz_mib(uint64_t off) { return (word_at(off) >> 5 & 0xffff) >> 4; }                     /* movz #n, lsl #16 */
static unsigned long long size_mib(uint64_t low, uint64_t high) { return ((uint64_t)(word_at(high) >> 5 & 0xffff) << 32 | (uint64_t)(word_at(low) >> 5 & 0xffff) << 16) >> 20; }

/* The game: its graphics object, system task and window, and the display-mode routine's docked branch run as patched. */
static uint8_t gfx[0x1300], task[0x600];
static uint32_t window_size[2];
static void game_applies_mode(void) {
    Regs r; memset(&r, 0, sizeof r); r.x[19] = (uintptr_t)gfx;
    run(0xf3da48, 0xf3da98, &r);
    gfx[0x11bd] = 0xff;
}
static void expect_drawn(unsigned w, unsigned h, const char *what) {
    float f[2]; memcpy(f, gfx + 0x1210, 8); uint32_t tv[2]; memcpy(tv, task + 0x4c0, 8);
    CHECK(f[0] == w && f[1] == w, "%s: screen %g, render width %g, not %u", what, f[0], f[1], w);
    CHECK(tv[0] == w && tv[1] == h, "%s: the task's size %ux%u, not %ux%u", what, tv[0], tv[1], w, h);
    CHECK(window_size[0] == w && window_size[1] == h, "%s: viewport %ux%u, not %ux%u", what, window_size[0], window_size[1], w, h);
}
static void present(void) { static uint64_t now = 5000000000; runtime_frame_step_update(now += 8000000); }
static void pick(int mode, unsigned w, unsigned h, const char *what) {
    CHECK(runtime_output_mode_set(mode), "%s refused", what);
    CHECK(runtime_output_mode() == mode, "%s: mode %d", what, runtime_output_mode());
    const uint64_t was = *(uint64_t *)(task + 0x4c0);
    present();
    CHECK((gfx[0x11bd] == 0) == (was != pack(w, h)), "%s: the mode request is %#x", what, gfx[0x11bd]);
    if (gfx[0x11bd] == 0) game_applies_mode();
    expect_drawn(w, h, what);
    CHECK(u64_at(0x1f314f0) == pack(w, h) && runtime_output_size_current() == pack(w, h), "%s: the static %#llx", what, (unsigned long long)u64_at(0x1f314f0));
    present(); CHECK(gfx[0x11bd] == 0xff, "%s: asked again although it is drawn", what);
}
/* One game frame while a pre-rendered movie plays: the game gives the task and the window the movie's size, in every
   frame (main+0xde3f34..0xde3f70), and then presents. Returns 1 if we asked for its display mode, which the game applies. */
static int movie_frame(void) {
    const uint32_t size[2] = {1920, 1080};
    code_runs(1);
    ((void (*)(void *, int, const void *))(uintptr_t)(m.base + 0xd2cdb4))(task, 0, size);
    ((void (*)(void *, int, int, unsigned, unsigned))(uintptr_t)(m.base + 0xb53c34))(window_size, 0, 0, size[0], size[1]);
    code_runs(0);
    present();
    if (gfx[0x11bd] == 0xff) return 0;
    game_applies_mode();
    return 1;
}
static int movie(int frames) { int asked = 0; for (int i = 0; i < frames; i++) asked += movie_frame(); return asked; }
/* 1030: at every present of a movie the game was asked for its mode again, so its targets were made twice a frame until
   the memory was gone. The picture is the movie's while it plays; a pick is asked for once, whatever is drawn. */
static void check_movie(void) {
    pick(OUTPUT_MODE_NATIVE_4K, 3840, 2160, "4K before the movie");
    int asked = movie(300); CHECK(!asked, "a movie of 300 frames: the game was asked for its mode %d times", asked);
    CHECK(runtime_output_mode_set(OUTPUT_MODE_720P), "a pick while the movie plays");
    asked = movie(300); CHECK(asked == 1, "a pick while the movie plays: asked %d times, not once", asked);
    gfx[0x11bd] = gfx[0x11be]; present();   /* the movie ends: the game asks for its own mode (main+0xde3940) */
    CHECK(gfx[0x11bd] == gfx[0x11be], "the game's own request at the movie's end was replaced");
    game_applies_mode(); expect_drawn(1280, 720, "after the movie");
    present(); CHECK(gfx[0x11bd] == 0xff, "asked again after the movie");
    CHECK(runtime_output_mode_set(OUTPUT_MODE_OFF), "2560x1440 after the movie"); gfx[0x11bd] = 1; present();
    CHECK(gfx[0x11bd] == 1, "the game's own request was replaced by a pick");
    gfx[0x11bd] = 0xff; present(); CHECK(gfx[0x11bd] == 0, "the pick was lost behind the game's own request");
    game_applies_mode(); expect_drawn(2560, 1440, "the pick after the game's own request");
    CHECK(runtime_output_canvas_set(2560, 1080), "the same width, another height"); present();
    CHECK(gfx[0x11bd] == 0, "another height of the same width was not asked for");
    game_applies_mode(); expect_drawn(2560, 1080, "another height of the same width");
    pick(OUTPUT_MODE_OFF, 2560, 1440, "the game's own after the movie");
}
/* The main camera's update, as patched, on a camera of the game's shape: the view at +0x28 of the singleton, its projection
   at +0x10 of that (near / far at +0x98, the ratio at +0xb0), and a 2560x1440 layer. */
static uint8_t singleton[0x208], source[0x80], layer[0x48];
static float camera_update(const char *what) {
    uint8_t *view = singleton + 0x28;
    float f[2] = {0.1f, 30000.0f}; memcpy(source + 0x6c, f, 8);
    f[0] = -1280; f[1] = -720; memcpy(layer + 0x38, f, 8); f[0] = 1280; f[1] = 720; memcpy(layer + 0x40, f, 8);
    view[0x18] = 0; memset(view + 0xa8, 0, 8);
    Regs r; memset(&r, 0, sizeof r); r.x[19] = (uintptr_t)view; r.x[20] = (uintptr_t)source; r.x[21] = (uintptr_t)layer; r.x[22] = 1;
    run(0xdb6df0, 0xdb6e24, &r);
    CHECK(view[0x18] == 1 && !memcmp(view + 0xa8, source + 0x6c, 8), "%s: near, far or the dirty mark", what);
    float ratio; memcpy(&ratio, view + 0xc0, 4); return ratio;
}
/* The pouch's Link through his camera, stretched by the present: where a point of the menu's layout ends up must be where
   the squeezed UI puts it, (x, y) of the 16:9 picture in the middle (x / f wider than 16:9, y / f below it). */
static void check_pouch(float ratio) {
    const float own = 16.0f / 9.0f, angle = 0.5235988f, shift[2] = {-0.295f, 0.125f}, f = ratio / own;
    float lens[0xc0 / 4] = {0};
    lens[0xb0 / 4] = own; lens[0xb4 / 4] = shift[0]; lens[0xb8 / 4] = shift[1];
    Regs r; memset(&r, 0, sizeof r); r.x[0] = (uintptr_t)lens; r.s0 = angle;
    run(0x9eacc8, 0xb6d230, &r);
    const float sx = f > 1 ? f : 1, sy = f < 1 ? 1 / f : 1, half = tanf(r.s0 / 2), was = tanf(angle / 2);
    CHECK(lens[0xb0 / 4] == ratio, "pouch ratio %g, not %g", lens[0xb0 / 4], ratio);
    if (ratio == own) CHECK(r.s0 == angle && lens[0xb4 / 4] == shift[0] && lens[0xb8 / 4] == shift[1], "16:9 is the game's own pouch");
    for (int i = 0; i < 4; i++) {
        const float px = i & 1 ? 0.4f : -0.3f, py = i & 2 ? 0.25f : -0.25f;   /* at depth 1 (main+0xb6d3e8's matrix) */
        const float x = px / (half * lens[0xb0 / 4]) - 2 * lens[0xb4 / 4], y = py / half - 2 * lens[0xb8 / 4];
        const float wx = (px / (was * own) - 2 * shift[0]) / sx, wy = (py / was - 2 * shift[1]) / sy;
        CHECK(fabsf(x - wx) < 0.01f && fabsf(y - wy) < 0.01f, "pouch at %g: (%g, %g), not (%g, %g)", ratio, x, y, wx, wy);
    }
}
static void check_aspect(void) {
    const float own = 16.0f / 9.0f;
    CHECK(camera_update("as shipped") == own, "the game's own ratio"); check_pouch(own);
    CHECK(runtime_aspect_ratio() > 1.77f && runtime_aspect_ratio() < 1.78f && runtime_aspect_now() == 0, "the panel starts at 16:9");
    present();   /* no camera yet */
    put64(0x1f26c30, (uintptr_t)singleton); *(uint64_t *)(singleton + 0x38) = (uintptr_t)m.base + 0x1dc3978;
    for (int i = 0; i < 4; i++) {
        const float want = (const float[]){21.0f / 9, 32.0f / 9, 1.6f, 64.0f / 27}[i];
        camera_update("before"); CHECK(runtime_aspect_set_ratio(want), "ratio %g refused", want);
        CHECK(camera_update("picked") == want, "the camera's ratio is not %g", want); check_pouch(want);
        present(); CHECK(runtime_aspect_now() == want && runtime_aspect_ratio() == want, "the picture's ratio is not %g", want);
    }
    CHECK(runtime_aspect_set_ratio(own) && runtime_aspect_now() == 0 && camera_update("16:9 again") == own, "back to 16:9"); check_pouch(own);
    CHECK(!runtime_aspect_set_ratio(0.1f) && !runtime_aspect_set_ratio(9), "a ratio outside 0.5..8");
}
static void check_canvas(int five_k) {
    const unsigned cw = five_k ? 5120 : 3840, ch = five_k ? 2880 : 2160, gpu = five_k ? 1852 : 1036, swap = five_k ? 352 : 192, more = five_k ? 1600 : 576;
    unsigned w = 0, h = 0;
    CHECK(movz_mib(0xf38f4c) == gpu && movz_mib(0x8f9530) == swap, "GPU heap %u MiB, swapchain heap %u MiB", movz_mib(0xf38f4c), movz_mib(0x8f9530));
    CHECK(size_mib(0x8f9194, 0x8f919c) == 8856 + more && size_mib(0x1220, 0x1224) == 8920 + more, "root %llu MiB, memory %llu MiB",
          size_mib(0x8f9194, 0x8f919c), size_mib(0x1220, 0x1224));
    CHECK(runtime_output_res_extra_bytes() == (uint64_t)more << 20, "the pool grows by %llu", (unsigned long long)runtime_output_res_extra_bytes());
    CHECK((word_at(0x8f990c) >> 5 & 0xffff) == cw && (word_at(0x8f9918) >> 5 & 0xffff) == ch && word_at(0x8f9940) == word_at(0x8f990c) && word_at(0x8f994c) == word_at(0x8f9918), "swapchain");
    CHECK(runtime_output_res(&w, &h) && w == cw && h == ch, "capacity %ux%u", w, h);
    const int want = 1 << OUTPUT_MODE_OFF | 1 << OUTPUT_MODE_METALFX | 1 << OUTPUT_MODE_720P | 1 << OUTPUT_MODE_720P_METALFX |
                     1 << OUTPUT_MODE_1080P | 1 << OUTPUT_MODE_1080P_METALFX | 1 << OUTPUT_MODE_NATIVE_4K |
                     1 << OUTPUT_MODE_4K_TO_5K_METALFX | (five_k ? 1 << OUTPUT_MODE_NATIVE_5K : 0);
    CHECK(runtime_output_modes() == want, "modes %#x, not %#x", runtime_output_modes(), want);   /* no second row for the game's own 2560x1440 */
    CHECK(runtime_output_native(OUTPUT_MODE_OFF, &w, &h) && w == 2560 && h == 1440 && runtime_output_mode() == OUTPUT_MODE_OFF, "the game's own size");

    /* the docked branch calls the window's viewport setter through these pointers */
    put64(0x1e90a10, (uintptr_t)m.base + 0x1f21630); put64(0x1f21630, (uintptr_t)window_size);
    put(0xb53c34, 0x29001003 /* stp w3, w4, [x0] */); put(0xb53c38, 0xd65f03c0 /* ret */);
    present();   /* no graphics yet, the static not initialised */
    CHECK(u64_at(0x1f314f0) == 0, "the static was written before the game initialised it");
    CHECK(runtime_output_mode_set(OUTPUT_MODE_720P), "a saved pick before the graphics exist");
    present();
    memset(gfx, 0, sizeof gfx); gfx[0x11be] = 1; gfx[0x11bd] = 0xff;
    put64(0x1f31520, (uintptr_t)gfx); put64(0x1f25f40, (uintptr_t)task); put64(0x1f314f0, pack(2560, 1440)); m.base[0x1f314f8] = 1;
    present(); CHECK(gfx[0x11bd] == 0xff, "handheld mode was asked to change");
    gfx[0x11be] = 0; gfx[0x11bd] = 2; present(); CHECK(gfx[0x11bd] == 2, "the game's own request was replaced");
    gfx[0x11bd] = 0xff; present(); CHECK(gfx[0x11bd] == 0, "the early pick was not applied once docked");
    game_applies_mode(); expect_drawn(1280, 720, "the early pick");
    pick(OUTPUT_MODE_1080P, 1920, 1080, "1080p"); CHECK(!mfx_output_flag && !mfx_target_flag, "MetalFX on at 1080p");
    pick(OUTPUT_MODE_1080P_METALFX, 1920, 1080, "1080p + MetalFX"); CHECK(mfx_output_flag && !mfx_target_flag, "MetalFX off at 1080p + MetalFX");
    pick(OUTPUT_MODE_OFF, 2560, 1440, "the game's own");
    pick(OUTPUT_MODE_METALFX, 2560, 1440, "the game's own + MetalFX"); CHECK(mfx_output_flag, "MetalFX off");
    pick(OUTPUT_MODE_NATIVE_4K, 3840, 2160, "4K"); CHECK(!mfx_output_flag && !mfx_target_flag, "MetalFX on at 4K");
    pick(OUTPUT_MODE_4K_TO_5K_METALFX, 3840, 2160, "4K to 5K"); CHECK(mfx_target_flag, "no 5K target");
    if (five_k) pick(OUTPUT_MODE_NATIVE_5K, 5120, 2880, "5K"); else CHECK(!runtime_output_mode_set(OUTPUT_MODE_NATIVE_5K), "5K without its heaps");
    CHECK(runtime_output_canvas_set(1600, 900) && runtime_output_mode() == -1 && !mfx_target_flag, "the window's 1600x900");
    present(); game_applies_mode(); expect_drawn(1600, 900, "the window's size");
    CHECK(!runtime_output_canvas_set(cw + 16, ch) && !runtime_output_canvas_set(320, 180), "a canvas outside 640x360..%ux%u", cw, ch);
    pick(OUTPUT_MODE_OFF, 2560, 1440, "the game's own again");
    check_movie();
}
static uint32_t fbits(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }
static float ffrom(uint32_t b) { float f; memcpy(&f, &b, 4); return f; }
static float fov_through(float game) {
    static uint8_t camera[0x100];
    memcpy(camera + 0x74, &game, 4);
    Regs r; memset(&r, 0, sizeof r); r.x[20] = (uintptr_t)camera; r.s0 = -123.0f; r.s2 = 456.0f;
    run(0xdb6de8, 0xdb6dec, &r);
    return r.s0;
}
static void check_fov(void) {
    CHECK(runtime_fov_available() == 1, "FOV available");
    CHECK(runtime_fov_scale() == 1.0 && !runtime_fov_scale_locked(), "FOV default 1x unlocked");
    /* 1x: exact bit-for-bit preservation of any word, including >2.875 rad, infinities and NaNs. */
    const uint32_t cases[] = {fbits(0.87f), fbits(0.0001f), fbits(2.875f), fbits(3.0f), fbits(100.0f), 0x80000000u,
                              0x7f800000u, 0xff800000u, 0x7fc00000u, 0x7fc12345u, 0x7fa00001u, 0x00000001u};
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
        float got = fov_through(ffrom(cases[i]));
        CHECK(fbits(got) == cases[i], "FOV 1x bit preservation: %08x != %08x", fbits(got), cases[i]);
        CHECK(word_at(DATA_PAGE + 0x4c) == cases[i], "FOV game slot recorded %08x", cases[i]);
    }
    runtime_fov_scale_set(0.8);
    CHECK(runtime_fov_scale() == 0.8 && fbits(fov_through(0.87f)) == fbits(0.87f * 0.8f), "FOV 0.8x");
    runtime_fov_scale_set(1.5);
    CHECK(runtime_fov_scale() == 1.5 && fbits(fov_through(0.87f)) == fbits(0.87f * 1.5f), "FOV 1.5x");
    CHECK(fbits(fov_through(2.5f)) == fbits(2.875f) && fbits(fov_through(INFINITY)) == fbits(2.875f), "FOV cap 2.875 rad");
    CHECK(fbits(fov_through(-INFINITY)) == fbits(-INFINITY), "FOV -inf preserved");
    CHECK(isnan(fov_through(NAN)) && isnan(fov_through(ffrom(0x7fa00001u))), "FOV NaN preserved");
    /* Invalid factors are rejected and keep the previous scale. */
    const double bad[] = {0.0, -1.0, 0.49, 2.01, NAN, INFINITY};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) {
        runtime_fov_scale_set(bad[i]);
        CHECK(runtime_fov_scale() == 1.5, "invalid FOV %g rejected", bad[i]);
    }
    runtime_fov_scale_set(1.0);
    CHECK(fbits(fov_through(3.0f)) == fbits(3.0f), "FOV reset back to 1x skips cap");
}
static void shadow_table_run(uint16_t out[5]) {
    uint8_t ctrl[0x60]; memset(ctrl, 0, sizeof ctrl);
    Regs r; memset(&r, 0, sizeof r); r.x[19] = (uintptr_t)ctrl;
    run(0xf265f8, 0xf26614, &r);
    memcpy(out, ctrl + 0x44, 10);
}
static void check_shadow(int on, int five_k) {
    uint16_t table[5]; shadow_table_run(table);
    const uint16_t shipped[5] = {480, 1080, 1080, 1440, 2048};
    const uint16_t patched[5] = {2048, 2048, 2048, 2048, 2048};
    const uint16_t *want = on ? patched : shipped;
    for (int i = 0; i < 5; i++) CHECK(table[i] == want[i], "shadow cascade[%d] = %u, want %u", i, table[i], want[i]);
    CHECK(runtime_shadow_res_available() == 1, "shadow res available");
    if (on) {
        const unsigned gpu = five_k ? 1900 : 1084, swap = five_k ? 352 : 192, more = five_k ? 1600 : 640;
        CHECK(movz_mib(0xf38f4c) == gpu && movz_mib(0x8f9530) == swap, "shadow GPU heap %u MiB, swap %u MiB", movz_mib(0xf38f4c), movz_mib(0x8f9530));
        CHECK(size_mib(0x8f9194, 0x8f919c) == 8856 + more && size_mib(0x1220, 0x1224) == 8920 + more,
              "shadow root %llu MiB, memory %llu MiB", size_mib(0x8f9194, 0x8f919c), size_mib(0x1220, 0x1224));
        CHECK(runtime_output_res_extra_bytes() == (uint64_t)more << 20, "shadow extra bytes %llu", (unsigned long long)runtime_output_res_extra_bytes());
    }
}
static float page_float(unsigned off) { float v; memcpy(&v, m.base + DATA_PAGE + off, 4); return v; }
extern void enter_after_r1(void *at, uint64_t sinfo, void *motion, void *slot_key, uint64_t seq1, void *slot_state);
__asm__(".text\n.p2align 2\n.globl _enter_after_r1\n_enter_after_r1:\n"
        "  stp x29, x30, [sp, #-64]!\n"
        "  stp x19, x23, [sp, #16]\n"
        "  stp x24, x28, [sp, #32]\n"
        "  mov x16, x0\n"
        "  mov x0,  x1\n"
        "  mov x7,  x2\n"
        "  mov x23, x2\n"
        "  mov x9,  x3\n"
        "  mov x10, x4\n"
        "  mov x12, x5\n"
        "  adr x28, 1f\n"
        "  sub sp, sp, #32\n"
        "  br  x16\n"
        "1:\n"
        "  ldp x24, x28, [sp, #32]\n"
        "  ldp x19, x23, [sp, #16]\n"
        "  ldp x29, x30, [sp], #64\n"
        "  ret\n");

typedef struct {
    _Atomic uint64_t *slot;
    uint64_t sinfo_a;
    uint64_t sinfo_b;
    _Atomic int stop;
    _Atomic uint64_t cycles;
} RecycleRaceCtx;

static void *recycle_race_writer(void *arg) {
    RecycleRaceCtx *ctx = (RecycleRaceCtx *)arg;
    uint64_t gen = 1000;
    while (!atomic_load_explicit(&ctx->stop, memory_order_acquire)) {
        /* Continuous A(tick=1) -> B(tick=0) -> A(tick=1) ABA recycle using exact botw_phys_tick.h release protocol. */
        atomic_store_explicit(&ctx->slot[1], (++gen << 1) | 1ull, memory_order_release);
        atomic_store_explicit(&ctx->slot[0], 0, memory_order_release);
        atomic_store_explicit(&ctx->slot[0], ctx->sinfo_b, memory_order_release);
        atomic_store_explicit(&ctx->slot[1], (++gen << 1) | 0ull, memory_order_release);
        atomic_store_explicit(&ctx->slot[1], (++gen << 1) | 1ull, memory_order_release);
        atomic_store_explicit(&ctx->slot[0], 0, memory_order_release);
        atomic_store_explicit(&ctx->slot[0], ctx->sinfo_a, memory_order_release);
        atomic_store_explicit(&ctx->slot[1], (++gen << 1) | 1ull, memory_order_release);
        atomic_fetch_add_explicit(&ctx->cycles, 1, memory_order_relaxed);
    }
    return NULL;
}

static void check_phys_tick(void) {
    static uint8_t world_st[0x440], world_mt[0x440], holder[0x20], motion_free[0x40], motion_constr[0x40];
    const float base_mult[6] = {0.95f, 0.96f, 0.98387f /* class 2 sentinel */, 0.97f, 0.98f, 0.99f};
    const float base_speed[6] = {0.01f, 0.02f, 0.025f /* class 2 sentinel */, 0.06f, 0.08f, 0.10f};
    const struct { uint8_t *w; uint64_t site, skip; int is_mt; } ws[2] = {
        {world_st, 0xfbfb6cu, 0xfbfbc0u, 0},
        {world_mt, 0x1450f24u, 0x1450f78u, 1},
    };
    const double rates[] = {30.0, 60.0, 120.0, 240.0, 20.0};
    const unsigned nframes[] = {30, 60, 120, 240, 20};
    const unsigned want_ticks[] = {30, 30, 30, 30, 20};
    for (int wi = 0; wi < 2; wi++) {
        uint8_t *w = ws[wi].w;
        memset(w, 0, 0x440);
        for (int c = 0; c < 6; c++) {
            float pair[2] = {base_mult[c], base_speed[c]};
            memcpy(w + 0x314 + 0x20 * c + 8, pair, 8);
        }
        uint64_t wp = (uintptr_t)w;
        memcpy(holder + 0x10, &wp, 8);
        for (unsigned ri = 0; ri < sizeof rates / sizeof *rates; ri++) {
            runtime_frame_step_pin(1000.0 / rates[ri]);
            const float pin_r = page_float(0), eff_r = pin_r > 1.0f ? 1.0f : pin_r;
            w[0x3ef] = 0; w[0x3ed] = 0; w[0x3ee] = 0;
            motion_free[0xd] = 0; motion_constr[0xd] = 0;
            unsigned wticks = 0, fticks = 0, cticks = 0;
            const uint32_t w_skip = word_at(ws[wi].skip), w_f0 = word_at(0xfc3130), w_f1 = word_at(0xfc3138),
                           w_c0 = word_at(0xfc416c), w_c1 = word_at(0xfc4174);
            code_runs(0);
            put(ws[wi].skip, BR_X28); put(0xfc3130, BR_X28); put(0xfc3138, BR_X28); put(0xfc416c, BR_X28); put(0xfc4174, BR_X28);
            code_runs(1);
            for (unsigned f = 0; f < nframes[ri]; f++) {
                uint8_t prev_w = w[0x3ef];
                Regs reg; memset(&reg, 0, sizeof reg);
                reg.x[8] = wp; reg.x[ws[wi].is_mt ? 19 : 20] = (uintptr_t)holder;
                enter(&reg, m.base + ws[wi].site);
                int wticked = w[0x3ef] != prev_w;
                if (wticked) wticks++;
                for (int c = 0; c < 6; c++) {
                    float pair[2]; memcpy(pair, w + 0x314 + 0x20 * c + 8, 8);
                    if (c == 2) {
                        CHECK(fbits(pair[0]) == fbits(base_mult[2]) && fbits(pair[1]) == fbits(base_speed[2]),
                              "world %d class 2 untouched at %g fps", wi, rates[ri]);
                    } else {
                        float wm = eff_r == 1.0f ? base_mult[c] : powf(base_mult[c], eff_r);
                        float ws_v = base_speed[c] * eff_r;
                        CHECK(near_to(pair[0], wm) && near_to(pair[1], ws_v),
                              "world %d class %d at %g fps: (%g,%g) != (%g,%g)", wi, c, rates[ri], pair[0], pair[1], wm, ws_v);
                    }
                }
                uint8_t prev_f = motion_free[0xd];
                memset(&reg, 0, sizeof reg);
                reg.x[0] = wp + 0x2b0; reg.x[7] = (uintptr_t)motion_free;
                reg.x[9] = 0x1111222233334444ull; reg.x[10] = 0x5555666677778888ull; reg.x[11] = 0x9999aaaabbbbccccull;
                reg.nzcv = 0xa0000000ull;
                enter(&reg, m.base + 0xfc3124);
                int fticked = motion_free[0xd] != prev_f;
                CHECK(fticked == wticked, "free body tick %d != world tick %d (w%d f%u)", fticked, wticked, wi, f);
                CHECK(reg.x[9] == 0x1111222233334444ull && reg.x[10] == 0x5555666677778888ull &&
                      reg.x[11] == 0x9999aaaabbbbccccull && reg.nzcv == 0xa0000000ull,
                      "free body preserved regs/nzcv");
                if (fticked) fticks++;
                uint8_t prev_c = motion_constr[0xd];
                memset(&reg, 0, sizeof reg);
                reg.x[0] = wp + 0x2b0; reg.x[23] = (uintptr_t)motion_constr;
                reg.x[9] = 0xaaaa111122223333ull; reg.x[10] = 0xbbbb444455556666ull; reg.x[11] = 0xcccc777788889999ull;
                reg.nzcv = 0x60000000ull;
                enter(&reg, m.base + 0xfc4160);
                int cticked = motion_constr[0xd] != prev_c;
                CHECK(cticked == wticked, "constr body tick %d != world tick %d (w%d f%u)", cticked, wticked, wi, f);
                CHECK(reg.x[9] == 0xaaaa111122223333ull && reg.x[10] == 0xbbbb444455556666ull &&
                      reg.x[11] == 0xcccc777788889999ull && reg.nzcv == 0x60000000ull,
                      "constr body preserved regs/nzcv");
                if (cticked) cticks++;
            }
            code_runs(0);
            put(ws[wi].skip, w_skip); put(0xfc3130, w_f0); put(0xfc3138, w_f1); put(0xfc416c, w_c0); put(0xfc4174, w_c1);
            CHECK(wticks == want_ticks[ri] && fticks == want_ticks[ri] && cticks == want_ticks[ri],
                  "world %d at %g fps: ticks w=%u f=%u c=%u, want %u", wi, rates[ri], wticks, fticks, cticks, want_ticks[ri]);
        }
    }
    motion_free[0xd] = 5;
    Regs reg; memset(&reg, 0, sizeof reg); reg.x[0] = 0xdeadbeef0000ull; reg.x[7] = (uintptr_t)motion_free;
    run2(0xfc3124, 0xfc3130, 0xfc3138, &reg);
    CHECK(motion_free[0xd] == 6, "unknown world defaults to ticking (%u)", motion_free[0xd]);

    memset(world_st, 0, 0x440);
    memset(&reg, 0, sizeof reg); reg.x[20] = (uintptr_t)world_st; reg.s0 = 0.02f; reg.s1 = 0.05f; reg.s8 = 0.25f;
    run(0x1421460, 0x1421488, &reg);
    float c2[3]; memcpy(c2, world_st + 0x360, 12);
    CHECK(near_to(c2[0], 0.05f * 0.25f) && near_to(c2[1], 0.02f * 0.02f) && near_to(c2[2], 0.08f * 0.08f),
          "class 2 update: speed=%g pos0=%g pos1=%g", c2[0], c2[1], c2[2]);

    /* 16 sequential scene-transition worlds (24 steps each at 60 Hz): old worlds become genuinely idle (>120 steps)
       and their 8 data-page veneer slots are recycled cleanly without double-scaling or falling back to 1. */
    static uint8_t many_worlds[16][0x440];
    runtime_frame_step_pin(1000.0 / 60.0);   /* ratio = 0.5 -> 30 ticks per 60 frames */
    const uint32_t w_skip_st = word_at(0xfbfbc0), w_f0 = word_at(0xfc3130), w_f1 = word_at(0xfc3138),
                   w_c0 = word_at(0xfc416c), w_c1 = word_at(0xfc4174);
    code_runs(0);
    put(0xfbfbc0, BR_X28); put(0xfc3130, BR_X28); put(0xfc3138, BR_X28); put(0xfc416c, BR_X28); put(0xfc4174, BR_X28);
    code_runs(1);
    for (int i = 0; i < 16; i++) {
        memset(many_worlds[i], 0, 0x440);
        for (int c = 0; c < 6; c++) {
            float pair[2] = {base_mult[c], base_speed[c]};
            memcpy(many_worlds[i] + 0x314 + 0x20 * c + 8, pair, 8);
        }
        uint64_t wp = (uintptr_t)many_worlds[i];
        memcpy(holder + 0x10, &wp, 8);
        unsigned wt = 0, ft = 0, ct = 0;
        motion_free[0xd] = 0; motion_constr[0xd] = 0;
        for (int f = 0; f < 24; f++) {
            uint8_t pw = many_worlds[i][0x3ef], pf = motion_free[0xd], pc = motion_constr[0xd];
            memset(&reg, 0, sizeof reg); reg.x[8] = wp; reg.x[20] = (uintptr_t)holder;
            enter(&reg, m.base + 0xfbfb6c);
            wt += (unsigned)(many_worlds[i][0x3ef] != pw);
            memset(&reg, 0, sizeof reg); reg.x[0] = wp + 0x2b0; reg.x[7] = (uintptr_t)motion_free;
            enter(&reg, m.base + 0xfc3124);
            ft += (unsigned)(motion_free[0xd] != pf);
            memset(&reg, 0, sizeof reg); reg.x[0] = wp + 0x2b0; reg.x[23] = (uintptr_t)motion_constr;
            enter(&reg, m.base + 0xfc4160);
            ct += (unsigned)(motion_constr[0xd] != pc);
        }
        CHECK(wt == 12 && ft == 12 && ct == 12, "world %d/16 at 60Hz: ticks w=%u f=%u c=%u, want 12", i + 1, wt, ft, ct);
        float c3[2]; memcpy(c3, many_worlds[i] + 0x314 + 0x20 * 3 + 8, 8);
        CHECK(near_to(c3[0], powf(base_mult[3], 0.5f)) && near_to(c3[1], base_speed[3] * 0.5f),
              "world %d/16 class 3 scaled at 60Hz", i + 1);
    }

    /* 9 simultaneously live worlds cycled round-robin at r=0.5 (60 Hz) then switched back to 30 Hz (r=1.0):
       active worlds are NEVER evicted, ZERO double-scaling occurs across all non-class-2 classes, and ALL 9
       worlds (including the 9th active world!) hit BOTH body veneers (free & constrained) via the 64-slot table. */
    static uint8_t rr_worlds[9][0x440];
    unsigned rr_wt[9] = {0}, rr_ft[9] = {0}, rr_ct[9] = {0};
    for (int w = 0; w < 9; w++) {
        memset(rr_worlds[w], 0, 0x440);
        for (int c = 0; c < 6; c++) {
            float pair[2] = {base_mult[c], base_speed[c]};
            memcpy(rr_worlds[w] + 0x314 + 0x20 * c + 8, pair, 8);
        }
    }
    motion_free[0xd] = 0; motion_constr[0xd] = 0;
    for (int round = 0; round < 20; round++) {
        for (int w = 0; w < 9; w++) {
            uint64_t wp = (uintptr_t)rr_worlds[w];
            memcpy(holder + 0x10, &wp, 8);
            uint8_t pw = rr_worlds[w][0x3ef], pf = motion_free[0xd], pc = motion_constr[0xd];
            memset(&reg, 0, sizeof reg); reg.x[8] = wp; reg.x[20] = (uintptr_t)holder;
            enter(&reg, m.base + 0xfbfb6c);
            unsigned wtick = (unsigned)(rr_worlds[w][0x3ef] != pw);
            rr_wt[w] += wtick;
            memset(&reg, 0, sizeof reg); reg.x[0] = wp + 0x2b0; reg.x[7] = (uintptr_t)motion_free;
            enter(&reg, m.base + 0xfc3124);
            unsigned ftick = (unsigned)(motion_free[0xd] != pf);
            rr_ft[w] += ftick;
            memset(&reg, 0, sizeof reg); reg.x[0] = wp + 0x2b0; reg.x[23] = (uintptr_t)motion_constr;
            enter(&reg, m.base + 0xfc4160);
            unsigned ctick = (unsigned)(motion_constr[0xd] != pc);
            rr_ct[w] += ctick;
            CHECK(ftick == wtick && ctick == wtick,
                  "rr world %d/9 round %d at 60Hz body mismatch: w=%u f=%u c=%u", w + 1, round, wtick, ftick, ctick);
            for (int c = 0; c < 6; c++) {
                if (c == 2) continue;
                float cc[2]; memcpy(cc, rr_worlds[w] + 0x314 + 0x20 * c + 8, 8);
                CHECK(near_to(cc[0], powf(base_mult[c], 0.5f)) && near_to(cc[1], base_speed[c] * 0.5f),
                      "rr world %d round %d class %d at 60Hz double-scaled: (%g,%g)", w, round, c, cc[0], cc[1]);
            }
        }
    }
    for (int w = 0; w < 9; w++)
        CHECK(rr_wt[w] == 10 && rr_ft[w] == 10 && rr_ct[w] == 10,
              "rr world %d/9 at 60Hz: w=%u f=%u c=%u, want 10", w + 1, rr_wt[w], rr_ft[w], rr_ct[w]);
    runtime_frame_step_pin(1000.0 / 30.0);   /* switch back to 30 Hz (r = 1.0) */
    memset(rr_wt, 0, sizeof rr_wt); memset(rr_ft, 0, sizeof rr_ft); memset(rr_ct, 0, sizeof rr_ct);
    for (int round = 0; round < 10; round++) {
        for (int w = 0; w < 9; w++) {
            uint64_t wp = (uintptr_t)rr_worlds[w];
            memcpy(holder + 0x10, &wp, 8);
            uint8_t pw = rr_worlds[w][0x3ef], pf = motion_free[0xd], pc = motion_constr[0xd];
            memset(&reg, 0, sizeof reg); reg.x[8] = wp; reg.x[20] = (uintptr_t)holder;
            enter(&reg, m.base + 0xfbfb6c);
            rr_wt[w] += (unsigned)(rr_worlds[w][0x3ef] != pw);
            memset(&reg, 0, sizeof reg); reg.x[0] = wp + 0x2b0; reg.x[7] = (uintptr_t)motion_free;
            enter(&reg, m.base + 0xfc3124);
            rr_ft[w] += (unsigned)(motion_free[0xd] != pf);
            memset(&reg, 0, sizeof reg); reg.x[0] = wp + 0x2b0; reg.x[23] = (uintptr_t)motion_constr;
            enter(&reg, m.base + 0xfc4160);
            rr_ct[w] += (unsigned)(motion_constr[0xd] != pc);
            for (int c = 0; c < 6; c++) {
                if (c == 2) continue;
                float cc[2]; memcpy(cc, rr_worlds[w] + 0x314 + 0x20 * c + 8, 8);
                CHECK(near_to(cc[0], base_mult[c]) && near_to(cc[1], base_speed[c]),
                      "rr world %d round %d class %d at 30Hz restore: (%g,%g)", w, round, c, cc[0], cc[1]);
            }
        }
    }
    for (int w = 0; w < 9; w++)
        CHECK(rr_wt[w] == 10 && rr_ft[w] == 10 && rr_ct[w] == 10,
              "rr world %d/9 at 30Hz: w=%u f=%u c=%u, want 10", w + 1, rr_wt[w], rr_ft[w], rr_ct[w]);
    runtime_frame_step_pin(1000.0 / 60.0);

    /* Same-address recreation after idle step gap (>120 steps by another world) resets phase cleanly,
       and a paused (non-recreated) world after idle gap resets phase without double-scaling its classes. */
    uint8_t *reuse = many_worlds[14], *other = many_worlds[15];
    uint64_t wp_reuse = (uintptr_t)reuse, wp_other = (uintptr_t)other;
    memset(reuse, 0, 0x440);
    for (int c = 0; c < 6; c++) { float pair[2] = {base_mult[c], base_speed[c]}; memcpy(reuse + 0x314 + 0x20 * c + 8, pair, 8); }
    memcpy(holder + 0x10, &wp_reuse, 8);
    memset(&reg, 0, sizeof reg); reg.x[8] = wp_reuse; reg.x[20] = (uintptr_t)holder;
    enter(&reg, m.base + 0xfbfb6c);   /* step 1 at 60 Hz: frames = 0.5, tick = 0 */
    CHECK(reuse[0x3ef] == 0, "reuse initial step at 60Hz did not tick (%u)", reuse[0x3ef]);
    memcpy(holder + 0x10, &wp_other, 8);
    for (int f = 0; f < 130; f++) {
        memset(&reg, 0, sizeof reg); reg.x[8] = wp_other; reg.x[20] = (uintptr_t)holder;
        enter(&reg, m.base + 0xfbfb6c);
    }
    /* Case A: paused world returns after >120 steps (classes still hold scaled values -> phase reset, no double-scale). */
    memcpy(holder + 0x10, &wp_reuse, 8);
    memset(&reg, 0, sizeof reg); reg.x[8] = wp_reuse; reg.x[20] = (uintptr_t)holder;
    enter(&reg, m.base + 0xfbfb6c);   /* phase reset -> frames = 0.5 -> tick = 0 */
    CHECK(reuse[0x3ef] == 0, "paused world after idle gap reset phase (w=%u)", reuse[0x3ef]);
    float c3_paused[2]; memcpy(c3_paused, reuse + 0x314 + 0x20 * 3 + 8, 8);
    CHECK(near_to(c3_paused[0], powf(base_mult[3], 0.5f)) && near_to(c3_paused[1], base_speed[3] * 0.5f),
          "paused world not double-scaled: (%g,%g)", c3_paused[0], c3_paused[1]);
    /* Case B: recreated world at the exact same address (constructor rewrites unscaled defaults -> phase reset + scaled once). */
    for (int c = 0; c < 6; c++) { float pair[2] = {base_mult[c], base_speed[c]}; memcpy(reuse + 0x314 + 0x20 * c + 8, pair, 8); }
    reuse[0x3ef] = 0;
    memset(&reg, 0, sizeof reg); reg.x[8] = wp_reuse; reg.x[20] = (uintptr_t)holder;
    enter(&reg, m.base + 0xfbfb6c);   /* recreated detected -> phase reset -> frames = 0.5 -> tick = 0 */
    CHECK(reuse[0x3ef] == 0, "recreated same-address world reset phase (w=%u)", reuse[0x3ef]);
    float c3_recreated[2]; memcpy(c3_recreated, reuse + 0x314 + 0x20 * 3 + 8, 8);
    CHECK(near_to(c3_recreated[0], powf(base_mult[3], 0.5f)) && near_to(c3_recreated[1], base_speed[3] * 0.5f),
          "recreated same-address world scaled once: (%g,%g)", c3_recreated[0], c3_recreated[1]);

    /* Dynamic framerate switching on one live world (already holding an active veneer slot): 30 -> 60 -> 120 -> 30 Hz. */
    const double seq_hz[] = {30.0, 60.0, 120.0, 30.0};
    const unsigned seq_n[] = {30, 60, 120, 30};
    uint8_t *dyn = other;
    uint64_t wp_dyn = wp_other;
    memset(dyn, 0, 0x440);
    for (int c = 0; c < 6; c++) { float pair[2] = {base_mult[c], base_speed[c]}; memcpy(dyn + 0x314 + 0x20 * c + 8, pair, 8); }
    memcpy(holder + 0x10, &wp_dyn, 8);
    for (unsigned si = 0; si < 4; si++) {
        runtime_frame_step_pin(1000.0 / seq_hz[si]);
        const float pr = page_float(0), er = pr > 1.0f ? 1.0f : pr;
        unsigned wt = 0, ft = 0;
        dyn[0x3ef] = 0; motion_free[0xd] = 0;
        for (unsigned f = 0; f < seq_n[si]; f++) {
            uint8_t pw = dyn[0x3ef], pf = motion_free[0xd];
            memset(&reg, 0, sizeof reg); reg.x[8] = wp_dyn; reg.x[20] = (uintptr_t)holder;
            enter(&reg, m.base + 0xfbfb6c);
            wt += (unsigned)(dyn[0x3ef] != pw);
            memset(&reg, 0, sizeof reg); reg.x[0] = wp_dyn + 0x2b0; reg.x[7] = (uintptr_t)motion_free;
            enter(&reg, m.base + 0xfc3124);
            ft += (unsigned)(motion_free[0xd] != pf);
        }
        CHECK(wt == 30 && ft == 30, "dynamic switch step %u (%gHz): w=%u f=%u", si, seq_hz[si], wt, ft);
        float c3_dyn[2]; memcpy(c3_dyn, dyn + 0x314 + 0x20 * 3 + 8, 8);
        float wm = er == 1.0f ? base_mult[3] : powf(base_mult[3], er), ws_v = base_speed[3] * er;
        CHECK(near_to(c3_dyn[0], wm) && near_to(c3_dyn[1], ws_v),
              "dynamic switch step %u (%gHz) class 3: (%g,%g) != (%g,%g)", si, seq_hz[si], c3_dyn[0], c3_dyn[1], wm, ws_v);
    }

    /* Deterministic 64-slot eviction + reactivation regression:
       Evict an idle scaled world from all 64 slots of g_botw_phys_worlds[] by filling all 64 slots with 64 other worlds,
       then reactivate it at 60 Hz, 120 Hz, and 30 Hz (and repeat eviction once more). Its sleep/deactivation floats must
       NEVER be double-halved, must rescale from saved originals at 120 Hz, and must restore exact originals at 30 Hz.
       Also verify a recreated world at an evicted address (fresh unscaled floats) scales once cleanly. */
    static uint8_t evict_worlds[65][0x440];
    for (int i = 0; i < 65; i++) {
        memset(evict_worlds[i], 0, 0x440);
        for (int c = 0; c < 6; c++) {
            float pair[2] = {base_mult[c], base_speed[c]};
            memcpy(evict_worlds[i] + 0x314 + 0x20 * c + 8, pair, 8);
        }
    }
    runtime_frame_step_pin(1000.0 / 60.0);   /* r = 0.5 */
    for (int cycle = 0; cycle < 2; cycle++) {
        uint64_t wp0 = (uintptr_t)evict_worlds[0];
        memcpy(holder + 0x10, &wp0, 8);
        for (int f = 0; f < 2; f++) {
            memset(&reg, 0, sizeof reg); reg.x[8] = wp0; reg.x[20] = (uintptr_t)holder;
            enter(&reg, m.base + 0xfbfb6c);
        }
        for (int c = 0; c < 6; c++) {
            if (c == 2) continue;
            float pair[2]; memcpy(pair, evict_worlds[0] + 0x314 + 0x20 * c + 8, 8);
            CHECK(near_to(pair[0], powf(base_mult[c], 0.5f)) && near_to(pair[1], base_speed[c] * 0.5f),
                  "evict cycle %d pre-evict class %d: (%g,%g)", cycle, c, pair[0], pair[1]);
        }
        /* Age evict_worlds[0] (and all prior worlds) past BOTW_PHYS_STALE_STEPS (120) via evict_worlds[1]. */
        uint64_t wp1 = (uintptr_t)evict_worlds[1];
        memcpy(holder + 0x10, &wp1, 8);
        for (int f = 0; f < 125; f++) {
            memset(&reg, 0, sizeof reg); reg.x[8] = wp1; reg.x[20] = (uintptr_t)holder;
            enter(&reg, m.base + 0xfbfb6c);
        }
        /* Fill all 64 software slots with evict_worlds[1..64], deterministically evicting evict_worlds[0]. */
        for (int i = 2; i < 65; i++) {
            uint64_t wpi = (uintptr_t)evict_worlds[i];
            memcpy(holder + 0x10, &wpi, 8);
            memset(&reg, 0, sizeof reg); reg.x[8] = wpi; reg.x[20] = (uintptr_t)holder;
            enter(&reg, m.base + 0xfbfb6c);
        }
        /* Age evict_worlds[1..63] past stale threshold via evict_worlds[64] so evict_worlds[0] can re-enter a slot. */
        uint64_t wp64 = (uintptr_t)evict_worlds[64];
        memcpy(holder + 0x10, &wp64, 8);
        for (int f = 0; f < 125; f++) {
            memset(&reg, 0, sizeof reg); reg.x[8] = wp64; reg.x[20] = (uintptr_t)holder;
            enter(&reg, m.base + 0xfbfb6c);
        }
        /* Reactivate evict_worlds[0] at 60 Hz (r = 0.5): MUST NOT double-halve sleep speed or re-root multiplier! */
        memcpy(holder + 0x10, &wp0, 8);
        unsigned wt = 0, ft = 0, ct = 0;
        evict_worlds[0][0x3ef] = 0; motion_free[0xd] = 0; motion_constr[0xd] = 0;
        for (int f = 0; f < 24; f++) {
            uint8_t pw = evict_worlds[0][0x3ef], pf = motion_free[0xd], pc = motion_constr[0xd];
            memset(&reg, 0, sizeof reg); reg.x[8] = wp0; reg.x[20] = (uintptr_t)holder;
            enter(&reg, m.base + 0xfbfb6c);
            wt += (unsigned)(evict_worlds[0][0x3ef] != pw);
            memset(&reg, 0, sizeof reg); reg.x[0] = wp0 + 0x2b0; reg.x[7] = (uintptr_t)motion_free;
            enter(&reg, m.base + 0xfc3124);
            ft += (unsigned)(motion_free[0xd] != pf);
            memset(&reg, 0, sizeof reg); reg.x[0] = wp0 + 0x2b0; reg.x[23] = (uintptr_t)motion_constr;
            enter(&reg, m.base + 0xfc4160);
            ct += (unsigned)(motion_constr[0xd] != pc);
        }
        CHECK(wt == 12 && ft == 12 && ct == 12,
              "evict cycle %d reactivated 60Hz ticks: w=%u f=%u c=%u, want 12", cycle, wt, ft, ct);
        for (int c = 0; c < 6; c++) {
            float pair[2]; memcpy(pair, evict_worlds[0] + 0x314 + 0x20 * c + 8, 8);
            if (c == 2) {
                CHECK(fbits(pair[0]) == fbits(base_mult[2]) && fbits(pair[1]) == fbits(base_speed[2]),
                      "evict cycle %d reactivated class 2 untouched", cycle);
            } else {
                CHECK(near_to(pair[0], powf(base_mult[c], 0.5f)) && near_to(pair[1], base_speed[c] * 0.5f),
                      "evict cycle %d reactivated class %d double-scaled: (%g,%g) != (%g,%g)",
                      cycle, c, pair[0], pair[1], powf(base_mult[c], 0.5f), base_speed[c] * 0.5f);
            }
        }
    }
    /* Rescale reactivated evict_worlds[0] to 120 Hz (r = 0.25) and then restore at 30 Hz (r = 1.0): must use saved originals. */
    {
        uint64_t wp0 = (uintptr_t)evict_worlds[0];
        memcpy(holder + 0x10, &wp0, 8);
        runtime_frame_step_pin(1000.0 / 120.0);
        memset(&reg, 0, sizeof reg); reg.x[8] = wp0; reg.x[20] = (uintptr_t)holder;
        enter(&reg, m.base + 0xfbfb6c);
        for (int c = 0; c < 6; c++) {
            if (c == 2) continue;
            float pair[2]; memcpy(pair, evict_worlds[0] + 0x314 + 0x20 * c + 8, 8);
            CHECK(near_to(pair[0], powf(base_mult[c], 0.25f)) && near_to(pair[1], base_speed[c] * 0.25f),
                  "evicted->reactivated 120Hz class %d: (%g,%g) != (%g,%g)",
                  c, pair[0], pair[1], powf(base_mult[c], 0.25f), base_speed[c] * 0.25f);
        }
        runtime_frame_step_pin(1000.0 / 30.0);
        memset(&reg, 0, sizeof reg); reg.x[8] = wp0; reg.x[20] = (uintptr_t)holder;
        enter(&reg, m.base + 0xfbfb6c);
        for (int c = 0; c < 6; c++) {
            if (c == 2) continue;
            float pair[2]; memcpy(pair, evict_worlds[0] + 0x314 + 0x20 * c + 8, 8);
            CHECK(near_to(pair[0], base_mult[c]) && near_to(pair[1], base_speed[c]),
                  "evicted->reactivated 30Hz restore class %d: (%g,%g) != (%g,%g)",
                  c, pair[0], pair[1], base_mult[c], base_speed[c]);
        }
        /* Recreated world at evicted address evict_worlds[1] (fresh unscaled defaults): scales once cleanly at 60 Hz. */
        for (int c = 0; c < 6; c++) {
            float pair[2] = {base_mult[c], base_speed[c]};
            memcpy(evict_worlds[1] + 0x314 + 0x20 * c + 8, pair, 8);
        }
        uint64_t wp1 = (uintptr_t)evict_worlds[1];
        memcpy(holder + 0x10, &wp1, 8);
        runtime_frame_step_pin(1000.0 / 60.0);
        memset(&reg, 0, sizeof reg); reg.x[8] = wp1; reg.x[20] = (uintptr_t)holder;
        enter(&reg, m.base + 0xfbfb6c);
        for (int c = 0; c < 6; c++) {
            if (c == 2) continue;
            float pair[2]; memcpy(pair, evict_worlds[1] + 0x314 + 0x20 * c + 8, 8);
            CHECK(near_to(pair[0], powf(base_mult[c], 0.5f)) && near_to(pair[1], base_speed[c] * 0.5f),
                  "recreated-after-evict class %d: (%g,%g) != (%g,%g)",
                  c, pair[0], pair[1], powf(base_mult[c], 0.5f), base_speed[c] * 0.5f);
        }
    }

    /* 576-world full-evicted-table overflow + oldest reactivation regression:
       Step 576 distinct worlds at 60 Hz so the 64-slot active table AND 512-slot inline evicted table fill and grow,
       then reactivate world[0] (the very oldest evicted world): take-before-save + dynamic growth MUST preserve its
       originals (sleep_speed stays 0.5x, NEVER 0.25x, and 30 Hz restores exact originals). */
    {
        enum { N_MANY = 576 };
        uint8_t (*many)[0x440] = (uint8_t (*)[0x440])calloc(N_MANY, 0x440);
        CHECK(many != NULL, "calloc 576 worlds");
        for (int i = 0; i < N_MANY; i++) {
            for (int c = 0; c < 6; c++) {
                float pair[2] = {base_mult[c], base_speed[c]};
                memcpy(many[i] + 0x314 + 0x20 * c + 8, pair, 8);
            }
        }
        runtime_frame_step_pin(1000.0 / 60.0);
        for (int i = 0; i < N_MANY; i++) {
            uint64_t wp = (uintptr_t)many[i];
            memcpy(holder + 0x10, &wp, 8);
            /* Step 121 times on every 64th boundary so prior batch ages past BOTW_PHYS_STALE_STEPS. */
            int reps = (i > 0 && (i % 64) == 0) ? 122 : 1;
            for (int s = 0; s < reps; s++) {
                memset(&reg, 0, sizeof reg); reg.x[8] = wp; reg.x[20] = (uintptr_t)holder;
                enter(&reg, m.base + 0xfbfb6c);
            }
        }
        /* Age the final batch via many[N_MANY - 1], then reactivate oldest evicted many[0]. */
        uint64_t wp_last = (uintptr_t)many[N_MANY - 1];
        memcpy(holder + 0x10, &wp_last, 8);
        for (int s = 0; s < 122; s++) {
            memset(&reg, 0, sizeof reg); reg.x[8] = wp_last; reg.x[20] = (uintptr_t)holder;
            enter(&reg, m.base + 0xfbfb6c);
        }
        uint64_t wp0 = (uintptr_t)many[0];
        memcpy(holder + 0x10, &wp0, 8);
        memset(&reg, 0, sizeof reg); reg.x[8] = wp0; reg.x[20] = (uintptr_t)holder;
        enter(&reg, m.base + 0xfbfb6c);
        for (int c = 0; c < 6; c++) {
            if (c == 2) continue;
            float pair[2]; memcpy(pair, many[0] + 0x314 + 0x20 * c + 8, 8);
            CHECK(near_to(pair[0], powf(base_mult[c], 0.5f)) && near_to(pair[1], base_speed[c] * 0.5f),
                  "576-world oldest reactivated class %d: (%g,%g) != (%g,%g)",
                  c, pair[0], pair[1], powf(base_mult[c], 0.5f), base_speed[c] * 0.5f);
        }
        runtime_frame_step_pin(1000.0 / 30.0);
        memset(&reg, 0, sizeof reg); reg.x[8] = wp0; reg.x[20] = (uintptr_t)holder;
        enter(&reg, m.base + 0xfbfb6c);
        for (int c = 0; c < 6; c++) {
            if (c == 2) continue;
            float pair[2]; memcpy(pair, many[0] + 0x314 + 0x20 * c + 8, 8);
            CHECK(near_to(pair[0], base_mult[c]) && near_to(pair[1], base_speed[c]),
                  "576-world oldest 30Hz restore class %d: (%g,%g) != (%g,%g)",
                  c, pair[0], pair[1], base_mult[c], base_speed[c]);
        }
        free(many);
    }

    /* 64-slot body veneer traversal + deterministic & concurrent A -> B -> A ABA recycle proofs:
       1. data_page+0x80 holds a 16-byte aligned pointer to the 64-slot table; cleared slots 0..62 must not
          truncate traversal to slot 63 (the 64th slot).
       2. Deterministic ABA probe: entering the real veneer mid-read with stale seq1=(100<<1)|0 while slot 0
          has recycled A -> B -> A to {key=sinfo_a, state=(102<<1)|0} MUST reject via seq1 != seq2 and run orig_ldrb.
       3. Concurrent 50,000-read pthread stress against continuous A(tick=1) -> B(tick=0) -> A(tick=1) ABA recycles
          MUST observe 0 torn reads across both BODY_FREE and BODY_CONSTR. */
    uint64_t tbl_ptr = atomic_load_explicit((_Atomic uint64_t *)(void *)(m.base + DATA_PAGE + 0x80), memory_order_acquire);
    CHECK(tbl_ptr != 0 && (tbl_ptr & 15u) == 0, "64-slot table pointer at data_page+0x80 aligned (%#llx)", (unsigned long long)tbl_ptr);
    _Atomic uint64_t *tbl = (_Atomic uint64_t *)(uintptr_t)tbl_ptr;
    uint64_t saved_tbl[128];
    for (int i = 0; i < 128; i++) saved_tbl[i] = atomic_load_explicit(&tbl[i], memory_order_relaxed);
    const uint64_t sinfo_a = 0x11112222333302b0ull, sinfo_b = 0x44445555666602b0ull;
    for (int s = 0; s < 64; s++) {
        atomic_store_explicit(&tbl[2 * s + 1], ((uint64_t)(s + 1) << 1) | 1ull, memory_order_release);
        atomic_store_explicit(&tbl[2 * s + 0], 0, memory_order_release);
    }
    atomic_store_explicit(&tbl[2 * 63 + 0], sinfo_a, memory_order_release);
    atomic_store_explicit(&tbl[2 * 63 + 1], (100ull << 1) | 0ull, memory_order_release);
    motion_free[0xd] = 7; motion_constr[0xd] = 9;
    memset(&reg, 0, sizeof reg); reg.x[0] = sinfo_a; reg.x[7] = (uintptr_t)motion_free;
    enter(&reg, m.base + 0xfc3124);
    memset(&reg, 0, sizeof reg); reg.x[0] = sinfo_a; reg.x[23] = (uintptr_t)motion_constr;
    enter(&reg, m.base + 0xfc4160);
    CHECK(motion_free[0xd] == 7 && motion_constr[0xd] == 9,
          "body veneers traverse 63 zero slots to 64th slot (f=%u c=%u)", motion_free[0xd], motion_constr[0xd]);

    /* Deterministic A -> B -> A ABA probe on BOTH real patched body veneers (at v + 0x38, right after R1). */
    atomic_store_explicit(&tbl[2 * 63 + 1], (101ull << 1) | 1ull, memory_order_release);
    atomic_store_explicit(&tbl[2 * 63 + 0], 0, memory_order_release);
    atomic_store_explicit(&tbl[0], sinfo_a, memory_order_release);
    atomic_store_explicit(&tbl[1], (100ull << 1) | 0ull, memory_order_release);
    /* Control: matching generation (seq1 == seq2 == (100<<1)|0, key == sinfo_a) skips cleanly. */
    motion_free[0xd] = 10; motion_constr[0xd] = 20;
    enter_after_r1(m.base + BLOCK + 408 + 0x38, sinfo_a, motion_free, (void *)&tbl[0], (100ull << 1) | 0ull, (void *)&tbl[1]);
    enter_after_r1(m.base + BLOCK + 516 + 0x38, sinfo_a, motion_constr, (void *)&tbl[0], (100ull << 1) | 0ull, (void *)&tbl[1]);
    CHECK(motion_free[0xd] == 10 && motion_constr[0xd] == 20,
          "deterministic seqlock control skips (f=%u c=%u)", motion_free[0xd], motion_constr[0xd]);
    /* ABA: slot recycled A -> B(gen 100, tick 0) -> A(gen 102, tick 0); stale seq1=(100<<1)|0 vs live seq2=(102<<1)|0
       MUST reject even though key == sinfo_a and tick == 0! */
    atomic_store_explicit(&tbl[1], (102ull << 1) | 0ull, memory_order_release);
    enter_after_r1(m.base + BLOCK + 408 + 0x38, sinfo_a, motion_free, (void *)&tbl[0], (100ull << 1) | 0ull, (void *)&tbl[1]);
    enter_after_r1(m.base + BLOCK + 516 + 0x38, sinfo_a, motion_constr, (void *)&tbl[0], (100ull << 1) | 0ull, (void *)&tbl[1]);
    CHECK(motion_free[0xd] == 11 && motion_constr[0xd] == 21,
          "deterministic A->B->A ABA probe rejected stale gen (f=%u c=%u)", motion_free[0xd], motion_constr[0xd]);

    /* Concurrent continuous A(tick=1) -> B(tick=0) -> A(tick=1) ABA recycle stress test. */
    atomic_store_explicit(&tbl[0], sinfo_a, memory_order_release);
    atomic_store_explicit(&tbl[1], (999ull << 1) | 1ull, memory_order_release);
    RecycleRaceCtx rctx = {.slot = &tbl[0], .sinfo_a = sinfo_a, .sinfo_b = sinfo_b, .stop = 0, .cycles = 0};
    pthread_t rthr;
    unsigned torn_free = 0, torn_constr = 0;
    if (pthread_create(&rthr, NULL, recycle_race_writer, &rctx) == 0) {
        while (!atomic_load_explicit(&rctx.cycles, memory_order_relaxed)) sched_yield();   /* a busy Mac starts it late */
        for (int iter = 0; iter < 50000; iter++) {
            uint8_t pf = motion_free[0xd], pc = motion_constr[0xd];
            memset(&reg, 0, sizeof reg); reg.x[0] = sinfo_a; reg.x[7] = (uintptr_t)motion_free;
            enter(&reg, m.base + 0xfc3124);
            if (motion_free[0xd] == pf) torn_free++;
            memset(&reg, 0, sizeof reg); reg.x[0] = sinfo_a; reg.x[23] = (uintptr_t)motion_constr;
            enter(&reg, m.base + 0xfc4160);
            if (motion_constr[0xd] == pc) torn_constr++;
        }
        atomic_store_explicit(&rctx.stop, 1, memory_order_release);
        pthread_join(rthr, NULL);
    } else {
        CHECK(0, "pthread_create recycle_race_writer failed");
    }
    CHECK(torn_free == 0 && torn_constr == 0 && atomic_load_explicit(&rctx.cycles, memory_order_relaxed) > 0,
          "concurrent A->B->A ABA stress: free=%u constr=%u cycles=%llu",
          torn_free, torn_constr, (unsigned long long)atomic_load_explicit(&rctx.cycles, memory_order_relaxed));
    for (int i = 0; i < 128; i++) atomic_store_explicit(&tbl[i], saved_tbl[i], memory_order_release);

    code_runs(0);
    put(0xfbfbc0, w_skip_st); put(0xfc3130, w_f0); put(0xfc3138, w_f1); put(0xfc416c, w_c0); put(0xfc4174, w_c1);
    runtime_frame_step_pin(0);
}

static _Atomic int g_movie_reader_stop;
static _Atomic unsigned g_movie_reader_bad;
static void *movie_fps_reader(void *arg) {
    (void)arg;
    while (!atomic_load_explicit(&g_movie_reader_stop, memory_order_acquire)) {
        int v = runtime_game_fps_limit();
        if (v != 0 && v != 30) { atomic_fetch_add_explicit(&g_movie_reader_bad, 1, memory_order_relaxed); break; }
    }
    return NULL;
}

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "patch";
    uint8_t *image = mmap(NULL, SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (image == MAP_FAILED) { perror("mmap"); return 4; }
    m = (Module){.name = "main", .base = image, .size = SIZE, .file_size = FILE_SIZE, .text_end = TEXT_END, .ro_off = RO_OFF,
                 .data_off = DATA_OFF, .patch_off = PATCH_OFF, .key_off = KEY_OFF};
    for (unsigned i = 0; i < sizeof SITES / sizeof *SITES; i++) put(SITES[i].off, SITES[i].word);
    if (!strcmp(mode, "mismatch")) put(strtoul(argv[2], NULL, 16), 0x12345678);
    if (!strcmp(mode, "tail-in-use")) m.base[BLOCK + strtoul(argv[2], NULL, 10)] = 1;
    if (!strcmp(mode, "movie-fps")) {
        CHECK(runtime_game_fps_limit() == 0, "movie fps limit before patches: %d", runtime_game_fps_limit());
    }
    runtime_game_patches(&m);
    unsigned changed = 0;
    for (unsigned i = 0; i < sizeof SITES / sizeof *SITES; i++) if (word_at(SITES[i].off) != SITES[i].word) { changed++; printf("changed main+%#x\n", SITES[i].off); }
    if (!strcmp(mode, "patch")) {
        CHECK(changed == 19 + 9 + 13 + 1, "%u words changed", changed);
        CHECK(near_to(page_float(0), 0.5f), "the first frames' ratio is %g", page_float(0));
        const float ratios[] = {0.5f, 0.23f, 0.3f, 0.6f, 1.0f, 1.7f};
        for (unsigned i = 0; i < sizeof ratios / sizeof *ratios; i++) { runtime_frame_step_pin(ratios[i] / 30 * 1000); run_all(roundf(ratios[i] / 30 * 1e6f) / 1e6f * 30); }
        runtime_frame_step_pin(0);
        /* the mean of the last five presents; a 40 ms hitch counts, 200 ms is cut to 1/15 s, a 0.3 s gap starts again */
        uint64_t now = 1000000000; runtime_frame_step_update(now);
        for (int i = 0; i < 12; i++) runtime_frame_step_update(now += i & 1 ? 6000000 : 10000000);
        CHECK(fabsf(page_float(4) - 0.0076f) < 1e-6f || fabsf(page_float(4) - 0.0084f) < 1e-6f, "mean step %g", page_float(4));
        for (int i = 0; i < 5; i++) runtime_frame_step_update(now += 200000000);
        CHECK(fabsf(page_float(4) - 1.0f / 15) < 1e-6f, "hitch %g", page_float(4));
        runtime_frame_step_update(now += 300000000); runtime_frame_step_update(now += 8000000);
        CHECK(fabsf(page_float(4) - 0.008f) < 1e-6f, "after a gap %g", page_float(4));
        check_fov();
        check_shadow(0, 0);
        CHECK(!runtime_shadow_res_locked() && runtime_shadow_res_saved() == 0, "shadow default unlocked/off");
        runtime_shadow_res_save(2048);
        CHECK(runtime_shadow_res_saved() == 2048 && !strcmp(last_saved_name, "shadows.txt") && !strcmp(last_saved_word, "2048"), "shadow save 2048");
        runtime_shadow_res_save(0);
        CHECK(runtime_shadow_res_saved() == 0 && !strcmp(last_saved_word, "off"), "shadow save off");
        check_phys_tick();
        check_canvas(0);   /* last: it presents frames */
        check_aspect();
    } else if (!strcmp(mode, "shadow-on")) {
        CHECK(changed == 19 + 9 + 13 + 1 + 4, "shadow-on: %u words changed", changed);
        check_shadow(1, 0);
        printf("shadow-on locked=%d saved=%d\n", runtime_shadow_res_locked(), runtime_shadow_res_saved());
        /* Toggling off saves next launch as off without altering this run's patched cascade table. */
        runtime_shadow_res_save(0);
        CHECK(runtime_shadow_res_saved() == 0 && !strcmp(last_saved_name, "shadows.txt") && !strcmp(last_saved_word, "off"), "shadow toggle off saves off");
        check_shadow(1, 0);
    } else if (!strcmp(mode, "shadow-on-5k")) {
        CHECK(changed == 19 + 14 + 13 + 1 + 4, "shadow-on-5k: %u words changed", changed);
        check_shadow(1, 1);
    } else if (!strcmp(mode, "shadow-off")) {
        check_shadow(0, 0);
        printf("shadow-off changed=%u locked=%d saved=%d\n", changed, runtime_shadow_res_locked(), runtime_shadow_res_saved());
    } else if (!strcmp(mode, "fov-start")) {
        const float want = (float)runtime_fov_scale();
        CHECK(runtime_fov_available() == 1, "FOV available at start");
        CHECK(fabsf(fov_through(0.87f) - 0.87f * want) < 1e-6f, "FOV start scale %g", want);
        printf("fov-start scale=%g locked=%d\n", runtime_fov_scale(), runtime_fov_scale_locked());
        /* Toggle live and reset back to 1.0x without restart. */
        runtime_fov_scale_set(1.4);
        CHECK(runtime_fov_scale() == 1.4 && fbits(fov_through(0.87f)) == fbits(0.87f * 1.4f), "FOV live toggle 1.4x");
        runtime_fov_scale_set(1.0);
        CHECK(runtime_fov_scale() == 1.0 && fbits(fov_through(3.0f)) == fbits(3.0f), "FOV live reset 1x");
    } else if (!strcmp(mode, "movie-fps")) {
        enum { MOVIE_WORD = 0x1f51f30 };
        CHECK(runtime_game_fps_limit() == 0, "movie fps limit with null singleton: %d", runtime_game_fps_limit());
        put64(MOVIE_WORD, 0x1234567890abcdefULL);
        int active = runtime_game_fps_limit();
        /* Concurrent reader check (present thread + background FPS board thread). */
        pthread_t mthr;
        if (pthread_create(&mthr, NULL, movie_fps_reader, NULL) == 0) {
            for (int i = 0; i < 2000; i++) {
                atomic_store_explicit((_Atomic uint64_t *)(void *)(m.base + MOVIE_WORD),
                                      (i & 1) ? 0x1234567890abcdefULL : 0ULL, memory_order_relaxed);
                int v = runtime_game_fps_limit();
                CHECK(v == 0 || v == 30, "concurrent movie fps limit invalid: %d", v);
            }
            atomic_store_explicit(&g_movie_reader_stop, 1, memory_order_release);
            pthread_join(mthr, NULL);
            CHECK(atomic_load_explicit(&g_movie_reader_bad, memory_order_relaxed) == 0, "concurrent movie fps reader error");
        } else {
            CHECK(0, "pthread_create movie_fps_reader failed");
        }
        put64(MOVIE_WORD, 0);
        int cleared = runtime_game_fps_limit();
        printf("movie-fps active=%d cleared=%d\n", active, cleared);
    } else if (!strcmp(mode, "5k")) check_canvas(1);
    else printf("%u words changed\n", changed);
    printf("%u failures; %s\n", failures, mode);
    return failures != 0;
}
