/* Offline native ARM64 harness for Breath of the Wild NS2 (GAME_BOTW2) direct mouse camera patches
   (games/totk/runtime/bw2_patches.h + games/totk/runtime/botw_mouse_camera.h, through game_patches_ns2.c).
   Executes all 9 patched ARM64 veneers natively on Apple Silicon, verifying:
   - zero-delta pass-through (stick entry, chase/surf/wakeboard quadratic pitch, aim/item vertical scales)
   - full ABI preservation across mid-function VFR hook (poisoning x0..x17, q0..q31, NZCV both with mouse ON and OFF)
   - active direct mouse camera (VFR frame hook, stick bypass, linear pitch, aim/item horizontal scales, axis inversion)
   - pause-state (main+0x1f01b44), exact 80 ms camera-read grace boundary, focus-loss reset, non-finite inputs, low-ratio clamp
   - strict fail-on-mismatch for all 20 verified instruction words (including all-zero, truncated, single-word corrupt, bad pause bounds)
   - veneer-space and data-page occupancy rejection, TOTK_MOUSE_DIRECT=0 opt-out, and TOTK_REALTIME=0 compatibility. */
#include "runtime.h"
#include "game_patches.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>

_Noreturn void runtime_fail(const char *message) { printf("runtime_fail: %s\n", message); exit(3); }
void *runtime_symbol(const char *name) { (void)name; return NULL; }
int mfxup_output_enabled(void) { return 0; }
void dm_gfx_set_flag(const char *name, int v) { (void)name; (void)v; }

/* Test stubs for runtime helpers (no production weak definitions exist in botw_mouse_camera.h). */
static int test_mouse_on = 1;
static uint64_t test_now_ns = 1000000000ULL;
int runtime_setting_word(const char *name, char *word, size_t size) { (void)name; (void)word; (void)size; return 0; }
void runtime_setting_save(const char *name, const char *word, const char *what) { (void)name; (void)word; (void)what; }
int runtime_mouse_enabled(void) { return test_mouse_on; }
uint64_t runtime_now_ns(void) { return test_now_ns; }

/* Poisoning wrapper returned by runtime_hle_wrap_named(): invokes the real C callback, then
   clobbers every volatile GPR (x0..x17), ALL 32 SIMD/FP registers (q0..q31), and NZCV so any
   missing save/restore in botw_mouse_camera_frame_trampoline is caught immediately. */
void *g_test_real_hle_target;
extern void test_poison_hle_wrapper(void);
__asm__(
    ".text\n.p2align 2\n.globl _test_poison_hle_wrapper\n_test_poison_hle_wrapper:\n"
    "  stp x29, x30, [sp, #-16]!\n"
    "  mov x29, sp\n"
    "  adrp x16, _g_test_real_hle_target@PAGE\n"
    "  ldr  x16, [x16, _g_test_real_hle_target@PAGEOFF]\n"
    "  blr  x16\n"
    "  movz x0,  #0x1000\n  movk x0,  #0xdead, lsl #16\n  movk x0,  #0xbeef, lsl #32\n  movk x0,  #0xbaad, lsl #48\n"
    "  add  x1,  x0, #1\n   add  x2,  x0, #2\n   add  x3,  x0, #3\n"
    "  add  x4,  x0, #4\n   add  x5,  x0, #5\n   add  x6,  x0, #6\n   add  x7,  x0, #7\n"
    "  add  x8,  x0, #8\n   add  x9,  x0, #9\n   add  x10, x0, #10\n  add  x11, x0, #11\n"
    "  add  x12, x0, #12\n  add  x13, x0, #13\n  add  x14, x0, #14\n  add  x15, x0, #15\n"
    "  add  x16, x0, #16\n  add  x17, x0, #17\n"
    "  dup  v0.2d,  x0\n   dup  v1.2d,  x1\n   dup  v2.2d,  x2\n   dup  v3.2d,  x3\n"
    "  dup  v4.2d,  x4\n   dup  v5.2d,  x5\n   dup  v6.2d,  x6\n   dup  v7.2d,  x7\n"
    "  dup  v8.2d,  x8\n   dup  v9.2d,  x9\n   dup  v10.2d, x10\n  dup  v11.2d, x11\n"
    "  dup  v12.2d, x12\n  dup  v13.2d, x13\n  dup  v14.2d, x14\n  dup  v15.2d, x15\n"
    "  dup  v16.2d, x16\n  dup  v17.2d, x17\n  dup  v18.2d, x0\n   dup  v19.2d, x1\n"
    "  dup  v20.2d, x2\n   dup  v21.2d, x3\n   dup  v22.2d, x4\n   dup  v23.2d, x5\n"
    "  dup  v24.2d, x6\n   dup  v25.2d, x7\n   dup  v26.2d, x8\n   dup  v27.2d, x9\n"
    "  dup  v28.2d, x10\n  dup  v29.2d, x11\n  dup  v30.2d, x12\n  dup  v31.2d, x13\n"
    "  movz x10, #0xf000, lsl #16\n"
    "  msr  nzcv, x10\n"
    "  ldp  x29, x30, [sp], #16\n"
    "  ret\n"
);

void *runtime_hle_wrap_named(void *fn, const char *name) {
    if (!strstr(name, "mouse camera frame")) return fn;   /* the other patches' callbacks (Havok pacing) */
    g_test_real_hle_target = fn;
    return (void *)test_poison_hle_wrapper;
}

static unsigned failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* Verified NS2 main layout (same as tests/test_bw2_patches.c). */
enum {
    FILE_SIZE = 0x23178a8, TEXT_END = 0x16627f0, RO_OFF = 0x1663000, DATA_OFF = 0x1c70000,
    KEY_OFF = 0x1fa0000, PATCH_OFF = 0x1fb0000, DATA_PAGE = 0x2318000, SIZE = DATA_PAGE + 0x4000,
    BLOCK = 0x23178b0, MOUSE_VENEER_OFF = 640, MOUSE_VENEER_BYTES = 336,
    MOUSE_PAGE_OFF = 0x100, PAUSE_STATE = 0x1f01b44,
};

/* Base bw2_patches.h sites needed for runtime_game_patches() to succeed. */
static const struct { uint32_t off, word; } BASE_SITES[] = {
    {0x13cc980, 0xbd403261}, {0x13cc984, 0x2a1f03e8}, {0x13cc988, 0x1e202020}, {0x13cc98c, 0x3900a268},
    {0x13cc990, 0x54000040}, {0x13cc994, 0xbd003e61}, {0x13cc9a8, 0xf9405a69},
    {0xf36900, 0x1e230000}, {0xf36904, 0x1e2c1001}, {0xf36908, 0xb0004388}, {0xf3690c, 0x1e210800}, {0xf36910, 0xbd47d101},
    {0xf59070, 0x1e230000}, {0xf59074, 0xf0007e53}, {0xf59078, 0x910ea273}, {0xf5907c, 0x1e2c1001},
    {0xf59080, 0x2a1f03e0}, {0xf59084, 0xf9400268}, {0xf59088, 0x1e210800}, {0xf5908c, 0xbd0b2100},
    {0xb69760, 0xd0009948}, {0xb69764, 0xaa1f03f5}, {0xb69768, 0xf9432d08}, {0xb6976c, 0x52800036}, {0xb69770, 0xbd400108},
    {0x8c9ebc, 0xaa0003f3}, {0x8c9ed0, 0xbd401660}, {0x8c9ee0, 0x1e202821}, {0x8c9f58, 0x1e201829}, {0x8c9f68, 0x1e200921},
    {0x8c9f6c, 0x17ffffd9},
    {0x1400fa4, 0x97b7f35e}, {0x1400fa8, 0x1e2c1001}, {0x1400fac, 0x1e212000}, {0x1400fb0, 0x1e204c28}, {0x1400fd8, 0xf0005908},
    {0x252538, 0xbd410680}, {0x25253c, 0x7100041f}, {0x252544, 0xbd410a81}, {0x252548, 0x1e2bd002}, {0x25254c, 0x1e220800},
    {0x252550, 0xbd410e83}, {0x252554, 0x1e220821}, {0x252558, 0x1e220862}, {0x252590, 0xf9404288},
    {0x1125f64, 0x3d800260}, {0x1125f68, 0x97f98185}, {0x1125f6c, 0x3dc007e1}, {0x1125f70, 0x1e200820},
    {0xf8657c, 0xfd400400}, {0xf865a0, 0x941b683c},
    {0x16606d0, 0x900041d0}, {0x16606d4, 0xf9402a11}, {0x16606d8, 0x91014210}, {0x16606dc, 0xd61f0220},
    {0x51d68, 0x1e204008}, {0x51e74, 0xbd400020}, {0x51e7c, 0xaa0103f8}, {0x51e80, 0xbd400061}, {0x51e84, 0x1e212000},
    {0x51e88, 0x5400008a}, {0x51e8c, 0x1e282800}, {0x51f24, 0x1e38005a}, {0x51f2c, 0x34000a5a}, {0x51f38, 0x1e213809},
    {0x51f78, 0x1e282920}, {0x52074, 0xb900031f}, {0x52078, 0x17fffff7},
    {0xf3da48, 0xd2a8a408}, {0xf3da4c, 0x910003e2}, {0xf3da50, 0x2a1f03e1}, {0xf3da54, 0xf2e8a408}, {0xf3da58, 0xf9090a68},
    {0xf3da5c, 0xd2814008}, {0xf3da60, 0xf2c0b408}, {0xf3da64, 0xf90003e8}, {0xf3da68, 0x90007f48}, {0xf3da6c, 0x913d0108},
    {0xf3da70, 0xf9400100}, {0xf3da74, 0x97f7bcd0}, {0xf3da78, 0xf0007a88}, {0xf3da7c, 0x2a1f03e1}, {0xf3da80, 0xf9450908},
    {0xf3da84, 0x2a1f03e2}, {0xf3da88, 0x52814003}, {0xf3da8c, 0xf9400100}, {0xf3da90, 0x5280b404}, {0xf3da94, 0x97f05868},
    {0xd2cdb4, 0x7100043f}, {0xd2cdb8, 0x540000e0}, {0xd2cdbc, 0x35000141}, {0xd2cdc0, 0xb9400048}, {0xd2cdc4, 0xb904c008},
    {0xd2cdc8, 0xb9400448}, {0xd2cdcc, 0xb904c408}, {0xd2cdd0, 0xd65f03c0},
    /* the other patches' words (tests/test_bw2_patches.c) */
    {0xdb6de0, 0x39006276}, {0xdb6de4, 0xbd00ca60}, {0xdb6de8, 0xbd407680}, {0xdb6dec, 0x97f6d911}, {0xb6d248, 0xbd00a000},
    {0xf265f8, 0x52810008}, {0xf265fc, 0x79009a68}, {0xf26600, 0xd2803c08}, {0xf26604, 0xf2a08708}, {0xf26608, 0xf2c08708},
    {0xf2660c, 0xf2e0b408}, {0xf26610, 0xf8044268}, {0xfbfb68, 0xf9400a88}, {0xfbfb6c, 0x394fbd0a}, {0xfbfb70, 0x11000549},
    {0xfbfb74, 0x1100154a}, {0xfbfb78, 0x390fbd09}, {0xfbfb7c, 0x7200095f}, {0xfbfb80, 0x54000081}, {0xfbfb84, 0x394fb50a},
    {0xfbfb88, 0x5200014a}, {0xfbfb8c, 0x390fb50a}, {0xfbfb90, 0x7200093f}, {0xfbfb94, 0x54000081}, {0xfbfb98, 0x394fb50a},
    {0xfbfb9c, 0x521f014a}, {0xfbfba0, 0x390fb50a}, {0xfbfba4, 0x72000d3f}, {0xfbfba8, 0x540000c1}, {0xfbfbac, 0x394fb909},
    {0xfbfbb0, 0x5280002a}, {0xfbfbb4, 0x390fbd1f}, {0xfbfbb8, 0x4b090149}, {0xfbfbbc, 0x390fb909}, {0xfbfbc0, 0xf9400a88},
    {0xfbfbc4, 0xd503201f}, {0x1450f20, 0xf9400a68}, {0x1450f24, 0x394fbd0a}, {0x1450f28, 0x11000549}, {0x1450f2c, 0x1100154a},
    {0x1450f30, 0x390fbd09}, {0x1450f34, 0x7200095f}, {0x1450f38, 0x54000081}, {0x1450f3c, 0x394fb50a}, {0x1450f40, 0x5200014a},
    {0x1450f44, 0x390fb50a}, {0x1450f48, 0x7200093f}, {0x1450f4c, 0x54000081}, {0x1450f50, 0x394fb50a}, {0x1450f54, 0x521f014a},
    {0x1450f58, 0x390fb50a}, {0x1450f5c, 0x72000d3f}, {0x1450f60, 0x540000c1}, {0x1450f64, 0x394fb909}, {0x1450f68, 0x5280002a},
    {0x1450f6c, 0x390fbd1f}, {0x1450f70, 0x4b090149}, {0x1450f74, 0x390fb909}, {0x1450f78, 0xf9400a68}, {0x1450f80, 0xb9404909},
    {0xfc3124, 0x394034f3}, {0xfc3128, 0x11000673}, {0xfc312c, 0x390034f3}, {0xfc3130, 0x7200067f}, {0xfc3134, 0x540001c0},
    {0xfc3138, 0x79401cf3}, {0xfc316c, 0x72000e7f}, {0xfc3170, 0x54000940}, {0xfc3174, 0xaa1f03f3}, {0xfc3194, 0x8b161416},
    {0xfc4160, 0x394036f8}, {0xfc4164, 0x11000718}, {0xfc4168, 0x390036f8}, {0xfc416c, 0x7200071f}, {0xfc4170, 0x54000200},
    {0xfc4174, 0x79401ef8}, {0xfc41b0, 0x72000f1f}, {0xfc41b4, 0x54000b00}, {0xfc41b8, 0xaa1f03f8}, {0xfc41d8, 0x8b1b141b},
    {0x142144c, 0xbd035e80}, {0x142145c, 0xbd4d4d00}, {0x1421460, 0x1e210901}, {0x1421464, 0x1e200900}, {0x1421468, 0x6d4123e9},
    {0x142146c, 0xbd036281}, {0x1421470, 0x1e200801}, {0x1421474, 0xbd036681}, {0x1421478, 0x1e221001}, {0x142147c, 0x1e210800},
    {0x1421480, 0x1e200800}, {0x1421484, 0xbd036a80},
    {0xdb6df0, 0xbd406e80}, {0xdb6df4, 0x39006276}, {0xdb6df8, 0xbd00aa60}, {0xdb6dfc, 0xbd407280}, {0xdb6e00, 0x39006276},
    {0xdb6e04, 0xbd00ae60}, {0xdb6e08, 0x2d4806a0}, {0xdb6e0c, 0x2d470ea2}, {0xdb6e10, 0x39006276}, {0xdb6e14, 0x1e233821},
    {0xdb6e18, 0x1e223800}, {0xdb6e1c, 0x1e211800}, {0xdb6e20, 0xbd00c260},
    {0x9e768c, 0x9406172e}, {0x9eac98, 0xa94a2269}, {0x9eac9c, 0xbd407920}, {0x9eaca0, 0xbd00b500}, {0x9eaca4, 0xbd407d20},
    {0x9eacac, 0x39002109}, {0x9eacb0, 0xbd00b900}, {0x9eacb4, 0xa94a0268}, {0x9eacbc, 0xbd407500}, {0x9eacc8, 0x1406095a},
    {0x8f9974, 0xd2814009}, {0x8f9980, 0xf2c0b409}, {0x8f99a8, 0xd2814009}, {0x8f99b4, 0xf2c0b409}, {0xf39104, 0xd2814009}, {0xf39110, 0xf2c0b409},
    {0x8f990c, 0xd281e009}, {0x8f9918, 0xf2c10e09}, {0x8f9940, 0xd281e009}, {0x8f994c, 0xf2c10e09},
    {0xf38f4c, 0x52a3980a}, {0x8f9530, 0x52a18000}, {0x8f9194, 0xd2a53008}, {0x8f919c, 0xf2c00048}, {0x1220, 0xd2a5b000}, {0x1224, 0xf2c00040},
};

/* All 20 verified bw2 mouse camera words (exact instructions from unmodified bw2 main.elf). */
static const struct { uint32_t off, word; int patched; } MOUSE_SITES[] = {
    {0x13cc998, 0xb940aa68, 1}, /* MOUSE_FRAME: ldr w8, [x19, #0xa8] */
    {0x09ff660, 0xd503237f, 1}, /* MOUSE_STICK +0: pacibsp */
    {0x09ff664, 0xd100c3ff, 0}, /* MOUSE_STICK +4: sub sp, sp, #0x30 */
    {0x09ff668, 0xfd000be8, 0}, /* MOUSE_STICK +8: str d8, [sp, #0x10] */
    {0x088a34c, 0x1e200801, 0}, /* MOUSE_CHASE +0: fmul s1, s0, s0 */
    {0x088a350, 0x1e208802, 1}, /* MOUSE_CHASE +4: fnmul s2, s0, s0 */
    {0x08b0398, 0x1e200801, 0}, /* MOUSE_SURF +0: fmul s1, s0, s0 */
    {0x08b039c, 0x1e208802, 1}, /* MOUSE_SURF +4: fnmul s2, s0, s0 */
    {0x08b8184, 0x1e200801, 0}, /* MOUSE_WAKEBOARD +0: fmul s1, s0, s0 */
    {0x08b8188, 0x1e208802, 1}, /* MOUSE_WAKEBOARD +4: fnmul s2, s0, s0 */
    {0x0885b0c, 0xf9416668, 0}, /* MOUSE_AIM +0: ldr x8, [x19, #0x2c8] */
    {0x0885b1c, 0xbd400101, 1}, /* MOUSE_AIM +16: ldr s1, [x8] */
    {0x0887b94, 0xf9415e68, 0}, /* MOUSE_ITEM +0: ldr x8, [x19, #0x2b8] */
    {0x0887b9c, 0xbd400101, 1}, /* MOUSE_ITEM +8: ldr s1, [x8] */
    {0x09bc7bc, 0x94007ba5, 1}, /* MOUSE_REVERSE_X: bl main+0x9db650 */
    {0x09bc7d4, 0x94007ba7, 1}, /* MOUSE_REVERSE_Y: bl main+0x9db670 */
    {0x09db650, 0x9000a748, 0}, /* GETTER_X: adrp x8, main+0x1ec3000 */
    {0x09db670, 0x9000a748, 0}, /* GETTER_Y: adrp x8, main+0x1ec3000 */
    {0x09eca74, 0xb000a8a8, 0}, /* PAUSE_ADRP: adrp x8, main+0x1f01000 */
    {0x09eca78, 0xb94b4508, 0}, /* PAUSE_LDR: ldr w8, [x8, #0xb44] */
};

static Module m;
static uint32_t word_at(uint64_t off) { uint32_t w; memcpy(&w, m.base + off, 4); return w; }
static void put(uint64_t off, uint32_t w) { memcpy(m.base + off, &w, 4); }
static int nearf(float a, float b) { return fabsf(a - b) <= 1e-5f * fmaxf(1.0f, fabsf(b)); }

/* Native ARM64 execution trampoline for general veneer tests. */
typedef struct {
    uint64_t x0, x8, x16, x17, x19, nzcv;
    float s0, s1, s2, s8, s12;
} ProbeRegs;

extern void run_guest(ProbeRegs *r, void *entry);
__asm__(
    ".text\n.p2align 2\n.globl _run_guest\n_run_guest:\n"
    "  stp x29, x30, [sp, #-144]!\n"
    "  stp x19, x20, [sp, #16]\n"
    "  stp x21, x22, [sp, #32]\n"
    "  stp x27, x28, [sp, #48]\n"
    "  stp d8,  d9,  [sp, #64]\n"
    "  stp d12, d13, [sp, #80]\n"
    "  str x0,  [sp, #96]\n"
    "  mov x20, x1\n"
    "  mov x21, x0\n"
    "  ldr x0,  [x21, #0]\n"
    "  ldr x8,  [x21, #8]\n"
    "  ldr x16, [x21, #16]\n"
    "  ldr x17, [x21, #24]\n"
    "  ldr x19, [x21, #32]\n"
    "  ldr x22, [x21, #40]\n"
    "  msr nzcv, x22\n"
    "  ldr s0,  [x21, #48]\n"
    "  ldr s1,  [x21, #52]\n"
    "  ldr s2,  [x21, #56]\n"
    "  ldr s8,  [x21, #60]\n"
    "  ldr s12, [x21, #64]\n"
    "  adr x28, 1f\n"
    "  blr x20\n"
    "1:\n"
    "  mrs x22, nzcv\n"
    "  ldr x21, [sp, #96]\n"
    "  str x0,  [x21, #0]\n"
    "  str x8,  [x21, #8]\n"
    "  str x16, [x21, #16]\n"
    "  str x17, [x21, #24]\n"
    "  str x19, [x21, #32]\n"
    "  str x22, [x21, #40]\n"
    "  str s0,  [x21, #48]\n"
    "  str s1,  [x21, #52]\n"
    "  str s2,  [x21, #56]\n"
    "  str s8,  [x21, #60]\n"
    "  str s12, [x21, #64]\n"
    "  ldp d12, d13, [sp, #80]\n"
    "  ldp d8,  d9,  [sp, #64]\n"
    "  ldp x27, x28, [sp, #48]\n"
    "  ldp x21, x22, [sp, #32]\n"
    "  ldp x19, x20, [sp, #16]\n"
    "  ldp x29, x30, [sp], #144\n"
    "  ret\n"
);

/* Full-state ABI verification harness for the mid-function VFR hook:
   loads all x0..x17, x19, NZCV, and all 32 128-bit q0..q31 registers before jumping to entry,
   and captures every one of them back on exit (at br x28). */
typedef struct {
    uint64_t x[18];         /* +0..+143: x0..x17 */
    uint64_t x19;           /* +144 */
    uint64_t nzcv;          /* +152 */
    uint64_t q[32][2];      /* +160..+671: q0..q31 */
} FullAbiState;
_Static_assert(offsetof(FullAbiState, x19) == 144 && offsetof(FullAbiState, nzcv) == 152 &&
               offsetof(FullAbiState, q) == 160, "FullAbiState layout");

extern void run_full_abi(FullAbiState *st, void *entry);
__asm__(
    ".text\n.p2align 2\n.globl _run_full_abi\n_run_full_abi:\n"
    "  stp x29, x30, [sp, #-144]!\n"
    "  stp x19, x20, [sp, #16]\n"
    "  stp x21, x22, [sp, #32]\n"
    "  stp x27, x28, [sp, #48]\n"
    "  stp d8,  d9,  [sp, #64]\n"
    "  stp d10, d11, [sp, #80]\n"
    "  stp d12, d13, [sp, #96]\n"
    "  stp d14, d15, [sp, #112]\n"
    "  str x0,  [sp, #128]\n"
    "  mov x20, x1\n"
    "  mov x21, x0\n"
    "  ldr x19, [x21, #144]\n"
    "  ldr x22, [x21, #152]\n"
    "  msr nzcv, x22\n"
    "  add x22, x21, #160\n"
    "  ldp q0,  q1,  [x22, #0]\n   ldp q2,  q3,  [x22, #32]\n"
    "  ldp q4,  q5,  [x22, #64]\n  ldp q6,  q7,  [x22, #96]\n"
    "  ldp q8,  q9,  [x22, #128]\n ldp q10, q11, [x22, #160]\n"
    "  ldp q12, q13, [x22, #192]\n ldp q14, q15, [x22, #224]\n"
    "  ldp q16, q17, [x22, #256]\n ldp q18, q19, [x22, #288]\n"
    "  ldp q20, q21, [x22, #320]\n ldp q22, q23, [x22, #352]\n"
    "  ldp q24, q25, [x22, #384]\n ldp q26, q27, [x22, #416]\n"
    "  ldp q28, q29, [x22, #448]\n ldp q30, q31, [x22, #480]\n"
    "  ldp x0,  x1,  [x21, #0]\n   ldp x2,  x3,  [x21, #16]\n"
    "  ldp x4,  x5,  [x21, #32]\n  ldp x6,  x7,  [x21, #48]\n"
    "  ldp x8,  x9,  [x21, #64]\n  ldp x10, x11, [x21, #80]\n"
    "  ldp x12, x13, [x21, #96]\n  ldp x14, x15, [x21, #112]\n"
    "  ldp x16, x17, [x21, #128]\n"
    "  adr x28, 1f\n"
    "  blr x20\n"
    "1:\n"
    "  ldr x21, [sp, #128]\n"
    "  stp x0,  x1,  [x21, #0]\n   stp x2,  x3,  [x21, #16]\n"
    "  stp x4,  x5,  [x21, #32]\n  stp x6,  x7,  [x21, #48]\n"
    "  stp x8,  x9,  [x21, #64]\n  stp x10, x11, [x21, #80]\n"
    "  stp x12, x13, [x21, #96]\n  stp x14, x15, [x21, #112]\n"
    "  stp x16, x17, [x21, #128]\n"
    "  str x19, [x21, #144]\n"
    "  mrs x22, nzcv\n"
    "  str x22, [x21, #152]\n"
    "  add x22, x21, #160\n"
    "  stp q0,  q1,  [x22, #0]\n   stp q2,  q3,  [x22, #32]\n"
    "  stp q4,  q5,  [x22, #64]\n  stp q6,  q7,  [x22, #96]\n"
    "  stp q8,  q9,  [x22, #128]\n stp q10, q11, [x22, #160]\n"
    "  stp q12, q13, [x22, #192]\n stp q14, q15, [x22, #224]\n"
    "  stp q16, q17, [x22, #256]\n stp q18, q19, [x22, #288]\n"
    "  stp q20, q21, [x22, #320]\n stp q22, q23, [x22, #352]\n"
    "  stp q24, q25, [x22, #384]\n stp q26, q27, [x22, #416]\n"
    "  stp q28, q29, [x22, #448]\n stp q30, q31, [x22, #480]\n"
    "  ldp d14, d15, [sp, #112]\n"
    "  ldp d12, d13, [sp, #96]\n"
    "  ldp d10, d11, [sp, #80]\n"
    "  ldp d8,  d9,  [sp, #64]\n"
    "  ldp x27, x28, [sp, #48]\n"
    "  ldp x21, x22, [sp, #32]\n"
    "  ldp x19, x20, [sp, #16]\n"
    "  ldp x29, x30, [sp], #144\n"
    "  ret\n"
);

enum { BR_X28 = 0xd61f0380u };

static void code_exec(int on) {
    mprotect(m.base, DATA_PAGE, PROT_READ | PROT_WRITE);
    if (!on) return;
    size_t text_rx = (TEXT_END + 0x3fff) & ~0x3fffULL;
    if (mprotect(m.base, text_rx, PROT_READ | PROT_EXEC) ||
        mprotect(m.base + PATCH_OFF, DATA_PAGE - PATCH_OFF, PROT_READ | PROT_EXEC)) {
        perror("mprotect"); exit(4);
    }
    sys_icache_invalidate(m.base, text_rx);
    sys_icache_invalidate(m.base + PATCH_OFF, DATA_PAGE - PATCH_OFF);
}

static void run_span(uint64_t from, uint64_t stop, ProbeRegs *r) {
    uint32_t saved = word_at(stop);
    code_exec(0); put(stop, BR_X28);
    code_exec(1); run_guest(r, m.base + from);
    code_exec(0); put(stop, saved);
}

static void install_test_bodies(void) {
    float sentinel[2] = {0.42f, -0.25f};
    uint32_t b0, b1; memcpy(&b0, &sentinel[0], 4); memcpy(&b1, &sentinel[1], 4);
    put(0x09ff66c, 0x52800008u | ((b0 & 0xffffu) << 5));
    put(0x09ff670, 0x72a00008u | (((b0 >> 16) & 0xffffu) << 5));
    put(0x09ff674, 0x52800009u | ((b1 & 0xffffu) << 5));
    put(0x09ff678, 0x72a00009u | (((b1 >> 16) & 0xffffu) << 5));
    put(0x09ff67c, 0x29002408u); /* stp w8, w9, [x0] */
    put(0x09ff680, 0x9100c3ffu); /* add sp, sp, #0x30 */
    put(0x09ff684, 0xd65f0fffu); /* retab */

    put(0x088a354, 0x1e202008u); put(0x088a358, 0xd503201fu); put(0x088a35c, 0x1e22cc2cu);
    put(0x08b03a0, 0x1e202008u); put(0x08b03a4, 0xd503201fu); put(0x08b03a8, 0x1e22cc28u);
    put(0x08b818c, 0x1e202008u); put(0x08b8190, 0xd503201fu); put(0x08b8194, 0x1e22cc28u);

    put(0x09db654, 0xb945c100u); put(0x09db658, 0xd65f03c0u);
    put(0x09db674, 0xb945c500u); put(0x09db678, 0xd65f03c0u);
}

/* Executes MOUSE_FRAME through the full ABI canary harness (which calls the poisoning HLE wrapper). */
static void call_frame(float ratio, uint32_t expected_a8) {
    uint8_t vfr[0x100]; memset(vfr, 0, sizeof vfr);
    memcpy(vfr + 0x3c, &ratio, 4);
    memcpy(vfr + 0xa8, &expected_a8, 4);

    FullAbiState before, after;
    for (unsigned i = 0; i < 18; i++)
        before.x[i] = 0x1111000022220000ULL + (uint64_t)i * 0x0101010101010101ULL;
    before.x19 = (uintptr_t)vfr;
    before.nzcv = 0x50000000ULL; /* Z=1, V=1 (distinct from poison 0xf0000000) */
    for (unsigned i = 0; i < 32; i++) {
        before.q[i][0] = 0xaa00bb00cc00dd00ULL ^ ((uint64_t)i * 0x123456789abcdef0ULL);
        before.q[i][1] = 0x5500660077008800ULL ^ ((uint64_t)(i + 1) * 0x0fedcba987654321ULL);
    }
    after = before;

    uint32_t saved = word_at(0x13cc99c);
    code_exec(0); put(0x13cc99c, BR_X28);
    code_exec(1); run_full_abi(&after, m.base + 0x13cc998);
    code_exec(0); put(0x13cc99c, saved);

    CHECK(after.x[8] == expected_a8, "MOUSE_FRAME original ldr w8,[x19,#0xa8] got %#llx, want %#x",
          (unsigned long long)after.x[8], expected_a8);
    for (unsigned i = 0; i < 18; i++) {
        if (i == 8) continue;
        CHECK(after.x[i] == before.x[i], "MOUSE_FRAME clobbered x%u: got %#llx, want %#llx",
              i, (unsigned long long)after.x[i], (unsigned long long)before.x[i]);
    }
    CHECK(after.x19 == before.x19, "MOUSE_FRAME clobbered x19");
    CHECK(after.nzcv == before.nzcv, "MOUSE_FRAME clobbered NZCV: got %#llx, want %#llx",
          (unsigned long long)after.nzcv, (unsigned long long)before.nzcv);
    for (unsigned i = 0; i < 32; i++) {
        CHECK(after.q[i][0] == before.q[i][0] && after.q[i][1] == before.q[i][1],
              "MOUSE_FRAME clobbered q%u: got {%#llx,%#llx}, want {%#llx,%#llx}",
              i, (unsigned long long)after.q[i][0], (unsigned long long)after.q[i][1],
              (unsigned long long)before.q[i][0], (unsigned long long)before.q[i][1]);
    }
}

static void call_stick(float out[2]) {
    out[0] = out[1] = -999.0f;
    ProbeRegs r = {.x0 = (uintptr_t)out};
    code_exec(1);
    run_guest(&r, m.base + 0x09ff660);
    code_exec(0);
}

static uint32_t call_reverse(int axis) {
    ProbeRegs r = {.x0 = 0xdeadbeefULL};
    uint64_t site = axis ? 0x09bc7d4u : 0x09bc7bcu;
    run_span(site, site + 4, &r);
    return (uint32_t)r.x0;
}

static void check_pitch_all(int direct_active) {
    const float expected_scale = (1.6f * 1.78f) / (2.0892f * 1.78f);
    const struct { uint64_t start, stop; int uses_s12; const char *name; } sites[3] = {
        {0x088a34c, 0x088a360, 1, "CHASE"},
        {0x08b0398, 0x08b03ac, 0, "SURF"},
        {0x08b8184, 0x08b8198, 0, "WAKEBOARD"},
    };
    const float inputs[2] = {0.5f, -0.5f};
    const uint64_t nzcv_in = 0xa0000000ULL;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 2; j++) {
            ProbeRegs r = {.x16 = 0x1122334455667788ULL, .x17 = 0x99aabbccddeeff00ULL,
                           .nzcv = nzcv_in, .s0 = inputs[j]};
            run_span(sites[i].start, sites[i].stop, &r);
            float got = sites[i].uses_s12 ? r.s12 : r.s8;
            float want = direct_active ? (inputs[j] * expected_scale)
                                       : (inputs[j] > 0 ? inputs[j] * inputs[j] : -(inputs[j] * inputs[j]));
            CHECK(nearf(got, want), "%s pitch (active=%d, s0=%g): got %g, want %g",
                  sites[i].name, direct_active, inputs[j], got, want);
            CHECK(r.x16 == 0x1122334455667788ULL && r.x17 == 0x99aabbccddeeff00ULL,
                  "%s pitch clobbered x16/x17", sites[i].name);
        }
    }
    ProbeRegs r = {.x16 = 0xaaaabbbbULL, .x17 = 0xccccddddULL, .nzcv = nzcv_in, .s0 = 0.5f};
    run_span(0x088a350, 0x088a354, &r);
    CHECK(r.nzcv == nzcv_in, "pitch veneer clobbered NZCV");
}

static void check_aim_all(int direct_active) {
    uint8_t cam[0x300]; memset(cam, 0, sizeof cam);
    float vert_aim = 0.35f, horiz_aim = 1.25f;
    float vert_item = 0.45f, horiz_item = 1.45f;
    void *p_va = &vert_aim, *p_ha = &horiz_aim, *p_vi = &vert_item, *p_hi = &horiz_item;
    memcpy(cam + 0x2c8, &p_va, 8); memcpy(cam + 0x2d0, &p_ha, 8);
    memcpy(cam + 0x2b8, &p_vi, 8); memcpy(cam + 0x2c0, &p_hi, 8);

    const uint64_t nzcv_in = 0x60000000ULL;
    ProbeRegs ra = {.x8 = (uintptr_t)&vert_aim, .x16 = 0x1234ULL, .x17 = 0x5678ULL,
                    .x19 = (uintptr_t)cam, .nzcv = nzcv_in, .s1 = -1.0f};
    run_span(0x0885b1c, 0x0885b20, &ra);
    CHECK(nearf(ra.s1, direct_active ? horiz_aim : vert_aim), "AIM scale");
    CHECK(ra.x16 == 0x1234ULL && ra.x17 == 0x5678ULL && ra.x8 == (uintptr_t)&vert_aim && ra.nzcv == nzcv_in,
          "AIM veneer clobbered x8/x16/x17/NZCV");

    ProbeRegs ri = {.x8 = (uintptr_t)&vert_item, .x16 = 0x2345ULL, .x17 = 0x6789ULL,
                    .x19 = (uintptr_t)cam, .nzcv = nzcv_in, .s1 = -1.0f};
    run_span(0x0887b9c, 0x0887ba0, &ri);
    CHECK(nearf(ri.s1, direct_active ? horiz_item : vert_item), "ITEM scale");
    CHECK(ri.x16 == 0x2345ULL && ri.x17 == 0x6789ULL && ri.x8 == (uintptr_t)&vert_item && ri.nzcv == nzcv_in,
          "ITEM veneer clobbered x8/x16/x17/NZCV");
}

static void exercise_all(void) {
    install_test_bodies();

    /* 0. The slots below +0x100 belong to the field of view (+0x48..0x4f, 1.0 here) and the Havok pacing (+0x80, off here):
       both share the page with the mouse camera, which starts at +0x100. */
    float fov = 0; memcpy(&fov, m.base + DATA_PAGE + 0x48, 4);
    CHECK(fov == 1.0f, "the field of view factor in the shared page: %g", fov);
    for (unsigned off = 0x4c; off < 0x80; off++)
        CHECK(m.base[DATA_PAGE + off] == 0, "unexpected write at data_page+%#x", off);
    float pitch_scale = 0;
    memcpy(&pitch_scale, m.base + DATA_PAGE + MOUSE_PAGE_OFF + 20, 4);
    CHECK(nearf(pitch_scale, (1.6f * 1.78f) / (2.0892f * 1.78f)), "pitch_scale %g", pitch_scale);

    /* 1. Even when mouse look is OFF, VFR trampoline preserves ALL registers, q0..q31, and NZCV. */
    test_mouse_on = 0;
    call_frame(0.5f, 7);
    CHECK(runtime_botw_mouse_camera_active() == 0, "inactive when mouse off");
    test_mouse_on = 1;

    /* 2. Before any stick read, inactive and zero-delta passes through everywhere. */
    CHECK(runtime_botw_mouse_camera_move(10.0, 5.0, 50, 0) == 0, "move returns 0 while inactive");
    call_frame(0.5f, 4);
    CHECK(runtime_botw_mouse_camera_active() == 0, "still inactive before first stick read");

    float stick_out[2];
    call_stick(stick_out);
    CHECK(nearf(stick_out[0], 0.42f) && nearf(stick_out[1], -0.25f), "zero-delta stick pass-through");
    check_pitch_all(0);
    check_aim_all(0);

    /* 3. Next VFR frame sees read==1 -> becomes active; with zero accumulated delta, still passes through. */
    test_now_ns += 16000000ULL;
    call_frame(0.5f, 3);
    CHECK(runtime_botw_mouse_camera_active() == 1, "active after stick read");
    call_stick(stick_out);
    CHECK(nearf(stick_out[0], 0.42f) && nearf(stick_out[1], -0.25f), "active zero-delta pass-through");
    check_pitch_all(0);
    check_aim_all(0);

    /* 4. Feed relative mouse motion -> VFR frame packs motion -> stick bypass, linear pitch, horiz aim/item scales. */
    CHECK(runtime_botw_mouse_camera_move(20.0, 10.0, 50, 0) == 1, "move returns 1 while active");
    CHECK(runtime_botw_mouse_camera_move(NAN, INFINITY, 50, 0) == 1, "non-finite move ignored");
    test_now_ns += 16000000ULL;
    call_frame(0.5f, 4);
    const double scale = 1.0 / (1.6 * 1.78 * 0.5);
    const float want_x = (float)(20.0 * 0.09 * scale);
    const float want_y = (float)(-10.0 * 0.09 * scale * 1.78);
    call_stick(stick_out);
    CHECK(nearf(stick_out[0], want_x) && nearf(stick_out[1], want_y), "direct stick");
    check_pitch_all(1);
    check_aim_all(1);

    /* 5. Axis inversion hooks. */
    uint32_t one = 1, zero = 0;
    memcpy(m.base + 0x1ec35c0, &one, 4);
    memcpy(m.base + 0x1ec35c4, &one, 4);
    CHECK(call_reverse(0) == 1 && call_reverse(1) == 1, "reverse getters return 1");
    CHECK(runtime_botw_mouse_camera_move(20.0, 10.0, 50, 0) == 1, "move with reverse");
    test_now_ns += 16000000ULL;
    call_frame(0.5f, 4);
    call_stick(stick_out);
    CHECK(nearf(stick_out[0], -want_x) && nearf(stick_out[1], -want_y), "reversed stick");

    memcpy(m.base + 0x1ec35c0, &zero, 4);
    memcpy(m.base + 0x1ec35c4, &zero, 4);
    CHECK(call_reverse(0) == 0 && call_reverse(1) == 0, "reverse getters return 0");
    CHECK(runtime_botw_mouse_camera_move(20.0, 10.0, 50, 1) == 1, "move with invert_y=1");
    test_now_ns += 16000000ULL;
    call_frame(0.5f, 4);
    call_stick(stick_out);
    CHECK(nearf(stick_out[0], want_x) && nearf(stick_out[1], -want_y), "invert_y stick");

    /* 6. Low-ratio clamp (ratio=0.01f clamped to 0.05f). */
    CHECK(runtime_botw_mouse_camera_move(10.0, 0.0, 50, 0) == 1, "move for low ratio");
    test_now_ns += 16000000ULL;
    call_frame(0.01f, 4);
    call_stick(stick_out);
    const float want_clamped = (float)(10.0 * 0.09 / (1.6 * 1.78 * 0.05));
    CHECK(nearf(stick_out[0], want_clamped) && stick_out[1] == 0.0f, "clamped ratio");

    /* 7. Focus-loss reset clears active, last_read, read, motion, and accumulated deltas atomically. */
    CHECK(runtime_botw_mouse_camera_move(15.0, 5.0, 50, 0) == 1, "queue delta before reset");
    runtime_botw_mouse_camera_reset();
    CHECK(runtime_botw_mouse_camera_active() == 0, "reset clears active immediately");
    CHECK(runtime_botw_mouse_camera_move(10.0, 5.0, 50, 0) == 0, "post-reset move routes to fallback");
    test_now_ns += 1000000ULL;
    call_frame(0.5f, 4);
    CHECK(runtime_botw_mouse_camera_active() == 0, "post-reset frame stays inactive until fresh stick read (last_read & read cleared)");
    call_stick(stick_out);
    CHECK(nearf(stick_out[0], 0.42f) && nearf(stick_out[1], -0.25f), "post-reset stick pass-through");
    /* Fresh stick read reactivates cleanly with zero stale delta replay. */
    test_now_ns += 16000000ULL;
    call_frame(0.5f, 4);
    CHECK(runtime_botw_mouse_camera_active() == 1, "reactivates after fresh stick read");
    call_stick(stick_out);
    CHECK(nearf(stick_out[0], 0.42f) && nearf(stick_out[1], -0.25f), "no stale delta replayed after reset");

    /* 8. Pause/unpause transitions: paused deactivates and stops move() swallowing; unpause replays nothing stale. */
    uint32_t paused = 1;
    memcpy(m.base + PAUSE_STATE, &paused, 4);
    CHECK(runtime_botw_mouse_camera_move(20.0, 10.0, 50, 0) == 1, "move before pause frame");
    test_now_ns += 16000000ULL;
    call_frame(0.5f, 4);
    CHECK(runtime_botw_mouse_camera_active() == 0, "deactivates when paused");
    CHECK(runtime_botw_mouse_camera_move(12.0, 6.0, 50, 0) == 0, "move while paused routes to fallback");
    call_stick(stick_out);
    CHECK(nearf(stick_out[0], 0.42f) && nearf(stick_out[1], -0.25f), "paused stick pass-through");
    paused = 0;
    memcpy(m.base + PAUSE_STATE, &paused, 4);
    test_now_ns += 16000000ULL;
    call_frame(0.5f, 4);
    CHECK(runtime_botw_mouse_camera_active() == 1, "reactivates after unpause");
    call_stick(stick_out);
    CHECK(nearf(stick_out[0], 0.42f) && nearf(stick_out[1], -0.25f), "no stale delta replayed after unpause");

    /* 9. Exact 80 ms camera-read grace boundary: active at 79,999,999 ns, inactive at 80,000,000 ns. */
    call_stick(stick_out);
    test_now_ns += 1000000ULL;
    call_frame(0.5f, 4);   /* sets last_read = test_now_ns */
    CHECK(runtime_botw_mouse_camera_active() == 1, "active at t=0");
    test_now_ns += 79999999ULL;
    call_frame(0.5f, 4);   /* now - last_read == 79,999,999 < 80,000,000 */
    CHECK(runtime_botw_mouse_camera_active() == 1, "still active at 79,999,999 ns");
    test_now_ns += 1ULL;
    call_frame(0.5f, 4);   /* now - last_read == 80,000,000 (expired!) */
    CHECK(runtime_botw_mouse_camera_active() == 0, "inactive at exact 80,000,000 ns boundary");
}

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "run";
    uint8_t *image = mmap(NULL, SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (image == MAP_FAILED) { perror("mmap"); return 4; }
    m = (Module){.name = "main", .base = image, .size = SIZE, .file_size = FILE_SIZE, .text_end = TEXT_END,
                 .ro_off = RO_OFF, .data_off = DATA_OFF, .patch_off = PATCH_OFF, .key_off = KEY_OFF};
    for (unsigned i = 0; i < sizeof BASE_SITES / sizeof *BASE_SITES; i++) put(BASE_SITES[i].off, BASE_SITES[i].word);
    if (strcmp(mode, "all-zero") != 0) {
        for (unsigned i = 0; i < sizeof MOUSE_SITES / sizeof *MOUSE_SITES; i++) put(MOUSE_SITES[i].off, MOUSE_SITES[i].word);
    }

    if (!strcmp(mode, "mismatch")) {
        uint64_t off = strtoul(argv[2], NULL, 16);
        uint32_t bad = argc > 3 ? (uint32_t)strtoul(argv[3], NULL, 16) : 0x12345678u;
        put(off, bad);
    } else if (!strcmp(mode, "truncated")) {
        m.text_end = strtoul(argv[2], NULL, 16);
    } else if (!strcmp(mode, "bad-pause-lo")) {
        m.data_off = PAUSE_STATE + 4;
    } else if (!strcmp(mode, "bad-pause-hi")) {
        m.key_off = PAUSE_STATE;
    } else if (!strcmp(mode, "tail-in-use")) {
        m.base[BLOCK + MOUSE_VENEER_OFF + strtoul(argv[2], NULL, 10)] = 1;
    } else if (!strcmp(mode, "data-in-use")) {
        m.base[DATA_PAGE + MOUSE_PAGE_OFF + strtoul(argv[2], NULL, 10)] = 1;
    }

    runtime_game_patches(&m);

    unsigned mouse_changed = 0;
    for (unsigned i = 0; i < sizeof MOUSE_SITES / sizeof *MOUSE_SITES; i++) {
        int diff = word_at(MOUSE_SITES[i].off) != MOUSE_SITES[i].word;
        if (diff) mouse_changed++;
        if (!strcmp(mode, "disabled")) {
            CHECK(!diff, "TOTK_MOUSE_DIRECT=0 modified main+%#x", MOUSE_SITES[i].off);
        } else if (!strcmp(mode, "run") || !strcmp(mode, "no-realtime")) {
            CHECK(diff == MOUSE_SITES[i].patched, "main+%#x diff=%d want=%d",
                  MOUSE_SITES[i].off, diff, MOUSE_SITES[i].patched);
        }
    }

    if (!strcmp(mode, "disabled")) {
        CHECK(mouse_changed == 0, "expected 0 mouse words changed, got %u", mouse_changed);
        for (unsigned i = 0; i < MOUSE_VENEER_BYTES; i++)
            CHECK(m.base[BLOCK + MOUSE_VENEER_OFF + i] == 0, "veneer byte %u non-zero when disabled", i);
        CHECK(runtime_botw_mouse_camera_active() == 0, "active when disabled");
    } else if (!strcmp(mode, "run") || !strcmp(mode, "no-realtime")) {
        CHECK(mouse_changed == 9, "expected 9 patched mouse sites, got %u", mouse_changed);
        exercise_all();
    }

    printf("%u failures; %s (%u mouse sites patched)\n", failures, mode, mouse_changed);
    return failures != 0;
}
