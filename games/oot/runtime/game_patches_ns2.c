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
#include "bananza_display.h"
#include "pokopia_display.h"
#include "mod_edits_guard.h"

#ifdef GAME_OOT
#include "oot_stub_area.h"   /* where this runtime's own code goes (not the text padding: code mods use it) */
#include "oot_timestep.h"
#endif
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
#include "oot_gohma.h"      /* Gohma's fight held at 60 fps (#2434) */
#else
int oot_gohma_hold_fps(void) { return 0; }   /* oot_gohma.h is Mac only (ns2_codec.c asks it each frame) */
#endif
#ifndef GAME_OOT
/* Other NS2 titles retain their native time-step policy. */
void runtime_frame_step_pin(double ms) { (void)ms; }
#endif
void runtime_frame_step_update(uint64_t now_ns) { (void)now_ns; }

#if defined(GAME_DKB) || defined(GAME_POKOPIA)
static pthread_once_t output_once=PTHREAD_ONCE_INIT;
static unsigned output_w,output_h;
static unsigned output_start_w,output_start_h;
static int output_has_size;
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
int runtime_output_res(unsigned *w, unsigned *h) {
#if defined(GAME_DKB) || defined(GAME_POKOPIA)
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
#if defined(GAME_DKB) || defined(GAME_POKOPIA)
    pthread_once(&output_once,output_initialize);
    uint64_t *p=atomic_load(&output_page);
    return p?atomic_load((_Atomic uint64_t *)(p+1)):((uint64_t)output_start_h<<32|output_start_w);
#else
    return 1920ull|(1080ull<<32);
#endif
}
#if defined(GAME_DKB) || defined(GAME_POKOPIA)
int runtime_output_size_set(unsigned w,unsigned h) {
    unsigned mw,mh;uint64_t *p=atomic_load(&output_page);
    if(!p||!w||!h||!runtime_output_res(&mw,&mh)||w>mw||h>mh)return 0;
    atomic_store((_Atomic uint64_t *)(p+1),(uint64_t)h<<32|w);
#if !TARGET_OS_IPHONE
    void runtime_front_resize_output(unsigned,unsigned);runtime_front_resize_output(w,h);
#endif
    fprintf(stderr,"[totk] " GAME_NAME " live resolution requested: %ux%u (capacity %ux%u)\n",w,h,mw,mh);
    return 1;
}
#endif
int runtime_output_res_toggle(void) { return 0; }
int runtime_output_mode_cycle(void) { return 0; }
int runtime_aspect_toggle(void) { return 0; }
#ifdef GAME_OOT
enum { OOT_SCALE_CELL = 48, OOT_SCALE_APPLY_CELL = 52, OOT_ASPECT_CELL = 56, OOT_OUTPUT_CELL = 64 };
static _Atomic uint32_t *oot_aspect_cell;   /* the 3D view's aspect ratio for the projection (float bits, 0 = the game's own) */
static _Atomic uintptr_t oot_scale_cell_addr, oot_scale_apply_cell_addr;
static inline _Atomic uint32_t *oot_scale_cell_load(void) {
    return (_Atomic uint32_t *)(void *)atomic_load_explicit(&oot_scale_cell_addr, memory_order_acquire);
}
static inline _Atomic uint32_t *oot_scale_apply_cell_load(void) {
    return (_Atomic uint32_t *)(void *)atomic_load_explicit(&oot_scale_apply_cell_addr, memory_order_acquire);
}
static _Atomic uint64_t *oot_output_cell;
static float oot_scale_listed;
#if TARGET_OS_IPHONE
static pthread_mutex_t g_oot_ios_aspect_mu = PTHREAD_MUTEX_INITIALIZER;
static uint32_t g_oot_ios_view_aspect;   /* latest drawable w/h float bits (saved before patch bind too) */
static int g_oot_ios_aspect_fill;        /* 1 when OOT_ASPECT is fill/auto/screen and oot_aspect_cell is bound */
static _Atomic int g_oot_ios_patches_bound;
#endif
static int oot_aspect_write_unlocked(float r) {
    if (!oot_aspect_cell || !isfinite(r) || r < 0.5f || r > 8) return 0;   /* 0.5..8 as Tears of the Kingdom (user 2026-12-08 "放宽", was 1..4) */
    float v = fabsf(r - 16.0f / 9) < 0.002f ? 0 : r;
    uint32_t b; memcpy(&b, &v, 4); atomic_store(oot_aspect_cell, b);
    fprintf(stderr, "[oot] aspect ratio %g\n", v ? v : 16.0 / 9);
    return 1;
}
float runtime_aspect_now(void) { if (!oot_aspect_cell) return 0; uint32_t b = atomic_load(oot_aspect_cell); float f; memcpy(&f, &b, 4); return f; }
float runtime_oot_scale_now(void) {
    _Atomic uint32_t *cell = oot_scale_cell_load();
    if (!cell) return 0;
    uint32_t bits = atomic_load_explicit(cell, memory_order_acquire);
    float s;
    memcpy(&s, &bits, sizeof s);
    return s;
}
int runtime_oot_scale_live_ready(void) {
    return atomic_load_explicit(&oot_scale_cell_addr, memory_order_acquire) != 0 &&
           atomic_load_explicit(&oot_scale_apply_cell_addr, memory_order_acquire) != 0;
}
/* Any render scale, applied at once (also "flag oot_scale <scale * 10000>", to measure which scale gives which size). */
static void oot_scale_write(_Atomic uint32_t *cell, float s) {
    uint32_t bits; memcpy(&bits, &s, sizeof bits); atomic_store_explicit(cell, bits, memory_order_release);
    _Atomic uint32_t *apply = oot_scale_apply_cell_load();
    if (apply) atomic_store_explicit(apply, 1, memory_order_release);   /* the game's frame code applies it (patch_oot_scale_live) */
    fprintf(stderr, "[oot] render scale %g\n", s);
}
void runtime_oot_scale_set(float s) {   /* before the patch: the scale it starts with */
    if (!(s > 0 && s <= 1)) return;
#if TARGET_OS_IPHONE
    if (atomic_load_explicit(&g_oot_ios_patches_bound, memory_order_acquire) && !oot_scale_apply_cell_load())
        runtime_fail("OOT live render scale veneer not bound (rebuild export-ios)");
#endif
    oot_scale_listed = s;
    _Atomic uint32_t *cell = oot_scale_cell_load();
    if (cell) oot_scale_write(cell, s);
}
#else
float runtime_aspect_now(void) { return 0; }
#endif
int runtime_aspect_step(void) { return -1; }   /* the settings panel selects the ratio */
void runtime_aspect_view(double w, double h) {
#if defined(GAME_OOT) && TARGET_OS_IPHONE
    if (!(w > 0 && h > 0)) return;
    float r = (float)(w / h);
    if (!isfinite(r) || r < 0.5f || r > 8.0f) return;
    uint32_t bits; memcpy(&bits, &r, sizeof bits);
    pthread_mutex_lock(&g_oot_ios_aspect_mu);
    g_oot_ios_view_aspect = bits;
    if (g_oot_ios_aspect_fill && oot_aspect_cell) oot_aspect_write_unlocked(r);
    pthread_mutex_unlock(&g_oot_ios_aspect_mu);
#else
    (void)w; (void)h;
#endif
}
int runtime_output_modes(void) { return 0; }
int runtime_output_mode(void) { return OUTPUT_MODE_OFF; }
int runtime_output_mode_set(int mode) { (void)mode; return 0; }
int runtime_output_native(int mode, unsigned *w, unsigned *h) { (void)mode; (void)w; (void)h; return 0; }
int runtime_aspect_set_ratio(float r) {
#if defined(GAME_DKB) || defined(GAME_POKOPIA)
    if(!isfinite(r)||r<0.5f||r>8)return 0;
    uint64_t s=runtime_output_size_current();unsigned w,h=(unsigned)(s>>32),mw,mh;
    if(!runtime_output_res(&mw,&mh))return 0;
    if(!ns2_aspect_size(r,h,mw,mh,&w,&h))return 0;
    return runtime_output_size_set(w,h);
#elif defined(GAME_OOT)
#if TARGET_OS_IPHONE
    pthread_mutex_lock(&g_oot_ios_aspect_mu);
    int ok = oot_aspect_write_unlocked(r);
    pthread_mutex_unlock(&g_oot_ios_aspect_mu);
    return ok;
#else
    return oot_aspect_write_unlocked(r);
#endif
#else
    (void)r;return 0;
#endif
}
/* TOTK's VR and camera-distance hooks (zeldaVR, the settings panel) are left to their weak defaults (zeldaVR/gfx/vr_defaults.c),
   except Ocarina of Time on the Mac, whose head look and field of view are oot_vr.h's (TOTK_VR_CONTROL only). */
float runtime_aspect_ratio(void) {
#if defined(GAME_DKB) || defined(GAME_POKOPIA)
    unsigned w,h;if(!atomic_load(&output_page)||!runtime_output_res(&w,&h))return 0;
    uint64_t s=runtime_output_size_current();return (unsigned)(s>>32)?(float)(unsigned)s/(unsigned)(s>>32):0;
#elif defined(GAME_OOT)
    if(!oot_aspect_cell)return 0;float r=runtime_aspect_now();return r>0?r:16.0f/9;
#else
    return 0;
#endif
}
float runtime_aspect_start(void) {
#if defined(GAME_DKB) || defined(GAME_POKOPIA)
    return output_start_h?(float)output_start_w/output_start_h:0;
#elif defined(GAME_OOT)
    const char *e=getenv("OOT_ASPECT");return e&&*e?strtof(e,NULL):0;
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

#if defined(GAME_OOT) && !TARGET_OS_IPHONE
/* OOT (2026-11-08, the user's choice): the 3D renders at a fixed size, docked 1536x864 (0.75 of the 2048x1152 canvas, the
   game's own top size) and handheld 1280x720 (2/3 of 1920x1080), through the game's own "dynamic resolution disabled" path.
   Why it is needed: with correct GPU timestamps (guest queue ordering, 159a2fee) the game's controller measures our real GPU
   time and settles at 683x384 docked; the former 1536x864 came from a measurement of 0.2 ms.
   main+0x805bd0 tbz w8, #0, 0x80640c becomes a branch to that path, which returns scale 1.0 (main+0x806420 mov w9, #1.0, then
   a branch back). 2/3 needs two instructions, so main+0x806420 branches to a veneer after the time-step veneers.
   OOT_FIXED_RES=0: the game's dynamic resolution. OOT_FIXED_RES=<scale>, 0 < scale <= 1, overrides the scale. */
/* Settings panel "Resolution" (height; 0 = the default fixed size), in force at once: patch_oot_scale_live. Scales measured:
   handheld is linear; docked moves in steps, so 720/900/1080 are the nearest sizes reached (1275x717, 1586x892, 1906x1072). */
static float oot_scale_base; static int oot_internal_h;
static float oot_internal_scale(int h) {
    int hh = runtime_handheld_mode();
    switch (h) {
        case 720: return hh ? 2.0f / 3.0f : 0.6125f;
        case 900: return hh ? 5.0f / 6.0f : 0.7695f;
        case 1080: return hh ? 1.0f : 0.9267f;
        case 1152: return 1.0f;
    }
    return oot_scale_base;
}
int runtime_oot_internal_res(void) { return oot_internal_h; }
void runtime_oot_internal_res_set(int h) {
    oot_internal_h = h; oot_scale_listed = 0;
    _Atomic uint32_t *cell = oot_scale_cell_load();
    if (!cell) return;
    fprintf(stderr, "[oot] internal resolution setting %d\n", h);
    oot_scale_write(cell, oot_internal_scale(h));
}
/* Changing the resolution while the game runs (2026-11-09). With its dynamic resolution off the game takes the scale only when
   the controller reports a change: main+0x31d3ee0 calls the controller (0x805aa0) and, on the report, writes the scale to the
   render view's field +0xe5c, which is read every frame (found with mscan watch; writing it moved the main pass from 1536x864
   to 1275x717 and 1906x1072 at once, claude/oot-depth-unify g15). So the instruction after that call branches here: when the
   settings panel asks (the apply cell), the veneer stores the cell's scale there the way the game does, scale * +0xe58 / +0xe50. */
/* The output canvas (2026-11-09). When the game lays out its display (an operation mode change: docking) it computes the canvas
   size and stores it at main+0x6505fc, then 0x1087f40 keeps it; the window crop and the render targets read that. The veneer
   puts the size of the data-page cell there instead, while the cell is not zero. */
void runtime_oot_output_size_set(unsigned w, unsigned h) {
    if (!oot_output_cell) return;
    atomic_store(oot_output_cell, (uint64_t)h << 32 | w);
    fprintf(stderr, "[oot] output canvas requested: %ux%u\n", w, h);
}
/* The resolution list of the settings panel: the canvas, and MetalFX to the window for the "+ MetalFX" entries (index 0: the
   game's own canvas). A change takes effect when the game lays out its display again, which it does when the operation mode
   changes: the mode is reported as the other one for a moment and then back (the notification alone is not enough, g28). */
static uint64_t oot_output_pending; static _Atomic int oot_flip_busy, oot_flip_again;
extern void runtime_operation_mode_report(int docked); extern int runtime_operation_mode_docked(void);
static void *oot_canvas_flip(void *arg) {
    (void)arg; int docked = runtime_operation_mode_docked();   /* the mode in force (the start's, or the settings panel's quality profile): the flip ends on it */
    do { atomic_store(&oot_flip_again, 0); runtime_operation_mode_report(!docked); usleep(400000); runtime_operation_mode_report(docked); usleep(100000); } while (atomic_exchange(&oot_flip_again, 0));
    atomic_store(&oot_flip_busy, 0); return NULL;
}
/* The resolution row (user 2026-11-09): the canvas is the picture, the 3D sits inside it at the listed scale, and the one
   upscale between them is the game's network or MetalFX, as the "Upscaler" row says. Docked scales move in steps; these were
   measured (claude/oot-depth-unify g34, g36): 0.6667 gives 854x480 in 1280x720 and 1280x720 in 1920x1080, 0.75 gives 1920x1080
   in 2560x1440. 6 is 2560x1440 in a 3840x2160 canvas and 7 the 3D at 3840x2160 as well, listed since 2026-11-18: the
   window textures are that large (patch_oot_window_textures) and the render target pool has the room
   (patch_oot_render_target_pool; before, 7 crashed in the game's render target allocator, issues_lessons 2026-11-09).
   0 is 854x480 in 1280x720 and 8 the same (saved by an earlier list); with no choice saved the settings panel starts 2,
   1280x720 in 1920x1080 (user 2026-11-09: the Mac default, with MetalFX). 9 keeps the canvas the
   game computes (docked 2048x1152) with patch_oot_fixed_res's scale (1536x864): not the game's own picture, which is dynamic
   resolution; not listed (user 2026-11-09), "flag oot_canvas 9" only. */
static _Atomic uint64_t oot_vr_canvas;   /* the VR page's size while the game renders the headset's view: it owns the canvas */
static void oot_canvas_relayout(void) {
    if (!oot_output_cell) return;
    if (atomic_exchange(&oot_flip_busy, 1)) { atomic_store(&oot_flip_again, 1); return; }
    pthread_t t; if (pthread_create(&t, NULL, oot_canvas_flip, NULL)) atomic_store(&oot_flip_busy, 0); else pthread_detach(t);
}
/* The render scale that gives render_h lines in a canvas of canvas_h. The game rounds up a little (measured 2026-12-27 in
   3024x1700: 720 lines come out as 724, 1080 as 1082, 1440 as 1447). */
static float oot_upscale_scale(unsigned render_h, unsigned canvas_h) {
    return render_h >= canvas_h ? 1 : (float)render_h / (float)canvas_h;
}
void runtime_oot_canvas_set(int index, int live) {
    static const struct { unsigned w, h; float scale; } list[] = {{1280,720,0.6667f},{1280,720,1},{1920,1080,0.6667f},{1920,1080,1},{2560,1440,0.75f},{2560,1440,1},{3840,2160,0.6667f},{3840,2160,1},{1280,720,0.6667f},{0,0,0}};
    if (index < 0 || index >= (int)(sizeof list / sizeof *list)) return;
    if (atomic_load(&oot_vr_canvas)) { fprintf(stderr, "[oot] resolution %d kept for flat play: VR's size holds the canvas\n", index); return; }
    extern void dm_gfx_set_flag(const char *name, int value);
    uint64_t size = (uint64_t)list[index].h << 32 | list[index].w;
    if (oot_output_cell) atomic_store(oot_output_cell, size); else oot_output_pending = size;
    if (list[index].scale > 0) runtime_oot_scale_set(list[index].scale); else runtime_oot_internal_res_set(0);   /* 9: patch_oot_fixed_res's scale */
    dm_gfx_set_flag("mfx_upscale", 0); dm_gfx_set_flag("mfx_output", 0);   /* no second upscale after the canvas */
    fprintf(stderr, "[oot] resolution %d: canvas %ux%u, 3D scale %g\n", index, list[index].w, list[index].h, (double)list[index].scale);
    if (live) oot_canvas_relayout();
}
/* VR: the canvas is the size picked in the VR page, the headset's shape (about 1.1:1, as TotK's eye pictures; user 2026-11-23:
   "不能换分辨率 bug", "16:9依然不对"). The row only restarted the stream, and the view stayed squeezed across a 16:9 canvas.
   Run res01: the game lays out 1344x1408 and 1680x1760 canvases and renders its main passes at those sizes. */
void runtime_oot_vr_canvas(unsigned w, unsigned h) {
    extern void dm_gfx_set_flag(const char *name, int value);
    if (w < 640 || h < 640 || w > 3840 || h > 2208 || ((w | h) & 1)) { fprintf(stderr, "[oot] VR canvas %ux%u refused\n", w, h); return; }
    const uint64_t size = (uint64_t)h << 32 | w;
    if (atomic_exchange(&oot_vr_canvas, size) == size) return;
    if (oot_output_cell) atomic_store(oot_output_cell, size); else oot_output_pending = size;
    runtime_oot_scale_set(1);
    dm_gfx_set_flag("mfx_upscale", 0); dm_gfx_set_flag("mfx_output", 0);   /* no second upscale after the canvas */
    fprintf(stderr, "[oot] VR canvas %ux%u, 3D scale 1\n", w, h);
    oot_canvas_relayout();
}
/* 自适应窗口分辨率 (the settings panel, user 2026-12-08: "自适应在哪？", as in Tears of the Kingdom): the canvas at w x h (16:9,
   picked by the panel to cover the window), the 3D at that size, no MetalFX after it; not saved as the resolution row's
   pick. Each new size lays the display out again (oot_canvas_relayout, the operation-mode flip). Not while VR holds the
   canvas; at most the window textures' 3840x2160 (patch_oot_window_textures). */
int runtime_oot_window_canvas_max(unsigned *w, unsigned *h) { if (atomic_load(&oot_vr_canvas)) return 0; *w = 3840; *h = 2160; return 1; }
int runtime_oot_window_canvas(unsigned w, unsigned h) {
    extern void dm_gfx_set_flag(const char *name, int value);
    if (atomic_load(&oot_vr_canvas) || w < 640 || h < 360 || w > 3840 || h > 2160 || ((w | h) & 1)) return 0;
    const uint64_t size = (uint64_t)h << 32 | w;
    runtime_oot_scale_set(1);
    dm_gfx_set_flag("mfx_upscale", 0); dm_gfx_set_flag("mfx_output", 0);   /* no second upscale after the canvas */
    if (oot_output_cell) { if (atomic_load(oot_output_cell) == size) return 1; atomic_store(oot_output_cell, size); } else oot_output_pending = size;
    fprintf(stderr, "[oot] the window's canvas %ux%u, 3D scale 1\n", w, h);
    oot_canvas_relayout();
    return 1;
}
/* The settings panel's Resolution and Upscale to (2026-12-27): the 3D at render_h lines in a canvas of w x h, any even size
   (oot_upscale.h oot_up_canvas), where the numbered list above has fixed pairs. The one upscale between them is MetalFX's
   (oot_net_bypass.inc), and the UI is drawn on the canvas after it: with the canvas at the picture's own size on the screen
   nothing is stretched any more. Only a new canvas lays the display out again; a new scale alone is taken at once. */
int runtime_oot_upscale_set(unsigned render_h, unsigned w, unsigned h, int live) {
    extern void dm_gfx_set_flag(const char *name, int value);
    if (atomic_load(&oot_vr_canvas)) { fprintf(stderr, "[oot] resolution %u lines in %ux%u kept for flat play: VR's size holds the canvas\n", render_h, w, h); return 0; }
    if (w < 640 || h < 360 || w > 3840 || h > 2160 || ((w | h) & 1) || render_h < 360 || render_h > h) return 0;
    const uint64_t size = (uint64_t)h << 32 | w;
    const float scale = oot_upscale_scale(render_h, h);
    runtime_oot_scale_set(scale);
    dm_gfx_set_flag("mfx_upscale", 0); dm_gfx_set_flag("mfx_output", 0);   /* no second upscale after the canvas */
    fprintf(stderr, "[oot] resolution: 3D at %u lines (scale %g), canvas %ux%u\n", render_h, (double)scale, w, h);
    if (!oot_output_cell) { oot_output_pending = size; return 1; }
    if (atomic_exchange(oot_output_cell, size) != size && live) oot_canvas_relayout();
    return 1;
}
static void patch_oot_output_size(Module *m, uint64_t page) {
    const uint64_t site = 0x6505fc; uint32_t have; memcpy(&have, m->base + site, 4);
    if (have != 0x290227e8) runtime_fail("OOT output size site differs from verified update 131072");
    uint64_t stub = oot_pad_begin(m) + 248 + 8 + 16 + 24 + 48, rx_end = oot_pad_end(m);
    int64_t pages = ((int64_t)page - (int64_t)(stub & ~4095ULL)) / 4096;
    uint32_t cell = (OOT_OUTPUT_CELL + (uint32_t)(page & 4095)) / 8;
    uint32_t code[7] = {
        0x90000010 | (((uint32_t)pages & 3) << 29) | ((((uint32_t)pages >> 2) & 0x7ffff) << 5),    /* adrp x16, page */
        0xf9400211 | cell << 10,    /* ldr x17, [x16, #cell] */
        0xb4000071,                 /* cbz x17, the original instruction */
        0x2a1103e8,                 /* mov w8, w17 */
        0xd360fe29,                 /* lsr x9, x17, #32 */
        have,
        oot_step_branch(stub + 24, site + 4) };
    if (stub + sizeof code > rx_end || page + OOT_OUTPUT_CELL + 8 > m->size) runtime_fail("OOT output size: no room left");
    for (uint64_t k = stub; k < stub + sizeof code; k++) if (m->base[k]) runtime_fail("OOT output size: text padding already in use");
    for (uint64_t k = page + OOT_OUTPUT_CELL; k < page + OOT_OUTPUT_CELL + 8; k++) if (m->base[k]) runtime_fail("OOT output size: data page already in use");
    oot_output_cell = (_Atomic uint64_t *)(void *)(m->base + page + OOT_OUTPUT_CELL);
    if (oot_output_pending) atomic_store(oot_output_cell, oot_output_pending);
    memcpy(m->base + stub, code, sizeof code);
    uint32_t b = oot_step_branch(site, stub); memcpy(m->base + site, &b, 4);
}
static void patch_oot_scale_live(Module *m, uint64_t page) {
    const uint64_t site = 0x31d3ee4; uint32_t have; memcpy(&have, m->base + site, 4);
    if (have != 0xd3609c08) runtime_fail("OOT resolution apply site differs from verified update 131072");   /* ubfx x8, x0, #32, #8 */
    uint64_t stub = oot_pad_begin(m) + 248 + 8 + 16 + 24, rx_end = oot_pad_end(m);
    int64_t pages = ((int64_t)page - (int64_t)(stub & ~4095ULL)) / 4096;
    uint32_t off = (uint32_t)(page & 4095), scale = (OOT_SCALE_CELL + off) / 4, apply = (OOT_SCALE_APPLY_CELL + off) / 4;
    uint32_t code[12] = {
        0x90000010 | (((uint32_t)pages & 3) << 29) | ((((uint32_t)pages >> 2) & 0x7ffff) << 5),    /* adrp x16, page */
        0xb9400211 | apply << 10,   /* ldr w17, [x16, #apply] */
        0x34000111,                 /* cbz w17, the original instruction */
        0xb900021f | apply << 10,   /* str wzr, [x16, #apply] */
        0xbd400200 | scale << 10,   /* ldr s0, [x16, #scale] */
        0xbd4e5a81,                 /* ldr s1, [x20, #0xe58] */
        0x1e210800,                 /* fmul s0, s0, s1 */
        0xbd4e5281,                 /* ldr s1, [x20, #0xe50] */
        0x1e211800,                 /* fdiv s0, s0, s1 */
        0xbd0e5e80,                 /* str s0, [x20, #0xe5c] */
        have,
        oot_step_branch(stub + 44, site + 4) };
    if (stub + sizeof code > rx_end || page + OOT_SCALE_APPLY_CELL + 4 > m->size) runtime_fail("OOT live resolution: no room left");
    for (uint64_t k = stub; k < stub + sizeof code; k++) if (m->base[k]) runtime_fail("OOT live resolution: text padding already in use");
    for (uint64_t k = page + OOT_SCALE_APPLY_CELL; k < page + OOT_SCALE_APPLY_CELL + 4; k++) if (m->base[k]) runtime_fail("OOT live resolution: data page already in use");
    atomic_store_explicit(&oot_scale_apply_cell_addr, (uintptr_t)(void *)(m->base + page + OOT_SCALE_APPLY_CELL), memory_order_release);
    memcpy(m->base + stub, code, sizeof code);
    uint32_t b = oot_step_branch(site, stub); memcpy(m->base + site, &b, 4);
}
static void patch_oot_fixed_res(Module *m) {
    if (getenv("TOTK_EXPORT_IOS")) return;
    const char *e = getenv("OOT_FIXED_RES");
    if (e && !strcmp(e, "0")) { fprintf(stderr, "[oot] dynamic resolution left to the game (OOT_FIXED_RES=0)\n"); return; }
    float s = runtime_handheld_mode() ? 2.0f / 3.0f : 0.75f;
    if (e && *e) { char *end = NULL; s = strtof(e, &end); if (!end || *end || !(s > 0 && s <= 1)) runtime_fail("OOT_FIXED_RES must be 0 or a scale in (0, 1]"); }
    uint32_t bits; memcpy(&bits, &s, sizeof bits);
    const uint64_t site = 0x805bd0, disabled = 0x80640c, scale_site = 0x806420;
    uint32_t have, have_mov; memcpy(&have, m->base + site, 4); memcpy(&have_mov, m->base + scale_site, 4);
    if (have != 0x360041e8 || have_mov != 0x52a7f009) runtime_fail("OOT resolution sites differ from verified update 131072");
    /* After the 248 bytes of time-step veneers (oot_timestep.h), which stay reserved even with OOT_REALTIME=0. */
    uint64_t stub = oot_pad_begin(m) + 248 + 8, rx_end = oot_pad_end(m);
    /* The scale is read from the data page (+48, after the time-step fields) so the settings panel can change it live. */
    uint64_t page = (m->file_size + 0x3fff) & ~0x3fffULL;
    int64_t pages = ((int64_t)page - (int64_t)(stub & ~4095ULL)) / 4096;
    uint32_t veneer[3] = { 0x90000009 | (((uint32_t)pages & 3) << 29) | ((((uint32_t)pages >> 2) & 0x7ffff) << 5), 0xb9400129 | (((OOT_SCALE_CELL + (uint32_t)(page & 4095)) / 4) << 10), oot_step_branch(stub + 8, scale_site + 4) };
    if (stub + sizeof veneer > rx_end || page + OOT_SCALE_CELL + 4 > m->size) runtime_fail("OOT fixed resolution: no room left");
    for (uint64_t k = stub; k < stub + sizeof veneer; k++) if (m->base[k]) runtime_fail("OOT fixed resolution: text padding already in use");
    for (uint64_t k = page + OOT_SCALE_CELL; k < page + OOT_SCALE_CELL + 4; k++) if (m->base[k]) runtime_fail("OOT fixed resolution: data page already in use");
    oot_scale_base = s;
    _Atomic uint32_t *slot = (_Atomic uint32_t *)(void *)(m->base + page + OOT_SCALE_CELL);
    if (oot_scale_listed > 0) memcpy(&bits, &oot_scale_listed, sizeof bits);
    else if (oot_internal_h) { float c = oot_internal_scale(oot_internal_h); memcpy(&bits, &c, sizeof bits); }
    atomic_store_explicit(slot, bits, memory_order_relaxed);
    atomic_store_explicit(&oot_scale_cell_addr, (uintptr_t)(void *)slot, memory_order_release);
    uint32_t b = oot_step_branch(site, disabled), to_veneer = oot_step_branch(scale_site, stub);
    memcpy(m->base + stub, veneer, sizeof veneer); memcpy(m->base + site, &b, 4); memcpy(m->base + scale_site, &to_veneer, 4);
    fprintf(stderr, "[oot] fixed render scale %g (%s; OOT_FIXED_RES=0: the game's dynamic resolution)\n", s, runtime_handheld_mode() ? "handheld" : "docked");
    patch_oot_scale_live(m, page);
    patch_oot_output_size(m, page);
}
/* The iOS export only (TOTK_EXPORT_IOS; user 2026-11-09: the phone's resolution pick, Ocarina of Time only). patch_oot_fixed_res
   stays the Mac's and skips the export, so this writes the same code into the exported text: main+0x805bd0 branches to the
   game's "dynamic resolution disabled" path, main+0x806420 to a veneer that loads the scale from the data page (+48). The
   data page is not exported (runtime/loader.c export-ios); the app writes the scale at start (oot_ios_fixed_res). A Mac run
   never calls this. */
static void export_oot_fixed_res_ios(Module *m) {
    const uint64_t site = 0x805bd0, disabled = 0x80640c, scale_site = 0x806420;
    uint32_t have, have_mov; memcpy(&have, m->base + site, 4); memcpy(&have_mov, m->base + scale_site, 4);
    if (have != 0x360041e8 || have_mov != 0x52a7f009) runtime_fail("OOT resolution sites differ from verified update 131072");
    uint64_t stub = oot_pad_begin(m) + 248 + 8, rx_end = oot_pad_end(m);
    uint64_t page = (m->file_size + 0x3fff) & ~0x3fffULL;
    int64_t pages = ((int64_t)page - (int64_t)(stub & ~4095ULL)) / 4096;
    uint32_t veneer[3] = { 0x90000009 | (((uint32_t)pages & 3) << 29) | ((((uint32_t)pages >> 2) & 0x7ffff) << 5), 0xb9400129 | (((OOT_SCALE_CELL + (uint32_t)(page & 4095)) / 4) << 10), oot_step_branch(stub + 8, scale_site + 4) };
    if (stub + sizeof veneer > rx_end || page + OOT_SCALE_CELL + 4 > m->size) runtime_fail("OOT fixed resolution (iOS export): no room left");
    for (uint64_t k = stub; k < stub + sizeof veneer; k++) if (m->base[k]) runtime_fail("OOT fixed resolution (iOS export): text padding already in use");
    uint32_t b = oot_step_branch(site, disabled), to_veneer = oot_step_branch(scale_site, stub);
    memcpy(m->base + stub, veneer, sizeof veneer); memcpy(m->base + site, &b, 4); memcpy(m->base + scale_site, &to_veneer, 4);
    fprintf(stderr, "[oot] fixed render scale: code exported for iOS; the app writes its scale at start\n");
}
#endif
#ifdef GAME_OOT
/* Shared pure ARM64 veneer builders used by both TOTK_EXPORT_IOS (macOS) and oot_ios_patches (iOS verification). */
static uint32_t oot_ios_branch(uint64_t from, uint64_t to) {
    int64_t d = (int64_t)to - (int64_t)from;
    if ((d & 3) || d < -(1LL << 27) || d >= (1LL << 27))
        runtime_fail("OOT iOS veneer branch out of range");
    return 0x14000000u | ((uint32_t)(d / 4) & 0x03ffffffu);
}
static void oot_build_aspect_veneer(const Module *m, uint64_t page, uint64_t *stub_out, uint32_t code[6], uint32_t *branch_out) {
    const uint64_t site = 0x4c5334;
    uint64_t stub = oot_pad_begin(m) + 248 + 8 + 16;
    int64_t pages = ((int64_t)page - (int64_t)((stub + 4) & ~4095ULL)) / 4096;
    code[0] = 0xbd414260u;                                                                        /* ldr s0, [x19, #0x140] */
    code[1] = 0x90000010u | (((uint32_t)pages & 3) << 29) | ((((uint32_t)pages >> 2) & 0x7ffff) << 5); /* adrp x16, page */
    code[2] = 0xbd400201u | (((OOT_ASPECT_CELL + (uint32_t)(page & 4095)) / 4) << 10);            /* ldr s1, [x16, #cell] */
    code[3] = 0x1e202028u;                                                                        /* fcmp s1, #0.0 */
    code[4] = 0x1e201c20u;                                                                        /* fcsel s0, s1, s0, ne */
    code[5] = oot_ios_branch(stub + 20, site + 4);
    *stub_out = stub;
    *branch_out = oot_ios_branch(site, stub);
}
static void oot_build_scale_live_veneer(const Module *m, uint64_t page, uint64_t *stub_out, uint32_t code[12], uint32_t *branch_out) {
    const uint64_t site = 0x31d3ee4;
    uint64_t stub = oot_pad_begin(m) + 248 + 8 + 16 + 24;
    int64_t pages = ((int64_t)page - (int64_t)(stub & ~4095ULL)) / 4096;
    uint32_t off = (uint32_t)(page & 4095), scale = (OOT_SCALE_CELL + off) / 4, apply = (OOT_SCALE_APPLY_CELL + off) / 4;
    code[0]  = 0x90000010u | (((uint32_t)pages & 3) << 29) | ((((uint32_t)pages >> 2) & 0x7ffff) << 5); /* adrp x16, page */
    code[1]  = 0xb9400211u | apply << 10;  /* ldr w17, [x16, #apply] */
    code[2]  = 0x34000111u;                /* cbz w17, the original instruction */
    code[3]  = 0xb900021fu | apply << 10;  /* str wzr, [x16, #apply] */
    code[4]  = 0xbd400200u | scale << 10;  /* ldr s0, [x16, #scale] */
    code[5]  = 0xbd4e5a81u;                /* ldr s1, [x20, #0xe58] */
    code[6]  = 0x1e210800u;                /* fmul s0, s0, s1 */
    code[7]  = 0xbd4e5281u;                /* ldr s1, [x20, #0xe50] */
    code[8]  = 0x1e211800u;                /* fdiv s0, s0, s1 */
    code[9]  = 0xbd0e5e80u;                /* str s0, [x20, #0xe5c] */
    code[10] = 0xd3609c08u;                /* original ubfx x8, x0, #32, #8 */
    code[11] = oot_ios_branch(stub + 44, site + 4);
    *stub_out = stub;
    *branch_out = oot_ios_branch(site, stub);
}
static void oot_build_output_size_veneer(const Module *m, uint64_t page, uint64_t *stub_out, uint32_t code[7], uint32_t *branch_out) {
    const uint64_t site = 0x6505fc;
    uint64_t stub = oot_pad_begin(m) + 248 + 8 + 16 + 24 + 48;
    int64_t pages = ((int64_t)page - (int64_t)(stub & ~4095ULL)) / 4096;
    uint32_t cell = (OOT_OUTPUT_CELL + (uint32_t)(page & 4095)) / 8;
    code[0] = 0x90000010u | (((uint32_t)pages & 3) << 29) | ((((uint32_t)pages >> 2) & 0x7ffff) << 5); /* adrp x16, page */
    code[1] = 0xf9400211u | cell << 10;    /* ldr x17, [x16, #cell] */
    code[2] = 0xb4000071u;                 /* cbz x17, the original instruction */
    code[3] = 0x2a1103e8u;                 /* mov w8, w17 */
    code[4] = 0xd360fe29u;                 /* lsr x9, x17, #32 */
    code[5] = 0x290227e8u;                 /* original stp w8, w9, [sp, #0x10] */
    code[6] = oot_ios_branch(stub + 24, site + 4);
    *stub_out = stub;
    *branch_out = oot_ios_branch(site, stub);
}
#endif
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
/* Additional iOS W^X export veneers (TOTK_EXPORT_IOS only; never touch the data page):
   - export_oot_aspect_ios: main+0x4c5334 -> stub +272 (24B), reads OOT_ASPECT_CELL (+56)
   - export_oot_scale_live_ios: main+0x31d3ee4 -> stub +296 (48B), reads OOT_SCALE_APPLY_CELL (+52) & OOT_SCALE_CELL (+48)
   - export_oot_output_size_ios: main+0x6505fc -> stub +344 (28B), reads OOT_OUTPUT_CELL (+64) */
static void export_oot_aspect_ios(Module *m) {
    const uint64_t site = 0x4c5334; uint32_t have; memcpy(&have, m->base + site, 4);
    if (have != 0xbd414260u) runtime_fail("OOT aspect site differs from verified update 131072");
    uint64_t page = (m->file_size + 0x3fff) & ~0x3fffULL, rx_end = oot_pad_end(m), stub = 0;
    uint32_t code[6], jump = 0;
    oot_build_aspect_veneer(m, page, &stub, code, &jump);
    if (stub + sizeof code > rx_end || page + OOT_ASPECT_CELL + 4 > m->size) runtime_fail("OOT aspect (iOS export): no room left");
    for (uint64_t k = stub; k < stub + sizeof code; k++) if (m->base[k]) runtime_fail("OOT aspect (iOS export): text padding already in use");
    memcpy(m->base + stub, code, sizeof code); memcpy(m->base + site, &jump, 4);
    fprintf(stderr, "[oot] aspect veneer: code exported for iOS; the app writes its ratio at start\n");
}
static void export_oot_scale_live_ios(Module *m) {
    const uint64_t site = 0x31d3ee4; uint32_t have; memcpy(&have, m->base + site, 4);
    if (have != 0xd3609c08u) runtime_fail("OOT resolution apply site differs from verified update 131072");
    uint64_t page = (m->file_size + 0x3fff) & ~0x3fffULL, rx_end = oot_pad_end(m), stub = 0;
    uint32_t code[12], b = 0;
    oot_build_scale_live_veneer(m, page, &stub, code, &b);
    if (stub + sizeof code > rx_end || page + OOT_SCALE_APPLY_CELL + 4 > m->size) runtime_fail("OOT live resolution (iOS export): no room left");
    for (uint64_t k = stub; k < stub + sizeof code; k++) if (m->base[k]) runtime_fail("OOT live resolution (iOS export): text padding already in use");
    memcpy(m->base + stub, code, sizeof code); memcpy(m->base + site, &b, 4);
    fprintf(stderr, "[oot] live render scale veneer: code exported for iOS\n");
}
static void export_oot_output_size_ios(Module *m) {
    const uint64_t site = 0x6505fc; uint32_t have; memcpy(&have, m->base + site, 4);
    if (have != 0x290227e8u) runtime_fail("OOT output size site differs from verified update 131072");
    uint64_t page = (m->file_size + 0x3fff) & ~0x3fffULL, rx_end = oot_pad_end(m), stub = 0;
    uint32_t code[7], b = 0;
    oot_build_output_size_veneer(m, page, &stub, code, &b);
    if (stub + sizeof code > rx_end || page + OOT_OUTPUT_CELL + 8 > m->size) runtime_fail("OOT output size (iOS export): no room left");
    for (uint64_t k = stub; k < stub + sizeof code; k++) if (m->base[k]) runtime_fail("OOT output size (iOS export): text padding already in use");
    memcpy(m->base + stub, code, sizeof code); memcpy(m->base + site, &b, 4);
    fprintf(stderr, "[oot] output canvas veneer: code exported for iOS; the app writes its size at start\n");
}
#endif
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
/* OOT aspect ratio (2026-11-09). The game camera's parameters (near +0x134, far +0x138, fovy +0x13c, aspect +0x140) are
   copied into its sead perspective projection every frame at main+0x4c52d0; main+0x4c5334 ldr s0, [x19, #0x140] reads
   the aspect for the store at main+0x4c533c (the projection's +0xb0; found with mscan bp / watch, claude/oot-gpu-ts w1, w2).
   That load branches to a veneer that runs it and, while a ratio sits in the data-page cell (+56), uses that instead.
   x16 and s1 are free there (not read before the bl at main+0x4c534c). OOT_ASPECT=<ratio> starts with that ratio. */
static void patch_oot_aspect(Module *m) {
    if (getenv("TOTK_EXPORT_IOS")) return;
    const uint64_t site = 0x4c5334; uint32_t have; memcpy(&have, m->base + site, 4);
    if (have != 0xbd414260) runtime_fail("OOT aspect site differs from verified update 131072");
    uint64_t page = (m->file_size + 0x3fff) & ~0x3fffULL, rx_end = oot_pad_end(m);
    uint64_t stub = oot_pad_begin(m) + 248 + 8 + 16;
    int64_t pages = ((int64_t)page - (int64_t)((stub + 4) & ~4095ULL)) / 4096;
    uint32_t code[6] = {
        0xbd414260,                                                                                   /* ldr s0, [x19, #0x140] */
        0x90000010 | (((uint32_t)pages & 3) << 29) | ((((uint32_t)pages >> 2) & 0x7ffff) << 5),    /* adrp x16, page */
        0xbd400201 | (((OOT_ASPECT_CELL + (uint32_t)(page & 4095)) / 4) << 10),                     /* ldr s1, [x16, #cell] */
        0x1e202028,                                                                                   /* fcmp s1, #0.0 */
        0x1e201c20,                                                                                   /* fcsel s0, s1, s0, ne */
        oot_step_branch(stub + 20, site + 4) };
    if (stub + sizeof code > rx_end || page + OOT_ASPECT_CELL + 4 > m->size) runtime_fail("OOT aspect: no room left");
    for (uint64_t k = stub; k < stub + sizeof code; k++) if (m->base[k]) runtime_fail("OOT aspect: text padding already in use");
    for (uint64_t k = page + OOT_ASPECT_CELL; k < page + OOT_ASPECT_CELL + 4; k++) if (m->base[k]) runtime_fail("OOT aspect: data page already in use");
    oot_aspect_cell = (_Atomic uint32_t *)(void *)(m->base + page + OOT_ASPECT_CELL);
    const char *e = getenv("OOT_ASPECT"); float r = e && *e ? strtof(e, NULL) : 0;
    if (r && !(r >= 1 && r <= 4)) runtime_fail("OOT_ASPECT must be a ratio between 1 and 4");
    uint32_t bits; memcpy(&bits, &r, 4); atomic_store(oot_aspect_cell, bits);
    uint32_t jump = oot_step_branch(site, stub);
    memcpy(m->base + stub, code, sizeof code); memcpy(m->base + site, &jump, 4);
    fprintf(stderr, "[oot] aspect veneer at main+0x%llx; ratio %g (0 = the game's 16:9)\n", (unsigned long long)site, r);
}
#include "oot_vr.h"   /* zeldaVR (TOTK_VR_CONTROL only): the head turns the gameplay view; uses oot_aspect_cell */
#include "oot_prompt_cache.h"
#include "oot_model_swap.h"   /* 模型选择 without the − menu: OoT Character Select's swap run from the frame step (Mac, OOT_MODEL_SWAP=0 off) */
#endif
#if defined(GAME_OOT) && TARGET_OS_IPHONE
static int oot_ios_parse_aspect(const char *s, float *out) {
    if (!s || !*s) return 0;
    char *end = NULL;
    float a = strtof(s, &end);
    if (!end || end == s || !isfinite(a)) return 0;
    float r = a;
    if (*end == ':' || *end == 'x' || *end == 'X') {
        const char *rhs = end + 1;
        if (!*rhs) return 0;
        char *end2 = NULL;
        float b = strtof(rhs, &end2);
        if (!end2 || end2 == rhs || *end2 || !isfinite(b) || a <= 0 || b <= 0) return 0;
        r = a / b;
    } else if (*end) {
        return 0;
    }
    if (!isfinite(r) || r < 0.5f || r > 8.0f) return 0;
    *out = r;
    return 1;
}
static int oot_ios_parse_output_size(const char *s, unsigned *w, unsigned *h) {
    if (!s || s[0] < '0' || s[0] > '9') return 0;
    char *mid = NULL, *end = NULL;
    unsigned long pw = strtoul(s, &mid, 10);
    if (!mid || (*mid != 'x' && *mid != 'X') || mid[1] < '0' || mid[1] > '9') return 0;
    unsigned long ph = strtoul(mid + 1, &end, 10);
    if (!end || *end) return 0;
    if (pw < 640 || pw > 2560 || ph < 360 || ph > 1440 || ((pw | ph) & 1)) return 0;
    *w = (unsigned)pw; *h = (unsigned)ph;
    return 1;
}
/* iOS (user 2026-11-09): the phone's resolution pick. The export wrote export_oot_fixed_res_ios's code in; the data page cell it
   reads (+48, OOT_SCALE_CELL on the Mac) is not exported, so the scale main.m chose (OOT_FIXED_RES, settings_map.c
   oot_picture_build / oot_ios_picture_env_build) is written here, before the game first asks for it. */
static void oot_ios_fixed_res(Module *m) {
    const uint64_t site = 0x805bd0, disabled = 0x80640c, scale_site = 0x806420;
    uint32_t have, have_mov; memcpy(&have, m->base + site, 4); memcpy(&have_mov, m->base + scale_site, 4);
    if (have != (0x14000000u | (uint32_t)((disabled - site) / 4)) || (have_mov & 0xfc000000u) != 0x14000000u)
        runtime_fail("embedded OOT code has no fixed render scale (export-ios from before 2026-11-09)");
    const char *e = getenv("OOT_FIXED_RES"); char *end = NULL;
    float s = e && *e ? strtof(e, &end) : 2.0f / 3.0f;
    if ((e && *e && (!end || *end)) || !(s > 0 && s <= 1)) runtime_fail("OOT_FIXED_RES must be a scale in (0, 1]");
    if (oot_scale_listed > 0) s = oot_scale_listed;
    uint64_t page = (m->file_size + 0x3fff) & ~0x3fffULL;
    if (page + OOT_SCALE_CELL + 4 > m->size) runtime_fail("OOT fixed resolution: no data page");
    _Atomic uint32_t *slot = (_Atomic uint32_t *)(void *)(m->base + page + OOT_SCALE_CELL);
    if (atomic_load(slot)) runtime_fail("OOT fixed resolution: data page already in use");
    uint32_t bits; memcpy(&bits, &s, sizeof bits);
    atomic_store_explicit(slot, bits, memory_order_relaxed);
    atomic_store_explicit(&oot_scale_cell_addr, (uintptr_t)(void *)slot, memory_order_release);
    fprintf(stderr, "[oot] fixed render scale %g (iOS, OOT_FIXED_RES)\n", s);
}
/* Verify exact exported branch instruction AND stub body inside the text padding bounds. */
static int oot_ios_veneer_present(const Module *m, uint64_t site, uint64_t stub,
                                  const uint32_t *code, size_t code_bytes, uint32_t want_branch) {
    uint64_t rx_end = oot_pad_end(m);
    if (site + 4 > m->size || stub + code_bytes > rx_end || stub + code_bytes > m->size) return 0;
    uint32_t have = 0;
    memcpy(&have, m->base + site, 4);
    return have == want_branch && memcmp(m->base + stub, code, code_bytes) == 0;
}
/* Bind the live scale apply (+52), aspect (+56), and output canvas (+64) data-page cells when their exported veneers
   match the exact expected branch and stub body (PR-2A). Applies OOT_ASPECT (serialized with runtime_aspect_view via
   g_oot_ios_aspect_mu) and OOT_OUTPUT_SIZE (disabling duplicate post-canvas MetalFX). */
static void oot_ios_patches(Module *m) {
    oot_ios_timestep_bind(m);
    uint64_t page = (m->file_size + 0x3fff) & ~0x3fffULL;
    uint64_t stub = 0;
    uint32_t want_branch = 0;

    uint32_t live_code[12];
    oot_build_scale_live_veneer(m, page, &stub, live_code, &want_branch);
    if (oot_ios_veneer_present(m, 0x31d3ee4, stub, live_code, sizeof live_code, want_branch)) {
        if (page + OOT_SCALE_APPLY_CELL + 4 > m->size) runtime_fail("OOT live resolution: no data page");
        _Atomic uint32_t *slot = (_Atomic uint32_t *)(void *)(m->base + page + OOT_SCALE_APPLY_CELL);
        if (atomic_load(slot)) runtime_fail("OOT live resolution: data page already in use");
        atomic_store_explicit(&oot_scale_apply_cell_addr, (uintptr_t)(void *)slot, memory_order_release);
        fprintf(stderr, "[oot] live render scale veneer bound (iOS)\n");
    } else {
        atomic_store_explicit(&oot_scale_apply_cell_addr, 0, memory_order_release);
        fprintf(stderr, "[oot] embedded OOT code has no live scale veneer (rebuild export-ios)\n");
    }

    const char *ae = getenv("OOT_ASPECT");
    int aspect_requested = ae && *ae && strcmp(ae, "0") && strcmp(ae, "16:9");
    uint32_t aspect_code[6];
    oot_build_aspect_veneer(m, page, &stub, aspect_code, &want_branch);
    if (oot_ios_veneer_present(m, 0x4c5334, stub, aspect_code, sizeof aspect_code, want_branch)) {
        if (page + OOT_ASPECT_CELL + 4 > m->size) runtime_fail("OOT aspect: no data page");
        _Atomic uint32_t *slot = (_Atomic uint32_t *)(void *)(m->base + page + OOT_ASPECT_CELL);
        if (atomic_load(slot)) runtime_fail("OOT aspect: data page already in use");
        pthread_mutex_lock(&g_oot_ios_aspect_mu);
        oot_aspect_cell = slot;
        if (!aspect_requested) {
            g_oot_ios_aspect_fill = 0;
            atomic_store(oot_aspect_cell, 0);
            pthread_mutex_unlock(&g_oot_ios_aspect_mu);
            fprintf(stderr, "[oot] aspect ratio 16:9 (iOS, OOT_ASPECT=%s)\n", ae && *ae ? ae : "unset");
        } else if (!strcmp(ae, "fill") || !strcmp(ae, "auto") || !strcmp(ae, "screen")) {
            g_oot_ios_aspect_fill = 1;
            float r = 0;
            if (g_oot_ios_view_aspect) {
                memcpy(&r, &g_oot_ios_view_aspect, sizeof r);
                oot_aspect_write_unlocked(r);
            } else {
                atomic_store(oot_aspect_cell, 0);
            }
            pthread_mutex_unlock(&g_oot_ios_aspect_mu);
            fprintf(stderr, "[oot] aspect ratio fill (iOS, view %g; 0 = 16:9)\n", r);
        } else {
            float r = 0;
            if (!oot_ios_parse_aspect(ae, &r)) {
                pthread_mutex_unlock(&g_oot_ios_aspect_mu);
                runtime_fail("OOT_ASPECT must be fill, 0, 16:9, <w>:<h>, <w>x<h>, or a ratio in [0.5, 8]");
            }
            g_oot_ios_aspect_fill = 0;
            oot_aspect_write_unlocked(r);
            pthread_mutex_unlock(&g_oot_ios_aspect_mu);
        }
    } else if (aspect_requested) {
        runtime_fail("embedded OOT code has no aspect veneer (rebuild export-ios)");
    } else {
        pthread_mutex_lock(&g_oot_ios_aspect_mu);
        oot_aspect_cell = NULL;
        g_oot_ios_aspect_fill = 0;
        pthread_mutex_unlock(&g_oot_ios_aspect_mu);
        fprintf(stderr, "[oot] embedded OOT code has no aspect veneer (rebuild export-ios)\n");
    }

    const char *oe = getenv("OOT_OUTPUT_SIZE");
    uint32_t output_code[7];
    oot_build_output_size_veneer(m, page, &stub, output_code, &want_branch);
    if (oot_ios_veneer_present(m, 0x6505fc, stub, output_code, sizeof output_code, want_branch)) {
        if (page + OOT_OUTPUT_CELL + 8 > m->size) runtime_fail("OOT output size: no data page");
        _Atomic uint64_t *slot = (_Atomic uint64_t *)(void *)(m->base + page + OOT_OUTPUT_CELL);
        if (atomic_load(slot)) runtime_fail("OOT output size: data page already in use");
        oot_output_cell = slot;
        if (oe && *oe) {
            unsigned w = 0, h = 0;
            if (!oot_ios_parse_output_size(oe, &w, &h))
                runtime_fail("OOT_OUTPUT_SIZE must be even <width>x<height> in 640x360..2560x1440");
            atomic_store(oot_output_cell, (uint64_t)h << 32 | w);
            extern void dm_gfx_set_flag(const char *name, int value);
            dm_gfx_set_flag("mfx_upscale", 0); dm_gfx_set_flag("mfx_output", 0);   /* no second upscale after the canvas */
            fprintf(stderr, "[oot] output canvas %ux%u (iOS, OOT_OUTPUT_SIZE)\n", w, h);
        }
    } else if (oe && *oe) {
        runtime_fail("embedded OOT code has no output size veneer (rebuild export-ios)");
    } else {
        oot_output_cell = NULL;
        fprintf(stderr, "[oot] embedded OOT code has no output size veneer (rebuild export-ios)\n");
    }

    atomic_store_explicit(&g_oot_ios_patches_bound, 1, memory_order_release);
}
#endif
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
/* The window's textures are 3840x2160 (2026-11-18, user: "设置里 添加 4k（2k放大）和 原生4k 分辨率支持"). The game's start
   puts 2560x1440 into the parameters of its graphics system at main+0x1202ee0 (mov x8, #0xa00; movk x8, #0x5a0, lsl #32;
   stur x8, [x21, #0x14]), and the call that returns to main+0x12030ac makes the three window textures that size
   (TOTK_SIZE_CHAIN=2560x1440, res4k-5: "texture size 2560x1440 <- main+0x112e5b4 <- main+0xf49244 <- main+0x346c2fc <-
   main+0x12030ac", then "WindowInitialize 交换链 3 张 … 首张 2560x1440"). A 3840x2160 canvas (the resolution row's 6:
   the 3D at 2560x1440) then has no texture to be presented from: "出图裁切越界：0,0 3840x2160 / 原纹理 2560x1440", and the
   picture stops (res4k-1). With the textures 3840x2160 the same choice shows "3840x2160 (2560x1440)", complete (res4k-6).
   A smaller canvas is a crop of the textures, as 1920x1080 was of 2560x1440.
   What did not make them larger, each tried alone: the display level the game lays its picture out for (main+0x6502e0
   reads the level asked for at +0x650344; main+0x112c5e0 turns it into a size from the table at main+0x3f58540, where
   level 0 is 3840x2160 and the game runs at 1, 2560x1440), the four functions that return 2560 and 1440 (main+0x20f7ff0
   to +0x20f8020), and the sizes stored at main+0x31f39f4 (res4k-2, -3, -4).
   A 3840x2160 3D picture (the list's 7) needs room for its render targets as well: patch_oot_render_target_pool.
   OOT_FB_SIZE=<width>x<height>: another size, 2560x1440 for the game's own. */
static void patch_oot_window_textures(Module *m) {
    const char *e = getenv("OOT_FB_SIZE"); unsigned w = 3840, h = 2160;
    if (getenv("TOTK_EXPORT_IOS")) return;
    if (e && *e && (sscanf(e, "%ux%u", &w, &h) != 2 || w < 1920 || h < 1080 || w > 3840 || h > 2160))
        runtime_fail("OOT_FB_SIZE must be <width>x<height>, from 1920x1080 to 3840x2160");
    if (!(e && *e) && getenv("TOTK_VR_CONTROL")) h = 2208;   /* VR's largest canvas, 2048x2208 (runtime_oot_vr_canvas) */
    const uint64_t site = 0x1202ee0; uint32_t have[2]; memcpy(have, m->base + site, 8);
    if (have[0] != 0xd2814008 || have[1] != 0xf2c0b408) runtime_fail("OOT window texture size site differs from verified update 131072");
    uint32_t code[2] = {0xd2800008 | w << 5, 0xf2c00008 | h << 5};   /* mov x8, #w; movk x8, #h, lsl #32 */
    memcpy(m->base + site, code, 8);
    fprintf(stderr, "[oot] window textures %ux%u (the game's own are 2560x1440; OOT_FB_SIZE)\n", w, h);
}
/* Room for 3840x2160 render targets (2026-11-18). The game's render targets come from one memory pool whose size its
   start gives the texture manager: main+0x36aeaa0 loads it (ldr x10, [x19, #0x5b8]) into the parameters main+0xc2a1c0
   passes on, and main+0xc29070 makes the manager's one block of it (main+0xc291b0 stores a block count of 1, and the
   allocator for further blocks is null). Read from the running game it is 319,815,680 bytes, 305 MiB, with 7 sub-heaps
   over the same pool (keep/tools/oot-fps90/tools/rtpool.py, res4k-8: in use 137-157 MiB at 1920x1080, 186-199 MiB at
   2560x1440, 200-210 MiB with a 3840x2160 canvas over 2560x1440). The allocator, main+0x3ed00, looks for a free range
   in the block's lists (main+0x41620), finds none for a 3840x2160 3D picture, has no empty block slot and goes on with a
   null range: the crash at main+0x404fc / +0x403f0 when the resolution row's 7 is picked (res4k-6, -7; 2026-11-09).
   The pool is made 2.25 times that, the pixels of 3840x2160 over the 2560x1440 the game is made for: 0x2ae40000,
   686 MiB. OOT_RT_POOL_MB=<MiB>: another size, 305 for the game's own. */
static void patch_oot_render_target_pool(Module *m) {
    const char *e = getenv("OOT_RT_POOL_MB"); unsigned mb = 0; uint64_t bytes = 0x2ae40000;
    if (getenv("TOTK_EXPORT_IOS")) return;
    if (e && *e) {
        if (sscanf(e, "%u", &mb) != 1 || mb < 305 || mb > 2048) runtime_fail("OOT_RT_POOL_MB must be 305 (the game's own) to 2048");
        if (mb == 305) return;
        bytes = (uint64_t)mb << 20;
    }
    if (bytes & 0xffff || bytes >> 32) runtime_fail("OOT render target pool size must be a multiple of 64 KiB under 4 GiB");
    const uint64_t site = 0x36aeaa0; uint32_t have; memcpy(&have, m->base + site, 4);
    if (have != 0xf942de6a) runtime_fail("OOT render target pool size load differs from verified update 131072");
    uint32_t mov = 0xd2a00000 | (uint32_t)(bytes >> 16) << 5 | 10;   /* movz x10, #(bytes >> 16), lsl #16 */
    memcpy(m->base + site, &mov, 4);
    fprintf(stderr, "[oot] render target pool %llu MiB (the game's own is 305 MiB; OOT_RT_POOL_MB)\n", (unsigned long long)(bytes >> 20));
}
#endif
#if !TARGET_OS_IPHONE
/* A merged code mod (mod_edits_guard.h): the ranges its patches changed, read from the app before the game patches. */
static void mod_edits_open(Module *m, ModEdits *me) {
    memset(me, 0, sizeof *me);
    const char *path = "rewritten/" TOTK_GAME_DIR "/main.mod-edits.txt";
    FILE *f = fopen(path, "rb");
    if (!f) return;   /* no code mod merged into this app */
    char *text = NULL; size_t n = 0, cap = 0; char chunk[65536]; size_t got;
    while ((got = fread(chunk, 1, sizeof chunk, f)) > 0) {
        if (n + got + 1 > cap) { cap = (n + got + 1) * 2; char *grown = realloc(text, cap); if (!grown) runtime_fail("code mod ranges: out of memory"); text = grown; }
        memcpy(text + n, chunk, got); n += got;
    }
    fclose(f);
    if (!text) return;
    text[n] = 0;
    char err[256];
    if (mod_edits_parse(text, m->file_size, me, err, sizeof err)) {
        fprintf(stderr, "[mod] %s: %s\n", path, err);
        runtime_fail("the app's list of code mod ranges is damaged (rewritten/<game>/main.mod-edits.txt): build the app again");
    }
    free(text);
    if (mod_edits_snapshot(me, m->base)) runtime_fail("code mod ranges: out of memory");
    if (me->n) fprintf(stderr, "[mod] code patches merged into main: %u ranges, %zu bytes; this runtime's game patches must leave them as they are\n", me->n, me->bytes);
}

static void mod_edits_verify(Module *m, ModEdits *me) {
    uint64_t at = 0; int i = me->n ? mod_edits_changed(me, m->base, &at) : -1;
    if (i >= 0) {
        fprintf(stderr, "[mod] %s changes main+%#llx..+%llu, and a game patch of this runtime changed main+%#llx in it: the two cannot both apply\n",
                me->e[i].file, (unsigned long long)me->e[i].off, (unsigned long long)me->e[i].size, (unsigned long long)at);
        runtime_fail("a code mod changes code this runtime patches itself (the log names the patch file and the address): switch that mod's code off on the Mods page and build again");
    }
    if (me->n) fprintf(stderr, "[mod] the %u code mod ranges are untouched by this runtime's game patches\n", me->n);
    mod_edits_free(me);
}
#endif

void runtime_game_patches(Module *m) {
    if (strcmp(m->name, "main")) runtime_fail("game patches expect the main module");
#if !TARGET_OS_IPHONE
    ModEdits mod_edits; mod_edits_open(m, &mod_edits);
#endif
    if (getenv("TOTK_PCHTXT") || getenv("TOTK_ASPECT"))
        fprintf(stderr, "[totk] %s: TOTK_PCHTXT and TOTK_ASPECT are not supported; ignored\n", GAME_NAME);
#ifdef GAME_DKB
    patch_output_parameters(m);
#elif defined(GAME_POKOPIA)
    patch_pokopia_display(m);
#elif defined(GAME_OOT) && !TARGET_OS_IPHONE
    patch_oot_timestep(m);
    patch_oot_physics_steps(m);
    oot_gohma_install(m);
    patch_oot_fixed_res(m);
    patch_oot_aspect(m);
    oot_vr_install(m);
    oot_model_swap_install(m);
    oot_prompt_install(m);
    oot_note_wait_install(m);
    patch_oot_window_textures(m);
    patch_oot_render_target_pool(m);
    if (getenv("TOTK_EXPORT_IOS")) export_oot_fixed_res_ios(m);   /* only when exporting for the phone */
    if (getenv("TOTK_EXPORT_IOS")) {
        export_oot_timestep_ios(m);
        export_oot_physics_steps_ios(m);
        export_oot_aspect_ios(m);
        export_oot_scale_live_ios(m);
        export_oot_output_size_ios(m);
    }
#elif defined(GAME_OOT)
    oot_ios_fixed_res(m);
    oot_ios_patches(m);
#endif
#if !TARGET_OS_IPHONE
    mod_edits_verify(m, &mod_edits);   /* before the exclusive-acquire pass, which changes the mod's ldxr too and keeps them */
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
