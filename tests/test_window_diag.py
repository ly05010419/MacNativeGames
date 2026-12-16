"""The game window's diagnostics (shared/runtime/window_diag.h; user 2026-12-08: the settings panel's drop-down menus of
Ocarina of Time could not be opened with the mouse, "这个bug很少见 这次要搞清楚 什么原因"): the window server had the menu
windows off screen, and the next full screen black, until a full screen round trip. Each menu is checked 0.3 s after it
opens and each full screen is noted, so a session with the fault logs it. games/oot/tests/window_diag_probe.m runs it on a
real window server by hand (it shows a window); here it is compiled."""
import os
import platform
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
HEADER = REPO / 'shared/runtime/window_diag.h'
FRONTEND = REPO / 'games/oot/runtime/frontend.m'


class WindowDiagnostics(unittest.TestCase):
    def test_ocarina_uses_the_shared_header(self):
        link = REPO / 'games/oot/runtime/window_diag.h'
        self.assertTrue(link.is_symlink())
        self.assertEqual(link.resolve(), HEADER.resolve())
        text = FRONTEND.read_text()
        self.assertIn('#include "window_diag.h"', text)
        self.assertIn('window_diag_start(window);', text)
        self.assertIn('window_diag_fullscreen(window,YES);', text)   # windowDidEnterFullScreen
        self.assertIn('window_diag_fullscreen(window,NO);', text)    # windowDidExitFullScreen

    def test_on_in_a_debug_session_only(self):
        # user 2026-12-08: "默认加入 debug模式里": the diagnostics of a quick App or of 诊断模式 turn it on
        text = HEADER.read_text()
        self.assertIn('getenv("TOTK_WINDOW_DIAG")', text)
        for function in ('static void window_diag_start(NSWindow *win) {', 'static void window_diag_fullscreen(NSWindow *win, BOOL entered) {'):
            body = text[text.index(function):]
            self.assertIn('if (!window_diag_on()) return;', body[:body.index('\n}\n')])
        launcher = (REPO / 'games/oot/app/launcher.m').read_text()
        diag = launcher[launcher.index('static void start_diagnostics('):]
        self.assertIn('setenv("TOTK_WINDOW_DIAG", "1", 0);', diag[:diag.index('\n}\n')])

    def test_a_shown_menu_writes_nothing(self):
        # a shown menu has one of its two windows (the shadow) on screen: only none on screen is the fault
        text = HEADER.read_text()
        self.assertIn('if (menus > 0 && menus_on == 0) window_diag_note(', text)
        self.assertIn('NSMenuDidBeginTrackingNotification', text)
        self.assertIn('kCGWindowListOptionAll', text)   # windows off screen are listed too

    @unittest.skipUnless(platform.system() == 'Darwin' and shutil.which('xcrun'), 'macOS with Xcode tools')
    def test_the_probe_compiles(self):
        with tempfile.TemporaryDirectory() as work:
            run = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                                  f'-I{REPO / "shared/runtime"}', str(REPO / 'games/oot/tests/window_diag_probe.m'),
                                  '-framework', 'Cocoa', '-o', os.path.join(work, 'probe')], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stderr)


if __name__ == '__main__':
    unittest.main()
