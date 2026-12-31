#if defined(GAME_LM3)
#include "game_patches.h"
#include "aspect_patch.h"
#include "game_version.h"
#include "world_survey.h"
#include "control_policy.h"
#include <TargetConditionals.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdatomic.h>
#include <math.h>

/* 60 FPS.
   TOTK's adaptive present-interval controller (main+0x8f6bec, called once per frame from main+0x8f68b4) turns the main
   thread's measured frame work time (system object +0x118, written at main+0x8f6a44 just before the present) into a
   number of 60 Hz ticks, clamps it to the controller's [minimum, maximum] interval and hands the result both to
   nvnWindowSetPresentInterval and to the variable-frame-rate step (main+0x7a83e4: ratio = interval * 0.5, frame time =
   interval / 60). Shipping code uses a minimum of 2 (30 fps), so game speed follows whatever interval is chosen.
   The patch lowers the minimum to 1 (60 fps). The controller still raises the interval to 2 or 3 when a frame's work
   does not fit, with its own hysteresis, so slow scenes fall back to 30 or 20 fps at correct speed.
   Two further sites make the lowering robust: the controller now tries a lower interval when the measured work fits
   it (instead of waiting for a stored candidate that shipping code initialises to the old minimum), and the lowered
   result is floored at 1 so an interval of 0 can never reach the window or the frame-rate step.
   TOTK_FPS60=0 leaves the shipping controller untouched. */
typedef struct { uint64_t offset; uint32_t original, replacement; const char *what; } GamePatch;



/* One atomic 64-bit value holds ratio (low float) and frame seconds (high
   float). The guest reads the two lanes independently; both always remain
   finite and in range, including if an update falls between the reads. */
static _Atomic uint64_t *frame_step_data;
static uint64_t last_present_ns;
static double frame_samples[5];
static unsigned frame_sample_count, frame_sample_next;


static uint64_t frame_step_bits(float seconds) {
    float ratio = seconds * 30.0f;
    uint32_t lo, hi;
    memcpy(&lo, &ratio, 4);
    memcpy(&hi, &seconds, 4);
    return (uint64_t)lo | ((uint64_t)hi << 32);
}

/* Diagnostics (TOTK_INPUT_FILE "framestep <ms>"): pin the frame step to a fixed length, 0 back to real time. 2026-10-17
   this showed the game over "retry" waiting on a step of at least one 30 fps frame. */
static _Atomic uint32_t pinned_step_us;
void runtime_frame_step_pin(double ms) {
    uint32_t us = ms > 0 ? (uint32_t)(ms * 1000.0 + 0.5) : 0;
    atomic_store(&pinned_step_us, us);
    if (frame_step_data && us) atomic_store_explicit(frame_step_data, frame_step_bits((float)(us / 1e6)), memory_order_release);
    if (!us) fprintf(stderr, "[totk] frame step back to real time\n");
    else fprintf(stderr, "[totk] frame step pinned at %.3f ms (ratio %.3f, diagnostics)%s\n", us / 1000.0, us / 1e6 * 30.0,
                 frame_step_data ? "" : " -- but the real-time patch is off, nothing changes");
}
static void render_control_latch(void);
static _Atomic uint64_t render_control_request;
static _Atomic uint64_t render_control_applied;
void runtime_frame_step_update(uint64_t now_ns) {
    render_control_latch();
    if (!frame_step_data || !now_ns) return;
    if (atomic_load_explicit(&pinned_step_us, memory_order_relaxed)) { last_present_ns = now_ns; return; }
    if (!last_present_ns) { last_present_ns = now_ns; return; }
    double dt = (double)(now_ns - last_present_ns) * 1e-9;
    last_present_ns = now_ns;
    if (dt > 0.25 || dt < 0.001) { frame_sample_count = frame_sample_next = 0; return; }
    double minimum = atomic_load(&render_control_request) ? 1.0 / 1000.0 : 1.0 / 120.0;
    if (dt < minimum) dt = minimum;
    if (dt > 1.0 / 15.0) dt = 1.0 / 15.0;
    frame_samples[frame_sample_next++ % 5] = dt;
    if (frame_sample_count < 5) frame_sample_count++;
    double sum = 0;
    for (unsigned i = 0; i < frame_sample_count; i++) sum += frame_samples[i];
    atomic_store_explicit(frame_step_data, frame_step_bits((float)(sum / frame_sample_count)), memory_order_release);
}


/* iOS cannot write code pages at run time: tools/export (TOTK_EXPORT_IOS, runtime/loader.c) runs these same patches on the
   Mac and the patched text is embedded in the app. On the device the loader only checks that the patched words are there. */
#if TARGET_OS_IPHONE
#define CODE_PATCHED_AT_BUILD 1
#else
#define CODE_PATCHED_AT_BUILD 0
#endif



static _Atomic uint64_t *render_control_page;

/* Output resolution ("true 2K", 2026-10-17; key 3 switches it while playing). Two sizes are 1920x1080 in the game:
   1. The swapchain. nnMain writes the framework's display size as a constant before creating the graphics framework
      ("NvInitializeGraphics"); the framework's system object keeps it at +0x9c / +0xa0 and creates the swapchain from it
      (main+0xe9d8c0). It is made the largest output size (2560x1440), fixed for the run:
        main+0xe996ac  mov  x8, #0x780            (1920)   -> mov  x8, #w
        main+0xe996b0  movk x8, #0x438, lsl #32   (1080)   -> movk x8, #h, lsl #32
   2. The output size of the graphics parameters (docked and handheld entries, with inheritance: +0x38 of the entry, getter
      main+0xc632b0; +0x30 is the scene render size, 1600x900 docked). main+0xc63064 reads it for the current mode and gives it
      to the window crop and to the renderer's display slot 0 (main+0xc631e0 -> main+0xc6322c, renderer +0x388); the canvas the
      game composes the frame in is that slot times the display scale (main+0x93b9c4, scale 1.0), and the final copy to the
      swapchain draws that size. It is read from the loader's data page instead (+32, {w, h}), and the renderer the routine
      works on is stored next to it (+40) so the host can ask for a new layout (the getter has no side effects):
        main+0xc630a4  mov  x0, x20               -> adrp x21, <data page>
        main+0xc630a8  bl   main+0xc632b0         -> str  x19, [x21, #40]   (x19 = the renderer)
        main+0xc630ac  ldr  x21, [x0]             -> ldr  x21, [x21, #32]   (the output size)
   Switching while playing (key 3, runtime_output_res_toggle): main+0x1185358 (called from main+0x1185310, an event handler
   the renderer registers by name hash at main+0xec86c8; also main+0xc5fd00) re-runs main+0xc63064 when the operation mode
   changed or bit 0x200 of the renderer's +0xca4 is set, then clears the bit and flags the displays for rebuilding (+0xca0
   bit 0) -- the path a Switch takes when it is docked or undocked. The host writes the other size to the data page, sets
   that bit and posts the "operation mode changed" notification (oe message 30; the mode itself stays docked) so that the
   handler runs; the game lays out its crop, canvas and UI again at the new size. At 1920x1080 the picture fills the
   swapchain's top-left (the crop says so) and the present scales it to the window (MetalFX when the window is bigger: the
   2K output). The scene keeps its render size either way; its final upscale (MetalFX on the Mac, shader a3a570eb) writes
   the canvas.
   TOTK_OUTPUT_RES: auto (the Mac default) = a 2560x1440 swapchain and heaps so that key 3 can switch at any time, starting at
   1920x1080 (the user's choice, 2026-10-17: "default 1080p"; needs the HeapDef overlay built by make romfs-patches; without
   it the game's own 1920x1080, no switching); <w>x<h> = that largest size, starting there (TOTK_OUTPUT_RES=2560x1440 starts
   in true 2K); 0 = the game's own 1920x1080, no switching. iOS and the iOS export (TOTK_EXPORT_IOS) keep the game's own size. Decided once;
   every caller sees the same answer. Mac only. */
static int output_full_at_start = 1;
static int output_res_auto(unsigned *w, unsigned *h) {
#if TARGET_OS_OSX
    if (getenv("TOTK_EXPORT_IOS")) return 0;
    const char *dir = getenv("TOTK_ROMFS_PATCHES_OUT"); char path[4096];
    snprintf(path, sizeof path, "%s/2560x1440/manifest.tsv", dir ? dir : "extracted/" TOTK_GAME_DIR "/romfs-patches-out");
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "[totk] true 2K (TOTK_OUTPUT_RES=auto): off, %s is missing (make romfs-patches)\n", path); return 0; }
    fclose(f);
    *w = 2560; *h = 1440; output_full_at_start = 0;
    fprintf(stderr, "[totk] true 2K (TOTK_OUTPUT_RES=auto): starts at 1920x1080 (the default); key 3 switches between 1920x1080 and 2560x1440\n");
    return 1;
#else
    (void)w; (void)h; return 0;
#endif
}
static int output_res(unsigned *w, unsigned *h) {
    static int decided, on; static unsigned cw, ch;
    if (!decided) {
        const char *e = getenv("TOTK_OUTPUT_RES");
        /* iOS shows 720p only (the user, 2026-10-18), auto or not; the iOS export (TOTK_EXPORT_IOS) makes the phone's
           embedded code on the Mac, so it follows the same rule. */
        if (TARGET_OS_IPHONE || getenv("TOTK_EXPORT_IOS")) {
            on = 0;
            if (e && *e && strcmp(e, "0") && strcmp(e, "auto")) fprintf(stderr, "[totk] TOTK_OUTPUT_RES=%s ignored: iOS shows 720p only\n", e);
        } else if (e && !strcmp(e, "0")) on = 0;
        else if (!e || !*e || !strcmp(e, "auto")) on = output_res_auto(&cw, &ch);
        else if (sscanf(e, "%ux%u", &cw, &ch) != 2 || cw < 640 || ch < 360 || cw > 7680 || ch > 4320) runtime_fail("TOTK_OUTPUT_RES must be <width>x<height> (640x360 .. 7680x4320), auto or 0");
        else on = 1;
        decided = 1;
    }
    if (on) { *w = cw; *h = ch; }
    return on;
}
int runtime_output_res(unsigned *w, unsigned *h) { return !CODE_PATCHED_AT_BUILD && output_res(w, h); }
/* The canvas-sized render targets come from agl::utl::DynamicTextureAllocator (initialised once, main+0x8e1a98): a single
   heap of the HeapDef size "DynamicTextureAllocatorMem" (113664 KiB), carved from the "Graphics" heap (201728 KiB, the heap
   of gsys::SystemTask), with no parent to grow from. At 2560x1440 the title runs out of it (the allocator main+0x798934
   then dereferences the null block, main+0x799390). The HeapDef overlay for the output size (scripts/make_output_res_overlay.py,
   loaded by runtime/romfs.c) scales DynamicTextureAllocatorMem with the output pixels, rounded up to whole MiB, and grows
   Graphics by the same amount; the application pool grows by it too (rounded up to 2 MiB), so no other heap shrinks. */
uint64_t runtime_output_res_extra_bytes(void) {
    unsigned w, h;
    if (!runtime_output_res(&w, &h)) return 0;
    double ratio = (double)w * h / (1600.0 * 900.0); // reserve for native 3D at the maximum selectable canvas, too
    if (ratio <= 1.0) return 0;
    uint64_t kib = (uint64_t)ceil(113664.0 * ratio / 1024.0) * 1024 - 113664;
    return kib << 10;
}
enum { DP_OUTPUT_SIZE = 32, DP_RENDERER = 40 };   /* data page: the output size {w, h} the game reads; the renderer it stores */
static _Atomic(uint8_t *) output_page;
static unsigned output_w, output_h;   /* the largest output size (the swapchain) */
static uint64_t pack_size(unsigned w, unsigned h) { return (uint64_t)h << 32 | w; }
uint64_t runtime_output_size_current(void) {
    uint8_t *page = atomic_load(&output_page);
    return page ? atomic_load((_Atomic uint64_t *)(void *)(page + DP_OUTPUT_SIZE)) : pack_size(1920, 1080);
}
/* Two-state output-size helper retained for internal use: switch between the largest size and 1920x1080. The renderer
   lays out again at the next frame (see patch_output_res). */
int runtime_output_res_toggle(void) {
    if (!output_page) { fprintf(stderr, "[totk] key 3: switching the output size needs a 2K-capable start (TOTK_OUTPUT_RES auto with the HeapDef overlay, or <w>x<h>)\n"); return 0; }
    _Atomic uint64_t *size = (_Atomic uint64_t *)(void *)(output_page + DP_OUTPUT_SIZE);
    int full = atomic_load(size) != pack_size(output_w, output_h);
    atomic_store(size, full ? pack_size(output_w, output_h) : pack_size(1920, 1080));
    uint64_t renderer = atomic_load((_Atomic uint64_t *)(void *)(output_page + DP_RENDERER));
    const char *before = "";
    if (renderer) {
        uint32_t old = __atomic_fetch_or((uint32_t *)(uintptr_t)(renderer + 0xca4), 0x200u, __ATOMIC_SEQ_CST);
        before = old & 0x200u ? " (the previous switch was still pending)" : "";
        runtime_oe_push_message(30);   /* nn::oe "operation mode changed": the game runs its display handler (main+0x1185310) */
    }
    fprintf(stderr, "[totk] key 3: the game's output %ux%u (%s)%s%s\n", full ? output_w : 1920u, full ? output_h : 1080u,
            full ? "true 2K: the canvas and the UI at that size" : "the 2K output: 1080p canvas, MetalFX scales it at present",
            renderer ? " from the next layout" : "; the game has not laid out its displays yet, it takes this size when it does", before);
    return 1;
}
/* A single request contains canvas w/h, scene w/h and the upscale preset.
   The UI never rewrites guest text or touches renderer memory. Present latches
   it into the already-patched data page before the next layout, like key 3. */
int runtime_render_configure(unsigned w,unsigned h,int quality) {
    uint64_t scene=totk_control_render(w,h,quality);if(!scene)return 0;
    uint64_t request=w|((uint64_t)h<<12)|((scene&4095)<<24)|(((scene>>32)&4095)<<36)|((uint64_t)quality<<48);
    atomic_store(&render_control_request,request);return 1;
}
uint64_t runtime_render_applied(void){return atomic_load(&render_control_applied);}
static void render_control_latch(void) {
    uint64_t request=atomic_load(&render_control_request);
    if(!request||request==atomic_load(&render_control_applied)||!render_control_page||!output_page)return;
    unsigned w=request&4095,h=(request>>12)&4095,rw=(request>>24)&4095,rh=(request>>36)&4095;
    if(w>output_w||h>output_h){fprintf(stderr,"[totk-controls] target %ux%u exceeds allocated canvas %ux%u; request declined\n",w,h,output_w,output_h);return;}
    float f[2]={(float)rw,(float)rh};uint64_t bits;memcpy(&bits,f,8);atomic_store(render_control_page,bits);
    atomic_store((_Atomic uint64_t *)(void *)(output_page+DP_OUTPUT_SIZE),pack_size(w,h));
    uint64_t renderer=atomic_load((_Atomic uint64_t *)(void *)(output_page+DP_RENDERER));
    if(renderer){__atomic_fetch_or((uint32_t *)(uintptr_t)(renderer+0xca4),0x200u,__ATOMIC_SEQ_CST);runtime_oe_push_message(30);}
    extern void dm_gfx_set_flag(const char *,int);
    int up=(request>>48)!=0;dm_gfx_set_flag("mfx_upscale",up);dm_gfx_set_flag("mfx_output",0);
    atomic_store(&render_control_applied,request);
    fprintf(stderr,"[totk-controls] applied scene=%ux%u canvas=%ux%u MetalFX=%d (guest layout requested)\n",rw,rh,w,h,up);
}
/* Key 3: cycle the active 2K presentation path. The normal startup is 1080p game output with the MetalFX output scaler
   enabled; native 2K switches the game's canvas/UI to 2560x1440; off returns to 1080p and disables the output scaler. */
int runtime_output_mode_cycle(void) {
    if (!output_page) {
        fprintf(stderr, "[totk] key 3: 2K mode cycling needs a 2K-capable start (TOTK_OUTPUT_RES=auto with the HeapDef overlay, or <w>x<h>)\n");
        return 0;
    }
    _Atomic uint64_t *size = (_Atomic uint64_t *)(void *)(output_page + DP_OUTPUT_SIZE);
    int full = atomic_load(size) == pack_size(output_w, output_h);
    extern int mfxup_output_enabled(void);
    extern void dm_gfx_set_flag(const char *name, int value);
    int next_full, next_mfx;
    const char *name;
    if (full) { next_full = 0; next_mfx = 0; name = "关闭 2K"; }
    else if (mfxup_output_enabled()) { next_full = 1; next_mfx = 0; name = "原生 2K"; }
    else { next_full = 0; next_mfx = 1; name = "MetalFX 2K"; }
    if (full != next_full) runtime_output_res_toggle();
    dm_gfx_set_flag("mfx_output", next_mfx);
    dm_gfx_set_flag("mfx_upscale", next_mfx);
    fprintf(stderr, "[totk] key 3: %s\n", name);
    return 1;
}



/* TOTK_PCHTXT=<file>: an emulator ExeFS patch for main in pchtxt form, as community mods ship them (for example
   TOTK-Ultrawide's aspect-ratio patch), for trying them here. Mac only: the phone's code is patched at build. Its
   @nsobid must be main's build id, read from the extracted ExeFS (extracted/<version>/exefs/main at 0x40); the lines
   between @enabled and @stop are "<main address> <bytes>" (offset_shift 0x100 is the NSO header only the IPS form
   counts). It is applied before this runtime's own patches, whose checks of the original words then refuse a file that
   overlaps them. */
static void patch_pchtxt(Module *m) {
    const char *path = getenv("TOTK_PCHTXT");
    if (!path || !*path) return;
    FILE *f = fopen(path, "r");
    if (!f) runtime_fail("TOTK_PCHTXT: cannot open the file");
    char nso[256], want[41] = {0}; uint8_t id[20];
    snprintf(nso, sizeof nso, "extracted/%s/exefs/main", TOTK_GAME_DIR);
    FILE *n = fopen(nso, "rb");
    if (!n || fseek(n, 0x40, SEEK_SET) || fread(id, 1, sizeof id, n) != sizeof id) runtime_fail("TOTK_PCHTXT: cannot read main's build id from extracted/<version>/exefs/main");
    fclose(n);
    for (int i = 0; i < 20; i++) snprintf(want + 2 * i, 3, "%02X", id[i]);
    char line[1024]; int enabled = 0, matched = 0; unsigned count = 0, bytes = 0;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "@nsobid-", 8)) {
            if (strncasecmp(line + 8, want, 40)) runtime_fail("TOTK_PCHTXT is for another build of main");
            matched = 1; continue;
        }
        if (!strncmp(line, "@enabled", 8)) { enabled = 1; continue; }
        if (!strncmp(line, "@stop", 5)) break;
        unsigned long long at; char hex[512];
        if (!enabled || line[0] == '@' || sscanf(line, "%llx %511s", &at, hex) != 2) continue;
        size_t len = strlen(hex);
        if (!matched) runtime_fail("TOTK_PCHTXT: patches before its @nsobid line");
        if (len % 2 || at + len / 2 > m->file_size) runtime_fail("TOTK_PCHTXT: a patch line is malformed or outside main");
        for (size_t i = 0; i < len / 2; i++) { unsigned v; sscanf(hex + 2 * i, "%2x", &v); m->base[at + i] = (uint8_t)v; }
        count++; bytes += (unsigned)(len / 2);
    }
    fclose(f);
    if (!matched) runtime_fail("TOTK_PCHTXT has no @nsobid line");
    fprintf(stderr, "[totk] TOTK_PCHTXT %s: %u patches, %u bytes in main (build id %s)\n", path, count, bytes, want);
}

/* Frame rate (1.4.0). The game holds itself at 30 FPS: once a frame, main+0x7a3e70 (a callback of the frame function
   main+0xb7bd90, registered at main+0xb5f15c) takes a target frame time of 33.333 ms (main+0x13c94dc, read only there),
   raises it to the GPU's recent frame time when that is longer, and sleeps (svcSleepThread) whatever is left of it after
   this frame's work. Game time does not count frames: main+0x79f320 advances it by the measured frame time (ticks x 0.001,
   at most 0.35 s), so a shorter target only makes more frames. The two loads of the target read the data page after main
   instead (+60, a float in ms), which the settings panel's frame limit writes (runtime_frame_target_set):
     main+0x7a3e9c  adrp x12, 0x13c9000         -> adrp x12, <data page>   (x12 is not read again before it is rewritten)
     main+0x7a3ea8  ldr  s0, [x12, #0x4dc]      -> ldr  s0, [x12, #60]
     main+0x7a3f18  ldr  s2, [x12, #0x4dc]      -> ldr  s2, [x12, #60]
   The window's present interval the game still asks for (2) is not followed while the panel paces the frames
   (nvn_control_pacing). */
#define FRAME_TARGET_SLOT 60
static _Atomic(uint32_t) *g_frame_target;
static float g_frame_target_pending = -1;   /* asked before main was loaded: written at install */
int runtime_frame_target_set(float ms) {
    if (!(ms >= 0 && ms <= 100)) ms = 1000.0f / 30;
    if (!g_frame_target) { g_frame_target_pending = ms; return 0; }
    uint32_t bits; memcpy(&bits, &ms, 4);
    if (atomic_exchange(g_frame_target, bits) != bits) fprintf(stderr, "[totk] frame target %.3f ms (%s)\n", ms, ms > 0 ? "the game sleeps up to it" : "no sleep");
    return 1;
}
static void frame_target_install(Module *m, uint64_t data_off) {
#if TARGET_OS_IPHONE
    (void)m; (void)data_off;
#else
    static const uint64_t at[3] = {0x7a3e9c, 0x7a3ea8, 0x7a3f18};
    static const uint32_t want[3] = {0xd000612c, 0xbd44dd80, 0xbd44dd82};
    for (int i = 0; i < 3; i++) { uint32_t w; memcpy(&w, m->base + at[i], 4); if (w != want[i]) { fprintf(stderr, "[totk] frame target: main+%#llx is %08x, not %08x; the game keeps its 30 FPS\n", (unsigned long long)at[i], w, want[i]); return; } }
    if (data_off + FRAME_TARGET_SLOT + 4 > m->size) runtime_fail("frame target: no data page after main");
    int64_t pages = (int64_t)(data_off >> 12) - (int64_t)(at[0] >> 12);
    if (pages < -(1 << 20) || pages >= (1 << 20)) runtime_fail("frame target: data page out of ADRP range");
    uint32_t imm = (uint32_t)pages & 0x1fffff;
    uint32_t word[3] = {0x90000000u | ((imm & 3) << 29) | ((imm >> 2) << 5) | 12,
                        0xbd400000u | (FRAME_TARGET_SLOT / 4) << 10 | 12 << 5 | 0,
                        0xbd400000u | (FRAME_TARGET_SLOT / 4) << 10 | 12 << 5 | 2};
    g_frame_target = (_Atomic(uint32_t) *)(void *)(m->base + data_off + FRAME_TARGET_SLOT);
    float ms = 1000.0f / 30; uint32_t bits; memcpy(&bits, &ms, 4); atomic_store(g_frame_target, bits);
    for (int i = 0; i < 3; i++) memcpy(m->base + at[i], &word[i], 4);
    if (g_frame_target_pending >= 0) runtime_frame_target_set(g_frame_target_pending);
    fprintf(stderr, "[totk] 1.4.0 frame rate: the game's 30 FPS target follows the settings' frame limit\n");
#endif
}

void runtime_game_patches(Module *m) {
    /* The player's own patches, if any, then this runtime's (1.4.0: picture shape, frame rate). (The copied Tears of the Kingdom body after
       this, 60 FPS and real-time step at that game's addresses, was never reached and is gone, after PR #218.) */
    patch_pchtxt(m);
    /* Other picture shapes (aspect_patch.h): in 1.4.0 every engine camera that builds a perspective matrix (main+0x6aab4,
       0x6f14c, 0x787c4 ... : fovy at +0x40, the matrix from +0x44) asks for its aspect ratio with a virtual call (vtable
       +0x60; near and far at +0x50 / +0x58). Eleven camera classes share one getter, main+0x67be0, which divides the
       screen's width by its height (fdiv s0, s0, s1 at main+0x67c24); that division is the site. No ratio is stored
       anywhere in memory, so it cannot be found by its value: the getter came from the cameras' vtables. */
    if (!strcmp(TOTK_GAME_VERSION, "1.4.0")) {
        static const uint64_t sites[] = {0x67c24};
        aspect_install(m, "1.4.0", sites, 1, (m->text_end + 15) & ~15ULL, (m->file_size + 0x3fff) & ~0x3fffULL);
        frame_target_install(m, (m->file_size + 0x3fff) & ~0x3fffULL);
    } else if (aspect_requested()) runtime_fail("TOTK_ASPECT: Luigi's Mansion 3 1.4.0 only so far");
}
#elif defined(GAME_ORI)
#include "game_patches.h"
#include "aspect_patch.h"
#include "game_version.h"
#include "world_survey.h"
#include "control_policy.h"
#include <TargetConditionals.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdatomic.h>
#include <math.h>

/* 60 FPS.
   TOTK's adaptive present-interval controller (main+0x8f6bec, called once per frame from main+0x8f68b4) turns the main
   thread's measured frame work time (system object +0x118, written at main+0x8f6a44 just before the present) into a
   number of 60 Hz ticks, clamps it to the controller's [minimum, maximum] interval and hands the result both to
   nvnWindowSetPresentInterval and to the variable-frame-rate step (main+0x7a83e4: ratio = interval * 0.5, frame time =
   interval / 60). Shipping code uses a minimum of 2 (30 fps), so game speed follows whatever interval is chosen.
   The patch lowers the minimum to 1 (60 fps). The controller still raises the interval to 2 or 3 when a frame's work
   does not fit, with its own hysteresis, so slow scenes fall back to 30 or 20 fps at correct speed.
   Two further sites make the lowering robust: the controller now tries a lower interval when the measured work fits
   it (instead of waiting for a stored candidate that shipping code initialises to the old minimum), and the lowered
   result is floored at 1 so an interval of 0 can never reach the window or the frame-rate step.
   TOTK_FPS60=0 leaves the shipping controller untouched. */
typedef struct { uint64_t offset; uint32_t original, replacement; const char *what; } GamePatch;

static const GamePatch fps60_sites[] = {
    {GAME_ADDR(0x8f6c60), 0x6b08015f, 0x7100055f, "clamp: cmp w10, #1 (was cmp w10, w8 = minimum)"},
    {GAME_ADDR(0x8f6c64), 0x1a89b10a, 0x1a9fa52a, "clamp: csinc w10, w9, wzr, ge (desired = max(desired, 1))"},
    {GAME_ADDR(0x8f6c88), 0xb9401a8a, 0xd503201f, "lower trigger: nop the stored-candidate load (try lower when desired < current)"},
    {GAME_ADDR(0x8f6d18), 0x6b08015f, 0x7100055f, "raise path: cmp w10, #1"},
    {GAME_ADDR(0x8f6d28), 0x1a88c1ac, 0x1a9fc5ac, "raise path: csinc w12, w13, wzr, gt (next lower candidate floors at 1)"},
    {GAME_ADDR(0x8f6d7c), 0xb9400288, 0x52800028, "lower path: mov w8, #1 (minimum interval 1)"},
    {GAME_ADDR(0x8f6d98), 0x2a0a03f5, 0x1a9fa555, "lower path: csinc w21, w10, wzr, ge (result never below 1)"},
};

static int fps60_enabled(void) {
    const char *e = getenv("TOTK_FPS60");
    return !(e && !strcmp(e, "0"));
}

/* One atomic 64-bit value holds ratio (low float) and frame seconds (high
   float). The guest reads the two lanes independently; both always remain
   finite and in range, including if an update falls between the reads. */
static _Atomic uint64_t *frame_step_data;
static uint64_t last_present_ns;
static double frame_samples[5];
static unsigned frame_sample_count, frame_sample_next;

static int realtime_enabled(void) {
    const char *e = getenv("TOTK_REALTIME");
    return !(e && !strcmp(e, "0"));
}

static uint64_t frame_step_bits(float seconds) {
    float ratio = seconds * 30.0f;
    uint32_t lo, hi;
    memcpy(&lo, &ratio, 4);
    memcpy(&hi, &seconds, 4);
    return (uint64_t)lo | ((uint64_t)hi << 32);
}

/* Diagnostics (TOTK_INPUT_FILE "framestep <ms>"): pin the frame step to a fixed length, 0 back to real time. 2026-10-17
   this showed the game over "retry" waiting on a step of at least one 30 fps frame. */
static _Atomic uint32_t pinned_step_us;
void runtime_frame_step_pin(double ms) {
    uint32_t us = ms > 0 ? (uint32_t)(ms * 1000.0 + 0.5) : 0;
    atomic_store(&pinned_step_us, us);
    if (frame_step_data && us) atomic_store_explicit(frame_step_data, frame_step_bits((float)(us / 1e6)), memory_order_release);
    if (!us) fprintf(stderr, "[totk] frame step back to real time\n");
    else fprintf(stderr, "[totk] frame step pinned at %.3f ms (ratio %.3f, diagnostics)%s\n", us / 1000.0, us / 1e6 * 30.0,
                 frame_step_data ? "" : " -- but the real-time patch is off, nothing changes");
}
static void render_control_latch(void);
static _Atomic uint64_t render_control_request;
static _Atomic uint64_t render_control_applied;
void runtime_frame_step_update(uint64_t now_ns) {
    render_control_latch();
    if (!frame_step_data || !now_ns) return;
    if (atomic_load_explicit(&pinned_step_us, memory_order_relaxed)) { last_present_ns = now_ns; return; }
    if (!last_present_ns) { last_present_ns = now_ns; return; }
    double dt = (double)(now_ns - last_present_ns) * 1e-9;
    last_present_ns = now_ns;
    if (dt > 0.25 || dt < 0.001) { frame_sample_count = frame_sample_next = 0; return; }
    double minimum = atomic_load(&render_control_request) ? 1.0 / 1000.0 : 1.0 / 120.0;
    if (dt < minimum) dt = minimum;
    if (dt > 1.0 / 15.0) dt = 1.0 / 15.0;
    frame_samples[frame_sample_next++ % 5] = dt;
    if (frame_sample_count < 5) frame_sample_count++;
    double sum = 0;
    for (unsigned i = 0; i < frame_sample_count; i++) sum += frame_samples[i];
    atomic_store_explicit(frame_step_data, frame_step_bits((float)(sum / frame_sample_count)), memory_order_release);
}

static uint32_t adrp_reg(unsigned rd, uint64_t site, uint64_t target) {
    int64_t pages = (int64_t)(target >> 12) - (int64_t)(site >> 12);
    if (pages < -(1 << 20) || pages >= (1 << 20)) runtime_fail("real-time frame-step data outside ADRP range");
    uint32_t imm = (uint32_t)pages & 0x1fffff;
    return 0x90000000u | ((imm & 3u) << 29) | ((imm >> 2) << 5) | (rd & 31u);
}
static uint32_t adrp_x9(uint64_t site, uint64_t target) { return adrp_reg(9, site, target); }

/* iOS cannot write code pages at run time: tools/export (TOTK_EXPORT_IOS, runtime/loader.c) runs these same patches on the
   Mac and the patched text is embedded in the app. On the device the loader only checks that the patched words are there. */
#if TARGET_OS_IPHONE
#define CODE_PATCHED_AT_BUILD 1
#else
#define CODE_PATCHED_AT_BUILD 0
#endif

static void put_word(Module *m, uint64_t off, uint32_t word, const char *what) {
    if (!CODE_PATCHED_AT_BUILD) { memcpy(m->base + off, &word, 4); return; }
    uint32_t have;
    memcpy(&have, m->base + off, 4);
    if (have != word) {
        fprintf(stderr, "[totk] %s main+%#llx: embedded %08x, expected patched %08x\n", what, (unsigned long long)off, have, word);
        runtime_fail("embedded main text was not patched at build time (ios/tools/build_embed.sh)");
    }
}

static void patch_realtime(Module *m) {
    /* The loader reserved a writable page immediately after main's image.
       No game allocation or rewritten-code veneer can overlap this page. */
    uint64_t data_off = (m->file_size - m->pre + 0x3fff) & ~0x3fffULL;
    if (data_off + 0x4000 != m->size || data_off & 0xfff) runtime_fail("real-time frame-step page layout");
    static const struct { uint64_t off; uint32_t original; } sites[] = {
        {GAME_ADDR(0x7a83f4),0x1e220020}, {GAME_ADDR(0x7a83f8),0x52a84e08}, {GAME_ADDR(0x7a83fc),0x1e270101},
        {GAME_ADDR(0x7a8400),0x1e2c1002}, {GAME_ADDR(0x7a840c),0x1e211801}, {GAME_ADDR(0x7a8410),0x1e220800},
        {GAME_ADDR(0x8f68b8),0xbd425e60}, {GAME_ADDR(0x8f68bc),0x1e2c1001},
        {GAME_ADDR(0x8f68cc),0x5e21d800}, {GAME_ADDR(0x8f68d0),0x1e210800}
    };
    for (size_t i = 0; i < sizeof sites / sizeof *sites; i++) {
        uint32_t word = 0;
        if (sites[i].off + 4 > m->text_end) runtime_fail("real-time frame-step site outside main text");
        memcpy(&word, m->base + sites[i].off, 4);
        if (CODE_PATCHED_AT_BUILD) break;   /* checked against the patched words below */
        if (word != sites[i].original) {
            fprintf(stderr,"[totk] real-time frame-step main+%#llx: found %08x expected %08x\n",
                    (unsigned long long)sites[i].off, word, sites[i].original);
            runtime_fail("real-time frame-step requires matching game-version original instructions");
        }
    }
    const uint32_t nop = 0xd503201f;
    uint32_t repl[] = {
        adrp_x9((uintptr_t)m->base + GAME_ADDR(0x7a83f4), (uintptr_t)m->base + data_off),
        0xbd400120, /* ldr s0, [x9]       : ratio = dt * 30 */
        0xbd400521, /* ldr s1, [x9, #4]   : dt in seconds  */
        nop, nop, nop,
        adrp_x9((uintptr_t)m->base + GAME_ADDR(0x8f68b8), (uintptr_t)m->base + data_off),
        0xbd400120, /* global ratio, same shared value */
        nop, nop
    };
    for (size_t i = 0; i < sizeof sites / sizeof *sites; i++)
        put_word(m, sites[i].off, repl[i], "real-time frame step");
    frame_step_data = (_Atomic uint64_t *)(void *)(m->base + data_off);
    atomic_store(frame_step_data, frame_step_bits(1.0f / 60.0f));
    fprintf(stderr,"[totk] real-time frame step: %zu verified instructions; initial 16.67 ms, sampled at each present\n",
            sizeof sites / sizeof *sites);
}

/* Render resolution (TOTK_RENDER_RES=<w>x<h>, e.g. 960x540).
   main+0xc63064 reads the scene render size {w, h} from the game's parameter tree (main+0xc6325c: handheld 1280x720,
   docked 1600x900), converts it to floats and stores it in the renderer at +0xcc4 / +0xcc8; every scene render target
   is sized from there (traced with TOTK_SIZE_CHAIN: the per-frame render-target requests at main+0xa2818c take their
   size from this view). The community 1008p / 1080p exefs patches change the same place. Here the size comes from the
   loader's data page after main (the real-time frame-step page, +16): three instructions,
     main+0xc630bc  scvtf s0, s8              -> adrp x9, <page>
     main+0xc630c4  str s0, [x19, #0xcc4]     -> ldp s0, s1, [x9, #16]
     main+0xc630c8  scvtf s1, s9              -> str s0, [x19, #0xcc4]
   and the store of s1 at main+0xc630d8 stays. The size read from the parameter is then not used. The host writes the
   page at load, so on the phone (code patched at build) the size is still chosen at run time: TOTK_RENDER_RES, or the
   game's handheld 1280x720 when unset / 0 (the phone always reports handheld mode). The game's final passes scale the
   scene to its output (1280x720 handheld). */
static const GamePatch render_res_sites[3] = {
    {GAME_ADDR(0xc630bc), 0x5e21d900, 0, "scvtf s0, s8 -> adrp x9, <data page>"},
    {GAME_ADDR(0xc630c4), 0xbd0cc660, 0x2d420520, "str s0, [x19, #0xcc4] -> ldp s0, s1, [x9, #16]"},
    {GAME_ADDR(0xc630c8), 0x5e21d921, 0xbd0cc660, "scvtf s1, s9 -> str s0, [x19, #0xcc4]"},
};
static _Atomic uint64_t *render_control_page;
static int render_res(unsigned *w, unsigned *h) {
    uint64_t request=atomic_load(&render_control_request);
    if(request){*w=(request>>24)&4095;*h=(request>>36)&4095;return 1;}
    const char *e = getenv("TOTK_RENDER_RES");
    if (!e || !*e || !strcmp(e, "0")) return 0;
    if (sscanf(e, "%ux%u", w, h) != 2 || *w < 64 || *h < 64 || *w > 4096 || *h > 4096) runtime_fail("TOTK_RENDER_RES must be <width>x<height>");
    return 1;
}
static void patch_render_res(Module *m) {
    uint64_t data_off = (m->file_size - m->pre + 0x3fff) & ~0x3fffULL;
    unsigned w = 1280, h = 720; int set = render_res(&w, &h);
    if (!CODE_PATCHED_AT_BUILD && !set) return;   /* Mac: the game's own size unless asked */
    uint32_t want[3] = {adrp_x9((uintptr_t)m->base + render_res_sites[0].offset, (uintptr_t)m->base + data_off),
                        render_res_sites[1].replacement, render_res_sites[2].replacement};
    if (CODE_PATCHED_AT_BUILD) {
        uint32_t have; memcpy(&have, m->base + render_res_sites[0].offset, 4);
        if (have == render_res_sites[0].original) { fprintf(stderr, "[totk] render resolution: the game's own (not patched at build)\n"); return; }
        for (int i = 0; i < 3; i++) put_word(m, render_res_sites[i].offset, want[i], "render resolution");   /* checks */
    } else {
        for (int i = 0; i < 3; i++) {
            uint32_t word; memcpy(&word, m->base + render_res_sites[i].offset, 4);
            if (word != render_res_sites[i].original) {
                fprintf(stderr, "[totk] render resolution patch main+%#llx: found %08x, expected %08x (%s)\n",
                        (unsigned long long)render_res_sites[i].offset, word, render_res_sites[i].original, render_res_sites[i].what);
                runtime_fail("render resolution patch: main does not match the selected game version");
            }
        }
        for (int i = 0; i < 3; i++) memcpy(m->base + render_res_sites[i].offset, &want[i], 4);
    }
    float v[2] = {(float)w, (float)h};
    memcpy(m->base + data_off + 16, v, sizeof v);
    render_control_page=(_Atomic uint64_t *)(void *)(m->base+data_off+16);
    fprintf(stderr, "[totk] render resolution patch: scene render size %ux%u%s (3 instructions at main+0xc630bc, value on the data page)\n",
            w, h, set ? "" : " (the game's handheld size; TOTK_RENDER_RES not set)");
}

/* Output resolution ("true 2K", 2026-10-17; key 3 switches it while playing). Two sizes are 1920x1080 in the game:
   1. The swapchain. nnMain writes the framework's display size as a constant before creating the graphics framework
      ("NvInitializeGraphics"); the framework's system object keeps it at +0x9c / +0xa0 and creates the swapchain from it
      (main+0xe9d8c0). It is made the largest output size (2560x1440), fixed for the run:
        main+0xe996ac  mov  x8, #0x780            (1920)   -> mov  x8, #w
        main+0xe996b0  movk x8, #0x438, lsl #32   (1080)   -> movk x8, #h, lsl #32
   2. The output size of the graphics parameters (docked and handheld entries, with inheritance: +0x38 of the entry, getter
      main+0xc632b0; +0x30 is the scene render size, 1600x900 docked). main+0xc63064 reads it for the current mode and gives it
      to the window crop and to the renderer's display slot 0 (main+0xc631e0 -> main+0xc6322c, renderer +0x388); the canvas the
      game composes the frame in is that slot times the display scale (main+0x93b9c4, scale 1.0), and the final copy to the
      swapchain draws that size. It is read from the loader's data page instead (+32, {w, h}), and the renderer the routine
      works on is stored next to it (+40) so the host can ask for a new layout (the getter has no side effects):
        main+0xc630a4  mov  x0, x20               -> adrp x21, <data page>
        main+0xc630a8  bl   main+0xc632b0         -> str  x19, [x21, #40]   (x19 = the renderer)
        main+0xc630ac  ldr  x21, [x0]             -> ldr  x21, [x21, #32]   (the output size)
   Switching while playing (key 3, runtime_output_res_toggle): main+0x1185358 (called from main+0x1185310, an event handler
   the renderer registers by name hash at main+0xec86c8; also main+0xc5fd00) re-runs main+0xc63064 when the operation mode
   changed or bit 0x200 of the renderer's +0xca4 is set, then clears the bit and flags the displays for rebuilding (+0xca0
   bit 0) -- the path a Switch takes when it is docked or undocked. The host writes the other size to the data page, sets
   that bit and posts the "operation mode changed" notification (oe message 30; the mode itself stays docked) so that the
   handler runs; the game lays out its crop, canvas and UI again at the new size. At 1920x1080 the picture fills the
   swapchain's top-left (the crop says so) and the present scales it to the window (MetalFX when the window is bigger: the
   2K output). The scene keeps its render size either way; its final upscale (MetalFX on the Mac, shader a3a570eb) writes
   the canvas.
   TOTK_OUTPUT_RES: auto (the Mac default) = a 2560x1440 swapchain and heaps so that key 3 can switch at any time, starting at
   1920x1080 (the user's choice, 2026-10-17: "default 1080p"; needs the HeapDef overlay built by make romfs-patches; without
   it the game's own 1920x1080, no switching); <w>x<h> = that largest size, starting there (TOTK_OUTPUT_RES=2560x1440 starts
   in true 2K); 0 = the game's own 1920x1080, no switching. iOS and the iOS export (TOTK_EXPORT_IOS) keep the game's own size. Decided once;
   every caller sees the same answer. Mac only. */
static int output_full_at_start = 1;
static int output_res_auto(unsigned *w, unsigned *h) {
#if TARGET_OS_OSX
    if (getenv("TOTK_EXPORT_IOS")) return 0;
    const char *dir = getenv("TOTK_ROMFS_PATCHES_OUT"); char path[4096];
    snprintf(path, sizeof path, "%s/2560x1440/manifest.tsv", dir ? dir : "extracted/" TOTK_GAME_DIR "/romfs-patches-out");
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "[totk] true 2K (TOTK_OUTPUT_RES=auto): off, %s is missing (make romfs-patches)\n", path); return 0; }
    fclose(f);
    *w = 2560; *h = 1440; output_full_at_start = 0;
    fprintf(stderr, "[totk] true 2K (TOTK_OUTPUT_RES=auto): starts at 1920x1080 (the default); key 3 switches between 1920x1080 and 2560x1440\n");
    return 1;
#else
    (void)w; (void)h; return 0;
#endif
}
static int output_res(unsigned *w, unsigned *h) {
    static int decided, on; static unsigned cw, ch;
    if (!decided) {
        const char *e = getenv("TOTK_OUTPUT_RES");
        /* iOS shows 720p only (the user, 2026-10-18), auto or not; the iOS export (TOTK_EXPORT_IOS) makes the phone's
           embedded code on the Mac, so it follows the same rule. */
        if (TARGET_OS_IPHONE || getenv("TOTK_EXPORT_IOS")) {
            on = 0;
            if (e && *e && strcmp(e, "0") && strcmp(e, "auto")) fprintf(stderr, "[totk] TOTK_OUTPUT_RES=%s ignored: iOS shows 720p only\n", e);
        } else if (e && !strcmp(e, "0")) on = 0;
        else if (!e || !*e || !strcmp(e, "auto")) on = output_res_auto(&cw, &ch);
        else if (sscanf(e, "%ux%u", &cw, &ch) != 2 || cw < 640 || ch < 360 || cw > 7680 || ch > 4320) runtime_fail("TOTK_OUTPUT_RES must be <width>x<height> (640x360 .. 7680x4320), auto or 0");
        else on = 1;
        decided = 1;
    }
    if (on) { *w = cw; *h = ch; }
    return on;
}
int runtime_output_res(unsigned *w, unsigned *h) { return !CODE_PATCHED_AT_BUILD && output_res(w, h); }
/* The canvas-sized render targets come from agl::utl::DynamicTextureAllocator (initialised once, main+0x8e1a98): a single
   heap of the HeapDef size "DynamicTextureAllocatorMem" (113664 KiB), carved from the "Graphics" heap (201728 KiB, the heap
   of gsys::SystemTask), with no parent to grow from. At 2560x1440 the title runs out of it (the allocator main+0x798934
   then dereferences the null block, main+0x799390). The HeapDef overlay for the output size (scripts/make_output_res_overlay.py,
   loaded by runtime/romfs.c) scales DynamicTextureAllocatorMem with the output pixels, rounded up to whole MiB, and grows
   Graphics by the same amount; the application pool grows by it too (rounded up to 2 MiB), so no other heap shrinks. */
uint64_t runtime_output_res_extra_bytes(void) {
    unsigned w, h;
    if (!runtime_output_res(&w, &h)) return 0;
    double ratio = (double)w * h / (1600.0 * 900.0); // reserve for native 3D at the maximum selectable canvas, too
    if (ratio <= 1.0) return 0;
    uint64_t kib = (uint64_t)ceil(113664.0 * ratio / 1024.0) * 1024 - 113664;
    return kib << 10;
}
enum { DP_OUTPUT_SIZE = 32, DP_RENDERER = 40 };   /* data page: the output size {w, h} the game reads; the renderer it stores */
static _Atomic(uint8_t *) output_page;
static unsigned output_w, output_h;   /* the largest output size (the swapchain) */
static uint64_t pack_size(unsigned w, unsigned h) { return (uint64_t)h << 32 | w; }
uint64_t runtime_output_size_current(void) {
    uint8_t *page = atomic_load(&output_page);
    return page ? atomic_load((_Atomic uint64_t *)(void *)(page + DP_OUTPUT_SIZE)) : pack_size(1920, 1080);
}
static void patch_output_res(Module *m) {
    unsigned w, h;
    if (CODE_PATCHED_AT_BUILD || !output_res(&w, &h)) return;
    uint64_t data_off = (m->file_size - m->pre + 0x3fff) & ~0x3fffULL;
    if (data_off + 0x4000 != m->size || data_off & 0xfff) runtime_fail("output resolution data page layout");
    const GamePatch sites[5] = {
        {GAME_ADDR(0xe996ac), 0xd280f008, 0xd2800000u | (w << 5) | 8u, "mov x8, #0x780 (1920) -> mov x8, #w (the swapchain)"},
        {GAME_ADDR(0xe996b0), 0xf2c08708, 0xf2c00000u | (h << 5) | 8u, "movk x8, #0x438, lsl #32 (1080) -> movk x8, #h, lsl #32"},
        {GAME_ADDR(0xc630a4), 0xaa1403e0, adrp_reg(21, (uintptr_t)m->base + GAME_ADDR(0xc630a4), (uintptr_t)m->base + data_off), "mov x0, x20 -> adrp x21, <data page>"},
        {GAME_ADDR(0xc630a8), GAME_OUTPUT_CALL_WORD, 0xf90016b3, "bl main+0xc632b0 (the parameters' output size) -> str x19, [x21, #40] (the renderer)"},
        {GAME_ADDR(0xc630ac), 0xf9400015, 0xf94012b5, "ldr x21, [x0] -> ldr x21, [x21, #32] (the output size)"},
    };
    for (int i = 0; i < 5; i++) {
        uint32_t word; memcpy(&word, m->base + sites[i].offset, 4);
        if (word != sites[i].original) {
            fprintf(stderr, "[totk] output resolution patch main+%#llx: found %08x, expected %08x (%s)\n", (unsigned long long)sites[i].offset, word, sites[i].original, sites[i].what);
            runtime_fail("output resolution patch: main does not match the selected game version");
        }
    }
    uint8_t *page = m->base + data_off; output_w = w; output_h = h;
    atomic_store((_Atomic uint64_t *)(void *)(page + DP_OUTPUT_SIZE), output_full_at_start ? pack_size(w, h) : pack_size(1920, 1080));
    atomic_store((_Atomic uint64_t *)(void *)(page + DP_RENDERER), 0);
    for (int i = 0; i < 5; i++) memcpy(m->base + sites[i].offset, &sites[i].replacement, 4);
    atomic_store(&output_page, page);   /* Publish initialized state to the HUD on the main thread. */
    fprintf(stderr, "[totk] output resolution patch: swapchain %ux%u (main+0xe996ac), the game's output %s from the data page (main+0xc630a4); texture heap and Graphics +%llu KiB (HeapDef overlay)\n",
            w, h, output_full_at_start ? "at that size" : "1920x1080 for now", (unsigned long long)(runtime_output_res_extra_bytes() >> 10));
}
/* Two-state output-size helper retained for internal use: switch between the largest size and 1920x1080. The renderer
   lays out again at the next frame (see patch_output_res). */
int runtime_output_res_toggle(void) {
    if (!output_page) { fprintf(stderr, "[totk] key 3: switching the output size needs a 2K-capable start (TOTK_OUTPUT_RES auto with the HeapDef overlay, or <w>x<h>)\n"); return 0; }
    _Atomic uint64_t *size = (_Atomic uint64_t *)(void *)(output_page + DP_OUTPUT_SIZE);
    int full = atomic_load(size) != pack_size(output_w, output_h);
    atomic_store(size, full ? pack_size(output_w, output_h) : pack_size(1920, 1080));
    uint64_t renderer = atomic_load((_Atomic uint64_t *)(void *)(output_page + DP_RENDERER));
    const char *before = "";
    if (renderer) {
        uint32_t old = __atomic_fetch_or((uint32_t *)(uintptr_t)(renderer + 0xca4), 0x200u, __ATOMIC_SEQ_CST);
        before = old & 0x200u ? " (the previous switch was still pending)" : "";
        runtime_oe_push_message(30);   /* nn::oe "operation mode changed": the game runs its display handler (main+0x1185310) */
    }
    fprintf(stderr, "[totk] key 3: the game's output %ux%u (%s)%s%s\n", full ? output_w : 1920u, full ? output_h : 1080u,
            full ? "true 2K: the canvas and the UI at that size" : "the 2K output: 1080p canvas, MetalFX scales it at present",
            renderer ? " from the next layout" : "; the game has not laid out its displays yet, it takes this size when it does", before);
    return 1;
}
/* A single request contains canvas w/h, scene w/h and the upscale preset.
   The UI never rewrites guest text or touches renderer memory. Present latches
   it into the already-patched data page before the next layout, like key 3. */
int runtime_render_configure(unsigned w,unsigned h,int quality) {
    uint64_t scene=totk_control_render(w,h,quality);if(!scene)return 0;
    uint64_t request=w|((uint64_t)h<<12)|((scene&4095)<<24)|(((scene>>32)&4095)<<36)|((uint64_t)quality<<48);
    atomic_store(&render_control_request,request);return 1;
}
uint64_t runtime_render_applied(void){return atomic_load(&render_control_applied);}
static void render_control_latch(void) {
    uint64_t request=atomic_load(&render_control_request);
    if(!request||request==atomic_load(&render_control_applied)||!render_control_page||!output_page)return;
    unsigned w=request&4095,h=(request>>12)&4095,rw=(request>>24)&4095,rh=(request>>36)&4095;
    if(w>output_w||h>output_h){fprintf(stderr,"[totk-controls] target %ux%u exceeds allocated canvas %ux%u; request declined\n",w,h,output_w,output_h);return;}
    float f[2]={(float)rw,(float)rh};uint64_t bits;memcpy(&bits,f,8);atomic_store(render_control_page,bits);
    atomic_store((_Atomic uint64_t *)(void *)(output_page+DP_OUTPUT_SIZE),pack_size(w,h));
    uint64_t renderer=atomic_load((_Atomic uint64_t *)(void *)(output_page+DP_RENDERER));
    if(renderer){__atomic_fetch_or((uint32_t *)(uintptr_t)(renderer+0xca4),0x200u,__ATOMIC_SEQ_CST);runtime_oe_push_message(30);}
    extern void dm_gfx_set_flag(const char *,int);
    int up=(request>>48)!=0;dm_gfx_set_flag("mfx_upscale",up);dm_gfx_set_flag("mfx_output",0);
    atomic_store(&render_control_applied,request);
    fprintf(stderr,"[totk-controls] applied scene=%ux%u canvas=%ux%u MetalFX=%d (guest layout requested)\n",rw,rh,w,h,up);
}
/* Key 3: cycle the active 2K presentation path. The normal startup is 1080p game output with the MetalFX output scaler
   enabled; native 2K switches the game's canvas/UI to 2560x1440; off returns to 1080p and disables the output scaler. */
int runtime_output_mode_cycle(void) {
    if (!output_page) {
        fprintf(stderr, "[totk] key 3: 2K mode cycling needs a 2K-capable start (TOTK_OUTPUT_RES=auto with the HeapDef overlay, or <w>x<h>)\n");
        return 0;
    }
    _Atomic uint64_t *size = (_Atomic uint64_t *)(void *)(output_page + DP_OUTPUT_SIZE);
    int full = atomic_load(size) == pack_size(output_w, output_h);
    extern int mfxup_output_enabled(void);
    extern void dm_gfx_set_flag(const char *name, int value);
    int next_full, next_mfx;
    const char *name;
    if (full) { next_full = 0; next_mfx = 0; name = "关闭 2K"; }
    else if (mfxup_output_enabled()) { next_full = 1; next_mfx = 0; name = "原生 2K"; }
    else { next_full = 0; next_mfx = 1; name = "MetalFX 2K"; }
    if (full != next_full) runtime_output_res_toggle();
    dm_gfx_set_flag("mfx_output", next_mfx);
    dm_gfx_set_flag("mfx_upscale", next_mfx);
    fprintf(stderr, "[totk] key 3: %s\n", name);
    return 1;
}

/* Diagnostic (Mac): TOTK_TRAP_AT=<main offset> writes brk #0 there; the crash handler (runtime/loader.c, SIGTRAP) then prints
   the registers and the call chain at that moment, plus what TOTK_CRASH_MEM / TOTK_CRASH_HEAPFIND / TOTK_CRASH_HEAPWALK ask for,
   and exits: "stop here and show me the state" without a debugger. */
static void patch_trap(Module *m) {
    const char *e = getenv("TOTK_TRAP_AT");
    if (CODE_PATCHED_AT_BUILD || !e || !*e) return;
    uint64_t off = strtoull(e, NULL, 0);
    if (off & 3 || off + 4 > m->text_end) runtime_fail("TOTK_TRAP_AT must be a 4-byte aligned offset in main's text");
    uint32_t brk = 0xd4200000, was;
    memcpy(&was, m->base + off, 4);
    memcpy(m->base + off, &brk, 4);
    fprintf(stderr, "[totk] TOTK_TRAP_AT: brk at main+%#llx (was %08x); the game stops there with a register dump\n", (unsigned long long)off, was);
}

static void check_site(const Module *m, const GamePatch *p) {
    if (p->offset + 4 > m->text_end) runtime_fail("60 FPS patch site outside the main text segment");
    uint32_t word;
    memcpy(&word, m->base + p->offset, sizeof word);
    if (word != p->original) {
        fprintf(stderr, "[totk] 60 FPS patch main+%#llx: found %08x, expected %08x (%s)\n",
                (unsigned long long)p->offset, word, p->original, p->what);
        runtime_fail("60 FPS patch: main does not match the selected game version");
    }
}

/* TOTK_PCHTXT=<file>: an emulator ExeFS patch for main in pchtxt form, as community mods ship them (for example
   TOTK-Ultrawide's aspect-ratio patch), for trying them here. Mac only: the phone's code is patched at build. Its
   @nsobid must be main's build id, read from the extracted ExeFS (extracted/<version>/exefs/main at 0x40); the lines
   between @enabled and @stop are "<main address> <bytes>" (offset_shift 0x100 is the NSO header only the IPS form
   counts). It is applied before this runtime's own patches, whose checks of the original words then refuse a file that
   overlaps them. */
static void patch_pchtxt(Module *m) {
    const char *path = getenv("TOTK_PCHTXT");
    if (!path || !*path) return;
    FILE *f = fopen(path, "r");
    if (!f) runtime_fail("TOTK_PCHTXT: cannot open the file");
    char nso[256], want[41] = {0}; uint8_t id[20];
    snprintf(nso, sizeof nso, "extracted/%s/exefs/main", TOTK_GAME_DIR);
    FILE *n = fopen(nso, "rb");
    if (!n || fseek(n, 0x40, SEEK_SET) || fread(id, 1, sizeof id, n) != sizeof id) runtime_fail("TOTK_PCHTXT: cannot read main's build id from extracted/<version>/exefs/main");
    fclose(n);
    for (int i = 0; i < 20; i++) snprintf(want + 2 * i, 3, "%02X", id[i]);
    char line[1024]; int enabled = 0, matched = 0; unsigned count = 0, bytes = 0;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "@nsobid-", 8)) {
            if (strncasecmp(line + 8, want, 40)) runtime_fail("TOTK_PCHTXT is for another build of main");
            matched = 1; continue;
        }
        if (!strncmp(line, "@enabled", 8)) { enabled = 1; continue; }
        if (!strncmp(line, "@stop", 5)) break;
        unsigned long long at; char hex[512];
        if (!enabled || line[0] == '@' || sscanf(line, "%llx %511s", &at, hex) != 2) continue;
        size_t len = strlen(hex);
        if (!matched) runtime_fail("TOTK_PCHTXT: patches before its @nsobid line");
        if (len % 2 || at + len / 2 > m->file_size) runtime_fail("TOTK_PCHTXT: a patch line is malformed or outside main");
        for (size_t i = 0; i < len / 2; i++) { unsigned v; sscanf(hex + 2 * i, "%2x", &v); m->base[at + i] = (uint8_t)v; }
        count++; bytes += (unsigned)(len / 2);
    }
    fclose(f);
    if (!matched) runtime_fail("TOTK_PCHTXT has no @nsobid line");
    fprintf(stderr, "[totk] TOTK_PCHTXT %s: %u patches, %u bytes in main (build id %s)\n", path, count, bytes, want);
}

#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
/* Experimental native high-res (e.g. 2K 2560x1440 or 4K 3840x2160) for Dave base v1.0.0.209:
   Set DAVE_NATIVE_RES=<W>x<H> (640..4095 x 360..4095) or DAVE_NATIVE_2K=1 (alias for 2560x1440).
   Raises Unity's hardcoded Switch docked resolution (1920x1080) in ScreenManagerSwitch::SetResolution,
   GfxDeviceNVN default backbuffer, GetDockedResolution, and NVN swapchain color/depth TextureBuilder
   calls. Swapchain pool storage size is computed dynamically via nvnTextureBuilderGetStorageSize.
   Every site is verified against its original instruction first. */
extern int runtime_dave_saved_native_res(unsigned *w, unsigned *h);
extern void runtime_dave_note_native_res(unsigned w, unsigned h);
static void patch_dave_native_res(Module *m) {
    unsigned w = 1920, h = 1080;
    const char *res = getenv("DAVE_NATIVE_RES");
    const char *e2k = getenv("DAVE_NATIVE_2K");
    if (res && *res) {
        if (!strcmp(res, "0")) { runtime_dave_note_native_res(1920, 1080); return; }
        if (sscanf(res, "%ux%u", &w, &h) != 2 || w < 640 || h < 360 || w > 4095 || h > 4095)
            runtime_fail("DAVE_NATIVE_RES must be <W>x<H> (640..4095 x 360..4095)");
    } else if (e2k && *e2k) {
        if (!strcmp(e2k, "0")) { runtime_dave_note_native_res(1920, 1080); return; }
        w = 2560; h = 1440;
    } else {
        runtime_dave_saved_native_res(&w, &h);
    }
    runtime_dave_note_native_res(w, h);
    if (w == 1920 && h == 1080) return;
    static const struct { uint64_t offset; uint32_t original; uint8_t is_h, is_cmp; } sites[] = {
        {0x614090, 0x711e02bfu, 0, 1},   /* cmp w21, #0x780 */
        {0x614094, 0x5280f008u, 0, 0},   /* mov w8, #0x780  */
        {0x61409c, 0x7110e29fu, 1, 1},   /* cmp w20, #0x438 */
        {0x6140a4, 0x52808708u, 1, 0},   /* mov w8, #0x438  */
        {0x6140e4, 0x711e02bfu, 0, 1},   /* cmp w21, #0x780 */
        {0x6140ec, 0x7110e29fu, 1, 1},   /* cmp w20, #0x438 */
        {0xbc76f0, 0x52808703u, 1, 0},   /* mov w3, #0x438  */
        {0xbc76fc, 0x5280f002u, 0, 0},   /* mov w2, #0x780  */
        {0xbc88cc, 0x5280f008u, 0, 0},   /* mov w8, #0x780  */
        {0xbc88d4, 0x52808709u, 1, 0},   /* mov w9, #0x438  */
        {0xbc88e4, 0x5280f008u, 0, 0},   /* mov w8, #0x780  */
        {0xbc88ec, 0x52808708u, 1, 0},   /* mov w8, #0x438  */
        {0xbde8c0, 0x52808715u, 1, 0},   /* mov w21, #0x438 */
        {0xbde8c8, 0x5280f001u, 0, 0},   /* mov w1, #0x780  */
        {0xbde95c, 0x5280f001u, 0, 0},   /* mov w1, #0x780  */
        {0xbdeb3c, 0x5280f001u, 0, 0},   /* mov w1, #0x780  */
        {0xbdeb40, 0x52808702u, 1, 0},   /* mov w2, #0x438  */
    };
    const size_t n = sizeof sites / sizeof sites[0];
    for (size_t i = 0; i < n; i++) {
        if (sites[i].offset + 4 > m->text_end) runtime_fail("DAVE_NATIVE_RES site outside main text");
        uint32_t word; memcpy(&word, m->base + sites[i].offset, 4);
        if (word != sites[i].original) {
            fprintf(stderr, "[dave] DAVE_NATIVE_RES main+%#llx: found %08x, expected %08x\n",
                    (unsigned long long)sites[i].offset, word, sites[i].original);
            runtime_fail("DAVE_NATIVE_RES: main does not match v1.0.0.209");
        }
    }
    for (size_t i = 0; i < n; i++) {
        uint32_t val = sites[i].is_h ? h : w;
        uint32_t repl = sites[i].is_cmp
            ? ((sites[i].original & ~(0xfffu << 10)) | (val << 10))
            : ((sites[i].original & ~(0xffffu << 5)) | (val << 5));
        memcpy(m->base + sites[i].offset, &repl, 4);
    }
    fprintf(stderr, "[dave] DAVE_NATIVE_RES=%ux%u: patched %zu verified instructions (1920x1080 -> %ux%u)\n", w, h, n, w, h);
}

/* Fix frame-rate-dependent movement speed in SushiBarPlayerHanlder (v1.0.0.209):
   Both walk (0x3db0500) and move/dash (0x3db08e0) compute the target position for FixedUpdate
   (50 Hz) using Time.deltaTime (0x27a7180) instead of Time.fixedDeltaTime (0x27a7340), causing
   Dave's speed in the sushi bar to scale inversely with FPS above 50 Hz (half speed at 120 FPS).
   Switching those four calls to Time.get_fixedDeltaTime keeps speed identical at 60 and 120 FPS.
   Set DAVE_SUSHIBAR_SPEED_FIX=0 to disable. */
static void patch_dave_sushibar_speed(Module *m) {
    const char *e = getenv("DAVE_SUSHIBAR_SPEED_FIX");
    if (e && !strcmp(e, "0")) return;
    static const GamePatch sites[] = {
        {0x3db05c0, 0x97a7daf0u, 0x97a7db60u, "bl Time.get_deltaTime -> bl Time.get_fixedDeltaTime"},
        {0x3db0600, 0x97a7dae0u, 0x97a7db50u, "bl Time.get_deltaTime -> bl Time.get_fixedDeltaTime"},
        {0x3db09a0, 0x97a7d9f8u, 0x97a7da68u, "bl Time.get_deltaTime -> bl Time.get_fixedDeltaTime"},
        {0x3db09e0, 0x97a7d9e8u, 0x97a7da58u, "bl Time.get_deltaTime -> bl Time.get_fixedDeltaTime"},
    };
    const size_t n = sizeof sites / sizeof sites[0];
    for (size_t i = 0; i < n; i++) {
        if (sites[i].offset + 4 > m->text_end) runtime_fail("DAVE_SUSHIBAR_SPEED_FIX site outside main text");
        uint32_t word; memcpy(&word, m->base + sites[i].offset, 4);
        if (word != sites[i].original) {
            fprintf(stderr, "[dave] sushibar speed fix main+%#llx: found %08x, expected %08x\n",
                    (unsigned long long)sites[i].offset, word, sites[i].original);
            runtime_fail("DAVE_SUSHIBAR_SPEED_FIX: main does not match v1.0.0.209");
        }
    }
    for (size_t i = 0; i < n; i++) memcpy(m->base + sites[i].offset, &sites[i].replacement, 4);
    fprintf(stderr, "[dave] sushi bar movement fix: patched %zu verified instructions (Time.deltaTime -> Time.fixedDeltaTime)\n", n);
}

#endif
void runtime_game_patches(Module *m) {
#ifdef GAME_ORI
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
    patch_pchtxt(m);
    patch_dave_native_res(m);
    patch_dave_sushibar_speed(m);
#else
    patch_pchtxt(m);   /* no patch of this port's own: Ori runs as shipped */
#endif
    return;
#endif
    runtime_survey_init(m);
    const size_t n = sizeof fps60_sites / sizeof fps60_sites[0];
    if (strcmp(m->name, "main")) runtime_fail("game patches expect the main module");
    if (CODE_PATCHED_AT_BUILD) {
        /* Embedded variant: the code was patched at build time (ios/tools/build_app.sh exports with the real-time frame
           step and the 60 FPS patch), so the phone is not held at the shipping 30 fps; here we only verify the words. */
        patch_realtime(m);
        patch_render_res(m);
        for (size_t i = 0; i < n; i++) {
            uint32_t word;
            memcpy(&word, m->base + fps60_sites[i].offset, sizeof word);
            if (word != fps60_sites[i].replacement) {
                fprintf(stderr, "[totk] 60 FPS patch main+%#llx: found %08x, expected the patched %08x (%s)\n",
                        (unsigned long long)fps60_sites[i].offset, word, fps60_sites[i].replacement, fps60_sites[i].what);
                runtime_fail("60 FPS patch: embedded main was not exported with TOTK_FPS60 on");
            }
        }
        fprintf(stderr, "[totk] embedded main: real-time frame step and 60 FPS patch (%zu instructions) applied at build time\n", n);
        return;
    }
    patch_pchtxt(m);   /* first: the runtime's own patches check the original words they replace */
    if (realtime_enabled()) patch_realtime(m);
    else fprintf(stderr,"[totk] real-time frame step off (TOTK_REALTIME=0)\n");
    patch_render_res(m);
    patch_output_res(m);
    patch_trap(m);
#if defined(TOTK_GAME_V121)
    { static const uint64_t sites[] = {0xcb4b10, 0x12521cc, 0x19b36f0, 0x1ecdf68};   /* camera x2, viewport x2 (aspect_patch.h) */
      aspect_install(m, "1.2.1", sites, 4, (m->text_end + 15) & ~15ULL, (m->file_size - m->pre + 0x3fff) & ~0x3fffULL); }
#else
    if (aspect_requested()) runtime_fail("TOTK_ASPECT: only 1.2.1 and 1.4.3 so far");
#endif
    if (!fps60_enabled()) {
        fprintf(stderr, "[totk] 60 FPS patch off (TOTK_FPS60=0): shipping present interval range 2..3\n");
        return;
    }
    for (size_t i = 0; i < n; i++) check_site(m, &fps60_sites[i]);   /* verify all before writing any */
    for (size_t i = 0; i < n; i++) memcpy(m->base + fps60_sites[i].offset, &fps60_sites[i].replacement, 4);
    fprintf(stderr, "[totk] %s 60 FPS patch: %zu instructions (interval range 1..3)\n", TOTK_GAME_VERSION, n);
}
#elif defined(GAME_TOMODACHI)
/* No Zelda instruction patches or automated save/menu actions apply to Tomodachi. */
#include "runtime.h"
#include <stdatomic.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
_Atomic int runtime_survey_pending;
void runtime_game_patches(Module *m) {
 /* Only physical pool backing needs Darwin's 16 KiB page alignment.
    Keep ordinary graphics allocations at their original alignment: increasing
    those wastes the title's small child heaps. Branch through verified text
    padding, preserving the original allocator, size and ownership. x9 is a
    caller-saved scratch register unused before the allocator call. */
 uint32_t original,replacement;
 const char *pool_alignment=getenv("TOMODACHI_POOL_ALIGNMENT_PATCH");
 if(!pool_alignment || strcmp(pool_alignment,"0")){
  const uint32_t site=0x32a5b0;
  const uint64_t cave=m->text_end;
  uint32_t stub[]={0x2a0103e2, /* mov w2,w1 */
                   0xb94000a9, /* ldr w9,[x5] -- pool flags */
                   0x36400049, /* tbz w9,#8,done -- PHYSICAL */
                   0x531e7422, /* lsl w2,w1,#2 */
                   0};
  memcpy(&original,m->base+site,4);
  if(original!=0x2a0103e2 || (cave&3) || cave>m->ro_off ||
     m->ro_off-cave<sizeof(stub) || cave-site>=0x8000000)
   runtime_fail("Physical pool alignment patch differs from pinned 1.0.0");
  for(unsigned i=0;i<sizeof(stub);i++)
   if(m->base[cave+i])runtime_fail("Physical pool alignment text padding is occupied");
  stub[4]=0x14000000|((uint32_t)(((int64_t)site+4-(int64_t)cave-16)/4)&0x03ffffff);
  memcpy(m->base+cave,stub,sizeof(stub));
  replacement=0x14000000|((uint32_t)((cave-site)/4)&0x03ffffff);
  memcpy(m->base+site,&replacement,4);
  fprintf(stderr,"[tomodachi] Physical NVN pool backing aligned for 16 KiB host pages\n");
 }
 /* Native startup exhausts the 128 KiB MiiBodyBaseModel allocation while
    building model resources (main+0x328f60). Give those owned child heaps
    256 KiB through the game's own heap constructor and allocator. */
 const char *disable=getenv("TOMODACHI_MII_HEAP_PATCH");
 if(disable&&!strcmp(disable,"0"))return;
 memcpy(&original,m->base+0x580434,4);
 if(original!=0x321b2fe0)runtime_fail("Mii model heap instruction differs from pinned 1.0.0");
 replacement=0x321b33e0;memcpy(m->base+0x580434,&replacement,4);
 fprintf(stderr,"[tomodachi] Mii model child heaps: 128 KiB -> 256 KiB\n");
 /* The copied island reaches ClothModel's 32 KiB pools and exhausts one on
    a 3616-byte model-resource allocation. Expand only the two 32 KiB classes
    at their size arguments; preserve the game's allocation and ownership. */
 const uint32_t cloth_offsets[]={0x57b9fc,0x57ba70};
 for(unsigned i=0;i<2;i++){
  memcpy(&original,m->base+cloth_offsets[i],4);
  if(original!=0x52900003)runtime_fail("Cloth model heap instruction differs from pinned 1.0.0");
  replacement=0x52a00023;memcpy(m->base+cloth_offsets[i],&replacement,4);
 }
 fprintf(stderr,"[tomodachi] Cloth model 32 KiB child heaps -> 64 KiB\n");
}
void runtime_frame_step_pin(double ms) { (void)ms; }
void runtime_frame_step_update(uint64_t ns) { (void)ns; }
int runtime_output_res(unsigned *w,unsigned *h) { (void)w;(void)h;return 0; }
uint64_t runtime_output_res_extra_bytes(void) { return 0; }
int runtime_output_res_toggle(void) { return 0; }
int runtime_output_mode_cycle(void) { return 0; }
void runtime_survey_init(Module *m) { (void)m; }
int runtime_survey_command(const char *line) { (void)line;return 0; }
void runtime_survey_tick(uint64_t frame) { (void)frame; }
void runtime_survey_cancel_user(void) {}
void runtime_autoload_save_file_opened(const char *path) { (void)path; }
void runtime_autoload_user_input(void) {}
#elif defined(GAME_UNICORN)
#include "runtime.h"

/* 复制的图形层仍调用这些接口；本游戏没有对应的帧率、分辨率或宽屏补丁。 */
void runtime_frame_step_pin(double ms) { (void)ms; }
void runtime_frame_step_update(uint64_t now_ns) { (void)now_ns; }
int runtime_output_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
uint64_t runtime_output_res_extra_bytes(void) { return 0; }
uint64_t runtime_output_size_current(void) { return (uint64_t)1080 << 32 | 1920; }
int runtime_output_res_toggle(void) { return 0; }
int runtime_output_mode_cycle(void) { return 0; }
int runtime_aspect_toggle(void) { return 0; }
float runtime_aspect_now(void) { return 0; }
#else
#if defined(GAME_AOCX)
/* Red Dead Redemption 1.0.4: game-code patches and the picture keys' game side (games/mk8dx's, with no patch).

   The bring-up runs the game as shipped: no patch is applied to main until one is verified (each site checked against the
   original instruction word first, as CONTRIBUTING.md asks, and recorded in CHANGELOG.md). Odyssey's render size (key 3)
   and camera aspect ratio (key 4) patches are that game's own addresses, so they are not carried over: key 3 is MetalFX on /
   off for the output, key 4 is unavailable, the docked picture is the game's own 1920x1080. */
#include "game_patches.h"
#include "game_version.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void runtime_game_patches(Module *main_module) {
    (void)main_module;
    fprintf(stderr, "[" GAME_LOG "] game patches: none (%s %s)\n", GAME_NAME, TOTK_GAME_VERSION);
}

void runtime_frame_step_pin(double ms) { (void)ms; }
void runtime_frame_step_update(uint64_t now_ns) { (void)now_ns; }
int runtime_output_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
uint64_t runtime_output_res_extra_bytes(void) { return 0; }
uint64_t runtime_output_size_current(void) { return (uint64_t)1080 << 32 | 1920; }
int runtime_output_res_toggle(void) { return 0; }
uint64_t runtime_render_pool_extra(void) { return 0; }
const char *runtime_picture_name(void) { return NULL; }
/* The scene is the game's own docked 1920x1080; the panel offers no other size. */
int runtime_scene_resolution_max(unsigned *w, unsigned *h) { *w = 1920; *h = 1080; return 1; }
int runtime_scene_resolution(unsigned *w, unsigned *h) { return runtime_scene_resolution_max(w, h); }
int runtime_scene_resolution_set(unsigned w, unsigned h) {
    if (w == 1920 && h == 1080) return 1;
    fprintf(stderr, "[" GAME_LOG "] settings: scene resolution %ux%u refused (the game's own 1920x1080 only)\n", w, h);
    return 0;
}
/* Key 3 (runtime/input.c): MetalFX upscaling of the picture to the window, on / off. */
int runtime_output_mode_cycle(void) {
    extern int mfxup_enabled(void);
    extern void dm_gfx_set_flag(const char *name, int value);
    int next = !mfxup_enabled();
    dm_gfx_set_flag("mfx_output", next);
    dm_gfx_set_flag("mfx_upscale", next);
    fprintf(stderr, "[" GAME_LOG "] key 3: %s\n", next ? "MetalFX upscales the picture to the window" : "MetalFX off");
    return 1;
}

/* Key 4 (aspect ratio): not available until the game's camera projections are found and verified. */
float runtime_aspect_ratio(void) { return 0; }
float runtime_aspect_start(void) { return 0; }
int runtime_aspect_set_ratio(float ratio) { (void)ratio; return 0; }
float runtime_aspect_now(void) { return 0; }
int runtime_aspect_step(void) { return -1; }
void runtime_aspect_view(double w, double h) { (void)w; (void)h; }
int runtime_aspect_toggle(void) { return 0; }
#else
#if defined(GAME_OT0)
#include "game_patches.h"
#include "game_version.h"
#include <libkern/OSCacheControl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Bayonetta 3: the player's 1.2.0 exefs patches (60 fps, 900p, LOD, film grain), applied to main after relocation and
   before its text is sealed. scripts/prepare_patches.py turns each .pchtxt into patches/<version>/<slug>.tsv ("offset new orig",
   hex), already checked against the original image and the rewrite; here every site is checked again against the loaded
   bytes, and a mismatch stops the start (a wrong version or a rewritten word must never be patched).
   OT0_PATCHES=<slug>,<slug>,... picks them (the launcher sets it from the settings; unset or empty: none). */
static int hexbytes(const char *s, uint8_t *out, size_t cap, size_t *n) {
    size_t k = 0;
    for (; s[0] && s[1] && s[0] != '\t' && s[0] != '\n'; s += 2) {
        unsigned v; if (k == cap || sscanf(s, "%2x", &v) != 1) return 0;
        out[k++] = (uint8_t)v;
    }
    *n = k; return k > 0;
}
static void apply_file(Module *m, const char *slug) {
    char path[512]; snprintf(path, sizeof path, "patches/" TOTK_GAME_DIR "/%s.tsv", slug);
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "[ot0] patch %s: %s missing (scripts/prepare_patches.py)\n", slug, path); runtime_fail("game patch table missing"); }
    char line[4096]; unsigned applied = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        uint64_t off = strtoull(line, NULL, 0); char *a = strchr(line, '\t'), *b = a ? strchr(a + 1, '\t') : NULL;
        uint8_t now[1024], was[1024]; size_t nn, nw;
        if (!a || !b || !hexbytes(a + 1, now, sizeof now, &nn) || !hexbytes(b + 1, was, sizeof was, &nw) || nn != nw)
            runtime_fail("malformed game patch table");
        if (off + nn > m->text_end && off < m->ro_off) runtime_fail("game patch in the rewrite area");
        if (off + nn > m->file_size) runtime_fail("game patch beyond main");
        if (memcmp(m->base + off, was, nw)) { fprintf(stderr, "[ot0] patch %s at main+%#llx: original bytes differ\n", slug, (unsigned long long)off); runtime_fail("game patch does not match this game version"); }
        memcpy(m->base + off, now, nn); sys_icache_invalidate(m->base + off, nn); applied++;
    }
    fclose(f);
    fprintf(stderr, "[ot0] game patch %s: %u sites\n", slug, applied);
}
static void max_fps_patch(Module *m) {
    const char *e = getenv("OT0_MAX_FPS");
    int fps = e && *e ? atoi(e) : 30;
    if (fps < 30 || fps > 240) runtime_fail("OT0_MAX_FPS must be 30 to 240");
    if (fps == 30) { fprintf(stderr, "[ot0] frame rate cap: the game's own (30)\n"); return; }
    const uint64_t off = GAME_MAX_TICK_RATE;
    const uint32_t was[3] = {0xa9bf7bfd, 0x910003fd, 0x941b35ae};
    union { float f; uint32_t u; } v = {.f = (float)fps};
    const uint32_t now[3] = {0x52a00008 | (v.u >> 16) << 5, 0x1e270100, 0xd65f03c0};
    if (memcmp(m->base + off, was, sizeof was)) runtime_fail("frame rate patch does not match this game version");
    memcpy(m->base + off, now, sizeof now); sys_icache_invalidate(m->base + off, sizeof now);
    fprintf(stderr, "[ot0] frame rate cap: %d (UGameEngine::GetMaxTickRate at main+%#llx)\n", fps, (unsigned long long)off);
}
void runtime_game_patches(Module *main_module) {
    max_fps_patch(main_module);
    const char *list = getenv("OT0_PATCHES");
    if (!list || !*list) { fprintf(stderr, "[ot0] game patches: none (OT0_PATCHES)\n"); return; }
    char buf[1024]; snprintf(buf, sizeof buf, "%s", list);
    for (char *save = NULL, *s = strtok_r(buf, ",", &save); s; s = strtok_r(NULL, ",", &save)) {
        for (const char *c = s; *c; c++) if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '-')) runtime_fail("OT0_PATCHES: bad patch name");
        apply_file(main_module, s);
    }
}

/* The TotK host hooks the shared graphics layer and the input keys call keep their names and answer "off". */
void runtime_frame_step_pin(double ms) { (void)ms; }
void runtime_frame_step_update(uint64_t now_ns) { (void)now_ns; }
int runtime_output_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
uint64_t runtime_output_res_extra_bytes(void) { return 0; }
uint64_t runtime_output_size_current(void) { return (uint64_t)1080 << 32 | 1920; }
int runtime_output_res_toggle(void) { return 0; }
int runtime_output_mode_cycle(void) { return 0; }
int runtime_aspect_toggle(void) { return 0; }
float runtime_aspect_now(void) { return 0; }
#elif defined(GAME_XC3)
#include "game_patches.h"
#include "game_version.h"
#include <libkern/OSCacheControl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The player's exefs patches for this game version, applied to main after relocation and before its text is sealed. scripts/prepare_patches.py turns each .pchtxt into patches/<version>/<slug>.tsv ("offset new orig",
   hex), already checked against the original image and the rewrite; here every site is checked again against the loaded
   bytes, and a mismatch stops the start (a wrong version or a rewritten word must never be patched).
   XC3_PATCHES=<slug>,<slug>,... picks them (the launcher sets it from the settings; unset or empty: none). */
static int hexbytes(const char *s, uint8_t *out, size_t cap, size_t *n) {
    size_t k = 0;
    for (; s[0] && s[1] && s[0] != '\t' && s[0] != '\n'; s += 2) {
        unsigned v; if (k == cap || sscanf(s, "%2x", &v) != 1) return 0;
        out[k++] = (uint8_t)v;
    }
    *n = k; return k > 0;
}
static void apply_file(Module *m, const char *slug) {
    char path[512]; snprintf(path, sizeof path, "patches/" TOTK_GAME_DIR "/%s.tsv", slug);
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "[xc3] patch %s: %s missing (scripts/prepare_patches.py)\n", slug, path); runtime_fail("game patch table missing"); }
    char line[4096]; unsigned applied = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        uint64_t off = strtoull(line, NULL, 0); char *a = strchr(line, '\t'), *b = a ? strchr(a + 1, '\t') : NULL;
        uint8_t now[1024], was[1024]; size_t nn, nw;
        if (!a || !b || !hexbytes(a + 1, now, sizeof now, &nn) || !hexbytes(b + 1, was, sizeof was, &nw) || nn != nw)
            runtime_fail("malformed game patch table");
        if (off + nn > m->text_end && off < m->ro_off) runtime_fail("game patch in the rewrite area");
        if (off + nn > m->file_size) runtime_fail("game patch beyond main");
        if (memcmp(m->base + off, was, nw)) { fprintf(stderr, "[xc3] patch %s at main+%#llx: original bytes differ\n", slug, (unsigned long long)off); runtime_fail("game patch does not match this game version"); }
        memcpy(m->base + off, now, nn); sys_icache_invalidate(m->base + off, nn); applied++;
    }
    fclose(f);
    fprintf(stderr, "[xc3] game patch %s: %u sites\n", slug, applied);
}
/* Render scale (stage 13; 2.2.1 only, sites in game_version.h): "original" keeps the game's scene at half the output
   size (960x544 of 1920x1080), "full" draws it at the output size, "2k" at 1.328 times it (2552x1440; the game scales it
   down to its 1920x1080 output). XC3_RENDER_SCALE=original|full|2k decides first, then render-scale.txt next to
   controls.txt (the settings panel writes it); the default is original. Read once at start, since the game sets its
   scale only when its renderer starts. Above 1.33 the GPU fails (2.0, 3840x2160: Metal stops taking the game's work). */
static const struct { const char *word; uint16_t upper; } render_scales[] = {{"original", 0}, {"full", 0x3f80}, {"2k", 0x3faa}};
static int render_scale_choice = -1;   /* -1 not read yet, else an index of render_scales */
int runtime_render_scale_offered(void) {
#ifdef XC3_RENDER_SCALE_SITES
    return 1;
#else
    return 0;
#endif
}
int runtime_render_scale_saved(void) {
    char word[32] = {0}; const char *e = getenv("XC3_RENDER_SCALE");
    if (e && *e) snprintf(word, sizeof word, "%s", e);
    else if (!runtime_setting_word("render-scale.txt", word, sizeof word)) return 0;
    word[strcspn(word, " \t\r\n")] = 0;
    for (int i = 0; i < (int)(sizeof render_scales / sizeof *render_scales); i++) if (!strcmp(word, render_scales[i].word)) return i;
    fprintf(stderr, "[xc3] render scale '%s' not known; original kept\n", word);
    return 0;
}
void runtime_render_scale_save(int choice) {
    if (choice >= 0 && choice < (int)(sizeof render_scales / sizeof *render_scales))
        runtime_setting_save("render-scale.txt", render_scales[choice].word, "render resolution");
}
int runtime_render_scale(void) { return render_scale_choice > 0 ? render_scale_choice : 0; }
static void render_scale_apply(Module *m) {
    render_scale_choice = runtime_render_scale_offered() ? runtime_render_scale_saved() : 0;
    if (!render_scale_choice) { fprintf(stderr, "[xc3] render scale: original\n"); return; }
#ifndef XC3_RENDER_SCALE_SITES
    (void)m;
#else
    static const struct { uint64_t off; uint32_t was, upper; } sites[] = XC3_RENDER_SCALE_SITES;
    for (unsigned i = 0; i < sizeof sites / sizeof *sites; i++) {
        uint32_t w; memcpy(&w, m->base + sites[i].off, 4);
        if (sites[i].off + 4 > m->text_end || w != sites[i].was) {
            fprintf(stderr, "[xc3] render scale at main+%#llx: %08x, not %08x\n", (unsigned long long)sites[i].off, w, sites[i].was);
            runtime_fail("render scale patch does not match this game version");
        }
    }
    for (unsigned i = 0; i < sizeof sites / sizeof *sites; i++) {
        uint32_t imm = sites[i].upper ? render_scales[render_scale_choice].upper : 0;
        uint32_t now = (sites[i].was & ~(0xffffu << 5)) | imm << 5;   /* mov/movk: imm16 in bits 5-20 */
        memcpy(m->base + sites[i].off, &now, 4); sys_icache_invalidate(m->base + sites[i].off, 4);
    }
    fprintf(stderr, "[xc3] render scale: %s (%u sites)\n", render_scales[render_scale_choice].word, (unsigned)(sizeof sites / sizeof *sites));
#endif
}

/* Frame wait (stage 14; 2.2.1, site in game_version.h): the game's frame limiter spins on the clock for the rest of each frame
   (one core busy, about 76,000 clock reads a second). The clock gate (loader.c runtime_dispatch) sleeps 0.2 ms before answering
   a read made from that loop, so the wait ends at most that much later and the core is free meanwhile. XC3_FRAME_WAIT=0 spins
   as the game does. */
uintptr_t runtime_frame_wait_ret;
static void frame_wait_apply(Module *m) {
#ifdef XC3_FRAME_WAIT_SITE
    const char *e = getenv("XC3_FRAME_WAIT");
    if (e && !strcmp(e, "0")) { fprintf(stderr, "[xc3] frame wait: spins (XC3_FRAME_WAIT=0)\n"); return; }
    static const struct { uint64_t off; uint32_t was; } site = XC3_FRAME_WAIT_SITE;
    uint32_t w; memcpy(&w, m->base + site.off, 4);
    if (site.off + 4 > m->text_end || w != site.was) {
        fprintf(stderr, "[xc3] frame wait at main+%#llx: %08x, not %08x\n", (unsigned long long)site.off, w, site.was);
        runtime_fail("frame wait site does not match this game version");
    }
    runtime_frame_wait_ret = (uintptr_t)m->base + site.off;
    fprintf(stderr, "[xc3] frame wait: sleeps between clock reads\n");
#else
    (void)m;
#endif
}

void runtime_game_patches(Module *main_module) {
    render_scale_apply(main_module);
    frame_wait_apply(main_module);
    const char *list = getenv("XC3_PATCHES");
    if (!list || !*list) { fprintf(stderr, "[xc3] game patches: none (XC3_PATCHES)\n"); return; }
    char buf[1024]; snprintf(buf, sizeof buf, "%s", list);
    for (char *save = NULL, *s = strtok_r(buf, ",", &save); s; s = strtok_r(NULL, ",", &save)) {
        for (const char *c = s; *c; c++) if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '-')) runtime_fail("XC3_PATCHES: bad patch name");
        apply_file(main_module, s);
    }
}

/* The TotK host hooks the shared graphics layer and the input keys call keep their names and answer "off". */
void runtime_frame_step_pin(double ms) { (void)ms; }
void runtime_frame_step_update(uint64_t now_ns) { (void)now_ns; }
int runtime_output_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
uint64_t runtime_output_res_extra_bytes(void) { return 0; }
uint64_t runtime_output_size_current(void) { return (uint64_t)1080 << 32 | 1920; }
int runtime_output_res_toggle(void) { return 0; }
int runtime_output_mode_cycle(void) { return 0; }
int runtime_aspect_toggle(void) { return 0; }
float runtime_aspect_now(void) { return 0; }
#elif defined(GAME_PSV)
#include <math.h>
#include <TargetConditionals.h>
#include "game_patches.h"
#include "game_version.h"
#include <libkern/OSCacheControl.h>
#include <signal.h>
#include <unistd.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The player's exefs patches for this game version, applied to main after relocation and before its text is sealed. scripts/prepare_patches.py turns each .pchtxt into patches/<version>/<slug>.tsv ("offset new orig",
   hex), already checked against the original image and the rewrite; here every site is checked again against the loaded
   bytes, and a mismatch stops the start (a wrong version or a rewritten word must never be patched).
   PSV_PATCHES=<slug>,<slug>,... picks them (the launcher sets it from the settings; unset or empty: none). */
static int hexbytes(const char *s, uint8_t *out, size_t cap, size_t *n) {
    size_t k = 0;
    for (; s[0] && s[1] && s[0] != '\t' && s[0] != '\n'; s += 2) {
        unsigned v; if (k == cap || sscanf(s, "%2x", &v) != 1) return 0;
        out[k++] = (uint8_t)v;
    }
    *n = k; return k > 0;
}
static void apply_file(Module *m, const char *slug) {
    char path[512]; snprintf(path, sizeof path, "patches/" PSV_GAME_DIR "/%s.tsv", slug);
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "[psv] patch %s: %s missing (scripts/prepare_patches.py)\n", slug, path); runtime_fail("game patch table missing"); }
    char line[4096]; unsigned applied = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        uint64_t off = strtoull(line, NULL, 0); char *a = strchr(line, '\t'), *b = a ? strchr(a + 1, '\t') : NULL;
        uint8_t now[1024], was[1024]; size_t nn, nw;
        if (!a || !b || !hexbytes(a + 1, now, sizeof now, &nn) || !hexbytes(b + 1, was, sizeof was, &nw) || nn != nw)
            runtime_fail("malformed game patch table");
        if (off + nn > m->text_end && off < m->ro_off) runtime_fail("game patch in the rewrite area");
        if (off + nn > m->file_size) runtime_fail("game patch beyond main");
        if (memcmp(m->base + off, was, nw)) { fprintf(stderr, "[psv] patch %s at main+%#llx: original bytes differ\n", slug, (unsigned long long)off); runtime_fail("game patch does not match this game version"); }
        memcpy(m->base + off, now, nn); sys_icache_invalidate(m->base + off, nn); applied++;
    }
    fclose(f);
    fprintf(stderr, "[psv] game patch %s: %u sites\n", slug, applied);
}
/* Frame step (2026-10-30). The frame function (main+0x2b79f60) advances the game clocks by one fixed entry of the
   frame-duration table (16.7, 33.3, 50, 66.7, 83.3 ms), 33.3 ms in the 30 fps mode, whatever the frame took: at a 60 fps
   lock animations ran twice as fast, at 90 three times. The two clock-advance functions now read a table of ours in the
   page after main (the earlier port keeps its frame step there too), filled with the measured present interval (average of the last 10).
   The game's own table stays as it is on purpose: three other sites divide the clock by it to get a time scale (battle
   animations, catching, the Pokédex). Pointing those at the measured time too made that scale always 1, so battles ran
   fast and dropped their animations. Until the first samples the copy holds the game's values. */
static _Atomic int64_t *frame_table;
static int64_t frame_table_orig[8];
static int frame_mode60;   /* the game runs its 60 fps mode (frame_mode_keep) */
static _Atomic int64_t *scale_table;   /* the time-scale readers' table (data + 0x40) */
static _Atomic int64_t *ui_scale_table;   /* the second reader's table (data + 0xa0) */
static _Atomic uint32_t pinned_step_us;
static uint64_t last_present_ns;
static double frame_samples[10];   /* 10, not the earlier port's 5: steadier at 90-120 fps, still under 0.1 s */
static unsigned frame_sample_count, frame_sample_next;
static uint32_t adrp(unsigned reg, uint64_t pc, uint64_t target) {
    int64_t pages = (int64_t)(target >> 12) - (int64_t)(pc >> 12);
    if (pages < -(1 << 20) || pages >= (1 << 20)) runtime_fail("frame step table outside ADRP range");
    uint32_t imm = (uint32_t)pages & 0x1fffff;
    return 0x90000000 | ((imm & 3) << 29) | ((imm >> 2) << 5) | reg;
}
static uint32_t branch(uint64_t from, uint64_t to);
/* PSV_TEST_NS=<ns>: the fixed step the frame step tests give (default 33333334, 1/30 s) */
static int64_t test_step_ns(void) { const char *e = getenv("PSV_TEST_NS"); return e && *e ? strtoll(e, NULL, 10) : 33333334; }
static void patch_frame_step(Module *m) {
    /* On by default again (2026-10-30): the GPU address faults first blamed on it also came without it, at one spot in the
       western grassland (5 of 5 runs) and once in 3 runs elsewhere; 3 runs at 60 fps with it, 2 clean. */
    const char *mode = getenv("PSV_FRAME_STEP");   /* "game": the game's fixed table (comparison runs) */
    if (mode && !strcmp(mode, "game")) { fprintf(stderr, "[psv] frame step: the game's own table (PSV_FRAME_STEP=game)\n"); return; }
    uint64_t data = (m->file_size - m->image_off + 0x3fff) & ~0x3fffULL;
    if (data + 0x4000 != m->size) runtime_fail("frame step: no data page after main");
    for (unsigned i = 0; i < 64; i++) if (m->base[data + i]) runtime_fail("frame step: data page after main in use");
    static const int64_t want[5] = {16666667, 33333334, 50000000, 66666667, 83333334};
    /* adrp x8, table GOT page; ldr x8, [x8, #0xbc0]  ->  adrp x8, our page; add x8, x8, #0 */
    static const struct { uint64_t off; uint32_t adrp, ldr; } sites[] = PSV_FRAME_ADVANCE_SITES;
    for (unsigned i = 0; i < sizeof sites / sizeof *sites; i++) {
        uint32_t w[2]; memcpy(w, m->base + sites[i].off, 8);
        if (w[0] != sites[i].adrp || w[1] != sites[i].ldr) runtime_fail("frame step: clock-advance instructions differ");
    }
    frame_table = (_Atomic int64_t *)(void *)(m->base + data);
    memcpy(frame_table_orig, want, sizeof want);
    for (int k = 0; k < 5; k++) atomic_store(&frame_table[k], want[k]);
    for (unsigned i = 0; i < sizeof sites / sizeof *sites; i++) {
        /* PSV_FRAME_SPLIT=<n> (test): clock-advance site n reads a table of exact 1/30 s at data + 0x180 */
        const char *sp = getenv("PSV_FRAME_SPLIT"); int split = sp && (unsigned)atoi(sp) == i;
        uint32_t w[2] = {adrp(8, (uintptr_t)m->base + sites[i].off, (uintptr_t)m->base + data), split ? 0x91060108 : 0x91000108};
        if (split) { _Atomic int64_t *t = (_Atomic int64_t *)(void *)(m->base + data + 0x180); for (int k = 0; k < 5; k++) atomic_store(&t[k], test_step_ns());
            fprintf(stderr, "[psv] frame step test: clock-advance site %u (main+%#llx) gets exactly 1/30 s\n", i, (unsigned long long)sites[i].off); }
        memcpy(m->base + sites[i].off, w, 8); sys_icache_invalidate(m->base + sites[i].off, 8);
        /* PSV_FRAME_SPLIT_SLOT=<n> (test): at site 0 only time slot n (x1) reads the exact 1/30 s table at data + 0x180 */
        const char *ss_ = getenv("PSV_FRAME_SPLIT_SLOT");
        if (i == 0 && ss_) { unsigned n = (unsigned)atoi(ss_); const uint64_t c = 0x343fea0, site = sites[i].off;
            for (uint64_t k = c; k < c + 24; k++) if (m->base[k]) runtime_fail("frame split slot: text padding in use");
            _Atomic int64_t *t = (_Atomic int64_t *)(void *)(m->base + data + 0x180); for (int k = 0; k < 5; k++) atomic_store(&t[k], test_step_ns());
            /* C: adrp x8, data; add x8, x8, #0; cmp x1, #n; b.ne +8; add x8, x8, #0x180; b site + 8 */
            uint32_t st[6] = {adrp(8, (uintptr_t)m->base + c, (uintptr_t)m->base + data), 0x91000108, 0xf100003f | (n << 10), 0x54000041, 0x91060108, branch(c + 20, site + 8)};
            memcpy(m->base + c, st, sizeof st); uint32_t b2[2] = {branch(site, c), 0xd503201f}; memcpy(m->base + site, b2, 8);
            sys_icache_invalidate(m->base + c, sizeof st); sys_icache_invalidate(m->base + site, 8);
            fprintf(stderr, "[psv] frame step test: clock 0 time slot %u gets exactly 1/30 s\n", n); }
    }
    /* The time-scale readers (60 fps mode, 2026-10-31): they divide the clock by table[index] with the index the object got
       when it was made. Effects made in the 30 fps mode (index 1) ran at half speed and in steps once the 60 fps mode was on
       (the Tera shine, Psystrike). Their table at data + 0x40 holds the current mode's frame in every entry (frame_mode_keep). */
    static const struct { uint64_t adrp_off; uint32_t adrp; uint64_t ldr_off; } ss[] = PSV_FRAME_SCALE_SITES;
    for (unsigned i = 0; i < sizeof ss / sizeof *ss; i++) {
        uint32_t a, l; memcpy(&a, m->base + ss[i].adrp_off, 4); memcpy(&l, m->base + ss[i].ldr_off, 4);
        if (a != ss[i].adrp || l != 0xf945e108) runtime_fail("frame step: time-scale instructions differ");
    }
    scale_table = (_Atomic int64_t *)(void *)(m->base + data + 0x40);
    for (int k = 0; k < 5; k++) atomic_store(&scale_table[k], want[k]);
    /* The second reader (main+0xd96428, global index: the Pokédex registration, menus, battle animations) keeps 1/30 s in the
       60 fps mode (2026-11-02): its scale is then 0.5 per 60 fps frame, as the community "Dynamic FPS" mod sets it (30 / fps).
       With the mode's frame it was 1, and the Pokédex book spun twice as fast. PSV_UI_SCALE=0: the mode's frame as before. */
    const char *u = getenv("PSV_UI_SCALE");
    if (!(u && !strcmp(u, "0"))) { ui_scale_table = (_Atomic int64_t *)(void *)(m->base + data + 0xa0); for (int k = 0; k < 5; k++) atomic_store(&ui_scale_table[k], want[k]); }
    for (unsigned i = 0; i < sizeof ss / sizeof *ss; i++) {
        /* add x8, x8, #0x40, or #0xa0 for the second reader (its own table, ui_scale_table) */
        uint32_t a = adrp(8, (uintptr_t)m->base + ss[i].adrp_off, (uintptr_t)m->base + data), l = i == 1 && ui_scale_table ? 0x91028108 : 0x91010108;
        memcpy(m->base + ss[i].adrp_off, &a, 4); memcpy(m->base + ss[i].ldr_off, &l, 4);
        sys_icache_invalidate(m->base + ss[i].adrp_off, 4); sys_icache_invalidate(m->base + ss[i].ldr_off, 4);
    }
    fprintf(stderr, "[psv] frame step: clocks follow the real frame time (2 guarded sites); time scales divide by the mode's frame (3 guarded sites)\n");
    /* PSV_SLOT_READERS=<hex>,<hex>,... (test): each listed reader of a time slot's delta (ldr d|x, [x0, #8] right after the slot
       call) loads exactly 1/30 s from data + 0x180 instead, through a 3-instruction stub (adrp base, data; ldr Rt, [base, #0x180];
       b back). The base is x0 for a float load (free there) and Rt itself for an integer load. */
    const char *rl = getenv("PSV_SLOT_READERS");
    if (rl && *rl) { char buf[512]; snprintf(buf, sizeof buf, "%s", rl); unsigned k = 0;
        _Atomic int64_t *t = (_Atomic int64_t *)(void *)(m->base + data + 0x180); for (int j = 0; j < 5; j++) atomic_store(&t[j], test_step_ns());
        for (char *sv = NULL, *tok = strtok_r(buf, ",", &sv); tok && k < 16; tok = strtok_r(NULL, ",", &sv), k++) {
            uint64_t site = strtoull(tok, NULL, 16), c = 0x343fec0 + 16 * k; uint32_t w; memcpy(&w, m->base + site, 4);
            int fp = (w & 0xffc00000) == 0xfd400000, gp = (w & 0xffc00000) == 0xf9400000;
            if ((!fp && !gp) || ((w >> 5) & 31) != 0 || ((w >> 10) & 0xfff) != 1) runtime_fail("slot readers: not ldr Rt, [x0, #8]");
            for (uint64_t q = c; q < c + 12; q++) if (m->base[q]) runtime_fail("slot readers: text padding in use");
            unsigned rt = w & 31, base = fp ? 0 : rt;
            uint32_t st[3] = {adrp(base, (uintptr_t)m->base + c, (uintptr_t)m->base + data), (w & 0xffc00000) | (0x30u << 10) | (base << 5) | rt, branch(c + 8, site + 4)};
            memcpy(m->base + c, st, sizeof st); uint32_t b = branch(site, c); memcpy(m->base + site, &b, 4);
            sys_icache_invalidate(m->base + c, sizeof st); sys_icache_invalidate(m->base + site, 4);
            fprintf(stderr, "[psv] slot reader test: main+%#llx reads exactly 1/30 s\n", (unsigned long long)site); } }
}
/* The fixed-step clock (2026-11-02, after the community "Dynamic FPS" 4.0.0 mod by Fl4sh9174, which fixes the indoor stutter the
   same way). At main+0xb92784 a system reads clock 2's frame delta and advances in whole 1/30 s steps: in the 60 fps mode it
   stepped every second frame, and the room camera, which follows it, moved every second frame (jerky walking indoors). In the
   60 fps mode it now gets 1/30 s every frame. As in the mod, the game's own delta stays in state 2 of the manager whose state
   setter is main+0x29364c8 (0 indoors, outdoors and in battles). Two stubs in the free end of the text page:
     main+0x2936584  csel w8, w20, wzr, lo   -> b A;  A: csel; adrp x9, data; str w8, [x9, #0x88]; b back      (state copy)
     main+0xb92784   ldr x1, [x8, #8]        -> b B;  B: adrp x1, data; ldr w1, [x1, #0x88]; cmp w1, #2; b.eq own;
                     adrp x1, data; ldr x1, [x1, #0x80]; cbnz x1, back; own: ldr x1, [x8, #8]; back: b site + 4
   data + 0x80 holds 1/30 s in the 60 fps mode and 0 (the game's delta) otherwise. PSV_FIXED_STEP=0 leaves both sites alone.
   The site is in a Lua binding (main+0xb926f0), and the scripts step in whole 1/30 s of this delta: with it they step every
   60 fps frame, so scripted fixed-step motion runs twice as fast (the ride jump, patch_jump). The exact fix is a 1/60 s script step. */
static _Atomic int64_t *fixed_step;
static uint32_t branch(uint64_t from, uint64_t to) { return 0x14000000 | (uint32_t)(((int64_t)(to - from) >> 2) & 0x3ffffff); }
static void patch_fixed_step(Module *m) {
    const char *e = getenv("PSV_FIXED_STEP"); if (e && !strcmp(e, "0")) return;
    const uint64_t use = 0xb92784, set = 0x2936584, a = 0x343ffb0, b = 0x343ffc0;
    uint64_t data = (m->file_size - m->image_off + 0x3fff) & ~0x3fffULL; uintptr_t mb = (uintptr_t)m->base;
    uint32_t w1, w2; memcpy(&w1, m->base + use, 4); memcpy(&w2, m->base + set, 4);
    if (w1 != 0xf9400501 || w2 != 0x1a9f3288 || m->text_end > a || ((m->text_end + 0x3fff) & ~0x3fffULL) < b + 32) runtime_fail("fixed step: sites or text padding differ");
    for (uint64_t k = a; k < b + 32; k++) if (m->base[k]) runtime_fail("fixed step: text padding in use");
    uint32_t sa[4] = {0x1a9f3288, adrp(9, mb + a + 4, mb + data), 0xb9008928, branch(a + 12, set + 4)};
    uint32_t sb[8] = {adrp(1, mb + b, mb + data), 0xb9408821, 0x7100083f, 0x54000080, adrp(1, mb + b + 16, mb + data), 0xf9404021, 0xb5000041, 0xf9400501};
    uint32_t back = branch(b + 32, use + 4);
    memcpy(m->base + a, sa, sizeof sa); memcpy(m->base + b, sb, sizeof sb); memcpy(m->base + b + 32, &back, 4);
    w1 = branch(use, b); w2 = branch(set, a); memcpy(m->base + use, &w1, 4); memcpy(m->base + set, &w2, 4);
    sys_icache_invalidate(m->base + a, b + 36 - a); sys_icache_invalidate(m->base + use, 4); sys_icache_invalidate(m->base + set, 4);
    fixed_step = (_Atomic int64_t *)(void *)(m->base + data + 0x80);
    fprintf(stderr, "[psv] fixed step: clock 2 steps by 1/30 s in the 60 fps mode (PSV_FIXED_STEP=0 turns it off)\n");
}
/* Jump height (2026-11-03, after the same mod). At main+0xcce37c the game stores the ride's speed, which a Lua script sets per
   script step (binding main+0x19776c0: 8.51 up at the jump, then 0.633 less per step). With the fixed step the script steps
   every 60 fps frame, and the jump was half as high and half as long. As in the mod, the stored copy's upward part (y >= 0)
   is scaled by fps / 30 * 0.978, capped at 1.95 (so 1.95 at 60 fps), and clamped to 20.5. data + 0xd0 holds the scale and data + 0xd4 the clamp: 1 and
   infinity in the 30 fps mode, the original store. A stub in the free end of the text page:
     main+0xcce37c  str q0, [x19, #0x510]  -> b C;  C: adrp x8, data; ldr s1, [x8, #0xd0]; mov v2.s[0], v0.s[1]; fmul s3, s2, s1;
                    fcmp s2, #0.0; fcsel s2, s3, s2, ge; ldr s4, [x8, #0xd4]; fmin s2, s2, s4; mov v0.s[1], v2.s[0];
                    str q0, [x19, #0x510]; b site + 4
   x8 and v1-v4 are free there: the next instructions load x8 and call through it. PSV_JUMP_SCALE=0 leaves the site alone. */
static _Atomic float *jump_scale;
static void patch_jump(Module *m) {
    const char *e = getenv("PSV_JUMP_SCALE"); if (e && !strcmp(e, "0")) return;
    const uint64_t site = 0xcce37c, c = 0x343ff80;
    uint64_t data = (m->file_size - m->image_off + 0x3fff) & ~0x3fffULL; uintptr_t mb = (uintptr_t)m->base;
    uint32_t w; memcpy(&w, m->base + site, 4);
    if (w != 0x3d814660 || m->text_end > c) runtime_fail("jump scale: site or text padding differ");
    for (uint64_t k = c; k < c + 44; k++) if (m->base[k]) runtime_fail("jump scale: text padding in use");
    uint32_t sc[11] = {adrp(8, mb + c, mb + data), 0xbd40d101, 0x6e042402, 0x1e210843, 0x1e202048, 0x1e22ac62, 0xbd40d504, 0x1e245842,
                       0x6e0c0440, 0x3d814660, branch(c + 40, site + 4)};
    jump_scale = (_Atomic float *)(void *)(m->base + data + 0xd0);
    atomic_store(&jump_scale[0], 1.0f); atomic_store(&jump_scale[1], __builtin_inff());
    memcpy(m->base + c, sc, sizeof sc); w = branch(site, c); memcpy(m->base + site, &w, 4);
    sys_icache_invalidate(m->base + c, sizeof sc); sys_icache_invalidate(m->base + site, 4);
    fprintf(stderr, "[psv] jump scale: upward speed x1.95 in the 60 fps mode (PSV_JUMP_SCALE=0 turns it off)\n");
}
/* The animation distance (2026-11-03, after the same mod, whose notes say it fixes the windmills' animation distance). At
   main+0x20a8d3c a command read from game data compares its first value with 50000 and sets a flag above it. The mod raises the
   limit to 100000: movk w8, #0x4743 -> #0x47c3. PSV_FAR_DISTANCE=0 keeps 50000. */
static void patch_far_distance(Module *m) {
    const char *e = getenv("PSV_FAR_DISTANCE"); if (e && !strcmp(e, "0")) return;
    const uint64_t site = 0x20a8d3c; uint32_t w; memcpy(&w, m->base + site, 4);
    if (w != 0x72a8e868) runtime_fail("far distance: instruction differs");
    w = 0x72a8f868; memcpy(m->base + site, &w, 4); sys_icache_invalidate(m->base + site, 4);
    fprintf(stderr, "[psv] far distance: limit 100000 instead of 50000 (PSV_FAR_DISTANCE=0 turns it off)\n");
}
/* The render resolution (2026-11-04). The engine's settings object (made at main+0x146fde4, the same object whose +0x20 is
   the frame mode byte) holds the screen size at +0x10 / +0x18, 1920 x 1080; the settings parser's defaults at main+0x146e7b4
   and the FlatBuffers reader's defaults for absent fields (main+0x1473da8, the size the running game ends up with) write the same. The render targets are that size and its halves (960x540, 480x270, 240x135). PSV_RENDER_RES=<w>x<h>
   writes another size into both defaults (experimental). */
static unsigned render_w, render_h;
int runtime_render_size(unsigned *w, unsigned *h) { if (!render_w) return 0; *w = render_w; *h = render_h; return 1; }
/* The render size: PSV_RENDER_RES=<w>x<h> first, else the settings panel's choice ("render-res <height>" in settings.txt,
   16:9, read at start: the size is fixed before the game runs). 0 = the game's own 1920x1080. */
static unsigned render_pref_h;   /* the panel's saved choice (applies at the next start) */
int runtime_render_res_fixed(void) { const char *e = getenv("PSV_RENDER_RES"); return e && *e; }
unsigned runtime_render_res_pref(void) { return render_pref_h; }
void runtime_render_res_pref_set(unsigned h) { render_pref_h = h == 1440 || h == 1800 || h == 2160 ? h : 0; }
static int render_size(unsigned *w, unsigned *h) {
    static int decided, on; static unsigned cw, ch;
    if (!decided) {
        decided = 1; const char *e = getenv("PSV_RENDER_RES");
        if (TARGET_OS_IPHONE) return 0;   /* iOS keeps the game's size: its heap cap and memory are fixed (services.c) */
        if (e && *e) {
            if (!strcmp(e, "0")) on = 0;
            else if (sscanf(e, "%ux%u", &cw, &ch) != 2 || cw < 640 || ch < 360 || cw > 7680 || ch > 4320 || (cw | ch) & 7) runtime_fail("PSV_RENDER_RES must be <width>x<height>, multiples of 8, 640x360 .. 7680x4320");
            else on = cw != 1920 || ch != 1080;
        } else {
            const char *dir = getenv("PSV_PROFILE_DIR"); char path[1024], name[32]; int v;
            snprintf(path, sizeof path, "%s/settings.txt", dir && *dir ? dir : "user-data");
            FILE *f = fopen(path, "r");
            if (f) { while (fscanf(f, "%31s %d", name, &v) == 2) if (!strcmp(name, "render-res")) runtime_render_res_pref_set((unsigned)v); fclose(f); }
            if (render_pref_h) { ch = render_pref_h; cw = ch * 16 / 9; on = 1; }
        }
    }
    if (on) { *w = cw; *h = ch; }
    return on;
}
static void patch_render_res(Module *m) {
    unsigned w, h;
    if (!render_size(&w, &h)) return;
    static const struct { uint64_t off; uint32_t orig; int is_h; char group; } sites[] = {
        {0x146fe00, 0x5280f008, 0, 'a'}, {0x146fe04, 0x52808709, 1, 'a'},   /* mov w8, #1920 / mov w9, #1080 (settings object) */
        {0x146e7b4, 0x5280f008, 0, 'a'}, {0x146e7b8, 0x52808709, 1, 'a'},   /* the parser's defaults */
        {0x1473da8, 0x5280f008, 0, 'a'}, {0x1473db0, 0x52808708, 1, 'a'},   /* the FlatBuffers reader's defaults for absent fields */
        {0x166950c, 0x5280f004, 0, 'b'}, {0x16694fc, 0x52808705, 1, 'b'},   /* nnMain's framework: a {x, y, w, h} entry (main+0xc8037c) */
        {0x1664100, 0x5280f009, 0, 'c'}, {0x16640f8, 0x5280870a, 1, 'c'},   /* nnMain's framework: a texture description */
        {0x2635370, 0x5280f00a, 0, 'd'}, {0x2635374, 0x5280870b, 1, 'd'},
        {0xbc519c, 0x5280f008, 0, 'e'}, {0xbc5194, 0x52808709, 1, 'e'},
        {0x14b0020, 0x5280f008, 0, 'f'}, {0x14b0024, 0x5280870a, 1, 'f'},
        {0x16694bc, 0x52a89e08, 2, 'g'}, {0x16694c4, 0x52a890e8, 3, 'g'},   /* mov w8, #1920.0f / #1080.0f: nnMain's framework, main+0xc80894 (x, y, w, h) */
        {0x16696a0, 0x52a89e08, 2, 'g'}, {0x16696a8, 0x52a890e8, 3, 'g'},
        /* the display manager's size per operation mode, [obj+0x430] {handheld, docked} widths and [obj+0x438] heights
           (main+0xbd7014): the window crop and, times the display's rectangle, the viewport of the main passes
           (main+0xdfa800 -> parameters read by main+0xb6d220). Docked follows the render size, handheld two thirds of it. */
        {0xbd7018, 0xf2c0f008, 0, 'h'}, {0xbd7024, 0xf2c08708, 1, 'h'},   /* movk x8, #1920 / #1080, lsl #32 (docked) */
        {0xbd7014, 0xd280a008, 4, 'h'}, {0xbd7020, 0xd2805a08, 5, 'h'},   /* mov x8, #1280 / #720 (handheld) */
        /* fixed half-size (960x540) targets of seven renderers: half the render size */
        {0xe939c4, 0x5280780a, 8, 'i'}, {0xe939c8, 0x5280438b, 9, 'i'},
        {0x116f498, 0x5280780a, 8, 'i'}, {0x116f49c, 0x5280438b, 9, 'i'},
        {0x135d1e8, 0x52807808, 8, 'i'}, {0x135d1f0, 0x52804388, 9, 'i'},
        {0x1664240, 0x52807808, 8, 'i'}, {0x1664248, 0x52804389, 9, 'i'},
        {0x17d9e64, 0x52807808, 8, 'i'}, {0x17d9e68, 0x5280438a, 9, 'i'},
        {0x2635c90, 0x5280780a, 8, 'i'}, {0x2635c94, 0x5280438b, 9, 'i'},
        {0x2636298, 0x5280780a, 8, 'i'}, {0x263629c, 0x5280438b, 9, 'i'},
    };
    const char *groups = getenv("PSV_RENDER_SITES"); if (!groups || !*groups) groups = "abcdefghi";   /* diagnostic: which site groups */
    for (unsigned i = 0; i < sizeof sites / sizeof *sites; i++) { uint32_t have; memcpy(&have, m->base + sites[i].off, 4); if (have != sites[i].orig) runtime_fail("render resolution: instruction differs"); }
    for (unsigned i = 0; i < sizeof sites / sizeof *sites; i++) {
        if (!strchr(groups, sites[i].group)) continue;
        uint32_t v = sites[i].is_h & 1 ? h : w, word;
        if (sites[i].is_h & 4) v = v * 2 / 3 & ~7u;   /* handheld: two thirds, as 1280x720 is of 1920x1080 */
        if (sites[i].is_h & 8) v /= 2;   /* a half-size target */
        if (sites[i].is_h & 2) {   /* a float's upper half (movz w, #imm, lsl #16): exact only when its lower half is zero */
            float f = (float)v; uint32_t bits; memcpy(&bits, &f, 4);
            if (bits & 0xffff) runtime_fail("PSV_RENDER_RES: this size is not exact as a 16-bit float immediate");
            word = (sites[i].orig & 0xffe0001fu) | (bits >> 16) << 5;
        } else word = (sites[i].orig & 0xffe0001fu) | v << 5;
        memcpy(m->base + sites[i].off, &word, 4); sys_icache_invalidate(m->base + sites[i].off, 4);
    }
    render_w = w; render_h = h;
    fprintf(stderr, "[psv] render resolution: %ux%u instead of 1920x1080 (%s)\n", w, h, runtime_render_res_fixed() ? "PSV_RENDER_RES" : "settings panel");
}
/* The GPU memory pools follow the render size (2026-11-04). The settings parser (main+0x146e724) replaces three pool sizes the
   game data gives with smaller ones: [cfg+0x18] 384 -> 350 MiB (flags 0x22), [cfg+0x20] 320 -> 268 MiB (flags 0xa1,
   compressible: the render targets), [cfg+0x28] 48 -> 50 MiB. They are sized for 1080p: with bigger fixed render targets
   a 256 KiB block allocation returned null (crash at main+0xc281d0). With PSV_RENDER_RES the first two grow by the pixel
   ratio (PSV_RENDER_POOLS=<letters>: t the 350 MiB pool, r the 268 MiB pool; default both), and the application pool by
   the same bytes. */
static const struct { uint64_t off; uint32_t orig; uint32_t mib; char key; } render_pools[] = {
    {0x146e738, 0x52a2bc09, 350, 't'},   /* mov w9, #0x15e00000 */
    {0x146e770, 0x52a21809, 268, 'r'},   /* mov w9, #0x10c00000 */
};
static double render_ratio(void) {
    unsigned w, h;
    if (!render_size(&w, &h) || (double)w * h <= 1920.0 * 1080.0) return 1;
    return (double)w * h / (1920.0 * 1080.0);
}
static int render_pool_on(char key) { const char *e = getenv("PSV_RENDER_POOLS"); return !e || strchr(e, key); }
static uint32_t render_pool_mib(unsigned i) { return (uint32_t)ceil(render_pools[i].mib * render_ratio() / 2.0) * 2; }   /* whole 2 MiB */
static uint64_t render_pool_extra(void) {
    uint64_t extra = 0;
    for (unsigned i = 0; i < sizeof render_pools / sizeof *render_pools; i++) if (render_pool_on(render_pools[i].key)) extra += (uint64_t)(render_pool_mib(i) - render_pools[i].mib) << 20;
    return extra;
}
static void patch_render_pools(Module *m) {
    if (render_ratio() <= 1) return;
    for (unsigned i = 0; i < sizeof render_pools / sizeof *render_pools; i++) {
        if (!render_pool_on(render_pools[i].key)) continue;
        uint32_t have; memcpy(&have, m->base + render_pools[i].off, 4); if (have != render_pools[i].orig) runtime_fail("render pools: instruction differs");
        uint32_t mib = render_pool_mib(i), imm = mib << 4;   /* the immediate counts 64 KiB units (lsl #16) */
        if (imm > 0xffff) runtime_fail("render pools: size too large");
        uint32_t word = (have & 0xffe0001fu) | imm << 5; memcpy(m->base + render_pools[i].off, &word, 4); sys_icache_invalidate(m->base + render_pools[i].off, 4);
        fprintf(stderr, "[psv] render resolution: GPU pool %u MiB -> %u MiB\n", render_pools[i].mib, mib);
    }
}
/* Viewport probe (diagnostic, 2026-11-04; PSV_VIEWPORT_PROBE=1). main+0xb53978 gives a pass the size of its target's
   texture wrapper ([wrapper + 0x68] / + 0x70); with a bigger render size the main passes still get 1920 there. A stub in the
   free end of the text page keeps the last wrapper whose width is 1920 at data + 0x100, for a write watch ("watch"):
     main+0xb539fc  ldp x9, x10, [x8, #0x68]  -> b D;  D: ldp x9, x10, [x8, #0x68]; cmp x9, #0x780; b.ne back;
                    adrp x11, data; str x8, [x11, #0x100]; back: b site + 4      (x11 and the flags are dead there) */
static void patch_viewport_probe(Module *m) {
    if (!getenv("PSV_VIEWPORT_PROBE")) return;
    const uint64_t site = 0xb539fc, d = 0x343ff40;
    uint64_t data = (m->file_size - m->image_off + 0x3fff) & ~0x3fffULL; uintptr_t mb = (uintptr_t)m->base;
    uint32_t w; memcpy(&w, m->base + site, 4);
    if (w != 0xa946a909 || m->text_end > d) runtime_fail("viewport probe: site or text padding differ");
    for (uint64_t k = d; k < d + 24; k++) if (m->base[k]) runtime_fail("viewport probe: text padding in use");
    int any = !strcmp(getenv("PSV_VIEWPORT_PROBE"), "any");   /* =any: every pass, to see that the site runs at all */
    uint32_t sd[6] = {0xa946a909, 0xf11e013f, any ? 0xd503201f : 0x54000061, adrp(11, mb + d + 12, mb + data), 0xf9008168, branch(d + 20, site + 4)};
    memcpy(m->base + d, sd, sizeof sd); w = branch(site, d); memcpy(m->base + site, &w, 4);
    sys_icache_invalidate(m->base + d, sizeof sd); sys_icache_invalidate(m->base + site, 4);
    /* the depth-target branch: main+0xb53ab8 ldp x8, x9, [x21, #0x68] -> b E; E: ldp; cmp x8, #0x780; b.ne back;
       adrp x10, data; str x21, [x10, #0x108]; back: b site + 4      (x10 and the flags are dead there) */
    const uint64_t site2 = 0xb53ab8, e2 = 0x343ff60; memcpy(&w, m->base + site2, 4);
    if (w != 0xa946a6a8) runtime_fail("viewport probe: depth site differs");
    for (uint64_t k = e2; k < e2 + 24; k++) if (m->base[k]) runtime_fail("viewport probe: text padding in use");
    uint32_t se[6] = {0xa946a6a8, 0xf11e011f, any ? 0xd503201f : 0x54000061, adrp(10, mb + e2 + 12, mb + data), 0xf9008555, branch(e2 + 20, site2 + 4)};
    memcpy(m->base + e2, se, sizeof se); w = branch(site2, e2); memcpy(m->base + site2, &w, 4);
    sys_icache_invalidate(m->base + e2, sizeof se); sys_icache_invalidate(m->base + site2, 4);
    fprintf(stderr, "[psv] viewport probe: last 1920-wide texture wrapper at %p (data + 0x100)\n", (void *)(m->base + data + 0x100));
}
/* Draw distance (2026-11-04). The scene's trinity_ModelLodSetting tables (world/scene/parts/field/world_resident/
   common_resident_*.trscn) give per model category three distances: two LOD switches and the distance at which the model
   is no longer drawn (measured in the grassland: 30/40/60, 40/80/100, 80/150/250, 100/200/300, 180/280/400, 350/500/1000).
   main+0x2095a80 copies each category's three floats out of the file; a stub at its first load scales them by data + 0xe8
   (and keeps the last raw three at data + 0x140 for the log):
     ldr x8, [x3]  -> b S;  S: adrp x9, data; ldr d0, [x3]; ldr s1, [x3, #8]; str d0, [x9, #0x140]; str s1, [x9, #0x148];
                               ldr s2, [x9, #0xe8]; fmul v0.2s, v0.2s, v2.s[0]; fmul s1, s1, s2; fmov x8, d0; fmov w9, s1;
                               b site + 8   (the original also loads w9 = [x3 + 8])
   v0-v2 are free there (the function takes no float arguments). A mod that edits the same tables (Team Seri's LOD mod) is
   scaled on top. The tables are read when the world loads, so a change applies at the next start.
   PSV_DRAW_DIST=<factor> (0.5 .. 4) decides first, else the panel's choice ("draw-dist <percent>" in settings.txt). */
static _Atomic float *draw_dist;
static unsigned draw_dist_pref = 100;   /* percent, the panel's saved choice */
int runtime_draw_dist_fixed(void) { const char *e = getenv("PSV_DRAW_DIST"); return e && *e; }
unsigned runtime_draw_dist_pref(void) { return draw_dist_pref; }
void runtime_draw_dist_pref_set(unsigned pct) { draw_dist_pref = pct == 150 || pct == 200 || pct == 300 ? pct : 100; }
static void patch_draw_dist(Module *m) {
    const uint64_t site = 0x2095aa0, c = 0x343fe00;
    uint64_t data = (m->file_size - m->image_off + 0x3fff) & ~0x3fffULL; uintptr_t mb = (uintptr_t)m->base;
    uint32_t w[2]; memcpy(w, m->base + site, 8);
    if (w[0] != 0xf9400068 || w[1] != 0xb9400869 || m->text_end > c) runtime_fail("draw distance: site or text padding differ");
    for (uint64_t k = c; k < c + 44; k++) if (m->base[k]) runtime_fail("draw distance: text padding in use");
    const char *e = getenv("PSV_DRAW_DIST"); float f;
    if (e && *e) { f = strtof(e, NULL); if (!(f >= 0.5f && f <= 4.0f)) runtime_fail("PSV_DRAW_DIST must be 0.5 .. 4"); }
    else {
        const char *dir = getenv("PSV_PROFILE_DIR"); char path[1024], name[32]; int v;
        snprintf(path, sizeof path, "%s/settings.txt", dir && *dir ? dir : "user-data");
        FILE *fp = fopen(path, "r");
        if (fp) { while (fscanf(fp, "%31s %d", name, &v) == 2) if (!strcmp(name, "draw-dist")) runtime_draw_dist_pref_set((unsigned)v); fclose(fp); }
        f = draw_dist_pref / 100.0f;
    }
    if (f == 1.0f) { fprintf(stderr, "[psv] draw distance: the game's own (PSV_DRAW_DIST or the panel)\n"); return; }
    draw_dist = (_Atomic float *)(void *)(m->base + data + 0xe8); atomic_store(draw_dist, f);
    uint32_t st[11] = {adrp(9, mb + c, mb + data), 0xfd400060, 0xbd400861, 0xfd00a120, 0xbd014921, 0xbd40e922, 0x0f829000, 0x1e220821,
                       0x9e660008, 0x1e260029, branch(c + 40, site + 8)};
    memcpy(m->base + c, st, sizeof st); uint32_t b = branch(site, c); memcpy(m->base + site, &b, 4);
    sys_icache_invalidate(m->base + c, sizeof st); sys_icache_invalidate(m->base + site, 4);
    fprintf(stderr, "[psv] draw distance: model LOD and draw distances x%.2f\n", f);
}
/* The job system's lost wake-up (2026-11-04, the hang once per 5 to 15 minutes). The job system's "done" setter at
   main+0x2d0010c stores done = 1 (strb, plain) at system + 0x20c and then reads the main thread's worker state with ldar: state 2
   (awake) means no wake-up. The main thread, back from a wake-up, stores state 0 (stlr), takes its queue lock (ldaxr) and then
   reads done before it sleeps. ARMv8 lets the plain store become visible after the later ldar, so the setter can read the old
   state 2 while the main thread reads the old done 0: the main thread sleeps for ever with done = 1 (seen in the hang: system +
   0x20c = 1, all queues empty, every worker asleep). A dmb ish between the store and the load closes it:
     main+0x2d00120  strb w9, [x8, #0x20c]  -> b C;  C: strb w9, [x8, #0x20c]; dmb ish; b site + 4
   PSV_JOB_FENCE=0 leaves the site alone. */
static void patch_job_fence(Module *m) {
    const char *e = getenv("PSV_JOB_FENCE"); if (e && !strcmp(e, "0")) return;
    const uint64_t site = 0x2d00120, c = 0x343fe80;
    uint32_t w; memcpy(&w, m->base + site, 4);
    if (w != 0x39083109 || m->text_end > c) runtime_fail("job fence: site or text padding differ");
    for (uint64_t k = c; k < c + 12; k++) if (m->base[k]) runtime_fail("job fence: text padding in use");
    uint32_t st[3] = {0x39083109, 0xd5033bbf, branch(c + 8, site + 4)};
    memcpy(m->base + c, st, sizeof st); w = branch(site, c); memcpy(m->base + site, &w, 4);
    sys_icache_invalidate(m->base + c, sizeof st); sys_icache_invalidate(m->base + site, 4);
    fprintf(stderr, "[psv] job fence: barrier after the job system's done flag (PSV_JOB_FENCE=0 turns it off)\n");
}
/* The effect step (2026-11-05, the redraw after a ball throw at 60 fps). The effect animation player at main+0xb83d1c adds
   delta / (table[index] - 1) to the effect's frame (+0x88) and evaluates the animation there. Effect animations are keyed in
   1/30 s, and the ball throw's catch camera is one with a cut in it: evaluated between two keys at the cut (every second
   60 fps frame, or a hair short of a key at 30 fps), the camera stood about 3.3 km out along the throw for one frame, and the
   world streaming rebuilt everything around it. Measured: a step of 2 frames per 60 fps frame (twice as fast) and 0, 2, 0, 2
   (normal speed) both end the redraw; a first step of 2, or an exact 1.0 per frame, do not.
   Above 30 fps every running effect now steps by data + 0x1c4 frames: whole 1/30 s steps (2 frames of the 60 fps mode's
   1/60 s) handed out as the game's time adds up (effect_step_tick). A paused effect (step 0) stays 0. A negative value keeps
   the game's own step (the 30 fps mode, where whole ticks already land on the keys). Effects move at 30 Hz in the 60 fps
   mode, at their normal speed. PSV_EFFECT_STEP=0 leaves the site alone.
     main+0xb83d8c  ldr s0, [x20, #0x88]; fadd s0, s8, s0  ->  b C; nop
     C: ldr s0, [x20, #0x88]; adrp x16, data; ldr s16, [x16, #0x1c4]; fcmp s16, #0.0; b.lt keep; fcmp s8, #0.0; b.eq keep;
        fmov s8, s16; keep: fadd s0, s8, s0; b site + 8 */
static _Atomic float *effect_step;
static void patch_effect_step(Module *m) {
    const char *e = getenv("PSV_EFFECT_STEP"); if (e && !strcmp(e, "0")) return;
    const uint64_t site = 0xb83d8c, c = 0x343fe40;
    uint64_t data = (m->file_size - m->image_off + 0x3fff) & ~0x3fffULL; uintptr_t mb = (uintptr_t)m->base;
    uint32_t w[2]; memcpy(w, m->base + site, 8);
    if (w[0] != 0xbd408a80 || w[1] != 0x1e202900 || m->text_end > c) runtime_fail("effect step: site or text padding differ");
    for (uint64_t k = c; k < c + 40; k++) if (m->base[k]) runtime_fail("effect step: text padding in use");
    effect_step = (_Atomic float *)(void *)(m->base + data + 0x1c4); atomic_store(effect_step, -1.0f);
    uint32_t st[10] = {0xbd408a80, adrp(16, mb + c + 4, mb + data), 0xbd41c610, 0x1e202208, 0x5400008b, 0x1e202108, 0x54000040,
                       0x1e204208, 0x1e202900, branch(c + 36, site + 8)};
    memcpy(m->base + c, st, sizeof st); uint32_t b[2] = {branch(site, c), 0xd503201f}; memcpy(m->base + site, b, 8);
    sys_icache_invalidate(m->base + c, sizeof st); sys_icache_invalidate(m->base + site, 8);
    fprintf(stderr, "[psv] effect step: effects step in whole 1/30 s above 30 fps (PSV_EFFECT_STEP=0 turns it off)\n");
}
/* The tick reader (2026-11-05, effects missing above 60 fps). main+0x20397a4 reads time slot 1's delta, divides it by 1/60 s
   and truncates (fcvtzs): whole 60 Hz ticks, times a speed, for an effect system (main+0xb85c44). At 90 and 120 fps a frame is
   under one tick, so it got 0 and attack and catch effects never showed. It now loads data + 0x1c8 instead: whole ticks handed
   out as the game's time adds up (tick_reader_tick), as a delta of n x 16666667 ns. At 30 and 60 fps that is the frame's own
   step. PSV_TICK_READER=0 leaves the site alone.
     main+0x20397a4  ldr x8, [x0, #8]  ->  b C;  C: adrp x8, data; ldr x8, [x8, #0x1c8]; b site + 4 */
static _Atomic int64_t *tick_reader;
static void patch_tick_reader(Module *m) {
    const char *e = getenv("PSV_TICK_READER"); if (e && !strcmp(e, "0")) return;
    const uint64_t site = 0x20397a4, c = 0x343fe68;
    uint64_t data = (m->file_size - m->image_off + 0x3fff) & ~0x3fffULL; uintptr_t mb = (uintptr_t)m->base;
    uint32_t w; memcpy(&w, m->base + site, 4);
    if (w != 0xf9400408 || m->text_end > c) runtime_fail("tick reader: site or text padding differ");
    for (uint64_t k = c; k < c + 12; k++) if (m->base[k]) runtime_fail("tick reader: text padding in use");
    tick_reader = (_Atomic int64_t *)(void *)(m->base + data + 0x1c8); atomic_store(tick_reader, 16666667);
    uint32_t st[3] = {adrp(8, mb + c, mb + data), 0xf940e508, branch(c + 8, site + 4)};
    memcpy(m->base + c, st, sizeof st); w = branch(site, c); memcpy(m->base + site, &w, 4);
    sys_icache_invalidate(m->base + c, sizeof st); sys_icache_invalidate(m->base + site, 4);
    fprintf(stderr, "[psv] tick reader: effects get whole 60 Hz ticks above 60 fps (PSV_TICK_READER=0 turns it off)\n");
}
/* frames: this game frame's step in 60 Hz ticks (may be a fraction above 60 fps) */
static void tick_reader_tick(double ticks) {
    if (!tick_reader) return;
    static double acc; acc += ticks; int n = (int)(acc + 1e-6); acc -= n; if (acc < 0) acc = 0;
    atomic_store_explicit(tick_reader, (int64_t)n * 16666667, memory_order_relaxed);
}
/* Called after each frame's clock step: frames = the effect frames this game frame adds in the 60 fps mode (its step / 1/60 s). */
static void effect_step_tick(double frames) {
    if (!effect_step) return;
    if (!frame_mode60) { atomic_store_explicit(effect_step, -1.0f, memory_order_relaxed); return; }
    static double acc; acc += frames; double out = 0;
    while (acc >= 2.0 - 1e-6) { out += 2.0; acc -= 2.0; }
    atomic_store_explicit(effect_step, (float)out, memory_order_relaxed);
}
static void draw_dist_log(void) {
    if (!draw_dist) return; static float last[3]; static int n;
    _Atomic float *raw = draw_dist + 22;   /* data + 0x140 */
    float v[3]; for (int k = 0; k < 3; k++) v[k] = atomic_load_explicit(&raw[k], memory_order_relaxed);
    if (n < 40 && memcmp(v, last, sizeof v)) { memcpy(last, v, sizeof v); n++;
        fprintf(stderr, "[psv] draw distance: a category %.0f / %.0f / %.0f -> x%.2f\n", v[0], v[1], v[2], atomic_load(draw_dist)); }
}
void runtime_game_patches(Module *main_module) {
    patch_viewport_probe(main_module);
    patch_render_res(main_module);
    patch_render_pools(main_module);
    patch_frame_step(main_module);
    patch_fixed_step(main_module);
    patch_jump(main_module);
    patch_far_distance(main_module);
    patch_draw_dist(main_module);
    patch_job_fence(main_module);
    patch_effect_step(main_module);
    if (frame_table) patch_tick_reader(main_module);   /* only with the frame step: it feeds the ticks */
    /* PSV_STOP_AT_START=1: the process stops itself before the game's first instruction, so a debugger can attach and set
       watchpoints on startup state (lldb's continue resumes it). */
    if (getenv("PSV_STOP_AT_START")) { fprintf(stderr, "[psv] stopped for a debugger (PSV_STOP_AT_START), pid %d\n", getpid()); raise(SIGSTOP); }
    const char *list = getenv("PSV_PATCHES");
    if (!list || !*list) { fprintf(stderr, "[psv] game patches: none (PSV_PATCHES)\n"); return; }
    char buf[1024]; snprintf(buf, sizeof buf, "%s", list);
    for (char *save = NULL, *s = strtok_r(buf, ",", &save); s; s = strtok_r(NULL, ",", &save)) {
        for (const char *c = s; *c; c++) if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '-')) runtime_fail("PSV_PATCHES: bad patch name");
        apply_file(main_module, s);
    }
}
static void frame_table_store(double dt) {
    for (int k = 0; k < 5; k++) atomic_store_explicit(&frame_table[k], dt > 0 ? (int64_t)(dt * 1e9 + 0.5) : frame_table_orig[k], memory_order_relaxed);
}
void runtime_frame_step_pin(double ms) {
    uint32_t us = ms > 0 ? (uint32_t)(ms * 1000.0 + 0.5) : 0; atomic_store(&pinned_step_us, us);
    if (frame_table && us) frame_table_store(ms / 1e3);   /* the exact value asked: "framestep 33.333334" gives the game's 33333334 ns */
    fprintf(stderr, "[psv] frame step %s (pin %.3f ms)\n", us ? "pinned" : "real time", us / 1000.0);
}
/* The game's own 60 fps mode (2026-10-31): with a frame lock of 40 or more, the step byte and the time-scale index are kept at 0
   (60 fps), else at 1 (30 fps), every present. With the measured clock step the time scales are then 1 at 60 fps (as on the
   Switch 2) and 0.5 at 120, instead of 0.5 and 0.25. PSV_FRAME_MODE=game leaves both to the game. */
extern int nvn_fps_lock(void);
static void frame_mode_keep(void) {
    static int mode = -1; if (mode < 0) { const char *e = getenv("PSV_FRAME_MODE"); mode = !(e && !strcmp(e, "game")); }
    uint8_t *mb = runtime_module_base("main"); if (!mb) return;
    if (!mode) {   /* the game's own choice, logged when it changes */
        uintptr_t obj = *(volatile uintptr_t *)(mb + PSV_FRAME_OBJECT_GLOBAL), rate = *(volatile uintptr_t *)(mb + PSV_FRAME_RATE_GLOBAL);
        uintptr_t cfg = obj ? *(volatile uintptr_t *)(obj + 0x30) : 0; if (!cfg || !rate) return;
        static int last = -1; int now = (*(volatile int8_t *)(cfg + 0x20) & 0xff) | (*(volatile int32_t *)(rate + 0xd0) & 0xff) << 8;
        if (now != last) { last = now; fprintf(stderr, "[psv] frame mode (game): step %d, index %d (settings %#lx, rate %#lx)\n", now & 0xff, now >> 8, (unsigned long)cfg, (unsigned long)rate); }
        return;
    }
    if (fixed_step) { static int last = -1; int st = *(volatile int32_t *)((volatile uint8_t *)fixed_step + 8);   /* data + 0x88: the manager state the stub saw */
        if (st != last) { last = st; fprintf(stderr, "[psv] fixed step: manager state %d t=%.3f\n", st, runtime_now_ns() / 1e9); } }
    int want = nvn_fps_lock() >= 40 ? 0 : 1; frame_mode60 = !want;
    if (fixed_step) atomic_store_explicit(fixed_step, frame_mode60 ? 33333334 : 0, memory_order_relaxed);
    if (jump_scale) { atomic_store_explicit(&jump_scale[0], frame_mode60 ? 1.95f : 1.0f, memory_order_relaxed); atomic_store_explicit(&jump_scale[1], frame_mode60 ? 20.5f : __builtin_inff(), memory_order_relaxed); }
    if (scale_table) for (int k = 0; k < 5; k++) atomic_store_explicit(&scale_table[k], want ? frame_table_orig[k] : 16666667, memory_order_relaxed);   /* the mode's frame for every index */
    if (ui_scale_table) for (int k = 0; k < 5; k++) atomic_store_explicit(&ui_scale_table[k], want ? frame_table_orig[k] : 33333334, memory_order_relaxed);   /* 1/30 s: scale 0.5 per 60 fps frame */
    uintptr_t obj = *(volatile uintptr_t *)(mb + PSV_FRAME_OBJECT_GLOBAL), rate = *(volatile uintptr_t *)(mb + PSV_FRAME_RATE_GLOBAL);
    uintptr_t cfg = obj ? *(volatile uintptr_t *)(obj + 0x30) : 0;
    if (!cfg || !rate) return;
    volatile int8_t *step = (volatile int8_t *)(cfg + 0x20); volatile int32_t *index = (volatile int32_t *)(rate + 0xd0);
    if (*step == want && *index == want) return;
    if ((*step != 0 && *step != 1) || (*index != 0 && *index != 1)) { static int said; if (!said++) fprintf(stderr, "[psv] frame mode: unexpected step %d / index %d, left alone\n", *step, *index); return; }
    *step = (int8_t)want; *index = want;
    fprintf(stderr, "[psv] frame mode: %d fps steps (frame lock %d)\n", want ? 30 : 60, nvn_fps_lock());
}
extern void nvn_trace(const char *name, double v) __attribute__((weak_import));
static uint64_t step_doubles;
uint64_t runtime_frame_step_doubles(void) { return step_doubles; }   /* gfx/nvn/hle_nvn.c: the slow-frame line */   /* gfx/nvn/hle_nvn.c: a row of the DM_NVN_TSV trace */
void runtime_frame_step_update(uint64_t now_ns) {
    frame_mode_keep();
    draw_dist_log();
    if (!frame_table || !now_ns) return;
    if (atomic_load_explicit(&pinned_step_us, memory_order_relaxed)) { last_present_ns = now_ns; return; }
    if (!last_present_ns) { last_present_ns = now_ns; return; }
    double dt = (double)(now_ns - last_present_ns) * 1e-9; last_present_ns = now_ns;
    if (dt > 0.25 || dt < 0.001) { frame_sample_count = frame_sample_next = 0; return; }
    if (dt > 1.0 / 15.0) dt = 1.0 / 15.0;   /* a hitch counts at most 1/15 s, as in the earlier port */
    frame_samples[frame_sample_next++ % 10] = dt; if (frame_sample_count < 10) frame_sample_count++;
    double sum = 0; for (unsigned i = 0; i < frame_sample_count; i++) sum += frame_samples[i];
    /* 60 fps mode (2026-10-31): whole 60 Hz ticks, the remainder carried to the next frame. Effects (the Tera shine, the grass in
       the air, Psystrike) jerked at a 60 fps lock and stopped at 120 although walking was right: some of the game counts whole
       ticks of the clock step, and a measured step just under 16.67 ms (or 8.3 ms at 120) gave 0 ticks. The game's own 60 fps
       mode only ever steps by whole ticks. At least one tick per frame: a step of 0 stopped the game, at its second
       frame and in the world (tried for 120 fps, 2026-10-31). So only up to a 60 fps lock; above it the measured step stays and
       effects there still run slow. PSV_FRAME_QUANT=0: the measured step. */
    static int quant = -1; if (quant < 0) { const char *e = getenv("PSV_FRAME_QUANT"); quant = !(e && !strcmp(e, "0")); }
    /* The 30 fps mode too (2026-11-05): a counter on clock 0 (main+0x92dd20) steps in whole 1/30 s. The ball throw's catch camera
       starts one, and a first frame a hair under 33,333,334 ns gave it no step: for that frame the camera stood about 3.3 km out
       along the throw, and the world streaming rebuilt everything (the redraw after a throw). Whole ticks, rounded, give exactly
       2 ticks = 33,333,334 ns at 30 fps. Above 30 fps the effect step (patch_effect_step) keeps effects on whole 1/30 s. */
    if (quant && nvn_fps_lock() <= 60) {   /* never 0 ticks: a step of 0 stopped the game (at its second frame, and in the world) */
        static double acc; const double tick = 16666667e-9; acc += sum / frame_sample_count;
        int n = frame_mode60 ? (int)(acc / tick) : (int)(acc / tick + 0.5); if (n < 1) n = 1; if (n > 4) n = 4; acc -= n * tick; if (acc < -tick) acc = -tick; if (acc > tick) acc = tick;
        for (int k = 0; k < 5; k++) atomic_store_explicit(&frame_table[k], (int64_t)n * 16666667, memory_order_relaxed);
        effect_step_tick(n); tick_reader_tick(n);
        if (n > 1) step_doubles++;
        if (nvn_trace) { nvn_trace("@step_ticks", n); nvn_trace("@step_dt_ms", dt * 1e3); }
    } else { frame_table_store(sum / frame_sample_count); effect_step_tick(sum / frame_sample_count / 16666667e-9); tick_reader_tick(sum / frame_sample_count / 16666667e-9); }
}

/* The earlier port's host hooks in the shared graphics layer and the input keys call keep their names and answer "off". */
int runtime_output_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
/* The render resolution's GPU pools (patch_render_pools): what they grow by, added to the application pool (services.c). */
static uint64_t render_pool_extra(void);
uint64_t runtime_output_res_extra_bytes(void) { return render_pool_extra(); }
uint64_t runtime_output_size_current(void) { return (uint64_t)1080 << 32 | 1920; }
int runtime_output_res_toggle(void) { return 0; }
int runtime_output_mode_cycle(void) { return 0; }
int runtime_aspect_toggle(void) { return 0; }
float runtime_aspect_now(void) { return 0; }
#elif defined(GAME_PLA)
#include "game_patches.h"
#include <libkern/OSCacheControl.h>
#include <stdatomic.h>
#include <stdint.h>
#include <TargetConditionals.h>
#include <arm_neon.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Pokémon Legends: Arceus: the player's 1.1.1 exefs patches (60 fps, 900p, LOD, film grain), applied to main after relocation and
   before its text is sealed. scripts/prepare_patches.py turns each .pchtxt into patches/<slug>.tsv ("offset new orig",
   hex), already checked against the original image and the rewrite; here every site is checked again against the loaded
   bytes, and a mismatch stops the start (a wrong version or a rewritten word must never be patched).
   PLA_PATCHES=<slug>,<slug>,... picks them (the launcher sets it from the settings; unset or empty: none). */
static int apply_realtime(Module *m, int strict);
static int pla_realtime_mode(void);
static int hexbytes(const char *s, uint8_t *out, size_t cap, size_t *n) {
    size_t k = 0;
    for (; s[0] && s[1] && s[0] != '\t' && s[0] != '\n'; s += 2) {
        unsigned v; if (k == cap || sscanf(s, "%2x", &v) != 1) return 0;
        out[k++] = (uint8_t)v;
    }
    *n = k; return k > 0;
}
static void apply_file(Module *m, const char *slug) {
    char path[512]; snprintf(path, sizeof path, "patches/%s.tsv", slug);
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "[pla] patch %s: %s missing (scripts/prepare_patches.py)\n", slug, path); runtime_fail("game patch table missing"); }
    char line[4096]; unsigned applied = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        uint64_t off = strtoull(line, NULL, 0); char *a = strchr(line, '\t'), *b = a ? strchr(a + 1, '\t') : NULL;
        uint8_t now[1024], was[1024]; size_t nn, nw;
        if (!a || !b || !hexbytes(a + 1, now, sizeof now, &nn) || !hexbytes(b + 1, was, sizeof was, &nw) || nn != nw)
            runtime_fail("malformed game patch table");
        if (off + nn > m->text_end && off < m->ro_off) runtime_fail("game patch in the rewrite area");
        if (off + nn > m->file_size) runtime_fail("game patch beyond main");
        if (memcmp(m->base + off, was, nw)) { fprintf(stderr, "[pla] patch %s at main+%#llx: original bytes differ\n", slug, (unsigned long long)off); runtime_fail("game patch does not match this game version"); }
        memcpy(m->base + off, now, nn); sys_icache_invalidate(m->base + off, nn); applied++;
    }
    fclose(f);
    fprintf(stderr, "[pla] game patch %s: %u sites\n", slug, applied);
}
#include "arm64_atomics.h"
/* Normalize the compiler's exchange sequence across the verified text before sealing it executable. */
static void apply_compat(Module *m) {
    size_t words = m->text_end / sizeof(uint32_t);
    if (m->text_end > m->file_size || (m->text_end & 3)) runtime_fail("invalid module text bounds");
    uint8_t *targets = calloc(words, 1);
    if (!targets) runtime_fail("atomic branch-target table allocation failed");
    size_t count = arm64_lower_exchanges((uint32_t *)m->base, words, targets);
    free(targets);
    if (count) {
        sys_icache_invalidate(m->base, m->text_end);
        fprintf(stderr, "[pla] lowered %zu compiler exchange loops to LSE atomics\n", count);
    }
}
void runtime_game_patches(Module *main_module) {
    /* The phone's code (TOTK_EXPORT_IOS, the iOS export, and the device itself): instructions only, as Tears of the Kingdom's
       game_patches_botw.c and Super Mario Odyssey's game_patches.c. The exchange lowering is made on the Mac and carried in
       the exported text (the device's text is read-only: it is not scanned again there). The Mac's settings do not reach
       the phone: no 60 fps track (key 5 rewrites the text at run time; it also runs the game too fast) and none of the
       player's exefs patches (patches/, the Mac launcher's PLA_PATCHES). */
    int phone_code = TARGET_OS_IPHONE || getenv("TOTK_EXPORT_IOS") != NULL;
    if (!TARGET_OS_IPHONE) apply_compat(main_module);
    int mode = phone_code ? 0 : pla_realtime_mode();
    if (!mode) fprintf(stderr, "[pla] real-time frame step: off (%s)\n", phone_code ? "the phone's code" : "PLA_REALTIME=0");
    else if (!apply_realtime(main_module, mode == 2)) { /* soft: the game keeps its own step and the port keeps its pacing */ }
    const char *list = phone_code ? NULL : getenv("PLA_PATCHES");
    if (!list || !*list) { fprintf(stderr, "[pla] game patches: none (PLA_PATCHES)\n"); return; }
    char buf[1024]; snprintf(buf, sizeof buf, "%s", list);
    for (char *save = NULL, *s = strtok_r(buf, ",", &save); s; s = strtok_r(NULL, ",", &save)) {
        for (const char *c = s; *c; c++) if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '-')) runtime_fail("PLA_PATCHES: bad patch name");
        apply_file(main_module, s);
    }
}

/* Real-time frame step (PLA_REALTIME=1, off by default). Same mechanism as the TotK ports: the host measures the
   interval between presented pictures and writes it into an 8-byte word in main's private page after the rewritten
   image (low float: the step expressed in 30 fps frames, high float: the step in seconds). The game's main loop
   (main+0x27812dc) asks its clock object for a raw time, divides by 1e9 and passes that float to
   TaskManager::Update (main+0x282841c), which subtracts it from every task timer — that float is the game's own
   per-frame step. The main loop's conversion is replaced by a load of the seconds lane:
     main+0x27814b4  ldr  d0,[x0,#8]          -> adrp x9, <page>
     main+0x27814b8  mov  x8,#0xcd6500000000  -> ldr  q1,[x9,#16]    {our seconds, scale of the game's clock}
     main+0x27814bc  movk x8,#0x41cd,lsl#48   -> ldr  d0,[x0,#8]
     main+0x27814c0  fmov d1,x8               -> scvtf d0,d0
     main+0x27814c4  scvtf d0,d0              -> fmla d1,d0,v1.d[1]  our seconds + clock * scale
     main+0x27814c8  fdiv d0,d0,d1            -> fcvt s0,d1
     main+0x27814cc  fcvt s0,d0               -> nop
   The code stays as it is while the game runs: {seconds, 0} is the 60 fps track and {0, 1e-9} the game's own step, and
   key 5 stores the one or the other (one aligned 16-byte store, one 16-byte load: never half of each). It used to put
   the 7 words back and forth, in text the loader had made read-only: the game crashed at the key (crash reports 2213
   and 2217, 2026-12-31), and the main loop may be running those very words.
   (0x27814d0 mov x0,x22 and 0x27814d4 bl TaskManager::Update are untouched). Every original word is verified first; a
   mismatch stops the start rather than patching a different build. With the switch off no word is written and the game
   keeps its own step. The patch works only because the loader reserves this writable page after main (loader.c). */
static _Atomic uint64_t *frame_step_data;
static uint64_t last_present_ns;
static double frame_samples[5];
static unsigned frame_sample_count, frame_sample_next;

/* 0 = off (PLA_REALTIME=0), 1 = on (the default: the native 60 fps track), 2 = strict (PLA_REALTIME=1: a text mismatch
   stops the start instead of falling back, for testing one exact game image). */
static int pla_realtime_mode(void) {
    /* Default off (2026-11-04): with the 60 fps step the game advanced twice as fast as real time, because part of
       PLA's simulation is advanced once per update rather than by dt. 30 fps keeps the speed right; key 2 turns on
       30+30 interpolation for a 60 Hz picture. PLA_REALTIME=1 selects the native 60 fps track (experimental: too fast
       until the per-update logic is found). */
    const char *e = getenv("PLA_REALTIME");
    if (!e || !*e) return 0;
    if (!strcmp(e, "0") || !strcmp(e, "off")) return 0;
    return 2;
}

static uint64_t frame_step_bits(float seconds) {
    float ratio = seconds * 30.0f;   /* PLA's native logic rate: the step in 30 fps frames */
    uint32_t lo, hi;
    memcpy(&lo, &ratio, 4);
    memcpy(&hi, &seconds, 4);
    return (uint64_t)lo | ((uint64_t)hi << 32);
}

static uint32_t adrp_reg(unsigned rd, uint64_t site, uint64_t target) {
    int64_t pages = (int64_t)(target >> 12) - (int64_t)(site >> 12);
    if (pages < -(1 << 20) || pages >= (1 << 20)) runtime_fail("real-time frame-step data outside ADRP range");
    uint32_t imm = (uint32_t)pages & 0x1fffff;
    return 0x90000000u | ((imm & 3u) << 29) | ((imm >> 2) << 5) | (rd & 31u);
}

/* iOS cannot write code pages at run time: the export runs these patches on the Mac and the app carries the patched
   text (TARGET_OS_IPHONE). There the loader only checks the words are already patched. */
#if TARGET_OS_IPHONE
#define CODE_PATCHED_AT_BUILD 1
#else
#define CODE_PATCHED_AT_BUILD 0
#endif
static void put_word(Module *m, uint64_t off, uint32_t word, const char *what) {
    if (!CODE_PATCHED_AT_BUILD) { memcpy(m->base + off, &word, 4); return; }
    uint32_t have;
    memcpy(&have, m->base + off, 4);
    if (have != word) {
        fprintf(stderr, "[pla] %s main+%#llx: embedded %08x, expected patched %08x\n", what, (unsigned long long)off, have, word);
        runtime_fail("embedded main text was not patched at build time (ios/tools/build_embed.sh)");
    }
}

static _Atomic int frame_step_active;   /* key 5 (main thread) and the presents (step_store) */
/* The loader asks this before letting the port present on every display tick: the 60 fps track is only safe when the
   game's own step really reads our word (without it the game would run at double speed). */
int runtime_frame_step_active(void) { return frame_step_active; }
/* What the patched instructions read: 16 bytes after the first word of the page, stored and loaded whole. */
typedef struct { _Alignas(16) double seconds, clock_scale; } StepChoice;
static StepChoice *step_choice;
static void step_store(float seconds) {   /* the 60 fps track's next step, or the game's own clock while the track is off */
    if (!frame_step_data) return;
    atomic_store_explicit(frame_step_data, frame_step_bits(seconds), memory_order_release);
    const float64x2_t v = frame_step_active ? (float64x2_t){seconds, 0.0} : (float64x2_t){0.0, 1e-9};
    *(volatile float64x2_t *)(void *)step_choice = v;
}
/* key 5: switch the experimental 60 fps track on or off while playing (the game keeps its own 30 fps step when off). */
void runtime_frame_step_toggle(void) {
    if (!frame_step_data) { fprintf(stderr, "[pla] real-time frame step: not patchable in this build\n"); return; }
    frame_step_active = !frame_step_active;
    step_store(1.0f / 60.0f);
    fprintf(stderr, frame_step_active ? "[pla] real-time frame step: on (experimental 60 fps track - the game runs faster than real time, key 5 goes back)\n"
                                      : "[pla] real-time frame step: off (30 fps track, key 5 turns the experimental 60 fps track on)\n");
}

static int apply_realtime(Module *m, int strict) {
    /* 7 words of the main loop's clock -> seconds conversion. Offsets are the same in main.elf and the rewritten image
       (base-relative offset == vaddr). */
    static const uint64_t site = 0x27814b4ULL;
    static const uint32_t original[7] = {0xfd400400, 0xd2d9aca8, 0xf2e839a8, 0x9e670101, 0x5e61d800, 0x1e611800, 0x1e624000};
    uint32_t repl[7];
    uint64_t data_off = ((uint64_t)m->file_size + 0x3fff) & ~0x3fffULL;
    if (data_off & 0x3fff || data_off + 0x4000 > m->size || site + sizeof original > m->text_end) {
        fprintf(stderr, "[pla] real-time frame step: no room for the data page (size %llu, text end %llu)\n",
                (unsigned long long)m->size, (unsigned long long)m->text_end);
        if (strict) runtime_fail("real-time frame-step page layout");
        fprintf(stderr, "[pla] real-time frame step: 60 fps track off, the game keeps its own step\n");
        return 0;
    }
    for (size_t i = 0; i < sizeof original / sizeof *original; i++) {
        uint32_t have;
        memcpy(&have, m->base + site + 4 * i, 4);
        if (!CODE_PATCHED_AT_BUILD && have != original[i]) {
            fprintf(stderr, "[pla] real-time frame step main+%#llx: found %08x expected %08x\n",
                    (unsigned long long)(site + 4 * i), have, original[i]);
            if (strict) runtime_fail("real-time frame step requires matching game-version original instructions");
            fprintf(stderr, "[pla] real-time frame step: this is not the image the track was made for, 60 fps stays off and the game keeps its own step (PLA_REALTIME=1 makes this fatal)\n");
            return 0;
        }
    }
    repl[0] = adrp_reg(9, (uintptr_t)m->base + site, (uintptr_t)m->base + data_off);
    repl[1] = 0x3dc00521;   /* ldr   q1, [x9, #16]     : StepChoice */
    repl[2] = 0xfd400400;   /* ldr   d0, [x0, #8]      : the game's clock, ns */
    repl[3] = 0x5e61d800;   /* scvtf d0, d0 */
    repl[4] = 0x5fc11801;   /* fmla  d1, d0, v1.d[1] */
    repl[5] = 0x1e624020;   /* fcvt  s0, d1 */
    repl[6] = 0xd503201f;   /* nop */
    if (CODE_PATCHED_AT_BUILD)
        for (size_t i = 0; i < 7; i++) put_word(m, site + 4 * i, repl[i], "real-time frame step");
    else {
        memcpy(m->base + site, repl, sizeof repl);
        sys_icache_invalidate(m->base + site, sizeof repl);
    }
    frame_step_data = (_Atomic uint64_t *)(void *)(m->base + data_off);
    step_choice = (StepChoice *)(void *)(m->base + data_off + 16);
    frame_step_active = 1;
    step_store(1.0f / 60.0f);
    fprintf(stderr, "[pla] real-time frame step: 7 verified instructions at main+0x%llx; initial 16.67 ms, sampled at each present; the port presents every display tick\n",
            (unsigned long long)site);
    return 1;
}

/* Diagnostics (TOTK_INPUT_FILE "framestep <ms>"): pin the step to a fixed length, 0 back to real time. */
static _Atomic uint32_t pinned_step_us;
void runtime_frame_step_pin(double ms) {
    uint32_t us = ms > 0 ? (uint32_t)(ms * 1000.0 + 0.5) : 0;
    atomic_store(&pinned_step_us, us);
    if (us) step_store((float)(us / 1e6));
    if (!us) fprintf(stderr, "[pla] frame step back to real time\n");
    else fprintf(stderr, "[pla] frame step pinned at %.3f ms (ratio %.3f, diagnostics)%s\n", us / 1000.0, us / 1e6 * 30.0,
                 frame_step_data ? "" : " -- but the real-time patch is off, nothing changes");
}

/* One line every 30 s (PLA_FRAME_STEP_REPORT_SEC overrides, for short test runs): frames, wall seconds, the steps the
   game received, and how much of the frames' time they add up to. A ratio of 1.000 means the game's own step tracks
   wall-clock time, which is the acceptance for the real 60 fps track (docs/next-steps-fps-upscaling-stability.md B2). */
static uint64_t report_frames;
static double report_wall, report_steps;
static uint64_t report_since_ns;
static void frame_step_report(uint64_t now_ns) {
    uint64_t interval_ns = (uint64_t)(30.0 * 1e9);
    const char *e = getenv("PLA_FRAME_STEP_REPORT_SEC");
    if (e && *e) interval_ns = (uint64_t)(atof(e) * 1e9);
    if (!report_since_ns) { report_since_ns = now_ns; return; }
    if (now_ns - report_since_ns < interval_ns) return;
    double fps = report_wall > 0 ? report_frames / report_wall : 0;
    fprintf(stderr, "[pla] real-time frame step: %llu frames in %.1f s (%.2f fps), the game's steps add up to %.2f s (%.4f of the frames' time); mean step %.3f ms\n",
            (unsigned long long)report_frames, report_wall, fps, report_steps, report_wall > 0 ? report_steps / report_wall : 0,
            report_frames ? report_steps * 1000.0 / report_frames : 0);
    report_frames = 0;
    report_wall = report_steps = 0;
    report_since_ns = now_ns;
}

void runtime_frame_step_update(uint64_t now_ns) {
    if (!frame_step_data || !now_ns) return;
    if (!frame_step_active) {   /* key 5 switched the track off: the game's own clock, stored again here in case this thread wrote a step after the key */
        step_store(1.0f / 60.0f);
        last_present_ns = report_since_ns = 0; frame_sample_count = frame_sample_next = 0;
        report_frames = 0; report_wall = report_steps = 0;
        return;
    }
    frame_step_report(now_ns);
    uint32_t pinned = atomic_load_explicit(&pinned_step_us, memory_order_relaxed);
    if (pinned) {   /* diagnostics: keep the game's word at the pinned length and report it like real time */
        double step = pinned / 1e6;
        step_store((float)step);
        if (last_present_ns) {
            double dt = (double)(now_ns - last_present_ns) * 1e-9;
            if (dt > 0.0001 && dt < 0.25) { report_frames++; report_wall += dt; report_steps += step; }
        }
        last_present_ns = now_ns;
        return;
    }
    if (!last_present_ns) { last_present_ns = now_ns; return; }
    double dt = (double)(now_ns - last_present_ns) * 1e-9;
    last_present_ns = now_ns;
    if (dt > 0.25 || dt < 0.001) { frame_sample_count = frame_sample_next = 0; return; }
    if (dt < 1.0 / 120.0) dt = 1.0 / 120.0;
    if (dt > 1.0 / 15.0) dt = 1.0 / 15.0;
    frame_samples[frame_sample_next++ % 5] = dt;
    if (frame_sample_count < 5) frame_sample_count++;
    double sum = 0;
    for (unsigned i = 0; i < frame_sample_count; i++) sum += frame_samples[i];
    double step = sum / frame_sample_count;
    step_store((float)step);
    report_frames++;
    report_wall += dt;
    report_steps += step;
}

/* The TotK host hooks the shared graphics layer and the input keys call keep their names and answer "off". */
int runtime_output_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
uint64_t runtime_output_res_extra_bytes(void) { return 0; }
uint64_t runtime_output_size_current(void) { return (uint64_t)1080 << 32 | 1920; }
int runtime_output_res_toggle(void) { return 0; }
/* Key 3: cycle the picture. PLA's canvas and output size are baked into the game (1920x1080, no patch changes them), so
   the picture option this port has is the present: a 1:1 blit, or the MetalFX output scaler that draws the 1080p picture
   at the window size (a 2K/4K display) instead of stretching it bilinearly. The HUD reads the same state. */
int runtime_output_mode_cycle(void) {
    extern int mfxup_output_enabled(void);
    extern void dm_gfx_set_flag(const char *name, int value);
    int on = mfxup_output_enabled();
    dm_gfx_set_flag("mfx_output", on ? 0 : 1);
    dm_gfx_set_flag("mfx_upscale", on ? 0 : 1);   /* the present gate requires both (see nvn_mtl.m mfxup_output); the scene-stage upscale stays idle while the canvas equals the render size */
    fprintf(stderr, "[pla] key 3: 画质：%s\n", on ? "关闭 MetalFX 超分（1:1 输出）" : "MetalFX 超分（1080p -> 窗口）");
    return 1;
}
int runtime_aspect_toggle(void) { return 0; }
float runtime_aspect_now(void) { return 0; }
#elif defined(GAME_SSBU)
#include "game_patches.h"
#include "game_version.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <pthread.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>

/* Super Smash Bros. Ultimate 13.0.2: the docked render size (Q45, below) is the only game-code patch. Mario's fork patched
   its render size, render target pool and scene size pick at Mario addresses and found the camera for key 4 by Mario's
   vtable (games/smo/runtime/game_patches.c, smo_aspect.c); none of that applies here, so the other hooks the shared
   graphics layer, the input keys and the panel call answer "off" until Smash has its own. Every patch checks the original
   instruction before it writes, as CONTRIBUTING.md asks. */
/* GPU paths the graphics layer keeps isolated until their standalone probe passes (nvn_mtl.m gpu_path_on). Smash needs
   these; each one's probe passed on this host before it was switched on here (an explicit value in the environment wins):
     TOTK_GPU_MIDCLEAR  probe-gpu-midclear 23.10.: 9,216 checks (masked, scissored colour clears inside a pass, two
                        colour targets and depth); Smash clears scissored inside its passes from frame 2 on. */
static const char *const probed_gpu_paths[] = {"TOTK_GPU_MIDCLEAR"};

/* Q45, docked render size (TOTK_RENDER_RES=<w>x<h>; unset: 1920x1080 as shipped). Where 13.0.2 takes its sizes from
   (disassembly + TOTK_SIZE_CHAIN, 2026-10-23):
   A  main+0x3743f48 puts 1920 | 1920 << 32 into the configuration (+4, +8) that main+0x35a3d30 hands to the render
      pipeline setup main+0x36124a0; all twelve 1920x1080 textures made at boot come from there (scene targets and the
      three swapchain textures, chain ... <- main+0x3615e10 <- main+0x35a3fbc <- main+0x3743f64). The height follows from
      the width. The constant is a bitmask immediate that 2560 is not, so the three instructions that store it become
      mov w8 + two 32-bit stores (x9, which the shipped code used as the address, is not read afterwards).
   B  the screen size the frame is drawn at, docked: main+0x3614ad4 (pipeline setup) and main+0x37cb7c4 (the game's
      OperationModeChanged handler, message 0x1e) write width | height << 32 to the graphics object (+0x30) and send
      event 0xe with the same size (main+0x3614b08, main+0x37cb7f8); main+0x3741444 does the same; main+0x374384c gives
      nuGraphics its first size and main+0x37438d4 stores 1920.0f / 1080.0f into four globals. In handheld mode (measured
      with TOTK_OPERATION_MODE=handheld) the targets stay 1920x1080 and the final copy reads a 1280x720 part of them
      (c3[21] = 0.6667), so this size and the target size above are separate.
   C  the window crop (main+0x374795c / 0x3747968; nvnWindowSetCrop at main+0x3747994), 1920x1080 docked.
   D  main+0x363c5c4 turns the screen width into an index (1280 -> 1, 1920 -> 2); compared with the new width instead.
   E  other docked 1920x1080 values: main+0x378e8a8 is the UI's size when the byte main+0x593b8d4 is set (else it takes
      the screen size from main+0x523d480); main+0x36e4cd8 and main+0x35b407c are object defaults whose use is not traced.
   SSBU_RES_SITES=<letters> (diagnostics) patches only those groups; default all. Every word is checked first.
   The addresses here are 13.0.2's. 13.0.5 (game_version.h; measured on a 13.0.5 dump, 27.10.) has 0x9b0 bytes more code
   before main+0x35b407c: every site from there on sits RES_SHIFT later with the same words. The J sites at
   main+0x1534e18 / 0x153c348 stay where they are, but their adrp words name a page further (J1_X11 ...). */
#if defined(SSBU_GAME_V1305)
#define RES_SHIFT 0x9b0u
#define J1_X11 0xb00179ebu
#define J1_X10 0xd00179eau
#define J2_X11 0xb00179abu
#define J2_X10 0xd00179aau
#else
#define RES_SHIFT 0u
#define J1_X11 0x900179ebu
#define J1_X10 0xb00179eau
#define J2_X11 0x900179abu
#define J2_X10 0xb00179aau
#endif
#define RES_AT(off) ((off) >= 0x35b407cu ? (off) + RES_SHIFT : (off))
static unsigned g_res_w, g_res_h;   /* 0 = shipped */
static uint8_t *g_main_base;
/* G  the other render targets (80 of the 92 the pipeline makes at boot, the game picture 7883 among them) take their size
      from framebuffer records of the loaded render pipeline data ({name, width +8, height +0xc, ...}: FB_MAIN, DEPTH_MAIN,
      OffscreenFB 1280x720, FB_BLEND_64 240x135 ...). Measured 23.10. (TOTK_SIZE_CHAIN=all, docked): 1920x1080 x8,
      960x540 x10, 480x270 x15, 240x135 x5, 720x405, 1280x720 x2, 120x67 x2, 120x62 x2, 480x240, 60x33, 30x16, squares.
      With the screen at 2560x1440 and these at 1920x1080 the title was drawn enlarged and cut off (run 452). Scaling the
      copy the target is made from (a vtable shim on main+0x37db450, run 454) grew the targets, but the passes kept their
      960x540 / 1920x1080 viewports; so the records themselves are scaled. Three record kinds copy width and height into
      the descriptor, each with four instructions whose scratch register is written first and dead afterwards:
      main+0x3821ee0 (record x22, scratch w9), main+0x3822010 (x19, w8), main+0x38220d0 (x19, w9). Each becomes
      ldr xS, #8; br xS; .quad shim. The shim keeps the caller-saved registers, flags and vector registers, has
      ssbu_rec_scale scale the record once (a record seen again is not scaled twice), replays the four instructions and
      jumps back. */
void *ssbu_rec_thunk, *ssbu_rec_back[3];
#define REC_SHIM(n, rec, s) \
    ".p2align 2\n.globl _ssbu_rec_shim" #n "\n_ssbu_rec_shim" #n ":\n" \
    "  sub sp, sp, #0x220\n  stp x0, x1, [sp]\n  stp x2, x3, [sp, #0x10]\n  stp x4, x5, [sp, #0x20]\n  stp x6, x7, [sp, #0x30]\n" \
    "  stp x8, x9, [sp, #0x40]\n  stp x10, x11, [sp, #0x50]\n  stp x12, x13, [sp, #0x60]\n  stp x14, x15, [sp, #0x70]\n" \
    "  stp x16, x17, [sp, #0x80]\n  mrs x0, nzcv\n  stp x30, x0, [sp, #0x90]\n" \
    "  stp q0, q1, [sp, #0xa0]\n  stp q2, q3, [sp, #0xc0]\n  stp q4, q5, [sp, #0xe0]\n  stp q6, q7, [sp, #0x100]\n" \
    "  stp q16, q17, [sp, #0x120]\n  stp q18, q19, [sp, #0x140]\n  stp q20, q21, [sp, #0x160]\n  stp q22, q23, [sp, #0x180]\n" \
    "  stp q24, q25, [sp, #0x1a0]\n  stp q26, q27, [sp, #0x1c0]\n  stp q28, q29, [sp, #0x1e0]\n  stp q30, q31, [sp, #0x200]\n" \
    "  mov x0, " #rec "\n  adrp x16, _ssbu_rec_thunk@PAGE\n  ldr x16, [x16, _ssbu_rec_thunk@PAGEOFF]\n  blr x16\n" \
    "  ldp q30, q31, [sp, #0x200]\n  ldp q28, q29, [sp, #0x1e0]\n  ldp q26, q27, [sp, #0x1c0]\n  ldp q24, q25, [sp, #0x1a0]\n" \
    "  ldp q22, q23, [sp, #0x180]\n  ldp q20, q21, [sp, #0x160]\n  ldp q18, q19, [sp, #0x140]\n  ldp q16, q17, [sp, #0x120]\n" \
    "  ldp q6, q7, [sp, #0x100]\n  ldp q4, q5, [sp, #0xe0]\n  ldp q2, q3, [sp, #0xc0]\n  ldp q0, q1, [sp, #0xa0]\n" \
    "  ldp x30, x0, [sp, #0x90]\n  msr nzcv, x0\n  ldp x16, x17, [sp, #0x80]\n  ldp x14, x15, [sp, #0x70]\n" \
    "  ldp x12, x13, [sp, #0x60]\n  ldp x10, x11, [sp, #0x50]\n  ldp x8, x9, [sp, #0x40]\n  ldp x6, x7, [sp, #0x30]\n" \
    "  ldp x4, x5, [sp, #0x20]\n  ldp x2, x3, [sp, #0x10]\n  ldp x0, x1, [sp]\n  add sp, sp, #0x220\n" \
    "  ldr w" #s ", [" #rec ", #8]\n  str w" #s ", [sp, #0x4b8]\n  ldr w" #s ", [" #rec ", #0xc]\n  str w" #s ", [sp, #0x4bc]\n" \
    "  adrp x" #s ", _ssbu_rec_back@PAGE\n  add x" #s ", x" #s ", _ssbu_rec_back@PAGEOFF\n  ldr x" #s ", [x" #s ", #" #n "*8]\n  br x" #s "\n"
__asm__(".text\n" REC_SHIM(0, x22, 9) REC_SHIM(1, x19, 8) REC_SHIM(2, x19, 9));
void ssbu_rec_shim0(void), ssbu_rec_shim1(void), ssbu_rec_shim2(void);
static const uint32_t *g_rec_seen[512];
static unsigned g_rec_n, g_rec_scaled, g_rec_kept;
static pthread_mutex_t g_rec_lock = PTHREAD_MUTEX_INITIALIZER;
/* SSBU_NRPD_DUMP=<file> (diagnostic): at the first record, before it is scaled, the loaded pipeline data written to <file>:
   from 0x10 before an "NRPD" magic found within 8 MiB before the record, else (as in 13.0.2, run 459) from 1 MiB before
   it, about 2 MiB, read with mach_vm_read_overwrite up to the first unreadable page. */
static void nrpd_dump(const uint32_t *rec) {
    const char *path = getenv("SSBU_NRPD_DUMP"); if (!path) return;
    static uint8_t buf[1 << 16];
    uintptr_t at = (uintptr_t)rec & ~(uintptr_t)0xffff, hbss = 0; int k = 0;
    for (; k < 128 && !hbss; k++, at -= sizeof buf) {
        mach_vm_size_t got = 0;
        if (mach_vm_read_overwrite(mach_task_self(), at, sizeof buf, (mach_vm_address_t)(uintptr_t)buf, &got) != KERN_SUCCESS) break;
        for (size_t j = (sizeof buf - 0x14) / 4 + 1; j-- > 0; ) {   /* 4-aligned offsets, highest first */
            size_t i = j * 4;
            if (at + i <= (uintptr_t)rec && !memcmp(buf + i, "NRPD", 4)) { hbss = at + i >= 0x10 ? at + i - 0x10 : at + i; break; }
        }
    }
    if (!hbss) {   /* no magic: the window from 1 MiB before the record */
        fprintf(stderr, "[ssbu] NRPD dump: no NRPD magic in %d KiB readable before %p; dumping from -1 MiB\n", k * 64, (void *)rec);
        hbss = ((uintptr_t)rec & ~(uintptr_t)0xffff) - (1u << 20);
    }
    FILE *f = fopen(path, "wb"); if (!f) return;
    size_t total = 0;
    for (uintptr_t p = hbss; total < (2u << 20) + 0x10000; p += sizeof buf) {
        mach_vm_size_t got = 0;
        if (mach_vm_read_overwrite(mach_task_self(), p, sizeof buf, (mach_vm_address_t)(uintptr_t)buf, &got) != KERN_SUCCESS || !got) break;
        fwrite(buf, 1, got, f); total += got;
    }
    fclose(f);
    fprintf(stderr, "[ssbu] NRPD dump: header at %p, first record at +%#lx, %zu bytes -> %s\n", (void *)hbss, (unsigned long)((uintptr_t)rec - hbss), total, path);
}
/* The framebuffer sizes that follow the screen: every non-square size from 16x8 to 1920x1080 (measured list above plus
   480x240 and 120x62, which the game's own scaled viewports fill, see H). Squares (shadow, reflection, result portraits)
   and the 10x1 / 4x4 helpers keep their size. */
static int screen_shape(double w, double h) {
    return w != h && w >= 16 && h >= 8 && w <= 1920 && h <= 1080;
}
/* H  viewports: the passes draw at viewports stored as float records in the same data, {name, x, y, w, h, 0.0, 1.0,
      u32 +0x20, byte +0x24} (dump of run 459: 306; 1920x1080, 960x540, 1280x720 x109, 640,0,640,720 for the right half
      of the 1280x720 offscreen target, 512x512 shadows ...). main+0x3834fbc makes a nu::ViewportPlug from a record
      (scale 1.0 at +0xd0); its bind (main+0x386d1f0) multiplies the rectangle by that scale. Plugs that the game scales
      (I below) and plugs it never scales both draw into the same scaled targets, so with I making the game's scale 1.0
      at the new size, every record whose x+w by y+h follows the screen (screen_shape) is scaled like the framebuffer
      records (runs 461/462: scaling all of them without I gave 3413x1920 for the game-scaled ones, scaling only some
      left 960x540 viewports in 1280x720 targets). Searched once, in the 1 MiB after the first framebuffer record (they
      lay at +0x61b0 .. +0xad170 of it), readable pages only.
   I  the game's own viewport scale: main+0x3611f40 sets plug scale = screen size / (1920.0, 1080.0) (rodata
      main+0x4471d58 / main+0x44718ac, read by eight other places too) for the plugs it keeps (11 of 14 MainViewport,
      FinalViewport, Blend16Viewport ...: 1.333 at 2560x1440, SSBU_VP_LOG run 465). Its two divisors become the new size:
      the adrp / ldr s1 pairs at main+0x3611f60 / 0x3611f68 and 0x3611f6c / 0x3611f74 turn into mov w10, #<float>;
      fmov s1, w10 (x10 is loaded anew at main+0x3611f90). The other scale, main+0x3618af0 (screen / the float globals
      that B sets, times the dynamic-resolution factor), is 1.0 already. */
static unsigned g_vp_scaled, g_vp_kept;
static void scale_viewports(const uint32_t *rec0) {
    static uint8_t buf[1 << 20];
    uintptr_t from = (uintptr_t)rec0 & ~(uintptr_t)0xffff; size_t len = 0;
    while (len < sizeof buf) {   /* readable 64 KiB pieces, up to the first that is not */
        mach_vm_size_t got = 0;
        if (mach_vm_read_overwrite(mach_task_self(), from + len, 1 << 16, (mach_vm_address_t)(uintptr_t)(buf + len), &got) != KERN_SUCCESS || got != 1 << 16) break;
        len += 1 << 16;
    }
    for (size_t i = 0; i + 0x28 <= len; i += 8) {
        int64_t rel; float f[6]; memcpy(&rel, buf + i, 8); memcpy(f, buf + i + 8, 24);
        if (rel <= 0 || rel >= 0x400 || f[4] != 0.0f || f[5] != 1.0f) continue;
        if (f[0] < 0 || f[1] < 0 || f[2] <= 0 || f[3] <= 0 || f[0] + f[2] > 4096 || f[1] + f[3] > 4096) continue;
        if (f[0] != (float)(int)f[0] || f[1] != (float)(int)f[1] || f[2] != (float)(int)f[2] || f[3] != (float)(int)f[3]) continue;
        size_t k = 0;   /* the name: printable and ended inside the window */
        if (i + rel + 64 > len) continue;
        while (k < 64 && buf[i + rel + k] >= 32 && buf[i + rel + k] < 127) k++;
        if (!k || buf[i + rel + k]) continue;
        if (!screen_shape(f[0] + f[2], f[1] + f[3])) { g_vp_kept++; continue; }
        float *v = (float *)(from + i + 8), sx = (float)g_res_w / 1920.0f, sy = (float)g_res_h / 1080.0f;
        v[0] *= sx; v[1] *= sy; v[2] *= sx; v[3] *= sy; g_vp_scaled++;
        if (getenv("SSBU_RES_LOG") && g_vp_scaled <= 400) fprintf(stderr, "[ssbu] viewport %s %g,%g %gx%g -> %g,%g %gx%g\n", (const char *)buf + i + rel, f[0], f[1], f[2], f[3], v[0], v[1], v[2], v[3]);
    }
    fprintf(stderr, "[ssbu] viewports: %u scaled, %u kept (records after %p)\n", g_vp_scaled, g_vp_kept, (const void *)rec0);
}
static void ssbu_rec_scale(uint32_t *rec) {
    { static int dumped; if (!dumped) { dumped = 1; nrpd_dump(rec); if (strchr(getenv("SSBU_RES_SITES") ? getenv("SSBU_RES_SITES") : "H", 'H')) scale_viewports(rec); } }
    pthread_mutex_lock(&g_rec_lock);
    unsigned i = 0; while (i < g_rec_n && g_rec_seen[i] != rec) i++;
    if (i < g_rec_n || g_rec_n == 512) { pthread_mutex_unlock(&g_rec_lock); if (i == 512) runtime_fail("render size: more than 512 pipeline records"); return; }
    g_rec_seen[g_rec_n++] = rec;
    uint32_t w = rec[2], h = rec[3];
    int screen = screen_shape(w, h);
    if (screen) { rec[2] = (w * g_res_w + 960) / 1920; rec[3] = (h * g_res_h + 540) / 1080; g_rec_scaled++; } else g_rec_kept++;
    pthread_mutex_unlock(&g_rec_lock);
    if (getenv("SSBU_RES_LOG")) fprintf(stderr, "[ssbu] pipeline record %p %ux%u %s %ux%u\n", (void *)rec, w, h, screen ? "->" : "kept", rec[2], rec[3]);
}
/* SSBU_VP_LOG=1 (diagnostic): nu::ViewportPlug's bind (vtable 0x526f6e8 slot +0x10, main+0x386d1f0) logs each plug once:
   name (libc++ string at +0x68), rectangle (+0xa0), kind (+0xc8) and the scale it is multiplied by (+0xd0). */
void *ssbu_vp_orig, *ssbu_vp_log_thunk;
__asm__(".text\n.p2align 2\n.globl _ssbu_vp_shim\n_ssbu_vp_shim:\n"
        "  stp x29, x30, [sp, #-48]!\n  mov x29, sp\n  stp x0, x1, [sp, #16]\n  str x8, [sp, #32]\n"
        "  adrp x16, _ssbu_vp_log_thunk@PAGE\n  ldr x16, [x16, _ssbu_vp_log_thunk@PAGEOFF]\n  blr x16\n"
        "  ldp x0, x1, [sp, #16]\n  ldr x8, [sp, #32]\n  ldp x29, x30, [sp], #48\n"
        "  adrp x16, _ssbu_vp_orig@PAGE\n  ldr x16, [x16, _ssbu_vp_orig@PAGEOFF]\n  br x16\n");
void ssbu_vp_shim(void);
static void ssbu_vp_log(const uint8_t *plug) {
    static struct { const void *p; float rs[6]; } seen[1024]; static unsigned n, lines; static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    float rs[6]; memcpy(rs, plug + 0xa0, 16); memcpy(rs + 4, plug + 0xd0, 8);
    pthread_mutex_lock(&mu); unsigned i = 0; while (i < n && seen[i].p != plug) i++;
    int changed = i == n ? n < 1024 : memcmp(seen[i].rs, rs, sizeof rs) != 0;
    if (changed) { if (i == n) seen[n++].p = plug; memcpy(seen[i].rs, rs, sizeof rs); }
    int say = changed && lines < 800; if (say) lines++;
    pthread_mutex_unlock(&mu);
    if (!say) return;
    char name[64] = ""; uint8_t b0 = plug[0x68];
    if (!(b0 & 1)) { size_t l = b0 >> 1; if (l > 22) l = 22; memcpy(name, plug + 0x69, l); name[l] = 0; }
    else { const char *p; uint64_t l; memcpy(&l, plug + 0x70, 8); memcpy(&p, plug + 0x78, 8); if (l > 63) l = 63; if (p) { memcpy(name, p, l); name[l] = 0; } }
    uint32_t kind; memcpy(&kind, plug + 0xc8, 4);
    extern uint64_t g_frame_pub;
    fprintf(stderr, "[ssbu] viewport plug F%llu %p %s kind %u rect %g,%g %gx%g scale %g x %g\n", (unsigned long long)g_frame_pub, (const void *)plug, name, kind, rs[0], rs[1], rs[2], rs[3], rs[4], rs[5]);
}
static void patch_render_res(Module *m) {
    if (getenv("SSBU_VP_LOG")) {
        uint64_t slot; memcpy(&slot, m->base + 0x526f6f8, 8);
        if (slot != (uint64_t)(uintptr_t)(m->base + 0x386d1f0)) runtime_fail("SSBU_VP_LOG needs the 13.0.2 viewport plug vtable");
        ssbu_vp_orig = m->base + 0x386d1f0; ssbu_vp_log_thunk = runtime_hle_wrap_named((void *)ssbu_vp_log, "ssbu viewport plug log");
        uint64_t shim = (uint64_t)(uintptr_t)ssbu_vp_shim; memcpy(m->base + 0x526f6f8, &shim, 8);
    }
    const char *e = getenv("TOTK_RENDER_RES"); char tail;
    if (!e || !*e || !strcmp(e, "0") || !strcmp(e, "1920x1080")) return;
    unsigned w, h;
    if (sscanf(e, "%ux%u%c", &w, &h, &tail) != 2 || w < 1280 || h < 720 || w > 3840 || h > 2160 || w * 9 != h * 16)
        runtime_fail("TOTK_RENDER_RES must be a 16:9 <w>x<h> between 1280x720 and 3840x2160");
    union { float f; uint32_t u; } fw = {(float)w}, fh = {(float)h};
    if ((fw.u & 0xffff) || (fh.u & 0xffff)) runtime_fail("TOTK_RENDER_RES: width and height must be exact in the upper half of a float (2560x1440 is)");
    enum { MOVZ_W, MOVZ_X, MOVK_X32, MOVZ_W16, CMP_W, STR_W_SP, FMOV_S_W };
    enum { V_W, V_H, V_FW, V_FH, V_SP354, V_SP358 };
    static const struct { char group; uint32_t off, shipped; unsigned kind, reg, val; } site[] = {
        {'A', 0x3743f48, 0xb2190fe8, MOVZ_W, 8, V_W},        /* mov x8, #0x78000000780 -> mov w8, #w */
        {'A', 0x3743f4c, 0x910957e9, STR_W_SP, 8, V_SP354},  /* add x9, sp, #0x255     -> str w8, [sp, #0x354] */
        {'A', 0x3743f5c, 0xf80ff128, STR_W_SP, 8, V_SP358},  /* stur x8, [x9, #0xff]   -> str w8, [sp, #0x358] */
        {'B', 0x3614ad4, 0xd280f008, MOVZ_X, 8, V_W}, {'B', 0x3614ad8, 0xf2c08708, MOVK_X32, 8, V_H},
        {'B', 0x3614b08, 0x52808717, MOVZ_W, 23, V_H}, {'B', 0x3614b0c, 0xf2c0f016, MOVK_X32, 22, V_W},
        {'B', 0x37cb7c4, 0xd280f008, MOVZ_X, 8, V_W}, {'B', 0x37cb7c8, 0xf2c08708, MOVK_X32, 8, V_H},
        {'B', 0x37cb7f8, 0x52808716, MOVZ_W, 22, V_H}, {'B', 0x37cb7fc, 0xf2c0f015, MOVK_X32, 21, V_W},
        {'B', 0x3741444, 0x52808715, MOVZ_W, 21, V_H}, {'B', 0x3741448, 0x32190ff6, MOVZ_W, 22, V_W},
        {'B', 0x374384c, 0xd280f008, MOVZ_X, 8, V_W}, {'B', 0x3743860, 0xf2c08708, MOVK_X32, 8, V_H},
        {'B', 0x37438d4, 0x52a89e09, MOVZ_W16, 9, V_FW}, {'B', 0x37438e0, 0x52a890ea, MOVZ_W16, 10, V_FH},
        {'C', 0x374795c, 0x32190fe9, MOVZ_W, 9, V_W}, {'C', 0x3747968, 0x52808709, MOVZ_W, 9, V_H},
        {'D', 0x363c5c4, 0x711e011f, CMP_W, 8, V_W},
        {'E', 0x378e8a8, 0x32190fe8, MOVZ_W, 8, V_W}, {'E', 0x378e8bc, 0x52808708, MOVZ_W, 8, V_H},
        {'E', 0x36e4cd8, 0x32190fe8, MOVZ_W, 8, V_W}, {'E', 0x36e4cdc, 0x52808709, MOVZ_W, 9, V_H},
        {'E', 0x35b407c, 0xd280f00b, MOVZ_X, 11, V_W}, {'E', 0x35b4080, 0xf2c0870b, MOVK_X32, 11, V_H},
        {'I', 0x3611f60, 0x9000730a, MOVZ_W16, 10, V_FW}, {'I', 0x3611f68, 0xbd4d5941, FMOV_S_W, 1, 10},   /* adrp x10; ldr s1, [x10, #0xd58] */
        {'I', 0x3611f6c, 0x9000730a, MOVZ_W16, 10, V_FH}, {'I', 0x3611f74, 0xbd48ad41, FMOV_S_W, 1, 10},   /* adrp x10; ldr s1, [x10, #0x8ac] */
    };
    const char *groups = getenv("SSBU_RES_SITES"); if (!groups || !*groups) groups = "ABCDEGHIJ";
    static const struct { uint32_t off, shipped[4]; unsigned scratch; void (*shim)(void); } rec_site[] = {
        {0x3821ee0, {0xb9400ac9, 0xb904bbe9, 0xb9400ec9, 0xb904bfe9}, 9, ssbu_rec_shim0},   /* ldr w9,[x22,#8]; str w9,[sp,#0x4b8]; ldr w9,[x22,#0xc]; str w9,[sp,#0x4bc] */
        {0x3822010, {0xb9400a68, 0xb904bbe8, 0xb9400e68, 0xb904bfe8}, 8, ssbu_rec_shim1},   /* the same with x19, w8 */
        {0x38220d0, {0xb9400a69, 0xb904bbe9, 0xb9400e69, 0xb904bfe9}, 9, ssbu_rec_shim2},   /* the same with x19, w9 */
    };
    /* J  the UI's own factor for the screen: three places choose 1.0 when the UI width (main+0x523d480, the screen width)
          is 1920 or the byte main+0x593b8d4 is set, else 0.6667 (rodata main+0x4470ed0, the handheld 1280/1920). At 2560
          that gave 0.6667: the title logo's stencil mask (drawn from the UI's pixel rectangle) covered only the top-left
          quarter, so "SUPER SMASH BROS." ended at x = 1280 (runs 452-468), and a hidden element's empty scissor sat at
          640,360 instead of 1280,720 (title466). The value is computed instead, equal to the shipped one at 1920 and 1280:
          main+0x378ed28 (UI pixel rectangles, scissor and mask): width / 1920; main+0x1534e18 and main+0x153c348 (shader
          constants: rectangle * factor / 1920.0, a coordinate in the allocated buffers): width / the new width. */
    uint32_t hw = fw.u >> 16;
    struct { uint32_t off; unsigned n; uint32_t shipped[9], code[9]; } ui_site[] = {
        {0x378ed28, 7, {0x1e2e1001, 0x711e017f, 0x1a9f17eb, 0x2a0b014a, 0x7200015f, 0xd000670a, 0xbd4ed140},
                       /* scvtf s0, w11; mov w11, #1920.0f; fmov s1, w11; fdiv s0, s0, s1; fmov s1, #1.0; tst w10, #1; nop */
                       {0x1e220160, 0x52a89e0b, 0x1e270161, 0x1e211800, 0x1e2e1001, 0x7200015f, 0xd503201f}},
        {0x1534e18, 9, {J1_X11, 0xbd4ed160, 0x711e015f, J1_X10, 0xbd4d5944, J1_X10, 0x1e2e1001, 0xbd48ad45, 0x1a9f17ea},
                       /* scvtf s0, w10; mov w11, #<w>.0f; fmov s3, w11; (adrp x10; ldr s4); fdiv s0, s0, s3; (fmov s1, #1.0; ldr s5); mov w10, wzr */
                       {0x1e220140, 0x52a0000b | hw << 5, 0x1e270163, J1_X10, 0xbd4d5944, 0x1e231800, 0x1e2e1001, 0xbd48ad45, 0x2a1f03ea}},
        {0x153c348, 9, {J2_X11, 0xbd4ed160, 0x711e015f, J2_X10, 0xbd4d5944, J2_X10, 0x1e2e1001, 0xbd48ad45, 0x1a9f17ea},
                       {0x1e220140, 0x52a0000b | hw << 5, 0x1e270163, J2_X10, 0xbd4d5944, 0x1e231800, 0x1e2e1001, 0xbd48ad45, 0x2a1f03ea}},
    };
    for (size_t i = 0; i < 3; i++)
        if (memcmp(m->base + RES_AT(ui_site[i].off), ui_site[i].shipped, 4 * ui_site[i].n)) {
            fprintf(stderr, "[ssbu] render size: the UI factor at main+%#x is not the " TOTK_GAME_VERSION " code\n", RES_AT(ui_site[i].off));
            runtime_fail("TOTK_RENDER_RES needs the " TOTK_GAME_VERSION " instructions it replaces");
        }
    for (size_t i = 0; i < 3; i++)
        if (memcmp(m->base + RES_AT(rec_site[i].off), rec_site[i].shipped, 16)) {
            fprintf(stderr, "[ssbu] render size: pipeline record copy at main+%#x is not the " TOTK_GAME_VERSION " code\n", RES_AT(rec_site[i].off));
            runtime_fail("TOTK_RENDER_RES needs the " TOTK_GAME_VERSION " instructions it replaces");
        }
    for (size_t i = 0; i < sizeof site / sizeof *site; i++) {
        uint32_t word; memcpy(&word, m->base + RES_AT(site[i].off), 4);
        if (word != site[i].shipped) {
            fprintf(stderr, "[ssbu] render size main+%#x: found %08x expected %08x\n", RES_AT(site[i].off), word, site[i].shipped);
            runtime_fail("TOTK_RENDER_RES needs the " TOTK_GAME_VERSION " instructions it replaces");
        }
    }
    if (strchr(groups, 'G')) {
        ssbu_rec_thunk = runtime_hle_wrap_named((void *)ssbu_rec_scale, "ssbu pipeline record scale");
        for (size_t i = 0; i < 3; i++) {
            uint32_t s = rec_site[i].scratch, code[2] = {0x58000040u | s, 0xd61f0000u | s << 5};   /* ldr xS, #8; br xS */
            uint64_t to = (uint64_t)(uintptr_t)rec_site[i].shim;
            ssbu_rec_back[i] = m->base + RES_AT(rec_site[i].off) + 16;
            memcpy(m->base + RES_AT(rec_site[i].off), code, 8); memcpy(m->base + RES_AT(rec_site[i].off) + 8, &to, 8);
        }
    }
    unsigned n = 0;
    if (strchr(groups, 'J'))
        for (size_t i = 0; i < 3; i++) { memcpy(m->base + RES_AT(ui_site[i].off), ui_site[i].code, 4 * ui_site[i].n); n += ui_site[i].n; }
    for (size_t i = 0; i < sizeof site / sizeof *site; i++) {
        if (!strchr(groups, site[i].group)) continue;
        unsigned v = site[i].kind == FMOV_S_W ? site[i].val : site[i].val == V_W ? w : site[i].val == V_H ? h : site[i].val == V_FW ? fw.u >> 16
                   : site[i].val == V_FH ? fh.u >> 16 : site[i].val == V_SP354 ? 0x354 : 0x358, r = site[i].reg;
        uint32_t word = site[i].kind == MOVZ_W ? 0x52800000u | v << 5 | r : site[i].kind == MOVZ_X ? 0xd2800000u | v << 5 | r
                      : site[i].kind == MOVK_X32 ? 0xf2c00000u | v << 5 | r : site[i].kind == MOVZ_W16 ? 0x52a00000u | v << 5 | r
                      : site[i].kind == CMP_W ? 0x7100001fu | v << 10 | r << 5 : site[i].kind == FMOV_S_W ? 0x1e270000u | v << 5 | r
                      : 0xb90003e0u | (v / 4) << 10 | r;
        memcpy(m->base + RES_AT(site[i].off), &word, 4); n++;
    }
    g_res_w = w; g_res_h = h;
    fprintf(stderr, "[ssbu] docked render size %ux%u (shipped 1920x1080; TOTK_RENDER_RES), groups %s, %u instructions\n", w, h, groups, n);
}

void runtime_game_patches(Module *main_module) {
    g_main_base = main_module->base;
    for (size_t i = 0; i < sizeof probed_gpu_paths / sizeof *probed_gpu_paths; i++) setenv(probed_gpu_paths[i], "1", 0);
    patch_render_res(main_module);
    fprintf(stderr, "[ssbu] game patches: render size %s; probed GPU paths on: %zu\n", g_res_w ? "on" : "off", sizeof probed_gpu_paths / sizeof *probed_gpu_paths);
}

void runtime_frame_step_pin(double ms) { (void)ms; }
/* SSBU_UI_LOG=<present> (diagnostic): at that present, the sizes the UI and the scales read: main+0x523d480 (int w, h),
   main+0x593b8d4 (byte), main+0x5238178 (float x, y, the dynamic-resolution pair), main+0x744701c .. 0x7447028 (floats). */
void runtime_frame_step_update(uint64_t now_ns) {
    (void)now_ns;
    static long at = -2, n; if (at == -2) { const char *e = getenv("SSBU_UI_LOG"); at = e ? atol(e) : -1; }
    if (at < 0 || ++n != at || !g_main_base) return;
    if (RES_SHIFT) { fprintf(stderr, "[ssbu] ui log: its addresses are 13.0.2's, not " TOTK_GAME_VERSION "'s\n"); return; }
    int32_t ui[2]; uint8_t flag; float drs[2], base[4];
    memcpy(ui, g_main_base + 0x523d480, 8); memcpy(&flag, g_main_base + 0x593b8d4, 1); memcpy(drs, g_main_base + 0x5238178, 8); memcpy(base, g_main_base + 0x744701c, 16);
    fprintf(stderr, "[ssbu] ui log at present %ld: ui size %dx%d, flag 0x593b8d4 %u, drs %g x %g, floats 0x744701c.. %g %g %g %g\n", n, ui[0], ui[1], flag, drs[0], drs[1], base[0], base[1], base[2], base[3]);
}
int runtime_output_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
uint64_t runtime_output_res_extra_bytes(void) { return 0; }
uint64_t runtime_output_size_current(void) { return g_res_w ? (uint64_t)g_res_h << 32 | g_res_w : (uint64_t)1080 << 32 | 1920; }
int runtime_output_res_toggle(void) { return 0; }
int runtime_render_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }   /* no scene size override for the heaps (romfs.c) */
uint64_t runtime_render_pool_extra(void) { return 0; }
const char *runtime_picture_name(void) { return NULL; }   /* the shared wording for key 3 */
const char *runtime_interp_name(void) { return NULL; }    /* the shared wording for key 2 */

/* Key 3 (runtime/input.c): MetalFX upscales the finished picture to the window, on / off (Mario's key 3 without a bigger
   render size: it works at the output stage only, so it needs nothing from the game). */
int runtime_output_mode_cycle(void) {
    extern int mfxup_enabled(void);
    extern void dm_gfx_set_flag(const char *name, int value);
    int next = !mfxup_enabled();
    dm_gfx_set_flag("mfx_output", next);
    dm_gfx_set_flag("mfx_upscale", next);
    fprintf(stderr, "[ssbu] key 3: %s\n", next ? "MetalFX upscales the picture to the window" : "MetalFX off");
    return 1;
}

/* Key 4 (picture shape) needs the game's camera projection; not found for Smash yet, so the panel shows it unavailable. */
int runtime_aspect_toggle(void) { return 0; }
int runtime_aspect_step(void) { return -1; }
void runtime_aspect_view(double w, double h) { (void)w; (void)h; }
float runtime_aspect_now(void) { return 0; }
#elif defined(GAME_TMNT)
#include "game_patches.h"
#include <stdint.h>

/* TMNT has no verified game-address patches. Never apply another title's
 * instruction or vtable edits to its main module. */
void runtime_game_patches(Module *main_module) { (void)main_module; }
void runtime_frame_step_pin(double ms) { (void)ms; }
void runtime_frame_step_update(uint64_t now_ns) { (void)now_ns; }
int runtime_output_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
uint64_t runtime_output_res_extra_bytes(void) { return 0; }
uint64_t runtime_output_size_current(void) { return (uint64_t)1080 << 32 | 1920; }
int runtime_output_res_toggle(void) { return 0; }
int runtime_render_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
uint64_t runtime_render_pool_extra(void) { return 0; }
const char *runtime_picture_name(void) { return 0; }
const char *runtime_interp_name(void) { return 0; }
int runtime_output_mode_cycle(void) { return 0; }
int runtime_aspect_toggle(void) { return 0; }
int runtime_aspect_step(void) { return -1; }
void runtime_aspect_view(double w, double h) { (void)w; (void)h; }
float runtime_aspect_now(void) { return 0; }
#else
#if defined(GAME_BY3)
#include "game_patches.h"
#include <libkern/OSCacheControl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Bayonetta 3: the player's 1.2.0 exefs patches (60 fps, 900p, LOD, film grain), applied to main after relocation and
   before its text is sealed. scripts/prepare_patches.py turns each .pchtxt into patches/<slug>.tsv ("offset new orig",
   hex), already checked against the original image and the rewrite; here every site is checked again against the loaded
   bytes, and a mismatch stops the start (a wrong version or a rewritten word must never be patched).
   BY3_PATCHES=<slug>,<slug>,... picks them (the launcher sets it from the settings; unset or empty: none). */
static int hexbytes(const char *s, uint8_t *out, size_t cap, size_t *n) {
    size_t k = 0;
    for (; s[0] && s[1] && s[0] != '\t' && s[0] != '\n'; s += 2) {
        unsigned v; if (k == cap || sscanf(s, "%2x", &v) != 1) return 0;
        out[k++] = (uint8_t)v;
    }
    *n = k; return k > 0;
}
static void apply_file(Module *m, const char *slug) {
    char path[512]; snprintf(path, sizeof path, "patches/%s.tsv", slug);
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "[by3] patch %s: %s missing (scripts/prepare_patches.py)\n", slug, path); runtime_fail("game patch table missing"); }
    char line[4096]; unsigned applied = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        uint64_t off = strtoull(line, NULL, 0); char *a = strchr(line, '\t'), *b = a ? strchr(a + 1, '\t') : NULL;
        uint8_t now[1024], was[1024]; size_t nn, nw;
        if (!a || !b || !hexbytes(a + 1, now, sizeof now, &nn) || !hexbytes(b + 1, was, sizeof was, &nw) || nn != nw)
            runtime_fail("malformed game patch table");
        if (off + nn > m->text_end && off < m->ro_off) runtime_fail("game patch in the rewrite area");
        if (off + nn > m->file_size) runtime_fail("game patch beyond main");
        if (memcmp(m->base + off, was, nw)) { fprintf(stderr, "[by3] patch %s at main+%#llx: original bytes differ\n", slug, (unsigned long long)off); runtime_fail("game patch does not match this game version"); }
        memcpy(m->base + off, now, nn); sys_icache_invalidate(m->base + off, nn); applied++;
    }
    fclose(f);
    fprintf(stderr, "[by3] game patch %s: %u sites\n", slug, applied);
}
void runtime_game_patches(Module *main_module) {
    const char *list = getenv("BY3_PATCHES");
    if (!list || !*list) { fprintf(stderr, "[by3] game patches: none (BY3_PATCHES)\n"); return; }
    char buf[1024]; snprintf(buf, sizeof buf, "%s", list);
    for (char *save = NULL, *s = strtok_r(buf, ",", &save); s; s = strtok_r(NULL, ",", &save)) {
        for (const char *c = s; *c; c++) if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '-')) runtime_fail("BY3_PATCHES: bad patch name");
        apply_file(main_module, s);
    }
}

/* The TotK host hooks the shared graphics layer and the input keys call keep their names and answer "off". */
void runtime_frame_step_pin(double ms) { (void)ms; }
void runtime_frame_step_update(uint64_t now_ns) { (void)now_ns; }
int runtime_output_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
uint64_t runtime_output_res_extra_bytes(void) { return 0; }
uint64_t runtime_output_size_current(void) { return (uint64_t)1080 << 32 | 1920; }
int runtime_output_res_toggle(void) { return 0; }
int runtime_output_mode_cycle(void) { return 0; }
int runtime_aspect_toggle(void) { return 0; }
float runtime_aspect_now(void) { return 0; }
#elif defined(GAME_ALC)
#include "game_patches.h"
#include <libkern/OSCacheControl.h>
#include <mach/mach_init.h>
#include <mach/mach_vm.h>
#include <string.h>
#include <errno.h>
#include <sys/mman.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Astral Chain: the player's 1.0.1 exefs patches (60 fps, 900p, LOD, film grain), applied to main after relocation and
   before its text is sealed. scripts/prepare_patches.py turns each .pchtxt into patches/<slug>.tsv ("offset new orig",
   hex), already checked against the original image and the rewrite; here every site is checked again against the loaded
   bytes, and a mismatch stops the start (a wrong version or a rewritten word must never be patched).
   ALC_PATCHES=<slug>,<slug>,... picks them (the launcher sets it from the settings; unset or empty: none). */
/* The logic-step floor of the 60 FPS patch adapts to the actual present pace. The floor exists so the logic
   advances a whole 30-fps step when a frame's work is less than one: at a 60 fps pace that is 0.5 (half a step
   per 16.7 ms frame — the whole point of the patch), but the pace can legitimately be 30 fps — the interp "30+30"
   mode paces presents at exactly 1/30 s, and an interval of 2 does the same without the patch — while a frame's
   measured work stays ~17 ms (present waits are not counted). A constant 0.5 floor then halves the game speed
   (the "slow motion" a player gets when dropping to 30). The graphics layer reports each present's gap; the floor
   is rewritten in place (the loader's text is RX, so it takes an mprotect round trip) to gap/16.7*0.5, quantized
   to a quarter step. At every pace this equals the stock behaviour: 0.5 at 60, 1.0 at 30, 1.5 at 20. */
static const struct { float floor; uint32_t fmov, movw; } STEP_FLOORS[] = {
    {0.50f, 0x1E2C1001u, 0x52A7E008u},   // fmov s1, #0.5        | mov w8, #0x3f000000
    {0.75f, 0x1E2D1001u, 0x52A7E808u},   // fmov s1, #0.75       | mov w8, #0x3f400000
    {1.00f, 0x1E2E1001u, 0x52A7F008u},   // fmov s1, #1.0        | mov w8, #0x3f800000
    {1.25f, 0x1E2E9001u, 0x52A7F408u},   // fmov s1, #1.25       | mov w8, #0x3fa00000
    {1.50f, 0x1E2F1001u, 0x52A7F808u},   // fmov s1, #1.5        | mov w8, #0x3fc00000
    {1.75f, 0x1E2F9001u, 0x52A7FC08u},   // fmov s1, #1.75       | mov w8, #0x3fe00000
    {2.00f, 0x1E201001u, 0x52A80008u},   // fmov s1, #2.0        | mov w8, #0x40000000
};
#define STEP_FLOOR_SITES 3
static const uint32_t STEP_FLOOR_AT[STEP_FLOOR_SITES] = {0x91dc94, 0x91dca0, 0x91dcac};
static const uint32_t STEP_FLOOR_WAS[STEP_FLOOR_SITES] = {0x1e2c1001u, 0x1e2c1001u, 0x52a7e008u};   // the patch's 0.5
static int step_floor_live;              // the 60 fps patch applied and the sites still read the patch words
static float step_floor_now = 0.5f;
static Module *patched_main;
static int floor_index(float floor) {
    for (int i = 0; i < (int)(sizeof STEP_FLOORS / sizeof *STEP_FLOORS); i++) if (STEP_FLOORS[i].floor == floor) return i;
    return -1;
}
static void set_step_floor(float floor) {
    if (!patched_main || !step_floor_live) return;
    int best = floor_index(floor), ci = floor_index(step_floor_now);
    if (best < 0 || best == ci) return;
    uintptr_t lo = (uintptr_t)patched_main->base + (STEP_FLOOR_AT[0] & ~0xfffull);
    for (int i = 0; i < STEP_FLOOR_SITES; i++) {
        uint32_t w = *(uint32_t *)((uintptr_t)patched_main->base + STEP_FLOOR_AT[i]);
        uint32_t cur = i == 2 ? STEP_FLOORS[ci].movw : STEP_FLOORS[ci].fmov;
        uint32_t neww = i == 2 ? STEP_FLOORS[best].movw : STEP_FLOORS[best].fmov;
        if (w != cur && w != neww && w != STEP_FLOOR_WAS[i])
            { fprintf(stderr, "[alc] step floor main+%#x reads %08x, not a known floor word; leaving it\n", STEP_FLOOR_AT[i], w); return; }
    }
    /* mprotect reports EINVAL across the loader's sub-mappings; the Mach call handles the same range fine. Keep EXECUTE:
       the game's own timer thread runs inside this page every frame, and a page without execute faults on its next
       instruction fetch (a real crash seen as an instruction abort at main+0x91dbb0). The stores are aligned 32-bit
       writes, so a thread running between them only ever sees one of the two floors, never a torn instruction. */
    if (mach_vm_protect(mach_task_self(), (mach_vm_address_t)lo, 0x2000, FALSE, VM_PROT_READ | VM_PROT_WRITE | 0x04)) {
        fprintf(stderr, "[alc] step floor: raising the text to RW failed\n");
        return;
    }
    for (int i = 0; i < STEP_FLOOR_SITES; i++) {
        uint32_t w = i == 2 ? STEP_FLOORS[best].movw : STEP_FLOORS[best].fmov;
        *(uint32_t *)((uintptr_t)patched_main->base + STEP_FLOOR_AT[i]) = w;
        sys_icache_invalidate((void *)((uintptr_t)patched_main->base + STEP_FLOOR_AT[i]), 4);
    }
    mach_vm_protect(mach_task_self(), (mach_vm_address_t)lo, 0x2000, FALSE, VM_PROT_READ | 0x04);   // VM_PROT_EXEC
    step_floor_now = STEP_FLOORS[best].floor;
    fprintf(stderr, "[alc] step floor -> %.2f (present pace changed; logic speed follows the pace, not the work time)\n", step_floor_now);
}
void runtime_game_patches_note_present_gap(float ms) {
    if (!step_floor_live) return;
    static float hist[32]; static int n, at;   // the pace is the median gap: one loading hitch must not move it
    if (ms > 60.0f) return;                    // loading frames are not a pace
    hist[at % 32] = ms; at++; if (n < 32) n++;
    if (n < 12) return;
    float v[32];
    for (int i = 0; i < n; i++) v[i] = hist[(at - n + i) % 32];
    for (int i = 1; i < n; i++) { float x = v[i]; int j = i - 1; while (j >= 0 && v[j] > x) { v[j + 1] = v[j]; j--; } v[j + 1] = x; }
    float med = n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2;
    float floor = med / 16.667f * 0.5f;
    floor = floor < 0.5f ? 0.5f : floor > 2.0f ? 2.0f : floor;
    float q = roundf(floor * 4.0f) / 4.0f;
    if (fabsf(q - step_floor_now) >= 0.125f) set_step_floor(q);
}

static int hexbytes(const char *s, uint8_t *out, size_t cap, size_t *n) {
    size_t k = 0;
    for (; s[0] && s[1] && s[0] != '\t' && s[0] != '\n'; s += 2) {
        unsigned v; if (k == cap || sscanf(s, "%2x", &v) != 1) return 0;
        out[k++] = (uint8_t)v;
    }
    *n = k; return k > 0;
}
static void apply_file(Module *m, const char *slug) {
    char path[512]; snprintf(path, sizeof path, "patches/%s.tsv", slug);
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "[alc] patch %s: %s missing (scripts/prepare_patches.py)\n", slug, path); runtime_fail("game patch table missing"); }
    char line[4096]; unsigned applied = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        uint64_t off = strtoull(line, NULL, 0); char *a = strchr(line, '\t'), *b = a ? strchr(a + 1, '\t') : NULL;
        uint8_t now[1024], was[1024]; size_t nn, nw;
        if (!a || !b || !hexbytes(a + 1, now, sizeof now, &nn) || !hexbytes(b + 1, was, sizeof was, &nw) || nn != nw)
            runtime_fail("malformed game patch table");
        /* Patches live in .text, or entirely inside the assembler padding between .text and .rodata —
           original dead bytes, mapped r-x with the text (the 60 FPS whole-tick cave lives there). */
        if (off + nn > m->text_end && !(off >= m->text_end && off + nn <= m->ro_off))
            runtime_fail("game patch in the rewrite area");
        if (off + nn > m->file_size) runtime_fail("game patch beyond main");
        if (memcmp(m->base + off, was, nw)) { fprintf(stderr, "[alc] patch %s at main+%#llx: original bytes differ\n", slug, (unsigned long long)off); runtime_fail("game patch does not match this game version"); }
        memcpy(m->base + off, now, nn); sys_icache_invalidate(m->base + off, nn); applied++;
    }
    fclose(f);
    fprintf(stderr, "[alc] game patch %s: %u sites\n", slug, applied);
}
void runtime_game_patches(Module *main_module) {
    patched_main = main_module;
    const char *list = getenv("ALC_PATCHES");
    if (!list || !*list) { fprintf(stderr, "[alc] game patches: none (ALC_PATCHES)\n"); return; }
    char buf[1024]; snprintf(buf, sizeof buf, "%s", list);
    for (char *save = NULL, *s = strtok_r(buf, ",", &save); s; s = strtok_r(NULL, ",", &save)) {
        for (const char *c = s; *c; c++) if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '-')) runtime_fail("ALC_PATCHES: bad patch name");
        apply_file(main_module, s);
    }
    /* the step-floor sites exist only with the 60 fps patch: all three still read the patch words? */
    step_floor_live = 1;
    for (int i = 0; i < STEP_FLOOR_SITES; i++)
        if (*(uint32_t *)((uintptr_t)main_module->base + STEP_FLOOR_AT[i]) != STEP_FLOOR_WAS[i]) step_floor_live = 0;
    if (step_floor_live) fprintf(stderr, "[alc] adaptive step floor armed (0.5 at a 60 fps pace, 1.0 at 30, 1.5 at 20)\n");
}

/* The TotK tree's settings panel and its picture controls: Astral Chain offers the MetalFX output upscale (key 3) and
   the HUD, not TotK's aspect / output-mode / render-resolution modes, so those answer "not offered" here. The panel's
   rows are built from what exists (the launcher's presets remain the place for resolution). */
int runtime_render_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
int runtime_output_mode(void) { return 0; }   /* OUTPUT_MODE_OFF: the launcher owns resolution */
int runtime_output_modes(void) { return 0; }
int runtime_output_mode_set(int mode) { (void)mode; return 0; }
int runtime_output_native(int mode, unsigned *w, unsigned *h) { (void)mode; (void)w; (void)h; return 0; }
int runtime_aspect_set_ratio(float r) { (void)r; return 0; }
float runtime_aspect_ratio(void) { return 0; }
float runtime_aspect_start(void) { return 0; }
void runtime_aspect_view(double w, double h) { (void)w; (void)h; }
void runtime_audio_hold(int on) { (void)on; }
void runtime_audio_output_restart(int recreate) { (void)recreate; }
int runtime_phone_fps(void) { return 60; }
void runtime_phone_fps_set(int fps) { (void)fps; }

/* The TotK host hooks the shared graphics layer and the input keys call keep their names and answer "off". */
void runtime_frame_step_pin(double ms) { (void)ms; }
void runtime_frame_step_update(uint64_t now_ns) { (void)now_ns; }
int runtime_output_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
uint64_t runtime_output_res_extra_bytes(void) { return 0; }
uint64_t runtime_output_size_current(void) { return (uint64_t)1080 << 32 | 1920; }
int runtime_output_res_toggle(void) { return 0; }
/* Key 3 cycles the MetalFX output upscale (the present stage that sharpens into windows and full-screen draws larger
   than the game's 1600x900 canvas). Astral Chain has no TotK 2K modes behind it; in a 1:1 window both states look the
   same, the switch shows once the window or the full-screen draw exceeds the canvas. */
extern int mfxup_enabled(void);
extern void mfxup_set(int on);
extern int mfxup_output_enabled(void);
extern void mfxup_output_set(int on);
int runtime_output_mode_cycle(void) {
    /* The scaler has a master switch (TOTK_MFX_UPSCALE) AND an output-stage switch; without the master the key
       would flip the second one against a closed first and nothing would change. Flip both. */
    int on = !mfxup_output_enabled();
    mfxup_set(on);
    mfxup_output_set(on);
    fprintf(stderr, "[alc] key 3: MetalFX output upscale %s\n", on ? "on" : "off");
    return 1;
}
int runtime_aspect_toggle(void) { return 0; }
float runtime_aspect_now(void) { return 0; }
#elif defined(GAME_DREAD)
#include "game_patches.h"
#include <stdint.h>

/* Metroid Dread 2.1.0 has no game-code patches yet. One would be checked against the original instruction words before
   it is written, as TotK's and Bayonetta 3's are. */
void runtime_game_patches(Module *main_module) { (void)main_module; }

/* The TotK host hooks the shared graphics layer and the input keys call keep their names and answer "off". */
void runtime_frame_step_pin(double ms) { (void)ms; }
void runtime_frame_step_update(uint64_t now_ns) { (void)now_ns; }
int runtime_output_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
uint64_t runtime_output_res_extra_bytes(void) { return 0; }
uint64_t runtime_output_size_current(void) { return (uint64_t)1080 << 32 | 1920; }
int runtime_output_res_toggle(void) { return 0; }
int runtime_output_mode_cycle(void) { return 0; }
int runtime_aspect_toggle(void) { return 0; }
float runtime_aspect_now(void) { return 0; }
#elif defined(GAME_EOW)
#include "game_patches.h"
#include <libkern/OSCacheControl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Echoes of Wisdom: the player's 1.1.0 exefs patches (none prepared yet; mechanism from games/by3), applied to main after relocation and
   before its text is sealed. scripts/prepare_patches.py turns each .pchtxt into patches/<slug>.tsv ("offset new orig",
   hex), already checked against the original image and the rewrite; here every site is checked again against the loaded
   bytes, and a mismatch stops the start (a wrong version or a rewritten word must never be patched).
   EOW_PATCHES=<slug>,<slug>,... picks them (the launcher sets it from the settings; unset or empty: none). */
static int hexbytes(const char *s, uint8_t *out, size_t cap, size_t *n) {
    size_t k = 0;
    for (; s[0] && s[1] && s[0] != '\t' && s[0] != '\n'; s += 2) {
        unsigned v; if (k == cap || sscanf(s, "%2x", &v) != 1) return 0;
        out[k++] = (uint8_t)v;
    }
    *n = k; return k > 0;
}
static void apply_file(Module *m, const char *slug) {
    char path[512]; snprintf(path, sizeof path, "patches/%s.tsv", slug);
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "[eow] patch %s: %s missing (scripts/prepare_patches.py)\n", slug, path); runtime_fail("game patch table missing"); }
    char line[4096]; unsigned applied = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        uint64_t off = strtoull(line, NULL, 0); char *a = strchr(line, '\t'), *b = a ? strchr(a + 1, '\t') : NULL;
        uint8_t now[1024], was[1024]; size_t nn, nw;
        if (!a || !b || !hexbytes(a + 1, now, sizeof now, &nn) || !hexbytes(b + 1, was, sizeof was, &nw) || nn != nw)
            runtime_fail("malformed game patch table");
        if (off + nn > m->text_end && off < m->ro_off) runtime_fail("game patch in the rewrite area");
        if (off + nn > m->file_size) runtime_fail("game patch beyond main");
        if (memcmp(m->base + off, was, nw)) { fprintf(stderr, "[eow] patch %s at main+%#llx: original bytes differ\n", slug, (unsigned long long)off); runtime_fail("game patch does not match this game version"); }
        memcpy(m->base + off, now, nn); sys_icache_invalidate(m->base + off, nn); applied++;
    }
    fclose(f);
    fprintf(stderr, "[eow] game patch %s: %u sites\n", slug, applied);
}
void runtime_game_patches(Module *main_module) {
    const char *list = getenv("EOW_PATCHES");
    if (!list || !*list) { fprintf(stderr, "[eow] game patches: none (EOW_PATCHES)\n"); return; }
    char buf[1024]; snprintf(buf, sizeof buf, "%s", list);
    for (char *save = NULL, *s = strtok_r(buf, ",", &save); s; s = strtok_r(NULL, ",", &save)) {
        for (const char *c = s; *c; c++) if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '-')) runtime_fail("EOW_PATCHES: bad patch name");
        apply_file(main_module, s);
    }
}

/* The TotK host hooks the shared graphics layer calls keep their names and answer "off" (keys 2-4, which called the
   output and aspect ones, are gone: the settings panel replaced them). */
void runtime_frame_step_pin(double ms) { (void)ms; }
void runtime_frame_step_update(uint64_t now_ns) { (void)now_ns; }
int runtime_output_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
uint64_t runtime_output_res_extra_bytes(void) { return 0; }
int runtime_output_res_toggle(void) { return 0; }
float runtime_aspect_now(void) { return 0; }
#elif defined(GAME_XCX)
#include "game_patches.h"
#include "game_version.h"
#include "movie_host.h"
#include <TargetConditionals.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Independent native adaptation of jmars125/xcx-recomp (MIT),
   feb125c975924331da8ca5365f39d7a6548d6eed: recomp/patches-upd.txt and
   runtime/frame_rate.c. See third_party/COPIES.md. These are 2.0.0 sites,
   checked against the already hash-verified loaded image before ANY write.
   No generated image on disk is modified. The unsafe getter/mode patches
   from the reference are deliberately excluded. */
typedef struct { uint32_t offset, original; unsigned count; uint32_t words[4]; } Site;
/* A word below 32 encodes ADRP xN to the private timing page. */
static const Site sites[] = {
 {0x13db540,0x52800040,1,{0x52800020}},
 {0x13baa34,0x72a79108,2,{8,0xb9404108}},
 {0x13a9af4,0x1e210800,2,{8,0xbd404900}},
 {0xa1f05c,0x1e27d001,2,{9,0xbd404521}},
 {0x56d40,0x72a7a108,2,{8,0xb9404108}},
 {0x1e28e0,0x1e204100,3,{9,0xbd404d20,0x1e200900}},
 {0x1e291c,0x1e204100,3,{9,0xbd404d20,0x1e200900}},
 {0xeb408,0x1e204100,3,{9,0xbd404d20,0x1e200900}},
 {0x5c6284,0x1e213800,4,{8,0xbd404d02,0x1e220821,0x1e213800}},
 {0xab700,0xbd40b6a8,4,{8,0xbd40b6a8,0xbd404d10,0x1e300908}},
 {0xe5e8c,0x1e280800,4,{0,0xbd404c01,0x1e280800,0x1e210800}},
 {0xe5860,0x1e214000,4,{8,0xbd404d01,0x1e214000,0x1e210800}},
 {0xe5eec,0x1e3e1001,2,{8,0xbd404d01}},
 {0xe5ef0,0x1e212800,1,{0x1e213800}},
 {0x23efe8,0x5286f7a8,1,{8}},
 {0x23efec,0x72b6b0c8,1,{0xd503201f}},
 {0x23eff8,0x1e270101,1,{0xbd404101}},
 {0x23effc,0x1e212800,1,{0x1e213800}},
 {0x927e4c,0x1e201821,4,{9,0xbd404121,0x1e220003,0x1e230821}},
 {0x927e50,0x1e201840,1,{0x1e210840}},
 {0xa1116c,0xbd489501,4,{0xbd489501,11,0xbd404d65,0x1e250821}},
 {0xa11180,0xbd489501,4,{0xbd489501,11,0xbd404d65,0x1e250821}},
 {0xa1126c,0xbd489500,4,{0xbd489500,8,0xbd404d02,0x1e220800}}
};
static _Atomic uint32_t *timing;
static uint8_t *game;
static unsigned limit, sample_count, sample_next;
static int was_cut, trace;
static uint64_t last_ns, trace_start, trace_frames;
static double samples[5], trace_steps;

static uint32_t branch(uint64_t from, uint64_t to) {
 int64_t delta=(int64_t)to-(int64_t)from;
 if((delta&3)||delta<-(1LL<<27)||delta>=(1LL<<27))runtime_fail("XCX timing branch range");
 return 0x14000000|((uint32_t)(delta>>2)&0x3ffffff);
}
static uint32_t page(unsigned reg, uint64_t from, uint64_t to) {
 int64_t delta=(int64_t)(to>>12)-(int64_t)(from>>12);
 if(delta<-(1LL<<20)||delta>=(1LL<<20))runtime_fail("XCX timing page range");
 uint32_t imm=(uint32_t)delta&0x1fffff;
 return 0x90000000|((imm&3)<<29)|((imm>>2)<<5)|reg;
}
static void store_float(unsigned i, float f) {
 uint32_t bits;memcpy(&bits,&f,4);atomic_store_explicit(timing+i,bits,memory_order_release);
}
static void clock_store(double seconds, int cut) {
 store_float(0,(float)(cut?1.0/60:seconds));
 store_float(1,(float)(cut?60:1/seconds));
 store_float(2,(float)(cut?1.0/30:1.0/limit));
 store_float(3,(float)(cut?1:30*seconds));
}
void runtime_game_patches(Module *main_module) {
 const char *e=getenv("XCX_FPS_LIMIT");
 if(!e||!strcmp(e,"30")) { fprintf(stderr,"[xcx] timing: original 30 FPS\n");return; }
 if(strcmp(e,"60")&&strcmp(e,"120"))runtime_fail("XCX_FPS_LIMIT: use 30, 60 or 120");
#if TARGET_OS_IPHONE
 runtime_fail("XCX timing experiment needs macOS");
#endif
 if(strcmp(TOTK_GAME_VERSION,"2.0.0"))runtime_fail("XCX timing experiment needs verified 2.0.0");
 const char *hz=getenv("DM_PRESENT_HZ"),*itv=getenv("DM_PRESENT_INTERVAL"),*mfx=getenv("TOTK_MFX");
 if((hz&&strcmp(hz,e))||(itv&&strcmp(itv,"game"))||(mfx&&strcmp(mfx,"0")))
  runtime_fail("XCX timing experiment conflicts with present pacing or interpolation");
 Module *m=main_module;
 if(strcmp(m->name,"main")||m->text_end!=0x1735050||m->ro_off!=0x1736000||
    m->file_size>SIZE_MAX-0x7fff)runtime_fail("XCX timing image layout");
 size_t data=(m->file_size+0x3fff)&~(size_t)0x3fff;
 if(m->file_size<m->ro_off||m->size<data+0x4000||((uintptr_t)m->base&0x3fff))runtime_fail("XCX timing private page");
 size_t cave=(m->text_end+15)&~(size_t)15,used=0;
 /* Prepare every word and branch in a local plan first. A late mismatch must
    leave all earlier sites, the cave and the timing page untouched. */
 uint32_t replacement[sizeof sites/sizeof *sites], cave_words[128];
 for(size_t i=m->text_end;i<m->ro_off;i++)if(m->base[i])runtime_fail("XCX timing cave is occupied");
 for(size_t i=0;i<sizeof sites/sizeof *sites;i++) {
  const Site *s=sites+i;uint32_t original;memcpy(&original,m->base+s->offset,4);
  if(original!=s->original)runtime_fail("XCX timing original instruction mismatch");
  int trampoline=s->count>1;
  uint64_t pc=(uintptr_t)m->base+(trampoline?cave+used*4:s->offset);
  replacement[i]=trampoline?branch((uintptr_t)m->base+s->offset,pc):s->words[0];
  for(unsigned j=0;j<s->count;j++) {
   uint32_t w=s->words[j];if(w<32)w=page(w,pc+j*4,(uintptr_t)m->base+data);
   if(trampoline) { if(used>=127)runtime_fail("XCX timing cave plan full");cave_words[used++]=w; }
   else replacement[i]=w;
  }
  if(trampoline)cave_words[used++]=branch(pc+s->count*4,(uintptr_t)m->base+s->offset+4);
 }
 if(cave+used*4>m->ro_off)runtime_fail("XCX timing cave too small");
 if(setenv("DM_PRESENT_HZ",e,1)||setenv("TOTK_UNCAPPED","0",1))runtime_fail("XCX timing pacing environment");
 memcpy(m->base+cave,cave_words,used*4);
 for(size_t i=0;i<sizeof sites/sizeof *sites;i++)memcpy(m->base+sites[i].offset,replacement+i,4);
 limit=(unsigned)strtoul(e,NULL,10);game=m->base;
 timing=(_Atomic uint32_t *)(m->base+data+0x40);clock_store(1.0/limit,0);
 const char *t=getenv("XCX_FPS_TRACE");trace=t&&!strcmp(t,"1");
 fprintf(stderr,"[xcx] experimental %u FPS: 23 checked timing sites, camera/battle/menu/sky steps, cutscenes 30 FPS\n",limit);
}

/* The existing present hook runs on the guest's presenting thread. Aligned
   whole-word stores match the game's scalar loads; the private page remains
   writable after text is sealed. Long loading gaps restart the average. */
void runtime_frame_step_pin(double ms) { (void)ms; }
void runtime_frame_step_update(uint64_t now_ns) {
 if(!timing)return;
 uint32_t event=__atomic_load_n((uint32_t *)(game+0x1fefaf4),__ATOMIC_ACQUIRE);
 int cut=event>=2||movie_host_playing();
 double seconds=1.0/limit;
 if(last_ns&&now_ns>last_ns) {
  double delta=(now_ns-last_ns)/1e9;
  if(delta<0.25&&cut==was_cut) {
   if(delta>1.0/15)delta=1.0/15;
   if(delta<0.001)delta=0.001;
   samples[sample_next]=delta;sample_next=(sample_next+1)%5;
   if(sample_count<5)sample_count++;
   seconds=0;for(unsigned i=0;i<sample_count;i++)seconds+=samples[i];seconds/=sample_count;
  } else sample_count=sample_next=0;
 }
 __atomic_store_n((uint32_t *)(game+0x1d943a0),cut?2:1,__ATOMIC_RELEASE);
 clock_store(seconds,cut);was_cut=cut;last_ns=now_ns;
 if(trace) {
  if(!trace_start)trace_start=now_ns;
  else { trace_frames++;trace_steps+=cut?1.0/30:seconds; }
  if(trace_frames>=120) {
   double wall=(now_ns-trace_start)/1e9;
   fprintf(stderr,"[xcx-fps] cap=%u rendered=%.2f step/wall=%.3f cut=%d\n",limit,trace_frames/wall,trace_steps/wall,cut);
   trace_start=now_ns;trace_frames=0;trace_steps=0;
  }
 }
}
int runtime_output_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
uint64_t runtime_output_res_extra_bytes(void) { return 0; }
uint64_t runtime_output_size_current(void) { return (uint64_t)1080 << 32 | 1920; }
int runtime_output_res_toggle(void) { return 0; }
int runtime_output_mode_cycle(void) { return 0; }
int runtime_aspect_toggle(void) { return 0; }
float runtime_aspect_now(void) { return 0; }
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
#if defined(GAME_ODYSSEY)
#elif defined(GAME_MK8DX)
/* Mario Kart 8 Deluxe 4.0.1: game-code patches and the picture keys' game side.

   The bring-up runs the game as shipped: no patch is applied to main until one is verified (each site checked against the
   original instruction word first, as CONTRIBUTING.md asks, and recorded in CHANGELOG.md). Odyssey's render size (key 3)
   and camera aspect ratio (key 4) patches are that game's own addresses, so they are not carried over: key 3 is MetalFX on /
   off for the output, key 4 is unavailable, the docked picture is the game's own 1920x1080. */
#else
/* Persona 5 Royal 1.0.2: game-code patches and the picture keys' game side (games/rdr's, with no patch).

   The bring-up runs the game as shipped: no patch is applied to main until one is verified (each site checked against the
   original instruction word first, as CONTRIBUTING.md asks, and recorded in CHANGELOG.md). Odyssey's render size (key 3)
   and camera aspect ratio (key 4) patches are that game's own addresses, so they are not carried over: key 3 is MetalFX on /
   off for the output, key 4 is unavailable, the docked picture is the game's own 1920x1080. */
#endif
#endif
#include "game_patches.h"
#if defined(GAME_ACNH)
#define ASPECT_CHANGED_HOOK   /* runtime_aspect_changed below: cameras here take their ratio only when made */
#include "aspect_patch.h"   /* shared/runtime: the picture in the screen's shape, as the Zelda ports' */
#include "game_version.h"
#include "world_survey.h"
#include <math.h>
#elif defined(GAME_KIRBY)
#include "world_survey.h"
#include <CoreFoundation/CoreFoundation.h>
#include <stdint.h>
#else
#if defined(GAME_ODYSSEY)
#include "../third_party/d2r_gfx/gfx/nvn/odyssey_graphics.h"
#endif
#include "game_version.h"
#if defined(GAME_ODYSSEY)
#include "totk_ui_lang.h"
#include <TargetConditionals.h>
#include <stdatomic.h>
#include <stdint.h>
#endif
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(GAME_ACNH)
#include <stdatomic.h>
#include <TargetConditionals.h>
#include <unistd.h>
#elif defined(GAME_KIRBY)
#include <sys/mman.h>
#endif

#if defined(GAME_ACNH)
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

#include "acnh_physics_ready.h"
static void acnh_physics_install(Module *m) {
    if (acnh_physics_ready_apply(m->base)) fprintf(stderr, "[acnh] physics system: a worker takes it once it is whole\n");
    else fprintf(stderr, "[acnh] physics system: other words at +%#x, the game's own\n", ACNH_PHYSICS_SITE);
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
    acnh_physics_install(m);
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
#elif defined(GAME_KIRBY)
/* Frame rate and resolution settings (main 1.0.0, build id D9BA7DB72FFAFECD07F5F5535DEC05734E59BCE1), switchable while
   the game runs (keys 3 and 4, the Settings menu) and kept in the app's preferences.

   Frame rate. Kirby's main loop (the function that returns to main+0x532e30 after a frame's render) paces itself in
   main+0x5330d0..0x5331c4: it reads a pacing mode ([x19+0x60], 0 / 1 / 2) and turns it into a frame length in 60 Hz
   periods, w22 = [x19+0x64] * [x19+0x10 / +0x24 / +0x3c]. All three paths meet at main+0x53311c, where a wait loop
   starts: nn::os::GetSystemTick, the time since the frame began ([x19+0x50]) in periods of 16,666,666 ns (0xfe502a),
   and nn::os::SleepThread(10 us) until w22 periods have passed. Shipping gameplay runs with w22 = 2, 30 fps.
   The loop's first instruction after that call (main+0x533120, ldr x8, [x19, #0x50]) now branches to a veneer in main's
   text padding that caps w22 at the host's frame-length word (1 = 60 fps; 0 = no cap, shipping), then runs the replaced
   load and returns, so every pacing mode is capped the same way and the game's own GetSystemTick call stays in place. Found by following the guest call chain of the frame's command-list calls (KIRBY_EVT_TRACE) to this
   function and its GetSystemTick / SleepThread imports. At 60 fps the game keeps real-time speed: measured by holding
   a direction for the same time at both settings (the Kirby port's pull request).

   Resolution. The render-target resize at main+0x744ba0 (x0 = the target set, w1 x w2 = the requested size, clamped to
   the set's maximum at +0x4c / +0x50) is entered through a second veneer: with the host's fixed-resolution word set,
   every request becomes the maximum, 1920x1080, so dynamic resolution never lowers it.

   Every replaced word is checked against the shipping instruction first. KIRBY_FPS60=0 installs nothing (shipping code
   only, no switching). KIRBY_FPS=30|60 and KIRBY_RES=dynamic|1080 override the saved choice at launch. */
typedef struct { uint64_t offset; uint32_t original, replacement; const char *what; } GamePatch;

enum { FPS_SITE = 0x533120, FPS_BACK = 0x533124,
       RES_SITE = 0x744bac, RES_BACK = 0x744bb0,
       TEXT_END = 0x808ac0, VENEER_FPS = 0x808b00, VENEER_RES = 0x808b40, PADDING_END = 0x809000 };

uint64_t dm_nvn_frame_count(void);
static volatile uint32_t *g_settings;   /* [0] frame length in 60 Hz units (0 = shipping), [1] fixed resolution */
static int g_installed;

static uint32_t a64_b(uint64_t pc, uint64_t to) { return 0x14000000u | (uint32_t)(((int64_t)(to - pc) >> 2) & 0x3ffffff); }
static uint32_t a64_cbz_w(unsigned rt, uint64_t pc, uint64_t to) { return 0x34000000u | (uint32_t)((((int64_t)(to - pc) >> 2) & 0x7ffff) << 5) | rt; }
static uint32_t a64_ldr_w(unsigned rt, unsigned rn, unsigned off) { return 0xb9400000u | (off / 4) << 10 | rn << 5 | rt; }
static int a64_adrp(unsigned rd, uint64_t pc, uint64_t to, uint32_t *out) {
    int64_t d = ((int64_t)(to & ~0xfffull) - (int64_t)(pc & ~0xfffull)) >> 12;
    if (d < -(1 << 20) || d >= (1 << 20)) return 0;
    *out = 0x90000000u | (uint32_t)(d & 3) << 29 | (uint32_t)((d >> 2) & 0x7ffff) << 5 | rd; return 1;
}

static void check(Module *m, uint64_t off, uint32_t want, const char *what) {
    uint32_t word; memcpy(&word, m->base + off, 4);
    if (word != want) {
        fprintf(stderr, "[kirby] main+%#llx: found %08x, expected %08x (%s)\n", (unsigned long long)off, word, want, what);
        runtime_fail("Kirby game patch: main is not the supported 1.0.0 build");
    }
}
static void put(Module *m, uint64_t off, uint32_t word) { memcpy(m->base + off, &word, 4); }

/* The settings words: a host page within ADRP range (+-4 GiB) of main's text, so the veneers can read it directly. */
static volatile uint32_t *settings_page(Module *m) {
    uint64_t text = (uint64_t)(uintptr_t)m->base;
    for (uint64_t step = 1; step <= 64; step++) {
        uint64_t hint = ((text + m->size + 0xffffff) & ~0xffffffull) + step * 0x4000000ull;
        void *p = mmap((void *)(uintptr_t)hint, 0x4000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (p == MAP_FAILED) continue;
        uint32_t probe;
        if (a64_adrp(9, text + VENEER_FPS, (uint64_t)(uintptr_t)p, &probe) && a64_adrp(9, text + VENEER_RES, (uint64_t)(uintptr_t)p, &probe)) return p;
        munmap(p, 0x4000);
    }
    return NULL;
}

static int pref_int(const char *key, int fallback) {
    CFStringRef k = CFStringCreateWithCString(NULL, key, kCFStringEncodingUTF8); Boolean ok = false;
    CFIndex v = CFPreferencesGetAppIntegerValue(k, kCFPreferencesCurrentApplication, &ok); CFRelease(k);
    return ok ? (int)v : fallback;
}
static void pref_set(const char *key, int value) {
    CFStringRef k = CFStringCreateWithCString(NULL, key, kCFStringEncodingUTF8); CFNumberRef n = CFNumberCreate(NULL, kCFNumberIntType, &value);
    CFPreferencesSetAppValue(k, n, kCFPreferencesCurrentApplication); CFPreferencesAppSynchronize(kCFPreferencesCurrentApplication);
    CFRelease(n); CFRelease(k);
}

static void install(Module *m) {
    const uint64_t text = (uint64_t)(uintptr_t)m->base;
    if (m->text_end > TEXT_END || PADDING_END > m->ro_off) runtime_fail("Kirby game patch: no text padding for the veneers");
    for (uint64_t o = VENEER_FPS; o < VENEER_RES + 0x20; o += 4) check(m, o, 0, "text padding (veneer space)");
    check(m, FPS_SITE, 0xf9402a68, "limiter: ldr x8, [x19, #0x50] (wait loop, after GetSystemTick)");
    check(m, RES_SITE, 0x7100043f, "resize: cmp w1, #1");
    if (!(g_settings = settings_page(m))) runtime_fail("Kirby game patch: no settings page within reach of main");
    const uint64_t set = (uint64_t)(uintptr_t)g_settings; const unsigned lo = (unsigned)(set & 0xfff);
    uint32_t adrp;
    /* frame rate: w9 = units; if set, w22 = min(w22, w9); then the replaced load and back into the loop
       (x9 is free here: the GetSystemTick call before it clobbers it and the loop reloads it; x0 holds the tick) */
    a64_adrp(9, text + VENEER_FPS, set, &adrp);
    const uint32_t fps[] = {adrp, a64_ldr_w(9, 9, lo), a64_cbz_w(9, text + VENEER_FPS + 8, text + VENEER_FPS + 0x14),
                            0x6b0902df /* cmp w22, w9 */, 0x1a96c136 /* csel w22, w9, w22, gt */,
                            0xf9402a68 /* ldr x8, [x19, #0x50] */, a64_b(text + VENEER_FPS + 0x18, text + FPS_BACK)};
    for (unsigned i = 0; i < sizeof fps / 4; i++) put(m, VENEER_FPS + 4 * i, fps[i]);
    /* resolution: w9 = fixed; if set, w1 / w2 = the set's maximum width / height; then the original cmp w1, #1 */
    a64_adrp(9, text + VENEER_RES, set, &adrp);
    const uint32_t res[] = {adrp, a64_ldr_w(9, 9, lo + 4), a64_cbz_w(9, text + VENEER_RES + 8, text + VENEER_RES + 0x14),
                            a64_ldr_w(1, 0, 0x4c), a64_ldr_w(2, 0, 0x50), 0x7100043f /* cmp w1, #1 */,
                            a64_b(text + VENEER_RES + 0x18, text + RES_BACK)};
    for (unsigned i = 0; i < sizeof res / 4; i++) put(m, VENEER_RES + 4 * i, res[i]);
    put(m, FPS_SITE, a64_b(text + FPS_SITE, text + VENEER_FPS));
    put(m, RES_SITE, a64_b(text + RES_SITE, text + VENEER_RES));
    g_installed = 1;
}

int runtime_kirby_fps(void) { return g_installed && g_settings[0] == 1 ? 60 : 30; }
int runtime_kirby_min_interval(void) { return g_installed && runtime_kirby_fps() == 30 ? 2 : 0; }
int runtime_kirby_fixed_res(void) { return g_installed && g_settings[1]; }
int runtime_kirby_settings_available(void) { return g_installed; }
void runtime_kirby_set_fps(int fps) {
    if (!g_installed) return;
    g_settings[0] = fps == 60 ? 1 : 0; pref_set("KirbyFrameRate", fps == 60 ? 60 : 30);
    fprintf(stderr, "[kirby] F%llu frame rate %d fps\n", (unsigned long long)dm_nvn_frame_count(), fps == 60 ? 60 : 30);
}
void runtime_kirby_set_fixed_res(int on) {
    if (!g_installed) return;
    g_settings[1] = on != 0; pref_set("KirbyFixedResolution", on != 0);
    fprintf(stderr, "[kirby] F%llu resolution %s\n", (unsigned long long)dm_nvn_frame_count(), on ? "fixed 1920x1080" : "dynamic");
}

void runtime_game_patches(Module *m) {
    if (strcmp(m->name, "main")) runtime_fail("game patches expect the main module");
    fprintf(stderr, "[kirby] main mapped at %p\n", (void *)m->base);
    runtime_survey_init(m);
    const char *off = getenv("KIRBY_FPS60");
    if (off && !strcmp(off, "0")) { fprintf(stderr, "[kirby] game patches off (KIRBY_FPS60=0): shipping 30 fps, dynamic resolution\n"); return; }
    install(m);
    const char *f = getenv("KIRBY_FPS"), *r = getenv("KIRBY_RES");
    int fps = f && *f ? atoi(f) : pref_int("KirbyFrameRate", 60);
    int fixed = r && *r ? !strcmp(r, "1080") : pref_int("KirbyFixedResolution", 0);
    g_settings[0] = fps == 30 ? 0 : 1; g_settings[1] = fixed != 0;
    fprintf(stderr, "[kirby] frame rate %d fps, resolution %s (keys 3 / 4, Settings menu)\n", fps == 30 ? 30 : 60, fixed ? "fixed 1920x1080" : "dynamic");
}
void runtime_frame_step_pin(double ms) { (void)ms; }
void runtime_frame_step_update(uint64_t now_ns) { (void)now_ns; }
int runtime_output_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
uint64_t runtime_output_res_extra_bytes(void) { return 0; }
uint64_t runtime_output_size_current(void) { return (uint64_t)1080 << 32 | 1920; }
/* Key 3: dynamic resolution <-> fixed 1920x1080. */
int runtime_output_mode_cycle(void) { runtime_kirby_set_fixed_res(!runtime_kirby_fixed_res()); return g_installed; }
/* Key 4: 60 <-> 30 fps (Kirby has no ultrawide sites). */
int runtime_aspect_toggle(void) { runtime_kirby_set_fps(runtime_kirby_fps() == 60 ? 30 : 60); return g_installed; }
float runtime_aspect_now(void) { return 0; }
#else
#if defined(GAME_ODYSSEY)
/* Odyssey 1.3.0 / 1.4.1 (the same executables): the render size patches below (key 3). Each site is checked against the
   original instruction before it is written, as CONTRIBUTING.md asks. Key 4 writes camera fields at the present instead
   (odyssey_aspect.c). */
void odyssey_aspect_install(const Module *main_module);
void odyssey_aspect_present(void);

/* Docked render size (TOTK_RENDER_RES=<w>x<h>; unset: render-res.txt of the overlay folder, else 1600x900 as shipped).
   Three places hold the docked size (disassembly 2026-10-22): main+0x4bf2a4 puts 1600 | 900 << 32 into the configuration
   of the object made at main+0x624460, from which the window and its three 1600x900 swapchain textures take their size
   (main+0x4bf32c -> main+0x94175c -> nvnTextureBuilderSetSize2D); main+0x4bf34c passes 1600 x 900 and 1280 x 720 to
   main+0x624ad0; main+0x4e27bc gives the window crop (main+0x94dfe0: 0, 0, w, h) 1600 x 900 when docked, 1280 x 720
   otherwise. Patching the last two alone laid the UI out for 1920x1080 on 1600x900 textures: the right of the picture was
   cut off. All docked values are replaced; each instruction is checked before any is written. */
static unsigned g_render_w, g_render_h;
/* Without TOTK_RENDER_RES the size comes from the overlay folder: scripts/make_render_res_overlay.py writes render-res.txt
   next to the scaled ProjectGraphicsQuality.szs, so the code sizes below and the data table always agree (the app carries
   both in its romfs-patches folder, TOTK_ROMFS_PATCHES; 0: neither). */
static const char *render_res_from_overlay(char *buf, size_t n, const char **from) {
    const char *dir = getenv("TOTK_ROMFS_PATCHES");
    if (dir && !strcmp(dir, "0")) return NULL;
    static char path[4096];
    snprintf(path, sizeof path, "%s/render-res.txt", dir && *dir ? dir : "extracted/" TOTK_GAME_DIR "/romfs-patches");
    FILE *f = fopen(path, "r"); if (!f) return NULL;
    char *r = fgets(buf, (int)n, f); fclose(f);
    if (!r) return NULL;
    buf[strcspn(buf, "\r\n")] = 0; *from = path;
    return buf;
}
/* The docked render size asked for, read once (0 = as shipped): patch_render_res and the memory sizes below use it, and
   services.c asks for the memory before the main module is patched. */
static int render_size(unsigned *w, unsigned *h, const char **from) {
    static int done; static unsigned sw, sh; static const char *src = "TOTK_RENDER_RES";
    if (!done) {
        done = 1;
        /* Not in the phone's code: the render size is a Mac setting (its settings window writes romfs-patches/
           render-res.txt), and the iOS export ran with the Mac's 2560x1440, so the iPad drew its 3D scene at that size
           once the key 3 cap was left out and froze at the menu (2026-11-21). As Zelda's game_patches_botw.c: Mac-only
           switches are ignored by the export, and the phone plays the game's own docked size. */
        if (TARGET_OS_IPHONE || getenv("TOTK_EXPORT_IOS")) { *w = 0; *h = 0; if (from) *from = "the game (phone)"; return 0; }
        const char *e = getenv("TOTK_RENDER_RES"); static char buf[32];
        if (!e) e = render_res_from_overlay(buf, sizeof buf, &src);
        if (e && *e && strcmp(e, "0") && strcmp(e, "1600x900")) {
            char tail;
            if (sscanf(e, "%ux%u%c", &sw, &sh, &tail) != 2 || sw < 640 || sh < 360 || sw > 3840 || sh > 2160)
                runtime_fail("TOTK_RENDER_RES must be <w>x<h> between 640x360 and 3840x2160");
        }
    }
    *w = sw; *h = sh; if (from) *from = src;
    return sw != 0;
}
/* Render targets come from a 100 MiB compressible pool (main+0x624b7c, inside a 170 MiB heap made at main+0x624b4c, both
   handed to main+0x983ab0). Its allocator (main+0x9a5440) returns NULL when no free block fits, and the frame buffer that
   wanted it then crashes reading +0x128 (main+0x9917f8). Measured on the title: a 3D scene of 2112x1188 fits, 2176x1224
   does not. Above 1920x1080 the pool grows with the scene area and the heap by the same amount; the application pool
   reported to the game grows with them (services.c). */
#define RT_POOL 0x6400000u
#define RT_HEAP 0xaa00000u
static uint32_t rt_pool_size(void) {
    unsigned w, h;
    if (!render_size(&w, &h, NULL) || (uint64_t)w * h <= 1920u * 1080u) return RT_POOL;
    /* 100 MiB holds a 2112x1188 scene and not 2176x1224, so the pool grows from that point with 8 % on top (2560x1440:
       160 MiB, which ran the Wooded Kingdom). The arena and memory heap below must grow by the same amount. */
    uint64_t pool = (uint64_t)RT_POOL * w * h * 108 / (2112u * 1188u * 100u);
    if (pool < RT_POOL) pool = RT_POOL;
    return (uint32_t)((pool + 0xffffff) & ~0xffffffULL);   /* 16 MiB steps; a movz with lsl 16 holds it */
}
uint64_t runtime_render_pool_extra(void) { return rt_pool_size() - RT_POOL; }
static void patch_rt_pool(Module *m) {
    uint32_t pool = rt_pool_size();
    if (pool == RT_POOL) return;
    uint32_t heap = RT_HEAP + (pool - RT_POOL);
    /* The game's whole memory heap is fixed too: nninitStartup asks for 0xc3000000 (main+0x4e321c, then
       nn::os::SetMemoryHeapSize), whatever the application pool is. Growing only the render target heap inside it left
       156 MiB less for the rest, and loading the Wooded Kingdom then failed an allocation (main+0x6af5dc) and stopped with
       an SDK Break; a bigger application pool alone did not change that. So it grows by the same amount, in the 2 MiB
       steps SetMemoryHeapSize takes. */
    uint32_t memheap = 0xc3000000u + ((pool - RT_POOL + 0x1fffffu) & ~0x1fffffu);
    /* nnMain also passes a fixed 0xc0c00000 to the root arena (main+0x4bf700 -> 0x941160 -> 0x9436d0 ->
       0x942da0 -> 0x955fa0 -> 0x9566a0). Growing SetMemoryHeapSize alone leaves this arena unchanged, so AglHeap
       takes the extra render memory from the rest of the game. Keep the original 36 MiB outside the arena. */
    uint32_t arena = 0xc0c00000u + (pool - RT_POOL);
    const struct { uint32_t off, shipped, value; } site[] = {
        {0x624b4c, 0x52a15400, 0x52a00000 | (heap >> 16) << 5 | 0},      /* mov w0, #heap */
        {0x624b7c, 0x52a0c808, 0x52a00000 | (pool >> 16) << 5 | 8},      /* mov w8, #pool */
        {0x4e321c, 0x52b86000, 0x52a00000 | (memheap >> 16) << 5 | 0},   /* mov w0, #memory heap size */
        {0x4bf714, 0x52b81808, 0x52a00000 | (arena >> 16) << 5 | 8},     /* mov w8, #root arena size */
    };
    for (size_t i = 0; i < sizeof site / sizeof *site; i++) {
        uint32_t word; memcpy(&word, m->base + site[i].off, 4);
        if (word != site[i].shipped) {
            fprintf(stderr, "[odyssey] render target pool main+%#x: found %08x expected %08x\n", site[i].off, word, site[i].shipped);
            runtime_fail("the render target pool size needs the instructions it replaces");
        }
    }
    for (size_t i = 0; i < sizeof site / sizeof *site; i++) memcpy(m->base + site[i].off, &site[i].value, 4);
    fprintf(stderr, "[odyssey] render target pool %u MiB (shipped 100), its heap %u MiB (shipped 170), memory heap %#x (shipped 0xc3000000), root arena %#x (shipped 0xc0c00000)\n",
            pool >> 20, heap >> 20, memheap, arena);
}
static void patch_render_res(Module *m) {
    const char *from; unsigned w, h;
    if (!render_size(&w, &h, &from)) return;
    enum { MOVZ_W, MOVZ_X, MOVK_X32 };
    static const struct { uint32_t off; unsigned rd, shipped, kind; int is_w; } site[] = {
        {0x4bf2a4, 9, 1600, MOVZ_X, 1}, {0x4bf2a8, 9, 900, MOVK_X32, 0},   // configuration: docked width | height << 32
        {0x4bf34c, 4, 1600, MOVZ_W, 1}, {0x4bf350, 5, 900, MOVZ_W, 0},     // main+0x624ad0: docked width, height
        {0x4e27bc, 3, 1600, MOVZ_W, 1}, {0x4e27c0, 4, 900, MOVZ_W, 0},     // window crop when docked
    };
    #define ENC(kind, rd, imm) ((kind) == MOVZ_W ? 0x52800000u : (kind) == MOVZ_X ? 0xd2800000u : 0xf2c00000u) | ((uint32_t)(imm) << 5) | (rd)
    for (size_t i = 0; i < sizeof site / sizeof *site; i++) {
        uint32_t word, want = ENC(site[i].kind, site[i].rd, site[i].shipped); memcpy(&word, m->base + site[i].off, 4);
        if (word != want) {
            fprintf(stderr, "[odyssey] render size main+%#x: found %08x expected %08x\n", site[i].off, word, want);
            runtime_fail("TOTK_RENDER_RES needs the instructions it replaces");
        }
    }
    /* The 3D scene is not set here: the game's dynamic resolution takes its largest docked size (1600x900) and its steps
       from SystemData/ProjectGraphicsQuality.szs, which scripts/make_render_res_overlay.py scales into a RomFS overlay.
       Setting the scene size in code instead (main+0x5efbb0 fixed, or main+0x5efc20 taking the requested side) drew light
       in blocks on the ground, because buffers sized for the largest step stayed 1600x900. */
    for (size_t i = 0; i < sizeof site / sizeof *site; i++) {
        uint32_t word = ENC(site[i].kind, site[i].rd, site[i].is_w ? w : h);
        memcpy(m->base + site[i].off, &word, 4);
    }
    #undef ENC
    g_render_w = w; g_render_h = h;
    fprintf(stderr, "[odyssey] docked render size %ux%u (shipped: 1600x900; from %s)\n", w, h, from);
#else
void runtime_game_patches(Module *main_module) {
    (void)main_module;
    fprintf(stderr, "[" GAME_LOG "] game patches: none (%s %s)\n", GAME_NAME, TOTK_GAME_VERSION);
#endif
}

#if defined(GAME_ODYSSEY)
/* Key 3 at a bigger render size: the 3D scene back to 1600x900 while playing, without a restart. The game's dynamic
   resolution picks the scene size each frame at main+0x5efc20 (called once, from main+0x6f144c): the smaller of the
   requested size (x2) and the limit (x0), written to x1, width then height. That leaf function is replaced by a call into
   odyssey_scene_pick, which does the same and then holds the result under a cap. A smaller scene inside the buffers
   sized for the largest step is how the game's own lower steps draw, so it stays clean. The window and the HUD stay at
   the patched size. */
static _Atomic uint32_t g_scene_cap, g_scene_pick;   /* width | height << 16; cap 0 = none */
/* Key 3's states: original 1600x900, the same with MetalFX, then native 1920x1080 and, at a bigger render size, native at
   that size. The game starts as shipped (3D 1600x900); window and HUD keep the patched size in every state, because they
   are only set when the game starts. */
enum { SCENE_ORIGINAL, SCENE_ORIGINAL_MFX, SCENE_1080, SCENE_MAX };
static int g_scene_mode = SCENE_ORIGINAL;
static int scene_states(void) { return g_render_w * g_render_h > 1920u * 1080u ? 4 : 3; }   /* SCENE_1080 is the max at 1080p */
static uint32_t scene_size(int mode) {
    return mode == SCENE_1080 && scene_states() == 4 ? 1920u | 1080u << 16 : mode >= SCENE_1080 ? g_render_w | g_render_h << 16 : 1600u | 900u << 16;
}
/* The shortcut box's key 3 line (frontend.m); NULL without a bigger render size (key 3 is then MetalFX on / off). */
const char *runtime_picture_name(void) {
    if (!g_render_w) return NULL;
    static char native[64];
    uint32_t s = scene_size(g_scene_mode);
    switch (g_scene_mode) {
    case SCENE_ORIGINAL: return TOTK_UI("原版 1600×900", "original 1600×900");
    case SCENE_ORIGINAL_MFX: return TOTK_UI("1600×900，MetalFX 放大到窗口", "1600×900, MetalFX to the window");
    default: snprintf(native, sizeof native, TOTK_UI("原生 %u×%u", "native %u×%u"), s & 0xffff, s >> 16); return native;
    }
}
static void odyssey_scene_pick(const int32_t *limit, int32_t *out, const int32_t *want) {
    int32_t w = want[0] < limit[0] ? want[0] : limit[0], h = want[1] < limit[1] ? want[1] : limit[1];
    uint32_t cap = atomic_load_explicit(&g_scene_cap, memory_order_relaxed);
    if (cap) { if (w > (int32_t)(cap & 0xffff)) w = (int32_t)(cap & 0xffff); if (h > (int32_t)(cap >> 16)) h = (int32_t)(cap >> 16); }
    out[0] = w; out[1] = h;
    atomic_store_explicit(&g_scene_pick, (uint32_t)w | (uint32_t)h << 16, memory_order_relaxed);
}
static void patch_scene_pick(Module *m) {
    static const uint32_t shipped[] = {   /* ldr w8,[x2]; ldr w9,[x0]; cmp; csel lt; str w8,[x1]; the same at +4; ret */
        0xb9400048, 0xb9400009, 0x6b09011f, 0x1a89b108, 0xb9000028, 0xb9400448, 0xb9400409, 0x6b09011f, 0x1a89b108, 0xb9000428, 0xd65f03c0};
    for (size_t i = 0; i < sizeof shipped / sizeof *shipped; i++) {
        uint32_t word; memcpy(&word, m->base + 0x5efc20 + 4 * i, 4);
        if (word != shipped[i]) {
            fprintf(stderr, "[odyssey] scene size pick main+%#zx: found %08x expected %08x\n", (size_t)(0x5efc20 + 4 * i), word, shipped[i]);
            runtime_fail("key 3 scene size needs the instructions it replaces");
        }
    }
    uint64_t target = (uint64_t)(uintptr_t)runtime_hle_wrap_named((void *)odyssey_scene_pick, "odyssey_scene_pick");
    const uint32_t veneer[2] = {0x58000051, 0xd61f0220};   /* ldr x17, #8; br x17 (the 8-byte target follows) */
    memcpy(m->base + 0x5efc20, veneer, sizeof veneer);
    memcpy(m->base + 0x5efc28, &target, sizeof target);
    /* SCENE_ORIGINAL until key 3; a render size picked in the settings window (the launcher sets ODYSSEY_SCENE_START=max,
       after PR #910) starts at that size instead */
    const char *start = getenv("ODYSSEY_SCENE_START");
    if (start && !strcmp(start, "max")) { g_scene_mode = scene_states() - 1; atomic_store(&g_scene_cap, 0); }
    else {
        static const unsigned sizes[][2] = {{1600,900},{1920,1080},{2240,1260},{2560,1440}};
        int choice = dm_gfx_opt_get(GX_RES);
        atomic_store(&g_scene_cap, 1600u | 900u << 16);
        if (choice >= 0 && choice < 4) runtime_scene_resolution_set(sizes[choice][0], sizes[choice][1]);
    }
}
int runtime_scene_resolution_max(unsigned *w, unsigned *h) {
    *w = g_render_w ? g_render_w : 1600; *h = g_render_h ? g_render_h : 900;
    return 1;
}
int runtime_scene_resolution(unsigned *w, unsigned *h) {
    uint32_t cap = atomic_load(&g_scene_cap);
    if (!cap) return runtime_scene_resolution_max(w, h);
    *w = cap & 0xffff; *h = cap >> 16; return 1;
}
int runtime_scene_resolution_set(unsigned w, unsigned h) {
    unsigned max_w, max_h; runtime_scene_resolution_max(&max_w, &max_h);
    if (w < 1600 || h < 900 || w > max_w || h > max_h || w * 9 != h * 16) {   /* said, not silent: the size stays as it was */
        fprintf(stderr, "[odyssey] settings: scene resolution %ux%u refused (canvas %ux%u%s)\n", w, h, max_w, max_h,
                w > max_w || h > max_h ? "; build_odyssey.py --render-res makes a bigger one" : "; 16:9 from 1600x900 up");
        return 0;
    }
    atomic_store(&g_scene_cap, w | h << 16);
    fprintf(stderr, "[odyssey] settings: scene resolution cap %ux%u (canvas %ux%u)\n", w,h,max_w,max_h);
    return 1;
}
/* Present thread: one line when the picked scene size changes (the first 40 changes, then every 500th), so a test log says
   which size the game draws after key 3. */
static void scene_log(void) {
    static uint32_t last; static unsigned changes;
    uint32_t now = atomic_load_explicit(&g_scene_pick, memory_order_relaxed);
    if (!now || now == last) return;
    last = now; changes++;
    if (changes <= 40 || changes % 500 == 0)
        fprintf(stderr, "[odyssey] 3D scene %ux%u (change %u)\n", now & 0xffff, now >> 16, changes);
}

void runtime_game_patches(Module *main_module) {
    patch_render_res(main_module);
    /* Not in the phone's code (TOTK_EXPORT_IOS, the iOS export, and the device itself): patch_scene_pick writes this
       process's address of odyssey_scene_pick into the game's text, and the export embeds that text, so the iPad jumped
       to a Mac address once a scene was built (about 20 s in; iPad 2026-11-21, x17 = 0x102bf92b0 in main+0x5efc28). Key 3
       is a Mac key anyway. As Zelda's game_patches_botw.c: the phone's code holds instructions, never host addresses. */
    int phone_code = TARGET_OS_IPHONE || getenv("TOTK_EXPORT_IOS") != NULL;
    if (g_render_w) { if (!phone_code) patch_scene_pick(main_module); patch_rt_pool(main_module); }
    fprintf(stderr, "[odyssey] game patches: %s\n", g_render_w ? phone_code ? "docked render size" : "docked render size, key 3 scene size" : "none");
    odyssey_aspect_install(main_module);
}
#endif
void runtime_frame_step_pin(double ms) { (void)ms; }
#if defined(GAME_ODYSSEY)
void runtime_frame_step_update(uint64_t now_ns) { (void)now_ns; odyssey_aspect_present(); scene_log(); }   /* key 4, every present */
#else
void runtime_frame_step_update(uint64_t now_ns) { (void)now_ns; }
#endif
int runtime_output_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
uint64_t runtime_output_res_extra_bytes(void) { return 0; }
uint64_t runtime_output_size_current(void) { return (uint64_t)1080 << 32 | 1920; }
int runtime_output_res_toggle(void) { return 0; }
#if defined(GAME_ODYSSEY)
/* Key 3 (runtime/input.c). At a bigger render size: original 1600x900 -> with MetalFX -> native 1920x1080 -> native at that
   size. Without one: MetalFX upscaling of the picture to the window, on / off (the app starts it on, Odyssey Data/no-metalfx
   off). Odyssey draws its docked picture straight into the canvas the present shows: MetalFX works at the output stage
   (nvn_mtl.m output_upscale; nothing happens while the window is not bigger than the picture). */
#else
uint64_t runtime_render_pool_extra(void) { return 0; }
const char *runtime_picture_name(void) { return NULL; }
/* The scene is the game's own docked 1920x1080; the panel offers no other size. */
int runtime_scene_resolution_max(unsigned *w, unsigned *h) { *w = 1920; *h = 1080; return 1; }
int runtime_scene_resolution(unsigned *w, unsigned *h) { return runtime_scene_resolution_max(w, h); }
int runtime_scene_resolution_set(unsigned w, unsigned h) {
    if (w == 1920 && h == 1080) return 1;
    fprintf(stderr, "[" GAME_LOG "] settings: scene resolution %ux%u refused (the game's own 1920x1080 only)\n", w, h);
    return 0;
}
/* Key 3 (runtime/input.c): MetalFX upscaling of the picture to the window, on / off. */
#endif
int runtime_output_mode_cycle(void) {
    extern int mfxup_enabled(void);
    extern void dm_gfx_set_flag(const char *name, int value);
#if defined(GAME_ODYSSEY)
    if (g_render_w) {
        g_scene_mode = (g_scene_mode + 1) % scene_states();
        atomic_store(&g_scene_cap, g_scene_mode == scene_states() - 1 ? 0 : scene_size(g_scene_mode));   /* the largest: no cap */
        dm_gfx_set_flag("mfx_output", g_scene_mode == SCENE_ORIGINAL_MFX);
        dm_gfx_set_flag("mfx_upscale", g_scene_mode == SCENE_ORIGINAL_MFX);
        fprintf(stderr, "[odyssey] key 3: %s\n", runtime_picture_name());
        return 1;
    }
#endif
    int next = !mfxup_enabled();
    dm_gfx_set_flag("mfx_output", next);
    dm_gfx_set_flag("mfx_upscale", next);
#if defined(GAME_ODYSSEY)
    fprintf(stderr, "[odyssey] key 3: %s\n", next ? "MetalFX upscales the picture to the window" : "MetalFX off");
#else
    fprintf(stderr, "[" GAME_LOG "] key 3: %s\n", next ? "MetalFX upscales the picture to the window" : "MetalFX off");
#endif
    return 1;
}
#if defined(GAME_ODYSSEY)
#else

/* Key 4 (aspect ratio): not available until the game's camera projections are found and verified. */
float runtime_aspect_ratio(void) { return 0; }
float runtime_aspect_start(void) { return 0; }
int runtime_aspect_set_ratio(float ratio) { (void)ratio; return 0; }
float runtime_aspect_now(void) { return 0; }
int runtime_aspect_step(void) { return -1; }
void runtime_aspect_view(double w, double h) { (void)w; (void)h; }
int runtime_aspect_toggle(void) { return 0; }
#endif
#endif
#endif
#endif
#endif
#endif
