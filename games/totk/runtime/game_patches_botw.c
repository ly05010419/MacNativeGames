/* Breath of the Wild game-code patches (botw.md): exclusive loads with acquire, the real-time frame step, and the
   TOTK_JQ_CHECK diagnostics. Key 4 (ultrawide) is 1.9.0 only (end of the file); the output size answers "not available"
   until BotW's own sites are found. */
#include <stdatomic.h>
#include "world_survey.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <math.h>
#include <unistd.h>
#include "game_patches.h"
#include "game_version.h"
#include "pchtxt.h"
#include "aspect_math.h"   /* the aspect ratio: TOTK_ASPECT parsing */
#include "botw_shadow_res.h"   /* 1.9.0's sun shadow map at 2048 (TOTK_SHADOW_RES, shadows.txt) */
#include "botw_fov.h"   /* 1.9.0's field of view (TOTK_FOV_SCALE, graphics-fov.txt) */
#include "botw_heap_patch.h"   /* startup/root heap sizes above 4 GiB */
#ifdef GAME_BOTW190
#include "botw_phys_tick.h"    /* 1.9.0 Havok deactivation pacing at high fps (TOTK_PHYS_TICK) */
#include "botw190_ios_cheats.h" /* 1.9.0 RX-safe iOS build-time toggleable built-in cheat veneers */
#endif
#include "botw_output_heaps.h"
#include "../third_party/d2r_gfx/gfx/nvn/mfx_target.h"   /* mfx_target_pack: 4K + MetalFX's fixed 5K output */
#include "../zeldaVR/gfx/vr_resolution_policy.h"
#include <TargetConditionals.h>
#include <mach/mach.h>   /* vm_read_overwrite: TOTK_CDPOINT_TRACE reads guest pointers it cannot vouch for */
uint32_t runtime_thread_current_handle(void);
static void botw_aspect_install(Module *m);   /* the aspect ratio, end of the file */
static int patch_output_res(Module *m);   /* native output size, after runtime_output_res */
static void botw_output_tick(void);       /* the size static follows the canvas after the start */
static void botw_aspect_apply(void);
static uint32_t adrp_reg(unsigned rd,uint64_t site,uint64_t target);
static uint32_t branch_to(uint64_t site,uint64_t target);
#ifdef GAME_BOTW190
#if TARGET_OS_OSX
static void botw_mouse_camera_install(Module *m);
#endif
#endif

/* iOS cannot write code pages at run time: the iOS export (TOTK_EXPORT_IOS, runtime/loader.c export-ios) runs these
   patches on the Mac, and the patched text and patch area are embedded in the app (ios/tools/gen_embed.py), as for
   Tears of the Kingdom (game_patches.c). On the device the original words are not checked (they are patched already) and
   each patched word is checked instead of written. The switches that leave a patch out (TOTK_REALTIME=0,
   TOTK_PAD_REPEAT=0, TOTK_SLINK_REALTIME=0, TOTK_RENDER_RES=900, TOTK_EXCL_ACQUIRE=0), the brk diagnostics (TOTK_PAD_LOG, TOTK_JQ_CHECK) and the
   native output size (TOTK_OUTPUT_RES) are Mac only; the export ignores them too, so the device checks what it made. */
#if TARGET_OS_IPHONE
#define CODE_PATCHED_AT_BUILD 1
#else
#define CODE_PATCHED_AT_BUILD 0
#endif
static int ios_code(void) { return CODE_PATCHED_AT_BUILD || getenv("TOTK_EXPORT_IOS") != NULL; }   /* the phone's code */
static void put_words(Module *m, uint64_t off, const uint32_t *words, size_t n, const char *what) {
    if (!CODE_PATCHED_AT_BUILD) { memcpy(m->base + off, words, 4 * n); return; }
    for (size_t i = 0; i < n; i++) {
        uint32_t have; memcpy(&have, m->base + off + 4 * i, 4);
        if (have != words[i]) {
            fprintf(stderr, "[botw] %s main+%#llx: embedded %08x, expected patched %08x\n", what, (unsigned long long)(off + 4 * i), have, words[i]);
            runtime_fail("embedded main text was not patched at build time (ios/tools/build_ipa.py export-ios)");
        }
    }
}
static void put_word(Module *m, uint64_t off, uint32_t word, const char *what) { put_words(m, off, &word, 1, what); }
#include "botw_vr_camera.h"
#include "botw_vr_projection.h"
#include "botw_vr_ui_profile.h"
#include "botw_stereo.h"
#ifdef GAME_BOTW190
#if TARGET_OS_OSX
#include "botw_mouse_camera.h"
#endif
#endif

/* Real-time frame step (TOTK_REALTIME=0: as shipped). ksys::VFR (singleton pointer main+0x2d1e170, built at main+0x183eb98)
   keeps one frame ratio at +0x3c: the frame's length in 30 fps frames. Every per-core step the game reads derives from it:
   delta frames (+0x108, about 1,500 readers) = time-speed multiplier x ratio, delta time (+0x138) = that x 1/30 s (+0x158).
   The per-frame update main+0x1c01180 sets the ratio from the present interval (interval / 2: 1.0 at the shipped 30 fps)
   and writes +0x3c only when it changes, so the game ran at twice its speed at 60 fps. Two of its instructions now take the
   ratio from the loader's data page after main, which the host refreshes at each present with the measured frame time x 30
   (the page layout of Tears of the Kingdom's patch: low float ratio, high float seconds):
     main+0x1c0120c  fcmp s1, s0       -> adrp x9, <data page>
     main+0x1c01214  b.eq #0x1c01220   -> ldr s1, [x9]
   and the store of s1 to +0x3c after them now runs every frame. The interval bookkeeping (+0x28 changed, +0x30 / +0x34
   interval ratio and interval, +0x38 / +0x40 previous) stays as shipped.
   One more reader steps by the interval itself instead of the ratio: a fade (0 -> 1 in 5 frames at 30 fps; main+0x1821548
   reads the VFR's interval, +0x48 per core) adds max(interval, 1) x 0.5 x 0.2 per frame. It now adds ratio x 0.2, the
   same value at the shipped 30 fps:
     main+0x1821568  ldr w8, [x8]               -> adrp x8, <data page>
     main+0x182156c  cmp w8, #0                 -> ldr s0, [x8]
     main+0x1821570  csinc w8, w8, wzr, ne      -> nop
     main+0x1821574  ucvtf s0, w8               -> nop
     main+0x1821588  fmul s0, s0, s11 (x 0.5)   -> nop
   (x8 is reloaded two instructions later, the flags are not read again.) The UI's animation step is the same sum
   (main+0x18522e0: max(interval, 1) x 0.5 into +0xb20 of the layout system): at 120 fps
   the game still asks for interval 2, so menus and the HUD animated four times too fast (2026-10-20). It now takes the
   ratio too: main+0x18522ec ldr w8 -> adrp x8, main+0x18522f0 cmp -> ldr s0, [x8], and the csinc / ucvtf / fmul become
   nops (s1 keeps its 0.5; x8 and the flags are not read again before they are set).
   Physics: the frame loop calls the physics step (main+0x1c9c920) with the frame time, the frame ratio and the time
   speed, and the step runs round(6 x ratio) solver substeps (main+0x1c9c958): six at the shipped 30 fps, two at 120 fps,
   where staggered enemies' ragdolls blew apart and flew off (2026-10-20). The ratio argument
   is now always 1.0 (main+0x1618480 ldr s9, [x8] -> fmov s9, #1.0): six substeps every frame, the frame time still sets
   the step. MacNativeGames games/botw/scripts/
   verify_realtime_patch.py runs both with Unicorn. */
static _Atomic uint64_t *frame_step_data;
static uint8_t *frame_step_main;
static uint64_t last_present_ns, report_ns, report_frames;
static double frame_samples[5], report_seconds, report_game, report_short_ms, report_long_ms;
static unsigned frame_sample_count, frame_sample_next, report_short, report_long;
static _Atomic uint32_t pinned_step_us;
#ifdef GAME_BOTW160
enum { VFR_INSTANCE = 0x2d1e170, VFR_RATIO = 0x3c, VFR_DELTA_TIME = 0x138 };
#else   /* 1.9.0: the singleton pointer is main+0x1e93890, the object's layout is the same */
enum { VFR_INSTANCE = 0x1e93890, VFR_RATIO = 0x3c, VFR_DELTA_TIME = 0x138 };
#endif
static _Atomic uint32_t *pad_tick;   /* data page +8: 1 when the next frame's game time crosses a 1/30 s boundary */
static double pad_phase;
static uint64_t report_ticks;
static int g_pad_log_on; static _Atomic uint64_t g_pad_dir_until;   /* TOTK_PAD_LOG */
#ifdef GAME_BOTW160
static uint8_t *g_pad_main;
#endif

static int realtime_enabled(void) { const char *e = getenv("TOTK_REALTIME"); return ios_code() || !(e && !strcmp(e, "0")); }
/* The game time the frame being presented added, in seconds (0 with the real-time step off): the graphics layer's
   transition hold (#2138, gfx/nvn/botw_transition_hold.h) counts it from the last frame that drew the world. */
double runtime_frame_step_seconds(void) {
    if (!frame_step_data) return 0;
    uint32_t hi = (uint32_t)(atomic_load_explicit(frame_step_data, memory_order_relaxed) >> 32);
    float seconds; memcpy(&seconds, &hi, 4);
    return seconds > 0 && seconds < 1 ? seconds : 0;
}
static uint64_t frame_step_bits(float seconds) {
    float ratio = seconds * 30.0f; uint32_t lo, hi;
    memcpy(&lo, &ratio, 4); memcpy(&hi, &seconds, 4);
    return (uint64_t)lo | ((uint64_t)hi << 32);
}
/* Diagnostics (TOTK_INPUT_FILE "framestep <ms>"): pin the frame step to a fixed length, 0 back to real time. */
void runtime_frame_step_pin(double ms) {
    uint32_t us = ms > 0 ? (uint32_t)(ms * 1000.0 + 0.5) : 0;
    atomic_store(&pinned_step_us, us);
    if (frame_step_data && us) atomic_store_explicit(frame_step_data, frame_step_bits((float)(us / 1e6)), memory_order_release);
    if (!us) fprintf(stderr, "[botw] frame step back to real time\n");
    else fprintf(stderr, "[botw] frame step pinned at %.3f ms (ratio %.3f, diagnostics)%s\n", us / 1000.0, us / 1e6 * 30.0,
                 frame_step_data ? "" : " -- but the real-time patch is off, nothing changes");
}
/* Every 30 s one line: frames and their real time, the game time the steps added up to, what the game actually reads (the
   VFR's ratio and core 0's delta time), and the intervals outside 1/120..1/15 s with what clamping each of them on its own
   would have added or dropped. */
static void frame_step_report(uint64_t now_ns) {
    if (!report_ns) { report_ns = now_ns; return; }
    if (now_ns - report_ns < 30000000000ull) return;
    float ratio = -1, delta = -1;
    uint64_t vfr = *(const uint64_t *)(const void *)(frame_step_main + VFR_INSTANCE);
    if (vfr) {
        memcpy(&ratio, (const void *)(uintptr_t)(vfr + VFR_RATIO), 4);
        uint64_t p = *(const uint64_t *)(uintptr_t)(vfr + VFR_DELTA_TIME);
        if (p) memcpy(&delta, (const void *)(uintptr_t)p, 4);
    }
    double span = (double)(now_ns - report_ns) * 1e-9;
    char game[96];
    if (atomic_load(&pinned_step_us)) snprintf(game, sizeof game, "step pinned");
    else snprintf(game, sizeof game, "steps add up to %.2f s (%.4f of the frames' time)", report_game, report_seconds > 0 ? report_game / report_seconds : 0);
    char ticks[64] = "";
    if (pad_tick) snprintf(ticks, sizeof ticks, "; pad counts %.1f ticks/s", report_ticks / span);
    fprintf(stderr, "[botw] real-time frame step: %llu frames in %.1f s (%.1f fps, %.2f ms apart on average), %s; the game's VFR ratio "
                    "%.3f, delta time %.2f ms; %u intervals under 1/120 s (clamping each: +%.0f ms), %u over 1/15 s (-%.0f ms)%s\n",
            (unsigned long long)report_frames, span, report_frames / span, report_frames ? report_seconds / report_frames * 1e3 : 0, game,
            ratio, delta * 1e3, report_short, report_short_ms, report_long, report_long_ms, ticks);
    report_ns = now_ns; report_frames = report_ticks = 0; report_seconds = report_game = report_short_ms = report_long_ms = 0; report_short = report_long = 0;
}
static void frame_step_measure(uint64_t now_ns) {
    frame_step_report(now_ns);
    uint64_t prev = last_present_ns;
    last_present_ns = now_ns;
    if (!prev) return;
    double dt = (double)(now_ns - prev) * 1e-9;
    if (dt > 0.25 || dt < 0.001) { frame_sample_count = frame_sample_next = 0; return; }
    report_frames++; report_seconds += dt;
    if (dt < 1.0 / 120.0) { report_short++; report_short_ms += (1.0 / 120.0 - dt) * 1e3; }
    if (dt > 1.0 / 15.0) { report_long++; report_long_ms += (dt - 1.0 / 15.0) * 1e3; }
    if (atomic_load_explicit(&pinned_step_us, memory_order_relaxed)) return;
    /* The raw intervals are averaged and the average is clamped, not each interval: at about 95 fps under the 120 Hz
       clock, intervals shorter than 1/120 s alternate with longer ones, and raising each short one to 1/120 s made the
       game run 6% fast (measured: botw.md). Averaged, the steps add up to the real time at any frame rate (no lower bound:
       a display above 120 Hz presents more often, and a floor of 1/120 s made the game run fast there); only an average
       above 1/15 s is cut, and a hitch is spread over the next frames instead. */
    frame_samples[frame_sample_next++ % 5] = dt;
    if (frame_sample_count < 5) frame_sample_count++;
    double sum = 0;
    for (unsigned i = 0; i < frame_sample_count; i++) sum += frame_samples[i];
    double step = sum / frame_sample_count;
    if (step > 1.0 / 15.0) step = 1.0 / 15.0;
    report_game += step;
    atomic_store_explicit(frame_step_data, frame_step_bits((float)step), memory_order_release);
}
/* The pad tick follows the game time the next frame adds (the step on the page, pinned or measured): one tick per 1/30 s,
   at most one per frame (below 30 fps the counts advance once a frame, as shipped). */
static void pad_tick_advance(void) {
    uint32_t hi = (uint32_t)(atomic_load_explicit(frame_step_data, memory_order_relaxed) >> 32);
    float seconds; memcpy(&seconds, &hi, 4);
    pad_phase += (double)seconds * 30.0;
    uint32_t tick = 0;
    if (pad_phase >= 1.0) { tick = 1; pad_phase -= 1.0; if (pad_phase >= 1.0) pad_phase = 0; }
    report_ticks += tick;
    atomic_store_explicit(pad_tick, tick, memory_order_release);
    if (g_pad_log_on) {
        uint64_t now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        if (now < atomic_load(&g_pad_dir_until)) fprintf(stderr, "[pad] %.4f present thread %#x: tick %u (step %.2f ms)\n", now * 1e-9, runtime_thread_current_handle(), tick, seconds * 1e3);
    }
}
void runtime_frame_step_update(uint64_t now_ns) {
    botw_stereo_tick(now_ns);
    botw_aspect_apply();   /* the aspect ratio */
    botw_output_tick();    /* key 3 */
    if (!frame_step_data || !now_ns) return;
    frame_step_measure(now_ns);
    if (pad_tick) pad_tick_advance();
}
static uint32_t adrp_reg(unsigned rd, uint64_t site, uint64_t target) {
    int64_t pages = (int64_t)(target >> 12) - (int64_t)(site >> 12);
    if (pages < -(1 << 20) || pages >= (1 << 20)) runtime_fail("real-time frame-step data outside ADRP range");
    uint32_t imm = (uint32_t)pages & 0x1fffff;
    return 0x90000000u | ((imm & 3u) << 29) | ((imm >> 2) << 5) | (rd & 31u);
}
static uint32_t branch_to(uint64_t site, uint64_t target) {   /* b <target>, both offsets in main */
    int64_t delta = (int64_t)target - (int64_t)site;
    if ((delta & 3) || delta < -(1 << 27) || delta >= (1 << 27)) runtime_fail("patch branch outside range");
    return 0x14000000u | ((uint32_t)(delta >> 2) & 0x3ffffffu);
}
#include "botw_picked.h"
/* Particle emitters at any frame rate (TOTK_EMIT_WAIT=0: as shipped; Mac only; #2506). An emitter that emits by time
   (1.9.0 main+0x4eb90, 1.6.0 main+0x1d5a990: x1 / x2 / x3 = its counter +0x48, saving +0x4c and interval +0x50, s0 = its
   step) adds the step to the counter until the counter reaches the interval; on the frame after that it adds its rate to
   the saving and emits the saving's whole part. After an emission the counter keeps what it had over the interval, plus
   the step. When the whole part is 0 (a rate under 1, as the shrines' mist: 0.266 an attempt, interval 1) the counter is
   cleared instead, so the next attempt comes one frame later than after an emission: interval + 1 frames on the console.
   That frame is a rendered frame, not game time. With the measured step the attempts came sooner above 30 fps; at a
   locked 30 fps, where the step is a hair under 1.0 half the time, the cleared counter needed a third frame. Particles
   the mist's emitter keeps alive (their life is 150 frames; counted in game from the geometry dump and replayed in
   float32, which gives the births' spacing frame for frame): the console's 30 fps 23.0 (births 7, 7, 7, 5 frames apart),
   a locked 30 fps 18.2, 60 fps 25.0, 164 fps 33.2. They are additive sprites lit by the light shafts, and the picture's
   mean brightness followed them: 100.3, 102.2 and 103.6 of 255 (with the cure 102.1, 102.3 and 101.6, and 22.8 to 23.0
   particles; docs/botw-v1.9.0-port.md has the runs).
   Cure: an empty attempt keeps what the counter had over the interval as well and waits one console frame of real time
   whatever the frame's length: counter = min(counter - interval, 2 step) + step - step / ratio, the ratio from the
   frame-step page (step / ratio is the step the console would have had: slow motion and an emitter set's own rate stay
   in it). What is kept is under one step from 30 fps up and under two below (a step longer than the interval adds to it
   at each emission); the cap only stops a counter left far over the interval, by a shortened interval or a long run of
   emissions under 30 fps, from being carried along. At 30 fps on the console's grid the sum is +0.0, the shipped value.
   games/botw/scripts/verify_emit_wait_patch.py runs the veneer natively: the console's particles a second at every rate
   from 20 to 240 fps.
     site    str wzr, [x24]  -> b <veneer>      (1.9.0 main+0x4ee64, 1.6.0 main+0x1d5acac)
     veneer  fsub s0, s0, s1 / fadd s1, s8, s8 / fmin s0, s0, s1 / adrp x8, <page> / ldr s1, [x8] / fdiv s1, s8, s1 /
             fsub s1, s8, s1 / fadd s0, s0, s1 / str s0, [x24] / b <site + 4>
   s0 (the counter), s1 (the interval) and s8 (the step) are not written between the compare and the site (1.9.0
   main+0x4ecd4..0x4ed7c; 1.6.0 main+0x1d5aa30 and main+0x1d5aafc..0x1d5ab90) and x24 is the counter's address; x8, s0
   and s1 are free at the site: only the function's epilogue follows it. */
static void patch_emit_wait(Module *m, uint64_t page, uint64_t stub) {
    const char *e = getenv("TOTK_EMIT_WAIT");
    if (ios_code()) { fprintf(stderr, "[botw] particle emitters: an empty attempt waits one rendered frame, as shipped (the Mac fix is not in the iPhone and iPad export)\n"); return; }
    if (e && !strcmp(e, "0")) { fprintf(stderr, "[botw] particle emitters: an empty attempt waits one rendered frame, as shipped (TOTK_EMIT_WAIT=0)\n"); return; }
#ifdef GAME_BOTW160
    enum { SITE = 0x1d5acac };
    static const struct { uint32_t off, original; } check[] = {
        {0x1d5aa24u, 0x4ea01c08u},   /* mov v8.16b, v0.16b      (s8 = the step) */
        {0x1d5aa28u, 0xbd400020u},   /* ldr s0, [x1]            (the counter) */
        {0x1d5aa2cu, 0xbd400061u},   /* ldr s1, [x3]            (the interval) */
        {0x1d5aa30u, 0x1e212000u},   /* fcmp s0, s1 */
        {0x1d5aa38u, 0xaa0103f8u},   /* mov x24, x1 */
        {0x1d5aa3cu, 0x5400060au},   /* b.ge main+0x1d5aafc     (an attempt) */
        {0x1d5aa40u, 0x1e282800u},   /* fadd s0, s0, s8         (else the counter takes the step) */
        {0x1d5aa44u, 0xbd000300u},   /* str s0, [x24] */
        {0x1d5ab88u, 0x1e38005au},   /* fcvtzs w26, s2          (the saving's whole part) */
        {0x1d5ab8cu, 0xbd000262u},   /* str s2, [x19] */
        {0x1d5ab90u, 0x340008fau},   /* cbz w26, main+0x1d5acac (nothing to emit) */
        {0x1d5aba8u, 0x1e213809u},   /* fsub s9, s0, s1         (an emission keeps the rest) */
        {0x1d5abdcu, 0x1e282920u},   /* fadd s0, s9, s8 */
        {0x1d5abe0u, 0xbd000300u},   /* str s0, [x24] */
        {0x1d5ac8cu, 0x6d4223e9u},   /* ldp d9, d8, [sp, #0x20] (the epilogue) */
        {0x1d5acacu, 0xb900031fu},   /* str wzr, [x24]          (SITE: an empty attempt clears the counter) */
        {0x1d5acb0u, 0x17fffff7u},   /* b main+0x1d5ac8c        (the veneer returns here) */
    };
#else
    enum { SITE = 0x4ee64 };
    static const struct { uint32_t off, original; } check[] = {
        {0x4ebb4u, 0x1e204008u},     /* fmov s8, s0             (the step) */
        {0x4ecc4u, 0xbd400020u},     /* ldr s0, [x1]            (the counter) */
        {0x4ecccu, 0xaa0103f8u},     /* mov x24, x1 */
        {0x4ecd0u, 0xbd400061u},     /* ldr s1, [x3]            (the interval) */
        {0x4ecd4u, 0x1e212000u},     /* fcmp s0, s1 */
        {0x4ecd8u, 0x5400008au},     /* b.ge main+0x4ece8       (an attempt) */
        {0x4ecdcu, 0x1e282800u},     /* fadd s0, s0, s8         (else the counter takes the step) */
        {0x4ece0u, 0xbd000300u},     /* str s0, [x24] */
        {0x4ed74u, 0x1e38005au},     /* fcvtzs w26, s2          (the saving's whole part) */
        {0x4ed78u, 0xbd000262u},     /* str s2, [x19] */
        {0x4ed7cu, 0x3400075au},     /* cbz w26, main+0x4ee64   (nothing to emit) */
        {0x4ed88u, 0x1e213809u},     /* fsub s9, s0, s1         (an emission keeps the rest) */
        {0x4edc8u, 0x1e282920u},     /* fadd s0, s9, s8 */
        {0x4edccu, 0xbd000300u},     /* str s0, [x24] */
        {0x4ee44u, 0x6d4223e9u},     /* ldp d9, d8, [sp, #0x20] (the epilogue) */
        {0x4ee64u, 0xb900031fu},     /* str wzr, [x24]          (SITE: an empty attempt clears the counter) */
        {0x4ee68u, 0x17fffff7u},     /* b main+0x4ee44          (the veneer returns here) */
    };
#endif
    for (size_t i = 0; i < sizeof check / sizeof *check; i++) {
        uint32_t w; memcpy(&w, m->base + check[i].off, 4);
        if (w != check[i].original) {
            fprintf(stderr, "[botw] emitter wait main+%#x: found %08x expected %08x\n", check[i].off, w, check[i].original);
            runtime_fail("particle emitters by real time require the original emission code");
        }
    }
    const uint32_t veneer[] = {
        0x1e213800u,   /* fsub s0, s0, s1   (what the counter has over the interval) */
        0x1e282901u,   /* fadd s1, s8, s8 */
        0x1e215800u,   /* fmin s0, s0, s1   (two steps at most) */
        adrp_reg(8, (uintptr_t)m->base + stub + 12, page),
        0xbd400101u,   /* ldr s1, [x8]      (the measured ratio) */
        0x1e211901u,   /* fdiv s1, s8, s1   (the step the console would have had) */
        0x1e213901u,   /* fsub s1, s8, s1   (this frame's step less that one: 0 at 30 fps) */
        0x1e212800u,   /* fadd s0, s0, s1 */
        0xbd000300u,   /* str s0, [x24] */
        branch_to(stub + 36, SITE + 4),
    };
    if (stub + sizeof veneer > ((m->text_end + 0xfff) & ~0xfffULL)) runtime_fail("emitter wait veneer layout");
    for (size_t i = 0; i < sizeof veneer; i++) if (m->base[stub + i]) runtime_fail("emitter wait veneer padding not empty");
    put_words(m, stub, veneer, sizeof veneer / sizeof *veneer, "emitter wait veneer");
    put_word(m, SITE, branch_to(SITE, stub), "emitter wait");
    fprintf(stderr, "[botw] particle emitters: an empty attempt waits one console frame of real time, not one rendered frame (veneer +%#llx; TOTK_EMIT_WAIT=0: as shipped)\n",
            (unsigned long long)stub);
}
#ifdef GAME_BOTW160
/* Pad repeat and hold counts by real time (TOTK_PAD_REPEAT=0: as shipped; botw.md). sead::ControllerBase::
   updateDerivativeParams_ (main+0x126e3b0) counts the frames each button has been held (+0x30 + 4 i) and raises its
   repeat bit (+0x10) when the count reaches the button's delay (+0xb0 + i) and then every pulse (+0xd0 + i) frames.
   The menus set delay 6 / pulse 2 for the stick and d-pad directions (main+0x1a40958) or take them from their data
   (main+0x12143e4); at 120 fps the cursor moved four times as fast as at the shipped 30 fps. The loop over the buttons
   (main+0x126e490..0x126e528, 38 instructions) is rewritten in place: a held button is counted, and its repeat tested,
   only on frames whose game time crosses a 1/30 s boundary (the tick at data page +8, from the same step as the VFR
   ratio), so counts, delays and pulses are 1/30 s again. Released buttons still reset at once; the trigger and release
   bits are computed before the loop and stay per frame. New registers: x16 (the page, then the tick) and x17 (the count's
   address; the shipped loop reused x11 for it and reloaded the hold mask every iteration). MacNativeGames
   games/botw/scripts/verify_pad_repeat_patch.py runs both loops with Unicorn. */
enum { PAD_LOOP = 0x126e490, PAD_LOOP_WORDS = 38, PAD_ADRP = 7 };
static const uint32_t pad_loop_shipped[PAD_LOOP_WORDS] = {
    0xb9410268u, 0x7100051fu, 0xb901166bu, 0xb900127fu, 0x5400044bu, 0x2a1f03e8u, 0xaa1f03e9u, 0x320003eau, 0x14000002u, 0xb941166bu,
    0x1ac9214cu, 0x6a0c017fu, 0x54000180u, 0x8b09026eu, 0x394341cdu, 0x8b090a6bu, 0x340001edu, 0xb940316fu, 0x3942c1ceu, 0x6b0e01eeu,
    0x540000e1u, 0x2a0c0108u, 0xb9001268u, 0x14000008u, 0x8b090a6bu, 0xb900317fu, 0x14000008u, 0x54000089u, 0x1acd09cfu, 0x1b0db9edu,
    0x34fffeedu, 0xb940316cu, 0x1100058cu, 0xb900316cu, 0xb981026bu, 0x91000529u, 0xeb0b013fu, 0x54fffc8bu,
};
static const uint32_t pad_loop_ticked[PAD_LOOP_WORDS] = {
    0xb9410268u, /* ldr   w8, [x19, #0x100]   (button count) */
    0x7100051fu, /* cmp   w8, #1 */
    0xb901166bu, /* str   w11, [x19, #0x114]  (hold) */
    0xb900127fu, /* str   wzr, [x19, #0x10]   (repeat = 0) */
    0x5400044bu, /* b.lt  end */
    0x2a1f03e8u, /* mov   w8, wzr */
    0xaa1f03e9u, /* mov   x9, xzr */
    0,           /* adrp  x16, <data page> */
    0xb9400a10u, /* ldr   w16, [x16, #8]      (tick) */
    0x5280002au, /* mov   w10, #1 */
    0x1ac9214cu, /* loop: lsl w12, w10, w9 */
    0x8b090a71u, /* add   x17, x19, x9, lsl #2 */
    0x6a0c017fu, /* tst   w11, w12 */
    0x54000180u, /* b.eq  released */
    0x34000290u, /* cbz   w16, next           (no tick: count and repeat unchanged) */
    0x8b09026eu, /* add   x14, x19, x9 */
    0x394341cdu, /* ldrb  w13, [x14, #0xd0]   (pulse) */
    0x340001cdu, /* cbz   w13, count */
    0xb940322fu, /* ldr   w15, [x17, #0x30]   (count) */
    0x3942c1ceu, /* ldrb  w14, [x14, #0xb0]   (delay) */
    0x6b0e01eeu, /* subs  w14, w15, w14 */
    0x540000c1u, /* b.ne  past */
    0x2a0c0108u, /* repeat: orr w8, w8, w12 */
    0xb9001268u, /* str   w8, [x19, #0x10] */
    0x14000007u, /* b     count */
    0xb900323fu, /* released: str wzr, [x17, #0x30] */
    0x14000008u, /* b     next */
    0x54000089u, /* past: b.ls count */
    0x1acd09cfu, /* udiv  w15, w14, w13 */
    0x1b0db9edu, /* msub  w13, w15, w13, w14 */
    0x34ffff0du, /* cbz   w13, repeat */
    0xb940322cu, /* count: ldr w12, [x17, #0x30] */
    0x1100058cu, /* add   w12, w12, #1 */
    0xb900322cu, /* str   w12, [x17, #0x30] */
    0xb981026fu, /* next: ldrsw x15, [x19, #0x100] */
    0x91000529u, /* add   x9, x9, #1 */
    0xeb0f013fu, /* cmp   x9, x15 */
    0x54fffcabu, /* b.lt  loop */
};
/* The pause menu's own count (main+0x1214474..0x1214498, 9 instructions, in the menu update main+0x12125b0): each
   direction has a record {mask, 60, countdown, delay 9, pulse 3, fast delay 60, fast pulse 1} (built at main+0x1207d0c);
   while the direction is held, every frame takes one off the countdown, and at zero the controllers' delay / pulse
   switch to the fast pair (at the shipped 30 fps the held count is 60 at that moment, so the cursor goes on at one step
   per 1/30 s without a pause). Per frame, at 120 fps the switch came at 0.5 s with the held count at 25, and the cursor
   stopped until the count reached 60. The countdown now takes one off only on a tick as well (same registers; the
   record address is formed in two adds instead of four instructions, and the "already negative" test is dropped: a
   negative countdown keeps falling by one per tick, which is harmless):
     add x10, x27, x10, lsl #4 / add x11, x10, #0x64000 / adrp x13, <page> / ldr w13, [x13, #8] / cbz w13, done /
     ldr w12, [x11, #0xa00] / sub w13, w12, #1 / str w13, [x11, #0xa00] / cbnz w12, done */
enum { MENU_CD = 0x1214474, MENU_CD_WORDS = 9, MENU_CD_ADRP = 2 };
static const uint32_t menu_cd_shipped[MENU_CD_WORDS] = { 0x8b0a136au, 0x5289400bu, 0x72a000cbu, 0x8b0b014bu, 0xb940016cu, 0x37f80accu, 0x5100058du, 0xb900016du, 0x35000a6cu };
static const uint32_t menu_cd_ticked[MENU_CD_WORDS] = { 0x8b0a136au, 0x9141914bu, 0, 0xb94009adu, 0x34000aedu, 0xb94a016cu, 0x5100058du, 0xb90a016du, 0x35000a6cu };
static void pad_log_arm(Module *m) {
    const char *l = getenv("TOTK_PAD_LOG");
    if (!l || !*l || !strcmp(l, "0") || ios_code()) return;
    /* diagnostics: a brk on the loop's first instruction (ldr w8, [x19, #0x100], the same shipped and patched), see botw_pad_hook */
    uint32_t b = 0xd4200000u | (0x7c0u << 5); memcpy(m->base + PAD_LOOP, &b, 4);
    g_pad_main = m->base; g_pad_log_on = 1;
    fprintf(stderr, "[botw] TOTK_PAD_LOG: every controller update while a direction is held, and the tick at each present\n");
}
static void patch_pad_repeat(Module *m, uint64_t page) {
    const char *e = getenv("TOTK_PAD_REPEAT");
    if (!ios_code() && e && !strcmp(e, "0")) { fprintf(stderr, "[botw] pad repeat and hold counts per frame, as shipped (TOTK_PAD_REPEAT=0)\n"); pad_log_arm(m); return; }
    for (unsigned i = 0; !CODE_PATCHED_AT_BUILD && i < PAD_LOOP_WORDS; i++) {
        uint32_t w; memcpy(&w, m->base + PAD_LOOP + 4 * i, 4);
        if (w != pad_loop_shipped[i]) {
            fprintf(stderr, "[botw] pad repeat main+%#x: found %08x expected %08x\n", PAD_LOOP + 4 * i, w, pad_loop_shipped[i]);
            runtime_fail("pad repeat by real time requires the 1.6.0 sead::ControllerBase loop");
        }
    }
    for (unsigned i = 0; !CODE_PATCHED_AT_BUILD && i < MENU_CD_WORDS; i++) {
        uint32_t w; memcpy(&w, m->base + MENU_CD + 4 * i, 4);
        if (w != menu_cd_shipped[i]) {
            fprintf(stderr, "[botw] menu countdown main+%#x: found %08x expected %08x\n", MENU_CD + 4 * i, w, menu_cd_shipped[i]);
            runtime_fail("pad repeat by real time requires the 1.6.0 pause menu countdown");
        }
    }
    pad_tick = (_Atomic uint32_t *)(uintptr_t)(page + 8);
    atomic_store(pad_tick, 1);
    for (unsigned i = 0; i < PAD_LOOP_WORDS; i++) {
        uint32_t w = i == PAD_ADRP ? adrp_reg(16, (uintptr_t)m->base + PAD_LOOP + 4 * i, page) : pad_loop_ticked[i];
        put_word(m, PAD_LOOP + 4 * i, w, "pad repeat");
    }
    for (unsigned i = 0; i < MENU_CD_WORDS; i++) {
        uint32_t w = i == MENU_CD_ADRP ? adrp_reg(13, (uintptr_t)m->base + MENU_CD + 4 * i, page) : menu_cd_ticked[i];
        put_word(m, MENU_CD + 4 * i, w, "menu countdown");
    }
    fprintf(stderr, "[botw] pad repeat and hold counts by real time: held buttons count once per 1/30 s of game time, and so does "
                    "the pause menu's fast-repeat countdown (%u + %u instructions, all verified; TOTK_PAD_REPEAT=0: once per frame, as shipped)\n",
            PAD_LOOP_WORDS, MENU_CD_WORDS);
    pad_log_arm(m);
}
/* Sound-link timers by real time (TOTK_SLINK_REALTIME=0: as shipped). xlink2 steps its asset timers (delays, durations)
   by the frame rate its system holds at +0x84. The effect system's rate gets the VFR's ratio each frame
   (main+0x1be7918); the sound system's ([main+0x2cc2028]) gets max(raw ratio, 1.0) (main+0x1c59fac..0x1c5a014),
   which is the ratio on the Switch, where a frame is never shorter than 1/30 s. Above 30 fps the 1.0 made every SLink
   timer count rendered frames: Cryonis' placement marker, emitted again when its sound event ends after about 24
   frames, restarted 4-5 times a second at 120 fps instead of about 1.3, so the ice block preview never grew (measured
   2026-10-23; 1.3 a second at 120 fps after the fix). The store now takes the unclamped ratio from the frame-step page;
   the audio frame values computed from the clamped number just before it are unchanged. x9 and s0 are free there (a call follows):
     main+0x1c5a014  str s0, [x8, #0x84]  -> b <veneer>
     veneer          adrp x9, <page> / ldr s0, [x9] / str s0, [x8, #0x84] / b main+0x1c5a018 */
static void patch_slink_rate(Module *m, uint64_t page) {
    const char *e = getenv("TOTK_SLINK_REALTIME");
    if (!ios_code() && e && !strcmp(e, "0")) { fprintf(stderr, "[botw] sound-link timers at least one 30 fps frame per frame, as shipped (TOTK_SLINK_REALTIME=0)\n"); return; }
    enum { SITE = 0x1c5a014, BACK = 0x1c5a018 };
    static const struct { uint32_t off, original; } check[] = {
        {0x1c59fa8u, 0xbd400100u}, {0x1c59facu, 0x1e2e1001u}, {0x1c59fb0u, 0x1e214800u},
        {0x1c5a00cu, 0x90008348u}, {0x1c5a010u, 0xf9401508u}, {SITE, 0xbd008500u}, {BACK, 0x91090300u}, {0x1c5a01cu, 0x94133c99u},
    };
    for (size_t i = 0; !CODE_PATCHED_AT_BUILD && i < sizeof check / sizeof *check; i++) {   /* the phone's text is patched already */
        uint32_t w; memcpy(&w, m->base + check[i].off, 4);
        if (w != check[i].original) {
            fprintf(stderr, "[botw] sound-link rate main+%#x: found %08x expected %08x\n", check[i].off, w, check[i].original);
            runtime_fail("sound-link timers by real time require the 1.6.0 rate update instructions");
        }
    }
    const uint64_t stub = (m->text_end + 15) & ~15ULL;
    const uint32_t veneer[] = {
        adrp_reg(9, (uintptr_t)m->base + stub, page),
        0xbd400120u,   /* ldr s0, [x9]         (the measured ratio) */
        0xbd008500u,   /* str s0, [x8, #0x84]  (the sound system's rate) */
        branch_to(stub + 12, BACK),
    };
    if (stub + sizeof veneer > ((m->text_end + 0xfff) & ~0xfffULL)) runtime_fail("sound-link veneer layout");
    for (size_t i = 0; !CODE_PATCHED_AT_BUILD && i < sizeof veneer; i++) if (m->base[stub + i]) runtime_fail("sound-link veneer padding not empty");
    put_words(m, stub, veneer, sizeof veneer / sizeof *veneer, "sound-link veneer");
    put_word(m, SITE, branch_to(SITE, stub), "sound-link rate");
    fprintf(stderr, "[botw] sound-link timers follow the measured frame ratio (veneer +%#llx; TOTK_SLINK_REALTIME=0: as shipped)\n",
            (unsigned long long)stub);
}
/* Blends start with one 30 fps frame (#1266; TOTK_BLEND_FIRST_STEP=0: as shipped). The camera's blend timer
   (main+0xdddfd0, on a mode's +408: step = 1 / (frames x scale), progress += step x the VFR's ratio, t = (1 - cos(pi x
   progress)) / 2) is stepped with a ratio that is never under 1 on the Switch, so a blend's first frame is at least
   1 / length of the way: a one-frame blend is a cut. The real-time step gives ratios of 0.2-0.3, and the first frame of
   such a cut showed a camera between the two shots that the game never shows. The cutscene after Vah Medoh's main
   control unit cuts to a long shot whose near distance (1000 m) is set at once while fov and position blend; its first
   frame at t 0.107 (fov 0.79 instead of 0.081) made the near-plane collision sphere (main+0xdd6440) 800 m wide, a Havok
   collector took 131,072 terrain points, the 16 MB array did not fit HavokMainHeap (45 MiB) and the game wrote through
   null (measured 2026-11-03). Now the first step of a blend (progress still 0) takes max(ratio, 1), so its first frame is
   the Switch's first frame; later steps follow the measured ratio. s1 is reloaded by the next original instruction and
   s8 holds 1.0 (main+0xdddfec):
     main+0xdde044  ldr s0, [x8]  -> b <veneer>
     veneer         ldr s0, [x8] / ldr s1, [x19, #20] / fcmp s1, #0.0 / b.ne +8 / fmax s0, s0, s8 / b main+0xdde048 */
static void patch_blend_first_step(Module *m, uint64_t stub) {
    const char *e = getenv("TOTK_BLEND_FIRST_STEP");
    if (!ios_code() && e && !strcmp(e, "0")) { fprintf(stderr, "[botw] camera blends start with the measured ratio, as shipped (TOTK_BLEND_FIRST_STEP=0)\n"); return; }
    enum { SITE = 0xdde044, BACK = 0xdde048 };
    static const struct { uint32_t off, original; } check[] = {
        {0xdddfe4u, 0x2d410400u},   /* ldp s0, s1, [x0, #8]   (length, scale) */
        {0xdddfecu, 0x1e2e1008u},   /* fmov s8, #1.0 */
        {0xdddffcu, 0xbd001009u},   /* str s9, [x0, #16]      (step) */
        {SITE, 0xbd400100u},        /* ldr s0, [x8]           (the VFR's ratio) */
        {BACK, 0xbd401661u},        /* ldr s1, [x19, #20]     (progress) */
        {0xdde04cu, 0x1e282020u},   /* fcmp s1, s8 */
        {0xdde050u, 0x1e200920u},   /* fmul s0, s9, s0 */
        {0xdde090u, 0xbd001661u},   /* str s1, [x19, #20] */
    };
    for (size_t i = 0; !CODE_PATCHED_AT_BUILD && i < sizeof check / sizeof *check; i++) {
        uint32_t w; memcpy(&w, m->base + check[i].off, 4);
        if (w != check[i].original) {
            fprintf(stderr, "[botw] camera blend main+%#x: found %08x expected %08x\n", check[i].off, w, check[i].original);
            runtime_fail("blends starting with one 30 fps frame require the 1.6.0 camera blend timer");
        }
    }
    const uint32_t veneer[] = {
        0xbd400100u,   /* ldr s0, [x8]          */
        0xbd401661u,   /* ldr s1, [x19, #20]    */
        0x1e202028u,   /* fcmp s1, #0.0         */
        0x54000041u,   /* b.ne +8               */
        0x1e284800u,   /* fmax s0, s0, s8       */
        branch_to(stub + 20, BACK),
    };
    if (stub + sizeof veneer > ((m->text_end + 0xfff) & ~0xfffULL)) runtime_fail("camera blend veneer layout");
    for (size_t i = 0; !CODE_PATCHED_AT_BUILD && i < sizeof veneer; i++) if (m->base[stub + i]) runtime_fail("camera blend veneer padding not empty");
    put_words(m, stub, veneer, sizeof veneer / sizeof *veneer, "camera blend veneer");
    put_word(m, SITE, branch_to(SITE, stub), "camera blend first step");
    fprintf(stderr, "[botw] camera blends start with one 30 fps frame, then follow the measured ratio (veneer +%#llx; TOTK_BLEND_FIRST_STEP=0: as shipped)\n",
            (unsigned long long)stub);
}
static void patch_realtime(Module *m) {
    /* The loader reserved a writable page immediately after main's image; nothing else uses it in this game. */
    uint64_t data_off = (m->file_size + 0x3fff) & ~0x3fffULL;
    if (data_off + 0x4000 != m->size || data_off & 0xfff) runtime_fail("real-time frame-step page layout");
    /* Every word of both sequences, the replaced ones and their neighbours, must be the 1.6.0 original. */
    static const struct { uint32_t off, original; } check[] = {
        {0x1c0120cu, 0x1e202020u}, {0x1c01210u, 0x3900a008u}, {0x1c01214u, 0x54000060u}, {0x1c01218u, 0xbd003c01u},
        {0x1821564u, 0xf9400108u}, {0x1821568u, 0xb9400108u}, {0x182156cu, 0x7100011fu}, {0x1821570u, 0x1a9f1508u},
        {0x1821574u, 0x1e230100u}, {0x1821578u, 0x1e2c100bu}, {0x182157cu, 0xb0006f68u}, {0x1821580u, 0xbd409109u},
        {0x1821584u, 0xbd435ee1u}, {0x1821588u, 0x1e2b0800u}, {0x182158cu, 0x1e290800u},
        {0x18522ecu, 0xb9400108u}, {0x18522f0u, 0x7100011fu}, {0x18522f4u, 0x1a9f1508u}, {0x18522f8u, 0x1e230100u},
        {0x18522fcu, 0x1e2c1001u}, {0x1852300u, 0x1e210800u}, {0x1852304u, 0xbd0b22a0u},
        {0x161847cu, 0x1e290908u}, {0x1618480u, 0xbd400109u}, {0x1618484u, 0xb94c3680u},
    };
    for (size_t i = 0; !CODE_PATCHED_AT_BUILD && i < sizeof check / sizeof *check; i++) {
        uint32_t w; memcpy(&w, m->base + check[i].off, 4);
        if (w != check[i].original) {
            fprintf(stderr, "[botw] real-time frame step main+%#x: found %08x expected %08x\n", check[i].off, w, check[i].original);
            runtime_fail("real-time frame step requires the 1.6.0 VFR update instructions");
        }
    }
    const uint64_t page = (uintptr_t)m->base + data_off;
    const uint32_t nop = 0xd503201fu;
    const struct { uint32_t off, word; } put[] = {
        {0x1c0120cu, adrp_reg(9, (uintptr_t)m->base + 0x1c0120c, page)}, {0x1c01214u, 0xbd400121u},   /* ldr s1, [x9] */
        {0x1821568u, adrp_reg(8, (uintptr_t)m->base + 0x1821568, page)}, {0x182156cu, 0xbd400100u},   /* ldr s0, [x8] */
        {0x1821570u, nop}, {0x1821574u, nop}, {0x1821588u, nop},
        {0x18522ecu, adrp_reg(8, (uintptr_t)m->base + 0x18522ec, page)}, {0x18522f0u, 0xbd400100u},   /* ldr s0, [x8] */
        {0x18522f4u, nop}, {0x18522f8u, nop}, {0x1852300u, nop},
        {0x1618480u, 0x1e2e1009u},   /* fmov s9, #1.0: six physics substeps per frame at any frame rate */
    };
    for (size_t i = 0; i < sizeof put / sizeof *put; i++) put_word(m, put[i].off, put[i].word, "real-time step");
    frame_step_main = m->base;
    frame_step_data = (_Atomic uint64_t *)(void *)(m->base + data_off);
    atomic_store(frame_step_data, frame_step_bits(1.0f / 30.0f));
    fprintf(stderr, "[botw] real-time frame step: the VFR ratio, one interval-stepped fade and the UI animation step follow the measured frame time, physics keeps six substeps a frame "
                    "(%zu instructions, %zu verified); initial 33.33 ms, sampled at each present (TOTK_REALTIME=0: as shipped)\n",
            sizeof put / sizeof *put, sizeof check / sizeof *check);
    patch_pad_repeat(m, page);
    patch_slink_rate(m, page);
    patch_blend_first_step(m, ((m->text_end + 15) & ~15ULL) + 16);   /* after the sound-link veneer (4 words) */
    patch_emit_wait(m, page, ((m->text_end + 15) & ~15ULL) + 0x260);   /* +0x260..+0x288: past the VR (+0x80, +0x120..+0x160) and heap (+0x100, +0x110) veneers */
}
#else
/* Breath of the Wild 1.9.0: the same real-time step at the 1.9.0 sites (found by disassembly; MacNativeGames
   games/botw/scripts/verify_realtime_patch.py --version botw190 and verify_pad_repeat_patch.py --version botw190 run them
   with Unicorn). ksys::VFR::calc (main+0x151d3d0) joins its ratio paths at the same place as 1.6.0's update:
     main+0x151d484  fcmp s1, s0        -> adrp x9, <data page>
     main+0x151d48c  b.eq #0x151d494    -> ldr s1, [x9]
   so the store of s1 to +0x3c after them runs every frame (the flags are not read again, and x9 is reloaded at +0x151d4a4
   before any read). The fade steps by max(interval, 1) (main+0x583118) x 0.5 x 0.2;
   it now adds ratio x 0.2 (w0 from the helper is left as it is, nothing reads it after the conversion):
     main+0x125f118  ucvtf s0, w0       -> adrp x8, <data page>
     main+0x125f11c  fmov s1, #0.5      -> ldr s0, [x8]
     main+0x125f128  fmul s0, s0, s1    -> nop
   The UI's animation step is the same sum (main+0x1280ec8: max(interval, 1) x 0.5 into +0xb20 of the layout system,
   [main+0x1e374b8]); it now takes the ratio too (s1 keeps its 0.5; x9 is not read again before the call after the store):
     main+0x1280ecc  ucvtf s0, w0       -> adrp x9, <data page>
     main+0x1280ee4  fmul s0, s0, s1    -> ldr s0, [x9]
   Physics: the frame loop calls the physics step (main+0x156f8e8, from main+0x1281084) with the frame time, the frame
   ratio (VFR getter main+0x59c788, +0x3c) and the time speed, and the step runs round(6 x ratio) solver substeps
   (main+0x156f930): six at the shipped 30 fps, two at 120 fps. The ratio argument is now always 1.0, as in 1.6.0:
     main+0x128106c  fmov s9, s0        -> fmov s9, #1.0
   (s9 is read only by the fmov s1, s9 before the call); the frame time still sets the step.
   1.9.0's sead::ControllerBase::updateDerivativeParams_ (main+0xeb0ef0) counts held frames in floats: each held button adds
   s8, a constant 1.0 loaded once before the loop. s8 now comes from the page, the ratio, so counts, delays and pulses are
   1/30 s of game time at any frame rate without a tick:
     main+0xeb0f78  adrp x8, <GOT page> -> adrp x8, <data page>
     main+0xeb0f80  ldr x8, [x8, #0x9e0] -> nop                (the next ldr s8, [x8] reads the ratio)
   The pause menu's fast-repeat countdown (main+0xe67d00) already takes the VFR's delta frames off per frame in 1.9.0, so
   the patched ratio makes it real-time too. */
static void patch_pad_repeat(Module *m, uint64_t page) {
    const char *e = getenv("TOTK_PAD_REPEAT");
    if (!ios_code() && e && !strcmp(e, "0")) { fprintf(stderr, "[botw] pad repeat and hold counts per frame, as shipped (TOTK_PAD_REPEAT=0)\n"); return; }
    static const struct { uint32_t off, original; } check[] = {
        {0xeb0f78u, 0xd00075e8u}, {0xeb0f7cu, 0xaa1f03f5u}, {0xeb0f80u, 0xf944f108u}, {0xeb0f84u, 0x52800036u}, {0xeb0f88u, 0xbd400108u},
    };
    for (size_t i = 0; !CODE_PATCHED_AT_BUILD && i < sizeof check / sizeof *check; i++) {
        uint32_t w; memcpy(&w, m->base + check[i].off, 4);
        if (w != check[i].original) {
            fprintf(stderr, "[botw] pad repeat main+%#x: found %08x expected %08x\n", check[i].off, w, check[i].original);
            runtime_fail("pad repeat by real time requires the 1.9.0 sead::ControllerBase loop");
        }
    }
    const struct { uint32_t off, word; } put[] = {
        {0xeb0f78u, adrp_reg(8, (uintptr_t)m->base + 0xeb0f78, page)}, {0xeb0f80u, 0xd503201fu},
    };
    for (size_t i = 0; i < sizeof put / sizeof *put; i++) put_word(m, put[i].off, put[i].word, "real-time step");
    fprintf(stderr, "[botw] pad repeat and hold counts by real time: held buttons count the VFR ratio per frame (%zu instructions, "
                    "%zu verified; TOTK_PAD_REPEAT=0: one per frame, as shipped)\n", sizeof put / sizeof *put, sizeof check / sizeof *check);
}
/* Blends start with one 30 fps frame, as in 1.6.0 above (#1266; TOTK_BLEND_FIRST_STEP=0: as shipped). 1.9.0's camera
   blend timer is main+0xc33668 (found by its cosine ease, (1 - cos(pi x progress)) / 2 at +24, the same as 1.6.0's
   main+0xdde0bc): a length of 0 steps by 1, otherwise step = 1 / length (main+0xc33724), the VFR's ratio comes back in
   s0 from main+0xc3372c and main+0xc33730 multiplies them; main+0xc33694 adds that to the progress at +20. x19 holds
   the timer (main+0xc33680) and s8 1.0 (main+0xc3367c, callee-saved across the call):
     main+0xc33730  fmul s1, s9, s0  -> b <veneer>
     veneer         ldr s1, [x19, #20] / fcmp s1, #0.0 / b.ne +8 / fmax s0, s0, s8 / fmul s1, s9, s0 / b main+0xc33734 */
static void patch_blend_first_step(Module *m, uint64_t stub) {
    const char *e = getenv("TOTK_BLEND_FIRST_STEP");
    if (!ios_code() && e && !strcmp(e, "0")) { fprintf(stderr, "[botw] camera blends start with the measured ratio, as shipped (TOTK_BLEND_FIRST_STEP=0)\n"); return; }
    enum { SITE = 0xc33730, BACK = 0xc33734 };
    static const struct { uint32_t off, original; } check[] = {
        {0xc33678u, 0x2d410400u},   /* ldp s0, s1, [x0, #8]   (length, scale) */
        {0xc3367cu, 0x1e2e1008u},   /* fmov s8, #1.0 */
        {0xc33680u, 0xaa0003f3u},   /* mov x19, x0 */
        {0xc33694u, 0xbd401660u},   /* ldr s0, [x19, #20]     (progress) */
        {0xc33698u, 0xbd001261u},   /* str s1, [x19, #16] */
        {0xc336a4u, 0x1e202821u},   /* fadd s1, s1, s0 */
        {0xc33724u, 0x1e201829u},   /* fdiv s9, s1, s0        (step) */
        {SITE, 0x1e200921u},        /* fmul s1, s9, s0        (step x the VFR's ratio) */
        {BACK, 0x17ffffd8u},        /* b main+0xc33694 */
    };
    for (size_t i = 0; !CODE_PATCHED_AT_BUILD && i < sizeof check / sizeof *check; i++) {
        uint32_t w; memcpy(&w, m->base + check[i].off, 4);
        if (w != check[i].original) {
            fprintf(stderr, "[botw] camera blend main+%#x: found %08x expected %08x\n", check[i].off, w, check[i].original);
            runtime_fail("blends starting with one 30 fps frame require the 1.9.0 camera blend timer");
        }
    }
    const uint32_t veneer[] = {
        0xbd401661u,   /* ldr s1, [x19, #20]    */
        0x1e202028u,   /* fcmp s1, #0.0         */
        0x54000041u,   /* b.ne +8               */
        0x1e284800u,   /* fmax s0, s0, s8       */
        0x1e200921u,   /* fmul s1, s9, s0       */
        branch_to(stub + 20, BACK),
    };
    if (stub + sizeof veneer > ((m->text_end + 0xfff) & ~0xfffULL)) runtime_fail("camera blend veneer layout");
    for (size_t i = 0; !CODE_PATCHED_AT_BUILD && i < sizeof veneer; i++) if (m->base[stub + i]) runtime_fail("camera blend veneer padding not empty");
    put_words(m, stub, veneer, sizeof veneer / sizeof *veneer, "camera blend veneer");
    put_word(m, SITE, branch_to(SITE, stub), "camera blend first step");
    fprintf(stderr, "[botw] camera blends start with one 30 fps frame, then follow the measured ratio (veneer +%#llx; TOTK_BLEND_FIRST_STEP=0: as shipped)\n",
            (unsigned long long)stub);
}
/* Moving platforms above 30 fps (TOTK_KF_ANGLE=0: as shipped). The bodies the game moves (a Divine Beast's floor while
   it tilts, lifts, gates) get each physics step the angular velocity that takes them to their target; main+0x12d57fc
   takes the angle of the turn left from hkQuaternion::getAngle (main+0xb06d4), 2 acos(|w|). Below about a milliradian
   w rounds to 1.0 in a float and the turn reads as none. Vah Medoh's floor turns about 1.7 mrad per 30 fps frame, less
   per step at higher rates: the floor stood still for some steps and then caught up at once, and Link on it hopped in
   place, more the higher the frame rate, not at 30+30 (user, 2026-11-13). Cause and cure as found by SavageWindRecomp
   (pull request #312: at 120 fps, Link's vertical speed jitter fell from 0.9-1.6 m/s to 0.07-0.13). The call now goes to
   a veneer that returns 2 atan2(|xyz|, |w|), the same angle without the rounding, through the game's own atan2f import
   (PLT main+0x159ff10, GOT main+0x1d78050). getAngle's caller only reads s0 back (main+0x12d5804) and keeps its values on
   the stack across the call; the veneer uses only caller-saved registers, as getAngle and its acosf call do. */
static void patch_kf_angle(Module *m, uint64_t stub) {
    const char *e = getenv("TOTK_KF_ANGLE");
    if (!ios_code() && e && !strcmp(e, "0")) { fprintf(stderr, "[botw] moving platforms' turn angle as shipped, 2 acos(|w|) (TOTK_KF_ANGLE=0)\n"); return; }
    enum { SITE = 0x12d57fc, ATAN2F = 0x159ff10 };
    static const struct { uint32_t off, original; } check[] = {
        {0x12d57f8u, 0x3c9983a0u},     /* stur q0, [x29, #-0x68] */
        {0x12d57fcu, 0x97b76bb6u},     /* bl main+0xb06d4 (hkQuaternion::getAngle) */
        {0x12d5800u, 0x3cd883a6u},     /* ldur q6, [x29, #-0x78] */
        {0x12d5804u, 0x1e2008c0u},     /* fmul s0, s6, s0 */
        {0xb06d4u, 0x3dc00000u},       /* ldr q0, [x0] */
        {0xb06f8u, 0x9453bdf6u},       /* bl main+0x159fed0 (acosf) */
        {0x159ff10u, 0xb0003ed0u},     /* adrp x16, main+0x1d78000 */
        {0x159ff14u, 0xf9402a11u},     /* ldr x17, [x16, #0x50] (atan2f) */
        {0x159ff1cu, 0xd61f0220u},     /* br x17 */
    };
    for (size_t i = 0; !CODE_PATCHED_AT_BUILD && i < sizeof check / sizeof *check; i++) {
        uint32_t w; memcpy(&w, m->base + check[i].off, 4);
        if (w != check[i].original) {
            fprintf(stderr, "[botw] moving platforms main+%#x: found %08x expected %08x\n", check[i].off, w, check[i].original);
            runtime_fail("the moving platforms' turn angle requires the 1.9.0 keyframed-body code");
        }
    }
    const uint32_t veneer[] = {
        0x3dc00000u,   /* ldr q0, [x0]                 x, y, z, w of the turn left */
        0x6e20dc01u,   /* fmul v1.4s, v0.4s, v0.4s */
        0x7e30d822u,   /* faddp s2, v1.2s              x² + y² */
        0x5e140423u,   /* mov s3, v1.s[2] */
        0x1e232842u,   /* fadd s2, s2, s3              + z² */
        0x5e1c0401u,   /* mov s1, v0.s[3] */
        0x1e20c021u,   /* fabs s1, s1                  |w| */
        0x1e21c040u,   /* fsqrt s0, s2                 |xyz| */
        0xa9bf7bfdu,   /* stp x29, x30, [sp, #-16]! */
        0x910003fdu,   /* mov x29, sp */
        0x94000000u | (uint32_t)((((int64_t)ATAN2F - (int64_t)(stub + 40)) >> 2) & 0x3ffffff),   /* bl atan2f */
        0xa8c17bfdu,   /* ldp x29, x30, [sp], #16 */
        0x1e202800u,   /* fadd s0, s0, s0              2 atan2(|xyz|, |w|) */
        0xd65f03c0u,   /* ret */
    };
    if (stub + sizeof veneer > ((m->text_end + 0xfff) & ~0xfffULL)) runtime_fail("moving platforms veneer layout");
    for (size_t i = 0; !CODE_PATCHED_AT_BUILD && i < sizeof veneer; i++) if (m->base[stub + i]) runtime_fail("moving platforms veneer padding not empty");
    put_words(m, stub, veneer, sizeof veneer / sizeof *veneer, "moving platforms veneer");
    put_word(m, SITE, 0x94000000u | (uint32_t)((((int64_t)stub - (int64_t)SITE) >> 2) & 0x3ffffff), "moving platforms turn angle");
    fprintf(stderr, "[botw] moving platforms: the turn angle is 2 atan2(|xyz|, |w|), small turns kept (veneer +%#llx; TOTK_KF_ANGLE=0: as shipped)\n",
            (unsigned long long)stub);
}
/* Arrows above 30 fps (TOTK_ARROW_GRAVITY=0: as shipped; Mac only). Once an arrow falls, its update (main+0x5ee668,
   x20 = the arrow) makes its velocity the last one's direction x its speed (+0xb4) plus a gravity vector whose Y part
   is +0x108, in metres per console frame (x 30 for its body, main+0x5ee764), with no time step: each update turns the
   arrow down by the same angle, so at 120 fps it turned four times as fast a second and landed short. Cause and cure as
   found by Savage Wind Recomp (#144, its tools/patches.py _arrow_gravity): the gravity is scaled by the frame's length
   in 30 fps frames, the ratio of the frame-step page (1.0 at 30 fps, the shipped value; slow motion left out, as on the
   console). x8 and s3 are free there: x8 is set again before it is read (main+0x5ee74c, after a call) and s3 is not read
   again before the call at main+0x5ee744:
     main+0x5ee734  ldr s1, [x20, #0x108]  -> b <veneer>
     veneer         ldr s1, [x20, #0x108] / adrp x8, <page> / ldr s3, [x8] / fmul s1, s1, s3 / b main+0x5ee738 */
static void patch_arrow_gravity(Module *m, uint64_t page, uint64_t stub) {
    const char *e = getenv("TOTK_ARROW_GRAVITY");
    if (ios_code()) { fprintf(stderr, "[botw] arrows' gravity once per update, as shipped (the Mac fix is not in the iPhone and iPad export)\n"); return; }
    if (e && !strcmp(e, "0")) { fprintf(stderr, "[botw] arrows' gravity once per update, as shipped (TOTK_ARROW_GRAVITY=0)\n"); return; }
    enum { SITE = 0x5ee734, BACK = 0x5ee738 };
    static const struct { uint32_t off, original; } check[] = {
        {0x5ee71cu, 0xbd40b680u},   /* ldr s0, [x20, #0xb4]   (speed) */
        {0x5ee724u, 0xbd410683u},   /* ldr s3, [x20, #0x104] */
        {0x5ee730u, 0x1e232828u},   /* fadd s8, s1, s3        (s3's last read) */
        {SITE, 0xbd410a81u},        /* ldr s1, [x20, #0x108]  (gravity, Y) */
        {BACK, 0x1e212849u},        /* fadd s9, s2, s1 */
        {0x5ee744u, 0x94150f9fu},   /* bl main+0xb325c0 */
        {0x5ee74cu, 0xf9404288u},   /* ldr x8, [x20, #0x80] */
        {0x5ee764u, 0x1e27d000u},   /* fmov s0, #30.0         (per console frame x 30) */
    };
    for (size_t i = 0; i < sizeof check / sizeof *check; i++) {
        uint32_t w; memcpy(&w, m->base + check[i].off, 4);
        if (w != check[i].original) {
            fprintf(stderr, "[botw] arrow gravity main+%#x: found %08x expected %08x\n", check[i].off, w, check[i].original);
            runtime_fail("arrows' gravity by real time requires the 1.9.0 arrow fall update");
        }
    }
    const uint32_t veneer[] = {
        0xbd410a81u,   /* ldr s1, [x20, #0x108] */
        adrp_reg(8, (uintptr_t)m->base + stub + 4, page),
        0xbd400103u,   /* ldr s3, [x8]          (the measured ratio) */
        0x1e230821u,   /* fmul s1, s1, s3 */
        branch_to(stub + 16, BACK),
    };
    if (stub + sizeof veneer > ((m->text_end + 0xfff) & ~0xfffULL)) runtime_fail("arrow gravity veneer layout");
    for (size_t i = 0; i < sizeof veneer; i++) if (m->base[stub + i]) runtime_fail("arrow gravity veneer padding not empty");
    put_words(m, stub, veneer, sizeof veneer / sizeof *veneer, "arrow gravity veneer");
    put_word(m, SITE, branch_to(SITE, stub), "arrow gravity");
    fprintf(stderr, "[botw] arrows: the gravity added per update follows the measured frame ratio (veneer +%#llx; TOTK_ARROW_GRAVITY=0: as shipped)\n",
            (unsigned long long)stub);
}
/* The sound's clock above 60 fps (TOTK_SOUND_FRAME=0: as shipped; Mac only). Once a frame main+0x1550fcc hands the sound
   system the VFR's delta frame (main+0x59c788), at least 0.5, in console frames: it steps the audio frame (main+0xf07808)
   and is stored at +0x84 of [main+0x1e37038], the field 1.6.0's patch_slink_rate stores (floor 1.0 there). The floor is a
   60 fps frame, so above 60 fps the sound's clock ran fast, x2 at 120 fps: every sound timer and fade, and the field battle
   music, which started each segment while the last one still played. Cause and cure as found by Savage Wind Recomp (#145,
   its runtime/hle/framepace.c rt_snd_frame_floor): the floor is 0.5 x the frame's length in 30 fps frames, the ratio of
   the frame-step page: 0.5 at 30 fps as shipped (slow motion floored as on the console), the frame's own length above.
   x8 and s2 are free there: x8 is set again at main+0x1551034 before it is read, s2 is not read before the call at
   main+0x1551010, and s0 (the delta) is kept for the fcmp after:
     main+0x1551004  fmov s1, #0.5  -> b <veneer>
     veneer          fmov s1, #0.5 / adrp x8, <page> / ldr s2, [x8] / fmul s1, s1, s2 / b main+0x1551008 */
static void patch_sound_frame(Module *m, uint64_t page, uint64_t stub) {
    const char *e = getenv("TOTK_SOUND_FRAME");
    if (ios_code()) { fprintf(stderr, "[botw] the sound's frame at least a 60 fps frame, as shipped (the Mac fix is not in the iPhone and iPad export)\n"); return; }
    if (e && !strcmp(e, "0")) { fprintf(stderr, "[botw] the sound's frame at least a 60 fps frame, as shipped (TOTK_SOUND_FRAME=0)\n"); return; }
    enum { SITE = 0x1551004, BACK = 0x1551008 };
    static const struct { uint32_t off, original; } check[] = {
        {0x1550ffcu, 0xaa1303e0u},   /* mov x0, x19 */
        {0x1551000u, 0x97c12de2u},   /* bl main+0x59c788        (the VFR's delta frame) */
        {SITE, 0x1e2c1001u},         /* fmov s1, #0.5 */
        {BACK, 0x1e212000u},         /* fcmp s0, s1 */
        {0x155100cu, 0x1e204c28u},   /* fcsel s8, s1, s0, mi    (s8: the larger) */
        {0x1551010u, 0x97e6e0f8u},   /* bl main+0xf093f0 */
        {0x1551030u, 0x97e6d9f6u},   /* bl main+0xf07808        (the audio frame) */
        {0x1551034u, 0xd0004728u},   /* adrp x8, main+0x1e37000 */
        {0x1551038u, 0x9100e108u},   /* add x8, x8, #0x38 */
        {0x1551040u, 0xbd008508u},   /* str s8, [x8, #0x84] */
    };
    for (size_t i = 0; i < sizeof check / sizeof *check; i++) {
        uint32_t w; memcpy(&w, m->base + check[i].off, 4);
        if (w != check[i].original) {
            fprintf(stderr, "[botw] sound frame main+%#x: found %08x expected %08x\n", check[i].off, w, check[i].original);
            runtime_fail("the sound's frame by real time requires the 1.9.0 sound system update");
        }
    }
    const uint32_t veneer[] = {
        0x1e2c1001u,   /* fmov s1, #0.5 */
        adrp_reg(8, (uintptr_t)m->base + stub + 4, page),
        0xbd400102u,   /* ldr s2, [x8]          (the measured ratio) */
        0x1e220821u,   /* fmul s1, s1, s2 */
        branch_to(stub + 16, BACK),
    };
    if (stub + sizeof veneer > ((m->text_end + 0xfff) & ~0xfffULL)) runtime_fail("sound frame veneer layout");
    for (size_t i = 0; i < sizeof veneer; i++) if (m->base[stub + i]) runtime_fail("sound frame veneer padding not empty");
    put_words(m, stub, veneer, sizeof veneer / sizeof *veneer, "sound frame veneer");
    put_word(m, SITE, branch_to(SITE, stub), "sound frame floor");
    fprintf(stderr, "[botw] the sound's frame: its floor is 0.5 x the measured frame ratio (veneer +%#llx; TOTK_SOUND_FRAME=0: as shipped)\n",
            (unsigned long long)stub);
}
static uint64_t decode_cbnz_w9(uint32_t w, uint64_t at) {
    int32_t imm19 = (int32_t)((w >> 5) & 0x7ffffu);
    if (imm19 & (1 << 18)) imm19 -= (1 << 19);
    return (uint64_t)((int64_t)at + (int64_t)imm19 * 4);
}
/* Havok deactivation at the console's 30 fps pace (botw_phys_tick.h; TOTK_PHYS_TICK=0: as shipped; Mac only).
   Four sites in 1.9.0's Havok simulation:
     - main+0x0f5e20 (single-threaded world step) and main+0x12644c (multithreaded world step): advance the world's
       deactivation counter (+0x3ef) only when a 1/30 s console frame completes, and scale the 6 deactivation classes
       at hkpWorld + 0x314 (+8 multiplier ^ r, +0xc sleep speed x r) every step;
     - main+0x11f95c (unconstrained islands, x20 = hkpMotion, solver info at [x29 - 0x78]) and main+0x1207cc (constrained
       islands, x26 = hkpMotion, solver info at [sp + 0x38]): advance each body's deactivation check counter (+0xd) only
       when its world's current step completed a console frame (read lock-free from data page +0x80). */
static void patch_phys_tick(Module *m, uint64_t page, uint64_t stub) {
    const char *e = getenv("TOTK_PHYS_TICK");
    if (ios_code()) { fprintf(stderr, "[botw] Havok deactivation per rendered frame, as shipped (the Mac fix is not in the iPhone and iPad export)\n"); return; }
    if (e && !strcmp(e, "0")) { fprintf(stderr, "[botw] Havok deactivation per rendered frame, as shipped (TOTK_PHYS_TICK=0)\n"); return; }
    enum {
        WORLD_ST = 0x0f5e20u,
        WORLD_MT = 0x12644cu,
        BODY_FREE = 0x11f95cu,
        BODY_CONSTR = 0x1207ccu,
    };
    static const struct { uint32_t off, mask, expected; } check[] = {
        /* single-threaded world step deactivation counter (main+0x0f5e20) */
        {0x0f5e20u, 0xffffffffu, 0x394fbd0au},   /* ldrb w10, [x8, #0x3ef] */
        {0x0f5e24u, 0xffffffffu, 0x11000549u},   /* add  w9, w10, #1 */
        {0x0f5e28u, 0xffffffffu, 0x1100154au},   /* add  w10, w10, #5 */
        {0x0f5e2cu, 0xffffffffu, 0x390fbd09u},   /* strb w9, [x8, #0x3ef] */
        {0x0f5e30u, 0xffffffffu, 0x1200094au},   /* and  w10, w10, #7 */
        {0x0f5e34u, 0xff00001fu, 0x3500000au},   /* cbnz w10, ... */
        {0x0f5e58u, 0xffffffffu, 0x12000d29u},   /* and  w9, w9, #0xf */
        {0x0f5e5cu, 0xff00001fu, 0x35000009u},   /* cbnz w9, <skip> */
        {0x0f5e70u, 0xffffffffu, 0x390fbd1fu},   /* strb wzr, [x8, #0x3ef] */
        {0x0f5e74u, 0xffffffffu, 0xd503201fu},   /* nop */
        /* multithreaded world step deactivation counter (main+0x12644c) */
        {0x12644cu, 0xffffffffu, 0x394fbd0au},   /* ldrb w10, [x8, #0x3ef] */
        {0x126450u, 0xffffffffu, 0x11000549u},   /* add  w9, w10, #1 */
        {0x126454u, 0xffffffffu, 0x1100154au},   /* add  w10, w10, #5 */
        {0x126458u, 0xffffffffu, 0x390fbd09u},   /* strb w9, [x8, #0x3ef] */
        {0x12645cu, 0xffffffffu, 0x1200094au},   /* and  w10, w10, #7 */
        {0x126460u, 0xff00001fu, 0x3500000au},   /* cbnz w10, ... */
        {0x126484u, 0xffffffffu, 0x12000d29u},   /* and  w9, w9, #0xf */
        {0x126488u, 0xff00001fu, 0x35000009u},   /* cbnz w9, <skip> */
        {0x12649cu, 0xffffffffu, 0x390fbd1fu},   /* strb wzr, [x8, #0x3ef] */
        {0x1264a0u, 0xffffffffu, 0xf9400a60u},   /* ldr  x0, [x19, #0x10] */
        /* unconstrained body deactivation check counter (main+0x11f95c) */
        {0x11f95cu, 0xffffffffu, 0x39403688u},   /* ldrb w8, [x20, #0xd] */
        {0x11f960u, 0xffffffffu, 0x11000508u},   /* add  w8, w8, #1 */
        {0x11f964u, 0xffffffffu, 0x39003688u},   /* strb w8, [x20, #0xd] */
        {0x11f968u, 0xffffffffu, 0x12000509u},   /* and  w9, w8, #3 */
        {0x11f96cu, 0xff00001fu, 0x35000009u},   /* cbnz w9, <skip> */
        {0x11f970u, 0xffffffffu, 0x12000d09u},   /* and  w9, w8, #0xf */
        {0x11f974u, 0xff00001fu, 0x34000009u},   /* cbz  w9, ... */
        {0x11f978u, 0xffffffffu, 0xaa1f03e8u},   /* mov  x8, xzr */
        /* constrained body deactivation check counter (main+0x1207cc) */
        {0x1207ccu, 0xffffffffu, 0x39403748u},   /* ldrb w8, [x26, #0xd] */
        {0x1207d0u, 0xffffffffu, 0x11000508u},   /* add  w8, w8, #1 */
        {0x1207d4u, 0xffffffffu, 0x39003748u},   /* strb w8, [x26, #0xd] */
        {0x1207d8u, 0xffffffffu, 0x12000509u},   /* and  w9, w8, #3 */
        {0x1207dcu, 0xff00001fu, 0x35000009u},   /* cbnz w9, <skip> */
        {0x1207e0u, 0xffffffffu, 0x12000d09u},   /* and  w9, w8, #0xf */
        {0x1207e4u, 0xff00001fu, 0x34000009u},   /* cbz  w9, ... */
        {0x1207e8u, 0xffffffffu, 0xaa1f03e8u},   /* mov  x8, xzr */
    };
    for (size_t i = 0; i < sizeof check / sizeof *check; i++) {
        uint32_t w; memcpy(&w, m->base + check[i].off, 4);
        if ((w & check[i].mask) != check[i].expected) {
            fprintf(stderr, "[botw] phys deactivation main+%#x: found %08x expected %08x (mask %08x)\n",
                    check[i].off, w, check[i].expected, check[i].mask);
            runtime_fail("Havok deactivation pacing requires the 1.9.0 simulation instructions");
        }
    }
    const uint64_t total = 0x100u;   /* +0x00/+0x30: two 40-byte world veneers; +0x60/+0xb0: two 80-byte body veneers */
    if (stub + total > ((m->text_end + 0xfff) & ~0xfffULL)) runtime_fail("phys deactivation veneer layout");
    for (size_t i = 0; i < total; i++) if (m->base[stub + i]) runtime_fail("phys deactivation veneer padding not empty");
    const uint8_t *slot_mem = (const uint8_t *)(uintptr_t)(page + 0x80);   /* BOTW_PHYS_TICK_TABLE */
    _Static_assert(BOTW_PHYS_TICK_TABLE == 0x80, "data page +0x80 is the Havok deactivation tick table");
    for (size_t i = 0; i < BOTW_PHYS_WORLDS * sizeof(BotwPhysTickSlot); i++)
        if (slot_mem[i]) runtime_fail("phys deactivation data-page table not empty");

    g_botw_phys_step_data = frame_step_data;
    g_botw_phys_table = (BotwPhysTickSlot *)(uintptr_t)(page + 0x80);
    botw_phys_tick_reset();
    g_botw_phys_tick_fn = runtime_hle_wrap_named((void *)botw_phys_tick, "botw_phys_tick");
    const uint64_t tramp = (uintptr_t)botw_phys_tick_trampoline;

    const uint32_t world_sites[2] = {WORLD_ST, WORLD_MT};
    const uint64_t world_stubs[2] = {stub + 0x00u, stub + 0x30u};
    for (int s = 0; s < 2; s++) {
        uint32_t cbnz_w; memcpy(&cbnz_w, m->base + world_sites[s] + 0x3cu, 4);
        uint64_t skip = decode_cbnz_w9(cbnz_w, world_sites[s] + 0x3cu);
        const uint64_t v = world_stubs[s];
        const uint32_t veneer[10] = {
            0xa9bf7bf0u,                                 /* stp  x16, x30, [sp, #-16]! */
            0x580000f0u,                                 /* ldr  x16, .+28 */
            0xd63f0200u,                                 /* blr  x16 */
            0xa8c17bf0u,                                 /* ldp  x16, x30, [sp], #16 */
            0x35000049u,                                 /* cbnz w9, .+8 */
            branch_to(v + 20, skip),                     /* b    <skip> */
            0x394fbd0au,                                 /* ldrb w10, [x8, #0x3ef] */
            branch_to(v + 28, world_sites[s] + 4),       /* b    <site + 4> */
            (uint32_t)tramp,
            (uint32_t)(tramp >> 32),
        };
        put_words(m, v, veneer, 10, "phys deactivation world veneer");
        put_word(m, world_sites[s], branch_to(world_sites[s], v), "phys deactivation world");
    }

    const struct { uint32_t site, orig_ldrb; uint64_t v; } body_sites[2] = {
        {BODY_FREE, 0x39403688u, stub + 0x60u},
        {BODY_CONSTR, 0x39403748u, stub + 0xb0u},
    };
    for (int s = 0; s < 2; s++) {
        uint32_t cbnz_w; memcpy(&cbnz_w, m->base + body_sites[s].site + 0x10u, 4);
        uint64_t skip = decode_cbnz_w9(cbnz_w, body_sites[s].site + 0x10u);
        uint32_t info; memcpy(&info, m->base + body_sites[s].site + 0xc0u, 4);
        if ((info & 0xffe00c1fu) != 0xf840000du && (info & 0xffc0001fu) != 0xf940000du) {
            fprintf(stderr, "[botw] phys deactivation main+%#x: unexpected solver-info load %08x\n",
                    body_sites[s].site + 0xc0u, info);
            runtime_fail("Havok deactivation pacing requires the 1.9.0 solver-info load");
        }
        const uint32_t load_x8 = (info & ~0x1fu) | 8u;   /* ldur/ldr x8, [x29/sp, #...] */
        const uint64_t v = body_sites[s].v;
        const uint32_t veneer[20] = {
            load_x8,                                     /* ldur/ldr x8, [x29/sp, #...] (hkpSolverInfo *) */
            0xa9bf2feau,                                 /* stp  x10, x11, [sp, #-16]! */
            adrp_reg(9, (uintptr_t)m->base + v + 8, page),
            0x91020129u,                                 /* add  x9, x9, #0x80 (BOTW_PHYS_TICK_TABLE) */
            0x5280010bu,                                 /* mov  w11, #8       (BOTW_PHYS_WORLDS) */
            0xf940012au,                                 /* loop: ldr x10, [x9] */
            0xb400016au,                                 /* cbz  x10, run_check (+44) */
            0xcb08014au,                                 /* sub  x10, x10, x8 */
            0xb40000aau,                                 /* cbz  x10, found     (+20) */
            0x91004129u,                                 /* add  x9, x9, #16 */
            0x5100056bu,                                 /* sub  w11, w11, #1 */
            0x35ffff4bu,                                 /* cbnz w11, loop      (-24) */
            0x14000005u,                                 /* b    run_check      (+20) */
            0xb940092au,                                 /* found: ldr w10, [x9, #8] */
            0x3500006au,                                 /* cbnz w10, run_check (+12) */
            0xa8c12feau,                                 /* ldp  x10, x11, [sp], #16 */
            branch_to(v + 64, skip),                     /* b    <skip> */
            0xa8c12feau,                                 /* run_check: ldp x10, x11, [sp], #16 */
            body_sites[s].orig_ldrb,                     /* ldrb w8, [x20/x26, #0xd] */
            branch_to(v + 76, body_sites[s].site + 4),   /* b    <site + 4> */
        };
        put_words(m, v, veneer, 20, "phys deactivation body veneer");
        put_word(m, body_sites[s].site, branch_to(body_sites[s].site, v), "phys deactivation body");
    }
    fprintf(stderr, "[botw] Havok deactivation paced at 30 fps console steps, slow-body damping and sleep speed scaled to the step (veneers +%#llx..+%#llx; TOTK_PHYS_TICK=0: as shipped)\n",
            (unsigned long long)stub, (unsigned long long)(stub + total));
}
static void patch_realtime(Module *m) {
    uint64_t data_off = (m->file_size + 0x3fff) & ~0x3fffULL;
    if (data_off + 0x4000 != m->size || data_off & 0xfff) runtime_fail("real-time frame-step page layout");
    static const struct { uint32_t off, original; } check[] = {
        {0x151d484u, 0x1e202020u}, {0x151d488u, 0x3900a268u}, {0x151d48cu, 0x54000040u}, {0x151d490u, 0xbd003e61u},
        {0x125f114u, 0x97cc9001u}, {0x125f118u, 0x1e230000u}, {0x125f11cu, 0x1e2c1001u}, {0x125f120u, 0xd0002208u},
        {0x125f124u, 0xbd42d662u}, {0x125f128u, 0x1e210800u}, {0x125f12cu, 0xbd417101u}, {0x125f130u, 0x1e210801u},
        {0x1280ec8u, 0x97cc0894u}, {0x1280eccu, 0x1e230000u}, {0x1280ed0u, 0xf0005db3u}, {0x1280ed4u, 0x9112e273u},
        {0x1280ed8u, 0x1e2c1001u}, {0x1280edcu, 0x2a1f03e0u}, {0x1280ee0u, 0xf9400268u}, {0x1280ee4u, 0x1e210800u},
        {0x1280ee8u, 0xbd0b2100u},
        {0x1281064u, 0x97cc6dc9u}, {0x1281068u, 0xf94002a0u}, {0x128106cu, 0x1e204009u}, {0x1281070u, 0x97ccd7ceu},
        {0x1281080u, 0x1e204121u}, {0x1281084u, 0x940bba19u},
    };
    for (size_t i = 0; !CODE_PATCHED_AT_BUILD && i < sizeof check / sizeof *check; i++) {
        uint32_t w; memcpy(&w, m->base + check[i].off, 4);
        if (w != check[i].original) {
            fprintf(stderr, "[botw] real-time frame step main+%#x: found %08x expected %08x\n", check[i].off, w, check[i].original);
            runtime_fail("real-time frame step requires the 1.9.0 VFR::calc instructions");
        }
    }
    const uint64_t page = (uintptr_t)m->base + data_off;
    const struct { uint32_t off, word; } put[] = {
        {0x151d484u, adrp_reg(9, (uintptr_t)m->base + 0x151d484, page)}, {0x151d48cu, 0xbd400121u},   /* ldr s1, [x9] */
        {0x125f118u, adrp_reg(8, (uintptr_t)m->base + 0x125f118, page)}, {0x125f11cu, 0xbd400100u},   /* ldr s0, [x8] */
        {0x125f128u, 0xd503201fu},
        {0x1280eccu, adrp_reg(9, (uintptr_t)m->base + 0x1280ecc, page)}, {0x1280ee4u, 0xbd400120u},   /* ldr s0, [x9] */
        {0x128106cu, 0x1e2e1009u},   /* fmov s9, #1.0: six physics substeps per frame at any frame rate */
    };
    for (size_t i = 0; i < sizeof put / sizeof *put; i++) put_word(m, put[i].off, put[i].word, "real-time step");
    frame_step_main = m->base;
    frame_step_data = (_Atomic uint64_t *)(void *)(m->base + data_off);
    atomic_store(frame_step_data, frame_step_bits(1.0f / 30.0f));
    fprintf(stderr, "[botw] real-time frame step: the VFR ratio, one interval-stepped fade and the UI animation step follow the measured frame time, physics keeps six substeps a frame "
                    "(%zu instructions, %zu verified); initial 33.33 ms, sampled at each present (TOTK_REALTIME=0: as shipped)\n",
            sizeof put / sizeof *put, sizeof check / sizeof *check);
    patch_pad_repeat(m, page);
    patch_sound_frame(m, page, ((m->text_end + 15) & ~15ULL) + 0x360);   /* past the moving platforms' (+0x300, 14 words) and the arrows' (+0x340, 5) veneers */
    patch_blend_first_step(m, ((m->text_end + 15) & ~15ULL) + 80);   /* after the FOV stub (+32, 11 words) */
    patch_kf_angle(m, ((m->text_end + 15) & ~15ULL) + 0x300);        /* past the VR and heap veneers (+0x80..+0x158) */
    patch_arrow_gravity(m, page, ((m->text_end + 15) & ~15ULL) + 0x340);   /* after the moving platforms' veneer (14 words) */
    patch_phys_tick(m, page, ((m->text_end + 15) & ~15ULL) + 0x160);       /* +0x160..+0x260: past VR/heap (+0x80..+0x158), before kf_angle (+0x300) */
    patch_emit_wait(m, page, ((m->text_end + 15) & ~15ULL) + 0x260);   /* +0x260..+0x288: after the physics veneers, before the moving platforms' (+0x300) */
}
#endif
/* Diagnostics (TOTK_JQ_CHECK=1): random crashes look like one job run twice (two threads in the same skinning job, a list
   item consumed twice). brk instructions replace a few instructions of sead::JobQueue::run (main+0x12c0dc0) and of the
   worker manager's wake (main+0x13a0150) and sync (main+0x13a03d0); the SIGTRAP handler (loader.c crash -> botw_jq_hook)
   does the replaced instruction and checks:
   - TAKE / DONE (job load, the instruction after its invoke): an index past the queue's count or total, and a job another
     thread is running at the same time;
   - SYNC_PRE / SYNC_POST (around the wait on a worker's idle event): the wait returning while that worker still runs a
     queue, with the event's state before the wait (2 = already signaled: a stale signal; 1 = woken while busy);
   - SYNC_END: any worker still busy or with queues in its ring when the sync returns (the assertion the release build
     compiled out: its loads of each worker's status are still there);
   - WAKE_SKIP: a worker with an empty ring whose idle event the wake leaves alone while that worker runs a queue. */
#include <mach/mach_time.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ucontext.h>
uint32_t runtime_thread_current_handle(void);
enum { JQ_TAKE, JQ_DONE, SYNC_PRE, SYNC_POST, SYNC_END, WAKE_SKIP, JQ_SITES };
static const struct { uint32_t off, word; const char *what; } g_jq_site[JQ_SITES] = {
    {0x12c1010u, 0xf8686920u, "job load (ldr x0, [x9, x8])"},
    {0x12c1020u, 0x9100075au, "after a job (add x26, x26, #1)"},
    {0x13a0438u, 0xaa1403e0u, "sync: before the idle wait (mov x0, x20)"},
    {0x13a0440u, 0x3607ff20u, "sync: after the idle wait (tbz w0, #0)"},
    {0x13a0508u, 0xb9009a7fu, "sync: end (str wzr, [x19, #0x98])"},
    {0x13a0378u, 0x34000169u, "wake: ring check (cbz w9)"},
};
static uint8_t *g_jq_main; static int g_jq_on;
static struct { _Atomic uint64_t thread, job, jq, since; _Atomic uint32_t index, handle; } g_jq_run[64];
static _Atomic uint64_t g_jq_n, g_jq_bad, g_jq_dup, g_sync_waits, g_sync_busy, g_sync_end_busy, g_wake_skip_busy;
static struct { uint32_t state, status, ring; uint64_t jq; } g_pre[64];   /* per thread slot (no __thread: its first use may allocate) */
/* Exclusive loads with acquire (TOTK_EXCL_ACQUIRE, botw.md): sead's spin locks in this game take the lock with a plain
   ldxr / stxr and only put a dmb ish before the release, so nothing orders the loads inside the critical section after the
   lock is taken. The ARMv8 model lets such a load be satisfied before the ldxr observes the lock free (a control dependency
   does not order loads); the Switch's Cortex-A57 rarely does it, Apple's cores do: two threads read the same "next job"
   index of a sead::JobQueue a few microseconds apart and run the same job twice (TOTK_JQ_CHECK). Every plain ldxr / ldxp
   that opens a real exclusive window (a store-exclusive on the same base register within 16 instructions) gets the acquire
   bit (ldaxr / ldaxp): one bit, the same registers and size, only stronger ordering. */
static int excl_ld(uint32_t w) { return (w & 0x3ffffc00u) == 0x085f7c00u || (w & 0xbfff8000u) == 0x887f0000u; }   /* ldxr{b,h} / ldxp */
static int excl_st(uint32_t w) { return (w & 0x3fe07c00u) == 0x08007c00u || (w & 0xbfe00000u) == 0x88200000u; }   /* st{l}xr{b,h} / st{l}xp */
static unsigned excl_acquire(uint8_t *code, size_t n, int write) {   /* write 0: only count what is left */
    unsigned done = 0; uint32_t *w = (uint32_t *)(void *)code; size_t words = n / 4;
    for (size_t i = 0; i < words; i++) {
        if (!excl_ld(w[i])) continue;
        uint32_t rn = (w[i] >> 5) & 31;
        for (size_t j = i + 1; j < words && j <= i + 16; j++) if (excl_st(w[j]) && ((w[j] >> 5) & 31) == rn) { if (write) w[i] |= 0x8000u; done++; break; }
    }
    return done;
}
/* Docked render size (TOTK_RENDER_RES=900: as shipped). The display-mode routine (main+0x1821644, run when the operation
   mode is set, before the render targets are made) stores the screen width 1920.0 and the render width 1600.0 as one
   pair (+0x1290 / +0x1294 of the graphics system); the renderer scales its targets by render / screen width, so docked
   play draws the scene at 1600x900 and upscales it into the 1920x1080 canvas. 1920.0 makes it native 1080p: every scene
   target is made at 1920x1080 (and 960x540 for the half-size ones; pass dumps 2026-10-20) at the same frame rate on the
   Great Plateau. Above the screen size the game fails to make its heaps, and a 2560x1440 screen needs larger heaps than
   the game asks for (PlacementMgr fails after a 320 MB render budget at main+0x1804c44): patch_output_res does it at start, with bigger heaps (1.6.0 and 1.9.0).
   main+0x1821674 movk x8, #0x44c8, lsl #48 (1600.0) -> movk x8, #0x44f0, lsl #48 (1920.0).
   1.9.0's display-mode routine is main+0x1266074 (a jump on the mode byte +0x11be; docked and mode 2 store the same pair
   to +0x1210 / +0x1214 and crop 1920x1080; handheld stores 1280.0 / 1280.0 and is left as shipped):
   main+0x12660c8 movk x8, #0x44c8, lsl #48 -> movk x8, #0x44f0, lsl #48. */
#ifdef GAME_BOTW160
enum { RENDER_MOVZ = 0x1821670, RENDER_MOVK = 0x1821674 };
#else
enum { RENDER_MOVZ = 0x12660bc, RENDER_MOVK = 0x12660c8 };
#endif
/* iOS (2026-11-01, user: "增加 原始模式 1600×900 → 1920×1080，保留 高清 1080p"; the iPad starts docked, the iPhone
   handheld): the code is patched at build time, so the docked pair comes from the data page after main (+16, the slot
   the Mac's output size uses; the phone has no output size): mov x8 / movk x8 become adrp x8, <data page> / ldr x8,
   [x8, #16], as patch_output_res does, and the start writes {1920.0, render width} there. TOTK_BOTW_SCENE (the Settings
   pane's docked scene, ios/tools/build_ipa.py botw_pane) 1920x1080: HD, the scene at the canvas size; otherwise the
   Switch's own 1600x900 scene, which the game upscales into the 1920x1080 canvas. Handheld play does not read the pair. */
static uint64_t output_floats(unsigned screen, unsigned render);   /* {screen, render width} as two floats */
static int phone_scene_hd(void) { const char *e = getenv("TOTK_BOTW_SCENE"); return e && !strcmp(e, "1920x1080"); }
/* The custom scene size (user 2026-11-17: the pane's TOTK_RENDER_RES, handed over only while "Use custom settings" is on;
   ios/tools/build_ipa.py botw_pane, ios/Sources/settings_map.c): its width in the mode whose canvas is canvas_w wide (docked
   1920, handheld 1280); 0 keeps the presets' scene. A size above that canvas is held at the canvas: above it the game cannot
   make its heaps (patch_render_1080), so 1600x900 and 1920x1080 are docked sizes and handheld plays them at 1280x720
   (user 2026-11-17: the list stays open for faster iPads and iPhones). Lower sizes cost the GPU less, for heat and battery;
   MetalFX's scene upscale (TOTK_MFX_UPSCALE) can then replace the game's own upscale into the canvas. Read at start, before
   the first display-mode run. */
static unsigned phone_scene_custom(unsigned canvas_w) {
    static const struct { const char *size; unsigned width; } sizes[] = {
        {"1920x1080", 1920}, {"1600x900", 1600}, {"1280x720", 1280}, {"960x540", 960}, {"800x450", 800}, {"640x360", 640}};
    const char *e = getenv("TOTK_RENDER_RES");
    if (!e || !*e) return 0;
    for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        if (strcmp(e, sizes[i].size)) continue;
        if (sizes[i].width <= canvas_w) return sizes[i].width;
        fprintf(stderr, "[botw] scene %s is above this mode's %ux%u canvas; %ux%u here\n", e, canvas_w, canvas_w * 9 / 16, canvas_w, canvas_w * 9 / 16);
        return canvas_w;
    }
    fprintf(stderr, "[botw] scene %s is not one of the pane's sizes (1920x1080 to 640x360); the presets' scene\n", e);
    return 0;
}
static void patch_render_phone(Module *m) {
    uint64_t data_off = (m->file_size + 0x3fff) & ~0x3fffULL;
    if (data_off + 0x4000 != m->size) runtime_fail("the docked scene size: no data page after the main module");
    const uint64_t page = (uintptr_t)m->base + data_off;
    put_word(m, RENDER_MOVZ, adrp_reg(8, (uintptr_t)m->base + RENDER_MOVZ, page), "docked render size");   /* adrp x8, page */
    put_word(m, RENDER_MOVK, 0xf9400908u, "docked render size");   /* ldr x8, [x8, #16]: {screen, render width} */
    const unsigned custom = phone_scene_custom(1920), render = custom ? custom : phone_scene_hd() ? 1920 : 1600;
    atomic_store((_Atomic uint64_t *)(void *)(page + 16), output_floats(1920, render));
    fprintf(stderr, "[botw] docked render size %ux%u into the 1920x1080 canvas (%s)\n", render, render * 9 / 16,
            custom ? "custom; TOTK_RENDER_RES" : render == 1920 ? "HD; TOTK_BOTW_SCENE" : "as on the Switch; TOTK_BOTW_SCENE");
}
static void patch_render_1080(Module *m) {
    const char *e = getenv("TOTK_RENDER_RES");
    if (!ios_code() && e && !strcmp(e, "900")) { fprintf(stderr, "[botw] docked render size 1600x900, as shipped (TOTK_RENDER_RES=900)\n"); return; }
    static const struct { uint32_t off, original; } check[] = {
#ifdef GAME_BOTW160
        {0x1821670u, 0xd2a89e08u}, {0x1821674u, 0xf2e89908u}, {0x1821678u, 0xf9094b88u},
#else   /* mov x8, #0x44f00000 / mov x2, sp / mov w1, wzr / movk / str x8, [x19, #0x1210] */
        {0x12660bcu, 0xd2a89e08u}, {0x12660c0u, 0x910003e2u}, {0x12660c4u, 0x2a1f03e1u}, {0x12660c8u, 0xf2e89908u},
        {0x12660ccu, 0xf9090a68u},
#endif
    };
    for (size_t i = 0; !CODE_PATCHED_AT_BUILD && i < sizeof check / sizeof *check; i++) {
        uint32_t w; memcpy(&w, m->base + check[i].off, 4);
        if (w != check[i].original) {
            fprintf(stderr, "[botw] render size main+%#x: found %08x expected %08x\n", check[i].off, w, check[i].original);
            runtime_fail("1080p render size requires the " TOTK_GAME_VERSION " display-mode instructions");
        }
    }
    if (ios_code()) { patch_render_phone(m); return; }
    const uint32_t movk = 0xf2e89e08u;   /* movk x8, #0x44f0, lsl #48 */
    put_word(m, RENDER_MOVK, movk, "docked render size");
    fprintf(stderr, "[botw] docked render size 1920x1080 (shipped: 1600x900; TOTK_RENDER_RES=900 keeps it)\n");
}
#ifdef GAME_BOTW190
/* Native size, 1.9.0: the sizes and heaps for patch_output_res (the output-size block after the JQ diagnostics, shared
   with 1.6.0; the settings panel switches the size in play). The docked canvas size is a static {1920, 1080} (main+0x1e43dc0) set by
   three guarded inits (two in nnMain, one in its getter main+0x1261880); nnMain hands it to the graphics init and
   main+0x12616d4 makes the graphics system (and the swapchain) from it, so the inits write the largest size of the session.
   Heaps (Kakariko runs, 2026-10-22): the "GraphicsSystem" heap (48 MiB) holds the swapchain pool, 30 MiB at 2K; the
   graphics system's GPU heap (115 MiB) ran out of texture slots during the save load (null read at main+0xed7128); and a
   bigger GPU heap then left too little for the 328 MiB PlacementMgr heap (its size at main+0x153da3c), which "OpenWorldStage" takes
   from what RootHeap has left. RootHeap has a fixed 3088 MiB (nnMain), inside the 3120 MiB memory heap of
   nninitStartup. So: 80 MiB display heap, 192 MiB GPU heap, and memory and root heaps 512 MiB bigger (128 MiB was
   enough at Kakariko; the rest is headroom for the heaps that take what RootHeap has left; runtime_output_res_extra_bytes
   adds it to the application pool). Peak footprint 3172 MiB (1080p: 3058). */
/* Sizes: TOTK_OUTPUT_RES=screen takes the largest 16:9 size of the main display's native mode (not a fixed size: the Mac
   screen's largest resolution at 16:9); 1440p is 2560x1440 and 1080p the game's own size; <w>x<h> takes one 16:9 size directly, fixed (for tests). A size is 16k x 9k with
   k a multiple of 8 (both sides multiples of 8, the sizes that were tested),
   above 1920x1080 and at most 5120x2880 (native 5K). At 4K the memory heap is 4080 MiB;
   above 4 GiB, guarded 64-bit heap veneers replace the original 32-bit moves. The host heap cap follows the application pool (services.c HEAP_CAP). This Mac's 3456x2234 panel gives 3456x1944; 2560x1664 gives 2560x1440; 3024x1964 gives 2944x1656. The heaps
   go through the two tested sizes (2560x1440: display 80, GPU 192 MiB, memory and root heaps +512 MiB; 3456x1944: 112,
   352, +768, soaked 10 min at Kakariko; 3840x2160: 112, 448, +960, Kakariko 2026-11-01, peak footprint 5298 MiB) and
   stay at the 2K values below 2K.
   The GPU heap is larger than that since 2026-12-17: the render targets of one frame come from it, and opening the scope
   at 2560x1440 asks for one more the size of the scene (gfx::IDAnalyzer, 14 MiB in one piece). Measured there, one save:
   160 MiB read the null pointer at main+0xed7128 and 192 did not; with the 2048 shadow map 176 did and 192 did not. So
   192 left next to nothing for a busier frame (five reports of one player: 451, 452, 526, 527, 542). It now keeps the
   game's own ratio of heap to scene, 115 MiB for 1600x900: 304 MiB at 2560x1440 (1.6.0 gives its render targets 320
   there, the Nintendo Switch 2 Edition 460), 544 at 3456x1944, 672 at 4K, 1184 at 5K; the heaps around it grow by the
   same. Address space until the game draws into it. */
enum { NATIVE_K_MAX = 320 };   /* 5120x2880: native 5K; startup/root heaps use 64-bit veneers above 4 GiB */
static int native_k_from_screen(unsigned w, unsigned h) {   /* 0 = 1920x1080 or less: the shipped canvas */
    unsigned k = w / 16 < h / 9 ? w / 16 : h / 9;
    k &= ~7u;
    if (k > NATIVE_K_MAX) k = NATIVE_K_MAX;
    return k > 120 ? (int)k : 0;
}
static int native_k_parse(const char *e) {   /* -1 = not a size this mode takes */
    unsigned w, h; char end;
    if (sscanf(e, "%ux%u%c", &w, &h, &end) != 2 || w % 128 || w / 16 * 9 != h || w / 16 <= 120 || w / 16 > NATIVE_K_MAX) return -1;
    return (int)(w / 16);
}
#if TARGET_OS_IPHONE
static void native_screen_pixels(unsigned *w, unsigned *h) { *w = *h = 0; }   /* the phone never asks: output_parse stops first */
#else
#include <CoreGraphics/CoreGraphics.h>
static void native_screen_pixels(unsigned *w, unsigned *h) {   /* the main display's native mode, else its current mode */
    CGDirectDisplayID d = CGMainDisplayID(); *w = *h = 0;
    const void *key[] = {kCGDisplayShowDuplicateLowResolutionModes}, *val[] = {kCFBooleanTrue};
    CFDictionaryRef opt = CFDictionaryCreate(NULL, key, val, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFArrayRef modes = CGDisplayCopyAllDisplayModes(d, opt);
    for (CFIndex i = 0; modes && i < CFArrayGetCount(modes); i++) {
        CGDisplayModeRef mode = (CGDisplayModeRef)CFArrayGetValueAtIndex(modes, i);
        unsigned mw = (unsigned)CGDisplayModeGetPixelWidth(mode), mh = (unsigned)CGDisplayModeGetPixelHeight(mode);
        if (CGDisplayModeGetIOFlags(mode) & 0x02000000u && (uint64_t)mw * mh > (uint64_t)*w * *h) { *w = mw; *h = mh; }   /* kDisplayModeNativeFlag */
    }
    if (modes) CFRelease(modes);
    if (opt) CFRelease(opt);
    if (!*w) { CGDisplayModeRef cur = CGDisplayCopyDisplayMode(d); if (cur) { *w = (unsigned)CGDisplayModeGetPixelWidth(cur); *h = (unsigned)CGDisplayModeGetPixelHeight(cur); CGDisplayModeRelease(cur); } }
}
#endif
static int shadow_res_on(void);   /* the 2048 sun shadow map, below */
static unsigned native_round_up(double mib, unsigned step) { return (unsigned)ceil(mib / step) * step; }
static void native_heaps(int k, unsigned *display_mib, unsigned *gpu_mib, unsigned *extra_mib) {
    double px = 144.0 * k * k, f = (px - 2560.0 * 1440) / (3456.0 * 1944 - 2560.0 * 1440);
    if (f < 0) f = 0;
    *display_mib = native_round_up(48 + 2 * px * 4 / (1 << 20), 16);   /* the swapchain pool: two 4-byte canvases */
    unsigned least = native_round_up(192 + 160 * f, 16);   /* what the size was until 2026-12-17; extra_mib was measured with it */
    *gpu_mib = native_round_up(115.0 * px / (1600 * 900), 16);   /* the game's own ratio: 115 MiB for its 1600x900 scene */
    if (*gpu_mib < least) *gpu_mib = least;
    if (shadow_res_on()) *gpu_mib += SHADOW_RES_HEAP_MIB;
    *extra_mib = native_round_up(512 + 256 * f, 64) + (*gpu_mib - least);
}
enum { NK_CANVAS_W, NK_CANVAS_H, NK_FLOAT_W, NK_DISPLAY_HEAP, NK_GPU_HEAP, NK_MEMORY_HEAP, NK_ROOT_HEAP };
static uint32_t native_word(uint32_t original, int kind, int k) {   /* the same movz / movk with a new 16-bit immediate */
    unsigned display, gpu, extra, imm = 0; native_heaps(k, &display, &gpu, &extra);
    float wf = 16.0f * k; uint32_t wbits; memcpy(&wbits, &wf, 4);
    switch (kind) {
    case NK_CANVAS_W: imm = 16u * k; break;
    case NK_CANVAS_H: imm = 9u * k; break;
    case NK_FLOAT_W: imm = wbits >> 16; break;
    case NK_DISPLAY_HEAP: imm = display << 4; break;   /* mov w, #(MiB << 20): the immediate is in 64 KiB */
    case NK_GPU_HEAP: imm = gpu << 4; break;
    case NK_MEMORY_HEAP: imm = 0xc300u + (extra << 4); break;   /* 3120 MiB + extra */
    case NK_ROOT_HEAP: imm = 0xc100u + (extra << 4); break;     /* 3088 MiB + extra */
    }
    return (original & ~(0xffffu << 5)) | (imm & 0xffffu) << 5;
}
#endif
/* The phone's render size (user 2026-10-23: "内部960×540，输出 用默认 放大机制"): the iPhone / iPad runs the handheld
   mode, whose branch of the 1.6.0 display-mode routine (jump table at main+0x26164f8: mode 1 -> main+0x18216c8) stores
   the screen width 1280.0 and the render width 1280.0 as one pair:
     main+0x18216c8  mov x8, #0x44a00000              (1280.0, the screen)
     main+0x18216cc  movk x8, #0x44a0, lsl #48        (1280.0, the render width; the first patch made it 960.0, now both words load the pair, below)
   The renderer scales its targets by render / screen width, as docked play does at 1600 / 1920, so the scene is drawn at
   960x540 and the game's own upscale draws it into the 1280x720 canvas (MetalFX replaces it on the phone only with the
   pane's custom switch and MetalFX row on: totk_mfx_up.m mfxup_enabled, TOTK_MFX_UPSCALE).
   1.9.0: the display-mode routine main+0x1266074 jumps by a byte table (main+0x1725916, base main+0x12660bc): mode 1 ->
   main+0x1266114, the same pair (str x8, [x19, #0x1210]); mode 3 (VR) computes its own and is left alone:
     main+0x1266114  mov x8, #0x44a00000
     main+0x1266118  movk x8, #0x44a0, lsl #48        (likewise: the pair from the data page, below)
   (its dynamic-resolution scale, main+0x12661e8, divides the render width +0x1214 by 1280.0 in handheld: 0.75).
   The pair comes from the data page after main (+0x28; +16 is the docked pair, +0x20 the ultrawide word), as the docked
   one does (patch_render_phone): mov x8 / movk x8 become adrp x8, <data page> / ldr x8, [x8, #0x28], and the start writes
   {1280.0, render width} there: 960.0, or the custom scene's width (phone_scene_custom; user 2026-11-17). */
#ifdef GAME_BOTW160
enum { PHONE_RENDER = 0x18216c8u, PHONE_RENDER_STR = 0xf9094b88u };   /* str x8, [x28, #0x1290] */
#else
enum { PHONE_RENDER = 0x1266114u, PHONE_RENDER_STR = 0xf9090a68u };   /* str x8, [x19, #0x1210] */
#endif
static void patch_phone_render(Module *m) {
    if (!ios_code()) return;
    const struct { uint32_t off, original; } check[] = {{PHONE_RENDER, 0xd2a89408u}, {PHONE_RENDER + 4, 0xf2e89408u}, {PHONE_RENDER + 8, PHONE_RENDER_STR}};
    for (size_t i = 0; !CODE_PATCHED_AT_BUILD && i < sizeof check / sizeof *check; i++) {
        uint32_t w; memcpy(&w, m->base + check[i].off, 4);
        if (w != check[i].original) {
            fprintf(stderr, "[botw] handheld render size main+%#x: found %08x expected %08x\n", check[i].off, w, check[i].original);
            runtime_fail("the phone's render size requires the " TOTK_GAME_VERSION " handheld display-mode instructions");
        }
    }
    uint64_t data_off = (m->file_size + 0x3fff) & ~0x3fffULL;
    if (data_off + 0x4000 != m->size) runtime_fail("the handheld scene size: no data page after the main module");
    const uint64_t page = (uintptr_t)m->base + data_off;
    put_word(m, PHONE_RENDER, adrp_reg(8, (uintptr_t)m->base + PHONE_RENDER, page), "handheld render size");   /* adrp x8, page */
    put_word(m, PHONE_RENDER + 4, 0xf9401508u, "handheld render size");   /* ldr x8, [x8, #0x28]: {screen, render width} */
    const unsigned custom = phone_scene_custom(1280), render = custom ? custom : 960;
    atomic_store((_Atomic uint64_t *)(void *)(page + 0x28), output_floats(1280, render));
    fprintf(stderr, "[botw] handheld render size %ux%u, the game's own upscale to the 1280x720 canvas (phone%s)\n", render, render * 9 / 16,
            custom ? "; custom, TOTK_RENDER_RES" : "");
}
#ifdef GAME_BOTW190
/* The sun shadow map at 2048 per cascade (botw_shadow_res.h): TOTK_SHADOW_RES=2048, or 2048 in shadows.txt (the settings
   panel's row), read once before the guest starts; Mac only (the phone's memory is tighter and it was not tried there),
   off by default. A value that is neither leaves the game's sizes and says so; a site that is not as shipped stops the
   game. */
static struct shadow_res_state g_shadow;
/* Read once, by whoever asks first: the heaps (native_heaps) are sized before the table is patched. They belong to the
   canvas patch, so with that off (TOTK_OUTPUT_RES=0) the larger map has no room and stays off. */
static int shadow_res_on(void) {
    static int read; if (read) return g_shadow.applied != 0;
    read = 1;
    if (ios_code()) return 0;
    char word[32];
    int have = runtime_setting_word("shadows.txt", word, sizeof word);
    g_shadow = shadow_res_start(getenv("TOTK_SHADOW_RES"), have ? word : NULL);
    if (g_shadow.applied && !runtime_output_res(NULL, NULL)) {
        g_shadow.applied = 0;
        fprintf(stderr, "[botw] sun shadow map as shipped: the 2048 one needs the larger heaps that TOTK_OUTPUT_RES=0 turns off\n");
    }
    return g_shadow.applied != 0;
}
static void patch_shadow_res(Module *m) {
    if (ios_code()) return;
    const char *env = getenv("TOTK_SHADOW_RES");
    shadow_res_on();
    if (g_shadow.bad && g_shadow.from == SHADOW_FROM_ENV) fprintf(stderr, "[botw] TOTK_SHADOW_RES=%s: not 0 or 2048; shadows as shipped\n", env);
    if (g_shadow.bad && g_shadow.from == SHADOW_FROM_FILE) fprintf(stderr, "[botw] shadows.txt: not off or 2048; shadows as shipped\n");
    if (!g_shadow.applied) { fprintf(stderr, "[botw] sun shadow map as shipped (480/720/720/896 per level; TOTK_SHADOW_RES=2048 or the settings panel for 2048)\n"); return; }
    uint32_t found = 0;
    int bad = shadow_res_apply(m->base, g_shadow.applied, &found);
    if (bad) {
        fprintf(stderr, "[botw] sun shadow size main+%#x: found %08x expected %08x\n", shadow_res_site[bad - 1].off, found, shadow_res_site[bad - 1].original);
        runtime_fail("the 2048 sun shadow map requires the " TOTK_GAME_VERSION " cascade size instructions");
    }
    fprintf(stderr, "[botw] sun shadow map 2048 per cascade (shipped 480/720/720/896; from %s)\n", g_shadow.from == SHADOW_FROM_ENV ? "TOTK_SHADOW_RES" : "shadows.txt");
}
int runtime_shadow_res_available(void) { return !ios_code(); }   /* the settings panel: where patch_shadow_res acts */
int runtime_shadow_res_locked(void) { return getenv("TOTK_SHADOW_RES") != NULL; }
int runtime_shadow_res_saved(void) { return g_shadow.saved; }
void runtime_shadow_res_save(int size) {   /* the settings panel: the next launch's choice; this run keeps its own */
    shadow_res_save(&g_shadow, size);
    runtime_setting_save("shadows.txt", g_shadow.saved ? "2048" : "off", "sun shadow size");
}
#endif
#ifdef GAME_BOTW190
/* The field of view (botw_fov.h): TOTK_FOV_SCALE=<K> first, else graphics-fov.txt (x100, the settings panel's row), read
   before the guest starts; the row changes it at once. Mac only. A value that is neither keeps 1x and says so; code that
   is not as shipped leaves the game's code and field of view, and the row unavailable, without stopping the game. */
static _Atomic uint32_t *g_fov_factor;
static const float *g_fov_game;
static double g_fov_k = 1;
static int g_fov_refused;
static void patch_fov(Module *m) {
    if (ios_code()) return;
    const char *env = getenv("TOTK_FOV_SCALE"); char word[32];
    if (env && *env) {
        double k = fov_parse_env(env);
        if (k) g_fov_k = k; else fprintf(stderr, "[botw] TOTK_FOV_SCALE=%s: not 0.5 to 2; the game's field of view\n", env);
    } else if (runtime_setting_word("graphics-fov.txt", word, sizeof word)) {
        int v = fov_parse_file(word);
        if (v > 0) g_fov_k = v / 100.0; else fprintf(stderr, "[botw] graphics-fov.txt: not 50 to 200; the game's field of view\n");
    }
    uint64_t data = (m->file_size + 0x3fff) & ~0x3fffULL; uint32_t found = 0;
    int bad = data + 0x4000 == m->size ? fov_apply(m->base, (uintptr_t)m->base, m->text_end, data, m->size, g_fov_k, &found) : -1;
    if (bad > 0) fprintf(stderr, "[botw] field of view main+%#x: found %08x expected %08x\n", fov_guard[bad - 1].off, found, fov_guard[bad - 1].original);
    if (bad) {
        g_fov_refused = 1;
        fprintf(stderr, "[botw] field of view as shipped: the camera code or its room is not as expected (the row unavailable)\n");
        return;
    }
    g_fov_factor = (_Atomic uint32_t *)(void *)(m->base + data + FOV_FACTOR_SLOT);
    g_fov_game = (const float *)(void *)(m->base + data + FOV_GAME_SLOT);
    fprintf(stderr, "[botw] field of view x%g (the main camera's vertical FOV at main+%#x), stub +%#llx\n", g_fov_k, FOV_SITE,
            (unsigned long long)fov_stub_at(m->text_end));
}
int runtime_fov_available(void) { return !ios_code() && !g_fov_refused; }   /* the settings panel: where patch_fov acts */
int runtime_fov_scale_locked(void) { const char *e = getenv("TOTK_FOV_SCALE"); return e && *e; }
double runtime_fov_scale(void) { return g_fov_k; }
void runtime_fov_scale_set(double k) {   /* the settings panel: at once (the camera update reads the factor every frame) */
    uint32_t bits;
    if (!fov_factor_bits(k, &bits)) { fprintf(stderr, "[botw] fovscale: x%g is not 0.5 to 2; x%g kept\n", k, g_fov_k); return; }
    g_fov_k = k;
    if (g_fov_factor) atomic_store(g_fov_factor, bits);
    float now = g_fov_game ? *(const volatile float *)g_fov_game : 0, f; memcpy(&f, &bits, 4);
    /* The game's FOV as the stub last kept it (before the factor), and what the stub then hands setFovy: computed from
       those two, not read back from the game. */
    fprintf(stderr, "[botw] fovscale: field of view x%g (the game's vertical FOV now %.1f degrees; %.1f with it, computed)\n", k,
            now * 57.29578f, fov_result(now, f) * 57.29578f);
}
#endif
#ifdef GAME_BOTW190
/* Breath of the Wild 1.9.0 RX-safe iOS build-time toggleable built-in cheats (botw190_ios_cheats.h):
   installed only during iOS export (TOTK_EXPORT_IOS) and verified on device (CODE_PATCHED_AT_BUILD), so macOS keeps
   its retail words untouched for runtime/cheats.c and TOTK_PCHTXT. Runtime toggling updates only the atomic 32-bit
   bitmask on the writable trailing data page (+0x60), never RX code pages. Default is 0 (all OFF). */
static _Atomic uint32_t *g_botw190_ios_cheats_slot;
static _Atomic uint32_t g_botw190_ios_cheats_supported;
static void patch_botw190_ios_cheats(Module *m) {
    if (!ios_code()) return;
    uint64_t data_off = (m->file_size + 0x3fff) & ~0x3fffULL;
    if (data_off + 0x4000 != m->size || (data_off & 0xfff) || ((uintptr_t)m->base & 0xfff))
        runtime_fail("botw190 iOS cheats: data page layout");
    uint32_t veneer[BOTW190_IOS_CHEATS_STUB_WORDS], branches[BOTW190_IOS_CHEATS_SITE_COUNT];
    if (!botw190_ios_cheats_build(m->text_end, data_off, veneer, branches))
        runtime_fail("botw190 iOS cheats: veneer layout or branch range");
    const uint64_t stub = botw190_ios_cheats_stub_at(m->text_end);
    for (unsigned i = 0; !CODE_PATCHED_AT_BUILD && i < BOTW190_IOS_CHEATS_SITE_COUNT; i++) {
        uint32_t have;
        memcpy(&have, m->base + botw190_ios_cheat_sites[i].off, 4);
        if (have != botw190_ios_cheat_sites[i].retail) {
            fprintf(stderr, "[botw] iOS cheat (%s) main+%#x: found %08x expected %08x\n",
                    botw190_ios_cheat_sites[i].name, botw190_ios_cheat_sites[i].off,
                    have, botw190_ios_cheat_sites[i].retail);
            runtime_fail("botw190 iOS cheats require the 1.9.0 retail instructions");
        }
    }
    for (unsigned i = 0; !CODE_PATCHED_AT_BUILD && i < BOTW190_IOS_CHEATS_STUB_BYTES; i++)
        if (m->base[stub + i]) runtime_fail("botw190 iOS cheats: veneer padding not empty");
    for (unsigned i = 0; !CODE_PATCHED_AT_BUILD && i < 4u; i++)
        if (m->base[data_off + BOTW190_IOS_CHEATS_SLOT + i]) runtime_fail("botw190 iOS cheats: data slot not empty");
    put_words(m, stub, veneer, BOTW190_IOS_CHEATS_STUB_WORDS, "botw190 iOS cheats veneer");
    for (unsigned i = 0; i < BOTW190_IOS_CHEATS_SITE_COUNT; i++)
        put_word(m, botw190_ios_cheat_sites[i].off, branches[i], "botw190 iOS cheats");
    g_botw190_ios_cheats_slot = (_Atomic uint32_t *)(void *)(m->base + data_off + BOTW190_IOS_CHEATS_SLOT);
    uint32_t initial = 0u;
    if (CODE_PATCHED_AT_BUILD) {
        const char *env = getenv("TOTK_BOTW_CHEATS");
        int bad = 0;
        botw190_ios_cheats_parse_env(env, &initial, &bad);
        if (bad) fprintf(stderr, "[botw] TOTK_BOTW_CHEATS=%s: invalid mask/names; all cheats off\n", env);
    }
    atomic_store_explicit(g_botw190_ios_cheats_slot, initial, memory_order_release);
    atomic_store_explicit(&g_botw190_ios_cheats_supported, BOTW190_IOS_CHEAT_ALL, memory_order_release);
    fprintf(stderr, "[botw] iOS built-in cheats: 4 cheats (7 RX-safe veneers at +%#llx, mask at data+%#x, initial %#x; TOTK_BOTW_CHEATS)\n",
            (unsigned long long)stub, BOTW190_IOS_CHEATS_SLOT, initial);
}
int runtime_botw190_ios_cheats_available(void) {
    return g_botw190_ios_cheats_slot != NULL && atomic_load_explicit(&g_botw190_ios_cheats_supported, memory_order_acquire) != 0u;
}
uint32_t runtime_botw190_ios_cheats_supported(void) {
    return atomic_load_explicit(&g_botw190_ios_cheats_supported, memory_order_acquire);
}
uint32_t runtime_botw190_ios_cheats_mask(void) {
    if (!g_botw190_ios_cheats_slot) return 0u;
    return atomic_load_explicit(g_botw190_ios_cheats_slot, memory_order_acquire);
}
int runtime_botw190_ios_cheat_set(uint32_t bits, int on) {
    uint32_t supported = atomic_load_explicit(&g_botw190_ios_cheats_supported, memory_order_acquire);
    if (!g_botw190_ios_cheats_slot || !bits || (bits & ~supported)) return 0;
    if (on) atomic_fetch_or_explicit(g_botw190_ios_cheats_slot, bits, memory_order_release);
    else atomic_fetch_and_explicit(g_botw190_ios_cheats_slot, ~bits, memory_order_release);
    return 1;
}
int runtime_botw190_ios_cheats_set_mask(uint32_t mask) {
    uint32_t supported = atomic_load_explicit(&g_botw190_ios_cheats_supported, memory_order_acquire);
    if (!g_botw190_ios_cheats_slot || (mask & ~supported)) return 0;
    atomic_store_explicit(g_botw190_ios_cheats_slot, mask, memory_order_release);
    return 1;
}
#endif
#ifdef GAME_BOTW
/* Font raster size, 1.9.0 and 1.6.0 (the owner, 2026-10-23: "patch the font size up by canvas height / 720"). The Chinese and Korean
   languages (region languages 13, 14, 15 and 17; the others use bitmap fonts, Font/Font_%s.bfarc) draw their text with
   nn::font scalable fonts, rasterized into a 2048x4096 glyph cache at the font size: 16-17 px menu glyphs, made for the
   1280x720 layout, so a 1944-pixel canvas magnified them 2.7x and the edges were soft. Three changes make the raster k =
   canvas height / 720 times finer and keep the drawn text at its shipped size, positions and line breaks:
   1. The font sizes. The font setup main+0x13e61fc picks the language's table through the relative words at
      main+0x1727e10 (language 16 points at the 13 table and is not used), and the font manager main+0xf6a3a4 makes one
      ScalableFont per 16-byte row: the font size at +8 (read at main+0xf6a4d4) and the face at +0xc. Each size becomes
      fs' = fs x k. Every metric of the font follows its size (main+0x2113c), and the glyph writer scales glyphs by text
      size / font width and height (CharWriter::SetFontSize, main+0x1f42c), so the size alone only makes the raster finer;
      but the game sets the text size from the font's own metrics in two places, which 2 and 3 correct.
   2. main+0x13ebfc4 sets each text box of a CJK font to layout size / reference size x the font's width and height. The
      reference table main+0x1d4dc20 {name, int width, int height} holds the bitmap fonts' sizes (Normal_00 31x39,
      NormalS_00 24x30, Caption_00 19x22, Special_00 92x110); main+0x13ec134 is its only reader. Its sizes become floats
      x fs' / fs, and the two scvtf that read them become nop and fmov: the text box gets the shipped size again. Only the
      fonts of the CJK font manager reach it, so the bitmap fonts of the other languages keep their sizes.
   3. The game's text box (main+0xf67b68) sets the width to the font width x the second value of its user data
      "TextScaleOn" (button prompts, the pick-up window, the pause menu's bonus info, ...), for any font. Its 10
      instructions at main+0xf67c04 now read the width through a float table on the data page (+0x1000, indexed by the
      font width): fs' gives fs back, every other width (the bitmap fonts: 14, 19, 24, 31, 50 and 92) stays. An fs' that
      would equal a bitmap width or another fs' steps one pixel up. TextBox::GetFont (main+0x31c24) is inlined to make
      room.
   The glyph cache (the owner, 2026-10-25: blank characters in a shrine title after long play). The CJK fonts share one
   nn::font TextureCache of 2048x4096 (InitializeArg at main+0x13e693c: mov x8, #0x800 / movk x8, #0x1000, lsl #32). It
   cuts rows of a power-of-two height from the glyph height (main+0x19344) and never frees a row; a glyph with no free
   slot in a row of its own height (main+0x184b0 finds none) goes to the not-plotted list (main+0x17fe0) and draws blank
   with its advance kept. At x2.70 the sizes 18 / 20 / 30 / 80 need rows of 64 / 64 / 128 / 256 instead of 32 / 32 / 32 /
   128, so the cache holds about 7x fewer glyphs. The height becomes 16384, and the font heap the cache texture comes
   from (main+0x13e629c: mov / movk w0) 0xd33333 -> 0x2533333: the 24 MiB the bigger texture adds, the same slack as
   shipped.
   The typing speed (2026-11-11: Master Kohga's entrance stopped on line C08-1). A text box that types its text (talk
   window, demo lines) gets a typewriter (made by main+0xf67e38 with the box's speed; fields +0x28 box, +0x40 speed, +0x54
   budget). Its update main+0xf55158 adds step x speed to the budget (main+0xf551fc) and shows a character when the budget
   covers its width: the font's GetCharWidth (vtable +0x80, raster pixels) plus the box's character space. At fs' every line
   typed fs' / fs times slower in frames (x2.70: C08-0 took 112 frames, not 82, and missed Kohga's animation trigger at frame
   100). The speed load main+0xf551e8 now calls a stub in the patch area's tail (after the rewriter's stubs, before the data
   page): speed x W / table[W], W = the box font's GetWidth (vtable +0x20) and the table of 3; a bitmap font gets x1.0. The
   pause and auto-advance tags count frames and are unchanged. 1.6.0: the update is main+0x134b100 and the speed load
   main+0x134b1b0 (into s2), the same fields; one stub serves both and returns the speed in s1 and s2.
   The sizes are for the largest canvas of the session (the swapchain size). Key 3 does not make the fonts again: a
   smaller canvas draws the bigger glyphs scaled down. TOTK_FONT_RES=0 keeps all of them as shipped.
   1.6.0 has the same code, compiled differently (the site addresses below, from the data and the code of both mains):
   the font setup is one function (main+0x18439fc lets languages 13, 14 and 15 through; 17 does not exist), adrp / add
   pairs at main+0x1844174 pick its three tables (main+0x2bfcec0, f00, f40) and its loop reads the rows inline; the
   reference table is main+0x2bfe430 (read at main+0x1a35774), and the TextScaleOn block is main+0x1366720. The glyph cache
   height is main+0x1843b54 (movk x9) and the font heap main+0x18439c0, the only matches of the 1.9.0 instruction pairs.
   Not done: TOTK (it may not have the issue). */
#ifdef GAME_BOTW190
static const struct { uint32_t off, original; } g_font_rel[] = {   /* the table of each language, relative to 0x1727e10 */
    {0x1727e10u, 0x006247a0u}, {0x1727e14u, 0x006247e0u}, {0x1727e18u, 0x00624820u}, {0x1727e1cu, 0x006247a0u},
    {0x1727e20u, 0x00624860u},
};
static const struct { uint32_t off, original; } g_font_row[] = {   /* {size at +8, face at +0xc} of the 4 rows per table */
    {0x1d4c5b8u, 80}, {0x1d4c5bcu, 0}, {0x1d4c5c8u, 18}, {0x1d4c5ccu, 1}, {0x1d4c5d8u, 20}, {0x1d4c5dcu, 2}, {0x1d4c5e8u, 30}, {0x1d4c5ecu, 3},
    {0x1d4c5f8u, 80}, {0x1d4c5fcu, 0}, {0x1d4c608u, 18}, {0x1d4c60cu, 1}, {0x1d4c618u, 20}, {0x1d4c61cu, 2}, {0x1d4c628u, 30}, {0x1d4c62cu, 3},
    {0x1d4c638u, 80}, {0x1d4c63cu, 0}, {0x1d4c648u, 18}, {0x1d4c64cu, 1}, {0x1d4c658u, 20}, {0x1d4c65cu, 2}, {0x1d4c668u, 30}, {0x1d4c66cu, 3},
    {0x1d4c678u, 80}, {0x1d4c67cu, 0}, {0x1d4c688u, 18}, {0x1d4c68cu, 1}, {0x1d4c698u, 20}, {0x1d4c69cu, 2}, {0x1d4c6a8u, 30}, {0x1d4c6acu, 3},
};
static const struct { uint32_t off, original; } g_font_ref[] = {   /* {width, height} of Normal_00, NormalS_00, Caption_00, Special_00 */
    {0x1d4dc28u, 31}, {0x1d4dc2cu, 39}, {0x1d4dc38u, 24}, {0x1d4dc3cu, 30}, {0x1d4dc48u, 19}, {0x1d4dc4cu, 22}, {0x1d4dc58u, 92}, {0x1d4dc5cu, 110},
};
static const struct { uint32_t off, original, word; } g_font_scvtf[] = {   /* main+0x13ebfc4 reads the reference sizes as floats */
    {0x13ec150u, 0x5e21d821u, 0xd503201fu},   /* scvtf s1, s1 -> nop */
    {0x13ec158u, 0x5e21d841u, 0x1e204041u},   /* scvtf s1, s2 -> fmov s1, s2 */
};
static const struct { uint32_t off, original, word; } g_font_cache[] = {
    {0x13e6948u, 0xf2c20008u, 0xf2c80008u},   /* movk x8, #0x1000, lsl #32 -> #0x4000: cache height 16384 */
    {0x13e62a0u, 0x72a01a60u, 0x72a04a60u},   /* movk w0, #0xd3, lsl #16 -> #0x253: font heap 0x2533333 */
};
enum { FONT_SCALE = 0xf67c04, FONT_SCALE_WORDS = 10, FONT_TABLE = 0x1000, FONT_TABLE_N = 3072 };
static const uint32_t font_scale_shipped[FONT_SCALE_WORDS] = {   /* mov x0, x19 / bl TextBox::GetFont / ... / scvtf s0, w0 / ... */
    0xaa1303e0u, 0x97c32807u, 0xf9400008u, 0xf9401108u, 0xd63f0100u, 0x1e220000u, 0xb9400688u, 0x8b080288u, 0xbd400501u, 0x1e200820u,
};
static const struct { uint32_t off, original; } g_font_type_check[] = {   /* the typewriter update and what the stub relies on */
    {0xf55184u, 0xaa0003f3u},   /* mov x19, x0: the typewriter */
    {0xf551acu, 0xf9401660u},   /* ldr x0, [x19, #0x28]: its text box */
    {0xf551d8u, 0x7940ba62u},   /* ldrh w2, [x19, #0x5c]: live across the site, the stub keeps x2 */
    {0xf551e8u, 0xbd404261u},   /* ldr s1, [x19, #0x40]: the speed (the site) */
    {0xf551fcu, 0x1f000820u},   /* fmadd s0, s1, s0, s2: budget += speed x step */
    {0x31c24u, 0xf9407c00u},    /* TextBox::GetFont: ldr x0, [x0, #0xf8] */
};
enum { FONT_TYPE_SITE = 0xf551e8 };
#else
static const struct { uint32_t off, original; } g_font_rel[] = {   /* the language gate and the table picks (code words, not tables) */
    {0x18439fcu, 0x510036a8u},   /* sub w8, w21, #13 */
    {0x1844174u, 0x90009dc8u}, {0x1844178u, 0x913d0108u}, {0x184417cu, 0x90009dc9u}, {0x1844180u, 0x913c0129u},
    {0x1844184u, 0x90009dcau}, {0x1844188u, 0x913b014au},   /* adrp / add: 0x2bfcf40, 0x2bfcf00, 0x2bfcec0 */
};
static const struct { uint32_t off, original; } g_font_row[] = {   /* {size at +8, face at +0xc} of the 4 rows per table */
    {0x2bfcec8u, 80}, {0x2bfceccu, 0}, {0x2bfced8u, 18}, {0x2bfcedcu, 1}, {0x2bfcee8u, 20}, {0x2bfceecu, 2}, {0x2bfcef8u, 30}, {0x2bfcefcu, 3},
    {0x2bfcf08u, 80}, {0x2bfcf0cu, 0}, {0x2bfcf18u, 18}, {0x2bfcf1cu, 1}, {0x2bfcf28u, 20}, {0x2bfcf2cu, 2}, {0x2bfcf38u, 30}, {0x2bfcf3cu, 3},
    {0x2bfcf48u, 80}, {0x2bfcf4cu, 0}, {0x2bfcf58u, 18}, {0x2bfcf5cu, 1}, {0x2bfcf68u, 20}, {0x2bfcf6cu, 2}, {0x2bfcf78u, 30}, {0x2bfcf7cu, 3},
};
static const struct { uint32_t off, original; } g_font_ref[] = {   /* {width, height} of Normal_00, NormalS_00, Caption_00, Special_00 */
    {0x2bfe438u, 31}, {0x2bfe43cu, 39}, {0x2bfe448u, 24}, {0x2bfe44cu, 30}, {0x2bfe458u, 19}, {0x2bfe45cu, 22}, {0x2bfe468u, 92}, {0x2bfe46cu, 110},
};
static const struct { uint32_t off, original, word; } g_font_scvtf[] = {   /* main+0x1a35774 reads the reference sizes as floats */
    {0x1a35790u, 0x5e21d821u, 0xd503201fu},   /* scvtf s1, s1 -> nop */
    {0x1a35798u, 0x5e21d841u, 0x1e204041u},   /* scvtf s1, s2 -> fmov s1, s2 */
};
static const struct { uint32_t off, original, word; } g_font_cache[] = {
    {0x1843b54u, 0xf2c20009u, 0xf2c80009u},   /* movk x9, #0x1000, lsl #32 -> #0x4000: cache height 16384 */
    {0x18439c0u, 0x72a01a60u, 0x72a04a60u},   /* movk w0, #0xd3, lsl #16 -> #0x253: font heap 0x2533333 */
};
enum { FONT_SCALE = 0x1366720, FONT_SCALE_WORDS = 10, FONT_TABLE = 0x1000, FONT_TABLE_N = 3072 };
static const uint32_t font_scale_shipped[FONT_SCALE_WORDS] = {   /* mov x0, x19 / bl TextBox::GetFont (main+0x1d51cc0) / ... */
    0xaa1303e0u, 0x9427ad67u, 0xf9400008u, 0xf9401108u, 0xd63f0100u, 0x1e220000u, 0xb9400688u, 0x8b080288u, 0xbd400501u, 0x1e200820u,
};
static const struct { uint32_t off, original; } g_font_type_check[] = {   /* the typewriter update main+0x134b100 and what the stub relies on */
    {0x134b12cu, 0xaa0003f3u},   /* mov x19, x0: the typewriter */
    {0x134b150u, 0xf9401660u},   /* ldr x0, [x19, #0x28]: its text box */
    {0x134b1b0u, 0xbd404262u},   /* ldr s2, [x19, #0x40]: the speed (the site; only s0 and s2 are live after it) */
    {0x134b1ccu, 0x1e200840u},   /* fmul s0, s2, s0: speed x step, added to the budget next */
    {0x1d51cc0u, 0xf9407c00u},   /* TextBox::GetFont: ldr x0, [x0, #0xf8] */
};
enum { FONT_TYPE_SITE = 0x134b1b0 };
#endif
enum { FONT_TYPE_ADRP = 13 };
static const uint32_t g_font_type_stub[] = {   /* both versions; s0 and x2 kept; the speed is returned in s1 (1.9.0) and s2 (1.6.0) */
    0xa9be7bfdu, 0x910003fdu, 0xf9000be2u, 0xbd001be0u,   /* stp x29, x30, [sp, #-32]! / mov x29, sp / str x2, [sp, #16] / str s0, [sp, #24] */
    0xf9401668u, 0xf9407d00u,   /* ldr x8, [x19, #0x28] / ldr x0, [x8, #0xf8]: the box's font */
    0xf9400008u, 0xf9401108u, 0xd63f0100u,   /* ldr x8, [x0] / ldr x8, [x8, #0x20] / blr x8: W = GetWidth() */
    0xbd404261u,   /* ldr s1, [x19, #0x40]: the speed */
    0x51000409u, 0x712ffd3fu, 0x540000c2u,   /* sub w9, w0, #1 / cmp w9, #3071 / b.hs +0x18: W outside the table keeps the speed */
    0x90000008u,   /* adrp x8, the table (set at patch time) */
    0xbc605902u,   /* ldr s2, [x8, w0, uxtw #2]: the shipped width */
    0x1e230003u, 0x1e221863u, 0x1e230821u,   /* ucvtf s3, w0 / fdiv s3, s3, s2 / fmul s1, s1, s3 */
    0x1e204022u,   /* fmov s2, s1 */
    0xbd401be0u, 0xf9400be2u, 0xa8c27bfdu, 0xd65f03c0u,   /* ldr s0, [sp, #24] / ldr x2, [sp, #16] / ldp x29, x30, [sp], #32 / ret */
};
_Static_assert(FONT_TABLE_N == 3072, "the typing stub's cmp w9, #3071 is the table size - 1");
static void patch_font_typing(Module *m, uint64_t data_off) {
    uint32_t word;
    for (size_t i = 0; i < sizeof g_font_type_check / sizeof *g_font_type_check; i++) {
        memcpy(&word, m->base + g_font_type_check[i].off, 4);
        if (word != g_font_type_check[i].original) {
            fprintf(stderr, "[botw] font typing speed main+%#x: found %08x expected %08x\n", g_font_type_check[i].off, word, g_font_type_check[i].original);
            runtime_fail("the font raster size requires the " TOTK_GAME_VERSION " typewriter instructions");
        }
    }
    const uint64_t stub = (m->file_size + 15) & ~15ULL;   /* the patch area's tail: executable, after the rewriter's stubs */
    int room = stub >= m->patch_off && stub + sizeof g_font_type_stub <= data_off;   /* the tail's size follows the rewrite */
    for (size_t i = 0; room && i < sizeof g_font_type_stub; i++) room = !m->base[stub + i];
    if (!room) {
        fprintf(stderr, "[botw] font typing speed: no free %zu bytes at main+%#llx before the data page: typed text stays slower at this raster\n",
                sizeof g_font_type_stub, (unsigned long long)stub);
        return;
    }
    uint32_t words[sizeof g_font_type_stub / 4];
    memcpy(words, g_font_type_stub, sizeof words);
    words[FONT_TYPE_ADRP] = adrp_reg(8, (uintptr_t)m->base + stub + 4 * FONT_TYPE_ADRP, (uintptr_t)m->base + data_off + FONT_TABLE);
    put_words(m, stub, words, sizeof words / 4, "font typing speed stub");
    put_word(m, FONT_TYPE_SITE, 0x80000000u | branch_to(FONT_TYPE_SITE, stub), "font typing speed");   /* bl stub */
    fprintf(stderr, "[botw] font typing speed: main+%#x calls the stub at main+%#llx (speed x font width / shipped width)\n",
            FONT_TYPE_SITE, (unsigned long long)stub);
}
static void patch_font_size(Module *m) {
    if (ios_code()) return;   /* the phone: the handheld 720p canvas, the shipped size */
    const char *e = getenv("TOTK_FONT_RES");
    if (e && !strcmp(e, "0")) { fprintf(stderr, "[botw] font raster size as shipped, for 720p (TOTK_FONT_RES=0)\n"); return; }
    unsigned w, h; if (!runtime_output_res(&w, &h)) h = 1080;
    uint32_t word;
    for (size_t i = 0; i < sizeof g_font_rel / sizeof *g_font_rel; i++) {
        memcpy(&word, m->base + g_font_rel[i].off, 4);
        if (word != g_font_rel[i].original) {
            fprintf(stderr, "[botw] font size main+%#x: found %08x expected %08x\n", g_font_rel[i].off, word, g_font_rel[i].original);
            runtime_fail("the font raster size requires the " TOTK_GAME_VERSION " font tables");
        }
    }
    for (size_t i = 0; i < sizeof g_font_row / sizeof *g_font_row; i++) {
        memcpy(&word, m->base + g_font_row[i].off, 4);
        if (word != g_font_row[i].original) {
            fprintf(stderr, "[botw] font size main+%#x: found %u expected %u\n", g_font_row[i].off, word, g_font_row[i].original);
            runtime_fail("the font raster size requires the " TOTK_GAME_VERSION " font tables");
        }
    }
    for (size_t i = 0; i < sizeof g_font_ref / sizeof *g_font_ref; i++) {
        memcpy(&word, m->base + g_font_ref[i].off, 4);
        if (word != g_font_ref[i].original) {
            fprintf(stderr, "[botw] font size main+%#x: found %u expected %u\n", g_font_ref[i].off, word, g_font_ref[i].original);
            runtime_fail("the font raster size requires the " TOTK_GAME_VERSION " text-size reference table");
        }
    }
    for (size_t i = 0; i < sizeof g_font_scvtf / sizeof *g_font_scvtf; i++) {
        memcpy(&word, m->base + g_font_scvtf[i].off, 4);
        if (word != g_font_scvtf[i].original) {
            fprintf(stderr, "[botw] font size main+%#x: found %08x expected %08x\n", g_font_scvtf[i].off, word, g_font_scvtf[i].original);
            runtime_fail("the font raster size requires the " TOTK_GAME_VERSION " text-size instructions");
        }
    }
    for (unsigned i = 0; i < FONT_SCALE_WORDS; i++) {
        memcpy(&word, m->base + FONT_SCALE + 4 * i, 4);
        if (word != font_scale_shipped[i]) {
            fprintf(stderr, "[botw] font size main+%#x: found %08x expected %08x\n", FONT_SCALE + 4 * i, word, font_scale_shipped[i]);
            runtime_fail("the font raster size requires the " TOTK_GAME_VERSION " TextScaleOn instructions");
        }
    }
    for (size_t i = 0; i < sizeof g_font_cache / sizeof *g_font_cache; i++) {
        memcpy(&word, m->base + g_font_cache[i].off, 4);
        if (word != g_font_cache[i].original) {
            fprintf(stderr, "[botw] font glyph cache main+%#x: found %08x expected %08x\n", g_font_cache[i].off, word, g_font_cache[i].original);
            runtime_fail("the font raster size requires the " TOTK_GAME_VERSION " glyph cache instructions");
        }
    }
    uint64_t data_off = (m->file_size + 0x3fff) & ~0x3fffULL;
    if (data_off + 0x4000 != m->size) runtime_fail("the font raster size: no data page after the main module");
    float *table = (float *)(void *)(m->base + data_off + FONT_TABLE);
    /* the new sizes, one per font (the tables hold the same rows): Special 80, Caption 18, NormalS 20, Normal 30 */
    static const uint32_t fs[4] = {80, 18, 20, 30}, bitmap[] = {14, 19, 24, 31, 50, 92};
    uint32_t big[4];
    for (int i = 0; i < 4; i++) {
        long v = lround(fs[i] * (double)h / 720.0);
        big[i] = (uint32_t)(v > 255 ? 255 : v < 1 ? 1 : v);   /* the font keeps its size as a u8 default width (+0x2d / +0x2e) */
        for (int clash = 1; clash; ) {
            clash = 0;
            for (size_t j = 0; j < sizeof bitmap / sizeof *bitmap; j++) clash |= big[i] == bitmap[j];
            for (int j = 0; j < i; j++) clash |= big[i] == big[j];
            if (clash) big[i] = big[i] < 255 ? big[i] + 1 : big[i] - 1;
        }
    }
    for (size_t i = 0; i < sizeof g_font_row / sizeof *g_font_row; i += 2) {
        int f = 0; while (fs[f] != g_font_row[i].original) f++;
        memcpy(m->base + g_font_row[i].off, &big[f], 4);
    }
    static const int ref_font[4] = {3, 2, 1, 0};   /* Normal_00 30, NormalS_00 20, Caption_00 18, Special_00 80 */
    for (size_t i = 0; i < sizeof g_font_ref / sizeof *g_font_ref; i++) {
        int f = ref_font[i / 2];
        float v = (float)((double)g_font_ref[i].original * big[f] / fs[f]);
        memcpy(m->base + g_font_ref[i].off, &v, 4);
    }
    for (size_t i = 0; i < sizeof g_font_scvtf / sizeof *g_font_scvtf; i++) put_word(m, g_font_scvtf[i].off, g_font_scvtf[i].word, "font text size");
    for (unsigned i = 0; i < FONT_TABLE_N; i++) table[i] = (float)i;
    for (int i = 0; i < 4; i++) table[big[i]] = (float)fs[i];
    const uint32_t scale[FONT_SCALE_WORDS] = {
        0xf9407e60u,   /* ldr x0, [x19, #0xf8]      the text box's font (TextBox::GetFont) */
        0xf9400008u, 0xf9401108u, 0xd63f0100u,   /* ldr x8, [x0] / ldr x8, [x8, #0x20] / blr x8: GetWidth */
        adrp_reg(8, (uintptr_t)m->base + FONT_SCALE + 16, (uintptr_t)m->base + data_off + FONT_TABLE),   /* adrp x8, the table */
        0xbc605900u,   /* ldr s0, [x8, w0, uxtw #2]  the shipped width */
        0xb9400688u, 0x8b080288u, 0xbd400501u, 0x1e200820u,   /* the user data's value, x it (as shipped) */
    };
    put_words(m, FONT_SCALE, scale, FONT_SCALE_WORDS, "font TextScaleOn width");
    for (size_t i = 0; i < sizeof g_font_cache / sizeof *g_font_cache; i++) put_word(m, g_font_cache[i].off, g_font_cache[i].word, "font glyph cache");
    fprintf(stderr, "[botw] font glyph cache 2048x16384 (shipped 2048x4096), font heap 0x2533333\n");
    patch_font_typing(m, data_off);
    fprintf(stderr, "[botw] font raster size x%.2f for the %u-pixel canvas: 18 -> %u, 20 -> %u, 30 -> %u, 80 -> %u; text sizes kept "
            "(reference table, main+%#x TextScaleOn) (TOTK_FONT_RES=0 keeps 720p)\n",
            h / 720.0, h, big[1], big[2], big[3], big[0], FONT_SCALE);
}
/* Sharp UI captures, 1.9.0 and 1.6.0. A layout pane named N_Capture_* (and N_CaptureText_*, ...) is not drawn to the
   screen: the game draws it into a texture of its own, and pictures of the layout show that texture (DemoName_00, the
   name card of a character intro: the name and subtitle text boxes under N_Capture_00..02, shown by P_Name_00/01 and
   P_SubText_00/01 with a light sweep). Both textures take the pane's size in layout units (1280x720), so on a 1944-line
   canvas the picture stretches them 2.7x and the brush-style heading is blurry:
   - the kept texture (1.9.0 main+0xf59710..0xf597b0, 1.6.0 main+0x1351720..0x13517d8): pane width / height
     (+0x50 / +0x54) x the pane's user data "CaptureScale" (used only when it is in (0, 1)), rounded (+-0.5, fcvtzs) and
     given to the texture maker (1.9.0 main+0xed6ae0, 1.6.0 main+0x1296030);
   - the render target of each capture pass (1.9.0 main+0xf5a028, 1.6.0 main+0x13508e0): the same width / height (x the
     pane's global scale when +0xda bit 6 and a global flag are set) truncated (fcvtzu) for its viewport, with the pane's
     own size as the projection, then copied into the kept texture. A pane with +0xda bit 4 sizes the render target from
     the screen instead (pane size x render target / layout, so 2.7x on a 1944-line canvas), but its kept texture still
     takes the pane's size: the big heading of the name card (700x114 kept, 1890x307 drawn) is such a pane.
   Two stubs multiply both sizes by k = canvas height / 720, the font raster's factor (patch_font_size): the pane is drawn
   k times finer into a k times larger texture, and the pictures show it at the same place and size. Stub A scales every
   kept texture (bit-4 panes too), stub B the render target of a pane without bit 4, rounded as the kept one so the copy
   fills it. Panes of a quarter of the 1280x720 layout or more (the 1280x720 blurred backgrounds of the pause menu, map
   and system windows: 26-38 MiB each at k = 2.7) stay as shipped; the text captures are 0.1-5.5 MiB each at k = 2.7.
   Only panes at least 150 layout units wide are scaled (TOTK_CAPTURE_MIN_W): the text captures (name cards, quest and
   location names, messages, button labels) are wide; the narrow ones are icons and gauges, and the scaled stamina gauge
   (PaGanbariGauge_01, 80x80 and 90x90, six half-ring pictures in one capture) showed a vertical line through the ring.
   The second CaptureScale reader (1.9.0 main+0xf60e24, 1.6.0 main+0x135bca0) is another capture path that the name
   card does not take; it stays as shipped. 1.6.0 compiles the pass differently (the size goes to s0 / s1 with x0 = the
   pane, not s10 / s11 with x24), so its stub B differs; stub A is the same. TOTK_CAPTURE_RES=0 keeps all as shipped. */
#ifdef GAME_BOTW190
static const struct { uint32_t off, original; } g_capture_check[] = {
    {0xf59710u, 0x2d4a2269u},   /* ldp s9, s8, [x19, #0x50]: the pane's width and height */
    {0xf59744u, 0x1e200929u},   /* fmul s9, s9, s0: x CaptureScale */
    {0xf5974cu, 0x1e202128u},   /* fcmp s9, #0.0 (site A) */
    {0xf59750u, 0x1e3c1000u},   /* fmov s0, #-0.5: s0, s1 and w8 are written before they are read */
    {0xf597a8u, 0x1e380044u},   /* fcvtzs w4, s2: the kept texture's width */
    {0xf597acu, 0x1e380005u},   /* fcvtzs w5, s0: its height */
    {0xf5a058u, 0x2d4a2408u},   /* ldp s8, s9, [x0, #0x50]: the pass's pane size */
    {0xf5a070u, 0xaa0003f8u},   /* mov x24, x0: the pane */
    {0xf5a0b8u, 0x1e20412au},   /* fmov s10, s9 (site B) */
    {0xf5a0bcu, 0x1e20410bu},   /* fmov s11, s8 */
    {0xf5a0c4u, 0x36200188u},   /* tbz w8, #4: the screen-sized target replaces s10 / s11 */
    {0xf5a104u, 0x1e390164u},   /* fcvtzu w4, s11: the render target's width */
    {0xf5a118u, 0x1e390145u},   /* fcvtzu w5, s10: its height */
};
enum { CAPTURE_SITE_A = 0xf5974c, CAPTURE_SITE_B = 0xf5a0b8 };
#define CAPTURE_STUB_B   /* x24 = pane, s8 / s9 = the pass's width / height -> s11 / s10 */ \
    0x1e20412au, 0x1e20410bu,   /* fmov s10, s9 / fmov s11, s8 (as shipped) */ \
    0xbd405300u, 0x1c0001c1u, 0x1e212000u, 0x5400014bu,   /* ldr s0, [x24, #0x50] / ldr s1, minw / fcmp s0, s1 / b.lt ret */ \
    0x2d4a0700u, 0x1e210800u,   /* ldp s0, s1, [x24, #0x50] / fmul s0, s0, s1: the pane's area */ \
    0x1c000101u, 0x1e212000u, 0x540000aau,   /* ldr s1, area / fcmp s0, s1 / b.ge ret */ \
    0x1c0000e0u, 0x1e2c1001u,   /* ldr s0, k / fmov s1, #0.5 */ \
    0x1f00052au, 0x1f00050bu,   /* fmadd s10, s9, s0, s1 / fmadd s11, s8, s0, s1: rounded as the kept texture */ \
    0xd65f03c0u   /* ret */
#else
static const struct { uint32_t off, original; } g_capture_check[] = {
    {0x1351720u, 0x2d4a2269u},   /* ldp s9, s8, [x19, #0x50]: the pane's width and height */
    {0x1351764u, 0x1e291c29u},   /* fcsel s9, s1, s9, ne: x CaptureScale */
    {0x135176cu, 0x1e202128u},   /* fcmp s9, #0.0 (site A) */
    {0x1351770u, 0x1e3c1000u},   /* fmov s0, #-0.5: s0, s1 and w8 are written before they are read */
    {0x1351790u, 0x1e380045u},   /* fcvtzs w5, s2: the kept texture's width */
    {0x1351798u, 0x1e380006u},   /* fcvtzs w6, s0: its height */
    {0x1350914u, 0x2d4a2408u},   /* ldp s8, s9, [x0, #0x50]: the pass's pane size, x0 = the pane */
    {0x1350968u, 0x4ea91d20u},   /* mov v0.16b, v9.16b (site B) */
    {0x135096cu, 0x4ea81d01u},   /* mov v1.16b, v8.16b */
    {0x1350970u, 0xa90403eau},   /* stp x10, x0, [sp, #0x40]: x0 is still the pane */
    {0x1350974u, 0x36200188u},   /* tbz w8, #4: the screen-sized target replaces s0 / s1 (s2, s3 are free here) */
    {0x13509dcu, 0x1e39003cu},   /* fcvtzu w28, s1: the render target's width */
    {0x13509e0u, 0x1e390016u},   /* fcvtzu w22, s0: its height */
};
enum { CAPTURE_SITE_A = 0x135176c, CAPTURE_SITE_B = 0x1350968 };
#define CAPTURE_STUB_B   /* x0 = pane, s8 / s9 = the pass's width / height -> s1 / s0 */ \
    0x4ea91d20u, 0x4ea81d01u,   /* mov v0.16b, v9.16b / mov v1.16b, v8.16b (as shipped) */ \
    0xbd405002u, 0x1c0001c3u, 0x1e232040u, 0x5400014bu,   /* ldr s2, [x0, #0x50] / ldr s3, minw / fcmp s2, s3 / b.lt ret */ \
    0x2d4a0c02u, 0x1e230842u,   /* ldp s2, s3, [x0, #0x50] / fmul s2, s2, s3: the pane's area */ \
    0x1c000103u, 0x1e232040u, 0x540000aau,   /* ldr s3, area / fcmp s2, s3 / b.ge ret */ \
    0x1c0000e2u, 0x1e2c1003u,   /* ldr s2, k / fmov s3, #0.5 */ \
    0x1f020d20u, 0x1f020d01u,   /* fmadd s0, s9, s2, s3 / fmadd s1, s8, s2, s3: rounded as the kept texture */ \
    0xd65f03c0u   /* ret */
#endif
enum { CAPTURE_STUB_B_AT = 14, CAPTURE_MIN_W = 31, CAPTURE_K = 32 };
static const uint32_t g_capture_stub[] = {   /* stubs A and B, then their three literals; 33 words */
    /* A: x19 = pane, s9 / s8 = the kept texture's width / height; ends with the fcmp it replaces */
    0xbd405260u, 0x1c0003c1u, 0x1e212000u, 0x5400012bu,   /* ldr s0, [x19, #0x50] / ldr s1, minw / fcmp s0, s1 / b.lt A+0x30 */
    0x2d4a0660u, 0x1e210800u,   /* ldp s0, s1, [x19, #0x50] / fmul s0, s0, s1: the pane's area */
    0x1c000301u, 0x1e212000u, 0x5400008au,   /* ldr s1, area / fcmp s0, s1 / b.ge A+0x30 */
    0x1c0002e0u, 0x1e200929u, 0x1e200908u,   /* ldr s0, k / fmul s9, s9, s0 / fmul s8, s8, s0 */
    0x1e202128u, 0xd65f03c0u,   /* fcmp s9, #0.0 / ret */
    CAPTURE_STUB_B,
    0x48610000u,   /* area: 230400.0f, a quarter of 1280x720 */
    0x43160000u,   /* minw: 150.0f, set below */
    0x3f800000u,   /* k: set below */
};
#undef CAPTURE_STUB_B
_Static_assert(sizeof g_capture_stub / 4 == 33, "the literal offsets in the stub words assume 33 words");
static void patch_capture_res(Module *m) {
    if (ios_code()) return;
    const char *e = getenv("TOTK_CAPTURE_RES");
    if (e && !strcmp(e, "0")) { fprintf(stderr, "[botw] UI capture textures as shipped, 720p (TOTK_CAPTURE_RES=0)\n"); return; }
    unsigned w, h; if (!runtime_output_res(&w, &h)) h = 1080;
    if (h <= 720) return;
    for (size_t i = 0; i < sizeof g_capture_check / sizeof *g_capture_check; i++) {
        uint32_t word; memcpy(&word, m->base + g_capture_check[i].off, 4);
        if (word != g_capture_check[i].original) {
            fprintf(stderr, "[botw] UI capture main+%#x: found %08x expected %08x\n", g_capture_check[i].off, word, g_capture_check[i].original);
            runtime_fail("sharp UI captures require the " TOTK_GAME_VERSION " capture instructions");
        }
    }
    /* the patch area's tail after the typing-speed stub (patch_font_typing: 23 words at the 16-byte aligned file end) */
    const uint64_t data_off = (m->file_size + 0x3fff) & ~0x3fffULL;
    const uint64_t stub = ((m->file_size + 15) & ~15ULL) + 96;
    int room = stub >= m->patch_off && stub + sizeof g_capture_stub <= data_off;
    for (size_t i = 0; room && i < sizeof g_capture_stub; i++) room = !m->base[stub + i];
    if (!room) {
        fprintf(stderr, "[botw] UI capture textures: no free %zu bytes at main+%#llx: as shipped (720p)\n", sizeof g_capture_stub, (unsigned long long)stub);
        return;
    }
    uint32_t words[sizeof g_capture_stub / 4];
    memcpy(words, g_capture_stub, sizeof words);
    const float k = (float)h / 720.0f;
    memcpy(&words[CAPTURE_K], &k, 4);
    const char *mw = getenv("TOTK_CAPTURE_MIN_W");
    const float min_w = mw && *mw ? (float)atof(mw) : 150.0f;
    memcpy(&words[CAPTURE_MIN_W], &min_w, 4);
    put_words(m, stub, words, sizeof words / 4, "UI capture stubs");
    put_word(m, CAPTURE_SITE_A, 0x80000000u | branch_to(CAPTURE_SITE_A, stub), "UI capture kept texture");   /* bl A */
    put_word(m, CAPTURE_SITE_B, 0x80000000u | branch_to(CAPTURE_SITE_B, stub + 4 * CAPTURE_STUB_B_AT), "UI capture pass");   /* bl B */
    put_word(m, CAPTURE_SITE_B + 4, 0xd503201fu, "UI capture pass");   /* nop: B did the second move */
    fprintf(stderr, "[botw] UI capture textures x%.2f for the %u-pixel canvas (panes %.0f layout units wide or more and under a quarter screen; "
            "stubs at main+%#llx; TOTK_CAPTURE_RES=0 keeps 720p)\n", k, h, min_w, (unsigned long long)stub);
}
#endif

/* TOTK_PCHTXT=<file> (runtime/pchtxt.h, the reader both games share), 1.9.0 and 1.6.0 (1.6.0 untested: no 1.6.0 game
   files were at hand). A line on a site the app patches or checks itself (g_pchtxt_reserved, the sites
   scripts/patch_sites.py reserves for the build's --mod; tests/test_runtime_pchtxt.py keeps the two lists equal) stops
   the start. */
#include "botw_pchtxt_sites.h"

#ifdef GAME_BOTW190
#if !TARGET_OS_IPHONE && defined(__aarch64__)
/* Benchmark camera (survey sessions only, TOTK_SURVEY=1, macOS only), mirroring TOTK 1.4.3 / NS2 patch_bench_cam:
   CameraManager's unconditional world-camera update (main+0xc2db70..0xc2dbe0) copies pos (+0x38), at (+0x44), up (+0x50),
   and vertical FOV (+0x74) into the main LookAtCamera* ([x19, #0x1088]) and calls LookAtCamera::update (main+0x10ec4f0) at
   main+0xc2dbe0. When TOTK_SURVEY=1, main+0xc2dbe0 branches through a 16-byte jump pad in main's free text-end padding
   (STUB_BASE + 0x000..+0x00f, before FOV at +0x20) to a leaf ARM64 trampoline that checks the 112-byte benchmark camera
   block on the trailing data page (+0x200, after mouse camera +0x100..+0x117 and before FONT_TABLE +0x1000). While
   active (block[+0] != 0), it writes eye/at/up/fov into LookAtCamera* and tail-branches to main+0x10ec4f0 so the game's
   own LookAtCamera::update rebuilds the 3x4 view matrix and PerspectiveProjection::setFovy; once inactive, the next frame
   restores the gameplay camera from CameraManager untouched. Zero changes when TOTK_SURVEY is unset or not "1". */
enum {
    BOTW190_BENCH_CAM_SITE      = 0xc2dbe0u,   /* bl main+0x10ec4f0 (LookAtCamera::update) */
    BOTW190_BENCH_CAM_TARGET    = 0x10ec4f0u,  /* LookAtCamera::update */
    BOTW190_BENCH_CAM_STUB_SKIP = 0u,          /* STUB_BASE + 0x000..+0x00f (16 B jump pad) */
    BOTW190_BENCH_CAM_DATA      = 0x200u,      /* data page +0x200..+0x26f (112 B, world_survey.c layout) */
    BOTW190_BENCH_CAM_BYTES     = 112u,
};
_Static_assert(BOTW190_BENCH_CAM_STUB_SKIP + 16u <= FOV_STUB_SKIP,
               "botw190 benchmark camera jump pad overlaps FOV stub");
_Static_assert(BOTW190_BENCH_CAM_DATA >= MOUSE_CAMERA_PAGE_OFFSET + sizeof(BotwMouseCameraPage),
               "botw190 benchmark camera data block overlaps mouse camera");
_Static_assert(BOTW190_BENCH_CAM_DATA + BOTW190_BENCH_CAM_BYTES <= 0x1000u,
               "botw190 benchmark camera data block overlaps FONT_TABLE");

typedef struct {
    uint8_t *block;     /* +0: data_off + 0x200 (112 B, runtime_bench_cam) */
    uint64_t target;    /* +8: (uintptr_t)m->base + 0x10ec4f0 */
} Botw190BenchCamTable;
Botw190BenchCamTable g_botw190_bench_cam;
_Static_assert(offsetof(Botw190BenchCamTable, block) == 0 &&
               offsetof(Botw190BenchCamTable, target) == 8, "g_botw190_bench_cam layout");

__attribute__((naked)) static void botw190_bench_cam_enter(void) {
    __asm__(
        "cbz  x0, 1f\n"
        "adrp x16, _g_botw190_bench_cam@PAGE\n"
        "add  x16, x16, _g_botw190_bench_cam@PAGEOFF\n"
        "ldr  x16, [x16, #0]\n"          /* x16 = benchmark camera block */
        "cbz  x16, 1f\n"
        "ldar w17, [x16]\n"              /* acquire-load active flag (pairs with cam_set release store) */
        "cbz  w17, 1f\n"
        /* float eye[3] at block+72 -> LookAtCamera+0x38 */
        "ldr  w17, [x16, #72]\n str w17, [x0, #0x38]\n"
        "ldr  w17, [x16, #76]\n str w17, [x0, #0x3c]\n"
        "ldr  w17, [x16, #80]\n str w17, [x0, #0x40]\n"
        /* float target[3] at block+84 -> LookAtCamera+0x44 */
        "ldr  w17, [x16, #84]\n str w17, [x0, #0x44]\n"
        "ldr  w17, [x16, #88]\n str w17, [x0, #0x48]\n"
        "ldr  w17, [x16, #92]\n str w17, [x0, #0x4c]\n"
        /* float up[3] at block+56 -> LookAtCamera+0x50 */
        "ldr  w17, [x16, #56]\n str w17, [x0, #0x50]\n"
        "ldr  w17, [x16, #60]\n str w17, [x0, #0x54]\n"
        "ldr  w17, [x16, #64]\n str w17, [x0, #0x58]\n"
        /* float fovy (radians) at block+96 -> LookAtCamera+0x74 */
        "ldr  w17, [x16, #96]\n str w17, [x0, #0x74]\n"
        "1:\n"
        "adrp x16, _g_botw190_bench_cam@PAGE\n"
        "add  x16, x16, _g_botw190_bench_cam@PAGEOFF\n"
        "ldr  x16, [x16, #8]\n"          /* x16 = main + 0x10ec4f0 (LookAtCamera::update) */
        "br   x16\n"
    );
}

static void patch_bench_cam(Module *m) {
    const char *survey = getenv("TOTK_SURVEY");
    if (ios_code() || !survey || strcmp(survey, "1")) return;
    static const struct { uint32_t off, original; } check[] = {
        {0xc2dbbcu, 0xbd007500u},   /* str s0, [x8, #0x74]: camera vertical FOV */
        {0xc2dbdcu, 0xf9484660u},   /* ldr x0, [x19, #0x1088]: main LookAtCamera* */
        {0xc2dbe0u, 0x9412fa44u},   /* bl main+0x10ec4f0: LookAtCamera::update */
        {0xc2dbe4u, 0xf9484660u},   /* ldr x0, [x19, #0x1088]: post-update camera read */
        {0x10ec4f0u, 0xa9be7bfdu},  /* stp x29, x30, [sp, #-0x20]!: LookAtCamera::update entry */
    };
    for (size_t i = 0; i < sizeof check / sizeof *check; i++) {
        if (check[i].off + 4u > m->text_end) runtime_fail("BotW 1.9.0 benchmark camera: site outside text");
        uint32_t have; memcpy(&have, m->base + check[i].off, 4);
        if (have != check[i].original) {
            fprintf(stderr, "[botw] benchmark camera main+%#x: found %08x expected %08x\n", check[i].off, have, check[i].original);
            runtime_fail("BotW 1.9.0 benchmark camera requires the 1.9.0 camera update instructions");
        }
    }
    const uint64_t data_off = (m->file_size + 0x3fff) & ~0x3fffULL;
    const uint64_t stub = ((m->text_end + 15) & ~15ULL) + BOTW190_BENCH_CAM_STUB_SKIP;
    if (data_off + 0x4000 != m->size || (data_off & 0xfff) ||
        stub + 16 > ((m->text_end + 0xfff) & ~0xfffULL) ||
        data_off + BOTW190_BENCH_CAM_DATA + BOTW190_BENCH_CAM_BYTES > m->size)
        runtime_fail("BotW 1.9.0 benchmark camera layout");
    for (size_t i = 0; i < 16; i++)
        if (m->base[stub + i]) runtime_fail("BotW 1.9.0 benchmark camera jump-pad padding not empty");
    for (size_t i = 0; i < BOTW190_BENCH_CAM_BYTES; i++)
        if (m->base[data_off + BOTW190_BENCH_CAM_DATA + i]) runtime_fail("BotW 1.9.0 benchmark camera data slot not empty");

    uint8_t *block = m->base + data_off + BOTW190_BENCH_CAM_DATA;
    memset(block, 0, BOTW190_BENCH_CAM_BYTES);
    g_botw190_bench_cam.block = block;
    g_botw190_bench_cam.target = (uint64_t)(uintptr_t)(m->base + BOTW190_BENCH_CAM_TARGET);

    const uint64_t to = (uintptr_t)botw190_bench_cam_enter;
    const uint32_t pad[4] = {0x58000050u, 0xd61f0200u, (uint32_t)to, (uint32_t)(to >> 32)};   /* ldr x16, .+8 / br x16 */
    put_words(m, stub, pad, 4, "benchmark camera jump");
    put_word(m, BOTW190_BENCH_CAM_SITE, branch_to(BOTW190_BENCH_CAM_SITE, stub) | 0x80000000u, "benchmark camera");
    runtime_bench_cam = block;
    fprintf(stderr, "[botw] benchmark camera: look-at and FOV override at main+0xc2dbe0 (HUD not hidden yet), jump +%#llx, data +%#x\n",
            (unsigned long long)stub, BOTW190_BENCH_CAM_DATA);
}
#endif
#endif

static void patch_pchtxt(Module *m) { pchtxt_apply(m, "botw", g_pchtxt_reserved, sizeof g_pchtxt_reserved / sizeof *g_pchtxt_reserved); }
void runtime_game_patches(Module *m) {
    fprintf(stderr, "[botw] %s game-code patches\n", TOTK_GAME_VERSION);
    botw_stereo_install(m);
    runtime_survey_init(m);   /* TOTK_SURVEY=1: survey pos / move (world_survey.c) */
    patch_pchtxt(m);   /* first: on a Mac the patches below check the original words they replace (the phone's code is patched at build, CODE_PATCHED_AT_BUILD) */
    if (!patch_output_res(m)) patch_render_1080(m);
    patch_phone_render(m);
#ifdef GAME_BOTW190
    patch_shadow_res(m);
#endif
#ifdef GAME_BOTW190
    patch_fov(m);
#endif
    patch_font_size(m);
    patch_capture_res(m);   /* after patch_font_size: its stubs follow the typing-speed stub */
    botw_aspect_install(m);
    botw_vr_camera_install(m);
    botw_vr_projection_install(m);
    botw_vr_ui_profile_install(m);
    if (realtime_enabled()) patch_realtime(m);
    else fprintf(stderr, "[botw] real-time frame step off (TOTK_REALTIME=0): the game advances by its present interval\n");
#ifdef GAME_BOTW190
#if TARGET_OS_OSX
    botw_mouse_camera_install(m);
#endif
    patch_picked(m);   /* after the stubs at the patch area's end (patch_font_size, patch_capture_res) */
#if !TARGET_OS_IPHONE && defined(__aarch64__)
    patch_bench_cam(m);
#endif
    patch_botw190_ios_cheats(m);
#endif
    { const char *a = getenv("TOTK_EXCL_ACQUIRE");
      if (ios_code() || !a || strcmp(a, "0")) {
          const int w = !CODE_PATCHED_AT_BUILD;   /* the device: the export set them all, in the text and the patch area */
          unsigned t = excl_acquire(m->base, m->text_end, w), p = excl_acquire(m->base + m->patch_off, m->file_size - m->patch_off, w);
          if (!w && (t || p)) { fprintf(stderr, "[botw] %u + %u exclusive loads without acquire in the embedded code\n", t, p); runtime_fail("embedded main text was not patched at build time (ios/tools/build_ipa.py export-ios)"); }
          if (!w) fprintf(stderr, "[botw] exclusive loads with acquire: set at build time (iOS), none left\n"); else
          fprintf(stderr, "[botw] exclusive loads with acquire: %u in the code, %u in the rewriter's patch area (TOTK_EXCL_ACQUIRE=0: as shipped)\n", t, p);
      } else fprintf(stderr, "[botw] exclusive loads as shipped (TOTK_EXCL_ACQUIRE=0)\n"); }
#ifdef GAME_BOTW160
    { void cdpoint_arm(Module *m); cdpoint_arm(m); }   /* TOTK_CDPOINT_TRACE (below, with the other brk diagnostics) */
#else
    { void arrow_log_arm(Module *m); arrow_log_arm(m); }   /* TOTK_ARROW_LOG (below, with the other brk diagnostics) */
    { void snd_log_arm(Module *m); snd_log_arm(m); }   /* TOTK_SOUND_FRAME_LOG (below, with the other brk diagnostics) */
#endif
    const char *e = getenv("TOTK_JQ_CHECK"); if (!e || !*e || !strcmp(e, "0") || ios_code()) return;
    for (int i = 0; i < JQ_SITES; i++) { uint32_t w; memcpy(&w, m->base + g_jq_site[i].off, 4);
        if (w != g_jq_site[i].word) { fprintf(stderr, "[botw] TOTK_JQ_CHECK: main+%#x is %08x, not %08x (%s): not armed\n", g_jq_site[i].off, w, g_jq_site[i].word, g_jq_site[i].what); return; } }
    for (int i = 0; i < JQ_SITES; i++) { uint32_t b = 0xd4200000u | ((0x7a1u + (uint32_t)i) << 5); memcpy(m->base + g_jq_site[i].off, &b, 4); }
    g_jq_main = m->base; g_jq_on = 1;
    fprintf(stderr, "[botw] TOTK_JQ_CHECK: job-queue and worker sync checks armed at %d sites\n", JQ_SITES);
}
static int jq_slot(uint64_t th) {
    for (int k = 0; k < 64; k++) if (atomic_load(&g_jq_run[k].thread) == th) return k;
    for (int k = 0; k < 64; k++) { uint64_t z = 0; if (atomic_compare_exchange_strong(&g_jq_run[k].thread, &z, th)) return k; }
    return -1;
}
static double jq_ms(uint64_t since) { static mach_timebase_info_data_t tb; if (!tb.denom) mach_timebase_info(&tb); return since ? (double)(mach_absolute_time() - since) * tb.numer / tb.denom / 1e6 : -1; }
#define U32(a) (*(const uint32_t *)(uintptr_t)(a))
#define U64(a) (*(const uint64_t *)(uintptr_t)(a))
#ifdef GAME_BOTW160
/* TOTK_PAD_LOG: at the controller loop's first instruction (x19 = the controller, w11 = the new hold mask): the load it
   replaced, and one line per update while a stick or d-pad direction (bits 16..23) is or was held: time, thread, the
   controller, the tick the loop will read, new and previous hold, the previous update's repeat bits, counts 16..23. */
static int botw_pad_hook(ucontext_t *u) {
    uint64_t *x = u->uc_mcontext->__ss.__x, c = x[19]; uint32_t hold = (uint32_t)x[11];
    x[8] = *(const uint32_t *)(uintptr_t)(c + 0x100);
    uint32_t old = *(const uint32_t *)(uintptr_t)(c + 0x114), rep = *(const uint32_t *)(uintptr_t)(c + 0x10);
    if ((hold | old) & 0xff0000u) {
        uint64_t now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        atomic_store(&g_pad_dir_until, now + 300000000ull);
        const uint32_t *n = (const uint32_t *)(uintptr_t)(c + 0x30);
        const uint8_t *dl = (const uint8_t *)(uintptr_t)(c + 0xb0), *pu = (const uint8_t *)(uintptr_t)(c + 0xd0);
        fprintf(stderr, "[pad] %.4f update thread %#x ctrl %#llx tick %u hold %#x (was %#x) repeat %#x counts16-23 %u %u %u %u %u %u %u %u "
                        "delay/pulse16-23 %u/%u %u/%u %u/%u %u/%u %u/%u %u/%u %u/%u %u/%u\n",
                now * 1e-9, runtime_thread_current_handle(), (unsigned long long)c, pad_tick ? atomic_load(pad_tick) : 1, hold, old, rep,
                n[16], n[17], n[18], n[19], n[20], n[21], n[22], n[23], dl[16], pu[16], dl[17], pu[17], dl[18], pu[18], dl[19], pu[19],
                dl[20], pu[20], dl[21], pu[21], dl[22], pu[22], dl[23], pu[23]);
    }
    u->uc_mcontext->__ss.__pc += 4; return 1;
}
#endif
#ifdef GAME_BOTW160
/* TOTK_CDPOINT_TRACE=1 (diagnostics, #1266): Breath of the Wild 1.6.0 crashed after Vah Medoh's main control unit with a
   write to 0x800000 in main+0x20156e8, Havok's hkpAllCdPointCollector::addCdPoint (a 64-byte hkpRootCdPoint: contact point,
   then each body's root collidable through the +0x18 parent chain; its class's other entry main+0x2015620 empties the two
   arrays): a query had collected 131,072 points, growing the array to 16 MB failed and the null base was written to. A
   brk takes the grow path's `add x1, x20, #0x10` (main+0x2015714, reached only when the array is full); from 8,192 points
   on (TOTK_CDPOINT_TRACE=<points> sets another start), each growth is logged with the point being added (NaN or huge coordinates: a degenerate query), the collector and
   the guest call chain (which query, made by which game code). */
enum { CDP_SITE = 0x2015714 };
static const uint32_t CDP_WORD = 0x91004281u;   /* add x1, x20, #0x10 */
/* The query of the crash (11-03, second repro): the game's virtual at main+0x1904580 builds a collidable on its stack
   (shape [[[this+8]+0x78]+0x20], transform from this+0x18.. and this+0x30..) and calls main+0x207a368 with the
   hkpLinearCastInput the caller made from this+0x24.. ({to, w 0}, then two 1.19e-7 tolerances): hkpWorld::linearCast. The
   crash's sphere had a radius of 816 m reaching from its centre to a point 313 m under the ground. The entry's first
   instruction (sub sp, sp, #0x110) takes the brk; each cast whose path or shape is over 50 m is logged. */
enum { CDP_CAST_SITE = 0x1904580 };
static const uint32_t CDP_CAST_WORD = 0xd10443ffu;   /* sub sp, sp, #0x110 */
static int g_cdp_cast_on; static _Atomic uint64_t g_cdp_casts; static _Atomic int g_cdp_cast_logged;
/* Third repro (11-03): the cast's path was 0 m and the sphere's own radius 825 m (0.24 m normally). main+0xdd6440..0xdd649c
   computes that radius: d * f(fov / 2) * sqrt(1 + aspect^2) + a constant, from the camera's +0x964 (fov), +0x96c (aspect)
   and +0x970 (near distance). The brk takes `fmov s1, #0.5` (main+0xdd6448, s0 holds +0x964 there); each change of the
   three is logged, and the camera object in full once its fov is over 2 (radians). */
enum { CDP_CAM_SITE = 0xdd6448 };
static const uint32_t CDP_CAM_WORD = 0x1e2c1001u;   /* fmov s1, #0.5 */
static int g_cdp_cam_on; static _Atomic uint64_t g_cdp_cams; static _Atomic int g_cdp_cam_logged, g_cdp_cam_dumps; static float g_cdp_cam_last[4];
/* Ryujinx (original 1.6.0, same save, 11-03) plays the next cutscene (Vah Medoh perching over Rito Village) without a crash:
   its camera's near distance of 1000 m is the game's own. So the 16 MB the collector asks for is what differs. Its
   hkContainerHeapAllocator::bufRealloc (main+0x1ec8728) takes the thread's hkMemoryRouter from TLS and calls its heap
   (router+88)->bufRealloc; the brk takes `ldr x0, [x0, #88]` (main+0x1ec8754) and logs that heap for requests of 4 MB on. */
enum { CDP_HEAP_SITE = 0x1ec8754 };
static const uint32_t CDP_HEAP_WORD = 0xf9402c00u;   /* ldr x0, [x0, #88] */
static int g_cdp_heap_on; static _Atomic int g_cdp_heap_logged;
/* 11-03 evening (mscan watch up the copies, cutscene triggered by hand): the cutscene camera's fov, its +0x28 and its
   position come from a camera mode's blend, main+0xd51f4c..0xd51fbc: value = from (mode +388 / +392) + (target - from)
   * t, t = [mode + 432]; near and far are set to the cutscene's own values directly. The brk takes `ldr s2, [x19, #432]`
   (main+0xd51f78) and, while t < 1, logs t, from, target and the mode object as floats (which field is the elapsed time,
   which the length). */
enum { CDP_BLEND_SITE = 0xd51f78 };
static const uint32_t CDP_BLEND_WORD = 0xbd41b262u;   /* ldr s2, [x19, #432] */
static int g_cdp_blend_on; static _Atomic int g_cdp_blend_logged;
static uint8_t *g_cdp_main; static int g_cdp_on; static uint32_t g_cdp_min = 8192; static _Atomic uint64_t g_cdp_grows, g_cdp_logged;   /* g_cdp_min: TOTK_CDPOINT_TRACE=<points> (tests: a low one) */
void cdpoint_arm(Module *m) {
    const char *e = getenv("TOTK_CDPOINT_TRACE");
    if (!e || !*e || !strcmp(e, "0") || ios_code()) return;
    uint32_t w; memcpy(&w, m->base + CDP_SITE, 4);
    if (w != CDP_WORD) { fprintf(stderr, "[botw] TOTK_CDPOINT_TRACE: main+%#x is %08x, not %08x: not armed\n", CDP_SITE, w, CDP_WORD); return; }
    uint32_t b = 0xd4200000u | (0x7b0u << 5); memcpy(m->base + CDP_SITE, &b, 4);
    g_cdp_main = m->base; g_cdp_on = 1; { const long v = atol(e); if (v > 1) g_cdp_min = (uint32_t)v; }
    memcpy(&w, m->base + CDP_CAM_SITE, 4);
    if (w == CDP_CAM_WORD) { memcpy(m->base + CDP_CAM_SITE, &b, 4); g_cdp_cam_on = 1; }
    else fprintf(stderr, "[botw] TOTK_CDPOINT_TRACE: main+%#x is %08x, not %08x: the camera sphere is not traced\n", CDP_CAM_SITE, w, CDP_CAM_WORD);
    memcpy(&w, m->base + CDP_BLEND_SITE, 4);
    if (w == CDP_BLEND_WORD) { memcpy(m->base + CDP_BLEND_SITE, &b, 4); g_cdp_blend_on = 1; }
    else fprintf(stderr, "[botw] TOTK_CDPOINT_TRACE: main+%#x is %08x, not %08x: the camera blend is not traced\n", CDP_BLEND_SITE, w, CDP_BLEND_WORD);
    memcpy(&w, m->base + CDP_HEAP_SITE, 4);
    if (w == CDP_HEAP_WORD) { memcpy(m->base + CDP_HEAP_SITE, &b, 4); g_cdp_heap_on = 1; }
    else fprintf(stderr, "[botw] TOTK_CDPOINT_TRACE: main+%#x is %08x, not %08x: the container heap is not traced\n", CDP_HEAP_SITE, w, CDP_HEAP_WORD);
    memcpy(&w, m->base + CDP_CAST_SITE, 4);
    if (w == CDP_CAST_WORD) { memcpy(m->base + CDP_CAST_SITE, &b, 4); g_cdp_cast_on = 1; }
    else fprintf(stderr, "[botw] TOTK_CDPOINT_TRACE: main+%#x is %08x, not %08x: the cast entry is not traced\n", CDP_CAST_SITE, w, CDP_CAST_WORD);
    fprintf(stderr, "[botw] TOTK_CDPOINT_TRACE: Havok all-points collector growths from %u points are logged (main+%#x)\n", g_cdp_min, CDP_SITE);
}
/* The detail dump (11-03, after the first repro: one query, two bodies, points spread over 500 m at -250..-480 m): raw
   bytes, no layout assumed beyond Havok's documented hkpCdPoint {contact 0x20, unwelded normal 0x10, cdBodyA +0x30,
   cdBodyB +0x38} and hkpCdBody {shape +0, shape key +8, motion +0x10, parent +0x18}. Reads go through vm_read_overwrite,
   so a wrong guess about a pointer prints "unreadable" instead of faulting in the signal handler. */
static int cdp_read(uint64_t a, void *out, size_t n) {
    if (a < 0x10000 || a > UINT64_MAX - n) return 0;
    vm_size_t got = 0;
    return vm_read_overwrite(mach_task_self(), (vm_address_t)a, n, (vm_address_t)out, &got) == KERN_SUCCESS && got == n;
}
static uint64_t cdp_u64(uint64_t a) { uint64_t v = 0; return cdp_read(a, &v, 8) ? v : 0; }
static void cdp_where(char *s, size_t n, uint64_t v) {   /* main+off for code / data of main, the value otherwise */
    const uint64_t base = (uintptr_t)g_cdp_main;
    snprintf(s, n, v >= base && v < base + 0x4000000 ? "main+%#llx" : "%#llx", (unsigned long long)(v >= base && v < base + 0x4000000 ? v - base : v));
}
static void cdp_hex(const char *tag, uint64_t a, size_t n) {   /* n bytes as 64-bit words, 8 per line */
    uint64_t w[64]; if (n > sizeof w) n = sizeof w;
    if (!cdp_read(a, w, n)) { fprintf(stderr, "[cdpoint-raw] %s %#llx unreadable\n", tag, (unsigned long long)a); return; }
    for (size_t i = 0; i < n / 8; i += 8) {
        char line[256]; size_t k = 0;
        for (size_t j = i; j < i + 8 && j < n / 8; j++) k += (size_t)snprintf(line + k, sizeof line - k, " %016llx", (unsigned long long)w[j]);
        fprintf(stderr, "[cdpoint-raw] %s %#llx+%#zx:%s\n", tag, (unsigned long long)a, i * 8, line);
    }
}
static void cdp_strings(const char *tag, uint64_t a, size_t n) {   /* each word of the object that points at text (a name) */
    uint64_t w[64]; if (n > sizeof w) n = sizeof w;
    if (!cdp_read(a, w, n)) return;
    for (size_t i = 0; i < n / 8; i++) {
        char t[49] = {0}; if (!cdp_read(w[i] & ~1ull, t, 48)) continue;   /* hkStringPtr keeps a flag in bit 0 */
        size_t len = 0; while (len < 48 && t[len] >= 0x20 && t[len] < 0x7f) len++;
        if (len >= 4 && (len == 48 || !t[len])) fprintf(stderr, "[cdpoint-raw] %s %#llx+%#zx -> \"%.48s\"\n", tag, (unsigned long long)a, i * 8, t);
    }
}
static void cdp_body(const char *which, uint64_t body) {
    uint64_t b = body, root = 0; char s[40];
    for (int d = 0; d < 8 && b; d++) {
        const uint64_t shape = cdp_u64(b), motion = cdp_u64(b + 0x10), parent = cdp_u64(b + 0x18);
        uint32_t key = 0; cdp_read(b + 8, &key, 4); cdp_where(s, sizeof s, cdp_u64(shape));
        fprintf(stderr, "[cdpoint-body] %s depth %d cdBody %#llx shape %#llx (vtable %s) key %#x motion %#llx parent %#llx\n",
                which, d, (unsigned long long)b, (unsigned long long)shape, s, key, (unsigned long long)motion, (unsigned long long)parent);
        char tag[48]; snprintf(tag, sizeof tag, "%s.d%d.shape", which, d); cdp_hex(tag, shape, 0x80);
        float m[16]; if (cdp_read(motion, m, sizeof m))
            fprintf(stderr, "[cdpoint-body] %s depth %d motion: %g %g %g %g | %g %g %g %g | %g %g %g %g | %g %g %g %g\n", which, d,
                    m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11], m[12], m[13], m[14], m[15]);
        root = b; b = parent;
    }
    char tag[48]; snprintf(tag, sizeof tag, "%s.root", which); cdp_hex(tag, root, 0x80);
    int8_t off = 0; if (!cdp_read(root + 0x20, &off, 1)) return;
    const uint64_t owner = root + (uint64_t)(int64_t)off; cdp_where(s, sizeof s, cdp_u64(owner));
    fprintf(stderr, "[cdpoint-body] %s root %#llx owner offset %d -> owner %#llx (vtable %s)\n", which, (unsigned long long)root, off, (unsigned long long)owner, s);
    snprintf(tag, sizeof tag, "%s.owner", which); cdp_hex(tag, owner, 0x200); cdp_strings(tag, owner, 0x200);
    const uint64_t user = cdp_u64(owner + 0x18); snprintf(tag, sizeof tag, "%s.owner.user", which); cdp_hex(tag, user, 0x100); cdp_strings(tag, user, 0x200);
}
static _Atomic uint64_t g_cdp_detail_col; static _Atomic int g_cdp_details;
static void cdp_detail(uint64_t col, uint32_t cap, uint64_t pt) {   /* a collector's first logged growth and its 64k one, 6 dumps at most */
    if (atomic_exchange(&g_cdp_detail_col, col) == col && cap < 65536) return;
    if (atomic_fetch_add(&g_cdp_details, 1) >= 6) return;
    fprintf(stderr, "[cdpoint-body] detail: collector %#llx at %u points\n", (unsigned long long)col, cap);
    cdp_hex("collector", col, 0x40); cdp_hex("cdPoint", pt, 0x40);
    cdp_body("A", cdp_u64(pt + 0x30)); cdp_body("B", cdp_u64(pt + 0x38));
}
static void cdp_chain(char *chain, size_t size, uint64_t lr, uint64_t fp) {
    const uint64_t base = (uintptr_t)g_cdp_main; size_t n = 0; char s[40];
    cdp_where(s, sizeof s, lr); n += (size_t)snprintf(chain + n, size - n, " lr %s", s);
    for (int d = 0; d < 14 && fp && !(fp & 15) && n < size - 24; d++) {
        const uint64_t next = cdp_u64(fp), ret = cdp_u64(fp + 8); (void)base;
        cdp_where(s, sizeof s, ret); n += (size_t)snprintf(chain + n, size - n, " < %s", s);
        if (next <= fp) break;
        fp = next;
    }
}
static int botw_cdp_cast_hook(ucontext_t *u) {
    uint64_t *x = u->uc_mcontext->__ss.__x;
    u->uc_mcontext->__ss.__sp -= 0x110; u->uc_mcontext->__ss.__pc += 4;   /* the instruction the brk took */
    const uint64_t calls = atomic_fetch_add(&g_cdp_casts, 1), self = x[0], input = x[1];
    float from[3] = {0}, rot[4] = {0}, to[4] = {0}, tol[2] = {0}, radius = 0; uint8_t type = 0xff;
    cdp_read(self + 0x18, from, sizeof from); cdp_read(self + 0x30, rot, sizeof rot); cdp_read(input, to, sizeof to); cdp_read(input + 16, tol, sizeof tol);
    const uint64_t shape = cdp_u64(cdp_u64(cdp_u64(self + 8) + 0x78) + 0x20);
    cdp_read(shape + 0x10, &type, 1); cdp_read(shape + 0x18, &radius, 4);
    const float dx = to[0] - from[0], dy = to[1] - from[1], dz = to[2] - from[2], path = sqrtf(dx * dx + dy * dy + dz * dz);
    if (!calls) fprintf(stderr, "[cdpoint-cast] first cast (the trace works): from %g %g %g to %g %g %g, shape type %u radius %g\n", from[0], from[1], from[2], to[0], to[1], to[2], type, radius);
    if (!(path > 50 || radius > 50 || path != path) || atomic_fetch_add(&g_cdp_cast_logged, 1) >= 40) return 1;
    char chain[600], vt[40]; cdp_chain(chain, sizeof chain, u->uc_mcontext->__ss.__lr, u->uc_mcontext->__ss.__fp); cdp_where(vt, sizeof vt, cdp_u64(self));
    fprintf(stderr, "[cdpoint-cast] thread %#x cast %llu: this %#llx (vtable %s) from %g %g %g to %g %g %g (w %g) path %g m, rotation %g %g %g %g, tolerances %g %g, shape %#llx type %u radius %g;%s\n",
            runtime_thread_current_handle(), (unsigned long long)calls, (unsigned long long)self, vt, from[0], from[1], from[2], to[0], to[1], to[2], to[3], path,
            rot[0], rot[1], rot[2], rot[3], tol[0], tol[1], (unsigned long long)shape, type, radius, chain);
    cdp_hex("cast.this", self, 0x80); cdp_strings("cast.this", self, 0x80);
    const uint64_t owner = cdp_u64(self + 8); cdp_hex("cast.this[8]", owner, 0x100); cdp_strings("cast.this[8]", owner, 0x100);
    cdp_hex("cast.shape", shape, 0x40);
    return 1;
}
static int botw_cdp_cam_hook(ucontext_t *u) {
    const uint64_t cam = u->uc_mcontext->__ss.__x[19];
    __uint128_t one_half = 0; const float h = 0.5f; memcpy(&one_half, &h, 4);
    u->uc_mcontext->__ns.__v[1] = one_half; u->uc_mcontext->__ss.__pc += 4;   /* the instruction the brk took */
    const uint64_t calls = atomic_fetch_add(&g_cdp_cams, 1);
    float f[4] = {0}; if (!cdp_read(cam + 0x964, f, sizeof f)) return 1;   /* fov, +0x968, aspect, near */
    /* From the first frame whose near distance is 100 m or more (a cutscene's long shot): the camera's three 0x38-byte
       view sets (+0x8d0, +0x908, +0x940: position, look-at, up, fov, +0x28, aspect, near, far) for 30 frames, to see
       which set the current one comes from and how far (fixed step against real-time step). */
    static _Atomic int sets_left = -1;
    if (f[3] >= 100.0f && atomic_load(&sets_left) < 0) atomic_store(&sets_left, 30);
    if (atomic_load(&sets_left) > 0) {
        atomic_fetch_sub(&sets_left, 1);
        for (int k = 0; k < 3; k++) {
            float v[14]; if (!cdp_read(cam + 0x8d0 + 0x38 * (uint64_t)k, v, sizeof v)) continue;
            fprintf(stderr, "[cdpoint-set] call %llu camera %#llx +%#x: pos %g %g %g at %g %g %g up %g %g %g fov %g +0x28 %g aspect %g near %g far %g\n",
                    (unsigned long long)calls, (unsigned long long)cam, 0x8d0 + 0x38 * k, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11], v[12], v[13]);
        }
        cdp_hex("cam+0x800", cam + 0x800, 0x200);
    }
    int changed = 0; for (int i = 0; i < 4; i++) if (fabsf(f[i] - g_cdp_cam_last[i]) > 0.001f * fmaxf(1.0f, fabsf(f[i])) || f[i] != f[i]) changed = 1;
    const int odd = !(f[0] < 2.0f) || !(f[3] < 50.0f);
    if (!changed && !odd) return 1;
    memcpy(g_cdp_cam_last, f, sizeof f);
    if (atomic_fetch_add(&g_cdp_cam_logged, 1) >= 400) return 1;
    char vt[40]; cdp_where(vt, sizeof vt, cdp_u64(cam));
    fprintf(stderr, "[cdpoint-cam] thread %#x call %llu camera %#llx (vtable %s): fov %g, +0x968 %g, aspect %g, near %g\n",
            runtime_thread_current_handle(), (unsigned long long)calls, (unsigned long long)cam, vt, f[0], f[1], f[2], f[3]);
    if (!odd || atomic_fetch_add(&g_cdp_cam_dumps, 1) >= 3) return 1;
    char chain[600]; cdp_chain(chain, sizeof chain, u->uc_mcontext->__ss.__lr, u->uc_mcontext->__ss.__fp);
    fprintf(stderr, "[cdpoint-cam] odd camera values;%s\n", chain);
    cdp_hex("cam", cam, 0x200); cdp_strings("cam", cam, 0x200);
    cdp_hex("cam+0x900", cam + 0x900, 0x100);
    return 1;
}
static int botw_cdp_heap_hook(ucontext_t *u) {
    uint64_t *x = u->uc_mcontext->__ss.__x; const uint64_t router = x[0];
    x[0] = cdp_u64(router + 88); u->uc_mcontext->__ss.__pc += 4;   /* the instruction the brk took */
    int32_t want = 0; cdp_read(x[19], &want, 4);   /* x19 = &new size, w20 = old size */
    static _Atomic int first_mid;
    const int mid = want >= (8 << 10) && want < (4 << 20) && !atomic_exchange(&first_mid, 1);   /* the structure once, before any trouble */
    if ((want < (4 << 20) && !mid) || atomic_fetch_add(&g_cdp_heap_logged, 1) >= 12) return 1;
    const uint64_t heap = x[0]; char vt[40]; cdp_where(vt, sizeof vt, cdp_u64(heap));
    char chain[600]; cdp_chain(chain, sizeof chain, u->uc_mcontext->__ss.__lr, u->uc_mcontext->__ss.__fp);
    fprintf(stderr, "[cdpoint-heap] thread %#x realloc %#llx: %u -> %d bytes; router %#llx heap %#llx (vtable %s);%s\n", runtime_thread_current_handle(),
            (unsigned long long)x[21], (unsigned)x[20], want, (unsigned long long)router, (unsigned long long)heap, vt, chain);
    cdp_hex("router", router, 0x80);
    cdp_hex("heap", heap, 0x100); cdp_strings("heap", heap, 0x100);
    /* The thread heap's +8 is its parent (a free-list allocator: <= 640 bytes from its lists, larger ones from the
       object at its +0x40, main+0x1ee1260). That one and two levels of what it points at, with their classes. */
    const uint64_t parent = cdp_u64(heap + 8), large = cdp_u64(parent + 0x40);
    cdp_where(vt, sizeof vt, cdp_u64(parent)); fprintf(stderr, "[cdpoint-heap] parent %#llx (vtable %s)\n", (unsigned long long)parent, vt);
    cdp_hex("parent", parent, 0x200);
    cdp_where(vt, sizeof vt, cdp_u64(large)); fprintf(stderr, "[cdpoint-heap] large %#llx (vtable %s)\n", (unsigned long long)large, vt);
    cdp_hex("large", large, 0x200); cdp_strings("large", large, 0x200);
    for (int i = 1; i < 64; i++) {
        const uint64_t p = cdp_u64(large + 8 * (uint64_t)i); if (p < 0x100000000ull || (p & 7) || p == large) continue;
        char tag[40]; snprintf(tag, sizeof tag, "large+%#x", i * 8); cdp_where(vt, sizeof vt, cdp_u64(p));
        fprintf(stderr, "[cdpoint-heap] %s -> %#llx (vtable %s)\n", tag, (unsigned long long)p, vt);
        cdp_hex(tag, p, 0x100); cdp_strings(tag, p, 0x100);
    }
    return 1;
}
static int botw_cdp_blend_hook(ucontext_t *u) {
    uint64_t *x = u->uc_mcontext->__ss.__x; const uint64_t mode = x[19];
    float t = 0; cdp_read(mode + 432, &t, 4);
    __uint128_t v = 0; memcpy(&v, &t, 4); u->uc_mcontext->__ns.__v[2] = v; u->uc_mcontext->__ss.__pc += 4;   /* the instruction the brk took */
    if (t >= 0.999f || atomic_fetch_add(&g_cdp_blend_logged, 1) >= 80) return 1;
    float from = 0, target = 0; memcpy(&from, &u->uc_mcontext->__ns.__v[0], 4);   /* s0: [mode+388]; s1: target - from */
    memcpy(&target, &u->uc_mcontext->__ns.__v[1], 4); target += from;
    char vt[40], chain[600]; cdp_where(vt, sizeof vt, cdp_u64(mode)); cdp_chain(chain, sizeof chain, u->uc_mcontext->__ss.__lr, u->uc_mcontext->__ss.__fp);
    fprintf(stderr, "[cdpoint-blend] thread %#x mode %#llx (vtable %s): t %g, fov from %g to %g -> %g;%s\n", runtime_thread_current_handle(),
            (unsigned long long)mode, vt, t, from, target, from + (target - from) * t, chain);
    float f[144]; if (!cdp_read(mode, f, sizeof f)) return 1;
    for (int i = 0; i < 144; i += 12) {
        char line[400]; size_t n = 0;
        for (int j = i; j < i + 12; j++) n += (size_t)snprintf(line + n, sizeof line - n, " %g", f[j]);
        fprintf(stderr, "[cdpoint-blend] mode+%#x:%s\n", i * 4, line);
    }
    return 1;
}
static void cdp_heap(void) {   /* the allocator _reserveMore uses ([main+0x2c81458]); its name if it keeps one */
    const uint64_t a = cdp_u64((uintptr_t)g_cdp_main + 0x2c81458); char vt[40]; cdp_where(vt, sizeof vt, cdp_u64(a));
    fprintf(stderr, "[cdpoint-heap] allocator %#llx (vtable %s)\n", (unsigned long long)a, vt);
    cdp_hex("heap", a, 0x100); cdp_strings("heap", a, 0x100);
    for (int i = 1; i <= 4; i++) { const uint64_t p = cdp_u64(a + 8 * (uint64_t)i); char tag[24]; snprintf(tag, sizeof tag, "heap[%d]", i); cdp_hex(tag, p, 0x80); cdp_strings(tag, p, 0x100); }
}
static int botw_cdp_hook(ucontext_t *u) {
    uint64_t *x = u->uc_mcontext->__ss.__x, col = x[20], pt = x[19];
    x[1] = col + 0x10;   /* the instruction the brk took */
    u->uc_mcontext->__ss.__pc += 4;
    const uint64_t grows = atomic_fetch_add(&g_cdp_grows, 1);
    const uint32_t count = U32(col + 0x18), cap = U32(col + 0x1c) & 0x3fffffffu;
    if (!grows) fprintf(stderr, "[cdpoint] first growth (the trace works): collector %#llx, %u points\n", (unsigned long long)col, cap);
    if (cap < g_cdp_min || atomic_fetch_add(&g_cdp_logged, 1) >= 200) return 1;
    const float *f = (const float *)(uintptr_t)pt;   /* hkContactPoint: position xyzw, separating normal xyzw */
    char chain[400]; size_t n = 0; uint64_t fp = u->uc_mcontext->__ss.__fp; const uint64_t base = (uintptr_t)g_cdp_main;
    n += (size_t)snprintf(chain + n, sizeof chain - n, " lr main+%#llx", (unsigned long long)(u->uc_mcontext->__ss.__lr - base));
    for (int d = 0; d < 12 && fp && !(fp & 15) && n < sizeof chain - 24; d++) {
        const uint64_t next = U64(fp), ret = U64(fp + 8);
        n += (size_t)snprintf(chain + n, sizeof chain - n, ret >= base && ret < base + 0x4000000 ? " < main+%#llx" : " < %#llx", (unsigned long long)(ret >= base && ret < base + 0x4000000 ? ret - base : ret));
        if (next <= fp) break;
        fp = next;
    }
    fprintf(stderr, "[cdpoint] thread %#x collector %#llx: %u points, growing from %u (growth %llu); point %g %g %g %g normal %g %g %g dist %g; bodies %#llx %#llx;%s\n",
            runtime_thread_current_handle(), (unsigned long long)col, count, cap, (unsigned long long)atomic_load(&g_cdp_grows),
            f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7], (unsigned long long)U64(pt + 0x30), (unsigned long long)U64(pt + 0x38), chain);
    cdp_detail(col, cap, pt);
    if (cap >= 65536) cdp_heap();
    return 1;
}
#endif
#ifdef GAME_BOTW190
/* TOTK_ARROW_LOG=1 (diagnostics, an arrow's fall above 30 fps): the fall update of an arrow (main+0x5ee668, x20 = the
   arrow) makes its velocity the last one's direction x its speed plus a gravity vector: the stored velocity at +0x110 is
   in metres per console frame (x 30 for its body), the gravity's Y part comes from +0x108. A brk takes `fadd s9, s2, s1`
   (main+0x5ee738), after the gravity's load: s1 is the gravity this update adds, s2 the vertical part of direction x
   speed. One line per update: time, the arrow, the frame step's ratio, s1, s2 and the last velocity. */
enum { ARROW_LOG_SITE = 0x5ee738 };
static const uint32_t ARROW_LOG_WORD = 0x1e212849u;   /* fadd s9, s2, s1 */
static uint8_t *g_arrow_main; static int g_arrow_on; static _Atomic uint64_t g_arrow_lines;
void arrow_log_arm(Module *m) {
    const char *e = getenv("TOTK_ARROW_LOG");
    if (!e || !*e || !strcmp(e, "0") || ios_code()) return;
    uint32_t w; memcpy(&w, m->base + ARROW_LOG_SITE, 4);
    if (w != ARROW_LOG_WORD) { fprintf(stderr, "[botw] TOTK_ARROW_LOG: main+%#x is %08x, not %08x: not armed\n", ARROW_LOG_SITE, w, ARROW_LOG_WORD); return; }
    uint32_t b = 0xd4200000u | (0x7c0u << 5); memcpy(m->base + ARROW_LOG_SITE, &b, 4);
    g_arrow_main = m->base; g_arrow_on = 1;
    fprintf(stderr, "[botw] TOTK_ARROW_LOG: each falling arrow's update is logged (main+%#x)\n", ARROW_LOG_SITE);
}
static int botw_arrow_hook(ucontext_t *u) {
    float g, s2; memcpy(&g, &u->uc_mcontext->__ns.__v[1], 4); memcpy(&s2, &u->uc_mcontext->__ns.__v[2], 4);
    const float s9 = s2 + g; __uint128_t v = 0; memcpy(&v, &s9, 4);
    u->uc_mcontext->__ns.__v[9] = v; u->uc_mcontext->__ss.__pc += 4;   /* the instruction the brk took */
    if (atomic_fetch_add(&g_arrow_lines, 1) >= 20000) return 1;
    const uint64_t a = u->uc_mcontext->__ss.__x[20]; const float *vel = (const float *)(uintptr_t)(a + 0x110);
    float ratio = 1; if (frame_step_data) { uint64_t bits = atomic_load(frame_step_data); memcpy(&ratio, &bits, 4); }
    fprintf(stderr, "[arrow] %.4f arrow %#llx ratio %.4f gravity %.5f dir_y %.5f velocity %.5f %.5f %.5f\n",
            clock_gettime_nsec_np(CLOCK_UPTIME_RAW) * 1e-9, (unsigned long long)a, ratio, g, s2, vel[0], vel[1], vel[2]);
    return 1;
}
/* TOTK_SOUND_FRAME_LOG=1 (diagnostics, the sound's clock above 30 fps): once a frame main+0x1550fcc hands the sound
   system the VFR's delta frame (s0, from main+0x59c788), at least a floor (s1, 0.5 as shipped), in console frames: s8,
   which steps the audio frame (main+0xf07808) and is stored at +0x84 of [main+0x1e37038]. A brk takes the select
   `fcsel s8, s1, s0, mi` (main+0x155100c). Once a second of real time: frames, the game's delta and the sound's in
   seconds (sum / 30) and their ratio to the real time, the delta's range, the floor and how many frames it set. */
enum { SND_LOG_SITE = 0x155100c };
static const uint32_t SND_LOG_WORD = 0x1e204c28u;   /* fcsel s8, s1, s0, mi */
static uint8_t *g_snd_main; static int g_snd_on;
void snd_log_arm(Module *m) {
    const char *e = getenv("TOTK_SOUND_FRAME_LOG");
    if (!e || !*e || !strcmp(e, "0") || ios_code()) return;
    uint32_t w; memcpy(&w, m->base + SND_LOG_SITE, 4);
    if (w != SND_LOG_WORD) { fprintf(stderr, "[botw] TOTK_SOUND_FRAME_LOG: main+%#x is %08x, not %08x: not armed\n", SND_LOG_SITE, w, SND_LOG_WORD); return; }
    uint32_t b = 0xd4200000u | (0x7c1u << 5); memcpy(m->base + SND_LOG_SITE, &b, 4);
    g_snd_main = m->base; g_snd_on = 1;
    fprintf(stderr, "[botw] TOTK_SOUND_FRAME_LOG: the sound system's frame is summed each second (main+%#x)\n", SND_LOG_SITE);
}
static int botw_snd_hook(ucontext_t *u) {   /* one caller, the frame loop: plain statics */
    static uint64_t t0; static unsigned frames, floored; static double game, sound; static float lo, hi, floor_lo, floor_hi;
    float d, f; memcpy(&d, &u->uc_mcontext->__ns.__v[0], 4); memcpy(&f, &u->uc_mcontext->__ns.__v[1], 4);
    const float s8 = d < f ? f : d;   /* mi after fcmp s0, s1: s0 < s1 (a NaN keeps s0, as the select does) */
    __uint128_t v = 0; memcpy(&v, &s8, 4);
    u->uc_mcontext->__ns.__v[8] = v; u->uc_mcontext->__ss.__pc += 4;   /* the instruction the brk took */
    const uint64_t now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    if (!t0) { t0 = now; return 1; }
    if (!frames) { lo = hi = d; floor_lo = floor_hi = f; }
    frames++; floored += d < f; game += d / 30.0; sound += s8 / 30.0;
    if (d < lo) lo = d; if (d > hi) hi = d; if (f < floor_lo) floor_lo = f; if (f > floor_hi) floor_hi = f;
    const double real = (now - t0) * 1e-9;
    if (real < 1.0) return 1;
    fprintf(stderr, "[sound-frame] %.3f s real, %u frames: game %.3f s (x%.3f), sound %.3f s (x%.3f); delta %.4f-%.4f, floor %.4f-%.4f, floored %u\n",
            real, frames, game, game / real, sound, sound / real, lo, hi, floor_lo, floor_hi, floored);
    t0 = now; frames = floored = 0; game = sound = 0;
    return 1;
}
#endif
int botw_jq_hook(void *context) {   /* SIGTRAP from loader.c crash(): 1 = it was one of ours, handled */
#ifdef GAME_BOTW190
    if (g_arrow_on && ((ucontext_t *)context)->uc_mcontext->__ss.__pc == (uintptr_t)g_arrow_main + ARROW_LOG_SITE) return botw_arrow_hook(context);
#endif
#ifdef GAME_BOTW160
    if (g_pad_log_on && ((ucontext_t *)context)->uc_mcontext->__ss.__pc == (uintptr_t)g_pad_main + PAD_LOOP) return botw_pad_hook(context);
    if (g_cdp_on && ((ucontext_t *)context)->uc_mcontext->__ss.__pc == (uintptr_t)g_cdp_main + CDP_SITE) return botw_cdp_hook(context);
    if (g_cdp_cast_on && ((ucontext_t *)context)->uc_mcontext->__ss.__pc == (uintptr_t)g_cdp_main + CDP_CAST_SITE) return botw_cdp_cast_hook(context);
    if (g_cdp_heap_on && ((ucontext_t *)context)->uc_mcontext->__ss.__pc == (uintptr_t)g_cdp_main + CDP_HEAP_SITE) return botw_cdp_heap_hook(context);
    if (g_cdp_blend_on && ((ucontext_t *)context)->uc_mcontext->__ss.__pc == (uintptr_t)g_cdp_main + CDP_BLEND_SITE) return botw_cdp_blend_hook(context);
    if (g_cdp_cam_on && ((ucontext_t *)context)->uc_mcontext->__ss.__pc == (uintptr_t)g_cdp_main + CDP_CAM_SITE) return botw_cdp_cam_hook(context);
#endif
#ifdef GAME_BOTW190
    if (g_snd_on && ((ucontext_t *)context)->uc_mcontext->__ss.__pc == (uintptr_t)g_snd_main + SND_LOG_SITE) return botw_snd_hook(context);
#endif
    if (!g_jq_on) return 0;
    ucontext_t *u = context; uint64_t pc = u->uc_mcontext->__ss.__pc, *x = u->uc_mcontext->__ss.__x;
    int site = -1; for (int i = 0; i < JQ_SITES; i++) if (pc == (uintptr_t)g_jq_main + g_jq_site[i].off) site = i;
    if (site < 0) return 0;
    uint64_t th = 0; pthread_threadid_np(NULL, &th); uint32_t h = runtime_thread_current_handle();
    uint64_t next_pc = pc + 4;
    switch (site) {
    case JQ_TAKE: {
        int k = jq_slot(th);
        uint64_t jq = x[21], job = U64(x[9] + x[8]); uint32_t i = (uint32_t)x[25];
        uint32_t count = U32(jq + 0x80), total = U32(jq + 0x90), next = U32(jq + 0x94);
        x[0] = job; atomic_fetch_add(&g_jq_n, 1);
        if ((i >= count || i >= total) && atomic_fetch_add(&g_jq_bad, 1) < 40)
            fprintf(stderr, "[jq-check] thread %#x runs index %u of queue %#llx: count %u total %u next %u end %lld (job %#llx)\n",
                    h, i, (unsigned long long)jq, count, total, next, (long long)x[22], (unsigned long long)job);
        for (int j = 0; j < 64; j++) if (j != k && job && atomic_load(&g_jq_run[j].job) == job && atomic_fetch_add(&g_jq_dup, 1) < 40)
            fprintf(stderr, "[jq-check] job %#llx index %u of queue %#llx started by thread %#x while thread %#x runs it (index %u of queue %#llx, for %.3f ms); count %u total %u next %u\n",
                    (unsigned long long)job, i, (unsigned long long)jq, h, atomic_load(&g_jq_run[j].handle), atomic_load(&g_jq_run[j].index),
                    (unsigned long long)atomic_load(&g_jq_run[j].jq), jq_ms(atomic_load(&g_jq_run[j].since)), count, total, next);
        if (k >= 0) { atomic_store(&g_jq_run[k].jq, jq); atomic_store(&g_jq_run[k].index, i); atomic_store(&g_jq_run[k].handle, h);
                      atomic_store(&g_jq_run[k].since, mach_absolute_time()); atomic_store(&g_jq_run[k].job, job); }
        break; }
    case JQ_DONE: {
        int k = jq_slot(th); x[26] += 1; if (k >= 0) atomic_store(&g_jq_run[k].job, 0);
        uint64_t n = atomic_load(&g_jq_n);
        if ((n & 0x3ffff) == 0)
            fprintf(stderr, "[jq-check] %llu jobs run, %llu past the count / total, %llu run twice at once; %llu sync waits, %llu returned while the worker ran, %llu syncs ended with a worker busy, %llu wakes left a busy worker's idle event\n",
                    (unsigned long long)n, (unsigned long long)atomic_load(&g_jq_bad), (unsigned long long)atomic_load(&g_jq_dup),
                    (unsigned long long)atomic_load(&g_sync_waits), (unsigned long long)atomic_load(&g_sync_busy),
                    (unsigned long long)atomic_load(&g_sync_end_busy), (unsigned long long)atomic_load(&g_wake_skip_busy));
        break; }
    case SYNC_PRE: {   /* x20 = worker + 0x170 (its idle event) */
        uint64_t w = x[20] - 0x170; int k = jq_slot(th);
        if (k >= 0) { g_pre[k].state = U32(x[20]); g_pre[k].status = U32(w + 0x100); g_pre[k].jq = U64(w + 0x130); g_pre[k].ring = U32(w + 0x120); }
        x[0] = x[20]; break; }
    case SYNC_POST: {
        uint64_t w = x[20] - 0x170; int k = jq_slot(th);
        if (x[0] & 1) {
            __typeof__(g_pre[0]) pre = {0}; if (k >= 0) pre = g_pre[k];
            atomic_fetch_add(&g_sync_waits, 1);
            uint32_t status = U32(w + 0x100); uint64_t jq = U64(w + 0x130);
            if ((status != 0 || jq != 0) && atomic_fetch_add(&g_sync_busy, 1) < 40)
                fprintf(stderr, "[jq-check] sync (thread %#x): the wait on worker %#llx (core %u) returned while it runs queue %#llx (status %u, ring %u, event %u); before the wait: event %u, status %u, queue %#llx, ring %u\n",
                        h, (unsigned long long)w, U32(w + 0xfc), (unsigned long long)jq, status, U32(w + 0x120), U32(x[20]),
                        pre.state, pre.status, (unsigned long long)pre.jq, pre.ring);
        } else next_pc = (uintptr_t)g_jq_main + 0x13a0424u;
        break; }
    case SYNC_END: {   /* x19 = the worker manager */
        uint64_t mgr = x[19]; uint32_t n = U32(mgr + 0x78); uint64_t arr = U64(mgr + 0x80);
        for (uint32_t i = 0; i < n && i < 8; i++) { uint64_t w = U64(arr + 8 * i); uint32_t status = U32(w + 0x100), ring = U32(w + 0x120); uint64_t jq = U64(w + 0x130);
            if ((status != 0 || ring != 0 || jq != 0) && atomic_fetch_add(&g_sync_end_busy, 1) < 40)
                fprintf(stderr, "[jq-check] sync (thread %#x) returns while worker %u (core %u) has status %u, queue %#llx, ring %u, idle event %u\n",
                        h, i, U32(w + 0xfc), status, (unsigned long long)jq, ring, U32(w + 0x170)); }
        *(uint32_t *)(uintptr_t)(mgr + 0x98) = 0; break; }
    case WAKE_SKIP: {  /* x20 = the worker, w9 = its ring count */
        uint64_t w = x[20];
        if ((uint32_t)x[9] == 0) {
            uint32_t status = U32(w + 0x100); uint64_t jq = U64(w + 0x130);
            if ((status != 0 || jq != 0) && atomic_fetch_add(&g_wake_skip_busy, 1) < 40)
                fprintf(stderr, "[jq-check] wake (thread %#x): worker core %u has an empty ring but runs queue %#llx (status %u, idle event %u): its idle event stays as it is\n",
                        h, U32(w + 0xfc), (unsigned long long)jq, status, U32(w + 0x170));
            next_pc = (uintptr_t)g_jq_main + 0x13a03a4u;
        }
        break; }
    }
    u->uc_mcontext->__ss.__pc = next_pc; return 1;
}
#undef U32
#undef U64
int runtime_render_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }   /* no scene size above 1600x900 for the heaps (romfs.c) */
/* Output size, 1.6.0: key 3 cycles off -> MetalFX 2K -> native 2K -> off, as on Tears of the Kingdom 1.4.3 (user
   2026-10-23). The game takes its TV size from two places (both found in the code): a function-local static {1920, 1080}
   at main+0x2cceb10 that six guarded initialisers write (the framework makes the swapchain from it once at the start; the
   system task's TV size, the dungeon map and the noise gauge read it), and the docked branch of the display-mode function
   (main+0x1821670..0x18216ac), which writes the screen and render widths (+0x1290: 1920.0 and the shipped 1600.0), the
   system task's TV size (+0x4c0, which Renderer::calc pushes to the TV display every frame) and the window crop.
   TOTK_OUTPUT_RES unset or auto (the default): the initialisers make a 2560x1440 swapchain, the docked branch takes its
   sizes from the data page after the module (+16 {screen, render width} floats, +24 {width, height}), starting at
   1920x1080 drawn in the swapchain's top-left (the window crop), and key 3 rewrites them and asks the display-mode
   function to apply the current mode again (+0x123d = +0x123e of *(main+0x2cceaf0), as the game itself does at
   main+0x1821624; it takes the request under its lock at main+0x1821644). The static follows the canvas after the start.
   <w>x<h>: that size from the start, fixed. 0: the shipped 1920x1080 swapchain, no switching (patch_render_1080 then
   renders the scene at 1080p). Heaps are fixed in the code (no HeapDef): render targets 115 -> 320 MiB, the graphics
   system (the swapchain) 48 -> 64 MiB, SetMemoryHeapSize and the root block +224 MiB, the host's application pool the
   same (runtime_output_res_extra_bytes, services.c); native 2K was played without a heap failure (user 2026-10-23).
   1.9.0 (2026-10-23): the same design. The static is main+0x1e43dc0 (three guarded initialisers; main+0xdf199c and
   main+0xe20ce4 read it in play through its getter main+0x1261880), the graphics object main+0x1e43df0, and the mode
   bytes +0x11bd (request, 0xff = none) / +0x11be (current): main+0x1265b6c is the game's own "apply again"
   ([+0x11bd] = [+0x11be] under the lock at +0x1178), main+0x1265b9c hands a request to the display-mode routine
   main+0x1266074, whose jump table (main+0x1725916) sends modes 0 and 2 to the docked branch. That branch stores the
   {screen, render} floats at +0x1210, passes {width, height} at [sp] to main+0x106dc70 (the system task's TV size, +0x4c0;
   it only reads the pair) and then sets the viewport (w3 / w4) through main+0xe9bb04. Six words of it now load from the
   data page (+16 floats, +24 size) and take the viewport from the pair at [sp]:
     main+0x12660bc  mov x8, #0x44f00000         -> adrp x8, <data page>
     main+0x12660c8  movk x8, #0x44c8, lsl #48   -> ldr x8, [x8, #16]
     main+0x12660d0  mov x8, #0x780              -> adrp x8, <data page>
     main+0x12660d4  movk x8, #0x438, lsl #32    -> ldr x8, [x8, #24]
     main+0x12660f0  mov w4, #0x438              -> ldr w4, [sp, #4]
     main+0x1266104  mov w3, #0x780              -> ldr w3, [sp]
   1.9.0 values (changed in play, the screen size kept): unset or auto as 1.6.0; 1440p the same
   cycle, starting at 2560x1440; screen takes the largest 16:9 size of the main display (native_k_from_screen), starts at
   it, and the settings panel's picture offers off, MetalFX 2K, native (the screen size) and native 2K + MetalFX (the
   2560x1440 canvas that MetalFX scales to the window);
   0 or 1080p the shipped size; a 16:9 <w>x<h> (native_k_parse) that size, fixed. The swapchain and the heaps are made for
   the largest size (native_heaps: 1.9.0 needs more than 1.6.0, see the GAME_BOTW190 block above). */
enum { OUT_OFF, OUT_AUTO, OUT_FIXED };
#ifdef GAME_BOTW160
enum { OUT_STATIC = 0x2cceb10, OUT_GFX = 0x2cceaf0, OUT_MODE_REQ = 0x123d, OUT_MODE_CUR = 0x123e };
#else
enum { OUT_STATIC = 0x1e43dc0, OUT_GFX = 0x1e43df0, OUT_MODE_REQ = 0x11bd, OUT_MODE_CUR = 0x11be };
#endif
static int g_out_mode = -1;
static unsigned g_out_w, g_out_h;            /* the largest canvas: the swapchain and the heaps are made for it */
static int g_out_vr;                        /* BotW160: live render size, independent fixed-size streaming. */
#ifdef GAME_BOTW160
static _Atomic uint64_t g_out_vr_requested;  /* UI -> game frame boundary; complete width/height pair. */
#endif
extern void vr_resolution(int *w,int *h);
static _Atomic uint64_t g_out_cur;           /* the canvas now, w | h << 32 */
static _Atomic uint64_t *g_out_page;         /* the data page + 16: [0] {screen, render width} floats, [1] {width, height} */
static uint8_t *g_out_main;
/* A native 4K app (build_app.py on a Mac with 16 GB or more, --native-4k / --no-native-4k decide; user 2026-11-01: as
   Tears of the Kingdom) carries extracted/<version>/native-4k: the largest canvas, the swapchain and the heaps are then
   3840x2160's, the settings panel offers native 4K, and its native 2K stays 2560x1440. An app without it keeps 2K. */
static int native_4k_app(void) {
    static int v = -1;
    if (v < 0) v = !ios_code() && (access("extracted/" TOTK_GAME_DIR "/native-4k", R_OK) == 0 ||
                                  access("extracted/" TOTK_GAME_DIR "/native-5k", R_OK) == 0);
    return v;
}
static int native_5k_app(void) {
    static int v = -1;
    if (v < 0) v = !ios_code() && access("extracted/" TOTK_GAME_DIR "/native-5k", R_OK) == 0;
    return v;
}
#ifdef GAME_BOTW160
static void output_parse(void) {
    if (g_out_mode >= 0) return;
    if (ios_code()) { g_out_mode = OUT_OFF; return; }   /* the phone: the game's own size (handheld 720p) */
    if(vr_labo_enabled()){
        int ew=0,eh=0;vr_resolution(&ew,&eh);
        if(vr_render_size_valid(ew,eh)){
            g_out_vr=1;g_out_mode=OUT_FIXED;
            g_out_w=2u*vr_render_sizes[VR_RENDER_SIZE_COUNT-1][0];g_out_h=vr_render_sizes[VR_RENDER_SIZE_COUNT-1][1];
            atomic_store(&g_out_vr_requested,2u*(unsigned)ew|((uint64_t)(unsigned)eh<<32));
            fprintf(stderr,"[vr] native target %dx%d per eye; packed canvas %ux%d; swapchain capacity %ux%u, live render selection, no desktop resolution override\n",ew,eh,2u*(unsigned)ew,eh,g_out_w,g_out_h);
            return;
        }
    }
    const char *e = getenv("TOTK_OUTPUT_RES"); unsigned a, b; char tail;
    if (e && !strcmp(e, "0")) { g_out_mode = OUT_OFF; return; }
    if (!e || !*e || !strcmp(e, "auto")) { g_out_mode = OUT_AUTO; g_out_w = native_5k_app() ? 5120 : native_4k_app() ? 3840 : 2560; g_out_h = native_5k_app() ? 2880 : native_4k_app() ? 2160 : 1440; return; }
    if (sscanf(e, "%ux%u%c", &a, &b, &tail) != 2 || a < 1280 || b < 720 || a > 5120 || b > 2880)
        runtime_fail("TOTK_OUTPUT_RES must be auto, 0 or <width>x<height> (1280x720 .. 5120x2880)");
    g_out_mode = OUT_FIXED; g_out_w = a; g_out_h = b;
}
#else
static int g_out_start_big;   /* 1: the canvas starts at the largest size (1440p, screen, <w>x<h>) */
static void output_parse(void) {
    if (g_out_mode >= 0) return;
    if (ios_code()) { g_out_mode = OUT_OFF; return; }   /* the phone: the game's own size */
    const char *e = getenv("TOTK_OUTPUT_RES"); int k = native_5k_app() ? 320 : native_4k_app() ? 240 : 160;
    g_out_mode = OUT_AUTO;
    if (e && (!strcmp(e, "0") || !strcasecmp(e, "1080p"))) { g_out_mode = OUT_OFF; return; }
    if (e && !strcasecmp(e, "1440p")) g_out_start_big = 1;
    else if (e && !strcmp(e, "screen")) {
        unsigned w, h; native_screen_pixels(&w, &h); k = native_k_from_screen(w, h);
        if (!k) { fprintf(stderr, "[botw] native size from the screen: main display %ux%u has no 16:9 size above 1920x1080; shipped canvas\n", w, h); g_out_mode = OUT_OFF; return; }
        fprintf(stderr, "[botw] native size from the screen: main display %ux%u (native mode) -> %ux%u\n", w, h, 16u * k, 9u * k);
        g_out_start_big = 1;
    } else if (e && *e && strcmp(e, "auto")) {
        if ((k = native_k_parse(e)) < 0) runtime_fail("TOTK_OUTPUT_RES: Breath of the Wild 1.9.0 takes auto, screen, 1440p, 1080p or 0, or a fixed 16:9 size above 1920x1080 up to 5120x2880 with a width that is a multiple of 128 (2560x1440, 3840x2160, 5120x2880)");
        g_out_mode = OUT_FIXED; g_out_start_big = 1;
    }
    g_out_w = 16u * k; g_out_h = 9u * k;
}
#endif
int runtime_output_res(unsigned *w, unsigned *h) {
    output_parse();
    if (g_out_mode == OUT_OFF) return 0;
    if (w) *w = g_out_w;
    if (h) *h = g_out_h;
    return 1;
}
uint64_t runtime_output_size_current(void) { uint64_t c = atomic_load(&g_out_cur); return c ? c : 1920ull | (1080ull << 32); }
#ifdef GAME_BOTW160
/* 1.6.0's heaps for a canvas of w x h (2026-11-01, for native 4K): linear in the canvas pixels through the shipped
   1920x1080 sizes and the 2K ones played since 2026-10-23 (render targets 115 -> 320 MiB, the graphics system 48 -> 64
   MiB, the memory heap and the root block +224 MiB), so 2K is unchanged; 3840x2160 gives 912 / 112 / +864 MiB. */
static void heaps160(unsigned w, unsigned h, unsigned *render_mib, unsigned *gfx_mib, unsigned *extra_mib) {
    botw160_output_heaps(w, h, render_mib, gfx_mib, extra_mib);
}
uint64_t runtime_output_res_extra_bytes(void) {   /* services.c adds it to the application pool */
    unsigned w, h, render, gfx, extra;
    if (!runtime_output_res(&w, &h)) return 0;
    heaps160(w, h, &render, &gfx, &extra);
    return (uint64_t)extra << 20;
}
#else
uint64_t runtime_output_res_extra_bytes(void) {   /* services.c adds it to the application pool */
    if (!runtime_output_res(NULL, NULL)) return 0;
    unsigned display, gpu, extra; native_heaps((int)(g_out_w / 16), &display, &gpu, &extra);
    return (uint64_t)extra << 20;   /* the memory and root heaps are this much bigger */
}
#endif
static uint64_t output_floats(unsigned screen, unsigned render) {
    float a = (float)screen, b = (float)render; uint32_t x, y; memcpy(&x, &a, 4); memcpy(&y, &b, 4);
    return x | ((uint64_t)y << 32);
}
static void output_page(unsigned w, unsigned h) {   /* what the docked branch writes from its next run on */
    const char *e = getenv("TOTK_RENDER_RES");
    unsigned render = w == 1920 && h == 1080 && e && !strcmp(e, "900") ? 1600 : w;   /* the shipped 1600x900 scene at 1080p only */
    atomic_store(&g_out_page[0], output_floats(w, render));
    atomic_store(&g_out_page[1], w | ((uint64_t)h << 32));
    atomic_store(&g_out_cur, w | ((uint64_t)h << 32));
}
static void output_static(void) { uint64_t c = atomic_load(&g_out_cur); memcpy(g_out_main + OUT_STATIC, &c, 8); }
static int output_reapply(void) {
    uint64_t g; memcpy(&g, g_out_main + OUT_GFX, 8);
    if (!g) return 0;
    volatile uint8_t *gfx = (volatile uint8_t *)(uintptr_t)g;
    uint8_t mode = gfx[OUT_MODE_CUR];
    if (mode != 0 && mode != 2) return 0;   /* docked only: handheld and VR keep their own sizes */
    gfx[OUT_MODE_REQ] = mode;
    return 1;
}
static void output_switch(unsigned w, unsigned h) {
    output_page(w, h); output_static();
    int ok = output_reapply();
    fprintf(stderr, "[botw] output %ux%u%s\n", w, h, ok ? " (the display mode applies it at the next frame)" : ": the game is not in a docked mode now; it applies when it is");
}
#ifdef GAME_BOTW160
int runtime_vr_render_size_set(unsigned w,unsigned h) {
    /* Called under the settings mutex: do not recursively load VR settings. */
    if(!g_out_vr||!g_out_page||!vr_render_size_valid((int)w,(int)h))return 0;
    atomic_store_explicit(&g_out_vr_requested,2u*w|((uint64_t)h<<32),memory_order_release);
    return 1;
}
void runtime_vr_render_apply_pending(void) {
    /* The present/game-frame boundary owns publication into the game's page.
       Its existing display request rebuilds scene targets and viewports. */
    if(!g_out_vr||!g_out_page)return;
    uint64_t requested=atomic_load_explicit(&g_out_vr_requested,memory_order_acquire);
    static int initialized;
    if(!initialized||requested!=atomic_load(&g_out_cur)){
        output_page((unsigned)requested,(unsigned)(requested>>32));output_static();
        initialized=1;
        fprintf(stderr,"[vr] live render requested %ux%u per eye; stream unchanged\n",(unsigned)requested/2,(unsigned)(requested>>32));
    }
    uintptr_t graphics=0,renderer=0;
    memcpy(&graphics,g_out_main+OUT_GFX,sizeof graphics);
    memcpy(&renderer,g_out_main+0x2cc4100,sizeof renderer);
    if(!graphics||!renderer)return;
    uint64_t actual=0;memcpy(&actual,(const void *)(renderer+0x4c0),sizeof actual);
    uint8_t mode=((const uint8_t *)graphics)[OUT_MODE_CUR];
    uint8_t pending=((const uint8_t *)graphics)[OUT_MODE_REQ];
    if(actual!=requested&&mode==2&&pending==0xff)output_reapply();
}
#endif
#ifndef GAME_BOTW160
static void output_mfx_off(void) {   /* a start above 1080p turns MetalFX 2K off (botw_output_tick) */
    extern void dm_gfx_set_flag(const char *name, int value);
    dm_gfx_set_flag("mfx_output", 0); dm_gfx_set_flag("mfx_upscale", 0);
}
#endif
#ifndef GAME_BOTW160
/* MetalFX on a canvas above 1080p is a picture mode only when that canvas is native + MetalFX's own (2560x1440,
   runtime_output_native); MetalFX 2K scales the 1080p canvas. */
static int output_mfx_canvas(void) {
    uint64_t c = atomic_load(&g_out_cur);
    unsigned w, h;
    return (uint32_t)c <= 1920 ||
           (runtime_output_native(OUTPUT_MODE_NATIVE_METALFX, &w, &h) && w == (uint32_t)c && h == (uint32_t)(c >> 32));
}
#endif
/* At the first present: once the framework has made the swapchain from the static, the static follows the canvas (the
   dungeon map and the noise gauge scale by it every call). On 1.9.0 MetalFX, which TOTK_MFX_OUTPUT / TOTK_MFX_UPSCALE or
   the saved picture mode may have turned on, stays on only when the canvas it scales belongs to a picture mode
   (output_mfx_canvas): a start above 1080p from 1440p, the screen or a fixed size turns it off, so the panel starts from
   the native size, and a saved "native 2K + MetalFX" (2560x1440) keeps it (#1806: the old "above 1920 wide" test predates
   that mode and turned it off at every start). 1.6.0 keeps upstream's start. */
static void botw_output_tick(void) {
#ifdef GAME_BOTW160
    if(g_out_vr){runtime_vr_render_apply_pending();return;}
#endif
    static int done;
    if (done || !g_out_page) return;
    done = 1;
    if (g_out_mode == OUT_AUTO) output_static();
#ifndef GAME_BOTW160
    if (!output_mfx_canvas()) output_mfx_off();
#endif
}
#ifdef GAME_BOTW160
static uint32_t movz_x(unsigned rd, unsigned imm16, unsigned hw) { return 0xd2800000u | (hw << 21) | (imm16 << 5) | rd; }
static uint32_t movk_x(unsigned rd, unsigned imm16, unsigned hw) { return 0xf2800000u | (hw << 21) | (imm16 << 5) | rd; }
static int patch_output_res(Module *m) {
    unsigned w, h; if (!runtime_output_res(&w, &h)) return 0;
    if (w > 0xffff || h > 0xffff) runtime_fail("TOTK_OUTPUT_RES too large");
    static const uint32_t size_init[] = {0xe563dc, 0xe56410, 0x113fb48, 0x1140208, 0x1186ce0, 0x1805028};
    static const struct { uint32_t off, original; } check[] = {
        {0x1821670, 0xd2a89e08}, {0x1821674, 0xf2e89908}, {0x1821678, 0xf9094b88}, {0x182167c, 0xf000a508}, {0x1821680, 0xf9408108},
        {0x1821684, 0xd280f009}, {0x1821688, 0xf2c08709}, {0x182168c, 0xf9026109}, {0x18216ac, 0xf8054109},
        {0x1804c44, 0x52a0e608}, {0xe550a0, 0x320807e0}, {0xe536dc, 0x52b86000}, {0xe53fa0, 0x52b82015},
        {0x151c148, 0xa942e2e8}, /* ldp x8, x24, [x23, #0x28]: full backing size */
        {0x151c68c, 0x93407f03}, /* sxtw x3, w24: otherwise sizes >=2 GiB become negative */
    };
    uint32_t word;
    for (size_t i = 0; i < sizeof size_init / sizeof *size_init; i++) {
        memcpy(&word, m->base + size_init[i], 4); uint32_t k; memcpy(&k, m->base + size_init[i] + 12, 4);
        if (word != 0xd280f009u || k != 0xf2c08709u) { fprintf(stderr, "[botw] output size main+%#x: %08x / %08x\n", size_init[i], word, k); runtime_fail("the output size requires the 1.6.0 size initialisers"); }
    }
    for (size_t i = 0; !CODE_PATCHED_AT_BUILD && i < sizeof check / sizeof *check; i++) {
        memcpy(&word, m->base + check[i].off, 4);
        if (word != check[i].original) { fprintf(stderr, "[botw] output size main+%#x: found %08x expected %08x\n", check[i].off, word, check[i].original); runtime_fail("the output size requires the 1.6.0 display-mode and heap instructions"); }
    }
    uint64_t data_off = (m->file_size + 0x3fff) & ~0x3fffULL;
    if (data_off + 0x4000 != m->size) runtime_fail("the output size: no data page after the main module");
    const uint64_t page = (uintptr_t)m->base + data_off;
    g_out_main = m->base; g_out_page = (_Atomic uint64_t *)(void *)(page + 16);
    uint64_t initial_vr=atomic_load(&g_out_vr_requested);
    output_page(g_out_vr?(unsigned)initial_vr:g_out_mode==OUT_AUTO?1920:w,
                g_out_vr?(unsigned)(initial_vr>>32):g_out_mode==OUT_AUTO?1080:h);
    uint32_t mw = movz_x(9, w, 0), mh = movk_x(9, h, 2);   /* the swapchain at the largest size */
    for (size_t i = 0; i < sizeof size_init / sizeof *size_init; i++) { memcpy(m->base + size_init[i], &mw, 4); memcpy(m->base + size_init[i] + 12, &mh, 4); }
    const uint32_t branch[4] = {
        adrp_reg(9, (uintptr_t)m->base + 0x1821670, page),   /* adrp x9, page */
        0xf9400928u,                                         /* ldr x8, [x9, #16]: {screen, render width} */
        0xf9400d29u,                                         /* ldr x9, [x9, #24]: {width, height} (at 0x1821684) */
        0xd503201fu,                                         /* nop */
    };
    memcpy(m->base + 0x1821670, &branch[0], 4); memcpy(m->base + 0x1821674, &branch[1], 4);
    memcpy(m->base + 0x1821684, &branch[2], 4); memcpy(m->base + 0x1821688, &branch[3], 4);
    unsigned render, gfx, extra; heaps160(w, h, &render, &gfx, &extra);
    const uint32_t heap_render = 0x52a00008u | (render << 4) << 5;           /* mov w8, #<render MiB> (115 MiB shipped) */
    const uint32_t heap_gfx = 0x52a00000u | (gfx << 4) << 5;                 /* mov w0, #<graphics MiB> (48 MiB shipped) */
    const uint32_t heap_size = 0x52a00000u | ((3120 + extra) << 4) << 5;     /* mov w0: SetMemoryHeapSize 3120 MiB + extra */
    const uint32_t heap_root = 0x52a00015u | ((3088 + extra) << 4) << 5;     /* mov w21: the root block 3088 MiB + extra */
    memcpy(m->base+0x1804c44,&heap_render,4);
    memcpy(m->base + 0xe550a0, &heap_gfx, 4);
    if (3120 + extra <= 0xffff >> 4) memcpy(m->base + 0xe536dc, &heap_size, 4);
    else if (!botw_heap_patch(m->base, m->size, m->text_end, 0xe536dc, 0x52b86000u, 0, 0, (uint64_t)(3120 + extra) << 20))
        runtime_fail("the output size: cannot install the 64-bit startup heap size");
    if (3088 + extra <= 0xffff >> 4) memcpy(m->base + 0xe53fa0, &heap_root, 4);
    else if (!botw_heap_patch(m->base, m->size, m->text_end, 0xe53fa0, 0x52b82015u, 21, 1, (uint64_t)(3088 + extra) << 20))
        runtime_fail("the output size: cannot install the 64-bit root heap size");
    fprintf(stderr, "[botw] output: a %ux%u swapchain, starting at %s; heaps: render %u MiB, graphics %u MiB, +%u MiB (25 instructions verified)%s\n",
            w, h, g_out_mode == OUT_AUTO ? "1920x1080" : "that size", render, gfx, extra, g_out_mode == OUT_AUTO ? "; the settings panel switches" : "");
    return 1;
}
#else
static int patch_output_res(Module *m) {   /* 1.9.0: the swapchain and heaps at the largest size, the docked branch from the page */
    unsigned w, h; if (!runtime_output_res(&w, &h)) return 0;
    int k = (int)(w / 16);
    static const struct { uint32_t off, original; int kind; } site[] = {
        {0xc61ee8u, 0xd280f009u, NK_CANVAS_W}, {0xc61ef4u, 0xf2c08709u, NK_CANVAS_H},   /* mov x9, #1920 / movk x9, #1080, lsl #32 */
        {0xc61f1cu, 0xd280f009u, NK_CANVAS_W}, {0xc61f28u, 0xf2c08709u, NK_CANVAS_H},
        {0x12618b8u, 0xd280f009u, NK_CANVAS_W}, {0x12618c4u, 0xf2c08709u, NK_CANVAS_H},
        {0x1261704u, 0x52a0e60au, NK_GPU_HEAP},       /* mov w10, #0x7300000: 115 MiB GPU heap of the graphics system */
        {0x71cu, 0x52b86000u, NK_MEMORY_HEAP},        /* nninitStartup: mov w0, #0xc3000000 (3120 MiB memory heap) */
        {0xc617c0u, 0x52b82008u, NK_ROOT_HEAP},       /* nnMain: mov w8, #0xc1000000 (RootHeap 3088 MiB), with the memory heap */
        {0xc61b14u, 0x52a06000u, NK_DISPLAY_HEAP},    /* mov w0, #0x3000000: the 48 MiB heap of the display (swapchain pool) */
    };
    static const uint32_t docked[20] = {   /* main+0x12660bc..0x1266108, the docked branch (the comment above) */
        0xd2a89e08, 0x910003e2, 0x2a1f03e1, 0xf2e89908, 0xf9090a68, 0xd280f008, 0xf2c08708, 0xf90003e8, 0xf0005e88, 0x91014108,
        0xf9400100, 0x97f81ee2, 0xd0005828, 0x52808704, 0xf941e108, 0x2a1f03e1, 0x2a1f03e2, 0xf9400100, 0x5280f003, 0x97f0d67f,
    };
    uint32_t word;
    for (size_t i = 0; i < sizeof site / sizeof *site; i++) {
        memcpy(&word, m->base + site[i].off, 4);
        if (word != site[i].original) {
            fprintf(stderr, "[botw] output size main+%#x: found %08x expected %08x\n", site[i].off, word, site[i].original);
            runtime_fail("the output size requires the " TOTK_GAME_VERSION " canvas and heap instructions");
        }
    }
    for (unsigned i = 0; i < 20; i++) {
        memcpy(&word, m->base + 0x12660bc + 4 * i, 4);
        if (word != docked[i]) {
            fprintf(stderr, "[botw] output size main+%#x: found %08x expected %08x\n", 0x12660bc + 4 * i, word, docked[i]);
            runtime_fail("the output size requires the " TOTK_GAME_VERSION " display-mode instructions");
        }
    }
    uint64_t data_off = (m->file_size + 0x3fff) & ~0x3fffULL;
    if (data_off + 0x4000 != m->size) runtime_fail("the output size: no data page after the main module");
    const uint64_t page = (uintptr_t)m->base + data_off;
    g_out_main = m->base; g_out_page = (_Atomic uint64_t *)(void *)(page + 16);
    output_page(g_out_start_big ? w : 1920, g_out_start_big ? h : 1080);
    unsigned display, gpu, extra; native_heaps(k, &display, &gpu, &extra);
    for (size_t i = 0; i < sizeof site / sizeof *site; i++) {
        int kind = site[i].kind;
        if ((kind == NK_MEMORY_HEAP || kind == NK_ROOT_HEAP) &&
            (kind == NK_MEMORY_HEAP ? 3120 : 3088) + extra > 4095) {
            uint64_t bytes = (uint64_t)((kind == NK_MEMORY_HEAP ? 3120 : 3088) + extra) << 20;
            if (!botw_heap_patch(m->base, m->size, m->text_end, site[i].off, site[i].original,
                                 site[i].original & 31u, kind == NK_ROOT_HEAP, bytes))
                runtime_fail("the output size: cannot install the 64-bit startup/root heap size");
            continue;
        }
        word = native_word(site[i].original, site[i].kind, k);
        memcpy(m->base + site[i].off, &word, 4);
    }
    const struct { uint32_t off, word; } branch[6] = {
        {0x12660bc, adrp_reg(8, (uintptr_t)m->base + 0x12660bc, page)},   /* adrp x8, page */
        {0x12660c8, 0xf9400908u},                                         /* ldr x8, [x8, #16]: {screen, render width} */
        {0x12660d0, adrp_reg(8, (uintptr_t)m->base + 0x12660d0, page)},   /* adrp x8, page */
        {0x12660d4, 0xf9400d08u},                                         /* ldr x8, [x8, #24]: {width, height} */
        {0x12660f0, 0xb94007e4u},                                         /* ldr w4, [sp, #4]: the viewport height */
        {0x1266104, 0xb94003e3u},                                         /* ldr w3, [sp]: the viewport width */
    };
    for (int i = 0; i < 6; i++) memcpy(m->base + branch[i].off, &branch[i].word, 4);
    unsigned cw = (unsigned)atomic_load(&g_out_cur), ch = (unsigned)(atomic_load(&g_out_cur) >> 32);
    fprintf(stderr, "[botw] output: a %ux%u swapchain, starting at %ux%u; display heap %u MiB, GPU heap %u MiB, memory and root heaps +%u MiB (30 instructions verified)%s\n",
            w, h, cw, ch, display, gpu, extra, g_out_mode != OUT_AUTO ? "" : native_5k_app() ? "; settings panel picture: off, MetalFX 2K, 720p, native 2K, native 2K + MetalFX, native 4K, 4K + MetalFX to 5K, native 5K" : native_4k_app() ? "; settings panel picture: off, MetalFX 2K, 720p, native 2K, native 2K + MetalFX, native 4K, 4K + MetalFX to 5K" :
            w > 2560 ? "; settings panel picture: off, MetalFX 2K, 720p, native, native 2K + MetalFX" : "; settings panel picture: off, MetalFX 2K, 720p, native, native + MetalFX");
    return 1;
}
#endif
/* Pre-rendered movies (the memories, the intro): the movie player advances one movie frame per game frame, so above
   30 fps they ran fast, out of step with their sound, and a cutscene could wait for ever (2026-10-20). main+0x2cbef40
   holds the movie object while one plays (stored at main+0x1600e74 when it is made, cleared at main+0x1a4d6f0 after it
   is freed; the community "60 FPS + FMV Cutscenes Speed Fix" for 1.6.0 keys on the same word). While it is set the
   frame pacing holds the game at exactly 30 fps (hle_nvn.c game_hold_fps, the pacing of the 30+30 mode); the real-time
   step then gives the shipped ratio 1.0. runtime/movie_host.c hands it every movie frame (TOTK_MOVIE_PACE).
   TOTK_MOVIE_30=0 turns it off.
   1.9.0: main+0x1e565a8 is the same word, the instance pointer of the movie player (a 0x30-byte object whose +0x20 is
   the decoder and +0x28 its heap). The movie manager's start (main+0x13fc558) makes it through main+0x13fc9cc, which
   stores it at main+0x13fca24; its stop (main+0x13fc68c) frees it through main+0x13fca3c, which clears the word at
   main+0x13fca74 after the delete. */
#ifdef GAME_BOTW160
enum { MOVIE_WORD = 0x2cbef40 };
#else
enum { MOVIE_WORD = 0x1e565a8 };
#endif
int runtime_game_fps_limit(void) {
    static int on = -1; if (on < 0) { const char *e = getenv("TOTK_MOVIE_30"); on = !(e && !strcmp(e, "0")); }
    if (!on || !frame_step_main) return 0;
    uint64_t movie; memcpy(&movie, frame_step_main + MOVIE_WORD, 8);
    static int was; if (!!movie != was) { was = !!movie; fprintf(stderr, "[botw] movie %s: frame pacing %s\n", was ? "starts" : "ends", was ? "held at 30 fps" : "back to normal"); }
    return movie ? 30 : 0;
}
/* The settings panel's picture (runtime.h OUTPUT_MODE_*). MetalFX 2K: MetalFX replaces the game's own upscale of the
   scene into the 1080p canvas (nvn_mtl.m mfxup_dock, BOTW_MFXUP_DOCK_KEY) and upscales the canvas into a window or full
   screen bigger than 1080p at the present (the output stage). With a switchable start (TOTK_OUTPUT_RES auto, the default;
   on 1.9.0 also 1440p and screen) the panel also offers native: the canvas and the scene at the largest size of the
   session (output_switch; 2560x1440, or the screen size under TOTK_OUTPUT_RES=screen), and native + MetalFX: the
   2560x1440 canvas that MetalFX scales to the window (1.9.0 on a screen bigger than 2K: bog 2026-10-24, clean edges at 51
   FPS, native 2K 50, the screen size 42-44). Both versions also offer 720p (the canvas and the scene at 1280x720) and 720p + MetalFX (that canvas scaled to the window).
   Otherwise off and MetalFX 2K. */
static int output_switchable(void) { return g_out_mode == OUT_AUTO && g_out_page; }
static unsigned output_width_now(void) { return (unsigned)(atomic_load(&g_out_cur) & 0xffffffffu); }
/* Native 4K (a native 4K app, native_4k_app): the 3840x2160 canvas; native and native + MetalFX are then 2K, as on Tears
   of the Kingdom. 4K + MetalFX: the same 4K canvas that MetalFX scales to a fixed 5120x2880 with both of its other stages
   off (Tears of the Kingdom 1.4.3's 4K to 5K); not in VR. 1.9.0's start rule (output_mfx_canvas) turns off only those
   other stages, so this mode keeps its target. */
static _Atomic int out_4k_mfx;   /* 4K + MetalFX: the graphics layer has its flag mfx_target, runtime_output_mode reads it back here */
int runtime_output_native(int mode, unsigned *w, unsigned *h) {
    if(g_out_vr){if(mode!=OUTPUT_MODE_NATIVE)return 0;uint64_t c=runtime_output_size_current();*w=(unsigned)c;*h=(unsigned)(c>>32);return 1;}
    if (!output_switchable()) return 0;
    int app4k = g_out_w >= 3840 && g_out_h >= 2160 && native_4k_app();
    if (mode == OUTPUT_MODE_NATIVE_5K) { if (g_out_w < 5120 || g_out_h < 2880 || !native_5k_app()) return 0; *w = 5120; *h = 2880; return 1; }
    if (mode == OUTPUT_MODE_NATIVE_4K || mode == OUTPUT_MODE_4K_TO_5K_METALFX) { if (!app4k) return 0; *w = 3840; *h = 2160; return 1; }
    if (mode == OUTPUT_MODE_NATIVE && app4k) { *w = 2560; *h = 1440; return 1; }
    if (mode == OUTPUT_MODE_NATIVE) { *w = g_out_w; *h = g_out_h; return 1; }
    if (mode != OUTPUT_MODE_NATIVE_METALFX) return 0;
#ifdef GAME_BOTW160
    if (app4k) { *w = 2560; *h = 1440; } else { *w = g_out_w; *h = g_out_h; }
#else
    if (g_out_w < 2560) return 0;   /* a screen below 2560x1440: the swapchain cannot take the 2K canvas */
    *w = 2560; *h = 1440;   /* the largest size is 2560x1440 or bigger (screen); MetalFX scales this canvas to the window */
#endif
    return 1;
}
int runtime_output_modes(void) {
    if(g_out_vr)return 1<<OUTPUT_MODE_NATIVE;
    unsigned w, h;
    return 1 << OUTPUT_MODE_OFF | 1 << OUTPUT_MODE_METALFX | (output_switchable() ? 1 << OUTPUT_MODE_720P | 1 << OUTPUT_MODE_720P_METALFX : 0) |
           (runtime_output_native(OUTPUT_MODE_NATIVE, &w, &h) ? 1 << OUTPUT_MODE_NATIVE | 1 << OUTPUT_MODE_NATIVE_METALFX : 0) |
           (runtime_output_native(OUTPUT_MODE_NATIVE_4K, &w, &h) ? 1 << OUTPUT_MODE_NATIVE_4K : 0) |
#if TARGET_OS_OSX   /* 4K + MetalFX to 5K: Mac only, as 1.4.3's picture_4k_to_5k_available */
           (runtime_output_native(OUTPUT_MODE_4K_TO_5K_METALFX, &w, &h) ? 1 << OUTPUT_MODE_4K_TO_5K_METALFX : 0) |
#endif
           (runtime_output_native(OUTPUT_MODE_NATIVE_5K, &w, &h) ? 1 << OUTPUT_MODE_NATIVE_5K : 0);
}
int runtime_output_mode(void) {
    if(g_out_vr)return OUTPUT_MODE_NATIVE;
    extern int mfxup_enabled(void);
    if (output_switchable()) {
        unsigned w = output_width_now();
        if (w == 1280) return mfxup_enabled() ? OUTPUT_MODE_720P_METALFX : OUTPUT_MODE_720P;
        if (w == 5120 && native_5k_app() && !mfxup_enabled()) return OUTPUT_MODE_NATIVE_5K;
        if (w == 3840 && out_4k_mfx) return OUTPUT_MODE_4K_TO_5K_METALFX;
        if (w >= 3840 && native_4k_app() && !mfxup_enabled()) return OUTPUT_MODE_NATIVE_4K;
        if (w > 1920) return mfxup_enabled() ? OUTPUT_MODE_NATIVE_METALFX : OUTPUT_MODE_NATIVE;
    }
    return mfxup_enabled() ? OUTPUT_MODE_METALFX : OUTPUT_MODE_OFF;
}
int runtime_output_mode_set(int mode) {
    extern void dm_gfx_set_flag(const char *name, int value);
    if(g_out_vr)return 0; /* Desktop saved modes/key 3 cannot change a VR eye allocation. */
    if (mode < OUTPUT_MODE_OFF || mode > OUTPUT_MODE_LAST || !(runtime_output_modes() & 1 << mode)) return 0;
    int mfx = mode == OUTPUT_MODE_METALFX || mode == OUTPUT_MODE_NATIVE_METALFX || mode == OUTPUT_MODE_720P_METALFX;   /* native + MetalFX: the output stage scales the 2K canvas to the window */
    dm_gfx_set_flag("mfx_output", mfx);
    dm_gfx_set_flag("mfx_upscale", mfx);
    out_4k_mfx = mode == OUTPUT_MODE_4K_TO_5K_METALFX;
    dm_gfx_set_flag("mfx_target", out_4k_mfx ? (int)mfx_target_pack(5120, 2880) : 0);
    if (output_switchable()) {
        unsigned w = 1920, h = 1080;
        if (mode == OUTPUT_MODE_720P || mode == OUTPUT_MODE_720P_METALFX) { w = 1280; h = 720; } else if (mode == OUTPUT_MODE_NATIVE || mode == OUTPUT_MODE_NATIVE_METALFX || mode == OUTPUT_MODE_NATIVE_4K || mode == OUTPUT_MODE_4K_TO_5K_METALFX || mode == OUTPUT_MODE_NATIVE_5K) runtime_output_native(mode, &w, &h);
        if (output_width_now() != w) output_switch(w, h);
    }
    fprintf(stderr, "[botw] picture: %s\n", mode == OUTPUT_MODE_NATIVE_5K ? "native 5K" : mode == OUTPUT_MODE_4K_TO_5K_METALFX ? "4K, MetalFX to 5K" : mode == OUTPUT_MODE_NATIVE_4K ? "native 4K" : mode == OUTPUT_MODE_NATIVE ? "native" : mode == OUTPUT_MODE_NATIVE_METALFX ? "native 2K, MetalFX to the window" : mode == OUTPUT_MODE_720P_METALFX ? "720p, MetalFX to the window" : mode == OUTPUT_MODE_720P ? "720p" :
            mode == OUTPUT_MODE_METALFX ? "MetalFX 2K" : "off (1080p)");
    return 1;
}
/* The settings panel's 自适应窗口分辨率 (user 2026-12-08, "画面跟着窗口大小渲染"): the canvas at the window's size (the panel
   picks a 16:9 w x h that fits the window and the largest canvas of this start), MetalFX off. Docked only, not in VR. */
int runtime_output_canvas_max(unsigned *w, unsigned *h) { if (g_out_vr || !output_switchable()) return 0; *w = g_out_w; *h = g_out_h; return 1; }
int runtime_output_canvas_set(unsigned w, unsigned h) {
    extern void dm_gfx_set_flag(const char *name, int value);
    if (g_out_vr || !output_switchable() || w < 640 || h < 360 || w > g_out_w || h > g_out_h) return 0;
    dm_gfx_set_flag("mfx_output", 0); dm_gfx_set_flag("mfx_upscale", 0);
    out_4k_mfx = 0; dm_gfx_set_flag("mfx_target", 0);
    if (runtime_output_size_current() != (w | (uint64_t)h << 32)) output_switch(w, h);
    fprintf(stderr, "[botw] picture: the window's size, %ux%u\n", w, h);
    return 1;
}
/* Key 4 (runtime/input.c): ultrawide on / off (TOTK_ASPECT, default 21:9; also 32:9, 3440x1440 or 2.39; TOTK_ASPECT set
   also starts with it on). The game keeps drawing into its 16:9 canvas with the main camera's aspect ratio set to the wider
   one, so the picture holds the wider view squeezed horizontally; the present stretches it over the window
   (nvn_mtl.m present_stretch) and the UI drawn after the scene is squeezed back to the middle 16:9 (uw_ui_squeeze).
   The main camera's projection is a sead::PerspectiveProjection (1.9.0: vtable main+0x1d05380; aspect +0xb0, dirty +8) at +0x38
   in a singleton made at main+0x10ed664 (pointer main+0x1e39d10: two views at +0x28 and +0x118, each with its projection
   at +0x10). The game sets that aspect once, when the singleton is made, and recomputes the matrix every frame from the
   fields (the near plane changes per frame), so the ratio is written into the field and the projection marked dirty: at
   the next present after the key, and at every present while it is on (a new setup would write 16:9 again). Off puts
   16:9 back. Only a 16:9 value is replaced (the constructor's 4:3 before the setup is left alone); a main camera of
   another class stops the game. Mac only.
   1.6.0 (2026-10-23): the same singleton, made inline after the "Camera" heap at main+0x1838a6c..0x1838be4 (the same
   0x208-byte object, views at +0x28 / +0x118, the projection vtable stored at +0x38 and +0x128, the 4:3 aspect at
   +0xe8, the dirty halfword at +0x40), pointer main+0x2cc4da0, projection vtable main+0x2bb4d48. */
#ifdef GAME_BOTW190
#define UW_CAMERA_SINGLETON 0x1e39d10
#define UW_PERSPECTIVE_VTABLE 0x1d05380
#else
#define UW_CAMERA_SINGLETON 0x2cc4da0
#define UW_PERSPECTIVE_VTABLE 0x2bb4d48
#endif
#include "botw_aspect.h"
#ifdef GAME_BOTW160
/* 1.6.0 writes the main projection's aspect every frame (2026-10-23: a write of ours was undone 600 times in 10 s, the
   picture flickered between wide and 16:9): the camera's update main+0x15c2030 pushes the active camera into the
   singleton's views and stores the layer rectangle's width / height at main+0x15c214c (str s0, [x19, #0xe8]; x19 the
   singleton, +0xe8 = projection +0x38 + aspect +0xb0). The straight run main+0x15c2118..0x15c214c (no branch lands in it)
   is rewritten so that store takes a float from the data page after the module (+0x20) when it is not 0.0, else the
   game's own ratio as shipped: near / far copied with one ldp / stp, the three repeated dirty-byte stores before the
   aspect folded into one, x9 / s1..s3 / flags free there. Key 4 then only sets that word (g_uw_word). */
#define UW_WRITER_AT 0x15c2118u
static const uint32_t uw_writer_original[] = {0x39010277, 0xb9406ec8, 0xb900d268, 0x39010277, 0xb94072c8, 0xb900d668, 0x39010277,
                                              0x2d4806a0, 0x2d470ea2, 0x39010277, 0x1e233821, 0x1e223800, 0x1e211800, 0xbd00ea60};
static void uw_writer_words(uint32_t *out, uint32_t adrp) {
    const uint32_t patched[] = {
        0x39010277,   /* strb w23, [x19, #0x40]       dirty */
        0x294da6c8,   /* ldp w8, w9, [x22, #0x6c]     near, far */
        0x291a2668,   /* stp w8, w9, [x19, #0xd0] */
        0x2d4806a0,   /* ldp s0, s1, [x21, #0x40]     the layer rectangle */
        0x2d470ea2,   /* ldp s2, s3, [x21, #0x38] */
        0x1e233821,   /* fsub s1, s1, s3 */
        0x1e223800,   /* fsub s0, s0, s2 */
        0x1e211800,   /* fdiv s0, s0, s1              the game's ratio */
        adrp,         /* adrp x8, <data page> */
        0xbd402101,   /* ldr s1, [x8, #0x20]          ours, 0.0 = none */
        0x1e202028,   /* fcmp s1, #0.0 */
        0x1e201c20,   /* fcsel s0, s1, s0, ne */
        0x39010277,   /* strb w23, [x19, #0x40]       dirty */
        0xbd00ea60,   /* str s0, [x19, #0xe8]         the aspect */
    };
    memcpy(out, patched, sizeof patched);
}
#else
/* 1.9.0 keeps a written ratio at the title but writes the aspect every frame in the world too (2026-10-25, iPhone 14:
   from the first world frames the picture flickered between full screen and 720p, as 1.6.0 did). Its camera update
   main+0x10eda5c holds the projection at x19 + 0x10 (aspect +0xc0 = projection +0xb0, dirty byte +0x18) and after the
   fovy call stores near / far and the layer rectangle's width / height in the straight run main+0x10edae0..0x10edb10
   (13 words, no branch lands in it, x8 / x9 / s1..s3 / flags free before the return). The same rewrite: near / far with
   one ldp / stp, one dirty-byte store, the aspect from the data page (+0x20) when it is not 0.0. */
#define UW_WRITER_AT 0x10edae0u
static const uint32_t uw_writer_original[] = {0xbd406e80, 0x39006276, 0xbd00aa60, 0xbd407280, 0x39006276, 0xbd00ae60, 0x2d4806a0,
                                              0x2d470ea2, 0x39006276, 0x1e233821, 0x1e223800, 0x1e211800, 0xbd00c260};
static void uw_writer_words(uint32_t *out, uint32_t adrp) {
    const uint32_t patched[] = {
        0x39006276,   /* strb w22, [x19, #0x18]       dirty */
        0x294da688,   /* ldp w8, w9, [x20, #0x6c]     near, far */
        0x29152668,   /* stp w8, w9, [x19, #0xa8] */
        0x2d4806a0,   /* ldp s0, s1, [x21, #0x40]     the layer rectangle */
        0x2d470ea2,   /* ldp s2, s3, [x21, #0x38] */
        0x1e233821,   /* fsub s1, s1, s3 */
        0x1e223800,   /* fsub s0, s0, s2 */
        0x1e211800,   /* fdiv s0, s0, s1              the game's ratio */
        adrp,         /* adrp x8, <data page> */
        0xbd402101,   /* ldr s1, [x8, #0x20]          ours, 0.0 = none */
        0x1e202028,   /* fcmp s1, #0.0 */
        0x1e201c20,   /* fcsel s0, s1, s0, ne */
        0xbd00c260,   /* str s0, [x19, #0xc0]         the aspect */
    };
    memcpy(out, patched, sizeof patched);
}
#endif
#define UW_WRITER_N (sizeof uw_writer_original / sizeof *uw_writer_original)
static void botw_aspect_writer(Module *m) {
    for (unsigned i = 0; !CODE_PATCHED_AT_BUILD && i < UW_WRITER_N; i++) {
        uint32_t w; memcpy(&w, m->base + UW_WRITER_AT + 4 * i, 4);
        if (w != uw_writer_original[i]) { fprintf(stderr, "[botw] ultrawide main+%#x: found %08x expected %08x\n", UW_WRITER_AT + 4 * i, w, uw_writer_original[i]); runtime_fail("ultrawide requires this game version's camera update"); }
    }
    uint64_t data_off = (m->file_size + 0x3fff) & ~0x3fffULL;
    if (data_off + 0x4000 != m->size) runtime_fail("ultrawide: no data page after the main module");
    const uint64_t page = (uintptr_t)m->base + data_off;
    uint32_t patched[UW_WRITER_N];
    uw_writer_words(patched, adrp_reg(8, (uintptr_t)m->base + UW_WRITER_AT + 32, page));
    put_words(m, UW_WRITER_AT, patched, UW_WRITER_N, "ultrawide aspect writer");
    g_uw_word = (_Atomic uint32_t *)(void *)(page + 0x20);
}
