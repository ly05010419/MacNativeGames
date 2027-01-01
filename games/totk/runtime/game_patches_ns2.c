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
#include <sched.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#include <math.h>
#include <TargetConditionals.h>
#if !TARGET_OS_IPHONE
#include <mach/mach.h>
#include <mach/mach_vm.h>
#endif
#include "ns2_resolution.h"
#include "bananza_display.h"
#include "pokopia_display.h"
#include "pokopia_registry.h"
#include "splr_display.h"

#ifdef GAME_SPLR
#if !TARGET_OS_IPHONE
#include "splr_drs.h"
static _Atomic float splr_scale = 1.0f;
static int splr_dynamic;
static SplrDrs splr_drs = {.height=1440};
#endif
static pthread_once_t splr_output_once=PTHREAD_ONCE_INIT;
static unsigned splr_output_w,splr_output_h;
static void splr_output_initialize(void) {
    const char *e=getenv("TOTK_OUTPUT_RES");
#if !TARGET_OS_IPHONE
    char saved[32];
    if((!e||!*e)&&runtime_setting_word("graphics-output-size.txt",saved,sizeof saved)){
        saved[strcspn(saved,"\r\n")]=0;e=saved;
    }
    if(!e||!*e)e="2560x1440";
    if (!strcmp(e,"dynamic-2k")) {
        splr_dynamic = !getenv("TOTK_EXPORT_IOS");
        e = "2560x1440";
    }
#endif
    if(!e||!*e||!strcmp(e,"0"))return;
    unsigned w,h;
    if(!ns2_parse_resolution(e,&w,&h)||w*9!=h*16||
       (h!=720&&h!=1080&&h!=1440&&h!=2160))
        runtime_fail("Splatoon Raiders native resolution must be 1280x720, 1920x1080, 2560x1440 or 3840x2160");
    splr_output_w=w;splr_output_h=h;
}
#if !TARGET_OS_IPHONE
int runtime_splr_dynamic(void) {
    pthread_once(&splr_output_once,splr_output_initialize);
    return splr_dynamic;
}
#endif
/* Splatoon Raiders v65536: the application creation argument at fd8d20
   supplies the framebuffer capacity; fd8d40/fd8d54 supply initial/min/max
   resolution scales. gsys's size argument constructor is separate. */
static void patch_splr_display(Module *m) {
    pthread_once(&splr_output_once,splr_output_initialize);
    unsigned w=splr_output_w,h=splr_output_h;if(!w||!h)return;
    struct { uint64_t off; uint32_t original,value; } sites[]={
        {0xfd8d20,0xd281e00a,0xd280000a|(w<<5)},
        {0xfd8d24,0xf2c10e0a,0xf2c0000a|(h<<5)},
        {0xfd8d40,0xb20817ea,0xb2091bea}, /* two 1.0f scales */
        {0xfd8d54,0xd2a7e00a,0xd2a7f00a}, /* minimum 1.0f */
        {0x34eb8d0,0x5280f008,0x52800008|(w<<5)},
        {0x34eb8d4,0x5280870a,0x5280000a|(h<<5)},
        {0x34df554,0xd280f008,0xd2800008|(w<<5)},
        {0x34df564,0xf2c08708,0xf2c00008|(h<<5)},
        {0x3139270,0xd281e008,0xd2800008|(w<<5)},
        {0x3139274,0xf2c10e08,0xf2c00008|(h<<5)},
        {0x313927c,0xd280f008,0xd2800008|(w<<5)},
        {0x3139280,0xf2c08708,0xf2c00008|(h<<5)},
        {0x3df3abc,0xd280f008,0xd2800008|(w<<5)},
        {0x3df3ac0,0xf2c08708,0xf2c00008|(h<<5)},
        {0x34e09d4,0xbd452928,0x1e2e1008}, /* render scale X = 1 */
        {0x34e09d8,0xbd452d29,0x1e2e1009}, /* render scale Y = 1 */
        {0x34e0a80,0x1e211c0a,0x1e2e100a}, /* DRS scale = 1 */
        {0x1098f18,0x394142a8,0x52800008}, /* resolved ResolutionSetting.EnableNdsr -> renderer argument */
        /* The game publishes these scales to both ModelScene slots at
           +0x51a8/+0x51ac every frame, after the generic gsys calculation. */
        {0x1099558,0x1e210801,0x1e2e1001},
        {0x1099560,0x1e220800,0x1e2e1000},
        {0x109958c,0xbd47ae80,0x1e2e1000},
        {0x1099594,0xbd47b281,0x1e2e1001},
        /* GSYS also applies its active per-frame DRS slot after ModelScene
           scales. Keep native modes at 1:1 when that controller starts later. */
        {0x34196f4,0xbd402946,0x1e2e1006},
    };
#if !TARGET_OS_IPHONE
    if (splr_dynamic) {
        const uintptr_t pc = 0x1099558, slot = ((m->text_end+15)&~15ULL)+SPLR_SCALE_OFFSET;
        uint32_t body[SPLR_SCALE_WORDS];
        if (slot+sizeof body > m->ro_off) runtime_fail("Splatoon scale outside padding");
        for (unsigned k=0; k<sizeof body; k++) if (m->base[slot+k]) runtime_fail("Splatoon scale padding in use");
        splr_scale_code(body,slot,pc+4,(uintptr_t)&splr_scale);
        memcpy(m->base+slot,body,sizeof body);
        for (unsigned k=0; k<sizeof sites/sizeof *sites; k++) {
            if (sites[k].off == pc) sites[k].value = bananza_display_branch(pc,slot);
            if (sites[k].off == pc+8) sites[k].value = 0x1e204020; /* fmov s0,s1 */
        }
        fprintf(stderr,"[splr-scale] dynamic scene 1260p to 1440p, 2560x1440 output\n");
    }
#endif
    for(unsigned k=0;k<sizeof sites/sizeof *sites;k++){
        uint32_t got;memcpy(&got,m->base+sites[k].off,4);
#if TARGET_OS_IPHONE
        if(got!=sites[k].value)runtime_fail("Splatoon Raiders native display not exported");
#else
        if(got!=sites[k].original)runtime_fail("Splatoon Raiders display argument differs from verified v65536");
        memcpy(m->base+sites[k].off,&sites[k].value,4);
#endif
    }
    /* Native display controller, after mode selection and before publishing
       its extent and resize notification. Resource settings cannot reset it. */
    uint64_t stub=(m->text_end+15)&~15ULL,site=0x34eb488;
    uint32_t code[SPLR_DISPLAY_WORDS];splr_display_code(code,stub,site+4,w,h);
    uint32_t jump=bananza_display_branch(site,stub),got;
    uint64_t pool_stub=stub+80,pool_site=0x34e223c;
    if(pool_stub+SPLR_POOL_WORDS*4>m->ro_off)runtime_fail("Splatoon display veneer outside text padding");
    memcpy(&got,m->base+site,4);
#if TARGET_OS_IPHONE
    if(got!=jump||memcmp(m->base+stub,code,sizeof code))runtime_fail("Splatoon display veneer not exported");
#else
    if(got!=0x6b0d015f)runtime_fail("Splatoon native display extent differs from v65536");
    for(unsigned k=0;k<sizeof code;k++)if(m->base[stub+k])runtime_fail("Splatoon display padding in use");
    memcpy(m->base+stub,code,sizeof code);memcpy(m->base+site,&jump,4);
#endif
    uint32_t pool_code[SPLR_POOL_WORDS];splr_pool_code(pool_code,pool_stub,pool_site+4,w,h);
    jump=bananza_display_branch(pool_site,pool_stub);memcpy(&got,m->base+pool_site,4);
#if TARGET_OS_IPHONE
    if(got!=jump||memcmp(m->base+pool_stub,pool_code,sizeof pool_code))runtime_fail("Splatoon texture budget not exported");
#else
    if(got!=0xa9432668)runtime_fail("Splatoon dynamic texture budget differs from v65536");
    for(unsigned k=0;k<sizeof pool_code;k++)if(m->base[pool_stub+k])runtime_fail("Splatoon pool padding in use");
    memcpy(m->base+pool_stub,pool_code,sizeof pool_code);memcpy(m->base+pool_site,&jump,4);
#endif
    fprintf(stderr,"[totk] Splatoon Raiders native display requested: %ux%u, application scales 1:1, gsys extents\n",w,h);
}
#endif

#ifdef GAME_TOTK2
/* Tears of the Kingdom NS2: the real-time frame step and the high-frame-rate fixes it needs (tk2_patches.h). */
#include "tk2_patches.h"
#elif defined(GAME_BOTW2)
/* Breath of the Wild NS2: the same for 1.9.0's code built again (bw2_patches.h), and runtime TOTK_PCHTXT (pchtxt.h). */
#include "pchtxt.h"
#include "bw2_patches.h"
#include "bw2_pchtxt_sites.h"
static void patch_pchtxt(Module *m) {
    size_t vr_count = 0;
    const PchtxtSite *vr = bw2_vr_pchtxt_reserved(&vr_count);
    pchtxt_apply_extra(m, "botw", g_pchtxt_reserved, sizeof g_pchtxt_reserved / sizeof *g_pchtxt_reserved, vr, vr_count);
}
#endif
#if defined(GAME_TOTK2) || defined(GAME_BOTW2)
/* What the input file's "framestep" command (shared/runtime/input_file.h) and the present path (hle_nvn.c) call. */
void runtime_frame_step_pin(double ms) { edition_frame_step_pin(ms); }
void runtime_frame_step_update(uint64_t now_ns) {
    edition_frame_step_update(now_ns);
#ifdef GAME_BOTW2
    bw2_canvas_present();
    botw_aspect_apply();
#endif
}
#elif defined(GAME_SPLR) && !TARGET_OS_IPHONE
static _Atomic uint32_t splr_tick_state[2] = {1,0};
#include "splr_aim.h"
#include "splr_clock.h"
_Static_assert(128+4*SPLR_TICK_WORDS <= SPLR_SCALE_OFFSET, "overlapping display and clock code");
_Static_assert(SPLR_SCALE_OFFSET + 4*SPLR_SCALE_WORDS <= SPLR_AIM_OFFSET, "overlapping scale and aim code");
extern double mtl_splr_gpu_ms(void);
static _Atomic unsigned splr_pin_us;
static int splr_realtime;
extern int mtl_splr_ink_ready(void);

/* The guest consumes these ticks on the next calc. Report the command
   separately from the rendered and displayed frame counters. */
unsigned runtime_splr_next_ticks(void) {
    return atomic_load_explicit(splr_tick_state,memory_order_relaxed);
}

static _Atomic uint32_t splr_aim_enabled;
static _Atomic int splr_aim_ready;

int runtime_splr_hybrid_aim(void) {
    return atomic_load(&splr_aim_ready) ? (int)atomic_load(&splr_aim_enabled) : -1;
}

void runtime_splr_hybrid_aim_set(int enabled) {
    if (!atomic_load(&splr_aim_ready) || getenv("SPLR_HYBRID_AIM")) return;
    atomic_store(&splr_aim_enabled, !!enabled);
    runtime_setting_save("hybrid-aim.txt", enabled ? "on" : "off", "hybrid aiming");
    fprintf(stderr, "[splr-aim] hybrid aiming %s\n", enabled ? "on" : "off");
}

static void patch_splr_hybrid_aim(Module *m) {
    if (getenv("TOTK_EXPORT_IOS")) return;
    const char *e = getenv("SPLR_HYBRID_AIM");
    char saved[16];
    int enabled = e ? strcmp(e, "0") != 0 :
        !(runtime_setting_word("hybrid-aim.txt", saved, sizeof saved) && !strncmp(saved, "off", 3));
    if (!splr_hybrid_aim(m->base, m->text_end, m->ro_off, (uintptr_t)&splr_aim_enabled)) {
        fprintf(stderr, "[splr-aim] unknown camera code, keeping original controls\n");
        return;
    }
    atomic_store(&splr_aim_enabled, enabled);
    atomic_store(&splr_aim_ready, 1);
    fprintf(stderr, "[splr-aim] hybrid aiming %s%s\n", enabled ? "on" : "off", e ? " (override)" : "");
}

/* v65536: GameFramework's calc phase calls the task tree once at
   main+0x11c0d24. Keep setup, draw, GPU submission and present once per
   frame. The framework may request its own special multi-step mode. */
static void patch_splr_clock(Module *m) {
    const char *e = getenv("TOTK_REALTIME");
    if (getenv("TOTK_EXPORT_IOS") || (e && !strcmp(e,"0"))) return;
    const uintptr_t site = 0x11c0d24, calc = 0x31b9480;
    uintptr_t stub = ((m->text_end+15)&~15ULL)+128;
    const uintptr_t ui = 0x3ea5360;
    uint32_t code[SPLR_TICK_WORDS];
    if (ui+12 > m->text_end || site+8 > m->text_end || calc >= m->text_end || stub+sizeof code > m->ro_off)
        runtime_fail("Splatoon frame step outside main text or padding");
    uint32_t got[3];
    memcpy(got,m->base+site-4,sizeof got);
    if (got[0]!=0xaa1303e0 || got[1]!=0x947fe1d7 || got[2]!=0xb9434a68)
        runtime_fail("Splatoon calc call differs from verified v65536");
    memcpy(got,m->base+ui,sizeof got);
    if (got[0]!=0xd503237f || got[1]!=0xa9bd7bfd || got[2]!=0xa90157f6)
        runtime_fail("Splatoon UI task differs from verified v65536");
    for (unsigned k=0;k<sizeof code;k++) if (m->base[stub+k])
        runtime_fail("Splatoon frame step padding in use");
    splr_tick_code(code,stub,calc,site+4,ui+4,(uintptr_t)splr_tick_state);
    uint32_t jump = bananza_display_branch(site,stub);
    memcpy(m->base+stub,code,sizeof code);
    memcpy(m->base+site,&jump,sizeof jump);
    jump = bananza_display_branch(ui,stub+SPLR_UI_WORD*4);
    memcpy(m->base+ui,&jump,sizeof jump);
    splr_realtime = 1;
    fprintf(stderr,"[splr-step] 60 Hz simulation, up to 3 updates per render\n");
}
void runtime_frame_step_pin(double ms) {
    atomic_store(&splr_pin_us,ms>0 && ms<=100 ? (unsigned)(ms*1000+0.5) : 0);
}
void runtime_frame_step_update(uint64_t now_ns) {
    if (!splr_realtime && !splr_dynamic) return;
    static SplrClock clock;
    static uint64_t window_start;
    static unsigned pinned;
    uint64_t wall_ns = now_ns;
    unsigned us = atomic_load(&splr_pin_us);
    pinned += us != 0;
    if (us) now_ns = clock.last + (uint64_t)us*1000;
    int ink = mtl_splr_ink_ready();
    if (splr_dynamic) {
        static uint64_t last_sample;
        unsigned old = splr_drs.height;
        double gpu = mtl_splr_gpu_ms();
        unsigned height = splr_drs_step(&splr_drs,ink && !us,gpu,(wall_ns-last_sample)/1e6);
        last_sample = wall_ns;
        if (height != old) {
            atomic_store_explicit(&splr_scale,height/1440.0f,memory_order_relaxed);
            fprintf(stderr,"[splr-scale] scene %up -> %up\n",old,height);
        }
    }
    if (!splr_realtime) return;
    unsigned n = splr_frame_ticks(&clock,now_ns,ink);
    atomic_store_explicit(splr_tick_state,n,memory_order_release);
    static unsigned renders,steps,ink_frames;
    ink_frames+=ink;
    steps+=n;
    if (++renders==300) {
        if (window_start && wall_ns > window_start && !pinned) {
            double seconds = (wall_ns - window_start) * 1e-9;
            fprintf(stderr,"[splr-step] %u simulation ticks / %u presents, %u paint frames, %.3f s, %.2f Hz simulation, %.2f FPS rendered\n",
                    steps,renders,ink_frames,seconds,steps/seconds,renders/seconds);
        } else {
            fprintf(stderr,"[splr-step] %u simulation ticks / %u presents, %u paint frames%s\n",
                    steps,renders,ink_frames,pinned ? " (pinned)" : "");
        }
        window_start=wall_ns;
        pinned=0;
        renders=steps=ink_frames=0;
    }
}
#else
/* No frame-step patch: these are what the frontend and the frame lock call. */
void runtime_frame_step_pin(double ms) { (void)ms; }
void runtime_frame_step_update(uint64_t now_ns) { (void)now_ns; }
#endif

#if defined(GAME_DKB) || defined(GAME_POKOPIA)
static pthread_once_t output_once=PTHREAD_ONCE_INIT;
static unsigned output_w,output_h;
static unsigned output_start_w,output_start_h;
static int output_has_size;
static _Atomic(uint64_t *) output_page;
static int output_graph;   /* Pokopia: the render graph follows the committed size (TOTK_LIVE_GRAPH=1) */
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
    if(output_w>3840||output_h>2160)runtime_fail("Pokopia native display supports at most 3840x2160");
    output_w=3840;output_h=2160;
#endif
#endif
}
#endif
#if !defined(GAME_TOTK2) && !defined(GAME_BOTW2)   /* the Editions' resolution: ns2_edition_output.h */
int runtime_output_res(unsigned *w, unsigned *h) {
#ifdef GAME_SPLR
    pthread_once(&splr_output_once,splr_output_initialize);
    if(!splr_output_w||!splr_output_h)return 0;
    *w=splr_output_w;*h=splr_output_h;return 1;
#elif defined(GAME_DKB) || defined(GAME_POKOPIA)
    pthread_once(&output_once,output_initialize);
    if(!output_has_size)return 0;
    *w=output_w;*h=output_h;return 1;
#else
    (void)w; (void)h; return 0;
#endif
}
#endif
int runtime_render_res(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }   /* no larger scene size for the heaps (romfs.c) */
#if !defined(GAME_TOTK2) && !defined(GAME_BOTW2)
#ifdef GAME_POKOPIA
/* How much Pokopia's graphics manager heaps (its GPU buffer and render-target heaps) grow for the capacity, and with them
   the memory heap they come from (patch_pokopia_display) and the application pool. The iOS export carries the memory
   heap as shipped: iOS grows none. TOTK_POKOPIA_HEAPS=0 (diagnostic) grows none on the Mac either. */
static uint64_t pokopia_heap_growth(void) {
#if TARGET_OS_IPHONE
    return 0;
#else
    unsigned w,h;
    const char *off=getenv("TOTK_POKOPIA_HEAPS");
    if(off&&!strcmp(off,"0"))return 0;
    return runtime_output_res(&w,&h)?pokopia_graphics_heaps_growth(w,h):0;
#endif
}
#endif
uint64_t runtime_output_res_extra_bytes(void) {
#ifdef GAME_DKB
    unsigned w,h;
    if(runtime_output_res(&w,&h))return bananza_render_pool_bytes(w,h)-(200ULL<<20);
#elif defined(GAME_POKOPIA)
    return pokopia_heap_growth();
#endif
    return 0;
}
uint64_t runtime_output_size_current(void) {
#ifdef GAME_SPLR
    unsigned w=1920,h=1080;runtime_output_res(&w,&h);
    return (uint64_t)h<<32|w;
#elif defined(GAME_DKB) || defined(GAME_POKOPIA)
    pthread_once(&output_once,output_initialize);
    uint64_t *p=atomic_load(&output_page);
    return p?atomic_load((_Atomic uint64_t *)(p+1)):((uint64_t)output_start_h<<32|output_start_w);
#else
    return 1920ull|(1080ull<<32);
#endif
}
#endif
#if defined(GAME_DKB) || defined(GAME_POKOPIA)
int runtime_output_size_set(unsigned w,unsigned h) {
    unsigned mw,mh;uint64_t *p=atomic_load(&output_page);
    if(!p||!w||!h||!runtime_output_res(&mw,&mh)||w>mw||h>mh)return 0;
    atomic_store((_Atomic uint64_t *)(p+1),(uint64_t)h<<32|w);
#if !TARGET_OS_IPHONE
    void runtime_front_resize_output(unsigned,unsigned);runtime_front_resize_output(w,h);
#endif
    fprintf(stderr,"[totk] " GAME_NAME " live resolution requested: %ux%u (capacity %ux%u)\n",w,h,mw,mh);
    if(output_graph){   /* the crop the native resize applies now and how often the graph was rebuilt (pokopia_graph_submit) */
        uint64_t g=atomic_load((_Atomic uint64_t *)(p+5)),n=atomic_load((_Atomic uint64_t *)(p+6));
        fprintf(stderr,"[totk] " GAME_NAME " crop before this request: %ux%u, %llu render graph rebuilds\n",(unsigned)g,(unsigned)(g>>32),(unsigned long long)n);
    }
    return 1;
}
#endif
int runtime_output_res_toggle(void) { return 0; }
int runtime_output_mode_cycle(void) { return 0; }
int runtime_aspect_toggle(void) { return 0; }
int runtime_aspect_step(void) { return -1; }   /* the settings panel selects the ratio */
#if !defined(GAME_TOTK2) && !defined(GAME_BOTW2)   /* the Editions' aspect ratio: aspect_patch.h (tk2_patches.h patch_aspect), botw_aspect.h */
float runtime_aspect_now(void) { return 0; }
void runtime_aspect_view(double w, double h) { (void)w; (void)h; }
#endif
#if !defined(GAME_TOTK2) && !defined(GAME_BOTW2)   /* the Editions': ns2_edition_output.h */
int runtime_output_modes(void) { return 0; }
int runtime_output_mode(void) { return OUTPUT_MODE_OFF; }
int runtime_output_mode_set(int mode) { (void)mode; return 0; }
int runtime_output_native(int mode, unsigned *w, unsigned *h) { (void)mode; (void)w; (void)h; return 0; }
/* 自适应窗口分辨率 (runtime.h): no canvas of the window's size for a Switch 2 game; the settings window's call (settings_game.h,
   compiled for every game but Bananza and Pokopia) finds none and leaves the picture as it is. */
int runtime_output_canvas_max(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
int runtime_output_canvas_set(unsigned w, unsigned h) { (void)w; (void)h; return 0; }
#endif
#if !defined(GAME_TOTK2) && !defined(GAME_BOTW2)
int runtime_aspect_set_ratio(float r) {
#if defined(GAME_DKB) || defined(GAME_POKOPIA)
    if(!isfinite(r)||r<0.5f||r>8)return 0;
    uint64_t s=runtime_output_size_current();unsigned w,h=(unsigned)(s>>32),mw,mh;
    if(!runtime_output_res(&mw,&mh))return 0;
    if(!ns2_aspect_size(r,h,mw,mh,&w,&h))return 0;
    return runtime_output_size_set(w,h);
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
#else
    return 0;
#endif
}
float runtime_aspect_start(void) {
#if defined(GAME_DKB) || defined(GAME_POKOPIA)
    return output_start_h?(float)output_start_w/output_start_h:0;
#else
    return 0;
#endif
}
void runtime_aspect_fullscreen(int on) { (void)on; }   /* Auto: Tears of the Kingdom only (aspect_patch.h) */
int runtime_aspect_set_auto(void) { return 0; }
int runtime_aspect_auto(void) { return 0; }
int runtime_aspect_auto_available(void) { return 0; }
#endif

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

#if defined(GAME_DKB) || defined(GAME_POKOPIA)
/* Shared PC-relative instruction encoder. */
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
    /* The graphics manager's creation argument: its GPU buffer and render-target heaps sized for the capacity (ns2_resolution.h) */
    if(n==0x1c8&&(uintptr_t)__builtin_return_address(0)==pokopia_main+0x1794000){
        unsigned w,h;if(!pokopia_heap_growth()||!runtime_output_res(&w,&h))return result;
        if(!pokopia_set_graphics_heaps(dst,n,w,h))runtime_fail("Pokopia graphics manager heaps differ from verified 2.0.1");
        fprintf(stderr,"[totk] Pokopia graphics heaps for %ux%u: GPU buffers 332 -> %.2f MiB, render targets 3500 -> %.2f MiB (graphics manager creation argument)\n",
                w,h,pokopia_buffer_heap_bytes(w,h)/1048576.0,pokopia_target_heap_bytes(w,h)/1048576.0);
        return result;
    }
    if(n==0xa0&&(uintptr_t)__builtin_return_address(0)==pokopia_main+0x17953f8){
        unsigned w,h;if(!runtime_output_res(&w,&h))return result;
        if(!pokopia_window_capacity(dst,n,w,h))runtime_fail("Pokopia native bounded window creation argument mismatch");
        fprintf(stderr,"[totk] Pokopia native bounded resize enabled: swapchain capacity %ux%u\n",w,h);
    }
    return result;
}
#if !TARGET_OS_IPHONE
/* The render graph at the committed size, rebuilt on the job worker that hands the frames off (pokopia_display.h
   pokopia_graph_step): main+0x882c60's boot build, switched to the way main+0x20301c0 switches graphs at run time. */
enum { POKOPIA_GRAPH_DESC=0x60985f9e, POKOPIA_GRAPH_PARAM=0xbae5890b };
static uintptr_t (*pokopia_graph_lookup)(uintptr_t sys,uint32_t hash);                               /* main+0x1fdcde0 */
static uintptr_t (*pokopia_graph_create)(uintptr_t sys,uintptr_t ctx,uint32_t param,uintptr_t desc); /* +0x1fdc110 */
static uint32_t (*pokopia_graph_drive)(uintptr_t holder,uintptr_t ctx,uintptr_t sys,uintptr_t x3);   /* +0x9fc100 */
static void (*pokopia_graph_help)(uintptr_t jobs,uintptr_t ctx,uint8_t *flag,uint32_t mode);         /* +0x2044dc0 */
static void (*pokopia_graph_yield)(void);                                                            /* +0x27464f0 */
static void (*pokopia_graph_switch)(uintptr_t sys,uintptr_t ctx,uintptr_t holder);                   /* +0x1fdd700 */
static void (*pokopia_graph_drop)(uintptr_t holder,uintptr_t ctx,uintptr_t sys);                     /* +0x69ed3c */
static uintptr_t pokopia_graph_ctrl_slot,pokopia_graph_desc,pokopia_graph_boot,pokopia_graph_foreign;
static pokopia_graph_state pokopia_graph;
static atomic_int pokopia_graph_busy;
static atomic_uint pokopia_graph_others_started,pokopia_graph_others_done;   /* switches made outside the producer */
static int pokopia_graph_started;
static uint64_t pokopia_graph_switched_ns,pokopia_graph_cropped_ns,pokopia_graph_nested;
static uint64_t pokopia_graph_wait_ns;   /* since when the producer waits: for the render thread to take the graph, or for the crop to be applied */
static int pokopia_graph_late;           /* that wait passed 2 s and was logged */
static uintptr_t pokopia_graph_sys;      /* the graph system the submit node hands frames off from */
static _Atomic uintptr_t pokopia_graph_unset;   /* the renderer of the graph the producer switched to, until a frame renders it */
static _Atomic uint64_t pokopia_graph_unset_ns;
static unsigned pokopia_graph_requests;  /* the game's own set-up requests the frame took (render thread only) */
void mtl_present_hold(int on);   /* nvn_mtl.m: presents left out, the screen keeps the last picture */
/* A size change (pokopia_display.h, POKOPIA_SIZE_*). Presents are held from its first crop until the committed size's
   first picture (no change under way and the crop applied), so the interim graph's small pictures never reach the
   screen, 2 s at most; TOTK_LIVE_GRAPH_HOLD=0 shows them, for an A/B. What the change waited for is logged. */
static int pokopia_graph_hold_on=1;
static struct {
    uint64_t start_ns,held_ns;     /* the change began; presents held since (0: not held) */
    uint64_t from,interim;         /* the graph it began from; the interim */
    uint64_t switched_used;        /* render-target memory right after the interim's switch */
    unsigned paced,late,restarts,others;   /* hand-offs that waited; past 250 ms; drain counts started again; others_started */
    uint64_t paced_max_ns;
} pokopia_change;
static uint32_t pokopia_call(uint64_t at,uint64_t to) {return bananza_display_branch(at,to)|0x80000000u;}   /* bl to */
static uint64_t pokopia_graph_word(uintptr_t at) {uint64_t v;memcpy(&v,(const void *)at,8);return v;}
static uint8_t pokopia_graph_byte(uintptr_t at) {return __atomic_load_n((const uint8_t *)at,__ATOMIC_ACQUIRE);}
static uint32_t pokopia_graph_flags(uintptr_t at) {return __atomic_load_n((const uint32_t *)at,__ATOMIC_ACQUIRE);}
/* The registry (pokopia_registry.h), read under the read lock the game's lookup takes (sys+0x2f0). A handle: +0x0 its
   counts, +0x20 its type (the type's vtable +0xa0 makes it, main+0x1fe058c), +0x28 what it made (a render target's
   texture descriptor); the reference's +0x20 is its declaration (main+0x1ffabd4). A handle can be let go and freed
   while it is read here, so it is read with mach_vm_read_overwrite. */
static void (*pokopia_registry_lock)(uintptr_t lock,uintptr_t ctx);   /* main+0x1fe5460 */
static void (*pokopia_registry_unlock)(uintptr_t lock);               /* main+0x1fe557c */
static void (*pokopia_graph_unref)(uintptr_t sys,uintptr_t ref);     /* main+0x1ff9178 */
static uintptr_t pokopia_texture_vt_slot;                              /* main+0x34b6cb8: [slot]+0x10, a descriptor's vtable */
static int pokopia_detach_on=1;   /* TOTK_LIVE_GRAPH_DETACH=0: the build takes the registry's handles as they are */
static int pokopia_registry_on;   /* TOTK_LIVE_GRAPH_REGISTRY=1: the registry around each rebuild, logged */
static uint64_t pokopia_registry_later_ns;   /* when to compare again after a switch (0: not due) */
typedef struct { pokopia_registry_item *v; unsigned cap; pokopia_registry_count c; } pokopia_registry_list;
static uint64_t pokopia_registry_peek(uintptr_t at) {
    uint64_t v=0;mach_vm_size_t got=0;
    return at&&mach_vm_read_overwrite(mach_task_self(),at,8,(mach_vm_address_t)(uintptr_t)&v,&got)==KERN_SUCCESS&&got==8?v:0;
}
/* every name whose reference caches a handle; the caller holds the read lock */
static void pokopia_registry_list_locked(uintptr_t sys,pokopia_registry_list *l) {
    const uintptr_t at=(uintptr_t)pokopia_graph_word(sys+0x2e8),root=at?(uintptr_t)pokopia_graph_word(at):0;
    for(;;){
        l->c=pokopia_registry_read(root,l->v,l->cap);
        if(l->c.listed==l->c.cached)return;
        const unsigned cap=l->c.cached+l->c.cached/4+256;
        pokopia_registry_item *v=realloc(l->v,(size_t)cap*sizeof *v);
        if(!v){fprintf(stderr,"[totk] Pokopia registry: no memory for %u handles; %u of %u listed\n",cap,l->c.listed,l->c.cached);return;}
        l->v=v;l->cap=cap;
    }
}
/* the main offset of the maker of a handle's type (a host address when outside main, 0 when unreadable); the types
   are few and live as long as the game; called on the producer only */
static uint64_t pokopia_handle_maker(uintptr_t handle) {
    static uintptr_t types[128];static uint64_t makers[128];static unsigned n;
    const uintptr_t type=(uintptr_t)pokopia_registry_peek(handle+0x20);
    for(unsigned i=0;i<n;i++)if(types[i]==type)return makers[i];
    const uintptr_t make=(uintptr_t)pokopia_registry_peek((uintptr_t)pokopia_registry_peek(type)+0xa0);
    const uint64_t m=make-pokopia_main<0x4000000?make-pokopia_main:make;
    if(n<128){types[n]=type;makers[n]=m;n++;}
    return m;
}
static void pokopia_registry_line(const char *when,const char *kind,const pokopia_registry_item *e,uint64_t maker) {
    const uintptr_t h=e->handle,res=(uintptr_t)pokopia_registry_peek(h+0x28),decl=(uintptr_t)pokopia_registry_peek(e->ref+0x20);
    const uint64_t own=pokopia_registry_peek(res+0xc);
    fprintf(stderr,"[totk] Pokopia registry %s, %s: key %#x reference %#lx handle %#lx counts %#llx made by %s%#llx resource %#lx vtable %#llx size %ux%u for %ux%u declaration %#lx word %#x\n",
            when,kind,e->key,(unsigned long)e->ref,(unsigned long)h,(unsigned long long)pokopia_registry_peek(h),maker<0x4000000?"main+":"",(unsigned long long)maker,
            (unsigned long)res,(unsigned long long)pokopia_registry_peek(res),(unsigned)(own&0xffff),(unsigned)((own>>16)&0xffff),(unsigned)((own>>32)&0xffff),
            (unsigned)((own>>48)&0xffff),(unsigned long)decl,(unsigned)pokopia_registry_peek(decl));
}
/* a reference's lock, as main+0x1ffa9a0 takes it (bit 31 of its first word) and releases it */
static void pokopia_ref_lock(uintptr_t ref) {
    _Atomic uint32_t *w=(_Atomic uint32_t *)ref;
    for(unsigned n=1;;n++){
        uint32_t v=atomic_load_explicit(w,memory_order_relaxed);
        if(!(v&0x80000000u)&&atomic_compare_exchange_weak_explicit(w,&v,v|0x80000000u,memory_order_acq_rel,memory_order_relaxed))return;
        if(!(n&0xfff))sched_yield();
    }
}
static void pokopia_ref_unlock(uintptr_t ref) {atomic_fetch_and_explicit((_Atomic uint32_t *)ref,0x7fffffffu,memory_order_acq_rel);}
/* Before the graph is built at extent, with the render context already at extent: the registry forgets every render
   target made for another render size (pokopia_registry.h), so the build makes it anew at extent (main+0x1ffa9a0 makes
   a handle when the reference caches none). Under the read lock, each reference under its own lock, the order the
   lookup takes them (main+0x1fdf8a0 resolves with the read lock held); the game's own detach (main+0x1ff9178) unlinks
   the reference from the handle and clears its cache. The handles stay with their holders, the old graph, until those
   let them go. */
/* The render-target memory a rebuild takes (12-13, pkp-pool-1): the device [rc+0x18] (main+0xd3f0ac) takes a texture's
   storage through its callback [dev+0x4d38] (main+0x179e294), main+0x11300ec, from the manager dev+0x4778
   (main+0x11300fc; dev+0x4398 only for [desc+0x2c] = 1), whose allocator hands the request to the manager's own heap at
   +0x140 ([allocator+0xa0], main+0x112e398): heap +0x58 used, +0x60 peak (main+0x17a5bc8-0x17a5bdc; main+0x17a5c44
   reads used). The pool it carves is the manager's [+0x20], our pool_t (size at +0x10). At the title, 2560x1440 at
   boot, the 3360x1440 rebuild after 1920 and 2560 found it full (3.16 of 3.42 GiB used): six render targets of
   main+0xd3ee60 got no storage (main+0x17a90dc with x22 = -1) and the first frame crashed on the missing handle. */
typedef struct { uint64_t used,peak,size; } pokopia_pool;
static pokopia_pool pokopia_pool_now(uintptr_t rc) {
    const uintptr_t dev=rc?(uintptr_t)pokopia_registry_peek(rc+0x18):0,mgr=dev?dev+0x4778:0;
    const uintptr_t pool=mgr?(uintptr_t)pokopia_registry_peek(mgr+0x20):0;
    if(!pool)return (pokopia_pool){0,0,0};
    return (pokopia_pool){pokopia_registry_peek(mgr+0x140+0x58),pokopia_registry_peek(mgr+0x140+0x60),pokopia_registry_peek(pool+0x10)};
}
static double pokopia_mb(uint64_t bytes) {return (double)bytes/(1024.0*1024.0);}
enum { POKOPIA_DETACHED_MAX=64 };
static uintptr_t pokopia_detached[POKOPIA_DETACHED_MAX];   /* the handles the last detach took from the registry */
static unsigned pokopia_detached_n;
static uint64_t pokopia_pool_later_ns[2];                  /* when to log the memory again after a switch: 1 s, 5 s */
static uint64_t pokopia_pool_extent;                       /* the size that switch went to */
static void pokopia_pool_later_log(uintptr_t rc,unsigned seconds) {
    const pokopia_pool m=pokopia_pool_now(rc);
    char words[POKOPIA_DETACHED_MAX*20+1];size_t at=0;words[0]=0;
    for(unsigned i=0;i<pokopia_detached_n&&at+20<sizeof words;i++)
        at+=(size_t)snprintf(words+at,sizeof words-at,"%s%#llx",i?" ":"",(unsigned long long)pokopia_registry_peek(pokopia_detached[i]));
    fprintf(stderr,"[totk] Pokopia render-target memory %u s after the %ux%u switch: %.0f MB used (peak %.0f MB) of %.0f MB; the %u handles detached "
            "before that build, first words: %s\n",seconds,(unsigned)pokopia_pool_extent,(unsigned)(pokopia_pool_extent>>32),pokopia_mb(m.used),
            pokopia_mb(m.peak),pokopia_mb(m.size),pokopia_detached_n,words);
}
/* The memory at each hand-off after a switch, when it changes (hand-offs since the switch, microseconds since it, MB
   used), until the 1 s line logs them: how soon the old graph's targets come back. */
enum { POKOPIA_POOL_STEPS=48 };
typedef struct { uint16_t handoff,mb; uint32_t us; } pokopia_pool_mark;
static pokopia_pool_mark pokopia_pool_steps[POKOPIA_POOL_STEPS];
static unsigned pokopia_pool_steps_n,pokopia_pool_handoffs;
static void pokopia_pool_step(uintptr_t rc) {
    if(!pokopia_pool_later_ns[0])return;
    const unsigned k=++pokopia_pool_handoffs;
    const uint16_t mb=(uint16_t)(pokopia_mb(pokopia_pool_now(rc).used)+0.5);
    if(pokopia_pool_steps_n&&pokopia_pool_steps[pokopia_pool_steps_n-1].mb==mb)return;
    if(pokopia_pool_steps_n<POKOPIA_POOL_STEPS)
        pokopia_pool_steps[pokopia_pool_steps_n++]=(pokopia_pool_mark){(uint16_t)(k<65535?k:65535),mb,(uint32_t)((runtime_now_ns()-pokopia_graph_switched_ns)/1000)};
}
static void pokopia_pool_steps_log(void) {
    char text[POKOPIA_POOL_STEPS*24+1];size_t at=0;text[0]=0;
    for(unsigned i=0;i<pokopia_pool_steps_n&&at+24<sizeof text;i++)
        at+=(size_t)snprintf(text+at,sizeof text-at,"%s%u: %.1f ms %u MB",i?"; ":"",pokopia_pool_steps[i].handoff,pokopia_pool_steps[i].us/1000.0,pokopia_pool_steps[i].mb);
    fprintf(stderr,"[totk] Pokopia render-target memory after the %ux%u switch, by hand-off when it changed (%u hand-offs in 1 s): %s\n",
            (unsigned)pokopia_pool_extent,(unsigned)(pokopia_pool_extent>>32),pokopia_pool_handoffs,text);
}
/* The renderer's render-target cache (12-13, pkp-crash-1/-2, pkp-dirty-3). main+0x8cb120 (x0 = G+0x10, G =
   [main+0x3561880]) looks the colour targets named at main+0x2810c40 and the depth 0xe13ddb4f up in the registry and
   keeps their render-target objects in S+0x4058/+0x4068/+0x4078/+0x4088/+0x40a0 (S = [main+0x3561758]), each only
   when its name is found; the field passes take them from there (main+0x10ed600 copies S+0x40a0 at +0x10ed94c). It
   runs from the per-frame display update (main+0x112e6a8 -> 0x91e280 -> 0xbfc6f4 -> 0xbfc764) and only while G+0x60
   is set, which it clears (+0x8cb41c). G's vt[2], main+0x8cb4dc, sets it; the game calls it once, right after making G
   at start-up (main+0xba3f54, before the graph is built; pkp-dirty-3: the one call from boot into the field). All 8
   names are render-size targets the detach makes anew, so after a rebuild the cache still held the old graph's
   targets, freed with it: entering the save, the main thread pushed the boot size's depth with other colours, the push
   was refused and the stack ran empty (main+0x52ab2c), and the render thread bound a depth whose view was gone
   (main+0x1144c18). After each switch the cache is marked stale the way the game marks it, through G's own vtable, and
   the game's own update takes the new targets on its next frame. TOTK_LIVE_GRAPH_STALE=0 leaves it (the crash, to
   compare). The objects and the size words at their +0x58 are logged at the switch and 1 s and 5 s after it. */
enum { POKOPIA_RT_CACHE=5 };
static const uint16_t pokopia_rt_cache_at[POKOPIA_RT_CACHE]={0x4058,0x4068,0x4078,0x4088,0x40a0};
static uintptr_t pokopia_rt_cache_slot,pokopia_renderer_slot;   /* main+0x3561880 (G), main+0x3561758 (S) */
static uintptr_t pokopia_rt_cache_vt,pokopia_rt_cache_mark;     /* G's vtable main+0x3280fd0, its vt[2] main+0x8cb4dc */
static int pokopia_rt_cache_on=1,pokopia_rt_cache_marked;
typedef struct { uintptr_t object[POKOPIA_RT_CACHE]; uint64_t size[POKOPIA_RT_CACHE]; } pokopia_rt_cache;
static pokopia_rt_cache pokopia_rt_cache_switch;   /* as it was at the last switch */
static pokopia_rt_cache pokopia_rt_cache_now(void) {
    pokopia_rt_cache c;memset(&c,0,sizeof c);
    const uintptr_t s=(uintptr_t)pokopia_registry_peek(pokopia_renderer_slot);
    for(unsigned i=0;s&&i<POKOPIA_RT_CACHE;i++){
        c.object[i]=(uintptr_t)pokopia_registry_peek(s+pokopia_rt_cache_at[i]);
        c.size[i]=c.object[i]?pokopia_registry_peek(c.object[i]+0x58):0;
    }
    return c;
}
static void pokopia_rt_cache_text(const pokopia_rt_cache *c,char *text,size_t room) {
    size_t at=0;text[0]=0;
    for(unsigned i=0;i<POKOPIA_RT_CACHE&&at+64<room;i++)
        at+=(size_t)snprintf(text+at,room-at,"%sS+%#x %#lx (%ux%u)",i?", ":"",(unsigned)pokopia_rt_cache_at[i],(unsigned long)c->object[i],
                             (unsigned)c->size[i],(unsigned)(c->size[i]>>32));
}
static void pokopia_rt_cache_stale(uint64_t extent) {
    const uintptr_t g=(uintptr_t)pokopia_registry_peek(pokopia_rt_cache_slot);
    const uintptr_t vt=g?(uintptr_t)pokopia_registry_peek(g):0,mark=vt?(uintptr_t)pokopia_registry_peek(vt+0x10):0;
    char text[POKOPIA_RT_CACHE*64+1];
    pokopia_rt_cache_switch=pokopia_rt_cache_now();pokopia_rt_cache_text(&pokopia_rt_cache_switch,text,sizeof text);
    pokopia_rt_cache_marked=0;
    if(!g||vt!=pokopia_rt_cache_vt||mark!=pokopia_rt_cache_mark){
        fprintf(stderr,"[totk] Pokopia render-target cache: G %#lx, vtable %#lx (want %#lx), vt[2] %#lx (want %#lx): not the class made at "
                "start-up, not marked stale after the %ux%u switch; it keeps %s\n",(unsigned long)g,(unsigned long)vt,(unsigned long)pokopia_rt_cache_vt,
                (unsigned long)mark,(unsigned long)pokopia_rt_cache_mark,(unsigned)extent,(unsigned)(extent>>32),text);
        return;
    }
    if(!pokopia_rt_cache_on){
        fprintf(stderr,"[totk] Pokopia render-target cache: TOTK_LIVE_GRAPH_STALE=0, left as it is after the %ux%u switch: %s\n",
                (unsigned)extent,(unsigned)(extent>>32),text);
        return;
    }
    ((uint32_t (*)(uintptr_t))mark)(g);
    pokopia_rt_cache_marked=1;
    fprintf(stderr,"[totk] Pokopia render-target cache marked stale after the %ux%u switch (G %#lx, main+0x8cb4dc): it held %s\n",
            (unsigned)extent,(unsigned)(extent>>32),(unsigned long)g,text);
}
/* 1 s and 5 s after a switch that marked it: whether the game's update took it (G+0x60 back to 0) and what it holds */
static void pokopia_rt_cache_later(unsigned seconds) {
    if(!pokopia_rt_cache_marked)return;
    const uintptr_t g=(uintptr_t)pokopia_registry_peek(pokopia_rt_cache_slot);
    const unsigned stale=g?(unsigned)(pokopia_registry_peek(g+0x60)&0xff):0;
    const pokopia_rt_cache c=pokopia_rt_cache_now();
    unsigned changed=0;for(unsigned i=0;i<POKOPIA_RT_CACHE;i++)changed+=c.object[i]!=pokopia_rt_cache_switch.object[i];
    char text[POKOPIA_RT_CACHE*64+1];pokopia_rt_cache_text(&c,text,sizeof text);
    fprintf(stderr,"[totk] Pokopia render-target cache %u s after the %ux%u switch: %s, %u of %u objects changed: %s\n",seconds,
            (unsigned)pokopia_pool_extent,(unsigned)(pokopia_pool_extent>>32),stale?"still marked stale (the game's update has not run)":"refreshed",
            changed,(unsigned)POKOPIA_RT_CACHE,text);
}
/* Which of the game's objects lets the old graph's render targets go (12-13, pkp-release-1). The render thread's take
   hands out [holder+0x28], the renderer, with no reference on the holder (main+0x1fdfe38-0x1fdfe44), and shifts the
   frames at sys+0x130 / +0x138, releasing the one at +0x138 through its vt[0x10] (main+0x1fdfe54-0x1fdfee8); the memory
   came back 3-4 hand-offs after a switch (pkp-3360-1). A rebuild's switch records the old graph (sys+0x120 before it)
   and its renderer; this logs, before and after the switch and at each of the next POKOPIA_RELEASE_MARKS-2 hand-offs, the
   holder's count word (strong count in bits 32-62, main+0x234140), the renderer's first two words, sys+0x128 / +0x130 /
   +0x138, the generations (sys+0x1d9 handed off / +0x1da taken) and the render-target memory used. */
enum { POKOPIA_RELEASE_MARKS=14 };
typedef struct { uint32_t us; uint16_t mb; uint8_t d9,da; uint64_t holder,r0,r8,f128,f130,f138; } pokopia_release_mark;
static pokopia_release_mark pokopia_release_marks[POKOPIA_RELEASE_MARKS];
static unsigned pokopia_release_n;
static uintptr_t pokopia_release_holder,pokopia_release_renderer;
static uint64_t pokopia_release_t0;
static void pokopia_release_mark_now(uintptr_t sys,uintptr_t rc) {
    if(!pokopia_release_holder||pokopia_release_n>=POKOPIA_RELEASE_MARKS)return;
    const uintptr_t h=pokopia_release_holder,r=pokopia_release_renderer;
    pokopia_release_marks[pokopia_release_n++]=(pokopia_release_mark){(uint32_t)((runtime_now_ns()-pokopia_release_t0)/1000),
        (uint16_t)(pokopia_mb(pokopia_pool_now(rc).used)+0.5),pokopia_graph_byte(sys+0x1d9),pokopia_graph_byte(sys+0x1da),pokopia_graph_word(h),
        r?pokopia_graph_word(r):0,r?pokopia_graph_word(r+8):0,pokopia_graph_word(sys+0x128),pokopia_graph_word(sys+0x130),pokopia_graph_word(sys+0x138)};
}
static const char *pokopia_release_name(uint64_t v,char *buf,size_t n) {
    if(v>pokopia_main&&v-pokopia_main<0x4000000)snprintf(buf,n,"main+%#llx",(unsigned long long)(v-pokopia_main));
    else snprintf(buf,n,"%#llx",(unsigned long long)v);
    return buf;
}
static void pokopia_release_log(void) {
    if(!pokopia_release_holder)return;
    for(unsigned i=0;i<pokopia_release_n;i++){
        const pokopia_release_mark *k=pokopia_release_marks+i;char a[32],b[32];
        fprintf(stderr,"[totk] Pokopia old graph %#lx %s: %.1f ms, %u MB, generation %u handed / %u taken, holder word %#llx (strong %llu), renderer %#lx words %s %s, "
                "frames +0x128 %#llx +0x130 %#llx +0x138 %#llx\n",(unsigned long)pokopia_release_holder,i==0?"before the switch":i==1?"after the switch":"hand-off",
                k->us/1000.0,k->mb,k->d9,k->da,(unsigned long long)k->holder,(unsigned long long)((k->holder>>32)&0x7fffffff),(unsigned long)pokopia_release_renderer,
                pokopia_release_name(k->r0,a,sizeof a),pokopia_release_name(k->r8,b,sizeof b),(unsigned long long)k->f128,(unsigned long long)k->f130,(unsigned long long)k->f138);
    }
    pokopia_release_holder=0;
}
static pokopia_registry_list pokopia_detach_list;
static void pokopia_graph_detach(uintptr_t sys,uintptr_t ctx,uint64_t extent) {
    const uint64_t t0=runtime_now_ns();
    const uintptr_t vt=(uintptr_t)pokopia_registry_peek(pokopia_texture_vt_slot)+0x10;
    unsigned textures=0,stale=0,detached=0,moved=0,foreign=0,undeclared=0;
    pokopia_detached_n=0;
    pokopia_registry_lock(sys+0x2f0,ctx);
    pokopia_registry_list_locked(sys,&pokopia_detach_list);
    const uint64_t listed=runtime_now_ns();
    for(unsigned i=0;i<pokopia_detach_list.c.listed;i++){
        const pokopia_registry_item *e=pokopia_detach_list.v+i;
        const uint64_t maker=pokopia_handle_maker(e->handle);
        if(!pokopia_texture_maker(maker))continue;
        const uintptr_t res=(uintptr_t)pokopia_registry_peek(e->handle+0x28);
        if((uintptr_t)pokopia_registry_peek(res)!=vt){foreign++;if(pokopia_registry_on)pokopia_registry_line("before the build","not a descriptor",e,maker);continue;}
        textures++;
        if(!pokopia_texture_stale((uint32_t)pokopia_registry_peek(res+0x10),extent))continue;
        stale++;
        if(!pokopia_registry_peek(e->ref+0x20)){undeclared++;continue;}   /* main+0x1ff9178 would let such a reference go */
        if(pokopia_registry_on)pokopia_registry_line("before the build","detached",e,maker);
        pokopia_ref_lock(e->ref);
        const int same=pokopia_graph_word(e->ref+8)==e->handle;
        if(same)pokopia_graph_unref(sys,e->ref);
        pokopia_ref_unlock(e->ref);
        if(same){detached++;if(pokopia_detached_n<POKOPIA_DETACHED_MAX)pokopia_detached[pokopia_detached_n++]=e->handle;}
        else moved++;
    }
    pokopia_registry_unlock(sys+0x2f0);
    fprintf(stderr,"[totk] Pokopia render graph: before the %ux%u build, %u of %u cached handles (%u names) are render targets, %u made for another size: "
            "%u detached, %u had changed, %u without a declaration kept; %u made by a render-target maker without a descriptor; walk %.1f ms, total %.1f ms\n",
            (unsigned)extent,(unsigned)(extent>>32),textures,pokopia_detach_list.c.cached,pokopia_detach_list.c.entries,stale,detached,moved,undeclared,foreign,
            (double)(listed-t0)/1e6,(double)(runtime_now_ns()-t0)/1e6);
}
/* TOTK_LIVE_GRAPH_REGISTRY=1: the registry now against the last snapshot: per maker, how many handles were reused, made
   (a name that cached none), replaced (another handle) or dropped (none now); a line for each render target and for up
   to 100 other changes. The snapshot then becomes the last. */
static pokopia_registry_list pokopia_registry_was,pokopia_registry_now;
static void pokopia_registry_snapshot(uintptr_t sys,uintptr_t ctx,pokopia_registry_list *l) {
    pokopia_registry_lock(sys+0x2f0,ctx);pokopia_registry_list_locked(sys,l);pokopia_registry_unlock(sys+0x2f0);
}
static void pokopia_registry_compare(uintptr_t sys,uintptr_t ctx,const char *when) {
    pokopia_registry_snapshot(sys,ctx,&pokopia_registry_now);
    const pokopia_registry_list *was=&pokopia_registry_was,*now=&pokopia_registry_now;
    enum { ROWS=128 };
    struct { uint64_t maker; unsigned n[POKOPIA_REG_KINDS]; } rows[ROWS];unsigned nrows=0,lines=0,kinds[POKOPIA_REG_KINDS]={0};
    for(unsigned pass=0;pass<2;pass++){
        const pokopia_registry_list *from=pass?was:now,*other=pass?now:was;
        for(unsigned i=0;i<from->c.listed;i++){
            const pokopia_registry_item *e=from->v+i,*o=pokopia_registry_find(other->v,other->c.listed,e->key);
            unsigned k;
            if(pass){if(o)continue;k=POKOPIA_REG_DROPPED;}else k=pokopia_registry_kind(o,e);
            kinds[k]++;
            const uint64_t maker=pokopia_handle_maker(e->handle);
            unsigned r=0;while(r<nrows&&rows[r].maker!=maker)r++;
            if(r==nrows&&nrows<ROWS){rows[r].maker=maker;memset(rows[r].n,0,sizeof rows[r].n);nrows++;}
            if(r<nrows)rows[r].n[k]++;
            if(pokopia_texture_maker(maker))pokopia_registry_line(when,pokopia_registry_kind_name(k),e,maker);
            else if(k!=POKOPIA_REG_REUSED&&lines<100){lines++;pokopia_registry_line(when,pokopia_registry_kind_name(k),e,maker);}
        }
    }
    for(unsigned r=0;r<nrows;r++)
        fprintf(stderr,"[totk] Pokopia registry %s by maker: %s%#llx: %u reused, %u made, %u replaced, %u dropped\n",when,rows[r].maker<0x4000000?"main+":"",
                (unsigned long long)rows[r].maker,rows[r].n[POKOPIA_REG_REUSED],rows[r].n[POKOPIA_REG_MADE],rows[r].n[POKOPIA_REG_REPLACED],rows[r].n[POKOPIA_REG_DROPPED]);
    fprintf(stderr,"[totk] Pokopia registry %s: %u names and %u handles before (%u nodes, %u bad), %u names and %u handles now (%u nodes, %u bad); "
            "%u reused, %u made, %u replaced, %u dropped\n",when,was->c.entries,was->c.cached,was->c.nodes,was->c.bad,now->c.entries,now->c.cached,now->c.nodes,now->c.bad,
            kinds[POKOPIA_REG_REUSED],kinds[POKOPIA_REG_MADE],kinds[POKOPIA_REG_REPLACED],kinds[POKOPIA_REG_DROPPED]);
    const pokopia_registry_list t=pokopia_registry_was;pokopia_registry_was=pokopia_registry_now;pokopia_registry_now=t;
}
/* main+0x1fdce78, the frame's set-up check (pokopia_graph_setup_code): rc->vt[0xd0] as the frame made it, its answer
   returned unchanged; the first frame that renders the graph the producer switched to is logged, and the game's own
   requests (pokopia_display.h: forcing one hung the render loop). */
static uint32_t pokopia_graph_setup_due(uintptr_t rc,uintptr_t renderer) {
    uint32_t (*requested)(uintptr_t)=(uint32_t (*)(uintptr_t))(uintptr_t)pokopia_graph_word(pokopia_graph_word(rc)+0xd0);
    const uint32_t asked=requested(rc)&1;
    uintptr_t unset=atomic_load(&pokopia_graph_unset);
    unsigned d=pokopia_graph_setup_decide(asked,renderer,unset);
    if((d&POKOPIA_SETUP_FIRST)&&!atomic_compare_exchange_strong(&pokopia_graph_unset,&unset,0))   /* a newer rebuild's */
        d=pokopia_graph_setup_decide(asked,renderer,0);
    const uint8_t taken=pokopia_graph_sys?pokopia_graph_byte(pokopia_graph_sys+0x1da):0;
    if(d&POKOPIA_SETUP_FIRST)
        fprintf(stderr,"[totk] Pokopia render graph: the first frame with the rebuilt graph (renderer %#lx, generation %u, %.1f ms after the switch began): %s\n",
                (unsigned long)renderer,taken,(double)(runtime_now_ns()-atomic_load(&pokopia_graph_unset_ns))/1e6,
                d&POKOPIA_SETUP_DUE?"set up first, on the game's own request":"no set-up asked");
    else if(asked&&++pokopia_graph_requests<=16)   /* the game's own requests: at boot, and whatever else asks */
        fprintf(stderr,"[totk] Pokopia render graph: the game's set-up request #%u, renderer %#lx (generation %u)\n",pokopia_graph_requests,(unsigned long)renderer,taken);
    return d&POKOPIA_SETUP_DUE;
}
/* main+0x882c60's build at extent: 0x1fdc110 makes the holder, 0x9fc100 drives it until built, helping the job
   context's jobs between passes as the switch's own drive loop does (main+0x1fdd788-0x1fdd7ec); [holder+0x28] is
   its renderer. 0 and the render context's size as it was when it was not built. */
static uintptr_t pokopia_graph_build(uintptr_t sys,uintptr_t ctx,uintptr_t rc,uint64_t extent,unsigned *passes) {
    const uint64_t before=pokopia_graph_word(rc+0x658);
    memcpy((void *)(rc+0x658),&extent,8);   /* what every screen texture of the graph is sized from (main+0xd3d620) */
    if(pokopia_detach_on)pokopia_graph_detach(sys,ctx,extent);
    const uintptr_t holder=pokopia_graph_create(sys,ctx,POKOPIA_GRAPH_PARAM,pokopia_graph_desc);
    *passes=0;
    if(holder){
        for(*passes=1;!(pokopia_graph_drive(holder,ctx,sys,pokopia_graph_word(holder+0x58))&1);++*passes){
            uint8_t help=1;
            if(ctx)pokopia_graph_help(pokopia_graph_word(ctx+8),ctx,&help,2);else pokopia_graph_yield();
        }
        if(pokopia_graph_word(holder+0x28))return holder;
        pokopia_graph_drop(holder,ctx,sys);
    }
    memcpy((void *)(rc+0x658),&before,8);
    return 0;
}
/* While the old graph drains, the producer hands a frame off only once the render thread has taken the one before
   (sys+0x1da = +0x1d9), as the switch itself waits for a frame that must not be skipped (main+0x1fdd95c-0x1fdda68):
   an untaken frame is let go at the next hand-off (main+0x1fddad0), and the render thread then renders one frame fewer
   than the generations count (pokopia_display.h). 250 ms at most; 0: the wait ran out. */
static int pokopia_graph_pace(uintptr_t sys) {
    if(pokopia_graph_byte(sys+0x1da)==pokopia_graph_byte(sys+0x1d9))return 1;
    const uint64_t t0=runtime_now_ns();
    int taken=1;
    for(unsigned n=1;pokopia_graph_byte(sys+0x1da)!=pokopia_graph_byte(sys+0x1d9);n++){
        if(runtime_now_ns()-t0>250000000ULL){taken=0;break;}
        if(n&15)sched_yield();else usleep(50);
    }
    const uint64_t waited=runtime_now_ns()-t0;
    pokopia_change.paced++;
    if(waited>pokopia_change.paced_max_ns)pokopia_change.paced_max_ns=waited;
    if(!taken)pokopia_change.late++;
    return taken;
}
static void pokopia_graph_hold(int on) {
    if(!pokopia_graph_hold_on)return;
    if(on){pokopia_change.held_ns=runtime_now_ns();mtl_present_hold(1);return;}
    if(!pokopia_change.held_ns)return;
    mtl_present_hold(0);
    const uint64_t now=runtime_now_ns();
    fprintf(stderr,"[totk] Pokopia render graph: presents held %.1f ms for the change from %ux%u through %ux%u to %ux%u%s; %u hand-offs waited for the "
            "render thread's take (longest %.1f ms, %u past 250 ms), the drain count started again %u times\n",(double)(now-pokopia_change.held_ns)/1e6,
            (unsigned)pokopia_change.from,(unsigned)(pokopia_change.from>>32),(unsigned)pokopia_change.interim,(unsigned)(pokopia_change.interim>>32),
            (unsigned)pokopia_graph.graph,(unsigned)(pokopia_graph.graph>>32),pokopia_graph.stage!=POKOPIA_SIZE_IDLE||pokopia_graph.pending?
            " (2 s passed: let go before the committed size's first picture)":"",pokopia_change.paced,(double)pokopia_change.paced_max_ns/1e6,
            pokopia_change.late,pokopia_change.restarts);
    pokopia_change.held_ns=0;
}
static void pokopia_graph_log_events(unsigned events,uintptr_t current,uint64_t committed,uint64_t cap,uint64_t crop,uint8_t taken) {
    const uint64_t now=runtime_now_ns();
    if(events&POKOPIA_GRAPH_SETTLED)
        fprintf(stderr,"[totk] Pokopia render graph %ux%u taken by the render thread (generation %u, %.1f ms after the switch): crop %ux%u\n",
                (unsigned)pokopia_graph.graph,(unsigned)(pokopia_graph.graph>>32),taken,(double)(now-pokopia_graph_switched_ns)/1e6,(unsigned)crop,(unsigned)(crop>>32));
    if(events&POKOPIA_GRAPH_CROPPED){
        pokopia_graph_cropped_ns=now;
        fprintf(stderr,"[totk] Pokopia render graph %ux%u: crop %ux%u for committed %ux%u\n",(unsigned)pokopia_graph.graph,(unsigned)(pokopia_graph.graph>>32),
                (unsigned)crop,(unsigned)(crop>>32),(unsigned)committed,(unsigned)(committed>>32));
    }
    if(events&POKOPIA_GRAPH_REFUSED)
        fprintf(stderr,"[totk] Pokopia render graph: committed %ux%u is outside the capacity %ux%u; the graph stays %ux%u\n",(unsigned)committed,(unsigned)(committed>>32),
                (unsigned)cap,(unsigned)(cap>>32),(unsigned)pokopia_graph.graph,(unsigned)(pokopia_graph.graph>>32));
    if((events&POKOPIA_GRAPH_FOREIGN)&&pokopia_graph_foreign!=current){
        pokopia_graph_foreign=current;
        fprintf(stderr,"[totk] Pokopia render graph: the current graph %#lx (description %#llx) is not the boot's kind (%#lx); committed %ux%u waits\n",(unsigned long)current,
                (unsigned long long)pokopia_graph_word(current+0x20),(unsigned long)pokopia_graph_desc,(unsigned)committed,(unsigned)(committed>>32));
    }
}
/* main+0x2658b4c, the per-frame submit node, tail-calls here (pokopia_graph_tail_code): x0 = sys, x1 = its job
   context, x2 = 0. Its caller (main+0x89ea70) does not use a result. */
static void pokopia_graph_submit(uintptr_t sys,uintptr_t ctx) {
    int idle=0;
    if(!atomic_compare_exchange_strong(&pokopia_graph_busy,&idle,1)){   /* a frame run while this worker helps jobs */
        if(!pokopia_graph_nested++)fprintf(stderr,"[totk] Pokopia render graph: a submit ran inside another; it switches as shipped\n");
        atomic_fetch_add(&pokopia_graph_others_started,1);
        pokopia_graph_switch(sys,ctx,0);
        atomic_fetch_add(&pokopia_graph_others_done,1);
        return;
    }
    uint64_t *p=atomic_load(&output_page);
    const uintptr_t global=(uintptr_t)pokopia_graph_word(pokopia_graph_ctrl_slot),ctrl=global?(uintptr_t)pokopia_graph_word(global):0;
    const uintptr_t rc=(uintptr_t)pokopia_graph_word(sys+0xf0),current=(uintptr_t)pokopia_graph_word(sys+0x120);
    const uint64_t boot_size=rc?pokopia_graph_word(rc+0x658):0;   /* 0 before main+0xbacda4 sized the render context */
    if(!p||!ctrl||!current||!(uint32_t)boot_size||!(boot_size>>32)){pokopia_graph_switch(sys,ctx,0);atomic_store(&pokopia_graph_busy,0);return;}
    _Atomic uint64_t *crop_at=(_Atomic uint64_t *)(p+5);
    if(!pokopia_graph_started){   /* the graph main+0x882c60 built at boot, from the render context's size */
        pokopia_graph_started=1;pokopia_graph_boot=current;pokopia_graph_sys=sys;
        pokopia_graph.graph=boot_size;
        pokopia_graph_desc=pokopia_graph_lookup(sys,POKOPIA_GRAPH_DESC);
        const uint64_t was=atomic_load(crop_at),fit=pokopia_extent_min(was,pokopia_graph.graph);
        if(fit!=was)atomic_store(crop_at,fit);
        fprintf(stderr,"[totk] Pokopia render graph: boot graph %#lx at %ux%u (description %#llx, the boot's kind %#lx), crop %ux%u, committed %ux%u, job context %#lx\n",
                (unsigned long)current,(unsigned)pokopia_graph.graph,(unsigned)(pokopia_graph.graph>>32),(unsigned long long)pokopia_graph_word(current+0x20),
                (unsigned long)pokopia_graph_desc,(unsigned)fit,(unsigned)(fit>>32),(unsigned)pokopia_graph_word(ctrl+0x48),(unsigned)(pokopia_graph_word(ctrl+0x48)>>32),(unsigned long)ctx);
    }
    const uint64_t committed=pokopia_graph_word(ctrl+0x48),applied=atomic_load((_Atomic uint64_t *)(p+4)),was=atomic_load(crop_at);
    const uint8_t taken=pokopia_graph_byte(sys+0x1da);
    const int ours=pokopia_graph_desc&&pokopia_graph_word(current+0x20)==pokopia_graph_desc;
    if(pokopia_graph.stage==POKOPIA_SIZE_DRAIN){   /* another switch's hand-off may have let a frame go untaken */
        const unsigned o=atomic_load(&pokopia_graph_others_started);
        if(o!=pokopia_change.others){pokopia_change.others=o;pokopia_change.restarts++;pokopia_graph_dropped(&pokopia_graph,pokopia_graph_byte(sys+0x1d9));}
    }
    const unsigned stage=pokopia_graph.stage;   /* before the step: SHRINK builds the interim, DRAIN the committed size */
    uint64_t crop=was;unsigned events;
    const int action=pokopia_graph_step(&pokopia_graph,committed,p[0],applied,taken,ours,&crop,&events);
    if(crop!=was)atomic_store(crop_at,crop);
    if(events&POKOPIA_GRAPH_CHANGE){
        const pokopia_pool m=pokopia_pool_now(rc);
        pokopia_change=(__typeof__(pokopia_change)){.start_ns=runtime_now_ns(),.from=pokopia_graph.back,.interim=crop,
                                                    .others=atomic_load(&pokopia_graph_others_started)};
        pokopia_graph_hold(1);
        fprintf(stderr,"[totk] Pokopia render graph: size change %ux%u -> %ux%u through the interim %ux%u%s; render-target memory %.0f MB used of %.0f MB\n",
                (unsigned)pokopia_graph.back,(unsigned)(pokopia_graph.back>>32),(unsigned)committed,(unsigned)(committed>>32),(unsigned)crop,(unsigned)(crop>>32),
                pokopia_graph_hold_on?", presents held":"",pokopia_mb(m.used),pokopia_mb(m.size));
    }
    if(events)pokopia_graph_log_events(events,current,committed,p[0],crop,taken);
    if(pokopia_change.held_ns&&((pokopia_graph.stage==POKOPIA_SIZE_IDLE&&!pokopia_graph.pending&&applied==crop)||
                                runtime_now_ns()-pokopia_change.held_ns>2000000000ULL))pokopia_graph_hold(0);
    {   /* a wait past 2 s is logged once, with what it waits for */
        const uint64_t now=runtime_now_ns();
        const int building=action==POKOPIA_GRAPH_BUILD,take=pokopia_graph.pending;
        const int drain=!take&&!building&&pokopia_graph.stage==POKOPIA_SIZE_DRAIN;
        const int apply=!take&&!building&&!drain&&ours&&committed!=pokopia_graph.graph&&committed!=pokopia_graph.refused&&crop!=applied;
        if(!take&&!drain&&!apply){pokopia_graph_wait_ns=0;pokopia_graph_late=0;}
        else if(!pokopia_graph_wait_ns)pokopia_graph_wait_ns=now;
        else if(!pokopia_graph_late&&now-pokopia_graph_wait_ns>2000000000ULL){
            pokopia_graph_late=1;
            if(take)fprintf(stderr,"[totk] Pokopia render graph %ux%u: after 2 s the render thread has taken generation %u, not %u (0: the next hand-off)\n",
                            (unsigned)pokopia_graph.graph,(unsigned)(pokopia_graph.graph>>32),taken,pokopia_graph.gen);
            else if(drain)fprintf(stderr,"[totk] Pokopia render graph %ux%u (the interim): after 2 s the render thread has taken generation %u; the old graph's "
                                  "render targets are counted back at %u (0: not known yet); crop %ux%u, applied %ux%u\n",(unsigned)pokopia_graph.graph,
                                  (unsigned)(pokopia_graph.graph>>32),taken,pokopia_graph.drain,(unsigned)crop,(unsigned)(crop>>32),(unsigned)applied,(unsigned)(applied>>32));
            else fprintf(stderr,"[totk] Pokopia render graph %ux%u: after 2 s the native resize has applied %ux%u, not the crop %ux%u (no draw callback yet)\n",
                         (unsigned)pokopia_graph.graph,(unsigned)(pokopia_graph.graph>>32),(unsigned)applied,(unsigned)(applied>>32),(unsigned)crop,(unsigned)(crop>>32));
        }
    }
    pokopia_pool_step(rc);
    if(action!=POKOPIA_GRAPH_BUILD)pokopia_release_mark_now(sys,rc);
    for(unsigned k=0;k<2;k++)if(pokopia_pool_later_ns[k]&&runtime_now_ns()>=pokopia_pool_later_ns[k]){
        pokopia_pool_later_ns[k]=0;pokopia_pool_later_log(rc,k?5:1);pokopia_rt_cache_later(k?5:1);
        if(!k){pokopia_pool_steps_log();pokopia_release_log();}
    }
    if(pokopia_registry_later_ns&&runtime_now_ns()>=pokopia_registry_later_ns){
        pokopia_registry_later_ns=0;pokopia_registry_compare(sys,ctx,"1 s after the switch");
    }
    int switched=0;   /* to a graph built here; otherwise the frame is handed off as the node would */
    if(action==POKOPIA_GRAPH_BUILD){
        const uint64_t extent=pokopia_graph.build;
        if(stage==POKOPIA_SIZE_DRAIN){   /* the old graph's render targets are counted back: what the pool says */
            const pokopia_pool m=pokopia_pool_now(rc);
            fprintf(stderr,"[totk] Pokopia render graph: on the interim %ux%u, generation %u taken (counted back at %u): render-target memory %.0f MB used, "
                    "%.0f MB right after the interim's switch; %.0f MB free of %.0f MB before the %ux%u build\n",(unsigned)pokopia_graph.graph,
                    (unsigned)(pokopia_graph.graph>>32),taken,pokopia_graph.drain,pokopia_mb(m.used),pokopia_mb(pokopia_change.switched_used),
                    pokopia_mb(m.size>m.used?m.size-m.used:0),pokopia_mb(m.size),(unsigned)extent,(unsigned)(extent>>32));
        }
        if(pokopia_registry_on){
            const uint64_t t=runtime_now_ns();
            pokopia_registry_snapshot(sys,ctx,&pokopia_registry_was);
            fprintf(stderr,"[totk] Pokopia registry before the %ux%u build (render size %ux%u): %u names, %u handles, %u nodes, %u bad, %.1f ms\n",(unsigned)extent,
                    (unsigned)(extent>>32),(unsigned)boot_size,(unsigned)(boot_size>>32),pokopia_registry_was.c.entries,pokopia_registry_was.c.cached,
                    pokopia_registry_was.c.nodes,pokopia_registry_was.c.bad,(double)(runtime_now_ns()-t)/1e6);
        }
        const pokopia_pool pool_before=pokopia_pool_now(rc);
        const uint64_t t0=runtime_now_ns();unsigned passes;
        const uintptr_t holder=pokopia_graph_build(sys,ctx,rc,extent,&passes);
        const pokopia_pool pool_built=pokopia_pool_now(rc);
        if(pokopia_registry_on&&holder)pokopia_registry_compare(sys,ctx,"after the build");
        if(!holder){
            pokopia_graph_failed(&pokopia_graph,committed);
            fprintf(stderr,"[totk] Pokopia render graph: the %ux%u graph was not built (%u passes); it stays %ux%u%s; render-target memory %.0f MB used "
                    "before the build, %.0f MB after (peak %.0f MB) of %.0f MB\n",(unsigned)extent,(unsigned)(extent>>32),passes,
                    (unsigned)pokopia_graph.graph,(unsigned)(pokopia_graph.graph>>32),pokopia_graph.stage==POKOPIA_SIZE_DRAIN?", the size before the change is built next":"",
                    pokopia_mb(pool_before.used),pokopia_mb(pool_built.used),pokopia_mb(pool_built.peak),pokopia_mb(pool_built.size));
        }else{
            switched=1;
            const uint64_t built=runtime_now_ns(),graph_was=pokopia_graph.graph;
            const unsigned others=atomic_load(&pokopia_graph_others_started),others_done=atomic_load(&pokopia_graph_others_done);
            const uint8_t before=pokopia_graph_byte(sys+0x1d9);
            /* the set-up state the switch hands off with: sys+0x1f8 bit 0 (a set-up to request), sys+0x1e8 bit 31 (one
               pending), rc+0xf1c bits 1 / 0 (requested / made, not yet acknowledged) */
            const uint32_t flags_was=pokopia_graph_flags(sys+0x1f8),request_was=pokopia_graph_flags(rc+0xf1c);
            const uint64_t lock_was=__atomic_load_n((const uint64_t *)(sys+0x1e8),__ATOMIC_ACQUIRE);
            atomic_store(&pokopia_graph_unset_ns,runtime_now_ns());
            atomic_store(&pokopia_graph_unset,(uintptr_t)pokopia_graph_word(holder+0x28));   /* before any frame can take it */
            pokopia_release_holder=current;pokopia_release_renderer=(uintptr_t)pokopia_graph_word(current+0x28);
            pokopia_release_n=0;pokopia_release_t0=runtime_now_ns();pokopia_release_mark_now(sys,rc);
            {   /* the old graph's description and the hook its destroy calls first (main+0x1feb6ec: [[holder+0x20]]+0xe0) */
                const uintptr_t desc=(uintptr_t)pokopia_graph_word(current+0x20),dvt=desc?(uintptr_t)pokopia_graph_word(desc):0;char a[32],b[32],c[32];
                fprintf(stderr,"[totk] Pokopia old graph %#lx: description %#lx, its vtable %s, destroy hook %s; renderer %#lx, its vtable %s\n",(unsigned long)current,
                        (unsigned long)desc,pokopia_release_name(dvt,a,sizeof a),pokopia_release_name(dvt?pokopia_graph_word(dvt+0xe0):0,b,sizeof b),
                        (unsigned long)pokopia_release_renderer,pokopia_release_name(pokopia_release_renderer?pokopia_graph_word(pokopia_release_renderer):0,c,sizeof c));
            }
            pokopia_graph_switch(sys,ctx,holder);   /* takes the graph's reference and releases the old graph's */
            pokopia_graph_drop(holder,ctx,sys);      /* the build's own, as main+0x882f6c and main+0x2030248 release theirs */
            pokopia_rt_cache_stale(extent);          /* the renderer's render-target cache takes the new targets next frame */
            pokopia_release_mark_now(sys,rc);
            const pokopia_pool pool_switched=pokopia_pool_now(rc);
            fprintf(stderr,"[totk] Pokopia render-target memory around the %ux%u build: %.0f MB used before it, %.0f MB built, %.0f MB after the switch "
                    "(peak %.0f MB) of %.0f MB\n",(unsigned)extent,(unsigned)(extent>>32),pokopia_mb(pool_before.used),pokopia_mb(pool_built.used),
                    pokopia_mb(pool_switched.used),pokopia_mb(pool_switched.peak),pokopia_mb(pool_switched.size));
            pokopia_pool_extent=extent;
            const uint8_t after=pokopia_graph_byte(sys+0x1d9);
            /* the acknowledgement also waits for [sys+0xe0]+0x34 bit 29 when sys+0xe0 is set (main+0x1fdd170) */
            const uintptr_t ack_job=(uintptr_t)pokopia_graph_word(sys+0xe0);
            fprintf(stderr,"[totk] Pokopia render graph set-up state around the switch: sys+0x1f8 %#x -> %#x, sys+0x1e8 %#llx -> %#llx, rc+0xf1c %#x -> %#x, sys+0xe0 %#lx (+0x34 %#x)\n",
                    flags_was,pokopia_graph_flags(sys+0x1f8),(unsigned long long)lock_was,
                    (unsigned long long)__atomic_load_n((const uint64_t *)(sys+0x1e8),__ATOMIC_ACQUIRE),request_was,pokopia_graph_flags(rc+0xf1c),
                    (unsigned long)ack_job,ack_job?pokopia_graph_flags(ack_job+0x34):0);
            const int alone=others==others_done&&atomic_load(&pokopia_graph_others_started)==others;
            pokopia_graph_switched(&pokopia_graph,extent,before,after,alone);
            if(stage==POKOPIA_SIZE_SHRINK){   /* the interim's switch: the old graph drains from here */
                pokopia_change.interim=extent;pokopia_change.switched_used=pool_switched.used;
                pokopia_change.others=atomic_load(&pokopia_graph_others_started);
                const uint64_t w=pokopia_graph_word(current);
                fprintf(stderr,"[totk] Pokopia render graph: the old graph %#lx after the interim's switch: strong %llu (1: only the frame the render thread took "
                        "before holds it); the render context's deferred lists limit rc+0x818 %u (%u left), rc+0x850 %u (%u left) (0: none); its render "
                        "targets counted back at generation %u (0: the next hand-off's + %u)\n",(unsigned long)current,(unsigned long long)((w>>32)&0x7fffffff),
                        pokopia_graph_flags(rc+0x818),pokopia_graph_flags(rc+0x81c),pokopia_graph_flags(rc+0x850),pokopia_graph_flags(rc+0x854),
                        pokopia_graph.drain,(unsigned)POKOPIA_DRAIN_TAKES);
            }
            pokopia_graph_switched_ns=runtime_now_ns();pokopia_graph_wait_ns=pokopia_graph_switched_ns;pokopia_graph_late=0;
            if(pokopia_registry_on)pokopia_registry_later_ns=pokopia_graph_switched_ns+1000000000ULL;
            pokopia_pool_later_ns[0]=pokopia_graph_switched_ns+1000000000ULL;pokopia_pool_later_ns[1]=pokopia_graph_switched_ns+5000000000ULL;
            pokopia_pool_steps[0]=(pokopia_pool_mark){0,(uint16_t)(pokopia_mb(pool_switched.used)+0.5),0};pokopia_pool_steps_n=1;pokopia_pool_handoffs=0;
            const uint64_t n=atomic_fetch_add((_Atomic uint64_t *)(p+6),1)+1;
            fprintf(stderr,"[totk] Pokopia render graph rebuilt at %ux%u%s (was %ux%u): holder %#lx -> %#lx, %u drive passes, build %.1f ms, switch %.1f ms, "
                    "%.1f ms after the crop, hand-off generation %u (before %u%s), crop %ux%u, rebuild %llu\n",
                    (unsigned)extent,(unsigned)(extent>>32),stage==POKOPIA_SIZE_SHRINK?" (the interim)":"",(unsigned)graph_was,(unsigned)(graph_was>>32),(unsigned long)current,(unsigned long)holder,passes,
                    (double)(built-t0)/1e6,(double)(pokopia_graph_switched_ns-built)/1e6,pokopia_graph_cropped_ns?(double)(t0-pokopia_graph_cropped_ns)/1e6:0.0,
                    after,before,alone?"":"; another switch ran meanwhile: the next hand-off counts",(unsigned)crop,(unsigned)(crop>>32),(unsigned long long)n);
        }
    }
    if(!switched){
        const int paced=pokopia_graph.stage!=POKOPIA_SIZE_DRAIN||pokopia_graph_pace(sys);
        pokopia_graph_switch(sys,ctx,0);
        const uint8_t handed=pokopia_graph_byte(sys+0x1d9);
        pokopia_graph_handed(&pokopia_graph,handed);
        if(!paced){pokopia_change.restarts++;pokopia_graph_dropped(&pokopia_graph,handed);}
    }
    atomic_store(&pokopia_graph_busy,0);
}
/* main+0x2030238, the game's own switch at run time (main+0x20301c0), branches here (pokopia_graph_tail_code):
   logged, then switched as shipped. Not seen from boot to the world (12-13, pkp-switch-data-1). */
static void pokopia_graph_game_switch(uintptr_t sys,uintptr_t ctx,uintptr_t holder) {
    const uintptr_t current=(uintptr_t)pokopia_graph_word(sys+0x120);
    uint64_t *p=atomic_load(&output_page);const uint64_t crop=p?atomic_load((_Atomic uint64_t *)(p+5)):0;
    fprintf(stderr,"[totk] Pokopia render graph: the game switches %#lx -> %#lx (description %#llx%s%s), our graph %ux%u, crop %ux%u\n",
            (unsigned long)current,(unsigned long)holder,holder?(unsigned long long)pokopia_graph_word(holder+0x20):0ULL,
            holder&&pokopia_graph_word(holder+0x20)==pokopia_graph_desc?", the boot's kind":"",holder&&holder==pokopia_graph_boot?", the boot's graph":"",
            (unsigned)pokopia_graph.graph,(unsigned)(pokopia_graph.graph>>32),(unsigned)crop,(unsigned)(crop>>32));
    atomic_fetch_add(&pokopia_graph_others_started,1);
    pokopia_graph_switch(sys,ctx,holder);
    atomic_fetch_add(&pokopia_graph_others_done,1);
}
#endif
static void patch_pokopia_display(Module *m) {
    pokopia_main=(uintptr_t)m->base;
    unsigned mw=1920,mh=1080;if(!runtime_output_res(&mw,&mh))return;
    uint64_t page=(m->file_size+0x3fff)&~0x3fffULL,stub=(m->text_end+15)&~15ULL,site=0x22d598;
    if(page+0x4000!=m->size||stub+128+POKOPIA_CAMERA_WORDS*4>m->ro_off)runtime_fail("Pokopia display patch layout");
    uint64_t *p=(void *)(m->base+page);p[0]=(uint64_t)mh<<32|mw;
    p[1]=p[2]=(uint64_t)output_start_h<<32|output_start_w;p[3]=p[4]=0;
    p[5]=p[1];p[6]=0;   /* the crop (the boot size) and the render graph's rebuilds: pokopia_graph_submit */
    atomic_store(&output_page,p);
    /* TOTK_LIVE_GRAPH=1 (the Mac only): the render graph follows the committed size (pokopia_display.h). */
#if TARGET_OS_IPHONE
    const int graph=0;
#else
    const char *graph_env=getenv("TOTK_LIVE_GRAPH");
    const int graph=!getenv("TOTK_EXPORT_IOS")&&graph_env&&!strcmp(graph_env,"1");
#endif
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
    uint32_t code[POKOPIA_DISPLAY_GRAPH_WORDS];size_t code_size=POKOPIA_DISPLAY_WORDS*4;
    if(graph){pokopia_display_graph_code(code,(uintptr_t)m->base+stub,(uintptr_t)m->base+page,(uintptr_t)m->base+site+4);code_size=sizeof code;}
    else pokopia_display_code(code,(uintptr_t)m->base+stub,(uintptr_t)m->base+page,(uintptr_t)m->base+site+4);
    uint32_t word,jump=bananza_display_branch(site,stub);memcpy(&word,m->base+site,4);
#if TARGET_OS_IPHONE
    if(word!=jump||memcmp(m->base+stub,code,code_size))runtime_fail("Pokopia live display veneer not exported");
#else
    if(word!=0xaa0003f3)runtime_fail("Pokopia display controller differs from verified 2.0.1");
    for(unsigned k=0;k<code_size;k++)if(m->base[stub+k])runtime_fail("Pokopia display text padding in use");
    memcpy(m->base+stub,code,code_size);memcpy(m->base+site,&jump,4);
#endif
    uint32_t resize[POKOPIA_RESIZE_WORDS];const uint64_t resize_site=0x22d648,resize_stub=stub+64;
    pokopia_resize_code(resize,(uintptr_t)m->base+resize_stub,(uintptr_t)m->base+page,(uintptr_t)m->base+resize_site+4,graph);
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
    /* The scene passes' viewport and scaled extent read this frame's committed size, as the getters that
       size their targets do, in place of the compiled-in 1920x1080 (pokopia_display.h).
       TOTK_SCENE_EXTENT=0 (the Mac only, for an A/B): as shipped, the compiled-in size. */
    const uint64_t extent_stub=(ui_stub+sizeof ui+15)&~15ULL;
    if(extent_stub+POKOPIA_EXTENT_SITES*POKOPIA_EXTENT_WORDS*4>m->ro_off)runtime_fail("Pokopia scene extent veneers outside text padding");
#if TARGET_OS_IPHONE
    const unsigned extent_sites=POKOPIA_EXTENT_SITES;
#else
    const char *extent_env=getenv("TOTK_SCENE_EXTENT");
    const unsigned extent_sites=getenv("TOTK_EXPORT_IOS")||!extent_env||strcmp(extent_env,"0")?POKOPIA_EXTENT_SITES:0;
#endif
    for(unsigned k=0;k<extent_sites;k++){
        const pokopia_extent_site *s=&pokopia_extent_sites[k];
        const uint64_t at=extent_stub+k*POKOPIA_EXTENT_WORDS*4;
        uint32_t extent[POKOPIA_EXTENT_WORDS],mov;
        pokopia_extent_code(extent,(uintptr_t)m->base+at,(uintptr_t)m->base+page,(uintptr_t)m->base+s->site+4,s);
        jump=bananza_display_branch(s->site,at);memcpy(&word,m->base+s->site,4);memcpy(&mov,m->base+s->mov_site,4);
        if(mov!=s->mov)runtime_fail("Pokopia scene canvas constant differs from verified 2.0.1");
#if TARGET_OS_IPHONE
        if(word!=jump||memcmp(m->base+at,extent,sizeof extent))runtime_fail("Pokopia scene extent veneer not exported");
#else
        if(word!=s->fmov)runtime_fail("Pokopia scene canvas constant use differs from verified 2.0.1");
        for(unsigned i=0;i<sizeof extent;i++)if(m->base[at+i])runtime_fail("Pokopia scene extent text padding in use");
        memcpy(m->base+at,extent,sizeof extent);memcpy(m->base+s->site,&jump,4);
#endif
    }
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
#if !TARGET_OS_IPHONE
    /* The render graph follows the committed size: rebuilt and switched to on the job worker that hands the frames
       off, the crop ordered against it (pokopia_display.h pokopia_graph_step, pokopia_fsr_code, POKOPIA_ENGINE_EXTENT). */
    if(graph){
        const uint64_t submit_site=0x2658b58,game_site=0x2030238,fsr_site=0x22d6a4,engine_site=0x22d688;
        const uint64_t submit_stub=(extent_stub+POKOPIA_EXTENT_SITES*POKOPIA_EXTENT_WORDS*4+15)&~15ULL;
        const uint64_t game_stub=submit_stub+POKOPIA_GRAPH_TAIL_WORDS*4,fsr_stub=game_stub+POKOPIA_GRAPH_TAIL_WORDS*4;
        const uint64_t setup_site=0x1fdce78,setup_stub=(fsr_stub+POKOPIA_FSR_WORDS*4+15)&~15ULL;
        if(setup_stub+POKOPIA_GRAPH_TAIL_WORDS*4>m->ro_off)runtime_fail("Pokopia render graph veneers outside text padding");
        /* the boot build the host repeats (main+0xbfbf14 passes the parameter; main+0x882c60 looks up the description,
           makes and drives the holder, yields, switches, drops), the switch's drive and job help with the job context,
           the generation it hands off and the render thread takes with the current graph, the submit node and the
           game's own switch */
        const struct { uint64_t at; uint32_t word; } verified[]={
            {0xbfbeec,0x52912162},{0xbfbf00,0x72b75ca2},{0xbfbf14,pokopia_call(0xbfbf14,0x882c60)},
            {0x882da0,0x528bf3c1},{0x882dac,0x72ac1301},{0x882dc0,0x2a1603e2},
            {0x882db0,pokopia_call(0x882db0,0x1fdcde0)},{0x882dc4,pokopia_call(0x882dc4,0x1fdc110)},
            {0x882ddc,pokopia_call(0x882ddc,0x9fc100)},{0x882de4,pokopia_call(0x882de4,0x27464f0)},
            {0x882f68,pokopia_call(0x882f68,0x1fdd700)},{0x882fa8,pokopia_call(0x882fa8,0x69ed3c)},
            {0x1fdd788,pokopia_call(0x1fdd788,0x9fc100)},{0x1fdd7d4,pokopia_call(0x1fdd7d4,0x2044dc0)},
            {0x1fddab4,0x39076678},                       /* strb w24,[x19,#0x1d9]: the generation handed off */
            {0x1fdfe38,0xf9409268},{0x1fdfe40,0xf9401508}, /* ldr x8,[x19,#0x120] / ldr x8,[x8,#0x28]: the graph taken */
            {0x1fdfe48,0x39476677},{0x1fdfe4c,0x39076a77}, /* ldrb w23,[x19,#0x1d9] / strb w23,[x19,#0x1da] */
            {0x2658b4c,0xf9400428},{0x2658b50,0xaa1f03e2},{0x2658b54,0xf9400900},{submit_site,bananza_display_branch(submit_site,0x1fdd700)},
            {0x203022c,0xaa0003e2},{0x2030230,0xaa1403e0},{0x2030234,0xaa1503e1},{game_site,pokopia_call(game_site,0x1fdd700)},
            /* the frame: the take writes the renderer to [x29+0x18], then the set-up check and what follows it */
            {0x1fdce1c,0x910063a1},{0x1fdce38,pokopia_call(0x1fdce38,0x1fdfd60)},
            {setup_site,0xf94002c8},{0x1fdce7c,0xaa1603e0},{0x1fdce80,0xf9406908},{0x1fdce84,0xd63f0100},
            {0x1fdce88,0xf9400fb8},{0x1fdce8c,0x2a0003f9},{0x1fdcea0,pokopia_call(0x1fdcea0,0x1fee420)},
            /* the registry lookup (pokopia_registry.h): its read lock on sys+0x2f0, the root [[sys+0x2e8]], a node's
               children +0x120, count +0x1b8 and keys, an entry's reference; the locked path's cached handle and the
               type's creator call */
            {0x1fdf8c0,0x910bc013},{0x1fdf8d8,pokopia_call(0x1fdf8d8,0x1fe5460)},{0x1fdf96c,pokopia_call(0x1fdf96c,0x1fe557c)},
            {0x1fdf8e8,0xf94176a8},{0x1fdf8ec,0xf9400108},{0x1fdf908,0xf9409108},{0x1fdf910,0xb941b909},{0x1fdf924,0xb85f814d},
            {0x1fdf98c,0xf94006f7},{0x1ffaa38,0xf94006c8},{0x1fe058c,0xd63f0100},
            /* render targets record the render size (pokopia_registry.h): the descriptor's set-up and vtable, its four
               callers' render-size arguments, their render context [x2+0xf0], the handle's +0x28 */
            {0x24d2d58,0xb9400be8},{0x24d2d64,0x90007f29},{0x24d2d74,0x79002008},{0x24d2d78,0xb94013e8},{0x24d2d8c,0xf9465d29},
            {0x24d2db4,0x79002408},{0x24d2dbc,0x91004128},{0x24d2dc4,0xf9000008},
            {0xd3d644,0xaa0203f8},{0xd3d7d0,0xf9407b16},{0xd3dc40,0xb9465aca},{0xd3dc44,0xb9465ecb},{0xd3dc54,0xb90013eb},{0xd3dc78,0xb9000bea},
            {0xd3dc80,pokopia_call(0xd3dc80,0x24d2d58)},{0xd3dcb0,0xf9001675},
            {0xd3e1d0,0xf9407a9b},{0xd3e39c,0xb9465b69},{0xd3e3a8,0xb9465f6a},{0xd3e3c4,0xb90013ea},{0xd3e3c8,0xb9000be9},{0xd3e3d0,pokopia_call(0xd3e3d0,0x24d2d58)},
            {0xd3f020,0xf9407adb},{0xd3f450,0xb9465b6a},{0xd3f458,0xb9465f6b},{0xd3f464,0xb90013eb},{0xd3f488,0xb9000bea},{0xd3f490,pokopia_call(0xd3f490,0x24d2d58)},
            {0xd3f918,0xf9407a99},{0xd3fb80,0xb9465b29},{0xd3fb8c,0xb9465f2a},{0xd3fba8,0xb90013ea},{0xd3fbac,0xb9000be9},{0xd3fbb4,pokopia_call(0xd3fbb4,0x24d2d58)},
            /* the detach: the reference's lock (main+0x1ffa9a0), the game's own detach and its use when a handle is freed */
            {0xd3f0ac,0xf9400f79},{0x179e294,0xf9669ea8},{0x11300fc,0x5288ef0a},{0x1130108,0x8b0a0108},{0x112e398,0xf9405000},{0x17a5c44,0xf9402c00},{0x17a5bc8,0xa945aa69},{0x17a5bd0,0xf9002e68},{0x17a5bdc,0xf9003268},{0x1ffa9ec,0x88eafec9},{0x1ffaac8,0x88e9feca},{0x1ff9190,0xf9400420},{0x1ff91b8,0xf900067f},{0x1ff91bc,0xf9401268},
            {0x1feb9e4,pokopia_call(0x1feb9e4,0x1ff9178)},
            /* the render-target cache (pokopia_rt_cache_stale): G made into main+0x3561880 at start-up and marked stale
               through its vt[2], its vtable, the per-frame refresh while it is marked (S = [main+0x3561758], the five
               render-target objects it writes, the mark cleared) and the mark itself */
            {0xba3efc,0xd0014df6},{0xba3f00,0x912202d6},{0xba3f3c,pokopia_call(0xba3f3c,0x8cb468)},{0xba3f40,0xf90002d4},
            {0xba3f50,0xf9400908},{0xba3f54,0xd63f0100},
            {0x8cb478,0x90015de8},{0x8cb480,0xf945dd08},{0x8cb484,0x91004108},{0x8cb488,0xf8010408},
            {0xbfc764,pokopia_call(0xbfc764,0x8cb120)},{0x8cb120,0x39414008},{0x8cb124,0x340018c8},
            {0x8cb2c4,0xd00164a8},{0x8cb2c8,0x911d6108},
            {0x8cb328,0xf9202ed5},{0x8cb360,0xf92036d5},{0x8cb398,0xf9203ed5},{0x8cb3d0,0xf92046d5},{0x8cb414,0xf92052d5},{0x8cb41c,0x3901427f},
            {0x8cb4dc,0x52800028},{0x8cb4e0,0x39018008},{0x8cb4e4,0x52800020},{0x8cb4e8,0xd65f03c0},
        };
        for(unsigned k=0;k<sizeof verified/sizeof verified[0];k++){
            uint32_t got;memcpy(&got,m->base+verified[k].at,4);
            if(got!=verified[k].word){fprintf(stderr,"[totk] Pokopia render graph: main+%#llx is %#x, not %#x\n",(unsigned long long)verified[k].at,got,verified[k].word);runtime_fail("Pokopia render graph build differs from verified 2.0.1");}
        }
        uint32_t fsr_word,engine_word;memcpy(&fsr_word,m->base+fsr_site,4);memcpy(&engine_word,m->base+engine_site,4);
        if(fsr_word!=0x29491664||engine_word!=0x29490a61)runtime_fail("Pokopia native resize extents differ from verified 2.0.1");
        for(uint64_t k=submit_stub;k<setup_stub+POKOPIA_GRAPH_TAIL_WORDS*4;k++)if(m->base[k])runtime_fail("Pokopia render graph text padding in use");
        pokopia_graph_lookup=(void *)(m->base+0x1fdcde0);pokopia_graph_create=(void *)(m->base+0x1fdc110);
        pokopia_graph_drive=(void *)(m->base+0x9fc100);pokopia_graph_help=(void *)(m->base+0x2044dc0);
        pokopia_graph_yield=(void *)(m->base+0x27464f0);pokopia_graph_switch=(void *)(m->base+0x1fdd700);
        pokopia_graph_drop=(void *)(m->base+0x69ed3c);pokopia_graph_ctrl_slot=(uintptr_t)m->base+0x3484348;
        pokopia_registry_lock=(void *)(m->base+0x1fe5460);pokopia_registry_unlock=(void *)(m->base+0x1fe557c);
        pokopia_graph_unref=(void *)(m->base+0x1ff9178);pokopia_texture_vt_slot=(uintptr_t)m->base+0x34b6cb8;
        pokopia_rt_cache_slot=(uintptr_t)m->base+0x3561880;pokopia_renderer_slot=(uintptr_t)m->base+0x3561758;
        pokopia_rt_cache_vt=(uintptr_t)m->base+0x3280fd0;pokopia_rt_cache_mark=(uintptr_t)m->base+0x8cb4dc;
        {const char *e=getenv("TOTK_LIVE_GRAPH_STALE");pokopia_rt_cache_on=!e||strcmp(e,"0");}
        {const char *e=getenv("TOTK_LIVE_GRAPH_REGISTRY");pokopia_registry_on=e&&strcmp(e,"0");}
        {const char *e=getenv("TOTK_LIVE_GRAPH_DETACH");pokopia_detach_on=!e||strcmp(e,"0");}
        {const char *e=getenv("TOTK_LIVE_GRAPH_HOLD");pokopia_graph_hold_on=!e||strcmp(e,"0");}
        fprintf(stderr,"[totk] Pokopia render graph: %s\n",pokopia_detach_on?"a rebuild makes the render targets made for another render size anew (TOTK_LIVE_GRAPH_DETACH=0: it takes them as they are)":
                "TOTK_LIVE_GRAPH_DETACH=0: a rebuild takes the registry's render targets as they are");
        if(pokopia_registry_on)fprintf(stderr,"[totk] Pokopia render graph: TOTK_LIVE_GRAPH_REGISTRY=1, the registry's cached handles are logged around each rebuild\n");
        const uint64_t submit_host=(uint64_t)(uintptr_t)runtime_hle_wrap_named((void *)pokopia_graph_submit,"Pokopia render graph at the committed size");
        const uint64_t game_host=(uint64_t)(uintptr_t)runtime_hle_wrap_named((void *)pokopia_graph_game_switch,"Pokopia render graph: the game's own switch");
        uint32_t submit[POKOPIA_GRAPH_TAIL_WORDS],game[POKOPIA_GRAPH_TAIL_WORDS],fsr[POKOPIA_FSR_WORDS];
        pokopia_graph_tail_code(submit,submit_host);pokopia_graph_tail_code(game,game_host);
        pokopia_fsr_code(fsr,(uintptr_t)m->base+fsr_stub,(uintptr_t)m->base+page,(uintptr_t)m->base+fsr_site+4);
        memcpy(m->base+submit_stub,submit,sizeof submit);memcpy(m->base+game_stub,game,sizeof game);memcpy(m->base+fsr_stub,fsr,sizeof fsr);
        const uint32_t engine=POKOPIA_ENGINE_EXTENT,fsr_jump=bananza_display_branch(fsr_site,fsr_stub);
        const uint32_t submit_jump=bananza_display_branch(submit_site,submit_stub),game_call=pokopia_call(game_site,game_stub);
        memcpy(m->base+engine_site,&engine,4);memcpy(m->base+fsr_site,&fsr_jump,4);
        memcpy(m->base+submit_site,&submit_jump,4);memcpy(m->base+game_site,&game_call,4);
        /* the first frame that renders a rebuilt graph is logged (pokopia_graph_setup_code); its set-up stays the game's */
        const uint64_t setup_host=(uint64_t)(uintptr_t)runtime_hle_wrap_named((void *)pokopia_graph_setup_due,"Pokopia render graph: its first frame");
        uint32_t setup_tail[POKOPIA_GRAPH_TAIL_WORDS],setup[POKOPIA_GRAPH_SETUP_WORDS];
        pokopia_graph_tail_code(setup_tail,setup_host);
        pokopia_graph_setup_code(setup,(uintptr_t)m->base+setup_site,(uintptr_t)m->base+setup_stub);
        memcpy(m->base+setup_stub,setup_tail,sizeof setup_tail);memcpy(m->base+setup_site,setup,sizeof setup);
        fprintf(stderr,"[totk] Pokopia render graph: the first frame that renders a rebuilt graph is logged; its set-up is the game's own\n");
        output_graph=1;
    }
#endif
    /* The memory heap the graphics manager's heaps come from grows by what they grow (ns2_resolution.h). */
    const uint64_t heap_sites[3]={0x112fae4,0x112faf0,0x112faf8},grow=pokopia_heap_growth();
    uint32_t heap_was[3],heap_now[3];
    if(!pokopia_memory_heap_code(heap_was,POKOPIA_MEMORY_HEAP)||!pokopia_memory_heap_code(heap_now,POKOPIA_MEMORY_HEAP+grow))
        runtime_fail("Pokopia memory heap size cannot be encoded");
#if TARGET_OS_IPHONE
    for(unsigned k=0;k<3;k++)if(memcmp(m->base+heap_sites[k],&heap_was[k],4))runtime_fail("Pokopia memory heap was patched in the iOS export");
#else
    for(unsigned k=0;k<3;k++)if(memcmp(m->base+heap_sites[k],&heap_was[k],4))runtime_fail("Pokopia memory heap differs from verified 2.0.1");
    if(!getenv("TOTK_EXPORT_IOS")&&grow){
        for(unsigned k=0;k<3;k++)memcpy(m->base+heap_sites[k],&heap_now[k],4);
        fprintf(stderr,"[totk] Pokopia memory heap: %.2f -> %.2f MiB (main+0x112fae4), for the graphics heaps at capacity %ux%u\n",
                POKOPIA_MEMORY_HEAP/1048576.0,(POKOPIA_MEMORY_HEAP+grow)/1048576.0,mw,mh);
    }
#endif
    memcpy(&word,m->base+0x17953f4,4);if(word!=0x943ec29b)runtime_fail("Pokopia window creation copy differs from verified 2.0.1");
    fprintf(stderr,"[totk] Pokopia native live display: start %ux%u, capacity %ux%u; native resize, scene and UI cameras, scene extent at %u sites%s%s\n",output_start_w,output_start_h,mw,mh,extent_sites,extent_sites?"":" (TOTK_SCENE_EXTENT=0: as shipped)",graph?"; the render graph follows the committed size (TOTK_LIVE_GRAPH=1)":"");
}
#endif

void runtime_game_patches(Module *m) {
    if (strcmp(m->name, "main")) runtime_fail("game patches expect the main module");
#ifndef GAME_BOTW2
    if (getenv("TOTK_PCHTXT") || getenv("TOTK_ASPECT"))
        fprintf(stderr, "[totk] %s: TOTK_PCHTXT and TOTK_ASPECT are not supported; ignored\n", GAME_NAME);
#endif
#ifdef GAME_DKB
    patch_output_parameters(m);
#elif defined(GAME_POKOPIA)
    patch_pokopia_display(m);
#elif defined(GAME_TOTK2)
    tk2_patches(m);
#elif defined(GAME_BOTW2)
    patch_pchtxt(m);   /* first: bw2_patches() checks the original words it replaces */
    bw2_patches(m);
#elif defined(GAME_SPLR)
    patch_splr_display(m);
#if !TARGET_OS_IPHONE
    patch_splr_hybrid_aim(m);
    patch_splr_clock(m);
#endif
#endif
    const char *a = getenv("TOTK_EXCL_ACQUIRE");
    if (TARGET_OS_IPHONE || getenv("TOTK_EXPORT_IOS") || !a || strcmp(a, "0")) {
        const int write = !TARGET_OS_IPHONE;
        unsigned t = excl_acquire(m->base, m->text_end, write), p = excl_acquire(m->base + m->patch_off, m->file_size - m->patch_off, write);
        if (!write && (t || p)) runtime_fail("embedded NS2 code was not patched at build time (export-ios)");
        fprintf(stderr, "[totk] exclusive loads with acquire: %u in the code, %u in the rewriter's patch area (TOTK_EXCL_ACQUIRE=0: as shipped)\n", t, p);
    } else fprintf(stderr, "[totk] exclusive loads as shipped (TOTK_EXCL_ACQUIRE=0)\n");
}

/* The game paces itself (its own present interval and frame-rate controller): no host frame limit.
   Breath of the Wild NS2 (GAME_BOTW2) defines runtime_game_fps_limit() in bw2_patches.h (30 fps hold for movies). */
#ifndef GAME_BOTW2
int runtime_game_fps_limit(void) { return 0; }
#endif
