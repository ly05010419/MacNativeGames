// Shared VR compositor. See totk_vr.h. Flat menus use the room screen; world
// frames use the game's camera hook and either alternating TotK eyes or BotW's
// same-frame native eyes, each carrying its own source projection.
// - Present thread (vr_source_encode): copies the cropped game picture into one of three textures of ours, in the
//   present's own Metal 4 command buffer; the feedback handler publishes it (vr_source_done).
// - VR thread: waits for each new head pose from the streamer (about 72 Hz), renders the newest published picture as a
//   quad at a fixed place in the room into the left and right halves of a shared IOSurface (one view per eye, the
//   headset's own field of view and IPD), waits for the GPU and sends FRAME_READY with that pose's tracking timestamp,
//   so the Quest can match it to the pose and reproject. The game's frame rate does not limit the headset's.
#import "totk_vr.h"
#import "vr_depth_stereo.h"
#include <sys/time.h>   // futimes: the VR activity file
#include <TargetConditionals.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "../runtime/exit_reason.h"   /* every way out says why */

#define VLOG(...) do { fprintf(stderr, "[dm] [nvn-mtl] [vr] " __VA_ARGS__); fputc('\n', stderr); } while (0)

/* Tears of the Kingdom 1.4.3 and its Nintendo Switch 2 Edition (GAME_TOTK2, 1.4.3's code built again) share one VR design:
   one picture for both eyes, each eye drawn again (stereo replay) or by depth, the per-eye render sizes. Nothing here is a
   game address: each program's camera hook and sites are its runtime's (runtime/totk_vr_headlook.h). */
#if defined(TOTK_GAME_V143) || defined(GAME_TOTK2)
#define TOTK_VR_143 1
#endif
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
#define BOTW_VR 1
#endif
#include "../runtime/vr_camera.h"
#include "vr_labo.h"
#include "vr_projection.h"
#include "vr_resolution_policy.h"
#include "vr_labo_frame.h"
#include "../runtime/vr_view_math.h"
vr_cam_state *g_vr_headlook;   // stage 2: set by the 1.4.3 camera hook's install (runtime/game_patches_v143.c)
static pthread_mutex_t g_camera_control_mu=PTHREAD_MUTEX_INITIALIZER;
void vr_camera_control_read(vr_cam_state *out) {
    memset(out,0,sizeof *out);pthread_mutex_lock(&g_camera_control_mu);
    vr_cam_state *s=g_vr_headlook;
    if(s){out->on=__atomic_load_n(&s->on,__ATOMIC_ACQUIRE);out->seq=__atomic_load_n(&s->seq,__ATOMIC_ACQUIRE);
        memcpy(out->h,s->h,sizeof out->h);out->fp_pos=s->fp_pos;out->fp_blend=s->fp_blend;
        memcpy(out->fp_up,s->fp_up,sizeof out->fp_up);out->fp_fwd=s->fp_fwd;out->cam_back=s->cam_back;out->level=s->level;
        memcpy(out->off,s->off,sizeof out->off);}
    pthread_mutex_unlock(&g_camera_control_mu);
}

#if !TARGET_OS_OSX
int vr_enabled(void) { return 0; }
int vr_source_encode(id<MTL4CommandBuffer> cb, id<MTLTexture> src, const int crop[4], uint64_t ticket) { (void)cb; (void)src; (void)crop; (void)ticket; return -1; }
void vr_present_queued(uint64_t ticket) { (void)ticket; }
void vr_source_native_frame(void) {}
int vr_source_encode_stereo(id<MTL4CommandBuffer> cb, id<MTLTexture> src, const float fov[2][4], const float rotation[2][9]) { (void)cb; (void)src; (void)fov; (void)rotation; return -1; }
int vr_source_encode_stereo_menu(id<MTL4CommandBuffer> cb, id<MTLTexture> src, float aspect) { (void)cb; (void)src; (void)aspect; return -1; }
void vr_source_done(int slot, int ok) { (void)slot; (void)ok; }
id<MTLResidencySet> vr_residency(void) { return nil; }
void vr_recenter(void) {}
int vr_wants_camera(void) { return 0; }
void vr_set_deadband(int tenths) { (void)tenths; }
int vr_first_person(void) { return 0; }
void vr_set_first_person(int on) { (void)on; }
void vr_set_eye_cm(int cm) { (void)cm; }
void vr_set_lean_cm(int cm) { (void)cm; }
void vr_set_eye_bone(int on) { (void)on; }
void vr_set_pitch_lock(int on) { (void)on; }
int vr_gamepad(int plain, uint64_t *b, int32_t *lx, int32_t *ly, int32_t *rx, int32_t *ry) { (void)plain; (void)b; (void)lx; (void)ly; (void)rx; (void)ry; return 0; }
int vr_mirror_mode(void) { return 0; }
void vr_set_mirror_mode(int on) { (void)on; }
void vr_mirror_crop(double out[4]) { out[0] = out[1] = 0; out[2] = out[3] = 1; }
double vr_mirror_aspect(void) { return 2; }
int vr_quest_view(void) { return 0; }
void vr_set_quest_view(int on) { (void)on; }
int vr_quest_zoom(void) { return 5; }
int vr_eye_spring_ms(void) { return 0; }
void vr_set_eye_spring_ms(int ms) { (void)ms; }
void vr_set_quest_zoom(int x) { (void)x; }
int vr_6dof(void) { return 0; }
void vr_set_6dof(int on) { (void)on; }
int vr_panel_in_headset(void) { return 0; }
int vr_motion(void) { return 0; }
void vr_set_motion(int on) { (void)on; }
void vr_panel_image(const void *bgra, int w, int h, int stride) { (void)bgra; (void)w; (void)h; (void)stride; }
int vr_snap_ms(void) { return 0; }
void vr_set_snap_ms(int ms) { (void)ms; }
int vr_offset_cm(int axis) { (void)axis; return 0; }
void vr_set_offset_cm(int axis, int cm) { (void)axis; (void)cm; }
int vr_streamer_managed(void) { return 0; }
void vr_resolution(int *w, int *h) { *w = *h = 0; }
void vr_stream_resolution(int *w,int *h) { *w=*h=0; }
int vr_set_resolution(int w, int h) { (void)w; (void)h; return 0; }
void vr_note_camera(const float *cam) { (void)cam; }
void vr_source_projection(const float fov[4],const float rotation[9]){(void)fov;(void)rotation;}
void vr_packet_trace(int packets){(void)packets;}
void vr_head_only_set(int on){(void)on;}
void vr_source_stereo_view(const float view[12]){(void)view;}
int vr_frame_pos(float p[3]) { (void)p; return 0; }
int vr_frame_ring(void) { return -1; }
void vr_frame_match_desc(char *out, size_t n) { if (n) out[0] = 0; }
void vr_stats(char *out, size_t n) { if (n) out[0] = 0; }
int vr_afr(void) { return 0; }
void vr_set_afr(int on) { (void)on; }
int vr_ipd_pct(void) { return 100; }
void vr_set_ipd_pct(int pct) { (void)pct; }
int vr_dstereo(void) { return 0; }
void vr_set_dstereo(int on) { (void)on; }
void vr_residency_swap(id<MTLAllocation> old, id<MTLAllocation> replacement) { (void)old; (void)replacement; }
#else
#import <IOSurface/IOSurface.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include "totk_vr_link.h"
#if __has_include("../../third_party/d2r_gfx/gfx/nvn/fps_overlay.h")
#include "../../third_party/d2r_gfx/gfx/nvn/fps_overlay.h"
#else
#include "../../games/totk/third_party/d2r_gfx/gfx/nvn/fps_overlay.h"
#endif

enum { SRC_SLOTS = 5, IMAGES = 3, SWAPCHAIN_ID = 1 };   // SRC_SLOTS: B1 keeps each eye's newest picture besides the one being written

static struct {
    id<MTLDevice> dev; id<MTLResidencySet> rs; _Atomic int failed;
    // picture copies: written by the present thread, read by the VR thread (g.mu)
    pthread_mutex_t mu;
    id<MTLTexture> src[SRC_SLOTS]; uint64_t seq[SRC_SLOTS], next_seq; int writing[SRC_SLOTS], readers[SRC_SLOTS];
    int src_both[SRC_SLOTS];   // one world picture whose frustum covers both eyes
    uint64_t src_order[SRC_SLOTS],capture_order,ticket_order[64];   // the order of the game's presents (replay order)
    _Atomic int packet_trace;
    struct { int valid; float fov[4],rotation[9]; } frame_projection,ticket_projection[64];
    id<MTLTexture> src_views[SRC_SLOTS][2]; int src_stereo[SRC_SLOTS]; float src_fov[SRC_SLOTS][2][4], src_rotation[SRC_SLOTS][2][9]; int src_oriented[SRC_SLOTS]; float src_menu_aspect[SRC_SLOTS];
    // VR thread
    id<MTLCommandQueue> q; id<MTLRenderPipelineState> ps, ps_linear, ps_hud, ps_arc, ps_pre, ps_ring; id<MTLSamplerState> smp;
    IOSurfaceRef surf[IMAGES]; id<MTLTexture> img[IMAGES]; uint64_t img_frame[IMAGES]; int eye_w, eye_h;
    _Atomic int recenter; float center[3], right[3], up[3];
    float menu_center[3], menu_right[3], menu_up[3], menu_picture_aspect;
    id<MTLTexture> hud[2]; int hud_i, hud_w, hud_h; uint64_t hud_at, hud_frames, hud_copies;   // VR thread
    // stage 2 (head look): the head pose of each rotation handed to the game, by its seq; each picture's seq
    vr_pose hl_pose[64]; uint32_t src_used[SRC_SLOTS]; float hl_ref[4]; int hl_have_ref;
    /* The head rotation h sent to the camera hook, by its seq: a picture rendered with seq k is reprojected for the head's
       turn since k only, not for what the game's own camera did meanwhile (hl_h, head_only below). */
    float hl_h[64][12]; uint32_t hl_hseq[64]; _Atomic uint32_t stereo_seq; _Atomic int head_only_off, packet_delta;
    _Atomic uint64_t native_head_only, native_latest_base;
    float hl_sent[4]; int hl_have_sent; _Atomic uint64_t hl_held;   // the dead band: the rotation the game has, frames it kept
    float fov_tanh, fov_aspect; int fov_on, hud_inside;   // the game's field of view set to the headset's (runtime_aspect_vr)
    _Atomic uint32_t frame_seq; _Atomic uint64_t seq_matched, seq_matched_rot, seq_missed;   // the replayed frame's head-rotation seq
    _Atomic uint32_t ticket_seq[64];   // ... carried by its present ticket to the present thread
    _Atomic uint64_t copies, frames, no_image, no_pose, gpu_errors, encoder_waits;
    // B1 stereo (alternating eyes): the eye each picture was rendered for (0 left, 1 right, -1 not known), by its ticket
    int src_eye[SRC_SLOTS]; _Atomic int frame_eye, ticket_eye[64];   // frame_eye / ticket_eye: eye + 1, 0 not known
    _Atomic uint64_t afr_pairs, afr_mono;   // headset frames drawn with both eyes' own pictures / with one picture
    _Atomic uint64_t native_pairs, native_menu_pairs, native_reprojected, native_uncompensated, native_no_rotation, native_no_owner, native_bad_rotation;
    _Atomic uint64_t native_fov_calibrated,native_fov_uncalibrated;
    _Atomic int frame_native, ticket_native[64];
    _Atomic uint32_t ticket_scene[64]; uint32_t src_scene[SRC_SLOTS];   // the canvas before the HUD (vr_ui_split), by ticket / picture
    _Atomic uint32_t ticket_depth[64]; uint32_t src_dref[SRC_SLOTS];   // depth stereo: the frame's depth copy (vr_depth_stereo.h), by ticket / picture
} g = { .mu = PTHREAD_MUTEX_INITIALIZER, .src_eye = { -1, -1, -1, -1, -1 } };
void vr_packet_trace(int packets){atomic_store(&g.packet_trace,packets>0?packets:0);}
void vr_head_only_set(int on){atomic_store(&g.head_only_off,!on);VLOG("reprojection for the head's turn only: %s",on?"on":"off (the game camera's newest base, as before)");}

int vr_enabled(void) {
    static _Atomic int on = -1;
    if (on < 0) { const char *e = getenv("TOTK_VR_CONTROL"); on = e && *e; }
    return on;
}
id<MTLResidencySet> vr_residency(void) { return g.rs; }
void vr_recenter(void) { atomic_store(&g.recenter, 1); }

static uint64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }

// ---- math (column-major 4x4 as Metal's float4x4) ----
static void qrot(const float q[4], const float v[3], float o[3]) {   // v rotated by the unit quaternion q (xyzw)
    float x = q[0], y = q[1], z = q[2], w = q[3];
    float tx = 2 * (y * v[2] - z * v[1]), ty = 2 * (z * v[0] - x * v[2]), tz = 2 * (x * v[1] - y * v[0]);
    o[0] = v[0] + w * tx + (y * tz - z * ty); o[1] = v[1] + w * ty + (z * tx - x * tz); o[2] = v[2] + w * tz + (x * ty - y * tx);
}
/* clip = P * V * world for an eye at (q, p) with OpenXR field-of-view angles (left, right, up, down). Right-handed view
   space looking down -z; the screen quad is the only thing drawn, so depth is a constant half of w. */
static void eye_matrix(const float q[4], const float p[3], const float fov[4], float m[16]) {
    float r[3][3]; const float ax[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
    for (int i = 0; i < 3; i++) qrot(q, ax[i], r[i]);   // r[i] = world direction of the eye's axis i
    float L = tanf(fov[0]), R = tanf(fov[1]), U = tanf(fov[2]), D = tanf(fov[3]);
    float V[4][4] = {0};   // V[row][col]: view = R^T (world - p)
    for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) V[i][j] = r[i][j]; V[i][3] = -(r[i][0] * p[0] + r[i][1] * p[1] + r[i][2] * p[2]); }
    V[3][3] = 1;
    float P[4][4] = { { 2 / (R - L), 0, (R + L) / (R - L), 0 }, { 0, 2 / (U - D), (U + D) / (U - D), 0 }, { 0, 0, -0.5f, 0 }, { 0, 0, -1, 0 } };
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) {
        float s = 0; for (int k = 0; k < 4; k++) s += P[i][k] * V[k][j];
        m[j * 4 + i] = s;
    }
}

static void place_screen(const vr_pose *head) {
    static float dist = -1, width;
    if (dist < 0) { dist = 2.0f; width = 2.6f; const char *e = getenv("TOTK_VR_SCREEN");   // "<distance>,<width>" in metres
        if (e && sscanf(e, "%f,%f", &dist, &width) == 2 && dist > 0.3f && dist < 50 && width > 0.1f && width < 100) {} else { dist = 2.0f; width = 2.6f; } }
    float fwd[3]; const float nz[3] = { 0, 0, -1 }; qrot(head->q, nz, fwd);
    float l = sqrtf(fwd[0] * fwd[0] + fwd[2] * fwd[2]); if (l < 1e-3f) { fwd[0] = 0; fwd[2] = -1; l = 1; }
    fwd[0] /= l; fwd[2] /= l;   // level: only the head's yaw places the screen
    float height = width * 9.0f / 16.0f;
    g.center[0] = head->p[0] + fwd[0] * dist; g.center[1] = head->p[1]; g.center[2] = head->p[2] + fwd[2] * dist;
    g.right[0] = -fwd[2] * width; g.right[1] = 0; g.right[2] = fwd[0] * width;
    g.up[0] = 0; g.up[1] = height; g.up[2] = 0;
    memcpy(g.menu_center,g.center,sizeof g.center);memcpy(g.menu_right,g.right,sizeof g.right);memcpy(g.menu_up,g.up,sizeof g.up);
    VLOG("screen %.1f m wide, %.1f m ahead (TOTK_VR_SCREEN=<distance>,<width>)", width, dist);
}

// ---- stage 2: head look ----
static void qmul(const float a[4], const float b[4], float o[4]) {   // a * b (xyzw)
    o[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    o[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
    o[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
    o[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
}
/* Hands the head's rotation to the game's camera (vr_camera.h): relative to the yaw the player faced when VR started
   (or at a recenter), so looking straight ahead leaves the game's camera as the stick put it. h = R^T, rows. */
/* First person (user 2026-10-26: "我要 支持第一人称"): the hook puts the camera at the player's eyes (vr_camera.h). The
   player's position field is looked up every second (the actor changes when an area loads). TOTK_VR_FIRST_PERSON=0 /
   flag vr_fp 0 / the settings panel: third person. Eyes TOTK_VR_EYE metres above his feet (1.55; flag vr_eye <cm>),
   TOTK_VR_EYE_FWD metres ahead (0.15), so his head is behind the near plane (0.21 m). */
extern uintptr_t runtime_player_pos_address(void) __attribute__((weak_import));
static _Atomic int g_fp = -1, g_eye_cm = -1;
static int vr_option(const char *name, int def);
static void vr_option_set(const char *name, int value);
int vr_first_person(void) {
    if (atomic_load(&g_fp) < 0) {
        const char *e = getenv("TOTK_VR_FIRST_PERSON");
#if defined(GAME_OOT)
        /* third person by default (user 2026-11-22); the player's choice is kept (option person) */
        atomic_store(&g_fp, e ? !strcmp(e, "1") : vr_option("person", 0) != 0);
#elif defined(BOTW_VR) || defined(TOTK_VR_143)
        atomic_store(&g_fp, e && !strcmp(e, "1"));
#else
        atomic_store(&g_fp, !(e && !strcmp(e, "0")));
#endif
    }
    return atomic_load(&g_fp);
}
void vr_set_first_person(int on) {
    atomic_store(&g_fp, on != 0);
#if defined(GAME_OOT)
    vr_option_set("person", on != 0);
#endif
    VLOG("view: %s", on ? "first person" : "third person");
}
void vr_set_eye_cm(int cm) { atomic_store(&g_eye_cm, cm < 50 ? 50 : cm > 250 ? 250 : cm); VLOG("first person: eyes %d cm above the feet", atomic_load(&g_eye_cm)); }
/* Looking down moves the eyes forward (user 2026-10-29 on the Quest: "头显往下看的时候 自动 往前移动30厘米 这样可以看到 肚子"):
   along where the view points, flattened, up to g_lean_cm when it points 60 degrees or more below the horizon, eased in
   from level. flag vr_lean <cm> / TOTK_VR_LEAN (metres); 0 off. */
#ifndef BOTW_VR
static _Atomic int g_lean_cm = -1;
static _Atomic int g_eye_bone = -1;
void vr_set_eye_bone(int on) { atomic_store(&g_eye_bone, on != 0); VLOG("first person: the eyes %s", on ? "may follow the head bone" : "at the fixed height"); }
void vr_set_lean_cm(int cm) { atomic_store(&g_lean_cm, cm < 0 ? 0 : cm > 100 ? 100 : cm); VLOG("first person: looking down moves the eyes up to %d cm forward", atomic_load(&g_lean_cm)); }
#elif defined(GAME_BOTW2)
void vr_set_eye_bone(int on) { (void)on; } /* Shared flag API; nvn_mtl.m guards on GAME_BOTW. */
void vr_set_lean_cm(int cm) { (void)cm; }
#endif
/* The VR page's switches, one file (TOTK_VR_OPTIONS; the launcher: <data>/vr-options.txt), a "name=value" line each:
   mirror (the Mac window), 6dof (the head's position), snap (snap turning). Read once, written whole on a change. */
static pthread_mutex_t g_opt_mu = PTHREAD_MUTEX_INITIALIZER;
/* Room for every option the VR page has (75 names on 2026-11-27, after the merge of five OOT VR sets; 64 would have dropped the
   last ones set): tests/test_vr_options_room.py counts the names in zeldaVR/gfx and fails when they reach this, or a name is
   longer than 15 characters. A full table is logged, never silent. */
enum { VR_OPT_MAX = 128, VR_OPT_NAME = 16 };
static struct { char name[VR_OPT_NAME]; int value; } g_opt[VR_OPT_MAX]; static int g_opt_n = -1;
static void opt_load_locked(void) {
    if (g_opt_n >= 0) return;
    g_opt_n = 0;
    const char *p = getenv("TOTK_VR_OPTIONS"); FILE *f = p ? fopen(p, "r") : NULL; if (!f) return;
    char line[64];
    while (g_opt_n < VR_OPT_MAX && fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '='); if (!eq || eq == line || eq - line >= VR_OPT_NAME) continue;
        memcpy(g_opt[g_opt_n].name, line, (size_t)(eq - line)); g_opt[g_opt_n].name[eq - line] = 0; g_opt[g_opt_n].value = atoi(eq + 1); g_opt_n++;
    }
    if (g_opt_n == VR_OPT_MAX && fgets(line, sizeof line, f)) fprintf(stderr, "[vr] the VR options file has more than %d lines: the rest are not read\n", VR_OPT_MAX);
    fclose(f);
}
static int vr_option(const char *name, int def) {
    pthread_mutex_lock(&g_opt_mu); opt_load_locked(); int v = def;
    for (int i = 0; i < g_opt_n; i++) if (!strcmp(g_opt[i].name, name)) { v = g_opt[i].value; break; }
    pthread_mutex_unlock(&g_opt_mu); return v;
}
static void vr_option_set(const char *name, int value) {
    pthread_mutex_lock(&g_opt_mu); opt_load_locked(); int i = 0;
    while (i < g_opt_n && strcmp(g_opt[i].name, name)) i++;
    if (i == g_opt_n && g_opt_n < VR_OPT_MAX) { snprintf(g_opt[i].name, sizeof g_opt[i].name, "%s", name); g_opt_n++; }
    else if (i == g_opt_n) { static int said; if (!said++) fprintf(stderr, "[vr] the VR options are full (%d): \"%s\" is not kept\n", VR_OPT_MAX, name); }
    if (i < VR_OPT_MAX) g_opt[i].value = value;
    const char *p = getenv("TOTK_VR_OPTIONS"); FILE *f = p ? fopen(p, "w") : NULL;
    if (f) { for (int j = 0; j < g_opt_n; j++) fprintf(f, "%s=%d\n", g_opt[j].name, g_opt[j].value); fclose(f); }
    pthread_mutex_unlock(&g_opt_mu);
}
/* The head's position (6DoF; "按建议 都做", 2026-10-30, after BotW BetterVR's first person: player + height + the headset's
   own movement): where the head is relative to where it was at the last recenter, in that straight-ahead frame (x right,
   y up, -z forward), turned to the game camera's yaw by offset_update and added to the camera in both views, so leaning
   and crouching move it. The VR page's "头部位置" (option 6dof, off by default since 2026-10-30); flag vr_6dof. */
#if !defined(BOTW_VR) && !defined(TOTK_VR_143)
static float g_hl_pos[3], g_hl_pos_ref[3]; static int g_hl_pos_have;
#endif
/* The settings panel in the headset: off by default (user 2026-10-30: "先 关闭 设置在 vr里的效果"); option panel=1 shows it. */
int vr_panel_in_headset(void) { return vr_option("panel", 0) != 0; }
/* Stereo by alternating eyes (B1, user 2026-11-02: "开始 b1"): the VR page's "立体（左右眼轮流渲染）" (option afr, off by
   default): the camera hook renders the game's frames for the left and the right eye in turn (vr_camera.h eye_half), and
   each eye is shown its own newest picture, so both eyes see what the game really drew from where they are; each eye
   is refreshed at half the game's frame rate, and moving puts the eyes a frame apart (the user on the Quest: stereo,
   but sickening on the move), so it is off by default. The depth-reprojected stereo tried before it (A: weak, edges
   broken) was removed (user 2026-11-02: "删除 a 方案 只保留 b1，默认不开"). */
int vr_afr(void) {
#if defined(BOTW_VR) || defined(TOTK_VR_143)
    return 0; /* Both eyes of the same game frame; never alternate the camera. */
#else
    return vr_option("afr", 0);
#endif
}
/* B1's eye distance in percent of the headset's IPD (user 2026-11-02: "先加两眼间距调小（例如 30%–100%）我试一试"):
   less stereo, and nearer things (Link's own bow and shield in first person) part less between the eyes; then "能改成
   30-200吗？": above 100 the world looks smaller and deeper. Option ipd_pct, 30..200, 100 by default. */
int vr_ipd_pct(void) { int v = vr_option("ipd_pct", 100); return v < 30 ? 30 : v > 200 ? 200 : v; }
void vr_set_ipd_pct(int pct) { pct = pct < 30 ? 30 : pct > 200 ? 200 : pct; vr_option_set("ipd_pct", pct); VLOG("stereo: the eyes %d%% of the headset's distance apart", pct); }
/* Depth-reprojected stereo (vr_depth_stereo.m; Ocarina of Time, user 2026-11-22: "转头时才显得拉伸，那就是缺立体"):
   each eye's picture made from the game's one picture and its scene depth. Option dstereo, off by default (the user
   on the Quest after quest05: "还是不行"; an unfinished candidate stays off until it is right); flag vr_dstereo 0/1.
   Only where a game hands its scene depth over (OOT, TotK 1.4.3); alternating eyes (afr) takes precedence.
   TOTK_VR_DSTEREO=1 starts with it on; key U and the flag switch it for this session only (user 2026-11-22: "键盘i建
   可以切换 对比"), so a comparison never changes the saved option. */
static _Atomic int g_dstereo = -1;
int vr_dstereo(void) {
#if defined(GAME_OOT) || defined(TOTK_VR_143)
    int v = atomic_load_explicit(&g_dstereo, memory_order_relaxed);
    if (v < 0) { const char *e = getenv("TOTK_VR_DSTEREO"); v = e ? atoi(e) != 0 : vr_option("dstereo", 0) != 0; atomic_store(&g_dstereo, v); }
    return v;
#else
    return 0;
#endif
}
void vr_set_dstereo(int on) { atomic_store(&g_dstereo, on != 0); VLOG("stereo from the scene depth: %s", on ? "on" : "off (one picture for both eyes)"); }
#if !defined(BOTW_VR) && !defined(TOTK_VR_143)
void vr_set_afr(int on) { vr_option_set("afr", on != 0); VLOG("stereo by alternating eyes: %s", on ? "on (the game renders each eye in turn)" : "off (one camera for both eyes)"); }
#elif defined(TOTK_VR_143) || defined(GAME_BOTW2)
void vr_set_afr(int on) { (void)on; } /* Shared flag API; legacy execution is absent. */
#endif
#if defined(BOTW_VR) || defined(TOTK_VR_143)
int vr_6dof(void) { return 0; }
void vr_set_6dof(int on) { (void)on; }
#else
int vr_6dof(void) { return vr_option("6dof", 0); }   // off by default (user 2026-10-30: "默认 头部位置 关")
void vr_set_6dof(int on) { vr_option_set("6dof", on != 0); VLOG("the head's position: %s", on ? "moves the camera (6DoF)" : "not used"); }
#endif
/* Snap turning (comfort, as BetterVR / UEVR; "按建议 都做", 2026-10-30): the game's camera has no "turn by 30 degrees", so a
   right-stick flick past 70% sends the stick fully that way for snap ms (the VR page; option "snap", 0 = smooth turning
   as before) while the headset stays dark (g_blank_until), then nothing until the stick is back near the centre. */
static _Atomic uint64_t g_blank_until;
#ifdef GAME_OOT
enum { VR_SNAP_DEFAULT = 200 };   /* snap turning in first person, 30 degrees a step */
#else
enum { VR_SNAP_DEFAULT = 0 };
#endif
int vr_snap_ms(void) { int v = vr_option("snap", VR_SNAP_DEFAULT); return v < 0 ? 0 : v > 600 ? 600 : v; }
void vr_set_snap_ms(int ms) { vr_option_set("snap", ms < 0 ? 0 : ms > 600 ? 600 : ms); VLOG("turning: %s (%d ms a step)", ms > 0 ? "snap" : "smooth", ms); }
/* The game's vibration on the Quest controllers ("按建议 都做", 2026-10-30): runtime/hid_feedback.c hands each value it
   gets (side 0 left, 1 right; the stronger of the low / high band) to runtime_vr_haptic. Sent for 80 ms, again when it
   changes or every 50 ms while it lasts, once with 0 when it stops. TOTK_VR_HAPTIC=0: not sent. */
static _Atomic int g_link_up;   // (defined with the VR thread below)
static void vr_haptic(int side, float amp, float freq) {
    static int on = -1; if (on < 0) { const char *e = getenv("TOTK_VR_HAPTIC"); on = !(e && !strcmp(e, "0")); }
    if (!on || side < 0 || side > 1 || !atomic_load(&g_link_up)) return;
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static float last[2]; static uint64_t sent[2];
    amp = amp == amp ? fmaxf(0, fminf(1, amp)) : 0; if (!(freq > 0 && freq < 2000)) freq = 160;
    const uint64_t now = now_ns();
    pthread_mutex_lock(&mu);
    int send = amp > 0.02f ? (fabsf(amp - last[side]) > 0.05f || now - sent[side] > 50000000ull) : last[side] > 0.02f;
    if (send) { last[side] = amp; sent[side] = now; }
    pthread_mutex_unlock(&mu);
    if (send) vr_link_send_haptic(side, amp > 0.02f ? 80000000ull : 0, freq, amp > 0.02f ? amp : 0);
}
/* The Quest 3 controllers as the game's controller (user 2026-10-29: "支持 quest3 手柄"; the scheme after BotW BetterVR's
   Touch bindings, "按建议 都做", 2026-10-30): their inputs come over the link (vr_link_controls), runtime/gamepad.m merges
   them like the touch screen and the mouse (runtime_vr_pad). Short / long presses give the Touch's 11 buttons the
   Switch's 16. In the world (the camera hook ran in the last 0.2 s):
     right A    tap: A (talk, pick up)      hold: B (run)
     right B    X (jump)
     left X     tap: B (cancel, let go)     hold 0.6 s: the settings panel (runtime_settings_toggle)
     left Y     L (abilities; held: the ability wheel)
     right trigger Y (attack)   left trigger ZL (shield, lock on)   right grip ZR (bow)   left grip R (throw)
     left stick click   tap: L3 (crouch)    hold: R3 (scope)
     right stick click  tap: + (menu)       hold: - (map)
     both stick clicks  recentre (straight ahead and the 6DoF origin)
     left menu  held with the right stick: the d-pad (the stick's direction; the camera does not turn meanwhile);
                tapped alone: d-pad down (whistle)
   In menus and the map, by name: A B X Y, triggers ZL / ZR, grips L / R, stick clicks L3 / R3, left menu +.
   Switch button bits: A 0, B 1, X 2, Y 3, L3 4, R3 5, L 6, R 7, ZL 8, ZR 9, + 10, - 11, left 12, up 13, right 14, down 15.
   TOTK_VR_PAD=0: not used. */
enum { SW_A = 0, SW_B, SW_X, SW_Y, SW_L3, SW_R3, SW_L, SW_R, SW_ZL, SW_ZR, SW_PLUS, SW_MINUS, SW_LEFT, SW_UP, SW_RIGHT, SW_DOWN };
typedef struct { uint64_t down_at; int held_long; uint64_t pulse_until; uint64_t pulse_bits; } press_state;
/* One button's short / long press: on a release before long_ns, short_bits for 120 ms; held past long_ns, long_bits while
   held (or for 120 ms once when long_pulse). Returns the bits to set now. */
static uint64_t press(press_state *p, int down, uint64_t now, uint64_t long_ns, uint64_t short_bits, uint64_t long_bits, int long_pulse) {
    uint64_t out = 0;
    if (down) {
        if (!p->down_at) { p->down_at = now; p->held_long = 0; }
        if (now - p->down_at >= long_ns) {
            if (!p->held_long && long_pulse) { p->pulse_bits = long_bits; p->pulse_until = now + 120000000ull; }
            p->held_long = 1;
            if (!long_pulse) out |= long_bits;
        }
    } else if (p->down_at) {
        if (!p->held_long && short_bits) { p->pulse_bits = short_bits; p->pulse_until = now + 120000000ull; }
        p->down_at = 0;
    }
    if (now < p->pulse_until) out |= p->pulse_bits;
    return out;
}
static _Atomic int g_link_up;   // (defined with the VR thread below)
static int latest_slot(void);
#ifdef TOTK_VR_143
static int latest_picture(void);
#endif
static int world_camera_running(uint64_t now) {   // the camera hook counts its calls (vr_cam_state.calls)
#ifdef TOTK_VR_143
    (void)now;
    pthread_mutex_lock(&g.mu);
    int slot=latest_picture(),world=slot>=0&&(g.src_both[slot]||g.src_stereo[slot]==VR_NATIVE_WORLD);   /* the newest picture is the world's (one picture for both eyes) */
    pthread_mutex_unlock(&g.mu);
    return world;
#elif defined(BOTW_VR)
    (void)now;
    pthread_mutex_lock(&g.mu);
    int slot=latest_slot(),world=slot>=0&&g.src_stereo[slot]==VR_NATIVE_WORLD;
    pthread_mutex_unlock(&g.mu);
    return world;
#else
    vr_cam_state *s = g_vr_headlook; if (!s) return 0;
    static _Atomic uint32_t last; static _Atomic uint64_t at;
    uint32_t c = __atomic_load_n(&s->calls, __ATOMIC_RELAXED);
    if (c != atomic_load(&last)) { atomic_store(&last, c); atomic_store(&at, now); }
    return now - atomic_load(&at) < 200000000ull;
#endif
}
/* Motion controls (user 2026-10-30: "做体感操作"): gestures become the game's buttons; Link's arms do not follow the hands
   (that is BotW BetterVR's thousands of hours of skeleton work). Positions are taken relative to the head, in its level
   frame (forward, right, up; metres), from the controllers' poses over the link (vr_link_hands, the head's space):
     swing      the right hand faster than 2.2 m/s (not while drawing the bow): attack (Y), at most every 0.3 s
     shield     the left hand raised in front of the face: guard (ZL)
     bow        the left hand reaching forward and the right hand at the face: the right trigger draws (ZR) instead of attacking
     whistle    both hands at the mouth with both grips: d-pad down
     shoulders  a hand over its shoulder (behind the head) with its grip: d-pad right (weapons) / left (shields), a short
                buzz when the hand gets there
   The VR page's "体感操作" (option motion, on by default). */
typedef struct { int bow, shield, swing, slot_l, slot_r, whistle; } gesture_state;
int vr_motion(void) { return vr_option("motion", 1); }
void vr_set_motion(int on) { vr_option_set("motion", on != 0); VLOG("motion controls: %s", on ? "on" : "off"); }
static void gestures(uint64_t now, const vr_controls *c, gesture_state *gs) {
    memset(gs, 0, sizeof *gs);
    static uint64_t swing_at, shield_since; static int was_slot[2];
    if (!vr_motion()) return;
    vr_hand h[2]; vr_link_hands(h); vr_pose hp;
    if (!vr_link_pose(&hp) || !h[0].have || !h[1].have) return;
    float f[3]; const float nz[3] = { 0, 0, -1 }; qrot(hp.q, nz, f);
    float fl = sqrtf(f[0] * f[0] + f[2] * f[2]); if (fl < 1e-3f) return;
    const float fx = f[0] / fl, fz = f[2] / fl, rx = -fz, rz = fx;   // level forward and right
    float lf[2], lr[2], lu[2], mouth[2], head[2];
    for (int i = 0; i < 2; i++) {
        const float d[3] = { h[i].p[0] - hp.p[0], h[i].p[1] - hp.p[1], h[i].p[2] - hp.p[2] };
        lf[i] = d[0] * fx + d[2] * fz; lr[i] = d[0] * rx + d[2] * rz; lu[i] = d[1];
        const float m[3] = { lf[i] - 0.08f, lr[i], lu[i] + 0.08f };   // the mouth: 8 cm in front of and below the head's centre
        mouth[i] = sqrtf(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
        head[i] = sqrtf(lf[i] * lf[i] + lr[i] * lr[i] + lu[i] * lu[i]);
    }
    gs->bow = lf[0] > 0.35f && head[1] < 0.30f;
    gs->whistle = mouth[0] < 0.22f && mouth[1] < 0.22f;
    /* raised to the face, not where hands rest while playing with the sticks (chest and waist, 0.4-0.6 m below the head) */
    const int shield = !gs->bow && lf[0] > 0.25f && lu[0] > -0.30f && lu[0] < 0.15f && fabsf(lr[0]) < 0.40f;
    if (shield) { if (!shield_since) shield_since = now; gs->shield = now - shield_since > 100000000ull; } else shield_since = 0;
    const float speed = sqrtf(h[1].v[0] * h[1].v[0] + h[1].v[1] * h[1].v[1] + h[1].v[2] * h[1].v[2]);
    if (!gs->bow && speed > 2.2f && now - swing_at > 300000000ull && !(c->rgrip > 0.5f)) { swing_at = now; }
    {   /* each fast movement of the right hand and what it gave (2026-11-19, Breath of the Wild: "挥剑没反应") */
        static float peak; static uint64_t peak_at;
        if (speed > 1.0f) { if (speed > peak) peak = speed; peak_at = now; }
        else if (peak > 0 && now - peak_at > 150000000ull) {
            VLOG("swing: right hand %.1f m/s (needs %.1f)%s%s", peak, 2.2f, gs->bow ? ", bow pose" : "", c->rgrip > 0.5f ? ", right grip held" : "");
            peak = 0; }
    }
    gs->swing = now - swing_at < 120000000ull;
    gs->slot_r = lf[1] < 0.0f && lu[1] > -0.30f && lr[1] > 0.0f;
    gs->slot_l = lf[0] < 0.0f && lu[0] > -0.30f && lr[0] < 0.0f;
    const int slot[2] = { gs->slot_l, gs->slot_r };
    for (int i = 0; i < 2; i++) { if (slot[i] && !was_slot[i]) vr_link_send_haptic(i, 30000000ull, 200, 0.4f); was_slot[i] = slot[i]; }   // a buzz on reaching a shoulder
}
#ifdef GAME_OOT
/* Ocarina of Time has its own layout (oot_vr_pad.h): the game's buttons by name, the left stick's click as a shift, the
   right stick turning the view in first person. */
#include "../runtime/oot_vr_pad.h"
#include "../runtime/oot_vr_gesture.h"
#include "../runtime/oot_vr_bow.h"
#include "../runtime/oot_vr_comfort.h"
#include "../runtime/oot_vr_stature.h"
/* First person's eyes, legs, grips and what Link wears (rows 6, 12, 32, 34-37 of vr.md, after HookshotVR's notes; facts only):
   the adult eye height (cm; child Link's is x 125/160, oot_vr_stature.h; 0 Auto), the crawl spaces (on, as before; their eye
   height, 0 = the game's own), the arms taking the game's crawl pose, the game's own grip on what a hand holds, the legs stepping
   the way Link goes, what he wears on the arms carried by the VR arms (on: it only shows what he wears), and the rest of what
   he wears left out of first person. Defaults (merge 2026-11-27, the user's rule: nothing that changes how the game plays now is
   on until verified in the game): eye_cm 0 (Auto, the heights first person has had; the author's 160), crawl_pose, held_grip,
   legs, worn off (the author's on), crawl and wear on. */
int vr_oot_eye_cm(void) { const int v = vr_option("eye_cm", OOT_EYE_AUTO); return v <= OOT_EYE_AUTO ? OOT_EYE_AUTO : oot_eye_cm_clamp(v); }
void vr_oot_set_eye_cm(int cm) { vr_option_set("eye_cm", cm <= OOT_EYE_AUTO ? OOT_EYE_AUTO : oot_eye_cm_clamp(cm));
    if (!vr_oot_eye_cm()) VLOG("first person: the eyes at the automatic heights (adult 1.55 m, child 1.00 m)");
    else VLOG("first person: an adult's eyes %d cm up, a child's %d", vr_oot_eye_cm(), (int)(vr_oot_eye_cm() * 125 / 160)); }
int vr_oot_crawl_pose(void) { return vr_option("crawl_pose", 0) != 0; }
void vr_oot_set_crawl_pose(int on) { vr_option_set("crawl_pose", on != 0); VLOG("crawl spaces: the arms %s", on ? "take the game's crawl pose" : "follow the controllers"); }
int vr_oot_crawl(void) { return vr_option("crawl", 1) != 0; }
void vr_oot_set_crawl(int on) { vr_option_set("crawl", on != 0); VLOG("crawl spaces: %s", on ? "the eyes come down" : "the eyes stay up"); }
int vr_oot_crawl_cm(void) { return oot_crawl_cm_clamp(vr_option("crawl_cm", 0)); }
void vr_oot_set_crawl_cm(int cm) { vr_option_set("crawl_cm", oot_crawl_cm_clamp(cm)); VLOG("crawl eye height: %s%d", vr_oot_crawl_cm() ? "" : "the game's (0)", vr_oot_crawl_cm()); }
int vr_oot_held_grip(void) { return vr_option("held_grip", 0) != 0; }
void vr_oot_set_held_grip(int on) { vr_option_set("held_grip", on != 0); VLOG("held things: %s", on ? "the game's own grip" : "the buttons' fist"); }
int vr_oot_legs(void) { return vr_option("legs", 0) != 0; }
void vr_oot_set_legs(int on) { vr_option_set("legs", on != 0); VLOG("first person legs: %s", on ? "stepping the way Link goes" : "not drawn"); }
int vr_oot_wear(void) { return vr_option("wear", 1) != 0; }
void vr_oot_set_wear(int on) { vr_option_set("wear", on != 0); VLOG("tunics, gauntlets and the bracelet: %s", on ? "on the VR arms" : "as the game poses them"); }
int vr_oot_worn(void) { return vr_option("worn", 0) != 0; }
void vr_oot_set_worn(int on) { vr_option_set("worn", on != 0); VLOG("bags, boots and masks in first person: %s", on ? "left out" : "drawn"); }
static _Atomic uint32_t g_oot_crawl_amount;   /* how far into a crawl the eyes are (0..1), float bits: the arms take the crawl pose */
/* For the arms and legs (oot_vr_arms.inc): 0 unless the VR page's crawl_pose is on. */
float vr_oot_crawl_amount(void) { if (!vr_oot_crawl_pose()) return 0; const uint32_t b = atomic_load(&g_oot_crawl_amount); float f; memcpy(&f, &b, 4); return f >= 0 && f <= 1 ? f : 0; }
static void oot_comfort_note(float push, float turned);   /* oot_vr_wrist_draw.h */
static int oot_wheel_is_open(void);                        /* oot_vr_wheel_draw.h: the item wheel */
static void oot_wheel_toggle(int world, int gear);
static void oot_wheel_close(const char *why);
static void oot_wheel_stick(float x, float y);
static int oot_vrmenu_pad(uint64_t now, const vr_controls *c);   /* oot_vr_menu_draw.h: the VR menu holds the controllers */
static void oot_vrmenu_grips(vr_controls *c);                  /* ... and a grip that drags the big screen */
static void oot_ocarina_pad(uint64_t now, const vr_controls *c, int lefty, oot_pad_out *o);   /* oot_vr_scene_draw.h: the ocarina in the hands */
extern int runtime_oot_vr_scene_flat(void) __attribute__((weak_import));                   /* games/oot/runtime/oot_vr_scene.h */
extern float runtime_oot_vr_crawl(void) __attribute__((weak_import));   /* the game's view height while Link crawls, 0 when he does not */
extern float runtime_oot_vr_game_fov_deg(void) __attribute__((weak_import));
/* Link's body in first person (option body): 0 his arms, 1 nothing, 2 the whole body (his shadow always stays). */
int vr_oot_body_mode(void) { const int v = vr_option("body", 0); return v < 0 || v > 2 ? 0 : v; }
void vr_oot_set_body_mode(int m) { vr_option_set("body", m < 0 || m > 2 ? 0 : m); VLOG("first person body: %s", m == 1 ? "hidden" : m == 2 ? "whole" : "arms"); }
/* The player's arm, shoulder to wrist (option arm_cm, 30..80, 55 by default): it sets how far a metre of hand movement goes on
   Link's shorter arm. The hand's tilt about the controller's side axis (option hand_tilt, degrees, -60..60). */
int vr_oot_arm_cm(void) { const int v = vr_option("arm_cm", 55); return v < 30 ? 30 : v > 80 ? 80 : v; }
void vr_oot_set_arm_cm(int cm) { vr_option_set("arm_cm", cm < 30 ? 30 : cm > 80 ? 80 : cm); VLOG("the player's arm: %d cm", cm); }
int vr_oot_hand_tilt(void) { const int v = vr_option("hand_tilt", 0); return v < -60 ? -60 : v > 60 ? 60 : v; }
void vr_oot_set_hand_tilt(int deg) { vr_option_set("hand_tilt", deg < -60 ? -60 : deg > 60 ? 60 : deg); VLOG("the hand's tilt: %d degrees", deg); }
#include "oot_vr_wristcal_opts.h"   /* the wrist calibration, its six fine-tunes and vr_oot_hands, the one hand reader (vr.md row 31) */
/* The sword's hits (option blade, on by default; the user, 2026-11-23: "只要 模型剑 碰到怪物 就算击中"): 1 the blade the player
   swings hits what it passes through, with no button and none of Link's attack animations (games/oot/runtime/oot_vr_sword.h);
   0 a swing presses the attack button as before. How fast (tenths of m/s) and how far one way (cm) the blade must go to
   count as a swing: options swing_speed and swing_arc. */
int vr_oot_blade(void) { const char *e = getenv("TOTK_VR_BLADE"); return e ? !strcmp(e, "1") : vr_option("blade", 1) != 0; }
void vr_oot_set_blade(int on) { vr_option_set("blade", on != 0); VLOG("the sword's hits: %s", on ? "where the blade goes" : "the attack button on a swing"); }
int vr_oot_swing_speed(void) { const int v = vr_option("swing_speed", 26); return v < 10 ? 10 : v > 60 ? 60 : v; }
void vr_oot_set_swing_speed(int v) { vr_option_set("swing_speed", v < 10 ? 10 : v > 60 ? 60 : v); VLOG("a swing: the blade at %.1f m/s or more", (double)vr_oot_swing_speed() / 10); }
int vr_oot_swing_arc(void) { const int v = vr_option("swing_arc", 25); return v < 10 ? 10 : v > 60 ? 60 : v; }
void vr_oot_set_swing_arc(int v) { vr_option_set("swing_arc", v < 10 ? 10 : v > 60 ? 60 : v); VLOG("a swing: the blade goes %d cm one way or more", vr_oot_swing_arc()); }
extern int runtime_oot_vr_blade_fresh(void) __attribute__((weak_import));   /* the blade's place reached the game these last frames */
static _Atomic int g_oot_holding;   /* the sword is out, or something is carried: the fingers stop around it */
int vr_oot_holding(void) { return atomic_load(&g_oot_holding); }
static _Atomic int g_oot_aiming;    /* the game is aiming the slingshot or the bow (its own narrower view) */
int vr_oot_aiming(void) { return atomic_load(&g_oot_aiming); }
int vr_oot_left_handed(void) { const char *e = getenv("TOTK_VR_LEFTY"); return e ? !strcmp(e, "1") : vr_option("lefty", 0) != 0; }   /* the environment: a test run, the player's setting untouched */
void vr_oot_set_left_handed(int on) { vr_option_set("lefty", on != 0); VLOG("the sword hand: %s", on ? "left" : "right"); }
/* The hands in the head's level frame for the gestures, and in the recentred frame the game's aim looks along for the bow.
   Left-handed: the hands change places and the sides mirror, so the same gestures hold for the other hand. */
static int oot_hands(const vr_controls *c, int lefty, oot_hand out[2], float aim[2][3]) {
    vr_hand h[2]; vr_oot_hands(h); vr_pose hp;
    if (!vr_link_pose(&hp) || !h[0].have || !h[1].have) return 0;
    float f[3]; const float nz[3] = { 0, 0, -1 }; qrot(hp.q, nz, f);
    const float fl = sqrtf(f[0] * f[0] + f[2] * f[2]); if (fl < 1e-3f) return 0;
    const float fx = f[0] / fl, fz = f[2] / fl, rx = -fz, rz = fx;
    const float ref[4] = { g.hl_ref[0], g.hl_ref[1], g.hl_ref[2], g.hl_ref[3] }, inv[4] = { -ref[0], -ref[1], -ref[2], ref[3] };
    for (int i = 0; i < 2; i++) {
        const int k = lefty ? 1 - i : i;
        const float d[3] = { h[k].p[0] - hp.p[0], h[k].p[1] - hp.p[1], h[k].p[2] - hp.p[2] };
        oot_hand *o = &out[i]; memset(o, 0, sizeof *o); o->have = 1;
        o->f = d[0] * fx + d[2] * fz; o->r = (d[0] * rx + d[2] * rz) * (lefty ? -1 : 1); o->u = d[1];
        memcpy(o->v, h[k].v, sizeof o->v);
        o->vf = h[k].v[0] * fx + h[k].v[2] * fz; o->vr = (h[k].v[0] * rx + h[k].v[2] * rz) * (lefty ? -1 : 1);
        o->grip = k ? c->rgrip : c->lgrip;
        const float tip0[3] = { 0, 0, -0.30f }; float t[3]; qrot(h[k].q, tip0, t);   /* the sword's tip, 30 cm along the controller */
        const float w[3] = { h[k].w[1] * t[2] - h[k].w[2] * t[1], h[k].w[2] * t[0] - h[k].w[0] * t[2], h[k].w[0] * t[1] - h[k].w[1] * t[0] };
        const float vt[3] = { h[k].v[0] + w[0], h[k].v[1] + w[1], h[k].v[2] + w[2] };
        o->tip_speed = sqrtf(vt[0] * vt[0] + vt[1] * vt[1] + vt[2] * vt[2]);
        qrot(inv, d, aim[i]);
    }
    return 1;
}
extern int runtime_oot_vr_fp_active(void) __attribute__((weak_import));
extern float runtime_oot_vr_move_turn(void) __attribute__((weak_import));
extern void runtime_oot_vr_yaw_add(float radians) __attribute__((weak_import));
extern int runtime_oot_vr_child(void) __attribute__((weak_import));
extern int runtime_oot_vr_in_event(void) __attribute__((weak_import));
extern int runtime_oot_vr_aiming(void) __attribute__((weak_import));      /* Link's state says he aims the slingshot or the bow */
extern int runtime_oot_vr_two_hands_held(void) __attribute__((weak_import));   /* a bow or slingshot is in the player's two hands */
static _Atomic int g_oot_big_screen;   /* the left-stick shift + Menu: the big screen instead of the head view */
static int g_oot_win_par_on;           /* the VR thread: the window's parallax has the camera control (oot_vr_winpar_draw.h) */
static _Atomic int g_oot_locked_on;    /* the pad's thread: ZL (lock-on, the shield) goes to the game: no wrist panel then */
#include "oot_vr_gear_options.h"   /* the sword and the shield in the hands (vr.md rows 42-53) */
int vr_oot_big_screen(void) { return atomic_load(&g_oot_big_screen); }
static float oot_snap_degrees(void) { const int ms = vr_snap_ms(); return ms <= 0 ? 0 : ms <= 120 ? 20 : ms <= 200 ? 30 : 45; }
/* Smooth turning's speed, degrees a second at the stick's full push (the VR page; option "turn_speed", 120 as before; HookshotVR
   offers four speeds too). */
int vr_oot_turn_speed(void) { const int v = vr_option("turn_speed", 120); return v < 30 ? 30 : v > 360 ? 360 : v; }
void vr_oot_set_turn_speed(int dps) { vr_option_set("turn_speed", dps < 30 ? 30 : dps > 360 ? 360 : dps); VLOG("smooth turning: %d degrees a second", dps); }
/* First person: the right stick pushed up jumps (option "stick_jump", on: HookshotVR has it built in). */
int vr_oot_stick_jump(void) { return vr_option("stick_jump", 1) != 0; }
/* First person: a left stick click opens the game's own quick select (option quick_select, off: the click is L3 as before). */
int vr_oot_quick_select(void) { return vr_option("quick_select", 0) != 0; }
void vr_oot_set_quick_select(int on) { vr_option_set("quick_select", on != 0); VLOG("a left stick click: %s", on ? "the game's quick select" : "L3"); }
void vr_oot_set_stick_jump(int on) { vr_option_set("stick_jump", on != 0); VLOG("the right stick's jump: %s", on ? "on" : "off"); }
/* First person, which way the left stick walks: 1 where the head looks (as before), 0 where the body faces (the heading the
   right stick turns), the head's own turn left out (option "move_head"; games/oot/runtime/oot_vr.h runtime_oot_vr_move_turn). */
int vr_oot_move_head(void) { return vr_option("move_head", 1) != 0; }
/* "flag vr_opt_<name> <value>": a VR page option set by its name, as the page sets it (test runs). */
void vr_option_set_named(const char *option, int value) { if (option && *option) { vr_option_set(option, value); VLOG("[flag] option %s = %d", option, value); } }
/* Model detail distance (games/oot/runtime/oot_vr.h oot_vr_detail_ref): 0 the game's own, 1 70 degrees, 2 35, 3 25, 4 off. */
int vr_oot_detail(void) { const int v = vr_option("detail", 0); return v < 0 ? 0 : v > 4 ? 4 : v; }
void vr_oot_set_detail(int v) { vr_option_set("detail", v < 0 ? 0 : v > 4 ? 4 : v); VLOG("model detail distance: preset %d", vr_oot_detail()); }
/* Detail by the true distance to the eyes, not the depth along the view (vr.md row 18; games/oot/runtime/oot_vr_lod_true.h). Off by default. */
int vr_oot_lod_true(void) { return vr_option("lod_true", 0) != 0; }
void vr_oot_set_lod_true(int on) { vr_option_set("lod_true", on != 0); VLOG("model detail: by %s", on ? "the distance to the eyes" : "the depth along the view"); }
/* How wide the game's HUD panel looks (degrees, 70 as before) and the big screen of title, menus and cutscenes (110 as before). */
int vr_oot_hud_deg(void) { const int v = vr_option("hud_deg", 70); return v < 30 ? 30 : v > 100 ? 100 : v; }
void vr_oot_set_hud_deg(int v) { vr_option_set("hud_deg", v < 30 ? 30 : v > 100 ? 100 : v); VLOG("the HUD panel: %d degrees wide", vr_oot_hud_deg()); }
int vr_oot_screen_deg(void) { const int v = vr_option("screen_deg", 110); return v < 60 ? 60 : v > 160 ? 160 : v; }
void vr_oot_set_screen_deg(int v) { vr_option_set("screen_deg", v < 60 ? 60 : v > 160 ? 160 : v); VLOG("the big screen: %d degrees wide", vr_oot_screen_deg()); }
void vr_oot_set_move_head(int on) { vr_option_set("move_head", on != 0); VLOG("first person walks %s", on ? "where the head looks" : "where the body faces"); }
extern int vr_oot_weapon_in_hand(void) __attribute__((weak));   /* oot_vr_props.inc: the game has a weapon in his hand */
extern void runtime_oot_vr_put_away(void) __attribute__((weak_import));   /* games/oot/runtime/oot_vr_putaway.h */
extern int runtime_oot_vr_hooks_on(void) __attribute__((weak_import));
/* Letting the sword go puts it away by the game's own call (option putaway_call, on; off: X as before). */
int vr_oot_putaway_call(void) { const char *e = getenv("TOTK_VR_PUTAWAY_CALL"); return e ? *e != '0' : vr_option("putaway_call", 1) != 0; }
#include "oot_vr_bow_ctl.h"
/* The items held in the hands (vr.md rows 63-67; games/oot/runtime/oot_vr_hand_items.h), first person only. HookshotVR has each on
   (vr/menu/vr_options.inc: vr_hook_hands, vr_boomerang_hands, vr_bottle_hands, vr_bomb_hands, vr_bomb_flowers all 1); ours are off
   since the merge of 2026-11-27 (the user's rule: what takes over the grips, triggers or the game's own actions waits until it is
   verified in the game). Their settings (the boomerang's aim, the bombs' throw, strength, pull, reach and cone) keep the author's. */
int vr_oot_hookshot_hands(void) { return vr_option("hook_hands", 0) != 0; }
void vr_oot_set_hookshot_hands(int on) { vr_option_set("hook_hands", on != 0); VLOG("the hookshot in the hand: %s", on ? "on" : "off"); }
int vr_oot_boomerang_hands(void) { return vr_option("boom_hands", 0) != 0; }
void vr_oot_set_boomerang_hands(int on) { vr_option_set("boom_hands", on != 0); VLOG("the boomerang in the hand: %s", on ? "on" : "off"); }
/* 0 the boomerang hand aims, 1 the empty hand, 2 the headset (HookshotVR's vr_boomerang_throw, 0) */
int vr_oot_boomerang_throw(void) { const int v = vr_option("boom_throw", 0); return v < 0 || v > 2 ? 0 : v; }
void vr_oot_set_boomerang_throw(int v) { vr_option_set("boom_throw", v < 0 || v > 2 ? 0 : v); VLOG("the boomerang aims with %s", v == 1 ? "the empty hand" : v == 2 ? "the headset" : "its own hand"); }
int vr_oot_bottle_hands(void) { return vr_option("bottle_hands", 0) != 0; }
void vr_oot_set_bottle_hands(int on) { vr_option_set("bottle_hands", on != 0); VLOG("bottles in the hand: %s", on ? "on" : "off"); }
/* The Deku Stick taken by a grip (vr.md row 68; HookshotVR's vr_stick_hands, 1): off by the same rule. */
int vr_oot_stick_hands(void) { return vr_option("stick_hands", 0) != 0; }
void vr_oot_set_stick_hands(int on) { vr_option_set("stick_hands", on != 0); VLOG("the Deku Stick taken by a grip: %s", on ? "on" : "off"); }
int vr_oot_bomb_hands(void) { return vr_option("bomb_hands", 0) != 0; }
void vr_oot_set_bomb_hands(int on) { vr_option_set("bomb_hands", on != 0); VLOG("bombs in the hands: %s", on ? "on" : "off"); }
/* 0 letting go throws, 1 the next squeeze throws (vr_bomb_throw_mode 0); speed % of the hand's (vr_bomb_throw 120, 50-400) */
int vr_oot_bomb_throw_mode(void) { return vr_option("bomb_mode", 0) == 1; }
void vr_oot_set_bomb_throw_mode(int v) { vr_option_set("bomb_mode", v == 1); VLOG("a bomb is thrown %s", v == 1 ? "by the next squeeze" : "by letting go"); }
int vr_oot_bomb_strength(void) { const int v = vr_option("bomb_throw", 120); return v < 50 ? 50 : v > 400 ? 400 : v; }
void vr_oot_set_bomb_strength(int v) { vr_option_set("bomb_throw", v < 50 ? 50 : v > 400 ? 400 : v); VLOG("a bomb's throw: %d%% of the hand's speed", vr_oot_bomb_strength()); }
/* the pull (vr_bomb_pull 1), its reach in decimetres (40, 10-80) and its cone in degrees (20, 3-45); Bomb Flowers (vr_bomb_flowers 1) */
int vr_oot_bomb_pull(void) { return vr_option("bomb_pull", 1) != 0; }
void vr_oot_set_bomb_pull(int on) { vr_option_set("bomb_pull", on != 0); VLOG("pulling bombs from afar: %s", on ? "on" : "off"); }
int vr_oot_bomb_reach_dm(void) { const int v = vr_option("bomb_reach", 40); return v < 10 ? 10 : v > 80 ? 80 : v; }
void vr_oot_set_bomb_reach_dm(int v) { vr_option_set("bomb_reach", v < 10 ? 10 : v > 80 ? 80 : v); VLOG("the bomb pull's reach: %.1f m", (double)vr_oot_bomb_reach_dm() / 10); }
int vr_oot_bomb_cone(void) { const int v = vr_option("bomb_cone", 20); return v < 3 ? 3 : v > 45 ? 45 : v; }
void vr_oot_set_bomb_cone(int v) { vr_option_set("bomb_cone", v < 3 ? 3 : v > 45 ? 45 : v); VLOG("the bomb pull's aim: %d degrees", vr_oot_bomb_cone()); }
int vr_oot_bomb_flowers(void) { return vr_option("bomb_flowers", 0) != 0; }
void vr_oot_set_bomb_flowers(int on) { vr_option_set("bomb_flowers", on != 0); VLOG("Bomb Flowers by hand: %s", on ? "on" : "off"); }
extern int runtime_oot_vr_item_buttons(uint32_t *add, uint32_t *mask, int *triggers) __attribute__((weak_import));
static void oot_gamepad(uint64_t now, const vr_controls *c_raw, const float ax[4], uint64_t *buttons, int32_t *lx, int32_t *ly, int32_t *rx, int32_t *ry) {
    vr_controls c_game = *c_raw; oot_vrmenu_grips(&c_game); const vr_controls *c = &c_game;   /* a grip on the big screen is not the game's */
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static oot_pad_state st; static uint64_t last_bits; static int said;
    const int world = world_camera_running(now), lefty = vr_oot_left_handed(), motion = world && vr_motion();
    const float game_fov = world && runtime_oot_vr_game_fov_deg ? runtime_oot_vr_game_fov_deg() : 0;
    /* aiming: by Link's own state (the game's view narrows only for a moment as the bow comes up: run new4). by_hands: the bow is in
       the player's two hands, and its shot goes along them (games/oot/runtime/oot_vr_sword.h): the game's own aim is then left
       alone and the view keeps the player's heading; without the two hands the game's aim is steered as before. */
    const int aiming = world && (oot_bow_is_aiming(game_fov) || (runtime_oot_vr_aiming && runtime_oot_vr_aiming()));
    const int by_hands = aiming && runtime_oot_vr_two_hands_held && runtime_oot_vr_two_hands_held();
    atomic_store(&g_oot_aiming, aiming);
    oot_pad_in in = { c->buttons, lefty ? c->rtrig : c->ltrig, lefty ? c->ltrig : c->rtrig, lefty ? c->rgrip : c->lgrip, lefty ? c->lgrip : c->rgrip,
                      { ax[0], ax[1], ax[2], ax[3] },
                      world && !(aiming && !by_hands) && runtime_oot_vr_fp_active && runtime_oot_vr_fp_active(), !motion, oot_snap_degrees(),
                      world && runtime_oot_vr_move_turn ? runtime_oot_vr_move_turn() : 0, 0, 0, 0, 0 };
    oot_pad_out o;
    oot_hand hands[2]; float aim[2][3]; const int have_hands = motion && oot_hands(c, lefty, hands, aim);
    in.grips_are_buttons = !have_hands;   /* no tracked hands: the grips stay L and R */
    in.wheel_open = oot_wheel_is_open();  /* the item wheel has the right stick and B */
    in.smooth_dps = (float)vr_oot_turn_speed();
    in.stick_jump = vr_oot_stick_jump();
    in.quick_select = vr_oot_quick_select();
    { static int was = -1; const int event = runtime_oot_vr_in_event && runtime_oot_vr_in_event(), now_state = world | motion << 1 | have_hands << 2 | event << 3;
      if (now_state != was) { was = now_state; VLOG("controllers: world %d, motion %d, hands %d, game event %d", world, motion, have_hands, event); } }
    pthread_mutex_lock(&mu);
    oot_pad_step(&st, now, &in, &o);
    if (oot_vrmenu_pad(now, c_raw)) {   /* the VR menu (vr.md row 90): the game gets nothing from the controllers */
        st.chord_used = 1; st.quick = 0;   /* the left stick click that opened it is no L3 (nor the game's quick select) when let go */
        pthread_mutex_unlock(&mu); *buttons = 0; *lx = *ly = *rx = *ry = 0; return;
    }
    static oot_gesture_state gs;
    /* the bow and the slingshot: a grip takes and holds them, the string fires (oot_vr_bow_ctl.h) */
    oot_bow_pad(now, c, lefty, world && runtime_oot_vr_fp_active && runtime_oot_vr_fp_active(), in.wheel_open || st.quick, hands, have_hands && !(c->buttons & VR_PAD_LSTICK), &gs, &o.bits);
    if (have_hands && !(c->buttons & VR_PAD_LSTICK)) {   /* the left-stick shift has the grips */
        oot_gesture_out go;
        gs.blade = vr_oot_blade() && runtime_oot_vr_blade_fresh && runtime_oot_vr_blade_fresh();   /* without the blade's place the button still attacks */
        gs.draw_call = vr_oot_blade() && vr_oot_draw_call() && runtime_oot_vr_sword_draw && runtime_oot_vr_hooks_on && runtime_oot_vr_hooks_on() &&
                       runtime_oot_vr_fp_active && runtime_oot_vr_fp_active();   /* first person: the game's own draw, no slash (vr.md row 46) */
        oot_gesture_step(&gs, now, hands, &go);
        if (go.draw) runtime_oot_vr_sword_draw();
        if (runtime_oot_vr_sword_held) runtime_oot_vr_sword_held(gs.sword && gs.draw_call);
        atomic_store(&g_oot_holding, gs.sword || gs.carrying);
        if (go.bits & OOT_GEST_A) o.bits |= 1ull << OOT_SW_A;
        /* letting the sword go: the game's own sheathe-all (games/oot/runtime/oot_vr_putaway.h), no button; without the game side's
           hooks, X as before (without a weapon X is another action) */
        static int away_was;   /* the gesture lasts a few frames: the game's call is asked once, when it begins */
        const int away = (go.bits & OOT_GEST_AWAY) != 0;
        if (away && vr_oot_weapon_in_hand && vr_oot_weapon_in_hand()) {
            if (runtime_oot_vr_put_away && runtime_oot_vr_hooks_on && runtime_oot_vr_hooks_on() && vr_oot_putaway_call()) { if (!away_was) runtime_oot_vr_put_away(); }
            else o.bits |= 1ull << OOT_SW_X;
        }
        away_was = away;
        if (go.bits & OOT_GEST_Y) o.bits |= 1ull << OOT_SW_Y;
        if (go.bits & OOT_GEST_ZL) o.bits |= 1ull << OOT_SW_ZL;
        if (go.has_stick) {   /* a throw goes the way the hand went, in the view's frame as the left stick does */
            const float tc = cosf(in.move_turn), ts = sinf(in.move_turn);
            o.stick[0] = go.stick[0] * tc + go.stick[1] * ts; o.stick[1] = -go.stick[0] * ts + go.stick[1] * tc;
        }
        for (int i = 0; i < 2; i++) if (go.buzz[i]) vr_link_send_haptic(lefty ? 1 - i : i, 30000000ull, 200, 0.4f);
        if (aiming && !by_hands) {   /* the bow's model not known as one for two hands: the hands' line steers the game's own aim */
            oot_bow_out b; oot_bow_step(oot_bow_is_aiming(game_fov) ? game_fov : 40.0f, aim[0], aim[1], &b);
            if (b.holding && !ax[2] && !ax[3]) { o.stick[2] = b.stick[0]; o.stick[3] = b.stick[1]; }
        }
    }
    {   /* the items in the hands: the game's buttons they press in, the real ones they own out (a hand's trigger is ZL or ZR as above) */
        uint32_t add = 0, mask = 0; int triggers = 0;
        if (world && runtime_oot_vr_item_buttons && runtime_oot_vr_item_buttons(&add, &mask, &triggers)) {
            uint64_t m = mask;
            for (int h = 0; h < 2; h++) if (triggers >> h & 1) m |= 1ull << ((h == 0) != (lefty != 0) ? OOT_SW_ZL : OOT_SW_ZR);
            o.bits = (o.bits & ~m) | add;
        }
    }
    /* merge 2026-11-27: after the hand items (b), so while the ocarina is at the mouth (c) it has the last word on its buttons */
    if (have_hands) oot_ocarina_pad(now, c, lefty, &o);   /* the ocarina at the mouth has the triggers, the right stick and X / Y */
    if (!said) { said = 1; VLOG("Quest controllers: Ocarina of Time's layout (A B X Y, triggers ZL / ZR, Menu + / hold recentres, left stick click is a shift; with it, A is the item wheel)"); }
    if (o.bits != last_bits) { VLOG("pad: Quest %02x -> Switch %04llx (%s)", c->buttons, (unsigned long long)o.bits, world ? "world" : "menu"); last_bits = o.bits; }
    atomic_store(&g_oot_locked_on, (int)((o.bits >> OOT_SW_ZL) & 1));
    pthread_mutex_unlock(&mu);
    if (o.yaw != 0 && runtime_oot_vr_yaw_add) runtime_oot_vr_yaw_add(o.yaw);
    {   /* the log: a smooth turn's degrees and how long it took, once the stick lets go */
        static float turned; static uint64_t began;
        if (o.yaw != 0 && in.snap_deg <= 0) { if (!began) began = now; turned += o.yaw; }
        else if (began && o.yaw == 0) { const double s = (double)(now - began) / 1e9; VLOG("smooth turn: %.0f degrees in %.2f s (%.0f a second; the setting %.0f)", (double)(turned * 57.29578f), s, s > 0 ? (double)(turned * 57.29578f) / s : 0.0, (double)in.smooth_dps); turned = 0; began = 0; }
    }
    oot_comfort_note(world ? sqrtf(ax[0] * ax[0] + ax[1] * ax[1]) : 0, world ? o.yaw : 0);
    if (o.recenter) { vr_recenter(); VLOG("Menu held: recentred"); }
    if (o.calibrate) vr_oot_wrist_calibrate("Menu + A");   /* oot_vr_wristcal_opts.h */
    if (o.toggle_wheel) oot_wheel_toggle(world, 0);
    if (o.toggle_gear) oot_wheel_toggle(world, 1);
    if (o.wheel_close) oot_wheel_close("B");
    if (in.wheel_open) oot_wheel_stick(o.wheel_stick[0], o.wheel_stick[1]);
    if (o.toggle_person) vr_set_first_person(!vr_first_person());
    if (o.toggle_mono) vr_set_dstereo(!vr_dstereo());
    if (o.toggle_screen) { const int big = !atomic_load(&g_oot_big_screen); atomic_store(&g_oot_big_screen, big); VLOG("view: %s", big ? "big screen" : "head view"); }
    *buttons = o.bits; *lx = (int32_t)(o.stick[0] * 32767); *ly = (int32_t)(o.stick[1] * 32767);
    *rx = (int32_t)(o.stick[2] * 32767); *ry = (int32_t)(o.stick[3] * 32767);
}
#endif
int vr_gamepad(int plain, uint64_t *buttons, int32_t *lx, int32_t *ly, int32_t *rx, int32_t *ry) {   // plain: the settings panel (by name)
    static int on = -1; if (on < 0) { const char *e = getenv("TOTK_VR_PAD"); on = !(e && !strcmp(e, "0")); }
    vr_controls c;
    if (!on || !atomic_load(&g_link_up) || !vr_link_controls(&c)) return 0;
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    static press_state pa, px, pls, prs, pmenu; static int said, menu_stick, settings_sent;
    const uint64_t now = now_ns(), B = 1;
    const float dz = 0.12f;   // the Touch sticks rest a little off centre
    float ax[4] = { c.lx, c.ly, c.rx, c.ry };
    for (int k = 0; k < 4; k++) ax[k] = fabsf(ax[k]) < dz ? 0 : (ax[k] - copysignf(dz, ax[k])) / (1 - dz);
    /* TOTK_VR_ACTIVITY=<file>: touched (at most every 5 s) while a Quest button is down or a stick is off centre, so the
       idle watchdog that closes a game nobody plays sees play in the headset too (2026-10-31: it saw only the Mac's
       keyboard, mouse and controllers and closed a game the user was flying in). */
    { static uint64_t touched; static const char *path; static int looked;
      if (!looked) { looked = 1; path = getenv("TOTK_VR_ACTIVITY"); if (path && !*path) path = NULL; }
      if (path && (c.buttons || ax[0] || ax[1] || ax[2] || ax[3]) && now - touched > 5000000000ull) {
          touched = now; int fd = open(path, O_WRONLY | O_CREAT, 0644); if (fd >= 0) { futimes(fd, NULL); close(fd); } } }
#ifdef GAME_OOT
    if (!plain) { oot_gamepad(now, &c, ax, buttons, lx, ly, rx, ry); return 1; }
#endif
    uint64_t b = 0;
    pthread_mutex_lock(&mu);
    if (!said) { said = 1; VLOG("Quest controllers: on (in the world: A tap A / hold run, B jump, X tap cancel / hold the settings, Y abilities, triggers attack / shield, grips bow / throw, menu + right stick the d-pad)"); }
    if (!plain && world_camera_running(now)) {
        b |= press(&pa, c.buttons & VR_PAD_A, now, 400000000ull, B << SW_A, B << SW_B, 0);
        if (c.buttons & VR_PAD_B) b |= B << SW_X;
        b |= press(&px, c.buttons & VR_PAD_X, now, 600000000ull, B << SW_B, 0, 0);
        if (px.down_at && px.held_long && !settings_sent) { settings_sent = 1; extern void runtime_settings_toggle(void); runtime_settings_toggle(); }
        if (!px.down_at) settings_sent = 0;
        if (c.buttons & VR_PAD_Y) b |= B << SW_L;
        gesture_state gs; gestures(now, &c, &gs);
        if (c.rtrig > 0.5f) b |= B << (gs.bow ? SW_ZR : SW_Y);   // drawing the bow: the trigger holds ZR, letting go shoots
        if (gs.swing) b |= B << SW_Y;
        if (c.ltrig > 0.5f || gs.shield) b |= B << SW_ZL;
        if (gs.whistle) { if (c.lgrip > 0.5f && c.rgrip > 0.5f) b |= B << SW_DOWN; }
        else {
            if (c.rgrip > 0.5f) b |= B << (gs.slot_r ? SW_RIGHT : SW_ZR);
            if (c.lgrip > 0.5f) b |= B << (gs.slot_l ? SW_LEFT : SW_R);
        }
        /* Both stick clicks together: straight ahead is where the head looks now, the 6DoF origin too (user 2026-10-30:
           "同时 按下 l3 r3 就自动 “对准正前方”"); neither click goes to the game until both are up again. */
        static int both;
        if ((c.buttons & VR_PAD_LSTICK) && (c.buttons & VR_PAD_RSTICK)) {
            if (!both) { both = 1; vr_recenter(); VLOG("both stick clicks: recentred (straight ahead and the head's position)"); }
            pls.down_at = prs.down_at = 0; pls.pulse_until = prs.pulse_until = 0;
        } else if (both && !(c.buttons & (VR_PAD_LSTICK | VR_PAD_RSTICK))) both = 0;
        if (!both) {
            b |= press(&pls, c.buttons & VR_PAD_LSTICK, now, 400000000ull, B << SW_L3, B << SW_R3, 1);
            b |= press(&prs, c.buttons & VR_PAD_RSTICK, now, 400000000ull, B << SW_PLUS, B << SW_MINUS, 1);
        }
        {   // snap turning: the right stick's left / right as steps (not while the menu button makes it the d-pad)
            static int armed = 1; static uint64_t turn_until; static float dir;
            const int snap = vr_snap_ms();
            if (snap > 0 && !(c.buttons & VR_PAD_MENU)) {
                if (now < turn_until) ax[2] = dir;
                else {
                    if (armed && fabsf(ax[2]) > 0.7f) { armed = 0; dir = ax[2] > 0 ? 1 : -1; turn_until = now + (uint64_t)snap * 1000000ull;
                                                       atomic_store(&g_blank_until, turn_until + 60000000ull); ax[2] = dir; }
                    else { if (fabsf(ax[2]) < 0.3f) armed = 1; ax[2] = 0; }
                }
            }
        }
        if (c.buttons & VR_PAD_MENU) {   // the d-pad from the right stick while the menu button is held
            if (!pmenu.down_at) { pmenu.down_at = now; menu_stick = 0; }
            if (fabsf(ax[2]) > 0.5f || fabsf(ax[3]) > 0.5f) {
                menu_stick = 1;
                if (fabsf(ax[2]) > fabsf(ax[3])) b |= B << (ax[2] > 0 ? SW_RIGHT : SW_LEFT); else b |= B << (ax[3] > 0 ? SW_UP : SW_DOWN);
            }
            ax[2] = ax[3] = 0;
        } else if (pmenu.down_at) {
            if (!menu_stick && now - pmenu.down_at < 600000000ull) { pmenu.pulse_bits = B << SW_DOWN; pmenu.pulse_until = now + 120000000ull; }   // a tap: whistle
            pmenu.down_at = 0;
        }
        if (now < pmenu.pulse_until) b |= pmenu.pulse_bits;
    } else {   // menus, the map, cut scenes: by name
        /* Only the world's own call (plain 0) forgets the world's presses: runtime/gamepad.m asks for the panel's pad
           (plain 1) in every refresh too, and that call cleared them, so a tap of A, X, a stick click or the menu
           button never gave its button in the world (2026-11-19, Breath of the Wild: "a 不能捡"). */
        if (!plain) { pa.down_at = px.down_at = pls.down_at = prs.down_at = pmenu.down_at = 0; settings_sent = 0; }
        if (c.buttons & VR_PAD_A) b |= B << SW_A;
        if (c.buttons & VR_PAD_B) b |= B << SW_B;
        if (c.buttons & VR_PAD_X) b |= B << SW_X;
        if (c.buttons & VR_PAD_Y) b |= B << SW_Y;
        if (c.buttons & VR_PAD_LSTICK) b |= B << SW_L3;
        if (c.buttons & VR_PAD_RSTICK) b |= B << SW_R3;
        if (c.buttons & VR_PAD_MENU) b |= B << SW_PLUS;
        if (c.ltrig > 0.5f) b |= B << SW_ZL;
        if (c.rtrig > 0.5f) b |= B << SW_ZR;
        if (c.lgrip > 0.5f) b |= B << SW_L;
        if (c.rgrip > 0.5f) b |= B << SW_R;
    }
    if (!plain) {   /* what the game gets, when it changes (2026-11-19: BotW's A did nothing) */
        static uint64_t last_b; static int last_world = -1; const int world = world_camera_running(now);
        if (b != last_b || world != last_world) {
            VLOG("pad: Quest %02x -> Switch %04llx (%s)", c.buttons, (unsigned long long)b, world ? "world" : "menu");
            last_b = b; last_world = world; } }
    pthread_mutex_unlock(&mu);
    *buttons = b; *lx = (int32_t)(ax[0] * 32767); *ly = (int32_t)(ax[1] * 32767); *rx = (int32_t)(ax[2] * 32767); *ry = (int32_t)(ax[3] * 32767);
    return 1;
}
/* The camera's offset (user 2026-10-29: "设置里面 添加新功能 可以改变 摄像头 上下前后左右 位置 ，方便我 实时调整"; the VR page's
   sliders, -100..100 cm): up, forward and right of where the game's camera faces (its yaw, not the head's, so turning the
   head does not swing the camera), in both views. Kept in TOTK_VR_OFFSET (the launcher: <data>/vr-offset.txt;
   "up forward right" in cm). */
static _Atomic int g_off_cm[3] = { -1000, -1000, -1000 };   // up, forward, right; -1000 = not read yet
static void offset_load(void) {
    if (atomic_load(&g_off_cm[0]) != -1000) return;
    int v[3] = { 0, 0, 0 }; const char *p = getenv("TOTK_VR_OFFSET"); FILE *f = p ? fopen(p, "r") : NULL;
    if (f) { if (fscanf(f, "%d %d %d", &v[0], &v[1], &v[2]) != 3) v[0] = v[1] = v[2] = 0; fclose(f); }
    for (int i = 0; i < 3; i++) atomic_store(&g_off_cm[i], v[i] < -100 ? -100 : v[i] > 100 ? 100 : v[i]);
    if (v[0] || v[1] || v[2]) VLOG("camera offset: up %d, forward %d, right %d cm (%s)", v[0], v[1], v[2], p);
}
int vr_offset_cm(int axis) { offset_load(); return axis >= 0 && axis < 3 ? atomic_load(&g_off_cm[axis]) : 0; }
void vr_set_offset_cm(int axis, int cm) {
    if (axis < 0 || axis > 2) return;
    offset_load(); atomic_store(&g_off_cm[axis], cm < -100 ? -100 : cm > 100 ? 100 : cm);
    const char *p = getenv("TOTK_VR_OFFSET"); FILE *f = p ? fopen(p, "w") : NULL;
    if (f) { fprintf(f, "%d %d %d\n", atomic_load(&g_off_cm[0]), atomic_load(&g_off_cm[1]), atomic_load(&g_off_cm[2])); fclose(f); }
    static const char *const names[3] = { "up", "forward", "right" }; VLOG("camera offset: %s %d cm", names[axis], atomic_load(&g_off_cm[axis]));
}
#ifdef GAME_OOT
/* Game units per metre of the player in first person: Link's arm against the player's (oot_vr_arms.inc), so leaning and the
   eyes' distance fit the hands the player sees at his scale. */
static _Atomic uint32_t g_oot_world_scale = 0x3f800000u;
void vr_oot_set_world_scale(float s) { uint32_t b; memcpy(&b, &s, 4); atomic_store(&g_oot_world_scale, b); }
static float vr_oot_world_scale(void) { const uint32_t b = atomic_load(&g_oot_world_scale); float s; memcpy(&s, &b, 4); return s > 0.1f && s < 2 ? s : 1; }
static float g_oot_head_share;   /* first person: how much of the head's own movement the camera takes (eased with the switch) */
#endif
static void offset_update(vr_cam_state *s, float d[3]) {   // world axes from the game camera's right axis (the hook's game_right)
#ifdef GAME_OOT
    if (g_oot_win_par_on) { d[0] = d[1] = d[2] = 0; return; }   /* the window's parallax wrote s->off (oot_vr_winpar_draw.h) */
#endif
    offset_load();
    float r[4]; memcpy(r, s->game_right, sizeof r);
    const float h = sqrtf(r[0] * r[0] + r[2] * r[2]), up = atomic_load(&g_off_cm[0]) / 100.0f, fw = atomic_load(&g_off_cm[1]) / 100.0f, rt = atomic_load(&g_off_cm[2]) / 100.0f;
    d[0] = d[1] = d[2] = 0;
    float rt6 = rt, up6 = up, fw6 = fw;
#if !defined(BOTW_VR) && !defined(TOTK_VR_143)
#ifdef GAME_OOT
    const float head_share = vr_6dof() ? 1 : g_oot_head_share;
#else
    const float head_share = vr_6dof() ? 1 : 0;
#endif
    if (g_hl_pos_have && head_share > 0) {   // the head's movement (-z is forward), at most a metre each way
        float q[3]; for (int i = 0; i < 3; i++) q[i] = g_hl_pos[i] == g_hl_pos[i] ? head_share * fmaxf(-1, fminf(1, g_hl_pos[i])) : 0;
#ifdef GAME_OOT
        { const float k = 1 + g_oot_head_share * (vr_oot_world_scale() - 1); for (int i = 0; i < 3; i++) q[i] *= k; }
#endif
        rt6 += q[0]; up6 += q[1]; fw6 -= q[2];
    }
#endif
    if (h > 0.125f) { const float rx = r[0] / h, rz = r[2] / h; d[0] = rt6 * rx + fw6 * rz; d[1] = up6; d[2] = rt6 * rz - fw6 * rx; }   // forward = (r.z, 0, -r.x)
    const float o[4] = { d[0], d[1], d[2], 0 }; memcpy(s->off, o, sizeof o);
}
int vr_eye_spring_ms(void); extern _Atomic int g_spring_dev_mm;   // (below, with the VR page's options)
#ifdef GAME_OOT
/* First person in Ocarina of Time: the hook (games/oot/runtime/oot_vr.h) puts the eyes above Link's feet; here only the
   eased switch (0.6 s), their height (a child's 1.0, an adult's 1.55; flag vr_eye overrides) and how far ahead of them. */
static void oot_first_person_update(vr_cam_state *s) {
    const int target = vr_first_person();
    static float b = -1; static uint64_t b_at; const uint64_t t = now_ns();
    if (b < 0) b = target ? 1 : 0;
    else { const float step = (float)((t - b_at) / 1e9) / 0.6f; b = target ? fminf(1, b + step) : fmaxf(0, b - step); }
    b_at = t;
    g_oot_head_share = b;
    float d[3]; offset_update(s, d);
    if (!target && b <= 0) { s->fp_blend = 0; return; }
    const int set = atomic_load(&g_eye_cm);   /* flag vr_eye <cm>: a test's own height; otherwise by Link's age (oot_vr_stature.h) */
    const int child = runtime_oot_vr_child ? runtime_oot_vr_child() != 0 : 1;
    float eye = set > 0 ? set / 100.0f : oot_eye_height_set(vr_oot_eye_cm(), child);
    { static int said_child = -1, said_cm;
      if (set <= 0 && (child != said_child || vr_oot_eye_cm() != said_cm)) {
          said_child = child; said_cm = vr_oot_eye_cm();
          VLOG("[vr-eye] first person: the eyes %.2f m above Link's feet (%s; the adult setting %d cm, 0 automatic, a child's x 125/160), the camera up / down %d cm on top",
               (double)eye, child ? "child Link" : "adult Link", said_cm, vr_offset_cm(0)); } }
    {   /* a crawl space: the eyes come down to the crawl eye height (the player's, or the game's own crawl camera's) */
        static oot_crawl crawl; static uint64_t at; static int was; static float kept;
        const float height = runtime_oot_vr_crawl && vr_oot_crawl() ? runtime_oot_vr_crawl() : 0, dt = at ? (float)((t - at) / 1e9) : 0; at = t;
        const float crawl_eye = oot_crawl_eye_set(vr_oot_crawl_cm(), height);
        const float drop = oot_crawl_drop_to(&crawl, height > 0, eye, crawl_eye, &kept, dt);
        if ((height > 0) != was) { was = height > 0; VLOG("[vr-crawl] %s (the game's view height %.2f m, the crawl eye %.2f m: %s)", was ? (vr_oot_crawl_pose() ? "the eyes come down, the arms take the game's crawl" : "the eyes come down") : "the eyes go back up",
                                                        (double)height, (double)crawl_eye, vr_oot_crawl_cm() ? "the player's" : "the game's"); }
        { const float a = crawl.amount; uint32_t b; memcpy(&b, &a, 4); atomic_store(&g_oot_crawl_amount, b); }
        eye -= drop;
    }
    const float up[4] = { 0, eye, 0, 0 };
    memcpy(s->fp_up, up, sizeof up);
    s->fp_fwd = 0.14f;
    s->fp_blend = b * b * (3 - 2 * b);
}
#endif
static void first_person_update(void) {   // VR thread, each frame (the lookup once a second)
    vr_cam_state *s = g_vr_headlook;
    if (!s) return;
#ifdef GAME_OOT
    oot_first_person_update(s); return;
#endif
    float d[3]; offset_update(s, d);
    extern _Atomic int g_vr_hidehead_fp;   // nvn_mtl.m: hide the player's head while the camera is in it
    extern _Atomic int g_vr_eye_track; extern int vr_head_eye(float off[3], uint64_t max_age_ns);   // nvn_mtl.m: the eyes on the head bone
    /* The switch eased over 0.6 s (user 2026-11-01: "p键 切换 第一 第三人称的时候 要 平滑 过度 0.6秒吧"): b runs from 0 (third
       person) to 1 (the eyes) or back at 1/0.6 per second; the hook moves the camera smoothstep(b) of the way from the
       third-person camera to the eyes (vr_camera.h fp_blend). His head stays hidden while the camera is nearer the eyes
       (b >= 0.5), so it is never seen from inside. At start the view is taken as it is, without a move. */
    const int target = vr_first_person() && runtime_player_pos_address;
    static float b = -1; static uint64_t b_at;
    { const uint64_t t = now_ns(); if (b < 0) b = target ? 1 : 0;
      else { const float step = (float)((t - b_at) / 1e9) / 0.6f; b = target ? fminf(1, b + step) : fmaxf(0, b - step); }
      b_at = t; }
    if (!target && b <= 0) { __atomic_store_n(&s->fp_pos, 0, __ATOMIC_RELEASE); __atomic_store_n(&s->fp_lag, 0, __ATOMIC_RELEASE); atomic_store(&g_vr_hidehead_fp, 0); atomic_store(&g_vr_eye_track, 0); return; }
    s->fp_blend = b * b * (3 - 2 * b);
#ifdef BOTW_VR
    /* 150: Breath of the Wild's Link, the user on the Quest 2026-11-19 (TotK's 170 put the camera over his head) */
    if (atomic_load(&g_eye_cm) < 0) { const char *e = getenv("TOTK_VR_EYE"); atomic_store(&g_eye_cm, e ? (int)(atof(e) * 100 + 0.5f) : 150); }
#else
    if (atomic_load(&g_eye_cm) < 0) { const char *e = getenv("TOTK_VR_EYE"); atomic_store(&g_eye_cm, e ? (int)(atof(e) * 100 + 0.5f) : 170); }   // 170: the user on the Quest, 2026-10-29 (155 before)
#endif
    static float fwd = -1; if (fwd < 0) { const char *e = getenv("TOTK_VR_EYE_FWD"); fwd = e ? (float)atof(e) : 0.15f; if (fwd < 0 || fwd > 1) fwd = 0.15f; }
#ifdef BOTW_VR
    /* BotW has its own player-position owner. TotK's palette identities, body
       lag ring and cached bone offsets do not describe this game's model. */
    atomic_store(&g_vr_eye_track, 0);
    __atomic_store_n(&s->fp_lag, 0, __ATOMIC_RELEASE);
    float up[4] = {d[0], atomic_load(&g_eye_cm) / 100.0f + d[1], d[2], 0};
#else
    /* The eyes where the head is (user 2026-10-29 "眼睛跟着头骨"): the head mesh's bone gives the offset from the player's
       position, each frame it is drawn (vr_head_eye_note); without one for 0.25 s (head not drawn: a cut scene, another
       outfit) the fixed height as before. TOTK_VR_EYE_BONE=0: always the fixed height. */
    /* On by default (user 2026-10-30: "眼睛跟头骨 不变", "改成眼睛"): read where the eyes' mesh is drawn. TOTK_VR_EYE_BONE=0 /
       "flag vr_eyebone 0": the fixed height. */
    if (atomic_load(&g_eye_bone) < 0) { const char *e = getenv("TOTK_VR_EYE_BONE"); atomic_store(&g_eye_bone, !(e && !strcmp(e, "0"))); }
    const int bone_eye = atomic_load(&g_eye_bone);
    atomic_store(&g_vr_eye_track, 1);   // the replay reads the body every frame: where it is drawn (below) and, with the bone, the head
    /* The eyes' mesh is not drawn every frame in first person (user 2026-10-30: "为什么 屏幕 闪烁": with a 0.25 s limit the
       camera switched 1,218 times between the eyes and the fixed height): the last place is kept up to 3 s, and the camera
       moves a third of the way to a new one each frame (72 Hz), so two sources a few cm apart do not shake it. */
    float off[3]; static int was = -1; static float sm[3]; static int sm_have;
    const int on = bone_eye && vr_head_eye(off, 3000000000ull);
    if (on) {
        /* Bound to the head (user 2026-11-01: "忘记所有以前的要求！ 我要求 vr镜头 和头绑定！！！"; running, his head leans 0.3 m
           ahead of his feet and a camera on the feet showed his body ahead of it): the eyes in all three directions, no dead
           band (it was 40 cm, user 2026-10-30 on crouching) and no smoothing (it trailed the head). TOTK_VR_EYE_BAND=<metres>
           and TOTK_VR_EYE_SMOOTH=<0..1, the share taken each frame> bring them back. */
        static float band = -1, take = -1;
        if (band < 0) { const char *e = getenv("TOTK_VR_EYE_BAND"); band = e ? (float)atof(e) : 0; if (!(band >= 0 && band < 3)) band = 0; }
        if (take < 0) { const char *e = getenv("TOTK_VR_EYE_SMOOTH"); take = e ? (float)atof(e) : 1; if (!(take > 0 && take <= 1)) take = 1; }
        const float hl = sqrtf(off[0] * off[0] + off[2] * off[2]);
        const float kept = hl > band ? (hl - band) / hl : 0;
        off[0] *= kept; off[2] *= kept;
        /* The spring (user 2026-11-02, "用 弹性 解决" the shaking; it replaces the rule of 2026-11-01 "no smoothing"): only
           the eyes' offset from his position goes through it, a critically damped spring of time constant vr_eye_spring_ms
           (4 ms steps); his position itself, carried with the drawn body (carry, fp_lag), stays exact, so running and
           flying the camera keeps up with him and is off his head by at most the bob it takes out (logged). A jump over
           0.5 m (another outfit, a cut scene's end) is taken at once. TOTK_VR_EYE_SMOOTH (the old share a frame) wins. */
        static float sv[3]; static uint64_t sp_at; const uint64_t tn = now_ns();
        float dt = sp_at ? (float)((tn - sp_at) / 1e9) : 0; sp_at = tn; if (dt > 0.1f) dt = 0.1f;
        const float jump = sqrtf((off[0] - sm[0]) * (off[0] - sm[0]) + (off[1] - sm[1]) * (off[1] - sm[1]) + (off[2] - sm[2]) * (off[2] - sm[2]));
        if (!sm_have || jump > 0.5f) { memcpy(sm, off, sizeof sm); memset(sv, 0, sizeof sv); sm_have = 1; }
        const int tau = vr_eye_spring_ms();
        if (take < 1 || !tau) { for (int i = 0; i < 3; i++) { sm[i] += (off[i] - sm[i]) * take; sv[i] = 0; } }
        else {
            const float w = 1000.0f / tau;
            for (float left = dt; left > 1e-6f; left -= 0.004f) { const float h = fminf(left, 0.004f);
                for (int i = 0; i < 3; i++) { const float a = w * w * (off[i] - sm[i]) - 2 * w * sv[i]; sv[i] += a * h; sm[i] += sv[i] * h; } }
            const int mm = jump > 0.5f ? 0 : (int)lroundf(jump * 1000); for (int v = atomic_load(&g_spring_dev_mm); mm > v && !atomic_compare_exchange_weak(&g_spring_dev_mm, &v, mm); ) ;   // a jump taken at once is no offset kept
        }
        for (int i = 0; i < 3; i++) off[i] = sm[i];
    } else sm_have = 0;
    /* Bound to the body (user 2026-10-31: "vr摄像头 没有和 眼睛的位置绑定": in a Zonai device his body flew off while the
       camera stayed at the position read): where the replay draws the body against the position that frame's camera was
       put at (nvn_mtl.m vr_body_carry), in full; walking it is about 0. Half the way each 72 Hz frame; without one for
       0.5 s (a cut scene, no body), none. */
    /* With the lag (user 2026-11-01: "任何时候 不能出现 头 身体 分离"): the hook takes the position of the update the body is
       drawn at (fp_lag, vr_body_lag) and the small rest is added as it is, so the camera is on the drawn body when he speeds
       up too (before, a gap measured frames ago: 0.5-0.7 m off for the first 0.3 s of a run). TOTK_VR_LAG=0: the gap only. */
    extern int vr_body_carry(float off[3], uint64_t max_age_ns);
    extern int vr_body_lag(int *lag, float lr[3], uint64_t max_age_ns);
    float carry[3] = {0, 0, 0}; int lag = 0;
    static int bind = -1; if (bind < 0) { const char *e = getenv("TOTK_VR_BIND"); bind = !(e && !strcmp(e, "0")); }   // TOTK_VR_BIND=0: as before (A/B)
    static int use_lag = -1; if (use_lag < 0) { const char *e = getenv("TOTK_VR_LAG"); use_lag = !(e && !strcmp(e, "0")); }
    if (bind && !(use_lag && vr_body_lag(&lag, carry, 500000000ull))) { lag = 0; if (!vr_body_carry(carry, 500000000ull)) memset(carry, 0, sizeof carry); }
    if (!bind) lag = 0;
    __atomic_store_n(&s->fp_lag, (uint32_t)lag, __ATOMIC_RELEASE);
    if (on != was) { extern uint64_t vr_head_eye_age_ms(void); VLOG("first person: the eyes %s (eye data %llu ms old)", on ? "follow the head bone" : "at a fixed height above the feet", (unsigned long long)vr_head_eye_age_ms()); was = on; }
    /* the height setting is the fixed height without the head (cut scenes, another outfit); following the head, the eyes'
       own height (user 2026-11-01: bound to the head; it added 170 - 155 cm on top before) */
    const float eye = atomic_load(&g_eye_cm) / 100.0f;
    float up[4] = { carry[0] + (on ? off[0] : 0) + d[0], carry[1] + (on ? off[1] : eye) + d[1], carry[2] + (on ? off[2] : 0) + d[2], 0 };
    if (atomic_load(&g_lean_cm) < 0) { const char *e = getenv("TOTK_VR_LEAN"); atomic_store(&g_lean_cm, e ? (int)(atof(e) * 100 + 0.5f) : 15); }   // 15: the user on the Quest, 2026-10-29 (tried 30)
    if (!on) {   // looking down, forward by the lean (fixed height only: on the head, the head's own lean counts); the view the camera last took (its ring entry: rows of the final matrix; row 2 is the camera's back, the view looks down -z)
        const float *m = s->ring[__atomic_load_n(&s->calls, __ATOMIC_ACQUIRE) & 15].m;   // the entry of the latest camera update
        const float fx = -m[8], fy = -m[9], fz = -m[10], h = sqrtf(fx * fx + fz * fz);
        if (h > 1e-3f && fy < 0) {
            float t = fminf(-fy / 0.866f, 1); t = t * t * (3 - 2 * t);
            const float d = atomic_load(&g_lean_cm) / 100.0f * t;
            up[0] += d * fx / h; up[2] += d * fz / h;
        }
    }
#endif
    memcpy(s->fp_up, up, sizeof up);   // one 16-byte store: the hook reads the four at once (ldr q9)
    s->fp_fwd = fwd;
    static uint64_t at; static uintptr_t addr; uint64_t now = now_ns();
    if (!addr || now - at > 1000000000ull) {
        at = now; uintptr_t a = runtime_player_pos_address();
        if (a != addr) { float xyz[3] = {0, 0, 0}; if (a) memcpy(xyz, (const void *)a, sizeof xyz);
            VLOG("first person: %s (%.2f %.2f %.2f)", a ? "the player's position found" : "no player in the scene (third person until he is)", xyz[0], xyz[1], xyz[2]); }
        addr = a;
    }
    __atomic_store_n(&s->fp_pos, (uint64_t)addr, __ATOMIC_RELEASE);
#ifdef BOTW_VR
    atomic_store(&g_vr_hidehead_fp, 0); /* No verified BotW head-mesh owner yet. */
#else
    atomic_store(&g_vr_hidehead_fp, addr != 0 && b >= 0.5f);
#endif
}
#if !defined(BOTW_VR) && !defined(TOTK_VR_143)
static _Atomic int g_deadband_tenths = -1;
#endif
/* Up / down only from the headset (user 2026-10-29: "手柄 只能左右改变摄像头 不能上下， 上下看 只能 头显 自己"): the camera hook
   takes the game's pitch out of its camera before the head's rotation (vr_cam_state.level), and the right stick's up /
   down does nothing while the world camera runs (input.c). flag vr_pitch 1 / 0, TOTK_VR_PITCH=0: the game's pitch as before. */
static _Atomic int g_pitch_lock = -1;
void vr_set_pitch_lock(int on) { atomic_store(&g_pitch_lock, on != 0); VLOG("looking up / down: %s", on ? "the headset only (the stick turns left / right)" : "the headset and the game's camera"); }
#if !defined(BOTW_VR) && !defined(TOTK_VR_143)
void vr_set_deadband(int tenths) { atomic_store(&g_deadband_tenths, tenths < 0 ? 0 : tenths > 100 ? 100 : tenths); VLOG("head-look dead band %.1f degrees", atomic_load(&g_deadband_tenths) / 10.0); }
#elif defined(TOTK_VR_143) || defined(GAME_BOTW2)
void vr_set_deadband(int tenths) { (void)tenths; } /* Shared flag API only. */
#endif
#ifdef GAME_OOT
int vr_oot_big_screen(void);
static int oot_win_par_head(vr_cam_state *s, const vr_pose *head); static void oot_win_par_release(void);   /* oot_vr_winpar_draw.h */
#endif
static void headlook_update(const vr_pose *head, int recenter) {
#if !defined(BOTW_VR) && !defined(TOTK_VR_143)
    if (atomic_load(&g_deadband_tenths) < 0) { const char *e = getenv("TOTK_VR_DEADBAND"); atomic_store(&g_deadband_tenths, e ? (int)(atof(e) * 10 + 0.5f) :
#ifdef TOTK_VR_143
    0
#else
    10
#endif
    ); }
#endif
    vr_cam_state *s = g_vr_headlook;
    if (!s) return;
#ifdef GAME_OOT
    /* the game's own camera, on the big screen: asked for, or a scene the VR page shows on a screen (games/oot/runtime/oot_vr_scene.h)
       in first person; third person keeps the VR view on the game's camera through scenes, as before (merge 2026-11-27) */
    if (vr_oot_big_screen() || (vr_first_person() && runtime_oot_vr_scene_flat && runtime_oot_vr_scene_flat())) {
        if (oot_win_par_head(s, head)) return;   /* the window's parallax (vr.md row 3): the camera moves with the head, no turn */
        __atomic_store_n(&s->on, 0, __ATOMIC_RELEASE); return; }
    oot_win_par_release();
#endif
    if (atomic_load(&g_pitch_lock) < 0) { const char *e = getenv("TOTK_VR_PITCH"); atomic_store(&g_pitch_lock, !(e && !strcmp(e, "0"))); }
    __atomic_store_n(&s->level, (uint32_t)atomic_load(&g_pitch_lock), __ATOMIC_RELAXED);
    if (!g.hl_have_ref || recenter) {
        float f[3]; const float nz[3] = { 0, 0, -1 }; qrot(head->q, nz, f);
        float yaw = atan2f(-f[0], -f[2]);
        g.hl_ref[0] = 0; g.hl_ref[1] = sinf(yaw / 2); g.hl_ref[2] = 0; g.hl_ref[3] = cosf(yaw / 2); g.hl_have_ref = 1;
    }
    const float inv[4] = { -g.hl_ref[0], -g.hl_ref[1], -g.hl_ref[2], g.hl_ref[3] };
    float r[4]; qmul(inv, head->q, r);
#if !defined(BOTW_VR) && !defined(TOTK_VR_143)
    if (!g_hl_pos_have || recenter) { memcpy(g_hl_pos_ref, head->p, sizeof g_hl_pos_ref); g_hl_pos_have = 1; }   // the head's position from here
    { const float d[3] = { head->p[0] - g_hl_pos_ref[0], head->p[1] - g_hl_pos_ref[1], head->p[2] - g_hl_pos_ref[2] }; qrot(inv, d, g_hl_pos); }
#endif
    /* Dead band (user 2026-10-26: shadows flicker in VR, "原来平面游戏 看着不明显"): the game fits its shadow cascades to
       the camera every frame, and a head never holds still, so every frame moved them a little. Rotations within the
       band leave the game's camera where it was; the frames keep the pose they were rendered with, so the headset's
       reprojection still shows the small head motion and the world stays put. Beyond the band the camera follows at
       once. flag vr_deadband <tenths of a degree> (TOTK_VR_DEADBAND, degrees; 1 by default; 0 off). */
#if !defined(BOTW_VR) && !defined(TOTK_VR_143)
    float band = atomic_load(&g_deadband_tenths) / 10.0f * (float)M_PI / 180;
    if (g.hl_have_sent && !recenter && band > 0) {
        float d = fabsf(r[0] * g.hl_sent[0] + r[1] * g.hl_sent[1] + r[2] * g.hl_sent[2] + r[3] * g.hl_sent[3]);
        if (2 * acosf(fminf(d, 1)) < band) { atomic_fetch_add(&g.hl_held, 1); __atomic_store_n(&s->on, 1, __ATOMIC_RELEASE); return; }   // on again after the big screen or a scene, with the head held still
    }
#endif
    memcpy(g.hl_sent, r, sizeof r); g.hl_have_sent = 1;
    float col[3][3]; const float ax[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
    for (int i = 0; i < 3; i++) qrot(r, ax[i], col[i]);   // col[i] = R e_i, the i-th column of R
    uint32_t seq = s->seq + 1;
    g.hl_pose[seq % 64] = *head;
    float h[12] = { col[0][0], col[0][1], col[0][2], 0, col[1][0], col[1][1], col[1][2], 0, col[2][0], col[2][1], col[2][2], 0 };   // rows of R^T
    memcpy(g.hl_h[seq % 64], h, sizeof h); g.hl_hseq[seq % 64] = seq;
    memcpy(s->h, h, sizeof h);
    __atomic_store_n(&s->seq, seq, __ATOMIC_RELEASE);
    __atomic_store_n(&s->on, 1, __ATOMIC_RELEASE);
}
/* The game renders the headset's field of view (user, first head-look try: "画面依然是前面正方形 不是360度 围绕": the
   game's own 50 degrees left a rectangle ahead in black): the union of both eyes' angles, made symmetric (the game's
   projection is), 5% more for the turn between the picture and the current pose; the ratio and the Vert+ factor on the
   aspect patch's data page (runtime/aspect_patch.h runtime_aspect_vr). The view is fixed, a negative factor (user
   2026-10-31: flying a Zonai device the picture stretched: the game widens its camera at speed, narrows it to aim, and
   with a factor on the game's own angle the picture then held more, or less, than the headset's angle it was placed at).
   TOTK_VR_GAME_FOV: the game's vertical field of view when the Vert+ stubs are not there (50 degrees). */
#ifndef BOTW_VR
static float game_vfov(void) {
    static float vfov = 0; if (!vfov) { const char *e = getenv("TOTK_VR_GAME_FOV"); vfov = e ? (float)atof(e) : 50; if (vfov < 10 || vfov > 150) vfov = 50; }
    return vfov;
}
static void headlook_fov(const vr_views *v) {
    if (g.fov_on || !g_vr_headlook) return;
    float w = 0, h = 0;
    for (int e = 0; e < 2; e++) {
        w = fmaxf(w, fmaxf(fabsf(tanf(v->fov[e][0])), fabsf(tanf(v->fov[e][1]))));
        h = fmaxf(h, fmaxf(fabsf(tanf(v->fov[e][2])), fabsf(tanf(v->fov[e][3]))));
    }
    w *= 1.06f; h *= 1.06f;
    if (!(w > 0.3f && h > 0.3f && w < 6 && h < 6)) return;
    float a = w / h, k = -h;   // the half-angle tangent itself: the game's own zoom and speed widening do not reach the headset
    if (!runtime_aspect_vr(a, k)) { VLOG("the game's field of view stays its own (no Vert+ stubs)"); g.fov_on = -1; return; }
    g.fov_tanh = h; g.fov_aspect = a; g.fov_on = 1;
    VLOG("the game renders the headset's view: %.0f x %.0f degrees", 2 * atanf(w) * 180 / M_PI, 2 * atanf(h) * 180 / M_PI);
#ifdef GAME_OOT
    { extern void vr_resolution(int *, int *); extern void runtime_oot_vr_canvas(unsigned, unsigned);   // the canvas takes the VR page's size
      int rw = 0, rh = 0; vr_resolution(&rw, &rh); if (rw > 0 && rh > 0) runtime_oot_vr_canvas((unsigned)rw, (unsigned)rh); }
#endif
}

/* The picture of a frame the game rendered with head pose p: a plane far ahead along p's view (TOTK_VR_GAME_FOV, the
   game's vertical field of view in degrees, 50 by default; the width from the picture's shape). The headset then
   reprojects it to the current pose, so the world stays put while the head turns. */
static void headlook_place(const vr_pose *p, double aspect) {
    /* The plane has the view's own ratio, whatever the picture's: Ocarina of Time squeezes that view across its whole 16:9
       canvas (run pj01: every 3D pass 1920x1080 at aspect 1.1137; the bars are only the window's, present_viewport). A plane
       of the canvas's shape showed the world 1.6 times too wide on the stand-in headset, 1.84 on the Quest ("世界是拉伸的"). */
    const float D = 10, hh = 2 * D * (g.fov_on > 0 ? g.fov_tanh : tanf(game_vfov() * (float)M_PI / 360)),
                ww = hh * (g.fov_on > 0 ? g.fov_aspect : (float)aspect);
    const float nz[3] = { 0, 0, -D }, ex[3] = { ww, 0, 0 }, ey[3] = { 0, hh, 0 };
    float f[3]; qrot(p->q, nz, f); qrot(p->q, ex, g.right); qrot(p->q, ey, g.up);
    for (int i = 0; i < 3; i++) g.center[i] = p->p[i] + f[i];
    g.hud_inside = 1;
}

#endif

/* Replay thread, at the frame's G-buffer pass: its camera block's view matrix is one of the turned matrices the hook
   left in its ring; that entry's seq is the head pose this frame was rendered with. The present of the same frame
   comes after its replay, so vr_source_encode tags its picture with it. Exact equality: the block is a copy. */
int vr_wants_camera(void) { return g_vr_headlook && __atomic_load_n(&g_vr_headlook->on, __ATOMIC_RELAXED); }
/* First person: the player's position the hook put this frame's camera at (its ring entry), for the replay thread to set
   the body it draws against (nvn_mtl.m vr_head_eye_note): both of the same frame, so the gap between them is where the
   body really is, not how far it moved since (user 2026-10-31: in a Zonai device the body drifted off the camera). */
static float g_frame_pos[3]; static int g_frame_pos_have, g_frame_idx;   // the replay thread's (g_frame_idx: its ring entry)
static void frame_pos_take(int i) { memcpy(g_frame_pos, g_vr_headlook->ring[i].pos, sizeof g_frame_pos); g_frame_idx = i; g_frame_pos_have = g_frame_pos[0] || g_frame_pos[1] || g_frame_pos[2];
    /* Alternating-eye mode only (B1, Tears of the Kingdom 1.2.1). */
#if !defined(BOTW_VR) && !defined(TOTK_VR_143)
    atomic_store(&g.frame_eye, g_vr_headlook->eye_half > 0 ? ((i & 1) ? 1 : 2) : 0);
#endif
}
int vr_frame_pos(float p[3]) { if (!g_frame_pos_have) return 0; memcpy(p, g_frame_pos, sizeof g_frame_pos); return 1; }
int vr_frame_ring(void) { return g_frame_pos_have ? g_frame_idx : -1; }   /* the replay thread: this frame's ring entry (-1 without one) */
/* The vertical field of view each G-buffer camera had (camera block float 70, radians), lowest and highest since the last
   statistics line: with the view fixed for VR both stay at the headset's (a camera the Vert+ stubs miss would show). */
#ifndef BOTW_VR
static _Atomic int g_cam_fov_lo = INT_MAX, g_cam_fov_hi = INT_MIN;   // tenths of a degree
#endif
/* Diagnostic (TOTK_VR_FRAMELOG): how this frame's camera block matched the hook's ring (0 none taken, 1 exact, 2 by
   rotation, 3 missed) and the seq; reset at each frame line (user 2026-11-01: the screen shakes while the Zonai device
   thumbnails load, frames with no hook call among them). */
static int g_note_kind; static uint32_t g_note_seq;
static void note_kind(int k, uint32_t seq) { g_note_kind = k; g_note_seq = seq; }
void vr_frame_match_desc(char *out, size_t n) {
    vr_cam_state *s = g_vr_headlook; static const char *kn[] = { "no camera taken", "exact", "by rotation", "MISSED" };
    if (!s || !n) { if (n) out[0] = 0; return; }
    const uint32_t c = __atomic_load_n(&s->calls, __ATOMIC_RELAXED); const int i = (int)((c - 1) & 15); const float *m = s->ring[i].m; float e[3];
    for (int j = 0; j < 3; j++) e[j] = -(m[j] * m[3] + m[4 + j] * m[7] + m[8 + j] * m[11]);
    int k = snprintf(out, n, "ring match %s seq %u; hook's newest seq %u camera %.2f %.2f %.2f fwd %.3f %.3f %.3f",
             kn[g_note_kind & 3], g_note_seq, s->ring[i].seq, e[0], e[1], e[2], m[8], m[9], m[10]);
    /* the main camera's binding (game_patches_v143.c vr_view0_hook): cam and the main view set */
    if (k > 0 && (size_t)k < n)
        snprintf(out + k, n - k, "; cam %#llx, main view set %#llx (changed %u times)", (unsigned long long)__atomic_load_n(&s->cam, __ATOMIC_RELAXED),
                 (unsigned long long)__atomic_load_n(&s->main_vs, __ATOMIC_RELAXED), __atomic_load_n(&s->vs_changes, __ATOMIC_RELAXED));
    g_note_kind = 0; g_note_seq = 0;
}
void vr_note_camera(const float *cam) {
#ifdef BOTW_VR
    (void)cam; /* Native eye metadata comes from the actual image producers. */
#else
    vr_cam_state *s = g_vr_headlook;
    if (!s) return;
    { int d = (int)lroundf(cam[70] * 1800 / (float)M_PI), v;
      for (v = atomic_load(&g_cam_fov_lo); d < v && !atomic_compare_exchange_weak(&g_cam_fov_lo, &v, d); ) ;
      for (v = atomic_load(&g_cam_fov_hi); d > v && !atomic_compare_exchange_weak(&g_cam_fov_hi, &v, d); ) ; }
    /* The main view set: the one whose view 0 was set to this block's matrix (the veneer's v0ring). A matrix several view
       sets were given (a copy of the same view) keeps the one already found. */
    { uint64_t vs = 0; int keep = 0; const uint64_t cur = __atomic_load_n(&s->main_vs, __ATOMIC_RELAXED);
      for (int i = 0; i < 32; i++) {
          const uint64_t v = __atomic_load_n(&s->v0ring[i].vs, __ATOMIC_RELAXED);
          if (!v||!runtime_vr_camera_owned(s->v0ring[i].camera,0)||memcmp(s->v0ring[i].m, cam, 48)) continue;
          if (v == cur) { keep = 1; break; }
          if (!vs) vs = v;
      }
      if (!keep && vs) { __atomic_store_n(&s->main_vs, vs, __ATOMIC_RELAXED); __atomic_fetch_add(&s->vs_changes, 1, __ATOMIC_RELAXED);
          static int said; if (said++ < 8) VLOG("the main picture is drawn from view set %#llx (was %#llx)", (unsigned long long)vs, (unsigned long long)cur); } }
    for (int i = 0; i < 16; i++)
        if (!memcmp(s->ring[i].m, cam, 48)) { note_kind(1, s->ring[i].seq); atomic_store(&g.frame_seq, __atomic_load_n(&s->ring[i].seq, __ATOMIC_RELAXED)); atomic_fetch_add(&g.seq_matched, 1); frame_pos_take(i); return; }
    /* By the view's rotation alone (user 2026-10-30, the picture jumping while turning or walking: "1"): the camera
       block's position can differ from the hook's matrix (the ring keeps one matrix per seq, which a later camera update
       of the same seq overwrites, and the game can move the camera after the hook). A miss placed the picture by the
       last matched pose while it was rendered turned: a jump for the frames it was shown. Rotations of different seqs
       differ by at least the dead band (1 degree by default, about 0.017 in a matrix entry; with it off, a near seq is as good). */
    static const int rot[9] = { 0, 1, 2, 4, 5, 6, 8, 9, 10 };
    /* Among the rotations that match, the nearest translation (2026-10-31: a head held still turns every entry the same,
       and first person needs the right frame's position, vr_frame_pos; the camera block may sit a little off the hook's) */
    int best = -1; float best_t = 1e30f;
    for (int i = 0; i < 16; i++) {
        float d = 0; for (int k = 0; k < 9; k++) d = fmaxf(d, fabsf(s->ring[i].m[rot[k]] - cam[rot[k]]));
        if (d >= 2e-4f) continue;
        float t = 0; for (int k = 3; k < 12; k += 4) t += fabsf(s->ring[i].m[k] - cam[k]);
        if (t < best_t) { best_t = t; best = i; }
    }
    { static const char *dbg; static int looked; if (!looked) { looked = 1; dbg = getenv("TOTK_VR_RINGLOG"); }   // diagnostic: the block's camera against every entry's
      static int lines; if (dbg && best >= 0 && lines < 400 && s->ring[best].pos[0]) { lines++;
        float cb[3]; for (int j = 0; j < 3; j++) cb[j] = -(cam[j] * cam[3] + cam[4 + j] * cam[7] + cam[8 + j] * cam[11]);
        char line[1200]; int k = snprintf(line, sizeof line, "[vr] ringlog block cam %.3f %.3f %.3f picked seq %u |", cb[0], cb[1], cb[2], s->ring[best].seq);
        for (int i = 0; i < 16 && k < (int)sizeof line - 80; i++) { const float *m = s->ring[i].m; float e[3];
            for (int j = 0; j < 3; j++) e[j] = -(m[j] * m[3] + m[4 + j] * m[7] + m[8 + j] * m[11]);
            k += snprintf(line + k, sizeof line - k, " %u:%+.2f,%+.2f,%+.2f", s->ring[i].seq, e[0] - cb[0], e[1] - cb[1], e[2] - cb[2]); }
        VLOG("%s", line); } }
    if (best >= 0) { note_kind(2, s->ring[best].seq); atomic_store(&g.frame_seq, __atomic_load_n(&s->ring[best].seq, __ATOMIC_RELAXED)); atomic_fetch_add(&g.seq_matched_rot, 1); frame_pos_take(best); return; }
    note_kind(3, 0); atomic_fetch_add(&g.seq_missed, 1); g_frame_pos_have = 0;
#endif
}

void vr_source_projection(const float fov[4],const float rotation[9]){
#ifdef TOTK_VR_143
    int valid=fov&&rotation&&vr_rotation_valid(rotation);
    pthread_mutex_lock(&g.mu);g.frame_projection.valid=valid;
    if(valid){memcpy(g.frame_projection.fov,fov,sizeof g.frame_projection.fov);memcpy(g.frame_projection.rotation,rotation,sizeof g.frame_projection.rotation);}
    pthread_mutex_unlock(&g.mu);
#else
    (void)fov;(void)rotation;
#endif
}

void vr_present_queued(uint64_t ticket) {   // the replay thread, at the game's present (after that frame's replay)
#ifdef TOTK_VR_143
    pthread_mutex_lock(&g.mu);g.ticket_projection[ticket%64]=g.frame_projection;
    g.ticket_order[ticket%64]=++g.capture_order;
    g.frame_projection.valid=0;pthread_mutex_unlock(&g.mu);
#endif
    atomic_store(&g.ticket_native[ticket % 64], atomic_exchange(&g.frame_native, 0));
#if defined(GAME_OOT) || defined(TOTK_VR_143)
    atomic_store(&g.ticket_scene[ticket % 64], vr_ui_take_scene());
    atomic_store(&g.ticket_depth[ticket % 64], vr_ds_take_captured());   // depth stereo: this frame's depth copy goes with its picture
#endif
    if (g_vr_headlook) { atomic_store(&g.ticket_seq[ticket % 64], atomic_exchange(&g.frame_seq, 0)); atomic_store(&g.ticket_eye[ticket % 64], atomic_exchange(&g.frame_eye, 0)); }
}
void vr_source_native_frame(void) { atomic_store(&g.frame_native, 1); }


// ---- picture copies (present thread) ----
static id<MTLTexture> src_tex(NSUInteger w, NSUInteger h, MTLPixelFormat f, int stereo) {
    /* Mipmapped: the 1920-wide picture covers about 900 headset pixels, and sampling it without mip levels blurred and
       shimmered (user, first Quest 3 try: "有点糊"). */
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:f width:w height:h mipmapped:YES];
    if (stereo) { d.textureType = MTLTextureType2DArray; d.arrayLength = 2; }
    d.usage = MTLTextureUsageShaderRead | MTLTextureUsagePixelFormatView; d.storageMode = MTLStorageModePrivate;
    return [g.dev newTextureWithDescriptor:d];
}
static int latest_slot(void) {   // under g.mu
    int b = -1; for (int i = 0; i < SRC_SLOTS; i++) if (g.seq[i] && !g.writing[i] && (b < 0 || g.seq[i] > g.seq[b])) b = i;
    return b;
}
static int latest_slot_eye(int eye) {   // under g.mu: B1, the newest picture rendered for that eye
    int b = -1; for (int i = 0; i < SRC_SLOTS; i++) if (g.seq[i] && !g.writing[i] && g.src_eye[i] == eye && (b < 0 || g.seq[i] > g.seq[b])) b = i;
    return b;
}
#ifdef TOTK_VR_143
/* The newest completed picture in the order of the game's presents (replay
   order), never in GPU callback order: a late completion of an older picture
   must not bring the older picture back. */
static int latest_picture(void){ /* g.mu held */
    int newest=-1;
    for(int i=0;i<SRC_SLOTS;i++)if(g.seq[i]&&!g.writing[i]&&(newest<0||g.src_order[i]>g.src_order[newest]))newest=i;
    return newest;
}
#endif
static void start_thread(id<MTLDevice> dev);
/* Native canvas capture and ordinary presents can arrive on different
   threads during startup. Publish the entire VR context exactly once. */
static void vr_source_start(id<MTLDevice> device) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{ start_thread(device); });
}
/* Metal residency mutations, including commit, form one transaction across
   every source slot. Slot ownership alone does not protect the shared set. */
static void vr_residency_replace(id<MTLAllocation> old,id<MTLAllocation> replacement) {
    static pthread_mutex_t mutex=PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&mutex);
    if(old)[g.rs removeAllocation:old];
    [g.rs addAllocation:replacement];[g.rs commit];
    pthread_mutex_unlock(&mutex);
}
/* vr_depth_stereo.m: its depth copies are written on the game's queue too */
void vr_residency_swap(id<MTLAllocation> old, id<MTLAllocation> replacement) { if (g.rs && replacement) vr_residency_replace(old, replacement); }

static int source_encode(id<MTL4CommandBuffer> cb, id<MTLTexture> src, const int crop[4], uint64_t ticket, int eye, const float fov[2][4], const float rotation[2][9], float menu_aspect);
int vr_source_encode(id<MTL4CommandBuffer> cb, id<MTLTexture> src, const int crop[4], uint64_t ticket) { return source_encode(cb, src, crop, ticket, -2, NULL, NULL, 0); }
/* The stereo pair's camera matrix (its frame's camera block): the head seq it was rendered with, from the hook's ring
   (the exact matrix, else the same rotation), for the next vr_source_encode_stereo. */
void vr_source_stereo_view(const float view[12]){
    const vr_cam_state *s=g_vr_headlook;uint32_t seq=0;
    if(s&&view){
        for(int i=0;i<16&&!seq;i++)if(!memcmp(s->ring[i].m,view,48))seq=__atomic_load_n(&s->ring[i].seq,__ATOMIC_RELAXED);
        for(int i=0;i<16&&!seq;i++){int same=1;for(int r=0;r<3&&same;r++)if(memcmp(s->ring[i].m+4*r,view+4*r,12))same=0;
            if(same)seq=__atomic_load_n(&s->ring[i].seq,__ATOMIC_RELAXED);}
    }
    atomic_store(&g.stereo_seq,seq);
}
int vr_source_encode_stereo(id<MTL4CommandBuffer> cb, id<MTLTexture> src, const float fov[2][4], const float rotation[2][9]) { return source_encode(cb, src, NULL, 0, -3, fov, rotation, 0); }
int vr_source_encode_stereo_menu(id<MTL4CommandBuffer> cb, id<MTLTexture> src, float aspect) { return source_encode(cb, src, NULL, 0, -4, NULL, NULL, aspect); }
static int source_encode(id<MTL4CommandBuffer> cb, id<MTLTexture> src, const int crop[4], uint64_t ticket, int eye, const float fov[2][4], const float rotation[2][9], float menu_aspect) {   // eye -2: from the ticket
    if (!vr_enabled() || g.failed || !src) return -1;
    vr_source_start(src.device);
    if (!g.dev) return -1;
    NSUInteger x = 0, y = 0, w = src.width, h = src.height;
    if (crop && crop[2] > 0 && crop[3] > 0 && (NSUInteger)crop[0] + (NSUInteger)crop[2] <= src.width && (NSUInteger)crop[1] + (NSUInteger)crop[3] <= src.height) {
        x = (NSUInteger)crop[0]; y = (NSUInteger)crop[1]; w = (NSUInteger)crop[2]; h = (NSUInteger)crop[3]; }
    const int kind = eye == -3 ? VR_NATIVE_WORLD : eye == -4 ? VR_NATIVE_MENU : VR_NATIVE_NONE;
    const int stereo = kind != VR_NATIVE_NONE;
    if (stereo) { if ((w & 1) || (kind == VR_NATIVE_WORLD && !fov)) return -1; w /= 2; }
    /* Title/loading/UI frames have no native lens consumer and keep their
       ordinary picture. Only the exact native frame's warped window is skipped. */
    if (!stereo && eye == -2 && atomic_load(&g.ticket_native[ticket % 64])) return -1;
    if(kind==VR_NATIVE_WORLD){
        vr_views views;int calibrated=vr_link_views(&views);float ratios[8]={0};
        if(calibrated)for(int e=0;e<2;e++)for(int j=0;j<4;j++){
            float want=tanf(views.fov[e][j]);ratios[4*e+j]=want?tanf(fov[e][j])/want:0;
            if(!isfinite(ratios[4*e+j])||fabsf(ratios[4*e+j]-1.06f)>.002f)calibrated=0;
        }
        uint64_t n=atomic_fetch_add(calibrated?&g.native_fov_calibrated:&g.native_fov_uncalibrated,1);
        if(n<4)VLOG("[quest-fov] calibrated %d ray ratios %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f",calibrated,ratios[0],ratios[1],ratios[2],ratios[3],ratios[4],ratios[5],ratios[6],ratios[7]);
    }
#ifdef TOTK_VR_143
    vr_views calibrated_views;int have_calibrated_views=vr_link_views(&calibrated_views);
#endif
    pthread_mutex_lock(&g.mu);
    int s=-1;
#ifdef TOTK_VR_143
    const int published=latest_picture();
    /* Keep the published picture. Other copies may be replaced, oldest first. */
    for(int i=0;i<SRC_SLOTS;i++)if(i!=published&&!g.writing[i]&&!g.readers[i]&&
        (s<0||(!g.seq[i]&&g.seq[s])||(!!g.seq[i]==!!g.seq[s]&&g.src_order[i]<g.src_order[s])))s=i;
#else
    int latest=latest_slot(),l0=latest_slot_eye(0),l1=latest_slot_eye(1);
    for (int i = 0; i < SRC_SLOTS && s < 0; i++) if (i != latest && i != l0 && i != l1 && !g.writing[i] && !g.readers[i]) s = i;
#endif
    if (s >= 0) {
        g.src_both[s]=0;
#ifdef TOTK_VR_143
        if(!stereo){
            __typeof__(g.frame_projection) projection=g.ticket_projection[ticket%64];
            if(projection.valid&&have_calibrated_views){float both[4];vr_projection_union(calibrated_views.fov,both);
                g.src_both[s]=vr_projection_eye_grid(projection.fov,both,1.06f);}
            if(projection.valid){memcpy(g.src_fov[s][0],projection.fov,sizeof projection.fov);memcpy(g.src_rotation[s][0],projection.rotation,sizeof projection.rotation);}
        }
#endif
        g.src_menu_aspect[s]=kind==VR_NATIVE_MENU&&isfinite(menu_aspect)&&menu_aspect>0?menu_aspect:0; g.writing[s] = 1; g.seq[s] = 0; g.src_stereo[s] = kind; g.src_oriented[s] = kind == VR_NATIVE_WORLD && rotation;
                  if (g.src_oriented[s]) memcpy(g.src_rotation[s], rotation, sizeof g.src_rotation[s]);
                  if (stereo) { g.src_used[s] = atomic_exchange(&g.stereo_seq, 0); g.src_eye[s] = -1;   // the pair's head seq (vr_source_stereo_view), 0 unknown
                      if (kind == VR_NATIVE_WORLD) memcpy(g.src_fov[s], fov, sizeof g.src_fov[s]);
                      else memset(g.src_fov[s], 0, sizeof g.src_fov[s]); }
                  else { g.src_used[s] = g_vr_headlook ? atomic_load(&g.ticket_seq[ticket % 64]) : 0;   // 0: not matched, placed by the newest pose
                         g.src_scene[s] = atomic_exchange(&g.ticket_scene[ticket % 64], 0); g.src_dref[s] = atomic_exchange(&g.ticket_depth[ticket % 64], 0);   // depth stereo: 0 none
                         g.src_eye[s] = atomic_exchange(&g.ticket_eye[ticket % 64], 0) - 1; }
                  g.src_order[s]=stereo?++g.capture_order:g.ticket_order[ticket%64];   /* a native pair is encoded at its place in the replay order, before its frame's present */
    }   // B1: the eye it was rendered for, -1 not known
    pthread_mutex_unlock(&g.mu);
    if (s < 0) return -1;
    id<MTLTexture> t = g.src[s];
    if (!t || t.width != w || t.height != h || t.pixelFormat != src.pixelFormat || (t.textureType == MTLTextureType2DArray) != stereo) {
        id<MTLTexture> old=t;
        t = src_tex(w, h, src.pixelFormat, stereo);
        if (!t) { pthread_mutex_lock(&g.mu); g.writing[s] = 0; pthread_mutex_unlock(&g.mu); return -1; }
        vr_residency_replace(old,t);
        g.src[s] = t;   // the old one is not read: readers[s] was 0
        for (int k = 0; k < 2; k++) g.src_views[s][k] = stereo ?
            [t newTextureViewWithPixelFormat:t.pixelFormat textureType:MTLTextureType2D levels:NSMakeRange(0, t.mipmapLevelCount) slices:NSMakeRange(k, 1)] : nil;
        if (stereo && (!g.src_views[s][0] || !g.src_views[s][1])) {
            VLOG("native stereo slice views could not be created");
            pthread_mutex_lock(&g.mu); g.writing[s] = 0; pthread_mutex_unlock(&g.mu); g.failed = 1; return -1;
        }
    }
    id<MTL4ComputeCommandEncoder> e = [cb computeCommandEncoder];
    [e barrierAfterQueueStages:MTLStageAll beforeStages:MTLStageAll visibilityOptions:MTL4VisibilityOptionDevice];
    for (int k = 0; k < (stereo ? 2 : 1); k++)
        [e copyFromTexture:src sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(x + k * w, y, 0) sourceSize:MTLSizeMake(w, h, 1)
                 toTexture:t destinationSlice:k destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
    [e barrierAfterEncoderStages:MTLStageBlit beforeEncoderStages:MTLStageBlit visibilityOptions:MTL4VisibilityOptionDevice];
    [e generateMipmapsForTexture:t];
    [e endEncoding];
    return s;
}

void vr_source_done(int s, int ok) {
    if (s < 0 || s >= SRC_SLOTS) return;
    pthread_mutex_lock(&g.mu); const int stereo = g.src_stereo[s];
    g.writing[s] = 0; if (ok) g.seq[s] = ++g.next_seq; pthread_mutex_unlock(&g.mu);
    if (ok) atomic_fetch_add(&g.copies, 1);
    if (ok && stereo == VR_NATIVE_WORLD) atomic_fetch_add(&g.native_pairs, 1);
    if (ok && stereo == VR_NATIVE_MENU) atomic_fetch_add(&g.native_menu_pairs, 1);
}

// ---- VR thread ----
static IOSurfaceRef make_surface(int w, int h) {
    size_t bpr = IOSurfaceAlignProperty(kIOSurfaceBytesPerRow, (size_t)w * 4);
    /* Global so the streamer (another process) finds it with IOSurfaceLookup, as BasaltVR's own runtime does; the key is
       spelled out because kIOSurfaceIsGlobal is deprecated. */
    NSDictionary *p = @{ (__bridge NSString *)kIOSurfaceWidth: @(w), (__bridge NSString *)kIOSurfaceHeight: @(h),
                         (__bridge NSString *)kIOSurfaceBytesPerElement: @4, (__bridge NSString *)kIOSurfaceBytesPerRow: @(bpr),
                         (__bridge NSString *)kIOSurfacePixelFormat: @((uint32_t)'BGRA'), @"IOSurfaceIsGlobal": @YES };
    return IOSurfaceCreate((__bridge CFDictionaryRef)p);
}

static int setup_gpu(void) {
    NSError *e = nil;
    static const char *msl =
        "#include <metal_stdlib>\nusing namespace metal;\n"
        "struct U { float4x4 m; float4 c, r, u, uvs; };\n"
        "struct O { float4 pos [[position]]; float2 uv; };\n"
        "vertex O vr_vs(uint i [[vertex_id]], constant U &u [[buffer(0)]]) {\n"
        "  float2 t = float2(i & 1, i >> 1);\n"   // 0 (0,0) 1 (1,0) 2 (0,1) 3 (1,1): triangle strip, top-left first
        "  float3 w = u.c.xyz + (t.x - 0.5) * u.r.xyz + (0.5 - t.y) * u.u.xyz;\n"
        "  O o; o.pos = u.m * float4(w, 1.0); o.uv = t * u.uvs.xy + u.uvs.zw; return o; }\n"
        "fragment float4 vr_fs(O i [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) {\n"
        "  return float4(t.sample(s, i.uv).rgb, 1.0); }\n"
        "fragment float4 vr_fs_linear(O i [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) {\n"
        "  float3 c = max(t.sample(s, i.uv).rgb, float3(0));\n"
        "  return float4(select(1.055 * pow(c, float3(1.0 / 2.4)) - 0.055, 12.92 * c, c <= 0.0031308), 1); }\n"
        /* a screen curved around the viewer: c = its circle's centre, c.w the radius, r = its right axis, r.w the half angle */
        "vertex O vr_vs_arc(uint i [[vertex_id]], constant U &u [[buffer(0)]]) {\n"
        "  float2 t = float2(float(i >> 1) / 48.0, float(i & 1));\n"
        "  float a = (t.x - 0.5) * 2.0 * u.r.w; float3 up = normalize(u.u.xyz), fw = cross(up, u.r.xyz);\n"
        "  float3 w = u.c.xyz + u.c.w * (sin(a) * u.r.xyz + cos(a) * fw) + (0.5 - t.y) * u.u.xyz;\n"
        "  O o; o.pos = u.m * float4(w, 1.0); o.uv = t * u.uvs.xy + u.uvs.zw; return o; }\n"
        "fragment float4 vr_fs_hud(O i [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) {\n"
        "  float4 c = t.sample(s, i.uv); return float4(c.rgb * c.a, c.a); }\n"
        /* a picture whose colours are already multiplied by its alpha, faded by k.x (the wrist panel) */
        "fragment float4 vr_fs_pre(O i [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]], constant float4 &k [[buffer(0)]]) {\n"
        "  return t.sample(s, i.uv) * k.x; }\n"
        /* the comfort ring: uv is the tangent from straight ahead; dark from k.x out to twice that, as strong as k.y */
        "fragment float4 vr_fs_ring(O i [[stage_in]], constant float4 &k [[buffer(0)]]) {\n"
        "  return float4(0.0, 0.0, 0.0, smoothstep(k.x, 2.0 * k.x, length(i.uv)) * k.y); }\n";
    id<MTLLibrary> lib = [g.dev newLibraryWithSource:@(msl) options:[MTLCompileOptions new] error:&e];
    MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
    pd.vertexFunction = [lib newFunctionWithName:@"vr_vs"]; pd.fragmentFunction = [lib newFunctionWithName:@"vr_fs"];
    pd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    g.ps = lib ? [g.dev newRenderPipelineStateWithDescriptor:pd error:&e] : nil;
    pd.fragmentFunction = [lib newFunctionWithName:@"vr_fs_linear"];
    g.ps_linear = lib ? [g.dev newRenderPipelineStateWithDescriptor:pd error:&e] : nil;
    pd.fragmentFunction = [lib newFunctionWithName:@"vr_fs_hud"];
    pd.colorAttachments[0].blendingEnabled = YES;   /* the game's HUD over the world (premultiplied) */
    pd.colorAttachments[0].sourceRGBBlendFactor = pd.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
    pd.colorAttachments[0].destinationRGBBlendFactor = pd.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    g.ps_hud = lib ? [g.dev newRenderPipelineStateWithDescriptor:pd error:&e] : nil;
    pd.fragmentFunction = [lib newFunctionWithName:@"vr_fs_pre"];
    g.ps_pre = lib ? [g.dev newRenderPipelineStateWithDescriptor:pd error:&e] : nil;
    pd.fragmentFunction = [lib newFunctionWithName:@"vr_fs_ring"];
    g.ps_ring = lib ? [g.dev newRenderPipelineStateWithDescriptor:pd error:&e] : nil;
    pd.colorAttachments[0].blendingEnabled = NO;
    pd.vertexFunction = [lib newFunctionWithName:@"vr_vs_arc"]; pd.fragmentFunction = [lib newFunctionWithName:@"vr_fs"];
    g.ps_arc = lib ? [g.dev newRenderPipelineStateWithDescriptor:pd error:&e] : nil;
    MTLSamplerDescriptor *sd = [MTLSamplerDescriptor new]; sd.minFilter = sd.magFilter = MTLSamplerMinMagFilterLinear;
    sd.mipFilter = MTLSamplerMipFilterLinear; sd.maxAnisotropy = 8;
    sd.sAddressMode = sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
    g.smp = [g.dev newSamplerStateWithDescriptor:sd];
    g.q = [g.dev newCommandQueue];
    if (!g.ps || !g.ps_linear || !g.smp || !g.q) { VLOG("【红】not available: %s", e ? e.localizedDescription.UTF8String : "Metal objects"); return 0; }
    return 1;
}

static int setup_images(void) {
    uint32_t ids[IMAGES];
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:(NSUInteger)(2 * g.eye_w) height:(NSUInteger)g.eye_h mipmapped:NO];
    d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead; d.storageMode = MTLStorageModeShared;
    for (int i = 0; i < IMAGES; i++) {
        g.surf[i] = make_surface(2 * g.eye_w, g.eye_h);
        g.img[i] = g.surf[i] ? [g.dev newTextureWithDescriptor:d iosurface:g.surf[i] plane:0] : nil;
        if (!g.img[i]) { VLOG("【红】headset image %d (%dx%d IOSurface) could not be made", i, 2 * g.eye_w, g.eye_h); return 0; }
        ids[i] = IOSurfaceGetID(g.surf[i]); g.img_frame[i] = 0;
    }
    if (vr_link_create_swapchain(SWAPCHAIN_ID, (uint32_t)(2 * g.eye_w), (uint32_t)g.eye_h, VR_LINK_FORMAT_BGRA8, IMAGES, ids)) {
        VLOG("【红】the streamer did not take our images (swapchain not acknowledged)"); return 0; }
    return 1;
}

static id<MTLTexture> sample_view(id<MTLTexture> t) {   // sRGB pictures are sampled as stored: the headset image is not sRGB either
    MTLPixelFormat f = t.pixelFormat;
    if (f == MTLPixelFormatRGBA8Unorm_sRGB) return [t newTextureViewWithPixelFormat:MTLPixelFormatRGBA8Unorm];
    if (f == MTLPixelFormatBGRA8Unorm_sRGB) return [t newTextureViewWithPixelFormat:MTLPixelFormatBGRA8Unorm];
    return t;
}

/* The settings panel in the headset (runtime/settings_panel.h settings_vr_capture): its latest bitmap, uploaded by the
   VR thread when it changed, drawn in the middle of the view over the picture. */
static pthread_mutex_t g_panel_mu = PTHREAD_MUTEX_INITIALIZER;
static uint8_t *g_panel_px; static size_t g_panel_cap; static int g_panel_w, g_panel_h, g_panel_dirty, g_panel_on;
static id<MTLTexture> g_panel_tex;
void vr_panel_image(const void *bgra, int w, int h, int stride) {
    pthread_mutex_lock(&g_panel_mu);
    if (!bgra || w <= 0 || h <= 0 || stride < w * 4) g_panel_on = 0;
    else {
        size_t need = (size_t)w * h * 4;
        if (need > g_panel_cap) { uint8_t *nb = realloc(g_panel_px, need); if (nb) { g_panel_px = nb; g_panel_cap = need; } }
        if (need <= g_panel_cap) {
            for (int y = 0; y < h; y++) memcpy(g_panel_px + (size_t)y * w * 4, (const uint8_t *)bgra + (size_t)y * stride, (size_t)w * 4);
            g_panel_w = w; g_panel_h = h; g_panel_dirty = 1; g_panel_on = 1;
        }
    }
    pthread_mutex_unlock(&g_panel_mu);
}
static id<MTLTexture> panel_update(int *w, int *h) {   // VR thread, between frames
    pthread_mutex_lock(&g_panel_mu);
    if (!g_panel_on) { pthread_mutex_unlock(&g_panel_mu); return nil; }
    if (g_panel_dirty) {
        if (!g_panel_tex || (int)g_panel_tex.width != g_panel_w || (int)g_panel_tex.height != g_panel_h) {
            MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:(NSUInteger)g_panel_w height:(NSUInteger)g_panel_h mipmapped:NO];
            d.usage = MTLTextureUsageShaderRead; d.storageMode = MTLStorageModeShared; g_panel_tex = [g.dev newTextureWithDescriptor:d];
        }
        if (g_panel_tex) [g_panel_tex replaceRegion:MTLRegionMake2D(0, 0, (NSUInteger)g_panel_w, (NSUInteger)g_panel_h) mipmapLevel:0 withBytes:g_panel_px bytesPerRow:(NSUInteger)g_panel_w * 4];
        g_panel_dirty = 0;
    }
    *w = g_panel_w; *h = g_panel_h;
    pthread_mutex_unlock(&g_panel_mu);
    return g_panel_tex;
}
typedef struct { float m[16]; float c[4], r[4], u[4], uvs[4]; } quad_u;

/* The FPS readout under the screen (user, first Quest 3 try: "看不到fps"): the window's corner box lines are drawn by
   the Mac window, not into the picture, so they are rasterised here with the same 5x7 font, plus our own line. */
enum { HUD_TEX_W = FPS_OVERLAY_TEX_W, HUD_TEX_H = 2 * FPS_OVERLAY_TEX_H, HUD_SCALE = 3 };
static id<MTLTexture> hud_update(void) {   // VR thread, between frames (the GPU is done with the texture)
    if (!fps_overlay_hints_enabled()) return nil;
    uint64_t now = now_ns();
    if (g.hud[0] && now - g.hud_at < 500000000ull) return g.hud[0];
    uint64_t frames = atomic_load(&g.frames), copies = atomic_load(&g.copies);
    double dt = g.hud_at ? (now - g.hud_at) / 1e9 : 0;
    char l0[96] = "", l1[96]; int hl = 0;
    if (!hud_snapshot(HUD_FPS, l0, sizeof l0, &hl) || !fps_overlay_line_pixel_font(l0)) {
        int f = fps_overlay_value(); if (f >= 0) snprintf(l0, sizeof l0, "FPS %d", f); else snprintf(l0, sizeof l0, "FPS --");
    }
#ifdef TOTK_VR_143
    /* Which way the stereo is made now, in front of the frame rate (user 2026-11-22: "fps 面板显示 u变化的 方式名称 让我知道
       按u之后 现在是什么方式"; key U, runtime/input.c). Added after the pixel-font test above: the line goes to the system font. */
    { extern int mtl_stereo_project(void); char t[sizeof l0];
      snprintf(t, sizeof t, "%s  %s", vr_dstereo() ? "深度重投影" : mtl_stereo_project() ? "每眼重画" : "单画面", l0); memcpy(l0, t, sizeof l0); }
#endif
    /* What the Quest reports it showed (user 2026-10-30: "quest里 vr 还是显示72帧 为什么？": this line was the frames the
       Mac handed to the streamer, not what the headset showed); the frames sent after it. */
    const int sent = dt > 0 ? (int)((frames - g.hud_frames) / dt + 0.5) : 0; float qs, ql;
    if (vr_link_headset(&qs, &ql)) {
        if (qs > 0) snprintf(l1, sizeof l1, "QUEST %d FPS %dMS  SENT %d  %dx%d", (int)(qs + 0.5f), (int)(ql + 0.5f), sent, g.eye_w, g.eye_h);
        else snprintf(l1, sizeof l1, "QUEST NO PICTURE  SENT %d", sent);
    } else snprintf(l1, sizeof l1, "VR SENT %d FPS  %dx%d", sent, g.eye_w, g.eye_h);
    (void)copies;
    g.hud_at = now; g.hud_frames = frames;
    if (!g.hud[0]) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:HUD_TEX_W height:HUD_TEX_H mipmapped:NO];
        d.usage = MTLTextureUsageShaderRead; d.storageMode = MTLStorageModeShared;
        g.hud[0] = [g.dev newTextureWithDescriptor:d];
        if (!g.hud[0]) return nil;
    }
    static uint8_t px[HUD_TEX_W * HUD_TEX_H * 4];
    memset(px, 0, sizeof px);
    int w0 = 0, h0 = 0, w1 = 0, h1 = 0;
    fps_overlay_raster_line_tex(l0, hl, HUD_SCALE, px, HUD_TEX_W, FPS_OVERLAY_TEX_H, &w0, &h0);
    fps_overlay_raster_line_tex(l1, 0, HUD_SCALE, px + (size_t)h0 * HUD_TEX_W * 4, HUD_TEX_W, HUD_TEX_H - h0, &w1, &h1);
    g.hud_w = w0 > w1 ? w0 : w1; g.hud_h = h0 + h1;
    [g.hud[0] replaceRegion:MTLRegionMake2D(0, 0, HUD_TEX_W, HUD_TEX_H) mipmapLevel:0 withBytes:px bytesPerRow:HUD_TEX_W * 4];
    return g.hud[0];
}
/* The readout's quad: centred under the picture, in the picture's own plane (stage 1: an upright screen; stage 2: a plane
   turned with the head), its texels scaled with the picture's height (about 4 cm text on the 1.5 m screen at 2 m). */
static int hud_quad(quad_u *u) {
    if (g.hud_w <= 0 || g.hud_h <= 0) return 0;
    float rl = sqrtf(g.right[0] * g.right[0] + g.right[1] * g.right[1] + g.right[2] * g.right[2]);
    float ul = sqrtf(g.up[0] * g.up[0] + g.up[1] * g.up[1] + g.up[2] * g.up[2]);
    if (rl < 1e-4f || ul < 1e-4f) return 0;
    /* Stage 2 (the picture fills the view): inside the picture, 30% of its height below the centre, about 1.2 degrees
       tall; below the picture it was out of sight (user, first 2K try: "看不到fps了"). */
    const int in = g.hud_inside;
    const float k = (in ? 0.00045f : 0.0014f) * ul, hw = g.hud_w * k, hh = g.hud_h * k, gap = 0.035f * ul;
    for (int i = 0; i < 3; i++) {
        float ru = g.right[i] / rl, uu = g.up[i] / ul;
        u->r[i] = ru * hw; u->u[i] = uu * hh;
        u->c[i] = in ? g.center[i] - g.up[i] * 0.30f : g.center[i] - g.up[i] * 0.5f - uu * (gap + hh * 0.5f);
    }
    u->uvs[0] = (float)g.hud_w / HUD_TEX_W; u->uvs[1] = (float)g.hud_h / HUD_TEX_H;
    return 1;
}

/* The Mac window shows what the headset gets (user 2026-10-29: "屏幕 显示 类似vr 那种 两个屏幕"): the newest image handed to
   the streamer, both eyes side by side; runtime/frontend.m puts it on a layer over the game's picture (vr_mirror_copy).
   The VR page's row "Mac 屏幕" switches it, kept in TOTK_VR_MIRROR (<data>/vr-mirror.txt: 1 / 0); on by default. */
static pthread_mutex_t g_mirror_mu = PTHREAD_MUTEX_INITIALIZER;
static IOSurfaceRef g_mirror_surf;
static void mirror_note(IOSurfaceRef s) { pthread_mutex_lock(&g_mirror_mu); g_mirror_surf = s; pthread_mutex_unlock(&g_mirror_mu); }
/* 0: the game's picture; 1: both eyes side by side; 2: the left eye's middle at 16:9 (for recording, as BetterVR's
   "recording mode"; runtime/frontend.m crops it with the layer's contentsRect). */
int vr_mirror_mode(void) { int m = vr_option("mirror", 1); return m < 0 || m > 2 ? 1 : m; }
void vr_set_mirror_mode(int m) {
    vr_option_set("mirror", m < 0 || m > 2 ? 1 : m);
    VLOG("the Mac window shows %s", m == 1 ? "both eyes as the headset gets them" : m == 2 ? "one eye at 16:9" : "the game's picture");
}
double vr_mirror_aspect(void) { return g.eye_w > 0 && g.eye_h > 0 ? 2.0 * g.eye_w / g.eye_h : 2; }   // the whole image: both eyes side by side
/* "显示 Quest 画面" (user 2026-10-30: on, the Mac shows what the lenses show, each eye in its ellipse; off, "就是 不遮挡状态":
   both eyes uncovered). Option quest_view, off by default. */
#if defined(BOTW_VR) || defined(TOTK_VR_143)
int vr_quest_view(void) { return 0; }
void vr_set_quest_view(int on) { (void)on; }
int vr_quest_zoom(void) { return 1; }
void vr_set_quest_zoom(int x) { (void)x; }
#else
int vr_quest_view(void) { return vr_option("quest_view", 0) != 0; }
/* How much larger the Mac window shows each eye's middle with "显示 Quest 画面" (user 2026-10-30: "设置里可以调 2倍 到 10 倍"):
   option quest_zoom, 2..10, 5 by default (user 2026-10-30: "默认 改成 5倍"). */
int vr_quest_zoom(void) { int x = vr_option("quest_zoom", 5); return x < 2 ? 2 : x > 10 ? 10 : x; }
void vr_set_quest_zoom(int x) { x = x < 2 ? 2 : x > 10 ? 10 : x; vr_option_set("quest_zoom", x); VLOG("the Mac window: each eye's middle %dx larger", x); }
#endif
/* The camera's spring on the head (user 2026-11-02: "vr cam 和 头部 绑定的 太死 晃动的厉害 如何 用 弹性 解决？"): the time
   constant of a critically damped spring on the eyes' offset from his position (the head bone's few cm of bob running
   and walking), in ms, 0 = bound rigidly; option eye_spring, 300 by default (the user on the Quest, 2026-11-02: "设置 300"); the VR page's slider, "flag vr_eye_spring". */
int vr_eye_spring_ms(void) { int x = vr_option("eye_spring", 300); return x < 0 ? 0 : x > 400 ? 400 : x; }
void vr_set_eye_spring_ms(int ms) { ms = ms < 0 ? 0 : ms > 400 ? 400 : ms; vr_option_set("eye_spring", ms); VLOG("first person: the camera's spring on the head %d ms%s", ms, ms ? "" : " (bound rigidly)"); }
_Atomic int g_spring_dev_mm;   // diagnostic: the most the spring kept the camera off the head bone's eyes since the last statistics line
#if !defined(BOTW_VR) && !defined(TOTK_VR_143)
void vr_set_quest_view(int on) { vr_option_set("quest_view", on != 0); if (vr_mirror_mode() != 1) vr_set_mirror_mode(1); VLOG("the Mac window: both eyes %s", on ? "as the lenses show them" : "uncovered"); }
#endif
void vr_mirror_crop(double out[4]) {   // the shown part of the image (unit coordinates): all, or the left eye's middle at 16:9
    out[0] = out[1] = 0; out[2] = out[3] = 1;
    if (vr_mirror_mode() != 2 || g.eye_w <= 0 || g.eye_h <= 0) return;
    double ch = fmin((double)g.eye_h, g.eye_w * 9.0 / 16);
    out[1] = (g.eye_h - ch) / 2 / g.eye_h; out[2] = 0.5; out[3] = ch / g.eye_h;
}
IOSurfaceRef vr_mirror_copy(void) {   // +1 (CFRelease it), or NULL: mirror off or no frame yet
    if (!vr_mirror_mode()) return NULL;
    pthread_mutex_lock(&g_mirror_mu); IOSurfaceRef s = g_mirror_surf; if (s) CFRetain(s); pthread_mutex_unlock(&g_mirror_mu);
    return s;
}
/* "显示 Quest 画面" on the Mac (user 2026-10-30: "如何 把这个 远处 变清楚 不要 一直晃动", "开始 2根本改法"): an image of its
   own, both eyes side by side at half the headset's eye size, each eye's middle vr_quest_zoom() times larger, drawn from
   the game's picture at the head pose that picture was rendered with. Before, the window enlarged the middle of the
   headset image, which is placed at the current head pose 72 times a second: the tracking's small noise shook it, and
   the game's picture was resampled twice (into the headset image, then by the window). Three images in turn; the window
   shows the newest. */
#if !defined(BOTW_VR) && !defined(TOTK_VR_143)
enum { MAC_IMAGES = 3 };
static IOSurfaceRef g_mac_surf[MAC_IMAGES]; static id<MTLTexture> g_mac_img[MAC_IMAGES]; static int g_mac_i, g_mac_w, g_mac_h;
static int mac_view_wanted(void) { return vr_mirror_mode() == 1 && vr_quest_view(); }
static int mac_image(void) {   // the ring's next index (made at half the headset's eye size), or -1
    const int w = g.eye_w / 2, h = g.eye_h / 2;
    if (w <= 0 || h <= 0) return -1;
    if (w != g_mac_w || h != g_mac_h) {   // the headset's size changed: the window lets go of the old images first
        mirror_note(NULL);
        for (int i = 0; i < MAC_IMAGES; i++) { g_mac_img[i] = nil; if (g_mac_surf[i]) CFRelease(g_mac_surf[i]); g_mac_surf[i] = NULL; }
        g_mac_w = w; g_mac_h = h;
    }
    const int i = g_mac_i; g_mac_i = (g_mac_i + 1) % MAC_IMAGES;
    if (!g_mac_img[i]) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:(NSUInteger)(2 * w) height:(NSUInteger)h mipmapped:NO];
        d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead; d.storageMode = MTLStorageModeShared;
        g_mac_surf[i] = make_surface(2 * w, h);
        g_mac_img[i] = g_mac_surf[i] ? [g.dev newTextureWithDescriptor:d iosurface:g_mac_surf[i] plane:0] : nil;
        if (!g_mac_img[i]) { VLOG("【红】the Mac view's image (%dx%d IOSurface) could not be made", 2 * w, h); return -1; }
    }
    return i;
}
/* An eye's field of view (OpenXR angles: left, right, up, down) narrowed z times around the middle of its image. */
static void zoom_fov(const float fov[4], float z, float out[4]) {
    const float L = tanf(fov[0]), R = tanf(fov[1]), U = tanf(fov[2]), D = tanf(fov[3]), cx = (L + R) / 2, cy = (U + D) / 2;
    out[0] = atanf(cx + (L - cx) / z); out[1] = atanf(cx + (R - cx) / z); out[2] = atanf(cy + (U - cy) / z); out[3] = atanf(cy + (D - cy) / z);
}
#endif
/* An eye's picture placed (VR thread; stage 2): the head pose it was rendered with, and with B1 (alternating eyes) moved
   to the eye it was rendered for (the hook moved the camera there by half the IPD, vr_camera.h eye_half), so the
   picture sits exactly where that eye saw it from. Sets g.center / right / up, which the HUD and the panel follow. */
static void place_picture(id<MTLTexture> pic, uint32_t used, int pic_eye, float half) {
#if !defined(BOTW_VR) && !defined(TOTK_VR_143)
    /* Head look without a native eye path (Ocarina of Time, the older TotK versions): a world picture goes where the
       head looked when it was rendered (its matched pose), so it stays put in the world while the head turns. 9fe3fdc1
       (2026-11-06) left only the room's big screen here, made for TotK 1.4.3's native path: with OOT's head look the
       picture stayed fixed in the room and turned out of view (vr01, 2026-11-22: the stand-in headset turning 20 degrees
       a second saw a sliver at 40 s and black at 60 s). Pictures with no matched pose (title, loading) keep the screen. */
    if (pic && used && g_vr_headlook) {
        vr_pose p = g.hl_pose[used % 64];
        if (pic_eye >= 0 && half > 0) { const float ex[3] = { pic_eye ? half : -half, 0, 0 }; float o[3]; qrot(p.q, ex, o); for (int k = 0; k < 3; k++) p.p[k] += o[k]; }
        headlook_place(&p, (double)pic.width / pic.height);
        return;
    }
#endif
    (void)used;(void)pic_eye;(void)half;
    memcpy(g.center,g.menu_center,sizeof g.center);memcpy(g.right,g.menu_right,sizeof g.right);memcpy(g.up,g.menu_up,sizeof g.up);
    if(pic && pic.width && pic.height){
        float w=sqrtf(vr_dot3(g.right,g.right)),h=sqrtf(vr_dot3(g.up,g.up));
        float aspect=g.menu_picture_aspect>0?g.menu_picture_aspect:(float)pic.width/pic.height;
        if(h>0)for(int i=0;i<3;i++)g.up[i]*=w/(aspect*h);
    }
}
/* The source rays carry the GPU view that actually rendered these pixels.
   Rotate those rays into the latest controlled game view before submitting
   the newest headset pose; otherwise repeated game frames move with the head. */
static void place_native_picture(const vr_pose *eye, const float fov[4], const float delta[9]) {
    float c[3],x[3],y[3];vr_projection_plane(fov,c,x,y);
    if(delta){vr_rotation_apply(delta,c);vr_rotation_apply(delta,x);vr_rotation_apply(delta,y);}
    qrot(eye->q, c, g.center); qrot(eye->q, x, g.right); qrot(eye->q, y, g.up);
    for (int k = 0; k < 3; k++) g.center[k] += eye->p[k];
    g.hud_inside = 1;
}
/* One eye's picture: the flat plane placed by place_picture (VR thread). */
static void draw_picture(id<MTLRenderCommandEncoder> e, const quad_u *u, id<MTLTexture> pic) {
    /* Labo's canvas is linear R11G11B10F. Its original window attachment is
       sRGB, whereas the streamer's BGRA IOSurface stores already encoded bytes. */
#if defined(GAME_BOTW190) || defined(GAME_BOTW2)
    /* 1.9.0 / NS2's canvas is RGB10A2 (keys02: format 90) and also linear: its lens pass writes it to an sRGB window image. */
    const int linear = pic.pixelFormat == MTLPixelFormatRG11B10Float || pic.pixelFormat == MTLPixelFormatRGB10A2Unorm;
#else
    const int linear = pic.pixelFormat == MTLPixelFormatRG11B10Float;
#endif
    [e setRenderPipelineState:linear ? g.ps_linear : g.ps]; [e setVertexBytes:u length:sizeof *u atIndex:0];
    [e setFragmentTexture:pic atIndex:0]; [e setFragmentSamplerState:g.smp atIndex:0];
    [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    if (linear) [e setRenderPipelineState:g.ps]; /* The host HUD and settings panel already contain encoded colours. */
}
#ifdef GAME_OOT
#include "../runtime/oot_vr_hud.h"
#include "oot_vr_menu_draw.h"   /* the VR menu and the big screen's drag (vr.md rows 90, 4) */
/* The game's HUD on its panel (oot_vr_hud.h), over the picture of this eye. */
static oot_hud_state g_hud_panel; static uint64_t g_hud_at;
static float g_hud_yaw;
static void oot_hud_update(const vr_pose *head) {   /* VR thread, once per headset frame */
    const float nz[3] = { 0, 0, -1 }; float f[3]; qrot(head->q, nz, f);
    const uint64_t t = now_ns(); const float dt = g_hud_at ? (float)((t - g_hud_at) / 1e9) : 0; g_hud_at = t;
    if (f[0] * f[0] + f[2] * f[2] > 1e-4f) g_hud_yaw = oot_hud_follow(&g_hud_panel, oot_hud_heading(f), dt);
}
static void oot_hud_draw(id<MTLRenderCommandEncoder> e, const float m[16], const float eye_head[3], id<MTLTexture> hud) {
    if (!hud || !g.ps_hud) return;
    const oot_hud_quad q = oot_hud_place(eye_head, g_hud_yaw, (float)vr_oot_hud_deg());
    quad_u u; memcpy(u.m, m, sizeof u.m);
    memcpy(u.c, q.center, 12); memcpy(u.r, q.right, 12); memcpy(u.u, q.up, 12); u.c[3] = u.r[3] = u.u[3] = 0;
    oot_hud_band((float)hud.width, (float)hud.height, u.uvs);
    [e setRenderPipelineState:g.ps_hud]; [e setVertexBytes:&u length:sizeof u atIndex:0];
    [e setFragmentTexture:hud atIndex:0]; [e setFragmentSamplerState:g.smp atIndex:0];
    [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    [e setRenderPipelineState:g.ps];
}
static id<MTLTexture> g_oot_hud_tex;   /* this headset frame's HUD layer, nil without one */
/* A picture with no head pose of its own (title, loading, menus, the big screen): the whole canvas on a screen curved around the
   viewer, 3 m away (oot_arc_size), where place_screen put it. */
static int oot_arc_draw(id<MTLRenderCommandEncoder> e, const float m[16], id<MTLTexture> pic) {
    if (!g.ps_arc || !pic || pic.pixelFormat == MTLPixelFormatRG11B10Float) return 0;
    const float rl = sqrtf(vr_dot3(g.menu_right, g.menu_right)); if (rl < 1e-3f) return 0;
    const float R = OOT_ARC_RADIUS_M;
    float half, height; oot_arc_size((float)pic.width, (float)pic.height, oot_scr_deg(), &half, &height);
    /* back to the viewer from place_screen's 2 m, turned and raised as the player dragged it (oot_vr_menu_draw.h; 0 0 as before) */
    oot_arc_frame f; if (!oot_scr_frame(half, height, &f)) return 0;
    quad_u u; memcpy(u.m, m, sizeof u.m);
    for (int i = 0; i < 3; i++) { u.c[i] = i == 1 ? f.cy : f.o[i]; u.r[i] = f.x[i]; u.u[i] = i == 1 ? height : 0; }
    u.c[3] = R; u.r[3] = half; u.u[3] = 0;
    u.uvs[0] = u.uvs[1] = 1; u.uvs[2] = u.uvs[3] = 0;
    [e setRenderPipelineState:g.ps_arc]; [e setVertexBytes:&u length:sizeof u atIndex:0];
    [e setFragmentTexture:pic atIndex:0]; [e setFragmentSamplerState:g.smp atIndex:0];
    [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:98];
    [e setRenderPipelineState:g.ps];
    return 1;
}
#include "oot_vr_wrist_draw.h"
#include "oot_vr_wheel_draw.h"
#include "oot_vr_window_draw.h"   /* the window view (vr.md row 3) */
#include "oot_vr_winpar_draw.h"   /* and its parallax */
#include "oot_vr_passthrough_draw.h"   /* the room around the screens (vr.md row 4) */
#endif
#if !defined(BOTW_VR) && !defined(TOTK_VR_143)
static void mac_view_encode(id<MTLCommandBuffer> cb, id<MTLTexture> target, const vr_pose *pose, const vr_views *v, id<MTLTexture> __strong *pics, const uint32_t useds[2], const int peye[2], float half, id<MTLTexture> hud, const float native_fov[2][4], const float delta[2][9]) {
    MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
    rp.colorAttachments[0].texture = target; rp.colorAttachments[0].loadAction = MTLLoadActionClear;
    rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1); rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:rp];
    [e setRenderPipelineState:g.ps]; [e setFragmentSamplerState:g.smp atIndex:0];
    const float z = (float)vr_quest_zoom();
    for (int eye = 0; eye < 2; eye++) {
        const float off[3] = { (eye ? 0.5f : -0.5f) * v->ipd, 0, 0 }; float o[3], p[3], f[4]; qrot(pose->q, off, o);
        for (int k = 0; k < 3; k++) p[k] = pose->p[k] + o[k];
        zoom_fov(v->fov[eye], z, f);
        if (!pics[eye]) continue;
        if (native_fov) { vr_pose ep = *pose; memcpy(ep.p, p, sizeof p); place_native_picture(&ep, native_fov[eye], delta ? delta[eye] : NULL); }
        else place_picture(pics[eye], useds[eye], peye[eye], half);
        quad_u u; eye_matrix(pose->q, p, f, u.m);
        memcpy(u.c, g.center, 12); memcpy(u.r, g.right, 12); memcpy(u.u, g.up, 12); u.c[3] = u.r[3] = u.u[3] = 0;
        u.uvs[0] = u.uvs[1] = 1; u.uvs[2] = u.uvs[3] = 0;
        [e setViewport:(MTLViewport){ eye * g_mac_w, 0, g_mac_w, g_mac_h, 0, 1 }];
        draw_picture(e, &u, pics[eye]);
#ifdef GAME_OOT
        oot_hud_draw(e, u.m, p, g_oot_hud_tex);
#endif
        if (hud && hud_quad(&u)) {
            [e setVertexBytes:&u length:sizeof u atIndex:0];
            [e setFragmentTexture:hud atIndex:0];
            [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        }
    }
    [e endEncoding];
}
#endif
/* Paced by the encoder (user 2026-10-30: "让 VR 线程按编码器跟得上的帧率出画面"): the streamer gives a frame's image back
   (FRAME_CONSUMED) only once VideoToolbox has encoded it (BasaltVR streamer App.swift, a local change), and at most
   ENCODER_SLOTS frames are out at once, as many as its encoder holds (Encoder.swift maximumFramesInFlight). With them out
   the VR thread waits for one to come back and renders at once with the newest pose. Before, it rendered on the 72 Hz
   grid regardless and the streamer threw away what its busy encoder could not take, unevenly: hundreds of frames a
   minute with H.264 while the game filled the GPU, felt as an occasional jerk ("带上 会 偶尔抖动"). */
enum { ENCODER_SLOTS = 2 };
static int frames_out(void) {   // takes the frames given back, counts those still out
    uint64_t done[32]; int nd = vr_link_take_consumed(done, 32);
    for (int k = 0; k < nd; k++) for (int i = 0; i < IMAGES; i++) if (g.img_frame[i] == done[k]) g.img_frame[i] = 0;
    int n = 0; for (int i = 0; i < IMAGES; i++) n += g.img_frame[i] != 0;
    return n;
}
static int render_frame(const vr_pose *head, const vr_views *v, uint64_t frame) {
    (void)frames_out();
    int im = -1; for (int i = 0; i < IMAGES && im < 0; i++) if (!g.img_frame[i]) im = i;
    if (im < 0) { atomic_fetch_add(&g.no_image, 1); return 0; }

    /* B1: the hook renders the eyes in turn while afr is on and head look runs; each eye gets its own newest picture */
#ifdef BOTW_VR
    const float half = 0; /* The native renderer owns eye separation. */
    int own = 0;
#elif defined(TOTK_VR_143)
    const float half=0;
    int own=0; /* One picture for both eyes, looked up by each eye's own rays. */
#else
    const int ipd_ok = v->ipd > 0.03f && v->ipd < 0.09f;
    const int afr = g_vr_headlook && vr_afr() && ipd_ok;
    float half = afr ? v->ipd / 2 * vr_ipd_pct() / 100.0f : 0;   // the eye distance the VR page sets (30..200%); depth stereo sets it below
    if (g_vr_headlook) { uint32_t hb; memcpy(&hb, &half, 4); __atomic_store_n((uint32_t *)(void *)&g_vr_headlook->eye_half, hb, __ATOMIC_RELAXED); }   // read by the hook on the game's thread
    int own = afr;
#endif
    int se[2]; id<MTLTexture> pics[2]; uint32_t useds[2]; int peye[2]; float native_fov[2][4],source_rotation[2][9],delta[2][9]; int oriented=0,reproject=0;
    pthread_mutex_lock(&g.mu);
#ifdef TOTK_VR_143
    const int s=latest_picture();
#else
    const int s = latest_slot();
#endif
    const int kind = s >= 0 ? g.src_stereo[s] : VR_NATIVE_NONE;
    const int stereo = kind != VR_NATIVE_NONE; int world = kind == VR_NATIVE_WORLD;
    g.menu_picture_aspect=kind==VR_NATIVE_MENU?g.src_menu_aspect[s]:0;
#ifdef TOTK_VR_143
    /* TotK's UI squeeze is authored for runtime_aspect_now(), independently
       of its portrait texture pixel grid. Use that same display aspect. */
    {extern float runtime_aspect_now(void);float aspect=runtime_aspect_now();g.menu_picture_aspect=aspect>0?aspect:16.0f/9.0f;}
#endif
    if (world) { memcpy(native_fov, g.src_fov[s], sizeof native_fov); oriented=g.src_oriented[s];
        if(oriented)memcpy(source_rotation,g.src_rotation[s],sizeof source_rotation); }
    if (stereo) own = 1;
    for (int k = 0; k < 2; k++) {
        int t = stereo ? s : own ? latest_slot_eye(k) : -1; if (t < 0) t = s;
        se[k] = t; if (t >= 0) g.readers[t]++;
        pics[k] = t >= 0 ? (stereo ? g.src_views[t][k] : g.src[t]) : nil;
        useds[k] = t >= 0 ? g.src_used[t] : 0; peye[k] = stereo ? k : t >= 0 ? g.src_eye[t] : -1;
    }
#if defined(GAME_OOT) || defined(TOTK_VR_143)
    /* depth stereo: the picture's depth copy and its sequence (its eye pictures are made once per sequence) */
    const uint32_t ds_ref = s >= 0 && !stereo && !own ? g.src_dref[s] : 0; const uint64_t ds_seq = s >= 0 ? g.seq[s] : 0;
#endif
#ifdef TOTK_VR_143
    const int ds_world = s >= 0 && !stereo && g.src_both[s];   // one world picture whose rays cover both eyes
#endif
#ifdef TOTK_VR_143
    if(!stereo&&s>=0&&g.src_both[s]){   /* one world picture for both eyes: each eye looks it up by its own rays */
        world=1;oriented=1;
        for(int k=0;k<2;k++){memcpy(native_fov[k],g.src_fov[s][0],sizeof native_fov[k]);memcpy(source_rotation[k],g.src_rotation[s][0],sizeof source_rotation[k]);}
    }
    {static uint64_t traced;uint64_t order=s>=0?g.src_order[s]:0;
        if(order!=traced&&atomic_load(&g.packet_trace)>0){
            traced=order;atomic_fetch_sub(&g.packet_trace,1);atomic_store(&g.packet_delta,1);
            VLOG("[packet] order=%llu mode=%s slot=%d both=%d",
                (unsigned long long)order,world?"world":"flat",s,s>=0?g.src_both[s]:0);
            /* diagnostic (vr_packet_log): what each eye's picture carries, and the head it will be placed for */
            for(int k=0;k<2;k++){const float *f=native_fov[k],*r=source_rotation[k];
                VLOG("[packet]  eye %d fov %.4f %.4f %.4f %.4f rot [%.4f %.4f %.4f | %.4f %.4f %.4f | %.4f %.4f %.4f] oriented %d world %d picture %lux%lu slot %d",k,
                    (double)f[0],(double)f[1],(double)f[2],(double)f[3],(double)r[0],(double)r[1],(double)r[2],(double)r[3],(double)r[4],(double)r[5],(double)r[6],(double)r[7],(double)r[8],oriented,world,
                    (unsigned long)(pics[k]?pics[k].width:0),(unsigned long)(pics[k]?pics[k].height:0),se[k]);}
            VLOG("[packet]  head q %.4f %.4f %.4f %.4f p %.3f %.3f %.3f",(double)head->q[0],(double)head->q[1],(double)head->q[2],(double)head->q[3],(double)head->p[0],(double)head->p[1],(double)head->p[2]);
        }
    }
#endif
    pthread_mutex_unlock(&g.mu);
    /* The game owns its orbit/cutscene base. The headset owns the latest H.
       Their product is the target game view in the source view's coordinates. */
    if(world&&oriented){
        float base[12],target[12];vr_cam_state control;vr_camera_control_read(&control);
        /* The picture was rendered with V = H_k * base_k (H_k the head rotation of its seq k). Its target is the newest
           head on that same base, H_now * base_k: only the head's turn since k is reprojected. With the game camera's
           newest base instead, a camera orbiting the player (the stick) was extrapolated by a pure rotation as well,
           which moved the player, who stays in the middle of every rendered picture, sideways until the next picture
           came (user on the Quest, stereo at 30 fps: "旋转镜头 围绕link ，link总是左右闪烁"). */
        const uint32_t k=useds[0];int head_only=0;
        if(!atomic_load(&g.head_only_off)&&control.on&&k&&g.hl_hseq[k%64]==k){
            const float *hs=g.hl_h[k%64];
            for(int i=0;i<3;i++){for(int j=0;j<3;j++)base[4*i+j]=hs[i]*source_rotation[0][j]+hs[4+i]*source_rotation[0][3+j]+hs[8+i]*source_rotation[0][6+j];base[4*i+3]=0;}
            head_only=1;
        }
        atomic_fetch_add(head_only?&g.native_head_only:&g.native_latest_base,1);
        if(control.on&&(head_only||runtime_vr_base_view(base))){
            vr_view_turn(base,control.h,target);
            reproject=vr_view_reprojection(source_rotation[0],target,delta[0])&&vr_view_reprojection(source_rotation[1],target,delta[1]);
            if(!reproject)atomic_fetch_add(&g.native_bad_rotation,1);
            /* diagnostic: a picture turned far out of the eye's view shows as a dark frame (user: "偶尔还会黑屏一下") */
            if(reproject){float tr0=delta[0][0]+delta[0][4]+delta[0][8];float turn=acosf(fmaxf(-1,fminf(1,(tr0-1)*.5f)))*57.29578f;
                if(turn>25){static uint64_t far;static int said;far++;if(said<40){said++;
                    VLOG("[vr] reprojection turned a picture by %.1f degrees (%s, picture seq %u, head seq now %u); %llu such headset frames so far",(double)turn,head_only?"head only":"the game camera's newest base",k,control.seq,(unsigned long long)far);}}}
            if(reproject&&atomic_exchange(&g.packet_delta,0)){float tr=delta[0][0]+delta[0][4]+delta[0][8];
                VLOG("[packet]  reprojection: %s, picture seq %u, head seq now %u, turn %.3f degrees",head_only?"head only":"the game camera's newest base",k,control.seq,
                    (double)(acosf(fmaxf(-1,fminf(1,(tr-1)*.5f)))*57.29578f));}
        }else atomic_fetch_add(&g.native_no_owner,1);
    }else if(world)atomic_fetch_add(&g.native_no_rotation,1);
    if(world)atomic_fetch_add(reproject?&g.native_reprojected:&g.native_uncompensated,1);
#if !defined(BOTW_VR) && !defined(TOTK_VR_143)
    id<MTLTexture> pic = pics[0]; uint32_t used = useds[0];
#endif
    if (pics[0] && pics[1]) atomic_fetch_add(own && peye[0] == 0 && peye[1] == 1 ? &g.afr_pairs : &g.afr_mono, 1);
    for (int k = 0; k < 2; k++) if (pics[k]) pics[k] = sample_view(pics[k]);

    id<MTLTexture> hud = hud_update();
    int pw = 0, ph = 0; id<MTLTexture> panel = panel_update(&pw, &ph);
    vr_view_submit vs[2];
    id<MTLCommandBuffer> cb = [g.q commandBuffer];
#ifdef GAME_OOT
    /* The HUD leaves the picture before the stereo warp, so it is not bent over the world's depth. */
    g_oot_hud_tex = nil; oot_hud_update(head);
    oot_wrist_update(head, world_camera_running(now_ns()));
    oot_wheel_update(head, world_camera_running(now_ns()));
    oot_vrmenu_update(head);
    if (!own && s >= 0 && pics[0] && g.src_scene[s]) {
        id<MTLTexture> sc = nil, ui = nil;
        if (vr_ui_split(cb, pics[0], ds_seq, g.src_scene[s], &sc, &ui)) { pics[0] = pics[1] = sc; g_oot_hud_tex = ui; }
    }
    /* Depth stereo (vr_depth_stereo.h): a world picture rendered with a head pose (useds) becomes a left and a right
       eye's picture, made from the scene depth of its frame; each is placed straight ahead of its eye as it was when
       the frame was rendered (place_picture with the eye and half the eye distance). Without its depth (title, menus,
       a copy overwritten) the one picture stays for both eyes; vr_ds_stats counts why. */
    if (!own && s >= 0 && pics[0] && useds[0] && g.fov_on > 0 && ipd_ok) {
        id<MTLTexture> eyes[2] = { nil, nil }; const float h = v->ipd / 2 * vr_ipd_pct() / 100.0f;
        /* The view fills the whole picture, squeezed across: the shift is in its pixels across (run pj01: 658.6 px of focal
           length, not the 412.6 of its height), over the picture's full width. */
        const float W = (float)pics[0].width, H = (float)pics[0].height;
        /* in first person the eyes are as far apart as the player's are at Link's scale; the planes stay at the real eyes */
        const float warp = h * (runtime_oot_vr_fp_active && runtime_oot_vr_fp_active() ? vr_oot_world_scale() : 1);
        if (vr_ds_eyes(cb, pics[0], ds_seq, ds_ref, vr_squeezed_tan_y(W, H, g.fov_tanh, g.fov_aspect), W / H, warp, eyes)) { pics[0] = eyes[0]; pics[1] = eyes[1]; peye[0] = 0; peye[1] = 1; half = h; }
    }
#elif defined(TOTK_VR_143)
    /* Depth stereo on TotK 1.4.3's one world picture: its 3D fills the whole picture over rays that are not centred, so
       the focal length is the width over the span of tangents, passed as vr_ds_eyes' height-based tangent and ratio.
       place_native_picture puts the plane relative to each eye: what has no disparity is at infinity, as the warp means. */
    if (ds_world && pics[0] && v->ipd > 0.03f && v->ipd < 0.09f) {
        const float span = tanf(native_fov[0][1]) - tanf(native_fov[0][0]);
        if (span > 0.1f) {
            const float W = (float)pics[0].width, H = (float)pics[0].height, fx = W / span, h = v->ipd / 2 * vr_ipd_pct() / 100.0f;
            id<MTLTexture> eyes[2] = { nil, nil };
            if (vr_ds_eyes(cb, pics[0], ds_seq, ds_ref, H / (2 * fx), W / H, h, eyes)) { pics[0] = eyes[0]; pics[1] = eyes[1]; }
        }
    }
#endif
    id<MTLTexture> eye_target = g.img[im]; MTLClearColor eye_clear = MTLClearColorMake(0.02, 0.02, 0.025, 1);
#ifdef GAME_OOT
    int pt_mode = 0; eye_target = oot_pt_begin(g.img[im], pics, useds, &eye_clear, &pt_mode);   /* the room around the screens (vr.md row 4) */
#endif
    MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
    rp.colorAttachments[0].texture = eye_target; rp.colorAttachments[0].loadAction = MTLLoadActionClear;
    rp.colorAttachments[0].clearColor = eye_clear; rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:rp];
    for (int eye = 0; eye < 2; eye++) {
        const float off[3] = { (eye ? 0.5f : -0.5f) * v->ipd, 0, 0 }; float o[3]; qrot(head->q, off, o);
        vr_view_submit *x = &vs[eye];
        x->swapchain = SWAPCHAIN_ID; x->image = (uint32_t)im;
        x->rect[0] = eye * g.eye_w; x->rect[1] = 0; x->rect[2] = g.eye_w; x->rect[3] = g.eye_h;
        x->pose = *head; for (int k = 0; k < 3; k++) x->pose.p[k] = head->p[k] + o[k];
        memcpy(x->fov, v->fov[eye], sizeof x->fov);
        if (!pics[eye] || now_ns() < atomic_load(&g_blank_until)) continue;   // a snap turn: the headset dark while the camera turns
        if (world) place_native_picture(&x->pose, native_fov[eye], reproject ? delta[eye] : NULL);
#ifdef GAME_OOT
        else place_picture(pics[eye], oot_wpar_get(&g_wpar, useds[eye], (float[3]){ 0 }) ? 0 : useds[eye], peye[eye], half);   // the window's parallax: placed as the big screen
#else
        else place_picture(pics[eye], useds[eye], peye[eye], half);   // stage 2 (B1: at the eye it was rendered for)
#endif
        quad_u u;
        eye_matrix(x->pose.q, x->pose.p, x->fov, u.m);
        memcpy(u.c, g.center, 12); memcpy(u.r, g.right, 12); memcpy(u.u, g.up, 12); u.c[3] = u.r[3] = u.u[3] = 0;
        u.uvs[0] = u.uvs[1] = 1; u.uvs[2] = u.uvs[3] = 0;
        [e setViewport:(MTLViewport){ eye * g.eye_w, 0, g.eye_w, g.eye_h, 0, 1 }];
#ifdef GAME_OOT
        if (!oot_window_posed(e, u.m, pics[eye], x->pose.p, g_oot_hud_tex != nil, useds[eye], peye[eye], half) && (useds[eye] || !oot_arc_draw(e, u.m, pics[eye])))
#endif
        draw_picture(e, &u, pics[eye]);
#ifdef GAME_OOT
        oot_hud_draw(e, u.m, x->pose.p, g_oot_hud_tex);
        oot_wrist_draw(e, u.m, &x->pose, x->fov);
        oot_wheel_draw(e, u.m);
        oot_vrmenu_draw(e, u.m, &x->pose);
#endif
        if (hud && hud_quad(&u)) {
            [e setVertexBytes:&u length:sizeof u atIndex:0];
            [e setFragmentTexture:hud atIndex:0];
            [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        }
        if (panel && pw > 0 && ph > 0) {   // the settings panel: in the middle, 55% of the picture's height
            const float ul = sqrtf(g.up[0] * g.up[0] + g.up[1] * g.up[1] + g.up[2] * g.up[2]), rl = sqrtf(g.right[0] * g.right[0] + g.right[1] * g.right[1] + g.right[2] * g.right[2]);
            if (ul > 1e-4f && rl > 1e-4f) {
                const float hh = 0.55f * ul, hw = hh * pw / ph;
                for (int i = 0; i < 3; i++) { u.c[i] = g.center[i]; u.u[i] = g.up[i] / ul * hh; u.r[i] = g.right[i] / rl * hw; }
                u.uvs[0] = u.uvs[1] = 1;
                [e setVertexBytes:&u length:sizeof u atIndex:0];
                [e setFragmentTexture:panel atIndex:0];
                [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
            }
        }
    }
    [e endEncoding];
#ifdef GAME_OOT
    oot_pt_finish(cb, eye_target, g.img[im], pt_mode);
#endif
#if !defined(BOTW_VR) && !defined(TOTK_VR_143)
    const int mi = pic && now_ns() >= atomic_load(&g_blank_until) && mac_view_wanted() ? mac_image() : -1;
    if (mi >= 0) mac_view_encode(cb, g_mac_img[mi], used && g_vr_headlook ? &g.hl_pose[used % 64] : head, v, pics, useds, peye, half, hud, world ? native_fov : NULL, reproject ? delta : NULL);
#endif
    [cb commit]; [cb waitUntilCompleted];
    pthread_mutex_lock(&g.mu); for (int k = 0; k < 2; k++) if (se[k] >= 0) g.readers[se[k]]--; pthread_mutex_unlock(&g.mu);
    if (cb.error) { atomic_fetch_add(&g.gpu_errors, 1); VLOG("【红】headset frame GPU error: %s", cb.error.localizedDescription.UTF8String); return 0; }
    g.img_frame[im] = frame;
    if (vr_link_frame_ready(frame, 0, head->ts, 2, vs)) { g.img_frame[im] = 0; return 0; }
    atomic_fetch_add(&g.frames, 1);
#if defined(BOTW_VR) || defined(TOTK_VR_143)
    mirror_note(g.surf[im]);
#else
    mirror_note(mi >= 0 ? g_mac_surf[mi] : g.surf[im]);
#endif
    return 1;
}

/* Managed streamer. BotW160 fixes encoding at 2048x2208 per eye and stores
   independent render quality in TOTK_VR_RENDER_SETTINGS (or the old settings
   path plus .render). Render changes apply at the next game frame. Other adapters
   retain the earlier streaming-size control. TOTK_VR_MBPS sets bitrate. */
static pthread_mutex_t g_st_mu = PTHREAD_MUTEX_INITIALIZER;
static pid_t g_streamer;
#if defined(GAME_BOTW160) || defined(TOTK_VR_143)
static int g_res_w=1280,g_res_h=1380,g_res_loaded;
#else
static int g_res_w=1680,g_res_h=1760,g_res_loaded;
#endif
int vr_streamer_managed(void) { const char *e = getenv("TOTK_VR_STREAMER"); return vr_enabled() && e && *e; }
static const char *res_settings_path(void) {
#if defined(GAME_BOTW160) || defined(TOTK_VR_143)
    const char *render=getenv("TOTK_VR_RENDER_SETTINGS");if(render&&*render)return render;
    const char *base=getenv("TOTK_VR_SETTINGS");static char path[2048];
    if(!base||!*base||snprintf(path,sizeof path,"%s.render",base)>=(int)sizeof path)return NULL;
    return path; /* Do not reinterpret an old streaming choice as render quality. */
#else
    return getenv("TOTK_VR_SETTINGS");
#endif
}
static void res_load(void) {   // under g_st_mu
    if (g_res_loaded) return;
    g_res_loaded = 1;
    const char *p=res_settings_path();FILE *f=p?fopen(p,"r"):NULL;int w,h;
    if(f){if(fscanf(f,"%dx%d",&w,&h)==2&&
#if defined(GAME_BOTW160) || defined(TOTK_VR_143)
       vr_render_size_valid(w,h)
#else
       w>=256&&h>=256&&w<=2048&&h<=2304&&!((w|h)&1)
#endif
       ){g_res_w=w;g_res_h=h;}fclose(f);}
}
void vr_resolution(int *w, int *h) {
    pthread_mutex_lock(&g_st_mu); res_load();
#if defined(GAME_BOTW160) || defined(TOTK_VR_143)
    *w=g_res_w;*h=g_res_h;
#else
    if (vr_streamer_managed()) { *w = g_res_w; *h = g_res_h; } else vr_link_view_size(w, h);
#endif
    pthread_mutex_unlock(&g_st_mu);
}
/* The stream's size per eye, fixed while the streamer runs. TOTK_VR_STREAM=<w>x<h> (640..4096, even) decides first.
   Tears of the Kingdom 1.4.3: the render size per eye chosen in the VR page when the streamer starts, at most
   VR_STREAM_EYE_WIDTH x HEIGHT: a stream larger than the picture only costs time. The Quest's decode time and the Mac's
   encode time follow the stream's pixels; measured on a Quest 3 over the cable, 2026-11-10 (q-matrix.txt), input to
   display: 2048x2208 H.264 131.6 ms at 52.7 fps (decode 38.8, waiting for the display 43.3), 2048x2208 HEVC 116.5 ms,
   1792x1932 HEVC 90.8 ms at 64.5 fps, 1536x1656 H.264 81.9 ms, 1536x1656 HEVC 70.5 ms at 70.9 fps (decode 19.8, display
   19.3), 1344x1408 HEVC 67.1 ms. Breath of the Wild keeps VR_STREAM_EYE_WIDTH x HEIGHT. */
static void stream_eye_size(int *w,int *h){
    static int sw,sh;
    if(!sw){int a=0,b=0;const char *e=getenv("TOTK_VR_STREAM");
        if(e&&sscanf(e,"%dx%d",&a,&b)==2&&a>=640&&a<=4096&&b>=640&&b<=4416&&!(a&1)&&!(b&1)){sw=a;sh=b;}
#ifdef TOTK_VR_143
        else if(g_res_loaded&&g_res_w>=640&&g_res_h>=640){sw=g_res_w<VR_STREAM_EYE_WIDTH?g_res_w:VR_STREAM_EYE_WIDTH;sh=g_res_h<VR_STREAM_EYE_HEIGHT?g_res_h:VR_STREAM_EYE_HEIGHT;sw&=~1;sh&=~1;}
        else{*w=VR_STREAM_EYE_WIDTH;*h=VR_STREAM_EYE_HEIGHT;return;}   /* the render size is not loaded yet: not fixed yet */
#else
        else{sw=VR_STREAM_EYE_WIDTH;sh=VR_STREAM_EYE_HEIGHT;}
#endif
    }
    *w=sw;*h=sh;
}
void vr_stream_resolution(int *w,int *h) {
#if defined(GAME_BOTW160) || defined(TOTK_VR_143)
    if(vr_streamer_managed()){stream_eye_size(w,h);return;}
    vr_link_view_size(w,h);
#else
    vr_resolution(w,h);
#endif
}
static void streamer_stop_locked(void) {
    if (g_streamer <= 0) return;
    kill(g_streamer, SIGTERM);   // the watchdog passes it on; the streamer removes its adb forwards on a clean stop
    int st = 0; for (int i = 0; i < 50 && waitpid(g_streamer, &st, WNOHANG) == 0; i++) usleep(100000);
    if (waitpid(g_streamer, &st, WNOHANG) == 0) { kill(g_streamer, SIGKILL); waitpid(g_streamer, &st, 0); }
    g_streamer = 0;
}
static void streamer_stop(void) { pthread_mutex_lock(&g_st_mu); streamer_stop_locked(); pthread_mutex_unlock(&g_st_mu); }
static void streamer_start_locked(void) {
    extern char **environ;
    const char *bin = getenv("TOTK_VR_STREAMER"), *ctl = getenv("TOTK_VR_CONTROL"), *mb = getenv("TOTK_VR_MBPS");
    char res[32], mbps[16], log[1100]; res_load();
#if defined(GAME_BOTW160) || defined(TOTK_VR_143)
    {int sw,sh;stream_eye_size(&sw,&sh);snprintf(res, sizeof res, "%dx%d", sw, sh);}
#ifdef TOTK_VR_143
    setenv("BASALT_CODEC","hevc",0);   /* the Quest decodes HEVC in about 20 ms, H.264 in 31 to 39 (q-matrix.txt); BASALT_CODEC=h264 keeps H.264 */
#endif
#else
    snprintf(res, sizeof res, "%dx%d", g_res_w, g_res_h);
#ifdef GAME_OOT
    setenv("BASALT_CODEC","hevc",0);   /* Ocarina of Time: the video is the VR page's size (user 2026-11-23: "不要固定 和 输出分辨率一样"), in HEVC */
#endif
#endif
    snprintf(mbps, sizeof mbps, "%d", mb && atoi(mb) > 0 && atoi(mb) <= 500 ? atoi(mb) : 150);
    snprintf(log, sizeof log, "%s.streamer.log", ctl);
    unlink(ctl);   // the new streamer writes its own port and token
    posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 1, log, O_WRONLY | O_CREAT | O_APPEND, 0644);
    posix_spawn_file_actions_adddup2(&fa, 1, 2);
    /* Under a small watchdog shell: it stops the streamer (SIGTERM, which it handles like SIGINT and removes its adb forwards; a background job of sh ignores SIGINT) when the game is gone,
       however the game ended (its exit does not run atexit handlers; a test left the streamer holding the ports), and
       passes our own stop on. */
    static const char *watch =
        "S=$1; G=$2; shift 2; \"$S\" \"$@\" & C=$!; "
        "trap 'kill -TERM $C 2>/dev/null; wait $C; exit 0' INT TERM; "
        "while kill -0 \"$G\" 2>/dev/null && kill -0 $C 2>/dev/null; do sleep 1; done; "
        "kill -TERM $C 2>/dev/null; wait $C";
    char game[16]; snprintf(game, sizeof game, "%d", (int)getpid());
    /* The Quest's decoder buffering (the streamer's --latency): low (1.3 frames, the default), ultra (1.0, less history)
       or balanced (1.5); TOTK_VR_LATENCY chooses. */
    const char *lat = getenv("TOTK_VR_LATENCY"); if (!lat || (strcmp(lat, "ultra") && strcmp(lat, "balanced"))) lat = "low";
    char *argv[] = { "/bin/sh", "-c", (char *)watch, "vr-streamer", (char *)bin, game, "--wired", "--runtime", (char *)ctl, "--resolution", res, "--mbps", mbps, "--latency", (char *)lat, NULL };
    int r = posix_spawn(&g_streamer, "/bin/sh", &fa, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    if (r) { g_streamer = 0; VLOG("【红】could not start the streamer %s: %s", bin, strerror(r)); return; }
    VLOG("streamer started: %s per eye, %s Mbps (log %s)", res, mbps, log);
}
/* The streamer exits when the Quest shows no picture (its QuestPictureWatch: a lost USB session does not come back by
   itself; user 2026-10-30: "我发现你永远都不检测 quest 有没有画面"); started again here, as a resolution change does. */
static void streamer_restart_if_gone(void) {   // the VR thread, while not connected
    if (!vr_streamer_managed()) return;
    pthread_mutex_lock(&g_st_mu);
    int st = 0;
    if (g_streamer > 0 && waitpid(g_streamer, &st, WNOHANG) == g_streamer) {
        g_streamer = 0;
        VLOG("the streamer exited (status %d; why: its log); starting it again", WIFEXITED(st) ? WEXITSTATUS(st) : -1);
        streamer_start_locked();
    }
    pthread_mutex_unlock(&g_st_mu);
}
int vr_set_resolution(int w, int h) {   // the settings panel (main thread)
    if(!vr_streamer_managed())return 0;
#if defined(GAME_BOTW160) || defined(TOTK_VR_143)
    if(!vr_render_size_valid(w,h))return 0;
#else
    if(w<256||h<256||w>2048||h>2304||(w|h)&1)return 0;
#endif
    pthread_mutex_lock(&g_st_mu); res_load();
    if (w != g_res_w || h != g_res_h) {
#if defined(GAME_BOTW160) || defined(TOTK_VR_143)
        extern int runtime_vr_render_size_set(unsigned w,unsigned h);
        if(!runtime_vr_render_size_set((unsigned)w,(unsigned)h)){pthread_mutex_unlock(&g_st_mu);return 0;}
#endif
        g_res_w = w; g_res_h = h;
        const char *p=res_settings_path();FILE *f=p?fopen(p,"w"):NULL;
        if (f) { fprintf(f, "%dx%d\n", w, h); fclose(f); }
#if defined(GAME_BOTW160) || defined(TOTK_VR_143)
        VLOG("VR render resolution %dx%d requested immediately; stream fixed at %dx%d",w,h,VR_STREAM_EYE_WIDTH,VR_STREAM_EYE_HEIGHT);
#else
        VLOG("VR resolution %dx%d per eye: restarting the streamer", w, h);
#ifdef GAME_OOT
        { extern void runtime_oot_vr_canvas(unsigned, unsigned); if (g.fov_on > 0) runtime_oot_vr_canvas((unsigned)w, (unsigned)h); }   // the game renders at it too
#endif
        streamer_stop_locked(); streamer_start_locked();   // the VR thread sees the teardown and reconnects
#endif
    }
    pthread_mutex_unlock(&g_st_mu);
    return 1;
}

/* Runs the production setting callback in the installed App, with its actual
 * graphics-object defines. No game entry, headset or GPU is involved. */
void runtime_vr_resolution_probe(void) {
#if defined(GAME_BOTW160)
    extern uint64_t runtime_output_size_current(void);
    extern void runtime_vr_render_apply_pending(void);
    int initial_w=0,initial_h=0,selected_w=0,selected_h=0,stream_w=0,stream_h=0;unsigned w=0,h=0,after_w=0,after_h=0;
    vr_resolution(&initial_w,&initial_h);
    uint64_t active=runtime_output_size_current();w=(unsigned)active;h=(unsigned)(active>>32);
    if(!vr_streamer_managed()||w!=2u*(unsigned)initial_w||h!=(unsigned)initial_h||g_streamer)goto failed;
    for(int i=0;i<VR_RENDER_SIZE_COUNT;i++){
        if(!vr_set_resolution(vr_render_sizes[i][0],vr_render_sizes[i][1]))goto failed;
        vr_resolution(&selected_w,&selected_h);vr_stream_resolution(&stream_w,&stream_h);
        runtime_vr_render_apply_pending();active=runtime_output_size_current();after_w=(unsigned)active;after_h=(unsigned)(active>>32);
        if(after_w!=2u*(unsigned)selected_w||after_h!=(unsigned)selected_h||selected_w!=vr_render_sizes[i][0]||selected_h!=vr_render_sizes[i][1]||
           stream_w!=VR_STREAM_EYE_WIDTH||stream_h!=VR_STREAM_EYE_HEIGHT||g_streamer)goto failed;
    }
    if(vr_set_resolution(2560,1440)||vr_set_resolution(8192,8832))goto failed;
    fprintf(stdout,"{\"status\":\"pass\",\"probe\":\"vr-resolution-lifecycle\",\"initial_render_eye\":[%d,%d],\"active_render_eye\":[%d,%d],\"active_canvas\":[%u,%u],\"stream_eye\":[%d,%d],\"render_choices_checked\":%d,\"streamer_restarted\":false,\"live_render\":true}\n",initial_w,initial_h,selected_w,selected_h,after_w,after_h,stream_w,stream_h,VR_RENDER_SIZE_COUNT);
    return;
failed:
    fprintf(stderr,"VR resolution selection did not update the active canvas or changed the fixed stream\n");
#else
    fprintf(stderr,"VR resolution lifecycle probe requires BotW160 graphics objects\n");
#endif
    mng_exit(1, "exit-vr-probe", "the VR resolution lifecycle probe failed (the line above)");
}

/* Audio (user 2026-10-26: "没有声音 加上声音"): the game's own mix goes to the headset over the same link (message 100,
   a local streamer change in third_party_patches), no loopback device or rerouted Mac output. runtime/audio_mixer.c's
   output callback hands each block to vr_audio_tap on the CoreAudio thread: converted to PCM16 into a lock-free ring
   (one writer, one reader); a sender thread ships 20 ms blocks (3840 bytes, under the link's 4096-byte message). While the headset is connected the Mac's speakers are
   silenced, else the two play about 100 ms apart (TOTK_VR_AUDIO_MAC=1 keeps both); TOTK_VR_AUDIO=0: no headset audio.
   48 kHz only (the game's renderer runs at it; another rate is reported and left on the Mac). */
enum { AUD_RING = 48000, AUD_BLOCK = 960 };   // 20 ms: the streamer keeps one block in flight and drops one that comes while it is busy (10 ms blocks lost about 6%)
static int16_t g_aud[AUD_RING * 2];
static _Atomic uint64_t g_aud_wr, g_aud_rd, g_aud_sent, g_aud_drops;
static _Atomic int g_link_up, g_aud_bad_rate;
static int g_aud_keep_mac;
extern void (*runtime_audio_tap)(float *out, unsigned frames, int rate) __attribute__((weak_import));
static void vr_audio_tap(float *out, unsigned frames, int rate) {   // CoreAudio thread: no locks, no logging
    if (!atomic_load_explicit(&g_link_up, memory_order_acquire)) return;
    if (rate != 48000) { atomic_store(&g_aud_bad_rate, rate); return; }
    uint64_t wr = atomic_load_explicit(&g_aud_wr, memory_order_relaxed), rd = atomic_load_explicit(&g_aud_rd, memory_order_acquire);
    if (wr - rd + frames > AUD_RING) atomic_fetch_add(&g_aud_drops, 1);
    else {
        for (unsigned i = 0; i < frames; i++) {
            uint64_t k = (wr + i) % AUD_RING;
            for (int c = 0; c < 2; c++) { float v = out[2 * i + c] * 32767.0f; g_aud[2 * k + c] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
        }
        atomic_store_explicit(&g_aud_wr, wr + frames, memory_order_release);
    }
    if (!g_aud_keep_mac) memset(out, 0, (size_t)frames * 2 * sizeof(float));
}
static void *audio_main(void *arg) {
    (void)arg; int16_t block[AUD_BLOCK * 2]; int said_rate = 0;
    for (;;) {
        if (!said_rate && atomic_load(&g_aud_bad_rate)) { said_rate = 1; VLOG("【红】game audio at %d Hz, not 48000: it stays on the Mac", atomic_load(&g_aud_bad_rate)); }
        uint64_t rd = atomic_load_explicit(&g_aud_rd, memory_order_relaxed), wr = atomic_load_explicit(&g_aud_wr, memory_order_acquire);
        if (!atomic_load(&g_link_up)) { atomic_store(&g_aud_rd, wr); usleep(20000); continue; }
        if (wr - rd < AUD_BLOCK) { usleep(3000); continue; }
        for (int i = 0; i < AUD_BLOCK; i++) { uint64_t k = (rd + i) % AUD_RING; block[2 * i] = g_aud[2 * k]; block[2 * i + 1] = g_aud[2 * k + 1]; }
        atomic_store_explicit(&g_aud_rd, rd + AUD_BLOCK, memory_order_release);
        if (!vr_link_send_audio(block, AUD_BLOCK)) atomic_fetch_add(&g_aud_sent, 1);
    }
    return NULL;
}
static void audio_start(void) {
    const char *e = getenv("TOTK_VR_AUDIO"), *mac = getenv("TOTK_VR_AUDIO_MAC");
    if ((e && !strcmp(e, "0")) || !&runtime_audio_tap) { VLOG("headset audio off (%s)", e ? "TOTK_VR_AUDIO=0" : "no mixer hook"); return; }
    g_aud_keep_mac = mac && !strcmp(mac, "1");
    pthread_t t; if (pthread_create(&t, NULL, audio_main, NULL)) { VLOG("【红】no audio thread: headset audio off"); return; }
    pthread_detach(t);
    runtime_audio_tap = vr_audio_tap;
    VLOG("headset audio on: the game's mix at 48 kHz over the link%s", g_aud_keep_mac ? ", the Mac plays it too (TOTK_VR_AUDIO_MAC=1)" : "; the Mac's speakers are silent while the headset is connected (TOTK_VR_AUDIO_MAC=1 keeps them)");
}

static void release_images(void) {
    mirror_note(NULL);
    for (int i = 0; i < IMAGES; i++) { g.img[i] = nil; if (g.surf[i]) { CFRelease(g.surf[i]); g.surf[i] = NULL; } g.img_frame[i] = 0; }
}

static void *vr_main(void *arg) {
    (void)arg;
    const char *path = getenv("TOTK_VR_CONTROL");
    if (vr_streamer_managed()) { pthread_mutex_lock(&g_st_mu); streamer_start_locked(); pthread_mutex_unlock(&g_st_mu); atexit(streamer_stop); }
    audio_start();
    for (int session = 1;; session++) {   // a streamer restart (a new size) or a lost headset: connect again
        char err[256]; int said = 0;
        for (;;) {   // the streamer may start after the game: try every 2 s, say why once
            if (!vr_link_open(path, "MacNativeGames (Tears of the Kingdom)", err, sizeof err)) break;
            if (!said) { VLOG("not connected yet: %s; retrying every 2 s", err); said = 1; }
            streamer_restart_if_gone();
            sleep(2);
        }
        vr_link_view_size(&g.eye_w, &g.eye_h);
        if (!setup_images()) { vr_link_close(); release_images(); sleep(2); continue; }
        VLOG("connected to the BasaltVR streamer: %dx%d per eye, %d images (session %d)", g.eye_w, g.eye_h, IMAGES, session);
        atomic_store(&g_link_up, 1);
        vr_pose head; uint64_t last = 0, frame = 0, t_stats = now_ns(); static int placed;
        vr_views v = { 0.063f, { { -0.82f, 0.82f, 0.82f, -0.82f }, { -0.82f, 0.82f, 0.82f, -0.82f } } };
        /* One frame per headset refresh: the streamer sends head poses far more often (about 205 a second on a Quest 3)
           and its encoder drops what comes faster than the refresh, so rendering every pose doubled the GPU work for
           nothing. TOTK_VR_HZ: the refresh the streamer negotiated (its --fps, 72 by default). The newest pose is taken
           just before rendering. */
        static double hz = 0; if (!hz) { const char *e = getenv("TOTK_VR_HZ"); hz = e ? atof(e) : 72; if (hz < 30 || hz > 144) hz = 72; }
        const uint64_t period = (uint64_t)(1e9 / hz);
        uint64_t t_next = 0;   // a fixed grid of refresh periods, so the rate holds without drifting
        VLOG("headset frames at %.0f Hz (TOTK_VR_HZ)", hz);
        while (vr_link_alive()) {
            @autoreleasepool {
                if (!vr_link_wait_pose(&head, last, 50)) { atomic_fetch_add(&g.no_pose, 1); continue; }   // no new pose in 50 ms: the headset is asleep or the stream stalled
                uint64_t now = now_ns();
                if (t_next && now < t_next) {
                    struct timespec ts = { 0, (long)(t_next - now) }; nanosleep(&ts, NULL);
                    vr_link_wait_pose(&head, last, 0);   // the newest pose after the wait
                    now = now_ns();
                }
                t_next = t_next && now < t_next + period ? t_next + period : now + period;   // behind by a whole period: restart the grid
                if (frames_out() >= ENCODER_SLOTS) {   // the encoder is full: render when it gives a frame back (see frames_out)
                    atomic_fetch_add(&g.encoder_waits, 1);
                    if (!vr_link_wait_consumed(50)) continue;
                    vr_link_wait_pose(&head, last, 0);   // the newest pose after the wait
                }
                last = head.ts;
                if (vr_link_views(&v)) {
#ifndef BOTW_VR
                    headlook_fov(&v);
#endif
                }
                int rc = atomic_exchange(&g.recenter, 0);
                const int place_now = !placed || rc;
                if (place_now) { place_screen(&head); placed = 1; }
#ifdef GAME_OOT
                oot_window_tick(&head, place_now);   /* the window view's frame (oot_vr_window_draw.h) */
#endif
                pthread_mutex_lock(&g_camera_control_mu);
                headlook_update(&head, rc);
                first_person_update();
                pthread_mutex_unlock(&g_camera_control_mu);
                /* The streamer acknowledges frames strictly in order (a missing number stops every later FRAME_CONSUMED,
                   and with all images held the headset gets nothing more): only a frame actually handed over takes a number. */
                if (render_frame(&head, &v, frame + 1)) frame++;
                if (now_ns() - t_stats > 10000000000ull) { char b[2048]; vr_stats(b, sizeof b); VLOG("%s", b); t_stats = now_ns(); }
            }
        }
        atomic_store(&g_link_up, 0);
        VLOG("the streamer disconnected (session %d); connecting again", session);
        release_images();
    }
    return NULL;
}

static void start_thread(id<MTLDevice> dev) {   // present thread, once
    NSError *e = nil;
    MTLResidencySetDescriptor *rd = [MTLResidencySetDescriptor new]; rd.label = @"TOTK VR";
    g.rs = [dev newResidencySetWithDescriptor:rd error:&e];
    g.dev = dev;
    pthread_t th;
    if (!g.rs || !setup_gpu() || pthread_create(&th, NULL, vr_main, NULL)) {
        VLOG("【红】VR off: %s", e ? e.localizedDescription.UTF8String : "Metal objects or the VR thread could not be made");
        g.failed = 1; g.dev = nil; return;
    }
    pthread_detach(th);
    { extern int (*runtime_vr_pad)(int, uint64_t *, int32_t *, int32_t *, int32_t *, int32_t *); __atomic_store_n(&runtime_vr_pad, vr_gamepad, __ATOMIC_RELEASE); }   // the Quest controllers into runtime_gamepad_read
    { extern void (*runtime_vr_haptic)(int, float, float); __atomic_store_n(&runtime_vr_haptic, vr_haptic, __ATOMIC_RELEASE); }   // and the game's vibration out to them
    { extern void (*runtime_vr_recenter)(void); __atomic_store_n(&runtime_vr_recenter, vr_recenter, __ATOMIC_RELEASE); }   // a gamepad's L3 + R3 tap recentres
    VLOG("on: the game's picture goes to the headset (TOTK_VR_CONTROL=%s)", getenv("TOTK_VR_CONTROL"));
}

void vr_stats(char *out, size_t n) {
    char l[160]; vr_link_stats(l, sizeof l);
    float qs, ql; char q[1600];   // what the Quest reports it showed (vr_link_headset), and the game camera's view
    if (!vr_link_headset(&qs, &ql)) snprintf(q, sizeof q, "the Quest reports nothing (older streamer, or not connected)");
    else if (qs > 0) snprintf(q, sizeof q, "the Quest shows %.0f fps, %.0f ms", qs, ql);
    else snprintf(q, sizeof q, "【红】the Quest shows no picture");
    /* VR's own GPU memory (its residency set: the eye images, the HUD, the depth and stereo copies) is not in the
       game's residency breakdown; reported here so that the two add up (2026-11-24). */
    if (g.rs) { size_t k = strlen(q); snprintf(q + k, sizeof q - k, "; VR's own GPU memory %llu MB in %lu allocations", (unsigned long long)(g.rs.allocatedSize >> 20), (unsigned long)g.rs.allAllocations.count); }
    extern _Atomic uint64_t g_vr_native_masks_removed,g_vr_native_output_draws,g_vr_native_output_repeats;
    extern _Atomic uint64_t g_vr_ui_layout_draws,g_vr_ui_text_draws,g_vr_ui_text_missing,g_vr_ui_ray_bindings,g_vr_ui_ray_missing;
#ifdef TOTK_VR_143
    {size_t k=strlen(q);snprintf(q+k,sizeof q-k,"; TotK GPU-ray frames reprojected %llu, uncompensated %llu (source rotation missing %llu, owner missing %llu, invalid rotation %llu)",
        (unsigned long long)atomic_load(&g.native_reprojected),(unsigned long long)atomic_load(&g.native_uncompensated),
        (unsigned long long)atomic_load(&g.native_no_rotation),(unsigned long long)atomic_load(&g.native_no_owner),(unsigned long long)atomic_load(&g.native_bad_rotation));}
#endif
    if (vr_labo_enabled()) { size_t k = strlen(q); snprintf(q + k, sizeof q - k,
        "; same-frame stereo game frames %llu, menu frames %llu, angular reprojected %llu, uncompensated %llu (source rotation missing %llu, owner missing %llu, invalid rotation %llu), UI aspect-fitted draws %llu, UI text fitted %llu, missing camera %llu, Quest FOV calibrated %llu, uncalibrated %llu, HUD ray bindings %llu, missing %llu", (unsigned long long)atomic_load(&g.native_pairs),
        (unsigned long long)atomic_load(&g.native_menu_pairs), (unsigned long long)atomic_load(&g.native_reprojected),
        (unsigned long long)atomic_load(&g.native_uncompensated), (unsigned long long)atomic_load(&g.native_no_rotation),
        (unsigned long long)atomic_load(&g.native_no_owner), (unsigned long long)atomic_load(&g.native_bad_rotation), (unsigned long long)atomic_load(&g_vr_ui_layout_draws),(unsigned long long)atomic_load(&g_vr_ui_text_draws),(unsigned long long)atomic_load(&g_vr_ui_text_missing),(unsigned long long)atomic_load(&g.native_fov_calibrated),(unsigned long long)atomic_load(&g.native_fov_uncalibrated),(unsigned long long)atomic_load(&g_vr_ui_ray_bindings),(unsigned long long)atomic_load(&g_vr_ui_ray_missing)); }
#ifndef BOTW_VR
    { extern int vr_body_carry(float off[3], uint64_t max_age_ns); float c[3];
      if (vr_body_carry(c, 500000000ull)) { size_t k = strlen(q); snprintf(q + k, sizeof q - k, "; the camera bound to the body %.2f %.2f %.2f m from the position read", c[0], c[1], c[2]); }
      extern int vr_body_lag(int *lag, float lr[3], uint64_t max_age_ns); int lg; float r[3];
      if (vr_body_lag(&lg, r, 500000000ull)) { size_t k = strlen(q); snprintf(q + k, sizeof q - k, " (drawn %d camera updates back, %.2f %.2f %.2f m off it)", lg, r[0], r[1], r[2]); } }
    { extern _Atomic int g_vr_gap_read_cm, g_vr_gap_cam_cm; int gr = atomic_exchange(&g_vr_gap_read_cm, 0), gc = atomic_exchange(&g_vr_gap_cam_cm, 0);
      if (gr || gc) { size_t k = strlen(q); snprintf(q + k, sizeof q - k, "; the drawn body at most %.2f m across from the position read, %.2f m from the camera", gr / 100.0, gc / 100.0); } }
    { extern _Atomic int g_vr_head_hid, g_vr_head_missed, g_vr_head_shown, g_vr_head_by_bone; int hh = atomic_exchange(&g_vr_head_hid, 0), hm = atomic_exchange(&g_vr_head_missed, 0), hs = atomic_exchange(&g_vr_head_shown, 0), hb = atomic_exchange(&g_vr_head_by_bone, 0);   // nvn_mtl.m: the head left out
      if (hh || hm) { size_t k = strlen(q); snprintf(q + k, sizeof q - k, "; head meshes left out %d (%d by his head bone), not taken as the player's %d (shadows and other characters' too; %d in colour passes)", hh, hb, hm, hs); }
      extern _Atomic int g_vr_head_by_buffer; const int hbuf = atomic_exchange(&g_vr_head_by_buffer, 0);
      if (hbuf) { size_t k = strlen(q); snprintf(q + k, sizeof q - k, "; %d of them by a buffer found his before", hbuf); } }
#endif
    if(vr_labo_enabled()){size_t k=strlen(q);snprintf(q+k,sizeof q-k,"; native optics removed: masks %llu, plain outputs %llu, duplicate lens draws %llu",
        (unsigned long long)atomic_load(&g_vr_native_masks_removed),(unsigned long long)atomic_load(&g_vr_native_output_draws),(unsigned long long)atomic_load(&g_vr_native_output_repeats));}
    {   // the camera hook's calls against the game's pictures since the last line: one each normally (a second camera on the
        // main camera object would show here: the Zonai device menu, user 2026-11-01 "人物消失" only with the hook)
        static uint32_t c0; static unsigned long long p0; const uint32_t c = g_vr_headlook ? __atomic_load_n(&g_vr_headlook->calls, __ATOMIC_RELAXED) : 0;
        const unsigned long long p = atomic_load(&g.copies);
        if (c0 || p0) { size_t k = strlen(q); snprintf(q + k, sizeof q - k, "; camera hook calls %u for %llu game pictures", c - c0, p - p0); }
        c0 = c; p0 = p; }
    { const unsigned long long ap = atomic_exchange(&g.afr_pairs, 0), am = atomic_exchange(&g.afr_mono, 0);   // B1
      if (ap || am) { size_t k = strlen(q);
#if defined(BOTW_VR) || defined(TOTK_VR_143)
          snprintf(q + k, sizeof q - k, "; %llu headset frames with a complete eye pair, %llu with a flat picture", ap, am);
#else
          snprintf(q + k, sizeof q - k, "; alternating eyes %s: %llu headset frames with each eye's own picture, %llu with one", vr_afr() ? "on" : "off", ap, am);
#endif
      } }
#if defined(GAME_OOT) || defined(TOTK_VR_143)
    { char ds[320]; vr_ds_stats(ds, sizeof ds); size_t k = strlen(q); snprintf(q + k, sizeof q - k, "; %s", ds); }
#endif
#ifndef BOTW_VR
    { const int sd = atomic_exchange(&g_spring_dev_mm, 0);
      if (sd) { size_t k = strlen(q); snprintf(q + k, sizeof q - k, "; the head's spring (%d ms) kept the camera at most %.1f cm off the head bone's eyes", vr_eye_spring_ms(), sd / 10.0); } }
    { static uint32_t v0; const uint32_t v = g_vr_headlook ? __atomic_load_n(&g_vr_headlook->vs_changes, __ATOMIC_RELAXED) : 0;   // the main view set (game_patches_v143.c vr_view0_hook)
      if (v != v0) { size_t k = strlen(q); snprintf(q + k, sizeof q - k, "; the main picture's view set changed %u times", v - v0); } v0 = v; }
#if !defined(BOTW_VR) && !defined(TOTK_VR_143)
    { int lo = atomic_exchange(&g_cam_fov_lo, INT_MAX), hi = atomic_exchange(&g_cam_fov_hi, INT_MIN);
      if (lo <= hi) { size_t k = strlen(q); snprintf(q + k, sizeof q - k, "; the game camera's vertical view %.1f-%.1f degrees (the headset's %.1f)",
                                                     lo / 10.0, hi / 10.0, g.fov_on > 0 ? 2 * atan(g.fov_tanh) * 180 / M_PI : 0.0); } }
#endif
#endif
    char tracking[220] = "";
#if !defined(BOTW_VR) && !defined(TOTK_VR_143)
    snprintf(tracking, sizeof tracking, "; head pose of frames matched %llu (by the rotation alone %llu) / missed %llu, held by the dead band %llu",
             (unsigned long long)atomic_load(&g.seq_matched), (unsigned long long)atomic_load(&g.seq_matched_rot),
             (unsigned long long)atomic_load(&g.seq_missed), (unsigned long long)atomic_load(&g.hl_held));
#endif
    snprintf(out, n, "%s; headset frames %llu, game pictures copied %llu, skipped (all images in the streamer) %llu, waits for the encoder %llu, waits for a pose %llu, GPU errors %llu%s; audio blocks sent %llu, dropped %llu; %s", q,
             (unsigned long long)atomic_load(&g.frames), (unsigned long long)atomic_load(&g.copies), (unsigned long long)atomic_load(&g.no_image),
             (unsigned long long)atomic_load(&g.encoder_waits), (unsigned long long)atomic_load(&g.no_pose), (unsigned long long)atomic_load(&g.gpu_errors),
             tracking,
             (unsigned long long)atomic_load(&g_aud_sent), (unsigned long long)atomic_load(&g_aud_drops), l);
}
#endif
