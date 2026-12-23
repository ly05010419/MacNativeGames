"""macOS does not ask a player about reopening the game's windows (2026-12-22).

macOS saves an app's windows and opens them again at its next start. When the app crashed in its first seconds, macOS asks at
every later start until somebody answers: "The last time you opened <the game>, it unexpectedly quit while reopening windows.
Do you want to try to reopen its windows again?". It asks inside [NSApp run]: the game plays on behind the question, but its
close button, its menu, Command-Q and a test's close command do nothing. Five starts of one player's game crashed with the
question up (the site's reports 1278 to 1288), and our own test runs of that day had to be killed.

A game has no windows for macOS to open again: a window the player had moved was never put back. So mng_quit_watch, which runs
before every [NSApp run] (tests/test_exit_reasons.py checks each one), sets ApplePersistenceIgnoreState, the setting AppKit
reads first when it decides whether to ask. The question itself needs a minute of play and then a real crash, so this checks
the two halves of it: AppKit follows a setting of that name (it says so on stderr when it is set from the start), and a game
and a launcher have it set when AppKit starts the app up, before it decides."""
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BUNDLE_ID = 'org.macnativegames.test.windows-again'
SETTING = 'ApplePersistenceIgnoreState'
SAID = re.compile(SETTING + r': Existing state will not be touched\. New state will be written to (\S+)')
PROGRAM = r'''
#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#include "exit_reason.h"
int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc < 2) return 2;
        CFDictionaryRef session = CGSessionCopyCurrentDictionary();
        if (!session) return 77;   /* no window server: nothing to test */
        CFRelease(session);
        const char *how = argv[1];
        [NSApplication sharedApplication];
        /* a player's game is a regular app; the others stay out of the Dock (macOS saves no windows of an accessory app) */
        [NSApp setActivationPolicy:!strcmp(how, "regular") ? NSApplicationActivationPolicyRegular : NSApplicationActivationPolicyAccessory];
        NSWindow *w = [[NSWindow alloc] initWithContentRect:NSMakeRect(-20000, -20000, 40, 40) styleMask:NSWindowStyleMaskTitled
                                                    backing:NSBackingStoreBuffered defer:NO];
        w.releasedWhenClosed = NO;
        w.alphaValue = 0;
        [w orderFrontRegardless];
        /* AppKit starts the app up inside [NSApp run], and asks about its windows after this */
        [[NSNotificationCenter defaultCenter] addObserverForName:NSApplicationWillFinishLaunchingNotification object:nil queue:nil
                                                      usingBlock:^(NSNotification *n) {
            (void)n;
            puts([[NSUserDefaults standardUserDefaults] boolForKey:@"ApplePersistenceIgnoreState"] ? "leaves them alone" : "may ask");
        }];
        if (!strcmp(how, "game")) mng_game_window_runs();
        else if (!strcmp(how, "launcher")) mng_quit_watch();
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 700 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ mng_exit(0, "exit-test", "looked"); });
        [NSApp run];
    }
    return 9;
}
'''


@unittest.skipUnless(sys.platform == 'darwin' and shutil.which('xcrun'), 'builds a Mac program')
class WindowsNotReopened(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = Path(tempfile.mkdtemp(prefix='windows-again-'))
        contents = cls.dir / 'Again.app/Contents'
        cls.exe = contents / 'MacOS/again'
        cls.exe.parent.mkdir(parents=True)
        (contents / 'Info.plist').write_bytes(plistlib.dumps({
            'CFBundleIdentifier': BUNDLE_ID, 'CFBundleExecutable': 'again', 'CFBundleName': 'again', 'CFBundlePackageType': 'APPL'}))
        (cls.dir / 'again.m').write_text(PROGRAM)
        subprocess.run(['xcrun', 'clang', '-std=c11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror', f'-I{ROOT / "shared/runtime"}',
                        '-framework', 'AppKit', str(cls.dir / 'again.m'), '-o', str(cls.exe)], check=True)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.dir, ignore_errors=True)

    def start(self, *arguments):
        """(what AppKit finds set when it starts the app up, what it says on stderr)"""
        home = tempfile.mkdtemp(prefix='home-', dir=self.dir)
        run = subprocess.run([str(self.exe), *arguments], env={'HOME': home, 'PATH': '/usr/bin:/bin'}, capture_output=True,
                             text=True, errors='replace', timeout=60)
        if run.returncode == 77:
            self.skipTest('no window server')
        self.assertEqual(run.returncode, 0, run.stderr)
        return run.stdout.strip(), run.stderr

    def test_a_game_and_a_launcher_have_macos_leave_the_windows_alone(self):
        self.assertEqual(self.start('neither')[0], 'may ask')
        self.assertEqual(self.start('game')[0], 'leaves them alone', 'mng_game_window_runs')
        self.assertEqual(self.start('launcher')[0], 'leaves them alone', 'mng_quit_watch')

    def test_appkit_follows_a_setting_of_that_name(self):
        said = SAID.search(self.start('regular', f'-{SETTING}', 'YES')[1])
        self.assertTrue(said, 'AppKit no longer says it follows the setting: does macOS still go by it?')
        if BUNDLE_ID in Path(said[1]).name:
            shutil.rmtree(said[1], ignore_errors=True)   # the folder it names in that line
        self.assertIsNone(SAID.search(self.start('regular')[1]), 'said without the setting too: this check says nothing')


if __name__ == '__main__':
    unittest.main()
