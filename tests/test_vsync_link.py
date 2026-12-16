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

    def test_every_games_frontend_uses_it(self):
        """The first fix reached only the Zelda games: Super Mario Odyssey still ended 0.3 s after its start (2026-12-16)."""
        frontends = {p.resolve() for p in (REPO / 'games').glob('*/runtime/frontend.m')}
        read = 0
        for path in sorted(frontends):
            text, name = path.read_text(), str(path.relative_to(REPO.resolve()))
            for call in ('CVDisplayLinkCreateWithActiveCGDisplays', 'CVDisplayLinkStart('):
                self.assertNotIn(call, text, f'{name}: start the link with vsync_link_start (shared/runtime/vsync_link.h)')
            if 'CVDisplayLinkRef displayLink;' not in text:
                continue   # a game without a display link
            read += 1
            self.assertEqual(text.count('if(!vsync_link_start(&displayLink,vsync_callback,vsync_'), 1, name)
            self.assertIn('vsync_link_retry(&displayLink,vsync_callback)', text, name)
        self.assertGreaterEqual(read, 4)


if __name__ == '__main__':
    unittest.main()
