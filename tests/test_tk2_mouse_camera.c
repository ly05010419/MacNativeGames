/* Offline native ARM64 harness for Tears of the Kingdom NS2 (GAME_TOTK2) direct mouse camera patches
   (games/totk/runtime/tk2_patches.h + games/totk/runtime/tk2_mouse_camera.h, through game_patches_ns2.c).
   Executes all 5 patched ARM64 veneers natively on Apple Silicon, verifying:
   - full ABI preservation across mid-function FrameRateMgr::setFrameStep hook (poisoning x0..x17, q0..q31, NZCV)
   - CameraContext stick hook pass-through (motion==0), active injection + micro-motion idle-bit clearing,
     disable_stick (w21 bit 0) and event_override (w10 bit 1) guards, live StickSensitivity capture, register/NZCV preservation
   - Chase / ShieldSurfing / Wakeboard quadratic-pitch pass-through (motion==0) and linear pitch_scale (motion!=0)
   - exact 80 ms grace boundary, pause/unpause, ratio<=0 guard, focus-loss reset, live StickSensitivity scaling,
     non-finite input rejection, TOTK_MOUSE_INVERT_Y
   - strict fail-on-mismatch for every single one of the 25 verified words, all-zero/truncated/layout/occupancy rejections,
     TOTK_MOUSE_DIRECT=0 opt-out, and TOTK_REALTIME=0 compatibility. */
#include "runtime.h"
#include "game_patches.h"
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <libkern/OSCacheControl.h>

_Noreturn void runtime_fail(const char *message) { printf("runtime_fail: %s\n", message); exit(3); }
void *runtime_symbol(const char *name) { (void)name; return NULL; }
int mfxup_output_enabled(void) { return 0; }
void dm_gfx_set_flag(const char *name, int v) { (void)name; (void)v; }

/* Test stubs for runtime helpers (no production weak definitions exist in tk2_mouse_camera.h). */
static int test_mouse_on = 1;
static _Atomic uint64_t test_now_ns = 1000000000ULL;
static _Atomic int test_now_in_flight;
static _Atomic int test_now_concurrent_overlap;
static _Atomic int test_interleave_trigger;
static _Atomic int test_interleave_worker_ready;
static _Atomic int test_interleave_move_ret;
static _Atomic int test_interleave_active_ret;
static pthread_t test_interleave_thread;

static void *interleave_peer_fn(void *arg) {
    (void)arg;
    atomic_store(&test_interleave_worker_ready, 1);
    atomic_store(&test_interleave_active_ret, runtime_tk2_mouse_camera_active());
    atomic_store(&test_interleave_move_ret, runtime_tk2_mouse_camera_move(10.0, 0.0, 50, 0));
    return NULL;
}

int runtime_mouse_enabled(void) { return test_mouse_on; }
uint64_t runtime_now_ns(void) {
    if (atomic_fetch_add(&test_now_in_flight, 1) > 0)
        atomic_fetch_add(&test_now_concurrent_overlap, 1);
    if (atomic_exchange(&test_interleave_trigger, 0)) {
        /* Main thread holds tk2_mc_lock inside frame(): launch peer thread calling active() and move().
           Wait briefly so any unlocked timestamp read in active()/move() would race and overlap here. */
        atomic_store(&test_interleave_worker_ready, 0);
        pthread_create(&test_interleave_thread, NULL, interleave_peer_fn, NULL);
        while (!atomic_load(&test_interleave_worker_ready)) usleep(100);
        usleep(5000);
        /* Advance timestamp before returning from frame()'s runtime_now_ns() so peer MUST observe
           a serialized >= timestamp only after tk2_mc_lock is released. */
        atomic_fetch_add(&test_now_ns, 16000000ULL);
    }
    uint64_t t = atomic_load(&test_now_ns);
    atomic_fetch_sub(&test_now_in_flight, 1);
    return t;
}

/* Poisoning wrapper returned by runtime_hle_wrap_named() for "TotK2 mouse camera frame":
   invokes the real C callback, then clobbers every volatile GPR (x0..x17), ALL 32 SIMD/FP
   registers (q0..q31), and NZCV so any missing save/restore in tk2_mouse_camera_frame_trampoline
   is caught immediately. */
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
    if (name && !strcmp(name, "TotK2 mouse camera frame")) {
        g_test_real_hle_target = fn;
        return (void *)test_poison_hle_wrapper;
    }
    return fn;
}

#include "../games/totk/third_party/d2r_gfx/gfx/nvn/totk_prompt_icons.h"
void totk_prompt_set_atlas(const uint8_t *memory, unsigned width, unsigned height, size_t stride,
                           const TotkPromptRegion *regions, unsigned count) {
    (void)memory; (void)width; (void)height; (void)stride; (void)regions; (void)count;
}
void runtime_player_init(Module *m) { (void)m; }
void runtime_auto_attach_install(Module *m, uint64_t stub) { (void)m; (void)stub; }   /* its own tests: test_auto_attach.py */
void runtime_survey_init(Module *m) { (void)m; }
uint8_t *runtime_bench_cam;
int vr_link_views(void) { return 0; }
int vr_resolution(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }

static unsigned failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* Verified TK2 main layout (same as tests/test_tk2_patches.c). */
enum {
    FILE_SIZE = 0x44b819c, TEXT_END = 0x2c9b3a0, RO_OFF = 0x2c9c000, DATA_OFF = 0x36a4000,
    KEY_OFF = 0x3c30000, PATCH_OFF = 0x3c40000, DATA_PAGE = 0x44bc000, SIZE = DATA_PAGE + 0x4000,
    BLOCK = 0x44b81a0, MOUSE_VENEER_OFF = 1504, MOUSE_VENEER_BYTES = 62 * 4,
    MOUSE_PAGE_OFF = 0x200,
};

/* Base tk2_patches.h sites required for runtime_game_patches() to succeed. */
static const struct { uint32_t off, word; } BASE_SITES[] = {
    /* frame step */
    /* the other patches' words (tests/test_tk2_patches.c) */
    {0xc0b22c, 0xd281e008}, {0xc0b230, 0xf2c10e08}, {0xc0b234, 0xf8014288}, {0x6b8b8c, 0x2a1703e9}, {0x6b8b94, 0xaa090100},
    {0x6b8ba0, 0xd65f0fff}, {0x6bb420, 0x1e220100}, {0x6bb424, 0xbd0e1660}, {0x6bb428, 0x1e220140}, {0x6bb42c, 0xf946c668},
    {0x6bb430, 0xbd0e1a60}, {0x6bb434, 0x1e220120}, {0x6bb438, 0xbd0e1260}, {0x6b7178, 0x3977c268}, {0x6b717c, 0x37180348},
    {0x6b71e4, 0x1e270000}, {0x6b71e8, 0xbd4e1661}, {0x6b71ec, 0x1e200820}, {0x6b71f0, 0xbd4e1261}, {0x6b71f8, 0x1e211800},
    {0x6b71fc, 0xbd0e1e60}, {0xca7140, 0x52a86804}, {0xca714c, 0x94000033}, {0xca724c, 0xaa0403f3},
    {0x21d8374, 0x9428361b}, {0x21d8378, 0x7100041f}, {0x21d837c, 0x54000c4b}, {0x21d8334, 0x97ffff92}, {0x21d8338, 0xaa0003f5},
    {0x21d8364, 0xaa1503e1}, {0x21d8504, 0xd10083a0}, {0x2be5be0, 0xaa0003e8}, {0x2be5be4, 0xb940f42b},
    {0x358438, 0x52a84e08}, {0x35843c, 0x1e270101}, {0x35845c, 0x1e201820}, {0x358460, 0x1e2c1001},
    {0x358464, 0x1e210c41}, {0x358468, 0x1e210808}, {0x2c1dcd8, 0xbd42a260}, {0x2c1dcdc, 0x52a84e08},
    {0x2c1dcf0, 0x5e21d800}, {0x2c1dcf4, 0x1e201820}, {0x2c1dcf8, 0x1e2c1001}, {0x2c1dcfc, 0x1e210800},
    /* bounce */
    {0x44c510, 0xbd402900}, {0x44c514, 0x52a85908}, {0x44c518, 0x1e270101},
    /* fade */
    {0x2a536c, 0x1e380008}, {0x2a5370, 0x3942792a}, {0x2a5374, 0x0b080148}, {0x2a5378, 0x39027928},
    {0x9f682c, 0x1e380008}, {0x9f6830, 0x0b080128}, {0x73b7b4, 0x1e38000a}, {0x73b840, 0x1e38000a},
    /* canvas */
    {0x6104c0, 0x91004008}, {0x60f0a0, 0x37a80da8}, {0x60f344, 0xd360fc64},
    {0x6104c4, 0x52800189}, {0x6104f4, 0xf900014b}, {0x60f348, 0xf9028663}, {0x60f34c, 0x9001a4a8},
    {0x60f0d4, 0x37a81388}, {0x60f260, 0xf9400a63}, {0x6104e8, 0x320b016b}, {0x610418, 0x29158801},
    /* aspect */
    {0x6e0748, 0xbd414260}, {0xc3d56c, 0xbd406ac0}, {0x2085338, 0x1e211800}, {0x25fd2ac, 0x1e211800},
    {0x6e0750, 0xbd00b280}, {0xc3d574, 0xbd00b2e0}, {0x208533c, 0xbd00b100}, {0x25fd2b0, 0xbd00b100},
    /* physics steps */
    {0x3a32a4, 0x1f000820}, {0x3a32a8, 0x1e380001}, {0x3a32ac, 0xb902d001}, {0x3a32b0, 0xf9403d08}, {0x3a32b4, 0xd63f0100},
    {0x2a7e79c, 0x1f000820}, {0x2a7e7a0, 0x1e380001}, {0x2a7e7a4, 0xb902d001}, {0x2a7e7a8, 0xf9403d08}, {0x2a7e7ac, 0xd63f0100},
    /* effects: LOD (12 pairs), far/fov + guards, shadow, sun, dof */
    {0x28e16c, 0x1e212800}, {0x28e170, 0xbd4da101}, {0x28f070, 0x1e212800}, {0x28f074, 0xbd4da101},
    {0x28fc70, 0x1e212800}, {0x28fc74, 0xbd4da101}, {0x291278, 0x1e212800}, {0x29127c, 0xbd4da101},
    {0x2914e4, 0x1e212800}, {0x2914e8, 0xbd4da101}, {0x1f71db4, 0x1e212800}, {0x1f71db8, 0xbd4da101},
    {0x294d3d8, 0x1e212800}, {0x294d3dc, 0xbd4da101}, {0x294ef00, 0x1e212800}, {0x294ef04, 0xbd4da101},
    {0x294f92c, 0x1e212800}, {0x294f930, 0xbd4da101}, {0x29517ec, 0x1e212800}, {0x29517f0, 0xbd4da101},
    {0x2951bb8, 0x1e212800}, {0x2951bbc, 0xbd4da101}, {0x295c694, 0x1e212800}, {0x295c698, 0xbd4da101},
    {0x6e0704, 0xbd413a60}, {0x6e0710, 0xbd413e60},
    {0x6e070c, 0xbd009e80}, {0x6e0714, 0x1e210808}, {0x6e0718, 0xbd00a280}, {0x6e0740, 0x91051268},
    {0x2dabb4, 0x1e220801}, {0x2dabb8, 0x1e380029}, {0x2dabd4, 0x1e210800}, {0x2dabd8, 0x1e38000a},
    {0x929208, 0x11001dce}, {0x92920c, 0x121d71d3},
    {0x1f4ef40, 0xb9400808}, {0x1f4ef44, 0x7100007f}, {0x1f4f030, 0xd503237f}, {0x1f4f034, 0xa9ba7bfd},
    /* prompt cache */
    {0xce8ee0, 0x97ffc3e8}, {0xcd9e64, 0x94000007},
    /* headlook */
    {0x6e0664, 0xf9401269}, {0x2b84b8, 0x94000231}, {0x2b8d7c, 0xd503237f},
};

/* All 25 verified tk2 mouse camera words (exact instructions from unmodified tk2 main.elf & main.patched.bin). */
static const struct { uint32_t off, word; int patched; } MOUSE_SITES[] = {
    {0x359688,  0xaa0003f3, 0}, /* FrameRateMgr: mov x19, x0 */
    {0x35968c,  0x1e220801, 0}, /* FrameRateMgr: fmul s1, s0, s2 */
    {0x359694,  0xbd001001, 1}, /* TK2_MC_FRAME: str s1, [x0, #0x10] */
    {0x359698,  0x1e240864, 0}, /* FrameRateMgr: fmul s4, s3, s4 */
    {0x8dd550,  0x91124260, 0}, /* CameraMgr -> CameraContext: add x0, x19, #0x490 */
    {0x8dd570,  0x14000055, 0}, /* sole caller: b main+0x8dd6c4 */
    {0x8ddefc,  0xbd0c9e60, 0}, /* StickSensitivity: str s0, [x19, #0xc9c] */
    {0x8dd6f8,  0x37080b08, 0}, /* event override check: tbnz w8, #1, 0x8dd858 */
    {0x8dd6fc,  0x37000f55, 0}, /* disable_stick check: tbnz w21, #0, 0x8dd8e4 */
    {0x8dd760,  0xbd042289, 0}, /* stick X store: str s9, [x20, #0x420] */
    {0x8dd764,  0xbd04268a, 0}, /* stick Y store: str s10, [x20, #0x424] */
    {0x8dd7c8,  0x3945228a, 0}, /* ldrb w10, [x20, #0x148] */
    {0x8dd7cc,  0xb9041a89, 1}, /* TK2_MC_STICK: str w9, [x20, #0x418] */
    {0x335928,  0x1e200801, 0}, /* Chase pitch: fmul s1, s0, s0 */
    {0x33592c,  0x1e208802, 1}, /* TK2_MC_CHASE: fnmul s2, s0, s0 */
    {0x335930,  0x1e202008, 0}, /* Chase pitch: fcmp s0, #0.0 */
    {0x335934,  0x1e22cc2d, 0}, /* Chase pitch: fcsel s13, s1, s2, gt */
    {0x2480b50, 0x1e200801, 0}, /* Surf pitch: fmul s1, s0, s0 */
    {0x2480b54, 0x1e208802, 1}, /* TK2_MC_SURF: fnmul s2, s0, s0 */
    {0x2480b58, 0x1e202008, 0}, /* Surf pitch: fcmp s0, #0.0 */
    {0x2480b60, 0x1e22cc28, 0}, /* Surf pitch: fcsel s8, s1, s2, gt */
    {0x248b364, 0x1e200801, 0}, /* Wake pitch: fmul s1, s0, s0 */
    {0x248b368, 0x1e208802, 1}, /* TK2_MC_WAKEBOARD: fnmul s2, s0, s0 */
    {0x248b36c, 0x1e202008, 0}, /* Wake pitch: fcmp s0, #0.0 */
    {0x248b374, 0x1e22cc28, 0}, /* Wake pitch: fcsel s8, s1, s2, gt */
};

static Module m;
static uint32_t word_at(uint64_t off) { uint32_t w; memcpy(&w, m.base + off, 4); return w; }

/* ---- Native ARM64 execution harnesses ---- */

typedef struct {
    uint64_t gpr[18];         /* x0..x17 before / after */
    uint64_t nzcv;            /* NZCV before / after */
    uint64_t pad;
    uint64_t vec[32][2];      /* q0..q31 before / after (16-byte aligned) */
} AbiState;

/* Runs FrameRateMgr::setFrameStep site (main+0x359694) with x0 == x19 == fake_frm and s1 == ratio.
   Verifies every volatile GPR (x0..x17), q0..q31, and NZCV across the trampoline + poisoning HLE wrapper. */
extern void run_frame_abi_probe(void *entry, void *fake_frm, AbiState *in_out);
__asm__(
    ".text\n.p2align 2\n.globl _run_frame_abi_probe\n_run_frame_abi_probe:\n"
    "  sub  sp, sp, #160\n"
    "  stp  x29, x30, [sp, #0]\n"
    "  mov  x29, sp\n"
    "  stp  x19, x20, [sp, #16]\n"
    "  stp  x21, x22, [sp, #32]\n"
    "  stp  x23, x24, [sp, #48]\n"
    "  stp  x25, x26, [sp, #64]\n"
    "  stp  d8,  d9,  [sp, #80]\n"
    "  stp  d10, d11, [sp, #96]\n"
    "  stp  d12, d13, [sp, #112]\n"
    "  stp  d14, d15, [sp, #128]\n"
    "  mov  x20, x0\n"             /* entry */
    "  mov  x19, x1\n"             /* fake_frm (x19 == x0 at 0x359694) */
    "  mov  x21, x2\n"             /* AbiState *in_out */
    /* Load q0..q31 from in_out->vec */
    "  add  x22, x21, #160\n"
    "  ldp  q0,  q1,  [x22, #0]\n"
    "  ldp  q2,  q3,  [x22, #32]\n"
    "  ldp  q4,  q5,  [x22, #64]\n"
    "  ldp  q6,  q7,  [x22, #96]\n"
    "  ldp  q8,  q9,  [x22, #128]\n"
    "  ldp  q10, q11, [x22, #160]\n"
    "  ldp  q12, q13, [x22, #192]\n"
    "  ldp  q14, q15, [x22, #224]\n"
    "  ldp  q16, q17, [x22, #256]\n"
    "  ldp  q18, q19, [x22, #288]\n"
    "  ldp  q20, q21, [x22, #320]\n"
    "  ldp  q22, q23, [x22, #352]\n"
    "  ldp  q24, q25, [x22, #384]\n"
    "  ldp  q26, q27, [x22, #416]\n"
    "  ldp  q28, q29, [x22, #448]\n"
    "  ldp  q30, q31, [x22, #480]\n"
    /* Load NZCV and x0..x17 */
    "  ldr  x23, [x21, #144]\n"
    "  msr  nzcv, x23\n"
    "  ldp  x0,  x1,  [x21, #0]\n"
    "  ldp  x2,  x3,  [x21, #16]\n"
    "  ldp  x4,  x5,  [x21, #32]\n"
    "  ldp  x6,  x7,  [x21, #48]\n"
    "  ldp  x8,  x9,  [x21, #64]\n"
    "  ldp  x10, x11, [x21, #80]\n"
    "  ldp  x12, x13, [x21, #96]\n"
    "  ldp  x14, x15, [x21, #112]\n"
    "  ldp  x16, x17, [x21, #128]\n"
    "  blr  x20\n"
    /* Capture x0..x17, NZCV, q0..q31 back into in_out */
    "  stp  x0,  x1,  [x21, #0]\n"
    "  stp  x2,  x3,  [x21, #16]\n"
    "  stp  x4,  x5,  [x21, #32]\n"
    "  stp  x6,  x7,  [x21, #48]\n"
    "  stp  x8,  x9,  [x21, #64]\n"
    "  stp  x10, x11, [x21, #80]\n"
    "  stp  x12, x13, [x21, #96]\n"
    "  stp  x14, x15, [x21, #112]\n"
    "  stp  x16, x17, [x21, #128]\n"
    "  mrs  x23, nzcv\n"
    "  str  x23, [x21, #144]\n"
    "  add  x22, x21, #160\n"
    "  stp  q0,  q1,  [x22, #0]\n"
    "  stp  q2,  q3,  [x22, #32]\n"
    "  stp  q4,  q5,  [x22, #64]\n"
    "  stp  q6,  q7,  [x22, #96]\n"
    "  stp  q8,  q9,  [x22, #128]\n"
    "  stp  q10, q11, [x22, #160]\n"
    "  stp  q12, q13, [x22, #192]\n"
    "  stp  q14, q15, [x22, #224]\n"
    "  stp  q16, q17, [x22, #256]\n"
    "  stp  q18, q19, [x22, #288]\n"
    "  stp  q20, q21, [x22, #320]\n"
    "  stp  q22, q23, [x22, #352]\n"
    "  stp  q24, q25, [x22, #384]\n"
    "  stp  q26, q27, [x22, #416]\n"
    "  stp  q28, q29, [x22, #448]\n"
    "  stp  q30, q31, [x22, #480]\n"
    "  ldp  d14, d15, [sp, #128]\n"
    "  ldp  d12, d13, [sp, #112]\n"
    "  ldp  d10, d11, [sp, #96]\n"
    "  ldp  d8,  d9,  [sp, #80]\n"
    "  ldp  x25, x26, [sp, #64]\n"
    "  ldp  x23, x24, [sp, #48]\n"
    "  ldp  x21, x22, [sp, #32]\n"
    "  ldp  x19, x20, [sp, #16]\n"
    "  ldp  x29, x30, [sp, #0]\n"
    "  add  sp, sp, #160\n"
    "  ret\n"
);

typedef struct {
    uint64_t x16, x17, nzcv;
    uint32_t w9, w10, w21;
} StickProbeRegs;

/* Runs stick veneer at main+0x8dd7cc (resuming at ret at 0x8dd7d0) with x20=cam_ctx, w21, w10, w9, x16, x17, NZCV. */
extern void run_stick_probe(void *entry, void *cam_ctx, StickProbeRegs *regs);
__asm__(
    ".text\n.p2align 2\n.globl _run_stick_probe\n_run_stick_probe:\n"
    "  sub  sp, sp, #64\n"
    "  stp  x29, x30, [sp, #0]\n"
    "  mov  x29, sp\n"
    "  stp  x19, x20, [sp, #16]\n"
    "  stp  x21, x22, [sp, #32]\n"
    "  str  x23, [sp, #48]\n"
    "  mov  x19, x0\n"             /* entry */
    "  mov  x20, x1\n"             /* cam_ctx */
    "  mov  x22, x2\n"             /* regs */
    "  ldr  x16, [x22, #0]\n"
    "  ldr  x17, [x22, #8]\n"
    "  ldr  x23, [x22, #16]\n"
    "  msr  nzcv, x23\n"
    "  ldr  w9,  [x22, #24]\n"
    "  ldr  w10, [x22, #28]\n"
    "  ldr  w21, [x22, #32]\n"
    "  blr  x19\n"
    "  str  x16, [x22, #0]\n"
    "  str  x17, [x22, #8]\n"
    "  mrs  x23, nzcv\n"
    "  str  x23, [x22, #16]\n"
    "  str  w9,  [x22, #24]\n"
    "  str  w10, [x22, #28]\n"
    "  str  w21, [x22, #32]\n"
    "  ldr  x23, [sp, #48]\n"
    "  ldp  x21, x22, [sp, #32]\n"
    "  ldp  x19, x20, [sp, #16]\n"
    "  ldp  x29, x30, [sp, #0]\n"
    "  add  sp, sp, #64\n"
    "  ret\n"
);

typedef struct {
    float s0, s1, s2;
    uint32_t pad;
    uint64_t x16, x17, nzcv;
} PitchProbeRegs;

/* Runs a pitch veneer (main+0x33592c / 0x2480b54 / 0x248b368, resuming at ret at site+4). */
extern void run_pitch_probe(void *entry, PitchProbeRegs *regs);
__asm__(
    ".text\n.p2align 2\n.globl _run_pitch_probe\n_run_pitch_probe:\n"
    "  sub  sp, sp, #48\n"
    "  stp  x29, x30, [sp, #0]\n"
    "  mov  x29, sp\n"
    "  stp  x19, x20, [sp, #16]\n"
    "  str  x21, [sp, #32]\n"
    "  mov  x19, x0\n"
    "  mov  x20, x1\n"
    "  ldr  s0,  [x20, #0]\n"
    "  ldr  s1,  [x20, #4]\n"
    "  ldr  s2,  [x20, #8]\n"
    "  ldr  x16, [x20, #16]\n"
    "  ldr  x17, [x20, #24]\n"
    "  ldr  x21, [x20, #32]\n"
    "  msr  nzcv, x21\n"
    "  blr  x19\n"
    "  str  s0,  [x20, #0]\n"
    "  str  s1,  [x20, #4]\n"
    "  str  s2,  [x20, #8]\n"
    "  str  x16, [x20, #16]\n"
    "  str  x17, [x20, #24]\n"
    "  mrs  x21, nzcv\n"
    "  str  x21, [x20, #32]\n"
    "  ldr  x21, [sp, #32]\n"
    "  ldp  x19, x20, [sp, #16]\n"
    "  ldp  x29, x30, [sp, #0]\n"
    "  add  sp, sp, #48\n"
    "  ret\n"
);

static int near_f(float a, float b, float tol) { return fabsf(a - b) <= tol; }

static void init_module(int populate_base, int populate_mouse) {
    memset(&m, 0, sizeof m);
    m.name = "main";
    m.file_size = FILE_SIZE;
    m.size = SIZE;
    m.text_end = TEXT_END;
    m.ro_off = RO_OFF;
    m.data_off = DATA_OFF;
    m.key_off = KEY_OFF;
    m.patch_off = PATCH_OFF;
    m.base = mmap(NULL, m.size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (m.base == MAP_FAILED) { perror("mmap"); exit(2); }
    if (populate_base) {
        for (size_t i = 0; i < sizeof BASE_SITES / sizeof *BASE_SITES; i++)
            memcpy(m.base + BASE_SITES[i].off, &BASE_SITES[i].word, 4);
    }
    if (populate_mouse) {
        for (size_t i = 0; i < sizeof MOUSE_SITES / sizeof *MOUSE_SITES; i++)
            memcpy(m.base + MOUSE_SITES[i].off, &MOUSE_SITES[i].word, 4);
    }
}

static void run_frame_with_abi_check(float ratio, float *fake_frm) {
    AbiState st;
    memset(&st, 0, sizeof st);
    st.gpr[0] = (uint64_t)(uintptr_t)fake_frm;
    for (unsigned i = 1; i < 18; i++) st.gpr[i] = 0x1111000022220000ULL + i * 0x101ULL;
    st.nzcv = 0x60000000ULL; /* Z=1, C=1, N=0, V=0 */
    for (unsigned i = 0; i < 32; i++) {
        st.vec[i][0] = 0xa000000000000000ULL + i * 0x111111ULL;
        st.vec[i][1] = 0xb000000000000000ULL + i * 0x222222ULL;
    }
    /* s1 is the low 32 bits of q1, holding the new 30 Hz frame ratio. */
    uint32_t rbits = 0;
    memcpy(&rbits, &ratio, 4);
    st.vec[1][0] = (st.vec[1][0] & 0xffffffff00000000ULL) | rbits;

    AbiState expected = st;
    run_frame_abi_probe(m.base + 0x359694, fake_frm, &st);

    CHECK(near_f(fake_frm[4], ratio, 1e-7f), "frame veneer did not store ratio to [x0, #0x10]: got %g want %g",
          fake_frm[4], ratio);
    for (unsigned i = 0; i < 18; i++)
        CHECK(st.gpr[i] == expected.gpr[i], "frame ABI clobbered x%u: got %#llx want %#llx",
              i, (unsigned long long)st.gpr[i], (unsigned long long)expected.gpr[i]);
    CHECK(st.nzcv == expected.nzcv, "frame ABI clobbered NZCV: got %#llx want %#llx",
          (unsigned long long)st.nzcv, (unsigned long long)expected.nzcv);
    for (unsigned i = 0; i < 32; i++)
        CHECK(st.vec[i][0] == expected.vec[i][0] && st.vec[i][1] == expected.vec[i][1],
              "frame ABI clobbered q%u", i);
}

static void run_native_checks(void) {
    /* Verify all 5 patched sites became B instructions and all 20 guard words stayed unchanged. */
    for (size_t i = 0; i < sizeof MOUSE_SITES / sizeof *MOUSE_SITES; i++) {
        uint32_t w = word_at(MOUSE_SITES[i].off);
        if (MOUSE_SITES[i].patched) {
            CHECK((w & 0xfc000000u) == 0x14000000u, "site %#x not a B: %#x", MOUSE_SITES[i].off, w);
        } else {
            CHECK(w == MOUSE_SITES[i].word, "guard %#x changed: got %#x want %#x",
                  MOUSE_SITES[i].off, w, MOUSE_SITES[i].word);
        }
    }

    /* Place ARM64 `ret` (0xd65f03c0) at every resume address so each veneer returns cleanly to our probe. */
    const uint32_t ret_insn = 0xd65f03c0u;
    const uint32_t resume_sites[5] = {0x359698, 0x8dd7d0, 0x335930, 0x2480b58, 0x248b36c};
    for (unsigned i = 0; i < 5; i++) memcpy(m.base + resume_sites[i], &ret_insn, 4);

    /* Make text and patch-area tail RX (data page stays RW). */
    if (mprotect(m.base, RO_OFF, PROT_READ | PROT_EXEC) != 0) { perror("mprotect text"); exit(2); }
    if (mprotect(m.base + PATCH_OFF, DATA_PAGE - PATCH_OFF, PROT_READ | PROT_EXEC) != 0) { perror("mprotect tail"); exit(2); }
    sys_icache_invalidate(m.base, RO_OFF);
    sys_icache_invalidate(m.base + PATCH_OFF, DATA_PAGE - PATCH_OFF);

    /* Fake FrameRateMgr ([+0x10] = ratio) and fake CameraMgr (CameraContext = +0x490, StickSens = +0xc9c). */
    float fake_frm[16];
    memset(fake_frm, 0, sizeof fake_frm);
    uint8_t fake_cam_mgr[0x1000];
    memset(fake_cam_mgr, 0, sizeof fake_cam_mgr);
    uint8_t *cam_ctx = fake_cam_mgr + 0x490;
    float sens = 1.6f;
    memcpy(fake_cam_mgr + 0xc9c, &sens, 4);

    /* 1. ABI check with mouse OFF: full register/SIMD/NZCV preservation and inactive state. */
    test_mouse_on = 0;
    test_now_ns = 1000000000ULL;
    run_frame_with_abi_check(0.5f, fake_frm);
    CHECK(runtime_tk2_mouse_camera_active() == 0, "mouse off should be inactive");
    CHECK(runtime_tk2_mouse_camera_move(10.0, -5.0, 50, 0) == 0, "move should return 0 when inactive");

    /* 2. Stick hook pass-through when motion==0: records read=1 and live StickSensitivity, keeps controller stick & w9. */
    float init_stick[2] = {0.35f, -0.45f};
    memcpy(cam_ctx + 0x420, init_stick, sizeof init_stick);
    StickProbeRegs sr = {.x16 = 0xfeedface00000016ULL, .x17 = 0xfeedface00000017ULL,
                         .nzcv = 0xa0000000ULL, .w9 = 0x17du, .w10 = 0x0u, .w21 = 0x0u};
    run_stick_probe(m.base + 0x8dd7cc, cam_ctx, &sr);
    CHECK(sr.x16 == 0xfeedface00000016ULL && sr.x17 == 0xfeedface00000017ULL && sr.nzcv == 0xa0000000ULL,
          "stick pass-through clobbered x16/x17/NZCV");
    CHECK(sr.w9 == 0x17du && sr.w10 == 0x0u && sr.w21 == 0x0u, "stick pass-through altered w9/w10/w21");
    float got_stick[2] = {0, 0};
    memcpy(got_stick, cam_ctx + 0x420, sizeof got_stick);
    uint32_t got_418 = 0;
    memcpy(&got_418, cam_ctx + 0x418, 4);
    CHECK(got_stick[0] == 0.35f && got_stick[1] == -0.45f && got_418 == 0x17du,
          "stick pass-through changed controller stick (%g,%g) or flags %#x", got_stick[0], got_stick[1], got_418);

    /* 3. Pitch veneers pass-through when motion==0: original fnmul s2, s0, s0. */
    const uint32_t pitch_sites[3] = {0x33592c, 0x2480b54, 0x248b368};
    for (unsigned i = 0; i < 3; i++) {
        PitchProbeRegs pr = {.s0 = -2.0f, .s1 = 4.0f, .s2 = 99.0f,
                             .x16 = 0x1600ULL + i, .x17 = 0x1700ULL + i, .nzcv = 0x50000000ULL};
        run_pitch_probe(m.base + pitch_sites[i], &pr);
        CHECK(near_f(pr.s0, -2.0f, 1e-6f) && near_f(pr.s1, 4.0f, 1e-6f) && near_f(pr.s2, -4.0f, 1e-6f),
              "pitch[%u] zero-motion wrong: s0=%g s1=%g s2=%g", i, pr.s0, pr.s1, pr.s2);
        CHECK(pr.x16 == 0x1600ULL + i && pr.x17 == 0x1700ULL + i && pr.nzcv == 0x50000000ULL,
              "pitch[%u] zero-motion clobbered x16/x17/NZCV", i);
    }

    /* 4. Activate direct mouse camera: mouse ON + frame sees read==1 -> active==1, ABI preserved. */
    test_mouse_on = 1;
    test_now_ns = 1016000000ULL;
    run_frame_with_abi_check(0.5f, fake_frm);
    CHECK(runtime_tk2_mouse_camera_active() == 1, "expected active=1 after camera stick read");

    /* 5. Accumulate mouse motion (with non-finite ignored), commit at 60 fps (ratio=0.5), sens=1.6. */
    CHECK(runtime_tk2_mouse_camera_move(10.0, -10.0, 50, 0) == 1, "move failed while active");
    CHECK(runtime_tk2_mouse_camera_move(NAN, INFINITY, 50, 0) == 1, "non-finite move should return 1 safely");
    /* Next stick read refreshes last_read; then frame publishes motion. */
    run_stick_probe(m.base + 0x8dd7cc, cam_ctx, &sr);
    test_now_ns = 1032000000ULL;
    run_frame_with_abi_check(0.5f, fake_frm);

    /* Now stick hook injects motion and clears idle bits 3 & 5 (0x28) while preserving other w9 bits! */
    memcpy(cam_ctx + 0x420, init_stick, sizeof init_stick);
    sr = (StickProbeRegs){.x16 = 0xaaaa0016ULL, .x17 = 0xbbbb0017ULL, .nzcv = 0x90000000ULL,
                          .w9 = 0x17du, .w10 = 0x0u, .w21 = 0x0u};
    run_stick_probe(m.base + 0x8dd7cc, cam_ctx, &sr);
    memcpy(got_stick, cam_ctx + 0x420, sizeof got_stick);
    memcpy(&got_418, cam_ctx + 0x418, 4);
    const float want_x = (float)(0.9 / (1.6 * 1.78 * 0.5));
    const float want_y = (float)(0.9 / (1.6 * 0.5));
    CHECK(near_f(got_stick[0], want_x, 1e-5f) && near_f(got_stick[1], want_y, 1e-5f),
          "injected stick wrong: got (%g, %g) want (%g, %g)", got_stick[0], got_stick[1], want_x, want_y);
    CHECK(sr.w9 == (0x17du & ~0x28u) && got_418 == (0x17du & ~0x28u),
          "idle bits 3&5 not cleared properly: w9=%#x [418]=%#x want %#x", sr.w9, got_418, 0x17du & ~0x28u);
    CHECK(sr.x16 == 0xaaaa0016ULL && sr.x17 == 0xbbbb0017ULL && sr.nzcv == 0x90000000ULL,
          "stick active injection clobbered x16/x17/NZCV");

    /* 6. Pitch veneers when motion != 0: linear s0 * (1.6 / 2.0892) in BOTH s1 and s2! */
    const float pscale = 1.6f / 2.0892f;
    for (unsigned i = 0; i < 3; i++) {
        PitchProbeRegs pr = {.s0 = -2.5f, .s1 = 6.25f, .s2 = 99.0f,
                             .x16 = 0x2600ULL + i, .x17 = 0x2700ULL + i, .nzcv = 0x30000000ULL};
        run_pitch_probe(m.base + pitch_sites[i], &pr);
        float want_p = -2.5f * pscale;
        CHECK(near_f(pr.s0, -2.5f, 1e-6f) && near_f(pr.s1, want_p, 1e-5f) && near_f(pr.s2, want_p, 1e-5f),
              "pitch[%u] active wrong: s0=%g s1=%g s2=%g want %g", i, pr.s0, pr.s1, pr.s2, want_p);
        CHECK(pr.x16 == 0x2600ULL + i && pr.x17 == 0x2700ULL + i && pr.nzcv == 0x30000000ULL,
              "pitch[%u] active clobbered x16/x17/NZCV", i);
    }

    /* 7. Micro-movement (< 0.01 squared magnitude) STILL clears idle bits 3 & 5, and live StickSensitivity (2.4f) scales 1:1! */
    sens = 2.4f;
    memcpy(fake_cam_mgr + 0xc9c, &sens, 4);
    run_stick_probe(m.base + 0x8dd7cc, cam_ctx, &sr); /* captures sens=2.4f */
    CHECK(runtime_tk2_mouse_camera_move(0.5, 0.5, 50, 1) == 1, "invert_y micro-move failed");
    test_now_ns = 1048000000ULL;
    run_frame_with_abi_check(1.0f, fake_frm); /* 30 fps (ratio=1.0), invert_y=1 -> +Y */
    sr = (StickProbeRegs){.w9 = 0x28u, .w10 = 0x0u, .w21 = 0x0u};
    run_stick_probe(m.base + 0x8dd7cc, cam_ctx, &sr);
    memcpy(got_stick, cam_ctx + 0x420, sizeof got_stick);
    memcpy(&got_418, cam_ctx + 0x418, 4);
    const float micro_x = (float)(0.045 / (2.4 * 1.78 * 1.0));
    const float micro_y = (float)(0.045 / (2.4 * 1.0));
    CHECK(near_f(got_stick[0], micro_x, 1e-5f) && near_f(got_stick[1], micro_y, 1e-5f),
          "sens=2.4 micro stick wrong: got (%g, %g) want (%g, %g)", got_stick[0], got_stick[1], micro_x, micro_y);
    CHECK(got_stick[0] * got_stick[0] + got_stick[1] * got_stick[1] < 0.01f, "expected micro-movement < 0.01^0.5");
    CHECK(sr.w9 == 0u && got_418 == 0u, "micro-movement failed to clear idle bits: w9=%#x [418]=%#x", sr.w9, got_418);

    /* 8. Low-ratio clamp (ratio=0.01 clamped to 0.05) and invalid StickSensitivity fallback (0 -> 1.6f). */
    sens = 0.0f;
    memcpy(fake_cam_mgr + 0xc9c, &sens, 4);
    run_stick_probe(m.base + 0x8dd7cc, cam_ctx, &sr);
    CHECK(runtime_tk2_mouse_camera_move(1.0, 0.0, 50, 0) == 1, "low-ratio move failed");
    test_now_ns = 1064000000ULL;
    run_frame_with_abi_check(0.01f, fake_frm);
    run_stick_probe(m.base + 0x8dd7cc, cam_ctx, &sr);
    memcpy(got_stick, cam_ctx + 0x420, sizeof got_stick);
    const float clamp_x = (float)(0.09 / (1.6 * 1.78 * 0.05));
    CHECK(near_f(got_stick[0], clamp_x, 1e-4f), "low-ratio clamp / sens fallback wrong: got %g want %g",
          got_stick[0], clamp_x);

    /* 9. disable_stick (w21 bit 0) and event_override (w10 bit 1) guards: must NOT overwrite stick,
       set read=1, OR linearize pitch hooks even when non-zero motion is on the data page! */
    sens = 1.6f;
    memcpy(fake_cam_mgr + 0xc9c, &sens, 4);
    CHECK(runtime_tk2_mouse_camera_move(10.0, 0.0, 50, 0) == 1, "move before guard check");
    test_now_ns = 1080000000ULL;
    run_frame_with_abi_check(0.5f, fake_frm); /* publishes non-zero motion, clears read=0 and injected=0 */
    /* Before stick hook runs on this frame, pitch hooks must NOT linearize yet (injected == 0). */
    for (unsigned i = 0; i < 3; i++) {
        PitchProbeRegs pr = {.s0 = -2.0f, .s1 = 4.0f, .s2 = 99.0f};
        run_pitch_probe(m.base + pitch_sites[i], &pr);
        CHECK(near_f(pr.s1, 4.0f, 1e-6f) && near_f(pr.s2, -4.0f, 1e-6f),
              "pitch[%u] linearized before stick hook ran: s1=%g s2=%g", i, pr.s1, pr.s2);
    }
    memcpy(cam_ctx + 0x420, init_stick, sizeof init_stick);
    sr = (StickProbeRegs){.w9 = 0x28u, .w10 = 0x0u, .w21 = 0x1u}; /* disable_stick = 1 */
    run_stick_probe(m.base + 0x8dd7cc, cam_ctx, &sr);
    memcpy(got_stick, cam_ctx + 0x420, sizeof got_stick);
    CHECK(got_stick[0] == 0.35f && got_stick[1] == -0.45f && sr.w9 == 0x28u,
          "disable_stick guard failed to block injection");
    for (unsigned i = 0; i < 3; i++) {
        PitchProbeRegs pr = {.s0 = -2.0f, .s1 = 4.0f, .s2 = 99.0f};
        run_pitch_probe(m.base + pitch_sites[i], &pr);
        CHECK(near_f(pr.s1, 4.0f, 1e-6f) && near_f(pr.s2, -4.0f, 1e-6f),
              "pitch[%u] linearized after disable_stick skip: s1=%g s2=%g", i, pr.s1, pr.s2);
    }
    sr = (StickProbeRegs){.w9 = 0x28u, .w10 = 0x2u, .w21 = 0x0u}; /* event_override = 1 */
    run_stick_probe(m.base + 0x8dd7cc, cam_ctx, &sr);
    memcpy(got_stick, cam_ctx + 0x420, sizeof got_stick);
    CHECK(got_stick[0] == 0.35f && got_stick[1] == -0.45f && sr.w9 == 0x28u,
          "event_override guard failed to block injection");
    for (unsigned i = 0; i < 3; i++) {
        PitchProbeRegs pr = {.s0 = -2.0f, .s1 = 4.0f, .s2 = 99.0f};
        run_pitch_probe(m.base + pitch_sites[i], &pr);
        CHECK(near_f(pr.s1, 4.0f, 1e-6f) && near_f(pr.s2, -4.0f, 1e-6f),
              "pitch[%u] linearized after event_override skip: s1=%g s2=%g", i, pr.s1, pr.s2);
    }

    /* 10. Exact 80 ms grace boundary: since neither guard set read=1, last_read is still 1080000000. */
    test_now_ns = 1080000000ULL + 79999999ULL;
    run_frame_with_abi_check(0.5f, fake_frm);
    CHECK(runtime_tk2_mouse_camera_active() == 1, "79,999,999 ns should still be active");
    test_now_ns = 1080000000ULL + 80000000ULL;
    run_frame_with_abi_check(0.5f, fake_frm);
    CHECK(runtime_tk2_mouse_camera_active() == 0, "80,000,000 ns boundary must deactivate");

    /* 11. Unpause: stick hook runs normally -> frame reactivates immediately; ratio<=0 deactivates. */
    sr = (StickProbeRegs){.w9 = 0x0u, .w10 = 0x0u, .w21 = 0x0u};
    run_stick_probe(m.base + 0x8dd7cc, cam_ctx, &sr);
    test_now_ns = 1200000000ULL;
    run_frame_with_abi_check(0.5f, fake_frm);
    CHECK(runtime_tk2_mouse_camera_active() == 1, "unpause should reactivate");
    run_stick_probe(m.base + 0x8dd7cc, cam_ctx, &sr);
    test_now_ns = 1216000000ULL;
    run_frame_with_abi_check(0.0f, fake_frm);
    CHECK(runtime_tk2_mouse_camera_active() == 0, "ratio==0 must deactivate");

    /* 12. Focus-loss reset clears active, motion, read, injected, and accumulated deltas. */
    run_stick_probe(m.base + 0x8dd7cc, cam_ctx, &sr);
    test_now_ns = 1232000000ULL;
    run_frame_with_abi_check(0.5f, fake_frm);
    CHECK(runtime_tk2_mouse_camera_active() == 1, "should be active before reset");
    CHECK(runtime_tk2_mouse_camera_move(20.0, 20.0, 50, 0) == 1, "move before reset");
    runtime_tk2_mouse_camera_reset();
    CHECK(runtime_tk2_mouse_camera_active() == 0, "reset must clear active");
    CHECK(runtime_tk2_mouse_camera_move(5.0, 5.0, 50, 0) == 0, "move after reset must return 0");
    test_now_ns = 1248000000ULL;
    run_frame_with_abi_check(0.5f, fake_frm);
    CHECK(runtime_tk2_mouse_camera_active() == 0, "reset must also clear last_read/read so frame stays inactive");

    /* 13. Long pause / frame gap (>80 ms) with active=1, stale read=1, and move() deltas:
       - active() and move() enforce the 80 ms staleness deadline even without a frame callback;
       - frame() drops stale read=1 and pre-pause backlog on the first resumed frame (zero camera jump). */
    /* 13a: active() & move() called during pause (>80 ms elapsed without frame callback). */
    sr = (StickProbeRegs){.w9 = 0x0u, .w10 = 0x0u, .w21 = 0x0u};
    run_stick_probe(m.base + 0x8dd7cc, cam_ctx, &sr);
    test_now_ns = 1264000000ULL;
    run_frame_with_abi_check(0.5f, fake_frm);
    CHECK(runtime_tk2_mouse_camera_active() == 1, "13a: expected active before pause");
    run_stick_probe(m.base + 0x8dd7cc, cam_ctx, &sr); /* leaves stale read=1 before pause */
    test_now_ns = 1264000000ULL + 16000000ULL;        /* 16 ms: still fresh */
    CHECK(runtime_tk2_mouse_camera_move(40.0, -30.0, 50, 0) == 1, "13a: fresh move before pause");
    test_now_ns = 1264000000ULL + 80000000ULL;        /* 80 ms elapsed without frame callback */
    CHECK(runtime_tk2_mouse_camera_active() == 0, "13a: active() must go stale at 80 ms without frame callback");
    CHECK(runtime_tk2_mouse_camera_move(50.0, -50.0, 50, 0) == 0, "13a: move() must reject at 80 ms without frame callback");
    test_now_ns = 1264000000ULL + 200000000ULL;       /* resume after 200 ms pause */
    run_frame_with_abi_check(0.5f, fake_frm);         /* stale read=1 must be discarded! */
    CHECK(runtime_tk2_mouse_camera_active() == 0, "13a: first resumed frame after >80 ms gap must stay inactive");
    memcpy(cam_ctx + 0x420, init_stick, sizeof init_stick);
    sr = (StickProbeRegs){.w9 = 0x28u, .w10 = 0x0u, .w21 = 0x0u};
    run_stick_probe(m.base + 0x8dd7cc, cam_ctx, &sr);
    memcpy(got_stick, cam_ctx + 0x420, sizeof got_stick);
    CHECK(got_stick[0] == 0.35f && got_stick[1] == -0.45f && sr.w9 == 0x28u,
          "13a: camera jumped on first resumed frame: got (%g, %g) w9=%#x", got_stick[0], got_stick[1], sr.w9);

    /* 13b: neither active() nor move() called during the >80 ms gap (pre-pause deltas + stale read=1 reach frame() directly). */
    test_now_ns += 16000000ULL;
    run_frame_with_abi_check(0.5f, fake_frm); /* reactivates from 13a's resumed stick read */
    CHECK(runtime_tk2_mouse_camera_active() == 1, "13b: should reactivate cleanly on next live frame");
    run_stick_probe(m.base + 0x8dd7cc, cam_ctx, &sr); /* sets read=1 */
    CHECK(runtime_tk2_mouse_camera_move(60.0, -40.0, 50, 0) == 1, "13b: pre-pause move accumulated");
    test_now_ns += 150000000ULL; /* 150 ms pause: jump straight to resumed frame() */
    run_frame_with_abi_check(0.5f, fake_frm);
    CHECK(runtime_tk2_mouse_camera_active() == 0, "13b: first resumed frame after 150 ms gap must stay inactive");
    memcpy(cam_ctx + 0x420, init_stick, sizeof init_stick);
    sr = (StickProbeRegs){.w9 = 0x28u, .w10 = 0x0u, .w21 = 0x0u};
    run_stick_probe(m.base + 0x8dd7cc, cam_ctx, &sr);
    memcpy(got_stick, cam_ctx + 0x420, sizeof got_stick);
    CHECK(got_stick[0] == 0.35f && got_stick[1] == -0.45f && sr.w9 == 0x28u,
          "13b: backlog leaked into resumed frame: got (%g, %g) w9=%#x", got_stick[0], got_stick[1], sr.w9);
    for (unsigned i = 0; i < 3; i++) {
        PitchProbeRegs pr = {.s0 = -2.0f, .s1 = 4.0f, .s2 = 99.0f};
        run_pitch_probe(m.base + pitch_sites[i], &pr);
        CHECK(near_f(pr.s1, 4.0f, 1e-6f) && near_f(pr.s2, -4.0f, 1e-6f),
              "13b: pitch[%u] linearized on resumed frame: s1=%g s2=%g", i, pr.s1, pr.s2);
    }
    test_now_ns += 16000000ULL;
    run_frame_with_abi_check(0.5f, fake_frm);
    CHECK(runtime_tk2_mouse_camera_active() == 1, "13b: should reactivate cleanly on second resumed frame");

    /* 14. Timestamp serialization inside tk2_mc_lock & non-monotonic guard:
       - Peer thread calling active() + move() while frame() holds tk2_mc_lock must NOT call
         runtime_now_ns() concurrently (proving timestamp reads are serialized inside the mutex),
         and its move() delta must be preserved for the next frame without false expiry.
       - Equal or slightly-behind timestamps (now <= last_frame / last_read) must NOT underflow
         unsigned subtraction or falsely expire active() / move() / frame(). */
    atomic_store(&test_now_concurrent_overlap, 0);
    atomic_store(&test_interleave_active_ret, -1);
    atomic_store(&test_interleave_move_ret, -1);
    sr = (StickProbeRegs){.w9 = 0x0u, .w10 = 0x0u, .w21 = 0x0u};
    run_stick_probe(m.base + 0x8dd7cc, cam_ctx, &sr);
    atomic_store(&test_interleave_trigger, 1);
    run_frame_with_abi_check(0.5f, fake_frm);
    pthread_join(test_interleave_thread, NULL);
    CHECK(atomic_load(&test_now_concurrent_overlap) == 0,
          "14: runtime_now_ns() was called outside tk2_mc_lock (overlap=%d)",
          atomic_load(&test_now_concurrent_overlap));
    CHECK(atomic_load(&test_interleave_active_ret) == 1 && atomic_load(&test_interleave_move_ret) == 1,
          "14: interleaved active/move falsely expired (active=%d move=%d)",
          atomic_load(&test_interleave_active_ret), atomic_load(&test_interleave_move_ret));

    /* Verify slightly-behind timestamp (now < last_frame) does not underflow or drop the queued delta. */
    uint64_t saved_now = atomic_load(&test_now_ns);
    atomic_store(&test_now_ns, saved_now - 1000ULL);
    CHECK(runtime_tk2_mouse_camera_active() == 1, "14: now < last_frame falsely expired active()");
    CHECK(runtime_tk2_mouse_camera_move(10.0, 0.0, 50, 0) == 1, "14: now < last_frame falsely dropped move()");
    run_stick_probe(m.base + 0x8dd7cc, cam_ctx, &sr);
    run_frame_with_abi_check(0.5f, fake_frm); /* publishes both 10.0 + 10.0 = 20.0 pts */
    CHECK(runtime_tk2_mouse_camera_active() == 1, "14: now < last_frame falsely deactivated frame()");
    memcpy(cam_ctx + 0x420, init_stick, sizeof init_stick);
    run_stick_probe(m.base + 0x8dd7cc, cam_ctx, &sr);
    memcpy(got_stick, cam_ctx + 0x420, sizeof got_stick);
    const float want_20 = (float)(1.8 / (1.6 * 1.78 * 0.5));
    CHECK(near_f(got_stick[0], want_20, 1e-4f),
          "14: interleaved + non-monotonic deltas lost: got %g want %g", got_stick[0], want_20);
    atomic_store(&test_now_ns, saved_now + 16000000ULL);
}

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "run";

    if (!strcmp(mode, "all-zero")) {
        init_module(1, 0);
        runtime_game_patches(&m);
        printf("UNEXPECTED_SUCCESS\n");
        return 1;
    }
    if (!strcmp(mode, "truncated-text")) {
        init_module(1, 1);
        m.text_end = 0x2480000; /* cuts off Surf/Wakeboard sites */
        runtime_game_patches(&m);
        printf("UNEXPECTED_SUCCESS\n");
        return 1;
    }
    if (!strcmp(mode, "bad-page-layout")) {
        init_module(1, 1);
        m.size = DATA_PAGE + 0x2000; /* not page + 0x4000 */
        runtime_game_patches(&m);
        printf("UNEXPECTED_SUCCESS\n");
        return 1;
    }
    if (!strncmp(mode, "corrupt:", 8)) {
        unsigned idx = (unsigned)strtoul(mode + 8, NULL, 10);
        if (idx >= sizeof MOUSE_SITES / sizeof *MOUSE_SITES) return 2;
        init_module(1, 1);
        uint32_t bad = MOUSE_SITES[idx].word ^ 0x00000001u;
        memcpy(m.base + MOUSE_SITES[idx].off, &bad, 4);
        runtime_game_patches(&m);
        printf("UNEXPECTED_SUCCESS\n");
        return 1;
    }
    if (!strcmp(mode, "veneer-in-use")) {
        init_module(1, 1);
        m.base[BLOCK + MOUSE_VENEER_OFF + 40] = 0x55;
        runtime_game_patches(&m);
        printf("UNEXPECTED_SUCCESS\n");
        return 1;
    }
    if (!strcmp(mode, "data-in-use")) {
        init_module(1, 1);
        m.base[DATA_PAGE + MOUSE_PAGE_OFF + 8] = 0x77;
        runtime_game_patches(&m);
        printf("UNEXPECTED_SUCCESS\n");
        return 1;
    }
    if (!strcmp(mode, "opt-out")) {
        init_module(1, 1);
        runtime_game_patches(&m);
        for (size_t i = 0; i < sizeof MOUSE_SITES / sizeof *MOUSE_SITES; i++)
            CHECK(word_at(MOUSE_SITES[i].off) == MOUSE_SITES[i].word,
                  "opt-out modified site %#x", MOUSE_SITES[i].off);
        for (unsigned i = 0; i < MOUSE_VENEER_BYTES; i++)
            CHECK(m.base[BLOCK + MOUSE_VENEER_OFF + i] == 0, "opt-out wrote veneer byte +%u", i);
        printf("%u failures; %s\n", failures, mode);
        return failures != 0;
    }

    init_module(1, 1);
    runtime_game_patches(&m);
    run_native_checks();
    printf("%u failures; %s\n", failures, mode);
    return failures != 0;
}
