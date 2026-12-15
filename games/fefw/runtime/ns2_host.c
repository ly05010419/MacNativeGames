/* Switch 2 SDK calls that go through services this host does not serve (GAME_NS2; docs/ns2-port.md). Each is what an offline
   Mac has to report: no HDR or VRR output, no Joy-Con 2 mouse sensor, no GameShare guest, a fixed graphics scale tier. The
   behaviour is ported from seedds/nxnative (MIT): commit 8dd0c98a (dm/host/hle_misc.c, hle_hid.c, hle_oe.c, hle_audren.c,
   dm/gfx/hle_vi.c) and its nv::InitCheck (dm/gfx/hle_nv.c), all found on Donkey Kong Bananza. They are matched by the
   game's imports (runtime_override, services.c), like every other host function here. */
#include "runtime.h"
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
/* Fortune's Weave's movies are AV1 (GAME_FEFW): decoded on Apple M3+ hardware VideoToolbox with automatic dav1d
   software fallback (M1/M2, refused streams, or FEFW_AV1_DAV1D=1). Other NS2 games link no dav1d. */
#if defined(GAME_FEFW)
#include <CoreMedia/CoreMedia.h>
#include <dispatch/dispatch.h>
#include <VideoToolbox/VideoToolbox.h>
#include <dav1d/dav1d.h>
#define HAVE_DAV1D 1
#endif
#include "ns2_movie_clock.h"

typedef uint32_t Result;
#define RES_OK 0u
#define RES_FAIL 0x1u

/* ---------- vi: HDR, VRR and extended swap intervals ----------
   The SDK checks the display against its own default display object and forwards the layer to vi2, whose layer the host
   never made (Bananza: a call through null from SetLayerNextHdrContentGamutMetadata). The host presents SDR at a fixed
   refresh rate: HdrOutputFormat 0 is SDR; paper white is BT.2408's 203 nits, read only when HDR is on. */
static Result vi_hdr_status(uint8_t *on, uint32_t *fmt, uint16_t *peak, const void *disp) {
    (void)disp; if (on) *on = 0; if (fmt) *fmt = 0; if (peak) *peak = 0; return RES_OK; }
static Result vi_paper_white(uint16_t *nits, const void *disp) { (void)disp; if (nits) *nits = 203; return RES_OK; }
static Result vi_vrr_supported(uint8_t *on, const void *disp) { (void)disp; if (on) *on = 0; return RES_OK; }
static Result vi_set_vrr(void *disp, unsigned on) { (void)disp; (void)on; return RES_OK; }
/* The extended swap interval asks for a rate between whole vsync intervals (VRR); without VRR the NVN swap interval stays. */
static Result vi_ext_swap(void *layer, int a, int b) {
    (void)layer; static atomic_int once;
    if (!atomic_exchange(&once, 1)) fprintf(stderr, "[ns2] vi::SetLayerExtendedSwapInterval %d %d: no VRR on the host, the NVN swap interval stays\n", a, b);
    return RES_OK;
}
static Result vi_ext_swap_clear(void *layer) { (void)layer; return RES_OK; }
static Result vi_hdr_metadata1(void *layer, int v) { (void)layer; (void)v; return RES_OK; }
static Result vi_hdr_metadata2(void *layer, uint32_t lo, uint32_t hi) { (void)layer; (void)lo; (void)hi; return RES_OK; }
#ifdef GAME_FEFW
/* vi::QueryDisplayBufferMaxResolution: the u32 tier at +0 of BufferMaxResolution (see the block near oe_graphics_scale). */
void runtime_vi_set_max_resolution(void *out);
static Result vi_query_max_res(uint32_t *out, const void *disp) { (void)disp; runtime_vi_set_max_resolution(out); return RES_OK; }
#endif

/* ---------- audio: output volume auto-tune (read at boot by Bananza): kept and read back, off at start ---------- */
static atomic_uchar autotune;
static void audio_set_autotune(unsigned on) { atomic_store(&autotune, on & 1); }
static unsigned audio_autotune(void) { return atomic_load(&autotune); }

/* ---------- audio: the output device (the aud:u service the host does not serve; seedds/nxnative hle_audren.c, MIT) ----------
   One built-in speaker, stereo. Its volume is kept and read back, not applied: the Mac's output has the system's own. */
enum { DEVNAME = 0x100 };
static void out_devname(char *out) { memset(out, 0, DEVNAME); strlcpy(out, "AudioBuiltInSpeakerOutput", DEVNAME); }
static int audio_list_devices(char *names, int n) { if (n <= 0 || !names) return 0; out_devname(names); return 1; }
static void audio_active_device(char *name) { out_devname(name); }
static int audio_channels(void) { return 2; }
static _Atomic float device_volume = 1.0f;
static void audio_set_volume(const char *name, float v) { (void)name; atomic_store(&device_volume, v); }
static float audio_volume(const char *name) { (void)name; return atomic_load(&device_volume); }
/* 0, or 0x499 when the notification is already acquired; bound, never signaled (the output never changes). */
static Result audio_notification(void *ev) { static atomic_int acquired; if (atomic_exchange(&acquired, 1)) return 0x499; hle_bind_system_event(ev, 0); return RES_OK; }

/* ---------- hid: the Joy-Con 2 mouse sensor (JCMS) ----------
   InitializeJcms opens the hid service itself. A handle is the npad id in byte 0 and the JcmsType in byte 1 (the SDK's
   MakeJcmsHandle); GetJcmsStates returns 0 while its ring holds no samples, as here: no controller of the host has one. */
static void jcms_init(void *work, uint64_t size) { (void)work; (void)size; }
static void jcms_fini(void) {}
static uint32_t jcms_handle(const uint32_t *id, const uint32_t *type) { return (*id & 0xff) | (*type & 0xff) << 8; }
static void jcms_start_stop(const uint32_t *h) { (void)h; }
static int jcms_states(void *out, int n, const uint32_t *h) { (void)out; (void)n; (void)h; return 0; }

/* ---------- streamplay: GameShare / GameChat streaming (stpl:u) ----------
   Bananza initializes it at boot. The host streams to nobody: the library is ready, no session is open and no guest is
   connected, so every guest query has nothing to report. Opening a session is a player action and stays unhooked. */
static uint32_t stpl_mem_size(int type, int mode, int n) { (void)type; (void)mode; (void)n; return 0x1000; }   /* PokeDinner answers 0 (stpl:u command 300); the page Bananza was played with stays (Pokopia runs with either) */
static Result stpl_init(int type, int mode, void *work, size_t size) { (void)type; (void)mode; (void)work; (void)size; return RES_OK; }
static void stpl_fini(void) {}
static uint8_t stpl_event[0x80] __attribute__((aligned(16)));   /* the connection state event: bound, never signaled */
static void *stpl_conn_event(void) { static atomic_int bound; if (!atomic_exchange(&bound, 1)) hle_bind_system_event(stpl_event, 0); return stpl_event; }
static void stpl_conn_state(uint32_t *s) { *s = 0; }   /* not connected */
static _Atomic uint32_t stpl_styles, stpl_hold;
static void stpl_set_styles(uint32_t s) { stpl_styles = s; }
static uint32_t stpl_get_styles(void) { return stpl_styles; }
static void stpl_set_hold(uint32_t t) { stpl_hold = t; }
static uint32_t stpl_get_hold(void) { return stpl_hold; }
static void stpl_hid_features(uint32_t s) { (void)s; }
static uint32_t stpl_pad_style(const void *id) { (void)id; return 0; }
static int stpl_none3(void *out, int n, const void *id) { (void)out; (void)n; (void)id; return 0; }
static int stpl_none4(void *h, int n, const void *id, uint32_t style) { (void)h; (void)n; (void)id; (void)style; return 0; }
static void stpl_vib_info(uint64_t *info, const void *h) { (void)h; *info = 0; }
static uint32_t stpl_jcms_handle(const void *id, const void *type) { (void)id; (void)type; return 0; }

/* ---------- oe: the graphics scale (through am's IGraphicsScalingParametersFunctions, a session the host never opened) ----------
   The SDK maps the parameter's first word 10 / 20 / 30 to scale 0 / 1 / 2; Bananza keeps it as a draw-size tier. Which tier
   the console reports in which mode is not measured (open, as in nxnative): 0 handheld, 1 docked, following the mode.
   PokeDinner (an Eden fork) answers 10 (scale 0) in either mode and kirakira-dev/ouncenative returns 0 for Pokopia; the
   mode rule Bananza was played with stays until the console's answer is known (Pokopia runs with either). */
static int oe_graphics_scale(void) {
#ifdef GAME_FEFW
    /* In FEFW (main+0x1818350), scale 0 is the full-quality tier (docked: 720p->1440p at 2K+, 540p->1080p at 1080p;
       scale 1 drops docked 2K down to 1024x576->2048x1152). */
    return 0;
#else
    return !runtime_handheld_mode();
#endif
}
static void oe_graphics_scale_notify(unsigned on) { (void)on; }

#ifdef GAME_FEFW
/* ---------- vi: the display buffer's maximum resolution (main+0x1818560 / its main-loop poll, per frame) ----------
   FEFW picks its quality preset from this answer: the table (0x1abc2c0 / 0x1abc050) maps 0..3 to
   1280x720 / 1920x1080 / 2560x1440 / 3840x2160. Follow runtime_output_size_current() (default 1920x1080 -> tier 1,
   which selects Preset #3 960x540 -> MetalFX 1920x1080; 2K -> tier 2 Preset #0 1280x720 -> MetalFX 2560x1440;
   720p/540p -> tier 0 Preset #5 640x360 -> MetalFX 1280x720). */
static unsigned fefw_max_resolution(void) {
    uint64_t cur = runtime_output_size_current();
    unsigned h = (unsigned)(cur >> 32);
    /* 4K is a real tier in both render modes (native and MetalFX). */
    if (h >= 2160) return 3;
    if (h >= 1440) return 2;
    if (h >= 1080) return 1;
    return 0;
}
/* Dynamic switch (measured): the guest rebuilds its DLSS network and render targets when the tier changes.
   Rewrite all 6 preset objects' output and render sizes before the guest applies them:
     - Native: render = output (DLSS 1/1)
     - MetalFX upscale tiers:
         target 720p  (1280x720)  -> render 360p  (640x360)
         target 1080p (1920x1080) -> render 720p  (1280x720)
         target 2K    (2560x1440) -> render 1080p (1920x1080)
         target 4K    (3840x2160) -> render 2K    (2560x1440)
   Updating all 6 slots keeps 720p/1080p/2K/4K switchable in any order without stale preset size filters blocking upgrades. */
int runtime_fefw_native_mode(void);
int runtime_fefw_mode_pulse_take(void);
void runtime_fefw_metalfx_render_size(unsigned w, unsigned h, unsigned *rw, unsigned *rh) {
    unsigned num, den;
    if (h >= 2160)      { num = 2; den = 3; }   /* 4K (3840x2160) -> 2K (2560x1440) */
    else if (h >= 1440) { num = 3; den = 4; }   /* 2K (2560x1440) -> 1080p (1920x1080) */
    else if (h >= 1080) { num = 2; den = 3; }   /* 1080p (1920x1080) -> 720p (1280x720) */
    else                { num = 1; den = 2; }   /* 720p (1280x720) -> 360p (640x360) */
    unsigned tw = (unsigned)(((uint64_t)w * num + den / 2) / den);
    unsigned th = (unsigned)(((uint64_t)h * num + den / 2) / den);
    if (tw > 2) tw &= ~1u;
    if (th > 2) th &= ~1u;
    *rw = tw ? tw : 1;
    *rh = th ? th : 1;
}
static int fefw_native_preset_update(unsigned w, unsigned h) {
    static unsigned lw, lh;
    static int lnative = -1;
    int native = runtime_fefw_native_mode();
    if (!w || !h || (w == lw && h == lh && native == lnative)) return 0;
    uint8_t *mb = runtime_module_base("main"); if (!mb) return 0;
    unsigned rw = w, rh = h;
    if (!native) runtime_fefw_metalfx_render_size(w, h, &rw, &rh);
    int changed = 0, first_init = (lw == 0);
    for (int i = 0; i < 6; i++) {
        uint64_t p = 0; memcpy(&p, mb + 0x223e0b0 + (uint64_t)i * 0x10, 8);
        uint8_t *o = (uint8_t *)(uintptr_t)p; if (!o) continue;
        memcpy(o, &w, 4); memcpy(o + 4, &h, 4);
        memcpy(o + 8, &rw, 4); memcpy(o + 0xc, &rh, 4);
        changed = 1;
    }
    if (changed) {
        lw = w; lh = h; lnative = native;
        fprintf(stderr, "[totk] FEFW preset -> %ux%u (%s, render %ux%u)\n", w, h, native ? "native" : "MetalFX", rw, rh);
        return first_init;
    }
    return 0;
}
void runtime_vi_set_max_resolution(void *out) {   /* BufferMaxResolution: one u32 tier the game reads at +0 */
    if (!out) return;
    uint64_t cur = runtime_output_size_current();
    int first_preset = fefw_native_preset_update((unsigned)cur, (unsigned)(cur >> 32));
    unsigned tier = fefw_max_resolution();
    /* When Native <-> MetalFX toggles at the same resolution (or presets first become writable after boot init),
       briefly report an adjacent tier for one poll so the guest sets [0x22ab001]=1 and applies the new sizes. */
    if (runtime_fefw_mode_pulse_take() || first_preset) tier = (tier == 0) ? 1 : (tier - 1);
    *(uint32_t *)out = tier;
    /* Read-only probe (TOTK_RES_LIVE=1): the guest graphics object's live render/output sizes, to see whether a
       runtime resolution change reaches it. Global object pointer at main+0x21e60d8. */
    static int live_probe = -1;
    if (live_probe < 0) live_probe = getenv("TOTK_RES_LIVE") != NULL;
    if (live_probe) { static unsigned n; if (n++ % 120 == 0) {
        uint8_t *mb = runtime_module_base("main");
        uint64_t obj = 0; if (mb) memcpy(&obj, mb + 0x21e60d8, 8);
        if (obj) {
            uint32_t ow = 0, oh = 0, rw = 0, rh = 0;
            memcpy(&ow, (void *)(uintptr_t)(obj + 0x3400), 4); memcpy(&oh, (void *)(uintptr_t)(obj + 0x3404), 4);
            memcpy(&rw, (void *)(uintptr_t)(obj + 0x33f8), 4); memcpy(&rh, (void *)(uintptr_t)(obj + 0x33fc), 4);
            fprintf(stderr, "[res-live] gfx=%#llx out=%ux%u render=%ux%u tier=%u\n",
                    (unsigned long long)obj, ow, oh, rw, rh, tier);
        } else fprintf(stderr, "[res-live] no gfx object (main+0x21e60d8 = 0)\n");
    } }
    static int last = -1;
    if ((int)tier != last) { last = (int)tier; fprintf(stderr, "[totk] vi: display buffer max resolution tier %u\n", tier); }
}
#endif

/* ---------- nv::InitCheck ----------
   It stops the game unless graphics are initialised, testing the SDK's flag that nv::InitializeGraphics sets; the host
   replaces nv::InitializeGraphics (gfx_bridge.c), so it answers from the host's own record. */
static void nv_init_check(void) { if (!runtime_graphics_initialized()) runtime_fail("nv::InitCheck: graphics not initialised (nv::InitializeGraphics was not called)"); }

/* ---------- An offline console: no data delivery, no shop, no Nintendo services (seedds/nxnative hle_offline.c, hle_misc.c) ---------- */
#define RES_FAIL 0x1u   /* any non-zero result: the game's "unavailable" path */
static void bcat_init(void) {}
static Result bcat_mount(void) { return RES_FAIL; }   /* no delivery cache */
static void bcat_unmount(void) {}
static Result ec_init(void *mem, size_t n) { (void)mem; (void)n; return RES_OK; }
static void ec_fin(void) {}
static void ec_object(void *self) { (void)self; }   /* the shop accessor and its response: no session */
static Result ec_unavailable(void *self) { (void)self; return RES_FAIL; }
static Result ec_request(void *self, void *resp, const void *uid, int method, const char *path, const void *post, int64_t timeout) {
    (void)self; (void)resp; (void)uid; (void)method; (void)path; (void)post; (void)timeout; return RES_FAIL; }
static Result ec_size(void *self, size_t *n) { (void)self; if (n) *n = 0; return RES_FAIL; }
static Result ec_get(void *self, void *buf, size_t n) { (void)self; (void)buf; (void)n; return RES_FAIL; }
static Result ec_show_product(uint64_t ns_uid, const void *user) { (void)ns_uid; (void)user; fprintf(stderr, "[ns2] eShop product page: not available offline\n"); return RES_FAIL; }
static void aoc_lost(const int *idx, int n) { (void)idx; fprintf(stderr, "[ns2] aoc::ShowAddOnContentLostError (%d entries): the error applet is not shown\n", n); }
#ifndef GAME_DKB   /* Bananza's add-on content is mounted by aoc_romfs.c */
/* Add-on content is not packed for this Switch 2 game (docs/ns2-port.md, open): no volume to mount. */
static Result aoc_query(uint64_t *size, int index) { (void)index; if (size) *size = 0; return RES_OK; }
static Result aoc_mount(const char *name, int index, void *cache, size_t size) {
    (void)cache; (void)size; fprintf(stderr, "[ns2] [RED] fs::MountAddOnContent(%s, %d): add-on content is not packed yet\n", name ? name : "?", index); return 0x7d402u; }
#endif
static void album_orientation(int o) { (void)o; }   /* screenshots are not the system's here */
static Result nfp_no_device(const void *h) { (void)h; return 0x1073u; }   /* nfp::ResultNfcDeviceNotFound */
/* nn::time::ToPosixTime through the time zone service: the host's mktime (its local zone), as nxnative hle_time.c. */
typedef struct { int16_t year; int8_t month, day, hour, minute, second; } CalendarTime;
static Result to_posix(int *count, int64_t *out, int n, const CalendarTime *ct) {
    struct tm tm = {.tm_year = ct->year - 1900, .tm_mon = ct->month - 1, .tm_mday = ct->day, .tm_hour = ct->hour, .tm_min = ct->minute, .tm_sec = ct->second, .tm_isdst = -1};
    time_t v = mktime(&tm);
    if (count) *count = n > 0;
    if (n > 0 && out) out[0] = (int64_t)v;
    return RES_OK;
}

/* ---------- More of the Switch 2 SDK (Pokemon Pokopia; from xFractals/pokopia-native's nxnative patch, MIT) ----------
   The Joy-Con 2 mouse (Nmouse) and its sensor: none on the host. The hid library's vibration classes (players, targets,
   converters, node connections): inert, as the game's rumble files have no host device yet. GameShare sessions: none.
   The server environment is production (0). */
static Result ok_result(void) { return RES_OK; }
static void no_op(void) {}
static uint64_t zero_word(void) { return 0; }
static Result nmouse_states(int *count) { if (count) *count = 0; return RES_OK; }
static Result zero_out64(uint64_t *out) { if (out) *out = 0; return RES_OK; }
static Result zero_out32(uint32_t *out) { if (out) *out = 0; return RES_OK; }
static Result jcms_state(uint8_t *out, const void *h) { (void)h; if (out) memset(out, 0, 32); return RES_OK; }
static Result album_fail(void) { return 0x1u; }
static void app_error(const void *arg) { (void)arg; fprintf(stderr, "[ns2] err::ShowApplicationError: the error applet is not shown\n"); }
static Result stpl_nickname(char *out) { if (out) *out = 0; return RES_OK; }
static Result stpl_open_session(uint8_t *info, const void *cfg) { (void)cfg; if (info) memset(info, 0, 0x40); return RES_OK; }

/* ---------- movie::VideoFrame / movie::VideoDecoder (Fire Emblem Fortune's Weave; Switch 2)
   These symbols are strong imports from main and are not defined by sdk/subsdk0. The older
   movie::Decoder host (movie_host.c) only matches that class name prefix, so FEFW's Video*
   API is served here. Object layouts are unknown: state lives in side tables keyed by `this`.
   The input event advertises queue space. Output requires a free frame and a due picture. */
enum { NS2_MOVIE_VF = 64, NS2_MOVIE_VD = 8, NS2_MOVIE_Q = 16 };
typedef struct {
    Dav1dPicture pic;
    CVPixelBufferRef cv_pic;
    int has_pic;
    int64_t ts_ns;
    uint8_t eos;
} Ns2MoviePic;
typedef struct {
    void *self;
    void *buf;
    size_t buf_size;
    uint8_t eos;
    uint32_t pixel_storage;
    int64_t timestamp;
    int busy;
#ifdef HAVE_DAV1D
    Dav1dPicture pic;
    CVPixelBufferRef cv_pic;
    int has_pic;
#endif
} Ns2VideoFrame;
typedef struct {
    void *self;
    uint8_t in_event[0x80] __attribute__((aligned(16)));
    uint8_t out_event[0x80] __attribute__((aligned(16)));
    int in_bound, out_bound;
    int started;
    void *frames[NS2_MOVIE_VF];
    int nframes;
    int acquired;
    pthread_mutex_t mu;
    int mu_init;
#ifdef HAVE_DAV1D
    Dav1dContext *dav1d;
    uint8_t vt_seq[512];
    size_t vt_nseq;
    CMVideoFormatDescriptionRef vt_fd;
    VTDecompressionSessionRef vt_vs;
    CVPixelBufferRef vt_got;
    int vt_soft;           /* 1: decode with dav1d (no HW AV1, FEFW_AV1_DAV1D=1, or VT refused stream) */
    Ns2MoviePic q[NS2_MOVIE_Q];
    int q_head, q_count;
    Ns2MovieClock clock;   /* the movie's own wall clock: ns2_vd_acquire shows a picture when its timestamp is due */
    int64_t last_pts;      /* detect a loop without Flush */
    uint64_t dropped;      /* pictures recycled because the queue fell behind that clock */
#endif
} Ns2VideoDecoder;
static Ns2VideoFrame ns2_vfs[NS2_MOVIE_VF];
static Ns2VideoDecoder ns2_vds[NS2_MOVIE_VD];
static uint8_t *ns2_movie_pool_mem;

int ns2_is_movie_src_mem(const void *p) {
    return p && ns2_movie_pool_mem && p == ns2_movie_pool_mem;
}

static void ns2_clear_event(void *ev) {
    static void (*clear_fn)(void *);
    if (!clear_fn) clear_fn = (void (*)(void *))runtime_symbol("_ZN2nn2os16ClearSystemEventEPNS0_15SystemEventTypeE");
    if (clear_fn && ev) clear_fn(ev);
}

typedef struct {
    pthread_mutex_t mu;
    pthread_cond_t cv;
#ifdef HAVE_DAV1D
    uint8_t *rgba;
    size_t rgba_cap;
    uint32_t rgba_w, rgba_h;
    int has_rgba;
    void *owner;
#endif
    uint64_t decoded_frames;
    uint64_t nonblack_frames;
    uint32_t last_luma_avg;
    uint32_t last_luma_max;
} Ns2MovieOut;
static Ns2MovieOut ns2_movie_out = {
    .mu = PTHREAD_MUTEX_INITIALIZER,
    .cv = PTHREAD_COND_INITIALIZER,
};

/* Movies at 60 fps whatever the settings (user 2026-12-04: "过场锁60+pts门控"). Fortune's Weave's clips are AV1 at
   2560x1440 @ 30 fps (docs/PROGRESS.md:1072) and ns2_vd_acquire handed the game a picture every time it was asked, so
   with Frame Lock = Off and Interpolation = Off - where this port runs with no ceiling at all (hle_nvn.c
   present_period == 0) - a clip was drained as fast as dav1d could run: 1000+ fps, four decoder threads busy and a
   full-frame YUV->RGBA per picture, for 30 pictures a second of real content. A movie plays while a decoder handed the
   game a picture in the last 0.5 s, as Ocarina of Time does (runtime/ns2_codec.c); the shared graphics layer holds the
   rate and turns interpolation off for those frames (hle_nvn.c game_hold_fps, fefw_mfx.m mfx_cutscene). Unlike OoT,
   which holds only Event/Movie/Dm_*, this holds every movie: the game plays clips from both Movie/Product/ and
   Movie/CutScene/. FEFW_CUTSCENE_FPS=0: the settings also during movies (an A/B switch). */
static _Atomic uint64_t g_fefw_movie_picture_ns;   /* when a decoder last handed the game a picture; 0: no movie */
static void movie_picture(void) { atomic_store(&g_fefw_movie_picture_ns, clock_gettime_nsec_np(CLOCK_UPTIME_RAW)); }
static void movie_stopped(void) { atomic_store(&g_fefw_movie_picture_ns, 0); }
static int cutscene_rate(void) {
    static int rate = -1;
    if (rate < 0) { const char *e = getenv("FEFW_CUTSCENE_FPS"); rate = e && !strcmp(e, "0") ? 0 : 60; }
    return rate;
}
int runtime_cutscene_fps(void) {
    uint64_t at = atomic_load(&g_fefw_movie_picture_ns), now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    return at && (now < at || now - at < 500000000ull) ? cutscene_rate() : 0;
}
/* The picture queue falling behind the movie's own sound is what drops frames, not the 60 ceiling: a 30 fps clip on a
   60 fps loop takes a picture only when one is ready. When it is late, the newest picture that is already due is the one
   to show, so the older ones are recycled (Ocarina of Time's skip_late_pictures, same reason). FEFW_MOVIE_SYNC=0 stops
   the timestamp pacing and hands a picture over whenever the game asks, as before. */
static int movie_sync(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("FEFW_MOVIE_SYNC"); on = !(e && !strcmp(e, "0")); }
    return on;
}

#ifdef HAVE_DAV1D
static inline uint8_t ns2_clamp_u8(int v) {
    return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

static void ns2_pic_release(Dav1dPicture *pic, CVPixelBufferRef *cv_pic, int *has_pic) {
    if (cv_pic && *cv_pic) { CVPixelBufferRelease(*cv_pic); *cv_pic = NULL; }
    if (has_pic && *has_pic) {
        if (pic && pic->data[0]) dav1d_picture_unref(pic);
        *has_pic = 0;
    }
}

/* ---------- Hardware VideoToolbox AV1 decode (Apple M3+), adapted from seedds/nxnative hle_movie_av1.c (MIT) ---------- */
static int ns2_hw_av1(void) {
    const char *e = getenv("FEFW_AV1_DAV1D");
    if (!e || !*e) e = getenv("DM_AV1_DAV1D");
    if (e && *e && *e != '0') return 0;
    return VTIsHardwareDecodeSupported(kCMVideoCodecType_AV1) ? 1 : 0;
}

typedef struct { const uint8_t *p; size_t n, bit; int bad; } ns2_av1_bits;
static uint32_t ns2_av1_rb(ns2_av1_bits *b, unsigned n) {
    uint32_t v = 0;
    if (b->bit + n > b->n * 8) { b->bad = 1; return 0; }
    while (n--) { v = (v << 1) | ((b->p[b->bit / 8] >> (7 - (b->bit % 8))) & 1u); b->bit++; }
    return v;
}
static void ns2_av1_uvlc(ns2_av1_bits *b) {
    unsigned z = 0;
    while (!b->bad && !ns2_av1_rb(b, 1)) if (++z >= 32) return;
    if (z < 32) (void)ns2_av1_rb(b, z);
}
static size_t ns2_av1_leb128(const uint8_t *p, size_t n, uint64_t *v) {
    *v = 0;
    for (size_t i = 0; i < n && i < 8; i++) {
        *v |= (uint64_t)(p[i] & 0x7fu) << (i * 7);
        if (!(p[i] & 0x80u)) return i + 1;
    }
    return 0;
}
static int ns2_av1_build_av1c(const uint8_t *obu, size_t n, uint8_t c[4], int *w, int *h) {
    if (n < 2 || ((obu[0] >> 3) & 15u) != 1u || !(obu[0] & 2u)) return 0;
    size_t at = (obu[0] & 4u) ? 2 : 1;
    uint64_t size = 0;
    size_t l = at < n ? ns2_av1_leb128(obu + at, n - at, &size) : 0;
    if (!l || size > n - at - l) return 0;
    ns2_av1_bits b = { obu + at + l, (size_t)size, 0, 0 };
    unsigned profile = ns2_av1_rb(&b, 3);
    (void)ns2_av1_rb(&b, 1);
    unsigned reduced = ns2_av1_rb(&b, 1), level = 0, tier = 0, dec_model = 0, delay_len = 0;
    if (reduced) {
        level = ns2_av1_rb(&b, 5);
    } else {
        if (ns2_av1_rb(&b, 1)) {
            (void)ns2_av1_rb(&b, 32); (void)ns2_av1_rb(&b, 32);
            if (ns2_av1_rb(&b, 1)) ns2_av1_uvlc(&b);
            if ((dec_model = ns2_av1_rb(&b, 1))) { delay_len = ns2_av1_rb(&b, 5) + 1; (void)ns2_av1_rb(&b, 32); (void)ns2_av1_rb(&b, 5); (void)ns2_av1_rb(&b, 5); }
        }
        unsigned disp_delay = ns2_av1_rb(&b, 1), points = ns2_av1_rb(&b, 5) + 1;
        for (unsigned i = 0; i < points && !b.bad; i++) {
            (void)ns2_av1_rb(&b, 12);
            unsigned lv = ns2_av1_rb(&b, 5), t = lv > 7 ? ns2_av1_rb(&b, 1) : 0;
            if (!i) { level = lv; tier = t; }
            if (dec_model && ns2_av1_rb(&b, 1)) { (void)ns2_av1_rb(&b, delay_len); (void)ns2_av1_rb(&b, delay_len); (void)ns2_av1_rb(&b, 1); }
            if (disp_delay && ns2_av1_rb(&b, 1)) (void)ns2_av1_rb(&b, 4);
        }
    }
    unsigned wb = ns2_av1_rb(&b, 4) + 1, hb = ns2_av1_rb(&b, 4) + 1;
    *w = (int)ns2_av1_rb(&b, wb) + 1;
    *h = (int)ns2_av1_rb(&b, hb) + 1;
    if (!reduced && ns2_av1_rb(&b, 1)) { (void)ns2_av1_rb(&b, 4); (void)ns2_av1_rb(&b, 3); }
    (void)ns2_av1_rb(&b, 3);
    if (!reduced) {
        (void)ns2_av1_rb(&b, 4);
        unsigned order_hint = ns2_av1_rb(&b, 1);
        if (order_hint) (void)ns2_av1_rb(&b, 2);
        unsigned tools = ns2_av1_rb(&b, 1) ? 2 : ns2_av1_rb(&b, 1);
        if (tools && !ns2_av1_rb(&b, 1)) (void)ns2_av1_rb(&b, 1);
        if (order_hint) (void)ns2_av1_rb(&b, 3);
    }
    (void)ns2_av1_rb(&b, 3);
    unsigned hbd = ns2_av1_rb(&b, 1), twelve = (profile == 2 && hbd) ? ns2_av1_rb(&b, 1) : 0;
    unsigned mono = (profile == 1) ? 0 : ns2_av1_rb(&b, 1);
    unsigned cp = 2, tc = 2, mc = 2, ssx = 1, ssy = 1, pos = 0;
    if (ns2_av1_rb(&b, 1)) { cp = ns2_av1_rb(&b, 8); tc = ns2_av1_rb(&b, 8); mc = ns2_av1_rb(&b, 8); }
    if (!mono) {
        if (cp == 1 && tc == 13 && mc == 0) { ssx = 0; ssy = 0; }
        else {
            (void)ns2_av1_rb(&b, 1);
            if (profile == 1) { ssx = 0; ssy = 0; }
            else if (profile == 2) {
                if (twelve) { ssx = ns2_av1_rb(&b, 1); ssy = ssx ? ns2_av1_rb(&b, 1) : 0; }
                else { ssx = 1; ssy = 0; }
            }
            if (ssx && ssy) pos = ns2_av1_rb(&b, 2);
        }
    }
    if (b.bad || *w <= 0 || *h <= 0) return 0;
    c[0] = 0x81u;
    c[1] = (uint8_t)((profile << 5) | (level & 31u));
    c[2] = (uint8_t)((tier << 7) | (hbd << 6) | (twelve << 5) | (mono << 4) | (ssx << 3) | (ssy << 2) | pos);
    c[3] = 0;
    return 1;
}
static const uint8_t *ns2_av1_find_seq(const uint8_t *p, size_t n, size_t *len) {
    for (size_t i = 0; i < n;) {
        if (!(p[i] & 2u)) return NULL;
        size_t hdr = (p[i] & 4u) ? 2 : 1;
        uint64_t size = 0;
        size_t l = i + hdr < n ? ns2_av1_leb128(p + i + hdr, n - i - hdr, &size) : 0;
        if (!l || size > n - i - hdr - l) return NULL;
        if (((p[i] >> 3) & 15u) == 1u) { *len = hdr + l + (size_t)size; return p + i; }
        i += hdr + l + (size_t)size;
    }
    return NULL;
}
static void ns2_vt_close(Ns2VideoDecoder *d) {
    if (!d) return;
    if (d->vt_vs) {
        VTDecompressionSessionWaitForAsynchronousFrames(d->vt_vs);
        VTDecompressionSessionInvalidate(d->vt_vs);
        CFRelease(d->vt_vs);
        d->vt_vs = NULL;
    }
    if (d->vt_fd) { CFRelease(d->vt_fd); d->vt_fd = NULL; }
    if (d->vt_got) { CVPixelBufferRelease(d->vt_got); d->vt_got = NULL; }
    d->vt_nseq = 0;
}
static void ns2_vt_on_frame(void *ref, void *src, OSStatus st, VTDecodeInfoFlags fl, CVImageBufferRef img, CMTime pts, CMTime dur) {
    (void)src; (void)fl; (void)pts; (void)dur;
    Ns2VideoDecoder *d = (Ns2VideoDecoder *)ref;
    if (st != noErr || !img) return;
    if (d->vt_got) CVPixelBufferRelease(d->vt_got);
    d->vt_got = CVPixelBufferRetain(img);
}
static int ns2_vt_open(Ns2VideoDecoder *d, const uint8_t *seq, size_t n) {
    ns2_vt_close(d);
    uint8_t rec[4 + sizeof d->vt_seq];
    int w = 0, h = 0;
    if (n > sizeof d->vt_seq || !ns2_av1_build_av1c(seq, n, rec, &w, &h)) return 0;
    memcpy(rec + 4, seq, n);
    CFDataRef data = CFDataCreate(NULL, rec, (CFIndex)(4 + n));
    const void *ak[] = { CFSTR("av1C") }, *av[] = { data };
    CFDictionaryRef atoms = CFDictionaryCreate(NULL, ak, av, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFRelease(data);
    const void *ek[] = { kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms }, *ev[] = { atoms };
    CFDictionaryRef ext = CFDictionaryCreate(NULL, ek, ev, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFRelease(atoms);
    OSStatus st = CMVideoFormatDescriptionCreate(NULL, kCMVideoCodecType_AV1, w, h, ext, &d->vt_fd);
    CFRelease(ext);
    if (st != noErr) { d->vt_fd = NULL; return 0; }
    int32_t pf = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
    CFNumberRef num = CFNumberCreate(NULL, kCFNumberSInt32Type, &pf);
    const void *k[] = { kCVPixelBufferPixelFormatTypeKey }, *v[] = { num };
    CFDictionaryRef attrs = CFDictionaryCreate(NULL, k, v, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFRelease(num);
    VTDecompressionOutputCallbackRecord cb = { ns2_vt_on_frame, d };
    st = VTDecompressionSessionCreate(NULL, d->vt_fd, NULL, attrs, &cb, &d->vt_vs);
    CFRelease(attrs);
    if (st != noErr) { ns2_vt_close(d); return 0; }
    memcpy(d->vt_seq, seq, n);
    d->vt_nseq = n;
    static int once;
    if (!once++) fprintf(stderr, "[ns2] AV1: VideoToolbox hardware decoding %dx%d (profile %u level %u)\n", w, h, (unsigned)(rec[1] >> 5), (unsigned)(rec[1] & 31u));
    return 1;
}
static int ns2_vt_decode_unit(Ns2VideoDecoder *d, const uint8_t *data, size_t n, CVPixelBufferRef *out_pic) {
    *out_pic = NULL;
    size_t slen = 0;
    const uint8_t *seq = ns2_av1_find_seq(data, n, &slen);
    if (seq && (slen != d->vt_nseq || memcmp(seq, d->vt_seq, slen) != 0)) {
        if (!ns2_vt_open(d, seq, slen)) return 0;
    }
    if (!d->vt_vs || !d->vt_fd) return 0;
    CMBlockBufferRef bb = NULL;
    OSStatus st = CMBlockBufferCreateWithMemoryBlock(NULL, (void *)data, n, kCFAllocatorNull, NULL, 0, n, 0, &bb);
    if (st != noErr || !bb) return 0;
    CMSampleBufferRef sb = NULL;
    size_t sz = n;
    st = CMSampleBufferCreateReady(NULL, bb, d->vt_fd, 1, 0, NULL, 1, &sz, &sb);
    CFRelease(bb);
    if (st != noErr || !sb) return 0;
    if (d->vt_got) { CVPixelBufferRelease(d->vt_got); d->vt_got = NULL; }
    st = VTDecompressionSessionDecodeFrame(d->vt_vs, sb, 0, NULL, NULL);
    CFRelease(sb);
    if (st != noErr) {
        fprintf(stderr, "[ns2] AV1: VideoToolbox decode error %d, falling back to dav1d\n", (int)st);
        ns2_vt_close(d);
        return 0;
    }
    *out_pic = d->vt_got;
    d->vt_got = NULL;
    return 1;
}
static void ns2_movie_nv12_to_rgba(const uint8_t *y_base, size_t ys, const uint8_t *uv_base, size_t uvs, uint32_t w, uint32_t h, uint8_t *dst) {
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t *py = y_base + (size_t)y * ys;
        const uint8_t *puv = uv_base + (size_t)(y >> 1) * uvs;
        uint8_t *out = dst + (size_t)y * w * 4;
        uint32_t x = 0;
        for (; x + 1 < w; x += 2) {
            int u = (int)puv[x] - 128;
            int v = (int)puv[x + 1] - 128;
            int rv = 117489 * v;
            int guv = -13975 * u - 34925 * v;
            int bu = 138438 * u;
            int c0 = 76309 * ((int)py[x] - 16) + 32768;
            out[0] = ns2_clamp_u8((c0 + rv) >> 16);
            out[1] = ns2_clamp_u8((c0 + guv) >> 16);
            out[2] = ns2_clamp_u8((c0 + bu) >> 16);
            out[3] = 255;
            int c1 = 76309 * ((int)py[x + 1] - 16) + 32768;
            out[4] = ns2_clamp_u8((c1 + rv) >> 16);
            out[5] = ns2_clamp_u8((c1 + guv) >> 16);
            out[6] = ns2_clamp_u8((c1 + bu) >> 16);
            out[7] = 255;
            out += 8;
        }
        if (x < w) {
            int u = (int)puv[x & ~1u] - 128;
            int v = (int)puv[(x & ~1u) + 1] - 128;
            int c0 = 76309 * ((int)py[x] - 16) + 32768;
            out[0] = ns2_clamp_u8((c0 + 117489 * v) >> 16);
            out[1] = ns2_clamp_u8((c0 - 13975 * u - 34925 * v) >> 16);
            out[2] = ns2_clamp_u8((c0 + 138438 * u) >> 16);
            out[3] = 255;
        }
    }
}
static void ns2_movie_stage_cv(Ns2VideoDecoder *d, CVPixelBufferRef cv, int count_decode) {
    if (!cv) return;
    if (CVPixelBufferLockBaseAddress(cv, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess) return;
    uint32_t w = (uint32_t)CVPixelBufferGetWidth(cv);
    uint32_t h = (uint32_t)CVPixelBufferGetHeight(cv);
    const uint8_t *y0 = (const uint8_t *)CVPixelBufferGetBaseAddressOfPlane(cv, 0);
    const uint8_t *uv0 = (const uint8_t *)CVPixelBufferGetBaseAddressOfPlane(cv, 1);
    size_t ys = CVPixelBufferGetBytesPerRowOfPlane(cv, 0);
    size_t uvs = CVPixelBufferGetBytesPerRowOfPlane(cv, 1);
    if (!y0 || !uv0 || !w || !h) { CVPixelBufferUnlockBaseAddress(cv, kCVPixelBufferLock_ReadOnly); return; }
    uint32_t mn = 255, mx = 0, sum = 0, cnt = 0;
    for (uint32_t gy = 0; gy < 8; gy++) {
        uint32_t y = (gy * 2 + 1) * h / 16;
        const uint8_t *row = y0 + (size_t)y * ys;
        for (uint32_t gx = 0; gx < 8; gx++) {
            uint32_t v = row[(gx * 2 + 1) * w / 16];
            if (v < mn) mn = v;
            if (v > mx) mx = v;
            sum += v; cnt++;
        }
    }
    uint32_t avg = cnt ? sum / cnt : 0;
    size_t bytes = (size_t)w * 4 * h;
    pthread_mutex_lock(&ns2_movie_out.mu);
    if (!count_decode || !ns2_movie_out.has_rgba) {
        if (bytes > ns2_movie_out.rgba_cap) {
            uint8_t *nb = realloc(ns2_movie_out.rgba, bytes);
            if (nb) { ns2_movie_out.rgba = nb; ns2_movie_out.rgba_cap = bytes; }
        }
        if (ns2_movie_out.rgba && bytes <= ns2_movie_out.rgba_cap) {
            ns2_movie_nv12_to_rgba(y0, ys, uv0, uvs, w, h, ns2_movie_out.rgba);
            ns2_movie_out.rgba_w = w;
            ns2_movie_out.rgba_h = h;
            ns2_movie_out.has_rgba = 1;
            if (d) ns2_movie_out.owner = d;
        }
    }
    uint64_t idx = ns2_movie_out.decoded_frames;
    int first_vis = 0;
    if (count_decode) {
        ns2_movie_out.decoded_frames++;
        idx = ns2_movie_out.decoded_frames;
        if (mx > 24) {
            if (ns2_movie_out.nonblack_frames == 0) first_vis = 1;
            ns2_movie_out.nonblack_frames++;
        }
    }
    ns2_movie_out.last_luma_avg = avg;
    ns2_movie_out.last_luma_max = mx;
    pthread_cond_broadcast(&ns2_movie_out.cv);
    pthread_mutex_unlock(&ns2_movie_out.mu);
    CVPixelBufferUnlockBaseAddress(cv, kCVPixelBufferLock_ReadOnly);
    if (count_decode && (idx == 1 || first_vis || (idx % 60) == 0)) {
        fprintf(stderr, "[ns2] VideoToolbox pic #%llu %ux%u luma=%u/%u/%u%s\n",
                (unsigned long long)idx, w, h, mn, avg, mx, first_vis ? " (first visible)" : "");
    }
}

static void ns2_movie_sample_luma(const Dav1dPicture *pic, uint32_t *out_min, uint32_t *out_avg, uint32_t *out_max) {
    uint32_t mn = 255, mx = 0, sum = 0, cnt = 0;
    if (pic && pic->data[0] && pic->p.w > 0 && pic->p.h > 0) {
        const uint8_t *y0 = (const uint8_t *)pic->data[0];
        ptrdiff_t ys = pic->stride[0];
        int shift = pic->p.bpc > 8 ? (pic->p.bpc - 8) : 0;
        for (int gy = 0; gy < 8; gy++) {
            int y = (gy * 2 + 1) * pic->p.h / 16;
            const uint8_t *row = y0 + (ptrdiff_t)y * ys;
            for (int gx = 0; gx < 8; gx++) {
                int x = (gx * 2 + 1) * pic->p.w / 16;
                uint32_t v;
                if (pic->p.bpc <= 8) v = row[x];
                else v = ((const uint16_t *)row)[x] >> shift;
                if (v < mn) mn = v;
                if (v > mx) mx = v;
                sum += v;
                cnt++;
            }
        }
    }
    if (out_min) *out_min = cnt ? mn : 0;
    if (out_avg) *out_avg = cnt ? sum / cnt : 0;
    if (out_max) *out_max = cnt ? mx : 0;
}

static int ns2_dav1d_open(Ns2VideoDecoder *d) {
    if (!d) return 0;
    if (d->dav1d) return 1;
    Dav1dSettings s;
    dav1d_default_settings(&s);
    s.n_threads = 4;
    s.max_frame_delay = 1;
    s.apply_grain = 0;
    s.logger.callback = NULL;
    int rc = dav1d_open(&d->dav1d, &s);
    if (rc < 0) {
        d->dav1d = NULL;
        fprintf(stderr, "[ns2] dav1d_open failed: %d\n", rc);
        return 0;
    }
    fprintf(stderr, "[ns2] dav1d opened (%s, threads=%d, delay=%d)\n", dav1d_version(), s.n_threads, s.max_frame_delay);
    return 1;
}

static void ns2_dav1d_release_owner(Ns2VideoDecoder *d) {
    if (!d) return;
    pthread_mutex_lock(&ns2_movie_out.mu);
    if (ns2_movie_out.owner == d) {
        ns2_movie_out.has_rgba = 0;
        ns2_movie_out.owner = NULL;
    }
    pthread_mutex_unlock(&ns2_movie_out.mu);
}

static void ns2_movie_yuv_to_rgba(const Dav1dPicture *pic, uint8_t *dst, uint32_t dst_w, uint32_t dst_h);

static void ns2_movie_stage_pic(Ns2VideoDecoder *d, const Dav1dPicture *pic, int count_decode) {
    if (!pic || !pic->data[0] || pic->p.w <= 0 || pic->p.h <= 0) return;
    uint32_t mn = 0, avg = 0, mx = 0;
    ns2_movie_sample_luma(pic, &mn, &avg, &mx);
    uint32_t w = (uint32_t)pic->p.w, h = (uint32_t)pic->p.h;
    size_t bytes = (size_t)w * 4 * h;
    pthread_mutex_lock(&ns2_movie_out.mu);
    if (!count_decode || !ns2_movie_out.has_rgba) {
        if (bytes > ns2_movie_out.rgba_cap) {
            uint8_t *nb = realloc(ns2_movie_out.rgba, bytes);
            if (nb) { ns2_movie_out.rgba = nb; ns2_movie_out.rgba_cap = bytes; }
        }
        if (ns2_movie_out.rgba && bytes <= ns2_movie_out.rgba_cap) {
            ns2_movie_yuv_to_rgba(pic, ns2_movie_out.rgba, w, h);
            ns2_movie_out.rgba_w = w;
            ns2_movie_out.rgba_h = h;
            ns2_movie_out.has_rgba = 1;
            if (d) ns2_movie_out.owner = d;
        }
    }
    uint64_t idx = ns2_movie_out.decoded_frames;
    int first_vis = 0;
    if (count_decode) {
        ns2_movie_out.decoded_frames++;
        idx = ns2_movie_out.decoded_frames;
        if (mx > 24) {
            if (ns2_movie_out.nonblack_frames == 0) first_vis = 1;
            ns2_movie_out.nonblack_frames++;
        }
    }
    ns2_movie_out.last_luma_avg = avg;
    ns2_movie_out.last_luma_max = mx;
    pthread_cond_broadcast(&ns2_movie_out.cv);
    pthread_mutex_unlock(&ns2_movie_out.mu);
    if (count_decode && (idx == 1 || first_vis || (idx % 60) == 0)) {
        int cr = (pic->seq_hdr && pic->seq_hdr->color_range != 0) ? 1 : 0;
        fprintf(stderr, "[ns2] dav1d pic #%llu %dx%d bpc=%d layout=%d range=%d luma=%u/%u/%u%s\n",
                (unsigned long long)idx, pic->p.w, pic->p.h, pic->p.bpc, (int)pic->p.layout, cr,
                mn, avg, mx, first_vis ? " (first visible)" : "");
    }
}

static void ns2_movie_yuv_to_rgba(const Dav1dPicture *pic, uint8_t *dst, uint32_t dst_w, uint32_t dst_h) {
    int sw = pic->p.w, sh = pic->p.h;
    int full = (pic->seq_hdr && pic->seq_hdr->color_range != 0) ? 1 : 0;
    const uint8_t *y_base = (const uint8_t *)pic->data[0];
    const uint8_t *u_base = (const uint8_t *)pic->data[1];
    const uint8_t *v_base = (const uint8_t *)pic->data[2];
    ptrdiff_t ys = pic->stride[0], cs = pic->stride[1];
    /* Fast path: 8-bit 4:2:0 at exact target resolution (FEFW: 2560x1440 BT.709 limited range). */
    if (pic->p.bpc == 8 && pic->p.layout == DAV1D_PIXEL_LAYOUT_I420 && u_base && v_base
        && (uint32_t)sw == dst_w && (uint32_t)sh == dst_h) {
        for (uint32_t y = 0; y < dst_h; y++) {
            const uint8_t *py = y_base + (ptrdiff_t)y * ys;
            const uint8_t *pu = u_base + (ptrdiff_t)(y >> 1) * cs;
            const uint8_t *pv = v_base + (ptrdiff_t)(y >> 1) * cs;
            uint8_t *out = dst + (size_t)y * dst_w * 4;
            uint32_t x = 0;
            if (!full) {
                for (; x + 1 < dst_w; x += 2) {
                    int u = (int)pu[x >> 1] - 128;
                    int v = (int)pv[x >> 1] - 128;
                    int rv = 117489 * v;
                    int guv = -13975 * u - 34925 * v;
                    int bu = 138438 * u;
                    int c0 = 76309 * ((int)py[x] - 16) + 32768;
                    out[0] = ns2_clamp_u8((c0 + rv) >> 16);
                    out[1] = ns2_clamp_u8((c0 + guv) >> 16);
                    out[2] = ns2_clamp_u8((c0 + bu) >> 16);
                    out[3] = 255;
                    int c1 = 76309 * ((int)py[x + 1] - 16) + 32768;
                    out[4] = ns2_clamp_u8((c1 + rv) >> 16);
                    out[5] = ns2_clamp_u8((c1 + guv) >> 16);
                    out[6] = ns2_clamp_u8((c1 + bu) >> 16);
                    out[7] = 255;
                    out += 8;
                }
            } else {
                for (; x + 1 < dst_w; x += 2) {
                    int u = (int)pu[x >> 1] - 128;
                    int v = (int)pv[x >> 1] - 128;
                    int rv = 103206 * v;
                    int guv = -12276 * u - 30679 * v;
                    int bu = 121608 * u;
                    int c0 = ((int)py[x] << 16) + 32768;
                    out[0] = ns2_clamp_u8((c0 + rv) >> 16);
                    out[1] = ns2_clamp_u8((c0 + guv) >> 16);
                    out[2] = ns2_clamp_u8((c0 + bu) >> 16);
                    out[3] = 255;
                    int c1 = ((int)py[x + 1] << 16) + 32768;
                    out[4] = ns2_clamp_u8((c1 + rv) >> 16);
                    out[5] = ns2_clamp_u8((c1 + guv) >> 16);
                    out[6] = ns2_clamp_u8((c1 + bu) >> 16);
                    out[7] = 255;
                    out += 8;
                }
            }
            if (x < dst_w) {
                int u = (int)pu[x >> 1] - 128;
                int v = (int)pv[x >> 1] - 128;
                int c0 = full ? (((int)py[x] << 16) + 32768) : (76309 * ((int)py[x] - 16) + 32768);
                int rv = (full ? 103206 : 117489) * v;
                int guv = -(full ? 12276 : 13975) * u - (full ? 30679 : 34925) * v;
                int bu = (full ? 121608 : 138438) * u;
                out[0] = ns2_clamp_u8((c0 + rv) >> 16);
                out[1] = ns2_clamp_u8((c0 + guv) >> 16);
                out[2] = ns2_clamp_u8((c0 + bu) >> 16);
                out[3] = 255;
            }
        }
        return;
    }
    /* General fallback: any layout, 10-bit, or scaled size. */
    int ss_x = (pic->p.layout == DAV1D_PIXEL_LAYOUT_I420 || pic->p.layout == DAV1D_PIXEL_LAYOUT_I422) ? 1 : 0;
    int ss_y = (pic->p.layout == DAV1D_PIXEL_LAYOUT_I420) ? 1 : 0;
    int has_uv = (pic->p.layout != DAV1D_PIXEL_LAYOUT_I400) && u_base && v_base;
    int shift = pic->p.bpc > 8 ? (pic->p.bpc - 8) : 0;
    for (uint32_t dy = 0; dy < dst_h; dy++) {
        uint32_t sy = (uint32_t)(((uint64_t)dy * (uint32_t)sh) / dst_h);
        const uint8_t *py = y_base + (ptrdiff_t)sy * ys;
        const uint8_t *pu = has_uv ? (u_base + (ptrdiff_t)(sy >> ss_y) * cs) : NULL;
        const uint8_t *pv = has_uv ? (v_base + (ptrdiff_t)(sy >> ss_y) * cs) : NULL;
        uint8_t *out = dst + (size_t)dy * dst_w * 4;
        for (uint32_t dx = 0; dx < dst_w; dx++) {
            uint32_t sx = (uint32_t)(((uint64_t)dx * (uint32_t)sw) / dst_w);
            int yv = (pic->p.bpc <= 8) ? (int)py[sx] : (int)(((const uint16_t *)py)[sx] >> shift);
            int u = 0, v = 0;
            if (has_uv) {
                uint32_t cx = sx >> ss_x;
                u = ((pic->p.bpc <= 8) ? (int)pu[cx] : (int)(((const uint16_t *)pu)[cx] >> shift)) - 128;
                v = ((pic->p.bpc <= 8) ? (int)pv[cx] : (int)(((const uint16_t *)pv)[cx] >> shift)) - 128;
            }
            int c = full ? ((yv << 16) + 32768) : (76309 * (yv - 16) + 32768);
            int rv = (full ? 103206 : 117489) * v;
            int guv = -(full ? 12276 : 13975) * u - (full ? 30679 : 34925) * v;
            int bu = (full ? 121608 : 138438) * u;
            out[0] = ns2_clamp_u8((c + rv) >> 16);
            out[1] = ns2_clamp_u8((c + guv) >> 16);
            out[2] = ns2_clamp_u8((c + bu) >> 16);
            out[3] = 255;
            out += 4;
        }
    }
}
#endif

/* Copy the latest AV1 decoded frame into an RGBA8/BGRA8 staging buffer for GPU upload (nvn_mtl.m).
   swap_rb: write the picture as BGRA instead of RGBA (the destination texture is BGRA8). Folding the channel swap into
   the copy is the whole point: ns2_movie_yuv_to_rgba already produced RGBA at the clip's size, and swapping afterwards
   scanned all 2560x1440x4 = 14.7 MB a second time on the submit thread for every picture. */
int ns2_movie_copy_rgba(uint8_t *dst, uint32_t dst_w, uint32_t dst_h, int swap_rb, uint64_t *out_frame, uint32_t *out_luma_avg, uint32_t *out_luma_max) {
#ifdef HAVE_DAV1D
    if (!dst || !dst_w || !dst_h) return 0;
    pthread_mutex_lock(&ns2_movie_out.mu);
    if (!ns2_movie_out.has_rgba || !ns2_movie_out.rgba || !ns2_movie_out.rgba_w || !ns2_movie_out.rgba_h) {
        pthread_mutex_unlock(&ns2_movie_out.mu);
        return 0;
    }
    uint32_t sw = ns2_movie_out.rgba_w, sh = ns2_movie_out.rgba_h;
    /* Little-endian: RGBA bytes R,G,B,A read as the word 0xAABBGGRR, BGRA as 0xAARRGGBB - the same word with R and B
       exchanged. ns2_movie_yuv_to_rgba wrote R at byte 0; the old present path swapped byte 0 with byte 2 over the whole
       buffer, which this does in the pass that already touches every pixel. */
#define NS2_RB(px) ((uint32_t)(((px) & 0xFF00FF00u) | (((px) & 0xFFu) << 16) | (((px) >> 16) & 0xFFu)))
    if (sw == dst_w && sh == dst_h) {
        if (!swap_rb) {
            memcpy(dst, ns2_movie_out.rgba, (size_t)dst_w * 4 * dst_h);
        } else {
            const uint32_t *src = (const uint32_t *)(const void *)ns2_movie_out.rgba;
            uint32_t *out = (uint32_t *)(void *)dst;
            size_t n = (size_t)dst_w * dst_h;
            for (size_t i = 0; i < n; i++) out[i] = NS2_RB(src[i]);
        }
    } else {
        const uint32_t *src = (const uint32_t *)(const void *)ns2_movie_out.rgba;
        uint32_t *out = (uint32_t *)(void *)dst;
        for (uint32_t y = 0; y < dst_h; y++) {
            uint32_t sy = (uint32_t)(((uint64_t)y * sh) / dst_h);
            const uint32_t *srow = src + (size_t)sy * sw;
            uint32_t *drow = out + (size_t)y * dst_w;
            for (uint32_t x = 0; x < dst_w; x++) {
                uint32_t px = srow[(size_t)(((uint64_t)x * sw) / dst_w)];
                drow[x] = swap_rb ? NS2_RB(px) : px;
            }
        }
    }
#undef NS2_RB
    if (out_frame) *out_frame = ns2_movie_out.decoded_frames;
    if (out_luma_avg) *out_luma_avg = ns2_movie_out.last_luma_avg;
    if (out_luma_max) *out_luma_max = ns2_movie_out.last_luma_max;
    pthread_mutex_unlock(&ns2_movie_out.mu);
    return 1;
#else
    (void)dst; (void)dst_w; (void)dst_h; (void)swap_rb; (void)out_frame; (void)out_luma_avg; (void)out_luma_max;
    return 0;
#endif
}
static Ns2VideoFrame *ns2_vf_get(void *self) {
    if (!self) return NULL;
    for (int i = 0; i < NS2_MOVIE_VF; i++) if (ns2_vfs[i].self == self) return &ns2_vfs[i];
    for (int i = 0; i < NS2_MOVIE_VF; i++) if (!ns2_vfs[i].self) { ns2_vfs[i].self = self; return &ns2_vfs[i]; }
    return NULL;
}
static Ns2VideoDecoder *ns2_vd_get(void *self) {
    if (!self) return NULL;
    for (int i = 0; i < NS2_MOVIE_VD; i++) if (ns2_vds[i].self == self) return &ns2_vds[i];
    for (int i = 0; i < NS2_MOVIE_VD; i++) if (!ns2_vds[i].self) {
        ns2_vds[i].self = self;
        if (!ns2_vds[i].mu_init) { pthread_mutex_init(&ns2_vds[i].mu, NULL); ns2_vds[i].mu_init = 1; }
        return &ns2_vds[i];
    }
    return NULL;
}
/* TOTK_MOVIE_TRACE=1: each player call into the movie API with its guest call site (the player is main+0x19011a0, run on
   its own thread by an nn::os message loop). With it, 2026-12-01: Acquire <- 0x1901568 once, then Release <- 0x19014f4 and
   Stop <- 0x190176c from the player's stop branch; neither the skip path (0x1906b58) nor the stop request (0x1901b00)
   runs. The game shows one frame of the opening film under the date card by design. */
static int ns2_movie_trace(void) { static int on = -1; if (on < 0) on = getenv("TOTK_MOVIE_TRACE") != NULL; return on; }
static void ns2_movie_where(const char *what) {
    if (!ns2_movie_trace()) return;
    uint64_t fp = 0, lr = 0;
    fprintf(stderr, "[ns2-trace] %s", what);
    if (runtime_guest_caller(&fp, &lr)) {
        char where[80] = {0};
        runtime_describe_address(lr, where, sizeof where);
        fprintf(stderr, " <- %s", where);
    }
    fprintf(stderr, "\n");
    if (what[0] == 'S' || what[0] == 'R' || what[0] == 'V' || what[0] == 'F') {   /* Stop / Release / ~VideoDecoder / Finalize: full guest stack */
        fprintf(stderr, "[ns2-trace]   调用链:\n");
        runtime_trace_guest(fp, lr);
    }
}
static void ns2_vf_ctor(void *self) { Ns2VideoFrame *f = ns2_vf_get(self); if (f) { f->buf = NULL; f->buf_size = 0; f->eos = 0; f->pixel_storage = 0; f->timestamp = 0; } }
static void ns2_vf_clear(void *self) { Ns2VideoFrame *f = ns2_vf_get(self); if (f) { f->buf = NULL; f->buf_size = 0; f->eos = 0; f->timestamp = 0; } }
static Result ns2_vf_set_buffer(void *self, void *buf, size_t n) { Ns2VideoFrame *f = ns2_vf_get(self); if (!f) return RES_FAIL; f->buf = buf; f->buf_size = n;
    { static _Atomic long c; long k = atomic_fetch_add(&c, 1); if (k < 6) fprintf(stderr, "[ns2] VideoFrame %p SetBuffer %p %zu bytes\n", self, buf, n); }
    return RES_OK; }
static Result ns2_vf_get_buffer(void *self, void **buf, size_t *n) {
    Ns2VideoFrame *f = ns2_vf_get(self); if (!f) return RES_FAIL;
    if (buf) *buf = f->buf; if (n) *n = f->buf_size; return f->buf ? RES_OK : RES_FAIL;
}
static Result ns2_vf_set_pixel(void *self, uint32_t type) { Ns2VideoFrame *f = ns2_vf_get(self); if (!f) return RES_FAIL; f->pixel_storage = type; return RES_OK; }
static Result ns2_vf_get_ts(void *self, int64_t *out) {
    Ns2VideoFrame *f = ns2_vf_get(self); if (!f) return RES_FAIL; ns2_movie_where("GetTimeStamp"); if (out) *out = f->timestamp; return RES_OK; }
static Result ns2_vf_set_eos(void *self, unsigned on) { Ns2VideoFrame *f = ns2_vf_get(self); if (!f) return RES_FAIL; f->eos = on ? 1 : 0; return RES_OK; }
static Result ns2_vf_get_eos(void *self, uint8_t *out) {
    Ns2VideoFrame *f = ns2_vf_get(self);
    ns2_movie_where("GetEndOfStreamState");
    if (ns2_movie_trace()) fprintf(stderr, "[ns2-trace]   eos self=%p entry=%p out=%p -> %d\n", self, (void *)f, (void *)out, f ? f->eos : -1);
    if (!f) return RES_FAIL; if (out) *out = f->eos; return RES_OK; }
/* Guest x19 at the call. _runtime_hle_switch does not touch x19, and this naked entry runs before any C
   prologue, so the value is still the caller's (main+0x19020e8 leaves the movie player in x19). */
uint64_t ns2_movie_x19;
/* The value GetNativeHandle writes. 0x1900c60 then builds a node around it: nvnNativeImageInitialize
   and nvnTextureInitializeFromNativeImage (overridden below) have to accept this and no other value. */
#define NS2_MOVIE_IMAGE 0x4d000001u
static uint32_t ns2_movie_w, ns2_movie_h;
static int ns2_movie_want(void) {
    static int want = -1;
    if (want < 0) { const char *e = getenv("TOTK_MOVIE_FRAMES"); want = e ? atoi(e) : 0; }
    return want;
}
extern void *nvn_slot_fn(const char *name);
extern char runtime_hle_thunks[];

/* main+0x1902740(picture, handle): picture is [player+0x238]. It aborts unless [+0xc]==1 and [+0x38]==1.
   0x1900c60(sentinel, handle) inserts a node when the handle is new. An empty list is a circle whose
   next and prev (picture+0xe0 and picture+0xd8) both point at the sentinel (picture+0xd8). The constructor
   leaves them 0, and the lookup loads [head+0x10] with no null check, so a handle returned into that
   state faults before the node is built. Prime those two words first. The node-finish call is
   nvnSyncInitialize(node+0x298, device): the sync sits after the 0x80-byte texture, so it does not
   overlap tex_t. */
static uint32_t ns2_movie_registered_handle(void *frame) {
    uint64_t player = ns2_movie_x19;
    static int logs;
    int log = logs < 8;
    if (log) logs++;
    if (!player) { if (log) fprintf(stderr, "[ns2] movie player x19 is 0\n"); return 0; }
    uint64_t picture = 0;
    memcpy(&picture, (void *)(uintptr_t)(player + 0x238), 8);
    if (!picture) { if (log) fprintf(stderr, "[ns2] movie picture is 0 (player %llx)\n", (unsigned long long)player); return 0; }
    uint32_t state = 0, mode = 0, width = 0, height = 0;
    memcpy(&state, (void *)(uintptr_t)(picture + 0xc), 4);
    memcpy(&mode, (void *)(uintptr_t)(picture + 0x38), 4);
    memcpy(&width, (void *)(uintptr_t)(picture + 0x10), 4);
    memcpy(&height, (void *)(uintptr_t)(picture + 0x18), 4);
    uint64_t node = 0, sentinel = picture + 0xd8;
    memcpy(&node, (void *)(uintptr_t)(picture + 0xe0), 8);
    uint32_t found = 0;
    int n = 0;
    for (uint64_t cur = node; cur && cur != sentinel && n < 8; n++) {
        uint32_t id = 0; uint64_t next = 0;
        memcpy(&id, (void *)(uintptr_t)(cur + 0x10), 4);
        memcpy(&next, (void *)(uintptr_t)(cur + 8), 8);
        if (log) fprintf(stderr, "[ns2] movie node %d %llx handle=%#x\n", n, (unsigned long long)cur, id);
        if (!found && id) found = id;
        cur = next;
    }
    if (log) fprintf(stderr, "[ns2] movie player=%llx picture=%llx state=%u mode=%u %ux%u nodes=%d handle=%#x\n",
        (unsigned long long)player, (unsigned long long)picture, state, mode, width, height, n, found);
    (void)frame;
    if (state != 1 || mode != 1) return 0;
    ns2_movie_w = width; ns2_movie_h = height;
    if (found) return found;
    /* head 0 is the constructor's empty list: the lookup loads [head+0x10] with no null check.
       A head that already equals the sentinel is a real empty circle and can take the new node. */
    if (!node) {
        uint64_t prev = 0;
        memcpy(&prev, (void *)(uintptr_t)(picture + 0xd8), 8);
        if (prev && prev != sentinel) {
            if (log) fprintf(stderr, "[ns2] movie list prev %llx is not the sentinel\n", (unsigned long long)prev);
            return 0;
        }
        memcpy((void *)(uintptr_t)(picture + 0xd8), &sentinel, 8);
        memcpy((void *)(uintptr_t)(picture + 0xe0), &sentinel, 8);
        fprintf(stderr, "[ns2] movie list primed %llx (%ux%u)\n", (unsigned long long)sentinel, width, height);
    }
    /* 0x1902bf0 copies this picture's texture into whatever [picture+0x80]'s vtable+0x20 returns. */
    static int src_named;
    if (!src_named++) {
        uint64_t obj = 0, vt = 0, fn = 0;
        memcpy(&obj, (void *)(uintptr_t)(picture + 0x80), 8);
        if (obj) memcpy(&vt, (void *)(uintptr_t)obj, 8);
        if (vt) memcpy(&fn, (void *)(uintptr_t)(vt + 0x20), 8);
        char nm[160] = {0};
        uintptr_t t0 = (uintptr_t)runtime_hle_thunks;
        if (fn >= t0 && (fn - t0) % 16 == 0 && (fn - t0) / 16 < 4096)
            runtime_hle_describe((unsigned)((fn - t0) / 16), nm, sizeof nm);
        else runtime_describe_address(fn, nm, sizeof nm);
        fprintf(stderr, "[ns2] movie copy-source obj=%llx vt=%llx fn=%llx %s\n",
            (unsigned long long)obj, (unsigned long long)vt, (unsigned long long)fn, nm);
    }
    return NS2_MOVIE_IMAGE;
}
/* Accept only the handle minted above. Anything else is the SDK's own native image. */
static int ns2_movie_image_init(void *image, const void *builder) {
    uint32_t handle = 0;
    if (builder) memcpy(&handle, (const char *)builder + 8, 4);
    if (handle == NS2_MOVIE_IMAGE && image) {
        memset(image, 0, 0x1a0);
        memcpy(image, &handle, 4);
        fprintf(stderr, "[ns2] NativeImageInitialize movie %#x\n", handle);
        return 1;
    }
    typedef int (*fn_t)(void *, const void *);
    static fn_t real;
    if (!real) real = (fn_t)runtime_symbol("_Z24nvnNativeImageInitializeP14NVNnativeImagePK21NVNnativeImageBuilder");
    return real ? real(image, builder) : 0;
}
static void ns2_movie_image_fini(void *image) {
    uint32_t handle = 0;
    if (image) memcpy(&handle, image, 4);
    if (handle == NS2_MOVIE_IMAGE) {
        memset(image, 0, 0x1a0);
        return;
    }
    typedef void (*fn_t)(void *);
    static fn_t real;
    if (!real) real = (fn_t)runtime_symbol("_Z22nvnNativeImageFinalizeP14NVNnativeImage");
    if (real) real(image);
}
/* The node stores the NVNtexture at +0x218. A linear RGBA8 sRGB image of the picture size, one solid
   colour, so a shown frame is distinguishable from the black clear. The decoded bitstream is not
   decoded; this only proves the picture node is sampled. */
static int ns2_movie_tex_init(void *texture, const void *image) {
    uint32_t handle = 0;
    if (image) memcpy(&handle, image, 4);
    if (handle != NS2_MOVIE_IMAGE || !texture) {
        typedef int (*fn_t)(void *, const void *);
        static fn_t real;
        if (!real) real = (fn_t)runtime_symbol("_Z35nvnTextureInitializeFromNativeImageP10NVNtextureP14NVNnativeImage");
        return real ? real(texture, image) : 0;
    }
    uint32_t w = ns2_movie_w ? ns2_movie_w : 2560, h = ns2_movie_h ? ns2_movie_h : 1440;
    if (w < 1 || h < 1 || (uint64_t)w * h > (32u << 20) / 4) {
        fprintf(stderr, "[ns2] movie texture size %ux%u refused\n", w, h);
        return 0;
    }
    static unsigned char pool[0x100];
    static int ready;
    if (!ready) {
        size_t cap = 32u << 20;
        uint8_t *mem = mmap(NULL, cap, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (mem == MAP_FAILED) { fprintf(stderr, "[ns2] movie texture mmap failed\n"); return 0; }
        ns2_movie_pool_mem = mem;
        typedef void (*vfn)(void *);
        typedef void (*sto_fn)(void *, void *, size_t);
        typedef void (*flg_fn)(void *, int);
        typedef int (*init_fn)(void *, const void *);
        unsigned char bld[0x40];
        vfn sdef = nvn_slot_fn("nvnMemoryPoolBuilderSetDefaults");
        sto_fn ssto = nvn_slot_fn("nvnMemoryPoolBuilderSetStorage");
        flg_fn sflg = nvn_slot_fn("nvnMemoryPoolBuilderSetFlags");
        init_fn pinit = nvn_slot_fn("nvnMemoryPoolInitialize");
        sdef(bld); ssto(bld, mem, cap); sflg(bld, 0x4 | 0x20);
        if (!pinit(pool, bld)) { fprintf(stderr, "[ns2] movie pool init failed\n"); return 0; }
        ready = 1;
        fprintf(stderr, "[ns2] movie pool %p %ux%u\n", (void *)mem, w, h);
    }
    typedef void (*vfn)(void *);
    typedef void (*sz_fn)(void *, int, int);
    typedef void (*i_fn)(void *, int);
    typedef void (*st_fn)(void *, void *, int64_t);
    typedef int (*init_fn)(void *, const void *);
    unsigned char tb[0x80];
    vfn tdef = nvn_slot_fn("nvnTextureBuilderSetDefaults");
    sz_fn tsize = nvn_slot_fn("nvnTextureBuilderSetSize2D");
    i_fn tfmt = nvn_slot_fn("nvnTextureBuilderSetFormat");
    i_fn ttgt = nvn_slot_fn("nvnTextureBuilderSetTarget");
    i_fn tflg = nvn_slot_fn("nvnTextureBuilderSetFlags");
    st_fn tstorage = nvn_slot_fn("nvnTextureBuilderSetStorage");
    init_fn tini = nvn_slot_fn("nvnTextureInitialize");
    tdef(tb); tsize(tb, (int)w, (int)h); tfmt(tb, 0x38); ttgt(tb, 1); tflg(tb, 0x10); tstorage(tb, pool, 0);
    int ok = tini(texture, tb);
    fprintf(stderr, "[ns2] movie texture %p %ux%u -> %d\n", texture, w, h, ok);
    return ok ? 1 : 0;
}
__attribute__((used, noinline)) static Result ns2_vf_native_body(void *self, void *handle) {
    static _Atomic long c; long k = atomic_fetch_add(&c, 1);
    if (k < 4) { fprintf(stderr, "[ns2] VideoFrame %p GetNativeHandle #%ld handle=%p\n", self, k, handle);
        uint64_t fp = 0, lr = 0; if (runtime_guest_caller(&fp, &lr)) { fprintf(stderr, "[ns2]   调用链:\n"); runtime_trace_guest(fp, lr); } }
    /* The caller passes a 4-byte out parameter (main+0x19020ec does `add x1,sp,#0xc; bl GetNativeHandle`).
       main+0x1902740 looks that value up in the picture object's own list. A made-up value
       (TOTK_MOVIE_HANDLE) reaches that lookup before the picture is ready and AbortImpl fires. */
    { const char *h = getenv("TOTK_MOVIE_HANDLE");
      if (h && handle) { *(uint32_t *)handle = (uint32_t)strtoul(h, NULL, 0); return RES_OK; } }
    { uint64_t fp = 0, lr = 0; char where[80] = {0};
      if (runtime_guest_caller(&fp, &lr)) runtime_describe_address(lr, where, sizeof where);
      if (!strcmp(where, "main+0x19020f0")) {
          /* 0x1900d80, after it builds the native image, calls the function at *(main+0x2170148).
             That slot is a vtable filled at runtime; name it once so the upload side is known. */
          static int named;
          if (!named++) {
              uint64_t base = lr - 0x19020f0;
              static const uint64_t offs[] = { 0x148, 0x178, 0x198, 0x1a0 };
              for (unsigned i = 0; i < sizeof offs / sizeof offs[0]; i++) {
                  uint64_t slot = 0, fn = 0;
                  memcpy(&slot, (void *)(uintptr_t)(base + 0x2170000 + offs[i]), 8);
                  if (slot) memcpy(&fn, (void *)(uintptr_t)slot, 8);
                  char nm[160] = {0};
                  uintptr_t t0 = (uintptr_t)runtime_hle_thunks;
                  if (fn >= t0 && (fn - t0) % 16 == 0 && (fn - t0) / 16 < 4096)
                      runtime_hle_describe((unsigned)((fn - t0) / 16), nm, sizeof nm);
                  else runtime_describe_address(fn, nm, sizeof nm);
                  fprintf(stderr, "[ns2] movie slot +%#llx = %llx fn %llx %s\n",
                      (unsigned long long)offs[i], (unsigned long long)slot, (unsigned long long)fn, nm);
              }
          }
          uint32_t id = ns2_movie_registered_handle(self);
          if (id && handle) {
#ifdef HAVE_DAV1D
              Ns2VideoFrame *vf = ns2_vf_get(self);
              if (vf && vf->has_pic) {
                  if (vf->cv_pic) ns2_movie_stage_cv(NULL, vf->cv_pic, 0);
                  else if (vf->pic.data[0]) ns2_movie_stage_pic(NULL, &vf->pic, 0);
                  ns2_pic_release(&vf->pic, &vf->cv_pic, &vf->has_pic);
              }
#endif
              *(uint32_t *)handle = id;
              static int regs; if (regs++ < 3) fprintf(stderr, "[ns2] GetNativeHandle -> registered %#x\n", id);
              return RES_OK; } } }
    if (handle) memset(handle, 0, 16);
    return RES_FAIL;
}
__attribute__((naked)) static Result ns2_vf_native(void *self, void *handle) {
    __asm__ volatile(
        "adrp x16, _ns2_movie_x19@PAGE\n\t"
        "str x19, [x16, _ns2_movie_x19@PAGEOFF]\n\t"
        "b _ns2_vf_native_body\n\t");
}
#ifdef HAVE_DAV1D
/* AcquireVideoFrame runs on the player's message loop. Sleeping there also
   stalls packet submission, releases and control messages. Keep the head in
   the queue and wake its SystemEvent at the PTS instead. The side table lives
   longer than a decoder (including its mutex and guest event). A callback
   must own the current ticket before touching either the event or its slot. */
typedef struct { Ns2VideoDecoder *decoder; } MovieWake;
static pthread_mutex_t movie_wake_mu = PTHREAD_MUTEX_INITIALIZER;
static MovieWake *movie_wakes[NS2_MOVIE_VD];

static void movie_wake_fire(void *ctx) {
    MovieWake *wake = ctx;
    Ns2VideoDecoder *d = wake->decoder;
    pthread_mutex_lock(&movie_wake_mu);
    if (movie_wakes[d - ns2_vds] == wake) {
        movie_wakes[d - ns2_vds] = NULL;
        hle_signal_system_event(d->out_event);
    }
    pthread_mutex_unlock(&movie_wake_mu);
    free(wake);
}

/* Called under d->mu. Cancellation also waits out an in-progress signal
   before Flush clears the event or the destructor unbinds it. */
static void movie_wake_cancel(Ns2VideoDecoder *d) {
    pthread_mutex_lock(&movie_wake_mu);
    movie_wakes[d - ns2_vds] = NULL;
    pthread_mutex_unlock(&movie_wake_mu);
}

static int movie_wake_pending(Ns2VideoDecoder *d) {
    pthread_mutex_lock(&movie_wake_mu);
    int pending = movie_wakes[d - ns2_vds] != NULL;
    pthread_mutex_unlock(&movie_wake_mu);
    return pending;
}

static int movie_wake_after(Ns2VideoDecoder *d, int64_t delay) {
    if (!d->out_bound) return 1;  /* polling client */
    if (movie_wake_pending(d)) return 1;
    MovieWake *wake = malloc(sizeof *wake);
    if (!wake) return 0;
    wake->decoder = d;
    ns2_clear_event(d->out_event);
    pthread_mutex_lock(&movie_wake_mu);
    movie_wakes[d - ns2_vds] = wake;
    pthread_mutex_unlock(&movie_wake_mu);
    dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, delay),
                     dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), wake, movie_wake_fire);
    return 1;
}

static void ns2_vd_clear_queues(Ns2VideoDecoder *d) {
    if (!d) return;
    movie_wake_cancel(d);
    d->last_pts = 0;
    while (d->q_count > 0) {
        Ns2MoviePic *s = &d->q[d->q_head];
        ns2_pic_release(&s->pic, &s->cv_pic, &s->has_pic);
        memset(s, 0, sizeof *s);
        d->q_head = (d->q_head + 1) % NS2_MOVIE_Q;
        d->q_count--;
    }
    for (int i = 0; i < d->nframes; i++) {
        Ns2VideoFrame *vf = ns2_vf_get(d->frames[i]);
        if (vf) {
            ns2_pic_release(&vf->pic, &vf->cv_pic, &vf->has_pic);
            vf->busy = 0;
        }
    }
}

static int ns2_vd_push_slot(Ns2VideoDecoder *d, Dav1dPicture *pic, CVPixelBufferRef cv_pic, int64_t ts_ns, uint8_t eos) {
    if (!d || d->q_count >= NS2_MOVIE_Q) return 0;
    int tail = (d->q_head + d->q_count) % NS2_MOVIE_Q;
    Ns2MoviePic *s = &d->q[tail];
    memset(s, 0, sizeof *s);
    if (cv_pic) { s->cv_pic = cv_pic; s->has_pic = 1; }
    else if (pic) { s->pic = *pic; s->has_pic = 1; }
    s->ts_ns = ts_ns;
    s->eos = eos;
    d->q_count++;
    return 1;
}
#endif

static void ns2_vd_ctor(void *self) { (void)ns2_vd_get(self); }
static void ns2_vd_dtor(void *self) {
    Ns2VideoDecoder *d = ns2_vd_get(self); if (!d) return;
    ns2_movie_where("VideoDecoder::~VideoDecoder");
    /* Not movie_stopped() here: between two clips this decoder is destroyed while the next one already shows pictures,
       and the hold would end early. Its own end of stream stops it (ns2_vd_acquire), and 0.5 s of silence does the rest. */
#ifdef HAVE_DAV1D
    if (d->mu_init) pthread_mutex_lock(&d->mu);
    ns2_vd_clear_queues(d);
    if (d->mu_init) pthread_mutex_unlock(&d->mu);
    ns2_dav1d_release_owner(d);
    ns2_vt_close(d);
    if (d->dav1d) dav1d_close(&d->dav1d);
#endif
    /* Finalize 与 Initialize 可循环复用同一 side-table 槽：必须先销毁 SDK 内核
     * 事件（DestroySystemEvent→svc CloseHandle→O_EVENT_W 关闭时 se_unbind 解绑
     * g_se），否则下一次 hle_bind_system_event 的 se_find 命中旧绑定直接返回，
     * 而事件缓冲已被 memset 清零（[0x28]=0），游戏 InitializeMultiWaitHolder
     * 校验类型字节失败即 AbortImpl。销毁须在客体线程上执行（dtor 由游戏调用）。 */
    static void (*destroy)(void *);
    if (!destroy) destroy = (void (*)(void *))runtime_symbol("_ZN2nn2os18DestroySystemEventEPNS0_15SystemEventTypeE");
    if (destroy) {
        if (d->in_bound) { destroy(d->in_event); fprintf(stderr, "[ns2] VideoDecoder %p destroyed in_event=%p\n", self, (void *)d->in_event); }
        if (d->out_bound) { destroy(d->out_event); fprintf(stderr, "[ns2] VideoDecoder %p destroyed out_event=%p\n", self, (void *)d->out_event); }
    }
    if (d->mu_init) pthread_mutex_destroy(&d->mu);
    for (int i = 0; i < NS2_MOVIE_VD; i++) if (ns2_vds[i].self == self) { memset(&ns2_vds[i], 0, sizeof ns2_vds[i]); break; }
}
static Result ns2_vd_init(void *self, void *work, size_t n, uint32_t mime, uint32_t fmt, uint32_t mode) {
    (void)work;
    { static int no = -1; if (no < 0) no = getenv("TOTK_MOVIE_NOINIT") != NULL;
      if (no) { fprintf(stderr, "[ns2] VideoDecoder %p Initialize refused (TOTK_MOVIE_NOINIT)\n", self); return RES_FAIL; } }
    Ns2VideoDecoder *d = ns2_vd_get(self);
    if (!d) return RES_FAIL;
    fprintf(stderr, "[ns2] VideoDecoder %p Initialize mime=%u fmt=%u mode=%u work=%zu\n", self, mime, fmt, mode, n);
#ifdef HAVE_DAV1D
    pthread_mutex_lock(&d->mu);
    ns2_vd_clear_queues(d);
    d->started = 0;
    d->acquired = 0;
    d->clock = (Ns2MovieClock){0};   /* a new clip anchors its clock on its own first picture */
    d->dropped = 0;
    pthread_mutex_unlock(&d->mu);
    movie_stopped();
    ns2_dav1d_release_owner(d);
    pthread_mutex_lock(&ns2_movie_out.mu);
    ns2_movie_out.has_rgba = 0;
    ns2_movie_out.decoded_frames = 0;
    ns2_movie_out.nonblack_frames = 0;
    ns2_movie_out.last_luma_avg = 0;
    ns2_movie_out.last_luma_max = 0;
    pthread_mutex_unlock(&ns2_movie_out.mu);
    ns2_vt_close(d);
    d->vt_soft = !ns2_hw_av1();
    if (d->dav1d) dav1d_close(&d->dav1d);
    if (d->vt_soft) (void)ns2_dav1d_open(d);
#endif
    if (d->in_bound) ns2_clear_event(d->in_event);
    if (d->out_bound) ns2_clear_event(d->out_event);
    return RES_OK;
}
static Result ns2_vd_fini(void *self) { (void)self; ns2_movie_where("Finalize"); return RES_OK; }
static Result ns2_vd_start(void *self) {
    Ns2VideoDecoder *d = ns2_vd_get(self); if (!d) return RES_FAIL;
    pthread_mutex_lock(&d->mu);
    d->acquired = 0;
    d->started = 1;
    int has_out = 0;
#ifdef HAVE_DAV1D
    has_out = d->q_count > 0;
#endif
    pthread_mutex_unlock(&d->mu);
    fprintf(stderr, "[ns2] VideoDecoder %p start (nframes=%d)\n", self, d->nframes);
    hle_signal_system_event(d->in_event);
    if (has_out) hle_signal_system_event(d->out_event);
    return RES_OK;
}
/* GOT slots of the player's imports (main+0x2176ce0 = the skip check 0x1a43870, 0x21766b0 = 0x1a42c10,
   0x2176bf0 = the stop message 0x1a43690). Named once at the first Stop so the skip path can be read. */
static void ns2_movie_name_slots(uint64_t main_base) {
    static const uint64_t slots[] = {0x2176ce0, 0x21766b0, 0x2176bf0, 0x2176cd0, 0x2176da0, 0x2176d90, 0x2176c80, 0x2176e00, 0x2176cc0, 0x2176d70};
    for (unsigned i = 0; i < sizeof slots / sizeof slots[0]; i++) {
        uint64_t fn = 0;
        memcpy(&fn, (void *)(uintptr_t)(main_base + slots[i]), 8);
        char nm[160] = {0};
        uintptr_t t0 = (uintptr_t)runtime_hle_thunks;
        if (fn >= t0 && (fn - t0) % 16 == 0 && (fn - t0) / 16 < 4096) runtime_hle_describe((unsigned)((fn - t0) / 16), nm, sizeof nm);
        else runtime_describe_address(fn, nm, sizeof nm);
        fprintf(stderr, "[ns2-trace] slot %#llx = fn %llx %s\n", (unsigned long long)slots[i], (unsigned long long)fn, nm);
    }
}
static Result ns2_vd_stop(void *self) {
    (void)self; ns2_movie_where("Stop");
    if (ns2_movie_trace()) { uint64_t fp = 0, lr = 0; static int named;
        if (!named++ && runtime_guest_caller(&fp, &lr)) ns2_movie_name_slots(lr - 0x190176c);
        if (ns2_movie_x19) {
            uint64_t th = ns2_movie_x19, pl = th - 0xc18;
            uint32_t err318 = 0, st131c = 0; uint8_t f2f8 = 0, f2fa = 0, f2fb = 0, f2fc = 0, f303 = 0, f10e0 = 0, f2a9 = 0;
            memcpy(&err318, (void *)(uintptr_t)(th + 0x318), 4);
            memcpy(&f2f8, (void *)(uintptr_t)(th + 0x2f8), 1);
            memcpy(&f2fa, (void *)(uintptr_t)(th + 0x2fa), 1);
            memcpy(&f2fb, (void *)(uintptr_t)(th + 0x2fb), 1);
            memcpy(&f2fc, (void *)(uintptr_t)(th + 0x2fc), 1);
            memcpy(&f303, (void *)(uintptr_t)(th + 0x303), 1);
            memcpy(&f10e0, (void *)(uintptr_t)(pl + 0x10e0), 1);
            memcpy(&f2a9, (void *)(uintptr_t)(pl + 0x2a9), 1);
            memcpy(&st131c, (void *)(uintptr_t)(pl + 0x131c), 4);
            fprintf(stderr, "[ns2-trace] Stop state: err318=%#x f2f8=%u f2fa=%u f2fb=%u f2fc=%u f303=%u pl.f10e0=%u pl.f2a9=%u pl.st=%u\n",
                    err318, f2f8, f2fa, f2fb, f2fc, f303, f10e0, f2a9, st131c);
        } }
    return RES_OK; }
static Result ns2_vd_flush(void *self) {
    Ns2VideoDecoder *d = ns2_vd_get(self);
    ns2_movie_where("Flush");
#ifdef HAVE_DAV1D
    if (d) {
        pthread_mutex_lock(&d->mu);
        ns2_vd_clear_queues(d);
        d->clock = (Ns2MovieClock){0};   /* after a seek the clock anchors on the picture that plays next */
        if (d->vt_vs) VTDecompressionSessionWaitForAsynchronousFrames(d->vt_vs);
        if (d->vt_got) { CVPixelBufferRelease(d->vt_got); d->vt_got = NULL; }
        if (d->dav1d) dav1d_flush(d->dav1d);
        pthread_mutex_unlock(&d->mu);
    }
#else
    (void)d;
#endif
    if (d && d->out_bound) ns2_clear_event(d->out_event);
    if (d && d->in_bound && d->started) hle_signal_system_event(d->in_event);
    return RES_OK;
}
static Result ns2_vd_configure(void *self, const void *prop, const void *extra, size_t n) { (void)self; (void)prop; (void)extra; (void)n; return RES_OK; }
static Result ns2_vd_decode(void *self, const void *buf) {
    static _Atomic long n;
    long k = atomic_fetch_add(&n, 1);
    { static long fa = -1; if (fa < 0) { const char *e = getenv("TOTK_MOVIE_FAIL_AFTER"); fa = e ? atol(e) : 0; }
      if (fa > 0 && k >= fa) return RES_FAIL; }
    if (k < 8 || (k % 60) == 0) {
        const unsigned char *b = (const unsigned char *)buf;
        fprintf(stderr, "[ns2] VideoDecoder %p decode #%ld buf=%p head=%02x %02x %02x %02x %02x %02x %02x %02x\n", self, k, buf,
                b ? b[0] : 0, b ? b[1] : 0, b ? b[2] : 0, b ? b[3] : 0, b ? b[4] : 0, b ? b[5] : 0, b ? b[6] : 0, b ? b[7] : 0);
        if (b) { const uint64_t *w = (const uint64_t *)b; const unsigned char *d = (const unsigned char *)(uintptr_t)w[0];
            fprintf(stderr, "[ns2]   words=%llx %llx %llx %llx %llx %llx  data=%p %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
                    (unsigned long long)w[0], (unsigned long long)w[1], (unsigned long long)w[2], (unsigned long long)w[3],
                    (unsigned long long)w[4], (unsigned long long)w[5], (const void *)d,
                    d?d[0]:0, d?d[1]:0, d?d[2]:0, d?d[3]:0, d?d[4]:0, d?d[5]:0, d?d[6]:0, d?d[7]:0, d?d[8]:0, d?d[9]:0, d?d[10]:0, d?d[11]:0); }
    }
#ifdef HAVE_DAV1D
    Ns2VideoDecoder *dec = ns2_vd_get(self);
    if (!dec) return RES_FAIL;
    pthread_mutex_lock(&dec->mu);
    if (dec->q_count >= 8) {
        if (dec->in_bound) ns2_clear_event(dec->in_event);
        pthread_mutex_unlock(&dec->mu);
        return 0x7bu;
    }
    pthread_mutex_unlock(&dec->mu);
    if (buf) {
        const uint64_t *w = (const uint64_t *)buf;
        const uint8_t *data = (const uint8_t *)(uintptr_t)w[0];
        size_t cap = (size_t)w[1], filled = (size_t)w[2];
        int64_t ts_ns = (int64_t)w[3];
        uint32_t flags = (uint32_t)w[4];
        if (data && filled > 0 && filled <= cap && filled <= (32u << 20)) {
            int handled_hw = 0;
            if (!dec->vt_soft) {
                CVPixelBufferRef cv = NULL;
                if (ns2_vt_decode_unit(dec, data, filled, &cv)) {
                    handled_hw = 1;
                    if (cv) {
                        ns2_movie_stage_cv(dec, cv, 1);
                        pthread_mutex_lock(&dec->mu);
                        int ok = ns2_vd_push_slot(dec, NULL, cv, ts_ns, 0);
                        pthread_mutex_unlock(&dec->mu);
                        if (!ok) CVPixelBufferRelease(cv);
                    }
                } else {
                    dec->vt_soft = 1;
                }
            }
            if (!handled_hw && ns2_dav1d_open(dec)) {
                Dav1dData dd;
                memset(&dd, 0, sizeof dd);
                uint8_t *dst = dav1d_data_create(&dd, filled);
                if (dst) {
                    memcpy(dst, data, filled);
                    dd.m.timestamp = ts_ns;
                    int tries = 0;
                    while (dd.sz > 0 && tries++ < 16) {
                        int sr = dav1d_send_data(dec->dav1d, &dd);
                        if (sr < 0 && sr != DAV1D_ERR(EAGAIN)) {
                            static int errs;
                            if (errs++ < 8) fprintf(stderr, "[ns2] dav1d_send_data err=%d at sample #%ld (sz=%zu)\n", sr, k, filled);
                            break;
                        }
                        for (;;) {
                            Dav1dPicture pic;
                            memset(&pic, 0, sizeof pic);
                            int gr = dav1d_get_picture(dec->dav1d, &pic);
                            if (gr == 0) {
                                ns2_movie_stage_pic(dec, &pic, 1);
                                pthread_mutex_lock(&dec->mu);
                                int ok = ns2_vd_push_slot(dec, &pic, NULL, pic.m.timestamp, 0);
                                pthread_mutex_unlock(&dec->mu);
                                if (!ok) dav1d_picture_unref(&pic);
                            } else {
                                if (gr != DAV1D_ERR(EAGAIN)) {
                                    static int gerrs;
                                    if (gerrs++ < 8) fprintf(stderr, "[ns2] dav1d_get_picture err=%d at sample #%ld\n", gr, k);
                                }
                                break;
                            }
                        }
                        if (sr == 0) break;
                    }
                    if (dd.sz > 0) dav1d_data_unref(&dd);
                }
            }
        }
        if ((flags & 0x8u) && dec->dav1d) {
            for (;;) {
                Dav1dPicture pic;
                memset(&pic, 0, sizeof pic);
                int gr = dav1d_get_picture(dec->dav1d, &pic);
                if (gr != 0) break;
                ns2_movie_stage_pic(dec, &pic, 1);
                pthread_mutex_lock(&dec->mu);
                int ok = ns2_vd_push_slot(dec, &pic, NULL, pic.m.timestamp, 0);
                pthread_mutex_unlock(&dec->mu);
                if (!ok) dav1d_picture_unref(&pic);
            }
            pthread_mutex_lock(&dec->mu);
            (void)ns2_vd_push_slot(dec, NULL, NULL, ts_ns, 1);
            pthread_mutex_unlock(&dec->mu);
        } else if (flags & 0x8u) {
            pthread_mutex_lock(&dec->mu);
            (void)ns2_vd_push_slot(dec, NULL, NULL, ts_ns, 1);
            pthread_mutex_unlock(&dec->mu);
        }
        pthread_mutex_lock(&dec->mu);
        if (dec->q_count && dec->out_bound && !movie_wake_pending(dec))
            hle_signal_system_event(dec->out_event);
        if (dec->q_count >= 8 && dec->in_bound) ns2_clear_event(dec->in_event);
        pthread_mutex_unlock(&dec->mu);
    }
#endif
    return RES_OK;
}
static Result ns2_vd_register(void *self, void **frames, int count) {
    Ns2VideoDecoder *d = ns2_vd_get(self); if (!d || !frames || count <= 0) return RES_FAIL;
    if (count > NS2_MOVIE_VF) count = NS2_MOVIE_VF;
    d->nframes = count;
    for (int i = 0; i < count; i++) {
        d->frames[i] = frames[i];
        Ns2VideoFrame *vf = ns2_vf_get(frames[i]);
        if (vf) vf->busy = 0;
    }
    return RES_OK;
}
static Result ns2_vd_acquire(void *self, void **out) {
    Ns2VideoDecoder *d = ns2_vd_get(self); if (!d || !out) return RES_FAIL;
    ns2_movie_where("AcquireVideoFrame");
    if (d->nframes <= 0) return 0x7bu;
    int want = ns2_movie_want();
    pthread_mutex_lock(&d->mu);
    int free_idx = -1;
    for (int i = 0; i < d->nframes; i++) {
        Ns2VideoFrame *cand = ns2_vf_get(d->frames[i]);
        if (cand && !cand->busy) { free_idx = i; break; }
    }
#ifdef HAVE_DAV1D
    /* The movie's own wall clock, from the first picture's timestamp: the clip is 30 fps content and the game loop is
       held at 60 during it (runtime_cutscene_fps), so a picture is handed over when its timestamp is due. */
    uint64_t now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    if (free_idx >= 0 && d->q_count > 0) {
        Ns2MoviePic *h = &d->q[d->q_head];
        if (h->has_pic && d->clock.started && h->ts_ns < d->last_pts)
            d->clock = (Ns2MovieClock){0};
        if (h->has_pic) ns2_movie_clock_start(&d->clock, now, h->ts_ns);
    }
    for (;;) {
        if (free_idx < 0 || d->q_count == 0 || !d->clock.started || !movie_sync()) break;
        int64_t target = ns2_movie_clock_target(&d->clock, now);
        Ns2MoviePic *h = &d->q[d->q_head];
        /* Behind the clock: recycle the pictures the game can no longer show in time, so the one it takes next is the
           current one (Ocarina of Time's skip_late_pictures). Never the end-of-stream marker. */
        if (d->q_count > 1 && h->has_pic && !h->eos) {
            Ns2MoviePic *nx = &d->q[(d->q_head + 1) % NS2_MOVIE_Q];
            if (nx->has_pic && !nx->eos && nx->ts_ns > h->ts_ns && nx->ts_ns <= target) {
                ns2_pic_release(&h->pic, &h->cv_pic, &h->has_pic); memset(h, 0, sizeof *h);
                d->q_head = (d->q_head + 1) % NS2_MOVIE_Q; d->q_count--; d->dropped++;
                continue;
            }
        }
        if (!h->has_pic || h->eos || h->ts_ns <= target) break;   // due, or nothing to wait for
        uint64_t remain = (uint64_t)h->ts_ns - (uint64_t)target;
        if (remain > 50000000 || !movie_wake_after(d, (int64_t)remain)) break;
        pthread_mutex_unlock(&d->mu);
        return 0x7bu;   /* same try-again result as an empty queue */
    }
    movie_wake_cancel(d);
    if (free_idx < 0 || (d->q_count == 0 && !(want > 0 && d->acquired >= want))) {
        if (d->out_bound) ns2_clear_event(d->out_event);
        pthread_mutex_unlock(&d->mu);
        return 0x7bu;
    }
    void *f = d->frames[free_idx];
    Ns2VideoFrame *fd = ns2_vf_get(f);
    Ns2MoviePic slot = {0};
    int have_slot = 0;
    if (d->q_count > 0) {
        slot = d->q[d->q_head];
        if (slot.has_pic) d->last_pts = slot.ts_ns;
        memset(&d->q[d->q_head], 0, sizeof slot);
        d->q_head = (d->q_head + 1) % NS2_MOVIE_Q;
        d->q_count--;
        have_slot = 1;
    }
    if (fd) {
        ns2_pic_release(&fd->pic, &fd->cv_pic, &fd->has_pic);
        if (have_slot && slot.has_pic) { fd->pic = slot.pic; fd->cv_pic = slot.cv_pic; fd->has_pic = 1; }
        fd->timestamp = have_slot ? slot.ts_ns : (int64_t)d->acquired * 33333333ll;
        fd->eos = (have_slot ? slot.eos : 0) || (want > 0 && d->acquired + 1 >= want);
        fd->busy = 1;
    } else if (have_slot && slot.has_pic) {
        ns2_pic_release(&slot.pic, &slot.cv_pic, &slot.has_pic);
    }
    /* A picture reached the game: the hold lasts through the clip (0.5 s grace in runtime_cutscene_fps), and its end of
       stream stops it at once. */
    if (have_slot) { if (slot.eos) movie_stopped(); else movie_picture(); }
    if (fd && fd->eos) movie_stopped();
    if (ns2_movie_trace()) {
        static uint64_t trace_at, pics, drops;
        pics++; drops = d->dropped;
        uint64_t t = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        if (!trace_at || t - trace_at >= 1000000000ull) {
            fprintf(stderr, "[ns2-trace] movie pictures=%llu dropped=%llu queue=%d pts=%lld hold=%d\n",
                    (unsigned long long)pics, (unsigned long long)drops, d->q_count,
                    (long long)(fd ? fd->timestamp : 0), runtime_cutscene_fps());
            trace_at = t;
        }
    }
    int k = d->acquired++;
    int has_more_out = d->q_count > 0;
    int more_free = 0;
    for (int i = 0; i < d->nframes; i++) {
        Ns2VideoFrame *cand = ns2_vf_get(d->frames[i]);
        if (cand && !cand->busy) { more_free = 1; break; }
    }
    if ((!has_more_out || !more_free) && d->out_bound) ns2_clear_event(d->out_event);
    if (d->q_count < 8 && d->in_bound) hle_signal_system_event(d->in_event);
    pthread_mutex_unlock(&d->mu);
    static int logged; if (logged++ < 8) fprintf(stderr, "[ns2] VideoDecoder %p acquire #%d eos=%d\n", self, k, fd ? fd->eos : 0);
    *out = f;
    return RES_OK;
#else
    if (free_idx < 0 || (want > 0 && d->acquired >= want)) {
        if (d->out_bound) ns2_clear_event(d->out_event);
        pthread_mutex_unlock(&d->mu);
        return 0x7bu;
    }
    void *f = d->frames[free_idx];
    Ns2VideoFrame *fd = ns2_vf_get(f);
    int k = d->acquired++;
    if (fd) { fd->eos = (want > 0 && k + 1 >= want); fd->busy = 1; }
    pthread_mutex_unlock(&d->mu);
    *out = f;
    return RES_OK;
#endif
}
static Result ns2_vd_release(void *self, void *frame) {
    ns2_movie_where("ReleaseVideoFrame");
    Ns2VideoDecoder *d = ns2_vd_get(self);
    Ns2VideoFrame *fd = ns2_vf_get(frame);
    if (d) {
        pthread_mutex_lock(&d->mu);
        if (fd) {
#ifdef HAVE_DAV1D
            ns2_pic_release(&fd->pic, &fd->cv_pic, &fd->has_pic);
#endif
            fd->busy = 0;
        }
#ifdef HAVE_DAV1D
        int wake_out = d->q_count > 0 && !movie_wake_pending(d);
        int wake_in = d->q_count < 8;
#else
        int wake_out = 0, wake_in = 1;
#endif
        if (wake_out && d->out_bound) hle_signal_system_event(d->out_event);
        pthread_mutex_unlock(&d->mu);
        if (wake_in && d->in_bound && d->started) hle_signal_system_event(d->in_event);
    } else if (fd) {
#ifdef HAVE_DAV1D
        ns2_pic_release(&fd->pic, &fd->cv_pic, &fd->has_pic);
#endif
        fd->busy = 0;
    }
    return RES_OK;
}
static Result ns2_vd_in_event(void *self, void **out) {
    Ns2VideoDecoder *d = ns2_vd_get(self); if (!d || !out) return RES_FAIL;
    if (!d->in_bound) { hle_bind_system_event(d->in_event, 0); d->in_bound = 1; fprintf(stderr, "[ns2] VideoDecoder %p in_event=%p type=%d\n", self, (void *)d->in_event, d->in_event[0x28]); }
    *out = d->in_event; return RES_OK;
}
static Result ns2_vd_out_event(void *self, void **out) {
    Ns2VideoDecoder *d = ns2_vd_get(self); if (!d || !out) return RES_FAIL;
    if (!d->out_bound) { hle_bind_system_event(d->out_event, 0); d->out_bound = 1; fprintf(stderr, "[ns2] VideoDecoder %p out_event=%p type=%d\n", self, (void *)d->out_event, d->out_event[0x28]); }
    *out = d->out_event; return RES_OK;
}
static Result ns2_vd_requirements(void *self, void *prop) {
    (void)self;
    if (!prop) return RES_FAIL;
    /* Both keys are queried via nn::movie::MediaProperty::GetSize: "output-buf-size" at
     * main+0x19066f4 (for VideoFrame buffers) and "input-buf-size" at main+0x19012a4 (for the
     * MediaExtractor read buffer — missing it sets VideoDecodeThread+0x318=0x17 and signals the
     * player error event at frame 0, tearing down every movie immediately). */
    static void (*set_size)(void *, const char *, size_t);
    if (!set_size) set_size = (void (*)(void *, const char *, size_t))runtime_symbol("_ZN2nn5movie13MediaProperty7SetSizeEPKcm");
    if (set_size) {
        set_size(prop, "output-buf-size", 0x400000);
        set_size(prop, "input-buf-size", 0x400000);
    }
    return RES_OK;
}

void *runtime_ns2_override(const char *name) {
    static const struct { const char *name; void *fn; } map[] = {
        {"_ZN2nn2vi21QueryDisplayHdrStatusEPbPNS0_15HdrOutputFormatEPtPKNS0_7DisplayE", vi_hdr_status},
#ifdef GAME_FEFW
        {"_ZN2nn2vi31QueryDisplayBufferMaxResolutionEPNS0_19BufferMaxResolutionEPKNS0_7DisplayE", vi_query_max_res},
        {"_ZN2nn2vi31QueryDisplayBufferMaxResolutionEPNS0_19BufferMaxResolutionEPKNS0_11DisplayTypeE", vi_query_max_res},
#endif
        {"_ZN2nn2vi25QueryDisplayHdrPaperWhiteEPtPKNS0_7DisplayE", vi_paper_white},
        {"_ZN2nn2vi24QueryDisplayVrrSupportedEPbPKNS0_7DisplayE", vi_vrr_supported},
        {"_ZN2nn2vi23SetDisplayVrrCapabilityEPNS0_7DisplayEb", vi_set_vrr},
        {"_ZN2nn2vi28SetLayerExtendedSwapIntervalEPNS0_5LayerEii", vi_ext_swap},
        {"_ZN2nn2vi30ClearLayerExtendedSwapIntervalEPNS0_5LayerE", vi_ext_swap_clear},
        {"_ZN2nn2vi35SetLayerNextHdrContentGamutMetadataEPNS0_5LayerENS0_15HdrContentGamutE", vi_hdr_metadata1},
        {"_ZN2nn2vi39SetLayerNextHdrToSdrToneMappingMetadataEPNS0_5LayerENS0_14HdrToneMappingE", vi_hdr_metadata1},
        {"_ZN2nn2vi52SetLayerNextHdrExtendedContentLuminanceRangeMetadataEPNS0_5LayerEtt", vi_hdr_metadata2},
        {"_ZN2nn2vi52SetLayerNextHdrStandardContentLuminanceRangeMetadataEPNS0_5LayerEtt", vi_hdr_metadata2},
        {"_ZN2nn5audio40SetDeviceOutputVolumeAutoTuneModeEnabledEb", audio_set_autotune},
        {"_ZN2nn5audio39IsDeviceOutputVolumeAutoTuneModeEnabledEv", audio_autotune},
        {"_ZN2nn5audio25ListAudioOutputDeviceNameEPNS0_15AudioDeviceNameEi", audio_list_devices},
        {"_ZN2nn5audio30GetActiveAudioOutputDeviceNameEPNS0_15AudioDeviceNameE", audio_active_device},
        {"_ZN2nn5audio41GetActiveAudioDeviceChannelCountForOutputEv", audio_channels},
        {"_ZN2nn5audio26SetAudioDeviceOutputVolumeEPKNS0_15AudioDeviceNameEf", audio_set_volume},
        {"_ZN2nn5audio26GetAudioDeviceOutputVolumeEPKNS0_15AudioDeviceNameE", audio_volume},
        {"_ZN2nn5audio39AcquireAudioDeviceNotificationForOutputEPNS_2os11SystemEventE", audio_notification},
        {"_ZN2nn3hid14InitializeJcmsEPvm", jcms_init},
        {"_ZN2nn3hid12FinalizeJcmsEv", jcms_fini},
        {"_ZN2nn3hid13GetJcmsHandleERKjRKNS0_8JcmsTypeE", jcms_handle},
        {"_ZN2nn3hid9StartJcmsERKNS0_10JcmsHandleE", jcms_start_stop},
        {"_ZN2nn3hid8StopJcmsERKNS0_10JcmsHandleE", jcms_start_stop},
        {"_ZN2nn3hid13GetJcmsStatesEPNS0_9JcmsStateEiRKNS0_10JcmsHandleE", jcms_states},
        {"_ZN2nn10streamplay21GetRequiredMemorySizeENS0_14StreamPlayTypeENS0_13StreamingModeEi", stpl_mem_size},
        {"_ZN2nn10streamplay10InitializeENS0_14StreamPlayTypeENS0_13StreamingModeEPvm", stpl_init},
        {"_ZN2nn10streamplay8FinalizeEv", stpl_fini},
        {"_ZN2nn10streamplay30GetConnectionStateChangedEventEv", stpl_conn_event},
        {"_ZN2nn10streamplay18GetConnectionStateEPNS0_15ConnectionStateE", stpl_conn_state},
        {"_ZN2nn10streamplay29SetSupportedGuestNpadStyleSetENS_4util10BitFlagSetILi32ENS_3hid12NpadStyleTagEEE", stpl_set_styles},
        {"_ZN2nn10streamplay29GetSupportedGuestNpadStyleSetEv", stpl_get_styles},
        {"_ZN2nn10streamplay23SetGuestNpadJoyHoldTypeENS_3hid15NpadJoyHoldTypeE", stpl_set_hold},
        {"_ZN2nn10streamplay23GetGuestNpadJoyHoldTypeEv", stpl_get_hold},
        {"_ZN2nn10streamplay25SetSupportedHidFeatureSetENS_4util10BitFlagSetILi32ENS0_13HidFeatureTagEEE", stpl_hid_features},
        {"_ZN2nn10streamplay19GetGuestPadStyleSetERKNS0_10GuestPadIdE", stpl_pad_style},
        {"_ZN2nn10streamplay17GetGuestPadStatesEPNS0_13GuestPadStateINS_3hid16NpadFullKeyStateEEEiRKNS0_10GuestPadIdE", stpl_none3},
        {"_ZN2nn10streamplay17GetGuestPadStatesEPNS0_13GuestPadStateINS_3hid17NpadHandheldStateEEEiRKNS0_10GuestPadIdE", stpl_none3},
        {"_ZN2nn10streamplay17GetGuestPadStatesEPNS0_13GuestPadStateINS_3hid16NpadJoyDualStateEEEiRKNS0_10GuestPadIdE", stpl_none3},
        {"_ZN2nn10streamplay17GetGuestPadStatesEPNS0_13GuestPadStateINS_3hid17NpadJoyRightStateEEEiRKNS0_10GuestPadIdE", stpl_none3},
        {"_ZN2nn10streamplay17GetGuestPadStatesEPNS0_13GuestPadStateINS_3hid16NpadJoyLeftStateEEEiRKNS0_10GuestPadIdE", stpl_none3},
        {"_ZN2nn10streamplay28GetGuestSixAxisSensorHandlesEPNS0_24GuestSixAxisSensorHandleEiRKNS0_10GuestPadIdENS_4util10BitFlagSetILi32ENS_3hid12NpadStyleTagEEE", stpl_none4},
        {"_ZN2nn10streamplay27GetGuestSixAxisSensorStatesEPNS0_23GuestSixAxisSensorStateEiRKNS0_24GuestSixAxisSensorHandleE", stpl_none3},
        {"_ZN2nn10streamplay30GetGuestVibrationDeviceHandlesEPNS0_26GuestVibrationDeviceHandleEiRKNS0_10GuestPadIdENS_4util10BitFlagSetILi32ENS_3hid12NpadStyleTagEEE", stpl_none4},
        {"_ZN2nn10streamplay27GetGuestVibrationDeviceInfoEPNS_3hid19VibrationDeviceInfoERKNS0_26GuestVibrationDeviceHandleE", stpl_vib_info},
        {"_ZN2nn10streamplay18GetGuestJcmsHandleERKNS0_10GuestPadIdERKNS_3hid8JcmsTypeE", stpl_jcms_handle},
        {"_ZN2nn10streamplay18GetGuestJcmsStatesEPNS0_14GuestJcmsStateEiRKNS0_15GuestJcmsHandleE", stpl_none3},
        {"_ZN2nn2oe23GetCurrentGraphicsScaleEv", oe_graphics_scale},
        {"_ZN2nn2oe42SetGraphicsScaleChangedNotificationEnabledEb", oe_graphics_scale_notify},
        {"_ZN2nv9InitCheckEv", nv_init_check},
        {"_ZN2nn2oe24GetServerEnvironmentTypeEv", zero_word},
        /* Parental controls' free communication (before online play): allowed; the display at exit; the album (screenshots go
           nowhere); the application error applet (logged). */
        {"_ZN2nn4pctl25TryBeginFreeCommunicationEb", ok_result}, {"_ZN2nn4pctl20EndFreeCommunicationEv", no_op},
        {"_ZN2nn2vi8FinalizeEv", no_op}, {"_ZN2nn2vi12CloseDisplayEPNS0_7DisplayE", no_op}, {"_ZN2nn2vi12DestroyLayerEPNS0_5LayerE", no_op},
        {"_ZN2nn5album10InitializeEv", ok_result}, {"_ZN2nn5album8FinalizeEv", no_op}, {"_ZN2nn5album14SaveScreenshotEPKvmNS0_9ImageSizeENS0_17AlbumReportOptionE", album_fail},
        {"_ZN2nn3err20ShowApplicationErrorERKNS0_19ApplicationErrorArgE", app_error},
        {"_ZN2nn10streamplay12CloseSessionEv", ok_result}, {"_ZN2nn10streamplay14StartStreamingEv", ok_result},
        {"_ZN2nn10streamplay24CreateIndividualDisplaysEi", ok_result}, {"_ZN2nn10streamplay21GetNativeWindowHandleENS0_7GuestIdE", zero_word},
        {"_ZN2nn10streamplay21WriteGuestAudioStreamENS0_7GuestIdEPKvi", ok_result},
        {"_ZN2nn10streamplay13GetGuestNsaIdEPNS_7account23NetworkServiceAccountIdENS0_7GuestIdE", zero_out64},
        {"_ZN2nn10streamplay16GetGuestNicknameEPNS_7account8NicknameENS0_7GuestIdE", stpl_nickname},
        {"_ZN2nn10streamplay31OpenSessionWithMatchmakeSupportEPNS0_11SessionInfoERKNS0_15MatchmakeConfigE", stpl_open_session},
        {"_ZN2nn3hid16InitializeNmouseEPvmii", ok_result}, {"_ZN2nn3hid14FinalizeNmouseEv", no_op},
        {"_ZN2nn3hid16GetNmouseHandlesEPNS0_12NmouseHandleEij", zero_word},
        {"_ZN2nn3hid21GetMergedNmouseHandleEPNS0_12NmouseHandleE", zero_out64},
        {"_ZN2nn3hid15GetNmouseStatesEPiPNS0_11NmouseStateEiNS0_12NmouseHandleE", nmouse_states},
        {"_ZN2nn3hid14GetNmouseStateEPNS0_11NmouseStateENS0_12NmouseHandleE", zero_word},
        {"_ZN2nn3hid24SetNmousePointerPositionENS0_12NmouseHandleEii", zero_word},
        {"_ZN2nn3hid16GetNmouseTypeSetEPNS_4util10BitFlagSetILi32ENS0_10NmouseTypeEEENS0_12NmouseHandleE", zero_out32},
        {"_ZN2nn3hid26SetMergedNmouseSourceTypesENS_4util10BitFlagSetILi32ENS0_10NmouseTypeEEE", no_op},
        {"_ZN2nn3hid32SetNmouseButtonConfigJoyLeftJcmsERKNS0_29NmouseButtonConfigJoyLeftJcmsE", no_op},
        {"_ZN2nn3hid33SetNmouseButtonConfigJoyRightJcmsERKNS0_30NmouseButtonConfigJoyRightJcmsE", no_op},
        {"_ZN2nn3hid12GetJcmsStateEPNS0_9JcmsStateERKNS0_10JcmsHandleE", jcms_state},
        /* No nn::hid vibration graph classes (VibrationNode, VibrationTarget, VibrationPlayer, ...): the SDK's own code runs.
           Stubbing them (2026-11-03, for Pokopia) emptied their constructors, so a game class derived from VibrationNode
           had no vtable and Donkey Kong Bananza called garbage from VibrationNode::Update about 20 s in (main+0x2ee06c). */
        {"_ZN2nn4bcat10InitializeEv", bcat_init}, {"_ZN2nn4bcat25MountDeliveryCacheStorageEv", bcat_mount},
        {"_ZN2nn4bcat27UnmountDeliveryCacheStorageEv", bcat_unmount},
        {"_ZN2nn2ec33InitializeForShopServiceAccessorsEPvm", ec_init}, {"_ZN2nn2ec31FinalizeForShopServiceAccessorsEv", ec_fin},
        {"_ZN2nn2ec19ShopServiceAccessorC1Ev", ec_object}, {"_ZN2nn2ec19ShopServiceAccessorD1Ev", ec_object},
        {"_ZN2nn2ec19ShopServiceAccessor10InitializeERKNS0_11ShopServiceE", ec_unavailable},
        {"_ZN2nn2ec19ShopServiceAccessor7RequestEPNS1_13AsyncResponseERKNS_7account3UidENS0_11ShopService6MethodEPKcRKNS1_8PostDataENS_8TimeSpanE", ec_request},
        {"_ZN2nn2ec19ShopServiceAccessor13AsyncResponseC1Ev", ec_object}, {"_ZN2nn2ec19ShopServiceAccessor13AsyncResponseD1Ev", ec_object},
        {"_ZN2nn2ec19ShopServiceAccessor13AsyncResponse7GetSizeEPm", ec_size},
        {"_ZN2nn2ec19ShopServiceAccessor13AsyncResponse3GetEPvm", ec_get},
        {"_ZN2nn2ec22ShowShopProductDetailsENS0_5NsUidERKNS_7account10UserHandleE", ec_show_product},
        {"_ZN2nn3aoc25ShowAddOnContentLostErrorEPKii", aoc_lost},
#ifndef GAME_DKB
        {"_ZN2nn2fs31QueryMountAddOnContentCacheSizeEPmi", aoc_query}, {"_ZN2nn2fs17MountAddOnContentEPKciPvm", aoc_mount},
#endif
        {"_ZN2nn2oe24SetAlbumImageOrientationENS_5album16ImageOrientationE", album_orientation},
        {"_ZN2nn3nfp7UnmountERKNS0_12DeviceHandleE", nfp_no_device},
        {"_ZN2nn4time11ToPosixTimeEPiPNS0_9PosixTimeEiRKNS0_12CalendarTimeE", to_posix},
        /* movie::VideoFrame / movie::VideoDecoder — FEFW strong imports (see stub block above) */
        {"_ZN5movie10VideoFrameC1Ev", ns2_vf_ctor},
        {"_ZN5movie10VideoFrame5ClearEv", ns2_vf_clear},
        {"_ZN5movie10VideoFrame9SetBufferEPvm", ns2_vf_set_buffer},
        {"_ZN5movie10VideoFrame9GetBufferEPPvPm", ns2_vf_get_buffer},
        {"_ZN5movie10VideoFrame19SetPixelStorageTypeENS_16PixelStorageTypeE", ns2_vf_set_pixel},
        {"_ZN5movie10VideoFrame12GetTimeStampEPN2nn8TimeSpanE", ns2_vf_get_ts},
        {"_ZN5movie10VideoFrame19SetEndOfStreamStateEb", ns2_vf_set_eos},
        {"_ZN5movie10VideoFrame19GetEndOfStreamStateEPb", ns2_vf_get_eos},
        {"_ZN5movie10VideoFrame20GetNativeImageHandleEPN2nn2gs17NativeImageHandleE", ns2_vf_native},
        {"_Z24nvnNativeImageInitializeP14NVNnativeImagePK21NVNnativeImageBuilder", ns2_movie_image_init},
        {"_Z22nvnNativeImageFinalizeP14NVNnativeImage", ns2_movie_image_fini},
        {"_Z35nvnTextureInitializeFromNativeImageP10NVNtextureP14NVNnativeImage", ns2_movie_tex_init},
        {"_ZN5movie12VideoDecoderC1Ev", ns2_vd_ctor},
        {"_ZN5movie12VideoDecoderD1Ev", ns2_vd_dtor},
        {"_ZN5movie12VideoDecoder10InitializeEPvmN2nn5movie13MediaMimeTypeENS_24VideoDecoderOutputFormatENS_14VideoCodecModeE", ns2_vd_init},
        {"_ZN5movie12VideoDecoder8FinalizeEv", ns2_vd_fini},
        {"_ZN5movie12VideoDecoder5StartEv", ns2_vd_start},
        {"_ZN5movie12VideoDecoder4StopEv", ns2_vd_stop},
        {"_ZN5movie12VideoDecoder5FlushEv", ns2_vd_flush},
        {"_ZN5movie12VideoDecoder9ConfigureEPKN2nn5movie13MediaPropertyEPKvm", ns2_vd_configure},
        {"_ZN5movie12VideoDecoder11DecodeAsyncEPKN2nn5movie6BufferE", ns2_vd_decode},
        {"_ZN5movie12VideoDecoder18RegisterVideoFrameEPPNS_10VideoFrameEi", ns2_vd_register},
        {"_ZN5movie12VideoDecoder17AcquireVideoFrameEPPNS_10VideoFrameE", ns2_vd_acquire},
        {"_ZN5movie12VideoDecoder17ReleaseVideoFrameEPNS_10VideoFrameE", ns2_vd_release},
        {"_ZN5movie12VideoDecoder18GetInputReadyEventEPPN2nn2os15SystemEventTypeE", ns2_vd_in_event},
        {"_ZN5movie12VideoDecoder19GetOutputReadyEventEPPN2nn2os15SystemEventTypeE", ns2_vd_out_event},
        {"_ZN5movie12VideoDecoder25GetVideoFrameRequirementsEPN2nn5movie13MediaPropertyE", ns2_vd_requirements},
    };
    for (size_t i = 0; i < sizeof map / sizeof *map; i++) if (!strcmp(name, map[i].name)) return map[i].fn;
    return NULL;
}
