"""A Mac that gives no display link at the start must not end the game (a player's report, 2026-12-15)."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]


class VsyncLink(unittest.TestCase):
    @unittest.skipUnless(sys.platform == 'darwin', 'CoreVideo')
    def test_timer_stands_in_until_a_link_starts(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'probe'
            built = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Werror', '-Wno-deprecated-declarations',
                                    str(REPO / 'tests/vsync_link_probe.m'), '-framework', 'CoreVideo', '-framework',
                                    'CoreGraphics', '-framework', 'Foundation', '-o', str(exe)], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
        self.assertEqual((r.returncode, r.stdout.strip()), (0, 'vsync_link: pass'), r.stderr)
        for call in ('CVDisplayLinkCreateWithActiveCGDisplays', 'CVDisplayLinkSetOutputCallback', 'CVDisplayLinkStart'):
            self.assertRegex(r.stderr, rf'no display link: (fake_\w+|{call}) returned -?\d+ \(\d+ active, \d+ online displays\)')

    def test_the_zelda_frontends_use_it(self):
        for game in ('totk', 'oot'):
            text = (REPO / f'games/{game}/runtime/frontend.m').read_text()
            self.assertIn('vsync_link_start(&displayLink,vsync_callback,vsync_tick)', text, game)
            self.assertIn('vsync_link_retry(&displayLink,vsync_callback)', text, game)
            self.assertNotIn('CVDisplayLinkCreateWithActiveCGDisplays', text, game)


if __name__ == '__main__':
    unittest.main()
