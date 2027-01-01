"""games/totk's app/launcher.m is also the launcher of games that link it (games/ark). A header it includes for one version
of Tears of the Kingdom is not in their runtime/, and no test built them (PR #2736: ui_layouts.h stopped ARK's build)."""
import platform
import re
import shutil
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OWNER = ROOT / 'games/totk/app/launcher.m'


def borrowers():
    return [p for p in sorted(ROOT.glob('games/*/app/launcher.m')) if p.is_symlink() and p.resolve() == OWNER.resolve()]


@unittest.skipUnless(platform.system() == 'Darwin' and shutil.which('xcrun'), 'macOS clang')
class BorrowedLauncher(unittest.TestCase):
    def test_every_header_is_there_for_each_game(self):
        self.assertIn('ark', [p.parts[-3] for p in borrowers()])
        for launcher in borrowers():
            game = launcher.parents[1]
            define = re.search(r'^GAME_DEFINE *:?= *(-D\S+)', (game / 'Makefile').read_text(), re.M).group(1)
            with self.subTest(game=game.name):
                r = subprocess.run(['xcrun', 'clang', '-E', '-o', '/dev/null', define, '-I', str(game / 'third_party/d2r_gfx/gfx/nvn/include'),
                                    str(launcher)], capture_output=True, text=True, cwd=game)
                self.assertEqual(r.returncode, 0, r.stderr[-2000:])


if __name__ == '__main__':
    unittest.main()
