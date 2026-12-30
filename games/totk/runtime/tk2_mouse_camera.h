/* Mac Tears of the Kingdom NS2 (GAME_TOTK2, v1.4.3) direct mouse camera (inspired by PR #2231 by @xiaoTN).
   Feeds relative mouse motion into CameraContext's shaped right-stick slot after deadzone, clamping,
   StickExponent, and controller axis-inversion, scaled by FrameRateMgr's live 30 Hz frame ratio and
   CameraMgr's live StickSensitivity so mouse degrees per point stay 1:1 across frame rates and in-game
   camera speed settings. Linearizes the three quadratic-pitch camera actions (Chase, ShieldSurfing,
   Wakeboard) while direct mouse motion is non-zero; the game still owns camera pose, collisions,
   aiming speeds, cutscenes, and transitions.

   Opt-out: TOTK_MOUSE_DIRECT=0 leaves all verified game instructions untouched and falls back to
   stick emulation (shared/runtime/mouse_look.h). */
#pragma once
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    TK2_MOUSE_CAMERA_PAGE_OFFSET = 0x200u,
    TK2_MOUSE_CAMERA_VENEER_WORDS = 62u,   /* 10 + 19 + 3*11 = 62 words (248 bytes) */
    TK2_MOUSE_STALE_NS = 80000000u,        /* 80 ms staleness deadline across pauses / frame gaps */
};

typedef struct {
    _Atomic uint64_t motion;      /* +0x00: packed { float x, float y } (0 = idle / controller pass-through) */
    _Atomic uint32_t read;        /* +0x08: set to 1 by CameraContext stick hook when gameplay camera accepts input */
    _Atomic uint32_t sens_bits;   /* +0x0c: live StickSensitivity float bits from [CameraMgr + 0xc9c] */
    float pitch_scale;            /* +0x10: 1.6f / 2.0892f for cubic-Bezier pitch cameras */
    _Atomic uint32_t injected;    /* +0x14: set to 1 only when stick hook actually injected motion on this frame */
} Tk2MouseCameraPage;

enum {
    TK2_MOUSE_MOTION_SLOT = TK2_MOUSE_CAMERA_PAGE_OFFSET + offsetof(Tk2MouseCameraPage, motion),
    TK2_MOUSE_READ_SLOT = TK2_MOUSE_CAMERA_PAGE_OFFSET + offsetof(Tk2MouseCameraPage, read),
    TK2_MOUSE_SENS_SLOT = TK2_MOUSE_CAMERA_PAGE_OFFSET + offsetof(Tk2MouseCameraPage, sens_bits),
    TK2_MOUSE_PITCH_SLOT = TK2_MOUSE_CAMERA_PAGE_OFFSET + offsetof(Tk2MouseCameraPage, pitch_scale),
    TK2_MOUSE_INJECTED_SLOT = TK2_MOUSE_CAMERA_PAGE_OFFSET + offsetof(Tk2MouseCameraPage, injected),
};

_Static_assert(TK2_MOUSE_CAMERA_PAGE_OFFSET >= DOF_DATA_SLOT + 4,
               "tk2 mouse camera fields must follow the effects page slots on the data page");
_Static_assert(TK2_MOUSE_CAMERA_PAGE_OFFSET + sizeof(Tk2MouseCameraPage) <= 0x4000,
               "tk2 mouse camera fields must fit within the 16 KiB data page");
_Static_assert((TK2_MOUSE_MOTION_SLOT & 7) == 0 && (TK2_MOUSE_READ_SLOT & 3) == 0 &&
               (TK2_MOUSE_SENS_SLOT & 3) == 0 && (TK2_MOUSE_PITCH_SLOT & 3) == 0 &&
               (TK2_MOUSE_INJECTED_SLOT & 3) == 0,
               "tk2 mouse camera data-page slots must match ARM64 load/store alignment");

static Tk2MouseCameraPage *tk2_mc_page;
static _Atomic int tk2_mc_active;
static pthread_mutex_t tk2_mc_lock = PTHREAD_MUTEX_INITIALIZER;
static double tk2_mc_x, tk2_mc_y;
static uint64_t tk2_mc_last_read;
static uint64_t tk2_mc_last_frame;

/* Target HLE wrapper invoked by tk2_mouse_camera_frame_trampoline (non-static so the asm symbol resolves cleanly). */
void *g_tk2_mouse_camera_frame_fn;

#if defined(__aarch64__)
/* Full register-preserving trampoline for the mid-function FrameRateMgr::setFrameStep hook (main+0x359694).
   The veneer stores the new 30 Hz frame ratio to [x0, #0x10] (x19 == x0), saves x16/x30, and calls here.
   This bridge saves and restores every volatile GPR (x0..x17), all 32 SIMD/FP registers (q0..q31), and NZCV
   around the HLE-wrapped C callback so mid-function FrameRateMgr state is preserved bit-for-bit even when
   mouse mode is off. Reads the frame ratio from [x19, #0x10] into s0 AFTER q0..q31 have been saved. */
extern void tk2_mouse_camera_frame_trampoline(void);
__asm__(
    ".text\n"
    ".p2align 2\n"
    "_tk2_mouse_camera_frame_trampoline:\n"
    "sub sp, sp, #688\n"
    "stp x29, x30, [sp, #0]\n"
    "mov x29, sp\n"
    "stp x0,  x1,  [sp, #16]\n"
    "stp x2,  x3,  [sp, #32]\n"
    "stp x4,  x5,  [sp, #48]\n"
    "stp x6,  x7,  [sp, #64]\n"
    "stp x8,  x9,  [sp, #80]\n"
    "stp x10, x11, [sp, #96]\n"
    "stp x12, x13, [sp, #112]\n"
    "stp x14, x15, [sp, #128]\n"
    "stp x16, x17, [sp, #144]\n"
    "mrs x10, nzcv\n"
    "str x10, [sp, #160]\n"
    "stp q0,  q1,  [sp, #176]\n"
    "stp q2,  q3,  [sp, #208]\n"
    "stp q4,  q5,  [sp, #240]\n"
    "stp q6,  q7,  [sp, #272]\n"
    "stp q8,  q9,  [sp, #304]\n"
    "stp q10, q11, [sp, #336]\n"
    "stp q12, q13, [sp, #368]\n"
    "stp q14, q15, [sp, #400]\n"
    "stp q16, q17, [sp, #432]\n"
    "stp q18, q19, [sp, #464]\n"
    "stp q20, q21, [sp, #496]\n"
    "stp q22, q23, [sp, #528]\n"
    "stp q24, q25, [sp, #560]\n"
    "stp q26, q27, [sp, #592]\n"
    "stp q28, q29, [sp, #624]\n"
    "stp q30, q31, [sp, #656]\n"
    "ldr s0, [x19, #0x10]\n"
    "adrp x16, _g_tk2_mouse_camera_frame_fn@PAGE\n"
    "ldr x16, [x16, _g_tk2_mouse_camera_frame_fn@PAGEOFF]\n"
    "blr x16\n"
    "ldp q30, q31, [sp, #656]\n"
    "ldp q28, q29, [sp, #624]\n"
    "ldp q26, q27, [sp, #592]\n"
    "ldp q24, q25, [sp, #560]\n"
    "ldp q22, q23, [sp, #528]\n"
    "ldp q20, q21, [sp, #496]\n"
    "ldp q18, q19, [sp, #464]\n"
    "ldp q16, q17, [sp, #432]\n"
    "ldp q14, q15, [sp, #400]\n"
    "ldp q12, q13, [sp, #368]\n"
    "ldp q10, q11, [sp, #336]\n"
    "ldp q8,  q9,  [sp, #304]\n"
    "ldp q6,  q7,  [sp, #272]\n"
    "ldp q4,  q5,  [sp, #240]\n"
    "ldp q2,  q3,  [sp, #208]\n"
    "ldp q0,  q1,  [sp, #176]\n"
    "ldr x10, [sp, #160]\n"
    "msr nzcv, x10\n"
    "ldp x16, x17, [sp, #144]\n"
    "ldp x14, x15, [sp, #128]\n"
    "ldp x12, x13, [sp, #112]\n"
    "ldp x10, x11, [sp, #96]\n"
    "ldp x8,  x9,  [sp, #80]\n"
    "ldp x6,  x7,  [sp, #64]\n"
    "ldp x4,  x5,  [sp, #48]\n"
    "ldp x2,  x3,  [sp, #32]\n"
    "ldp x0,  x1,  [sp, #16]\n"
    "ldp x29, x30, [sp, #0]\n"
    "add sp, sp, #688\n"
    "ret\n"
);
#endif

static int tk2_mc_is_fresh_locked(uint64_t now) {
    if (!atomic_load_explicit(&tk2_mc_active, memory_order_relaxed)) return 0;
    if (!runtime_mouse_enabled() || !tk2_mc_last_read ||
        (now > tk2_mc_last_read && now - tk2_mc_last_read >= TK2_MOUSE_STALE_NS) ||
        (tk2_mc_last_frame && now > tk2_mc_last_frame && now - tk2_mc_last_frame >= TK2_MOUSE_STALE_NS)) {
        tk2_mc_x = tk2_mc_y = 0;
        atomic_store_explicit(&tk2_mc_active, 0, memory_order_relaxed);
        return 0;
    }
    return 1;
}

int runtime_tk2_mouse_camera_active(void) {
    if (!atomic_load_explicit(&tk2_mc_active, memory_order_relaxed)) return 0;
    pthread_mutex_lock(&tk2_mc_lock);
    int fresh = tk2_mc_is_fresh_locked(runtime_now_ns());
    pthread_mutex_unlock(&tk2_mc_lock);
    return fresh;
}

int runtime_tk2_mouse_camera_move(double dx, double dy, int sensitivity, int invert_y) {
    if (!atomic_load_explicit(&tk2_mc_active, memory_order_relaxed)) return 0;
    pthread_mutex_lock(&tk2_mc_lock);
    if (!tk2_mc_is_fresh_locked(runtime_now_ns())) {
        pthread_mutex_unlock(&tk2_mc_lock);
        return 0;
    }
    if (isfinite(dx) && isfinite(dy)) {
        const double degrees_per_point = 0.09 * sensitivity / 50.0;
        tk2_mc_x += dx * degrees_per_point;
        tk2_mc_y += dy * (invert_y ? degrees_per_point : -degrees_per_point);
    }
    pthread_mutex_unlock(&tk2_mc_lock);
    return 1;
}

void runtime_tk2_mouse_camera_reset(void) {
    pthread_mutex_lock(&tk2_mc_lock);
    tk2_mc_x = tk2_mc_y = 0;
    tk2_mc_last_read = 0;
    tk2_mc_last_frame = 0;
    if (tk2_mc_page) {
        atomic_store_explicit(&tk2_mc_page->motion, 0, memory_order_release);
        atomic_store_explicit(&tk2_mc_page->read, 0, memory_order_relaxed);
        atomic_store_explicit(&tk2_mc_page->injected, 0, memory_order_release);
    }
    atomic_store_explicit(&tk2_mc_active, 0, memory_order_relaxed);
    pthread_mutex_unlock(&tk2_mc_lock);
}

static void tk2_mouse_camera_frame(float ratio) {
    pthread_mutex_lock(&tk2_mc_lock);
    if (!tk2_mc_page) {
        pthread_mutex_unlock(&tk2_mc_lock);
        return;
    }
    uint64_t now = runtime_now_ns();
    int long_gap = tk2_mc_last_frame && now > tk2_mc_last_frame && now - tk2_mc_last_frame >= TK2_MOUSE_STALE_NS;
    if (now > tk2_mc_last_frame) tk2_mc_last_frame = now;
    uint32_t had_read = atomic_exchange_explicit(&tk2_mc_page->read, 0, memory_order_relaxed);
    if (long_gap) {
        /* Long frame gap (pause / cutscene / loading stall): drop any stale read flag and accumulated
           mouse backlog so the first resumed frame never jumps the camera. */
        tk2_mc_last_read = 0;
        tk2_mc_x = tk2_mc_y = 0;
    } else if (had_read) {
        tk2_mc_last_read = now;
    }
    /* Menus, the map, cutscenes, and paused states stop calling CameraContext's stick update (or set
       disable_stick / event-override so the veneer leaves read=0). An 80 ms grace window keeps routing
       stable across brief frame gaps while handing input back cleanly when gameplay camera pauses. */
    int active = runtime_mouse_enabled() &&
                 isfinite(ratio) && ratio > 0.0f &&
                 tk2_mc_last_read &&
                 !(now > tk2_mc_last_read && now - tk2_mc_last_read >= TK2_MOUSE_STALE_NS);
    float input[2] = {0.0f, 0.0f};
    if (active && (tk2_mc_x || tk2_mc_y)) {
        uint32_t sens_bits = atomic_load_explicit(&tk2_mc_page->sens_bits, memory_order_relaxed);
        float sens = 1.6f;
        memcpy(&sens, &sens_bits, sizeof sens);
        if (!isfinite(sens) || sens < 0.1f || sens > 20.0f) sens = 1.6f;
        const double yaw_per_tilt = (double)sens * 1.78;
        const double scale = 1.0 / (yaw_per_tilt * fmaxf(ratio, 0.05f));
        if (tk2_mc_x) input[0] = (float)(tk2_mc_x * scale);
        if (tk2_mc_y) input[1] = (float)(tk2_mc_y * scale * 1.78);
    }
    uint64_t packed;
    memcpy(&packed, input, sizeof packed);
    tk2_mc_x = tk2_mc_y = 0;
    atomic_store_explicit(&tk2_mc_page->injected, 0, memory_order_release);
    atomic_store_explicit(&tk2_mc_page->motion, packed, memory_order_release);
    atomic_store_explicit(&tk2_mc_active, active, memory_order_relaxed);
    pthread_mutex_unlock(&tk2_mc_lock);
}

/* Tears of the Kingdom NS2 (v1.4.3 Switch 2 Edition) direct mouse camera sites (verified against both
   unmodified extracted/tk2/elf/main.elf and rewritten/tk2/main.patched.bin):
   - FrameRateMgr::setFrameStep (main+0x359694): str s1, [x0, #0x10] (x19 == x0); calls register-preserving
     trampoline after storing the 30 Hz frame ratio.
   - CameraContext stick shaping (main+0x8dd7cc inside main+0x8dd6c4, sole caller main+0x8dd570 with
     x0 = CameraMgr + 0x490): after deadzone/exponent/controller-inversion, when neither disable_stick
     (w21 bit 0) nor event/demo override (w10 bit 1) is set, records live StickSensitivity ([x20, #0x80c] ==
     [CameraMgr + 0xc9c]) and read=1; if motion != 0, writes packed {x, y} to [x20, #0x420/+0x424] and clears
     right-stick idle bits 3 & 5 in w9 before storing [x20, #0x418].
   - Main Chase / ShieldSurfing / Wakeboard quadratic pitch (main+0x33592c, 0x2480b54, 0x248b368):
     fnmul s2, s0, s0 -> linear s0 * pitch_scale when motion != 0. */
static void tk2_patch_mouse_camera(Module *m, uint64_t page, uint64_t stub) {
    const char *option = getenv("TOTK_MOUSE_DIRECT");
    if (option && !strcmp(option, "0")) {
        fprintf(stderr, "[totk] " EDITION_NAME ": direct mouse camera off (TOTK_MOUSE_DIRECT=0): stick input\n");
        return;
    }
    enum {
        TK2_MC_FRAME = 0x359694u,
        TK2_MC_STICK = 0x8dd7ccu,
        TK2_MC_CHASE = 0x33592cu,
        TK2_MC_SURF = 0x2480b54u,
        TK2_MC_WAKEBOARD = 0x248b368u,
    };
    const uint64_t v_frame = stub;
    const uint64_t v_stick = v_frame + 10 * 4;
    const uint64_t v_chase = v_stick + 19 * 4;
    const uint64_t v_surf = v_chase + 11 * 4;
    const uint64_t v_wake = v_surf + 11 * 4;

    const EditionWord words[] = {
        /* FrameRateMgr::setFrameStep (x19 = x0, s1 = s0 * 0.5, str s1, [x0, #0x10]) */
        {0x359688u,        0xaa0003f3u /* mov x19, x0 */,              0xaa0003f3u},
        {0x35968cu,        0x1e220801u /* fmul s1, s0, s2 */,          0x1e220801u},
        {TK2_MC_FRAME,     0xbd001001u /* str s1, [x0, #0x10] */,      edition_branch(TK2_MC_FRAME, v_frame)},
        {0x359698u,        0x1e240864u /* fmul s4, s3, s4 */,          0x1e240864u},
        /* CameraMgr -> CameraContext (+0x490) and StickSensitivity (+0xc9c == CameraContext + 0x80c) guards */
        {0x8dd550u,        0x91124260u /* add x0, x19, #0x490 */,      0x91124260u},
        {0x8dd570u,        0x14000055u /* b main+0x8dd6c4 */,          0x14000055u},
        {0x8ddefcu,        0xbd0c9e60u /* str s0, [x19, #0xc9c] */,    0xbd0c9e60u},
        /* CameraContext stick update guards and patch site */
        {0x8dd6f8u,        0x37080b08u /* tbnz w8, #1, 0x8dd858 */,    0x37080b08u},
        {0x8dd6fcu,        0x37000f55u /* tbnz w21, #0, 0x8dd8e4 */,   0x37000f55u},
        {0x8dd760u,        0xbd042289u /* str s9, [x20, #0x420] */,    0xbd042289u},
        {0x8dd764u,        0xbd04268au /* str s10, [x20, #0x424] */,   0xbd04268au},
        {0x8dd7c8u,        0x3945228au /* ldrb w10, [x20, #0x148] */,  0x3945228au},
        {TK2_MC_STICK,     0xb9041a89u /* str w9, [x20, #0x418] */,    edition_branch(TK2_MC_STICK, v_stick)},
        /* Main Chase quadratic pitch */
        {0x335928u,        0x1e200801u /* fmul s1, s0, s0 */,          0x1e200801u},
        {TK2_MC_CHASE,     0x1e208802u /* fnmul s2, s0, s0 */,         edition_branch(TK2_MC_CHASE, v_chase)},
        {0x335930u,        0x1e202008u /* fcmp s0, #0.0 */,            0x1e202008u},
        {0x335934u,        0x1e22cc2du /* fcsel s13, s1, s2, gt */,    0x1e22cc2du},
        /* ShieldSurfing quadratic pitch */
        {0x2480b50u,       0x1e200801u /* fmul s1, s0, s0 */,          0x1e200801u},
        {TK2_MC_SURF,      0x1e208802u /* fnmul s2, s0, s0 */,         edition_branch(TK2_MC_SURF, v_surf)},
        {0x2480b58u,       0x1e202008u /* fcmp s0, #0.0 */,            0x1e202008u},
        {0x2480b60u,       0x1e22cc28u /* fcsel s8, s1, s2, gt */,     0x1e22cc28u},
        /* Wakeboard quadratic pitch */
        {0x248b364u,       0x1e200801u /* fmul s1, s0, s0 */,          0x1e200801u},
        {TK2_MC_WAKEBOARD, 0x1e208802u /* fnmul s2, s0, s0 */,         edition_branch(TK2_MC_WAKEBOARD, v_wake)},
        {0x248b36cu,       0x1e202008u /* fcmp s0, #0.0 */,            0x1e202008u},
        {0x248b374u,       0x1e22cc28u /* fcsel s8, s1, s2, gt */,     0x1e22cc28u},
    };
    const unsigned nwords = (unsigned)(sizeof words / sizeof *words);

    if (page + 0x4000 != m->size)
        runtime_fail(EDITION_NAME ": direct mouse camera data page layout");
    edition_check(m, words, nwords, EDITION_NAME ": direct mouse camera code differs from verified 1.4.3");
    for (size_t i = 0; i < sizeof(Tk2MouseCameraPage); i++)
        if (m->base[page + TK2_MOUSE_CAMERA_PAGE_OFFSET + i])
            runtime_fail(EDITION_NAME ": direct mouse camera data-page slot in use");

    const uintptr_t base = (uintptr_t)m->base;
    const uint32_t load_motion = 0xf9400211u | ((TK2_MOUSE_MOTION_SLOT / 8) << 10);     /* ldr x17, [x16, #motion] */
    const uint32_t load_injected = 0xb9400211u | ((TK2_MOUSE_INJECTED_SLOT / 4) << 10); /* ldr w17, [x16, #injected] */
    uint32_t code[TK2_MOUSE_CAMERA_VENEER_WORDS];
    unsigned pos = 0;

    /* Frame veneer (10 words): store new 30 Hz ratio first, save x16/x30, call register-preserving
       trampoline, restore x16/x30, branch back to 0x359698. */
    g_tk2_mouse_camera_frame_fn = runtime_hle_wrap_named((void *)tk2_mouse_camera_frame, "TotK2 mouse camera frame");
    uintptr_t tramp = (uintptr_t)tk2_mouse_camera_frame_trampoline;
    uint32_t frame[10] = {
        0xbd001001u,                                               /* str s1, [x0, #0x10] */
        0xa9bf7bf0u,                                               /* stp x16, x30, [sp, #-16]! */
        0x580000d0u,                                               /* ldr x16, .+24 (&frame[8]) */
        0xd63f0200u,                                               /* blr x16 */
        0xa8c17bf0u,                                               /* ldp x16, x30, [sp], #16 */
        edition_branch(v_frame + 20, TK2_MC_FRAME + 4),            /* b main+0x359698 */
        0xd503201fu, 0xd503201fu,                                  /* 8-byte alignment pad */
        0, 0,                                                      /* trampoline pointer */
    };
    memcpy(frame + 8, &tramp, sizeof tramp);
    memcpy(code + pos, frame, sizeof frame); pos += 10;

    /* Stick veneer (19 words): preserve x16/x17/w10/NZCV; clear injected=0 on entry; skip when
       disable_stick (w21 bit 0) or event/demo override (w10 bit 1); record live StickSensitivity
       ([x20, #0x80c]) and read=1; if motion != 0 write packed {x, y} to [x20, #0x420/+0x424],
       clear idle bits 3 & 5 in w9, and mark injected=1; replay str w9, [x20, #0x418] and resume. */
    uint32_t stick[19] = {
        0xa9bf47f0u,                                               /* [0]  stp x16, x17, [sp, #-16]! */
        edition_adrp(16, base + v_stick + 4, base + page),         /* [1]  adrp x16, page */
        0xb900021fu | ((TK2_MOUSE_INJECTED_SLOT / 4) << 10),       /* [2]  str wzr, [x16, #injected] */
        0x370001b5u,                                               /* [3]  tbnz w21, #0, +52 ([16]) */
        0x3708018au,                                               /* [4]  tbnz w10, #1, +48 ([16]) */
        0xb9480e91u,                                               /* [5]  ldr w17, [x20, #0x80c] */
        0xb9000211u | ((TK2_MOUSE_SENS_SLOT / 4) << 10),           /* [6]  str w17, [x16, #sens_bits] */
        0x52800031u,                                               /* [7]  mov w17, #1 */
        0xb9000211u | ((TK2_MOUSE_READ_SLOT / 4) << 10),           /* [8]  str w17, [x16, #read] */
        load_motion,                                               /* [9]  ldr x17, [x16, #motion] */
        0xb40000d1u,                                               /* [10] cbz x17, +24 ([16]) */
        0xf9021291u,                                               /* [11] str x17, [x20, #0x420] */
        0x52800511u,                                               /* [12] mov w17, #0x28 */
        0x0a310129u,                                               /* [13] bic w9, w9, w17 */
        0x52800031u,                                               /* [14] mov w17, #1 */
        0xb9000211u | ((TK2_MOUSE_INJECTED_SLOT / 4) << 10),       /* [15] str w17, [x16, #injected] */
        0xb9041a89u,                                               /* [16] str w9, [x20, #0x418] */
        0xa8c147f0u,                                               /* [17] ldp x16, x17, [sp], #16 */
        edition_branch(v_stick + 72, TK2_MC_STICK + 4),            /* [18] b main+0x8dd7d0 */
    };
    memcpy(code + pos, stick, sizeof stick); pos += 19;

    /* Quadratic-pitch linearization veneers (3 x 11 words): linear s0 * pitch_scale into s1 and s2
       only when stick veneer actually injected mouse motion on this frame (injected != 0), else
       original fnmul s2, s0, s0. Preserves s0, x16, x17, and NZCV. */
    const uint64_t pitch_sites[3] = {TK2_MC_CHASE, TK2_MC_SURF, TK2_MC_WAKEBOARD};
    const uint64_t pitch_stubs[3] = {v_chase, v_surf, v_wake};
    for (unsigned i = 0; i < 3; i++) {
        uint32_t pitch[11] = {
            0xa9bf47f0u,                                           /* stp x16, x17, [sp, #-16]! */
            edition_adrp(16, base + pitch_stubs[i] + 4, base + page),
            load_injected,                                         /* ldr w17, [x16, #injected] */
            0x340000b1u,                                           /* cbz w17, +20 ([8]) */
            0xbd400201u | ((TK2_MOUSE_PITCH_SLOT / 4) << 10),      /* ldr s1, [x16, #pitch_scale] */
            0x1e210801u,                                           /* fmul s1, s0, s1 */
            0x1e204022u,                                           /* fmov s2, s1 */
            0x14000002u,                                           /* b +8 ([9]) */
            0x1e208802u,                                           /* fnmul s2, s0, s0 */
            0xa8c147f0u,                                           /* ldp x16, x17, [sp], #16 */
            edition_branch(pitch_stubs[i] + 40, pitch_sites[i] + 4),
        };
        memcpy(code + pos, pitch, sizeof pitch); pos += 11;
    }

    edition_place(m, stub, code, sizeof code, EDITION_NAME ": direct mouse camera veneer space in use");

    pthread_mutex_lock(&tk2_mc_lock);
    tk2_mc_page = (Tk2MouseCameraPage *)(void *)(m->base + page + TK2_MOUSE_CAMERA_PAGE_OFFSET);
    tk2_mc_page->pitch_scale = 1.6f / 2.0892f;
    atomic_store_explicit(&tk2_mc_page->motion, 0, memory_order_release);
    atomic_store_explicit(&tk2_mc_page->read, 0, memory_order_relaxed);
    atomic_store_explicit(&tk2_mc_page->sens_bits, 0, memory_order_relaxed);
    atomic_store_explicit(&tk2_mc_page->injected, 0, memory_order_release);
    tk2_mc_x = tk2_mc_y = 0;
    tk2_mc_last_read = 0;
    tk2_mc_last_frame = 0;
    atomic_store_explicit(&tk2_mc_active, 0, memory_order_relaxed);
    pthread_mutex_unlock(&tk2_mc_lock);

    edition_write(m, words, nwords);
    fprintf(stderr, "[totk] " EDITION_NAME ": direct mouse camera installed (data +%#x, veneer +%#llx..+%#llx; TOTK_MOUSE_DIRECT=0: stick input)\n",
            TK2_MOUSE_CAMERA_PAGE_OFFSET, (unsigned long long)stub, (unsigned long long)(stub + sizeof code));
}
