"""Starting a game in full screen, one way for every game (#2357, user 2026-11-30 "好 做"): a launch argument
(`--fullscreen` / `--windowed`, which Steam launch options and `open --args` can pass where no environment can be set),
the shared environment variable MNG_FULLSCREEN, or the setting file fullscreen.txt (on / off) in the game's data folder.
The decision is shared/runtime/fullscreen_start.h; each runtime's frontend asks it once its window is on screen.
First: Tears of the Kingdom / Breath of the Wild / Bananza / Pokopia (games/totk) and Ocarina of Time (games/oot)."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / 'shared/runtime/fullscreen_start.h'
FRONTENDS = [ROOT / 'games/totk/runtime/frontend.m', ROOT / 'games/oot/runtime/frontend.m']

PROBE = r'''
#include <stdio.h>
#include "fullscreen_start.h"
int main(int argc, char **argv) {
    /* argv[1]: MNG_FULLSCREEN ("-" none), argv[2]: fullscreen.txt's word ("-" none), the rest: the process's arguments */
    const char *env = argv[1][0] == '-' && !argv[1][1] ? NULL : argv[1];
    const char *file = argv[2][0] == '-' && !argv[2][1] ? NULL : argv[2];
    const char *from = "";
    printf("%d %s\n", mng_fullscreen_requested(argc - 3, (const char *const *)argv + 3, env, file, &from), from);
    return 0;
}
'''


@unittest.skipUnless(sys.platform == 'darwin', 'clang from Xcode')
class Decision(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        src = Path(cls.temp.name) / 'probe.c'; src.write_text(PROBE)
        cls.exe = Path(cls.temp.name) / 'probe'
        subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-I', str(HEADER.parent), str(src),
                        '-o', str(cls.exe)], check=True, timeout=60)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def ask(self, env, file, *args):
        out = subprocess.run([str(self.exe), env, file, *args], capture_output=True, text=True, check=True).stdout.split()
        return int(out[0]), (out[1] if len(out) > 1 else '')

    def test_nothing_said_leaves_the_window(self):
        self.assertEqual(self.ask('-', '-')[0], -1)
        self.assertEqual(self.ask('-', '-', '-psn_0_12345', 'boot')[0], -1)

    def test_the_launch_argument(self):
        self.assertEqual(self.ask('-', '-', '--fullscreen'), (1, 'argument'))
        self.assertEqual(self.ask('-', '-', '--windowed'), (0, 'argument'))
        self.assertEqual(self.ask('-', '-', '--fullscreen', '--windowed')[0], 0, 'the last one counts')

    def test_the_environment(self):
        for word in ('1', 'on', 'yes', 'ON'):
            self.assertEqual(self.ask(word, '-'), (1, 'MNG_FULLSCREEN'), word)
        for word in ('0', 'off', 'no'):
            self.assertEqual(self.ask(word, '-'), (0, 'MNG_FULLSCREEN'), word)
        self.assertEqual(self.ask('maybe', '-')[0], -1, 'an unknown word is not guessed')

    def test_the_setting_file(self):
        self.assertEqual(self.ask('-', 'on'), (1, 'fullscreen.txt'))
        self.assertEqual(self.ask('-', 'off'), (0, 'fullscreen.txt'))

    def test_order_argument_then_environment_then_file(self):
        self.assertEqual(self.ask('0', 'on', '--fullscreen'), (1, 'argument'))
        self.assertEqual(self.ask('1', 'off'), (1, 'MNG_FULLSCREEN'))
        self.assertEqual(self.ask('maybe', 'on'), (1, 'fullscreen.txt'), 'an unknown variable falls through to the file')


class Wiring(unittest.TestCase):
    def test_each_runtime_reaches_the_shared_header(self):
        for frontend in FRONTENDS:
            link = frontend.parent / 'fullscreen_start.h'
            self.assertTrue(link.is_symlink(), f'{link}: a link to shared/runtime/fullscreen_start.h, as hud_box.h is')
            self.assertEqual(os.path.realpath(link), str(HEADER.resolve()))

    def test_each_frontend_asks_once_its_window_is_on_screen(self):
        for frontend in FRONTENDS:
            text = frontend.read_text()
            self.assertIn('#include "fullscreen_start.h"', text, frontend)
            shown = text.index('[window makeKeyAndOrderFront:nil];[NSApp activateIgnoringOtherApps:YES];}')
            call = text.index('front_start_fullscreen();')
            self.assertLess(shown, call, f'{frontend}: after the window is on screen')
            body = text[text.index('static void front_start_fullscreen(void)'):]
            body = body[:body.index('\n}\n')]
            for need in ('NSProcessInfo.processInfo.arguments', 'getenv("MNG_FULLSCREEN")', 'runtime_setting_word("fullscreen.txt"',
                         'mng_fullscreen_requested(', 'toggleFullScreen:nil', 'NSWindowStyleMaskFullScreen'):
                self.assertIn(need, body, f'{frontend}: {need}')


if __name__ == '__main__':
    unittest.main()
