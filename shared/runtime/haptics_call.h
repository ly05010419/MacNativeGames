/* Every Core Haptics call of the controllers' rumble (runtime/gamepad_feedback.m) and the iPhone's (ios/Sources/
   phone_haptics.m) goes through these, so each answers as declared: YES or an object, else NO or nil with its error.
   Core Haptics raises an NSException instead when a pattern player's engine no longer runs (-[CHHapticEngine
   checkEngineRunning:] -> Haptic_RaiseException): the engine stops by itself when its controller goes away or the system
   resets it, and the handler that forgets it (gamepad_feedback.m forget_side) runs later on the rumble queue, after the
   blocks already queued there. Nothing caught it, so it ended the game: the site's report 81 of 2026-12-14, Tears of the
   Kingdom on an M4 (Launcher 1.2.5), aborted 512 s in when its controller left, in runtime_feedback_detach's stop of the
   players (-[PatternPlayer stopAtTime:error:] -> checkEngineRunning: -> Haptic_RaiseException -> objc_exception_throw).
   An engine's stop can come between any check and the call, so it is caught where Core Haptics raises it: the exception
   becomes the call's error, which the callers already handle (rumble_failed: forget the engine, build it again 5 s later);
   a stop, whose error nobody reads, says so in a line. tests/test_haptics_calls.py. */
#pragma once
#import <Foundation/Foundation.h>
#import <CoreHaptics/CoreHaptics.h>
#include <stdio.h>

static inline NSError *haptics_call_error(NSException *raised) {
    NSString *what = [NSString stringWithFormat:@"%@: %@", raised.name, raised.reason ?: @"no reason given"];
    return [NSError errorWithDomain:@"org.macnativegames.haptics" code:1 userInfo:@{NSLocalizedDescriptionKey: what}];
}
static inline void haptics_call_said(const char *what, NSException *raised) {
    fprintf(stderr, "[rumble] %s: %s: %s\n", what, raised.name.UTF8String ?: "", (raised.reason ?: @"no reason given").UTF8String);
}

static inline BOOL haptics_engine_start(CHHapticEngine *engine, NSError **err) {
    @try { return [engine startAndReturnError:err]; }
    @catch (NSException *raised) { if (err) *err = haptics_call_error(raised); return NO; }
}
static inline void haptics_engine_stop(CHHapticEngine *engine) {
    @try { [engine stopWithCompletionHandler:nil]; }
    @catch (NSException *raised) { haptics_call_said("stopping the haptic engine", raised); }
}
static inline id<CHHapticPatternPlayer> haptics_player(CHHapticEngine *engine, CHHapticPattern *pattern, NSError **err) {
    @try { return [engine createPlayerWithPattern:pattern error:err]; }
    @catch (NSException *raised) { if (err) *err = haptics_call_error(raised); return nil; }
}
static inline BOOL haptics_send(id<CHHapticPatternPlayer> player, NSArray<CHHapticDynamicParameter *> *parameters, NSError **err) {
    @try { return [player sendParameters:parameters atTime:CHHapticTimeImmediate error:err]; }
    @catch (NSException *raised) { if (err) *err = haptics_call_error(raised); return NO; }
}
static inline BOOL haptics_start(id<CHHapticPatternPlayer> player, NSError **err) {
    @try { return [player startAtTime:CHHapticTimeImmediate error:err]; }
    @catch (NSException *raised) { if (err) *err = haptics_call_error(raised); return NO; }
}
static inline void haptics_stop(id<CHHapticPatternPlayer> player) {
    @try { [player stopAtTime:CHHapticTimeImmediate error:nil]; }
    @catch (NSException *raised) { haptics_call_said("stopping a player", raised); }
}
