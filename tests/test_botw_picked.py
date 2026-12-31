"""Breath of the Wild 1.9.0: the object a rune is aimed at is let go when it is destroyed (games/totk/runtime/botw_picked.h).

The game reads the owner of the pixel in the middle of the picture back from the GPU two frames later and follows it, while
actors are destroyed on another thread: 7 crash reports at an actor that was gone. tests/test_botw_picked.c applies the
real patch to an image with the game's own words and runs them: as shipped the record keeps the dead actor (so the test
sees the fault), patched it never does, with both threads at once too. No game file is needed."""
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


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'runs the game\'s own instructions')
class PickedObject(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            raise unittest.SkipTest('A C compiler is required')
        cls.directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.directory.cleanup)
        cls.program = str(Path(cls.directory.name) / 'picked')
        built = subprocess.run(
            [compiler, '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations', '-Wno-unused-function',
             '-Wno-unused-variable', '-DGAME_BOTW=1', '-DGAME_BOTW190=1', '-I' + str(RUNTIME),
             '-I' + str(ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/include'), str(ROOT / 'tests/test_botw_picked.c'),
             '-Wl,-dead_strip', '-o', cls.program], capture_output=True, text=True)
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

    def test_patched_it_does_not(self):
        self.assertNotIn('actor that is gone', self.assert_passes('patched'))

    def test_with_both_threads_at_once(self):
        self.assert_passes('threads')

    def test_code_that_differs_is_refused(self):
        with ThreadPoolExecutor(4) as pool:
            modes = [f'mismatch-{n}' for n in range(13)] + ['space']
            for mode, result in zip(modes, pool.map(self.run_mode, modes)):
                with self.subTest(mode):
                    self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
                    self.assertRegex(result.stdout, 'runtime_fail: .*picked object')

    def test_the_start_applies_it(self):
        text = (RUNTIME / 'game_patches_botw.c').read_text()
        start = text[text.index('void runtime_game_patches('):]
        self.assertTrue(re.search(r'#ifdef GAME_BOTW190\n(?:(?!#ifdef GAME).*\n)*?\s*patch_picked\(m\);', start[:start.index('\n}\n')]))


if __name__ == '__main__':
    unittest.main()
