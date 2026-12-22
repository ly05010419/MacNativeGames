"""Which memory pool a rendering was made for: the registration numbers in nvn_pool_index.h, against a plain list.

A write-back asks "is the texture still in a pool that was registered when it was rendered?" (nvn_wb_target.inc). The same
address often holds another pool by then, so the answer needs the number, not the address. tests/pool_births.c compares
it with a linear scan for each of the three layouts of the index entry and for the games that register a pool in pieces;
games/totk/tests/pool_index/probe.c, which had to be started by hand, does the same for the lookups."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
INDEX = ROOT / 'shared/third_party/d2r_gfx/gfx/nvn'
CC = shutil.which('clang') or shutil.which('cc')


@unittest.skipUnless(CC, 'no C compiler')
class PoolBirths(unittest.TestCase):
    def run_c(self, source, *defines, optimize='-O1'):
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder) / 'test'
            built = subprocess.run([CC, '-std=gnu11', optimize, '-Wall', '-Wextra', '-Werror', *defines, f'-I{INDEX}', str(source), '-o',
                                    str(program)], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr[-3000:])
            return subprocess.run([str(program)], capture_output=True, text=True, timeout=120)

    def test_held_since(self):
        for name, define in (('most games', '-DTEST'), ('PLA', '-DGAME_PLA=1'), ('CP77', '-DGAME_CP77=1'),
                             ('Animal Crossing', '-DGAME_ACNH=1'), ('Kirby', '-DGAME_KIRBY=1')):
            with self.subTest(index=name):
                r = self.run_c(Path(__file__).with_name('pool_births.c'), define)
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                asked, yes = map(int, r.stdout.split()[1:4:2])
                self.assertGreater(yes, 10_000, r.stdout)
                self.assertGreater(asked - yes, 10_000, r.stdout)

    def test_lookups(self):
        r = self.run_c(ROOT / 'games/totk/tests/pool_index/probe.c', '-DGAME_TOTK_RT=1', optimize='-O2')
        self.assertEqual(r.returncode, 0, (r.stdout + r.stderr)[-3000:])


if __name__ == '__main__':
    unittest.main()
