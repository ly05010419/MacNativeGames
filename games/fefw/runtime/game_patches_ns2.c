/* Switch 2 games (GAME_NS2 in runtime/game_version.h; first Donkey Kong Bananza, GAME_DKB, docs/ns2-port.md): the patch file
   the Makefile builds in place of TOTK's game_patches.c. Bananza's optional output size uses its native framebuffer
   getters and gsys creation parameters; frame pacing stays game-owned. Exclusive loads take acquire, as on
   Breath of the Wild and Super Mario Bros. Wonder (games/wonder/runtime/game_patches_wonder.c): sead's spin locks, which
   Bananza's engine (sead / agl / gsys) uses too, take the lock with a plain ldxr. */
#include "game_patches.h"
#include "game_version.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#include <math.h>
#include <TargetConditionals.h>
#include "ns2_resolution.h"
#ifdef GAME_DKB
#include "bananza_display.h"
#endif
#ifdef GAME_POKOPIA
#include "pokopia_display.h"
#endif
int mfxup_enabled(void);   /* fefw_mfx_up.m (TOTK_MFX_UPSCALE): whether the spatial MetalFX upscale is on */

/* No frame-step patch for DKB/Pokopia; FEFW syncs GraphicsManager::target_fps (+0x1dc) to live FPS for inlined 60/fps consumers. */
void runtime_frame_step_pin(double ms) { (void)ms; }
#ifdef GAME_FEFW
#include "aspect_math.h"
static _Atomic(uint8_t *) g_fefw_main_base;
static _Atomic uint32_t *fefw_aspect_cell;   /* [0] = inv_aspect (1/r), [1] = aspect r (0 = game 16:9) */
extern int nvn_fefw_host_paced_rate(void) __attribute__((weak_import));

void runtime_frame_step_update(uint64_t now_ns) {
    static uint64_t prev_ns;
    static double ema_dt;
    if (!prev_ns) { prev_ns = now_ns; return; }
    double dt_s = (double)(now_ns - prev_ns) * 1e-9;
    prev_ns = now_ns;
    if (dt_s <= 0.0005 || dt_s > 0.25) return;
    double clamped_dt = dt_s < (1.0 / 360.0) ? (1.0 / 360.0) : (dt_s > (1.0 / 15.0) ? (1.0 / 15.0) : dt_s);
    ema_dt = ema_dt <= 0.0 ? clamped_dt : ema_dt * 0.85 + clamped_dt * 0.15;
    uint8_t *base = atomic_load(&g_fefw_main_base);
    if (!base) return;
    int mode = nvn_fefw_host_paced_rate ? nvn_fefw_host_paced_rate() : 0;
    uint8_t *gfx = *(uint8_t *volatile *)(base + 0x21e60d8);
    if (gfx && mode != 0) {
        int live_fps = (int)lround(1.0 / ema_dt);
        if (live_fps < 15) live_fps = 15;
        if (live_fps > 360) live_fps = 360;
        if (mode > 0 && abs(live_fps - mode) * 20 <= mode) live_fps = mode;
        *(int32_t volatile *)(gfx + 0x1dc) = live_fps;
    }
    static int clock_log = -1;
    if (clock_log < 0) { const char *e = getenv("TOTK_CLOCK_LOG"); clock_log = e && strcmp(e, "0") != 0; }
    if (clock_log) {
        static uint64_t log_t0;
        static int64_t log_c2_ticks0;
        static unsigned log_frames;
        log_frames++;
        if (!log_t0) {
            log_t0 = now_ns;
            uint8_t *tm = *(uint8_t *volatile *)(base + 0x22a6130);
            log_c2_ticks0 = tm ? *(int64_t volatile *)(tm + 0x80) : 0;
        } else if (now_ns - log_t0 >= 1000000000ull) {
            double span_s = (double)(now_ns - log_t0) * 1e-9;
            uint8_t *tm = *(uint8_t *volatile *)(base + 0x22a6130);
            int tfps = gfx ? *(int32_t volatile *)(gfx + 0x1dc) : -1;
            if (tm) {
                float base_step = *(float volatile *)(tm + 0x44);
                float c1 = *(float volatile *)(tm + 0x30);
                float c2 = *(float volatile *)(tm + 0x68);
                float c3 = *(float volatile *)(tm + 0xa0);
                float c4 = *(float volatile *)(tm + 0x108);
                float c5 = *(float volatile *)(tm + 0x140);
                int64_t c2_ticks = *(int64_t volatile *)(tm + 0x80);
                double speed = (double)(c2_ticks - log_c2_ticks0) / (span_s * 31250000.0);
                uint8_t *wb = *(uint8_t *volatile *)(tm + 0xe0);
                uint8_t *we = *(uint8_t *volatile *)(tm + 0xe8);
                size_t nweak = (we >= wb) ? (size_t)(we - wb) / 16 : 0;
                fprintf(stderr, "[fefw-clock] fps=%.1f mode=%d target_fps=%d base=%.3f c1=%.3f c2=%.3f c3=%.3f c4=%.3f c5=%.3f weak=%zu speed=%.3fx\n",
                        log_frames / span_s, mode, tfps, base_step, c1, c2, c3, c4, c5, nweak, speed);
                log_c2_ticks0 = c2_ticks;
            }
            log_t0 = now_ns;
            log_frames = 0;
        }
    }
}
#else
void runtime_frame_step_update(uint64_t now_ns) { (void)now_ns; }
#endif

#if defined(GAME_DKB) || defined(GAME_POKOPIA) || defined(GAME_FEFW)
static pthread_once_t output_once=PTHREAD_ONCE_INIT;
static unsigned output_w,output_h;
static unsigned output_start_w,output_start_h;
static int output_has_size;
#ifdef GAME_FEFW
/* Rendering mode: native (DLSS 1/1, default) or MetalFX upscale (render at half size, DLSS/MetalFX to the
   target). Saved in graphics-fefw-render.txt; TOTK_FEFW_NATIVE_RES=0/1 sets the initial default, and
   runtime_fefw_native_mode_set() switches live via the preset table + a 1-poll tier pulse. */
static _Atomic int g_fefw_native_mode = -1;
static _Atomic int g_fefw_mode_pulse = 0;

static int fefw_native_mode_default(void) {
    const char *e = getenv("TOTK_FEFW_NATIVE_RES");
    if (e) return strcmp(e, "0") != 0;
    char word[32] = "";
    return !(runtime_setting_word("graphics-fefw-render.txt", word, sizeof word) && !strncmp(word, "metalfx", 7));
}

int runtime_fefw_native_mode(void) {
    int v = atomic_load(&g_fefw_native_mode);
    if (v < 0) {
        int def = fefw_native_mode_default();
        int expected = -1;
        if (!atomic_compare_exchange_strong(&g_fefw_native_mode, &expected, def))
            v = expected;
        else
            v = def;
    }
    return v;
}

void runtime_fefw_native_mode_set(int native) {
    int n = native ? 1 : 0;
    int prev = atomic_exchange(&g_fefw_native_mode, n);
    if (prev != n) {
        atomic_store(&g_fefw_mode_pulse, 1);
        fprintf(stderr, "[totk] FEFW live render mode -> %s\n", n ? "native (DLSS 1/1)" : "MetalFX upscale");
    }
}

int runtime_fefw_mode_pulse_take(void) {
    return atomic_exchange(&g_fefw_mode_pulse, 0);
}
#endif
static _Atomic(uint64_t *) output_page;
static void output_initialize(void) {
    const char *e = getenv("TOTK_OUTPUT_RES");
#if TARGET_OS_IPHONE
    if(!e||!*e)e="1920x1080";
#endif
#if !TARGET_OS_IPHONE
    char saved[32];
    if (!e || !*e) {
        if(runtime_setting_word("graphics-output-size.txt",saved,sizeof saved)){
            if(ns2_parse_saved_resolution(saved,&output_w,&output_h)){saved[strcspn(saved,"\r\n")]=0;e=saved;}
            else
            fprintf(stderr,"[totk] invalid saved render resolution; using 1920x1080\n");
        }
        if(!e||!*e)e="1920x1080";
    }
#endif
    if (!strcmp(e, "0")) {
#ifdef GAME_DKB
        output_start_w=2880;output_start_h=1620;
#else
        output_start_w=1920;output_start_h=1080;
#endif
        return;
    }
    if (!ns2_parse_resolution(e,&output_w,&output_h))
        runtime_fail("TOTK_OUTPUT_RES must be <width>x<height>, each 1..16384 (Metal texture extent)");
#ifdef GAME_FEFW
    /* 4K is supported in both modes now (native and MetalFX), so no startup clamp is needed. */
#endif
    output_has_size=1;
    output_start_w=output_w;output_start_h=output_h;
#if !TARGET_OS_IPHONE
    /* Reserve the largest supported canvas once; render at the saved extent.
       Bananza also reserves its matching gsys pool and parent heap at startup. */
#ifdef GAME_DKB
    const char *root=getenv("TOTK_ROMFS_PATCHES_OUT");char path[4096];
    snprintf(path,sizeof path,"%s/3840x2160/manifest.tsv",root?root:"extracted/dkb/romfs-patches-out");
    if(output_w<=3840&&output_h<=2160&&!access(path,R_OK)){output_w=3840;output_h=2160;}
#else
    if(output_w>3840||output_h>2160)runtime_fail(GAME_NAME " native display supports at most 3840x2160");
    output_w=3840;output_h=2160;
#endif
#endif
#ifdef GAME_FEFW
    /* FEFW reads the active resolution dynamically via nn::vi::QueryDisplayBufferMaxResolution each frame
       (ns2_host.c fefw_max_resolution); back output_page in host memory so runtime_output_size_set works live. */
    static uint64_t fefw_output_page[2];
    fefw_output_page[0]=(uint64_t)output_h<<32|output_w;
    fefw_output_page[1]=(uint64_t)output_start_h<<32|output_start_w;
    atomic_store(&output_page,fefw_output_page);
#endif
}
#endif
int runtime_output_res(unsigned *w, unsigned *h) {
#if defined(GAME_DKB) || defined(GAME_POKOPIA) || defined(GAME_FEFW)
    pthread_once(&output_once,output_initialize);
    if(!output_has_size)return 0;
    *w=output_w;*h=output_h;return 1;
#else
    (void)w; (void)h; return 0;
#endif
}
int runtime_render_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }   /* no larger scene size for the heaps (romfs.c) */
uint64_t runtime_output_res_extra_bytes(void) {
#ifdef GAME_DKB
    unsigned w,h;
    if(runtime_output_res(&w,&h))return bananza_render_pool_bytes(w,h)-(200ULL<<20);
#endif
    return 0;
}
uint64_t runtime_output_size_current(void) {
#if defined(GAME_DKB) || defined(GAME_POKOPIA) || defined(GAME_FEFW)
    pthread_once(&output_once,output_initialize);
    uint64_t *p=atomic_load(&output_page);
    return p?atomic_load((_Atomic uint64_t *)(p+1)):((uint64_t)output_start_h<<32|output_start_w);
#else
    return 1920ull|(1080ull<<32);
#endif
}
#if defined(GAME_DKB) || defined(GAME_POKOPIA) || defined(GAME_FEFW)
int runtime_output_size_set(unsigned w,unsigned h) {
    unsigned mw,mh;uint64_t *p=atomic_load(&output_page);
    if(!p||!w||!h||!runtime_output_res(&mw,&mh)||w>mw||h>mh)return 0;
    atomic_store((_Atomic uint64_t *)(p+1),(uint64_t)h<<32|w);
#if !TARGET_OS_IPHONE
#ifdef GAME_FEFW
    /* Issue 3: keep current window size when switching below 1080p (e.g. 720p). */
    if (h >= 1080) {
        void runtime_front_resize_output(unsigned,unsigned);runtime_front_resize_output(w,h);
    }
#else
    void runtime_front_resize_output(unsigned,unsigned);runtime_front_resize_output(w,h);
#endif
#endif
    fprintf(stderr,"[totk] " GAME_NAME " live resolution requested: %ux%u (capacity %ux%u)\n",w,h,mw,mh);
    return 1;
}
#endif
int runtime_output_res_toggle(void) { return 0; }
int runtime_output_mode_cycle(void) { return 0; }
int runtime_aspect_toggle(void) { return 0; }
float runtime_aspect_now(void) {
#if defined(GAME_FEFW) && !TARGET_OS_IPHONE
    if (!fefw_aspect_cell) return 0;
    uint32_t b = atomic_load(&fefw_aspect_cell[1]);
    float f;
    memcpy(&f, &b, 4);
    return f;
#else
    return 0;
#endif
}
int runtime_aspect_step(void) { return -1; }   /* the settings panel selects the ratio */
void runtime_aspect_view(double w, double h) { (void)w; (void)h; }
#ifdef GAME_FEFW
/* FEFW's quality presets (main.patched.bin 0x223e0b0..0x223e100, chosen by the tier the
   vi::QueryDisplayBufferMaxResolution hook above reports and by oe mode/scale): dock 720p
   -> DLSS 1920x1080, 1080p -> DLSS 2560x1440, 2K -> DLSS 3840x2160, 4K -> DLSS 3840x2160
   and handheld 720p -> DLSS 1280x720. runtime_output_size_set writes the atomic page the
   output_initialize reserves; the game's main-loop poll then picks the tier from vi. */
int runtime_output_modes(void) {
    unsigned w, h;
    if (!runtime_output_res(&w, &h)) return 0;
#ifdef GAME_FEFW
    /* Native tiers: 720p / 1080p / 2K / 4K, each with a MetalFX-upscaled variant label. */
    (void)w; (void)h;
    return 1 << OUTPUT_MODE_720P | 1 << OUTPUT_MODE_OFF | 1 << OUTPUT_MODE_NATIVE |
           1 << OUTPUT_MODE_NATIVE_4K | 1 << OUTPUT_MODE_720P_METALFX | 1 << OUTPUT_MODE_METALFX |
           1 << OUTPUT_MODE_NATIVE_METALFX | 1 << OUTPUT_MODE_NATIVE_4K_METALFX;
#else
    return 1 << OUTPUT_MODE_720P | 1 << OUTPUT_MODE_OFF | (h >= 1440 ? 1 << OUTPUT_MODE_NATIVE : 0) |
           (h >= 2160 ? 1 << OUTPUT_MODE_NATIVE_4K : 0) | (h >= 2160 ? 1 << OUTPUT_MODE_NATIVE_4K_METALFX : 0) |
           1 << OUTPUT_MODE_720P_METALFX | 1 << OUTPUT_MODE_METALFX | (h >= 1440 ? 1 << OUTPUT_MODE_NATIVE_METALFX : 0);
#endif
}
int runtime_output_mode(void) {
    uint64_t s = runtime_output_size_current(); unsigned h = (unsigned)(s >> 32);
    if (h >= 2160) return mfxup_enabled() ? OUTPUT_MODE_NATIVE_4K_METALFX : OUTPUT_MODE_NATIVE_4K;
    if (h >= 1440) return mfxup_enabled() ? OUTPUT_MODE_NATIVE_METALFX : OUTPUT_MODE_NATIVE;
    if (h >= 1080) return mfxup_enabled() ? OUTPUT_MODE_METALFX : OUTPUT_MODE_OFF;
    return mfxup_enabled() ? OUTPUT_MODE_720P_METALFX : OUTPUT_MODE_720P;
}
int runtime_output_mode_set(int mode) {
    if (mode < OUTPUT_MODE_720P || mode > OUTPUT_MODE_LAST || !(runtime_output_modes() & 1 << mode)) return 0;
    unsigned w, h;
    if (mode == OUTPUT_MODE_720P || mode == OUTPUT_MODE_720P_METALFX) { w = 1280; h = 720; }
    else if (mode == OUTPUT_MODE_OFF || mode == OUTPUT_MODE_METALFX) { w = 1920; h = 1080; }
    else if (!runtime_output_native(mode, &w, &h)) { w = 1920; h = 1080; }
    return runtime_output_size_set(w, h);
}
int runtime_output_native(int mode, unsigned *w, unsigned *h) {
    if (!w || !h) return 0;
    if (mode == OUTPUT_MODE_NATIVE || mode == OUTPUT_MODE_NATIVE_METALFX) { *w = 2560; *h = 1440; return 1; }
    if (mode == OUTPUT_MODE_NATIVE_4K || mode == OUTPUT_MODE_NATIVE_4K_METALFX || mode == OUTPUT_MODE_4K_TO_5K_METALFX) { *w = 3840; *h = 2160; return 1; }
    return 0;
}
#else
int runtime_output_modes(void) { return 0; }
int runtime_output_mode(void) { return OUTPUT_MODE_OFF; }
int runtime_output_mode_set(int mode) { (void)mode; return 0; }
int runtime_output_native(int mode, unsigned *w, unsigned *h) { (void)mode; (void)w; (void)h; return 0; }
#endif
int runtime_aspect_set_ratio(float r) {
#if defined(GAME_DKB) || defined(GAME_POKOPIA)
    if(!isfinite(r)||r<0.5f||r>8)return 0;
    uint64_t s=runtime_output_size_current();unsigned w,h=(unsigned)(s>>32),mw,mh;
    if(!runtime_output_res(&mw,&mh))return 0;
    if(!ns2_aspect_size(r,h,mw,mh,&w,&h))return 0;
    return runtime_output_size_set(w,h);
#elif defined(GAME_FEFW) && !TARGET_OS_IPHONE
    if (!fefw_aspect_cell || !isfinite(r) || r < 0.5f || r > 8.0f) return 0;
    float v = fabsf(r - 16.0f / 9.0f) < 0.002f ? 0.0f : r;
    float inv = v > 0 ? 1.0f / v : 0.0f;
    uint32_t bi, br;
    memcpy(&bi, &inv, 4);
    memcpy(&br, &v, 4);
    atomic_store(&fefw_aspect_cell[0], bi);
    atomic_store(&fefw_aspect_cell[1], br);
    fprintf(stderr, "[fefw] aspect ratio %g\n", v ? v : 16.0 / 9.0);
    return 1;
#else
    (void)r;return 0;
#endif
}
/* TOTK's VR and camera-distance hooks (zeldaVR, the settings panel) are left to their weak defaults (zeldaVR/gfx/vr_defaults.c):
   no sites in a Switch 2 game, so VR and the camera row stay off. */
float runtime_aspect_ratio(void) {
#if defined(GAME_DKB) || defined(GAME_POKOPIA)
    unsigned w,h;if(!atomic_load(&output_page)||!runtime_output_res(&w,&h))return 0;
    uint64_t s=runtime_output_size_current();return (unsigned)(s>>32)?(float)(unsigned)s/(unsigned)(s>>32):0;
#elif defined(GAME_FEFW) && !TARGET_OS_IPHONE
    if (!fefw_aspect_cell) return 0;
    float r = runtime_aspect_now();
    return r > 0 ? r : 16.0f / 9.0f;
#else
    return 0;
#endif
}
float runtime_aspect_start(void) {
#if defined(GAME_DKB) || defined(GAME_POKOPIA)
    return output_start_h?(float)output_start_w/output_start_h:0;
#elif defined(GAME_FEFW) && !TARGET_OS_IPHONE
    double a = aspect_parse(getenv("TOTK_ASPECT"));
    return a > 0 ? (float)a : 0;
#else
    return 0;
#endif
}

/* Exclusive loads with acquire (TOTK_EXCL_ACQUIRE=0: as shipped): every plain ldxr / ldxp that opens a real exclusive window
   (a store-exclusive on the same base register within 16 instructions) gets the acquire bit. Why: game_patches_wonder.c. */
static int excl_ld(uint32_t w) { return (w & 0x3ffffc00u) == 0x085f7c00u || (w & 0xbfff8000u) == 0x887f0000u; }   /* ldxr{b,h} / ldxp */
static int excl_st(uint32_t w) { return (w & 0x3fe07c00u) == 0x08007c00u || (w & 0xbfe00000u) == 0x88200000u; }   /* st{l}xr{b,h} / st{l}xp */
static unsigned excl_acquire(uint8_t *code, size_t n, int write) {
    unsigned done = 0; uint32_t *w = (uint32_t *)(void *)code; size_t words = n / 4;
    for (size_t i = 0; i < words; i++) {
        if (!excl_ld(w[i])) continue;
        uint32_t rn = (w[i] >> 5) & 31;
        for (size_t j = i + 1; j < words && j <= i + 16; j++) if (excl_st(w[j]) && ((w[j] >> 5) & 31) == rn) { if (write) w[i] |= 0x8000u; done++; break; }
    }
    return done;
}

#if defined(GAME_DKB) || defined(GAME_POKOPIA) || defined(GAME_FEFW)
/* Shared PC-relative instruction encoder for Bananza/Pokopia resolution and FEFW aspect patches. */
/* The game's maximum framebuffer getters and its gsys creation argument are
   distinct inputs. The former allocates the canvas, the latter selects the
   active mode's extent and output scale. Both must describe the requested size. */
static uint32_t output_adrp(unsigned reg, uintptr_t pc, uintptr_t value) {
    int64_t delta=((int64_t)(value&~4095ULL)-(int64_t)(pc&~4095ULL))/4096;
    uint32_t imm=(uint32_t)delta&0x1fffff;
    return 0x90000000u|((imm&3)<<29)|((imm>>2)<<5)|reg;
}
#endif
#ifdef GAME_DKB
static uintptr_t output_main;
static void patch_output_parameters(Module *m) {
    output_main=(uintptr_t)m->base;
    const uint64_t page=(m->file_size+0x3fff)&~0x3fffULL;
    if(page+0x4000!=m->size)runtime_fail("Bananza resolution parameter page");
    unsigned w=2880,h=1620;int custom=runtime_output_res(&w,&h);
    uint32_t sizes[2]={w,h};memcpy(m->base+page,sizes,sizeof sizes);
    uint64_t *parameters=(void *)(m->base+page);
    parameters[1]=custom?((uint64_t)output_start_h<<32|output_start_w):0;
    parameters[2]=parameters[3]=0;
    atomic_store(&output_page,parameters);
    const uint64_t sites[2]={0x5bf770,0x5bf780};
    const uint32_t initial[2][3]={{0x52816800,0xd65f03c0,0},{0x5280ca80,0xd65f03c0,0}};
    for(unsigned k=0;k<2;k++){
        uint32_t want[3]={output_adrp(8,(uintptr_t)m->base+sites[k],(uintptr_t)m->base+page),0xb9400100u|(k<<10),0xd65f03c0};
#if TARGET_OS_IPHONE
        if(memcmp(m->base+sites[k],want,sizeof want))runtime_fail("Bananza resolution getters not exported at build time");
#else
        if(memcmp(m->base+sites[k],initial[k],sizeof initial[k]))runtime_fail("Bananza framebuffer getter differs from verified v458752");
        memcpy(m->base+sites[k],want,sizeof want);
#endif
    }
    uint32_t call;memcpy(&call,m->base+0x5399ec,4);
    if(call!=0x94590609)runtime_fail("Bananza gsys creation argument copy differs from verified v458752");
    memcpy(&call,m->base+0x53a068,4);
    if(call!=0x9459046a)runtime_fail("Bananza graphics memory argument copy differs from verified v458752");
    const uint64_t stub=(m->text_end+15)&~15ULL,site=0x30f85c;
    uint32_t code[BANANZA_DISPLAY_WORDS];
    if(stub+sizeof code>m->ro_off)runtime_fail("Bananza display veneer outside text padding");
    bananza_display_code(code,(uintptr_t)m->base+stub,(uintptr_t)m->base+page,(uintptr_t)m->base+site+4);
    uint32_t jump=bananza_display_branch(site,stub),word;memcpy(&word,m->base+site,4);
#if TARGET_OS_IPHONE
    if(word!=jump||memcmp(m->base+stub,code,sizeof code))runtime_fail("Bananza live display veneer not exported");
#else
    if(word!=0x2941200b)runtime_fail("Bananza native display update differs from verified v458752");
    for(unsigned k=0;k<sizeof code;k++)if(m->base[stub+k])runtime_fail("Bananza display text padding in use");
    memcpy(m->base+stub,code,sizeof code);memcpy(m->base+site,&jump,4);
#endif
    if(custom){
        const uint64_t camera_site=0x31f3bc,camera_stub=stub+96;
        uint32_t camera[BANANZA_CAMERA_WORDS];
        if(camera_stub+sizeof camera>m->ro_off)runtime_fail("Bananza camera veneer outside text padding");
        bananza_camera_code(camera,(uintptr_t)m->base+camera_stub,(uintptr_t)m->base+page,(uintptr_t)m->base+camera_site+4,(uintptr_t)m->base+0xb1358);
        jump=bananza_display_branch(camera_site,camera_stub);memcpy(&word,m->base+camera_site,4);
#if TARGET_OS_IPHONE
        if(word!=jump||memcmp(m->base+camera_stub,camera,sizeof camera))runtime_fail("Bananza camera aspect veneer not exported");
#else
        if(word!=0xf9400901)runtime_fail("Bananza registered camera transfer differs from verified v458752");
        for(unsigned k=0;k<sizeof camera;k++)if(m->base[camera_stub+k])runtime_fail("Bananza camera text padding in use");
        memcpy(m->base+camera_stub,camera,sizeof camera);memcpy(m->base+camera_site,&jump,4);
#endif
    }
    fprintf(stderr,"[totk] Bananza native live display: start %ux%u, capacity %ux%u; game-thread resize path\n",output_start_w,output_start_h,w,h);
    fprintf(stderr,"[totk] Bananza framebuffer maximum %ux%u; gsys mode sizes %s (verified v458752 source parameters)\n",w,h,custom?"custom":"original");
}
/* The verified main+0x5399ec memcpy publishes the native gsys creation
   argument: 24 Vector2i extents followed by six Vector2f output scales. Other
   copies, and the original-size mode, retain the ordinary memcpy semantics. */
__attribute__((noinline)) void *runtime_bananza_memcpy(void *dst,const void *src,size_t n) {
    void *result=memcpy(dst,src,n);
    uintptr_t caller=(uintptr_t)__builtin_return_address(0);
    if(n==0x11d && caller==output_main+0x53a06c){
        unsigned w,h;if(!runtime_output_res(&w,&h))return result;
        if(!bananza_set_render_pool(dst,n,w,h))runtime_fail("Bananza dynamic render pool differs from verified v458752");
        fprintf(stderr,"[totk] Bananza dynamic render pool: 200 -> %.2f MiB for %ux%u (native graphics creation parameter)\n",bananza_render_pool_bytes(w,h)/1048576.0,w,h);
        return result;
    }
    if(n!=0x108 || caller!=output_main+0x5399f0)return result;
    unsigned w,h;if(!runtime_output_res(&w,&h))return result;
    if(!bananza_set_gsys_sizes(dst,n,w,h))runtime_fail("Bananza gsys maximum does not match its framebuffer getters");
    fprintf(stderr,"[totk] Bananza gsys creation argument: all 24 native extents %ux%u, six output scales 1:1\n",w,h);
    return result;
}
#endif

#ifdef GAME_POKOPIA
static uintptr_t pokopia_main;
__attribute__((noinline)) void *runtime_pokopia_memcpy(void *dst,const void *src,size_t n) {
    void *result=memcpy(dst,src,n);
    if(n==0xa0&&(uintptr_t)__builtin_return_address(0)==pokopia_main+0x17953f8){
        unsigned w,h;if(!runtime_output_res(&w,&h))return result;
        if(!pokopia_window_capacity(dst,n,w,h))runtime_fail("Pokopia native bounded window creation argument mismatch");
        fprintf(stderr,"[totk] Pokopia native bounded resize enabled: swapchain capacity %ux%u\n",w,h);
    }
    return result;
}
static void patch_pokopia_display(Module *m) {
    pokopia_main=(uintptr_t)m->base;
    unsigned mw=1920,mh=1080;if(!runtime_output_res(&mw,&mh))return;
    uint64_t page=(m->file_size+0x3fff)&~0x3fffULL,stub=(m->text_end+15)&~15ULL,site=0x22d598;
    if(page+0x4000!=m->size||stub+128+POKOPIA_CAMERA_WORDS*4>m->ro_off)runtime_fail("Pokopia display patch layout");
    uint64_t *p=(void *)(m->base+page);p[0]=(uint64_t)mh<<32|mw;
    p[1]=p[2]=(uint64_t)output_start_h<<32|output_start_w;p[3]=p[4]=0;
    atomic_store(&output_page,p);
    const uint64_t sites[]={0x1129980,0x1129990,0x11299c0,0x11299d0};
#if !TARGET_OS_IPHONE
    const uint32_t original[][3]={{0x5280f000,0xd65f03c0,0},{0x12001c08,0x7100851f,0x540000c8},
        {0x52808700,0xd65f03c0,0},{0x12001c08,0x7100851f,0x540000c8}};
#endif
    for(unsigned k=0;k<4;k++){
        uintptr_t pc=(uintptr_t)m->base+sites[k],data=(uintptr_t)m->base+page;
        int64_t delta=((int64_t)(data&~4095ULL)-(int64_t)(pc&~4095ULL))/4096;
        uint32_t imm=(uint32_t)delta&0x1fffff;
        uint32_t code[]={0x90000008|((imm&3)<<29)|((imm>>2)<<5),0xb9401100u|((k/2)<<10),0xd65f03c0};
#if TARGET_OS_IPHONE
        if(memcmp(m->base+sites[k],code,sizeof code))runtime_fail("Pokopia display getter not exported");
#else
        if(memcmp(m->base+sites[k],original[k],sizeof code))runtime_fail("Pokopia display getter differs from verified 2.0.1");
        memcpy(m->base+sites[k],code,sizeof code);
#endif
    }
    uint32_t code[POKOPIA_DISPLAY_WORDS];pokopia_display_code(code,(uintptr_t)m->base+stub,(uintptr_t)m->base+page,(uintptr_t)m->base+site+4);
    uint32_t word,jump=bananza_display_branch(site,stub);memcpy(&word,m->base+site,4);
#if TARGET_OS_IPHONE
    if(word!=jump||memcmp(m->base+stub,code,sizeof code))runtime_fail("Pokopia live display veneer not exported");
#else
    if(word!=0xaa0003f3)runtime_fail("Pokopia display controller differs from verified 2.0.1");
    for(unsigned k=0;k<sizeof code;k++)if(m->base[stub+k])runtime_fail("Pokopia display text padding in use");
    memcpy(m->base+stub,code,sizeof code);memcpy(m->base+site,&jump,4);
#endif
    uint32_t resize[POKOPIA_RESIZE_WORDS];const uint64_t resize_site=0x22d648,resize_stub=stub+64;
    pokopia_resize_code(resize,(uintptr_t)m->base+resize_stub,(uintptr_t)m->base+page,(uintptr_t)m->base+resize_site+4,0);
    jump=bananza_display_branch(resize_site,resize_stub);memcpy(&word,m->base+resize_site,4);
#if TARGET_OS_IPHONE
    if(word!=jump||memcmp(m->base+resize_stub,resize,sizeof resize))runtime_fail("Pokopia native resize veneer not exported");
#else
    if(word!=0x39420008)runtime_fail("Pokopia committed display update differs from verified 2.0.1");
    for(unsigned k=0;k<sizeof resize;k++)if(m->base[resize_stub+k])runtime_fail("Pokopia resize text padding in use");
    memcpy(m->base+resize_stub,resize,sizeof resize);memcpy(m->base+resize_site,&jump,4);
#endif
    uint32_t camera[POKOPIA_CAMERA_WORDS];const uint64_t camera_site=0x8cd884,camera_stub=stub+128;
    pokopia_camera_code(camera,(uintptr_t)m->base+camera_stub,(uintptr_t)m->base+page,(uintptr_t)m->base+camera_site+4,(uintptr_t)m->base+0x1f11e78);
    jump=bananza_display_branch(camera_site,camera_stub);memcpy(&word,m->base+camera_site,4);
#if TARGET_OS_IPHONE
    if(word!=jump||memcmp(m->base+camera_stub,camera,sizeof camera))runtime_fail("Pokopia camera aspect veneer not exported");
#else
    if(word!=0xaa0003f3)runtime_fail("Pokopia gameplay camera transfer differs from verified 2.0.1");
    for(unsigned k=0;k<sizeof camera;k++)if(m->base[camera_stub+k])runtime_fail("Pokopia camera text padding in use");
    memcpy(m->base+camera_stub,camera,sizeof camera);memcpy(m->base+camera_site,&jump,4);
#endif
    uint32_t ui[POKOPIA_UI_WORDS];const uint64_t ui_site=0x1f9bcc8,ui_stub=stub+224;
    if(ui_stub+sizeof ui>m->ro_off)runtime_fail("Pokopia UI camera veneer outside text padding");
    pokopia_ui_code(ui,(uintptr_t)m->base+ui_stub,(uintptr_t)m->base+page,(uintptr_t)m->base+ui_site+4,(uintptr_t)m->base+0x1fa6c68);
    jump=bananza_display_branch(ui_site,ui_stub);memcpy(&word,m->base+ui_site,4);
#if TARGET_OS_IPHONE
    if(word!=jump||memcmp(m->base+ui_stub,ui,sizeof ui))runtime_fail("Pokopia UI camera veneer not exported");
#else
    if(word!=0x91008001)runtime_fail("Pokopia UI camera snapshot differs from verified 2.0.1");
    for(unsigned k=0;k<sizeof ui;k++)if(m->base[ui_stub+k])runtime_fail("Pokopia UI camera text padding in use");
    memcpy(m->base+ui_stub,ui,sizeof ui);memcpy(m->base+ui_site,&jump,4);
#endif
    /* Native Resize(width,height,maxWidth,maxHeight) must reserve the depth
       target as well as the color swapchain. FSR/view updates retain the old
       color extent during transition; shrinking depth to the requested extent
       makes native RT-stack Push fail (old 1080p color, new 720p depth).
       The API explicitly supports depth >= color. Keep both capacities stable,
       and let the game's own view/target rebuilds consume the new active size. */
    const uint64_t capacity_sites[]={0x22d684,0x22d68c};
#if !TARGET_OS_IPHONE
    const uint32_t capacity_original[]={0x2a1f03e3,0x2a1f03e4};
#endif
    uint32_t capacity_code[]={output_adrp(16,(uintptr_t)m->base+capacity_sites[0],(uintptr_t)m->base+page),0x29401203};
    for(unsigned k=0;k<2;k++){
        memcpy(&word,m->base+capacity_sites[k],4);
#if TARGET_OS_IPHONE
        if(word!=capacity_code[k])runtime_fail("Pokopia depth capacity not exported");
#else
        if(word!=capacity_original[k])runtime_fail("Pokopia depth capacity arguments differ from verified 2.0.1");
        memcpy(m->base+capacity_sites[k],&capacity_code[k],4);
#endif
    }
    memcpy(&word,m->base+0x17953f4,4);if(word!=0x943ec29b)runtime_fail("Pokopia window creation copy differs from verified 2.0.1");
    fprintf(stderr,"[totk] Pokopia native live display: start %ux%u, capacity %ux%u; native resize, scene and UI cameras\n",output_start_w,output_start_h,mw,mh);
}
#endif

void runtime_game_patches(Module *m) {
    if (strcmp(m->name, "main")) runtime_fail("game patches expect the main module");
    if (getenv("TOTK_PCHTXT")
#ifndef GAME_FEFW
        || getenv("TOTK_ASPECT")
#endif
    )
        fprintf(stderr, "[totk] %s: TOTK_PCHTXT%s ignored\n", GAME_NAME,
#ifndef GAME_FEFW
                " and TOTK_ASPECT are not supported;"
#else
                " is not supported;"
#endif
        );
#ifdef GAME_DKB
    patch_output_parameters(m);
#elif defined(GAME_POKOPIA)
    patch_pokopia_display(m);
#elif defined(GAME_FEFW)
    /* The live time manager at main+0x22a6130 is app::time::Manager (vtable 0x2117e20), which overrides
       base::time::Manager::ComputeFrameStep (0x180f820) with app::time::Manager::ComputeFrameStep (0x180eea0).
       0x180eea0 computes exact real_dt_60Hz = delta_us / 16683.35f at 0x180eef0, then floor-clamps it up to
       60.0f / gfx->target_fps (2.0f at 30 fps, 1.0f at 60 fps) at 0x180eef4..0x180ef24 (or rounds to int when
       gfx == NULL at 0x180ef2c..0x180ef40). Bypass that floor clamp so s1 = s0 directly into the existing
       max_step (4.0f) and hitch (>14.0f -> 2.0f) guard at 0x180ef44.
       Leave base::time::Manager::Update (0x180f2a0) completely unmodified: Clock1 (+0x20) already has mode=1
       and writes Clock1.step = real_dt * speed_scale, while Clock2 -> Clock3 -> Clock4 -> Clock5 and all
       weak_ptr child clocks (+0xe0) inherit parent->step * speed_scale while preserving pause/hitstop/slowmo
       and shared_ptr refcounting. */
    atomic_store(&g_fefw_main_base, m->base);
    {
        static const struct { uint64_t off; uint32_t orig, patched; } step_patch[] = {
            {0x180eef4, 0xf9400108u, 0x1e204001u},   /* ldr x8, [x8]         -> fmov s1, s0 */
            {0x180eef8, 0xb40001a8u, 0x14000013u},   /* cbz x8, #0x180ef2c   -> b #0x180ef44 */
            {0x180f878, 0x1e204c20u, 0xd503201fu},   /* base::time::Manager::ComputeFrameStep <1.1f clamp -> nop */
        };
        for (unsigned i = 0; i < sizeof step_patch / sizeof *step_patch; i++) {
            uint32_t orig = 0;
            memcpy(&orig, m->base + step_patch[i].off, 4);
            if (orig != step_patch[i].orig) runtime_fail("FEFW ComputeFrameStep instruction differs from verified v131072");
            memcpy(m->base + step_patch[i].off, &step_patch[i].patched, 4);
        }
        fprintf(stderr, "[totk] FEFW real-time clock: bypassed app::time::Manager::ComputeFrameStep floor clamp (0x180eef4); "
                        "clock hierarchy and weak child clocks untouched\n");
    }
    /* wld::ClothModule (0xa6d454) reads Clock3.speed_scale (+0x9c, constant 1.0) and its Verlet solver (0xa68640)
       assumes a fixed 30 Hz tick. Run smoothly every frame at native FPS by scaling:
       - 0xa6d454: s0 = Clock3.step (+0xa0) * 0.5f (r = 1.0 at 30fps, 0.5 at 60fps, 0.25 at 120fps)
       - 0xa687f0: linear damping keep = 1.0 - d * r (uses s6; q4 holds live pos across 0xa687ec..0xa687f8!)
       - 0xa68800 / 0xa68998: gravity and wind scaled by r^2
       - 0xa689a4: preserve inertia without re-multiplying by r (mov v1.16b, v2.16b)
       - 0xa68a98: stiffness restoration s5 scaled by r^2 so snap-back does not accelerate at high FPS. */
    {
        const uint64_t stub = (m->text_end + 15) & ~15ULL;
        const uint64_t text_page_end = (m->text_end + 0x3fffULL) & ~0x3fffULL;
        const uint64_t s0 = stub, s1 = stub + 0x10, s2 = stub + 0x1c, s3 = stub + 0x30, s4 = stub + 0x40;
        const uint32_t stubs[21] = {
            /* s0 (0xa6d454): Clock3.step (+0xa0) * 0.5f -> tail-call 0xa6bc20 */
            0xbd40a120u,                                              /* ldr  s0, [x9, #0xa0] */
            0x1e2c1001u,                                              /* fmov s1, #0.5 */
            0x1e210800u,                                              /* fmul s0, s0, s1 */
            0x14000000u | (((uint32_t)((int64_t)(0xa6bc20 - (s0 + 12)) >> 2)) & 0x03ffffffu),
            /* s1 (0xa687f0): 1.0 - damping * r (use dead s6; q4 is live pos!) */
            0xbd4093e6u,                                              /* ldr    s6, [sp, #0x90] */
            0x1f26b842u,                                              /* fnmsub s2, s2, s6, s14 */
            0x14000000u | (((uint32_t)((int64_t)(0xa687f4 - (s1 + 8)) >> 2)) & 0x03ffffffu),
            /* s2 (0xa68800): gravity_30 * r^2 (s4 is overwritten by movi v4 at 0xa68804) */
            0x1e240821u,                                              /* fmul s1, s1, s4 */
            0xbd4093e4u,                                              /* ldr  s4, [sp, #0x90] */
            0x1e240884u,                                              /* fmul s4, s4, s4 */
            0x1e240821u,                                              /* fmul s1, s1, s4 */
            0x14000000u | (((uint32_t)((int64_t)(0xa68804 - (s2 + 16)) >> 2)) & 0x03ffffffu),
            /* s3 (0xa68998): v2 += wind * r^2 (q1 is overwritten at 0xa689a0) */
            0x3dc027e1u,                                              /* ldr  q1, [sp, #0x90] */
            0x1e210821u,                                              /* fmul s1, s1, s1 */
            0x4f811002u,                                              /* fmla v2.4s, v0.4s, v1.s[0] */
            0x14000000u | (((uint32_t)((int64_t)(0xa6899c - (s3 + 12)) >> 2)) & 0x03ffffffu),
            /* s4 (0xa68a98): stiffness s5 *= r^2; s2 = 1.0 - s5 */
            0xbd4093e2u,                                              /* ldr  s2, [sp, #0x90] */
            0x1e220842u,                                              /* fmul s2, s2, s2 */
            0x1e2208a5u,                                              /* fmul s5, s5, s2 */
            0x1e2539c2u,                                              /* fsub s2, s14, s5 */
            0x14000000u | (((uint32_t)((int64_t)(0xa68a9c - (s4 + 16)) >> 2)) & 0x03ffffffu),
        };
        const struct { uint64_t off; uint32_t orig, patched; } cloth_sites[] = {
            {0xa6d454, 0xbd409d20u, 0x14000000u | (((uint32_t)((int64_t)(s0 - 0xa6d454) >> 2)) & 0x03ffffffu)},
            {0xa687f0, 0x1e2239c2u, 0x14000000u | (((uint32_t)((int64_t)(s1 - 0xa687f0) >> 2)) & 0x03ffffffu)},
            {0xa68800, 0x1e240821u, 0x14000000u | (((uint32_t)((int64_t)(s2 - 0xa68800) >> 2)) & 0x03ffffffu)},
            {0xa68998, 0x4e20d442u, 0x14000000u | (((uint32_t)((int64_t)(s3 - 0xa68998) >> 2)) & 0x03ffffffu)},
            {0xa689a4, 0x4f819041u, 0x4ea21c41u},                     /* fmul v1.4s, v2.4s, v1.s[0] -> mov v1.16b, v2.16b */
            {0xa68a98, 0x1e2539c2u, 0x14000000u | (((uint32_t)((int64_t)(s4 - 0xa68a98) >> 2)) & 0x03ffffffu)},
        };
        if (stub + sizeof stubs > text_page_end) runtime_fail("FEFW cloth patch stub exceeds text page padding");
        if (TARGET_OS_IPHONE) {
            for (unsigned i = 0; i < sizeof cloth_sites / sizeof *cloth_sites; i++) {
                uint32_t w = 0; memcpy(&w, m->base + cloth_sites[i].off, 4);
                if (w != cloth_sites[i].patched) runtime_fail("FEFW cloth patch not exported at build time");
            }
            if (memcmp(m->base + stub, stubs, sizeof stubs)) runtime_fail("FEFW cloth stub not exported at build time");
        } else {
            for (size_t k = 0; k < sizeof stubs; k++)
                if (m->base[stub + k]) runtime_fail("FEFW cloth stub text padding in use");
            for (unsigned i = 0; i < sizeof cloth_sites / sizeof *cloth_sites; i++) {
                uint32_t orig = 0; memcpy(&orig, m->base + cloth_sites[i].off, 4);
                if (orig != cloth_sites[i].orig) runtime_fail("FEFW cloth instruction differs from verified v131072");
            }
            memcpy(m->base + stub, stubs, sizeof stubs);
            for (unsigned i = 0; i < sizeof cloth_sites / sizeof *cloth_sites; i++)
                memcpy(m->base + cloth_sites[i].off, &cloth_sites[i].patched, 4);
        }
        fprintf(stderr, "[totk] FEFW cloth/hair physics: Verlet + stiffness scaling at stub %#llx\n",
                (unsigned long long)stub);
        /* Route B 3D camera aspect ratio: patch perspective builder (0xb51e38: fdiv s1, s1, s2, where s1 = h/w = 1/aspect).
           Preserves NZCV flags (used by fcsel/csel at 0xb51e78/0xb51e88) and leaves 16:9 internal buffers untouched. */
        const uint64_t page = (m->file_size + 0x3fffULL) & ~0x3fffULL;
        if (page + 0x4000 != m->size) runtime_fail("FEFW aspect parameter page");
        fefw_aspect_cell = (_Atomic uint32_t *)(m->base + page);
        atomic_store(&fefw_aspect_cell[0], 0);
        atomic_store(&fefw_aspect_cell[1], 0);
        double req_aspect = aspect_parse(getenv("TOTK_ASPECT"));
        if (req_aspect < 0) runtime_fail("TOTK_ASPECT must be <w>:<h>, <w>x<h> or a ratio between 0.5 and 8");
        if (req_aspect > 0) runtime_aspect_set_ratio((float)req_aspect);
        const uint64_t aspect_site = 0xb51e38;
        const uint64_t aspect_stub = stub + 0x60;
        const uint32_t aspect_code[6] = {
            0x1e221821u,                                              /* fdiv s1, s1, s2 */
            output_adrp(16, (uintptr_t)m->base + aspect_stub + 4, (uintptr_t)m->base + page),
            0xb9400210u,                                              /* ldr  w16, [x16, #0] */
            0x34000050u,                                              /* cbz  w16, +8 (done) */
            0x1e270201u,                                              /* fmov s1, w16 */
            0x14000000u | (((uint32_t)((int64_t)((aspect_site + 4) - (aspect_stub + 20)) >> 2)) & 0x03ffffffu),
        };
        const uint32_t aspect_jump = 0x14000000u | (((uint32_t)((int64_t)(aspect_stub - aspect_site) >> 2)) & 0x03ffffffu);
        if (aspect_stub + sizeof aspect_code > text_page_end) runtime_fail("FEFW aspect stub exceeds text page padding");
        if (TARGET_OS_IPHONE) {
            uint32_t w = 0; memcpy(&w, m->base + aspect_site, 4);
            if (w != aspect_jump || memcmp(m->base + aspect_stub, aspect_code, sizeof aspect_code))
                runtime_fail("FEFW aspect patch not exported at build time");
        } else {
            for (size_t k = 0; k < sizeof aspect_code; k++)
                if (m->base[aspect_stub + k]) runtime_fail("FEFW aspect stub text padding in use");
            uint32_t orig = 0; memcpy(&orig, m->base + aspect_site, 4);
            if (orig != 0x1e221821u) runtime_fail("FEFW perspective aspect instruction differs from verified v131072");
            memcpy(m->base + aspect_stub, aspect_code, sizeof aspect_code);
            memcpy(m->base + aspect_site, &aspect_jump, 4);
        }
        fprintf(stderr, "[totk] FEFW 3D camera aspect: stub %#llx -> %#llx (TOTK_ASPECT=%.4f)\n",
                (unsigned long long)aspect_site, (unsigned long long)aspect_stub,
                runtime_aspect_now() > 0 ? runtime_aspect_now() : 16.0 / 9.0);
    }
    /* PhysX PxScene::simulate dispatchers (0xda1f48 async task, 0x14cfdbc sync step) hardcode
       (1/30.0f) * Clock3.speed_scale (+0x9c). Change 1/30.0f (0x3d088889) to 1/60.0f (0x3c888889)
       and read Clock3.step (+0xa0): identical at 30 fps (step=2.0), 1x real time at 60/120/uncapped. */
    {
        static const struct { uint64_t off; uint32_t orig, patched; } physx_patch[] = {
            {0xda1f48,  0x72a7a109u, 0x72a79109u},   /* movk w9, #0x3d08, lsl #16 -> #0x3c88 (1/60.0f) */
            {0xda1f5c,  0xbd409d21u, 0xbd40a121u},   /* ldr  s1, [x9, #0x9c]      -> #0xa0 (Clock3.step) */
            {0x14cfdbc, 0x72a7a108u, 0x72a79108u},   /* movk w8, #0x3d08, lsl #16 -> #0x3c88 (1/60.0f) */
            {0x14cfdd0, 0xbd409d01u, 0xbd40a101u},   /* ldr  s1, [x8, #0x9c]      -> #0xa0 (Clock3.step) */
        };
        for (unsigned i = 0; i < sizeof physx_patch / sizeof *physx_patch; i++) {
            uint32_t orig = 0;
            memcpy(&orig, m->base + physx_patch[i].off, 4);
            if (orig != physx_patch[i].orig) runtime_fail("FEFW PhysX step instruction differs from verified v131072");
            memcpy(m->base + physx_patch[i].off, &physx_patch[i].patched, 4);
        }
        fprintf(stderr, "[totk] FEFW PhysX step: scaled PxScene::simulate to Clock3.step/60 (0xda1f48, 0x14cfdbc)\n");
    }
    /* Leave the quality-preset apply instructions unmodified (ldp w9,w10,[x8,#8]) so render and output sizes
       are always read from the live preset objects updated in ns2_host.c for both native and MetalFX modes. */
    {
        /* The tier-2/3 preset is constructed with output 2560x1440 and render 1280x720 (0xaa90ac/0xaa90c8 out,
           0xaa90b0/0xaa90cc render). A 4K target rewrites the output pair to 3840x2160 and the initial render pair
           to 2560x1440 (2K -> 4K MetalFX tier; native mode / runtime switches update the live preset objects in ns2_host.c). */
        uint32_t orig = 0;
        uint64_t sz = runtime_output_size_current(); unsigned target_h = (unsigned)(sz >> 32);
        if (target_h >= 2160) {
            static const struct { uint64_t off; uint32_t orig, patched; } ctor[] = {
                {0xaa90ac, 0xd2814009u, 0xd281e009u},   /* mov  x9, #0xa00 -> #0xf00 (out 2560 -> 3840) */
                {0xaa90c8, 0xf2c0b409u, 0xf2c10e09u},   /* movk x9, #0x5a0, lsl #32 -> #0x870, lsl #32 */
                {0xaa90b0, 0xd280a00a, 0xd281400au},    /* mov  x10, #0x500 -> #0xa00 (render 1280 -> 2560) */
                {0xaa90cc, 0xf2c05a0a, 0xf2c0b40au},    /* movk x10, #0x2d0, lsl #32 -> #0x5a0, lsl #32 */
            };
            for (unsigned i = 0; i < sizeof ctor / sizeof *ctor; i++) {
                memcpy(&orig, m->base + ctor[i].off, 4);
                if (orig != ctor[i].orig) runtime_fail("FEFW preset constructor differs from verified v131072");
                memcpy(m->base + ctor[i].off, &ctor[i].patched, 4);
            }
            fprintf(stderr, "[totk] FEFW 4K: tier preset rewritten to 3840x2160 (render 2560x1440)\n");
        }
#if !TARGET_OS_IPHONE
        /* The render-target pool (#4, flags 0xa1 at main+0x646f88) ships sized at 0x3f000000 (1008 MiB),
           which overflows (~1.2-1.4 GiB needed) once 4K targets allocate and makes NumberLineAllocator::Allocate
           return -1 (pool-1) -> black tile/line artifacts. Because runtime_output_mode_set() lets the user
           switch dynamically from 720p/1080p/2K to 4K at any time, always double pool #4 to 0x7e000000
           (2016 MiB < 2 GiB); flags=0xa1 is CPU_NO_ACCESS so unused virtual pages cost zero physical memory. */
        memcpy(&orig, m->base + 0x646f88, 4);
        if (orig != 0x52a7e009u) runtime_fail("FEFW render-target pool size instruction differs from verified v131072");
        {
            const uint32_t pool_2g = 0x52afc009u;   /* mov w9, #0x7e000000 (2016 MiB) */
            memcpy(m->base + 0x646f88, &pool_2g, 4);
        }
        fprintf(stderr, "[totk] FEFW render-target pool: 1008 MiB -> 2016 MiB (0x7e000000)\n");
#endif
        fprintf(stderr, "[totk] FEFW render mode: %s\n", runtime_fefw_native_mode() ? "native (DLSS 1/1)" : "MetalFX upscale");
    }
#endif
    const char *a = getenv("TOTK_EXCL_ACQUIRE");
    if (TARGET_OS_IPHONE || getenv("TOTK_EXPORT_IOS") || !a || strcmp(a, "0")) {
        const int write = !TARGET_OS_IPHONE;
        unsigned t = excl_acquire(m->base, m->text_end, write), p = excl_acquire(m->base + m->patch_off, m->file_size - m->patch_off, write);
        if (!write && (t || p)) runtime_fail("embedded NS2 code was not patched at build time (export-ios)");
        fprintf(stderr, "[totk] exclusive loads with acquire: %u in the code, %u in the rewriter's patch area (TOTK_EXCL_ACQUIRE=0: as shipped)\n", t, p);
    } else fprintf(stderr, "[totk] exclusive loads as shipped (TOTK_EXCL_ACQUIRE=0)\n");
}

/* The game paces itself (its own present interval and frame-rate controller): no host frame limit. */
int runtime_game_fps_limit(void) { return 0; }
