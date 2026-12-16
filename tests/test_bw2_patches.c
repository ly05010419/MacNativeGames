/* Breath of the Wild NS2's game-code patches (games/totk/runtime/bw2_patches.h, through game_patches_ns2.c with
   GAME_BOTW2): patch a module image laid out as the verified NS2 main that holds the verified words at every site, then
   run the patched code: each site is entered with the registers the game has there and left at a "br x28" put on the
   first word after it. argv[1]: patch (default), as-shipped (the caller sets TOTK_REALTIME=0), or one of the switches'
   names (the caller sets it to 0), mismatch (one word differs), tail-in-use. */
#include "runtime.h"
#include "game_patches.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>

_Noreturn void runtime_fail(const char *message) { printf("runtime_fail: %s\n", message); exit(3); }
void *runtime_symbol(const char *name) { (void)name; return NULL; }
void dm_gfx_set_flag(const char *name, int v) { (void)name; (void)v; }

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
};
static Module m;
static uint32_t word_at(uint64_t off) { uint32_t w; memcpy(&w, m.base + off, 4); return w; }
static void put(uint64_t off, uint32_t w) { memcpy(m.base + off, &w, 4); }

/* Enter main+off with x[0..28] and d8 / d9 / s0 / s1 as given; leave at a br x28. */
typedef struct { uint64_t x[29]; float s0, s1, s2, s8, s9; } Regs;
extern void enter(Regs *r, void *at);
__asm__(".text\n.p2align 2\n.globl _enter\n_enter:\n"
        "  stp x29, x30, [sp, #-176]!\n  stp x19, x20, [sp, #16]\n  stp x21, x22, [sp, #32]\n  stp x23, x24, [sp, #48]\n"
        "  stp x25, x26, [sp, #64]\n  stp x27, x28, [sp, #80]\n  stp d8, d9, [sp, #96]\n  str x0, [sp, #112]\n  mov x16, x1\n"
        "  mov x17, x0\n  ldp s0, s1, [x17, #232]\n  ldp s2, s8, [x17, #240]\n  ldr s9, [x17, #248]\n"
        "  ldr x8, [x17, #64]\n  ldp x19, x20, [x17, #152]\n  ldr x24, [x17, #192]\n  ldr x0, [x17]\n"
        "  adr x28, 1f\n  blr x16\n1:\n"
        "  ldr x17, [sp, #112]\n  stp s0, s1, [x17, #232]\n  stp s2, s8, [x17, #240]\n  str s9, [x17, #248]\n"
        "  ldp x19, x20, [sp, #16]\n  ldp x21, x22, [sp, #32]\n  ldp x23, x24, [sp, #48]\n"
        "  ldp x25, x26, [sp, #64]\n  ldp x27, x28, [sp, #80]\n  ldp d8, d9, [sp, #96]\n  ldp x29, x30, [sp], #176\n  ret\n");
enum { BR_X28 = 0xd61f0380 };
static void run(uint64_t from, uint64_t to, Regs *r) {
    const uint32_t was = word_at(to);
    mprotect(m.base, DATA_PAGE, PROT_READ | PROT_WRITE);
    put(to, BR_X28);
    if (mprotect(m.base, (TEXT_END + 0x3fff) & ~0x3fff, PROT_READ | PROT_EXEC) || mprotect(m.base + PATCH_OFF, DATA_PAGE - PATCH_OFF, PROT_READ | PROT_EXEC)) { perror("mprotect"); exit(4); }
    sys_icache_invalidate(m.base, (TEXT_END + 0x3fff) & ~0x3fff); sys_icache_invalidate(m.base + PATCH_OFF, DATA_PAGE - PATCH_OFF);
    enter(r, m.base + from);
    mprotect(m.base, DATA_PAGE, PROT_READ | PROT_WRITE);
    put(to, was);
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
static float page_float(unsigned off) { float v; memcpy(&v, m.base + DATA_PAGE + off, 4); return v; }

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "patch";
    uint8_t *image = mmap(NULL, SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (image == MAP_FAILED) { perror("mmap"); return 4; }
    m = (Module){.name = "main", .base = image, .size = SIZE, .file_size = FILE_SIZE, .text_end = TEXT_END, .ro_off = RO_OFF,
                 .data_off = DATA_OFF, .patch_off = PATCH_OFF, .key_off = KEY_OFF};
    for (unsigned i = 0; i < sizeof SITES / sizeof *SITES; i++) put(SITES[i].off, SITES[i].word);
    if (!strcmp(mode, "mismatch")) put(strtoul(argv[2], NULL, 16), 0x12345678);
    if (!strcmp(mode, "tail-in-use")) m.base[BLOCK + strtoul(argv[2], NULL, 10)] = 1;
    runtime_game_patches(&m);
    unsigned changed = 0;
    for (unsigned i = 0; i < sizeof SITES / sizeof *SITES; i++) if (word_at(SITES[i].off) != SITES[i].word) { changed++; printf("changed main+%#x\n", SITES[i].off); }
    if (!strcmp(mode, "patch")) {
        CHECK(changed == 14, "%u words changed", changed);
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
    } else printf("%u words changed\n", changed);
    printf("%u failures; %s\n", failures, mode);
    return failures != 0;
}
