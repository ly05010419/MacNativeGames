"""games/totk's totk_nvn_ext.c is also built by games that keep a graphics layer of their own (games/cp77). It reads their
nvn_obj.h and calls functions of their hle_nvn.c, so a field or a function added only to games/totk breaks their build, and
the usual tests do not build them (PR #2725: cmd_t.ctl_cb_off and nvn_pool_mark_addressed)."""
import platform
import re
import shutil
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
NVN = Path('third_party/d2r_gfx/gfx/nvn')
OWNER = ROOT / 'games/totk' / NVN


def borrowers():
    """(game folder, its nvn folder) of each game that links games/totk's file next to an hle_nvn.c of its own."""
    found = []
    for ext in sorted(ROOT.glob(f'games/*/{NVN}/totk_nvn_ext.c')):
        hle = ext.with_name('hle_nvn.c')
        if ext.resolve() == (OWNER / 'totk_nvn_ext.c').resolve() and hle.resolve() != (OWNER / 'hle_nvn.c').resolve():
            found.append((ext.relative_to(ROOT).parts[1], ext.parent))
    return found


class BorrowedNvnExt(unittest.TestCase):
    def test_there_is_a_borrower_to_check(self):
        self.assertIn('cp77', [game for game, _ in borrowers()])

    def test_the_functions_it_calls_are_defined(self):
        text = (OWNER / 'totk_nvn_ext.c').read_text()
        wanted = re.findall(r'^void (nvn_\w+)\([^)]*\);', text, re.M)
        self.assertIn('nvn_pool_mark_addressed', wanted)
        for game, folder in borrowers():
            sources = ''.join(p.read_text(errors='replace') for p in folder.iterdir() if p.suffix in ('.c', '.m', '.inc'))
            for name in wanted:
                with self.subTest(game=game, function=name):
                    self.assertRegex(sources, rf'(?m)^(?:int|void|uint64_t) {name}\([^;]*\) *\{{')

    @unittest.skipUnless(platform.system() == 'Darwin' and shutil.which('xcrun'), 'macOS clang')
    def test_it_compiles_against_their_objects(self):
        for game, folder in borrowers():
            with self.subTest(game=game):
                r = subprocess.run(['xcrun', 'clang', '-std=gnu11', '-fsyntax-only', '-w', '-DGAME_NS2=1', f'-DGAME_{game.upper()}=1',
                                    f'-I{folder}', f'-I{folder / "include"}', str(folder / 'totk_nvn_ext.c')], capture_output=True, text=True)
                self.assertEqual(r.returncode, 0, r.stderr[-2000:])


if __name__ == '__main__':
    unittest.main()
