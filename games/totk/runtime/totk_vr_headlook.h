/* The VR head look and the third-person camera distance (zeldaVR), shared by Tears of the Kingdom 1.4.3
   (game_patches_v143.c) and its Nintendo Switch 2 Edition (tk2_patches.h, 2026-12-13): the hook code, the state and the
   installer, with each program's sites in a TotkVrSites (moved from game_patches_v143.c unchanged but for those). Mac only. */
#pragma once
#include <math.h>
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <TargetConditionals.h>
#include "game_patches.h"
#include "world_survey.h"   /* runtime_player_init */
#include "aspect_math.h"
#include "../zeldaVR/runtime/vr_camera.h"
typedef struct {
    const char *name;
    uint64_t site; uint32_t site_word;      /* the camera hook: the instruction right after the view matrix rows are stored */
    uint64_t call, callee; uint32_t callee_entry;   /* the view-0 call of the view-set setter (checked), its entry word */
    /* the camera's own entry and return when its camera is not in x20 or its site is not ldr x8,[x19,#0x20] (the shared hook
       takes the camera in x20 and ends with that load); NULL: straight into vr_cam_owner_hook, back to site+4 */
    void (*entry)(void); void *back; uint64_t *resume;
    /* VR only (TOTK_VR_CONTROL): the PerspectiveProjection setter argument and calculator, its vtable (0: not mapped, VR
       off) and the vtable's first entry, the controller -> holder -> camera loads */
    uint64_t arg, calc, vtable, vtable_type;
    struct { uint64_t off; uint32_t word; } owners[4];
    uint64_t scene_mgr;                      /* runtime_vr_camera_block's scene manager slot, 0: none */
    int first_person;                        /* runtime_player_init: world_survey.c knows this program's player */
} TotkVrSites;
#if !TARGET_OS_IPHONE
#include <mach/mach.h>
#include <mach/mach_vm.h>
static Module *totk_vr_main;
static const TotkVrSites *totk_vr_sites;
/* the program and its sites, for the hook's helpers and probes (1.4.3: where diag_main is set) */
static void totk_vr_bind(Module *m,const TotkVrSites *s){totk_vr_main=m;totk_vr_sites=s;}
static int totk_vr_read(uint64_t a,void *b,size_t n){mach_vm_size_t got=0;return a&&mach_vm_read_overwrite(mach_task_self(),a,n,(mach_vm_address_t)(uintptr_t)b,&got)==KERN_SUCCESS&&got==n;}
#endif
/* VR camera control (vr_camera.h), Mac only. TOTK_VR_HEADLOOK=0 disables it.
   Two veneers live in the checked tail of the rewriter's patch area:
   - main+0x6289a4 (ldr x8,[x19,#0x20], right after the inlined LookAtCamera matrix update stored x20+8..+0x38) goes
     to a veneer that jumps (x16, dead there, as are x17 and the flags: checked to the function's end) to vr_cam_hook;
   - main+0xb33e8 sets every native view of its actual camera/projection owner;
     view 0 also publishes its camera identity and matrix to v0ring. */
/* Defined by the VR compositor (totk_vr.m); weak here so tests that build this file alone still link. */
__attribute__((weak)) vr_cam_state *g_vr_headlook;
#if !TARGET_OS_IPHONE
vr_cam_state g_vr_cam __attribute__((aligned(16)));
#include "totk_vr_camera_owner.h"
_Static_assert(offsetof(vr_cam_state,cam)==8&&offsetof(vr_cam_state,h)==16&&offsetof(vr_cam_state,used)==64&&offsetof(vr_cam_state,fp_lag)==68&&offsetof(vr_cam_state,ret)==72&&offsetof(vr_cam_state,ring)==80&&sizeof g_vr_cam.ring[0]==64&&offsetof(vr_cam_state,fp_pos)==1104&&offsetof(vr_cam_state,fp_blend)==1112&&offsetof(vr_cam_state,eye_half)==1116&&offsetof(vr_cam_state,fp_up)==1120&&offsetof(vr_cam_state,fp_fwd)==1136&&offsetof(vr_cam_state,cam_back)==1140&&offsetof(vr_cam_state,level)==1144&&offsetof(vr_cam_state,calls)==1148&&offsetof(vr_cam_state,off)==1152&&offsetof(vr_cam_state,game_right)==1168&&offsetof(vr_cam_state,callee)==1184&&offsetof(vr_cam_state,main_vs)==1192&&offsetof(vr_cam_state,v0n)==1200&&offsetof(vr_cam_state,v0ring)==1216&&sizeof g_vr_cam.v0ring[0]==64,"vr_cam_hook offsets");
__asm__(".text\n.p2align 4\n.globl _vr_cam_hook\n_vr_cam_hook:\n"
        "  adrp x16, _g_vr_cam@PAGE\n  add x16, x16, _g_vr_cam@PAGEOFF\n"
        "  sub sp, sp, #224\n  mrs x17, nzcv\n  str x17, [sp, #112]\n"
        /* Diagnostic only: several native controllers can update in one run.
           Ownership comes from controller -> holder -> camera, not this last pointer. */
        "  add x17, x16, #3320\n  stlr x20, [x17]\n"
        "  ldr x17, [x16, #8]\n  cmp x17, x20\n  b.ne 1f\n"   /* not the main camera */
        "  ldr w17, [x16]\n  cbz w17, 1f\n"                     /* no head rotation yet */
        "  stp q0, q1, [sp]\n  stp q2, q3, [sp, #32]\n  stp q4, q5, [sp, #64]\n  str q6, [sp, #96]\n"
        "  stp q7, q8, [sp, #128]\n  stp q9, q10, [sp, #160]\n  stp q11, q12, [sp, #192]\n"
        "  ldr w17, [x16, #1148]\n  add w17, w17, #1\n  str w17, [x16, #1148]\n"   /* calls: the world camera runs */
        /* level: the game's pitch out (the camera has no roll, so its right axis r0 is level): r0' = r0 flattened and
           normalised, r1' = up, r2' = (-r0'.z, 0, r0'.x); the position kept: eye = -(t0 r0 + t1 r1 + t2 r2), t' = -R' eye */
        "  ldr w17, [x16, #1144]\n  cbz w17, 3f\n"
        "  ldur q0, [x20, #8]\n  ldur q1, [x20, #24]\n  ldur q2, [x20, #40]\n"
        "  fmul v3.4s, v0.4s, v0.s[3]\n  fmla v3.4s, v1.4s, v1.s[3]\n  fmla v3.4s, v2.4s, v2.s[3]\n"   /* -eye in lanes 0..2 */
        "  mov v4.16b, v0.16b\n  mov v4.s[1], wzr\n  mov v4.s[3], wzr\n"
        "  fmul v5.4s, v4.4s, v4.4s\n  faddp v5.4s, v5.4s, v5.4s\n  faddp s5, v5.2s\n  fsqrt s5, s5\n"
        "  fmov s6, #0.125\n  fcmp s5, s6\n  b.lt 3f\n"                                   /* not a usable right axis */
        "  dup v5.4s, v5.s[0]\n  fdiv v4.4s, v4.4s, v5.4s\n"
        "  movi v6.16b, #0\n  fmov s7, #1.0\n  mov v6.s[1], v7.s[0]\n"
        "  movi v7.16b, #0\n  mov v7.s[2], v4.s[0]\n  mov v8.s[0], v4.s[2]\n  fneg s8, s8\n  mov v7.s[0], v8.s[0]\n"
        "  fmul v8.4s, v4.4s, v3.4s\n  faddp v8.4s, v8.4s, v8.4s\n  faddp s8, v8.2s\n  mov v4.s[3], v8.s[0]\n"
        "  fmul v8.4s, v6.4s, v3.4s\n  faddp v8.4s, v8.4s, v8.4s\n  faddp s8, v8.2s\n  mov v6.s[3], v8.s[0]\n"
        "  fmul v8.4s, v7.4s, v3.4s\n  faddp v8.4s, v8.4s, v8.4s\n  faddp s8, v8.2s\n  mov v7.s[3], v8.s[0]\n"
        "  stur q4, [x20, #8]\n  stur q6, [x20, #24]\n  stur q7, [x20, #40]\n"
        "3:\n"
        /* the settings' offset (off, world axes; the VR thread makes it from game_right): the eye moves by d, t_i -= r_i . d */
        "  ldur q0, [x20, #8]\n  ldur q1, [x20, #24]\n  ldur q2, [x20, #40]\n  str q0, [x16, #1168]\n"
        "  ldr q9, [x16, #1152]\n  mov v9.s[3], wzr\n"
        "  fmul v8.4s, v0.4s, v9.4s\n  faddp v8.4s, v8.4s, v8.4s\n  faddp s8, v8.2s\n  mov s10, v0.s[3]\n  fsub s10, s10, s8\n  mov v0.s[3], v10.s[0]\n"
        "  fmul v8.4s, v1.4s, v9.4s\n  faddp v8.4s, v8.4s, v8.4s\n  faddp s8, v8.2s\n  mov s10, v1.s[3]\n  fsub s10, s10, s8\n  mov v1.s[3], v10.s[0]\n"
        "  fmul v8.4s, v2.4s, v9.4s\n  faddp v8.4s, v8.4s, v8.4s\n  faddp s8, v8.2s\n  mov s10, v2.s[3]\n  fsub s10, s10, s8\n  mov v2.s[3], v10.s[0]\n"
        "  stur q0, [x20, #8]\n  stur q1, [x20, #24]\n  stur q2, [x20, #40]\n"
        /* Publish the actual orbit/cutscene base before multiplying by H. */
        "  ldr w17, [x16, #3312]\n  add w17, w17, #1\n  str w17, [x16, #3312]\n  dmb ish\n"
        "  str q0, [x16, #3264]\n  str q1, [x16, #3280]\n  str q2, [x16, #3296]\n"
        "  dmb ish\n  add w17, w17, #1\n  str w17, [x16, #3312]\n"
        "  ldr w17, [x16, #4]\n"                                  /* seq before h: a newer h than its seq at worst */
        "  ldp q4, q5, [x16, #16]\n  ldr q6, [x16, #48]\n"
        "  ldr q0, [x20, #8]\n  ldr q1, [x20, #24]\n  ldr q2, [x20, #40]\n"
        /* third-person distance: back along the view = everything cam_back further down -z: row 2's translation - cam_back */
        "  ldr s11, [x16, #1140]\n  mov s12, v2.s[3]\n  fsub s12, s12, s11\n  mov v2.s[3], v12.s[0]\n"
        "  fmul v3.4s, v0.4s, v4.s[0]\n  fmla v3.4s, v1.4s, v4.s[1]\n  fmla v3.4s, v2.4s, v4.s[2]\n  str q3, [x20, #8]\n"
        "  fmul v3.4s, v0.4s, v5.s[0]\n  fmla v3.4s, v1.4s, v5.s[1]\n  fmla v3.4s, v2.4s, v5.s[2]\n  str q3, [x20, #24]\n"
        "  fmul v3.4s, v0.4s, v6.s[0]\n  fmla v3.4s, v1.4s, v6.s[1]\n  fmla v3.4s, v2.4s, v6.s[2]\n  str q3, [x20, #40]\n"
        "  str w17, [x16, #64]\n"                                 /* this frame took head rotation seq */
        "  fmov s0, w17\n"                                        /* kept in s0 for the ring */
        /* first person: eye = player position + fp_up - fp_fwd * row 2 (the view looks down -z); t_i = -row_i . eye */
        "  movi v11.2d, #0\n"                                     /* the position read, for the ring (0: third person) */
        "  ldr x17, [x16, #1104]\n  cbz x17, 2f\n"
        "  ldur q7, [x17]\n  mov v11.16b, v7.16b\n"
        /* fp_lag: the position fp_lag updates ago (ring entry (calls - fp_lag) & 15, written by an earlier call of this
           thread), the one the drawn body is at; an entry without one (0: third person then) keeps the position read */
        "  ldr w17, [x16, #68]\n  cbz w17, 4f\n"
        "  ldr s8, [x16, #1148]\n  fmov s12, w17\n  sub v8.2s, v8.2s, v12.2s\n  fmov w17, s8\n"
        "  and x17, x17, #15\n  add x17, x16, x17, lsl #6\n  ldur q8, [x17, #132]\n"
        "  fmov w17, s8\n  cbz w17, 4f\n  mov v7.16b, v8.16b\n"
        "4:\n  ldr q9, [x16, #1120]\n  ldr s10, [x16, #1136]\n"
        "  ldur q1, [x20, #8]\n  ldur q2, [x20, #24]\n  ldur q3, [x20, #40]\n"
        "  fadd v7.4s, v7.4s, v9.4s\n  fmls v7.4s, v3.4s, v10.s[0]\n  mov v7.s[3], wzr\n"
        /* fp_blend (s12): t = t_third + (t_eyes - t_third) * blend, per row (s10 the third person's t) */
        "  ldr s12, [x16, #1112]\n"
        "  fmul v8.4s, v1.4s, v7.4s\n  faddp v8.4s, v8.4s, v8.4s\n  faddp s8, v8.2s\n  fneg s8, s8\n"
        "  mov s10, v1.s[3]\n  fsub s8, s8, s10\n  fmadd s8, s8, s12, s10\n  mov v1.s[3], v8.s[0]\n  stur q1, [x20, #8]\n"
        "  fmul v8.4s, v2.4s, v7.4s\n  faddp v8.4s, v8.4s, v8.4s\n  faddp s8, v8.2s\n  fneg s8, s8\n"
        "  mov s10, v2.s[3]\n  fsub s8, s8, s10\n  fmadd s8, s8, s12, s10\n  mov v2.s[3], v8.s[0]\n  stur q2, [x20, #24]\n"
        "  fmul v8.4s, v3.4s, v7.4s\n  faddp v8.4s, v8.4s, v8.4s\n  faddp s8, v8.2s\n  fneg s8, s8\n"
        "  mov s10, v3.s[3]\n  fsub s8, s8, s10\n  fmadd s8, s8, s12, s10\n  mov v3.s[3], v8.s[0]\n  stur q3, [x20, #40]\n"
        /* B1 stereo (eye_half, 1116): the eye along the final right axis, left on odd calls, right on even: t0 -= +-e */
        "2:\n  ldr s9, [x16, #1116]\n  fcmp s9, #0.0\n  b.eq 5f\n"
        "  ldr w17, [x16, #1148]\n  tst w17, #1\n  b.eq 6f\n  fneg s9, s9\n6:\n"
        "  ldur q1, [x20, #8]\n  mov s10, v1.s[3]\n  fsub s10, s10, s9\n  mov v1.s[3], v10.s[0]\n  stur q1, [x20, #8]\n"
        "5:\n  ldr w17, [x16, #1148]\n  and x17, x17, #15\n  add x17, x16, x17, lsl #6\n"   /* its ring entry (by calls: one per camera update; by seq a still head kept rewriting one entry): the final rows, seq */
        "  ldur q1, [x20, #8]\n  str q1, [x17, #80]\n  ldur q1, [x20, #24]\n  str q1, [x17, #96]\n"
        "  ldur q1, [x20, #40]\n  str q1, [x17, #112]\n  str s0, [x17, #128]\n"
        "  stur d11, [x17, #132]\n  mov v12.s[0], v11.s[2]\n  stur s12, [x17, #140]\n"   /* and the position this frame's camera was put at */
        "  ldp q0, q1, [sp]\n  ldp q2, q3, [sp, #32]\n  ldp q4, q5, [sp, #64]\n  ldr q6, [sp, #96]\n"
        "  ldp q7, q8, [sp, #128]\n  ldp q9, q10, [sp, #160]\n  ldp q11, q12, [sp, #192]\n"
        "1:\n  ldr x17, [sp, #112]\n  msr nzcv, x17\n  add sp, sp, #224\n"
        "  ldr x8, [x19, #0x20]\n"                               /* the instruction the branch replaced */
        "  ldr x16, [x16, #72]\n  br x16\n");
extern void vr_cam_hook(void);
_Static_assert(offsetof(vr_cam_state,base_view)==3264&&offsetof(vr_cam_state,base_sequence)==3312&&offsetof(vr_cam_state,native_writer)==3320,"VR base publication offsets");
/* The main scene camera's constant block (2368 bytes: view matrix rows R|t at float 0, projection at float 28), by the
   game's own data: the scene manager [main+0x3acda18] (+0x18 scenes), the first scene's render step ([scene+0x138]), its
   camera table ([step+0x18], entries of 0x480), entry 0's block pointer (+0x3e8). 0 when any link is missing. Read on
   the thread that replays a submission inside the game's submit call (the stereo replay, nvn_mtl.m). */
uint64_t runtime_vr_camera_block(void){
    if(!totk_vr_main||!totk_vr_sites||!totk_vr_sites->scene_mgr)return 0;
    uint64_t mgr=0,scenes=0,scene=0,step=0,entries=0,block=0;int32_t count=0,steps=0,cameras=0;
    if(!totk_vr_read((uintptr_t)totk_vr_main->base+totk_vr_sites->scene_mgr,&mgr,8)||!totk_vr_read(mgr+0x10,&count,4)||count<1||!totk_vr_read(mgr+0x18,&scenes,8)||
       !totk_vr_read(scenes,&scene,8)||!totk_vr_read(scene+0x130,&steps,4)||steps<1||!totk_vr_read(scene+0x138,&step,8)||
       !totk_vr_read(step+0x10,&cameras,4)||cameras<1||!totk_vr_read(step+0x18,&entries,8)||!totk_vr_read(entries+0x3e8,&block,8))return 0;
    return block;
}
int runtime_vr_base_view(float out[12]) {
    if(!g_vr_headlook)return 0;
    for(unsigned attempt=0;attempt<8;attempt++){
        uint32_t sequence=__atomic_load_n(&g_vr_cam.base_sequence,__ATOMIC_ACQUIRE);
        if(!sequence||(sequence&1))continue;
        for(unsigned i=0;i<12;i++){uint32_t bits=__atomic_load_n((uint32_t *)(void *)&g_vr_cam.base_view[i],__ATOMIC_RELAXED);memcpy(out+i,&bits,4);}
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if(sequence==__atomic_load_n(&g_vr_cam.base_sequence,__ATOMIC_ACQUIRE))return 1;
    }
    return 0;
}
/* The native view-set setter receives x0=view set, w1=index, x2=camera+8,
   x3=projection and x4=extra. All views of the owned gameplay camera need the
   same eye projection: patching only the view-0 caller left auxiliary views
   symmetric (observed in the actual GPU bindings). Only view 0 enters v0ring;
   other callers are rejected by the real camera/projection owner relationship. */
__asm__(".text\n.p2align 4\n.globl _vr_view0_hook\n_vr_view0_hook:\n"
        "  sub x9, x2, #8\n  cbnz w1, 9f\n"
        "  adrp x16, _g_vr_cam@PAGE\n  add x16, x16, _g_vr_cam@PAGEOFF\n"
        "  sub sp, sp, #16\n  str q0, [sp]\n"
        "  ldr w17, [x16, #1200]\n  add w17, w17, #1\n  str w17, [x16, #1200]\n"
        "  and x17, x17, #31\n  add x17, x16, x17, lsl #6\n  add x17, x17, #1216\n"
        "  str x0, [x17]\n  str x9, [x17, #8]\n  ldr q0, [x2]\n  str q0, [x17, #16]\n  ldr q0, [x2, #16]\n  str q0, [x17, #32]\n"
        "  ldr q0, [x2, #32]\n  str q0, [x17, #48]\n"
        "  ldr q0, [sp]\n  add sp, sp, #16\n"
        "9:\n  mov x5, x9\n  adrp x16, _totk_vr_view_set@PAGE\n  add x16, x16, _totk_vr_view_set@PAGEOFF\n  br x16\n");
extern void vr_view0_hook(void);
/* Third-person camera distance (settings panel, also without VR): metres further back (negative: closer), kept in
   TOTK_CAMERA_SETTINGS (the launcher: <data>/camera.txt). Without VR nothing else turns the hook on, so it is switched
   on here with the identity rotation; with VR the VR thread writes the head's rotation every frame. Not checked
   against walls: the game's own camera collision does not see the extra distance. */
static int vr_active(void){const char *c=getenv("TOTK_VR_CONTROL");return c&&*c;}
static void camera_distance_apply(float m){
    g_vr_cam.cam_back=m;
    if(!vr_active()){static const float id[12]={1,0,0,0,0,1,0,0,0,0,1,0};memcpy(g_vr_cam.h,id,sizeof id);__atomic_store_n(&g_vr_cam.on,1,__ATOMIC_RELEASE);}
}
int runtime_camera_distance_cm(void){return g_vr_headlook?(int)lroundf(g_vr_cam.cam_back*100):0;}
int runtime_camera_distance_available(void){return g_vr_headlook!=NULL;}
/* The right stick's up / down is the game's pitch: with the pitch locked to the headset it does nothing in the world (user
   2026-10-29: "手柄 只能左右改变摄像头 不能上下"); in menus and the map (the world camera stops: no hook call for 0.2 s)
   it works as before. runtime/input.c (its weak default returns 0). */
int runtime_vr_stick_pitch_locked(void){
    if(!g_vr_headlook||!__atomic_load_n(&g_vr_cam.level,__ATOMIC_RELAXED))return 0;
    static uint32_t last;static uint64_t at;uint32_t c=__atomic_load_n(&g_vr_cam.calls,__ATOMIC_RELAXED);
    struct timespec ts;clock_gettime(CLOCK_MONOTONIC,&ts);uint64_t now=(uint64_t)ts.tv_sec*1000000000ull+(uint64_t)ts.tv_nsec;
    if(c!=last){last=c;at=now;}
    return now-at<200000000ull;
}
void runtime_camera_distance_set(int cm){
    if(!g_vr_headlook||cm<-500||cm>1000)return;
    camera_distance_apply(cm/100.0f);
    const char *p=getenv("TOTK_CAMERA_SETTINGS");FILE *f=p?fopen(p,"w"):NULL;if(f){fprintf(f,"%d\n",cm);fclose(f);}
    fprintf(stderr,"[totk] camera distance (third person): %+d cm\n",cm);
}
static void camera_distance_load(void){
    const char *p=getenv("TOTK_CAMERA_SETTINGS");FILE *f=p?fopen(p,"r"):NULL;int cm=0;
    if(f){if(fscanf(f,"%d",&cm)!=1||cm<-500||cm>1000)cm=0;fclose(f);}
    if(cm){camera_distance_apply(cm/100.0f);fprintf(stderr,"[totk] camera distance (third person): %+d cm (kept in %s)\n",cm,p);}
}
#include "totk_vr_projection.h"
static void vr_headlook_install(Module *m,const TotkVrSites *s){
    /* zeldaVR: also without VR, for the third-person camera distance (runtime_camera_distance_set) */
    const char *hl=getenv("TOTK_VR_HEADLOOK");
    if(hl&&!strcmp(hl,"0"))return;
    /* The two branches sit in the rewriter's patch area tail (main+file_size up to the data page, executable, never written
       by the rewriter), at its top end: main's own stubs fill it from the bottom up (benchmark camera, LOD, render distance:
       +0..+392 on 2026-10-30, about 6.4 KB free on 1.4.3), so the two only meet when the tail is full, and both check.
       Before: a fixed +256, which main's LOD stubs (+128..+368, the effects page) took over. Main's text padding (+944 / +968
       before 2026-10-29) is taken since main's high-FPS fade fix (+928..+1008, #466). */
    const uint64_t site=s->site,call=s->call,callee=s->callee,data=(m->file_size+0x3fff)&~0x3fffULL,v1=(data-64)&~15ULL,v2=v1+32;
    uint32_t got_site,got_call,got_entry;memcpy(&got_site,m->base+site,4);memcpy(&got_call,m->base+call,4);memcpy(&got_entry,m->base+callee,4);
    uint32_t want_call=0x94000000u|((uint32_t)((int64_t)(callee-call)>>2)&0x3ffffff);
    if(got_site!=s->site_word||got_call!=want_call||got_entry!=s->callee_entry){fprintf(stderr,"[vr] head look: the camera code is not %s's (%08x %08x %08x); off\n",s->name,got_site,got_call,got_entry);return;}
    if(vr_active()){
        if(!s->vtable){fprintf(stderr,"[vr] head look: %s's projection is not mapped (VR needs it); off\n",s->name);return;}
        uint32_t arg,calc;uint64_t type,method;
        memcpy(&arg,m->base+s->arg,4);memcpy(&calc,m->base+s->calc,4);
        memcpy(&type,m->base+s->vtable,8);memcpy(&method,m->base+s->vtable+0x58,8);
        if(arg!=0xaa0303e2||calc!=0xbd409800||type!=(uintptr_t)m->base+s->vtable_type||method!=(uintptr_t)m->base+s->calc)
            runtime_fail("TotK native source projection owner/ABI does not match the verified program");
        for(unsigned i=0;i<4;i++){uint32_t word;memcpy(&word,m->base+s->owners[i].off,4);if(word!=s->owners[i].word)runtime_fail("TotK native camera holder relationship does not match the verified program");}
    }
    if(v1<m->patch_off||v2+24>data){fprintf(stderr,"[vr] head look: no room in main's patch area tail; off\n");return;}
    for(unsigned i=0;i<56;i++)if(m->base[v1+i]){fprintf(stderr,"[vr] head look: patch area tail at +%#llx in use; off\n",(unsigned long long)v1);return;}
    uint32_t c1[4]={0x58000050u /* ldr x16, #8 */,0xd61f0200u /* br x16 */,0,0};uint64_t hook=(uint64_t)(uintptr_t)(s->entry?s->entry:vr_cam_owner_hook);memcpy(&c1[2],&hook,8);
    uint32_t c2[6]={0x58000050u /* ldr x16, #8 */,0xd61f0200u /* br x16 */,0,0,got_entry,aspect_b(v2+20,callee+4)};
    uint64_t v0h=(uint64_t)(uintptr_t)vr_view0_hook;memcpy(&c2[2],&v0h,8);
    uint32_t b1=aspect_b(site,v1),b2=aspect_b(callee,v2);
    if(!b1||!b2||!c2[5]){fprintf(stderr,"[vr] head look: branch out of range; off\n");return;}
    memset(&g_vr_cam,0,sizeof g_vr_cam);g_vr_cam.ret=(uint64_t)(uintptr_t)(s->entry?s->back:m->base+site+4);
    if(s->resume)*s->resume=(uint64_t)(uintptr_t)(m->base+site+4);   /* the version's own return (its entry / back pair) */
    g_vr_cam.callee=(uint64_t)(uintptr_t)(m->base+v2+16); /* original prologue, then original setter+4 */
    memcpy(m->base+v1,c1,sizeof c1);memcpy(m->base+v2,c2,sizeof c2);
    memcpy(m->base+site,&b1,4);memcpy(m->base+callee,&b2,4);
    g_vr_headlook=&g_vr_cam;
    if(s->first_person)runtime_player_init(m);   /* first person: the player's position (world_survey.c) */
    camera_distance_load();
    fprintf(stderr,"[vr] head look: camera hook at main+%#llx, all native views at main+%#llx, branches +%#llx (TOTK_VR_HEADLOOK=0 turns it off)\n",(unsigned long long)site,(unsigned long long)callee,(unsigned long long)v1);
}
#endif
