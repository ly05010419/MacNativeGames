/* Tears of the Kingdom's and Breath of the Wild's own part of the controller feedback (the shared runtime/gamepad_feedback.m,
   shared/README.md): the DualSense's adaptive triggers follow Link's bow, read from the game's memory, and the settings
   panel's bow trigger row (runtime_triggers_*). Included once, by gamepad_feedback.m, after its rumble and motion code. */
#ifndef TOTK_FEEDBACK_GAME_H
#define TOTK_FEEDBACK_GAME_H

/* Rumble and motion go to the controller attached last (a new pad takes them; the pad before keeps neither). */
#define FEEDBACK_KEEP_FIRST 0

/* The trigger resistance follows the bow, and Link's moves rumble on macOS and iOS (read from the game's memory). */
#if TARGET_OS_OSX || TARGET_OS_IPHONE
#if TARGET_OS_OSX
#import <AppKit/AppKit.h>   /* NSApp.active: R2 resists only while the app is in front */
#include <mach/mach.h>
#include <mach/mach_vm.h>
#else
#import <UIKit/UIKit.h>     /* UIApplication.sharedApplication.applicationState: active check on iOS */
#include <mach/mach.h>
#endif
#include "autoload.h"   /* runtime_save_opened */
#include "bow_state.h"
#include "trigger_ready.h"
#include "link_moves.h"
#include <sys/stat.h>
#include "game_version.h"   /* Tears of the Kingdom 1.4.3's scene slot and actor name offsets, for the bow state */
#if !FEEDBACK_PULSE
/* On iOS, shared/runtime/gamepad_feedback.m builds with FEEDBACK_PULSE=0. Mix Link-move pulses locally here on top of
   the game's rumble and feed both GCController Core Haptics (rumble_put / rumble_wake) and the iPhone Taptic Engine
   (runtime_phone_rumble_set, weak so standalone probes without phone_haptics.m link cleanly). */
#if TARGET_OS_IOS
__attribute__((weak)) void runtime_phone_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);
#endif
enum { PULSE_LET_GO, PULSE_HELD, PULSE_WAITS };
static RumblePulse iosPulse; static uint64_t iosPulseAt, iosPulseId;
static int iosPulseHold;
static float iosGameWant[2][4] = {{0, 160, 0, 320}, {0, 160, 0, 320}};
static uint64_t iosGameAt[2], iosLastSentAt[2];
__attribute__((unused)) static void ios_pulse_cancel(void) {
    pthread_mutex_lock(&wantLock);
    iosPulseAt = 0; iosPulseId++;
    iosGameAt[0] = iosGameAt[1] = 0;
    wantAt[0] = wantAt[1] = 0;
    pthread_mutex_unlock(&wantLock);
#if TARGET_OS_IOS
    if (runtime_phone_rumble_set) for (unsigned s = 0; s < 2; s++) runtime_phone_rumble_set(s, 0, 160, 0, 320);
#endif
}
__attribute__((unused)) static void runtime_rumble_hold(int how) {
    pthread_mutex_lock(&wantLock); iosPulseHold = how; pthread_mutex_unlock(&wantLock);
}
__attribute__((unused)) static void runtime_rumble_pulse(const RumblePulse *p) {
    if (!runtime_rumble_enabled() || !runtime_feedback_choice(0)) return;
    static dispatch_queue_t queue; static dispatch_once_t once;
    dispatch_once(&once, ^{ queue = dispatch_queue_create("rumble-pulse-ios", dispatch_queue_attr_make_with_qos_class(NULL, QOS_CLASS_USER_INTERACTIVE, 0)); });
    const RumblePulse mine = *p; __block uint64_t last = runtime_now_ns();
    if (!last) last = 1;
    pthread_mutex_lock(&wantLock);
    iosPulse = mine; iosPulseAt = last; iosPulseHold = PULSE_HELD;
    const uint64_t id = ++iosPulseId;
    for (unsigned s = 0; s < 2; s++) {
        if (!wantAt[s]) iosGameAt[s] = 0;
        else if (wantAt[s] != iosLastSentAt[s]) { memcpy(iosGameWant[s], want[s], sizeof iosGameWant[s]); iosGameAt[s] = wantAt[s]; }
    }
    if (!wantAt[0] && !wantAt[1]) {
        /* Non-zero silent sentinel so runtime_feedback_quiet() clearing wantAt[0..1] to 0 before the first tick is detected. */
        static const float zero[4] = {0, 160, 0, 320};
        for (unsigned s = 0; s < 2; s++) { rumble_put(s, zero, last); iosLastSentAt[s] = last; }
    }
    pthread_mutex_unlock(&wantLock);
    dispatch_async(queue, ^{
        for (int more = 1; more;) {
            float a = 0, out[2][4]; const uint64_t now = runtime_now_ns();
            const int disabled = !runtime_rumble_enabled() || !runtime_feedback_choice(0);
            pthread_mutex_lock(&wantLock);
            const int quieted = !wantAt[0] && !wantAt[1];
            if (iosPulseId != id || !iosPulseAt || quieted || disabled) {
                if (quieted || disabled) {
                    iosPulseAt = 0; iosPulseId++;
                    iosGameAt[0] = iosGameAt[1] = 0;
                    if (disabled) wantAt[0] = wantAt[1] = 0;
                }
                pthread_mutex_unlock(&wantLock);
#if TARGET_OS_IOS
                if ((quieted || disabled) && runtime_phone_rumble_set) for (unsigned s = 0; s < 2; s++) runtime_phone_rumble_set(s, 0, 160, 0, 320);
#endif
                return;
            }
            if (iosPulseHold == PULSE_WAITS) iosPulseAt += now - last;
            else if (iosPulseHold == PULSE_HELD && mine.until > mine.again && (now - iosPulseAt) / 1e6f >= mine.until)
                iosPulseAt += (uint64_t)((mine.until - mine.again) * 1e6f);
            last = now;
            more = (now - iosPulseAt) / 1e6f < rumble_pulse_length(&mine);
            if (!more) iosPulseAt = 0;
            for (unsigned s = 0; s < 2; s++) {
                if (!wantAt[s]) iosGameAt[s] = 0;
                else if (wantAt[s] != iosLastSentAt[s]) { memcpy(iosGameWant[s], want[s], sizeof iosGameWant[s]); iosGameAt[s] = wantAt[s]; }
                float v[4] = {0, 160, 0, 320};
                if (iosGameAt[s] && now - iosGameAt[s] < RUMBLE_STALE_MS * NSEC_PER_MSEC) memcpy(v, iosGameWant[s], sizeof v);
                if (more && iosPulseHold != PULSE_WAITS) rumble_pulse_mix(&mine, s, (now - iosPulseAt) / 1e6f, v);
                float b = rumble_put(s, v, now); iosLastSentAt[s] = now;
                if (b > a) a = b;
                memcpy(out[s], v, sizeof v);
            }
            pthread_mutex_unlock(&wantLock);
            rumble_wake(a);
#if TARGET_OS_IOS
            if (runtime_phone_rumble_set) for (unsigned s = 0; s < 2; s++) runtime_phone_rumble_set(s, out[s][0], out[s][1], out[s][2], out[s][3]);
#endif
            if (more) usleep(5000);
        }
    });
}
#endif
/* ---- DualSense adaptive triggers ----
   R2 (ZR: draw the bow) resists like a bowstring, more the further it is pressed. It is set before the pull, whenever Link
   is in play and R2 is up, so a quick pull meets it too; it lets go when the arrow flies or the draw ends, until R2 is up
   again, and when R2 is held without a draw (trigger_ready.h). L2 (ZL) has a faint click a third of the way down while Link is
   in play, for the feel only: where it fires is the dead zone's business (gamepad_core.h). The game sends a controller nothing for this, so
   a thread reads it from the game's memory every 10 ms (runtime/bow_state.h: Breath of the Wild 1.9.0 and Tears of the
   Kingdom 1.4.3; other versions leave the triggers alone) and R2 changes through GameController only when the state does.
   On by default: dualsense-triggers.txt next to controls.txt saying "off" turns it off (TOTK_DUALSENSE_TRIGGERS
   =on / off overrides the file; an agent's test session, TOTK_SLOT_OWNER claude / codex, leaves it off unless set).
   R2 resists only while bow_ready (bow_state.h) and trigger_ready say so, and lets go the moment one part does not: a menu
   pauses the world (Tears of the Kingdom: BOW_PAUSED; Breath of the Wild's timer drops to 0), the state cannot be read (a
   load, the title screen), the settings panel or the on-screen keyboard takes the controller (until its buttons are
   released), or the app leaves the front (it lets go then, as macOS would, and sends the state again when it is back).
   Both triggers go back to off when the controller goes away (another DualSense still connected takes the bow), when the
   settings turn them off, or when the game ends. TOTK_TRIGGER_LOG=1 logs every change of the triggers' mode and status,
   and why R2 holds or lets go (diagnostics). */
enum { BOW_POLL_MS = 10 };
static GCDualSenseGamepad *triggerPad;   /* main queue */
static int bowState = BOW_UNKNOWN;       /* main queue: the bow thread's last reading */
static BOOL gameInput = YES, appActive;  /* main queue: the game gets the controllers; the app is in front */
static TriggerReady r2Ready;             /* main queue: R2 before and after a draw */
static BOOL l2Clicks;                    /* main queue: what L2 was last set to */
static BOOL r2Resists;                   /* main queue: what R2 was last set to */
static int triggerChoice = -1;   /* main queue: the settings panel's pick, or the file's word once read; -1 not yet */
static int triggers_wanted(void) {
    const char *e = getenv("TOTK_DUALSENSE_TRIGGERS"), *owner = getenv("TOTK_SLOT_OWNER");
    if (e && *e) {
        if (!strcmp(e, "on") || !strcmp(e, "1")) return 1;
        if (!strcmp(e, "off") || !strcmp(e, "0")) return 0;
        runtime_fail("TOTK_DUALSENSE_TRIGGERS must be on or off");
    }
    if (owner && (!strcmp(owner, "claude") || !strcmp(owner, "codex"))) return 0;
    if (triggerChoice >= 0) return triggerChoice;
    char word[16] = {0}, *w = word;
    if (!runtime_setting_word("dualsense-triggers.txt", word, sizeof word)) return triggerChoice = 1;
    while (*w && strchr(" \t\n\v\f\r", *w)) w++;   /* the blanks around the word go, as for every one-word file */
    for (size_t n = strlen(w); n && strchr(" \t\n\v\f\r", w[n - 1]); n--) w[n - 1] = 0;
    if (!strcmp(w, "off")) return triggerChoice = 0;
    if (strcmp(w, "on")) fprintf(stderr, "[triggers] dualsense-triggers.txt: not on or off; on\n");
    return triggerChoice = 1;
}
#if defined(GAME_BOTW190) || defined(GAME_BOTW2) || defined(TOTK_GAME_V143) || defined(GAME_TOTK2)
#define BOW_STATE_SUPPORTED 1
#else
#define BOW_STATE_SUPPORTED 0
#endif
static int bow_state_supported(void) { return BOW_STATE_SUPPORTED; }
#if BOW_STATE_SUPPORTED
static int bow_read(uint64_t address, void *out, size_t size) {   /* fails instead of faulting on a bad address */
#if TARGET_OS_IPHONE
    vm_size_t got = 0;
    return vm_read_overwrite(mach_task_self(), (vm_address_t)address, (vm_size_t)size, (vm_address_t)(uintptr_t)out, &got) == KERN_SUCCESS && got == size;
#else
    mach_vm_size_t got = 0;
    return mach_vm_read_overwrite(mach_task_self(), address, size, (mach_vm_address_t)(uintptr_t)out, &got) == KERN_SUCCESS && got == size;
#endif
}
#endif
#if defined(TOTK_GAME_V143) || defined(GAME_TOTK2)
static BowTotkCache bowPlayer;   /* the bow thread only: the Player actor, also for his moves */
#endif
__attribute__((weak)) int runtime_modules_ready(void) { return 1; }
static int bow_modules_ready(void) { return runtime_modules_ready(); }
static int bow_state_now(void) {   /* the bow thread only */
    if (!bow_modules_ready()) return BOW_UNKNOWN;
#if defined(GAME_BOTW190)
    uint64_t main_base = (uintptr_t)runtime_module_base("main");
    return main_base ? bow_state_botw190(main_base, bow_read) : BOW_UNKNOWN;
#elif defined(GAME_BOTW2)
    uint64_t main_base = (uintptr_t)runtime_module_base("main");
    return main_base ? bow_state_botw2(main_base, bow_read) : BOW_UNKNOWN;
#elif defined(TOTK_GAME_V143)
    uint64_t main_base = (uintptr_t)runtime_module_base("main");
    if (!runtime_save_opened()) return BOW_UNKNOWN;   /* the title's start / continue menu has a Player too (player, 2026-12-14) */
    return main_base ? bow_state_totk143(main_base, GAME_ADDR(0x4663f08), GAME_ACTOR_NAME, bow_read, &bowPlayer) : BOW_UNKNOWN;
#elif defined(GAME_TOTK2)
    uint64_t main_base = (uintptr_t)runtime_module_base("main");
    if (!runtime_save_opened()) return BOW_UNKNOWN;   /* the title's start / continue menu has a Player too (as on 1.4.3) */
    return main_base ? bow_state_totk_at(main_base, TOTK2_SCENE_SLOT, TOTK2_SCENE, TOTK2_ACTOR_NAME, bow_read, &bowPlayer) : BOW_UNKNOWN;
#else
    return BOW_UNKNOWN;
#endif
}
/* main queue: R2 as bow_ready and trigger_ready say; sent when that changes, or always (force: a new pad, the app active again, whose
   effects macOS dropped) */
static void triggers_r2(BOOL force) {
    if (!triggerPad) return;
    BOOL resists = bow_ready(bowState, gameInput, appActive);
    if (!resists) r2Ready = (TriggerReady){0, 0, 0};
    else resists = trigger_ready(&r2Ready, bowState == BOW_DRAWN, triggerPad.rightTrigger.value, runtime_now_ns());
    if (resists == r2Resists && !force) return;
    if (resists) [triggerPad.rightTrigger setModeSlopeFeedbackWithStartPosition:0.05f endPosition:0.95f startStrength:0.2f endStrength:0.8f];
    else [triggerPad.rightTrigger setModeOff];
    ds_grips_triggers();
    if (resists != r2Resists && getenv("TOTK_TRIGGER_LOG"))
        fprintf(stderr, "[triggers] R2 %s\n", resists ? "bowstring" : !appActive ? "slack: the app is not in front" :
                !gameInput ? "slack: the settings panel or keyboard has the controller" : bowState == BOW_PAUSED ? "slack: the game is paused" :
                bowState == BOW_UNKNOWN ? "slack: no bow state" : "slack: the draw is over, or no draw");
    r2Resists = resists;
}
/* R2 moved (its own handler; the controller's whole-pad one is gamepad.m's) or the hold ran out. */
static void triggers_pull(void) {   /* main queue */
    static BOOL waiting;
    triggers_r2(NO);
    if (!r2Ready.since || r2Ready.spent || waiting) return;
    waiting = YES;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, TRIGGER_READY_NS + 10 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ waiting = NO; triggers_pull(); });
}
/* main queue: L2's click, a faint bump a third of the way down and no other resistance (the player's pick, 2026-12-13).
   Set ahead of the pull, as R2's; sent when that changes, or always (force). */
static void triggers_l2(BOOL force) {
    if (!triggerPad) return;
    BOOL clicks = bow_ready(bowState, gameInput, appActive);
    if (clicks == l2Clicks && !force) return;
    GCDualSenseAdaptiveTriggerPositionalResistiveStrengths bump = {{0, 0, 0, L2_CLICK_STRENGTH, 0, 0, 0, 0, 0, 0}};
    if (clicks) [triggerPad.leftTrigger setModeFeedbackWithResistiveStrengths:bump];
    else [triggerPad.leftTrigger setModeOff];
    ds_grips_triggers();
    if (clicks != l2Clicks && getenv("TOTK_TRIGGER_LOG")) fprintf(stderr, "[triggers] L2 %s\n", clicks ? "clicks" : "slack");
    l2Clicks = clicks;
}
static void triggers_send(void) {   /* main queue: both triggers, at attach and when the app is active again */
    if (!triggerPad) return;
    triggers_l2(YES);
    triggers_r2(YES);
}
static void triggers_off(void) {
    if (!triggerPad) return;
    [triggerPad.leftTrigger setModeOff]; [triggerPad.rightTrigger setModeOff];
    triggerPad.rightTrigger.valueChangedHandler = nil; triggerPad = nil; l2Clicks = r2Resists = NO; r2Ready = (TriggerReady){0, 0, 0};
}
/* The game ends: both triggers off, and a moment for the report to reach the controller. At exit, and when the window
   closes (frontend.m): its _exit skips atexit, and a save can keep the game running a while after it. */
void runtime_triggers_release(void) { if (triggerPad) { triggers_off(); usleep(50000); } }
/* ---- a rumble for some of Link's moves (runtime/link_moves.h; version 1.4.3 and NS2 Edition) ----
   Looked at by the bow thread, every 10 ms. Off by default (#2557: the moves are the port's, not the game's, so the player
   asks for them): link-rumble.txt next to controls.txt saying "on", or the settings panel's switch, turns it on
   (TOTK_LINK_RUMBLE=on / off decides first; an agent's test session leaves it off unless set). link-rumble-moves.txt there
   changes the moves it names in the built-in list (LINK_MOVES_DEFAULT) and is read again when it changes, also while the game runs. */
static _Atomic int movesChoice = -1;   /* the settings panel's pick, or the file's word once read; -1 not yet */
static void bow_watch_start(void);
static int moves_wanted(void) {
    const char *e = getenv("TOTK_LINK_RUMBLE"), *owner = getenv("TOTK_SLOT_OWNER");
    if (e && *e) return !strcmp(e, "on") || !strcmp(e, "1");
    if (owner && (!strcmp(owner, "claude") || !strcmp(owner, "codex"))) return 0;
    if (atomic_load(&movesChoice) < 0) {
        char word[16] = {0};
        atomic_store(&movesChoice, runtime_setting_word("link-rumble.txt", word, sizeof word) && feedback_word_on(word) == 1);
    }
    return atomic_load(&movesChoice);
}
int runtime_moves_available(void) {
#if defined(TOTK_GAME_V143) || defined(GAME_TOTK2)
    return 1;
#else
    return 0;
#endif
}
int runtime_moves_locked(void) { const char *e = getenv("TOTK_LINK_RUMBLE"); return e && *e; }
int runtime_moves_choice(void) { return moves_wanted(); }
void runtime_moves_choose(int on) {
    if (runtime_moves_locked()) return;
    atomic_store(&movesChoice, !!on);
    runtime_setting_save("link-rumble.txt", on ? "on" : "off", "Link rumble setting");
#if !FEEDBACK_PULSE
    if (!on) ios_pulse_cancel();
#endif
#if TARGET_OS_IPHONE
    if (on && runtime_moves_available() && runtime_rumble_enabled() && bow_modules_ready()) bow_watch_start();
#endif
}
#if defined(TOTK_GAME_V143) || defined(GAME_TOTK2)
static const LinkMoves *moves_list(uint64_t now) {   /* the bow thread only */
    static LinkMoves moves; static uint64_t looked; static struct timespec seen; static int own = -1;
    if (looked && now - looked < 1000000000ull) return &moves;
    looked = now;
    char path[4096]; struct stat st;
    const char *controls = getenv("TOTK_CONTROLS"), *slash = controls ? strrchr(controls, '/') : NULL;
    int there = slash && snprintf(path, sizeof path, "%.*s/link-rumble-moves.txt", (int)(slash - controls), controls) < (int)sizeof path && !stat(path, &st);
    if (there == own && (!there || !memcmp(&seen, &st.st_mtimespec, sizeof seen))) return &moves;
    own = there; int bad = link_moves_parse(LINK_MOVES_DEFAULT, &moves);
    if (there) {
        static char text[16384]; static LinkMoves theirs;
        seen = st.st_mtimespec; FILE *f = fopen(path, "r");
        if (f) { text[fread(text, 1, sizeof text - 1, f)] = 0; fclose(f); bad += link_moves_parse(text, &theirs); link_moves_over(&moves, &theirs); }
    }
    fprintf(stderr, "[moves] %d of Link's moves rumble (%s)%s\n", moves.count, there ? "with link-rumble-moves.txt" : "built in", bad ? "; some lines did not read" : "");
    return &moves;
}
/* foes.h (Mac): looks for the enemies around, and says when one took a hit on his shield */
__attribute__((weak)) void runtime_foes_look(void) {}
__attribute__((weak)) int runtime_foe_shield_hit(void) { return 0; }
static const RumblePulse *moves_pulse(const char *name) {   /* with the weapon in his hand */
    return link_move_pulse_with(moves_list(runtime_now_ns()), name, link_weapon_read((uintptr_t)runtime_module_base("main"), bowPlayer.actor, bow_read));
}
static void moves_look(int bow) {   /* the bow thread only, after bow_state_now */
    static LinkNow now; char name[MOVE_NAME]; float frame = 0;
    static int hold = PULSE_LET_GO; static LinkHit hits; static LinkRush rush; static uint64_t hitAt, lastHit; static int looked;   /* hitAt: the last hit, until it is known whether a shield took it */
    const int wanted = moves_wanted() && runtime_feedback_choice(0);
    const int how = !now.known || !wanted ? PULSE_LET_GO : bow == BOW_PAUSED || !runtime_gamepad_game_input() ? PULSE_WAITS : PULSE_HELD;
    if (bow == BOW_PAUSED) {   /* a menu holds him: the same move goes on after it */
        if (hold != PULSE_LET_GO && how != hold) runtime_rumble_hold(hold = how);
        return;
    }
    if (bow == BOW_UNKNOWN || (hitAt && runtime_now_ns() - hitAt > 80000000ull)) hitAt = 0;
    const int shield = hitAt && how == PULSE_HELD ? runtime_foe_shield_hit() : SHIELD_NONE;
    if (shield) {   /* 10 to 20 ms into the hit: the shield's takes its place */
        const RumblePulse *p = moves_pulse(shield == SHIELD_METAL ? "Hit_ShieldMetal" : "Hit_Shield"); hitAt = 0;
        if (getenv("TOTK_MOVES_LOG")) fprintf(stderr, "[moves] on a shield of %s\n", shield == SHIELD_METAL ? "metal" : "wood");
        if (p) { runtime_rumble_pulse(p); hold = PULSE_HELD; }
    }
    int known = bow != BOW_UNKNOWN && bowPlayer.actor && link_move_read((uintptr_t)runtime_module_base("main"), bowPlayer.actor, bow_read, name, &frame);
    if (!known) looked = 0;
    else if (!looked && wanted) { looked = 1; runtime_foes_look(); }   /* the first search after a load takes a second: not at the first blow */
    const int rushed = link_rush_hit(&rush, known, name, frame, known && !strncmp(name, "Cut", 3) ? link_weapon_read((uintptr_t)runtime_module_base("main"), bowPlayer.actor, bow_read) : 0);
    if (!link_move_began(&now, known, name, frame)) {
        const int still = known ? how : PULSE_LET_GO;
        if (hold != PULSE_LET_GO && still != hold) runtime_rumble_hold(hold = still);
        if ((link_move_hit(&hits, known, name, frame, runtime_now_ns() / 1e6) || rushed) && how == PULSE_HELD && runtime_now_ns() - lastHit > 120000000ull) {   /* not twice for one slow stretch with a quicker picture in it */
            const RumblePulse *p = moves_pulse("Hit");
            if (getenv("TOTK_MOVES_LOG")) fprintf(stderr, "[moves] %s hits at frame %.1f\n", name, frame);
            if (p) { runtime_rumble_pulse(p); hold = PULSE_HELD; }
            hitAt = lastHit = runtime_now_ns();
        }
        return;
    }
    link_move_hit(&hits, known, name, frame, runtime_now_ns() / 1e6);   /* a new swing */
    if (wanted && (!strncmp(name, "Cut", 3) || !strncmp(name, "Charge", 6))) runtime_foes_look();
    if (hold != PULSE_LET_GO) runtime_rumble_hold(hold = PULSE_LET_GO);   /* the move it was for is over; its end still plays */
    const RumblePulse *p = wanted && runtime_gamepad_game_input() ? moves_pulse(rushed ? "Hit" : name) : NULL;   /* a spear in a flurry rush connects as the thrust begins */
    if (p && rushed) lastHit = runtime_now_ns();
    if (getenv("TOTK_MOVES_LOG")) fprintf(stderr, "[moves] %s%s\n", name, !p ? "" : rushed ? ": hits at once" : ": rumble");
    if (p) { runtime_rumble_pulse(p); hold = PULSE_HELD; }
}
#endif
/* The bow thread: every 10 ms the bow's state and whether the game gets the controllers; the main queue hears of a change.
   A line the first time the state can be read (the world is up), and every 30 s one with the draws that ended, if any;
   TOTK_TRIGGER_LOG=1 also logs each change of the state.
   TOTK_BOW_PROBE=1 (diagnostics, off by default): the thread runs from the start with no DualSense, logs each change of the
   state and, once a second, the raw chain bow_state_totk143 reads (Tears of the Kingdom), to place a version's offsets. */
#if defined(TOTK_GAME_V143) || defined(GAME_TOTK2)
static void bow_probe_chain(void) {
    if (!bow_modules_ready()) return;
    uint64_t main_base = (uintptr_t)runtime_module_base("main"), module = 0, scene = 0, comps = 0, resident = 0, links = 0;
    int32_t sc = 0, count = 0;
#if defined(GAME_TOTK2)
    const uint64_t slot = TOTK2_SCENE_SLOT, scene_at = TOTK2_SCENE, name_at = TOTK2_ACTOR_NAME;
#else
    const uint64_t slot = GAME_ADDR(0x4663f08), scene_at = TOTK_SCENE, name_at = GAME_ACTOR_NAME;
#endif
    if (!main_base || !bow_read_u64(bow_read, main_base + slot, &module) || !bow_read_u64(bow_read, module + scene_at, &scene) ||
        !bow_read(scene + TOTK_SCENE_COUNT, &sc, 4) || !bow_read_u64(bow_read, scene + TOTK_SCENE_COMPONENTS, &comps) ||
        sc <= TOTK_RESIDENT || !bow_read_u64(bow_read, comps + TOTK_RESIDENT * 8, &resident) ||
        !bow_read(resident + TOTK_LINK_COUNT, &count, 4) || !bow_read_u64(bow_read, resident + TOTK_LINKS, &links)) {
        fprintf(stderr, "[bow-probe] chain: module %#llx scene %#llx count %d components %#llx resident %#llx links %d\n",
                (unsigned long long)module, (unsigned long long)scene, sc, (unsigned long long)comps, (unsigned long long)resident, count);
        return;
    }
    for (int32_t i = 0; i < count && i < 64; i++) {
        uint64_t actor = bow_totk_link_actor(links, i, bow_read), name = 0, block = 0, state = 0; char text[16] = {0};
        uint32_t flags = 0; uint8_t byte = 0;
        if (!actor || !bow_read_u64(bow_read, actor + name_at, &name) || !bow_read(name, text, sizeof text - 1)) continue;
        if (memcmp(text, "Player", 7)) continue;
        bow_read(actor + TOTK143_ACTOR_FLAGS, &flags, 4);
        bow_read_u64(bow_read, actor + TOTK143_PLAYER_BLOCK, &block);
        if (block) bow_read_u64(bow_read, block + TOTK143_BLOCK_STATE, &state);
        if (state) bow_read(state + TOTK143_STATE_BYTE, &byte, 1);
        fprintf(stderr, "[bow-probe] Player at link %d/%d: actor %#llx flags %#x block %#llx state %#llx byte %#x\n", i, count,
                (unsigned long long)actor, flags, (unsigned long long)block, (unsigned long long)state, byte);
        return;
    }
    fprintf(stderr, "[bow-probe] %d links, no actor named Player at +%#llx\n", count, (unsigned long long)name_at);
    static int named;   /* once: where link 0's actor keeps pointers to text, to place the name */
    uint64_t actor = bow_totk_link_actor(links, 0, bow_read);
    if (actor && !named++) {
        for (uint64_t at = 0x180; at < 0x300; at += 8) {
            uint64_t p = 0; char text[24] = {0};
            if (!bow_read_u64(bow_read, actor + at, &p) || !bow_read(p, text, sizeof text - 1)) continue;
            int ok = text[0] >= 'A' && text[0] <= 'z';
            for (int k = 0; ok && text[k]; k++) ok = text[k] >= 0x20 && text[k] < 0x7f;
            if (ok) fprintf(stderr, "[bow-probe] link 0 actor +%#llx -> \"%s\"\n", (unsigned long long)at, text);
        }
    }
}
#else
static void bow_probe_chain(void) {
    if (!bow_modules_ready()) return;}
#endif
static void *bow_watch(void *arg) {
    (void)arg;
    pthread_setname_np("bow-state");
    static const char *names[] = {"unknown", "not drawn", "drawn", "paused"};
    const BOOL probe = getenv("TOTK_BOW_PROBE") != NULL;
    BOOL found = NO, log = getenv("TOTK_TRIGGER_LOG") != NULL || probe;
    uint64_t probeAt = 0;
    int last = BOW_UNKNOWN, lastInput = 1;
    unsigned draws = 0; uint64_t since = 0, longest = 0, logAt = runtime_now_ns();
    for (;;) {
        int state = bow_state_now(), input = runtime_gamepad_game_input();
        uint64_t t = runtime_now_ns();
#if defined(TOTK_GAME_V143) || defined(GAME_TOTK2)
        moves_look(state);
#endif
        if (state != BOW_UNKNOWN && !found) { found = YES; fprintf(stderr, "[triggers] bow state found: R2 follows the bow\n"); }
        if (state != last || input != lastInput) {
            if ((state == BOW_DRAWN) != (last == BOW_DRAWN)) {
                if (state == BOW_DRAWN) since = t;
                else { draws++; if (t - since > longest) longest = t - since; }
            }
            if (log && state != last) fprintf(stderr, "[triggers] bow %s\n", names[state + 1]);
            if (log && input != lastInput) fprintf(stderr, "[triggers] the game %s the controllers\n", input ? "has" : "does not have");
            last = state; lastInput = input;
            dispatch_async(dispatch_get_main_queue(), ^{ bowState = state; gameInput = input; triggers_l2(NO); triggers_r2(NO); });
        }
        if (probe && t - probeAt >= 1000000000ull) { probeAt = t; bow_probe_chain(); }
        if (t - logAt >= 30000000000ull) {
            if (draws) fprintf(stderr, "[triggers] last 30 s: bow drawn %u times, longest %.1f s\n", draws, longest / 1e9);
            draws = 0; longest = 0; logAt = t;
        }
        usleep(BOW_POLL_MS * 1000);
    }
    return NULL;
}
/* TOTK_TRIGGER_LOG=1: a line whenever a trigger's mode or status changes or its arm moves a tenth of its travel (status:
   0/1 feedback no load / load applied, 7-9 slope feedback ready / applying load / finished, -1 unknown). */
static void triggers_watch(void) {   /* main queue, every 250 ms */
    static long last[2][3] = {{-9, -9, -9}, {-9, -9, -9}};
    GCDualSenseGamepad *pad = triggerPad;
    if (!pad) return;
    GCDualSenseAdaptiveTrigger *t[2] = {pad.leftTrigger, pad.rightTrigger};
    for (int i = 0; i < 2; i++) {
        long now[3] = {(long)t[i].mode, (long)t[i].status, lroundf(t[i].armPosition * 10)};
        if (!memcmp(now, last[i], sizeof now)) continue;
        memcpy(last[i], now, sizeof now);
        fprintf(stderr, "[triggers] %s mode %ld status %ld arm %.2f pressed %.2f\n", i ? "R2" : "L2", now[0], now[1], t[i].armPosition, t[i].value);
    }
}
static void bow_watch_start(void) {   /* main queue; once, for the bow trigger or Link's moves, whichever comes first */
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        pthread_t thread; pthread_attr_t attr;
        pthread_attr_init(&attr); pthread_attr_set_qos_class_np(&attr, QOS_CLASS_USER_INTERACTIVE, 0);   /* felt in the hand: at UTILITY it fell behind while the game was busy, and missed hits (a spear connects in its first picture) */
        int r = pthread_create(&thread, &attr, bow_watch, NULL);
        pthread_attr_destroy(&attr);
        if (r) fprintf(stderr, "[triggers] the bow thread could not start (%d): R2 stays slack, Link's moves have no rumble\n", r);
        else pthread_detach(thread);
    });
}
void runtime_feedback_modules_ready(void) {
#if TARGET_OS_IPHONE
    dispatch_async(dispatch_get_main_queue(), ^{
        if (!bow_modules_ready()) return;
        if (getenv("TOTK_BOW_PROBE") && bow_state_supported()) {
            fprintf(stderr, "[bow-probe] on: the bow thread runs without a DualSense\n");
            bow_watch_start();
        } else if (triggerPad && bow_state_supported()) {
            bow_watch_start();
        } else if (runtime_moves_available() && runtime_rumble_enabled() &&
                   (GCController.controllers.count > 0 ||
                    (moves_wanted() && UIApplication.sharedApplication.applicationState == UIApplicationStateActive))) {
            bow_watch_start();
        }
    });
#endif
}
__attribute__((constructor)) static void bow_probe_start(void) {
#if TARGET_OS_IPHONE
    /* On iPhone with touch controls (no GCController attached), defer starting the bow/moves watcher until guest
       modules are loaded and the app is active (runtime_feedback_modules_ready + UIApplicationDidBecomeActiveNotification). */
    if (runtime_moves_available() || (getenv("TOTK_BOW_PROBE") && bow_state_supported())) {
        [NSNotificationCenter.defaultCenter addObserverForName:UIApplicationDidBecomeActiveNotification object:nil queue:NSOperationQueue.mainQueue
                                                    usingBlock:^(NSNotification *n) {
            (void)n;
            if (!bow_modules_ready()) return;
            if (getenv("TOTK_BOW_PROBE") && bow_state_supported()) {
                fprintf(stderr, "[bow-probe] on: the bow thread runs without a DualSense\n");
                bow_watch_start();
            } else if (runtime_moves_available() && runtime_rumble_enabled() && moves_wanted()) {
                bow_watch_start();
            }
        }];
#if !FEEDBACK_PULSE
        [NSNotificationCenter.defaultCenter addObserverForName:UIApplicationWillResignActiveNotification object:nil queue:NSOperationQueue.mainQueue
                                                    usingBlock:^(NSNotification *n) { (void)n; ios_pulse_cancel(); }];
#endif
    }
#else
    if (getenv("TOTK_BOW_PROBE") && bow_state_supported()) { fprintf(stderr, "[bow-probe] on: the bow thread runs without a DualSense\n"); bow_watch_start(); }
#endif
}
static void triggers_apply(GCController *c, const char *name) {   /* main queue */
    if (![c.extendedGamepad isKindOfClass:GCDualSenseGamepad.class] || !triggers_wanted()) return;
    if (!bow_state_supported()) { fprintf(stderr, "[triggers] %s: no bow state for this game version; triggers left alone\n", name); return; }
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        atexit(runtime_triggers_release);
#if TARGET_OS_OSX
        appActive = NSApp.active;   /* from here the two notifications keep it */
        [NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidBecomeActiveNotification object:nil queue:NSOperationQueue.mainQueue
                                                    usingBlock:^(NSNotification *n) { (void)n; appActive = YES; triggers_send(); }];
        [NSNotificationCenter.defaultCenter addObserverForName:NSApplicationWillResignActiveNotification object:nil queue:NSOperationQueue.mainQueue
                                                    usingBlock:^(NSNotification *n) { (void)n; appActive = NO; triggers_l2(YES); triggers_r2(YES); }];
#else
        appActive = UIApplication.sharedApplication.applicationState == UIApplicationStateActive;
        [NSNotificationCenter.defaultCenter addObserverForName:UIApplicationDidBecomeActiveNotification object:nil queue:NSOperationQueue.mainQueue
                                                    usingBlock:^(NSNotification *n) { (void)n; appActive = YES; triggers_send(); }];
        [NSNotificationCenter.defaultCenter addObserverForName:UIApplicationWillResignActiveNotification object:nil queue:NSOperationQueue.mainQueue
                                                    usingBlock:^(NSNotification *n) { (void)n; appActive = NO; triggers_l2(YES); triggers_r2(YES);
#if !FEEDBACK_PULSE
                                                        ios_pulse_cancel();
#endif
                                                    }];
#endif
        if (getenv("TOTK_TRIGGER_LOG")) {
            static dispatch_source_t watch;
            watch = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
            dispatch_source_set_timer(watch, dispatch_time(DISPATCH_TIME_NOW, 0), 250 * NSEC_PER_MSEC, 50 * NSEC_PER_MSEC);
            dispatch_source_set_event_handler(watch, ^{ triggers_watch(); });
            dispatch_resume(watch);
        }
#if TARGET_OS_IPHONE
        if (bow_modules_ready()) bow_watch_start();
#else
        bow_watch_start();
#endif
    });
    if (triggerPad && triggerPad != c.extendedGamepad) { [triggerPad.leftTrigger setModeOff]; [triggerPad.rightTrigger setModeOff]; triggerPad.rightTrigger.valueChangedHandler = nil; }   /* a newer pad takes the bow; the old one goes slack */
    triggerPad = (GCDualSenseGamepad *)c.extendedGamepad;
    triggerPad.rightTrigger.valueChangedHandler = ^(GCControllerButtonInput *b, float v, BOOL p) { (void)b; (void)v; (void)p; triggers_pull(); };
    triggers_send();
    fprintf(stderr, "[triggers] %s: R2 is a bowstring for the bow, ready before the pull (slope 0.2 -> 0.8 over 5-95 %%), L2 clicks\n", name);
}
/* The DualSense to take the bow when none has it (the settings turned it on, or the one that had it went away): the pad in
   use, else any connected one; never `gone`, which is disconnecting. */
static void triggers_pick(GCController *gone) {   /* main queue */
    if (triggerPad) return;
    GCController *current = GCController.current, *pick = current != gone && [current.extendedGamepad isKindOfClass:GCDualSenseGamepad.class] ? current : nil;
    for (GCController *c in GCController.controllers) if (!pick && c != gone && [c.extendedGamepad isKindOfClass:GCDualSenseGamepad.class]) pick = c;
    if (pick) triggers_apply(pick, (pick.vendorName ?: @"controller").UTF8String);
}

/* The settings panel (key 1, runtime/settings_panel.h; main queue). TOTK_DUALSENSE_TRIGGERS or an agent's test session decide
   first: the row then shows that value, greyed out. A pick is saved in dualsense-triggers.txt and acts at once: on puts the
   connected DualSense's R2 on the bow (as at its attach), off lets both triggers go. */
int runtime_triggers_available(void) { return bow_state_supported(); }
int runtime_triggers_locked(void) {
    const char *e = getenv("TOTK_DUALSENSE_TRIGGERS"), *owner = getenv("TOTK_SLOT_OWNER");
    return (e && *e) || (owner && (!strcmp(owner, "claude") || !strcmp(owner, "codex")));
}
int runtime_triggers_choice(void) {
    const char *e = getenv("TOTK_DUALSENSE_TRIGGERS");
    if (e && *e) return !strcmp(e, "on") || !strcmp(e, "1");   /* shown only: a bad value stops the game at a DualSense's attach, as before */
    return triggers_wanted();
}
void runtime_triggers_choose(int on) {
    if (runtime_triggers_locked() || !bow_state_supported()) return;
    triggerChoice = !!on;
    runtime_setting_save("dualsense-triggers.txt", on ? "on" : "off", "DualSense trigger setting");
    if (!on) {   /* every DualSense's triggers go slack, also one that an earlier pad took the bow from */
        for (GCController *c in GCController.controllers)
            if ([c.extendedGamepad isKindOfClass:GCDualSenseGamepad.class]) { GCDualSenseGamepad *p = (GCDualSenseGamepad *)c.extendedGamepad; [p.leftTrigger setModeOff]; [p.rightTrigger setModeOff]; p.rightTrigger.valueChangedHandler = nil; }
        triggerPad = nil; l2Clicks = r2Resists = NO; r2Ready = (TriggerReady){0, 0, 0}; fprintf(stderr, "[triggers] off (settings): both triggers slack\n"); return;
    }
    triggers_pick(nil);
}
#else
int runtime_moves_available(void) { return 0; }
int runtime_moves_locked(void) { return 1; }
int runtime_moves_choice(void) { return 0; }
void runtime_moves_choose(int on) { (void)on; }
int runtime_triggers_available(void) { return 0; }
int runtime_triggers_locked(void) { return 1; }
int runtime_triggers_choice(void) { return 0; }
void runtime_triggers_choose(int on) { (void)on; }
void runtime_triggers_release(void) {}
void runtime_feedback_modules_ready(void) {}
#endif

/* gamepad_feedback.m: a controller connected (its name for the log) or went away. */
static void feedback_game_attach(GCController *c, const char *name) {   /* main queue */
#if TARGET_OS_OSX || TARGET_OS_IPHONE
    triggers_apply(c, name);
#if TARGET_OS_IPHONE
    if (runtime_moves_available() && runtime_rumble_enabled() && bow_modules_ready()) bow_watch_start();   /* defer until guest modules are loaded */
#else
    if (runtime_moves_available() && runtime_rumble_enabled()) bow_watch_start();   /* any controller, also with the bow trigger off */
#endif
#else
    (void)c; (void)name;
#endif
}
static void feedback_game_detach(GCController *c) {   /* main queue */
#if TARGET_OS_OSX || TARGET_OS_IPHONE
    if (triggerPad && c.extendedGamepad == triggerPad) { triggers_off(); triggers_pick(c); }   /* another DualSense takes the bow */
#else
    (void)c;
#endif
}
#endif
