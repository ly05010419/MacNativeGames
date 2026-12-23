/* Ocarina of Time's own part of the controller feedback (the shared runtime/gamepad_feedback.m, shared/README.md): the
   DualSense's adaptive triggers follow Link's aim and the objects he lifts, read from the game's memory,
   and the settings panel's bow trigger row (runtime_triggers_*). games/totk's feedback_game.h does the same for its bow;
   this copy follows it. Included once, by gamepad_feedback.m, after its rumble and motion code. */
#ifndef OOT_FEEDBACK_GAME_H
#define OOT_FEEDBACK_GAME_H

/* Rumble and motion go to the controller attached last, as in games/totk. */
#define FEEDBACK_KEEP_FIRST 0

/* The trigger resistance follows the aim, which is read from the game's memory: macOS only (iOS: stubs, never on). */
#if TARGET_OS_OSX
#import <AppKit/AppKit.h>   /* NSApp.active: R2 resists only while the app is in front */
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include "oot_bow_state.h"
int runtime_oot_scene(uint64_t *scene, uint64_t *holder);   /* runtime/oot_model_swap.h: the scene its hook saw last */
/* ---- DualSense adaptive triggers ----
   R2 (ZR: aim and shoot) resists for the ranged item Link has ready. It is set before the pull, so a quick one meets it too,
   and lets go when the shot flies or the aim ends, until R2 is up again, and when R2 is held without an aim (trigger_ready.h):
     the Fairy Bow        a bowstring, more the further R2 is pressed (slope 0.2 -> 0.8 over 5-95 %, games/totk's)
     the Fairy Slingshot  a lighter band, the same rise (slope 0.1 -> 0.5)
     the Hookshot or      an even, light hold from 10 % (feedback 0.25): the chain is held back, nothing is drawn
     Longshot
   A lifted object takes priority over the ranged slot. R2 resists from the start of the pull until the object leaves
   Link's hands. Otherwise, without a ranged item R2 is slack. L2 (ZL) has a faint click a third of the way down, for the feel
   only: where it fires is the dead zone's business (gamepad_core.h). The game sends a controller nothing for this, so a
   thread reads it from the game's memory every 10 ms (runtime/oot_bow_state.h: update 131072 only) and R2 changes through
   GameController only when it does. The reads start from the scene the model swap's hook records (runtime/oot_model_swap.h); OOT_MODEL_SWAP=0 leaves
   that hook out, and then R2 stays slack. On by default: dualsense-triggers.txt next to controls.txt saying "off" turns it
   off (TOTK_DUALSENSE_TRIGGERS=on / off overrides the file; an agent's test session, TOTK_SLOT_OWNER claude / codex, leaves
   it off unless set), as in games/totk.
   R2 lets go the moment one part does not agree (oot_r2_effect): the aim ends, the state cannot be read (a load, the title
   screen), the settings panel or the on-screen keyboard takes the controller (until its buttons are released), or the app
   leaves the front (it lets go then, as macOS would, and sends the state again when it is back). Both triggers go back to
   off when the controller goes away (another DualSense still connected takes over), when the settings turn them off, or
   when the game ends. TOTK_TRIGGER_LOG=1 logs every change of the triggers' mode and status, the aim's state and the
   reason R2 holds or lets go (diagnostics). */
enum { AIM_POLL_MS = 10 };
static GCDualSenseGamepad *triggerPad;   /* main queue */
static int aimState = OOT_AIM_UNKNOWN;   /* main queue: the aim thread's last reading */
static BOOL gameInput = YES, appActive;  /* main queue: the game gets the controllers; the app is in front */
static int aimItem;                      /* main queue: the item in his ranged slot, aimed or not (OOT_AIM_NONE: none) */
static TriggerReady r2Ready;             /* main queue: R2 before and after an aim */
static BOOL l2Clicks;                    /* main queue: what L2 was last set to */
static int r2Effect;                     /* main queue: what R2 was last set to (OOT_AIM_NONE: slack) */
static int triggerChoice = -1;   /* main queue: the settings panel's pick, or the file's word once read; -1 not yet */
static const char *const aimNames[] = {"unknown", "no aim", "the bow drawn", "the slingshot drawn", "the hookshot aimed", "carrying an object"};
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
static int aim_read(uint64_t address, void *out, size_t size) {   /* fails instead of faulting on a bad address */
    mach_vm_size_t got = 0;
    return mach_vm_read_overwrite(mach_task_self(), address, size, (mach_vm_address_t)(uintptr_t)out, &got) == KERN_SUCCESS && got == size;
}
static int aim_state_now(int *item) {   /* the aim thread only */
    *item = OOT_AIM_NONE;
    uint64_t scene = 0, holder = 0, main_base = (uintptr_t)runtime_module_base("main");
    if (!main_base || !runtime_oot_scene(&scene, &holder)) return OOT_AIM_UNKNOWN;
    return oot_bow_read131(main_base, scene, holder, aim_read, item);
}
/* main queue: R2 as oot_r2_effect says; sent when that changes, or always (force: a new pad, the app active again, whose
   effects macOS dropped) */
static void triggers_r2(BOOL force) {
    if (!triggerPad) return;
    int effect = oot_r2_effect(&r2Ready, aimState, aimItem, gameInput, appActive, triggerPad.rightTrigger.value, runtime_now_ns());
    if (effect == r2Effect && !force) return;
    GCDualSenseAdaptiveTrigger *r2 = triggerPad.rightTrigger;
    if (effect == OOT_AIM_BOW) [r2 setModeSlopeFeedbackWithStartPosition:0.05f endPosition:0.95f startStrength:0.2f endStrength:0.8f];
    else if (effect == OOT_AIM_SLINGSHOT) [r2 setModeSlopeFeedbackWithStartPosition:0.05f endPosition:0.95f startStrength:0.1f endStrength:0.5f];
    else if (effect == OOT_AIM_HOOKSHOT) [r2 setModeFeedbackWithStartPosition:0.1f resistiveStrength:0.25f];
    else if (effect == OOT_AIM_THROW) [r2 setModeFeedbackWithStartPosition:0.0f resistiveStrength:0.25f];
    else [r2 setModeOff];
    ds_grips_triggers();
    if (effect != r2Effect && getenv("TOTK_TRIGGER_LOG"))
        fprintf(stderr, "[triggers] R2 %s\n", effect == OOT_AIM_BOW ? "bowstring" : effect == OOT_AIM_SLINGSHOT ? "slingshot band" :
                effect == OOT_AIM_HOOKSHOT ? "hookshot hold" : effect == OOT_AIM_THROW ? "throw hold" : !appActive ? "slack: the app is not in front" :
                !gameInput ? "slack: the settings panel or keyboard has the controller" : aimState == OOT_AIM_UNKNOWN ? "slack: no aim state" : aimItem ? "slack: the aim is over, or no aim" : "slack: no ranged item");
    r2Effect = effect;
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
    BOOL clicks = aimState != OOT_AIM_UNKNOWN && gameInput && appActive;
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
    triggerPad.rightTrigger.valueChangedHandler = nil; triggerPad = nil; l2Clicks = NO; r2Effect = OOT_AIM_NONE; r2Ready = (TriggerReady){0, 0, 0};
}
/* The game ends: both triggers off, and a moment for the report to reach the controller. At exit, and when the window
   closes (frontend.m): its _exit skips atexit, and a save can keep the game running a while after it. */
void runtime_triggers_release(void) { if (triggerPad) { triggers_off(); usleep(50000); } }
/* The aim thread: every 10 ms the aim or lift and whether the game gets the controllers; the main queue hears of a change.
   A line the first time the state can be read (the world is up), and every 30 s one with the aims and lifts that ended, if any;
   TOTK_TRIGGER_LOG=1 also logs each change of the state. */
static void *aim_watch(void *arg) {
    (void)arg;
    pthread_setname_np("aim-state");
    BOOL found = NO, log = getenv("TOTK_TRIGGER_LOG") != NULL;
    int last = OOT_AIM_UNKNOWN, lastItem = OOT_AIM_NONE, lastInput = 1;
    unsigned aims = 0; uint64_t since = 0, longest = 0, logAt = runtime_now_ns();
    for (;;) {
        int item, state = aim_state_now(&item), input = runtime_gamepad_game_input();
        uint64_t t = runtime_now_ns();
        if (state != OOT_AIM_UNKNOWN && !found) { found = YES; fprintf(stderr, "[triggers] Link found: R2 follows ranged weapons and lifted objects\n"); }
        if (state != last || item != lastItem || input != lastInput) {
            if ((state > OOT_AIM_NONE) != (last > OOT_AIM_NONE)) {
                if (state > OOT_AIM_NONE) since = t;
                else { aims++; if (t - since > longest) longest = t - since; }
            }
            if (log && state != last) fprintf(stderr, "[triggers] aim: %s\n", aimNames[state + 1]);
            if (log && item != lastItem) fprintf(stderr, "[triggers] ranged slot: %s\n", item == OOT_AIM_BOW ? "bow" : item == OOT_AIM_SLINGSHOT ? "slingshot" : item == OOT_AIM_HOOKSHOT ? "hookshot" : "nothing");
            if (log && input != lastInput) fprintf(stderr, "[triggers] the game %s the controllers\n", input ? "has" : "does not have");
            last = state; lastItem = item; lastInput = input;
            dispatch_async(dispatch_get_main_queue(), ^{ aimState = state; aimItem = item; gameInput = input; triggers_l2(NO); triggers_r2(NO); });
        }
        if (t - logAt >= 30000000000ull) {
            if (aims) fprintf(stderr, "[triggers] last 30 s: aimed or lifted %u times, longest %.1f s\n", aims, longest / 1e9);
            aims = 0; longest = 0; logAt = t;
        }
        usleep(AIM_POLL_MS * 1000);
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
static void triggers_apply(GCController *c, const char *name) {   /* main queue */
    if (![c.extendedGamepad isKindOfClass:GCDualSenseGamepad.class] || !triggers_wanted()) return;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        atexit(runtime_triggers_release);
        appActive = NSApp.active;   /* from here the two notifications keep it */
        [NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidBecomeActiveNotification object:nil queue:NSOperationQueue.mainQueue
                                                    usingBlock:^(NSNotification *n) { (void)n; appActive = YES; triggers_send(); }];
        [NSNotificationCenter.defaultCenter addObserverForName:NSApplicationWillResignActiveNotification object:nil queue:NSOperationQueue.mainQueue
                                                    usingBlock:^(NSNotification *n) { (void)n; appActive = NO; triggers_l2(YES); triggers_r2(YES); }];
        if (getenv("TOTK_TRIGGER_LOG")) {
            static dispatch_source_t watch;
            watch = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
            dispatch_source_set_timer(watch, dispatch_time(DISPATCH_TIME_NOW, 0), 250 * NSEC_PER_MSEC, 50 * NSEC_PER_MSEC);
            dispatch_source_set_event_handler(watch, ^{ triggers_watch(); });
            dispatch_resume(watch);
        }
        pthread_t thread; pthread_attr_t attr;
        pthread_attr_init(&attr); pthread_attr_set_qos_class_np(&attr, QOS_CLASS_UTILITY, 0);
        int r = pthread_create(&thread, &attr, aim_watch, NULL);
        pthread_attr_destroy(&attr);
        if (r) fprintf(stderr, "[triggers] the aim thread could not start (%d): R2 stays slack\n", r);
        else pthread_detach(thread);
    });
    if (triggerPad && triggerPad != c.extendedGamepad) { [triggerPad.leftTrigger setModeOff]; [triggerPad.rightTrigger setModeOff]; triggerPad.rightTrigger.valueChangedHandler = nil; }   /* a newer pad takes over; the old one goes slack */
    triggerPad = (GCDualSenseGamepad *)c.extendedGamepad;
    triggerPad.rightTrigger.valueChangedHandler = ^(GCControllerButtonInput *b, float v, BOOL p) { (void)b; (void)v; (void)p; triggers_pull(); };
    triggers_send();
    fprintf(stderr, "[triggers] %s: R2 resists for ranged weapons and lifted objects, ready before the pull, L2 clicks\n", name);
}
/* The DualSense to take over when none has it (the settings turned it on, or the one that had it went away): the pad in
   use, else any connected one; never `gone`, which is disconnecting. */
static void triggers_pick(GCController *gone) {   /* main queue */
    if (triggerPad) return;
    GCController *current = GCController.current, *pick = current != gone && [current.extendedGamepad isKindOfClass:GCDualSenseGamepad.class] ? current : nil;
    for (GCController *c in GCController.controllers) if (!pick && c != gone && [c.extendedGamepad isKindOfClass:GCDualSenseGamepad.class]) pick = c;
    if (pick) triggers_apply(pick, (pick.vendorName ?: @"controller").UTF8String);
}

/* The settings panel (key 1, runtime/settings_panel.h; main queue). TOTK_DUALSENSE_TRIGGERS or an agent's test session decide
   first: the row then shows that value, greyed out. A pick is saved in dualsense-triggers.txt and acts at once: on puts the
   connected DualSense's R2 on the aim (as at its attach), off lets both triggers go. */
int runtime_triggers_available(void) { return 1; }
int runtime_triggers_locked(void) {
    const char *e = getenv("TOTK_DUALSENSE_TRIGGERS"), *owner = getenv("TOTK_SLOT_OWNER");
    return (e && *e) || (owner && (!strcmp(owner, "claude") || !strcmp(owner, "codex")));
}
int runtime_triggers_choice(void) {
    const char *e = getenv("TOTK_DUALSENSE_TRIGGERS");
    if (e && *e) return !strcmp(e, "on") || !strcmp(e, "1");   /* shown only: a bad value stops the game at a DualSense's attach */
    return triggers_wanted();
}
void runtime_triggers_choose(int on) {
    if (runtime_triggers_locked()) return;
    triggerChoice = !!on;
    runtime_setting_save("dualsense-triggers.txt", on ? "on" : "off", "DualSense trigger setting");
    if (!on) {   /* every DualSense's triggers go slack, also one that an earlier pad took over from */
        for (GCController *c in GCController.controllers)
            if ([c.extendedGamepad isKindOfClass:GCDualSenseGamepad.class]) { GCDualSenseGamepad *p = (GCDualSenseGamepad *)c.extendedGamepad; [p.leftTrigger setModeOff]; [p.rightTrigger setModeOff]; p.rightTrigger.valueChangedHandler = nil; }
        triggerPad = nil; l2Clicks = NO; r2Effect = OOT_AIM_NONE; r2Ready = (TriggerReady){0, 0, 0}; fprintf(stderr, "[triggers] off (settings): both triggers slack\n"); return;
    }
    triggers_pick(nil);
}
#else
/* iOS: no trigger effects; the settings panel's row says "Not in this version" (runtime/settings_game.h). */
int runtime_triggers_available(void) { return 0; }
int runtime_triggers_locked(void) { return 1; }
int runtime_triggers_choice(void) { return 0; }
void runtime_triggers_choose(int on) { (void)on; }
void runtime_triggers_release(void) {}
#endif

/* gamepad_feedback.m: a controller connected (its name for the log) or went away. */
static void feedback_game_attach(GCController *c, const char *name) {   /* main queue */
#if TARGET_OS_OSX
    triggers_apply(c, name);
#else
    (void)c; (void)name;
#endif
}
static void feedback_game_detach(GCController *c) {   /* main queue */
#if TARGET_OS_OSX
    if (triggerPad && c.extendedGamepad == triggerPad) { triggers_off(); triggers_pick(c); }   /* another DualSense takes over */
#else
    (void)c;
#endif
}
#endif
