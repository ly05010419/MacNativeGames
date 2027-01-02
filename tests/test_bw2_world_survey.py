"""CPU-only unit tests for Breath of the Wild NS2 (GAME_BOTW2) world survey (games/totk/runtime/world_survey.c):
verifies default-off & TOTK_EXPORT_IOS gating, agent/profile guards, verified NS2 Player::setMtx prologue
(main+0x970a54), RootTask->TaskMgr->GameFrameworkNvn->NVNsync* static sync chain, PlayerInfo->Player mPos/mMtx
traversal, WorldMgr->TimeMgr direct clock control (+0xb8/+0xc0), survey pos/move/fly/route/freeze/cancel handling,
real-link binding with game_patches_ns2.c (strong world_survey.c overriding weak defaults), and iOS isolation."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
TOTK = ROOT / 'games/totk'

PROBE_C = r'''
#include "world_survey.c"
#include <math.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

static unsigned checks, moves;
static float last_matrix[12];
static uint32_t last_direct, last_reset;
_Noreturn void runtime_fail(const char *why) {
    fprintf(stderr, "probe runtime failure: %s\n", why);
    _exit(2);
}
int runtime_module_offset(uint64_t pc, const char **name, uint64_t *off) { (void)pc; (void)name; (void)off; return 0; }
void runtime_watch_set(uintptr_t addr, size_t len) { (void)addr; (void)len; }
static void check(int ok, const char *why) {
    checks++;
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", why);
        exit(1);
    }
}
static void pointer(void *base, size_t off, void *value) { memcpy((char *)base + off, &value, sizeof value); }
static void mock_force(void *actor, const float *m, uint32_t direct, uint32_t reset) {
    check(direct == 1 && reset == 0, "Player::setMtx called with direct=1, reset=0");
    moves++;
    last_direct = direct;
    last_reset = reset;
    memcpy(last_matrix, m, sizeof last_matrix);
    memcpy((char *)actor + BOTW2_PLAYER_MTX, m, sizeof last_matrix);
    float xyz[] = {m[3], m[7], m[11]};
    memcpy((char *)actor + BOTW2_PLAYER_POS, xyz, sizeof xyz);
}
static int run_fail_child(void (*fn)(void)) {
    pid_t pid = fork();
    check(pid >= 0, "fork negative test");
    if (!pid) { fn(); _exit(0); }
    int status = 0;
    waitpid(pid, &status, 0);
    return WIFEXITED(status) && WEXITSTATUS(status) == 2;
}

static Module g_mod;
static void try_init(void) { runtime_survey_init(&g_mod); }

int main(void) {
    /* Verify static constants match verified BotW NS2 1.9.0 offsets */
    check(BOTW2_PLAYER_MTX == 0x398 && BOTW2_PLAYER_POS == 0x1788, "BW2 player mtx/pos offsets");
    check(BOTW2_PLAYER_SET_MTX == 0x970a54, "BW2 Player::setMtx == 0x970a54");
    check(BOTW2_ROOT_TASK_SLOT == 0x1f25f40 && BOTW2_FRAMEWORK_SYNC_OFF == 0x1d0, "BW2 sync chain offsets");
    check(BOTW2_WORLD_MGR_SLOT == 0x1f52f20 && BOTW2_WORLD_MGR_VTABLE == 0x1e2e950 &&
          BOTW2_TIME_MGR_TIME_OFF == 0xb8 && BOTW2_TIME_MGR_NEXT_TIME_OFF == 0xc0,
          "BW2 TimeMgr offsets");
    check(runtime_survey_sync[0] == 0 && runtime_survey_sync[1] == -1, "BW2 runtime_survey_sync == {0, -1}");

    size_t size = BOTW2_WORLD_MGR_SLOT + 0x100u;
    unsigned char *image = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    check(image != MAP_FAILED, "fake BW2 main image");
    const uint32_t entry[] = {0xd503237f, 0xd101c3ff, 0xfd0013ea, 0xf90027f7, 0x6d02a3e9};
    memcpy(image + FORCE_MATRIX, entry, sizeof entry);
    g_mod = (Module){.name = "main", .base = image, .size = size, .text_end = FORCE_MATRIX + sizeof entry};

    /* 1. Default off & TOTK_EXPORT_IOS: survey stays disabled */
    const char *disabled_commands[] = {
        "survey clockset 12\n", "survey clockscan2 1 2\n", "survey clockscan 0 86400\n",
        "survey clockfind\n", "survey clockwatch\n", "survey peek 0 8\n", "survey clocks\n",
        "survey pos offcheck\n", "survey move offcheck 1 2 3 1\n",
        "survey fly offcheck 1 2 3 1\n", "survey route offcheck missing.txt\n",
        "survey unknown\n"
    };
    for (unsigned mode = 0; mode < 3; mode++) {
        unsetenv("TOTK_EXPORT_IOS");
        if (mode == 0) unsetenv("TOTK_SURVEY");
        else if (mode == 1) setenv("TOTK_SURVEY", "0", 1);
        else { setenv("TOTK_SURVEY", "1", 1); setenv("TOTK_EXPORT_IOS", "1", 1); }
        runtime_survey_init(&g_mod);
        check(!survey_enabled, "survey disabled when unset, 0, or TOTK_EXPORT_IOS=1");
        for (unsigned i = 0; i < sizeof disabled_commands / sizeof *disabled_commands; i++) {
            check(runtime_survey_command(disabled_commands[i]) == 1, "disabled survey command consumed");
            check(!runtime_survey_pending && !request.kind, "disabled command does not queue work");
        }
        check(runtime_survey_command("key 1 20\n") == 0 &&
              runtime_survey_command("surveyish pos\n") == 0,
              "non-survey input passes through when disabled");
    }
    unsetenv("TOTK_EXPORT_IOS");

    /* 2. VR read-only player pos works without TOTK_SURVEY */
    runtime_player_init(&g_mod);
    unsigned char pinfo[0x100] = {0}, player[0x1800] = {0};
    pointer(image, BOTW2_PLAYER_INFO_SLOT, pinfo);
    pointer(pinfo, 0, image + BOTW2_PLAYER_INFO_VTABLE);
    pointer(pinfo, BOTW2_PLAYER_INFO_PLAYER, player);
    pointer(player, 0, image + BOTW2_PLAYER_VTABLE);
    float pos[] = {100.5f, 200.25f, -300.75f};
    float mtx[12] = {1, 0, 0, 100.5f, 0, 1, 0, 200.25f, 0, 0, 1, -300.75f};
    memcpy(player + BOTW2_PLAYER_POS, pos, sizeof pos);
    memcpy(player + BOTW2_PLAYER_MTX, mtx, sizeof mtx);
    check(runtime_player_pos_address() == (uintptr_t)(player + BOTW2_PLAYER_POS), "VR player pos resolved via PlayerInfo");
    /* Bad vtable rejected safely */
    pointer(player, 0, image + BOTW2_PLAYER_VTABLE + 8);
    check(runtime_player_pos_address() == 0, "wrong Player vtable rejected");
    pointer(player, 0, image + BOTW2_PLAYER_VTABLE);

    /* 3. Frame-end NVNsync* chain: RootTask -> TaskMgr -> GameFrameworkNvn -> +0x1d0 */
    check(runtime_survey_sync_address() == 0, "null RootTask returns 0");
    unsigned char root_task[0x100] = {0}, task_mgr[0x100] = {0}, fw[0x240] = {0}, sync_obj[0x40] = {0};
    pointer(image, BOTW2_ROOT_TASK_SLOT, root_task);
    pointer(root_task, 0, image + BOTW2_ROOT_TASK_VTABLE);
    pointer(root_task, BOTW2_TASK_MGR_OFF, task_mgr);
    pointer(task_mgr, 0, image + BOTW2_TASK_MGR_VTABLE);
    pointer(task_mgr, BOTW2_FRAMEWORK_OFF, fw);
    pointer(fw, 0, image + BOTW2_FRAMEWORK_VTABLE);
    pointer(fw, BOTW2_FRAMEWORK_SYNC_OFF, sync_obj);
    check(runtime_survey_sync_address() == (uintptr_t)sync_obj, "BW2 sync chain resolves frame-end NVNsync*");
    pointer(fw, 0, image + BOTW2_FRAMEWORK_VTABLE + 8);
    check(runtime_survey_sync_address() == 0, "wrong GameFrameworkNvn vtable rejected");
    pointer(fw, 0, image + BOTW2_FRAMEWORK_VTABLE);
    pointer(root_task, BOTW2_TASK_MGR_OFF, (void *)0x1234);
    check(runtime_survey_sync_address() == 0, "unmapped TaskMgr handled safely");
    pointer(root_task, BOTW2_TASK_MGR_OFF, task_mgr);

    /* 4. TimeMgr chain: WorldMgr -> sub-managers[0] -> TimeMgr (+0xb8 mTime / +0xc0 mNextTime) */
    unsigned char world_mgr[0x600] = {0}, mgrs[0x40] = {0}, time_mgr[0x160] = {0};
    pointer(image, BOTW2_WORLD_MGR_SLOT, world_mgr);
    pointer(world_mgr, 0, image + BOTW2_WORLD_MGR_VTABLE);
    pointer(world_mgr, BOTW2_WORLD_MGR_MANAGERS_OFF, mgrs);
    pointer(mgrs, 0, time_mgr);
    pointer(time_mgr, 0, image + BOTW2_TIME_MGR_VTABLE);
    float init_deg = 90.0f, neg1 = -1.0f;
    memcpy(time_mgr + BOTW2_TIME_MGR_TIME_OFF, &init_deg, 4);
    memcpy(time_mgr + BOTW2_TIME_MGR_NEXT_TIME_OFF, &neg1, 4);
    check(bw2_time_mgr() == (uintptr_t)time_mgr, "BW2 TimeMgr resolved via WorldMgr");
    pointer(time_mgr, 0, image + BOTW2_TIME_MGR_VTABLE + 8);
    check(bw2_time_mgr() == 0, "wrong TimeMgr vtable rejected");
    pointer(time_mgr, 0, image + BOTW2_TIME_MGR_VTABLE);

    /* 5. Negative init checks: session ownership, protected BotW2 profile, verified Player::setMtx prologue */
    char tmp[] = "/tmp/botw2-survey-test-XXXXXX";
    check(mkdtemp(tmp) != NULL, "temp profile dir");
    setenv("TOTK_SURVEY", "1", 1);
    setenv("TOTK_SLOT_OWNER", "user", 1);
    setenv("TOTK_PROFILE_DIR", tmp, 1);
    check(run_fail_child(try_init), "user-owned session refused");
    setenv("TOTK_SLOT_OWNER", "", 1);
    check(run_fail_child(try_init), "empty session owner refused");
    unsetenv("TOTK_SLOT_OWNER");
    check(run_fail_child(try_init), "missing session owner refused");
    setenv("TOTK_SLOT_OWNER", "codex", 1);
    char user_profile[PATH_MAX];
    snprintf(user_profile, sizeof user_profile, "%s/Library/Application Support/MacNativeGames/BotW2/profile", getenv("HOME"));
    setenv("TOTK_PROFILE_DIR", user_profile, 1);
    check(run_fail_child(try_init), "real launcher BotW2 user profile refused");
    strlcat(user_profile, "/child", sizeof user_profile);
    setenv("TOTK_PROFILE_DIR", user_profile, 1);
    check(run_fail_child(try_init), "BotW2 user profile descendant refused");
    setenv("TOTK_PROFILE_DIR", "profile-link", 1);
    check(run_fail_child(try_init), "symlink to BotW2 user profile refused");
    setenv("TOTK_PROFILE_DIR", "analysis/phase6-profile", 1);
    check(run_fail_child(try_init), "legacy user profile refused");
    unsetenv("TOTK_PROFILE_DIR");
    check(run_fail_child(try_init), "missing profile dir refused");
    setenv("TOTK_PROFILE_DIR", tmp, 1);
    image[FORCE_MATRIX] ^= 1;
    check(run_fail_child(try_init), "corrupted Player::setMtx prologue refused");
    image[FORCE_MATRIX] ^= 1;

    /* 6. Valid sibling profile-agent enables survey */
    snprintf(user_profile, sizeof user_profile, "%s/Library/Application Support/MacNativeGames/BotW2/profile-agent", getenv("HOME"));
    setenv("TOTK_PROFILE_DIR", user_profile, 1);
    runtime_survey_init(&g_mod);
    check(survey_enabled == 1, "survey enabled after verified init");
    survey_force = mock_force;

    /* survey clockfind resolves TimeMgr immediately; clockscan disabled; clockset deferred to frame-end tick */
    check(runtime_survey_command("survey clockfind\n") == 1 && clock_state == 3 && clock_n == 1 &&
          clock_at[0] == (uintptr_t)(time_mgr + BOTW2_TIME_MGR_NEXT_TIME_OFF), "clockfind binds TimeMgr::mNextTime");
    check(runtime_survey_command("survey clockscan 0 86400\n") == 1 && !runtime_survey_pending, "clockscan disabled on BW2");
    check(runtime_survey_command("survey clockscan2 1 2\n") == 1 && !runtime_survey_pending, "clockscan2 disabled on BW2");
    check(runtime_survey_command("survey clocks\n") == 1 && !runtime_survey_pending, "clocks diagnostic disabled on BW2");
    check(runtime_survey_command("survey clockset -1\n") == 1 && !runtime_survey_pending, "negative clockset rejected");
    check(runtime_survey_command("survey clockset 25\n") == 1 && !runtime_survey_pending, "out-of-range clockset rejected");
    float before_deg = -1.0f; memcpy(&before_deg, time_mgr + BOTW2_TIME_MGR_NEXT_TIME_OFF, 4);
    check(runtime_survey_command("survey clockset 6\n") == 1 && runtime_survey_pending, "clockset queued for frame-end");
    float mid_deg = -1.0f; memcpy(&mid_deg, time_mgr + BOTW2_TIME_MGR_NEXT_TIME_OFF, 4);
    check(mid_deg == before_deg, "clockset does NOT write TimeMgr from command thread");
    runtime_survey_tick(1);
    float after_deg = -1.0f; memcpy(&after_deg, time_mgr + BOTW2_TIME_MGR_NEXT_TIME_OFF, 4);
    check(!runtime_survey_pending && fabsf(after_deg - 90.0f) < 1e-4f, "clockset applied 90.0 deg at frame-end");
    memcpy(time_mgr + BOTW2_TIME_MGR_NEXT_TIME_OFF, &neg1, 4);

    /* survey pos */
    check(runtime_survey_command("survey pos check1\n") == 1 && runtime_survey_pending, "survey pos queued");
    runtime_survey_tick(1);
    check(!runtime_survey_pending && moves == 0, "survey pos completes without moving");

    /* survey move */
    check(runtime_survey_command("survey move hop 11 22 33 2\n") == 1 && runtime_survey_pending, "survey move queued");
    runtime_survey_tick(2); check(moves == 1 && runtime_survey_pending, "move frame 1");
    runtime_survey_tick(3); check(moves == 2 && !runtime_survey_pending, "move frame 2 completes");
    float got[3]; memcpy(got, player + BOTW2_PLAYER_POS, sizeof got);
    check(got[0] == 11 && got[1] == 22 && got[2] == 33, "move updated player position");
    check(last_matrix[0] == 1 && last_matrix[5] == 1 && last_matrix[10] == 1, "move preserved player rotation");

    /* survey fly */
    check(runtime_survey_command("survey fly glide 21 32 43 4\n") == 1 && runtime_survey_pending, "survey fly queued");
    for (uint64_t f = 4; f <= 7; f++) runtime_survey_tick(f);
    check(!runtime_survey_pending && moves == 6, "fly completes in 4 frames");
    memcpy(got, player + BOTW2_PLAYER_POS, sizeof got);
    check(fabsf(got[0] - 21) < 1e-4f && fabsf(got[1] - 32) < 1e-4f && fabsf(got[2] - 43) < 1e-4f, "fly reached target");

    /* survey route with hour + freeze + holdfor: refused without runtime_bench_cam */
    char rpath[PATH_MAX];
    snprintf(rpath, sizeof rpath, "%s/route.txt", tmp);
    FILE *rf = fopen(rpath, "w");
    check(rf != NULL, "create route file");
    fprintf(rf, "start 50 60 70\n");
    fprintf(rf, "hour 12\n");
    fprintf(rf, "holdfor 4\n");
    fprintf(rf, "freeze 0.5\n");
    fprintf(rf, "k 0 50 65 70 0 0 1 0 1 0 0.8\n");
    fprintf(rf, "k 1 60 65 80 0 0 1 0 1 0 0.9\n");
    fprintf(rf, "k 2 70 65 90 0 0 1 0 1 0 1.0\n");
    fclose(rf);
    char cmd[PATH_MAX + 64];
    snprintf(cmd, sizeof cmd, "survey route testroute %s\n", rpath);
    check(runtime_survey_command(cmd) == 1 && !runtime_survey_pending, "route refused without runtime_bench_cam");

    /* survey route with runtime_bench_cam */
    _Alignas(16) unsigned char bench_cam[128] = {0};
    runtime_bench_cam = bench_cam;
    check(runtime_survey_command(cmd) == 1 && runtime_survey_pending, "route accepted with runtime_bench_cam");
    runtime_survey_tick(8);
    check(route_on == 1 && runtime_survey_pending, "route entered wait phase");
    uint32_t cam_active = 0; memcpy(&cam_active, bench_cam, 4);
    check(cam_active == 1, "bench cam activated on route_begin");
    float next_deg = -1.0f; memcpy(&next_deg, time_mgr + BOTW2_TIME_MGR_NEXT_TIME_OFF, 4);
    check(fabsf(next_deg - 180.0f) < 1e-4f, "hour 12 wrote 180.0 deg to TimeMgr::mNextTime");
    float eye_f[3]; memcpy(eye_f, bench_cam + 72, sizeof eye_f);
    check(fabsf(eye_f[0] - 50) < 1e-4f && fabsf(eye_f[1] - 65) < 1e-4f && fabsf(eye_f[2] - 70) < 1e-4f,
          "bench cam float eye matches keyframe 0");
    memcpy(got, player + BOTW2_PLAYER_POS, sizeof got);
    check(got[0] == 50 && got[1] == 65 && got[2] == 70, "route teleported Link 5 m above start");

    /* Simulate Link landing at route_start and advancing into route_measure + freeze + completion */
    float landed[3] = {50, 60, 70};
    memcpy(player + BOTW2_PLAYER_POS, landed, sizeof landed);
    route_wait = 0.0f;
    runtime_survey_tick(9);
    check(route_on == 2 && fabsf(route_clock0 - 180.0f) < 1e-4f, "route entered measure phase with clock0=180 deg");
    /* Advance into freeze at t=0.5, hold past 3 s -> route_frozen == 1, then past holdfor=4 s */
    route_last -= 0.6;
    runtime_survey_tick(10);
    check(fabsf(route_t - 0.5f) < 1e-4f && route_frozen == 0, "route clamped at freeze 0.5");
    route_last -= 3.2;
    runtime_survey_tick(11);
    check(route_frozen == 1 && route_pose == 0, "route reported route_frozen after 3 s hold");
    memcpy(&next_deg, time_mgr + BOTW2_TIME_MGR_NEXT_TIME_OFF, 4);
    check(fabsf(next_deg - (180.0f + 0.25f * 0.5f)) < 1e-3f, "frozen pose holds flight clock at t=0.5");
    route_last -= 1.0;
    runtime_survey_tick(12);
    check(route_pose == 1 && route_frozen == 0, "route released freeze after holdfor=4 s");

    /* User input cancels route and disables bench cam */
    runtime_survey_cancel_user();
    memcpy(&cam_active, bench_cam, 4);
    check(!runtime_survey_pending && route_on == 0 && cam_active == 0, "user input cancels route and turns bench cam off");

    /* Regression: 2-keyframe route (0, 2 -> route_length() == 3.0) with freeze at T == route_length() (3.0)
       must hold the freeze through route_frozen and holdfor before terminating with route_done. */
    rf = fopen(rpath, "w");
    check(rf != NULL, "rewrite route file for end-freeze regression");
    fprintf(rf, "start 50 60 70\n");
    fprintf(rf, "holdfor 4\n");
    fprintf(rf, "freeze 3\n");
    fprintf(rf, "k 0 50 65 70 0 0 1 0 1 0 0.8\n");
    fprintf(rf, "k 2 70 65 90 0 0 1 0 1 0 1.0\n");
    fclose(rf);
    check(runtime_survey_command(cmd) == 1 && runtime_survey_pending, "end-freeze route accepted");
    runtime_survey_tick(13);
    memcpy(player + BOTW2_PLAYER_POS, landed, sizeof landed);
    route_wait = 0.0f;
    runtime_survey_tick(14);
    check(route_on == 2 && fabsf(route_length() - 3.0f) < 1e-4f, "end-freeze route length is 3.0");
    route_last -= 2.5;
    runtime_survey_tick(15);
    route_last -= 0.6;
    runtime_survey_tick(16);
    memcpy(&cam_active, bench_cam, 4);
    check(route_on == 2 && cam_active == 1 && fabsf(route_t - 3.0f) < 1e-4f && route_frozen == 0,
          "freeze at route_length() holds route active instead of terminating early");
    float end_eye[3]; memcpy(end_eye, bench_cam + 72, sizeof end_eye);
    check(isfinite(end_eye[0]) && fabsf(end_eye[0] - 70.0f) < 1e-3f && fabsf(end_eye[2] - 90.0f) < 1e-3f,
          "freeze at route_length() samples final keyframe cleanly without NaN");
    float past_end = ease_last(nextafterf(1.5f, 2.0f));
    check(isfinite(past_end) && past_end == 1.0f, "ease_last clamps just past 1.5 without NaN");
    route_last -= 2.6;
    runtime_survey_tick(17);
    check(route_on == 2 && route_frozen == 1 && route_pose == 0, "end-freeze emits route_frozen after 3 s");
    route_last -= 1.0;
    runtime_survey_tick(18);
    memcpy(&cam_active, bench_cam, 4);
    check(route_on == 0 && !runtime_survey_pending && cam_active == 0 && route_pose == 1,
          "end-freeze finishes with route_done after holdfor completes");

    unlink(rpath);
    rmdir(tmp);
    munmap(image, size);
    printf("bw2 world-survey CPU probe: %u checks passed\n", checks);
    return 0;
}
'''

LINK_PROBE_C = r'''
/* Real-link test: compiles and links world_survey.c + game_patches_ns2.c together (GAME_BOTW2) without weak-only fallback. */
#include "runtime.h"
#include "game_patches.h"
#include "world_survey.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

_Noreturn void runtime_fail(const char *msg) { fprintf(stderr, "link-probe fail: %s\n", msg); exit(3); }
void *runtime_symbol(const char *name) { (void)name; return NULL; }
int mfxup_output_enabled(void) { return 0; }
void dm_gfx_set_flag(const char *name, int v) { (void)name; (void)v; }
void *runtime_hle_wrap_named(void *fn, const char *name) { (void)name; return fn; }
int runtime_mouse_enabled(void) { return 0; }
uint64_t runtime_now_ns(void) { return 0; }
int runtime_setting_word(const char *name, char *word, size_t size) { (void)name; (void)word; (void)size; return 0; }
void runtime_setting_save(const char *name, const char *word, const char *what) { (void)name; (void)word; (void)what; }
int runtime_module_offset(uint64_t pc, const char **name, uint64_t *off) { (void)pc; (void)name; (void)off; return 0; }
void runtime_watch_set(uintptr_t addr, size_t len) { (void)addr; (void)len; }

enum {
    FILE_SIZE = 0x23178a8, TEXT_END = 0x16627f0, RO_OFF = 0x1663000, DATA_OFF = 0x1c70000,
    KEY_OFF = 0x1fa0000, PATCH_OFF = 0x1fb0000, DATA_PAGE = 0x2318000, SIZE = DATA_PAGE + 0x4000,
};

int main(void) {
    uint8_t *image = mmap(NULL, SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (image == MAP_FAILED) return 4;
    char kind; uint32_t off, word;
    while (scanf(" %c %x %x", &kind, &off, &word) == 3) memcpy(image + off, &word, 4);
    const uint32_t set_mtx[] = {0xd503237f, 0xd101c3ff, 0xfd0013ea, 0xf90027f7, 0x6d02a3e9};
    memcpy(image + 0x970a54, set_mtx, sizeof set_mtx);
    Module m = {.name = "main", .base = image, .size = SIZE, .file_size = FILE_SIZE, .text_end = TEXT_END,
                .ro_off = RO_OFF, .data_off = DATA_OFF, .patch_off = PATCH_OFF, .key_off = KEY_OFF};
    runtime_game_patches(&m);
    if (runtime_bench_cam != image + DATA_PAGE + 0x200) {
        fprintf(stderr, "FAIL: strong runtime_bench_cam not bound (%p != %p)\n",
                (void *)runtime_bench_cam, (void *)(image + DATA_PAGE + 0x200));
        return 5;
    }
    if (runtime_survey_command("survey pos linkcheck\n") != 1 || !runtime_survey_pending) {
        fprintf(stderr, "FAIL: strong runtime_survey_init not invoked by bw2_patches\n");
        return 6;
    }
    runtime_survey_cancel_user();
    munmap(image, SIZE);
    printf("bw2 world-survey real-link probe: ok\n");
    return 0;
}
'''


@unittest.skipUnless(sys.platform == 'darwin', 'the runtime builds on macOS')
class Bw2WorldSurvey(unittest.TestCase):
    def test_bw2_world_survey_cpu_probe(self):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            self.skipTest('A C compiler is required')
        with tempfile.TemporaryDirectory() as td:
            src = Path(td) / 'probe.c'
            exe = Path(td) / 'probe'
            src.write_text(PROBE_C)
            build = subprocess.run(
                [compiler, '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                 '-DGAME_BOTW2=1', '-DGAME_NS2=1',
                 '-I' + str(TOTK / 'runtime'),
                 '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
                 '-I' + str(ROOT / 'tests'),
                 str(src), '-o', str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            home = Path(td) / 'home'
            user_profile = home / 'Library/Application Support/MacNativeGames/BotW2/profile'
            (user_profile / 'child').mkdir(parents=True)
            (user_profile.parent / 'profile-agent').mkdir()
            (Path(td) / 'profile-link').symlink_to(user_profile, target_is_directory=True)
            legacy_profile = Path(td) / 'analysis/phase6-profile'
            (legacy_profile / 'child').mkdir(parents=True)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30,
                                 cwd=td, env={**os.environ, 'HOME': str(home)})
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('bw2 world-survey CPU probe:', run.stdout)

    def test_bw2_world_survey_real_link_with_game_patches(self):
        """Link world_survey.c and game_patches_ns2.c together to verify strong definitions override weak defaults."""
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            self.skipTest('A C compiler is required')
        sys.path.insert(0, str(ROOT / 'tests'))
        import test_bw2_mod_sites as mod_sites
        derived = mod_sites.derive_bw2_sites()
        data_sites = mod_sites.derive_bw2_data_sites()
        stdin = (''.join(f'T {off:x} {word:x}\n' for off, word in sorted(derived.items())) +
                 ''.join(f'D {off:x} {word:x}\n' for off, word in sorted(data_sites.items())))
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            src, exe = root / 'link.c', root / 'link'
            prof = root / 'test-profile'
            prof.mkdir()
            src.write_text(LINK_PROBE_C)
            build = subprocess.run(
                [compiler, '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
                 '-DGAME_BOTW2=1', '-DGAME_NS2=1',
                 '-I' + str(TOTK / 'runtime'),
                 '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
                 str(src), str(TOTK / 'runtime/world_survey.c'), str(TOTK / 'runtime/game_patches_ns2.c'),
                 '-framework', 'CoreFoundation', '-o', str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            env = {k: v for k, v in os.environ.items() if not k.startswith('TOTK_')}
            env.update(TOTK_SURVEY='1', TOTK_SLOT_OWNER='agent', TOTK_PROFILE_DIR=str(prof))
            run = subprocess.run([str(exe)], input=stdin, capture_output=True, text=True, timeout=30, cwd=td, env=env)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('bw2 world-survey real-link probe: ok', run.stdout)

    def test_bw2_ios_guards_and_non_bw2_isolation(self):
        """iOS builds of GAME_BOTW2 exclude survey sync/tick paths; non-BOTW2/TOTK2 NS2 games remain stubbed."""
        ws_h = (TOTK / 'runtime/world_survey.h').read_text()
        ws_c = (TOTK / 'runtime/world_survey.c').read_text()
        hle = (TOTK / 'third_party/d2r_gfx/gfx/nvn/hle_nvn.c').read_text()
        self.assertIn('#if defined(GAME_TOTK2) || (defined(GAME_BOTW2) && !TARGET_OS_IPHONE)', ws_h)
        self.assertIn('#if defined(GAME_TOTK2) || (defined(GAME_BOTW2) && !TARGET_OS_IPHONE)', hle)
        self.assertIn('!(defined(GAME_BOTW2) && !TARGET_OS_IPHONE)', ws_c)
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            self.skipTest('A C compiler is required')
        with tempfile.TemporaryDirectory() as td:
            # Verify world_survey.c compiles as a stub for GAME_DKB (non-BW2/TK2 NS2 game).
            obj = Path(td) / 'dkb.o'
            res = subprocess.run(
                [compiler, '-std=c11', '-c', '-Wall', '-Wextra', '-Werror',
                 '-DGAME_DKB=1', '-DGAME_NS2=1',
                 '-I' + str(TOTK / 'runtime'),
                 '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
                 str(TOTK / 'runtime/world_survey.c'), '-o', str(obj)],
                capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, res.stdout + res.stderr)


if __name__ == '__main__':
    unittest.main()
