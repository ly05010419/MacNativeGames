/* The rumble of Link's moves (games/totk/runtime/feedback_game.h, link_moves.h) from a pretend Link in this program's memory
   to the value each grip plays, with the real gamepad_feedback.m. Nothing is played. Built and run by
   tests/test_link_moves_rumble.py.

   Time here is this file's: runtime_now_ns and usleep (ours and the pulse thread's) run on a clock that only the main
   thread's sleep moves, a millisecond at a time, and each step waits until the pulse thread has done what was due. By the
   real clock the CI's busy machine slept through the 85 ms in which a value was to be seen (2026-12-15). */
#include <unistd.h>
static int probe_sleep(unsigned us);
#define usleep probe_sleep
#include "../games/totk/runtime/gamepad_feedback.m"
#include <assert.h>
static int rumbleOn = 1, input = 1; static char saved[64], fileWord[16];
_Noreturn void runtime_fail(const char *what) { fprintf(stderr, "runtime_fail: %s\n", what); abort(); }
static pthread_mutex_t clockLock = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t clockMoved = PTHREAD_COND_INITIALIZER;
static uint64_t clockNow = 10000000000ull, pulseWakes;   /* clockLock; when the pulse thread's sleep ends, 0: it is not asleep */
uint64_t runtime_now_ns(void) { pthread_mutex_lock(&clockLock); uint64_t t = clockNow; pthread_mutex_unlock(&clockLock); return t; }
static void pulse_settled(void) {   /* no pulse plays, or its thread sleeps until later than now */
    for (;;) {
        pthread_mutex_lock(&wantLock); int plays = pulseAt != 0; pthread_mutex_unlock(&wantLock);
        pthread_mutex_lock(&clockLock); int asleep = pulseWakes > clockNow; pthread_mutex_unlock(&clockLock);
        if (!plays || asleep) return;
        nanosleep(&(struct timespec){0, 20000}, NULL);
    }
}
static int probe_sleep(unsigned us) {
    if (!pthread_main_np()) {
        pthread_mutex_lock(&clockLock); pulseWakes = clockNow + us * 1000ull;
        while (clockNow < pulseWakes) pthread_cond_wait(&clockMoved, &clockLock);
        pulseWakes = 0; pthread_mutex_unlock(&clockLock);
        return 0;
    }
    pulse_settled();
    for (uint64_t left = us * 1000ull; left;) {
        uint64_t step = left < 1000000 ? left : 1000000; left -= step;
        pthread_mutex_lock(&clockLock); clockNow += step; pthread_cond_broadcast(&clockMoved); pthread_mutex_unlock(&clockLock);
        pulse_settled();
    }
    return 0;
}
int runtime_setting_word(const char *name, char *word, size_t size) { if (strcmp(name, "link-rumble.txt") || !*fileWord) return 0; snprintf(word, size, "%s", fileWord); return 1; }
void runtime_setting_save(const char *name, const char *word, const char *what) { (void)what; snprintf(saved, sizeof saved, "%s=%s", name, word); }
int runtime_dsu_motion_active(void) { return 0; }
int runtime_gamepad_game_input(void) { return input; }
void runtime_gamepad_hid_battery(int left, int percent) { (void)left; (void)percent; }
void runtime_gamepad_switch_capture(void *c, int pressed) { (void)c; (void)pressed; }
void runtime_gamepad_switch_left(void *c, int x, int y) { (void)c; (void)x; (void)y; }
void runtime_gamepad_switch_right(void *c, int x, int y) { (void)c; (void)x; (void)y; }
int runtime_rumble_enabled(void) { return 1; }
int runtime_feedback_choice(int gyro) { return !gyro && rumbleOn; }
int runtime_gyro_enabled(void) { return 0; }
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *reads) { *values = *reads = 0; }
static int opened; int runtime_save_opened(void) { return opened; }
#ifdef PROBE_SHIELD_STUB
extern int probeShield, probeShieldCalls;
#endif
static uint8_t image[16];
uint8_t *runtime_module_base(const char *name) { (void)name; return image; }

static uint64_t actor[0x100], list[16], part[32], step[16], player[0x200]; static char text[MOVE_NAME];
static void at(uint64_t *o, int offset, const void *v) { o[offset / 8] = (uintptr_t)v; }
static void link_does(const char *name, float frame) {
    snprintf(text, sizeof text, "%s", name); memcpy((char *)player + MOVE_FRAME, &frame, 4); moves_look(BOW_NOT_DRAWN);
}
static float peak(int ms) {   /* the strongest value on the weaker side */
    float p[2] = {0, 0};
    for (uint64_t end = runtime_now_ns() + ms * 1000000ull; runtime_now_ns() < end; usleep(1000)) {
        pthread_mutex_lock(&wantLock); for (int s = 0; s < 2; s++) if (wantAt[s]) p[s] = fmaxf(p[s], want[s][0]); pthread_mutex_unlock(&wantLock);
    }
    return fminf(p[0], p[1]);
}
static void tune(const char *dir, const char *moves) {
    char path[1024]; snprintf(path, sizeof path, "%s/link-rumble-moves.txt", dir);
    if (!moves) unlink(path); else { FILE *f = fopen(path, "w"); assert(f); fputs(moves, f); fclose(f); }
    usleep(1100000);   /* looked at once a second */
}
int main(int argc, char **argv) { @autoreleasepool {
    assert(argc == 2); char controls[1024]; snprintf(controls, sizeof controls, "%s/controls.txt", argv[1]); setenv("TOTK_CONTROLS", controls, 1);
    at(actor, MOVE_COMPONENTS, list); at(list, MOVE_ANIMATION, part); at(part, 0, image + MOVE_ANIMATION_VTABLE); at(part, MOVE_STEP1, step);
    at(step, MOVE_STEP2, player); at(player, 0, image + MOVE_PLAYER_VTABLE); at(player, MOVE_COMMAND, text);
    bowPlayer.actor = (uintptr_t)actor;

    assert(runtime_moves_available());
    assert(!runtime_moves_choice()); link_does("SwimDash", 0); assert(peak(40) == 0);   /* off without link-rumble.txt (#2557) */
    link_does("Move", 0); runtime_moves_choose(1); assert(!strcmp(saved, "link-rumble.txt=on")); assert(runtime_moves_choice());

    link_does("Wait", 0); link_does("Wait", 5); assert(peak(60) == 0);
    link_does("SwimDash", 0); assert(peak(120) > 0.2f); usleep(550000); assert(peak(60) == 0);   /* over, and quiet again */
    link_does("SwimDash", 9); assert(peak(40) == 0);                       /* the same one, still going */
    link_does("SwimDash", 0.5f); assert(peak(120) > 0.2f);                 /* another dash */
    link_does("Move", 0); usleep(650000);
    link_does("SwimWaterfallUp", 0); assert(peak(60) > 0.3f);
    for (int i = 0; i < 4; i++) { usleep(600000); link_does("SwimWaterfallUp", 20 * (i + 1)); float on = peak(150); assert(on > 0.02f && on <= 0.051f); }   /* as long as he swims up */
    moves_look(BOW_PAUSED); usleep(20000); assert(peak(150) == 0); usleep(1500000); assert(peak(150) == 0);   /* a menu: silent */
    link_does("SwimWaterfallUp", 90); usleep(20000); assert(peak(150) > 0.02f);                               /* and on again */
    link_does("SwimWaterfallJump", 0); usleep(1500000); assert(peak(40) == 0);                                 /* the top */
    link_does("SwimWaterfallUp", 0); usleep(1600000); assert(peak(150) > 0.02f); rumbleOn = 0; link_does("SwimWaterfallUp", 50); usleep(1500000); assert(peak(40) == 0); rumbleOn = 1;   /* switched off meanwhile */
    link_does("Move", 0); link_does("SwimWaterfallUp", 0); usleep(1600000); moves_look(BOW_UNKNOWN); usleep(1500000); assert(peak(40) == 0);   /* a load */
    link_does("Wait", 0);

    /* the game's own value is neither lost nor lowered, and comes back when the pulse ends */
    link_does("Move", 0); runtime_rumble_set(0, 0.9f, 160, 0, 320); runtime_rumble_set(1, 0.05f, 160, 0, 320);
    link_does("ClimbJump", 0); usleep(80000);
    pthread_mutex_lock(&wantLock); assert(want[0][0] == 0.9f && want[0][1] == 160 && want[1][0] > 0.051f); pthread_mutex_unlock(&wantLock);
    usleep(80000); pthread_mutex_lock(&wantLock); assert(want[0][0] == 0.9f && want[1][0] == 0.05f); pthread_mutex_unlock(&wantLock);
    usleep(600000); link_does("Move", 0); link_does("ClimbJump", 0); usleep(700000);
    pthread_mutex_lock(&wantLock); assert(want[0][0] == 0); pthread_mutex_unlock(&wantLock);   /* a value the game stopped sending does not come back */

    link_does("Move", 0); moves_look(BOW_PAUSED); link_does("Move", 3); assert(peak(40) == 0);
    rumbleOn = 0; link_does("SwimDash", 0); assert(peak(40) == 0); rumbleOn = 1;                  /* the Rumble switch */
    link_does("Move", 0); input = 0; link_does("SwimDash", 0); assert(peak(40) == 0); input = 1;   /* the settings panel has the pad */
    link_does("Move", 0); runtime_moves_choose(0); assert(!strcmp(saved, "link-rumble.txt=off")); link_does("SwimDash", 0); assert(peak(40) == 0);
    link_does("Move", 0); runtime_moves_choose(1); link_does("SwimDash", 0); assert(peak(120) > 0.2f); usleep(600000);
    moves_look(BOW_UNKNOWN); link_does("SwimDash", 0); assert(peak(40) == 0);                    /* right after a load */
    link_does("Move", 0); link_does("SwimDash", 0); runtime_feedback_quiet(); assert(peak(40) == 0);   /* the controller went away */

#ifdef PROBE_SHIELD_STUB
    /* hit + shield within 80 ms queries runtime_foe_shield_hit; BOW_UNKNOWN clears hitAt before querying */
    link_does("Move", 0); usleep(200000);
    link_does("CutS1", 0.0f); usleep(50000); link_does("CutS1", 0.2f);   /* slow step -> hit sets hitAt */
    usleep(20000); probeShield = SHIELD_METAL; probeShieldCalls = 0;
    link_does("CutS1", 0.4f); assert(probeShieldCalls == 1);
    probeShield = SHIELD_NONE; usleep(300000);

    link_does("Move", 0); usleep(20000);
    link_does("CutS1", 0.0f); usleep(50000); link_does("CutS1", 0.2f);   /* slow step -> hit sets hitAt */
    usleep(20000); probeShield = SHIELD_METAL; probeShieldCalls = 0;
    moves_look(BOW_UNKNOWN); assert(probeShieldCalls == 0);              /* BOW_UNKNOWN clears hitAt before querying */
    usleep(10000); link_does("Move", 0); assert(probeShieldCalls == 0);  /* stays cleared even within 80 ms of the hit */
    probeShield = SHIELD_NONE; usleep(300000);
#endif

    tune(argv[1], "SwimDash 0:0.5@60 50:0.5 100:0\n"); link_does("Move", 0); link_does("SwimDash", 0); assert(peak(40) == 0.5f); usleep(150000);
    link_does("ClimbJump", 0); assert(peak(100) > 0.05f); usleep(700000);   /* not on the player's list: as built in */
    tune(argv[1], NULL); link_does("Move", 0); link_does("ClimbJump", 0); assert(peak(100) > 0.05f);
    puts("Link's moves: ok");
    return 0;
} }
