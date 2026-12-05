// Core Haptics adapts the game's bands; it cannot reproduce the Switch's exact waveforms.
// All engines and players belong to one serial queue. Guest threads enqueue ordered snapshots only.
#import "haptics_apple.h"
#import <CoreHaptics/CoreHaptics.h>
#import <TargetConditionals.h>
#if TARGET_OS_IPHONE
#import <UIKit/UIKit.h>
#import <AVFAudio/AVFAudio.h>
#else
#import <AppKit/AppKit.h>
#endif
#include <math.h>
#include <pthread.h>
#include <unistd.h>
#include <mach/mach.h>

@interface DmRumbleChannel : NSObject
@property(nonatomic) CHHapticEngine *engine;
@property(nonatomic) id<CHHapticAdvancedPatternPlayer> pattern;
@property(nonatomic) int player;
@property(nonatomic) uint64_t generation;
@property(nonatomic) uint64_t silenceGeneration;
// Identity of this engine, for the diagnosis of S12 E2: which locality it drives, when it was created
// (the game starts an engine minutes after creating it) and how it has fared so far.
@property(nonatomic) NSString *locality;
@property(nonatomic) unsigned ident;
@property(nonatomic) double created;
@property(nonatomic) unsigned long starts, startsOk, startsFailed;
- (void)apply:(dm_haptic_level)level;
- (void)stop;
@end

static dispatch_queue_t queue;
static NSMutableArray<DmRumbleChannel *> *channels[DM_PLAYERS];
static GCController *controllers[DM_PLAYERS];
#if TARGET_OS_IPHONE
static BOOL phoneSupported;
#endif
static float gain = 1;
static pthread_mutex_t routeLock = PTHREAD_MUTEX_INITIALIZER;
static unsigned errors;
static unsigned engines;                      // the identity handed to each channel
static unsigned long failures, recoveries;    // every outcome is counted; only some are printed
static volatile int appActive = 1;
#define HLOG(...) do { fprintf(stderr, "[dm] haptics: " __VA_ARGS__); fputc('\n', stderr); } while (0)

// The costly context, gathered once and off the haptics queue: counting the task's threads is a trap
// call, and the first failure arrives inside a frame. Nothing here decides anything.
static void sample_context(void) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
            thread_act_array_t list = NULL; mach_msg_type_number_t count = 0;
            if (task_threads(mach_task_self(), &list, &count) != KERN_SUCCESS) return;
            for (mach_msg_type_number_t i = 0; i < count; i++) mach_port_deallocate(mach_task_self(), list[i]);
            vm_deallocate(mach_task_self(), (vm_address_t)list, count * sizeof *list);
            HLOG("process context at the first failure: %u threads, app active %d, pid %d",
                 count, appActive, getpid());
        });
    });
}
// The noise limit of the original report() is kept exactly: the first 8, then every 64th. What changes is
// that every attempt is counted whether or not it is printed, and that the printed line names the site,
// the engine and its age instead of only the system's sentence.
static void note(DmRumbleChannel *c, const char *site, NSError *e) {
    failures++; c.startsFailed++;
    if (++errors <= 8 || errors % 64 == 0)
        fprintf(stderr, "[RED] haptics: %s failed on engine #%u (%s), %.1f s after it was created: "
                        "%s code %ld — %s  [this engine: %lu attempts, %lu ok, %lu failed; all engines: %lu failures]\n",
                site, c.ident, c.locality.UTF8String ?: "?",
                CFAbsoluteTimeGetCurrent() - c.created,
                e.domain.UTF8String ?: "?", (long)e.code,
                e.localizedDescription.UTF8String ?: "engine unavailable",
                c.starts, c.startsOk, c.startsFailed, failures);
    sample_context();
}
// A start that works after a failure is the result the diagnosis most needs, so it is printed under its
// own limit rather than being swallowed by the one above.
static void note_ok(DmRumbleChannel *c) {
    c.startsOk++;
    if (c.startsOk == 1 && !c.startsFailed) {
        HLOG("engine #%u (%s) started, %.1f s after it was created", c.ident, c.locality.UTF8String ?: "?",
             CFAbsoluteTimeGetCurrent() - c.created);
    } else if (c.startsFailed && (++recoveries <= 8 || recoveries % 64 == 0)) {
        HLOG("engine #%u (%s) started after %lu failures  [this engine: %lu attempts, %lu ok]",
             c.ident, c.locality.UTF8String ?: "?", c.startsFailed, c.starts, c.startsOk);
    }
}

@implementation DmRumbleChannel
- (void)stop {
    self.generation++; self.silenceGeneration++;
    self.engine.stoppedHandler = ^(CHHapticEngineStoppedReason reason) { (void)reason; }; self.engine.resetHandler = ^{};
    [self.pattern stopAtTime:CHHapticTimeImmediate error:nil]; self.pattern = nil;
    [self.engine stopWithCompletionHandler:nil];
}
- (void)apply:(dm_haptic_level)level {
    uint64_t silence = ++self.silenceGeneration;
    NSError *error = nil;
    if (!self.pattern) {
        if (level.intensity == 0) return;
        self.starts++;
        if (![self.engine startAndReturnError:&error]) { note(self, "start", error); dm_haptics_clear(self.player); return; }
        note_ok(self);
        __weak DmRumbleChannel *weak = self;
        uint64_t generation = ++self.generation;
        void (^reset)(void) = ^{
            dispatch_async(queue, ^{
                DmRumbleChannel *c = weak; if (!c || c.generation != generation) return;
                c.pattern = nil;
                dm_haptics_clear(c.player);   // queued effects from before an interruption cannot restart
            });
        };
        self.engine.stoppedHandler = ^(CHHapticEngineStoppedReason reason) { (void)reason; reset(); };
        self.engine.resetHandler = reset;
        CHHapticEvent *event = [[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticContinuous parameters:@[
            [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticIntensity value:1],
            [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticSharpness value:0.5]
        ] relativeTime:0 duration:30];
        CHHapticPattern *pattern = [[CHHapticPattern alloc] initWithEvents:@[event] parameters:@[] error:&error];
        self.pattern = pattern ? [self.engine createAdvancedPlayerWithPattern:pattern error:&error] : nil;
        if (!self.pattern) { note(self, "pattern/player", error); dm_haptics_clear(self.player); return; }
        self.pattern.loopEnabled = YES;
        self.pattern.isMuted = YES;
        if (![self.pattern startAtTime:CHHapticTimeImmediate error:&error]) { note(self, "player start", error); self.pattern = nil; dm_haptics_clear(self.player); return; }
    }
    // Controls live outside the loop: the loop boundary never replays an initial intensity.
    NSArray *parameters = @[
        [[CHHapticDynamicParameter alloc] initWithParameterID:CHHapticDynamicParameterIDHapticIntensityControl value:level.intensity relativeTime:0],
        [[CHHapticDynamicParameter alloc] initWithParameterID:CHHapticDynamicParameterIDHapticSharpnessControl value:level.sharpness - 0.5f relativeTime:0]
    ];
    if (![self.pattern sendParameters:parameters atTime:CHHapticTimeImmediate error:&error]) {
        note(self, "sendParameters", error); [self stop]; dm_haptics_clear(self.player); return;
    }
    self.pattern.isMuted = NO;
    if (level.intensity == 0) {
        // Reuse a warm player for nearby pulses, then release idle hardware. This never times out an active effect.
        __weak DmRumbleChannel *weak = self;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), queue, ^{
            DmRumbleChannel *c = weak; if (c && c.silenceGeneration == silence) [c stop];
        });
    }
}
@end

static void apply(dm_haptic_state s) {
    dispatch_async(queue, ^{ @autoreleasepool {
        if (s.epoch != dm_haptics_epoch(s.player)) return;
        NSArray<DmRumbleChannel *> *out = channels[s.player];
        for (NSUInteger i = 0; i < out.count; i++) {
            dm_haptic_level level = out.count == 2 ? dm_haptics_level(&s.motor[i], 1, gain) : dm_haptics_level(s.motor, 2, gain);
            [out[i] apply:level];
        }
    } });
}
static void add_engine(int p, CHHapticEngine *engine, NSString *locality) {
    if (!engine) return;
    engine.playsHapticsOnly = YES; engine.autoShutdownEnabled = NO;
    DmRumbleChannel *c = [DmRumbleChannel new]; c.engine = engine; c.player = p;
    c.locality = locality; c.ident = ++engines; c.created = CFAbsoluteTimeGetCurrent();
    [channels[p] addObject:c];
    HLOG("engine #%u created for player %d (%s)", c.ident, p + 1, locality.UTF8String ?: "?");
}
static void configure(int p, GCController *controller) {
    for (DmRumbleChannel *c in channels[p]) [c stop];
    channels[p] = [NSMutableArray new];
    if (controller) {
        GCDeviceHaptics *h = controller.haptics;
        NSSet *localities = h.supportedLocalities;
        if ([localities containsObject:GCHapticsLocalityLeftHandle] && [localities containsObject:GCHapticsLocalityRightHandle]) {
            CHHapticEngine *left = [h createEngineWithLocality:GCHapticsLocalityLeftHandle];
            CHHapticEngine *right = [h createEngineWithLocality:GCHapticsLocalityRightHandle];
            if (left && right) { add_engine(p, left, GCHapticsLocalityLeftHandle); add_engine(p, right, GCHapticsLocalityRightHandle); }
        }
        if (!channels[p].count) add_engine(p, [h createEngineWithLocality:GCHapticsLocalityDefault], GCHapticsLocalityDefault);
    }
#if TARGET_OS_IPHONE
    else if (!p && phoneSupported) {
        NSError *error = nil;
        CHHapticEngine *engine = [[CHHapticEngine alloc] initWithAudioSession:AVAudioSession.sharedInstance error:&error];
        if (!engine) HLOG("[RED] the phone's own engine could not be created: %s",
                          error.localizedDescription.UTF8String ?: "unknown");
        add_engine(p, engine, @"phone");
    }
#endif
    if (controller) {
        NSArray *sorted = [controller.haptics.supportedLocalities.allObjects sortedArrayUsingSelector:@selector(compare:)];
        HLOG("player %d route: controller '%s', haptics %s, localities [%s], %lu engine(s) mounted → %s",
             p + 1, controller.vendorName.UTF8String ?: "?", controller.haptics ? "present" : "absent",
             sorted.count ? [sorted componentsJoinedByString:@", "].UTF8String : "none",
             (unsigned long)channels[p].count, channels[p].count ? "routed" : "NOT routed");
    }
    dm_haptics_route(p, channels[p].count != 0);
}
void dm_haptics_apple_controller(int p, GCController *controller) {
    if (!queue || p < 0 || p >= DM_PLAYERS) return;
    pthread_mutex_lock(&routeLock);
    if (controllers[p] != controller) {
        controllers[p] = controller;
        dm_haptics_route(p, 0);   // invalidate queued work before changing hardware
        dispatch_sync(queue, ^{ configure(p, controller); });
    }
    pthread_mutex_unlock(&routeLock);
}
static void suspend(unsigned reason, BOOL on) {
    dm_haptics_suspend(reason, on);
    void (^stop)(void) = ^{
        for (int p = 0; p < DM_PLAYERS; p++) for (DmRumbleChannel *c in channels[p]) [c stop];
    };
    if (on) { if (dispatch_get_specific(&queue)) stop(); else dispatch_sync(queue, stop); }
}
static void summary(void) {
    dm_haptic_tally t; dm_haptics_tally(&t);
    HLOG("summary: the game wrote %lu motor values — %lu routed, %lu with no route, %lu repeated, "
         "%lu off or suspended; %lu snapshots reached the engines",
         t.updates, t.routed, t.dropped_unavailable, t.dropped_same, t.dropped_off, t.emitted);
    for (int p = 0; p < DM_PLAYERS; p++) for (DmRumbleChannel *c in channels[p])
        HLOG("summary: engine #%u player %d (%s): %lu start attempts, %lu ok, %lu failed",
             c.ident, c.player + 1, c.locality.UTF8String ?: "?", c.starts, c.startsOk, c.startsFailed);
    HLOG("summary: %lu failures in all, %lu starts that worked after a failure, %u lines printed",
         failures, recoveries, errors);
}
void dm_haptics_apple_shutdown(void) {
    if (!queue) return;
    suspend(DM_HAPTICS_INACTIVE, YES);
    static dispatch_once_t once;
    dispatch_once(&once, ^{ dispatch_sync(queue, ^{ summary(); }); });
}
void dm_haptics_apple_init(void) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        queue = dispatch_queue_create("dm.rumble", DISPATCH_QUEUE_SERIAL);
        dispatch_queue_set_specific(queue, &queue, &queue, NULL);
        const char *e = getenv("DM_RUMBLE_GAIN");
        if (e) { float v = strtof(e, NULL); if (isfinite(v)) gain = fmaxf(0, fminf(3, v)); }
        e = getenv("DM_RUMBLE");
        dm_haptics_init(apply, !e || atoi(e) != 0);
        // The identity of this process, printed once. E1 showed that a re-exec'd helper inside an ad-hoc
        // signed bundle starts engines fine, but that tested one context; it did not reproduce the game.
        NSBundle *bundle = NSBundle.mainBundle;
        HLOG("process: bundle id %s, bundle path %s, executable %s, rumble %s",
             bundle.bundleIdentifier.UTF8String ?: "(none)",
             bundle.bundlePath.UTF8String ?: "(none)",
             NSProcessInfo.processInfo.arguments.firstObject.UTF8String ?: "?",
             (!e || atoi(e) != 0) ? "on" : "off");
#if TARGET_OS_IPHONE
        phoneSupported = CHHapticEngine.capabilitiesForHardware.supportsHaptics;
#endif
        dispatch_sync(queue, ^{ configure(0, nil); });
        NSNotificationCenter *nc = NSNotificationCenter.defaultCenter;
#if TARGET_OS_IPHONE
        [nc addObserverForName:UIApplicationWillResignActiveNotification object:nil queue:nil usingBlock:^(NSNotification *n) { (void)n; suspend(DM_HAPTICS_INACTIVE, YES); }];
        [nc addObserverForName:UIApplicationDidBecomeActiveNotification object:nil queue:nil usingBlock:^(NSNotification *n) { (void)n; suspend(DM_HAPTICS_INACTIVE, NO); }];
        [nc addObserverForName:UIApplicationWillTerminateNotification object:nil queue:nil usingBlock:^(NSNotification *n) { (void)n; dm_haptics_apple_shutdown(); }];
        [nc addObserverForName:AVAudioSessionInterruptionNotification object:nil queue:nil usingBlock:^(NSNotification *n) {
            suspend(DM_HAPTICS_INTERRUPTED, [n.userInfo[AVAudioSessionInterruptionTypeKey] unsignedIntegerValue] == AVAudioSessionInterruptionTypeBegan);
        }];
        [nc addObserverForName:AVAudioSessionRouteChangeNotification object:nil queue:nil usingBlock:^(NSNotification *n) {
            (void)n; dm_haptics_clear(0);
        }];
#else
        [nc addObserverForName:NSApplicationWillResignActiveNotification object:nil queue:nil usingBlock:^(NSNotification *n) { (void)n; appActive = 0; suspend(DM_HAPTICS_INACTIVE, YES); }];
        [nc addObserverForName:NSApplicationDidBecomeActiveNotification object:nil queue:nil usingBlock:^(NSNotification *n) { (void)n; appActive = 1; suspend(DM_HAPTICS_INACTIVE, NO); }];
        [nc addObserverForName:NSApplicationWillTerminateNotification object:nil queue:nil usingBlock:^(NSNotification *n) { (void)n; dm_haptics_apple_shutdown(); }];
#endif
        atexit(dm_haptics_apple_shutdown);
    });
}
