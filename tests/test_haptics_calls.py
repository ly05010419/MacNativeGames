"""Core Haptics raises an NSException, instead of answering with its error, when a pattern player's engine no longer runs.
The site's report 81 of 2026-12-14 (Tears of the Kingdom, Apple M4, Launcher 1.2.5) ended so 512 s in, when its controller
left: -[PatternPlayer stopAtTime:error:] -> -[CHHapticEngine checkEngineRunning:] -> Haptic_RaiseException, uncaught in
runtime_feedback_detach (shared/runtime/gamepad_feedback.m). Every Core Haptics call now goes through
shared/runtime/haptics_call.h, which turns the exception into the call's error.

Checked here: a file that uses Core Haptics calls none of its actions but through that header, and includes it; every
runtime folder that compiles the controllers' haptics finds the one shared header; and a stand-in player and engine that
raise as Core Haptics did end a process when called directly (as report 81's did) and do not through the header, whose
calls answer with the exception as their error and pass a plain failure on as it was."""
import re
import signal
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / 'shared/runtime/haptics_call.h'
# Core Haptics' actions on an engine or a pattern player (CHHapticEngine.h, CHHapticPatternPlayer.h), each of which can
# meet an engine that has stopped
ACTIONS = re.compile(r'\b(startAndReturnError|startWithCompletionHandler|stopWithCompletionHandler|createPlayerWithPattern|'
                     r'createAdvancedPlayerWithPattern|playPatternFromURL|playPatternFromData|notifyWhenPlayersFinished|'
                     r'sendParameters|scheduleParameterCurve|startAtTime|stopAtTime|pauseAtTime|resumeAtTime|seekToOffset|'
                     r'cancelAndReturnError)\s*:')
USES = re.compile(r'\bCHHaptic\w*|CoreHaptics')
SOURCES = ('.m', '.mm', '.h', '.c', '.swift')

PROBE = r'''
#import <Foundation/Foundation.h>
#import <CoreHaptics/CoreHaptics.h>
#include <stdio.h>
#include "haptics_call.h"

/* a stand-in for Core Haptics' raise when the engine has stopped (report 81: checkEngineRunning: -> Haptic_RaiseException) */
static void raise_stopped(void) { [NSException raise:@"StandInHapticException" format:@"the engine has stopped"]; }

@interface StoppedPlayer : NSObject <CHHapticPatternPlayer>
@end
@implementation StoppedPlayer
@synthesize isMuted;
- (BOOL)startAtTime:(NSTimeInterval)time error:(NSError **)outError { (void)time; (void)outError; raise_stopped(); return YES; }
- (BOOL)stopAtTime:(NSTimeInterval)time error:(NSError **)outError { (void)time; (void)outError; raise_stopped(); return YES; }
- (BOOL)sendParameters:(NSArray<CHHapticDynamicParameter *> *)parameters atTime:(NSTimeInterval)time error:(NSError **)outError {
    (void)parameters; (void)time; (void)outError; raise_stopped(); return YES;
}
- (BOOL)scheduleParameterCurve:(CHHapticParameterCurve *)curve atTime:(NSTimeInterval)time error:(NSError **)outError {
    (void)curve; (void)time; (void)outError; return YES;
}
- (BOOL)cancelAndReturnError:(NSError **)outError { (void)outError; return YES; }
@end

/* a player that fails as declared: NO and its error */
@interface RefusingPlayer : NSObject <CHHapticPatternPlayer>
@end
@implementation RefusingPlayer
@synthesize isMuted;
- (BOOL)refuse:(NSError **)outError { if (outError) *outError = [NSError errorWithDomain:@"refused" code:7 userInfo:nil]; return NO; }
- (BOOL)startAtTime:(NSTimeInterval)time error:(NSError **)outError { (void)time; return [self refuse:outError]; }
- (BOOL)stopAtTime:(NSTimeInterval)time error:(NSError **)outError { (void)time; return [self refuse:outError]; }
- (BOOL)sendParameters:(NSArray<CHHapticDynamicParameter *> *)parameters atTime:(NSTimeInterval)time error:(NSError **)outError {
    (void)parameters; (void)time; return [self refuse:outError];
}
- (BOOL)scheduleParameterCurve:(CHHapticParameterCurve *)curve atTime:(NSTimeInterval)time error:(NSError **)outError {
    (void)curve; (void)time; return [self refuse:outError];
}
- (BOOL)cancelAndReturnError:(NSError **)outError { return [self refuse:outError]; }
@end

/* an engine that has stopped (the calls of CHHapticEngine the header makes) */
@interface StoppedEngine : NSObject
- (BOOL)startAndReturnError:(NSError **)outError;
- (id<CHHapticPatternPlayer>)createPlayerWithPattern:(CHHapticPattern *)pattern error:(NSError **)outError;
- (void)stopWithCompletionHandler:(CHHapticCompletionHandler)completionHandler;
@end
@implementation StoppedEngine
- (BOOL)startAndReturnError:(NSError **)outError { (void)outError; raise_stopped(); return YES; }
- (id<CHHapticPatternPlayer>)createPlayerWithPattern:(CHHapticPattern *)pattern error:(NSError **)outError {
    (void)pattern; (void)outError; raise_stopped(); return nil;
}
- (void)stopWithCompletionHandler:(CHHapticCompletionHandler)completionHandler { (void)completionHandler; raise_stopped(); }
@end

__attribute__((unused)) static const char *said(NSError *err) { return err ? err.localizedDescription.UTF8String : "no error"; }

int main(void) {
    @autoreleasepool {
        id<CHHapticPatternPlayer> stopped = [StoppedPlayer new], refusing = [RefusingPlayer new];
        CHHapticEngine *engine = (CHHapticEngine *)(id)[StoppedEngine new];
        NSError *err = nil;
        CHHapticPattern *pattern = [[CHHapticPattern alloc] initWithEvents:@[] parameters:@[] error:&err];
#ifdef RAW
        [stopped stopAtTime:CHHapticTimeImmediate error:nil];   /* runtime_feedback_detach's stop before haptics_call.h */
        (void)refusing; (void)engine; (void)pattern;
        puts("not reached");
#else
        haptics_stop(stopped);
        err = nil; printf("send %d %s\n", haptics_send(stopped, @[], &err), said(err));
        err = nil; printf("start %d %s\n", haptics_start(stopped, &err), said(err));
        err = nil; printf("player %d %s\n", haptics_player(engine, pattern, &err) != nil, said(err));
        err = nil; printf("engine %d %s\n", haptics_engine_start(engine, &err), said(err));
        haptics_engine_stop(engine);
        err = nil; printf("refused send %d %s %ld\n", haptics_send(refusing, @[], &err), err.domain.UTF8String, (long)err.code);
        err = nil; printf("refused start %d %s %ld\n", haptics_start(refusing, &err), err.domain.UTF8String, (long)err.code);
        haptics_stop(refusing);
        puts("done");
#endif
    }
    return 0;
}
'''


def tracked_sources():
    names = subprocess.run(['git', 'ls-files', '-co', '--exclude-standard'], cwd=ROOT, capture_output=True, text=True,
                           check=True).stdout.splitlines()
    for name in names:
        path = ROOT / name
        if path.suffix in SOURCES and not path.is_symlink() and path.is_file() and 'tests' not in Path(name).parts:
            yield name, path


class HapticsCalls(unittest.TestCase):
    def test_core_haptics_is_called_through_the_header_only(self):
        users, raw = [], []
        for name, path in tracked_sources():
            if path == HEADER:
                continue
            text = path.read_text(errors='replace')
            if not USES.search(text):
                continue
            users.append(name)
            raw += [f'{name}:{text.count(chr(10), 0, m.start()) + 1}: {m.group(1)}' for m in ACTIONS.finditer(text)]
            if '#include "haptics_call.h"' not in text:
                raw.append(f'{name}: uses Core Haptics without including haptics_call.h')
        self.assertIn('shared/runtime/gamepad_feedback.m', users)
        self.assertIn('shared/ios/Sources/phone_haptics.m', users)
        self.assertIn('games/fefw/runtime/gamepad_feedback.m', users)
        self.assertEqual(raw, [], 'Core Haptics called outside shared/runtime/haptics_call.h (report 81)')

    def test_every_runtime_that_compiles_the_haptics_finds_the_shared_header(self):
        folders = [f for f in sorted((ROOT / 'games').glob('*/runtime')) if (f / 'gamepad_feedback.m').exists()]
        self.assertGreaterEqual(len(folders), 29)
        for folder in folders:
            link = folder / 'haptics_call.h'
            self.assertTrue(link.is_symlink(), f'{link} is not a link to the shared header')
            self.assertEqual(link.resolve(), HEADER.resolve(), link)
            self.assertIn('#include "haptics_call.h"', (folder / 'gamepad_feedback.m').read_text())
        self.assertIn('#include "haptics_call.h"', (ROOT / 'shared/ios/Sources/phone_haptics.m').read_text())

    def build(self, tmp, *defines):
        src = tmp / 'probe.m'
        src.write_text(PROBE)
        exe = tmp / ('raw' if defines else 'probe')
        subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror', *defines, f'-I{HEADER.parent}',
                        str(src), '-framework', 'Foundation', '-framework', 'CoreHaptics', '-o', str(exe)],
                       check=True, capture_output=True)
        return subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)

    def test_a_stopped_engine_s_exception_becomes_the_call_s_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            raw = self.build(Path(tmp), '-DRAW=1')
            run = self.build(Path(tmp))
        # called directly, the stand-in's exception ends the process, as report 81's ended the game
        self.assertEqual(raw.returncode, -signal.SIGABRT, raw.stderr[-2000:])
        self.assertNotIn('not reached', raw.stdout)
        self.assertEqual(run.returncode, 0, run.stderr[-2000:])
        said = 'StandInHapticException: the engine has stopped'
        self.assertEqual(run.stdout.splitlines(), [f'send 0 {said}', f'start 0 {said}', f'player 0 {said}', f'engine 0 {said}',
                                                   'refused send 0 refused 7', 'refused start 0 refused 7', 'done'])
        self.assertIn(f'[rumble] stopping a player: {said}', run.stderr)
        self.assertIn(f'[rumble] stopping the haptic engine: {said}', run.stderr)


if __name__ == '__main__':
    unittest.main()
