"""The virtual amiibo reader (games/totk/runtime/amiibo_reader.h): the Zelda games of games/totk have it on the Mac, no other game
does, and tests/amiibo_reader_probe.c runs its scans. No game, no window, no amiibo data."""
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ZELDA = {'Tears of the Kingdom': [], 'Breath of the Wild': ['-DGAME_BOTW=1'], 'Tears of the Kingdom NS2': ['-DGAME_TOTK2=1', '-DGAME_NS2=1'],
         'Breath of the Wild NS2': ['-DGAME_BOTW2=1', '-DGAME_NS2=1']}
OTHERS = {'Bananza': ['-DGAME_DKB=1', '-DGAME_NS2=1'], 'Pokopia': ['-DGAME_POKOPIA=1', '-DGAME_NS2=1']}


@unittest.skipUnless(sys.platform == 'darwin' and shutil.which('xcrun'), 'needs macOS and the command line tools')
class AmiiboReader(unittest.TestCase):
    def run_probe(self, defines):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'probe'
            done = subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-DGAME_TOTK_RT=1', *defines,
                                   str(ROOT / 'tests/amiibo_reader_probe.c'), '-o', str(exe)], capture_output=True, text=True, timeout=90)
            self.assertEqual(done.returncode, 0, done.stderr)
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=20)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            return ran.stdout

    def test_every_zelda_game_reads_a_figure(self):
        for game, defines in ZELDA.items():
            with self.subTest(game):
                self.assertIn('scans pass', self.run_probe(defines))

    def test_the_other_games_have_no_reader(self):
        for game, defines in OTHERS.items():
            with self.subTest(game):
                self.assertIn('reader: none', self.run_probe(defines))


if __name__ == '__main__':
    unittest.main()
