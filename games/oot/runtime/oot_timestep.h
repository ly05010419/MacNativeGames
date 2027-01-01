/* OOT update 131072: native VFR uses 60 / configured FPS even when a frame
   actually took longer. Its framework already records the elapsed system ticks
   at +0x100 (written by main+0x346c7ec, 31,250,000 Hz). Use that duration at
   BOTH ratio producers, before the game's VFR manager applies its own scales.
   The logic producer's original 30/60 selector, pause flags, task masks and
   per-domain scales remain native. No global system/NVN clock is changed.

   The veneers preserve NZCV, x16/x17 and q16/q17, and only replace the FDIV
   destination. A zero initial elapsed value executes the original FDIV.
   Page layout: pinned seconds (+0, zero = native measured duration), framework
   pointer (+8), logic-update count (+16), accumulated logic seconds (+24),
   latest input/logic ratios (+32/+36). The latter fields support live checks.
   framestep <ms> pins seconds for diagnostics; framestep 0 restores real time.

   On iOS (W^X), TOTK_EXPORT_IOS exports the input, logic, water, and
   physics-step veneers into the text padding using the shared exact builders
   below (without touching the data page); at iOS startup, oot_ios_timestep_bind
   verifies the exact branch and stub bytes and binds oot_step_pin to data
   page +0. */
#include <math.h>
#include "physics_steps.h"
static _Atomic uintptr_t oot_step_pin_addr;
void runtime_frame_step_pin(double ms) {
    uintptr_t addr = atomic_load_explicit(&oot_step_pin_addr, memory_order_acquire);
    if (!addr) return;
    if (!isfinite(ms) || ms < 0.0) {
        fprintf(stderr, "[oot] time step: ignoring invalid pin %g ms\n", ms);
        return;
    }
    uint32_t bits = 0;
    if (ms > 0.0) {
        float seconds = (float)(ms / 1000.0);
        memcpy(&bits, &seconds, sizeof bits);
    }
    atomic_store_explicit((_Atomic uint32_t *)addr, bits, memory_order_relaxed);
    fprintf(stderr, "[oot] time step: %s (pin %.6f ms)\n",
            bits ? "diagnostic fixed duration" : "framework elapsed ticks", bits ? ms : 0.0);
}
static uint32_t oot_step_branch(uint64_t from, uint64_t to) {
    int64_t d = (int64_t)to - (int64_t)from;
    if ((d & 3) || d < -(1LL << 27) || d >= (1LL << 27))
        runtime_fail("OOT time-step branch out of range");
    return 0x14000000u | ((uint32_t)(d / 4) & 0x03ffffffu);
}

enum {
    OOT_TIMESTEP_INPUT_WORDS = 26,
    OOT_TIMESTEP_LOGIC_WORDS = 36,
    OOT_TIMESTEP_WATER_WORDS = 8,
    OOT_TIMESTEP_INPUT_CAP = 23,
    OOT_TIMESTEP_LOGIC_CAP = 32,
    OOT_TIMESTEP_WATER_OFF = 384,   /* after resolution/output veneers (+372) and before physics_steps (+416) */
    OOT_PHYSICS_STEPS_OFF = 416,    /* after water veneer (+416) and before OOT_VR_CALL_STUB (+512) */
};

typedef struct {
    uint64_t input_stub, logic_stub, water_stub;
    uint32_t input_code[OOT_TIMESTEP_INPUT_WORDS];
    uint32_t logic_code[OOT_TIMESTEP_LOGIC_WORDS];
    uint32_t water_code[OOT_TIMESTEP_WATER_WORDS];
    uint32_t input_jump, logic_jump, water_jump;
} OotTimestepVeneers;

typedef struct {
    uint64_t stub;
    uint32_t code[4];
    uint32_t calls[2];
} OotPhysicsStepsVeneer;

/* Shared exact ARM64 veneer builders used by macOS patching, TOTK_EXPORT_IOS, and iOS runtime verification. */
static void oot_build_timestep_veneers(const Module *m, uint64_t page, float cap, OotTimestepVeneers *out) {
    /* Water-surface simulation (main+0x472e0): main+0x475f8 truncates the VFR
       ratio with fcvtzs w9, s0 before mul w8, w8, w9 at main+0x4760c (w8 = base
       substeps per 60 Hz frame, 6). Above 60 FPS, s0 < 1 truncates to 0 and the
       loop at main+0x47618 skips the compute simulation (leaving frozen ripples
       in the ping-pong heightfields). Scale in float with round-to-nearest-even
       and clamp positive products to >= 1 so >60 FPS keeps ~360 substeps/s while
       pause (s0 == 0) stays 0. s16 and w9 are dead here; s0 is preserved;
       main+0x47614 immediately overwrites NZCV. */
    static const uint32_t water_tpl[OOT_TIMESTEP_WATER_WORDS] = {
        0x1e220110u,0x1e200a10u,0x1e200208u,0x1e202208u,
        0x1a9fd7e9u,0x6b09011fu,0x1a89c108u,0x14000000u
    };
    /* stp x16,x17; stp q16,q17; adrp/add page; optional pin; otherwise
       scvtf elapsed; multiply by 1/31250000; multiply original numerator;
       record; restore; branch back. Literal pools stay in the RX text page. */
    /* The measured duration is capped (2026-11-08): seconds = min(ticks / 31250000, cap), cap 1/30 s by default, the
       game's own slowest native step (its 30/60 selector). Unbounded, a 2.3 s loading hitch became one 2.3 s physics
       step; Havok's contact buffers for it (148 MiB of short-lived blocks in one second, claude/oot-net-bypass hr2)
       overran its 49 MiB limit (Q+0x60) and the game died (null header store at main+0xa98e78, or the SDK abort).
       With the original fixed step (OOT_REALTIME=0) the burst is absent (hr3). Above 30 fps nothing changes; below it
       the game slows down as on the console. OOT_REALTIME_MAX_MS=<ms> overrides the cap for diagnostics.
       ldr s17, cap; fmin s16, s16, s17 sit before the numerator multiply, so a pinned duration is capped too. */
    static const uint32_t input_tpl[OOT_TIMESTEP_INPUT_WORDS] = {
        0xa9bd47f0u,0xad00c7f0u,0x90000011u,0x91000231u,0xbd400230u,0x1e260210u,
        0x350000d0u,0xf9408270u,0xb4000110u,0x9e220210u,0x1c000191u,0x1e310a10u,
        0x1c000171u,0x1e315a10u,0x1e300820u,0x14000002u,0x1e201820u,0xf9000633u,
        0xbd002220u,0xad40c7f0u,0xa8c347f0u,0x14000000u,0x3309705fu,0x3d088889u,
        0x11111111u,0x3f911111u
    };
    static const uint32_t logic_tpl[OOT_TIMESTEP_LOGIC_WORDS] = {
        0xa9bd47f0u,0xad00c7f0u,0x90000011u,0x91000231u,0xbd400230u,0x1e260210u,
        0x350000d0u,0xf94082b0u,0xb4000110u,0x9e220210u,0x1c0002b1u,0x1e310a10u,
        0x1c000291u,0x1e315a10u,0x1e300828u,0x14000002u,0x1e201828u,0xf9000635u,
        0xbd002628u,0xf9400a30u,0x91000610u,0xf9000a30u,0x1e22c110u,0x5c000171u,
        0x1e710a10u,0xfd400e31u,0x1e712a10u,0xfd000e30u,0xad40c7f0u,0xa8c347f0u,
        0x14000000u,0x3309705fu,0x3d088889u,0xd503201fu,0x11111111u,0x3f911111u
    };
    memcpy(out->input_code, input_tpl, sizeof input_tpl);
    memcpy(out->logic_code, logic_tpl, sizeof logic_tpl);
    memcpy(out->water_code, water_tpl, sizeof water_tpl);
    uint32_t bits;
    memcpy(&bits, &cap, sizeof bits);
    out->input_code[OOT_TIMESTEP_INPUT_CAP] = bits;
    out->logic_code[OOT_TIMESTEP_LOGIC_CAP] = bits;

    out->input_stub = oot_pad_begin(m);
    out->logic_stub = out->input_stub + sizeof out->input_code;
    out->water_stub = out->input_stub + OOT_TIMESTEP_WATER_OFF;

    uint32_t *code[2] = { out->input_code, out->logic_code };
    const uint64_t stubs[2] = { out->input_stub, out->logic_stub };
    const uint64_t sites[2] = { 0x3b4eaf8ULL, 0x6e6cc4ULL };
    const unsigned returns[2] = { 21, 30 };
    uint32_t *jumps[2] = { &out->input_jump, &out->logic_jump };
    for (unsigned k = 0; k < 2; k++) {
        int64_t pages = ((int64_t)page - (int64_t)((stubs[k] + 8) & ~4095ULL)) / 4096;
        code[k][2] = 0x90000011u | (((uint32_t)pages & 3) << 29) |
                     ((((uint32_t)pages >> 2) & 0x7ffffu) << 5);
        code[k][3] = 0x91000231u | ((uint32_t)(page & 4095) << 10);
        code[k][returns[k]] = oot_step_branch(stubs[k] + 4 * returns[k], sites[k] + 4);
        *jumps[k] = oot_step_branch(sites[k], stubs[k]);
    }
    out->water_code[7] = oot_step_branch(out->water_stub + 28, 0x47610ULL);
    out->water_jump = oot_step_branch(0x4760cULL, out->water_stub);
}

static void oot_build_physics_steps_veneer(const Module *m, OotPhysicsStepsVeneer *out) {
    static const uint64_t sites[2] = { 0x38aebf4ULL, 0x38afd20ULL };
    out->stub = oot_pad_begin(m) + OOT_PHYSICS_STEPS_OFF;
    memcpy(out->code, physics_steps_code, sizeof physics_steps_code);
    for (unsigned i = 0; i < 2; i++)
        out->calls[i] = oot_step_branch(sites[i], out->stub) | PHYSICS_STEPS_BL;
}

#if !TARGET_OS_IPHONE
static void oot_timestep_verify_and_write(Module *m, uint64_t page, const OotTimestepVeneers *v, int check_data_page) {
    static const uint32_t input_context[] = {
        0xbd42ca60u,0x52a84e08u,0x910be260u,0x1e270101u,0xf0008f88u,
        0x913f2108u,0x5e21d800u,0x1e201820u,0xbd000100u
    };
    static const uint32_t logic_context[] = {
        0xbd42caa0u,0xf9400114u,0x39493ea8u,0xb94d3a69u,0x5e21d800u,
        0x7200011fu,0x52a84e08u,0x1e270101u,0x9134e268u,0xb82a1108u,
        0x1e220c21u,0x1e201828u
    };
    static const uint32_t water_context[] = {
        0xb9404e68u,0x1e380009u,0xf00261dbu,0xd0026238u,0xf946b37bu,
        0xf9455718u,0x1b097d08u,0xb90037e8u,0x7100051fu,0x5400f94bu
    };
    uint64_t rx_end = oot_pad_end(m);
    /* main's text may end later than retail's 0x3c461d0 when a code mod uses the padding (games/oot/build.py --mod): the
       sites' own words below say whether this is update 131072 */
    if (m->text_end < 0x3c461d0 || m->file_size < 0x4e94b28 ||
        page + 0x4000 > m->size || v->logic_stub + sizeof v->logic_code > rx_end ||
        v->water_stub + sizeof v->water_code > rx_end ||
        memcmp(m->base + 0x3b4eadc, input_context, sizeof input_context) ||
        memcmp(m->base + 0x6e6c98, logic_context, sizeof logic_context) ||
        memcmp(m->base + 0x475f4, water_context, sizeof water_context))
        runtime_fail("OOT time-step sites differ from verified update 131072");
    for (uint64_t k = v->input_stub; k < v->logic_stub + sizeof v->logic_code; k++)
        if (m->base[k]) runtime_fail("OOT time-step text padding already in use");
    for (uint64_t k = v->water_stub; k < v->water_stub + sizeof v->water_code; k++)
        if (m->base[k]) runtime_fail("OOT water time-step text padding already in use");
    if (check_data_page) {
        for (uint64_t k = page; k < page + 40; k++)
            if (m->base[k]) runtime_fail("OOT time-step data page already in use");
    }
    memcpy(m->base + v->input_stub, v->input_code, sizeof v->input_code);
    memcpy(m->base + 0x3b4eaf8, &v->input_jump, sizeof v->input_jump);
    memcpy(m->base + v->logic_stub, v->logic_code, sizeof v->logic_code);
    memcpy(m->base + 0x6e6cc4, &v->logic_jump, sizeof v->logic_jump);
    memcpy(m->base + v->water_stub, v->water_code, sizeof v->water_code);
    memcpy(m->base + 0x4760c, &v->water_jump, sizeof v->water_jump);
}

static void patch_oot_timestep(Module *m) {
    if (getenv("TOTK_EXPORT_IOS")) return;
    const char *e = getenv("OOT_REALTIME");
    if (e && !strcmp(e, "0")) {
        fprintf(stderr, "[oot] native configured-FPS time step (OOT_REALTIME=0)\n");
        return;
    }
    float cap = 1.0f / 30.0f;
    {   const char *mx = getenv("OOT_REALTIME_MAX_MS");
        if (mx && *mx) { char *end = NULL; double ms = strtod(mx, &end); if (!end || *end || !(ms > 0 && ms <= 1000)) runtime_fail("OOT_REALTIME_MAX_MS must be in (0, 1000]"); cap = (float)(ms / 1000.0); }
        fprintf(stderr, "[oot] time step capped at %.3f ms a frame%s\n", cap * 1000.0, mx && *mx ? " (OOT_REALTIME_MAX_MS)" : "");
    }
    uint64_t page = (m->file_size + 0x3fff) & ~0x3fffULL;
    OotTimestepVeneers v;
    oot_build_timestep_veneers(m, page, cap, &v);
    oot_timestep_verify_and_write(m, page, &v, 1);
    atomic_store_explicit(&oot_step_pin_addr, (uintptr_t)(m->base + page), memory_order_release);
    fprintf(stderr, "[oot] native VFR uses framework elapsed ticks (31250000 Hz); input, logic and water substeps; state main+0x%llx\n", (unsigned long long)page);
}

/* iOS W^X export only (TOTK_EXPORT_IOS): writes RX text/veneers with the fixed 1/30 s Havok safety cap, never
   touching the data page. */
static void export_oot_timestep_ios(Module *m) {
    uint64_t page = (m->file_size + 0x3fff) & ~0x3fffULL;
    OotTimestepVeneers v;
    oot_build_timestep_veneers(m, page, 1.0f / 30.0f, &v);
    oot_timestep_verify_and_write(m, page, &v, 0);
    fprintf(stderr, "[oot] time-step and water veneers: code exported for iOS (31250000 Hz, cap 33.333 ms); state main+0x%llx\n", (unsigned long long)page);
}

static void oot_physics_steps_apply(Module *m, OotPhysicsStepsVeneer *out) {
    /* fmadd s0, s0, s1, s2: count * ratio + 0.001; fcvtzs w1, s0; str w1, [x0, #0x2c8]; ldr x8, [x8, #0x88]; blr x8 */
    static const uint32_t original[5] = { 0x1f010800u, 0x1e380001u, 0xb902c801u, 0xf9404508u, 0xd63f0100u };
    static const uint64_t sites[2] = { 0x38aebf4ULL, 0x38afd20ULL };
    oot_build_physics_steps_veneer(m, out);
    if (m->text_end < 0x3c461d0 || out->stub + sizeof out->code > oot_pad_end(m)) runtime_fail("OOT physics-step veneer layout");
    for (unsigned i = 0; i < 2; i++)
        if (memcmp(m->base + sites[i] - 4, original, sizeof original)) runtime_fail("OOT physics-step sites differ from verified update 131072");
    for (unsigned k = 0; k < sizeof out->code; k++)
        if (m->base[out->stub + k]) runtime_fail("OOT physics-step veneer space already in use");
    memcpy(m->base + out->stub, out->code, sizeof out->code);
    for (unsigned i = 0; i < 2; i++)
        memcpy(m->base + sites[i], &out->calls[i], sizeof out->calls[i]);
}

/* At least one physics step a frame (physics_steps.h): the count is made at main+0x38aebf4 and, by the same code, at
   main+0x38afd20, from the ratio the veneers above give. Its veneer sits after the water's.
   OOT_PHYSICS_STEPS=0 leaves the game as shipped. */
static void patch_oot_physics_steps(Module *m) {
    if (getenv("TOTK_EXPORT_IOS")) return;
    const char *e = getenv("OOT_PHYSICS_STEPS");
    if (e && !strcmp(e, "0")) return;
    OotPhysicsStepsVeneer v;
    oot_physics_steps_apply(m, &v);
    fprintf(stderr, "[oot] at least one physics step a frame at 2 sites, veneer main+0x%llx\n", (unsigned long long)v.stub);
}

/* iOS W^X export only (TOTK_EXPORT_IOS): writes physics_steps_code at +416 and both BL instructions. */
static void export_oot_physics_steps_ios(Module *m) {
    OotPhysicsStepsVeneer v;
    oot_physics_steps_apply(m, &v);
    fprintf(stderr, "[oot] physics-step veneer: code exported for iOS at 2 sites, veneer main+0x%llx\n", (unsigned long long)v.stub);
}
#else
static int oot_ios_word_at_eq(const Module *m, uint64_t off, uint32_t want) {
    if (off + 4 > m->size) return 0;
    uint32_t have = 0;
    memcpy(&have, m->base + off, 4);
    return have == want;
}
static int oot_ios_bytes_at_eq(const Module *m, uint64_t off, const void *want, size_t n, uint64_t limit) {
    if (off + n > limit || off + n > m->size) return 0;
    return memcmp(m->base + off, want, n) == 0;
}
static int oot_ios_bytes_zero(const Module *m, uint64_t off, size_t n, uint64_t limit) {
    if (off + n > limit || off + n > m->size) return 0;
    for (size_t k = 0; k < n; k++)
        if (m->base[off + k]) return 0;
    return 1;
}
static int oot_ios_vfr_requested(void) {
    const char *fps = getenv("TOTK_PHONE_FPS");
    if (fps && *fps) { int v = atoi(fps); if (v > 60 || v == 40) return 1; }
    const char *hz = getenv("OOT_IOS_LINK_HZ");
    if (hz && *hz) { int v = atoi(hz); if (v > 60 || v == 40) return 1; }
    const char *rt = getenv("OOT_REALTIME");
    if (rt && !strcmp(rt, "1")) return 1;
    return 0;
}
/* iOS startup verification and data-page binding for the exported input/logic/water/physics-step veneers. */
static void oot_ios_timestep_bind(Module *m) {
    uint64_t page = (m->file_size + 0x3fff) & ~0x3fffULL;
    uint64_t rx_end = oot_pad_end(m);
    int present = 0, clean_unpatched = 0;
    if (m->text_end >= 0x3c461d0 && m->file_size >= 0x4e94b28) {
        OotTimestepVeneers ts;
        OotPhysicsStepsVeneer ps;
        oot_build_timestep_veneers(m, page, 1.0f / 30.0f, &ts);
        oot_build_physics_steps_veneer(m, &ps);
        present =
            oot_ios_word_at_eq(m, 0x3b4eaf8ULL, ts.input_jump) &&
            oot_ios_bytes_at_eq(m, ts.input_stub, ts.input_code, sizeof ts.input_code, rx_end) &&
            oot_ios_word_at_eq(m, 0x6e6cc4ULL, ts.logic_jump) &&
            oot_ios_bytes_at_eq(m, ts.logic_stub, ts.logic_code, sizeof ts.logic_code, rx_end) &&
            oot_ios_word_at_eq(m, 0x4760cULL, ts.water_jump) &&
            oot_ios_bytes_at_eq(m, ts.water_stub, ts.water_code, sizeof ts.water_code, rx_end) &&
            oot_ios_word_at_eq(m, 0x38aebf4ULL, ps.calls[0]) &&
            oot_ios_word_at_eq(m, 0x38afd20ULL, ps.calls[1]) &&
            oot_ios_bytes_at_eq(m, ps.stub, ps.code, sizeof ps.code, rx_end);
        if (!present) {
            /* Graceful fallback is ONLY allowed for a clean pre-PR-2B binary where all 5 sites still hold the
               exact unpatched update-131072 instructions and the veneer slots are completely empty. */
            clean_unpatched =
                oot_ios_word_at_eq(m, 0x3b4eaf8ULL, 0x1e201820u) &&
                oot_ios_word_at_eq(m, 0x6e6cc4ULL, 0x1e201828u) &&
                oot_ios_word_at_eq(m, 0x4760cULL, 0x1b097d08u) &&
                oot_ios_word_at_eq(m, 0x38aebf4ULL, 0x1e380001u) &&
                oot_ios_word_at_eq(m, 0x38afd20ULL, 0x1e380001u) &&
                oot_ios_bytes_zero(m, ts.input_stub, sizeof ts.input_code + sizeof ts.logic_code, rx_end) &&
                oot_ios_bytes_zero(m, ts.water_stub, sizeof ts.water_code, rx_end) &&
                oot_ios_bytes_zero(m, ps.stub, sizeof ps.code, rx_end);
        }
    }
    if (!present) {
        atomic_store_explicit(&oot_step_pin_addr, 0, memory_order_release);
        if (!clean_unpatched)
            runtime_fail("embedded OOT time-step / physics-step veneers are incomplete or tampered (rebuild export-ios)");
        if (oot_ios_vfr_requested())
            runtime_fail("embedded OOT code has no real-time VFR / physics-step veneers (rebuild export-ios)");
        fprintf(stderr, "[oot] embedded OOT code has no real-time VFR veneers (rebuild export-ios)\n");
        return;
    }
    if (page + 40 > m->size) runtime_fail("OOT time-step: no data page");
    for (uint64_t k = page; k < page + 40; k++)
        if (m->base[k]) runtime_fail("OOT time-step data page already in use");
    atomic_store_explicit(&oot_step_pin_addr, (uintptr_t)(m->base + page), memory_order_release);
    fprintf(stderr, "[oot] native VFR uses framework elapsed ticks (iOS); input, logic, water and physics substeps; state main+0x%llx\n", (unsigned long long)page);
}
#endif
