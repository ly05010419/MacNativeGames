"""CPU-only unit tests for Breath of the Wild 1.9.0 (GAME_BOTW190) world survey and benchmark camera:
1. world_survey.c: default-off gating, agent/profile guards, verified 1.9.0 Actor::setMtx prologue (main+0x15337ac),
   runtime_survey_sync ({0x130, 0x70}), GraphicsNvn static sync fallback (main+0x1e34748 -> +0x50 -> +0x70),
   PlayerMgr traversal (main+0x1e13ed0 -> +0x60 = GameROMPlayer, +0x88 = pos[3], +0x398 = 3x4 mMtx),
   and survey pos / move / fly / route (route_load, route_sample, hour, freeze, holdfor) / cancel handling.
2. game_patches_botw.c patch_bench_cam: real ARM64 execution of the 16-byte jump pad at text_end padding +0x000
   and leaf trampoline overriding LookAtCamera (+0x38/+0x44/+0x50/+0x74) at main+0xc2dbe0 -> main+0x10ec4f0,
   zero-touch when TOTK_SURVEY is unset/0 or TOTK_EXPORT_IOS is set, and mismatch/padding rejection.
3. Site table (botw_pchtxt_sites.h) and GAME_BOTW160 / GAME_TOTK / iOS (TARGET_OS_IPHONE) isolation."""
from pathlib import Path
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
TOTK = ROOT / 'games/totk'
RUNTIME = TOTK / 'runtime'

SURVEY_PROBE_C = r'''
#include "world_survey.c"
#include <math.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

static unsigned checks, moves;
static float last_matrix[12];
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
static void mock_force(void *actor, const float *m, uint32_t immediate, uint32_t update_physics) {
    check(immediate == 1 && update_physics == 1, "BotW 1.9.0 Actor::setMtx flags (1, 1)");
    moves++;
    memcpy(last_matrix, m, sizeof last_matrix);
    memcpy((char *)actor + BOTW190_ACTOR_MTX, m, sizeof last_matrix);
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
    /* Verify static constants match verified retail BotW 1.9.0 (CD57B23FA4BBAD65) offsets */
    check(BOTW190_PLAYER_ROOT == 0x1e13ed0u, "BOTW190_PLAYER_ROOT == 0x1e13ed0");
    check(BOTW190_PLAYER_STEP == 0x60u, "BOTW190_PLAYER_STEP == 0x60");
    check(BOTW190_PLAYER_POS == 0x88u, "BOTW190_PLAYER_POS == 0x88");
    check(BOTW190_ACTOR_NAME == 0x10u, "BOTW190_ACTOR_NAME == 0x10");
    check(BOTW190_ACTOR_MTX == 0x398u, "BOTW190_ACTOR_MTX == 0x398");
    check(BOTW190_SET_MTX == 0x15337acu, "BOTW190_SET_MTX == 0x15337ac");
    check(BOTW190_GRAPHICS_NVN_SLOT == 0x1e34748u, "BOTW190_GRAPHICS_NVN_SLOT == 0x1e34748");
    check(runtime_survey_sync[0] == 0x130 && runtime_survey_sync[1] == 0x70, "BotW 1.9.0 runtime_survey_sync == {0x130, 0x70}");

    size_t size = BOTW190_GRAPHICS_NVN_SLOT + 0x100u;
    unsigned char *image = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    check(image != MAP_FAILED, "fake BotW 1.9.0 main image");
    const uint32_t entry[] = {0xa9bd7bfd, 0xa90157f6, 0xa9024ff4, 0x910003fd, 0x2a0303f3};
    memcpy(image + BOTW190_SET_MTX, entry, sizeof entry);
    g_mod = (Module){.name = "main", .base = image, .size = size, .text_end = BOTW190_SET_MTX + sizeof entry};

    /* 1. Default off: TOTK_SURVEY unset or 0 leaves survey disabled */
    float clock_value = 12345;
    scan_hits = malloc(sizeof *scan_hits);
    check(scan_hits != NULL, "fake clock scan result");
    scan_hits[0].at = (uintptr_t)&clock_value; scan_hits[0].v = clock_value; scan_n = 1;
    const char *disabled_commands[] = {
        "survey clockset 12\n", "survey clockscan2 1 2\n", "survey clockscan 0 86400\n",
        "survey clockfind\n", "survey clockwatch\n", "survey peek 0 8\n", "survey clocks\n",
        "survey pos offcheck\n", "survey move offcheck 1 2 3 1\n",
        "survey fly offcheck 1 2 3 1\n", "survey route offcheck missing.txt\n",
        "survey unknown\n"
    };
    for (unsigned off = 0; off < 2; off++) {
        if (off) setenv("TOTK_SURVEY", "0", 1); else unsetenv("TOTK_SURVEY");
        runtime_survey_init(&g_mod);
        check(!survey_enabled, "survey disabled when unset or 0");
        for (unsigned i = 0; i < sizeof disabled_commands / sizeof *disabled_commands; i++) {
            check(runtime_survey_command(disabled_commands[i]) == 1, "disabled survey command consumed");
            check(clock_value == 12345, "disabled clockset does not write clock memory");
            check(scan_n == 1 && scan_hits[0].at == (uintptr_t)&clock_value && scan_hits[0].v == 12345 &&
                  !clock_state && !clock_n && !runtime_survey_pending && !request.kind,
                  "disabled commands leave scan and request state unchanged");
        }
        check(runtime_survey_command("key 1 20\n") == 0 &&
              runtime_survey_command("unknown command\n") == 0 &&
              runtime_survey_command("surveyish pos\n") == 0,
              "non-survey input passes through when disabled");
    }
    free(scan_hits); scan_hits = NULL; scan_n = 0;

    /* 2. VR read-only player pos works without TOTK_SURVEY */
    runtime_player_init(&g_mod);
    unsigned char mgr[0x100] = {0}, actor[0x500] = {0};
    pointer(image, BOTW190_PLAYER_ROOT, mgr);
    pointer(mgr, BOTW190_PLAYER_STEP, actor);
    pointer(actor, BOTW190_ACTOR_NAME, "GameROMPlayer");
    float init_mtx[12] = {
        0.0f, 0.0f, 1.0f,  100.5f,
        0.0f, 1.0f, 0.0f,  200.25f,
       -1.0f, 0.0f, 0.0f, -300.75f,
    };
    float mgr_pos[3] = {100.5f, 200.25f, -300.75f};
    memcpy(actor + BOTW190_ACTOR_MTX, init_mtx, sizeof init_mtx);
    memcpy(mgr + BOTW190_PLAYER_POS, mgr_pos, sizeof mgr_pos);
    check(runtime_player_pos_address() == (uintptr_t)(mgr + BOTW190_PLAYER_POS),
          "VR player pos resolved via PlayerMgr + 0x88");

    /* 3. GraphicsNvn static sync fallback (main+0x1e34748 -> +0x50 -> +0x70) */
    check(runtime_survey_sync_address() == 0, "null GraphicsNvn returns 0");
    unsigned char gfx[0x100] = {0}, disp[0x100] = {0}, sync_obj[0x40] = {0};
    pointer(image, BOTW190_GRAPHICS_NVN_SLOT, gfx);
    pointer(gfx, 0x50, disp);
    pointer(disp, 0x70, sync_obj);
    check(runtime_survey_sync_address() == (uintptr_t)sync_obj, "GraphicsNvn sync fallback resolves sync_obj");
    pointer(gfx, 0x50, (void *)0x1234);
    check(runtime_survey_sync_address() == 0, "unmapped DisplayBufferNvn handled safely");
    pointer(gfx, 0x50, disp);

    /* 4. Negative init checks: session ownership, protected profiles, verified Actor::setMtx prologue */
    char tmp[] = "/tmp/botw190-survey-test-XXXXXX";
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
    snprintf(user_profile, sizeof user_profile, "%s/Library/Application Support/MacNativeGames/BotW/profile", getenv("HOME"));
    setenv("TOTK_PROFILE_DIR", user_profile, 1);
    check(run_fail_child(try_init), "real launcher user profile refused");
    strlcat(user_profile, "/child", sizeof user_profile);
    setenv("TOTK_PROFILE_DIR", user_profile, 1);
    check(run_fail_child(try_init), "user profile descendant refused");
    setenv("TOTK_PROFILE_DIR", "profile-link", 1);
    check(run_fail_child(try_init), "symlink to real user profile refused");
    setenv("TOTK_PROFILE_DIR", "analysis/phase6-profile", 1);
    check(run_fail_child(try_init), "legacy user profile refused");
    setenv("TOTK_PROFILE_DIR", "analysis/phase6-profile/child", 1);
    check(run_fail_child(try_init), "legacy user profile descendant refused");
    setenv("TOTK_PROFILE_DIR", "legacy-profile-link", 1);
    check(run_fail_child(try_init), "symlink to legacy user profile refused");
    unsetenv("TOTK_PROFILE_DIR");
    check(run_fail_child(try_init), "missing profile dir refused");
    setenv("TOTK_PROFILE_DIR", tmp, 1);
    image[BOTW190_SET_MTX] ^= 1;
    check(run_fail_child(try_init), "corrupted Actor::setMtx prologue refused");
    image[BOTW190_SET_MTX] ^= 1;

    /* 5. Separate sibling profile-agent succeeds; then pos / move / fly / route / freeze / cancel */
    snprintf(user_profile, sizeof user_profile, "%s/Library/Application Support/MacNativeGames/BotW/profile-agent", getenv("HOME"));
    setenv("TOTK_PROFILE_DIR", user_profile, 1);
    runtime_survey_init(&g_mod);
    check(survey_enabled == 1, "survey enabled after verified init");
    survey_force = mock_force;

    /* Wrong actor name & unmapped pointer safety */
    pointer(actor, BOTW190_ACTOR_NAME, "Enemy!");
    check(player_actor() == 0, "wrong actor name rejected");
    pointer(actor, BOTW190_ACTOR_NAME, "GameROMPlayer");
    pointer(mgr, BOTW190_PLAYER_STEP, (void *)0x1234);
    check(player_actor() == 0, "unmapped actor rejected without fault");
    pointer(mgr, BOTW190_PLAYER_STEP, actor);
    check(player_actor() == (uintptr_t)actor, "GameROMPlayer actor restored");

    /* survey pos */
    check(runtime_survey_command("survey pos check1\n") == 1 && runtime_survey_pending, "survey pos queued");
    runtime_survey_tick(1);
    check(!runtime_survey_pending && moves == 0, "survey pos completes without moving");

    /* survey move (verifies rotation preserved & translation written to [3],[7],[11]) */
    check(runtime_survey_command("survey move hop 11 22 33 2\n") == 1 && runtime_survey_pending, "survey move queued");
    runtime_survey_tick(2); check(moves == 1 && runtime_survey_pending, "move frame 1");
    runtime_survey_tick(3); check(moves == 2 && !runtime_survey_pending, "move frame 2 completes");
    float got_m[12]; memcpy(got_m, actor + BOTW190_ACTOR_MTX, sizeof got_m);
    check(got_m[3] == 11 && got_m[7] == 22 && got_m[11] == 33, "move updated player matrix translation");
    check(got_m[2] == 1.0f && got_m[5] == 1.0f && got_m[8] == -1.0f, "move preserved player 3x3 rotation");

    /* survey fly */
    check(runtime_survey_command("survey fly glide 21 32 43 4\n") == 1 && runtime_survey_pending, "survey fly queued");
    for (uint64_t f = 4; f <= 7; f++) runtime_survey_tick(f);
    check(!runtime_survey_pending && moves == 6, "fly completes in 4 frames");
    memcpy(got_m, actor + BOTW190_ACTOR_MTX, sizeof got_m);
    check(fabsf(got_m[3] - 21) < 1e-4f && fabsf(got_m[7] - 32) < 1e-4f && fabsf(got_m[11] - 43) < 1e-4f, "fly reached target");

    /* survey route with hour, freeze, holdfor -> refused without runtime_bench_cam */
    char rpath[PATH_MAX];
    snprintf(rpath, sizeof rpath, "%s/route.txt", tmp);
    FILE *rf = fopen(rpath, "w");
    check(rf != NULL, "create route file");
    fprintf(rf, "# BotW 1.9.0 benchmark route test\n");
    fprintf(rf, "start 50 60 70\n");
    fprintf(rf, "hour 10\n");
    fprintf(rf, "holdfor 4\n");
    fprintf(rf, "freeze 0.5\n");
    fprintf(rf, "k 0 50 65 70 0 0 1 0 1 0 0.8\n");
    fprintf(rf, "k 1 60 65 80 0 0 1 0 1 0 0.9\n");
    fprintf(rf, "k 2 70 70 90 1 0 0 0 1 0 1.0\n");
    fclose(rf);
    char cmd[PATH_MAX + 64];
    snprintf(cmd, sizeof cmd, "survey route testroute %s\n", rpath);
    check(runtime_survey_command(cmd) == 1 && !runtime_survey_pending, "route refused without runtime_bench_cam");

    /* route_load + route_sample + hour/freeze/holdfor + bench cam activation */
    float fake_clock = 0;
    clock_at[0] = (uintptr_t)&fake_clock;
    clock_n = 1;
    clock_state = 3;
    _Alignas(16) unsigned char bench_cam[128] = {0};
    runtime_bench_cam = bench_cam;
    check(runtime_survey_command(cmd) == 1 && runtime_survey_pending, "route accepted with runtime_bench_cam");
    runtime_survey_tick(8);
    check(route_on == 1 && runtime_survey_pending, "route entered wait phase");
    check(route_hour == 10 && fabsf(fake_clock - 36000.0f) < 1e-3f, "route hour 10 wrote clock");
    check(route_freezes == 1 && fabsf(route_freeze[0] - 0.5f) < 1e-5f && fabsf(route_holdfor - 4.0f) < 1e-5f,
          "route freeze and holdfor loaded");
    uint32_t cam_active = 0; memcpy(&cam_active, bench_cam, 4);
    check(cam_active == 1, "bench cam activated on route_begin");
    float f_eye[3], f_at[3], f_up[3], f_fov = 0;
    memcpy(f_eye, bench_cam + 72, sizeof f_eye);
    memcpy(f_at, bench_cam + 84, sizeof f_at);
    memcpy(f_up, bench_cam + 56, sizeof f_up);
    memcpy(&f_fov, bench_cam + 96, 4);
    check(fabsf(f_eye[0] - 50) < 1e-4f && fabsf(f_eye[1] - 65) < 1e-4f && fabsf(f_eye[2] - 70) < 1e-4f, "bench cam eye matches k0");
    check(fabsf(f_at[0] - 50) < 1e-4f && fabsf(f_at[1] - 65) < 1e-4f && fabsf(f_at[2] - 71) < 1e-4f, "bench cam target = eye + fwd");
    check(fabsf(f_up[1] - 1) < 1e-4f && fabsf(f_fov - 0.8f) < 1e-4f, "bench cam up & fov match k0");
    memcpy(got_m, actor + BOTW190_ACTOR_MTX, sizeof got_m);
    check(got_m[3] == 50 && got_m[7] == 65 && got_m[11] == 70, "route teleported Link 5 m above start");

    /* Verify route_sample interpolation & freeze hold progression */
    CamFrame mid = route_sample(0.5f);
    check(fabsf(mid.pos[0] - 55.0f) < 1e-3f && fabsf(mid.pos[2] - 75.0f) < 1e-3f && fabsf(mid.fov - 0.85f) < 1e-3f,
          "route_sample midpoint interpolated");
    /* Simulate landing at start (y <= start.y + 2) and completing wait + hitting freeze */
    float landed[12]; memcpy(landed, actor + BOTW190_ACTOR_MTX, sizeof landed);
    landed[7] = 60.0f; memcpy(actor + BOTW190_ACTOR_MTX, landed, sizeof landed);
    route_wait = 0.0f;
    runtime_survey_tick(9);
    check(route_on == 2 && route_t == 0.0f, "route entered measure phase after landing");
    route_last = now_seconds() - 0.6;
    runtime_survey_tick(10);
    check(fabsf(route_t - 0.5f) < 1e-4f && route_pose == 0 && !route_frozen, "route clamped at freeze T=0.5");
    route_last = now_seconds() - 3.1;
    runtime_survey_tick(11);
    check(route_frozen == 1 && route_pose == 0, "route reported route_frozen after 3 s hold");
    route_last = now_seconds() - 1.0;
    runtime_survey_tick(12);
    check(route_pose == 1 && route_frozen == 0, "route advanced past freeze after holdfor=4 s");

    /* User input cancels route and disables bench cam */
    runtime_survey_cancel_user();
    memcpy(&cam_active, bench_cam, 4);
    check(!runtime_survey_pending && route_on == 0 && cam_active == 0, "user input cancels route and turns bench cam off");

    unlink(rpath);
    rmdir(tmp);
    munmap(image, size);
    printf("botw190 world-survey CPU probe: %u checks passed\n", checks);
    return 0;
}
'''

BENCH_CAM_PROBE_C = r'''
#include <libkern/OSCacheControl.h>
#include <math.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

static jmp_buf g_fail_jmp;
static int g_fail_armed;
static char g_fail_msg[256];
_Noreturn void runtime_fail(const char *m) {
    snprintf(g_fail_msg, sizeof g_fail_msg, "%s", m ? m : "(null)");
    if (g_fail_armed) longjmp(g_fail_jmp, 1);
    fprintf(stderr, "UNEXPECTED runtime_fail: %s\n", g_fail_msg);
    exit(2);
}

uint8_t *runtime_bench_cam;
#include "game_patches_botw.c"

static unsigned checks, failures;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; fprintf(stderr, "FAIL %d: ", __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

enum {
    FAKE_TEXT_END = 0x15a1c64u,
    FAKE_FILE_SZ  = 0x15b0000u,
    FAKE_DATA_OFF = 0x15b0000u,
    FAKE_MAP_SIZE = FAKE_DATA_OFF + 0x4000u,
};

static const struct { uint32_t off, word; } RETAIL[] = {
    {0xc2dbbcu, 0xbd007500u},
    {0xc2dbdcu, 0xf9484660u},
    {0xc2dbe0u, 0x9412fa44u},
    {0xc2dbe4u, 0xf9484660u},
    {0x10ec4f0u, 0xa9be7bfdu},
};

static void reset_image(uint8_t *base) {
    const uint64_t stub = ((FAKE_TEXT_END + 15u) & ~15ULL) + BOTW190_BENCH_CAM_STUB_SKIP;
    memset(base + stub, 0, 16);
    memset(base + FAKE_DATA_OFF + BOTW190_BENCH_CAM_DATA, 0, BOTW190_BENCH_CAM_BYTES);
    for (size_t i = 0; i < sizeof RETAIL / sizeof *RETAIL; i++)
        memcpy(base + RETAIL[i].off, &RETAIL[i].word, 4);
    runtime_bench_cam = NULL;
    g_botw190_bench_cam.block = NULL;
    g_botw190_bench_cam.target = 0;
}

/* Mock LookAtCamera::update target: records observed pos/at/up/fov and increments hit count. */
static unsigned g_cam_calls;
static float g_seen[10];
static void *g_seen_cam;
static void mock_camera_update(void *cam) {
    g_cam_calls++;
    g_seen_cam = cam;
    const uint8_t *c = (const uint8_t *)cam;
    memcpy(g_seen + 0, c + 0x38, 12); /* pos */
    memcpy(g_seen + 3, c + 0x44, 12); /* at */
    memcpy(g_seen + 6, c + 0x50, 12); /* up */
    memcpy(g_seen + 9, c + 0x74, 4);  /* fov */
}

int main(void) {
    uint8_t *base = mmap(NULL, FAKE_MAP_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    CHECK(base != MAP_FAILED, "mmap fake 1.9.0 image");
    Module m = {
        .name = "main",
        .base = base,
        .file_size = FAKE_FILE_SZ,
        .text_end = FAKE_TEXT_END,
        .size = FAKE_MAP_SIZE,
    };
    const uint64_t stub = ((FAKE_TEXT_END + 15u) & ~15ULL) + BOTW190_BENCH_CAM_STUB_SKIP;

    /* 1. Zero-touch when TOTK_SURVEY is unset, "0", or TOTK_EXPORT_IOS is set */
    for (int mode = 0; mode < 3; mode++) {
        reset_image(base);
        unsetenv("TOTK_SURVEY");
        unsetenv("TOTK_EXPORT_IOS");
        if (mode == 1) setenv("TOTK_SURVEY", "0", 1);
        if (mode == 2) { setenv("TOTK_SURVEY", "1", 1); setenv("TOTK_EXPORT_IOS", "/tmp/ios", 1); }
        patch_bench_cam(&m);
        CHECK(runtime_bench_cam == NULL, "mode %d: runtime_bench_cam must stay NULL", mode);
        for (size_t i = 0; i < sizeof RETAIL / sizeof *RETAIL; i++) {
            uint32_t have = 0; memcpy(&have, base + RETAIL[i].off, 4);
            CHECK(have == RETAIL[i].word, "mode %d: site %#x modified", mode, RETAIL[i].off);
        }
        for (unsigned i = 0; i < 16; i++) CHECK(base[stub + i] == 0, "mode %d: stub byte %u touched", mode, i);
    }

    /* 2. Reject mismatch on each of the 5 checked words, occupied stub padding, and occupied data slot */
    unsetenv("TOTK_EXPORT_IOS");
    setenv("TOTK_SURVEY", "1", 1);
    for (size_t i = 0; i < sizeof RETAIL / sizeof *RETAIL; i++) {
        reset_image(base);
        base[RETAIL[i].off] ^= 1;
        volatile int caught = 0;
        g_fail_armed = 1;
        if (setjmp(g_fail_jmp) == 0) patch_bench_cam(&m); else caught = 1;
        g_fail_armed = 0;
        CHECK(caught == 1 && strstr(g_fail_msg, "benchmark camera") != NULL, "mismatch %zu caught", i);
    }
    reset_image(base);
    base[stub + 4] = 0x55;
    {
        volatile int caught = 0;
        g_fail_armed = 1;
        if (setjmp(g_fail_jmp) == 0) patch_bench_cam(&m); else caught = 1;
        g_fail_armed = 0;
        CHECK(caught == 1 && strstr(g_fail_msg, "jump-pad padding") != NULL, "occupied jump pad caught");
    }
    reset_image(base);
    base[FAKE_DATA_OFF + BOTW190_BENCH_CAM_DATA + 8] = 1;
    {
        volatile int caught = 0;
        g_fail_armed = 1;
        if (setjmp(g_fail_jmp) == 0) patch_bench_cam(&m); else caught = 1;
        g_fail_armed = 0;
        CHECK(caught == 1 && strstr(g_fail_msg, "data slot") != NULL, "occupied data slot caught");
    }

    /* 3. Active macOS ARM64 installation + live native execution of jump pad & trampoline */
    reset_image(base);
    patch_bench_cam(&m);
    CHECK(runtime_bench_cam == base + FAKE_DATA_OFF + BOTW190_BENCH_CAM_DATA, "runtime_bench_cam == data+0x200");
    CHECK(g_botw190_bench_cam.target == (uint64_t)(uintptr_t)(base + BOTW190_BENCH_CAM_TARGET), "target == base+0x10ec4f0");

    /* Build a minimal executable call wrapper right around main+0xc2dbe0:
         0xc2dbdc: stp x29, x30, [sp, #-16]!  (0xa9bf7bfd)
         0xc2dbe0: bl  <stub>                 (patched by patch_bench_cam)
         0xc2dbe4: ldp x29, x30, [sp], #16    (0xa8c17bfd)
         0xc2dbe8: ret                        (0xd65f03c0)
       And redirect g_botw190_bench_cam.target to mock_camera_update to observe the LookAtCamera state. */
    const uint32_t pre = 0xa9bf7bfdu, post0 = 0xa8c17bfdu, post1 = 0xd65f03c0u;
    memcpy(base + 0xc2dbdc, &pre, 4);
    memcpy(base + 0xc2dbe4, &post0, 4);
    memcpy(base + 0xc2dbe8, &post1, 4);
    g_botw190_bench_cam.target = (uint64_t)(uintptr_t)mock_camera_update;

    CHECK(mprotect(base, FAKE_DATA_OFF, PROT_READ | PROT_EXEC) == 0, "mprotect RX");
    sys_icache_invalidate(base + 0xc2dbdc, 16);
    sys_icache_invalidate(base + stub, 16);

    void (*call_site)(void *) = (void (*)(void *))(void *)(base + 0xc2dbdc);
    _Alignas(16) unsigned char cam[0x100] = {0};
    const float orig_pos[3] = {1, 2, 3}, orig_at[3] = {4, 5, 6}, orig_up[3] = {0, 1, 0};
    const float orig_fov = 0.75f;
    memcpy(cam + 0x38, orig_pos, 12);
    memcpy(cam + 0x44, orig_at, 12);
    memcpy(cam + 0x50, orig_up, 12);
    memcpy(cam + 0x74, &orig_fov, 4);

    /* Inactive (block[+0] == 0): gameplay camera passes through bit-for-bit */
    call_site(cam);
    CHECK(g_cam_calls == 1 && g_seen_cam == cam, "inactive: mock LookAtCamera::update reached");
    CHECK(g_seen[0] == 1 && g_seen[1] == 2 && g_seen[2] == 3 &&
          g_seen[3] == 4 && g_seen[4] == 5 && g_seen[5] == 6 &&
          g_seen[6] == 0 && g_seen[7] == 1 && g_seen[8] == 0 &&
          g_seen[9] == 0.75f, "inactive: gameplay camera untouched");

    /* Active (block[+0] == 1): benchmark camera overrides pos/at/up/fov */
    const float bench_eye[3] = {-100.5f, 250.25f, 333.75f};
    const float bench_at[3]  = {-99.5f,  250.25f, 334.75f};
    const float bench_up[3]  = {0.0f, 0.96f, 0.28f};
    const float bench_fov    = 1.15f;
    memcpy(runtime_bench_cam + 72, bench_eye, 12);
    memcpy(runtime_bench_cam + 84, bench_at, 12);
    memcpy(runtime_bench_cam + 56, bench_up, 12);
    memcpy(runtime_bench_cam + 96, &bench_fov, 4);
    atomic_store((_Atomic uint32_t *)(void *)runtime_bench_cam, 1);

    call_site(cam);
    CHECK(g_cam_calls == 2 && g_seen_cam == cam, "active: mock LookAtCamera::update reached");
    CHECK(fabsf(g_seen[0] - bench_eye[0]) < 1e-5f && fabsf(g_seen[1] - bench_eye[1]) < 1e-5f && fabsf(g_seen[2] - bench_eye[2]) < 1e-5f,
          "active: eye overridden");
    CHECK(fabsf(g_seen[3] - bench_at[0]) < 1e-5f && fabsf(g_seen[4] - bench_at[1]) < 1e-5f && fabsf(g_seen[5] - bench_at[2]) < 1e-5f,
          "active: target overridden");
    CHECK(fabsf(g_seen[6] - bench_up[0]) < 1e-5f && fabsf(g_seen[7] - bench_up[1]) < 1e-5f && fabsf(g_seen[8] - bench_up[2]) < 1e-5f,
          "active: up overridden");
    CHECK(fabsf(g_seen[9] - bench_fov) < 1e-5f, "active: fov overridden");

    /* Turned off again: next frame's gameplay camera passes through cleanly */
    atomic_store((_Atomic uint32_t *)(void *)runtime_bench_cam, 0);
    memcpy(cam + 0x38, orig_pos, 12);
    memcpy(cam + 0x44, orig_at, 12);
    memcpy(cam + 0x50, orig_up, 12);
    memcpy(cam + 0x74, &orig_fov, 4);
    call_site(cam);
    CHECK(g_cam_calls == 3 && g_seen[0] == 1 && g_seen[3] == 4 && g_seen[9] == 0.75f, "deactivated: gameplay camera restored");

    munmap(base, FAKE_MAP_SIZE);
    printf("botw190 bench-cam ARM64 probe: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
'''


@unittest.skipUnless(sys.platform == 'darwin', 'the runtime builds on macOS')
class Botw190WorldSurvey(unittest.TestCase):
    def test_botw190_world_survey_cpu_probe(self):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            self.skipTest('A C compiler is required')
        with tempfile.TemporaryDirectory() as td:
            src = Path(td) / 'probe.c'
            exe = Path(td) / 'probe'
            src.write_text(SURVEY_PROBE_C)
            build = subprocess.run(
                [compiler, '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                 '-DGAME_BOTW=1', '-DGAME_BOTW190=1',
                 '-I' + str(RUNTIME),
                 '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
                 '-I' + str(ROOT / 'tests'),
                 str(src), '-o', str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            home = Path(td) / 'home'
            user_profile = home / 'Library/Application Support/MacNativeGames/BotW/profile'
            (user_profile / 'child').mkdir(parents=True)
            (user_profile.parent / 'profile-agent').mkdir()
            (Path(td) / 'profile-link').symlink_to(user_profile, target_is_directory=True)
            legacy_profile = Path(td) / 'analysis/phase6-profile'
            (legacy_profile / 'child').mkdir(parents=True)
            (Path(td) / 'legacy-profile-link').symlink_to(legacy_profile, target_is_directory=True)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30,
                                 cwd=td, env={**os.environ, 'HOME': str(home)})
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('botw190 world-survey CPU probe:', run.stdout)

    @unittest.skipUnless(platform.machine() == 'arm64', 'executes ARM64 benchmark camera jump pad')
    def test_botw190_bench_cam_arm64_probe(self):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            self.skipTest('A C compiler is required')
        with tempfile.TemporaryDirectory() as td:
            src = Path(td) / 'bench_cam_probe.c'
            exe = Path(td) / 'bench_cam_probe'
            src.write_text(BENCH_CAM_PROBE_C)
            build = subprocess.run(
                [compiler, '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                 '-Wno-unused-function', '-Wno-deprecated-declarations', '-Wno-unused-variable',
                 '-DGAME_BOTW=1', '-DGAME_BOTW190=1',
                 '-I' + str(RUNTIME),
                 '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
                 '-Wl,-undefined,dynamic_lookup', '-Wl,-dead_strip', '-framework', 'CoreFoundation',
                 str(src), '-o', str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30, cwd=td)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('0 failures', run.stdout)

    def test_botw_pchtxt_sites_table(self):
        sys.path.insert(0, str(TOTK / 'scripts'))
        import patch_sites  # noqa: E402
        text = (RUNTIME / 'botw_pchtxt_sites.h').read_text()
        m190 = re.search(r'#ifdef GAME_BOTW190\n(.*?)#else\n', text, re.S)
        m160 = re.search(r'#else\n(.*?)#endif', text, re.S)
        self.assertIsNotNone(m190)
        self.assertIsNotNone(m160)
        sites190 = {(int(a, 16), int(b, 16)) for a, b in re.findall(r'\{(0x[0-9a-f]+), (0x[0-9a-f]+)\}', m190.group(1))}
        sites160 = {(int(a, 16), int(b, 16)) for a, b in re.findall(r'\{(0x[0-9a-f]+), (0x[0-9a-f]+)\}', m160.group(1))}
        for off in (0xc2dbbc, 0xc2dbdc, 0xc2dbe0, 0xc2dbe4, 0x10ec4f0):
            self.assertIn((off, 4), sites190, f'missing 1.9.0 bench cam site {off:#x}')
            self.assertNotIn((off, 4), sites160, f'1.9.0 site {off:#x} leaked into 1.6.0 table')
        build190 = {(s.offset, s.size) for s in patch_sites.sites('botw190')}
        build190.discard((0x1d78198, 4))
        build190.add((0x1d78198, 8))
        self.assertEqual(sites190, build190)

    def test_game_and_ios_isolation(self):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            self.skipTest('A C compiler is required')
        inc = ['-I' + str(RUNTIME), '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include')]
        # Syntax-check world_survey.c across GAME_BOTW160, GAME_TOTK (v143), GAME_TOTK2, and GAME_BOTW190
        for label, defs in (
            ('botw160', ['-DGAME_BOTW=1', '-DGAME_BOTW160=1']),
            ('totk143', ['-DTOTK_GAME_V143=1']),
            ('totk2',   ['-DGAME_TOTK2=1', '-DGAME_NS2=1']),
            ('botw190', ['-DGAME_BOTW=1', '-DGAME_BOTW190=1']),
        ):
            with self.subTest(target=label):
                res = subprocess.run(
                    [compiler, '-std=c11', '-fsyntax-only', '-Wall', '-Wextra', '-Werror',
                     *defs, *inc, str(RUNTIME / 'world_survey.c')],
                    capture_output=True, text=True)
                self.assertEqual(res.returncode, 0, res.stdout + res.stderr)

        # Verify iOS (TARGET_OS_IPHONE=1) isolation: world_survey refuses TOTK_SURVEY=1 (no-op when unset),
        # and game_patches_botw.c omits patch_bench_cam cleanly.
        ios_probe = r'''
#include <TargetConditionals.h>
#undef TARGET_OS_IPHONE
#define TARGET_OS_IPHONE 1
#include <sys/wait.h>
#include <unistd.h>
#include "world_survey.c"
_Noreturn void runtime_fail(const char *why) { fprintf(stderr, "ios fail: %s\n", why); _exit(2); }
int runtime_module_offset(uint64_t pc, const char **name, uint64_t *off) { (void)pc; (void)name; (void)off; return 0; }
void runtime_watch_set(uintptr_t addr, size_t len) { (void)addr; (void)len; }
int main(void) {
    unsigned char buf[64] = {0};
    Module m = {.name = "main", .base = buf, .size = sizeof buf, .text_end = sizeof buf};
    unsetenv("TOTK_SURVEY");
    runtime_survey_init(&m);
    if (survey_enabled) return 1;
    setenv("TOTK_SURVEY", "1", 1);
    pid_t pid = fork();
    if (pid < 0) return 1;
    if (!pid) { runtime_survey_init(&m); _exit(0); }
    int st = 0; waitpid(pid, &st, 0);
    if (!(WIFEXITED(st) && WEXITSTATUS(st) == 2)) return 1;
    printf("botw190 iOS isolation ok\n");
    return 0;
}
'''
        with tempfile.TemporaryDirectory() as td:
            src = Path(td) / 'ios_probe.c'
            exe = Path(td) / 'ios_probe'
            src.write_text(ios_probe)
            build = subprocess.run(
                [compiler, '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                 '-Wno-unused-function', '-DGAME_BOTW=1', '-DGAME_BOTW190=1',
                 *inc, str(src), '-o', str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('botw190 iOS isolation ok', run.stdout)


if __name__ == '__main__':
    unittest.main()
