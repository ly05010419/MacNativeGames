"""CPU-only unit tests for Tears of the Kingdom NS2 (GAME_TOTK2) world survey (games/totk/runtime/world_survey.c):
verifies default-off gating, agent/profile guards, verified NS2 forceSetMatrix prologue (main+0x1c42d8),
runtime_survey_sync ({0x168, 0x78}), GraphicsNvn static sync fallback (main+0x3c17d10 -> +0x80 -> +0x78),
TOTK2 scene/Player actor traversal (main+0x3c28300 -> +0x2b0 -> components[13] -> links -> Player +0x218/+0x2b4/+0x2c0),
and survey pos / move / fly / route / cancel command handling without launching any game or GPU work."""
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
static void mock_force(void *actor, const float *m, uint32_t flag) {
    check(flag == 0, "normal physics move flag");
    moves++;
    memcpy(last_matrix, m, sizeof last_matrix);
    float xyz[] = {m[3], m[7], m[11]};
    memcpy((char *)actor + ACTOR_POS, xyz, sizeof xyz);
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
    /* Verify static constants match verified NS2 1.4.3 offsets */
    check(SCENE_SLOT == 0x3c28300, "TOTK2 SCENE_SLOT == 0x3c28300");
    check(FORCE_MATRIX == 0x1c42d8, "TOTK2 FORCE_MATRIX == 0x1c42d8");
    check(ACTOR_POS == 0x2b4 && ACTOR_ROT == 0x2c0, "TOTK2 actor pos/rot offsets");
    check(runtime_survey_sync[0] == 0x168 && runtime_survey_sync[1] == 0x78, "TOTK2 runtime_survey_sync == {0x168, 0x78}");

    size_t size = SCENE_SLOT + 0x100u;
    unsigned char *image = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    check(image != MAP_FAILED, "fake NS2 main image");
    const uint32_t entry[] = {0xd503237f, 0xa9bc7bfd, 0xa9015ff8, 0xa90257f6, 0xa9034ff4};
    memcpy(image + FORCE_MATRIX, entry, sizeof entry);
    g_mod = (Module){.name = "main", .base = image, .size = size, .text_end = FORCE_MATRIX + sizeof entry};

    /* 1. Default off: TOTK_SURVEY unset leaves survey disabled */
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
        check(!survey_enabled, "survey disabled when unset or off");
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
    unsigned char sm[0x300] = {0}, scene[0x60] = {0}, components[14 * 8] = {0}, resident[0x30] = {0},
                  links[0x70] = {0}, data[0x60] = {0}, actor[0x600] = {0};
    pointer(image, TOTK2_SCENE_SLOT, sm);
    pointer(sm, TOTK2_SCENE, scene);
    int n = 14; memcpy(scene + 0x50, &n, 4); pointer(scene, 0x58, components);
    pointer(components, 13 * 8, resident);
    n = 1; memcpy(resident + 0x20, &n, 4); pointer(resident, 0x28, links);
    pointer(links, 8, data); pointer(data, 0x40, actor); pointer(actor, TOTK2_ACTOR_NAME, "Player");
    float pos[] = {100.5f, 200.25f, -300.75f};
    float rot[] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    memcpy(actor + ACTOR_POS, pos, sizeof pos);
    memcpy(actor + ACTOR_ROT, rot, sizeof rot);
    check(runtime_player_pos_address() == (uintptr_t)(actor + ACTOR_POS), "VR player pos resolved via TOTK2_SCENE (+0x2b0)");

    /* 3. GraphicsNvn static sync fallback (main+0x3c17d10 -> +0x80 -> +0x78) */
    check(runtime_survey_sync_address() == 0, "null GraphicsNvn returns 0");
    unsigned char gfx[0x100] = {0}, disp[0x100] = {0}, sync_obj[0x40] = {0};
    pointer(image, TOTK2_GRAPHICS_NVN_SLOT, gfx);
    pointer(gfx, 0x80, disp);
    pointer(disp, 0x78, sync_obj);
    check(runtime_survey_sync_address() == (uintptr_t)sync_obj, "GraphicsNvn sync fallback resolves sync_obj");
    pointer(gfx, 0x80, (void *)0x1234);
    check(runtime_survey_sync_address() == 0, "unmapped DisplayBufferNvn handled safely");
    pointer(gfx, 0x80, disp);

    /* 4. Negative init checks: session ownership, protected profiles, verified forceSetMatrix prologue */
    char tmp[] = "/tmp/totk2-survey-test-XXXXXX";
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
    snprintf(user_profile, sizeof user_profile, "%s/Library/Application Support/MacNativeGames/TOTK2/profile", getenv("HOME"));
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
    image[FORCE_MATRIX] ^= 1;
    check(run_fail_child(try_init), "corrupted forceSetMatrix prologue refused");
    image[FORCE_MATRIX] ^= 1;

    /* 5. A sibling named profile-agent is separate; then move + fly + cancel + route. */
    snprintf(user_profile, sizeof user_profile, "%s/Library/Application Support/MacNativeGames/TOTK2/profile-agent", getenv("HOME"));
    setenv("TOTK_PROFILE_DIR", user_profile, 1);
    runtime_survey_init(&g_mod);
    check(survey_enabled == 1, "survey enabled after verified init");
    survey_force = mock_force;

    /* Wrong actor name & unmapped pointer safety */
    pointer(actor, TOTK2_ACTOR_NAME, "Enemy!");
    check(player_actor() == 0, "wrong actor name rejected");
    pointer(actor, TOTK2_ACTOR_NAME, "Player");
    pointer(data, 0x40, (void *)0x1234);
    check(player_actor() == 0, "unmapped actor rejected without fault");
    pointer(data, 0x40, actor);
    check(player_actor() == (uintptr_t)actor, "Player actor restored");

    /* survey pos */
    check(runtime_survey_command("survey pos check1\n") == 1 && runtime_survey_pending, "survey pos queued");
    runtime_survey_tick(1);
    check(!runtime_survey_pending && moves == 0, "survey pos completes without moving");

    /* survey move */
    check(runtime_survey_command("survey move hop 11 22 33 2\n") == 1 && runtime_survey_pending, "survey move queued");
    runtime_survey_tick(2); check(moves == 1 && runtime_survey_pending, "move frame 1");
    runtime_survey_tick(3); check(moves == 2 && !runtime_survey_pending, "move frame 2 completes");
    float got[3]; memcpy(got, actor + ACTOR_POS, sizeof got);
    check(got[0] == 11 && got[1] == 22 && got[2] == 33, "move updated player position");

    /* survey fly */
    check(runtime_survey_command("survey fly glide 21 32 43 4\n") == 1 && runtime_survey_pending, "survey fly queued");
    for (uint64_t f = 4; f <= 7; f++) runtime_survey_tick(f);
    check(!runtime_survey_pending && moves == 6, "fly completes in 4 frames");
    memcpy(got, actor + ACTOR_POS, sizeof got);
    check(fabsf(got[0] - 21) < 1e-4f && fabsf(got[1] - 32) < 1e-4f && fabsf(got[2] - 43) < 1e-4f, "fly reached target");

    /* survey route without bench cam -> no_camera */
    char rpath[PATH_MAX];
    snprintf(rpath, sizeof rpath, "%s/route.txt", tmp);
    FILE *rf = fopen(rpath, "w");
    check(rf != NULL, "create route file");
    fprintf(rf, "start 50 60 70\n");
    fprintf(rf, "k 0 50 65 70 0 0 1 0 1 0 0.8\n");
    fprintf(rf, "k 1 60 65 80 0 0 1 0 1 0 0.9\n");
    fclose(rf);
    char cmd[PATH_MAX + 64];
    snprintf(cmd, sizeof cmd, "survey route testroute %s\n", rpath);
    check(runtime_survey_command(cmd) == 1 && !runtime_survey_pending, "route refused without runtime_bench_cam");

    /* survey route with bench cam */
    _Alignas(16) unsigned char bench_cam[128] = {0};
    runtime_bench_cam = bench_cam;
    check(runtime_survey_command(cmd) == 1 && runtime_survey_pending, "route accepted with runtime_bench_cam");
    runtime_survey_tick(8);
    check(route_on == 1 && runtime_survey_pending, "route entered wait phase");
    uint32_t cam_active = 0; memcpy(&cam_active, bench_cam, 4);
    check(cam_active == 1, "bench cam activated on route_begin");
    double eye[3]; memcpy(eye, bench_cam + 8, sizeof eye);
    check(fabs(eye[0] - 50) < 1e-4 && fabs(eye[1] - 65) < 1e-4 && fabs(eye[2] - 70) < 1e-4, "bench cam eye matches keyframe 0");
    memcpy(got, actor + ACTOR_POS, sizeof got);
    check(got[0] == 50 && got[1] == 65 && got[2] == 70, "route teleported Link 5 m above start");

    /* User input cancels route and disables bench cam */
    runtime_survey_cancel_user();
    memcpy(&cam_active, bench_cam, 4);
    check(!runtime_survey_pending && route_on == 0 && cam_active == 0, "user input cancels route and turns bench cam off");

    unlink(rpath);
    rmdir(tmp);
    munmap(image, size);
    printf("tk2 world-survey CPU probe: %u checks passed\n", checks);
    return 0;
}
'''


@unittest.skipUnless(sys.platform == 'darwin', 'the runtime builds on macOS')
class Tk2WorldSurvey(unittest.TestCase):
    def test_tk2_world_survey_cpu_probe(self):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            self.skipTest('A C compiler is required')
        with tempfile.TemporaryDirectory() as td:
            src = Path(td) / 'probe.c'
            exe = Path(td) / 'probe'
            src.write_text(PROBE_C)
            build = subprocess.run(
                [compiler, '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                 '-DGAME_TOTK2=1', '-DGAME_NS2=1',
                 '-I' + str(TOTK / 'runtime'),
                 '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
                 '-I' + str(ROOT / 'tests'),
                 str(src), '-o', str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            home = Path(td) / 'home'
            user_profile = home / 'Library/Application Support/MacNativeGames/TOTK2/profile'
            (user_profile / 'child').mkdir(parents=True)
            (user_profile.parent / 'profile-agent').mkdir()
            (Path(td) / 'profile-link').symlink_to(user_profile, target_is_directory=True)
            legacy_profile = Path(td) / 'analysis/phase6-profile'
            (legacy_profile / 'child').mkdir(parents=True)
            (Path(td) / 'legacy-profile-link').symlink_to(legacy_profile, target_is_directory=True)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30,
                                 cwd=td, env={**os.environ, 'HOME': str(home)})
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('tk2 world-survey CPU probe:', run.stdout)


if __name__ == '__main__':
    unittest.main()
