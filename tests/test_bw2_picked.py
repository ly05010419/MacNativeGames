"""Breath of the Wild NS2 (GAME_BOTW2): the object a rune is aimed at is let go when it is destroyed
(games/totk/runtime/botw_picked.h through bw2_patches.h).

The Edition reads the owner of the pixel in the middle of the picture back from the GPU two frames later and follows it,
while actors are destroyed on another thread. tests/test_bw2_picked.c applies the real patch to an image laid out as the
NS2 main with the game's own words (including pacibsp at function entry) and runs them: as shipped the record keeps the
dead actor, patched it never does, with both threads at once too. No game file is needed."""
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = ROOT / 'games/totk/runtime'


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', "runs the game's own instructions")
class Bw2PickedObject(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            raise unittest.SkipTest('A C compiler is required')
        cls.directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.directory.cleanup)
        cls.program = str(Path(cls.directory.name) / 'bw2-picked')
        built = subprocess.run(
            [compiler, '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations', '-Wno-unused-function',
             '-Wno-unused-variable', '-DGAME_BOTW2=1', '-DGAME_NS2=1', '-I' + str(RUNTIME),
             '-I' + str(ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/include'), str(ROOT / 'tests/test_bw2_picked.c'),
             '-framework', 'CoreFoundation', '-Wl,-dead_strip', '-o', cls.program], capture_output=True, text=True)
        if built.returncode:
            raise AssertionError(built.stderr[-4000:])

    def run_mode(self, mode, **env):
        environment = {k: v for k, v in os.environ.items() if k not in ('TOTK_PICKED', 'TOTK_EXPORT_IOS')} | env
        return subprocess.run([self.program, mode], capture_output=True, text=True, env=environment, timeout=120)

    def assert_passes(self, mode, **env):
        result = self.run_mode(mode, **env)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(f'0 failures; {mode}', result.stdout)
        return result.stdout

    def test_as_shipped_the_record_keeps_a_dead_actor(self):
        self.assertIn('the record holds an actor that is gone', self.assert_passes('shipped'))
        self.assertIn('the record holds an actor that is gone', self.assert_passes('off', TOTK_PICKED='0'))
        self.assertIn('the record holds an actor that is gone', self.assert_passes('off', TOTK_EXPORT_IOS='1'))

    def test_patched_it_does_not(self):
        self.assertNotIn('actor that is gone', self.assert_passes('patched'))

    def test_with_both_threads_at_once(self):
        self.assert_passes('threads')

    def test_code_that_differs_is_refused(self):
        with ThreadPoolExecutor(4) as pool:
            modes = [f'mismatch-{n}' for n in range(21)] + [f'space-{k}' for k in range(5)]
            for mode, result in zip(modes, pool.map(self.run_mode, modes)):
                with self.subTest(mode):
                    self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
                    self.assertRegex(result.stdout, 'runtime_fail: .*picked object')

    def test_the_start_applies_it(self):
        text = (RUNTIME / 'bw2_patches.h').read_text()
        start = text[text.index('static void bw2_patches('):]
        before_rt = start[:start.index('TOTK_REALTIME')]
        self.assertTrue(re.search(r'\bpatch_picked\(m\);', before_rt),
                        'bw2_patches() must apply patch_picked(m) before the TOTK_REALTIME=0 early return')


if __name__ == '__main__':
    unittest.main()
